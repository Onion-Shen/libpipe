#ifndef LIBPIPE_HTTP_COMMON_H
#define LIBPIPE_HTTP_COMMON_H

#include <map>
#include <string>
#include <string_view>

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
} // namespace http

#endif
