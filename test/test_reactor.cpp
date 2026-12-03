#include "net/Platform.h"
#include "net/Reactor.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <utility>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace
{
std::pair<net::SocketHandle, net::SocketHandle> makeUdpPair()
{
    auto first = ::socket(AF_INET, SOCK_DGRAM, 0);
    auto second = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (!net::isValid(first) || !net::isValid(second))
    {
        net::closeSocket(first);
        net::closeSocket(second);
        return {net::kInvalidSocket, net::kInvalidSocket};
    }

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;

    if (::bind(first, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
        ::bind(second, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0)
    {
        net::closeSocket(first);
        net::closeSocket(second);
        return {net::kInvalidSocket, net::kInvalidSocket};
    }

    sockaddr_in firstAddress{};
    sockaddr_in secondAddress{};
    net::SockLen firstLength = sizeof(firstAddress);
    net::SockLen secondLength = sizeof(secondAddress);
    if (::getsockname(first, reinterpret_cast<sockaddr *>(&firstAddress), &firstLength) != 0 ||
        ::getsockname(second, reinterpret_cast<sockaddr *>(&secondAddress), &secondLength) != 0)
    {
        net::closeSocket(first);
        net::closeSocket(second);
        return {net::kInvalidSocket, net::kInvalidSocket};
    }

    if (::connect(first, reinterpret_cast<sockaddr *>(&secondAddress), sizeof(secondAddress)) != 0 ||
        ::connect(second, reinterpret_cast<sockaddr *>(&firstAddress), sizeof(firstAddress)) != 0)
    {
        net::closeSocket(first);
        net::closeSocket(second);
        return {net::kInvalidSocket, net::kInvalidSocket};
    }

    return {first, second};
}

net::PollHandle pollHandle(net::SocketHandle handle)
{
    return static_cast<net::PollHandle>(handle);
}

template <typename Predicate>
bool pumpUntil(net::Reactor &reactor, Predicate predicate, int timeoutMs = 2000)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (predicate())
        {
            return true;
        }
        if (reactor.pollOnce(10) < 0)
        {
            return false;
        }
    }
    return predicate();
}

struct TempTree
{
    std::filesystem::path root;

    TempTree()
    {
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() / ("libpipe-reactor-" + std::to_string(stamp));
        std::filesystem::create_directories(root);
    }

    ~TempTree()
    {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
};
} // namespace

TEST(Reactor, ReportsBackend)
{
    net::Reactor reactor;
    EXPECT_TRUE(reactor.valid());
    EXPECT_STRNE(reactor.backendName(), "none");
    EXPECT_FALSE(reactor.running());

    net::Reactor forced(net::PollerPreference::Select);
    EXPECT_STREQ(forced.backendName(), "select");
}

TEST(Reactor, RejectsInvalidAndDuplicateSources)
{
    net::Reactor reactor;

    EXPECT_FALSE(reactor.add(net::kInvalidPollHandle, net::EventRead, [](std::uint32_t) {}));
    EXPECT_FALSE(reactor.add(static_cast<net::PollHandle>(7), net::EventNone, [](std::uint32_t) {}));
    EXPECT_FALSE(reactor.add(static_cast<net::PollHandle>(7), net::EventRead, net::Reactor::IoCallback{}));
    EXPECT_EQ(reactor.addTimer(std::chrono::milliseconds(1), false, net::Reactor::TimerCallback{}),
              net::Reactor::kInvalidTimerId);
    EXPECT_EQ(reactor.addPathWatch("", net::FileEventAll, [](std::uint32_t, const std::string &) {}),
              net::Reactor::kInvalidWatchId);
    EXPECT_EQ(reactor.addPathWatch("ignored", net::FileEventAll, net::Reactor::WatchCallback{}),
              net::Reactor::kInvalidWatchId);
    EXPECT_FALSE(reactor.modify(static_cast<net::PollHandle>(1234), net::EventRead));

    auto sockets = makeUdpPair();
    ASSERT_TRUE(net::isValid(sockets.first));
    ASSERT_TRUE(net::isValid(sockets.second));

    EXPECT_TRUE(reactor.add(pollHandle(sockets.second), net::EventRead, [](std::uint32_t) {}));
    EXPECT_FALSE(reactor.add(pollHandle(sockets.second), net::EventRead, [](std::uint32_t) {}));
    EXPECT_TRUE(reactor.modify(pollHandle(sockets.second), net::EventWrite));
    EXPECT_TRUE(reactor.remove(pollHandle(sockets.second)));
    EXPECT_TRUE(reactor.remove(pollHandle(sockets.second)));

    net::closeSocket(sockets.first);
    net::closeSocket(sockets.second);
}

TEST(Reactor, FiresOneShotTimerOnce)
{
    net::Reactor reactor;
    int fired = 0;
    auto id = reactor.addTimer(std::chrono::milliseconds(10), false, [&fired]() { ++fired; });
    ASSERT_NE(id, net::Reactor::kInvalidTimerId);

    EXPECT_TRUE(pumpUntil(reactor, [&fired]() { return fired > 0; }));
    EXPECT_EQ(fired, 1);

    reactor.pollOnce(30);
    EXPECT_EQ(fired, 1);
}

TEST(Reactor, RepeatingTimerStopsAfterRemoval)
{
    net::Reactor reactor;
    int fired = 0;
    auto id = reactor.addTimer(std::chrono::milliseconds(5), true, [&fired]() { ++fired; });
    ASSERT_NE(id, net::Reactor::kInvalidTimerId);

    ASSERT_TRUE(pumpUntil(reactor, [&fired]() { return fired >= 3; }));

    EXPECT_TRUE(reactor.removeTimer(id));
    auto settled = fired;
    reactor.pollOnce(30);
    reactor.pollOnce(10);
    EXPECT_EQ(fired, settled);
}

TEST(Reactor, TimerCallbackCanRemoveItself)
{
    net::Reactor reactor;
    net::Reactor::TimerId id = net::Reactor::kInvalidTimerId;
    int fired = 0;
    id = reactor.addTimer(std::chrono::milliseconds(5), true, [&]() {
        ++fired;
        reactor.removeTimer(id);
        reactor.stop();
    });
    ASSERT_NE(id, net::Reactor::kInvalidTimerId);

    EXPECT_TRUE(reactor.run());
    EXPECT_EQ(fired, 1);
}

TEST(Reactor, PostRunsOnLoopThreadAndStops)
{
    net::Reactor reactor;
    std::thread::id taskThread;
    auto loopThread = std::this_thread::get_id();

    reactor.post([&]() {
        taskThread = std::this_thread::get_id();
        reactor.stop();
    });

    EXPECT_TRUE(reactor.run());
    EXPECT_EQ(taskThread, loopThread);
    EXPECT_FALSE(reactor.running());
    EXPECT_EQ(reactor.pollOnce(0), 0);
}

TEST(Reactor, StopInterruptsRunFromAnotherThread)
{
    net::Reactor reactor;

    auto start = std::chrono::steady_clock::now();
    std::thread loop([&reactor]() { reactor.run(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    reactor.stop();
    loop.join();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);

    EXPECT_LT(elapsed.count(), 1000);
    EXPECT_FALSE(reactor.running());
}

TEST(Reactor, DispatchesPathWatchCallbacks)
{
    net::Reactor reactor;
    if (!reactor.supportsPathWatch())
    {
        GTEST_SKIP() << "backend has no path watch support";
    }

    TempTree tree;
    auto file = tree.root / "watched.txt";
    {
        std::ofstream out(file);
        out << "seed";
    }

    std::uint32_t seenFlags = net::FileEventNone;
    std::string seenPath;
    auto id = reactor.addPathWatch(file.string(), net::FileEventAll,
                                   [&](std::uint32_t flags, const std::string &path) {
                                       seenFlags |= flags;
                                       seenPath = path;
                                   });
    ASSERT_NE(id, net::Reactor::kInvalidWatchId);

    {
        std::ofstream out(file, std::ios::app);
        out << "-more";
    }

    ASSERT_TRUE(pumpUntil(reactor, [&seenFlags]() { return (seenFlags & net::FileEventModify) != 0; }, 3000));
    EXPECT_FALSE(seenPath.empty());
    EXPECT_TRUE(reactor.removePathWatch(id));
}

TEST(Reactor, DispatchesSocketReadiness)
{
    auto sockets = makeUdpPair();
    ASSERT_TRUE(net::isValid(sockets.first));
    ASSERT_TRUE(net::isValid(sockets.second));

    net::Reactor reactor;
    std::uint32_t seenFlags = 0;
    ASSERT_TRUE(reactor.add(pollHandle(sockets.second), net::EventRead, [&seenFlags](std::uint32_t flags) {
        seenFlags |= flags;
    }));

    const char byte = 'x';
    ASSERT_EQ(::send(sockets.first, &byte, 1, 0), 1);

    ASSERT_TRUE(pumpUntil(reactor, [&seenFlags]() { return (seenFlags & net::EventRead) != 0; }));

    char received = 0;
    EXPECT_EQ(::recv(sockets.second, &received, 1, 0), 1);
    EXPECT_EQ(received, 'x');

    net::closeSocket(sockets.first);
    net::closeSocket(sockets.second);
}

#ifndef _WIN32
TEST(Reactor, DispatchesPipeReadiness)
{
    int descriptors[2] = {-1, -1};
    ASSERT_EQ(::pipe(descriptors), 0);
    ASSERT_TRUE(net::setNonBlocking(descriptors[0], true));
    ASSERT_TRUE(net::setNonBlocking(descriptors[1], true));

    net::Reactor reactor;
    std::string received;
    ASSERT_TRUE(reactor.add(static_cast<net::PollHandle>(descriptors[0]), net::EventRead,
                            [&](std::uint32_t flags) {
                                if ((flags & net::EventRead) == 0)
                                {
                                    return;
                                }
                                char buffer[16];
                                auto count = ::read(descriptors[0], buffer, sizeof(buffer));
                                if (count > 0)
                                {
                                    received.append(buffer, static_cast<std::size_t>(count));
                                }
                            }));

    const char byte = 'p';
    ASSERT_EQ(::write(descriptors[1], &byte, 1), 1);

    ASSERT_TRUE(pumpUntil(reactor, [&received]() { return !received.empty(); }));
    EXPECT_EQ(received, "p");

    reactor.remove(static_cast<net::PollHandle>(descriptors[0]));
    ::close(descriptors[0]);
    ::close(descriptors[1]);
}

TEST(Reactor, DispatchesPipeWriteReadinessAndRemovesItself)
{
    int descriptors[2] = {-1, -1};
    ASSERT_EQ(::pipe(descriptors), 0);
    ASSERT_TRUE(net::setNonBlocking(descriptors[0], true));
    ASSERT_TRUE(net::setNonBlocking(descriptors[1], true));

    net::Reactor reactor;
    int writable = 0;
    ASSERT_TRUE(reactor.add(static_cast<net::PollHandle>(descriptors[1]), net::EventWrite,
                            [&](std::uint32_t flags) {
                                if ((flags & net::EventWrite) != 0)
                                {
                                    ++writable;
                                }
                                reactor.remove(static_cast<net::PollHandle>(descriptors[1]));
                            }));

    ASSERT_TRUE(pumpUntil(reactor, [&writable]() { return writable > 0; }));
    EXPECT_EQ(writable, 1);

    reactor.remove(static_cast<net::PollHandle>(descriptors[0]));
    ::close(descriptors[0]);
    ::close(descriptors[1]);
}

TEST(Reactor, StopFromIoCallbackEndsRun)
{
    int descriptors[2] = {-1, -1};
    ASSERT_EQ(::pipe(descriptors), 0);
    ASSERT_TRUE(net::setNonBlocking(descriptors[0], true));
    ASSERT_TRUE(net::setNonBlocking(descriptors[1], true));

    net::Reactor reactor;
    int callbacks = 0;
    ASSERT_TRUE(reactor.add(static_cast<net::PollHandle>(descriptors[0]), net::EventRead,
                            [&](std::uint32_t) {
                                char byte = 0;
                                (void)::read(descriptors[0], &byte, 1);
                                ++callbacks;
                                reactor.stop();
                            }));

    const char byte = 'q';
    ASSERT_EQ(::write(descriptors[1], &byte, 1), 1);

    EXPECT_TRUE(reactor.run());
    EXPECT_EQ(callbacks, 1);

    reactor.remove(static_cast<net::PollHandle>(descriptors[0]));
    ::close(descriptors[0]);
    ::close(descriptors[1]);
}
#endif
