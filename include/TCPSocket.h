#ifndef TCP_SOCKET_H
#define TCP_SOCKET_H

#include "BasicSocket.h"
#include "UtilDef.h"

#include <cstdint>
#include <memory>
#include <vector>

class TCPSocket : public BasicSocket
{
  public:
    explicit TCPSocket(AddressFamily family = AddressFamily::IPV4)
        : BasicSocket(family == AddressFamily::IPV6 ? AF_INET6 : AF_INET, SocketType::TCP, family)
    {
    }

    TCPSocket(int domain, AddressFamily family) : BasicSocket(domain, SocketType::TCP, family) {}

    TCPSocket(net::SocketHandle fd, const sockaddr_storage &addr) : BasicSocket(fd, addr, SocketType::TCP) {}

  public:
    bool listen(int backlog = SOMAXCONN);
    bool connect(std::string address, int port);

    net::IoSize send(const void *buffer, size_t len);
    bool sendAll(const void *buffer, size_t len);

    net::IoSize receive(void *buffer, size_t len);
    net::IoSize receive(std::vector<Util::byte> &ref);
    std::vector<Util::byte> receive();

    std::shared_ptr<TCPSocket> accept();
};

#endif
