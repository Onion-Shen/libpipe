#include "net/EventPoller.h"
#include "net/Multiplexer.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/socket.h>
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

bool containsEvent(const std::vector<net::PollEvent> &events, net::PollId id)
{
    for (const auto &event : events)
    {
        if (event.id == id)
        {
            return true;
        }
    }
    return false;
}

struct TempTree
{
    std::filesystem::path root;

    TempTree()
    {
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() / ("libpipe-mux-" + std::to_string(stamp));
        std::filesystem::create_directories(root);
    }

    ~TempTree()
    {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
};

std::optional<net::PollEvent> waitForFileEvent(net::Multiplexer &multiplexer, net::PollId id, int timeoutMs)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    std::vector<net::PollEvent> events;
    while (std::chrono::steady_clock::now() < deadline)
    {
        auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline -
                                                                              std::chrono::steady_clock::now())
                             .count();
        if (remaining <= 0)
        {
            break;
        }

        auto count = multiplexer.wait(events, static_cast<int>(remaining));
        if (count < 0)
        {
            return std::nullopt;
        }
        for (const auto &event : events)
        {
            if (event.fileWatch && event.id == id)
            {
                return event;
            }
        }
    }
    return std::nullopt;
}
} // namespace

TEST(Multiplexer, SelectsBackend)
{
    net::Multiplexer automatic;
    EXPECT_TRUE(automatic.valid());
    EXPECT_NE(std::string(automatic.backendName()), "none");

    net::Multiplexer forced(net::PollerPreference::Select);
    EXPECT_TRUE(forced.valid());
    EXPECT_EQ(forced.backend(), net::Multiplexer::Backend::Select);
    EXPECT_STREQ(forced.backendName(), "select");
}

TEST(Multiplexer, RejectsReservedAndConflictingIds)
{
    net::Multiplexer multiplexer;

    EXPECT_FALSE(multiplexer.add(net::kWakePollId, static_cast<net::PollHandle>(3), net::EventRead));
    EXPECT_FALSE(multiplexer.add(1, net::kInvalidPollHandle, net::EventRead));
    EXPECT_FALSE(multiplexer.add(2, static_cast<net::PollHandle>(3), net::EventNone));
    EXPECT_FALSE(multiplexer.modify(99, net::EventRead));

    ASSERT_TRUE(multiplexer.addTimer(10, std::chrono::milliseconds(5)));
    EXPECT_FALSE(multiplexer.add(10, static_cast<net::PollHandle>(3), net::EventRead));
    EXPECT_TRUE(multiplexer.removeTimer(10));

    auto sockets = makeUdpPair();
    ASSERT_TRUE(net::isValid(sockets.first));
    ASSERT_TRUE(net::isValid(sockets.second));

    ASSERT_TRUE(multiplexer.add(11, pollHandle(sockets.second), net::EventRead));
    EXPECT_FALSE(multiplexer.addTimer(11, std::chrono::milliseconds(5)));

    EXPECT_TRUE(multiplexer.remove(11));
    EXPECT_TRUE(multiplexer.remove(11));

    net::closeSocket(sockets.first);
    net::closeSocket(sockets.second);
}

TEST(Multiplexer, MapsSocketReadinessToCallerId)
{
    auto sockets = makeUdpPair();
    ASSERT_TRUE(net::isValid(sockets.first));
    ASSERT_TRUE(net::isValid(sockets.second));

    net::Multiplexer multiplexer;
    const net::PollId id = 0xAB;
    ASSERT_TRUE(multiplexer.add(id, pollHandle(sockets.second), net::EventRead));

    std::vector<net::PollEvent> events;
    EXPECT_EQ(multiplexer.wait(events, 20), 0);

    const char byte = 'x';
    ASSERT_EQ(::send(sockets.first, &byte, 1, 0), 1);

    auto count = multiplexer.wait(events, 2000);
    ASSERT_GT(count, 0);

    bool matched = false;
    for (const auto &event : events)
    {
        if (event.id == id)
        {
            matched = true;
            EXPECT_FALSE(event.timer);
            EXPECT_EQ(event.handle, pollHandle(sockets.second));
            EXPECT_TRUE((event.flags & net::EventRead) != 0);
        }
    }
    EXPECT_TRUE(matched);

    char received = 0;
    EXPECT_EQ(::recv(sockets.second, &received, 1, 0), 1);

    net::closeSocket(sockets.first);
    net::closeSocket(sockets.second);
}

