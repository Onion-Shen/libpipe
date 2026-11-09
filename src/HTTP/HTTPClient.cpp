#include "HTTPClient.h"

#include "HTTPCommon.h"
#include "HTTPRecvMsgParser.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/time.h>
#endif

namespace
{
constexpr std::size_t kReceiveBufferSize = 16 * 1024;

template <typename SocketType>
void applyTimeouts(SocketType &socket, long timeoutSeconds)
{
    if (timeoutSeconds <= 0)
    {
        return;
    }

#ifdef _WIN32
    auto milliseconds = static_cast<DWORD>(std::min<long>(timeoutSeconds, 24 * 60 * 60)) * 1000;
    socket.setSocketOpt(SOL_SOCKET, SO_RCVTIMEO, &milliseconds, sizeof(milliseconds));
    socket.setSocketOpt(SOL_SOCKET, SO_SNDTIMEO, &milliseconds, sizeof(milliseconds));
#else
    timeval timeout{};
    timeout.tv_sec = static_cast<time_t>(std::min<long>(timeoutSeconds, 24 * 60 * 60));
    socket.setSocketOpt(SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    socket.setSocketOpt(SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
#endif
}
} // namespace

HTTPClient::HTTPClient(std::string url, HTTPMethod method) : method_(method), url_(std::move(url))
{
    httpRequest_.setRequestLine(methodStr(method_), url_.requestTarget(), "HTTP/1.1");
    httpRequest_.addRequestHeader("Host", url_.hostHeader());
    httpRequest_.addRequestHeader("Connection", "close");
}

std::string HTTPClient::methodStr(HTTPMethod method)
{
    switch (method)
    {
    case HTTPMethod::GET:
        return "GET";
    case HTTPMethod::POST:
        return "POST";
    case HTTPMethod::HEAD:
        return "HEAD";
    }
    return "GET";
}

void HTTPClient::setRequestHeader(std::string key, std::string value)
{
    httpRequest_.addRequestHeader(std::move(key), std::move(value));
}

void HTTPClient::setRequestBody(std::string_view body)
{
    httpRequest_.setBody(body);
}

std::shared_ptr<HTTPResponse> HTTPClient::request()
{
    lastError_.clear();

    if (!ensureConnection())
    {
        return nullptr;
    }

    if (!sendMsg())
    {
        closeConnection();
        return nullptr;
    }

    auto response = recvMsg();
    if (!response)
    {
        closeConnection();
        return nullptr;
    }

    if (!keepAliveAllowed(*response))
    {
        closeConnection();
    }

    return response;
}

bool HTTPClient::ensureConnection()
{
    if (isConnect_)
    {
        return true;
    }

    if (url_.isHTTPS())
    {
        socketViaSSL_ = std::make_unique<BIOSocket>(true);
        if (!socketViaSSL_->connect(url_.host, std::to_string(url_.portNumber)))
        {
            lastError_ = "TLS connect to " + url_.host + " failed";
            socketViaSSL_.reset();
            return false;
        }

        setSocketOptions(*socketViaSSL_);
        isConnect_ = true;
        return true;
    }

    addrinfo *addressList = nullptr;
    try
    {
        addressList = SocketConfig::getAddressInfo(url_.host, std::to_string(url_.portNumber), AddressFamily::Default,
                                                   SocketType::TCP);
    }
    catch (const std::exception &exception)
    {
        lastError_ = exception.what();
        return false;
    }

    for (auto *item = addressList; item != nullptr; item = item->ai_next)
    {
        if (item->ai_family != AF_INET && item->ai_family != AF_INET6)
        {
            continue;
        }

        auto family = item->ai_family == AF_INET6 ? AddressFamily::IPV6 : AddressFamily::IPV4;
        auto candidate = std::make_unique<TCPSocket>(item->ai_family, family);
        setSocketOptions(*candidate);

        if (candidate->connect(url_.host, url_.portNumber))
        {
            socket_ = std::move(candidate);
            isConnect_ = true;
            break;
        }
    }

    if (addressList)
    {
        freeaddrinfo(addressList);
    }

    if (!isConnect_)
    {
        lastError_ = "connect to " + url_.host + ":" + std::to_string(url_.portNumber) + " failed";
    }

    return isConnect_;
}

bool HTTPClient::sendMsg()
{
    auto message = httpRequest_.toRequestMessage();
    if (message.empty())
    {
        lastError_ = "request message is empty";
        return false;
    }

    auto sent = url_.isHTTPS() ? SocketConfig::sendAll(socketViaSSL_.get(), message.data(), message.size())
                               : SocketConfig::sendAll(socket_.get(), message.data(), message.size());
    if (!sent)
    {
        lastError_ = "failed to send request";
    }
    return sent;
}

std::shared_ptr<HTTPResponse> HTTPClient::recvMsg()
{
    HTTPRecvMsgParser parser;
    parser.method = methodStr(method_);

    while (!parser.is_parse_msg() && !parser.hasError())
    {
        std::vector<Util::byte> chunk;

        if (url_.isHTTPS())
        {
            chunk = socketViaSSL_->receive(static_cast<int>(kReceiveBufferSize));
        }
        else
        {
            std::array<Util::byte, kReceiveBufferSize> buffer{};
            auto bytes = socket_->receive(buffer.data(), buffer.size());
            if (bytes > 0)
            {
                chunk.assign(buffer.begin(), buffer.begin() + bytes);
            }
        }

        if (chunk.empty())
        {
            parser.markEof();
            break;
        }

        parser.addToCache(chunk);
    }

    auto response = parser.msg2res();
    if (!response)
    {
        lastError_ = parser.errorMessage().empty() ? "connection closed before a complete response was received"
                                                   : parser.errorMessage();
    }

    return response;
}

bool HTTPClient::keepAliveAllowed(const HTTPResponse &response) const
{
    auto requestConnection = httpRequest_.headerValue("Connection");
    if (!requestConnection || !http::containsToken(*requestConnection, "keep-alive") ||
        http::containsToken(*requestConnection, "close"))
    {
        return false;
    }

    bool selfDelimited = method_ == HTTPMethod::HEAD || response.statusCode < 200 || response.statusCode == 204 ||
                         response.statusCode == 304;
    if (!selfDelimited)
    {
        if (auto transferEncoding = response.headerValue("Transfer-Encoding"))
        {
            selfDelimited = http::containsToken(*transferEncoding, "chunked");
        }
        else
        {
            selfDelimited = response.headerValue("Content-Length") != nullptr;
        }
    }

    if (!selfDelimited)
    {
        return false;
    }

    if (auto connection = response.headerValue("Connection"))
    {
        if (http::containsToken(*connection, "close"))
        {
            return false;
        }
        if (http::containsToken(*connection, "keep-alive"))
        {
            return true;
        }
    }

    return response.version == "HTTP/1.1";
}

void HTTPClient::setSocketOptions(TCPSocket &socket)
{
    applyTimeouts(socket, timeoutSeconds);
}

void HTTPClient::setSocketOptions(BIOSocket &socket)
{
    applyTimeouts(socket, timeoutSeconds);
}

void HTTPClient::closeConnection()
{
    isConnect_ = false;
    socket_.reset();
    socketViaSSL_.reset();
}
