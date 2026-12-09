#pragma once

#include "HT.h"
#include <cstdio>

inline int ReportError(HT::HTHANDLE* storage = nullptr)
{
    const char* message = HT::GetLastError(storage);
    std::fprintf(stderr, "%s\n", message ? message : "Storage operation failed");
    return 1;
}

inline void PrintStorage(const char* action, const HT::HTHANDLE* storage)
{
    std::printf("HT-Storage %s filename=%s, snapshotinterval=%d\n"
                "capacity=%d, maxkeylength=%d, maxdatalength=%d\n",
                action, storage->FileName, storage->SecSnapshotInterval, storage->Capacity,
                storage->MaxKeyLength, storage->MaxPayloadLength);
    std::fflush(stdout);
}
