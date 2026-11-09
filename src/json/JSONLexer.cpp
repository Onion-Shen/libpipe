#include "JSONLexer.h"

#include <cctype>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace
{
bool isDigit(char ch)
{
    return ch >= '0' && ch <= '9';
}

bool isHex(char ch)
{
    return isDigit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

int hexValue(char ch)
{
    if (isDigit(ch))
    {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f')
    {
        return ch - 'a' + 10;
    }
    return ch - 'A' + 10;
}

std::uint32_t parseHex4(std::string_view text, std::size_t position)
{
    if (position + 4 > text.size())
    {
        throw std::runtime_error("truncated \\u escape in JSON string");
    }

    std::uint32_t value = 0;
    for (std::size_t index = 0; index < 4; ++index)
    {
        auto ch = text[position + index];
        if (!isHex(ch))
        {
            throw std::runtime_error("invalid hex digit in \\u escape");
        }
        value = (value << 4) | static_cast<std::uint32_t>(hexValue(ch));
    }
    return value;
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
    else
    {
        output.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
        output.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
}

bool isLiteralBoundary(char ch)
{
    return std::isspace(static_cast<unsigned char>(ch)) || ch == ',' || ch == ']' || ch == '}';
}
} // namespace

JSONLexer::JSONLexer(std::string filePath) : reader_(std::move(filePath))
{
}

JSONLexer::JSONLexer(std::vector<Util::byte> binaryData) : reader_(std::move(binaryData))
{
}

std::shared_ptr<JSONToken> JSONLexer::getNextToken()
{
    auto rest = reader_.remaining();
    while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.front())))
    {
        rest.remove_prefix(1);
    }

    if (rest.empty())
    {
        reader_.consume(reader_.remaining().size());
        return nullptr;
    }

    std::shared_ptr<JSONToken> token;
    auto ch = rest.front();

    if (ch == '"')
    {
        token = parseString(rest);
    }
    else if (ch == '-' || isDigit(ch))
    {
        token = parseNumber(rest);
    }
    else if (ch == 't' || ch == 'f' || ch == 'n')
    {
        token = parseLiteral(rest);
    }
    else
    {
        token = parsePunctuation(rest);
    }

    reader_.consume(reader_.remaining().size() - rest.size());
    return token;
}

std::shared_ptr<JSONToken> JSONLexer::parseString(std::string_view &rest)
{
    std::string value;
    std::size_t index = 1; // skip opening quote

    while (index < rest.size())
    {
        auto ch = rest[index];

        if (ch == '"')
        {
            rest.remove_prefix(index + 1);
            return std::make_shared<JSONToken>(TokenType::String, std::move(value));
        }

        if (static_cast<unsigned char>(ch) < 0x20)
        {
            throw std::runtime_error("unescaped control character in JSON string");
        }

        if (ch != '\\')
        {
            value.push_back(ch);
            ++index;
            continue;
        }

        if (index + 1 >= rest.size())
        {
            throw std::runtime_error("unterminated escape sequence in JSON string");
        }

        auto escape = rest[index + 1];
        switch (escape)
        {
        case '"':
            value.push_back('"');
            index += 2;
            break;
        case '\\':
            value.push_back('\\');
            index += 2;
            break;
        case '/':
            value.push_back('/');
            index += 2;
            break;
        case 'b':
            value.push_back('\b');
            index += 2;
            break;
        case 'f':
            value.push_back('\f');
            index += 2;
            break;
        case 'n':
            value.push_back('\n');
            index += 2;
            break;
        case 'r':
            value.push_back('\r');
            index += 2;
            break;
        case 't':
            value.push_back('\t');
            index += 2;
            break;
        case 'u':
        {
            auto codePoint = parseHex4(rest, index + 2);
            index += 6;

            if (codePoint >= 0xD800 && codePoint <= 0xDBFF)
            {
                if (index + 1 >= rest.size() || rest[index] != '\\' || rest[index + 1] != 'u')
                {
                    throw std::runtime_error("unpaired UTF-16 high surrogate in JSON string");
                }

                auto low = parseHex4(rest, index + 2);
                if (low < 0xDC00 || low > 0xDFFF)
                {
                    throw std::runtime_error("invalid UTF-16 low surrogate in JSON string");
                }

                codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
                index += 6;
            }
            else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF)
            {
                throw std::runtime_error("unpaired UTF-16 low surrogate in JSON string");
            }

            appendUtf8(value, codePoint);
            break;
        }
        default:
            throw std::runtime_error("invalid escape sequence in JSON string");
        }
    }

    throw std::runtime_error("unterminated JSON string");
}

