#include "StorageConsole.h"
#include <conio.h>

int main(int argc, char* argv[])
{
    if (argc != 2)
    {
        std::fputs("Usage: OS11_START filename\n", stderr);
        return 2;
    }

    HT::HTHANDLE* storage = HT::Start(argv[1]);
    if (!storage) return ReportError();
    PrintStorage("Start", storage);
    std::puts("Press any key to save and stop.");

    DWORD mode;
    if (GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode))
        _getch();
    else
        std::getchar();

    if (!HT::Close(storage)) return ReportError();
    std::puts("HT-Storage stopped; final snapshot saved.");
    return 0;
}
