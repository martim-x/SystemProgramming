#include "HT.h"
#include <cstdio>
#include <cstring>

// Файл: Header, затем capacity слотов. Слот: Slot, ключ, значение.
namespace {
    struct Header { int capacity, interval, max_key, max_payload; };
    struct Slot { int key_lenght, payload_lenght; }; // key_lenght: 0 - пусто, -1 - удалён

    // Имя объекта ядра из имени файла ('\' в имени объекта запрещён)
    void Name(char* out, const char* file, const char* suffix) {
        char path[512];
        strcpy_s(path, file);
        for (char* p = path; *p; ++p)
            if (*p == '\\') *p = '/';
        sprintf_s(out, 600, "Local\\%s_%s", path, suffix);
    }

    int SlotSize(HT::HTHANDLE* h) {
        return sizeof(Slot) + h->max_key_lenght + h->max_payload_lenght;
    }

    Slot* SlotAt(HT::HTHANDLE* h, int i) {
        return (Slot*)(h->addr + sizeof(Header) + (size_t)i * SlotSize(h));
    }

    char* Key(Slot* s) { return (char*)(s + 1); }
    char* Payload(HT::HTHANDLE* h, Slot* s) { return Key(s) + h->max_key_lenght; }

    int Hash(HT::HTHANDLE* h, HT::Element* e) {
        unsigned hash = 5381;
        for (int i = 0; i < e->key_lenght; ++i)
            hash = hash * 33 + ((unsigned char*)e->key)[i];
        return hash % h->capacity;
    }

    Slot* Find(HT::HTHANDLE* h, HT::Element* e) {
        int start = Hash(h, e);
        for (int i = 0; i < h->capacity; ++i) {
            Slot* s = SlotAt(h, (start + i) % h->capacity);
            if (s->key_lenght == 0) break;
            if (s->key_lenght == e->key_lenght && memcmp(Key(s), e->key, e->key_lenght) == 0)
                return s;
        }
        return nullptr;
    }

    void Lock(HT::HTHANDLE* h) { WaitForSingleObject(h->mutex, INFINITE); }
    void Unlock(HT::HTHANDLE* h) { ReleaseMutex(h->mutex); }

    HT::HTHANDLE* NewHandle(const char* file_name) {
        HT::HTHANDLE* h = new HT::HTHANDLE{};
        strcpy_s(h->file_name, file_name);
        char name[600];
        Name(name, file_name, "mutex");
        h->mutex = CreateMutexA(nullptr, FALSE, name);
        return h;
    }

    bool Map(HT::HTHANDLE* h) {
        h->addr = (char*)MapViewOfFile(h->file_mapping, FILE_MAP_WRITE, 0, 0, 0);
        return h->addr != nullptr;
    }

    void ReadHeader(HT::HTHANDLE* h) {
        Header* header = (Header*)h->addr;
        h->capacity = header->capacity;
        h->sec_snapshot_interval = header->interval;
        h->max_key_lenght = header->max_key;
        h->max_payload_lenght = header->max_payload;
    }

    DWORD WINAPI SnapThread(LPVOID p) {
        HT::HTHANDLE* h = (HT::HTHANDLE*)p;
        while (WaitForSingleObject(h->stop_event, h->sec_snapshot_interval * 1000) == WAIT_TIMEOUT)
            HT::Snap(h);
        return 0;
    }
}

