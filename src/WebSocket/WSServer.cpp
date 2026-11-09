#include "WSServer.h"

#include "Crypto.h"
#include "HTTPCommon.h"
#include "HTTPResponse.h"
#include "net/Log.h"

#include <algorithm>
#include <utility>

namespace
{
constexpr std::string_view kWebSocketGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
constexpr std::size_t kMaxHandshakeBytes = 16u * 1024u;
} // namespace

WSServer::WSServer(std::uint16_t port, net::ServerOptions options) : net::AsyncTcpServer(port, std::move(options))
{
}

void WSServer::setMaxMessageBytes(std::size_t bytes) noexcept
{
    maxMessageBytes_ = bytes;
}

void WSServer::onConnectionOpen(Connection &connection)
{
    auto &state = states_[connection.handle()];
    state.handshake.setLimits(kMaxHandshakeBytes, 0);
}

void WSServer::onConnectionClose(Connection &connection)
{
    auto iter = states_.find(connection.handle());
    if (iter == states_.end())
    {
        return;
    }

    auto handshaken = iter->second.handshaken;
    states_.erase(iter);

    if (handshaken && onClose)
    {
        onClose(connection);
    }
}

void WSServer::onData(Connection &connection)
{
    if (connection.input.empty())
    {
        return;
    }

    auto iter = states_.find(connection.handle());
    if (iter == states_.end())
    {
        closeNow(connection);
        return;
    }

    if (!iter->second.handshaken)
    {
        performHandshake(connection, iter->second);
        return;
    }

    processFrames(connection, iter->second);
}

void WSServer::performHandshake(Connection &connection, ConnectionState &state)
{
    state.handshake.addToCache(connection.input);
    connection.input.clear();

    auto status = state.handshake.parse();
    if (status == HTTPReqMsgParser::Status::Incomplete)
    {
        return;
    }

    if (status == HTTPReqMsgParser::Status::Error)
    {
        failHandshake(connection, state.handshake.errorStatus() > 0 ? state.handshake.errorStatus() : 400,
                      state.handshake.errorMessage());
        return;
    }

    if (!http::iequals(state.handshake.method, "GET"))
    {
        failHandshake(connection, 405, "WebSocket handshake must use GET");
        return;
    }

    auto upgrade = http::findHeader(state.handshake.header, "Upgrade");
    auto connectionHeader = http::findHeader(state.handshake.header, "Connection");
    auto key = http::findHeader(state.handshake.header, "Sec-WebSocket-Key");
    auto version = http::findHeader(state.handshake.header, "Sec-WebSocket-Version");

    if (!upgrade || !http::containsToken(*upgrade, "websocket"))
    {
        failHandshake(connection, 400, "missing Upgrade: websocket");
        return;
    }

    if (!connectionHeader || !http::containsToken(*connectionHeader, "upgrade"))
    {
        failHandshake(connection, 400, "missing Connection: Upgrade");
        return;
    }

    if (!version || http::trim(*version) != "13")
    {
        failHandshake(connection, 426, "unsupported WebSocket version");
        return;
    }

    if (!key)
    {
        failHandshake(connection, 400, "missing Sec-WebSocket-Key");
        return;
    }

    auto trimmedKey = http::trim(*key);
    if (trimmedKey.size() != 24 || Crypto::b64decode(trimmedKey).size() != 16)
    {
        failHandshake(connection, 400, "invalid Sec-WebSocket-Key");
        return;
    }

    auto accept = Crypto::sha1Base64(trimmedKey + std::string(kWebSocketGuid));
    if (accept.empty())
    {
        failHandshake(connection, 500, "failed to compute Sec-WebSocket-Accept");
        return;
    }

    std::string response = "HTTP/1.1 101 Switching Protocols\r\n";
    response += "Upgrade: websocket\r\n";
    response += "Connection: Upgrade\r\n";
    response += "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
    send(connection, response);

    state.handshaken = true;

    if (onOpen)
    {
        onOpen(connection);
    }

    auto remaining = state.handshake.takeRemaining();
    if (!remaining.empty())
    {
        connection.input = std::move(remaining);
        processFrames(connection, state);
    }
}

