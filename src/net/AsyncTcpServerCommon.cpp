#include "net/AsyncTcpServer.h"

#include "net/Log.h"
#include "SocketConfig.h"

#include <stdexcept>
#include <utility>

namespace net
{
AsyncTcpServer::AsyncTcpServer(std::uint16_t port, ServerOptions options) : options_(std::move(options))
{
    if (!net::startup())
    {
        net::log(LogLevel::Error, "socket subsystem initialization failed");
        throw std::runtime_error("socket subsystem initialization failed");
    }

    listener_ = std::make_unique<TCPSocket>(options_.family);
    if (!listener_->setReuseAddress())
    {
        net::log(LogLevel::Error, "failed to set SO_REUSEADDR: " + net::errorString(net::lastError()));
        throw std::runtime_error("failed to set SO_REUSEADDR");
    }

    if (!listener_->bind(options_.bindAddress, port))
    {
        auto message = "bind() failed on " + options_.bindAddress + ":" + std::to_string(port) + ": " +
                       net::errorString(net::lastError());
        net::log(LogLevel::Error, message);
        throw std::runtime_error(message);
    }

    if (!listener_->listen(options_.backlog))
    {
        auto message = "listen() failed: " + net::errorString(net::lastError());
        net::log(LogLevel::Error, message);
        throw std::runtime_error(message);
    }

    if (!net::setNonBlocking(listener_->handle()))
    {
        net::log(LogLevel::Error, "failed to set listener non-blocking: " + net::errorString(net::lastError()));
        throw std::runtime_error("failed to set listener non-blocking");
    }

    sockaddr_storage localAddr{};
    SockLen localLen = sizeof(localAddr);
    if (::getsockname(listener_->handle(), reinterpret_cast<sockaddr *>(&localAddr), &localLen) == 0)
    {
        if (localAddr.ss_family == AF_INET)
        {
            listenPort_ = ntohs(reinterpret_cast<sockaddr_in *>(&localAddr)->sin_port);
        }
        else if (localAddr.ss_family == AF_INET6)
        {
            listenPort_ = ntohs(reinterpret_cast<sockaddr_in6 *>(&localAddr)->sin6_port);
        }
    }

    if (listenPort_ == 0)
    {
        listenPort_ = port;
    }

    net::log(LogLevel::Info, "listening on " + options_.bindAddress + ":" + std::to_string(listenPort_));
}

AsyncTcpServer::~AsyncTcpServer()
{
    stopRequested_.store(true);
    closeAllConnections();
}

void AsyncTcpServer::stop()
{
    stopRequested_.store(true);
    // Interrupt a blocked wait() so shutdown does not wait for pollInterval.
    poller_.wake();
}

bool AsyncTcpServer::isRunning() const noexcept
{
    return running_.load();
}

std::uint16_t AsyncTcpServer::port() const noexcept
{
    return listenPort_;
}

const ServerOptions &AsyncTcpServer::options() const noexcept
{
    return options_;
}

AsyncTcpServer::Connection *AsyncTcpServer::findConnection(SocketHandle handle)
{
    auto iter = connections_.find(handle);
    return iter == connections_.end() ? nullptr : iter->second.get();
}

const std::unordered_map<SocketHandle, AsyncTcpServer::ConnectionPtr> &AsyncTcpServer::connections() const noexcept
{
    return connections_;
}
} // namespace net