namespace HT {
    HTHANDLE* Create(int capacity, int snapshot_interval, int max_key_lenght, int max_payload_lenght, const char* file_name) {
        HANDLE file = CreateFileA(file_name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return nullptr;

        HTHANDLE* h = NewHandle(file_name);
        h->file = file;
        h->capacity = capacity;
        h->max_key_lenght = max_key_lenght;
        h->max_payload_lenght = max_payload_lenght;

        DWORD size = sizeof(Header) + capacity * SlotSize(h);
        h->file_mapping = CreateFileMappingA(file, nullptr, PAGE_READWRITE, 0, size, nullptr);
        if (!h->file_mapping || !Map(h)) return nullptr;

        memset(h->addr, 0, size);
        *(Header*)h->addr = { capacity, snapshot_interval, max_key_lenght, max_payload_lenght };
        ReadHeader(h);
        return h;
    }

    HTHANDLE* Start(const char* file_name) {
        HANDLE file = CreateFileA(file_name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return nullptr;

        HTHANDLE* h = NewHandle(file_name);
        h->file = file;
        char name[600];
        Name(name, file_name, "mapping");
        h->file_mapping = CreateFileMappingA(file, nullptr, PAGE_READWRITE, 0, 0, name);
        if (!h->file_mapping || !Map(h)) return nullptr;
        ReadHeader(h);

        Name(name, file_name, "ready");
        h->ready = CreateEventA(nullptr, TRUE, TRUE, name);
        h->stop_event = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        h->snap_thread = CreateThread(nullptr, 0, SnapThread, h, 0, nullptr);
        return h;
    }

    HTHANDLE* Open(const char* file_name) {
        HTHANDLE* h = NewHandle(file_name);
        char name[600];
        Name(name, file_name, "mapping");
        h->file_mapping = OpenFileMappingA(FILE_MAP_WRITE, FALSE, name);
        if (!IsRunning(h) || !h->file_mapping || !Map(h)) return nullptr;
        ReadHeader(h);
        return h;
    }

    // Событие ready существует, только пока работает владелец
    bool IsRunning(HTHANDLE* h) {
        char name[600];
        Name(name, h->file_name, "ready");
        HANDLE ready = OpenEventA(SYNCHRONIZE, FALSE, name);
        if (!ready) return false;
        CloseHandle(ready);
        return true;
    }

    bool Snap(HTHANDLE* h) {
        Lock(h);
        bool ok = FlushViewOfFile(h->addr, 0) && FlushFileBuffers(h->file);
        Unlock(h);
        return ok;
    }

    bool Close(HTHANDLE* h) {
        if (h->snap_thread) {
            SetEvent(h->stop_event);
            WaitForSingleObject(h->snap_thread, INFINITE);
            CloseHandle(h->snap_thread);
            CloseHandle(h->stop_event);
            CloseHandle(h->ready);
        }
        bool ok = !h->file || Snap(h); // файл есть только у владельца
        UnmapViewOfFile(h->addr);
        CloseHandle(h->file_mapping);
        if (h->file) CloseHandle(h->file);
        CloseHandle(h->mutex);
        delete h;
        return ok;
    }

    bool Insert(HTHANDLE* h, Element* e) {
        if (e->key_lenght > h->max_key_lenght || e->payload_lenght > h->max_payload_lenght) return false;
        bool ok = false;
        Lock(h);
        if (!Find(h, e)) {
            int start = Hash(h, e);
            for (int i = 0; i < h->capacity && !ok; ++i) {
                Slot* s = SlotAt(h, (start + i) % h->capacity);
                if (s->key_lenght > 0) continue;
                memcpy(Key(s), e->key, e->key_lenght);
                memcpy(Payload(h, s), e->payload, e->payload_lenght);
                *s = { e->key_lenght, e->payload_lenght };
                ok = true;
            }
        }
        Unlock(h);
        return ok;
    }

    bool Delete(HTHANDLE* h, Element* e) {
        Lock(h);
        Slot* s = Find(h, e);
        if (s) s->key_lenght = -1;
        Unlock(h);
        return s != nullptr;
    }

    bool Get(HTHANDLE* h, Element* e) {
        Lock(h);
        Slot* s = Find(h, e);
        if (s) {
            e->payload_lenght = s->payload_lenght;
            memcpy(e->payload, Payload(h, s), s->payload_lenght);
        }
        Unlock(h);
        return s != nullptr;
    }

    bool Update(HTHANDLE* h, Element* e) {
        if (e->payload_lenght > h->max_payload_lenght) return false;
        Lock(h);
        Slot* s = Find(h, e);
        if (s) {
            s->payload_lenght = e->payload_lenght;
            memcpy(Payload(h, s), e->payload, e->payload_lenght);
        }
        Unlock(h);
        return s != nullptr;
    }
}
