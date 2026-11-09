#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include "BIOSocket.h"
#include "HTTPRequest.h"
#include "HTTPResponse.h"
#include "TCPSocket.h"
#include "URL.h"

#include <memory>
#include <string>
#include <string_view>

enum class HTTPMethod
{
    GET = 0,
    POST,
    HEAD
};

class HTTPClient
{
  public:
    explicit HTTPClient(std::string url, HTTPMethod method = HTTPMethod::GET);
    ~HTTPClient() = default;

    HTTPClient(const HTTPClient &) = delete;
    HTTPClient &operator=(const HTTPClient &) = delete;
    HTTPClient(HTTPClient &&) = delete;
    HTTPClient &operator=(HTTPClient &&) = delete;

    void setRequestHeader(std::string key, std::string value);
    void setRequestBody(std::string_view body);

    /// Performs the request. Returns nullptr on failure; see lastError().
    std::shared_ptr<HTTPResponse> request();

    const std::string &lastError() const noexcept { return lastError_; }

    // Default is 10 seconds; zero disables socket timeouts.
    long timeoutSeconds = 10;

  private:
    static std::string methodStr(HTTPMethod method);

    bool ensureConnection();
    bool sendMsg();
    std::shared_ptr<HTTPResponse> recvMsg();
    bool keepAliveAllowed(const HTTPResponse &response) const;

    void setSocketOptions(TCPSocket &socket);
    void setSocketOptions(BIOSocket &socket);
    void closeConnection();

    HTTPMethod method_;
    URL url_;
    HTTPRequest httpRequest_;

    std::unique_ptr<TCPSocket> socket_;
    std::unique_ptr<BIOSocket> socketViaSSL_;
    bool isConnect_ = false;

    std::string lastError_;
};

#endif
