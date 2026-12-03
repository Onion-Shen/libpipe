#include "HTTPReqMsgParser.h"

#include "HTTPCommon.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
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

    chunked_ = false;
    chunkPhase_ = ChunkPhase::SizeLine;
    chunkScan_ = 0;
    chunkDataRemaining_ = 0;
    chunkTrailerBytes_ = 0;
    messageEnd_ = 0;
    decodedBody_.clear();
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
        auto consumed = chunked_ ? messageEnd_ : bodyStart_ + static_cast<size_t>(contentLength_);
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

        auto transferEncoding = http::findHeader(header, "Transfer-Encoding");
        auto contentLength = http::findHeader(header, "Content-Length");

        if (transferEncoding)
        {
            auto value = http::trim(*transferEncoding);
            if (http::iequals(value, "chunked"))
            {
                // Transfer-Encoding wins over Content-Length per RFC 9112, but
                // accepting both is a request-smuggling vector.
                if (contentLength)
                {
                    fail(400, "both Content-Length and Transfer-Encoding present");
                    return status_;
                }
                chunked_ = true;
            }
            else if (!http::iequals(value, "identity"))
            {
                fail(501, "unsupported transfer encoding");
                return status_;
            }
        }

        contentLength_ = 0;
        if (!chunked_ && contentLength)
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

        if (chunked_)
        {
            chunkPhase_ = ChunkPhase::SizeLine;
            chunkScan_ = bodyStart_;
            chunkDataRemaining_ = 0;
            chunkTrailerBytes_ = 0;
            messageEnd_ = 0;
            decodedBody_.clear();
        }
    }

    if (chunked_)
    {
        return parseChunked();
    }

    auto available = buffer_.size() >= bodyStart_ ? buffer_.size() - bodyStart_ : 0;
    if (available >= static_cast<size_t>(contentLength_))
    {
        status_ = Status::Complete;
    }
    return status_;
}

HTTPReqMsgParser::Status HTTPReqMsgParser::parseChunked()
{
    while (true)
    {
        switch (chunkPhase_)
        {
        case ChunkPhase::SizeLine:
        {
            auto lineEnd = buffer_.find('\n', chunkScan_);
            if (lineEnd == std::string::npos)
            {
                if (buffer_.size() - chunkScan_ > maxHeaderBytes_)
                {
                    fail(400, "chunk size line too long");
                }
                return status_;
            }

            std::string_view line(buffer_.data() + chunkScan_, lineEnd - chunkScan_);
            if (!line.empty() && line.back() == '\r')
            {
                line.remove_suffix(1);
            }
            chunkScan_ = lineEnd + 1;

            auto extension = line.find(';');
            auto sizeText = http::trim(line.substr(0, extension));
            if (sizeText.empty() || sizeText.find_first_of(" \t") != std::string::npos)
            {
                fail(400, "invalid chunk size");
                return status_;
            }

            std::uintmax_t size = 0;
            auto begin = sizeText.data();
            auto end = sizeText.data() + sizeText.size();
            auto result = std::from_chars(begin, end, size, 16);
            if (result.ec != std::errc() || result.ptr != end)
            {
                if (result.ec == std::errc::result_out_of_range)
                {
                    fail(413, "chunk size too large");
                }
                else
                {
                    fail(400, "invalid chunk size");
                }
                return status_;
            }

            if (decodedBody_.size() > maxBodyBytes_ || size > maxBodyBytes_ - decodedBody_.size())
            {
                fail(413, "request body too large");
                return status_;
            }

            if (size == 0)
            {
                chunkPhase_ = ChunkPhase::Trailer;
                chunkTrailerBytes_ = 0;
                continue;
            }

            chunkDataRemaining_ = static_cast<size_t>(size);
            chunkPhase_ = ChunkPhase::Data;
            continue;
        }

        case ChunkPhase::Data:
        {
            auto available = buffer_.size() - chunkScan_;
            auto take = std::min(available, chunkDataRemaining_);
            if (take > 0)
            {
                decodedBody_.append(buffer_.data() + chunkScan_, take);
                chunkScan_ += take;
                chunkDataRemaining_ -= take;
            }

            if (chunkDataRemaining_ > 0)
            {
                return status_;
            }

            chunkPhase_ = ChunkPhase::DataCrlf;
            continue;
        }

        case ChunkPhase::DataCrlf:
        {
            if (chunkScan_ >= buffer_.size())
            {
                return status_;
            }

            if (buffer_[chunkScan_] == '\r')
            {
                if (chunkScan_ + 1 >= buffer_.size())
                {
                    return status_;
                }
                if (buffer_[chunkScan_ + 1] != '\n')
                {
                    fail(400, "missing CRLF after chunk data");
                    return status_;
                }
                chunkScan_ += 2;
            }
            else if (buffer_[chunkScan_] == '\n')
            {
                chunkScan_ += 1;
            }
            else
            {
                fail(400, "missing CRLF after chunk data");
                return status_;
            }

            chunkPhase_ = ChunkPhase::SizeLine;
            continue;
        }

        case ChunkPhase::Trailer:
        {
            auto lineEnd = buffer_.find('\n', chunkScan_);
            if (lineEnd == std::string::npos)
            {
                if (buffer_.size() - chunkScan_ + chunkTrailerBytes_ > maxHeaderBytes_)
                {
                    fail(431, "chunk trailer too large");
                }
                return status_;
            }

            std::string_view line(buffer_.data() + chunkScan_, lineEnd - chunkScan_);
            chunkTrailerBytes_ += lineEnd + 1 - chunkScan_;
            chunkScan_ = lineEnd + 1;

            if (chunkTrailerBytes_ > maxHeaderBytes_)
            {
                fail(431, "chunk trailer too large");
                return status_;
            }

            if (!line.empty() && line.back() == '\r')
            {
                line.remove_suffix(1);
            }

            if (line.empty())
            {
                chunkPhase_ = ChunkPhase::Done;
                messageEnd_ = chunkScan_;
                status_ = Status::Complete;
                return status_;
            }

            auto colon = line.find(':');
            if (colon == std::string_view::npos || colon == 0)
            {
                fail(400, "malformed chunk trailer");
                return status_;
            }
            continue;
        }

        case ChunkPhase::Done:
            status_ = Status::Complete;
            return status_;
        }
    }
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

    if (chunked_)
    {
        request.body = std::move(decodedBody_);
        buffer_.erase(0, messageEnd_);
        resetMessage();
        return;
    }

    auto bodySize = static_cast<size_t>(contentLength_);
    if (bodyStart_ + bodySize <= buffer_.size() && bodySize > 0)
    {
        request.body.assign(buffer_.data() + bodyStart_, bodySize);
    }

    buffer_.erase(0, bodyStart_ + bodySize);
    resetMessage();
}
