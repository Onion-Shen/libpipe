#include "BasicSocket.h"

#include "UtilDef.h"

#include <algorithm>
#include <cstring>
#include <utility>

#ifndef _WIN32
#include <netinet/tcp.h>
#endif

namespace
{
AddressFamily familyFromDomain(int domain)
{
    if (domain == AF_INET6)
    {
        return AddressFamily::IPV6;
    }
    return AddressFamily::IPV4;
}
} // namespace

BasicSocket::BasicSocket(int _domain, SocketType _socktype, AddressFamily _family)
    : domain(_domain), socktype(_socktype), addressFamily(_family)
{
    net::startup();

    if (addressFamily == AddressFamily::Default)
    {
        addressFamily = familyFromDomain(domain);
    }

    if (!initSocketfd())
    {
        throwError("socket() error: " + net::errorString(net::lastError()));
    }
}

BasicSocket::BasicSocket(net::SocketHandle fd, const sockaddr_storage &addr, SocketType _socktype)
    : socktype(_socktype)
{
    net::startup();

    if (!net::isValid(fd))
    {
        throwError("invalid socket fd");
    }

    socketfd = fd;
    net::suppressSigpipe(socketfd);
    address = addr;
    hasAddressValue = true;
    addressFamily = familyFromDomain(addr.ss_family);
    domain = addr.ss_family;
}

BasicSocket::~BasicSocket()
{
    close();
}

BasicSocket::BasicSocket(BasicSocket &&other) noexcept
    : domain(other.domain),
      socktype(other.socktype),
      addressFamily(other.addressFamily),
      recvBuffSize(other.recvBuffSize),
      socketfd(other.socketfd),
      address(other.address),
      hasAddressValue(other.hasAddressValue)
{
    other.socketfd = net::kInvalidSocket;
}

BasicSocket &BasicSocket::operator=(BasicSocket &&other) noexcept
{
    if (this != &other)
    {
        close();

        domain = other.domain;
        socktype = other.socktype;
        addressFamily = other.addressFamily;
        recvBuffSize = other.recvBuffSize;
        socketfd = other.socketfd;
        address = other.address;
        hasAddressValue = other.hasAddressValue;

        other.socketfd = net::kInvalidSocket;
    }
    return *this;
}

bool BasicSocket::initSocketfd()
{
    auto type = SocketConfig::socketTypeRawValue(socktype);
    auto fd = ::socket(domain, type, 0);
    if (!net::isValid(fd))
    {
        return false;
    }

    socketfd = fd;
    net::suppressSigpipe(socketfd);
    return true;
}

bool BasicSocket::close()
{
    if (!net::isValid(socketfd))
    {
        return true;
    }

    net::closeSocket(socketfd);
    socketfd = net::kInvalidSocket;
    return true;
}

bool BasicSocket::bind(std::string addressValue, int port)
{
    if (!net::isValid(socketfd))
    {
        throwError("invalid socket fd");
    }

    if (!hasAddressValue && !initSockaddr(std::move(addressValue), port))
    {
        return false;
    }

    auto *addr = reinterpret_cast<const sockaddr *>(&address);
    return bindAddress(addr, addressLength());
}

bool BasicSocket::bindAddress(const sockaddr *addr, net::SockLen len)
{
    if (!net::isValid(socketfd) || !addr || len == 0)
    {
        return false;
    }
    return ::bind(socketfd, addr, len) == 0;
}

bool BasicSocket::initSockaddr(std::string addressValue, int port)
{
    addrinfo *addressList = nullptr;
    try
    {
        addressList = SocketConfig::getAddressInfo(addressValue, std::to_string(port), addressFamily, socktype);
    }
    catch (const std::exception &)
    {
        return false;
    }

    bool found = false;
    for (auto *item = addressList; item != nullptr; item = item->ai_next)
    {
        if (item->ai_addrlen > sizeof(sockaddr_storage))
        {
            continue;
        }

        std::memset(&address, 0, sizeof(address));
        std::memcpy(&address, item->ai_addr, item->ai_addrlen);
        hasAddressValue = true;
        found = true;
        break;
    }

    if (addressList)
    {
        freeaddrinfo(addressList);
    }
    return found;
}

net::SocketHandle BasicSocket::handle() const noexcept
{
    return socketfd;
}

bool BasicSocket::setSocketOpt(int level, int opt, const void *val, net::SockLen len)
{
    if (!net::isValid(socketfd))
    {
        return false;
    }
    return ::setsockopt(socketfd, level, opt, static_cast<const char *>(val), len) == 0;
}

bool BasicSocket::setBlocking(bool block)
{
    if (!net::isValid(socketfd))
    {
        return false;
    }
    return net::setNonBlocking(socketfd, !block);
}

bool BasicSocket::setReuseAddress(bool enable)
{
    int yes = enable ? 1 : 0;
    return setSocketOpt(SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
}

bool BasicSocket::setNoDelay(bool enable)
{
    int yes = enable ? 1 : 0;
    return setSocketOpt(IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
}

bool BasicSocket::hasAddress() const noexcept
{
    return hasAddressValue;
}

const sockaddr_storage &BasicSocket::addressStorage() const noexcept
{
    return address;
}

net::SockLen BasicSocket::addressLength() const noexcept
{
    return SocketConfig::addressLen(address);
}