#ifndef _WIN32
TEST(Multiplexer, WatchesNonSocketPipes)
{
    int descriptors[2] = {-1, -1};
    ASSERT_EQ(::pipe(descriptors), 0);

    net::Multiplexer multiplexer;
    const net::PollId readerId = 101;
    const net::PollId writerId = 102;
    ASSERT_TRUE(multiplexer.add(readerId, static_cast<net::PollHandle>(descriptors[0]), net::EventRead));
    ASSERT_TRUE(multiplexer.add(writerId, static_cast<net::PollHandle>(descriptors[1]), net::EventWrite));

    std::vector<net::PollEvent> events;
    ASSERT_GT(multiplexer.wait(events, 2000), 0);
    EXPECT_TRUE(containsEvent(events, writerId));

    const char byte = 'p';
    ASSERT_EQ(::write(descriptors[1], &byte, 1), 1);

    ASSERT_GT(multiplexer.wait(events, 2000), 0);
    bool readReady = false;
    for (const auto &event : events)
    {
        if (event.id == readerId)
        {
            readReady = true;
            EXPECT_TRUE((event.flags & net::EventRead) != 0);
        }
    }
    EXPECT_TRUE(readReady);

    char received = 0;
    ASSERT_EQ(::read(descriptors[0], &received, 1), 1);
    EXPECT_EQ(received, 'p');

    multiplexer.remove(readerId);
    multiplexer.remove(writerId);
    ::close(descriptors[0]);
    ::close(descriptors[1]);
}
#endif

TEST(Multiplexer, WatchesFileModification)
{
    net::Multiplexer multiplexer;
    if (!multiplexer.supportsPathWatch())
    {
        GTEST_SKIP() << "backend has no path watch support";
    }

    TempTree tree;
    auto file = tree.root / "watched.txt";
    {
        std::ofstream out(file);
        out << "seed";
    }

    const net::PollId id = 21;
    ASSERT_TRUE(multiplexer.addPathWatch(id, file.string()));

    {
        std::ofstream out(file, std::ios::app);
        out << "-more";
    }

    auto event = waitForFileEvent(multiplexer, id, 3000);
    ASSERT_TRUE(event.has_value());
    EXPECT_NE(event->fileFlags & net::FileEventModify, 0u);
    EXPECT_FALSE(event->timer);
    EXPECT_FALSE(event->path.empty());
    EXPECT_EQ(event->handle, net::kInvalidPollHandle);
    EXPECT_EQ(event->flags, net::EventNone);

    EXPECT_TRUE(multiplexer.removePathWatch(id));
}

TEST(Multiplexer, WatchesDirectoryChanges)
{
    net::Multiplexer multiplexer;
    if (!multiplexer.supportsPathWatch())
    {
        GTEST_SKIP() << "backend has no path watch support";
    }

    TempTree tree;
    const net::PollId id = 22;
    ASSERT_TRUE(multiplexer.addPathWatch(id, tree.root.string()));

    {
        std::ofstream out(tree.root / "created.txt");
        out << "new";
    }

    auto event = waitForFileEvent(multiplexer, id, 3000);
    ASSERT_TRUE(event.has_value());
    EXPECT_NE(event->fileFlags, net::FileEventNone);
    EXPECT_EQ(event->path.rfind(tree.root.string(), 0), 0u);
}

TEST(Multiplexer, RemovedPathWatchStopsReporting)
{
    net::Multiplexer multiplexer;
    if (!multiplexer.supportsPathWatch())
    {
        GTEST_SKIP() << "backend has no path watch support";
    }

    TempTree tree;
    auto file = tree.root / "stopped.txt";
    {
        std::ofstream out(file);
        out << "seed";
    }

    const net::PollId id = 23;
    ASSERT_TRUE(multiplexer.addPathWatch(id, file.string()));
    ASSERT_TRUE(multiplexer.removePathWatch(id));

    {
        std::ofstream out(file, std::ios::app);
        out << "-late";
    }

    EXPECT_FALSE(waitForFileEvent(multiplexer, id, 300).has_value());
    EXPECT_TRUE(multiplexer.removePathWatch(id));
}

TEST(Multiplexer, PathWatchRejectsInvalidAndConflictingIds)
{
    net::Multiplexer multiplexer;
    TempTree tree;
    auto file = tree.root / "conflict.txt";
    auto other = tree.root / "other.txt";
    {
        std::ofstream out(file);
        out << "seed";
    }
    {
        std::ofstream out(other);
        out << "seed";
    }

    EXPECT_FALSE(multiplexer.addPathWatch(31, (tree.root / "missing.txt").string()));
    EXPECT_FALSE(multiplexer.addPathWatch(net::kWakePollId, file.string()));
    EXPECT_FALSE(multiplexer.addPathWatch(net::kPathWatchPollId, file.string()));

    ASSERT_TRUE(multiplexer.addTimer(32, std::chrono::hours(1)));
    EXPECT_FALSE(multiplexer.addPathWatch(32, file.string()));

    if (!multiplexer.supportsPathWatch())
    {
        return;
    }

    ASSERT_TRUE(multiplexer.addPathWatch(33, file.string()));
    EXPECT_FALSE(multiplexer.addPathWatch(33, other.string()));
    EXPECT_FALSE(multiplexer.addPathWatch(34, file.string()));
    EXPECT_FALSE(multiplexer.addTimer(33, std::chrono::milliseconds(1)));
    EXPECT_TRUE(multiplexer.removePathWatch(33));
    EXPECT_TRUE(multiplexer.remove(33));
}

