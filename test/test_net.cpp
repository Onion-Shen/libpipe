#include "SocketConfig.h"
#include "net/EventPoller.h"
#include "net/Log.h"
#include "net/Platform.h"

#include <gtest/gtest.h>

#include <cerrno>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace
{
std::vector<std::string> gLogMessages;

void captureLog(net::LogLevel, std::string_view message)
{
    gLogMessages.emplace_back(message);
}

struct LogSinkGuard
{
    LogSinkGuard()
    {
        gLogMessages.clear();
        net::setLogSink(captureLog);
        net::setLogLevel(net::LogLevel::Debug);
    }

    ~LogSinkGuard()
    {
        net::setLogSink(nullptr);
        net::setLogLevel(net::LogLevel::Info);
    }
};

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

void expectReadiness(net::EventPoller &poller, net::SocketHandle reader, net::SocketHandle writer)
{
    std::vector<net::IoEvent> events;

    ASSERT_TRUE(poller.add(reader, net::EventRead));
    EXPECT_EQ(poller.wait(events, 20), 0);
    EXPECT_TRUE(events.empty());

    const char byte = 'x';
    ASSERT_EQ(::send(writer, &byte, 1, 0), 1);

    auto ready = poller.wait(events, 2000);
    ASSERT_GT(ready, 0);
    bool found = false;
    for (const auto &event : events)
    {
        if (event.handle == reader)
        {
            found = true;
            EXPECT_TRUE((event.flags & net::EventRead) != 0);
        }
    }
    EXPECT_TRUE(found);

    char received = 0;
    EXPECT_EQ(::recv(reader, &received, 1, 0), 1);
    EXPECT_EQ(received, 'x');
}

} // namespace

TEST(EventPoller, SelectsBackend)
{
    net::EventPoller automatic;
    EXPECT_TRUE(automatic.valid());
    EXPECT_NE(std::string(automatic.backendName()), "none");

    net::EventPoller forced(net::PollerPreference::Select);
    EXPECT_TRUE(forced.valid());
    EXPECT_EQ(forced.backend(), net::EventPoller::Backend::Select);
    EXPECT_STREQ(forced.backendName(), "select");
}

TEST(EventPoller, RejectsInvalidArguments)
{
    net::EventPoller poller;
    EXPECT_FALSE(poller.add(net::kInvalidSocket, net::EventRead));
    EXPECT_FALSE(poller.modify(net::kInvalidSocket, net::EventRead));
    EXPECT_FALSE(poller.add(3, net::EventNone));
    EXPECT_TRUE(poller.remove(static_cast<net::SocketHandle>(12345)));
}

TEST(EventPoller, DetectsReadinessWithNativeBackend)
{
    auto sockets = makeUdpPair();
    ASSERT_TRUE(net::isValid(sockets.first));
    ASSERT_TRUE(net::isValid(sockets.second));

    net::EventPoller poller;
    expectReadiness(poller, sockets.second, sockets.first);

    net::closeSocket(sockets.first);
    net::closeSocket(sockets.second);
}

TEST(EventPoller, DetectsReadinessWithSelectFallback)
{
    auto sockets = makeUdpPair();
    ASSERT_TRUE(net::isValid(sockets.first));
    ASSERT_TRUE(net::isValid(sockets.second));

    net::EventPoller poller(net::PollerPreference::Select);
    expectReadiness(poller, sockets.second, sockets.first);

    net::closeSocket(sockets.first);
    net::closeSocket(sockets.second);
}

TEST(EventPoller, WriteReadinessAndModify)
{
    auto sockets = makeUdpPair();
    ASSERT_TRUE(net::isValid(sockets.first));
    ASSERT_TRUE(net::isValid(sockets.second));

    net::EventPoller poller(net::PollerPreference::Select);
    ASSERT_TRUE(poller.add(sockets.first, net::EventWrite));

    std::vector<net::IoEvent> events;
    ASSERT_GT(poller.wait(events, 2000), 0);
    bool writable = false;
    for (const auto &event : events)
    {
        writable = writable || (event.handle == sockets.first && (event.flags & net::EventWrite) != 0);
    }
    EXPECT_TRUE(writable);

    // Switching to EventNone removes the registration and must block.
    EXPECT_TRUE(poller.modify(sockets.first, net::EventNone));
    EXPECT_LE(poller.wait(events, 20), 0);
    EXPECT_TRUE(events.empty());
    EXPECT_TRUE(poller.remove(sockets.first));

    net::closeSocket(sockets.first);
    net::closeSocket(sockets.second);
}

TEST(Log, RespectsLevelAndSink)
{
    LogSinkGuard guard;

    EXPECT_EQ(net::logLevel(), net::LogLevel::Debug);
    EXPECT_TRUE(net::logEnabled(net::LogLevel::Debug));
    EXPECT_TRUE(net::logEnabled(net::LogLevel::Error));

    net::log(net::LogLevel::Debug, "debug message");
    net::log(net::LogLevel::Info, "info message");
    ASSERT_EQ(gLogMessages.size(), 2u);
    EXPECT_EQ(gLogMessages[0], "debug message");
    EXPECT_EQ(gLogMessages[1], "info message");

    net::setLogLevel(net::LogLevel::Error);
    EXPECT_FALSE(net::logEnabled(net::LogLevel::Warn));
    net::log(net::LogLevel::Warn, "filtered");
    EXPECT_EQ(gLogMessages.size(), 2u);
}

TEST(Platform, StartupAndErrorHelpers)
{
    EXPECT_TRUE(net::startup());
    EXPECT_TRUE(net::isValid(1));
    EXPECT_FALSE(net::isValid(net::kInvalidSocket));
    net::closeSocket(net::kInvalidSocket);

    EXPECT_TRUE(net::isWouldBlock(EAGAIN));
#ifdef EWOULDBLOCK
    EXPECT_TRUE(net::isWouldBlock(EWOULDBLOCK));
#endif
    EXPECT_TRUE(net::isInterrupted(EINTR));
    EXPECT_FALSE(net::isWouldBlock(0));

    EXPECT_FALSE(net::errorString(EACCES).empty());
    EXPECT_FALSE(net::errorString(0).empty());
}

TEST(Platform, NonBlockingSockets)
{
    auto sockets = makeUdpPair();
    ASSERT_TRUE(net::isValid(sockets.first));

    EXPECT_TRUE(net::setNonBlocking(sockets.first, true));
    EXPECT_TRUE(net::suppressSigpipe(sockets.second));

    net::closeSocket(sockets.first);
    net::closeSocket(sockets.second);
}
