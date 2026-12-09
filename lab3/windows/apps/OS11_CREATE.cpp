#include "StorageConsole.h"
#include <charconv>
#include <cstring>

int main(int argc, char* argv[])
{
    if (argc != 6)
    {
        std::fputs("Usage: OS11_CREATE filename snapshotinterval capacity maxkeylength maxdatalength\n",
                   stderr);
        return 2;
    }

    int values[4]{};
    for (int i = 0; i < 4; ++i)
    {
        const char* first = argv[i + 2];
        const char* last = first + std::strlen(first);
        const auto result = std::from_chars(first, last, values[i]);
        if (result.ec != std::errc{} || result.ptr != last || values[i] <= 0)
        {
            std::fprintf(stderr, "Expected a positive integer, got: %s\n", first);
            return 2;
        }
    }

    auto* storage = HT::Create(values[1], values[0], values[2], values[3], argv[1]);
    if (!storage) return ReportError();
    if (!HT::Close(storage)) return ReportError();

    HT::HTHANDLE info(values[1], values[0], values[2], values[3], argv[1]);
    PrintStorage("Created", &info);
    return 0;
}
