#include "Worker.h"
#include <cstdio>

static void Insert(HT::HTHANDLE* storage, std::uint32_t key)
{
    const std::uint32_t value = 0;
    const HT::Element element(&key, sizeof(key), &value, sizeof(value));
    if (HT::Insert(storage, &element))
        std::printf("INSERT key=%u value=%u: OK\n", key, value);
    else
        Worker::LogFailure("INSERT", key, storage);
}

int main(int argc, char* argv[])
{
    return Worker::Run(argc, argv, "OS11_02", Insert);
}
