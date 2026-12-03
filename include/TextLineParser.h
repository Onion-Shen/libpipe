#ifndef LIBPIPE_TEXT_LINE_PARSER_H
#define LIBPIPE_TEXT_LINE_PARSER_H

#include <cstddef>
#include <string>
#include <string_view>

namespace textproto
{
/**
 * Incremental framing for line-oriented text protocols (SMTP, IRC, ...).
 *
 * Lines are terminated by LF or CRLF; the terminator is not returned. The
 * parser keeps unread bytes between calls so pipelined input and partial lines
 * are handled naturally. Size limits bound memory growth on hostile input.
 */
class LineParser
{
  public:
    enum class Status
    {
        Complete = 0,
        NeedMore,
        End,
        Error
    };

    explicit LineParser(std::size_t maxLineBytes = 64u * 1024u,
                        std::size_t maxBufferBytes = 4u * 1024u * 1024u);

    void reset();
    void addToCache(std::string_view data);
    /// Marks the stream as finished; a final unterminated line is still returned once.
    void markEof();

    /// Extracts the next line (without CR/LF). Returns End when EOF is reached
    /// with no remaining bytes.
    Status nextLine(std::string &line);

    std::size_t bufferedBytes() const noexcept;
    bool eof() const noexcept;
    const std::string &errorMessage() const noexcept;

    /// Returns and clears unread bytes, e.g. when switching to another protocol.
    std::string takeRemaining();

  private:
    Status fail(std::string message);

    std::string buffer_;
    std::size_t maxLineBytes_;
    std::size_t maxBufferBytes_;
    bool eof_ = false;
    bool failed_ = false;
    std::string errorMessage_;
};
} // namespace textproto

#endif
