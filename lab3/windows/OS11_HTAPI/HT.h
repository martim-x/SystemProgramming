#pragma once
#include <Windows.h>

#ifdef OS11_HTAPI_EXPORTS
#define HT_API __declspec(dllexport)
#else
#define HT_API __declspec(dllimport)
#endif

namespace HT {
	struct HTHANDLE {
		int capacity;
		int sec_snapshot_interval;
		int max_key_lenght;
		int max_payload_lenght;
		char file_name[512];
		char* addr;
		HANDLE file;
		HANDLE file_mapping;
		HANDLE mutex;
		HANDLE ready;
		HANDLE snap_thread;
		HANDLE stop_event;
	};

	struct Element {
		void* key;
		int key_lenght;
		void* payload;
		int payload_lenght;
	};

	HT_API HTHANDLE* Create(int capacity, int snapshot_interval, int max_key_lenght, int max_payload_lenght, const char* file_name);
	HT_API HTHANDLE* Start(const char* file_name);
	HT_API HTHANDLE* Open(const char* file_name);
	HT_API bool IsRunning(HTHANDLE* h);
	HT_API bool Close(HTHANDLE* h);
	HT_API bool Snap(HTHANDLE* h);
	HT_API bool Insert(HTHANDLE* h, Element* element);
	HT_API bool Delete(HTHANDLE* h, Element* element);
	HT_API bool Get(HTHANDLE* h, Element* element);
	HT_API bool Update(HTHANDLE* h, Element* element);
}
