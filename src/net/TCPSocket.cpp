#include "TCPSocket.h"

#include <algorithm>
#include <climits>
#include <cstring>

#ifndef _WIN32
#include <netinet/tcp.h>
#endif

bool TCPSocket::listen(int backlog)
{
    return ::listen(socketfd, backlog) == 0;
}

bool TCPSocket::connect(std::string address, int port)
{
    if (!hasAddressValue && !initSockaddr(std::move(address), port))
    {
        return false;
    }

    const auto *addr = reinterpret_cast<const sockaddr *>(&addressStorage());
    auto len = addressLength();
    return ::connect(socketfd, addr, len) == 0;
}

net::IoSize TCPSocket::send(const void *buffer, size_t len)
{
    if (!net::isValid(socketfd) || (!buffer && len > 0))
    {
        return -1;
    }

    const auto *data = static_cast<const char *>(buffer);
    size_t total = 0;
    while (total < len)
    {
        auto chunk = std::min<size_t>(len - total, static_cast<size_t>(INT_MAX));
        auto sent = ::send(socketfd, data + total, static_cast<int>(chunk), net::kSendFlags);
        if (sent < 0)
        {
            auto errorCode = net::lastError();
            if (net::isInterrupted(errorCode))
            {
                continue;
            }
            return total > 0 ? static_cast<net::IoSize>(total) : static_cast<net::IoSize>(sent);
        }
        if (sent == 0)
        {
            break;
        }
        total += static_cast<size_t>(sent);
    }
    return static_cast<net::IoSize>(total);
}

bool TCPSocket::sendAll(const void *buffer, size_t len)
{
    size_t offset = 0;
    const auto *data = static_cast<const char *>(buffer);
    while (offset < len)
    {
        auto sent = send(data + offset, len - offset);
        if (sent <= 0)
        {
            return false;
        }
        offset += static_cast<size_t>(sent);
    }
    return true;
}

net::IoSize TCPSocket::receive(void *buffer, size_t len)
{
    if (!net::isValid(socketfd) || (!buffer && len > 0))
    {
        return -1;
    }
    return ::recv(socketfd, static_cast<char *>(buffer), static_cast<int>(std::min<size_t>(len, INT_MAX)), 0);
}

net::IoSize TCPSocket::receive(std::vector<Util::byte> &ref)
{
    auto size = std::max<long>(recvBuffSize, 1);
    std::vector<Util::byte> buffer(static_cast<size_t>(size));
    auto bytes = receive(buffer.data(), buffer.size());
    if (bytes > 0)
    {
        ref.insert(ref.end(), buffer.begin(), buffer.begin() + bytes);
    }
    return bytes;
}

std::vector<Util::byte> TCPSocket::receive()
{
    auto size = std::max<long>(recvBuffSize, 1);
    std::vector<Util::byte> buffer(static_cast<size_t>(size));
    auto bytes = receive(buffer.data(), buffer.size());
    if (bytes <= 0)
    {
        return {};
    }
    return std::vector<Util::byte>(buffer.begin(), buffer.begin() + bytes);
}

std::shared_ptr<TCPSocket> TCPSocket::accept()
{
    sockaddr_storage clientAddr{};
    net::SockLen len = sizeof(clientAddr);

    auto clientfd = ::accept(socketfd, reinterpret_cast<sockaddr *>(&clientAddr), &len);
    if (!net::isValid(clientfd))
    {
        return nullptr;
    }

    return std::make_shared<TCPSocket>(clientfd, clientAddr);
}
