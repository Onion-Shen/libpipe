#include "NtpPacket.h"
#include "UDPSocket.h"
#include "net/Platform.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#ifndef _WIN32
#include <sys/time.h>
#endif

namespace
{
sockaddr_storage resolve(const std::string &host, int port)
{
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    addrinfo *list = nullptr;
    if (::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list) != 0 || list == nullptr)
    {
        return {};
    }

    sockaddr_storage address{};
    std::memcpy(&address, list->ai_addr, list->ai_addrlen);
    ::freeaddrinfo(list);
    return address;
}

void setReceiveTimeout(UDPSocket &socket, long seconds)
{
#ifdef _WIN32
    DWORD milliseconds = static_cast<DWORD>(seconds) * 1000;
    socket.setSocketOpt(SOL_SOCKET, SO_RCVTIMEO, &milliseconds, sizeof(milliseconds));
#else
    timeval timeout{};
    timeout.tv_sec = seconds;
    socket.setSocketOpt(SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#endif
}

double wallSeconds()
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration<double>(now).count();
}

double unixSeconds(const ntp::Timestamp &timestamp)
{
    std::int64_t seconds = 0;
    std::uint32_t nanoseconds = 0;
    ntp::toUnixTime(timestamp, seconds, nanoseconds);
    return static_cast<double>(seconds) + static_cast<double>(nanoseconds) / 1e9;
}
} // namespace

int main(int argc, char **argv)
{
    const std::string host = argc > 1 ? argv[1] : "pool.ntp.org";
    const int port = argc > 2 ? std::atoi(argv[2]) : 123;

    UDPSocket socket;
    socket.recvBuffSize = 1024;
    setReceiveTimeout(socket, 5);

    const auto target = resolve(host, port);
    if (target.ss_family == 0)
    {
        std::fprintf(stderr, "cannot resolve %s\n", host.c_str());
        return 1;
    }

    ntp::Packet request;
    request.version = 4;
    request.mode = 3;
    request.transmit = ntp::fromUnixTime(std::time(nullptr), 0);

    const auto encoded = ntp::serialize(request);
    const double t1 = wallSeconds();
    if (socket.sendto(encoded.data(), encoded.size(), target) != static_cast<net::IoSize>(encoded.size()))
    {
        std::fprintf(stderr, "sendto failed\n");
        return 1;
    }

    auto [payload, from] = socket.recvFrom();
    (void)from;
    const double t4 = wallSeconds();

    ntp::Packet reply;
    std::string error;
    if (!ntp::parse(payload.data(), payload.size(), reply, &error))
    {
        std::fprintf(stderr, "invalid NTP reply: %s\n", error.c_str());
        return 2;
    }

    const double t2 = unixSeconds(reply.receive);
    const double t3 = unixSeconds(reply.transmit);
    const double offset = ((t2 - t1) + (t3 - t4)) / 2.0;
    const double delay = (t4 - t1) - (t3 - t2);

    std::printf("server %s:%d\n", host.c_str(), port);
    std::printf("mode=%d version=%d stratum=%d\n", static_cast<int>(reply.mode), static_cast<int>(reply.version),
                static_cast<int>(reply.stratum));
    std::printf("offset %.3f ms, round-trip delay %.3f ms\n", offset * 1000.0, delay * 1000.0);
    return 0;
}
