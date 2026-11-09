#include "net/AsyncTcpServer.h"

#ifdef _WIN32

#include "net/IocpProactor.h"
#include "net/Log.h"

#include <mswsock.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <utility>

namespace net
{
namespace
{
constexpr std::size_t kAcceptAddressSize = sizeof(sockaddr_storage) + 16;
constexpr std::size_t kReadBufferSize = 64 * 1024;
} // namespace

struct AsyncTcpServer::WinServerImpl
{
    struct WinConnection
    {
        ConnectionPtr connection;
        std::array<char, kReadBufferSize> readBuffer{};
        std::string writeBuffer;
        std::size_t writeOffset = 0;
        std::size_t pendingOps = 0;
        bool reading = false;
        bool writing = false;
        bool closing = false;
    };

    explicit WinServerImpl(AsyncTcpServer &server) : owner(server) {}

    bool initialise();
    void run();

    void send(Connection &connection, std::string_view data);
    void requestClose(Connection &connection, bool flushPending);
    void closeNow(Connection &connection);
    void drop(const ConnectionPtr &connection);
    void cleanupIdle();
    void closeAll();

  private:
    void startAccept();
    void handleAccept(const IocpProactor::Completion &completion);
    void handleRead(const IocpProactor::Completion &completion);
    void handleWrite(const IocpProactor::Completion &completion);
    void handleCompletion(const IocpProactor::Completion &completion);
    void startRead(WinConnection &wc);
    void startWrite(WinConnection &wc);
    void releaseIfDone(WinConnection *wc);
    void drainCompletions();
    WinConnection *find(SocketHandle handle) const;

