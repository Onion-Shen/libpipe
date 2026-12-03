#ifndef LIBPIPE_HTTP_COMMON_H
#define LIBPIPE_HTTP_COMMON_H

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace http
{
bool iequals(std::string_view lhs, std::string_view rhs);

std::string trim(std::string_view value);

/// Case-insensitive header lookup.
const std::string *findHeader(const std::map<std::string, std::string> &headers, std::string_view name);

bool containsToken(std::string_view value, std::string_view token);

/// Rejects header names/values containing CR or LF (response splitting).
bool isValidHeaderText(std::string_view value);

std::string reasonPhrase(int statusCode);

struct Cookie
{
    std::string name;
    std::string value;
};

/// Parses a Cookie request header ("a=1; b=2"); malformed pairs are skipped.
std::vector<Cookie> parseCookieHeader(std::string_view header);

/// Builds a Set-Cookie value ("name=value; attributes"). Returns an empty
/// string when the name/value/attributes would allow header injection.
std::string formatSetCookie(std::string_view name, std::string_view value, std::string_view attributes = {});
} // namespace http

#endif
