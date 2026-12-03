#ifndef LIBPIPE_IRC_MESSAGE_H
#define LIBPIPE_IRC_MESSAGE_H

#include <string>
#include <string_view>
#include <vector>

namespace irc
{
struct Message
{
    std::string prefix;
    std::string command;
    std::vector<std::string> params;
    std::string trailing;
    bool hasTrailing = false;
};

/// Parses one IRC line (without CRLF) per RFC 1459/2812. Returns false and
/// fills `error` (when provided) for malformed input.
bool parseMessage(std::string_view line, Message &message, std::string *error = nullptr);

/// Serializes a message back to canonical IRC form (without CRLF).
std::string formatMessage(const Message &message);
} // namespace irc

#endif
