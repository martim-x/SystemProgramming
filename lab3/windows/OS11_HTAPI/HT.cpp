#include "HT.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <cwchar>
#include <limits>
#include <memory>
#include <new>

namespace HT
{
    namespace
    {
        struct HTHeader
        {
            int capacity;
            int interval;
            int maxKey;
            int maxPayload;
            char name[512];
            std::int64_t lastsnaptime;
        };

        static_assert(sizeof(HTHeader) == 536);
        static_assert(offsetof(HTHeader, lastsnaptime) == 528);
        static_assert(sizeof(int) == 4);

        thread_local char lastOpenError[512] = {};

        void Error(HTHANDLE* h, const char* message)
        {
            char* destination = h ? h->LastErrorMessage : lastOpenError;
            std::snprintf(destination, 512, "%s", message);
        }

        bool WindowsError(const char* operation)
        {
            std::snprintf(lastOpenError, sizeof(lastOpenError), "%s failed (Win32 %lu)",
                operation, static_cast<unsigned long>(::GetLastError()));
            return false;
        }

        class Lock
        {
        public:
            explicit Lock(HTHANDLE* h, bool opening = false) : mutex(h->Mutex),
                status(WaitForSingleObject(mutex, INFINITE))
            {
                if (!acquired())
                    Error(opening ? nullptr : h, "Could not acquire the storage mutex");
            }

            ~Lock()
            {
                if (acquired())
                    ReleaseMutex(mutex);
            }

            bool acquired() const
            {
                return status == WAIT_OBJECT_0 || status == WAIT_ABANDONED;
            }

            Lock(const Lock&) = delete;
            Lock& operator=(const Lock&) = delete;

        private:
            HANDLE mutex;
            DWORD status;
        };

        // Тело HT: последовательность элементов переменного для разных файлов размера.
        using HTBody = unsigned char*;

        HTBody Body(const HTHANDLE* h)
        {
            return static_cast<unsigned char*>(h->Addr) + sizeof(HTHeader);
        }

        size_t ElementSize(const HTHANDLE* h)
        {
            return static_cast<size_t>(h->MaxKeyLength) + h->MaxPayloadLength + 2 * sizeof(int);
        }

        size_t StorageSize(const HTHANDLE* h)
        {
            if (h->Capacity <= 0 || h->SecSnapshotInterval <= 0 ||
                h->SecSnapshotInterval > 4294967 || h->MaxKeyLength <= 0 || h->MaxPayloadLength <= 0)
                return 0;

            const size_t headerSize = sizeof(HTHeader);
            const size_t elementSize = ElementSize(h);
            if (static_cast<size_t>(h->Capacity) >
                ((std::numeric_limits<size_t>::max)() - headerSize) / elementSize)
                return 0;
            const size_t bodySize = elementSize * h->Capacity;
            return headerSize + bodySize;
        }

        unsigned char* ElementAt(const HTHANDLE* h, int index)
        {
            HTBody body = Body(h);
            const size_t elementOffset = ElementSize(h) * index;
            return body + elementOffset;
        }

        unsigned char* KeyLengthAddress(const HTHANDLE* h, unsigned char* elementBytes)
        {
            return elementBytes + h->MaxKeyLength + h->MaxPayloadLength;
        }

        int ReadLength(const unsigned char* address)
        {
            int length;
            std::memcpy(&length, address, sizeof(length));
            return length;
        }

        int HashFunction(const void* key, int keylength, int capacity)
        {
            const unsigned char* bytes = static_cast<const unsigned char*>(key);
            unsigned int hash = 5381;
            for (int i = 0; i < keylength; ++i)
                hash = hash * 33 + bytes[i];
            return static_cast<int>(hash % static_cast<unsigned int>(capacity));
        }

        bool ValidKey(const HTHANDLE* h, const Element* element)
        {
            return element && element->key && element->keylength > 0 &&
                element->keylength <= h->MaxKeyLength;
        }

        bool ValidPayload(const HTHANDLE* h, const void* payload, int length)
        {
            return payload && length > 0 && length <= h->MaxPayloadLength;
        }

