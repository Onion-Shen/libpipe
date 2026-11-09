#include "HTTPServer.h"

#include "HTTPCommon.h"

#include <exception>
#include <utility>

namespace
{
constexpr std::size_t kMaxHeaderBytes = 64u * 1024u;
} // namespace

HTTPServer::HTTPServer(std::uint16_t port, net::ServerOptions options)
    : net::AsyncTcpServer(port, std::move(options))
{
}

void HTTPServer::setHandler(LoopCallback callback)
{
    handler_ = std::move(callback);
}

void HTTPServer::loop(LoopCallback callback)
{
    setHandler(std::move(callback));
    net::AsyncTcpServer::loop();
}

void HTTPServer::onConnectionOpen(Connection &connection)
{
    auto &state = states_[connection.handle()];
    state.parser.setLimits(kMaxHeaderBytes, options().maxBodyBytes);
}

void HTTPServer::onConnectionClose(Connection &connection)
{
    states_.erase(connection.handle());
}

void HTTPServer::onData(Connection &connection)
{
    auto iter = states_.find(connection.handle());
    if (iter == states_.end())
    {
        closeNow(connection);
        return;
    }

    auto &state = iter->second;
    state.parser.addToCache(connection.input);
    connection.input.clear();

    dispatch(connection, state);
}

void HTTPServer::dispatch(Connection &connection, ConnectionState &state)
{
    while (!connection.closed)
    {
        auto status = state.parser.parse();

        if (status == HTTPReqMsgParser::Status::Incomplete)
        {
            if (!state.continueSent)
            {
                auto expect = http::findHeader(state.parser.header, "Expect");
                if (expect && http::containsToken(*expect, "100-continue"))
                {
                    state.continueSent = true;
                    send(connection, "HTTP/1.1 100 Continue\r\n\r\n");
                }
            }
            return;
        }

        if (status == HTTPReqMsgParser::Status::Error)
        {
            auto errorStatus = state.parser.errorStatus();
            sendError(connection, errorStatus > 0 ? errorStatus : 400, state.parser.errorMessage());
            return;
        }

        HTTPRequest request;
        state.parser.msg2req(request);
        state.continueSent = false;

        HTTPResponse response;
        response.initParameter();
        response.setResponseLine(request.version.empty() ? "HTTP/1.1" : request.version, 200);

        try
        {
            if (handler_)
            {
                handler_(request, response);
            }
        }
        catch (const std::exception &)
        {
            response.initParameter();
            response.setResponseLine("HTTP/1.1", 500);
            response.setContentType("text/plain; charset=utf-8");
            response.setBody("Internal Server Error");
        }

        const auto isKeepAlive = keepAlive(request, response);
        response.addResponseHead("Connection", isKeepAlive ? "keep-alive" : "close");

        const bool isHead = http::iequals(request.method, "HEAD");
        send(connection, response.toResponseMessage(isHead));

        if (!isKeepAlive)
        {
            requestClose(connection);
            return;
        }
    }
}

bool HTTPServer::keepAlive(const HTTPRequest &request, const HTTPResponse &response) const
{
    if (auto responseConnection = response.headerValue("Connection"))
    {
        if (http::containsToken(*responseConnection, "close"))
        {
            return false;
        }
    }

    auto requestConnection = request.headerValue("Connection");
    if (requestConnection && http::containsToken(*requestConnection, "close"))
    {
        return false;
    }

    if (http::iequals(request.version, "HTTP/1.0"))
    {
        return requestConnection && http::containsToken(*requestConnection, "keep-alive");
    }

    return true;
}

void HTTPServer::sendError(Connection &connection, int statusCode, const std::string &message)
{
    HTTPResponse response;
    response.initParameter();
    response.setResponseLine("HTTP/1.1", statusCode);
    response.setContentType("text/plain; charset=utf-8");
    response.setBody(message.empty() ? http::reasonPhrase(statusCode) : message);
    response.addResponseHead("Connection", "close");

    send(connection, response.toResponseMessage());
    requestClose(connection);
}
