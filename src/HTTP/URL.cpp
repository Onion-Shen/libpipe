#include "URL.h"

#include <cctype>
#include <charconv>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
char asciiLower(char ch)
{
    return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
}

bool isSchemeChar(char ch)
{
    auto value = static_cast<unsigned char>(ch);
    return std::isalnum(value) || ch == '+' || ch == '-' || ch == '.';
}

int defaultPortFor(std::string_view scheme)
{
    if (scheme == "http")
    {
        return 80;
    }
    if (scheme == "https")
    {
        return 443;
    }
    return -1;
}

int hexValue(char ch)
{
    if (ch >= '0' && ch <= '9')
    {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f')
    {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F')
    {
        return ch - 'A' + 10;
    }
    return -1;
}
} // namespace

URL::URL(std::string url) : originalURL(std::move(url))
{
    parseURLStr(originalURL);
}

std::string URL::percentDecode(std::string_view text)
{
    std::string decoded;
    decoded.reserve(text.size());

    for (size_t index = 0; index < text.size(); ++index)
    {
        auto ch = text[index];
        if (ch == '%' && index + 2 < text.size())
        {
            auto high = hexValue(text[index + 1]);
            auto low = hexValue(text[index + 2]);
            if (high >= 0 && low >= 0)
            {
                decoded.push_back(static_cast<char>((high << 4) | low));
                index += 2;
                continue;
            }
        }

        decoded.push_back(ch == '+' ? ' ' : ch);
    }

    return decoded;
}

std::map<std::string, std::string> URL::queryDic() const
{
    std::map<std::string, std::string> dictionary;
    std::string_view remaining = query;

    while (!remaining.empty())
    {
        auto separator = remaining.find('&');
        auto pair = remaining.substr(0, separator);
        remaining = separator == std::string_view::npos ? std::string_view() : remaining.substr(separator + 1);

        if (pair.empty())
        {
            continue;
        }

        auto equals = pair.find('=');
        auto key = pair.substr(0, equals);
        auto value = equals == std::string_view::npos ? std::string_view() : pair.substr(equals + 1);
        dictionary[percentDecode(key)] = percentDecode(value);
    }

    return dictionary;
}

std::string URL::hostHeader() const
{
    std::string value = host.find(':') != std::string::npos ? "[" + host + "]" : host;

    auto defaultPort = defaultPortFor(scheme);
    if (portNumber > 0 && portNumber != defaultPort)
    {
        value += ":";
        value += std::to_string(portNumber);
    }

    return value;
}

std::string URL::requestTarget() const
{
    std::string target = path.empty() ? "/" : path;
    if (!query.empty())
    {
        target += "?";
        target += query;
    }
    return target;
}

void URL::parseURLStr(const std::string &urlStr)
{
    if (urlStr.empty())
    {
        throw std::invalid_argument("url is empty");
    }

    auto schemeEnd = urlStr.find("://");
    if (schemeEnd == std::string::npos || schemeEnd == 0)
    {
        throw std::invalid_argument("url is missing a scheme: " + urlStr);
    }

    scheme.clear();
    for (size_t index = 0; index < schemeEnd; ++index)
    {
        auto ch = urlStr[index];
        if (index == 0 ? !std::isalpha(static_cast<unsigned char>(ch)) : !isSchemeChar(ch))
        {
            throw std::invalid_argument("url has an invalid scheme: " + urlStr);
        }
        scheme.push_back(asciiLower(ch));
    }

    std::string_view rest(urlStr.data() + schemeEnd + 3, urlStr.size() - schemeEnd - 3);

    if (auto fragment = rest.find('#'); fragment != std::string_view::npos)
    {
        rest = rest.substr(0, fragment);
    }

    if (auto question = rest.find('?'); question != std::string_view::npos)
    {
        query = std::string(rest.substr(question + 1));
        rest = rest.substr(0, question);
    }

    std::string_view authority;
    std::string_view rawPath;

    if (auto slash = rest.find('/'); slash != std::string_view::npos)
    {
        authority = rest.substr(0, slash);
        rawPath = rest.substr(slash);
    }
    else
    {
        authority = rest;
    }

    if (auto userinfo = authority.rfind('@'); userinfo != std::string_view::npos)
    {
        authority.remove_prefix(userinfo + 1);
    }

    if (authority.empty())
    {
        throw std::invalid_argument("url is missing a host: " + urlStr);
    }

    std::string_view portText;
    if (authority.front() == '[')
    {
        auto closing = authority.find(']');
        if (closing == std::string_view::npos)
        {
            throw std::invalid_argument("url has an unterminated IPv6 host: " + urlStr);
        }

        host = std::string(authority.substr(1, closing - 1));
        auto remainder = authority.substr(closing + 1);
        if (!remainder.empty())
        {
            if (remainder.front() != ':')
            {
                throw std::invalid_argument("url has invalid characters after the IPv6 host: " + urlStr);
            }
            portText = remainder.substr(1);
        }
    }
    else
    {
        auto colon = authority.rfind(':');
        if (colon != std::string_view::npos)
        {
            if (authority.find(':') != colon)
            {
                throw std::invalid_argument("url has an unbracketed IPv6 host: " + urlStr);
            }
            host = std::string(authority.substr(0, colon));
            portText = authority.substr(colon + 1);
        }
        else
        {
            host = std::string(authority);
        }
    }

    if (host.empty())
    {
        throw std::invalid_argument("url is missing a host: " + urlStr);
    }

    if (portText.empty())
    {
        portNumber = defaultPortFor(scheme);
    }
    else
    {
        int port = 0;
        auto result = std::from_chars(portText.data(), portText.data() + portText.size(), port);
        if (result.ec != std::errc() || result.ptr != portText.data() + portText.size() || port < 1 || port > 65535)
        {
            throw std::invalid_argument("url has an invalid port: " + urlStr);
        }
        portNumber = port;
    }

    path = rawPath.empty() ? std::string("/") : std::string(rawPath);
}

std::ostream &operator<<(std::ostream &os, const URL &url)
{
    os << "original url : " << url.originalURL << std::endl;
    os << "scheme : " << url.scheme << std::endl;
    os << "host : " << url.host << std::endl;
    os << "port : " << url.portNumber << std::endl;
    os << "path : " << url.path << std::endl;
    os << "query : " << url.query << std::endl;
    return os;
}

std::ostream &operator<<(std::ostream &os, const URL *url)
{
    if (url)
    {
        os << *url;
    }
    return os;
}
