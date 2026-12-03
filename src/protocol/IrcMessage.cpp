#include "IrcMessage.h"

#include <cctype>

namespace irc
{
namespace
{
bool fail(std::string *error, const char *message)
{
    if (error)
    {
        *error = message;
    }
    return false;
}

bool isCommandChar(char ch)
{
    auto value = static_cast<unsigned char>(ch);
    return std::isalnum(value) != 0;
}
} // namespace

bool parseMessage(std::string_view line, Message &message, std::string *error)
{
    message = Message{};
    if (line.empty())
    {
        return fail(error, "empty IRC line");
    }

    std::size_t position = 0;
    if (line.front() == ':')
    {
        auto space = line.find(' ');
        if (space == std::string_view::npos)
        {
            return fail(error, "prefix without a command");
        }
        if (space == 1)
        {
            return fail(error, "empty prefix");
        }
        message.prefix.assign(line.substr(1, space - 1));
        position = space + 1;
    }

    while (position < line.size() && line[position] == ' ')
    {
        ++position;
    }
    if (position >= line.size())
    {
        return fail(error, "missing command");
    }

    auto commandStart = position;
    while (position < line.size() && line[position] != ' ')
    {
        if (!isCommandChar(line[position]))
        {
            return fail(error, "invalid command");
        }
        ++position;
    }
    message.command.assign(line.substr(commandStart, position - commandStart));

    while (position < line.size())
    {
        while (position < line.size() && line[position] == ' ')
        {
            ++position;
        }
        if (position >= line.size())
        {
            break;
        }

        if (line[position] == ':')
        {
            message.hasTrailing = true;
            message.trailing.assign(line.substr(position + 1));
            break;
        }

        auto paramStart = position;
        while (position < line.size() && line[position] != ' ')
        {
            ++position;
        }
        message.params.emplace_back(line.substr(paramStart, position - paramStart));
    }

    return true;
}

std::string formatMessage(const Message &message)
{
    std::string result;
    if (!message.prefix.empty())
    {
        result.push_back(':');
        result.append(message.prefix);
        result.push_back(' ');
    }

    result.append(message.command);
    for (const auto &param : message.params)
    {
        result.push_back(' ');
        result.append(param);
    }

    if (message.hasTrailing)
    {
        result.append(" :");
        result.append(message.trailing);
    }
    return result;
}
} // namespace irc
