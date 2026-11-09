#include "XMLParser.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

XMLParser::XMLParser(std::string filePath, bool html)
    : lex(std::make_unique<XMLLex>(std::move(filePath))), isHTML(html)
{
}

XMLParser::XMLParser(std::vector<Util::byte> binaryData, bool html)
    : lex(std::make_unique<XMLLex>(std::move(binaryData))), isHTML(html)
{
}

XMLParser::~XMLParser()
{
    if (htmlTokQueue)
    {
        for (auto *token : *htmlTokQueue)
        {
            delete token;
        }
        delete htmlTokQueue;
        htmlTokQueue = nullptr;
    }

    while (!tokenStack.empty())
    {
        delete tokenStack.top();
        tokenStack.pop();
    }
}

XMLTok *XMLParser::getNextToken()
{
    if (isHTML)
    {
        if (htmlTokQueue && !htmlTokQueue->empty())
        {
            auto *token = htmlTokQueue->front();
            htmlTokQueue->pop_front();
            return token;
        }
        return nullptr;
    }

    return lex->getNextTok();
}

void XMLParser::getAllToken()
{
    htmlTokQueue = new std::deque<XMLTok *>();
    while (auto *token = lex->getNextTok())
    {
        htmlTokQueue->push_back(token);
    }
}

bool XMLParser::fixNoneSelfClosedTag(const std::string &name)
{
    return std::none_of(htmlTokQueue->begin(), htmlTokQueue->end(), [&name](const XMLTok *token) {
        return token->type == TokType::TagEnd && token->tagName() == name;
    });
}

std::unique_ptr<XMLDocument> XMLParser::xmlTextToDocument()
{
    if (isHTML)
    {
        getAllToken();
    }

    while (auto *token = getNextToken())
    {
        switch (token->type)
        {
        case TokType::FileAttribute:
            tokenStack.push(token);
            break;
        case TokType::TagDeclare:
            tokenStack.push(token);
            parseTagDeclare();
            break;
        case TokType::CData:
            tokenStack.push(token);
            parseCData();
            break;
        case TokType::TagEnd:
            tokenStack.push(token);
            parseTagEnd();
            break;
        case TokType::Content:
            tokenStack.push(token);
            parseContent();
            break;
        default:
            delete token;
            break;
        }
    }

    if (elementStack.empty())
    {
        return nullptr;
    }

    if (elementStack.size() != 1)
    {
        throw std::runtime_error("XML document has unclosed elements");
    }

    if (!isHTML && !rootClosed)
    {
        throw std::runtime_error("XML document has an unclosed root element: " + elementStack.top()->tagName);
    }

    auto *root = elementStack.top();
    elementStack.pop();
    return std::unique_ptr<XMLDocument>(root);
}

void XMLParser::parseContent()
{
    auto *token = tokenStack.top();
    tokenStack.pop();

    if (!elementStack.empty())
    {
        elementStack.top()->setContent(xml::decodeEntities(token->content));
    }

    delete token;
}

void XMLParser::parseCData()
{
    auto *token = tokenStack.top();
    tokenStack.pop();

    if (!elementStack.empty())
    {
        elementStack.top()->setContent(token->content);
        elementStack.top()->isCData = true;
    }

    delete token;
}

void XMLParser::parseTagEnd()
{
    auto *token = tokenStack.top();
    tokenStack.pop();

    if (elementStack.empty())
    {
        auto name = token->tagName();
        delete token;
        if (isHTML)
        {
            return;
        }
        throw std::runtime_error("unexpected end tag: </" + name + ">");
    }

    auto expected = token->tagName();
    auto actual = elementStack.top()->tagName;

    if (actual != expected)
    {
        delete token;
        if (isHTML)
        {
            return;
        }
        throw std::runtime_error("mismatched end tag: expected </" + actual + "> but found </" + expected + ">");
    }

    delete token;

    if (elementStack.size() == 1)
    {
        rootClosed = true;
        return;
    }

    auto *subElement = elementStack.top();
    elementStack.pop();
    elementStack.top()->addChildNode(subElement);
}

void XMLParser::parseTagDeclare()
{
    auto *token = tokenStack.top();

    auto name = token->tagName();
    if (name.empty())
    {
        tokenStack.pop();
        delete token;
        throw std::runtime_error("empty XML tag name");
    }

    if (rootClosed && !isHTML)
    {
        tokenStack.pop();
        delete token;
        throw std::runtime_error("XML document has multiple root elements");
    }

    auto *element = new XMLDocument(name, isHTML);
    element->isSelfClose = token->isSelfClose;

    for (const auto &[key, value] : token->attribute())
    {
        element->setAttribute(key, value);
    }

    if (isHTML && !token->isSelfClose)
    {
        token->isSelfClose = fixNoneSelfClosedTag(name);
        element->isSelfClose = token->isSelfClose;
    }

    auto isRoot = elementStack.empty();
    if (isRoot)
    {
        elementStack.push(element);
        if (token->isSelfClose)
        {
            rootClosed = true;
        }
    }
    else if (token->isSelfClose)
    {
        elementStack.top()->addChildNode(element);
    }
    else
    {
        elementStack.push(element);
    }

    tokenStack.pop();

    if (!tokenStack.empty() && tokenStack.top()->type == TokType::FileAttribute)
    {
        auto *fileAttributeToken = tokenStack.top();
        tokenStack.pop();

        for (const auto &[key, value] : fileAttributeToken->fileAttribute())
        {
            element->setFileAttribute(key, value);
        }

        delete fileAttributeToken;
    }

    delete token;
}
