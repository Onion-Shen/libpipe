#include "Csv.h"
#include "FormUrlEncoded.h"
#include "HTTPClient.h"
#include "HTTPServer.h"
#include "JSObject.h"
#include "JSONParser.h"
#include "MediaType.h"
#include "MqttPacket.h"
#include "NtpPacket.h"
#include "TCPSocket.h"
#include "UDPSocket.h"
#include "UtilDef.h"
#include "net/AsyncTcpServer.h"
#include "net/Platform.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/time.h>
#endif

namespace
{
template <typename ServerType>
class LoopRunner
{
  public:
    LoopRunner(ServerType &server, std::function<void()> loopFunction)
        : server_(server), loopFunction_(std::move(loopFunction))
    {
    }

    ~LoopRunner()
    {
        server_.stop();
        if (thread_.joinable())
        {
            thread_.join();
        }
    }

    void start()
    {
        thread_ = std::thread([this]() { loopFunction_(); });
        for (int attempt = 0; attempt < 2000 && !server_.isRunning(); ++attempt)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        EXPECT_TRUE(server_.isRunning());
    }

  private:
    ServerType &server_;
    std::function<void()> loopFunction_;
    std::thread thread_;
};

void setReceiveTimeout(BasicSocket &socket, long seconds)
{
#ifdef _WIN32
    DWORD milliseconds = static_cast<DWORD>(seconds) * 1000;
    socket.setSocketOpt(SOL_SOCKET, SO_RCVTIMEO, &milliseconds, sizeof(milliseconds));
#else
    timeval timeout{};
    timeout.tv_sec = seconds;
    socket.setSocketOpt(SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#endif
}

int boundPort(net::SocketHandle handle)
{
    sockaddr_storage address{};
    net::SockLen length = sizeof(address);
    if (::getsockname(handle, reinterpret_cast<sockaddr *>(&address), &length) != 0)
    {
        return 0;
    }
    if (address.ss_family == AF_INET)
    {
        return ntohs(reinterpret_cast<sockaddr_in *>(&address)->sin_port);
    }
    if (address.ss_family == AF_INET6)
    {
        return ntohs(reinterpret_cast<sockaddr_in6 *>(&address)->sin6_port);
    }
    return 0;
}

sockaddr_storage udpAddress(const std::string &host, int port)
{
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    addrinfo *list = nullptr;
    if (::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list) != 0 || list == nullptr)
    {
        return {};
    }

    sockaddr_storage address{};
    std::memcpy(&address, list->ai_addr, list->ai_addrlen);
    ::freeaddrinfo(list);
    return address;
}

bool receiveMqtt(TCPSocket &socket, std::string &buffer, mqtt::Packet &packet)
{
    while (true)
    {
        std::size_t consumed = 0;
        std::string error;
        auto status = mqtt::parse(buffer, packet, consumed, &error);
        if (status == mqtt::Status::Complete)
        {
            buffer.erase(0, consumed);
            return true;
        }
        if (status == mqtt::Status::Error)
        {
            return false;
        }

        char chunk[1024];
        auto received = socket.receive(chunk, sizeof(chunk));
        if (received <= 0)
        {
            return false;
        }
        buffer.append(chunk, static_cast<std::size_t>(received));
    }
}

/// Minimal MQTT 3.1.1 broker used to prove the codec composes with AsyncTcpServer.
class MqttBroker : public net::AsyncTcpServer
{
  public:
    using net::AsyncTcpServer::AsyncTcpServer;

  protected:
    void onData(Connection &connection) override
    {
        while (!connection.closed)
        {
            if (connection.input.empty())
            {
                return;
            }

            mqtt::Packet packet;
            std::size_t consumed = 0;
            std::string error;
            auto status = mqtt::parse(connection.input, packet, consumed, &error);
            if (status == mqtt::Status::NeedMore)
            {
                return;
            }
            if (status == mqtt::Status::Error)
            {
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
                closeNow(connection);
                return;
            }
            send(connection, encoded);
        }
    }
};
} // namespace