#if defined(__APPLE__)
TEST(Multiplexer, SelectBackendRejectsPathWatch)
{
    net::Multiplexer multiplexer(net::PollerPreference::Select);
    TempTree tree;

    EXPECT_FALSE(multiplexer.supportsPathWatch());
    EXPECT_FALSE(multiplexer.addPathWatch(1, tree.root.string()));
}
#endif

TEST(Multiplexer, FiresOneShotTimer)
{
    net::Multiplexer multiplexer;
    const net::PollId timerId = 7;
    ASSERT_TRUE(multiplexer.addTimer(timerId, std::chrono::milliseconds(25)));

    std::vector<net::PollEvent> events;
    auto start = std::chrono::steady_clock::now();
    auto count = multiplexer.wait(events, 2000);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);

    ASSERT_EQ(count, 1);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_TRUE(events[0].timer);
    EXPECT_EQ(events[0].id, timerId);
    EXPECT_GE(elapsed.count(), 15);

    EXPECT_EQ(multiplexer.wait(events, 10), 0);
    EXPECT_TRUE(events.empty());
}

TEST(Multiplexer, RepeatingTimerReschedules)
{
    net::Multiplexer multiplexer;
    const net::PollId timerId = 9;
    ASSERT_TRUE(multiplexer.addTimer(timerId, std::chrono::milliseconds(10), true));

    std::vector<net::PollEvent> events;
    ASSERT_GT(multiplexer.wait(events, 2000), 0);
    EXPECT_TRUE(containsEvent(events, timerId));

    ASSERT_GT(multiplexer.wait(events, 2000), 0);
    EXPECT_TRUE(containsEvent(events, timerId));

    EXPECT_TRUE(multiplexer.removeTimer(timerId));
    EXPECT_EQ(multiplexer.wait(events, 20), 0);
}

TEST(Multiplexer, TimerBoundsIndefiniteWait)
{
    net::Multiplexer multiplexer;
    ASSERT_TRUE(multiplexer.addTimer(3, std::chrono::milliseconds(20)));

    std::vector<net::PollEvent> events;
    auto start = std::chrono::steady_clock::now();
    auto count = multiplexer.wait(events, -1);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);

    EXPECT_EQ(count, 1);
    EXPECT_LT(elapsed.count(), 1000);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_TRUE(events[0].timer);
}

TEST(Multiplexer, WakeInterruptsWaitFromAnotherThread)
{
    net::Multiplexer multiplexer;

    std::thread waker([&multiplexer]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        multiplexer.wake();
    });

    std::vector<net::PollEvent> events;
    auto start = std::chrono::steady_clock::now();
    auto count = multiplexer.wait(events, 5000);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    waker.join();

    EXPECT_EQ(count, 0);
    EXPECT_TRUE(events.empty());
    EXPECT_LT(elapsed.count(), 1000);
}

TEST(Multiplexer, WakeBeforeWaitIsConsumed)
{
    net::Multiplexer multiplexer;
    EXPECT_TRUE(multiplexer.wake());

    std::vector<net::PollEvent> events;
    auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(multiplexer.wait(events, 5000), 0);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);

    EXPECT_TRUE(events.empty());
    EXPECT_LT(elapsed.count(), 1000);
}

TEST(Multiplexer, ModifyAndRemoveDescriptor)
{
    auto sockets = makeUdpPair();
    ASSERT_TRUE(net::isValid(sockets.first));
    ASSERT_TRUE(net::isValid(sockets.second));

    net::Multiplexer multiplexer;
    const net::PollId id = 1;
    ASSERT_TRUE(multiplexer.add(id, pollHandle(sockets.first), net::EventWrite));

    std::vector<net::PollEvent> events;
    ASSERT_GT(multiplexer.wait(events, 2000), 0);
    bool writable = false;
    for (const auto &event : events)
    {
        if (event.id == id)
        {
            writable = writable || (event.flags & net::EventWrite) != 0;
        }
    }
    EXPECT_TRUE(writable);

    ASSERT_TRUE(multiplexer.modify(id, net::EventNone));
    EXPECT_EQ(multiplexer.wait(events, 20), 0);
    EXPECT_TRUE(events.empty());

    net::closeSocket(sockets.first);
    net::closeSocket(sockets.second);
}

TEST(EventPoller, WakeInterruptsWait)
{
    net::EventPoller poller(net::PollerPreference::Select);

    std::thread waker([&poller]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        poller.wake();
    });

    std::vector<net::IoEvent> events;
    auto start = std::chrono::steady_clock::now();
    auto count = poller.wait(events, 5000);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    waker.join();

    EXPECT_EQ(count, 0);
    EXPECT_TRUE(events.empty());
    EXPECT_LT(elapsed.count(), 1000);
}