        unsigned char* Find(const HTHANDLE* h, const Element* key, unsigned char** available = nullptr)
        {
            int index = HashFunction(key->key, key->keylength, h->Capacity);
            for (int i = 0; i < h->Capacity; ++i)
            {
                unsigned char* elementBytes = ElementAt(h, index);
                const int length = ReadLength(KeyLengthAddress(h, elementBytes));
                if (length <= 0 && available && !*available)
                    *available = elementBytes;
                if (length == 0)
                    break;
                if (length == key->keylength && std::memcmp(elementBytes, key->key, length) == 0)
                    return elementBytes;
                index = (index + 1) % h->Capacity;
            }
            return nullptr;
        }

        void WritePayload(const HTHANDLE* h, unsigned char* elementBytes, const void* payload, int length)
        {
            std::memcpy(elementBytes + h->MaxKeyLength, payload, length);
            std::memcpy(KeyLengthAddress(h, elementBytes) + sizeof(int), &length, sizeof(length));
        }

        bool OwnerIsRunning(const HTHANDLE* h)
        {
            HANDLE ready = OpenEventW(SYNCHRONIZE, FALSE, h->ReadyName);
            if (!ready)
                return false;
            CloseHandle(ready);
            return true;
        }

        bool RequireRunning(HTHANDLE* h)
        {
            if (h->File != INVALID_HANDLE_VALUE || OwnerIsRunning(h))
                return true;
            Error(h, "Storage is not running");
            return false;
        }

        bool Snapshot(HTHANDLE* h)
        {
            HTHeader* header = static_cast<HTHeader*>(h->Addr);
            const std::int64_t previous = header->lastsnaptime;
            const time_t now = std::time(nullptr);
            header->lastsnaptime = now;
            if (!FlushViewOfFile(h->Addr, 0) || !FlushFileBuffers(h->File))
            {
                header->lastsnaptime = previous;
                return false;
            }
            return true;
        }

        DWORD WINAPI SnapshotThread(LPVOID parameter)
        {
            HTHANDLE* h = static_cast<HTHANDLE*>(parameter);
            const DWORD interval = static_cast<DWORD>(h->SecSnapshotInterval) * 1000;
            while (WaitForSingleObject(h->StopEvent, interval) == WAIT_TIMEOUT)
            {
                Lock lock(h);
                if (lock.acquired() && !Snapshot(h))
                    std::fprintf(stderr, "Periodic snapshot failed (Win32 %lu)\n",
                        static_cast<unsigned long>(::GetLastError()));
            }
            return 0;
        }

        void StopSnapshotThread(HTHANDLE* h)
        {
            if (!h->SnapThread) return;
            SetEvent(h->StopEvent);
            WaitForSingleObject(h->SnapThread, INFINITE);
            CloseHandle(h->SnapThread);
            h->SnapThread = nullptr;
        }

        std::unique_ptr<HTHANDLE> NewStorage(const char* fileName, int capacity = 0,
            int interval = 0, int maxKey = 0, int maxPayload = 0)
        {
            lastOpenError[0] = '\0';
            if (!fileName || !*fileName || std::strlen(fileName) >= 512)
            {
                Error(nullptr, "Invalid storage filename");
                return nullptr;
            }
            std::unique_ptr<HTHANDLE> h(
                new (std::nothrow) HTHANDLE(capacity, interval, maxKey, maxPayload, fileName));
            if (!h) Error(nullptr, "Out of memory");
            return h;
        }

        bool OpenStorageFile(HTHANDLE* h, DWORD access, DWORD sharing, DWORD disposition,
            wchar_t (&mappingName)[128])
        {
            h->File = CreateFileA(h->FileName, access, sharing, nullptr, disposition,
                FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h->File == INVALID_HANDLE_VALUE)
                return WindowsError("CreateFile");

            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(h->File, &info))
                return WindowsError("GetFileInformationByHandle");

            wchar_t mutexName[128];
            std::swprintf(mutexName, 128, L"Local\\OS11_%08lX_%08lX_%08lX_mutex",
                info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow);
            std::swprintf(mappingName, 128, L"Local\\OS11_%08lX_%08lX_%08lX_mapping",
                info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow);
            std::swprintf(h->ReadyName, 128, L"Local\\OS11_%08lX_%08lX_%08lX_ready",
                info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow);

