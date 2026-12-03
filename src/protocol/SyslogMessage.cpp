#include "SyslogMessage.h"

#include <cctype>
#include <utility>

namespace syslog
{
namespace
{
bool fail(std::string *error, std::string message)
{
    if (error != nullptr)
    {
        *error = std::move(message);
    }
    return false;
}

bool parsePriority(std::string_view text, std::size_t &position, int &facility, int &severity,
                   std::string *error)
{
    if (position >= text.size() || text[position] != '<')
    {
        return fail(error, "syslog message is missing '<PRI>'");
    }
    ++position;

    int value = 0;
    std::size_t digits = 0;
    while (position < text.size() && std::isdigit(static_cast<unsigned char>(text[position])) != 0)
    {
        value = value * 10 + (text[position] - '0');
        ++position;
        if (++digits > 3)
        {
            return fail(error, "syslog priority has too many digits");
        }
    }

    if (digits == 0 || position >= text.size() || text[position] != '>')
    {
        return fail(error, "malformed syslog priority");
    }
    ++position;

    // PRI is facility * 8 + severity, so the RFC range is 0..191.
    if (value > 191)
    {
        return fail(error, "syslog priority is out of range");
    }

    facility = value / 8;
    severity = value % 8;
    return true;
}

bool takeToken(std::string_view text, std::size_t &position, std::string &out, std::size_t maxBytes,
               std::string *error, const char *what)
{
    auto start = position;
    while (position < text.size() && text[position] != ' ')
    {
        ++position;
    }
    if (position - start > maxBytes)
    {
        return fail(error, std::string(what) + " is too long");
    }
    out.assign(text.substr(start, position - start));
    return true;
}

bool parseStructuredData(std::string_view text, std::size_t &position, Message &message,
                         const Limits &limits, std::string *error)
{
    if (position >= text.size())
    {
        return fail(error, "missing structured data");
    }
    if (text[position] == '-')
    {
        ++position;
        return true;
    }
    if (text[position] != '[')
    {
        return fail(error, "malformed structured data");
    }

    while (position < text.size() && text[position] == '[')
    {
        if (message.structuredData.size() >= limits.maxFields)
        {
            return fail(error, "too many structured data elements");
        }

        ++position;
        StructuredDataElement element;
        // SD-ID is a printable ASCII token without '=', '"', ']' or space;
        // enforcing that keeps the header unambiguous and prevents smuggling.
        while (position < text.size() && text[position] != ' ' && text[position] != ']')
        {
            auto ch = static_cast<unsigned char>(text[position]);
            if (ch <= 32 || ch >= 127 || ch == '=' || ch == '"')
            {
                return fail(error, "invalid structured data id");
            }
            element.id.push_back(text[position++]);
        }
        if (element.id.empty() || element.id.size() > limits.maxFieldBytes)
        {
            return fail(error, "invalid structured data id");
        }

        while (position < text.size() && text[position] == ' ')
        {
            ++position;

            StructuredDataParam param;
            while (position < text.size() && text[position] != '=' && text[position] != ' ' &&
                   text[position] != ']')
            {
                auto ch = static_cast<unsigned char>(text[position]);
                if (ch <= 32 || ch >= 127 || ch == '"')
                {
                    return fail(error, "invalid structured data parameter name");
                }
                param.name.push_back(text[position++]);
            }
            if (param.name.empty() || param.name.size() > limits.maxFieldBytes)
            {
                return fail(error, "invalid structured data parameter name");
            }
            if (position >= text.size() || text[position] != '=')
            {
                return fail(error, "structured data parameter is missing '='");
            }
            ++position;
            if (position >= text.size() || text[position] != '"')
            {
                return fail(error, "structured data parameter is missing '\"'");
            }
            ++position;

            while (position < text.size())
            {
                auto ch = text[position++];
                if (ch == '"')
                {
                    break;
                }
                if (ch == '\\')
                {
                    // RFC 5424 only defines these three escapes; an unknown
                    // escape is a protocol error, not a literal backslash.
                    if (position >= text.size())
                    {
                        return fail(error, "truncated structured data escape");
                    }
                    auto escaped = text[position++];
                    if (escaped != '"' && escaped != '\\' && escaped != ']')
                    {
                        return fail(error, "invalid structured data escape");
                    }
                    param.value.push_back(escaped);
                }
                else
                {
                    param.value.push_back(ch);
                }

                if (param.value.size() > limits.maxFieldBytes)
                {
                    return fail(error, "structured data value is too long");
                }
            }

            if (position > text.size() || text[position - 1] != '"')
            {
                return fail(error, "unterminated structured data value");
            }

            if (element.params.size() >= limits.maxSdParams)
            {
                return fail(error, "too many structured data parameters");
            }
            element.params.push_back(std::move(param));
        }

        if (position >= text.size() || text[position] != ']')
        {
            return fail(error, "unterminated structured data element");
        }
        ++position;
        message.structuredData.push_back(std::move(element));
    }

    if (position < text.size() && text[position] != ' ')
    {
        return fail(error, "unexpected character after structured data");
    }
    return true;
}

bool isTimestampStart(std::string_view text, std::size_t position)
{
    static constexpr const char *months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (position + 3 > text.size())
    {
        return false;
    }
    auto prefix = text.substr(position, 3);
    for (auto month : months)
    {
        if (prefix == month)
        {
            return true;
        }
    }
    return false;
}

bool parseRfc5424(std::string_view text, std::size_t position, Message &message, const Limits &limits,
                  std::string *error)
{
    message.rfc5424 = true;

    if (!takeToken(text, position, message.version, limits.maxFieldBytes, error, "version"))
    {
        return false;
    }
    if (message.version != "1")
    {
        return fail(error, "unsupported syslog version");
    }
    if (position >= text.size() || text[position] != ' ')
    {
        return fail(error, "truncated syslog header");
    }
    ++position;

    struct Field
    {
        std::string *out;
        const char *name;
    };
    const Field fields[] = {{&message.timestamp, "timestamp"},
                            {&message.hostname, "hostname"},
                            {&message.appName, "app name"},
                            {&message.procId, "process id"},
                            {&message.msgId, "message id"}};

    for (const auto &field : fields)
    {
        if (!takeToken(text, position, *field.out, limits.maxFieldBytes, error, field.name))
        {
            return false;
        }
        if (*field.out == "-")
        {
            field.out->clear();
        }
        else if (field.out->empty())
        {
            return fail(error, "empty syslog header field");
        }
        if (position >= text.size() || text[position] != ' ')
        {
            return fail(error, "truncated syslog header");
        }
        ++position;
    }

    if (!parseStructuredData(text, position, message, limits, error))
    {
        return false;
    }

    if (position < text.size())
    {
        if (text[position] != ' ')
        {
            return fail(error, "unexpected character after syslog header");
        }
        ++position;
        message.message.assign(text.substr(position));
    }
    return true;
}

bool parseRfc3164(std::string_view text, std::size_t position, Message &message, const Limits &limits,
                  std::string *error)
{
    // RFC 3164 has no version token; the fixed-width "Mmm dd hh:mm:ss" prefix
    // is the only reliable discriminator from RFC 5424.
    if (!isTimestampStart(text, position) || position + 15 > text.size())
    {
        return fail(error, "unsupported syslog message format");
    }

    auto timestamp = text.substr(position, 15);
    if (timestamp[3] != ' ' || timestamp[6] != ' ' || timestamp[9] != ':' || timestamp[12] != ':')
    {
        return fail(error, "malformed RFC 3164 timestamp");
    }
    message.timestamp.assign(timestamp);
    position += 15;
    if (position >= text.size() || text[position] != ' ')
    {
        return fail(error, "truncated RFC 3164 header");
    }
    ++position;

    if (!takeToken(text, position, message.hostname, limits.maxFieldBytes, error, "hostname"))
    {
        return false;
    }
    if (message.hostname.empty() || position >= text.size() || text[position] != ' ')
    {
        return fail(error, "truncated RFC 3164 hostname");
    }
    ++position;

    auto tagStart = position;
    while (position < text.size() && text[position] != ':' && text[position] != '[' &&
           text[position] != ' ')
    {
        ++position;
    }
    message.appName.assign(text.substr(tagStart, position - tagStart));
    if (message.appName.size() > limits.maxFieldBytes)
    {
        return fail(error, "RFC 3164 tag is too long");
    }

    if (position < text.size() && text[position] == '[')
    {
        ++position;
        auto pidStart = position;
        while (position < text.size() && text[position] != ']')
        {
            ++position;
        }
        if (position >= text.size())
        {
            return fail(error, "unterminated RFC 3164 process id");
        }
        message.procId.assign(text.substr(pidStart, position - pidStart));
        if (message.procId.size() > limits.maxFieldBytes)
        {
            return fail(error, "RFC 3164 process id is too long");
        }
        ++position;
    }

    if (position < text.size() && text[position] == ':')
    {
        ++position;
        if (position < text.size() && text[position] == ' ')
        {
            ++position;
        }
    }
    else if (position < text.size() && text[position] == ' ')
    {
        ++position;
    }
    message.message.assign(text.substr(position));
    return true;
}
} // namespace

bool parse(std::string_view text, Message &message, std::string *error, const Limits &limits)
{
    message = Message{};

    if (text.size() > limits.maxBytes)
    {
        return fail(error, "syslog message is too large");
    }

    std::size_t position = 0;
    if (!parsePriority(text, position, message.facility, message.severity, error))
    {
        return false;
    }

    if (position + 1 < text.size() && text[position] == '1' && text[position + 1] == ' ')
    {
        // A version token followed by SP can only be RFC 5424; RFC 3164 starts
        // with the three-letter month, so the two grammars never overlap.
        return parseRfc5424(text, position, message, limits, error);
    }
    return parseRfc3164(text, position, message, limits, error);
}

std::string format(const Message &message)
{
    auto facility = message.facility < 0 ? 1 : message.facility;
    auto severity = message.severity < 0 ? 5 : message.severity;
    auto priority = facility * 8 + severity;

    std::string out = "<" + std::to_string(priority) + ">";

    if (message.rfc5424)
    {
        // RFC 5424 represents "absent" with NILVALUE; emitting an empty field
        // would shift every following column and corrupt the header.
        auto nil = [](const std::string &value) { return value.empty() ? std::string("-") : value; };

        out += "1 ";
        out += nil(message.timestamp);
        out += ' ';
        out += nil(message.hostname);
        out += ' ';
        out += nil(message.appName);
        out += ' ';
        out += nil(message.procId);
        out += ' ';
        out += nil(message.msgId);
        out += ' ';

        if (message.structuredData.empty())
        {
            out += '-';
        }
        else
        {
            for (const auto &element : message.structuredData)
            {
                out += '[';
                out += element.id;
                for (const auto &param : element.params)
                {
                    out += ' ';
                    out += param.name;
                    out += "=\"";
                    for (auto ch : param.value)
                    {
                        if (ch == '"' || ch == '\\' || ch == ']')
                        {
                            out += '\\';
                        }
                        out += ch;
                    }
                    out += '"';
                }
                out += ']';
            }
        }

        if (!message.message.empty())
        {
            out += ' ';
            out += message.message;
        }
        return out;
    }

    out += message.timestamp.empty() ? "Jan  1 00:00:00" : message.timestamp;
    out += ' ';
    out += message.hostname;
    out += ' ';
    out += message.appName;
    if (!message.procId.empty())
    {
        out += '[';
        out += message.procId;
        out += ']';
    }
    out += ": ";
    out += message.message;
    return out;
}
} // namespace syslog