TEST(ProtocolComposition, HttpFormBodyToCsvResponse)
{
    HTTPServer server(0);
    LoopRunner<HTTPServer> runner(server, [&]() {
        server.loop([](HTTPRequest &request, HTTPResponse &response) {
            if (request.method != "POST" || request.path != "/submit")
            {
                response.setResponseLine("HTTP/1.1", 404);
                return;
            }

            const std::string *contentType = request.headerValue("Content-Type");
            mime::MediaType media;
            std::string error;
            if (!contentType || !mime::parseMediaType(*contentType, media, &error) || media.type != "application" ||
                media.subtype != "x-www-form-urlencoded")
            {
                response.setResponseLine("HTTP/1.1", 415);
                response.setBody("expected application/x-www-form-urlencoded");
                return;
            }

            std::vector<wwwform::Field> fields;
            if (!wwwform::parse(request.body, fields, &error))
            {
                response.setResponseLine("HTTP/1.1", 400);
                response.setBody(error);
                return;
            }

            std::vector<std::vector<std::string>> rows{{"name", "value"}};
            for (const auto &field : fields)
            {
                rows.push_back({field.name, field.value});
            }
            response.setContentType(
                mime::formatMediaType(mime::MediaType{"text", "csv", {{"charset", "utf-8"}}}));
            response.setBody(csv::format(rows));
        });
    });
    runner.start();

    const std::string url = "http://127.0.0.1:" + std::to_string(server.port()) + "/submit";

    {
        HTTPClient client(url, HTTPMethod::POST);
        client.timeoutSeconds = 5;
        client.setRequestHeader("Content-Type",
                                mime::formatMediaType(mime::MediaType{"application", "x-www-form-urlencoded", {}}));
        client.setRequestBody(wwwform::encode({{"name", "Alice Smith"}, {"city", "New York"}}));

        auto response = client.request();
        ASSERT_NE(response, nullptr) << client.lastError();
        ASSERT_EQ(response->statusCode, 200);

        const std::string *contentType = response->headerValue("Content-Type");
        ASSERT_NE(contentType, nullptr);
        mime::MediaType media;
        std::string error;
        ASSERT_TRUE(mime::parseMediaType(*contentType, media, &error)) << error;
        EXPECT_EQ(media.type, "text");
        EXPECT_EQ(media.subtype, "csv");
        EXPECT_EQ(media.parameter("charset"), "utf-8");

        std::vector<std::vector<std::string>> rows;
        ASSERT_TRUE(csv::parse(response->body, rows, &error)) << error;
        ASSERT_EQ(rows.size(), 3u);
        EXPECT_EQ(rows[1], (std::vector<std::string>{"name", "Alice Smith"}));
        EXPECT_EQ(rows[2], (std::vector<std::string>{"city", "New York"}));
    }

    {
        HTTPClient client(url, HTTPMethod::POST);
        client.timeoutSeconds = 5;
        client.setRequestHeader("Content-Type", "text/plain");
        client.setRequestBody("not a form");
        auto response = client.request();
        ASSERT_NE(response, nullptr) << client.lastError();
        EXPECT_EQ(response->statusCode, 415);
    }
}

TEST(ProtocolComposition, ParsesJsonResponseAfterRequest)
{
    HTTPServer server(0);
    LoopRunner<HTTPServer> runner(server, [&]() {
        server.loop([](HTTPRequest &, HTTPResponse &response) {
            auto root = std::make_shared<JSMap>();
            root->setObjectAndKey("status", std::make_shared<JSString>("ok"));

            auto items = std::make_shared<JSArray>();
            auto item = std::make_shared<JSMap>();
            item->setObjectAndKey("id", std::make_shared<JSNumber>(static_cast<std::int64_t>(7)));
            items->addObject(item);
            root->setObjectAndKey("items", items);

            response.setContentType(
                mime::formatMediaType(mime::MediaType{"application", "json", {{"charset", "utf-8"}}}));
            response.setBody(root->toString());
        });
    });
    runner.start();

    HTTPClient client("http://127.0.0.1:" + std::to_string(server.port()) + "/status");
    client.timeoutSeconds = 5;
    auto response = client.request();
    ASSERT_NE(response, nullptr) << client.lastError();

    mime::MediaType media;
    const std::string *contentType = response->headerValue("Content-Type");
    ASSERT_NE(contentType, nullptr);
    ASSERT_TRUE(mime::parseMediaType(*contentType, media));
    EXPECT_EQ(media.subtype, "json");

    std::vector<Util::byte> bytes(response->body.begin(), response->body.end());
    JSONParser parser(std::move(bytes));
    auto root = std::dynamic_pointer_cast<JSMap>(parser.tokenToJSObject());
    ASSERT_NE(root, nullptr);

    auto status = std::dynamic_pointer_cast<JSString>(root->objectForKey("status"));
    ASSERT_NE(status, nullptr);
    EXPECT_EQ(status->value(), "ok");

    auto items = std::dynamic_pointer_cast<JSArray>(root->objectForKey("items"));
    ASSERT_NE(items, nullptr);
    ASSERT_EQ(items->objects().size(), 1u);
    auto item = std::dynamic_pointer_cast<JSMap>(items->objects().front());
    ASSERT_NE(item, nullptr);
    auto id = std::dynamic_pointer_cast<JSNumber>(item->objectForKey("id"));
    ASSERT_NE(id, nullptr);
    EXPECT_EQ(id->integerValue(), 7);
}

