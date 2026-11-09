#include "JSONParser.h"

#include <stdexcept>
#include <utility>

JSONParser::JSONParser(std::string filePath) : lexer_(std::make_unique<JSONLexer>(std::move(filePath)))
{
}

JSONParser::JSONParser(std::vector<Util::byte> binaryData)
    : lexer_(std::make_unique<JSONLexer>(std::move(binaryData)))
{
}

std::shared_ptr<JSObject> JSONParser::tokenToJSObject()
{
    auto token = lexer_->getNextToken();
    if (!token)
    {
        return nullptr;
    }

    auto value = parseValue(token);
    if (lexer_->getNextToken())
    {
        throw std::runtime_error("unexpected trailing content after JSON value");
    }

    return value;
}

std::shared_ptr<JSObject> JSONParser::parseValue(const std::shared_ptr<JSONToken> &token)
{
    if (!token)
    {
        throw std::runtime_error("unexpected end of JSON input");
    }

    switch (token->type)
    {
    case TokenType::String:
        return std::make_shared<JSString>(token->content);
    case TokenType::Integer:
    case TokenType::Float:
    case TokenType::Boolean:
        return std::make_shared<JSNumber>(token->content, token->type);
    case TokenType::Null:
        return std::make_shared<JSObject>();
    case TokenType::LeftBracket:
        return parseArray();
    case TokenType::LeftBrace:
        return parseObject();
    default:
        throw std::runtime_error("unexpected token in JSON value");
    }
}

std::shared_ptr<JSObject> JSONParser::parseArray()
{
    auto array = std::make_shared<JSArray>();
    auto token = lexer_->getNextToken();

    if (!token)
    {
        throw std::runtime_error("unterminated JSON array");
    }

    if (token->type == TokenType::RightBracket)
    {
        return array;
    }

    while (true)
    {
        array->addObject(parseValue(token));

        token = lexer_->getNextToken();
        if (!token)
        {
            throw std::runtime_error("unterminated JSON array");
        }

        if (token->type == TokenType::RightBracket)
        {
            break;
        }

        if (token->type != TokenType::Comma)
        {
            throw std::runtime_error("expected ',' or ']' in JSON array");
        }

        token = lexer_->getNextToken();
        if (!token || token->type == TokenType::RightBracket)
        {
            throw std::runtime_error("trailing comma in JSON array");
        }
    }

    return array;
}

std::shared_ptr<JSObject> JSONParser::parseObject()
{
    auto map = std::make_shared<JSMap>();
    auto token = lexer_->getNextToken();

    if (!token)
    {
        throw std::runtime_error("unterminated JSON object");
    }

    if (token->type == TokenType::RightBrace)
    {
        return map;
    }

    while (true)
    {
        if (token->type != TokenType::String)
        {
            throw std::runtime_error("JSON object key must be a string");
        }

        auto key = token->content;

        auto colon = lexer_->getNextToken();
        if (!colon || colon->type != TokenType::Colon)
        {
            throw std::runtime_error("expected ':' after JSON object key");
        }

        auto valueToken = lexer_->getNextToken();
        if (!valueToken)
        {
            throw std::runtime_error("unterminated JSON object");
        }

        map->setObjectAndKey(std::move(key), parseValue(valueToken));

        token = lexer_->getNextToken();
        if (!token)
        {
            throw std::runtime_error("unterminated JSON object");
        }

        if (token->type == TokenType::RightBrace)
        {
            break;
        }

        if (token->type != TokenType::Comma)
        {
            throw std::runtime_error("expected ',' or '}' in JSON object");
        }

        token = lexer_->getNextToken();
        if (!token || token->type == TokenType::RightBrace)
        {
            throw std::runtime_error("trailing comma in JSON object");
        }
    }

    return map;
}
