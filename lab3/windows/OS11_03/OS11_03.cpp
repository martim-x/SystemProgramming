#include "HT.h"
#include <cstdio>
#include <cstdlib>

int main(int argc, char* argv[])
{
    if (argc != 2) {
        puts("Usage: OS11_03 filename");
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
        HT::Element e{ &key, sizeof(key) };
        printf("DELETE key=%d: %s\n", key, HT::Delete(h, &e) ? "OK" : "not found");
        Sleep(1000);
    }
    HT::Close(h);
}
