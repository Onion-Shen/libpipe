#ifndef HTTP_RECV_MSG_PARSER_H
#define HTTP_RECV_MSG_PARSER_H

#include "HTTPResponse.h"
#include "UtilDef.h"

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

/**
 * Incremental HTTP response parser (client side).
 *
 * For responses without Content-Length and without Transfer-Encoding the
 * caller must invoke markEof() when the connection closes.
 */
class HTTPRecvMsgParser
{
  public:
    HTTPRecvMsgParser() = default;
    ~HTTPRecvMsgParser() = default;

    bool is_parse_msg();
    std::shared_ptr<HTTPResponse> msg2res();

    void addToCache(const std::vector<Util::byte> &bytes);
    void addToCache(const Util::byte *data, size_t length);
    void addToCache(std::string_view data);

    void markEof();
    void initParams();

    bool isComplete() const noexcept { return complete_; }
    bool hasError() const noexcept { return error_; }
    const std::string &errorMessage() const noexcept { return errorMessage_; }
    void setLimits(size_t maxHeaderBytes, size_t maxBodyBytes);

  public:
    std::string version;
    std::string status_code;
    std::string reason;
    std::string method;

    std::map<std::string, std::string> header;

  private:
    enum class ChunkResult
    {
        Incomplete = 0,
        Complete,
        Error
    };

    bool parseHeaders();
    ChunkResult decodeChunked(size_t &consumed, std::string &decoded);
    void fail(std::string message);
    void resetMessage();

    std::string buffer_;
    size_t bodyStart_ = 0;
    long long contentLength_ = -1;
    bool chunked_ = false;
    bool headersParsed_ = false;
    bool complete_ = false;
    bool eof_ = false;
    bool error_ = false;

    size_t maxHeaderBytes_ = 64u * 1024u;
    size_t maxBodyBytes_ = 64u * 1024u * 1024u;
    std::string errorMessage_;
};

#endif
