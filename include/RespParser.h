#ifndef LIBPIPE_RESP_PARSER_H
#define LIBPIPE_RESP_PARSER_H

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace resp
{
enum class Type
{
    SimpleString = 0,
    Error,
    Integer,
    BulkString,
    Array,
    Null,
    Boolean,
    Double,
    BigNumber,
    VerbatimString,
    Map,
    Set,
    Push
};

struct Value
{
    Type type = Type::Null;
    /// String payload, error message, or the textual form of double/big number.
    std::string text;
    long long integer = 0;
    bool boolean = false;
    /// Array/set/push elements; map stores flattened key/value pairs.
    std::vector<Value> items;
};

/**
 * Incremental RESP2/RESP3 parser (Redis wire protocol).
 *
 * Supports simple strings, errors, integers, bulk/blob strings, arrays, nulls,
 * booleans, doubles, big numbers, verbatim strings, maps, sets and pushes.
 * A value's bytes are consumed only once parse() returns Complete, so callers
 * can feed arbitrary chunks. Nesting depth, bulk size, element count, line
 * length and buffer size are all bounded.
 */
class Parser
{
  public:
    enum class Status
    {
        Complete = 0,
        NeedMore,
        Error
    };

    explicit Parser(std::size_t maxDepth = 32,
                    std::size_t maxBulkBytes = 16u * 1024u * 1024u,
                    std::size_t maxElements = 1000000,
                    std::size_t maxLineBytes = 64u * 1024u,
                    std::size_t maxBufferBytes = 64u * 1024u * 1024u);

    void reset();
    void addToCache(std::string_view data);
    void markEof();

    /// Parses one value. On Complete the consumed bytes are removed from the
    /// buffer, leaving any pipelined bytes for the next call.
    Status parse(Value &value);

    std::size_t bufferedBytes() const noexcept;
    const std::string &errorMessage() const noexcept;

    /// Returns and clears unread bytes.
    std::string takeRemaining();

  private:
    Status parseValue(std::size_t &position, int depth, Value &value);
    Status readLine(std::size_t &position, std::string_view &line);
    Status readCount(std::size_t &position, const char *what, long long &count);
    Status readBulk(std::size_t &position, const char *what, Type stringType, Value &value);
    Status fail(std::string message);

    std::string buffer_;
    bool eof_ = false;
    bool failed_ = false;
    std::string errorMessage_;
    std::size_t maxDepth_;
    std::size_t maxBulkBytes_;
    std::size_t maxElements_;
    std::size_t maxLineBytes_;
    std::size_t maxBufferBytes_;
};
} // namespace resp

#endif
