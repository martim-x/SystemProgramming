#include "HT.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <limits>
#include <memory>
#include <new>

namespace HT
{
    namespace
    {
        struct DiskHeader
        {
            int capacity;
            int interval;
            int maxKey;
            int maxPayload;
            char name[512];
            std::int64_t lastSnapshot;
        };

        static_assert(sizeof(DiskHeader) == 536);
        static_assert(sizeof(int) == 4);

        thread_local char lastOpenError[512] = {};

        void Error(const HTHANDLE* h, const char* message)
        {
            char* destination = h ? const_cast<HTHANDLE*>(h)->LastErrorMessage : lastOpenError;
            std::snprintf(destination, 512, "%s", message);
        }

        void WindowsError(const char* operation)
        {
            std::snprintf(lastOpenError, sizeof(lastOpenError), "%s failed (Win32 %lu)",
                          operation, static_cast<unsigned long>(::GetLastError()));
        }

        class Lock
        {
        public:
            explicit Lock(const HTHANDLE* h) : mutex(h->Mutex),
                status(WaitForSingleObject(mutex, INFINITE))
            {
                if (!*this)
                    Error(h, "Could not acquire the storage mutex");
            }

            ~Lock()
            {
                if (*this)
                    ReleaseMutex(mutex);
            }

            explicit operator bool() const
            {
                return status == WAIT_OBJECT_0 || status == WAIT_ABANDONED;
            }

            Lock(const Lock&) = delete;
            Lock& operator=(const Lock&) = delete;

        private:
            HANDLE mutex;
            DWORD status;
        };

        size_t SlotSize(const HTHANDLE* h)
        {
            return static_cast<size_t>(h->MaxKeyLength) + h->MaxPayloadLength + 2 * sizeof(int);
        }

        size_t StorageSize(const HTHANDLE* h)
        {
            if (h->Capacity <= 0 || h->SecSnapshotInterval <= 0 ||
                h->SecSnapshotInterval > 4294967 || h->MaxKeyLength <= 0 || h->MaxPayloadLength <= 0)
                return 0;

            const size_t slot = SlotSize(h);
            if (static_cast<size_t>(h->Capacity) >
                ((std::numeric_limits<size_t>::max)() - sizeof(DiskHeader)) / slot)
                return 0;
            return sizeof(DiskHeader) + slot * h->Capacity;
        }

        char* Slot(const HTHANDLE* h, int index)
        {
            return static_cast<char*>(h->Addr) + sizeof(DiskHeader) + SlotSize(h) * index;
        }

        char* KeyLengthAddress(const HTHANDLE* h, char* slot)
        {
            return slot + static_cast<size_t>(h->MaxKeyLength) + h->MaxPayloadLength;
        }

        int ReadLength(const char* address)
        {
            int length;
            std::memcpy(&length, address, sizeof(length));
            return length;
        }

