#ifndef XML_PARSER_H
#define XML_PARSER_H

#include "XMLDocument.h"
#include "XMLLexer.h"

#include <deque>
#include <memory>
#include <stack>
#include <string>
#include <vector>

class XMLParser
{
  public:
    explicit XMLParser(std::string filePath, bool isHTML = false);
    explicit XMLParser(std::vector<Util::byte> binaryData, bool isHTML = false);
    ~XMLParser();

    std::unique_ptr<XMLDocument> xmlTextToDocument();

  private:
    XMLTok *getNextToken();
    void parseTagDeclare();
    void parseCData();
    void parseContent();
    void parseTagEnd();
    void getAllToken();
    bool fixNoneSelfClosedTag(const std::string &name);

    std::stack<XMLTok *> tokenStack;
    std::stack<XMLDocument *> elementStack;
    std::unique_ptr<XMLLex> lex;
    bool isHTML = false;
    bool rootClosed = false;
    std::deque<XMLTok *> *htmlTokQueue = nullptr;
};

#endif
