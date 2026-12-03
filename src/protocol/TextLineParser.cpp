#include "TextLineParser.h"

#include <utility>

namespace textproto
{
LineParser::LineParser(std::size_t maxLineBytes, std::size_t maxBufferBytes)
    : maxLineBytes_(maxLineBytes), maxBufferBytes_(maxBufferBytes)
{
}

void LineParser::reset()
{
    buffer_.clear();
    eof_ = false;
    failed_ = false;
    errorMessage_.clear();
}

void LineParser::addToCache(std::string_view data)
{
    if (failed_)
    {
        return;
    }

    buffer_.append(data.data(), data.size());
    if (buffer_.size() > maxBufferBytes_)
    {
        fail("line buffer exceeds limit");
    }
}

void LineParser::markEof()
{
    eof_ = true;
}

LineParser::Status LineParser::fail(std::string message)
{
    failed_ = true;
    errorMessage_ = std::move(message);
    return Status::Error;
}

LineParser::Status LineParser::nextLine(std::string &line)
{
    line.clear();
    if (failed_)
    {
        return Status::Error;
    }

    auto newline = buffer_.find('\n');
    if (newline == std::string::npos)
    {
        if (buffer_.size() > maxLineBytes_)
        {
            return fail("line exceeds limit");
        }
        if (!eof_)
        {
            return Status::NeedMore;
        }
        if (buffer_.empty())
        {
            return Status::End;
        }

        line = std::move(buffer_);
        buffer_.clear();
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        return Status::Complete;
    }

    if (newline > maxLineBytes_)
    {
        return fail("line exceeds limit");
    }

    line.assign(buffer_, 0, newline);
    if (!line.empty() && line.back() == '\r')
    {
        line.pop_back();
    }
    buffer_.erase(0, newline + 1);
    return Status::Complete;
}

std::size_t LineParser::bufferedBytes() const noexcept
{
    return buffer_.size();
}

bool LineParser::eof() const noexcept
{
    return eof_;
}

const std::string &LineParser::errorMessage() const noexcept
{
    return errorMessage_;
}

std::string LineParser::takeRemaining()
{
    std::string remaining = std::move(buffer_);
    buffer_.clear();
    return remaining;
}
} // namespace textproto
