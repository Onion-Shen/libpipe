#ifndef SOCKET_CONFIG_H
#define SOCKET_CONFIG_H

#include "net/Platform.h"

#include <string>

enum class SocketType : int
{
    TCP = SOCK_STREAM,
    UDP = SOCK_DGRAM
};

enum class AddressFamily : int
{
    Default = AF_UNSPEC,
    IPV4 = AF_INET,
    IPV6 = AF_INET6
};

namespace SocketConfig
{
/**
 * DNS or server name query.
 * The returned linked list must be released with freeaddrinfo().
 */
addrinfo *getAddressInfo(const std::string &address, const std::string &port, AddressFamily family,
                         SocketType socktype);

/// Network address to host address string.
std::string netAddressToHostAddress(const sockaddr &addr);

std::string byteOrder();

bool isIPV4Address(const std::string &address);
bool isIPV6Address(const std::string &address);

// -1 is error
int socketTypeRawValue(const SocketType &type);

// -1 is error
int addressFamilyRawValue(const AddressFamily &family);

net::SockLen addressLen(const sockaddr_storage &addr);

bool setNonBlocking(net::SocketHandle fd);

/// Best-effort blocking send of the whole buffer. Handles EINTR and short writes.
template <typename SockPtrType>
bool sendAll(SockPtrType socket, const void *bytes, size_t size)
{
    if (!socket || (!bytes && size > 0))
    {
        return false;
    }

    const auto *data = static_cast<const char *>(bytes);
    size_t sendBytes = 0;
    while (sendBytes < size)
    {
        auto _sendBytes = socket->send(data + sendBytes, size - sendBytes);
        if (_sendBytes > 0)
        {
            sendBytes += static_cast<size_t>(_sendBytes);
            continue;
        }

        if (_sendBytes < 0)
        {
            auto errorCode = net::lastError();
            if (net::isInterrupted(errorCode))
            {
                continue;
            }
        }
        return false;
    }
    return true;
}
} // namespace SocketConfig

#endif
