#ifndef LIBPIPE_NET_ASYNC_TCP_SERVER_H
#define LIBPIPE_NET_ASYNC_TCP_SERVER_H

#include "TCPSocket.h"
#include "net/EventPoller.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace net
{
struct ServerOptions
{
    std::string bindAddress = "127.0.0.1";
    AddressFamily family = AddressFamily::IPV4;
    int backlog = 128;
    std::size_t maxConnections = 1024;
    std::size_t maxInputBytes = 16u * 1024u * 1024u;
    /// Maximum protocol message/body size enforced by the derived server.
    std::size_t maxBodyBytes = 8u * 1024u * 1024u;
    std::chrono::milliseconds idleTimeout{60000};
    /// Granularity used to check stop requests and idle connections.
    std::chrono::milliseconds pollInterval{100};
};

/**
 * Single-threaded non-blocking TCP server.
 *
 * A derived class implements the protocol in onData() and owns all protocol
 * state. All callbacks and send/close helpers must be used from the loop
 * thread only.
 */
class AsyncTcpServer
{
  public:
    AsyncTcpServer(std::uint16_t port, ServerOptions options = {});
    virtual ~AsyncTcpServer();

    AsyncTcpServer(const AsyncTcpServer &) = delete;
    AsyncTcpServer &operator=(const AsyncTcpServer &) = delete;

    /// Blocking event loop. Returns after stop() is called or a fatal loop error occurs.
    void loop();
    /// Thread-safe shutdown request. The loop notices it within pollInterval.
    void stop();
    bool isRunning() const noexcept;

    /// Actual bound port (useful when constructed with port 0).
    std::uint16_t port() const noexcept;
    const ServerOptions &options() const noexcept;

  public:
    struct Connection
    {
        std::shared_ptr<TCPSocket> socket;
        std::string input;
        std::string output;
        std::size_t outputOffset = 0;
        bool closeAfterWrite = false;
        bool peerClosed = false;
        bool closed = false;
        std::chrono::steady_clock::time_point lastActive = std::chrono::steady_clock::now();
        /// Original descriptor, kept valid after the socket is closed so close
        /// callbacks can still identify the connection.
        SocketHandle handleValue = kInvalidSocket;

        SocketHandle handle() const noexcept
        {
            if (socket && socket->handle() != kInvalidSocket)
            {
                return socket->handle();
            }
            return handleValue;
        }
    };

    using ConnectionPtr = std::shared_ptr<Connection>;

  protected:
    virtual void onConnectionOpen(Connection &) {}
    virtual void onData(Connection &) = 0;
    virtual void onConnectionClose(Connection &) {}
    virtual void onConnectionError(Connection &, int errorCode)
    {
        (void)errorCode;
    }

    /// Queue data and try to flush immediately.
    void send(Connection &connection, std::string_view data);
    /// Close gracefully after pending output is flushed.
    void requestClose(Connection &connection, bool flushPending = true);
    /// Close immediately, discarding pending output.
    void closeNow(Connection &connection);

    Connection *findConnection(SocketHandle handle);
    const std::unordered_map<SocketHandle, ConnectionPtr> &connections() const noexcept;

  private:
    void acceptConnections();
    void handleEvent(const IoEvent &event);
    void readConnection(const ConnectionPtr &connection);
    void flushConnection(const ConnectionPtr &connection);
    void updateInterest(const ConnectionPtr &connection);
    void loopReadiness();

    void dropConnection(const ConnectionPtr &connection);
    void cleanupIdleConnections();
    void closeAllConnections();

#ifdef _WIN32
    bool initIocp();
    void loopIocp();
    void sendWin(Connection &connection, std::string_view data);
    void requestCloseWin(Connection &connection, bool flushPending);
    void closeNowWin(Connection &connection);
    void dropConnectionWin(const ConnectionPtr &connection);
    void cleanupIdleConnectionsWin();
    void closeAllConnectionsWin();
    struct WinServerImpl;
    std::unique_ptr<WinServerImpl> winImpl_;
#endif

    std::uint16_t listenPort_ = 0;
    ServerOptions options_;
    std::unique_ptr<TCPSocket> listener_;
    EventPoller poller_;
    std::unordered_map<SocketHandle, ConnectionPtr> connections_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
};
} // namespace net

#endif
