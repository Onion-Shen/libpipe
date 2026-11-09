#include "net/AsyncTcpServer.h"

#include "net/Log.h"
#include "SocketConfig.h"
#include "UtilDef.h"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace net
{
void AsyncTcpServer::loop()
{
    if (running_.exchange(true))
    {
        throw std::logic_error("AsyncTcpServer::loop() is already running");
    }

    stopRequested_.store(false);
    try
    {
#ifdef _WIN32
        if (initIocp())
        {
            loopIocp();
            running_.store(false);
            return;
        }
        net::log(LogLevel::Warn, "IOCP unavailable; using readiness fallback");
#endif
        loopReadiness();
    }
    catch (...)
    {
        running_.store(false);
        throw;
    }
    running_.store(false);
}

void AsyncTcpServer::loopReadiness()
{
    if (!poller_.valid())
    {
        throw std::runtime_error("failed to create event poller");
    }

    if (!poller_.add(listener_->handle(), EventRead))
    {
        throw std::runtime_error("failed to register listener with event poller");
    }

    net::log(LogLevel::Info, std::string("server loop started (") + poller_.backendName() + ") on " +
                                 options_.bindAddress + ":" + std::to_string(listenPort_));

    std::vector<IoEvent> events;
    while (!stopRequested_.load())
    {
        auto timeout = static_cast<int>(std::max<long long>(options_.pollInterval.count(), 1));
        auto count = poller_.wait(events, timeout);
        if (count < 0)
        {
            net::log(LogLevel::Error, "event poller reported a fatal error; stopping");
            break;
        }

        for (const auto &event : events)
        {
            if (stopRequested_.load())
            {
                break;
            }
            handleEvent(event);
        }

        cleanupIdleConnections();
    }

    poller_.remove(listener_->handle());
    closeAllConnections();
    net::log(LogLevel::Info, "server loop stopped");
}

void AsyncTcpServer::acceptConnections()
{
    while (connections_.size() < options_.maxConnections)
    {
        std::shared_ptr<TCPSocket> client;
        try
        {
            client = listener_->accept();
        }
        catch (const std::exception &)
        {
            return;
        }

        if (!client)
        {
            return;
        }

        auto handle = client->handle();
        if (!net::setNonBlocking(handle))
        {
            client->close();
            continue;
        }
        client->setNoDelay();

        auto connection = std::make_shared<Connection>();
        connection->socket = std::move(client);
        connection->handleValue = handle;
        connection->lastActive = std::chrono::steady_clock::now();

        if (!poller_.add(handle, EventRead))
        {
            connection->socket->close();
            continue;
        }

        connections_[handle] = connection;
        net::log(LogLevel::Debug, "connection opened: handle=" +
                                      std::to_string(static_cast<unsigned long long>(handle)));
        onConnectionOpen(*connection);
    }
}

void AsyncTcpServer::handleEvent(const IoEvent &event)
{
    if (event.handle == listener_->handle())
    {
        if (event.flags & EventRead)
        {
            acceptConnections();
        }
        return;
    }

    auto iter = connections_.find(event.handle);
    if (iter == connections_.end())
    {
        return;
    }
    auto connection = iter->second;

    if (event.flags & EventRead)
    {
        readConnection(connection);
    }

    if (connection->closed)
    {
        return;
    }

    if (event.flags & EventWrite)
    {
        flushConnection(connection);
    }

    if (connection->closed)
    {
        return;
    }

    if (event.flags & EventError)
    {
        onConnectionError(*connection, net::lastError());
        dropConnection(connection);
        return;
    }

    if (event.flags & EventHangUp)
    {
        if (connection->peerClosed)
        {
            requestClose(*connection);
        }
        else if (!(event.flags & EventWrite))
        {
            // The peer may have half-closed; keep the read path until recv() returns 0.
            updateInterest(connection);
        }
    }
}

void AsyncTcpServer::readConnection(const ConnectionPtr &connection)
{
    std::array<char, 64 * 1024> buffer{};
    bool receivedAny = false;

    while (!connection->closed)
    {
        auto bytes = ::recv(connection->handle(), buffer.data(), static_cast<int>(buffer.size()), 0);
        if (bytes > 0)
        {
            if (connection->input.size() + static_cast<size_t>(bytes) > options_.maxInputBytes)
            {
                net::log(LogLevel::Warn, "connection input exceeded maxInputBytes; closing");
                dropConnection(connection);
                return;
            }

            connection->input.append(buffer.data(), static_cast<size_t>(bytes));
            receivedAny = true;
            connection->lastActive = std::chrono::steady_clock::now();
            continue;
        }

        if (bytes == 0)
        {
            connection->peerClosed = true;
            break;
        }

        auto errorCode = net::lastError();
        if (net::isWouldBlock(errorCode) || net::isInterrupted(errorCode))
        {
            break;
        }

        onConnectionError(*connection, errorCode);
        net::log(LogLevel::Debug, "connection read failed: " + net::errorString(errorCode));
        dropConnection(connection);
        return;
    }

    if (receivedAny && !connection->closed)
    {
        onData(*connection);
    }

    if (!connection->closed && connection->peerClosed)
    {
        requestClose(*connection);
    }
}

void AsyncTcpServer::flushConnection(const ConnectionPtr &connection)
{
    while (!connection->closed && connection->outputOffset < connection->output.size())
    {
        auto remaining = connection->output.size() - connection->outputOffset;
        auto sent = connection->socket->send(connection->output.data() + connection->outputOffset, remaining);
        if (sent > 0)
        {
            connection->outputOffset += static_cast<size_t>(sent);
            connection->lastActive = std::chrono::steady_clock::now();
            continue;
        }

        if (sent < 0)
        {
            auto errorCode = net::lastError();
            if (net::isWouldBlock(errorCode) || net::isInterrupted(errorCode))
            {
                break;
            }
        }

        dropConnection(connection);
        return;
    }

    if (connection->closed)
    {
        return;
    }

    if (connection->outputOffset >= connection->output.size())
    {
        connection->output.clear();
        connection->outputOffset = 0;

        if (connection->closeAfterWrite)
        {
            dropConnection(connection);
            return;
        }
    }

    updateInterest(connection);
}

void AsyncTcpServer::send(Connection &connection, std::string_view data)
{
    if (connection.closed || data.empty())
    {
        return;
    }

#ifdef _WIN32
    if (winImpl_)
    {
        sendWin(connection, data);
        return;
    }
#endif

    auto iter = connections_.find(connection.handle());
    if (iter == connections_.end())
    {
        return;
    }

    connection.output.append(data);
    flushConnection(iter->second);
}

void AsyncTcpServer::requestClose(Connection &connection, bool flushPending)
{
#ifdef _WIN32
    if (winImpl_)
    {
        requestCloseWin(connection, flushPending);
        return;
    }
#endif

    auto iter = connections_.find(connection.handle());
    if (iter == connections_.end())
    {
        return;
    }
    auto connectionPtr = iter->second;

    if (flushPending && connection.outputOffset < connection.output.size())
    {
        connection.closeAfterWrite = true;
        updateInterest(connectionPtr);
        return;
    }

    dropConnection(connectionPtr);
}

void AsyncTcpServer::closeNow(Connection &connection)
{
#ifdef _WIN32
    if (winImpl_)
    {
        closeNowWin(connection);
        return;
    }
#endif

    auto iter = connections_.find(connection.handle());
    if (iter == connections_.end())
    {
        return;
    }
    dropConnection(iter->second);
}

void AsyncTcpServer::updateInterest(const ConnectionPtr &connection)
{
    if (connection->closed)
    {
        return;
    }

    uint32_t flags = EventRead;
    if (connection->outputOffset < connection->output.size())
    {
        flags |= EventWrite;
    }
    poller_.modify(connection->handle(), flags);
}

void AsyncTcpServer::dropConnection(const ConnectionPtr &connection)
{
    if (!connection || connection->closed)
    {
        return;
    }

#ifdef _WIN32
    if (winImpl_)
    {
        dropConnectionWin(connection);
        return;
    }
#endif

    connection->closed = true;
    auto handle = connection->handle();
    poller_.remove(handle);
    connections_.erase(handle);

    if (connection->socket)
    {
        connection->socket->close();
    }

    net::log(LogLevel::Debug, "connection closed: handle=" +
                                  std::to_string(static_cast<unsigned long long>(handle)));
    onConnectionClose(*connection);
}

void AsyncTcpServer::cleanupIdleConnections()
{
#ifdef _WIN32
    if (winImpl_)
    {
        cleanupIdleConnectionsWin();
        return;
    }
#endif

    if (options_.idleTimeout.count() <= 0)
    {
        return;
    }

    auto now = std::chrono::steady_clock::now();
    std::vector<ConnectionPtr> expired;
    for (const auto &[handle, connection] : connections_)
    {
        (void)handle;
        if (now - connection->lastActive >= options_.idleTimeout)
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
        dropConnection(connection);
    }
}

void AsyncTcpServer::closeAllConnections()
{
#ifdef _WIN32
    if (winImpl_)
    {
        closeAllConnectionsWin();
        return;
    }
#endif

    std::vector<ConnectionPtr> all;
    all.reserve(connections_.size());
    for (auto &[handle, connection] : connections_)
    {
        (void)handle;
        all.push_back(connection);
    }

    for (const auto &connection : all)
    {
        dropConnection(connection);
    }
    connections_.clear();
}
} // namespace net
