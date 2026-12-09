#include "Worker.h"
#include <cstdio>

static void Delete(HT::HTHANDLE* storage, std::uint32_t key)
{
    const HT::Element element(&key, sizeof(key));
    if (HT::Delete(storage, &element))
        std::printf("DELETE key=%u: OK\n", key);
    else
        Worker::LogFailure("DELETE", key, storage);
}

int main(int argc, char* argv[])
{
    return Worker::Run(argc, argv, "OS11_03", Delete);
}