        int HashFunction(const void* key, int keylength, int capacity)
        {
            const auto* bytes = static_cast<const unsigned char*>(key);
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

        char* Find(const HTHANDLE* h, const Element* key, char** available = nullptr)
        {
            int index = HashFunction(key->key, key->keylength, h->Capacity);
            for (int i = 0; i < h->Capacity; ++i)
            {
                char* slot = Slot(h, index);
                const int length = ReadLength(KeyLengthAddress(h, slot));
                if (length <= 0 && available && !*available)
                    *available = slot;
                if (length == 0)
                    break;
                if (length == key->keylength && std::memcmp(slot, key->key, length) == 0)
                    return slot;
                index = (index + 1) % h->Capacity;
            }
            return nullptr;
        }

        void WritePayload(const HTHANDLE* h, char* slot, const void* payload, int length)
        {
            std::memcpy(slot + h->MaxKeyLength, payload, length);
            std::memcpy(KeyLengthAddress(h, slot) + sizeof(int), &length, sizeof(length));
        }

        bool Running(const HTHANDLE* h)
        {
            if (h->File != INVALID_HANDLE_VALUE)
                return true;

            HANDLE ready = OpenEventW(SYNCHRONIZE, FALSE, h->ReadyName);
            if (!ready)
                return false;
            CloseHandle(ready);
            return true;
        }

        bool RequireRunning(const HTHANDLE* h)
        {
            if (Running(h))
                return true;
            Error(h, "Storage is not running");
            return false;
        }

        bool Snapshot(HTHANDLE* h)
        {
            auto* header = static_cast<DiskHeader*>(h->Addr);
            const auto previous = header->lastSnapshot;
            const auto now = std::time(nullptr);
            header->lastSnapshot = now;
            if (!FlushViewOfFile(h->Addr, 0) || !FlushFileBuffers(h->File))
            {
                header->lastSnapshot = previous;
                return false;
            }
            h->lastsnaptime = now;
            ++h->snapshotsmade;
            return true;
        }

        DWORD WINAPI SnapshotThread(LPVOID parameter)
        {
            auto* h = static_cast<HTHANDLE*>(parameter);
            const DWORD interval = static_cast<DWORD>(h->SecSnapshotInterval) * 1000;
            while (WaitForSingleObject(h->StopEvent, interval) == WAIT_TIMEOUT)
            {
                Lock lock(h);
                if (lock && !Snapshot(h))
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

        enum class Mode { Create, Start, Connect };

        HTHANDLE* OpenStorage(const char* fileName, Mode mode, int capacity = 0,
                              int interval = 0, int maxKey = 0, int maxPayload = 0)
        {
            lastOpenError[0] = '\0';
            if (!fileName || !*fileName || std::strlen(fileName) >= 512)
            {
                Error(nullptr, "Invalid storage filename");
                return nullptr;
            }

            auto h = std::unique_ptr<HTHANDLE>(
                new (std::nothrow) HTHANDLE(capacity, interval, maxKey, maxPayload, fileName));
            if (!h)
            {
                Error(nullptr, "Out of memory");
                return nullptr;
            }

            if (mode == Mode::Create && !StorageSize(h.get()))
            {
                Error(nullptr, "Invalid storage dimensions or snapshot interval");
                return nullptr;
            }

            const bool client = mode == Mode::Connect;
            const DWORD access = client ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE;
            const DWORD sharing = client ? FILE_SHARE_READ | FILE_SHARE_WRITE : FILE_SHARE_READ;
            h->File = CreateFileA(fileName, access, sharing, nullptr,
                                  mode == Mode::Create ? CREATE_NEW : OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h->File == INVALID_HANDLE_VALUE)
            {
                WindowsError("CreateFile");
                return nullptr;
            }

            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(h->File, &info))
            {
                WindowsError("GetFileInformationByHandle");
                return nullptr;
            }

            wchar_t mutexName[128], mappingName[128];
            std::swprintf(mutexName, 128, L"Local\\OS11_%08lX_%08lX_%08lX_mutex",
                          info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow);
            std::swprintf(mappingName, 128, L"Local\\OS11_%08lX_%08lX_%08lX_mapping",
                          info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow);
            std::swprintf(h->ReadyName, 128, L"Local\\OS11_%08lX_%08lX_%08lX_ready",
                          info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow);

            h->Mutex = CreateMutexW(nullptr, FALSE, mutexName);
            if (!h->Mutex)
            {
                WindowsError("CreateMutex");
                return nullptr;
            }

            Lock lock(h.get());
            if (!lock)
            {
                Error(nullptr, h->LastErrorMessage);
                return nullptr;
            }

            DiskHeader header{};
            if (mode != Mode::Create)
            {
                DWORD bytesRead = 0;
                if (!ReadFile(h->File, &header, sizeof(header), &bytesRead, nullptr) ||
                    bytesRead != sizeof(header))
                {
                    Error(nullptr, "Cannot read storage header");
                    return nullptr;
                }
                h->Capacity = header.capacity;
                h->SecSnapshotInterval = header.interval;
                h->MaxKeyLength = header.maxKey;
                h->MaxPayloadLength = header.maxPayload;
                h->lastsnaptime = header.lastSnapshot;
            }

            const auto size = StorageSize(h.get());
            const auto fileSize = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32)
                                  | info.nFileSizeLow;
            if (!size || (mode != Mode::Create && fileSize != size))
            {
                Error(nullptr, "Invalid storage size or header");
                return nullptr;
            }

            if (client)
            {
                if (!RequireRunning(h.get()))
                {
                    Error(nullptr, h->LastErrorMessage);
                    return nullptr;
                }
                h->FileMapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, mappingName);
            }
            else
            {
                const auto mappingSize = static_cast<std::uint64_t>(size);
                h->FileMapping = CreateFileMappingW(
                    h->File, nullptr, PAGE_READWRITE, static_cast<DWORD>(mappingSize >> 32),
                    static_cast<DWORD>(mappingSize), mode == Mode::Start ? mappingName : nullptr);
                if (mode == Mode::Start && h->FileMapping && ::GetLastError() == ERROR_ALREADY_EXISTS)
                {
                    Error(nullptr, "Previous clients still hold the storage mapping");
                    return nullptr;
                }
            }

            if (!h->FileMapping)
            {
                WindowsError(client ? "OpenFileMapping" : "CreateFileMapping");
                return nullptr;
            }
            h->Addr = MapViewOfFile(h->FileMapping, FILE_MAP_WRITE, 0, 0, size);
            if (!h->Addr)
            {
                WindowsError("MapViewOfFile");
                return nullptr;
            }

            if (mode == Mode::Create)
            {
                header = { capacity, interval, maxKey, maxPayload, {}, 0 };
                std::memcpy(header.name, fileName, std::strlen(fileName) + 1);
                std::memcpy(h->Addr, &header, sizeof(header));
                std::memset(static_cast<char*>(h->Addr) + sizeof(header), 0, size - sizeof(header));
            }

            if (client)
            {
                CloseHandle(h->File);
                h->File = INVALID_HANDLE_VALUE;
            }

            if (mode == Mode::Start)
            {
                h->StopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                if (!h->StopEvent)
                {
                    WindowsError("CreateEvent (stop)");
                    return nullptr;
                }
                h->Ready = CreateEventW(nullptr, TRUE, TRUE, h->ReadyName);
                if (!h->Ready)
                {
                    WindowsError("CreateEvent (ready)");
                    return nullptr;
                }
                h->SnapThread = CreateThread(nullptr, 0, SnapshotThread, h.get(), 0, nullptr);
                if (!h->SnapThread)
                {
                    WindowsError("CreateThread");
                    return nullptr;
                }
            }
            return h.release();
        }
    }

