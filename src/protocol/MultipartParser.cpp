#include "MultipartParser.h"

#include <cctype>
#include <string>
#include <utility>

namespace mime
{
namespace
{
constexpr std::size_t kMaxBoundaryLength = 70;

char lowerAscii(char ch)
{
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
}

std::string lowerCopy(std::string_view text)
{
    std::string copy(text);
    for (auto &ch : copy)
    {
        ch = lowerAscii(ch);
    }
    return copy;
}

bool equalsIgnoreCase(std::string_view first, std::string_view second)
{
    if (first.size() != second.size())
    {
        return false;
    }
    for (std::size_t index = 0; index < first.size(); ++index)
    {
        if (lowerAscii(first[index]) != lowerAscii(second[index]))
        {
            return false;
        }
    }
    return true;
}

std::string_view trim(std::string_view text)
{
    auto begin = text.begin();
    auto end = text.end();
    while (begin != end && (*begin == ' ' || *begin == '\t'))
    {
        ++begin;
    }
    while (end != begin && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
    {
        --end;
    }
    return std::string_view(begin, static_cast<std::size_t>(end - begin));
}

bool isTokenChar(char ch)
{
    if (std::isalnum(static_cast<unsigned char>(ch)) != 0)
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

bool fail(std::string *error, std::string message)
{
    if (error != nullptr)
    {
        *error = std::move(message);
    }
    return false;
}

bool validateBoundary(std::string_view boundary, std::string *error)
{
    if (boundary.empty() || boundary.size() > kMaxBoundaryLength)
    {
        return fail(error, "invalid multipart boundary length");
    }
    for (char ch : boundary)
    {
        if (ch < 0x20 || ch > 0x7e)
        {
            return fail(error, "invalid multipart boundary character");
        }
    }
    return true;
}

/// Parses `; name=value` parameters from a header value (Content-Type or
/// Content-Disposition). Quoted strings support backslash escapes.
bool parseParameters(std::string_view value, std::vector<std::pair<std::string, std::string>> &parameters,
                     std::string *error)
{
    std::size_t index = 0;
    while (index < value.size() && value[index] != ';')
    {
        if (value[index] == '\r' || value[index] == '\n')
        {
            return fail(error, "invalid header parameter list");
        }
        ++index;
    }

    while (index < value.size())
    {
        ++index;
        while (index < value.size() && (value[index] == ' ' || value[index] == '\t'))
        {
            ++index;
        }
        if (index >= value.size())
        {
            break;
        }

        auto nameStart = index;
        while (index < value.size() && isTokenChar(value[index]))
        {
            ++index;
        }
        if (index == nameStart)
        {
            return fail(error, "invalid parameter name");
        }
        std::string name = lowerCopy(value.substr(nameStart, index - nameStart));

        while (index < value.size() && (value[index] == ' ' || value[index] == '\t'))
        {
            ++index;
        }
        if (index >= value.size() || value[index] != '=')
        {
            return fail(error, "missing parameter value");
        }
        ++index;
        while (index < value.size() && (value[index] == ' ' || value[index] == '\t'))
        {
            ++index;
        }

        std::string parameterValue;
        if (index < value.size() && value[index] == '"')
        {
            ++index;
            bool closed = false;
            while (index < value.size())
            {
                char ch = value[index++];
                if (ch == '"')
                {
                    closed = true;
                    break;
                }
                if (ch == '\r' || ch == '\n')
                {
                    return fail(error, "invalid quoted parameter");
                }
                if (ch == '\\')
                {
                    if (index >= value.size())
                    {
                        break;
                    }
                    ch = value[index++];
                }
                parameterValue.push_back(ch);
            }
            if (!closed)
            {
                return fail(error, "unterminated quoted parameter");
            }
        }
        else
        {
            auto start = index;
            while (index < value.size() && value[index] != ';')
            {
                ++index;
            }
            parameterValue = std::string(trim(value.substr(start, index - start)));
        }

        parameters.emplace_back(std::move(name), std::move(parameterValue));

        while (index < value.size() && (value[index] == ' ' || value[index] == '\t'))
        {
            ++index;
        }
        if (index < value.size() && value[index] != ';')
        {
            return fail(error, "invalid parameter separator");
        }
    }
    return true;
}

enum class BoundaryKind
{
    None = 0,
    Regular,
    Close
};

BoundaryKind classifyBoundary(std::string_view body, std::size_t position, std::string_view marker)
{
    if (position > body.size() || body.size() - position < marker.size())
    {
        return BoundaryKind::None;
    }
    if (body.compare(position, marker.size(), marker) != 0)
    {
        return BoundaryKind::None;
    }

    auto after = position + marker.size();
    auto remaining = body.size() - after;
    if (remaining >= 2 && body[after] == '-' && body[after + 1] == '-')
    {
        return BoundaryKind::Close;
    }
    if (remaining >= 2 && body[after] == '\r' && body[after + 1] == '\n')
    {
        return BoundaryKind::Regular;
    }
    if (remaining >= 1 && body[after] == '\n')
    {
        return BoundaryKind::Regular;
    }
    return BoundaryKind::None;
}

/// Finds the next line that starts with `marker`. Lines where the marker is
/// followed by other text are treated as content, not delimiters.
std::size_t findBoundary(std::string_view body, std::size_t from, std::string_view marker)
{
    if (classifyBoundary(body, from, marker) != BoundaryKind::None)
    {
        return from;
    }

    std::string needle = "\n" + std::string(marker);
    auto search = from;
    while (search < body.size())
    {
        auto found = body.find(needle, search);
        if (found == std::string_view::npos)
        {
            return std::string_view::npos;
        }
        auto position = found + 1;
        if (classifyBoundary(body, position, marker) != BoundaryKind::None)
        {
            return position;
        }
        search = found + 1;
    }
    return std::string_view::npos;
}
} // namespace

std::string Part::header(std::string_view name) const
{
    for (const auto &[key, value] : headers)
    {
        if (equalsIgnoreCase(key, name))
        {
            return value;
        }
    }
    return std::string();
}

std::string Part::contentType() const
{
    return header("Content-Type");
}

std::string Part::dispositionParameter(std::string_view parameter) const
{
    auto disposition = header("Content-Disposition");
    if (disposition.empty())
    {
        return std::string();
    }

    std::vector<std::pair<std::string, std::string>> parameters;
    if (!parseParameters(disposition, parameters, nullptr))
    {
        return std::string();
    }
    for (const auto &[key, value] : parameters)
    {
        if (equalsIgnoreCase(key, parameter))
        {
            return value;
        }
    }
    return std::string();
}

std::string Part::name() const
{
    return dispositionParameter("name");
}

std::string Part::filename() const
{
    return dispositionParameter("filename");
}

bool extractBoundary(std::string_view contentType, std::string &boundary, std::string *error)
{
    if (error != nullptr)
    {
        error->clear();
    }

    auto semicolon = contentType.find(';');
    auto media = trim(contentType.substr(0, semicolon));
    if (media.size() <= 10 || !equalsIgnoreCase(media.substr(0, 10), "multipart/"))
    {
        return fail(error, "content type is not multipart");
    }

    std::vector<std::pair<std::string, std::string>> parameters;
    if (!parseParameters(contentType, parameters, error))
    {
        return false;
    }
    for (const auto &[name, value] : parameters)
    {
        if (name == "boundary")
        {
            if (!validateBoundary(value, error))
            {
                return false;
            }
            boundary = value;
            return true;
        }
    }
    return fail(error, "missing multipart boundary parameter");
}

bool parseMultipart(std::string_view body, std::string_view boundary, std::vector<Part> &parts, std::string *error,
                    const Limits &limits)
{
    if (error != nullptr)
    {
        error->clear();
    }
    if (!validateBoundary(boundary, error))
    {
        return false;
    }

    const std::string marker = "--" + std::string(boundary);
    auto position = findBoundary(body, 0, marker);
    if (position == std::string_view::npos)
    {
        return fail(error, "missing multipart boundary");
    }

    std::vector<Part> parsed;
    while (true)
    {
        auto kind = classifyBoundary(body, position, marker);
        if (kind == BoundaryKind::Close)
        {
            parts = std::move(parsed);
            return true;
        }

        auto afterMarker = position + marker.size();
        position = body[afterMarker] == '\r' ? afterMarker + 2 : afterMarker + 1;

        if (parsed.size() >= limits.maxParts)
        {
            return fail(error, "multipart has too many parts");
        }

        Part part;
        std::size_t headerBytes = 0;
        while (true)
        {
            auto newline = body.find('\n', position);
            if (newline == std::string_view::npos)
            {
                return fail(error, "unterminated multipart headers");
            }

            std::string_view line = body.substr(position, newline - position);
            position = newline + 1;
            if (!line.empty() && line.back() == '\r')
            {
                line.remove_suffix(1);
            }
            headerBytes += line.size() + 1;
            if (headerBytes > limits.maxHeaderBytes)
            {
                return fail(error, "multipart headers exceed limit");
            }
            if (line.empty())
            {
                break;
            }

            if (line.front() == ' ' || line.front() == '\t')
            {
                if (part.headers.empty())
                {
                    return fail(error, "multipart header continuation without header");
                }
                auto continuation = trim(line);
                if (!part.headers.back().second.empty() && !continuation.empty())
                {
                    part.headers.back().second.push_back(' ');
                }
                part.headers.back().second.append(continuation);
                continue;
            }

            auto colon = line.find(':');
            if (colon == std::string_view::npos)
            {
                return fail(error, "malformed multipart header");
            }
            auto name = trim(line.substr(0, colon));
            if (name.empty())
            {
                return fail(error, "malformed multipart header");
            }
            for (char ch : name)
            {
                if (ch == ':' || ch == ' ' || ch == '\t' || static_cast<unsigned char>(ch) < 0x20)
                {
                    return fail(error, "malformed multipart header");
                }
            }
            if (part.headers.size() >= limits.maxHeaderCount)
            {
                return fail(error, "too many multipart headers");
            }
            part.headers.emplace_back(std::string(name), std::string(trim(line.substr(colon + 1))));
        }

        auto boundaryPosition = findBoundary(body, position, marker);
        if (boundaryPosition == std::string_view::npos)
        {
            return fail(error, "missing closing multipart boundary");
        }

        auto bodyEnd = boundaryPosition;
        if (bodyEnd > position && body[bodyEnd - 1] == '\n')
        {
            --bodyEnd;
            if (bodyEnd > position && body[bodyEnd - 1] == '\r')
            {
                --bodyEnd;
            }
        }
        if (bodyEnd - position > limits.maxPartBytes)
        {
            return fail(error, "multipart part exceeds size limit");
        }

        part.body.assign(body.substr(position, bodyEnd - position));
        parsed.push_back(std::move(part));
        position = boundaryPosition;
    }
}

bool parseMultipartContent(std::string_view contentType, std::string_view body, std::vector<Part> &parts,
                           std::string *error, const Limits &limits)
{
    std::string boundary;
    if (!extractBoundary(contentType, boundary, error))
    {
        return false;
    }
    return parseMultipart(body, boundary, parts, error, limits);
}
} // namespace mime