            h->Mutex = CreateMutexW(nullptr, FALSE, mutexName);
            if (!h->Mutex) WindowsError("CreateMutex");
            return h->Mutex != nullptr;
        }

        size_t ReadHeader(HTHANDLE* h)
        {
            HTHeader header{};
            DWORD bytesRead = 0;
            if (!ReadFile(h->File, &header, sizeof(header), &bytesRead, nullptr) ||
                bytesRead != sizeof(header))
            {
                Error(nullptr, "Cannot read storage header");
                return 0;
            }
            h->Capacity = header.capacity;
            h->SecSnapshotInterval = header.interval;
            h->MaxKeyLength = header.maxKey;
            h->MaxPayloadLength = header.maxPayload;

            const size_t size = StorageSize(h);
            LARGE_INTEGER fileSize{};
            if (!size || !GetFileSizeEx(h->File, &fileSize) ||
                static_cast<std::uint64_t>(fileSize.QuadPart) != size)
            {
                Error(nullptr, "Invalid storage size or header");
                return 0;
            }
            return size;
        }

        bool MapStorage(HTHANDLE* h, size_t size)
        {
            h->Addr = MapViewOfFile(h->FileMapping, FILE_MAP_WRITE, 0, 0, size);
            if (!h->Addr) WindowsError("MapViewOfFile");
            return h->Addr != nullptr;
        }

        bool CreateMapping(HTHANDLE* h, size_t size, const wchar_t* name)
        {
            const std::uint64_t bytes = size;
            h->FileMapping = CreateFileMappingW(h->File, nullptr, PAGE_READWRITE,
                static_cast<DWORD>(bytes >> 32), static_cast<DWORD>(bytes), name);
            if (!h->FileMapping)
                return WindowsError("CreateFileMapping");
            if (name && ::GetLastError() == ERROR_ALREADY_EXISTS)
            {
                Error(nullptr, "Previous clients still hold the storage mapping");
                return false;
            }
            return MapStorage(h, size);
        }

