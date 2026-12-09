#include "StorageConsole.h"
#include <cstdlib>
#include <climits>

static bool ReadPositiveInt(const char* text, int& value)
{
    if (*text < '0' || *text > '9') return false;

    char* end;
    long long number = std::strtoll(text, &end, 10);
    if (*end != '\0' || number < 1 || number > INT_MAX) return false;

    value = static_cast<int>(number);
    return true;
}

int main(int argc, char* argv[])
{
    if (argc != 6)
    {
        std::fputs("Usage: OS11_CREATE filename snapshotinterval capacity maxkeylength maxdatalength\n",
                   stderr);
        return 2;
    }

    int interval, capacity, maxKey, maxData;
    if (!ReadPositiveInt(argv[2], interval) || !ReadPositiveInt(argv[3], capacity) ||
        !ReadPositiveInt(argv[4], maxKey) || !ReadPositiveInt(argv[5], maxData))
    {
        std::fputs("Storage parameters must be positive integers.\n", stderr);
        return 2;
    }

    HT::HTHANDLE* storage = HT::Create(capacity, interval, maxKey, maxData, argv[1]);
    if (!storage) return ReportError();
    if (!HT::Close(storage)) return ReportError();

    std::printf("HT-Storage Created filename=%s, snapshotinterval=%d\n"
                "capacity=%d, maxkeylength=%d, maxdatalength=%d\n",
                argv[1], interval, capacity, maxKey, maxData);
    return 0;
}
