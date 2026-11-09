#include "HTTPCommon.h"

#include <algorithm>
#include <cctype>

namespace http
{
namespace
{
char toLowerAscii(char ch)
{
    return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
}
} // namespace

bool iequals(std::string_view lhs, std::string_view rhs)
{
    if (lhs.size() != rhs.size())
    {
        return false;
    }
    for (size_t i = 0; i < lhs.size(); ++i)
    {
        if (toLowerAscii(lhs[i]) != toLowerAscii(rhs[i]))
        {
            return false;
        }
    }
    return true;
}

std::string trim(std::string_view value)
{
    auto isSpace = [](char ch) {
        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
    };

    while (!value.empty() && isSpace(value.front()))
    {
        value.remove_prefix(1);
    }
    while (!value.empty() && isSpace(value.back()))
    {
        value.remove_suffix(1);
    }
    return std::string(value);
}

const std::string *findHeader(const std::map<std::string, std::string> &headers, std::string_view name)
{
    for (const auto &[key, value] : headers)
    {
        if (iequals(key, name))
        {
            return &value;
        }
    }
    return nullptr;
}

bool containsToken(std::string_view value, std::string_view token)
{
    size_t position = 0;
    while (position <= value.size())
    {
        auto comma = value.find(',', position);
        auto part = value.substr(position, comma == std::string_view::npos ? std::string_view::npos : comma - position);
        if (iequals(trim(part), token))
        {
            return true;
        }
        if (comma == std::string_view::npos)
        {
            break;
        }
        position = comma + 1;
    }
    return false;
}

bool isValidHeaderText(std::string_view value)
{
    return value.find_first_of("\r\n") == std::string_view::npos;
}

std::string reasonPhrase(int statusCode)
{
    switch (statusCode)
    {
    case 100:
        return "Continue";
    case 101:
        return "Switching Protocols";
    case 200:
        return "OK";
    case 201:
        return "Created";
    case 204:
        return "No Content";
    case 301:
        return "Moved Permanently";
    case 302:
        return "Found";
    case 304:
        return "Not Modified";
    case 400:
        return "Bad Request";
    case 401:
        return "Unauthorized";
    case 403:
        return "Forbidden";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 413:
        return "Payload Too Large";
    case 431:
        return "Request Header Fields Too Large";
    case 500:
        return "Internal Server Error";
    case 501:
        return "Not Implemented";
    case 503:
        return "Service Unavailable";
    default:
        return "Unknown";
    }
}
} // namespace http
