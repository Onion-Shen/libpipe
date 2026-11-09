#include "JSONToken.h"

bool JSONToken::isElementType() const
{
    return type == TokenType::Null || type == TokenType::String || isNumberType();
}

bool JSONToken::isContainer() const
{
    return type == TokenType::LeftBracket || type == TokenType::LeftBrace;
}

bool JSONToken::isNumberType() const
{
    return type == TokenType::Integer || type == TokenType::Float || type == TokenType::Boolean;
}

bool JSONToken::isValueType() const
{
    return isContainer() || isElementType();
}
