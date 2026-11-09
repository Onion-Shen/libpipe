#ifndef JSON_LEXER_H
#define JSON_LEXER_H

#include "JSONToken.h"
#include "LexerReader.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

class JSONLexer
{
  public:
    explicit JSONLexer(std::string filePath);
    explicit JSONLexer(std::vector<Util::byte> binaryData);

    /// Returns the next JSON token, or nullptr at end of input.
    /// Throws std::runtime_error on malformed input.
    std::shared_ptr<JSONToken> getNextToken();

  private:
    std::shared_ptr<JSONToken> parseString(std::string_view &rest);
    std::shared_ptr<JSONToken> parseNumber(std::string_view &rest);
    std::shared_ptr<JSONToken> parseLiteral(std::string_view &rest);
    std::shared_ptr<JSONToken> parsePunctuation(std::string_view &rest) const;

    LexerReader reader_;
};

#endif
