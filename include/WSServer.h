#ifndef WS_SERVER_H
#define WS_SERVER_H

#include "HTTPReqMsgParser.h"
#include "WebSocketFrame.h"
#include "net/AsyncTcpServer.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

enum class WSMessageType
{
    Text = 0,
    Binary
};

struct WSMessage
{
    WSMessageType type = WSMessageType::Text;
    std::string data;
};

/**
 * RFC 6455 WebSocket server.
 *
 * Performs the HTTP upgrade handshake, handles fragmentation, ping/pong and
 * close frames, and rejects unmasked client frames. Callbacks run on the
 * loop thread.
 */
class WSServer : public net::AsyncTcpServer
{
  public:
    explicit WSServer(std::uint16_t port, net::ServerOptions options = {});
    ~WSServer() override = default;

    using net::AsyncTcpServer::loop;

    std::function<void(Connection &)> onOpen;
    std::function<void(Connection &)> onClose;
    std::function<void(Connection &, const std::string &)> onError;
    std::function<void(Connection &, WSMessage &)> onMessage;

    void sendText(Connection &connection, std::string_view text);
    void sendBinary(Connection &connection, std::string_view data);
    void sendPing(Connection &connection, std::string_view payload = {});
    void close(Connection &connection, std::uint16_t code = 1000, std::string_view reason = {});

    /// Upper bound for a complete (possibly fragmented) message.
    void setMaxMessageBytes(std::size_t bytes) noexcept;

  protected:
    void onConnectionOpen(Connection &connection) override;
    void onConnectionClose(Connection &connection) override;
    void onData(Connection &connection) override;

  private:
    struct ConnectionState
    {
        HTTPReqMsgParser handshake;
        bool handshaken = false;
        bool closeSent = false;
        bool fragmenting = false;
        ws::Opcode fragmentOpcode = ws::Opcode::Text;
        std::string fragmentPayload;
    };

    void performHandshake(Connection &connection, ConnectionState &state);
    void processFrames(Connection &connection, ConnectionState &state);
    void failHandshake(Connection &connection, int statusCode, const std::string &message);
    void failProtocol(Connection &connection, const std::string &reason, std::uint16_t code = 1002);
    void deliver(Connection &connection, ConnectionState &state, ws::Opcode opcode, std::string payload);

    std::unordered_map<net::SocketHandle, ConnectionState> states_;
    std::size_t maxMessageBytes_ = ws::kDefaultMaxPayload;
};

#endif
