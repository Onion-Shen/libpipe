#include "SyslogMessage.h"
#include "UDPSocket.h"
#include "net/Platform.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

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

std::string hostName()
{
    char buffer[256] = {};
    if (::gethostname(buffer, static_cast<int>(sizeof(buffer) - 1)) != 0)
    {
        return "localhost";
    }
    return buffer;
}

std::string utcTimestamp()
{
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char buffer[32] = {};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buffer;
}
} // namespace

int main(int argc, char **argv)
{
    const std::string host = argc > 1 ? argv[1] : "127.0.0.1";
    const int port = argc > 2 ? std::atoi(argv[2]) : 514;

    syslog::Message message;
    message.rfc5424 = true;
    message.facility = 1;
    message.severity = 6;
    message.timestamp = utcTimestamp();
    message.hostname = hostName();
    message.appName = "libpipe-demo";
    message.procId = "1";
    message.msgId = "demo";
    message.structuredData.push_back({"example@32473", {{"event", "startup"}}});
    message.message = argc > 3 ? argv[3] : "hello from libpipe";

    const auto target = resolve(host, port);
    if (target.ss_family == 0)
    {
        std::fprintf(stderr, "cannot resolve %s\n", host.c_str());
        return 1;
    }

    const auto line = syslog::format(message);
    UDPSocket socket;
    if (socket.sendto(line.data(), line.size(), target) != static_cast<net::IoSize>(line.size()))
    {
        std::fprintf(stderr, "sendto failed\n");
        return 1;
    }

    std::printf("sent %zu bytes to %s:%d\n", line.size(), host.c_str(), port);
    std::printf("%s\n", line.c_str());
    return 0;
}
