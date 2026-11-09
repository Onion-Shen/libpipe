#include "HTTPRequest.h"

#include "HTTPCommon.h"

#include <utility>

void HTTPRequest::initParameter()
{
    method.clear();
    path.clear();
    version.clear();
    header.clear();
    body.clear();
}

void HTTPRequest::addRequestHeader(std::string key, std::string value)
{
    if (key.empty() || !http::isValidHeaderText(key) || !http::isValidHeaderText(value))
    {
        return;
    }
    header[std::move(key)] = std::move(value);
}

void HTTPRequest::setRequestLine(std::string _method, std::string _path, std::string _version)
{
    method = std::move(_method);
    path = std::move(_path);
    version = std::move(_version);
}

void HTTPRequest::setBody(std::string_view data)
{
    body.assign(data.data(), data.size());
}

const std::string *HTTPRequest::headerValue(std::string_view name) const
{
    return http::findHeader(header, name);
}

bool HTTPRequest::hasHeader(std::string_view name) const
{
    return headerValue(name) != nullptr;
}

std::string HTTPRequest::bodyString() const
{
    return body;
}

std::string HTTPRequest::toRequestMessage() const
{
    auto line = method + " " + path + " " + version;

    std::string message;
    message.reserve(line.size() + body.size() + 64);
    message += line;
    message += "\r\n";
    for (const auto &[key, value] : header)
    {
        message += key;
        message += ": ";
        message += value;
        message += "\r\n";
    }

    const bool bodyMethod = method == "POST" || method == "PUT" || method == "PATCH";
    if ((bodyMethod || !body.empty()) && !hasHeader("Content-Length") && !hasHeader("Transfer-Encoding"))
    {
        message += "Content-Length: ";
        message += std::to_string(body.size());
        message += "\r\n";
    }

    message += "\r\n";
    message += body;
    return message;
}

std::ostream &operator<<(std::ostream &os, const HTTPRequest &request)
{
    os << request.toRequestMessage();
    return os;
}

std::ostream &operator<<(std::ostream &os, const HTTPRequest *request)
{
    if (request)
    {
        os << *request;
    }
    return os;
}
