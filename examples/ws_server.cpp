#include "WSServer.h"
#include "net/Log.h"

#include <cstdint>
#include <cstdlib>
#include <string>

int main(int argc, char **argv)
{
    std::uint16_t port = 9002;
    if (argc > 1)
    {
        port = static_cast<std::uint16_t>(std::strtoul(argv[1], nullptr, 10));
    }

    net::ServerOptions options;
    options.bindAddress = "0.0.0.0";

    WSServer server(port, options);

    server.onOpen = [](WSServer::Connection &) { net::log(net::LogLevel::Info, "websocket client connected"); };
    server.onClose = [](WSServer::Connection &) { net::log(net::LogLevel::Info, "websocket client closed"); };
    server.onError = [](WSServer::Connection &, const std::string &message) {
        net::log(net::LogLevel::Debug, "websocket error: " + message);
    };
    server.onMessage = [&server](WSServer::Connection &connection, WSMessage &message) {
        if (message.type == WSMessageType::Text)
        {
            server.sendText(connection, message.data);
        }
        else
        {
            server.sendBinary(connection, message.data);
        }
    };

    net::log(net::LogLevel::Info, "websocket echo server listening on ws://127.0.0.1:" + std::to_string(port));
    server.loop();
    return 0;
}
