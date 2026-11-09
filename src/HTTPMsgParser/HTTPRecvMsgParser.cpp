#include "HTTPRecvMsgParser.h"

#include "HTTPCommon.h"
#include "ZlibWrapper.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <utility>

namespace
{
constexpr std::string_view kHeaderTerminator = "\r\n\r\n";
constexpr std::string_view kLfHeaderTerminator = "\n\n";
constexpr std::string_view kCrLf = "\r\n";
} // namespace

void HTTPRecvMsgParser::setLimits(size_t maxHeaderBytes, size_t maxBodyBytes)
{
    maxHeaderBytes_ = maxHeaderBytes;
    maxBodyBytes_ = maxBodyBytes;
}

void HTTPRecvMsgParser::addToCache(const std::vector<Util::byte> &bytes)
{
    addToCache(bytes.data(), bytes.size());
}

void HTTPRecvMsgParser::addToCache(const Util::byte *data, size_t length)
{
    if (data && length > 0)
    {
        buffer_.append(reinterpret_cast<const char *>(data), length);
    }
}

void HTTPRecvMsgParser::addToCache(std::string_view data)
{
    buffer_.append(data.data(), data.size());
}

void HTTPRecvMsgParser::markEof()
{
    eof_ = true;
}

void HTTPRecvMsgParser::initParams()
{
    buffer_.clear();
    eof_ = false;
    resetMessage();
}

void HTTPRecvMsgParser::fail(std::string message)
{
    error_ = true;
    errorMessage_ = std::move(message);
}

void HTTPRecvMsgParser::resetMessage()
{
    version.clear();
    status_code.clear();
    reason.clear();
    header.clear();
    bodyStart_ = 0;
    contentLength_ = -1;
    chunked_ = false;
    headersParsed_ = false;
    complete_ = false;
    error_ = false;
    errorMessage_.clear();
}

bool HTTPRecvMsgParser::parseHeaders()
{
    if (headersParsed_)
    {
        return true;
    }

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
            fail("response header too large");
        }
        return false;
    }

    if (headerEnd > maxHeaderBytes_)
    {
        fail("response header too large");
        return false;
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
            auto firstSpace = line.find(' ');
            auto secondSpace = firstSpace == std::string_view::npos ? std::string_view::npos
                                                                   : line.find(' ', firstSpace + 1);
            if (firstSpace == std::string_view::npos)
            {
                fail("malformed status line");
                return false;
            }

            version = std::string(line.substr(0, firstSpace));
            auto codePart = line.substr(firstSpace + 1,
                                        secondSpace == std::string_view::npos ? std::string_view::npos
                                                                              : secondSpace - firstSpace - 1);
            reason = secondSpace == std::string_view::npos ? std::string() : std::string(line.substr(secondSpace + 1));

            int status = 0;
            auto result = std::from_chars(codePart.data(), codePart.data() + codePart.size(), status);
            if (result.ec != std::errc() || result.ptr != codePart.data() + codePart.size() || status < 100 ||
                status > 999)
            {
                fail("invalid status code");
                return false;
            }
            status_code = std::string(codePart);
            firstLine = false;
        }
        else if (!line.empty())
        {
            auto colon = line.find(':');
            if (colon == std::string_view::npos)
            {
                fail("malformed response header");
                return false;
            }
            auto name = http::trim(line.substr(0, colon));
            auto value = http::trim(line.substr(colon + 1));
            if (name.empty())
            {
                fail("malformed response header");
                return false;
            }
            if (auto existing = http::findHeader(header, name))
            {
                *const_cast<std::string *>(existing) += ", " + value;
            }
            else
            {
                header[name] = std::move(value);
            }
        }

        if (lineEnd == std::string_view::npos)
        {
            break;
        }
        lineStart = lineEnd + 1;
    }

    if (firstLine)
    {
        fail("empty status line");
        return false;
    }

    bodyStart_ = headerEnd + terminatorLength;
    headersParsed_ = true;

    if (auto transferEncoding = http::findHeader(header, "Transfer-Encoding"))
    {
        if (http::containsToken(*transferEncoding, "chunked"))
        {
            chunked_ = true;
        }
        else if (!http::iequals(*transferEncoding, "identity"))
        {
            fail("unsupported transfer encoding");
            return false;
        }
    }

    if (!chunked_)
    {
        contentLength_ = -1;
        if (auto contentLength = http::findHeader(header, "Content-Length"))
        {
            long long value = 0;
            auto result = std::from_chars(contentLength->data(), contentLength->data() + contentLength->size(), value);
            if (result.ec != std::errc() || result.ptr != contentLength->data() + contentLength->size() || value < 0)
            {
                fail("invalid Content-Length");
                return false;
            }
            if (static_cast<unsigned long long>(value) > maxBodyBytes_)
            {
                fail("response body too large");
                return false;
            }
            contentLength_ = value;
        }
    }

    return true;
}

