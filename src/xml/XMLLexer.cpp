#include "XMLLexer.h"

#include <stdexcept>
#include <string_view>
#include <utility>

namespace
{
bool isSpace(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

std::string_view trimView(std::string_view text)
{
    while (!text.empty() && isSpace(text.front()))
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && isSpace(text.back()))
    {
        text.remove_suffix(1);
    }
    return text;
}

std::size_t findMarkupEnd(std::string_view text, std::size_t start, bool trackBrackets)
{
    char quote = 0;
    int depth = 0;

    for (std::size_t index = start; index < text.size(); ++index)
    {
        auto ch = text[index];

        if (quote != 0)
        {
            if (ch == quote)
            {
                quote = 0;
            }
            continue;
        }

        if (ch == '"' || ch == '\'')
        {
            quote = ch;
        }
        else if (trackBrackets && ch == '[')
        {
            ++depth;
        }
        else if (trackBrackets && ch == ']' && depth > 0)
        {
            --depth;
        }
        else if (ch == '>' && depth == 0)
        {
            return index;
        }
    }

    return std::string_view::npos;
}
} // namespace

XMLLex::XMLLex(std::string filePath) : reader_(std::move(filePath))
{
}

XMLLex::XMLLex(std::vector<Util::byte> binaryData) : reader_(std::move(binaryData))
{
}

XMLTok *XMLLex::getNextTok()
{
    while (true)
    {
        auto token = nextToken();
        if (token)
        {
            return token;
        }
        if (reader_.eof())
        {
            return nullptr;
        }
    }
}

XMLTok *XMLLex::nextToken()
{
    auto rest = reader_.remaining();
    if (rest.empty())
    {
        return nullptr;
    }

    if (rest.front() == '<')
    {
        return lexMarkup();
    }

    auto end = rest.find('<');
    if (end == std::string_view::npos)
    {
        end = rest.size();
    }

    auto text = trimView(rest.substr(0, end));
    reader_.consume(end);

    if (text.empty())
    {
        return nullptr;
    }

    return new XMLTok(std::string(text), TokType::Content);
}

XMLTok *XMLLex::lexMarkup()
{
    auto rest = reader_.remaining();

    if (rest.starts_with("<!--"))
    {
        auto end = rest.find("-->", 4);
        if (end == std::string_view::npos)
        {
            throw std::runtime_error("unterminated XML comment");
        }

        auto content = std::string(rest.substr(4, end - 4));
        reader_.consume(end + 3);
        return new XMLTok(std::move(content), TokType::Comment);
    }

    if (rest.starts_with("<![CDATA["))
    {
        auto end = rest.find("]]>", 9);
        if (end == std::string_view::npos)
        {
            throw std::runtime_error("unterminated CDATA section");
        }

        auto content = std::string(rest.substr(9, end - 9));
        reader_.consume(end + 3);
        return new XMLTok(std::move(content), TokType::CData);
    }

    if (rest.starts_with("<!"))
    {
        auto end = findMarkupEnd(rest, 2, true);
        if (end == std::string_view::npos)
        {
            throw std::runtime_error("unterminated XML declaration");
        }

        auto content = std::string(trimView(rest.substr(2, end - 2)));
        reader_.consume(end + 1);
        return new XMLTok(std::move(content), TokType::DocType);
    }

    if (rest.starts_with("<?"))
    {
        auto end = rest.find("?>", 2);
        if (end == std::string_view::npos)
        {
            throw std::runtime_error("unterminated processing instruction");
        }

        auto content = std::string(trimView(rest.substr(2, end - 2)));
        reader_.consume(end + 2);
        return new XMLTok(std::move(content), TokType::FileAttribute);
    }

    if (rest.starts_with("</"))
    {
        auto end = rest.find('>', 2);
        if (end == std::string_view::npos)
        {
            throw std::runtime_error("unterminated end tag");
        }

        auto content = std::string(trimView(rest.substr(2, end - 2)));
        reader_.consume(end + 1);
        return new XMLTok(std::move(content), TokType::TagEnd);
    }

    auto end = findMarkupEnd(rest, 1, false);
    if (end == std::string_view::npos)
    {
        throw std::runtime_error("unterminated tag");
    }

    auto content = trimView(rest.substr(1, end - 1));
    bool selfClose = false;
    if (!content.empty() && content.back() == '/')
    {
        selfClose = true;
        content = trimView(content.substr(0, content.size() - 1));
    }

    reader_.consume(end + 1);

    auto token = new XMLTok(std::string(content), TokType::TagDeclare);
    token->isSelfClose = selfClose;
    return token;
}