    HTHANDLE::HTHANDLE() : HTHANDLE(0, 0, 0, 0, "")
    {}

    HTHANDLE::HTHANDLE(int capacity, int interval, int maxKey, int maxPayload, const char* name)
        : Capacity(capacity), SecSnapshotInterval(interval), MaxKeyLength(maxKey),
          MaxPayloadLength(maxPayload), FileName{}, File(INVALID_HANDLE_VALUE),
          FileMapping(nullptr), Addr(nullptr), LastErrorMessage{}, lastsnaptime(0),
          Mutex(nullptr), Ready(nullptr), SnapThread(nullptr), StopEvent(nullptr),
          snapshotsmade(0), ReadyName{}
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
    {}

    Element::Element(const void* key, int length) : Element(key, length, nullptr, 0)
    {}

    Element::Element(const void* key, int keyLength, const void* payload, int payloadLength)
        : key(key), keylength(keyLength), payload(payload), payloadlength(payloadLength)
    {}

    Element::Element(Element* old, const void* payload, int length)
        : Element(old->key, old->keylength, payload, length)
    {}

    HTHANDLE* Create(int capacity, int interval, int maxKey, int maxPayload, const char* fileName)
    {
        return OpenStorage(fileName, Mode::Create, capacity, interval, maxKey, maxPayload);
    }

    HTHANDLE* Start(const char* fileName)
    {
        return OpenStorage(fileName, Mode::Start);
    }

    HTHANDLE* Open(const char* fileName)
    {
        return OpenStorage(fileName, Mode::Connect);
    }

