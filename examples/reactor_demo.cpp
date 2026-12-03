#include "net/Platform.h"
#include "net/Reactor.h"

#include <chrono>
#include <cstdio>
#include <thread>

#ifndef _WIN32
#include <unistd.h>
#endif

int main()
{
    net::Reactor reactor;
    std::printf("reactor backend: %s\n", reactor.backendName());

    int beats = 0;
    reactor.addTimer(std::chrono::milliseconds(500), true, [&]() {
        std::printf("heartbeat %d\n", ++beats);
        if (beats >= 4)
        {
            reactor.stop();
        }
    });

    reactor.addTimer(std::chrono::milliseconds(250), false, []() {
        std::printf("one-shot timer fired\n");
    });

    std::thread worker([&reactor]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        reactor.post([]() { std::printf("task posted from a worker thread\n"); });
    });

    std::thread pipeWriter;
#ifndef _WIN32
    int descriptors[2] = {-1, -1};
    if (::pipe(descriptors) == 0)
    {
        net::setNonBlocking(descriptors[0], true);
        net::setNonBlocking(descriptors[1], true);

        reactor.add(static_cast<net::PollHandle>(descriptors[0]), net::EventRead, [&](std::uint32_t) {
            char buffer[64];
            auto count = ::read(descriptors[0], buffer, sizeof(buffer));
            if (count > 0)
            {
                std::printf("pipe: %.*s", static_cast<int>(count), buffer);
            }
        });

        pipeWriter = std::thread([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(750));
            const char message[] = "hello from a non-socket pipe\n";
            (void)::write(descriptors[1], message, sizeof(message) - 1);
        });
    }
#else
    std::printf("pipe source skipped on Windows (select only watches sockets)\n");
#endif

    reactor.post([]() { std::printf("task posted before run()\n"); });

    reactor.run();

    worker.join();
    if (pipeWriter.joinable())
    {
        pipeWriter.join();
    }

#ifndef _WIN32
    if (descriptors[0] >= 0)
    {
        ::close(descriptors[0]);
        ::close(descriptors[1]);
    }
#endif

    std::printf("reactor stopped after %d heartbeats\n", beats);
    return 0;
}
