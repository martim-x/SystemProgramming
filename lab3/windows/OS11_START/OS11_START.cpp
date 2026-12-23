#include "HT.h"
#include <conio.h>
#include <cstdio>

int main(int argc, char* argv[])
{
    if (argc != 2) {
        puts("Usage: OS11_START filename");
        return 1;
    }
    HT::HTHANDLE* h = HT::Start(argv[1]);
    if (!h) {
        printf("Start failed, error %lu\n", GetLastError());
        return 1;
    }
    printf("HT-Storage Start filename=%s, snapshotinterval=%d\n"
           "capacity=%d, maxkeylength=%d, maxdatalength = %d\n",
           h->file_name, h->sec_snapshot_interval, h->capacity, h->max_key_lenght, h->max_payload_lenght);
    puts("Press any key to stop");
    _getch();
    HT::Close(h);
}