    BOOL IsRunning(const HTHANDLE* h)
    {
        if (!h) return FALSE;
        Lock lock(h);
        return lock && Running(h);
    }

    BOOL Snap(const HTHANDLE* h)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock) return FALSE;
        if (h->File == INVALID_HANDLE_VALUE)
        {
            Error(h, "Only the owner can save a snapshot");
            return FALSE;
        }
        if (Snapshot(const_cast<HTHANDLE*>(h))) return TRUE;
        Error(h, "Could not flush the storage file");
        return FALSE;
    }

    BOOL Close(const HTHANDLE* h)
    {
        if (!h) return FALSE;
        auto* owner = const_cast<HTHANDLE*>(h);
        StopSnapshotThread(owner);

        bool saved = true;
        if (owner->File != INVALID_HANDLE_VALUE)
        {
            Lock lock(owner);
            if (lock && owner->Ready)
            {
                CloseHandle(owner->Ready);
                owner->Ready = nullptr;
            }
            saved = lock && Snapshot(owner);
        }
        delete owner;
        if (!saved) Error(nullptr, "Could not save final snapshot");
        return saved;
    }

    BOOL Insert(const HTHANDLE* h, const Element* element)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock || !RequireRunning(h)) return FALSE;
        if (!ValidKey(h, element) || !ValidPayload(h, element->payload, element->payloadlength))
        {
            Error(h, "Invalid key or payload");
            return FALSE;
        }

        char* available = nullptr;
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

    BOOL Delete(const HTHANDLE* h, const Element* element)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock || !RequireRunning(h)) return FALSE;
        char* slot = ValidKey(h, element) ? Find(h, element) : nullptr;
        if (!slot)
        {
            Error(h, "Key not found or invalid");
            return FALSE;
        }

        const int deleted = -1;
        std::memcpy(KeyLengthAddress(h, slot), &deleted, sizeof(deleted));
        return TRUE;
    }

    Element* Get(const HTHANDLE* h, const Element* element)
    {
        if (!h) return nullptr;
        Lock lock(h);
        if (!lock || !RequireRunning(h)) return nullptr;
        char* slot = ValidKey(h, element) ? Find(h, element) : nullptr;
        if (!slot)
        {
            Error(h, "Key not found or invalid");
            return nullptr;
        }

        const int length = ReadLength(KeyLengthAddress(h, slot) + sizeof(int));
        if (length <= 0 || length > h->MaxPayloadLength)
        {
            Error(h, "Invalid stored payload length");
            return nullptr;
        }

        auto* result = new (std::nothrow) Element();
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

        std::memcpy(key, slot, element->keylength);
        std::memcpy(payload, slot + h->MaxKeyLength, length);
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

    BOOL Update(const HTHANDLE* h, const Element* element, const void* payload, int length)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock || !RequireRunning(h)) return FALSE;
        char* slot = ValidKey(h, element) ? Find(h, element) : nullptr;
        if (!slot || !ValidPayload(h, payload, length))
        {
            Error(h, "Key not found or invalid payload");
            return FALSE;
        }

        WritePayload(h, slot, payload, length);
        return TRUE;
    }

    BOOL Increment32(const HTHANDLE* h, const Element* element,
                     std::uint32_t* previous, std::uint32_t* current)
    {
        if (!h) return FALSE;
        Lock lock(h);
        if (!lock || !RequireRunning(h)) return FALSE;
        char* slot = ValidKey(h, element) ? Find(h, element) : nullptr;
        if (!slot || !previous || !current || h->MaxPayloadLength < static_cast<int>(sizeof(std::uint32_t)) ||
            ReadLength(KeyLengthAddress(h, slot) + sizeof(int)) != sizeof(std::uint32_t))
        {
            Error(h, "Key not found or payload is not a 32-bit value");
            return FALSE;
        }

        std::uint32_t oldValue;
        std::memcpy(&oldValue, slot + h->MaxKeyLength, sizeof(oldValue));
        const std::uint32_t newValue = oldValue + 1;
        WritePayload(h, slot, &newValue, sizeof(newValue));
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
