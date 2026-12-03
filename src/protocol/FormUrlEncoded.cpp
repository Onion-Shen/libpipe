#include "FormUrlEncoded.h"

#include <cctype>
#include <utility>

namespace wwwform
{
namespace
{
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

bool isUnreserved(unsigned char ch)
{
    // The WHATWG form-urlencoded percent-encode set keeps alphanumerics and
    // "*-._" verbatim; notably '~' is escaped here even though some URL
    // encoders leave it alone.
    return std::isalnum(ch) != 0 || ch == '*' || ch == '-' || ch == '.' || ch == '_';
}

bool fail(std::string *error, std::string message)
{
    if (error != nullptr)
    {
        *error = std::move(message);
    }
    return false;
}
} // namespace

bool percentDecode(std::string_view text, std::string &out, std::string *error, std::size_t maxBytes)
{
    out.clear();
    out.reserve(text.size());

    for (std::size_t index = 0; index < text.size(); ++index)
    {
        auto ch = text[index];
        if (ch == '+')
        {
            // Form encoding uses '+' for space; this is not a literal plus.
            out.push_back(' ');
        }
        else if (ch == '%')
        {
            // Reject truncated or non-hex escapes instead of copying '%'
            // through: silently keeping malformed data hides corruption and
            // defeats callers' validation.
            if (index + 2 >= text.size())
            {
                return fail(error, "truncated percent escape");
            }
            auto high = hexValue(text[index + 1]);
            auto low = hexValue(text[index + 2]);
            if (high < 0 || low < 0)
            {
                return fail(error, "invalid percent escape");
            }
            out.push_back(static_cast<char>((high << 4) | low));
            index += 2;
        }
        else
        {
            out.push_back(ch);
        }

        if (maxBytes != 0 && out.size() > maxBytes)
        {
            return fail(error, "decoded value is too long");
        }
    }
    return true;
}

void percentEncode(std::string_view text, std::string &out, bool plusForSpace)
{
    static constexpr char hex[] = "0123456789ABCDEF";

    out.clear();
    out.reserve(text.size());
    for (auto ch : text)
    {
        // Uppercase hex matches the WHATWG serializer and most servers'
        // canonical output, which keeps round-trip comparisons stable.
        if (plusForSpace && ch == ' ')
        {
            out.push_back('+');
        }
        else if (isUnreserved(static_cast<unsigned char>(ch)))
        {
            out.push_back(ch);
        }
        else
        {
            auto byte = static_cast<unsigned char>(ch);
            out.push_back('%');
            out.push_back(hex[byte >> 4]);
            out.push_back(hex[byte & 0x0f]);
        }
    }
}

bool parse(std::string_view body, std::vector<Field> &fields, std::string *error, const Limits &limits)
{
    fields.clear();

    if (body.size() > limits.maxBodyBytes)
    {
        return fail(error, "form body is too large");
    }

    std::size_t position = 0;
    while (position < body.size())
    {
        auto ampersand = body.find('&', position);
        auto end = ampersand == std::string_view::npos ? body.size() : ampersand;
        auto pair = body.substr(position, end - position);
        position = end + 1;

        if (pair.empty())
        {
            // Skip separators from "&&" or a trailing '&' instead of emitting
            // phantom fields; "a=" is different and keeps an empty value.
            if (ampersand == std::string_view::npos)
            {
                break;
            }
            continue;
        }

        auto equals = pair.find('=');
        auto rawName = equals == std::string_view::npos ? pair : pair.substr(0, equals);
        auto rawValue = equals == std::string_view::npos ? std::string_view{} : pair.substr(equals + 1);

        if (fields.size() >= limits.maxPairs)
        {
            return fail(error, "too many form fields");
        }

        Field field;
        if (!percentDecode(rawName, field.name, error, limits.maxNameBytes))
        {
            return false;
        }
        if (!percentDecode(rawValue, field.value, error, limits.maxValueBytes))
        {
            return false;
        }
        fields.push_back(std::move(field));

        if (ampersand == std::string_view::npos)
        {
            break;
        }
    }
    return true;
}

std::string encode(const std::vector<Field> &fields)
{
    std::string out;
    for (std::size_t index = 0; index < fields.size(); ++index)
    {
        if (index != 0)
        {
            out.push_back('&');
        }

        std::string encoded;
        percentEncode(fields[index].name, encoded, true);
        out += encoded;
        out.push_back('=');

        percentEncode(fields[index].value, encoded, true);
        out += encoded;
    }
    return out;
}
} // namespace wwwform