std::shared_ptr<JSONToken> JSONLexer::parseNumber(std::string_view &rest)
{
    std::size_t index = 0;

    if (rest[index] == '-')
    {
        ++index;
    }

    if (index >= rest.size() || !isDigit(rest[index]))
    {
        throw std::runtime_error("invalid JSON number");
    }

    if (rest[index] == '0')
    {
        ++index;
        if (index < rest.size() && isDigit(rest[index]))
        {
            throw std::runtime_error("leading zero in JSON number");
        }
    }
    else
    {
        while (index < rest.size() && isDigit(rest[index]))
        {
            ++index;
        }
    }

    bool isFloat = false;

    if (index < rest.size() && rest[index] == '.')
    {
        isFloat = true;
        ++index;
        if (index >= rest.size() || !isDigit(rest[index]))
        {
            throw std::runtime_error("JSON number is missing fraction digits");
        }
        while (index < rest.size() && isDigit(rest[index]))
        {
            ++index;
        }
    }

    if (index < rest.size() && (rest[index] == 'e' || rest[index] == 'E'))
    {
        isFloat = true;
        ++index;
        if (index < rest.size() && (rest[index] == '+' || rest[index] == '-'))
        {
            ++index;
        }
        if (index >= rest.size() || !isDigit(rest[index]))
        {
            throw std::runtime_error("JSON number is missing exponent digits");
        }
        while (index < rest.size() && isDigit(rest[index]))
        {
            ++index;
        }
    }

    auto text = std::string(rest.substr(0, index));
    rest.remove_prefix(index);
    return std::make_shared<JSONToken>(isFloat ? TokenType::Float : TokenType::Integer, std::move(text));
}

std::shared_ptr<JSONToken> JSONLexer::parseLiteral(std::string_view &rest)
{
    struct Literal
    {
        std::string_view text;
        TokenType type;
    };

    static constexpr Literal literals[] = {
        {"true", TokenType::Boolean},
        {"false", TokenType::Boolean},
        {"null", TokenType::Null},
    };

    for (const auto &literal : literals)
    {
        if (rest.substr(0, literal.text.size()) != literal.text)
        {
            continue;
        }

        auto boundary = literal.text.size();
        if (boundary < rest.size() && !isLiteralBoundary(rest[boundary]))
        {
            throw std::runtime_error("invalid literal in JSON input");
        }

        auto content = std::string(literal.text);
        rest.remove_prefix(boundary);
        return std::make_shared<JSONToken>(literal.type, std::move(content));
    }

    throw std::runtime_error("invalid literal in JSON input");
}

std::shared_ptr<JSONToken> JSONLexer::parsePunctuation(std::string_view &rest) const
{
    TokenType type = TokenType::Null;

    switch (rest.front())
    {
    case '{':
        type = TokenType::LeftBrace;
        break;
    case '}':
        type = TokenType::RightBrace;
        break;
    case '[':
        type = TokenType::LeftBracket;
        break;
    case ']':
        type = TokenType::RightBracket;
        break;
    case ':':
        type = TokenType::Colon;
        break;
    case ',':
        type = TokenType::Comma;
        break;
    default:
        throw std::runtime_error(std::string("unexpected character in JSON input: ") + rest.front());
    }

    auto content = std::string(1, rest.front());
    rest.remove_prefix(1);
    return std::make_shared<JSONToken>(type, std::move(content));
}
