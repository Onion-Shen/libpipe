#ifndef BIO_SOCKET_H
#define BIO_SOCKET_H

#include "net/Platform.h"

#include <openssl/bio.h>
#include <openssl/ssl.h>

#include <string>
#include <vector>

#include "UtilDef.h"

class BIOSocket
{
  public:
    explicit BIOSocket(bool isViaSSL = false);
    ~BIOSocket();

    BIOSocket(const BIOSocket &) = delete;
    BIOSocket &operator=(const BIOSocket &) = delete;

    bool connect(std::string host, std::string port);
    net::IoSize send(const void *buffer, size_t len);
    std::vector<Util::byte> receive(int recvBufSize = 512);
    bool close();

    bool setSocketOpt(int level, int opt, const void *val, net::SockLen len);
    bool setBlocking(bool block);

  private:
    SSL *ssl = nullptr;
    SSL_CTX *sslCtx = nullptr;
    BIO *socketBIO = nullptr;

    bool isViaSSL = false;
};

#endif