TEST(ProtocolComposition, UdpNtpRequestResponse)
{
    UDPSocket server;
    ASSERT_TRUE(server.bind("127.0.0.1", 0));
    setReceiveTimeout(server, 5);
    const int port = boundPort(server.handle());
    ASSERT_GT(port, 0);

    const auto serverTransmit = ntp::fromUnixTime(1700000000, 500000000);
    std::atomic<bool> replied{false};

    std::thread responder([&]() {
        try
        {
            auto [payload, peer] = server.recvFrom();
            ntp::Packet request;
            if (!ntp::parse(payload.data(), payload.size(), request))
            {
                return;
            }

            ntp::Packet response = request;
            response.mode = 4;
            response.stratum = 2;
            response.transmit = serverTransmit;

            auto encoded = ntp::serialize(response);
            server.sendto(encoded.data(), encoded.size(), peer);
            replied.store(true);
        }
        catch (const std::exception &)
        {
        }
    });

    UDPSocket client;
    setReceiveTimeout(client, 5);

    ntp::Packet request;
    request.version = 4;
    request.mode = 3;
    request.transmit = ntp::fromUnixTime(1699999999, 0);

    auto encoded = ntp::serialize(request);
    const auto target = udpAddress("127.0.0.1", port);
    ASSERT_EQ(client.sendto(encoded.data(), encoded.size(), target), static_cast<net::IoSize>(encoded.size()));

    auto [replyBytes, from] = client.recvFrom();
    responder.join();
    EXPECT_TRUE(replied.load());

    ntp::Packet reply;
    std::string error;
    ASSERT_TRUE(ntp::parse(replyBytes.data(), replyBytes.size(), reply, &error)) << error;
    EXPECT_EQ(reply.version, 4u);
    EXPECT_EQ(reply.mode, 4u);
    EXPECT_EQ(reply.stratum, 2u);
    EXPECT_EQ(reply.transmit, serverTransmit);
}

TEST(ProtocolComposition, TcpMqttBrokerExchange)
{
    MqttBroker broker(0);
    LoopRunner<MqttBroker> runner(broker, [&]() { broker.loop(); });
    runner.start();

    TCPSocket client;
    ASSERT_TRUE(client.connect("127.0.0.1", broker.port()));
    setReceiveTimeout(client, 5);

    std::string buffer;
    mqtt::Packet response;

    auto sendPacket = [&](const mqtt::Packet &packet) {
        std::string encoded;
        EXPECT_TRUE(mqtt::serialize(packet, encoded));
        return client.sendAll(encoded.data(), encoded.size());
    };

    mqtt::Packet connect;
    connect.type = mqtt::Type::Connect;
    connect.cleanSession = true;
    connect.clientId = "compose-client";
    ASSERT_TRUE(sendPacket(connect));
    ASSERT_TRUE(receiveMqtt(client, buffer, response));
    EXPECT_EQ(response.type, mqtt::Type::Connack);
    EXPECT_EQ(response.returnCode, 0);

    mqtt::Packet subscribe;
    subscribe.type = mqtt::Type::Subscribe;
    subscribe.packetId = 1;
    subscribe.topics.push_back({"compose/topic", 0});
    ASSERT_TRUE(sendPacket(subscribe));
    ASSERT_TRUE(receiveMqtt(client, buffer, response));
    EXPECT_EQ(response.type, mqtt::Type::Suback);
    EXPECT_EQ(response.packetId, 1);
    ASSERT_EQ(response.returnCodes.size(), 1u);
    EXPECT_EQ(response.returnCodes[0], 0);

    mqtt::Packet publish;
    publish.type = mqtt::Type::Publish;
    publish.topic = "compose/topic";
    publish.payload = "hello mqtt";
    ASSERT_TRUE(sendPacket(publish));
    ASSERT_TRUE(receiveMqtt(client, buffer, response));
    EXPECT_EQ(response.type, mqtt::Type::Publish);
    EXPECT_EQ(response.topic, "compose/topic");
    EXPECT_EQ(response.payload, "hello mqtt");

    mqtt::Packet ping;
    ping.type = mqtt::Type::Pingreq;
    ASSERT_TRUE(sendPacket(ping));
    ASSERT_TRUE(receiveMqtt(client, buffer, response));
    EXPECT_EQ(response.type, mqtt::Type::Pingresp);

    mqtt::Packet disconnect;
    disconnect.type = mqtt::Type::Disconnect;
    ASSERT_TRUE(sendPacket(disconnect));
}
