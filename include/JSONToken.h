#ifndef JSON_TOKEN_H
#define JSON_TOKEN_H

#include <string>

enum class TokenType
{
    Null = 0,
    String,
    Integer,
    Float,
    Boolean,
    Array,
    Map,
    Colon,
    LeftBrace,
    RightBrace,
    LeftBracket,
    RightBracket,
    Comma
};

class JSONToken
{
  public:
    JSONToken(TokenType type = TokenType::Null, std::string content = {})
        : type(type), content(std::move(content))
    {
    }

    bool isElementType() const;
    bool isContainer() const;
    bool isNumberType() const;
    bool isValueType() const;

    TokenType type;
    std::string content;
};

#endif