void WSServer::processFrames(Connection &connection, ConnectionState &state)
{
    while (!connection.closed && !connection.input.empty())
    {
        auto result = ws::parseFrame(connection.input, true, maxMessageBytes_);
        if (result.status == ws::ParseStatus::Incomplete)
        {
            return;
        }

        if (result.status == ws::ParseStatus::Error)
        {
            failProtocol(connection, result.error);
            return;
        }

        connection.input.erase(0, result.consumed);
        auto &frame = result.frame;

        switch (frame.opcode)
        {
        case ws::Opcode::Close:
        {
            std::uint16_t code = 1000;
            std::string reason;
            if (frame.payload.size() == 1)
            {
                failProtocol(connection, "invalid close payload");
                return;
            }
            if (frame.payload.size() >= 2)
            {
                code = static_cast<std::uint16_t>((static_cast<std::uint8_t>(frame.payload[0]) << 8) |
                                                  static_cast<std::uint8_t>(frame.payload[1]));
                reason = frame.payload.substr(2);
                if (!ws::isValidCloseCode(code))
                {
                    failProtocol(connection, "invalid close code");
                    return;
                }
                if (!ws::isValidUtf8(reason))
                {
                    failProtocol(connection, "invalid close reason", 1007);
                    return;
                }
            }

            if (!state.closeSent)
            {
                state.closeSent = true;
                send(connection, ws::buildFrame(ws::Opcode::Close, ws::buildClosePayload(code, reason)));
            }
            requestClose(connection);
            return;
        }

        case ws::Opcode::Ping:
            send(connection, ws::buildFrame(ws::Opcode::Pong, frame.payload));
            break;

        case ws::Opcode::Pong:
            break;

        case ws::Opcode::Text:
        case ws::Opcode::Binary:
            if (state.fragmenting)
            {
                failProtocol(connection, "new data frame while fragmented message is open");
                return;
            }
            if (!frame.fin)
            {
                state.fragmenting = true;
                state.fragmentOpcode = frame.opcode;
                state.fragmentPayload = std::move(frame.payload);
                if (state.fragmentPayload.size() > maxMessageBytes_)
                {
                    failProtocol(connection, "message exceeds limit", 1009);
                    return;
                }
                break;
            }
            deliver(connection, state, frame.opcode, std::move(frame.payload));
            break;

        case ws::Opcode::Continuation:
            if (!state.fragmenting)
            {
                failProtocol(connection, "unexpected continuation frame");
                return;
            }
            if (state.fragmentPayload.size() + frame.payload.size() > maxMessageBytes_)
            {
                failProtocol(connection, "message exceeds limit", 1009);
                return;
            }
            state.fragmentPayload.append(frame.payload);
            if (frame.fin)
            {
                auto opcode = state.fragmentOpcode;
                auto payload = std::move(state.fragmentPayload);
                state.fragmenting = false;
                state.fragmentPayload.clear();
                deliver(connection, state, opcode, std::move(payload));
            }
            break;
        }
    }
}

void WSServer::deliver(Connection &connection, ConnectionState &state, ws::Opcode opcode, std::string payload)
{
    (void)state;

    if (opcode == ws::Opcode::Text && !ws::isValidUtf8(payload))
    {
        failProtocol(connection, "invalid UTF-8 in text message", 1007);
        return;
    }

    if (!onMessage)
    {
        return;
    }

    WSMessage message;
    message.type = (opcode == ws::Opcode::Text) ? WSMessageType::Text : WSMessageType::Binary;
    message.data = std::move(payload);
    onMessage(connection, message);
}

void WSServer::sendText(Connection &connection, std::string_view text)
{
    auto iter = states_.find(connection.handle());
    if (iter == states_.end() || !iter->second.handshaken || iter->second.closeSent)
    {
        return;
    }
    send(connection, ws::buildFrame(ws::Opcode::Text, text));
}

void WSServer::sendBinary(Connection &connection, std::string_view data)
{
    auto iter = states_.find(connection.handle());
    if (iter == states_.end() || !iter->second.handshaken || iter->second.closeSent)
    {
        return;
    }
    send(connection, ws::buildFrame(ws::Opcode::Binary, data));
}

void WSServer::sendPing(Connection &connection, std::string_view payload)
{
    auto iter = states_.find(connection.handle());
    if (iter == states_.end() || !iter->second.handshaken)
    {
        return;
    }
    send(connection, ws::buildFrame(ws::Opcode::Ping, payload.substr(0, ws::kMaxControlPayload)));
}

void WSServer::close(Connection &connection, std::uint16_t code, std::string_view reason)
{
    auto iter = states_.find(connection.handle());
    if (iter != states_.end() && iter->second.handshaken && !iter->second.closeSent)
    {
        iter->second.closeSent = true;
        send(connection, ws::buildFrame(ws::Opcode::Close, ws::buildClosePayload(code, reason)));
    }
    requestClose(connection);
}

void WSServer::failHandshake(Connection &connection, int statusCode, const std::string &message)
{
    net::log(net::LogLevel::Debug, "WebSocket handshake rejected: " + message);

    if (onError)
    {
        onError(connection, message);
    }

    HTTPResponse response;
    response.initParameter();
    response.setResponseLine("HTTP/1.1", statusCode);
    response.setContentType("text/plain; charset=utf-8");
    response.setBody(message.empty() ? http::reasonPhrase(statusCode) : message);
    response.addResponseHead("Connection", "close");
    if (statusCode == 426)
    {
        response.addResponseHead("Sec-WebSocket-Version", "13");
    }

    send(connection, response.toResponseMessage());
    requestClose(connection);
}

void WSServer::failProtocol(Connection &connection, const std::string &reason, std::uint16_t code)
{
    net::log(net::LogLevel::Debug, "WebSocket protocol error: " + reason);

    if (onError)
    {
        onError(connection, reason);
    }

    auto iter = states_.find(connection.handle());
    if (iter != states_.end() && iter->second.handshaken && !iter->second.closeSent)
    {
        iter->second.closeSent = true;
        send(connection, ws::buildFrame(ws::Opcode::Close, ws::buildClosePayload(code, reason)));
    }
    requestClose(connection);
}
