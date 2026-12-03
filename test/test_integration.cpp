#include "HTTPClient.h"
#include "HTTPRecvMsgParser.h"
#include "HTTPServer.h"
#include "TCPSocket.h"
#include "WSServer.h"
#include "WebSocketFrame.h"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>

#ifndef _WIN32
#include <sys/time.h>
#endif

namespace
{
template <typename ServerType>
class ServerThread
{
  public:
    ServerThread(ServerType &server, std::function<void()> loopFunction)
        : server_(server), loopFunction_(std::move(loopFunction))
    {
    }

    ~ServerThread()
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

void setReceiveTimeout(TCPSocket &socket, long seconds)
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

bool receiveUntil(TCPSocket &socket, std::string &buffer, std::string_view marker)
{
    if (buffer.find(marker) != std::string::npos)
    {
        return true;
    }

    char chunk[4096];
    while (true)
    {
        auto received = socket.receive(chunk, sizeof(chunk));
        if (received <= 0)
        {
            return false;
        }
        buffer.append(chunk, static_cast<std::size_t>(received));
        if (buffer.find(marker) != std::string::npos)
        {
            return true;
        }
    }
}

bool receiveFrame(TCPSocket &socket, std::string &buffer, ws::Frame &frame)
{
    while (true)
    {
        auto result = ws::parseFrame(buffer, false);
        if (result.status == ws::ParseStatus::Complete)
        {
            buffer.erase(0, result.consumed);
            frame = std::move(result.frame);
            return true;
        }
        if (result.status == ws::ParseStatus::Error)
        {
            return false;
        }

        char chunk[4096];
        auto received = socket.receive(chunk, sizeof(chunk));
        if (received <= 0)
        {
            return false;
        }
        buffer.append(chunk, static_cast<std::size_t>(received));
    }
}

template <typename Predictor>
bool waitFor(Predictor predictor, int timeoutMs = 2000)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (predictor())
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return predictor();
}

} // namespace

TEST(HTTPServerIntegration, ServesRequests)
{
    HTTPServer server(0);
    std::function<void(HTTPRequest &, HTTPResponse &)> handler = [](HTTPRequest &request, HTTPResponse &response) {
        if (request.path == "/hello")
        {
            response.setBody("hello world");
        }
        else if (request.path == "/echo")
        {
            response.setContentType("text/plain; charset=utf-8");
            response.setBody(request.body);
        }
        else if (request.path == "/error")
        {
            throw std::runtime_error("handler failure");
        }
        else if (request.path == "/status")
        {
            response.setResponseLine("HTTP/1.1", 201);
            response.setBody("created");
        }
        else
        {
            response.setResponseLine("HTTP/1.1", 404);
            response.setBody("nope");
        }
    };

    ServerThread<HTTPServer> runner(server, [&]() { server.loop(handler); });
    runner.start();

    const std::string base = "http://127.0.0.1:" + std::to_string(server.port());

    {
        HTTPClient client(base + "/hello");
        client.timeoutSeconds = 5;
        auto response = client.request();
        ASSERT_NE(response, nullptr) << client.lastError();
        EXPECT_EQ(response->statusCode, 200);
        EXPECT_EQ(response->reason, "OK");
        EXPECT_EQ(response->body, "hello world");
        ASSERT_NE(response->headerValue("Content-Length"), nullptr);
        EXPECT_EQ(*response->headerValue("Content-Length"), "11");
    }

    {
        HTTPClient client(base + "/echo", HTTPMethod::POST);
        client.timeoutSeconds = 5;
        client.setRequestBody("ping-pong");
        auto response = client.request();
        ASSERT_NE(response, nullptr) << client.lastError();
        EXPECT_EQ(response->statusCode, 200);
        EXPECT_EQ(response->body, "ping-pong");
        ASSERT_NE(response->headerValue("Content-Type"), nullptr);
        EXPECT_EQ(*response->headerValue("Content-Type"), "text/plain; charset=utf-8");
    }

    {
        HTTPClient client(base + "/hello", HTTPMethod::HEAD);
        client.timeoutSeconds = 5;
        auto response = client.request();
        ASSERT_NE(response, nullptr) << client.lastError();
        EXPECT_EQ(response->statusCode, 200);
        EXPECT_EQ(response->body, "");
    }

    {
        HTTPClient client(base + "/missing");
        client.timeoutSeconds = 5;
        auto response = client.request();
        ASSERT_NE(response, nullptr) << client.lastError();
        EXPECT_EQ(response->statusCode, 404);
        EXPECT_EQ(response->body, "nope");
    }

    {
        HTTPClient client(base + "/status");
        client.timeoutSeconds = 5;
        auto response = client.request();
        ASSERT_NE(response, nullptr) << client.lastError();
        EXPECT_EQ(response->statusCode, 201);
        EXPECT_EQ(response->reason, "Created");
        EXPECT_EQ(response->body, "created");
    }

    {
        HTTPClient client(base + "/error");
        client.timeoutSeconds = 5;
        auto response = client.request();
        ASSERT_NE(response, nullptr) << client.lastError();
        EXPECT_EQ(response->statusCode, 500);
        EXPECT_EQ(response->body, "Internal Server Error");
    }
}