        bool PublishStorage(HTHANDLE* h)
        {
            h->StopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!h->StopEvent)
                return WindowsError("CreateEvent (stop)");
            h->Ready = CreateEventW(nullptr, TRUE, TRUE, h->ReadyName);
            if (!h->Ready)
                return WindowsError("CreateEvent (ready)");
            h->SnapThread = CreateThread(nullptr, 0, SnapshotThread, h, 0, nullptr);
            if (!h->SnapThread) WindowsError("CreateThread");
            return h->SnapThread != nullptr;
        }
    }

    HTHANDLE::HTHANDLE() : HTHANDLE(0, 0, 0, 0, "")
    {
    }

    HTHANDLE::HTHANDLE(int capacity, int interval, int maxKey, int maxPayload, const char* name)
        : Capacity(capacity), SecSnapshotInterval(interval), MaxKeyLength(maxKey),
        MaxPayloadLength(maxPayload), FileName{}, File(INVALID_HANDLE_VALUE),
        FileMapping(nullptr), Addr(nullptr), LastErrorMessage{},
        Mutex(nullptr), Ready(nullptr), SnapThread(nullptr), StopEvent(nullptr), ReadyName{}
    {
        std::snprintf(FileName, sizeof(FileName), "%s", name ? name : "");
    }

    HTHANDLE::~HTHANDLE()
    {
        StopSnapshotThread(this);
        if (StopEvent) CloseHandle(StopEvent);
        if (Ready) CloseHandle(Ready);
        if (Addr) UnmapViewOfFile(Addr);
        if (FileMapping) CloseHandle(FileMapping);
        if (File != INVALID_HANDLE_VALUE) CloseHandle(File);
        if (Mutex) CloseHandle(Mutex);
    }

    Element::Element() : Element(nullptr, 0)
    {
    }

    Element::Element(const void* key, int length) : Element(key, length, nullptr, 0)
    {
    }

    Element::Element(const void* key, int keyLength, const void* payload, int payloadLength)
        : key(key), keylength(keyLength), payload(payload), payloadlength(payloadLength)
    {
    }

    Element::Element(Element* old, const void* payload, int length)
        : Element(old->key, old->keylength, payload, length)
    {
    }

    HTHANDLE* Create(int capacity, int interval, int maxKey, int maxPayload, const char* fileName)
    {
        auto h = NewStorage(fileName, capacity, interval, maxKey, maxPayload);
        if (!h) return nullptr;
        const size_t size = StorageSize(h.get());
        if (!size)
        {
            Error(nullptr, "Invalid storage dimensions or snapshot interval");
            return nullptr;
        }
        wchar_t mappingName[128];
        if (!OpenStorageFile(h.get(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, CREATE_NEW, mappingName))
            return nullptr;
        Lock lock(h.get(), true);
        if (!lock.acquired()) return nullptr;
        if (!CreateMapping(h.get(), size, nullptr)) return nullptr;

        HTHeader header{ capacity, interval, maxKey, maxPayload, {}, 0 };
        std::memcpy(header.name, h->FileName, std::strlen(h->FileName) + 1);
        std::memcpy(h->Addr, &header, sizeof(header));
        std::memset(Body(h.get()), 0, size - sizeof(header));
        return h.release();
    }

    HTHANDLE* Start(const char* fileName)
    {
        auto h = NewStorage(fileName);
        wchar_t mappingName[128];
        if (!h || !OpenStorageFile(h.get(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, OPEN_EXISTING, mappingName))
            return nullptr;
        Lock lock(h.get(), true);
        if (!lock.acquired()) return nullptr;
        const size_t size = ReadHeader(h.get());
        if (!size || !CreateMapping(h.get(), size, mappingName) || !PublishStorage(h.get()))
            return nullptr;
        return h.release();
    }

    HTHANDLE* Open(const char* fileName)
    {
        auto h = NewStorage(fileName);
        wchar_t mappingName[128];
        if (!h || !OpenStorageFile(h.get(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING, mappingName))
            return nullptr;
        Lock lock(h.get(), true);
        if (!lock.acquired()) return nullptr;
        if (!OwnerIsRunning(h.get()))
        {
            Error(nullptr, "Storage is not running");
            return nullptr;
        }
        const size_t size = ReadHeader(h.get());
        if (!size) return nullptr;
        h->FileMapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, mappingName);
        if (!h->FileMapping)
        {
            WindowsError("OpenFileMapping");
            return nullptr;
        }
        if (!MapStorage(h.get(), size)) return nullptr;
        CloseHandle(h->File);
        h->File = INVALID_HANDLE_VALUE;
        return h.release();
    }

    BOOL IsRunning(HTHANDLE* h)
    {
        if (!h) return FALSE;
        Lock lock(h);
        return lock.acquired() && OwnerIsRunning(h);
    }

    BOOL Snap(HTHANDLE* h)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock.acquired()) return FALSE;
        if (h->File == INVALID_HANDLE_VALUE)
        {
            Error(h, "Only the owner can save a snapshot");
            return FALSE;
        }
        if (Snapshot(h)) return TRUE;
        Error(h, "Could not flush the storage file");
        return FALSE;
    }

    BOOL Close(HTHANDLE* h)
    {
        if (!h) return FALSE;
        StopSnapshotThread(h);

        bool saved = true;
        if (h->File != INVALID_HANDLE_VALUE)
        {
            Lock lock(h);
            if (lock.acquired() && h->Ready)
            {
                CloseHandle(h->Ready);
                h->Ready = nullptr;
            }
            saved = lock.acquired() && Snapshot(h);
        }
        delete h;
        if (!saved) Error(nullptr, "Could not save final snapshot");
        return saved;
    }

    BOOL Insert(HTHANDLE* h, const Element* element)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock.acquired() || !RequireRunning(h)) return FALSE;
        if (!ValidKey(h, element) || !ValidPayload(h, element->payload, element->payloadlength))
        {
            Error(h, "Invalid key or payload");
            return FALSE;
        }

        unsigned char* available = nullptr;
        if (Find(h, element, &available))
        {
            Error(h, "Key already exists");
            return FALSE;
        }
        if (!available)
        {
            Error(h, "Storage full");
            return FALSE;
        }

        std::memcpy(available, element->key, element->keylength);
        WritePayload(h, available, element->payload, element->payloadlength);
        std::memcpy(KeyLengthAddress(h, available), &element->keylength, sizeof(int));
        return TRUE;
    }

    BOOL Delete(HTHANDLE* h, const Element* element)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock.acquired() || !RequireRunning(h)) return FALSE;
        unsigned char* elementBytes = ValidKey(h, element) ? Find(h, element) : nullptr;
        if (!elementBytes)
        {
            Error(h, "Key not found or invalid");
            return FALSE;
        }

        const int deleted = -1;
        std::memcpy(KeyLengthAddress(h, elementBytes), &deleted, sizeof(deleted));
        return TRUE;
    }

    Element* Get(HTHANDLE* h, const Element* element)
    {
        if (!h) return nullptr;
        Lock lock(h);
        if (!lock.acquired() || !RequireRunning(h)) return nullptr;
        unsigned char* elementBytes = ValidKey(h, element) ? Find(h, element) : nullptr;
        if (!elementBytes)
        {
            Error(h, "Key not found or invalid");
            return nullptr;
        }

        const int length = ReadLength(KeyLengthAddress(h, elementBytes) + sizeof(int));
        if (length <= 0 || length > h->MaxPayloadLength)
        {
            Error(h, "Invalid stored payload length");
            return nullptr;
        }

        Element* result = new (std::nothrow) Element();
        void* key = std::malloc(element->keylength);
        void* payload = std::malloc(length);
        if (!result || !key || !payload)
        {
            delete result;
            std::free(key);
            std::free(payload);
            Error(h, "Out of memory");
            return nullptr;
        }

        std::memcpy(key, elementBytes, element->keylength);
        std::memcpy(payload, elementBytes + h->MaxKeyLength, length);
        *result = Element(key, element->keylength, payload, length);
        return result;
    }

    void FreeElement(Element* element)
    {
        if (!element) return;
        std::free(const_cast<void*>(element->key));
        std::free(const_cast<void*>(element->payload));
        delete element;
    }

    BOOL Update(HTHANDLE* h, const Element* element, const void* payload, int length)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock.acquired() || !RequireRunning(h)) return FALSE;
        unsigned char* elementBytes = ValidKey(h, element) ? Find(h, element) : nullptr;
        if (!elementBytes || !ValidPayload(h, payload, length))
        {
            Error(h, "Key not found or invalid payload");
            return FALSE;
        }

        WritePayload(h, elementBytes, payload, length);
        return TRUE;
    }

    BOOL Increment32(HTHANDLE* h, const Element* key,
        std::uint32_t* previous, std::uint32_t* current)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock.acquired() || !RequireRunning(h)) return FALSE;
        unsigned char* elementBytes = ValidKey(h, key) ? Find(h, key) : nullptr;
        const int valueSize = sizeof(std::uint32_t);
        if (!elementBytes || !previous || !current || h->MaxPayloadLength < valueSize ||
            ReadLength(KeyLengthAddress(h, elementBytes) + sizeof(int)) != valueSize)
        {
            Error(h, "Key not found or payload is not a 32-bit value");
            return FALSE;
        }

        std::uint32_t oldValue;
        std::memcpy(&oldValue, elementBytes + h->MaxKeyLength, valueSize);
        const std::uint32_t newValue = oldValue + 1;
        WritePayload(h, elementBytes, &newValue, valueSize);
        *previous = oldValue;
        *current = newValue;
        return TRUE;
    }

    char* GetLastError(HTHANDLE* h)
    {
        char* message = h ? h->LastErrorMessage : lastOpenError;
        return *message ? message : nullptr;
    }

    void print(const Element* element)
    {
        if (!element)
        {
            printf("Element: NULL\n");
            return;
        }

        printf("Element: key=");
        if (element->key && element->keylength > 0)
        {
            for (int i = 0; i < element->keylength; i++)
            {
                printf("%c", ((char*)element->key)[i]);
            }
        }
        else
        {
            printf("(null)");
        }

        printf(", keylength=%d", element->keylength);

        if (element->payload && element->payloadlength > 0)
        {
            printf(", payload=");
            for (int i = 0; i < element->payloadlength; i++)
            {
                printf("%c", ((char*)element->payload)[i]);
            }
            printf(", payloadlength=%d", element->payloadlength);
        }
        else
        {
            printf(", payload=(null), payloadlength=0");
        }
        printf("\n");
    }
}
