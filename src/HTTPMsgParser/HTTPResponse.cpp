#include "HTTPResponse.h"

#include "HTTPCommon.h"

#include <utility>

void HTTPResponse::initParameter()
{
    version = "HTTP/1.1";
    statusCode = 200;
    reason.clear();
    header.clear();
    body.clear();
}

void HTTPResponse::addResponseHead(std::string key, std::string value)
{
    if (key.empty() || !http::isValidHeaderText(key) || !http::isValidHeaderText(value))
    {
        return;
    }
    header[std::move(key)] = std::move(value);
}

void HTTPResponse::setResponseLine(std::string _version, int _statusCode, std::string _reason)
{
    version = std::move(_version);
    statusCode = _statusCode;
    reason = std::move(_reason);
}

void HTTPResponse::setBody(std::string_view data)
{
    body.assign(data.data(), data.size());
}

void HTTPResponse::setContentType(std::string_view contentType)
{
    addResponseHead("Content-Type", std::string(contentType));
}

const std::string *HTTPResponse::headerValue(std::string_view name) const
{
    return http::findHeader(header, name);
}

bool HTTPResponse::hasHeader(std::string_view name) const
{
    return headerValue(name) != nullptr;
}

std::string HTTPResponse::bodyString() const
{
    return body;
}

std::string HTTPResponse::toResponseMessage(bool suppressBody) const
{
    auto responseVersion = version.empty() ? "HTTP/1.1" : version;
    auto responseReason = reason.empty() ? http::reasonPhrase(statusCode) : reason;

    std::map<std::string, std::string> headers = header;
    const bool bodyAllowed = statusCode >= 200 && statusCode != 204 && statusCode != 304;
    if (bodyAllowed && !http::findHeader(headers, "Content-Length") && !http::findHeader(headers, "Transfer-Encoding"))
    {
        headers["Content-Length"] = std::to_string(body.size());
    }

    std::string message;
    message.reserve(64 + body.size());
    message += responseVersion + " " + std::to_string(statusCode) + " " + responseReason + "\r\n";
    for (const auto &[key, value] : headers)
    {
        message += key + ": " + value + "\r\n";
    }
    message += "\r\n";

    if (!suppressBody && bodyAllowed)
    {
        message += body;
    }
    return message;
}

std::ostream &operator<<(std::ostream &os, const HTTPResponse &response)
{
    os << response.toResponseMessage();
    return os;
}

std::ostream &operator<<(std::ostream &os, const HTTPResponse *response)
{
    if (response)
    {
        os << *response;
    }
    return os;
}
