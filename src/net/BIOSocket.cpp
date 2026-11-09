#include "BIOSocket.h"

#include <openssl/err.h>
#include <openssl/x509v3.h>

#include <algorithm>

BIOSocket::BIOSocket(bool _isViaSSL) : isViaSSL(_isViaSSL)
{
}

BIOSocket::~BIOSocket()
{
    close();

    if (ssl)
    {
        SSL_free(ssl);
        ssl = nullptr;
    }

    if (sslCtx)
    {
        SSL_CTX_free(sslCtx);
        sslCtx = nullptr;
    }

    if (socketBIO)
    {
        if (!isViaSSL)
        {
            BIO_free_all(socketBIO);
        }
        socketBIO = nullptr;
    }
}

bool BIOSocket::close()
{
    if (!isViaSSL || !ssl)
    {
        return true;
    }

    auto code = SSL_shutdown(ssl);
    if (code == -1)
    {
        auto error = ERR_reason_error_string(ERR_get_error());
        if (error)
        {
            throwError("SSL_shutdown() error: " + std::string(error));
        }
        return false;
    }
    return true;
}

bool BIOSocket::connect(std::string host, std::string port)
{
    auto hostPort = host + ":" + port;

    if (isViaSSL)
    {
        sslCtx = SSL_CTX_new(TLS_client_method());
        if (!sslCtx)
        {
            throwError("SSL_CTX_new() failed");
            return false;
        }

        socketBIO = BIO_new_ssl_connect(sslCtx);
        if (!socketBIO)
        {
            throwError("BIO_new_ssl_connect() failed");
            return false;
        }

        BIO_get_ssl(socketBIO, &ssl);
        if (!ssl)
        {
            throwError("BIO_get_ssl() failed");
            return false;
        }

        SSL_set_mode(ssl, SSL_MODE_AUTO_RETRY);
        SSL_set_tlsext_host_name(ssl, host.c_str());
        BIO_set_conn_hostname(socketBIO, hostPort.c_str());
    }
    else
    {
        socketBIO = BIO_new_connect(hostPort.c_str());
        if (!socketBIO)
        {
            throwError("BIO_new_connect() failed");
            return false;
        }
    }

    if (BIO_do_connect(socketBIO) <= 0)
    {
        auto error = ERR_reason_error_string(ERR_get_error());
        throwError("BIO_do_connect() error: " + std::string(error ? error : "unknown"));
        return false;
    }

    return true;
}

net::IoSize BIOSocket::send(const void *buffer, size_t len)
{
    if (!buffer || len == 0)
    {
        return 0;
    }

    if (!socketBIO)
    {
        throwError("socket bio is null");
    }

    return BIO_write(socketBIO, buffer, static_cast<int>(len));
}

std::vector<Util::byte> BIOSocket::receive(int recvBufSize)
{
    if (!socketBIO)
    {
        throwError("socket bio is null");
    }

    std::vector<Util::byte> buffer(static_cast<size_t>(std::max(recvBufSize, 1)));
    auto bytes = BIO_read(socketBIO, buffer.data(), recvBufSize);
    if (bytes <= 0)
    {
        return {};
    }

    buffer.resize(static_cast<size_t>(bytes));
    return buffer;
}

bool BIOSocket::setSocketOpt(int item, int opt, const void *val, net::SockLen len)
{
    int fd = 0;
    if (!socketBIO || BIO_get_fd(socketBIO, &fd) < 0 || fd <= 0)
    {
        return false;
    }
    return ::setsockopt(fd, item, opt, static_cast<const char *>(val), len) == 0;
}

bool BIOSocket::setBlocking(bool block)
{
    int fd = 0;
    if (!socketBIO || BIO_get_fd(socketBIO, &fd) < 0 || fd <= 0)
    {
        return false;
    }
    return net::setNonBlocking(fd, !block);
}