    AsyncTcpServer &owner;
    IocpProactor proactor;
    std::unordered_map<WinConnection *, std::unique_ptr<WinConnection>> owned;
    std::unordered_map<SocketHandle, WinConnection *> byHandle;
    std::array<char, 2 * kAcceptAddressSize> acceptBuffer{};
    SocketHandle acceptSocket = kInvalidSocket;
    bool acceptPending = false;
    bool acceptErrorLogged = false;
};

bool AsyncTcpServer::WinServerImpl::initialise()
{
    if (!proactor.valid())
    {
        net::log(LogLevel::Warn, "CreateIoCompletionPort failed: " + net::errorString(net::lastError()));
        return false;
    }

    if (!proactor.associate(owner.listener_->handle()))
    {
        net::log(LogLevel::Warn,
                 "failed to associate listener with IOCP: " + net::errorString(net::lastError()));
        return false;
    }

    net::log(LogLevel::Info, "IOCP proactor initialised");
    return true;
}

void AsyncTcpServer::WinServerImpl::run()
{
    net::log(LogLevel::Info, "server loop started (IOCP) on " + owner.options_.bindAddress + ":" +
                                 std::to_string(owner.listenPort_));

    while (!owner.stopRequested_.load())
    {
        if (!acceptPending && owner.connections_.size() < owner.options_.maxConnections)
        {
            startAccept();
        }

        IocpProactor::Completion completion;
        auto timeout = static_cast<int>(std::max<long long>(owner.options_.pollInterval.count(), 1));
        auto result = proactor.wait(completion, timeout);
        if (result < 0)
        {
            net::log(LogLevel::Error, "GetQueuedCompletionStatus failed; stopping server loop");
            break;
        }
        if (result > 0)
        {
            handleCompletion(completion);
        }

        cleanupIdle();
    }

    closeAll();
    drainCompletions();
    net::log(LogLevel::Info, "server loop stopped (IOCP)");
}

void AsyncTcpServer::WinServerImpl::startAccept()
{
    if (!net::isValid(acceptSocket))
    {
        acceptSocket = ::WSASocketW(owner.listener_->domain, SOCK_STREAM, IPPROTO_TCP, nullptr, 0,
                                    WSA_FLAG_OVERLAPPED);
        if (!net::isValid(acceptSocket))
        {
            if (!acceptErrorLogged)
            {
                net::log(LogLevel::Warn,
                         "WSASocket for accept failed: " + net::errorString(net::lastError()));
                acceptErrorLogged = true;
            }
            return;
        }
    }

    acceptPending = true;
    if (!proactor.postAccept(owner.listener_->handle(), acceptSocket, acceptBuffer.data(), acceptBuffer.size(),
                             nullptr))
    {
        acceptPending = false;
        net::closeSocket(acceptSocket);
        acceptSocket = kInvalidSocket;
        if (!acceptErrorLogged)
        {
            net::log(LogLevel::Warn, "AcceptEx failed: " + net::errorString(net::lastError()));
            acceptErrorLogged = true;
        }
    }
}

void AsyncTcpServer::WinServerImpl::handleAccept(const IocpProactor::Completion &completion)
{
    acceptPending = false;

    auto accepted = acceptSocket;
    acceptSocket = kInvalidSocket;
    if (!net::isValid(accepted))
    {
        return;
    }

    if (completion.error != 0)
    {
        net::closeSocket(accepted);
        net::log(LogLevel::Debug, "AcceptEx completion error: " + net::errorString(completion.error));
        return;
    }

    auto listenerHandle = owner.listener_->handle();
    if (::setsockopt(accepted, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT,
                     reinterpret_cast<const char *>(&listenerHandle), sizeof(listenerHandle)) != 0)
    {
        net::log(LogLevel::Warn,
                 "SO_UPDATE_ACCEPT_CONTEXT failed: " + net::errorString(net::lastError()));
        net::closeSocket(accepted);
        return;
    }

    sockaddr_storage remote{};
    SockLen remoteLength = sizeof(remote);
    if (::getpeername(accepted, reinterpret_cast<sockaddr *>(&remote), &remoteLength) != 0)
    {
        net::log(LogLevel::Warn, "getpeername failed: " + net::errorString(net::lastError()));
        net::closeSocket(accepted);
        return;
    }

    auto socket = std::make_shared<TCPSocket>(accepted, remote);
    socket->setNoDelay();

    if (owner.connections_.size() >= owner.options_.maxConnections)
    {
        net::log(LogLevel::Warn, "accept dropped: maxConnections reached");
        socket->close();
        return;
    }

    if (!proactor.associate(accepted))
    {
        net::log(LogLevel::Warn,
                 "failed to associate client with IOCP: " + net::errorString(net::lastError()));
        socket->close();
        return;
    }

    auto connection = std::make_shared<Connection>();
    connection->socket = std::move(socket);
    connection->handleValue = connection->socket->handle();
    connection->lastActive = std::chrono::steady_clock::now();

    auto wc = std::make_unique<WinConnection>();
    wc->connection = connection;
    auto *raw = wc.get();
    owned[raw] = std::move(wc);
    byHandle[connection->handle()] = raw;
    owner.connections_[connection->handle()] = connection;

    net::log(LogLevel::Debug, "connection opened: handle=" +
                                  std::to_string(static_cast<unsigned long long>(connection->handle())));
    owner.onConnectionOpen(*connection);
    startRead(*raw);
}

void AsyncTcpServer::WinServerImpl::startRead(WinConnection &wc)
{
    if (wc.closing || wc.reading || wc.connection->closed)
    {
        return;
    }

    wc.reading = true;
    ++wc.pendingOps;
    if (!proactor.postRead(wc.connection->handle(), wc.readBuffer.data(), wc.readBuffer.size(), &wc))
    {
        wc.reading = false;
        --wc.pendingOps;
        net::log(LogLevel::Warn, "WSARecv failed: " + net::errorString(net::lastError()));
        drop(wc.connection);
    }
}

void AsyncTcpServer::WinServerImpl::handleRead(const IocpProactor::Completion &completion)
{
    auto *wc = static_cast<WinConnection *>(completion.token);
    if (!wc)
    {
        return;
    }

    wc->reading = false;
    if (wc->pendingOps > 0)
    {
        --wc->pendingOps;
    }

    if (wc->closing)
    {
        releaseIfDone(wc);
        return;
    }

    if (completion.error != 0)
    {
        if (completion.error == WSA_OPERATION_ABORTED)
        {
            releaseIfDone(wc);
            return;
        }
        net::log(LogLevel::Warn, "read failed: " + net::errorString(completion.error));
        owner.onConnectionError(*wc->connection, completion.error);
        drop(wc->connection);
        return;
    }

    auto connection = wc->connection;
    auto handle = connection->handle();

    if (completion.bytes == 0)
    {
        connection->peerClosed = true;
        owner.requestClose(*connection);
        return;
    }

    if (connection->input.size() + completion.bytes > owner.options_.maxInputBytes)
    {
        net::log(LogLevel::Warn, "connection input exceeded maxInputBytes; closing");
        drop(connection);
        return;
    }

    connection->input.append(wc->readBuffer.data(), completion.bytes);
    connection->lastActive = std::chrono::steady_clock::now();

    owner.onData(*connection);

    if (connection->closed || connection->peerClosed)
    {
        return;
    }

    // User callbacks may have closed the connection and released its state.
    if (auto *current = find(handle))
    {
        startRead(*current);
    }
}

void AsyncTcpServer::WinServerImpl::startWrite(WinConnection &wc)
{
    if (wc.writing || wc.closing || wc.connection->closed)
    {
        return;
    }

    if (wc.writeBuffer.empty())
    {
        if (wc.connection->output.empty())
        {
            if (wc.connection->closeAfterWrite)
            {
                drop(wc.connection);
            }
            return;
        }
        wc.writeBuffer.swap(wc.connection->output);
        wc.writeOffset = 0;
    }

    if (wc.writeOffset >= wc.writeBuffer.size())
    {
        wc.writeBuffer.clear();
        wc.writeOffset = 0;
        return;
    }

    wc.writing = true;
    ++wc.pendingOps;
    auto handle = wc.connection->handle();
    auto remaining = wc.writeBuffer.size() - wc.writeOffset;
    if (!proactor.postWrite(handle, wc.writeBuffer.data() + wc.writeOffset, remaining, &wc))
    {
        wc.writing = false;
        --wc.pendingOps;
        net::log(LogLevel::Warn, "WSASend failed: " + net::errorString(net::lastError()));
        drop(wc.connection);
    }
}

void AsyncTcpServer::WinServerImpl::handleWrite(const IocpProactor::Completion &completion)
{
    auto *wc = static_cast<WinConnection *>(completion.token);
    if (!wc)
    {
        return;
    }

    wc->writing = false;
    if (wc->pendingOps > 0)
    {
        --wc->pendingOps;
    }

    if (wc->closing)
    {
        releaseIfDone(wc);
        return;
    }

    if (completion.error != 0)
    {
        if (completion.error == WSA_OPERATION_ABORTED)
        {
            releaseIfDone(wc);
            return;
        }
        net::log(LogLevel::Warn, "write failed: " + net::errorString(completion.error));
        owner.onConnectionError(*wc->connection, completion.error);
        drop(wc->connection);
        return;
    }

    wc->writeOffset += completion.bytes;
    wc->connection->lastActive = std::chrono::steady_clock::now();

    if (wc->writeOffset < wc->writeBuffer.size())
    {
        if (completion.bytes == 0)
        {
            net::log(LogLevel::Warn, "WSASend made no progress; closing connection");
            drop(wc->connection);
            return;
        }
        startWrite(*wc);
        return;
    }

    wc->writeBuffer.clear();
    wc->writeOffset = 0;

    if (!wc->connection->output.empty())
    {
        startWrite(*wc);
        return;
    }

    if (wc->connection->closeAfterWrite)
    {
        drop(wc->connection);
    }
}

void AsyncTcpServer::WinServerImpl::handleCompletion(const IocpProactor::Completion &completion)
{
    switch (completion.type)
    {
    case IocpProactor::OpType::Accept:
        handleAccept(completion);
        break;
    case IocpProactor::OpType::Read:
        handleRead(completion);
        break;
    case IocpProactor::OpType::Write:
        handleWrite(completion);
        break;
    case IocpProactor::OpType::Wake:
        break;
    }
}

AsyncTcpServer::WinServerImpl::WinConnection *AsyncTcpServer::WinServerImpl::find(SocketHandle handle) const
{
    auto iter = byHandle.find(handle);
    return iter == byHandle.end() ? nullptr : iter->second;
}

void AsyncTcpServer::WinServerImpl::send(Connection &connection, std::string_view data)
{
    auto *wc = find(connection.handle());
    if (!wc || wc->closing || data.empty())
    {
        return;
    }

    connection.output.append(data);
    startWrite(*wc);
}

void AsyncTcpServer::WinServerImpl::requestClose(Connection &connection, bool flushPending)
{
    auto *wc = find(connection.handle());
    if (!wc || wc->closing)
    {
        return;
    }

    auto pendingOutput = wc->writing || !wc->writeBuffer.empty() || !connection.output.empty();
    if (flushPending && pendingOutput)
    {
        connection.closeAfterWrite = true;
        startWrite(*wc);
        return;
    }

    drop(wc->connection);
}

void AsyncTcpServer::WinServerImpl::closeNow(Connection &connection)
{
    auto *wc = find(connection.handle());
    if (wc)
    {
        drop(wc->connection);
    }
}

void AsyncTcpServer::WinServerImpl::drop(const ConnectionPtr &connection)
{
    if (!connection || connection->closed)
    {
        return;
    }

    auto handle = connection->handle();
    connection->closed = true;
    owner.connections_.erase(handle);

    auto *wc = find(handle);
    if (!wc)
    {
        owner.onConnectionClose(*connection);
        return;
    }

    wc->closing = true;
    byHandle.erase(handle);
    proactor.cancel(handle);
    if (connection->socket)
    {
        connection->socket->close();
    }
    releaseIfDone(wc);
}

void AsyncTcpServer::WinServerImpl::releaseIfDone(WinConnection *wc)
{
    if (!wc || !wc->closing || wc->pendingOps != 0)
    {
        return;
    }

    auto connection = wc->connection;
    net::log(LogLevel::Debug, "connection closed: handle=" +
                                  std::to_string(static_cast<unsigned long long>(connection->handle())));
    owner.onConnectionClose(*connection);
    owned.erase(wc);
}

void AsyncTcpServer::WinServerImpl::cleanupIdle()
{
    if (owner.options_.idleTimeout.count() <= 0)
    {
        return;
    }

    auto now = std::chrono::steady_clock::now();
    std::vector<ConnectionPtr> expired;
    for (const auto &[handle, connection] : owner.connections_)
    {
        (void)handle;
        if (now - connection->lastActive >= owner.options_.idleTimeout)
        {
            expired.push_back(connection);
        }
    }

    if (!expired.empty())
    {
        net::log(LogLevel::Debug, "closing " + std::to_string(expired.size()) + " idle connection(s)");
    }

    for (const auto &connection : expired)
    {
        drop(connection);
    }
}

void AsyncTcpServer::WinServerImpl::closeAll()
{
    if (net::isValid(acceptSocket))
    {
        proactor.cancel(owner.listener_->handle());
        net::closeSocket(acceptSocket);
        acceptSocket = kInvalidSocket;
    }
    acceptPending = false;

    std::vector<ConnectionPtr> all;
    all.reserve(owner.connections_.size());
    for (const auto &[handle, connection] : owner.connections_)
    {
        (void)handle;
        all.push_back(connection);
    }

    for (const auto &connection : all)
    {
        drop(connection);
    }
}

void AsyncTcpServer::WinServerImpl::drainCompletions()
{
    IocpProactor::Completion completion;
    while (proactor.wait(completion, 0) > 0)
    {
        handleCompletion(completion);
    }
}

bool AsyncTcpServer::initIocp()
{
    auto impl = std::make_unique<WinServerImpl>(*this);
    if (!impl->initialise())
    {
        return false;
    }
    winImpl_ = std::move(impl);
    return true;
}

void AsyncTcpServer::loopIocp()
{
    winImpl_->run();
}

void AsyncTcpServer::sendWin(Connection &connection, std::string_view data)
{
    winImpl_->send(connection, data);
}

void AsyncTcpServer::requestCloseWin(Connection &connection, bool flushPending)
{
    winImpl_->requestClose(connection, flushPending);
}

void AsyncTcpServer::closeNowWin(Connection &connection)
{
    winImpl_->closeNow(connection);
}

void AsyncTcpServer::dropConnectionWin(const ConnectionPtr &connection)
{
    winImpl_->drop(connection);
}

void AsyncTcpServer::cleanupIdleConnectionsWin()
{
    winImpl_->cleanupIdle();
}

void AsyncTcpServer::closeAllConnectionsWin()
{
    winImpl_->closeAll();
}
} // namespace net

#endif // _WIN32
