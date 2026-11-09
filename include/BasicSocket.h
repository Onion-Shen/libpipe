#ifndef BASIC_SOCKET_H
#define BASIC_SOCKET_H

#include "SocketConfig.h"

class BasicSocket
{
  public:
    BasicSocket(int domain, SocketType socktype, AddressFamily family);
    BasicSocket(net::SocketHandle socketfd, const sockaddr_storage &addr, SocketType socktype);
    virtual ~BasicSocket();

    BasicSocket(const BasicSocket &) = delete;
    BasicSocket &operator=(const BasicSocket &) = delete;
    BasicSocket(BasicSocket &&other) noexcept;
    BasicSocket &operator=(BasicSocket &&other) noexcept;

    bool close();
    bool bind(std::string address, int port);
    bool bindAddress(const sockaddr *addr, net::SockLen len);

    net::SocketHandle handle() const noexcept;
    bool setSocketOpt(int level, int opt, const void *val, net::SockLen len);
    bool setBlocking(bool block);
    bool setReuseAddress(bool enable = true);
    bool setNoDelay(bool enable = true);

    bool hasAddress() const noexcept;
    const sockaddr_storage &addressStorage() const noexcept;
    net::SockLen addressLength() const noexcept;

  public:
    int domain;
    SocketType socktype;
    AddressFamily addressFamily;
    // default 256
    long recvBuffSize = 256;

  protected:
    bool initSocketfd();
    bool initSockaddr(std::string address, int port);

    net::SocketHandle socketfd = net::kInvalidSocket;
    sockaddr_storage address{};
    bool hasAddressValue = false;
};

#endif
