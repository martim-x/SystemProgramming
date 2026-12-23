#include "HT.h"
#include <cstdio>
#include <cstdlib>

int main(int argc, char* argv[])
{
    if (argc != 6) {
        puts("Usage: OS11_CREATE filename snapshotinterval capacity maxkeylength maxdatalength");
        return 1;
    }
    int interval = atoi(argv[2]);
    int capacity = atoi(argv[3]);
    int max_key = atoi(argv[4]);
    int max_data = atoi(argv[5]);

    if (interval <= 0 || capacity <= 0 || max_key <= 0 || max_data <= 0) {
        puts("Parameters must be positive numbers");
        return 1;
    }

    HT::HTHANDLE* h = HT::Create(capacity, interval, max_key, max_data, argv[1]);
    if (!h || !HT::Close(h)) {
        printf("Create failed, error %lu\n", GetLastError());
        return 1;
    }
    printf("HT-Storage Created filename=%s, snapshotinterval=%d\n"
        "capacity=%d, maxkeylength=%d, maxdatalength=%d\n",
        argv[1], interval, capacity, max_key, max_data);
}
