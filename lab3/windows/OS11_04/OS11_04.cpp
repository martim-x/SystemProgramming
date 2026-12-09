#include "Worker.h"
#include <cstdio>

static void Increment(HT::HTHANDLE* storage, std::uint32_t key)
{
    const HT::Element element(&key, sizeof(key));
    std::uint32_t previous, current;
    if (HT::Increment32(storage, &element, &previous, &current))
        std::printf("UPDATE key=%u: %u -> %u\n", key, previous, current);
    else
        Worker::LogFailure("UPDATE", key, storage);
}

int main(int argc, char* argv[])
{
    return Worker::Run(argc, argv, "OS11_04", Increment);
}