TEST(HTTPServerIntegration, AcceptsChunkedRequestBodies)
{
    HTTPServer server(0);
    std::function<void(HTTPRequest &, HTTPResponse &)> handler = [](HTTPRequest &request, HTTPResponse &response) {
        response.setContentType("text/plain; charset=utf-8");
        response.setBody(request.body);
    };

    ServerThread<HTTPServer> runner(server, [&]() { server.loop(handler); });
    runner.start();

    TCPSocket client;
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    setReceiveTimeout(client, 5);

    const std::string request =
        "POST /echo HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Connection: close\r\n\r\n"
        "5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n";
    ASSERT_TRUE(client.sendAll(request.data(), request.size()));

    std::string raw;
    char chunk[4096];
    while (true)
    {
        auto received = client.receive(chunk, sizeof(chunk));
        if (received <= 0)
        {
            break;
        }
        raw.append(chunk, static_cast<std::size_t>(received));
    }

    HTTPRecvMsgParser parser;
    parser.addToCache(raw);
    parser.markEof();
    ASSERT_TRUE(parser.is_parse_msg()) << parser.errorMessage();
    auto response = parser.msg2res();
    ASSERT_NE(response, nullptr);
    EXPECT_EQ(response->statusCode, 200);
    EXPECT_EQ(response->body, "hello world");
}

TEST(WSServerIntegration, HandshakeEchoPingAndClose)
{
    WSServer server(0);
    std::atomic<int> opened{0};
    std::atomic<int> closed{0};

    server.onOpen = [&opened](WSServer::Connection &) { opened.fetch_add(1); };
    server.onClose = [&closed](WSServer::Connection &) { closed.fetch_add(1); };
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

    ServerThread<WSServer> runner(server, [&]() { server.loop(); });
    runner.start();

    TCPSocket client;
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    setReceiveTimeout(client, 5);

    const std::string handshake =
        "GET /chat HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    ASSERT_TRUE(client.sendAll(handshake.data(), handshake.size()));

    std::string buffer;
    ASSERT_TRUE(receiveUntil(client, buffer, "\r\n\r\n"));
    auto headerEnd = buffer.find("\r\n\r\n");
    ASSERT_NE(headerEnd, std::string::npos);
    auto responseHeader = buffer.substr(0, headerEnd + 4);
    buffer.erase(0, headerEnd + 4);

    EXPECT_TRUE(responseHeader.starts_with("HTTP/1.1 101 Switching Protocols\r\n"));
    EXPECT_NE(responseHeader.find("Upgrade: websocket\r\n"), std::string::npos);
    EXPECT_NE(responseHeader.find("Connection: Upgrade\r\n"), std::string::npos);
    EXPECT_NE(responseHeader.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"), std::string::npos);
    EXPECT_TRUE(waitFor([&opened]() { return opened.load() == 1; }));

    const std::array<std::uint8_t, 4> mask{0x01, 0x02, 0x03, 0x04};
    auto textFrame = ws::buildFrame(ws::Opcode::Text, "hello websocket", true, true, mask);
    ASSERT_TRUE(client.sendAll(textFrame.data(), textFrame.size()));

    ws::Frame frame;
    ASSERT_TRUE(receiveFrame(client, buffer, frame));
    EXPECT_EQ(frame.opcode, ws::Opcode::Text);
    EXPECT_FALSE(frame.masked);
    EXPECT_EQ(frame.payload, "hello websocket");

    auto binaryFrame = ws::buildFrame(ws::Opcode::Binary, std::string("\x00\x01\x02", 3), true, true, mask);
    ASSERT_TRUE(client.sendAll(binaryFrame.data(), binaryFrame.size()));
    ASSERT_TRUE(receiveFrame(client, buffer, frame));
    EXPECT_EQ(frame.opcode, ws::Opcode::Binary);
    EXPECT_EQ(frame.payload, std::string("\x00\x01\x02", 3));

    auto pingFrame = ws::buildFrame(ws::Opcode::Ping, "abc", true, true, mask);
    ASSERT_TRUE(client.sendAll(pingFrame.data(), pingFrame.size()));
    ASSERT_TRUE(receiveFrame(client, buffer, frame));
    EXPECT_EQ(frame.opcode, ws::Opcode::Pong);
    EXPECT_EQ(frame.payload, "abc");

    auto closeFrame = ws::buildFrame(ws::Opcode::Close, ws::buildClosePayload(1000, "bye"), true, true, mask);
    ASSERT_TRUE(client.sendAll(closeFrame.data(), closeFrame.size()));
    ASSERT_TRUE(receiveFrame(client, buffer, frame));
    EXPECT_EQ(frame.opcode, ws::Opcode::Close);
    ASSERT_GE(frame.payload.size(), 2u);
    EXPECT_EQ(static_cast<unsigned char>(frame.payload[0]), 0x03u);
    EXPECT_EQ(static_cast<unsigned char>(frame.payload[1]), 0xE8u);
    EXPECT_EQ(frame.payload.substr(2), "bye");

    EXPECT_TRUE(waitFor([&closed]() { return closed.load() == 1; }));
}

TEST(WSServerIntegration, RejectsInvalidHandshake)
{
    WSServer server(0);
    ServerThread<WSServer> runner(server, [&]() { server.loop(); });
    runner.start();

    TCPSocket client;
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    setReceiveTimeout(client, 5);

    const std::string handshake =
        "GET /chat HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 8\r\n\r\n";
    ASSERT_TRUE(client.sendAll(handshake.data(), handshake.size()));

    std::string buffer;
    ASSERT_TRUE(receiveUntil(client, buffer, "\r\n\r\n"));
    EXPECT_TRUE(buffer.starts_with("HTTP/1.1 426 "));
    EXPECT_NE(buffer.find("Sec-WebSocket-Version: 13\r\n"), std::string::npos);
}
