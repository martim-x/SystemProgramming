#include "HT.h"
#include <cstdio>
#include <cstdlib>

int main(int argc, char* argv[])
{
    if (argc != 2) {
        puts("Usage: OS11_02 filename");
        return 1;
    }
    HT::HTHANDLE* h = HT::Open(argv[1]);
    if (!h) {
        puts("Storage is not running");
        return 1;
    }
    srand(GetCurrentProcessId());

    while (HT::IsRunning(h)) {
        int key = rand() % 50;
        int value = 0;
        HT::Element e{ &key, sizeof(key), &value, sizeof(value) };
        printf("INSERT key=%d: %s\n", key, HT::Insert(h, &e) ? "OK" : "fail");
        Sleep(1000);
    }
    HT::Close(h);
}
