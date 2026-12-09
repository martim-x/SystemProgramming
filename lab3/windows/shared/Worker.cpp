#include "Worker.h"
#include "StorageConsole.h"
#include <cstdlib>

namespace Worker
{
    static HANDLE stopEvent = nullptr;

    static BOOL WINAPI OnConsoleControl(DWORD control)
    {
        if (control != CTRL_C_EVENT && control != CTRL_BREAK_EVENT)
            return FALSE;
        SetEvent(stopEvent);
        return TRUE;
    }

    int Run(int argc, char* argv[], const char* name, Operation operation)
    {
        if (argc != 2)
        {
            std::fprintf(stderr, "Usage: %s filename\n", name);
            return 2;
        }

        HT::HTHANDLE* storage = HT::Open(argv[1]);
        if (!storage) return ReportError();

        stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stopEvent || !SetConsoleCtrlHandler(OnConsoleControl, TRUE))
        {
            if (stopEvent) CloseHandle(stopEvent);
            HT::Close(storage);
            std::fputs("Cannot install Ctrl+C handler\n", stderr);
            return 1;
        }

        std::srand(GetCurrentProcessId());
        std::printf("%s connected to %s (pid=%lu)\n", name, storage->FileName,
            static_cast<unsigned long>(GetCurrentProcessId()));
        std::fflush(stdout);
        while (WaitForSingleObject(stopEvent, 1000) == WAIT_TIMEOUT && HT::IsRunning(storage))
        {
            const std::uint32_t key = std::rand() % 50;
            operation(storage, key);
            std::fflush(stdout);
        }

        SetConsoleCtrlHandler(OnConsoleControl, FALSE);
        HT::Close(storage);
        std::printf("%s stopped\n", name);
        return 0;
    }

    void LogFailure(const char* action, std::uint32_t key, HT::HTHANDLE* storage)
    {
        const char* error = HT::GetLastError(storage);
        std::printf("%s key=%u: %s\n", action, key, error ? error : "Operation failed");
    }
}
