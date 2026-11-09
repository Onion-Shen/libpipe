#ifndef XML_TOK_H
#define XML_TOK_H

#include <map>
#include <ostream>
#include <string>
#include <string_view>

enum class TokType
{
    Init = 0,
    Comment,
    FileAttribute,
    TagStart,
    TagDeclare,
    TagEnd,
    Content,
    DocType,
    CData
};

struct XMLTok
{
  public:
    XMLTok(std::string content, TokType type);

    std::string tagName() const;
    std::map<std::string, std::string> attribute() const;
    std::map<std::string, std::string> fileAttribute() const;

    friend std::ostream &operator<<(std::ostream &os, const XMLTok &tok);
    friend std::ostream &operator<<(std::ostream &os, const XMLTok *tok);

  public:
    std::string content;
    TokType type;
    bool isSelfClose = false;

  private:
    std::string type2Str() const;
};

namespace xml
{
std::string decodeEntities(std::string_view text);
std::string escapeText(std::string_view text);
std::string escapeAttribute(std::string_view text);
} // namespace xml

#endif
