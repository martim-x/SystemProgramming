#pragma once

#include "HT.h"

namespace Worker
{
    using Operation = void (*)(HT::HTHANDLE*, std::uint32_t);

    int Run(int argc, char* argv[], const char* name, Operation operation);
    void LogFailure(const char* action, std::uint32_t key, HT::HTHANDLE* storage);
}
