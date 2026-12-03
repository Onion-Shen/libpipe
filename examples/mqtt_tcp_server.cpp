#include "MqttPacket.h"
#include "net/AsyncTcpServer.h"
#include "net/Log.h"

#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>

namespace
{
class MqttEchoServer : public net::AsyncTcpServer
{
  public:
    MqttEchoServer(std::uint16_t port, net::ServerOptions options) : AsyncTcpServer(port, std::move(options)) {}

  protected:
    void onConnectionOpen(Connection &connection) override
    {
        net::log(net::LogLevel::Info,
                 "mqtt client connected: " + std::to_string(static_cast<unsigned long long>(connection.handle())));
    }

    void onConnectionClose(Connection &connection) override
    {
        net::log(net::LogLevel::Info,
                 "mqtt client closed: " + std::to_string(static_cast<unsigned long long>(connection.handle())));
    }

    void onData(Connection &connection) override
    {
        while (!connection.closed && !connection.input.empty())
        {
            mqtt::Packet packet;
            std::size_t consumed = 0;
            std::string error;
            const auto status = mqtt::parse(connection.input, packet, consumed, &error);
            if (status == mqtt::Status::NeedMore)
            {
                return;
            }
            if (status == mqtt::Status::Error)
            {
                net::log(net::LogLevel::Warn, "mqtt protocol error: " + error);
                closeNow(connection);
                return;
            }
            connection.input.erase(0, consumed);

            if (packet.type == mqtt::Type::Disconnect)
            {
                requestClose(connection);
                return;
            }

            mqtt::Packet reply;
            switch (packet.type)
            {
            case mqtt::Type::Connect:
                reply.type = mqtt::Type::Connack;
                reply.returnCode = 0;
                break;
            case mqtt::Type::Subscribe:
                reply.type = mqtt::Type::Suback;
                reply.packetId = packet.packetId;
                reply.returnCodes.assign(packet.topics.size(), 0);
                break;
            case mqtt::Type::Unsubscribe:
                reply.type = mqtt::Type::Unsuback;
                reply.packetId = packet.packetId;
                break;
            case mqtt::Type::Publish:
                reply = packet;
                break;
            case mqtt::Type::Pingreq:
                reply.type = mqtt::Type::Pingresp;
                break;
            default:
                continue;
            }

            std::string encoded;
            if (!mqtt::serialize(reply, encoded, &error))
            {
                net::log(net::LogLevel::Warn, "mqtt serialize error: " + error);
                closeNow(connection);
                return;
            }
            send(connection, encoded);
        }
    }
};
} // namespace

int main(int argc, char **argv)
{
    std::uint16_t port = 1883;
    if (argc > 1)
    {
        port = static_cast<std::uint16_t>(std::strtoul(argv[1], nullptr, 10));
    }

    net::ServerOptions options;
    options.bindAddress = "0.0.0.0";

    MqttEchoServer server(port, options);
    net::log(net::LogLevel::Info, "mqtt echo broker listening on tcp://127.0.0.1:" + std::to_string(port));
    server.loop();
    return 0;
}
