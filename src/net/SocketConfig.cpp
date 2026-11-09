#include "SocketConfig.h"

#include "UtilDef.h"

#include <cstring>

addrinfo *SocketConfig::getAddressInfo(const std::string &address, const std::string &port, AddressFamily family,
                                       SocketType socktype)
{
    addrinfo hints{};
    hints.ai_family = addressFamilyRawValue(family);
    if (hints.ai_family == -1)
    {
        throwError("invalid address family");
    }

    hints.ai_socktype = socketTypeRawValue(socktype);
    if (hints.ai_socktype == -1)
    {
        throwError("invalid socket type");
    }

    const char *addr = nullptr;
    if (address.empty())
    {
        hints.ai_flags = AI_PASSIVE;
    }
    else
    {
        addr = address.c_str();
    }

    addrinfo *allAddressInfo = nullptr;
    auto result = ::getaddrinfo(addr, port.c_str(), &hints, &allAddressInfo);
    if (result != 0)
    {
        throwError("getaddrinfo error: " + std::string(gai_strerror(result)));
        return nullptr;
    }

    return allAddressInfo;
}

std::string SocketConfig::netAddressToHostAddress(const sockaddr &addr)
{
    if (addr.sa_family == AF_INET)
    {
        char src[INET_ADDRSTRLEN]{};
        const auto *ipv4 = reinterpret_cast<const sockaddr_in *>(&addr);
        if (::inet_ntop(AF_INET, &ipv4->sin_addr, src, sizeof(src)))
        {
            return std::string(src);
        }
    }
    else if (addr.sa_family == AF_INET6)
    {
        char src[INET6_ADDRSTRLEN]{};
        const auto *ipv6 = reinterpret_cast<const sockaddr_in6 *>(&addr);
        if (::inet_ntop(AF_INET6, &ipv6->sin6_addr, src, sizeof(src)))
        {
            return std::string(src);
        }
    }
    return std::string();
}

std::string SocketConfig::byteOrder()
{
    const uint16_t value = 0x0102;
    unsigned char bytes[sizeof(value)]{};
    std::memcpy(bytes, &value, sizeof(value));

    if (bytes[0] == 1 && bytes[1] == 2)
    {
        return "big endian";
    }
    if (bytes[0] == 2 && bytes[1] == 1)
    {
        return "little endian";
    }
    return "unknown";
}

bool SocketConfig::isIPV4Address(const std::string &address)
{
    sockaddr_in sa{};
    return ::inet_pton(AF_INET, address.c_str(), &sa.sin_addr) == 1;
}

bool SocketConfig::isIPV6Address(const std::string &address)
{
    sockaddr_in6 sa{};
    return ::inet_pton(AF_INET6, address.c_str(), &sa.sin6_addr) == 1;
}

int SocketConfig::socketTypeRawValue(const SocketType &type)
{
    switch (type)
    {
    case SocketType::TCP:
        return SOCK_STREAM;
    case SocketType::UDP:
        return SOCK_DGRAM;
    }
    return -1;
}

int SocketConfig::addressFamilyRawValue(const AddressFamily &family)
{
    switch (family)
    {
    case AddressFamily::Default:
        return AF_UNSPEC;
    case AddressFamily::IPV4:
        return AF_INET;
    case AddressFamily::IPV6:
        return AF_INET6;
    }
    return -1;
}

net::SockLen SocketConfig::addressLen(const sockaddr_storage &addr)
{
    if (addr.ss_family == AF_INET)
    {
        return static_cast<net::SockLen>(sizeof(sockaddr_in));
    }
    if (addr.ss_family == AF_INET6)
    {
        return static_cast<net::SockLen>(sizeof(sockaddr_in6));
    }
    return 0;
}

bool SocketConfig::setNonBlocking(net::SocketHandle fd)
{
    return net::setNonBlocking(fd, true);
}
