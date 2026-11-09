#ifndef UDP_SOCKET_H
#define UDP_SOCKET_H

#include "BasicSocket.h"
#include "UtilDef.h"

#include <tuple>
#include <vector>

class UDPSocket : public BasicSocket
{
  public:
    explicit UDPSocket(AddressFamily family = AddressFamily::IPV4)
        : BasicSocket(family == AddressFamily::IPV6 ? AF_INET6 : AF_INET, SocketType::UDP, family)
    {
    }

    UDPSocket(int domain, AddressFamily family) : BasicSocket(domain, SocketType::UDP, family) {}

    using RecvObjType = std::tuple<std::vector<Util::byte>, sockaddr_storage>;

    RecvObjType recvFrom();
    net::IoSize sendto(const void *buffer, size_t len, const sockaddr_storage &addr);
};

#endif
