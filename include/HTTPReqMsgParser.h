#ifndef HTTP_REQ_MSG_PARSER_H
#define HTTP_REQ_MSG_PARSER_H

#include "HTTPRequest.h"
#include "UtilDef.h"

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

/**
 * Incremental HTTP request parser.
 *
 * Feed bytes with addToCache(); parse() reports whether a complete message is
 * available. msg2req() consumes exactly one message (including its body) and
 * keeps any pipelined bytes for the next call.
 */
class HTTPReqMsgParser
{
  public:
    enum class Status
    {
        Incomplete = 0,
        Complete,
        Error
    };

    HTTPReqMsgParser() = default;
    ~HTTPReqMsgParser() = default;

    Status parse();
    bool is_parse_msg() { return parse() == Status::Complete; }

    bool hasError() const noexcept { return status_ == Status::Error; }
    int errorStatus() const noexcept { return errorStatus_; }
    const std::string &errorMessage() const noexcept { return errorMessage_; }

    void addToCache(const std::vector<Util::byte> &bytes);
    void addToCache(const Util::byte *data, size_t length);
    void addToCache(std::string_view data);

    /// Consume the current request. Must only be called after parse() == Complete.
    void msg2req(HTTPRequest &request);

    /// Reset parser state and drop buffered bytes.
    void initParams();

    /// Return bytes buffered after the current message and reset parser state.
    /// Use this when switching protocols after parse() == Complete.
    std::string takeRemaining();

    void setLimits(size_t maxHeaderBytes, size_t maxBodyBytes);

  public:
    std::string method;
    std::string path;
    std::string version;

    std::map<std::string, std::string> header;

  private:
    enum class ChunkPhase
    {
        SizeLine = 0,
        Data,
        DataCrlf,
        Trailer,
        Done
    };

    bool parseRequestLine(std::string_view line);
    bool parseHeaderLine(std::string_view line);
    Status parseChunked();
    void fail(int httpStatus, std::string message);
    void resetMessage();

    std::string buffer_;
    size_t bodyStart_ = 0;
    long long contentLength_ = -1;
    size_t maxHeaderBytes_ = 64u * 1024u;
    size_t maxBodyBytes_ = 64u * 1024u * 1024u;

    Status status_ = Status::Incomplete;
    bool headersParsed_ = false;
    int errorStatus_ = 0;
    std::string errorMessage_;

    bool chunked_ = false;
    ChunkPhase chunkPhase_ = ChunkPhase::SizeLine;
    size_t chunkScan_ = 0;
    size_t chunkDataRemaining_ = 0;
    size_t chunkTrailerBytes_ = 0;
    size_t messageEnd_ = 0;
    std::string decodedBody_;
};

#endif
