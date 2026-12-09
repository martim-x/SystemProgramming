#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <cstdint>
#include <ctime>

#ifdef OS11_HTAPI_EXPORTS
#define HT_API __declspec(dllexport)
#else
#define HT_API __declspec(dllimport)
#endif

namespace HT
{
	struct HT_API HTHANDLE
	{
		HTHANDLE();
		HTHANDLE(int Capacity, int SecSnapshotInterval, int MaxKeyLength, int MaxPayloadLength, const char FileName[512]);
		int Capacity;
		int SecSnapshotInterval;
		int MaxKeyLength;
		int MaxPayloadLength;
		char FileName[512];
		HANDLE File;
		HANDLE FileMapping;
		LPVOID Addr;
		char LastErrorMessage[512];
		time_t lastsnaptime;
		HANDLE Mutex;
		HANDLE Ready;
		HANDLE SnapThread;
		HANDLE StopEvent;
		int snapshotsmade;
		wchar_t ReadyName[128];
		~HTHANDLE();
		HTHANDLE(const HTHANDLE&) = delete;
		HTHANDLE& operator=(const HTHANDLE&) = delete;
	};

	struct HT_API Element
	{
		Element();
		Element(const void* key, int keylength);
		Element(const void* key, int keylength, const void* payload, int  payloadlength);
		Element(Element* oldelement, const void* newpayload, int  newpayloadlength);
		const void* key;
		int keylength;
		const void* payload;
		int payloadlength;
	};

	HT_API HTHANDLE* Create(int capacity, int interval, int maxKey, int maxPayload, const char* fileName);
	HT_API HTHANDLE* Start(const char* fileName);
	HT_API HTHANDLE* Open(const char* fileName);
	HT_API BOOL Close(HTHANDLE* storage);
	HT_API BOOL Snap(HTHANDLE* storage);
	HT_API BOOL IsRunning(HTHANDLE* storage);

	HT_API BOOL Insert(HTHANDLE* storage, const Element* element);
	HT_API BOOL Delete(HTHANDLE* storage, const Element* key);
	HT_API Element* Get(HTHANDLE* storage, const Element* key);
	HT_API BOOL Update(HTHANDLE* storage, const Element* key, const void* payload, int length);
	HT_API BOOL Increment32(HTHANDLE* storage, const Element* key,
	                       std::uint32_t* previous, std::uint32_t* current);
	HT_API void FreeElement(Element* element);

	HT_API char* GetLastError(HTHANDLE* storage);
	HT_API void print(const Element* element);
}
