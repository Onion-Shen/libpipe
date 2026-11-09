#include "HTTPReqMsgParser.h"

#include "HTTPCommon.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace
{
constexpr std::string_view kHeaderTerminator = "\r\n\r\n";
constexpr std::string_view kLfHeaderTerminator = "\n\n";
} // namespace

void HTTPReqMsgParser::setLimits(size_t maxHeaderBytes, size_t maxBodyBytes)
{
    maxHeaderBytes_ = maxHeaderBytes;
    maxBodyBytes_ = maxBodyBytes;
}

void HTTPReqMsgParser::addToCache(const std::vector<Util::byte> &bytes)
{
    addToCache(bytes.data(), bytes.size());
}

void HTTPReqMsgParser::addToCache(const Util::byte *data, size_t length)
{
    if (data && length > 0)
    {
        buffer_.append(reinterpret_cast<const char *>(data), length);
    }
}

void HTTPReqMsgParser::addToCache(std::string_view data)
{
    buffer_.append(data.data(), data.size());
}

void HTTPReqMsgParser::fail(int httpStatus, std::string message)
{
    status_ = Status::Error;
    errorStatus_ = httpStatus;
    errorMessage_ = std::move(message);
}

void HTTPReqMsgParser::resetMessage()
{
    method.clear();
    path.clear();
    version.clear();
    header.clear();
    bodyStart_ = 0;
    contentLength_ = -1;
    headersParsed_ = false;
    status_ = Status::Incomplete;
    errorStatus_ = 0;
    errorMessage_.clear();
}

void HTTPReqMsgParser::initParams()
{
    buffer_.clear();
    resetMessage();
}

std::string HTTPReqMsgParser::takeRemaining()
{
    std::string remaining;

    // Drop the current message while keeping bytes that arrived after it
    // (pipelined requests or a protocol switch payload).
    if (status_ == Status::Complete && headersParsed_)
    {
        auto consumed = bodyStart_ + static_cast<size_t>(contentLength_);
        if (consumed < buffer_.size())
        {
            remaining = buffer_.substr(consumed);
        }
    }
    else
    {
        remaining = std::move(buffer_);
    }

    buffer_.clear();
    resetMessage();
    return remaining;
}

HTTPReqMsgParser::Status HTTPReqMsgParser::parse()
{
    if (status_ == Status::Error || status_ == Status::Complete)
    {
        return status_;
    }

    if (!headersParsed_)
    {
        auto headerEnd = buffer_.find(kHeaderTerminator);
        size_t terminatorLength = kHeaderTerminator.size();

        auto lfEnd = buffer_.find(kLfHeaderTerminator);
        if (headerEnd == std::string::npos || (lfEnd != std::string::npos && lfEnd < headerEnd))
        {
            headerEnd = lfEnd;
            terminatorLength = kLfHeaderTerminator.size();
        }

        if (headerEnd == std::string::npos)
        {
            if (buffer_.size() > maxHeaderBytes_)
            {
                fail(431, "request header too large");
            }
            return status_;
        }

        if (headerEnd > maxHeaderBytes_)
        {
            fail(431, "request header too large");
            return status_;
        }

        std::string_view headerBlock(buffer_.data(), headerEnd);
        bool firstLine = true;
        size_t lineStart = 0;
        while (lineStart <= headerBlock.size())
        {
            auto lineEnd = headerBlock.find('\n', lineStart);
            auto line = headerBlock.substr(lineStart, lineEnd == std::string_view::npos
                                                         ? std::string_view::npos
                                                         : lineEnd - lineStart);
            if (!line.empty() && line.back() == '\r')
            {
                line.remove_suffix(1);
            }

            if (firstLine)
            {
                if (!parseRequestLine(line))
                {
                    return status_;
                }
                firstLine = false;
            }
            else if (!line.empty() && !parseHeaderLine(line))
            {
                return status_;
            }

            if (lineEnd == std::string_view::npos)
            {
                break;
            }
            lineStart = lineEnd + 1;
        }

        if (firstLine)
        {
            fail(400, "empty request line");
            return status_;
        }

        bodyStart_ = headerEnd + terminatorLength;
        headersParsed_ = true;

        if (auto transferEncoding = http::findHeader(header, "Transfer-Encoding"))
        {
            if (!http::iequals(*transferEncoding, "identity"))
            {
                fail(501, "unsupported transfer encoding");
                return status_;
            }
        }

        contentLength_ = 0;
        if (auto contentLength = http::findHeader(header, "Content-Length"))
        {
            long long value = 0;
            auto begin = contentLength->data();
            auto end = contentLength->data() + contentLength->size();
            auto result = std::from_chars(begin, end, value);
            if (result.ec != std::errc() || result.ptr != end || value < 0)
            {
                fail(400, "invalid Content-Length");
                return status_;
            }
            if (static_cast<unsigned long long>(value) > maxBodyBytes_)
            {
                fail(413, "request body too large");
                return status_;
            }
            contentLength_ = value;
        }
    }

    auto available = buffer_.size() >= bodyStart_ ? buffer_.size() - bodyStart_ : 0;
    if (available >= static_cast<size_t>(contentLength_))
    {
        status_ = Status::Complete;
    }
    return status_;
}

bool HTTPReqMsgParser::parseRequestLine(std::string_view line)
{
    std::string_view parts[3];
    int partCount = 0;
    size_t position = 0;

    while (position < line.size() && partCount < 3)
    {
        while (position < line.size() && line[position] == ' ')
        {
            ++position;
        }
        auto start = position;
        while (position < line.size() && line[position] != ' ')
        {
            ++position;
        }
        if (start < position)
        {
            parts[partCount++] = line.substr(start, position - start);
        }
    }

    while (position < line.size() && line[position] == ' ')
    {
        ++position;
    }

    if (partCount != 3 || position != line.size())
    {
        fail(400, "malformed request line");
        return false;
    }

    if (parts[0].empty() || parts[1].empty() || !parts[2].starts_with("HTTP/"))
    {
        fail(400, "malformed request line");
        return false;
    }

    method = std::string(parts[0]);
    path = std::string(parts[1]);
    version = std::string(parts[2]);
    return true;
}

bool HTTPReqMsgParser::parseHeaderLine(std::string_view line)
{
    auto colon = line.find(':');
    if (colon == std::string_view::npos)
    {
        fail(400, "malformed header line");
        return false;
    }

    auto name = http::trim(line.substr(0, colon));
    auto value = http::trim(line.substr(colon + 1));
    if (name.empty() || name.find_first_of(" \t") != std::string::npos)
    {
        fail(400, "malformed header name");
        return false;
    }

    if (auto existing = http::findHeader(header, name))
    {
        if (http::iequals(name, "Content-Length"))
        {
            fail(400, "duplicate Content-Length");
            return false;
        }
        *const_cast<std::string *>(existing) += ", " + value;
        return true;
    }

    header[name] = std::move(value);
    return true;
}

void HTTPReqMsgParser::msg2req(HTTPRequest &request)
{
    if (status_ != Status::Complete)
    {
        return;
    }

    request.initParameter();
    request.setRequestLine(method, path, version);
    request.header = header;

    auto bodySize = static_cast<size_t>(contentLength_);
    if (bodyStart_ + bodySize <= buffer_.size() && bodySize > 0)
    {
        request.body.assign(buffer_.data() + bodyStart_, bodySize);
    }

    buffer_.erase(0, bodyStart_ + bodySize);
    resetMessage();
}
