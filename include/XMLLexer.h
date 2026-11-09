#ifndef XML_LEXER_H
#define XML_LEXER_H

#include "LexerReader.h"
#include "UtilDef.h"
#include "XMLTok.h"

#include <string>
#include <vector>

class XMLLex
{
  public:
    explicit XMLLex(std::string filePath);
    explicit XMLLex(std::vector<Util::byte> binaryData);

    /// Returns the next token, or nullptr at end of input.
    /// Throws std::runtime_error on malformed input.
    XMLTok *getNextTok();

  private:
    XMLTok *nextToken();
    XMLTok *lexMarkup();

    LexerReader reader_;
};

#endif
