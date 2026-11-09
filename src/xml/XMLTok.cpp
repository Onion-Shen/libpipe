#include "XMLTok.h"

#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace
{
bool isSpace(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

std::string_view trimView(std::string_view text)
{
    while (!text.empty() && isSpace(text.front()))
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && isSpace(text.back()))
    {
        text.remove_suffix(1);
    }
    return text;
}

void appendUtf8(std::string &output, std::uint32_t codePoint)
{
    if (codePoint <= 0x7F)
    {
        output.push_back(static_cast<char>(codePoint));
    }
    else if (codePoint <= 0x7FF)
    {
        output.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
        output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
    else if (codePoint <= 0xFFFF)
    {
        output.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
    else if (codePoint <= 0x10FFFF)
    {
        output.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
        output.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
}

std::map<std::string, std::string> parseAttributes(std::string_view text, bool skipLeadingName)
{
    std::map<std::string, std::string> attributes;
    std::size_t index = 0;

    auto skipWhitespace = [&text, &index]() {
        while (index < text.size() && isSpace(text[index]))
        {
            ++index;
        }
    };

    skipWhitespace();

    if (skipLeadingName)
    {
        auto nameStart = index;
        while (index < text.size() && !isSpace(text[index]) && text[index] != '=')
        {
            ++index;
        }

        if (index < text.size() && text[index] == '=')
        {
            index = nameStart;
        }
        else
        {
            skipWhitespace();
        }
    }

    while (index < text.size())
    {
        skipWhitespace();
        if (index >= text.size())
        {
            break;
        }

        auto keyStart = index;
        while (index < text.size() && !isSpace(text[index]) && text[index] != '=')
        {
            ++index;
        }

        auto key = trimView(text.substr(keyStart, index - keyStart));
        skipWhitespace();

        if (index >= text.size() || text[index] != '=')
        {
            throw std::runtime_error("attribute is missing '=': " + std::string(key));
        }

        ++index;
        skipWhitespace();

        if (index >= text.size())
        {
            throw std::runtime_error("attribute is missing a value: " + std::string(key));
        }

        std::string value;
        if (text[index] == '"' || text[index] == '\'')
        {
            auto quote = text[index++];
            auto valueStart = index;
            while (index < text.size() && text[index] != quote)
            {
                ++index;
            }
            if (index >= text.size())
            {
                throw std::runtime_error("unterminated attribute value: " + std::string(key));
            }
            value = xml::decodeEntities(text.substr(valueStart, index - valueStart));
            ++index;
        }
        else
        {
            auto valueStart = index;
            while (index < text.size() && !isSpace(text[index]) && text[index] != '>')
            {
                ++index;
            }
            value = xml::decodeEntities(text.substr(valueStart, index - valueStart));
        }

        if (!key.empty())
        {
            attributes[std::string(key)] = std::move(value);
        }
    }

    return attributes;
}
} // namespace

std::string xml::decodeEntities(std::string_view text)
{
    std::string output;
    output.reserve(text.size());

    for (std::size_t index = 0; index < text.size(); ++index)
    {
        if (text[index] != '&')
        {
            output.push_back(text[index]);
            continue;
        }

        auto semicolon = text.find(';', index + 1);
        if (semicolon == std::string_view::npos || semicolon - index > 12)
        {
            output.push_back('&');
            continue;
        }

        auto entity = text.substr(index + 1, semicolon - index - 1);

        if (entity == "amp")
        {
            output.push_back('&');
        }
        else if (entity == "lt")
        {
            output.push_back('<');
        }
        else if (entity == "gt")
        {
            output.push_back('>');
        }
        else if (entity == "quot")
        {
            output.push_back('"');
        }
        else if (entity == "apos")
        {
            output.push_back('\'');
        }
        else if (entity.size() > 1 && entity.front() == '#')
        {
            std::uint32_t codePoint = 0;
            auto digits = entity.substr(1);
            int base = 10;
            if (!digits.empty() && (digits.front() == 'x' || digits.front() == 'X'))
            {
                base = 16;
                digits.remove_prefix(1);
            }

            auto result = std::from_chars(digits.data(), digits.data() + digits.size(), codePoint, base);
            if (result.ec != std::errc() || result.ptr != digits.data() + digits.size())
            {
                output.push_back('&');
                continue;
            }

            appendUtf8(output, codePoint);
        }
        else
        {
            output.push_back('&');
            continue;
        }

        index = semicolon;
    }

    return output;
}

std::string xml::escapeText(std::string_view text)
{
    std::string output;
    output.reserve(text.size());

    for (auto ch : text)
    {
        switch (ch)
        {
        case '&':
            output += "&amp;";
            break;
        case '<':
            output += "&lt;";
            break;
        case '>':
            output += "&gt;";
            break;
        default:
            output.push_back(ch);
            break;
        }
    }

    return output;
}

std::string xml::escapeAttribute(std::string_view text)
{
    std::string output;
    output.reserve(text.size());

    for (auto ch : text)
    {
        switch (ch)
        {
        case '&':
            output += "&amp;";
            break;
        case '<':
            output += "&lt;";
            break;
        case '>':
            output += "&gt;";
            break;
        case '"':
            output += "&quot;";
            break;
        case '\'':
            output += "&apos;";
            break;
        default:
            output.push_back(ch);
            break;
        }
    }

    return output;
}

XMLTok::XMLTok(std::string _content, TokType _type) : content(std::move(_content)), type(_type)
{
}

std::string XMLTok::tagName() const
{
    if (type != TokType::TagDeclare && type != TokType::TagEnd)
    {
        return {};
    }

    auto trimmed = trimView(content);
    auto end = trimmed.find_first_of(" \t\r\n");
    return std::string(trimmed.substr(0, end));
}

std::map<std::string, std::string> XMLTok::attribute() const
{
    if (type != TokType::TagDeclare)
    {
        return {};
    }

    auto name = tagName();
    auto trimmed = trimView(content);
    if (name.size() >= trimmed.size())
    {
        return {};
    }

    return parseAttributes(trimmed.substr(name.size()), false);
}

std::map<std::string, std::string> XMLTok::fileAttribute() const
{
    if (type != TokType::FileAttribute)
    {
        return {};
    }

    return parseAttributes(content, true);
}

std::string XMLTok::type2Str() const
{
    switch (type)
    {
    case TokType::Init:
        return "Init";
    case TokType::Comment:
        return "Comment";
    case TokType::FileAttribute:
        return "FileAttribute";
    case TokType::TagStart:
        return "TagStart";
    case TokType::TagDeclare:
        return "TagDeclare";
    case TokType::TagEnd:
        return "TagEnd";
    case TokType::Content:
        return "Content";
    case TokType::DocType:
        return "DocType";
    case TokType::CData:
        return "CData";
    }
    return "Unknown";
}

std::ostream &operator<<(std::ostream &os, const XMLTok &tok)
{
    os << "type    : " << tok.type2Str() << std::endl;
    os << "content : " << tok.content;
    return os;
}

std::ostream &operator<<(std::ostream &os, const XMLTok *tok)
{
    if (tok)
    {
        os << *tok;
    }
    return os;
}
