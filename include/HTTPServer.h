#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include "HTTPRequest.h"
#include "HTTPResponse.h"
#include "HTTPReqMsgParser.h"
#include "net/AsyncTcpServer.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>

using LoopCallback = std::function<void(HTTPRequest &request, HTTPResponse &response)>;

/**
 * Non-blocking HTTP/1.1 server (keep-alive and pipelining supported).
 *
 * Handler runs on the loop thread. Throw an exception to produce a 500.
 * The handler may override the status line and headers; Connection and
 * Content-Length are managed by the server/serializer.
 */
class HTTPServer : public net::AsyncTcpServer
{
  public:
    explicit HTTPServer(std::uint16_t port, net::ServerOptions options = {});
    ~HTTPServer() override = default;

    using net::AsyncTcpServer::loop;

    /// Set the handler and run the blocking event loop.
    void loop(LoopCallback callback);
    void setHandler(LoopCallback callback);

  protected:
    void onConnectionOpen(Connection &connection) override;
    void onData(Connection &connection) override;
    void onConnectionClose(Connection &connection) override;

  private:
    struct ConnectionState
    {
        HTTPReqMsgParser parser;
        bool continueSent = false;
    };

    bool keepAlive(const HTTPRequest &request, const HTTPResponse &response) const;
    void sendError(Connection &connection, int statusCode, const std::string &message);
    void dispatch(Connection &connection, ConnectionState &state);

    LoopCallback handler_;
    std::unordered_map<net::SocketHandle, ConnectionState> states_;
};

#endif
