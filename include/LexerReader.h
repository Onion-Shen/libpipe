#ifndef LEXER_READER_H
#define LEXER_READER_H

#include "UtilDef.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

/**
 * Buffered byte source shared by the JSON and XML lexers.
 *
 * The whole input is loaded up front, which keeps the lexers simple and
 * avoids per-character stream overhead.
 */
class LexerReader
{
  public:
    explicit LexerReader(std::string filePath);
    explicit LexerReader(std::vector<Util::byte> binaryData);

    std::string_view remaining() const noexcept { return std::string_view(data_).substr(offset_); }
    void consume(std::size_t count) noexcept;
    bool eof() const noexcept { return offset_ >= data_.size(); }
    std::size_t size() const noexcept { return data_.size(); }

  private:
    std::string data_;
    std::size_t offset_ = 0;
};

#endif
