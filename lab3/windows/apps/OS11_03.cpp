#include "Worker.h"

int main(int argc, char* argv[])
{
    return Worker::Run(argc, argv, "OS11_03", [](HT::HTHANDLE* storage, std::uint32_t key)
    {
        const HT::Element element(&key, sizeof(key));
        if (HT::Delete(storage, &element))
            std::printf("DELETE key=%u: OK\n", key);
        else
            Worker::LogFailure("DELETE", key, storage);
    });
}
