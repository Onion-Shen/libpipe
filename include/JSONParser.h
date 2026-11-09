#ifndef JSON_PARSER_H
#define JSON_PARSER_H

#include "JSObject.h"
#include "JSONLexer.h"

#include <memory>
#include <string>
#include <vector>

class JSONParser
{
  public:
    explicit JSONParser(std::string filePath);
    explicit JSONParser(std::vector<Util::byte> binaryData);

    /// Parses a single JSON value. Returns nullptr for empty input.
    /// Throws std::runtime_error on malformed JSON.
    std::shared_ptr<JSObject> tokenToJSObject();

  private:
    std::shared_ptr<JSObject> parseValue(const std::shared_ptr<JSONToken> &token);
    std::shared_ptr<JSObject> parseArray();
    std::shared_ptr<JSObject> parseObject();

    std::unique_ptr<JSONLexer> lexer_;
};

#endif
