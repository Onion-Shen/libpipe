#include "MediaType.h"

#include <cctype>
#include <utility>

namespace mime
{
namespace
{
// RFC 7230 tchar. Anything outside this set (including separators such as
// '/', ';', '=' and whitespace) must be quoted when it appears in a value.
bool isTokenChar(unsigned char ch)
{
    if (std::isalnum(ch) != 0)
    {
        return true;
    }

    switch (ch)
    {
    case '!':
    case '#':
    case '$':
    case '%':
    case '&':
    case '\'':
    case '*':
    case '+':
    case '-':
    case '.':
    case '^':
    case '_':
    case '`':
    case '|':
    case '~':
        return true;
    default:
        return false;
    }
}

bool isWhitespace(char ch)
{
    return ch == ' ' || ch == '\t';
}

void skipWhitespace(std::string_view text, std::size_t &position)
{
    while (position < text.size() && isWhitespace(text[position]))
    {
        ++position;
    }
}

std::string lowercase(std::string_view text)
{
    std::string result(text);
    for (auto &ch : result)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return result;
}

bool fail(std::string *error, std::string message)
{
    if (error != nullptr)
    {
        *error = std::move(message);
    }
    return false;
}

bool parseToken(std::string_view text, std::size_t &position, std::size_t maxBytes, std::string &out,
                std::string *error, const char *what)
{
    auto start = position;
    while (position < text.size() && isTokenChar(static_cast<unsigned char>(text[position])))
    {
        ++position;
    }

    if (position == start)
    {
        return fail(error, std::string("missing ") + what);
    }
    if (position - start > maxBytes)
    {
        return fail(error, std::string(what) + " is too long");
    }

    out.assign(text.substr(start, position - start));
    return true;
}

bool parseQuoted(std::string_view text, std::size_t &position, std::size_t maxBytes, std::string &out,
                 std::string *error)
{
    ++position;
    while (position < text.size())
    {
        auto ch = text[position++];
        if (ch == '"')
        {
            return true;
        }

        if (ch == '\\')
        {
            // quoted-pair: the next byte is taken literally. Unescaping keeps
            // the decoded value, which is what round-trip formatting needs.
            if (position >= text.size())
            {
                return fail(error, "unterminated escape in quoted parameter");
            }
            out.push_back(text[position++]);
        }
        else
        {
            // Reject CR/LF and other controls: they are never legal in a
            // header value and are a common header-injection vector.
            auto byte = static_cast<unsigned char>(ch);
            if ((byte < 0x20 && ch != '\t') || byte == 0x7f)
            {
                return fail(error, "control character in quoted parameter");
            }
            out.push_back(ch);
        }

        if (out.size() > maxBytes)
        {
            return fail(error, "parameter value is too long");
        }
    }

    return fail(error, "unterminated quoted parameter");
}
} // namespace

std::string MediaType::parameter(std::string_view name) const
{
    auto key = lowercase(name);
    for (const auto &entry : parameters)
    {
        if (entry.first == key)
        {
            return entry.second;
        }
    }
    return {};
}

bool parseMediaType(std::string_view value, MediaType &mediaType, std::string *error,
                    const MediaTypeLimits &limits)
{
    mediaType = MediaType{};

    if (value.size() > limits.maxLength)
    {
        return fail(error, "media type is too long");
    }

    std::size_t position = 0;
    skipWhitespace(value, position);

    std::string type;
    if (!parseToken(value, position, limits.maxTokenBytes, type, error, "media type"))
    {
        return false;
    }
    if (position >= value.size() || value[position] != '/')
    {
        return fail(error, "media type is missing '/'");
    }
    ++position;

    std::string subtype;
    if (!parseToken(value, position, limits.maxTokenBytes, subtype, error, "media subtype"))
    {
        return false;
    }

    // RFC 7231 defines type and subtype as case-insensitive, but parameter
    // values (boundaries, filenames) may be case-sensitive, so only the names
    // are normalized.
    mediaType.type = lowercase(type);
    mediaType.subtype = lowercase(subtype);

    while (true)
    {
        skipWhitespace(value, position);
        if (position >= value.size())
        {
            return true;
        }
        if (value[position] != ';')
        {
            return fail(error, "unexpected character after media type");
        }
        ++position;
        skipWhitespace(value, position);

        std::string name;
        if (!parseToken(value, position, limits.maxTokenBytes, name, error, "parameter name"))
        {
            return false;
        }
        skipWhitespace(value, position);
        if (position >= value.size() || value[position] != '=')
        {
            return fail(error, "parameter is missing '='");
        }
        ++position;
        skipWhitespace(value, position);

        std::string parameterValue;
        if (position < value.size() && value[position] == '"')
        {
            if (!parseQuoted(value, position, limits.maxTokenBytes, parameterValue, error))
            {
                return false;
            }
        }
        else if (!parseToken(value, position, limits.maxTokenBytes, parameterValue, error, "parameter value"))
        {
            return false;
        }

        auto key = lowercase(name);
        // Duplicate parameters are resolved last-wins rather than rejected:
        // this matches common HTTP stacks and keeps `charset=` overrides working.
        bool replaced = false;
        for (auto &entry : mediaType.parameters)
        {
            if (entry.first == key)
            {
                entry.second = parameterValue;
                replaced = true;
                break;
            }
        }
        if (!replaced)
        {
            if (mediaType.parameters.size() >= limits.maxParameters)
            {
                return fail(error, "too many media type parameters");
            }
            mediaType.parameters.emplace_back(std::move(key), std::move(parameterValue));
        }
    }
}

std::string formatMediaType(const MediaType &mediaType)
{
    std::string out = mediaType.type + "/" + mediaType.subtype;
    for (const auto &[name, value] : mediaType.parameters)
    {
        out += "; ";
        out += name;
        out += '=';

        // Only quote when required; an empty value must also be quoted because
        // there is no token representation for it.
        bool plain = !value.empty();
        for (auto ch : value)
        {
            if (!isTokenChar(static_cast<unsigned char>(ch)))
            {
                plain = false;
                break;
            }
        }

        if (plain)
        {
            out += value;
            continue;
        }

        out += '"';
        for (auto ch : value)
        {
            if (ch == '"' || ch == '\\')
            {
                out += '\\';
            }
            out += ch;
        }
        out += '"';
    }
    return out;
}
} // namespace mime