HTTPRecvMsgParser::ChunkResult HTTPRecvMsgParser::decodeChunked(size_t &consumed, std::string &decoded)
{
    size_t position = bodyStart_;
    decoded.clear();

    while (true)
    {
        auto lineEnd = buffer_.find(kCrLf, position);
        if (lineEnd == std::string::npos)
        {
            return ChunkResult::Incomplete;
        }

        auto sizeText = std::string_view(buffer_).substr(position, lineEnd - position);
        auto extension = sizeText.find(';');
        if (extension != std::string_view::npos)
        {
            sizeText = sizeText.substr(0, extension);
        }
        auto trimmedSize = http::trim(sizeText);
        if (trimmedSize.empty())
        {
            fail("invalid chunk size");
            return ChunkResult::Error;
        }

        unsigned long long chunkSize = 0;
        auto result = std::from_chars(trimmedSize.data(), trimmedSize.data() + trimmedSize.size(), chunkSize, 16);
        if (result.ec != std::errc() || result.ptr != trimmedSize.data() + trimmedSize.size())
        {
            fail("invalid chunk size");
            return ChunkResult::Error;
        }

        position = lineEnd + kCrLf.size();

        if (chunkSize == 0)
        {
            // Trailer section terminated by an empty line.
            while (true)
            {
                auto trailerEnd = buffer_.find(kCrLf, position);
                if (trailerEnd == std::string::npos)
                {
                    return ChunkResult::Incomplete;
                }
                if (trailerEnd == position)
                {
                    position += kCrLf.size();
                    consumed = position - bodyStart_;
                    return ChunkResult::Complete;
                }
                position = trailerEnd + kCrLf.size();
            }
        }

        if (chunkSize > maxBodyBytes_ || decoded.size() + chunkSize > maxBodyBytes_)
        {
            fail("response body too large");
            return ChunkResult::Error;
        }

        if (buffer_.size() < position + chunkSize + kCrLf.size())
        {
            return ChunkResult::Incomplete;
        }

        decoded.append(buffer_, position, static_cast<size_t>(chunkSize));
        position += static_cast<size_t>(chunkSize);

        if (buffer_.compare(position, kCrLf.size(), kCrLf) != 0)
        {
            fail("malformed chunk terminator");
            return ChunkResult::Error;
        }
        position += kCrLf.size();
    }
}

bool HTTPRecvMsgParser::is_parse_msg()
{
    if (error_)
    {
        return false;
    }
    if (complete_)
    {
        return true;
    }
    if (!parseHeaders())
    {
        return false;
    }

    int status = 0;
    if (!status_code.empty())
    {
        std::from_chars(status_code.data(), status_code.data() + status_code.size(), status);
    }

    if (http::iequals(method, "HEAD") || (status >= 100 && status < 200) || status == 204 || status == 304)
    {
        complete_ = true;
        return true;
    }

    if (chunked_)
    {
        size_t consumed = 0;
        std::string decoded;
        auto result = decodeChunked(consumed, decoded);
        if (result == ChunkResult::Complete)
        {
            complete_ = true;
        }
        else if (result == ChunkResult::Error)
        {
            return false;
        }
        return complete_;
    }

    auto available = buffer_.size() >= bodyStart_ ? buffer_.size() - bodyStart_ : 0;
    if (contentLength_ >= 0)
    {
        complete_ = available >= static_cast<size_t>(contentLength_);
    }
    else if (eof_)
    {
        complete_ = true;
    }

    return complete_;
}

std::shared_ptr<HTTPResponse> HTTPRecvMsgParser::msg2res()
{
    if (!is_parse_msg())
    {
        return nullptr;
    }

    auto response = std::make_shared<HTTPResponse>();
    int status = 0;
    std::from_chars(status_code.data(), status_code.data() + status_code.size(), status);
    response->setResponseLine(version, status, reason);
    response->header = header;

    size_t consumed = bodyStart_;
    std::string bodyData;
    std::string decodeError;

    const bool bodyAllowed = status >= 200 && status != 204 && status != 304 && !http::iequals(method, "HEAD");
    if (bodyAllowed)
    {
        if (chunked_)
        {
            auto result = decodeChunked(consumed, bodyData);
            if (result != ChunkResult::Complete)
            {
                fail("incomplete chunked body");
                return nullptr;
            }
        }
        else
        {
            auto available = buffer_.size() >= bodyStart_ ? buffer_.size() - bodyStart_ : 0;
            auto bodySize = contentLength_ >= 0 ? std::min(available, static_cast<size_t>(contentLength_)) : available;
            bodyData.assign(buffer_, bodyStart_, bodySize);
            consumed = bodyStart_ + bodySize;
        }

        if (auto contentEncoding = http::findHeader(header, "Content-Encoding"))
        {
            if (http::containsToken(*contentEncoding, "gzip") || http::iequals(*contentEncoding, "x-gzip"))
            {
                try
                {
                    auto decompressed = Zlib::gzip_decompress(bodyData.data(), bodyData.size(), maxBodyBytes_);
                    bodyData.assign(reinterpret_cast<const char *>(decompressed.data()), decompressed.size());
                }
                catch (const std::exception &exception)
                {
                    decodeError = std::string("gzip decode failed: ") + exception.what();
                }
            }
        }
    }

    response->setBody(bodyData);
    buffer_.erase(0, std::min(consumed, buffer_.size()));
    resetMessage();
    if (!decodeError.empty())
    {
        fail(std::move(decodeError));
    }
    return response;
}
