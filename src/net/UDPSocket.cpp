#include "UDPSocket.h"

#include <algorithm>
#include <climits>
#include <cstring>

UDPSocket::RecvObjType UDPSocket::recvFrom()
{
    sockaddr_storage client{};
    std::vector<Util::byte> buffer(static_cast<size_t>(std::max<long>(recvBuffSize, 1)));

    auto *addr = reinterpret_cast<sockaddr *>(&client);
    net::SockLen addrLen = sizeof(client);

    auto bytes = ::recvfrom(socketfd, reinterpret_cast<char *>(buffer.data()), static_cast<int>(buffer.size()), 0, addr,
                            &addrLen);
    if (bytes < 0)
    {
        throwError("recvfrom error: " + net::errorString(net::lastError()));
    }

    buffer.resize(static_cast<size_t>(bytes));
    return std::make_tuple(std::move(buffer), client);
}

net::IoSize UDPSocket::sendto(const void *buffer, size_t len, const sockaddr_storage &addr)
{
    if (!buffer || len == 0)
    {
        return 0;
    }

    auto addrLen = SocketConfig::addressLen(addr);
    if (addrLen == 0)
    {
        throwError("invalid destination address");
    }

    auto chunk = static_cast<int>(std::min<size_t>(len, static_cast<size_t>(INT_MAX)));
    auto sent = ::sendto(socketfd, static_cast<const char *>(buffer), chunk, 0,
                         reinterpret_cast<const sockaddr *>(&addr), addrLen);
    if (sent < 0)
    {
        throwError("sendto error: " + net::errorString(net::lastError()));
    }
    return sent;
}
