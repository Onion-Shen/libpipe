#include "RespParser.h"

#include <cctype>
#include <charconv>
#include <system_error>
#include <utility>

namespace resp
{
Parser::Parser(std::size_t maxDepth, std::size_t maxBulkBytes, std::size_t maxElements, std::size_t maxLineBytes,
               std::size_t maxBufferBytes)
    : maxDepth_(maxDepth), maxBulkBytes_(maxBulkBytes), maxElements_(maxElements), maxLineBytes_(maxLineBytes),
      maxBufferBytes_(maxBufferBytes)
{
}

void Parser::reset()
{
    buffer_.clear();
    eof_ = false;
    failed_ = false;
    errorMessage_.clear();
}

void Parser::addToCache(std::string_view data)
{
    if (failed_)
    {
        return;
    }

    buffer_.append(data.data(), data.size());
    if (buffer_.size() > maxBufferBytes_)
    {
        fail("RESP buffer exceeds limit");
    }
}

void Parser::markEof()
{
    eof_ = true;
}

Parser::Status Parser::fail(std::string message)
{
    failed_ = true;
    errorMessage_ = std::move(message);
    return Status::Error;
}

Parser::Status Parser::readLine(std::size_t &position, std::string_view &line)
{
    if (position > buffer_.size())
    {
        return Status::NeedMore;
    }

    auto end = buffer_.find("\r\n", position);
    if (end == std::string::npos)
    {
        if (buffer_.size() - position > maxLineBytes_)
        {
            return fail("RESP line exceeds limit");
        }
        return Status::NeedMore;
    }

    auto length = end - position;
    if (length > maxLineBytes_)
    {
        return fail("RESP line exceeds limit");
    }

    line = std::string_view(buffer_).substr(position, length);
    position = end + 2;
    return Status::Complete;
}

Parser::Status Parser::readCount(std::size_t &position, const char *what, long long &count)
{
    std::string_view line;
    auto status = readLine(position, line);
    if (status != Status::Complete)
    {
        return status;
    }

    long long value = 0;
    auto result = std::from_chars(line.data(), line.data() + line.size(), value);
    if (result.ec != std::errc() || result.ptr != line.data() + line.size())
    {
        return fail(std::string("invalid RESP ") + what);
    }
    count = value;
    return Status::Complete;
}

Parser::Status Parser::readBulk(std::size_t &position, const char *what, Type stringType, Value &value)
{
    long long length = 0;
    auto status = readCount(position, what, length);
    if (status != Status::Complete)
    {
        return status;
    }

    if (length == -1)
    {
        value.type = Type::Null;
        return Status::Complete;
    }
    if (length < 0)
    {
        return fail("invalid RESP bulk length");
    }
    if (static_cast<unsigned long long>(length) > static_cast<unsigned long long>(maxBulkBytes_))
    {
        return fail("RESP bulk exceeds limit");
    }

    auto size = static_cast<std::size_t>(length);
    if (buffer_.size() < position + size + 2)
    {
        return Status::NeedMore;
    }

    auto dataEnd = position + size;
    if (buffer_[dataEnd] != '\r' || buffer_[dataEnd + 1] != '\n')
    {
        return fail("malformed RESP bulk terminator");
    }

    value.type = stringType;
    value.text.assign(buffer_, position, size);
    position = dataEnd + 2;
    return Status::Complete;
}

Parser::Status Parser::parseValue(std::size_t &position, int depth, Value &value)
{
    if (position >= buffer_.size())
    {
        return Status::NeedMore;
    }

    std::size_t cursor = position;
    const char marker = buffer_[cursor++];
    value = Value{};

    switch (marker)
    {
    case '+':
    case '-':
    {
        std::string_view line;
        auto status = readLine(cursor, line);
        if (status != Status::Complete)
        {
            return status;
        }
        value.type = marker == '+' ? Type::SimpleString : Type::Error;
        value.text.assign(line);
        break;
    }
    case ':':
    {
        std::string_view line;
        auto status = readLine(cursor, line);
        if (status != Status::Complete)
        {
            return status;
        }
        long long number = 0;
        auto result = std::from_chars(line.data(), line.data() + line.size(), number);
        if (result.ec != std::errc() || result.ptr != line.data() + line.size())
        {
            return fail("invalid RESP integer");
        }
        value.type = Type::Integer;
        value.integer = number;
        break;
    }
    case '$':
    case '=':
    case '!':
    {
        const char *what = marker == '$' ? "bulk length" : marker == '=' ? "verbatim length" : "blob error length";
        auto type = marker == '$' ? Type::BulkString : marker == '=' ? Type::VerbatimString : Type::Error;
        auto status = readBulk(cursor, what, type, value);
        if (status != Status::Complete)
        {
            return status;
        }
        break;
    }
    case '*':
    case '~':
    case '>':
    {
        long long count = 0;
        auto status = readCount(cursor, "array length", count);
        if (status != Status::Complete)
        {
            return status;
        }
        if (count == -1)
        {
            value.type = Type::Null;
            break;
        }
        if (count < 0)
        {
            return fail("invalid RESP array length");
        }
        if (static_cast<unsigned long long>(count) > static_cast<unsigned long long>(maxElements_))
        {
            return fail("RESP array exceeds element limit");
        }
        if (depth + 1 > static_cast<int>(maxDepth_))
        {
            return fail("RESP nesting too deep");
        }

        value.type = marker == '*' ? Type::Array : marker == '~' ? Type::Set : Type::Push;
        value.items.resize(static_cast<std::size_t>(count));
        for (auto &item : value.items)
        {
            status = parseValue(cursor, depth + 1, item);
            if (status != Status::Complete)
            {
                return status;
            }
        }
        break;
    }
    case '%':
    {
        long long pairs = 0;
        auto status = readCount(cursor, "map length", pairs);
        if (status != Status::Complete)
        {
            return status;
        }
        if (pairs == -1)
        {
            value.type = Type::Null;
            break;
        }
        if (pairs < 0)
        {
            return fail("invalid RESP map length");
        }
        if (static_cast<unsigned long long>(pairs) > static_cast<unsigned long long>(maxElements_) / 2)
        {
            return fail("RESP map exceeds element limit");
        }
        if (depth + 1 > static_cast<int>(maxDepth_))
        {
            return fail("RESP nesting too deep");
        }

        value.type = Type::Map;
        value.items.resize(static_cast<std::size_t>(pairs) * 2);
        for (auto &item : value.items)
        {
            status = parseValue(cursor, depth + 1, item);
            if (status != Status::Complete)
            {
                return status;
            }
        }
        break;
    }
    case '_':
    {
        std::string_view line;
        auto status = readLine(cursor, line);
        if (status != Status::Complete)
        {
            return status;
        }
        if (!line.empty())
        {
            return fail("invalid RESP null");
        }
        value.type = Type::Null;
        break;
    }
    case '#':
    {
        std::string_view line;
        auto status = readLine(cursor, line);
        if (status != Status::Complete)
        {
            return status;
        }
        if (line == "t")
        {
            value.boolean = true;
        }
        else if (line == "f")
        {
            value.boolean = false;
        }
        else
        {
            return fail("invalid RESP boolean");
        }
        value.type = Type::Boolean;
        break;
    }
    case ',':
    {
        std::string_view line;
        auto status = readLine(cursor, line);
        if (status != Status::Complete)
        {
            return status;
        }
        std::string copy(line);
        double number = 0;
        auto result = std::from_chars(copy.data(), copy.data() + copy.size(), number);
        if (result.ec != std::errc() || result.ptr != copy.data() + copy.size())
        {
            return fail("invalid RESP double");
        }
        value.type = Type::Double;
        value.text = std::move(copy);
        break;
    }
    case '(':
    {
        std::string_view line;
        auto status = readLine(cursor, line);
        if (status != Status::Complete)
        {
            return status;
        }
        if (line.empty())
        {
            return fail("invalid RESP big number");
        }
        for (char ch : line)
        {
            if (ch != '-' && !std::isdigit(static_cast<unsigned char>(ch)))
            {
                return fail("invalid RESP big number");
            }
        }
        value.type = Type::BigNumber;
        value.text.assign(line);
        break;
    }
    default:
        return fail("unknown RESP type marker");
    }

    position = cursor;
    return Status::Complete;
}

Parser::Status Parser::parse(Value &value)
{
    if (failed_)
    {
        return Status::Error;
    }

    std::size_t position = 0;
    auto status = parseValue(position, 0, value);
    if (status == Status::Complete)
    {
        buffer_.erase(0, position);
    }
    else if (status == Status::NeedMore && eof_)
    {
        return fail("truncated RESP value");
    }
    return status;
}

std::size_t Parser::bufferedBytes() const noexcept
{
    return buffer_.size();
}

const std::string &Parser::errorMessage() const noexcept
{
    return errorMessage_;
}

std::string Parser::takeRemaining()
{
    std::string remaining = std::move(buffer_);
    buffer_.clear();
    return remaining;
}
} // namespace resp
