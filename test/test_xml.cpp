#include "XMLDocument.h"
#include "XMLParser.h"
#include "XMLTok.h"
#include "test_helpers.h"

#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <string>

TEST(XML, ParsesDocumentTree)
{
    const std::string source =
        R"(<?xml version="1.0" encoding="UTF-8"?><root id="r"><item class="a">one &amp; two</item><!--c--><item class="b"><![CDATA[<raw>]]></item><empty/></root>)";

    XMLParser parser(toBytes(source));
    auto document = parser.xmlTextToDocument();
    ASSERT_NE(document, nullptr);
    EXPECT_EQ(document->tagName, "root");

    ASSERT_NE(document->attribute, nullptr);
    EXPECT_EQ(document->attribute->at("id"), "r");

    ASSERT_NE(document->fileAttribute, nullptr);
    EXPECT_EQ(document->fileAttribute->at("version"), "1.0");
    EXPECT_EQ(document->fileAttribute->at("encoding"), "UTF-8");

    ASSERT_NE(document->children, nullptr);
    ASSERT_EQ(document->children->size(), 3u);

    auto *first = document->children->at(0);
    EXPECT_EQ(first->tagName, "item");
    ASSERT_NE(first->content, nullptr);
    EXPECT_EQ(*first->content, "one & two");
    EXPECT_FALSE(first->isCData);

    auto *second = document->children->at(1);
    EXPECT_EQ(second->tagName, "item");
    ASSERT_NE(second->content, nullptr);
    EXPECT_EQ(*second->content, "<raw>");
    EXPECT_TRUE(second->isCData);

    auto *empty = document->children->at(2);
    EXPECT_EQ(empty->tagName, "empty");
    EXPECT_TRUE(empty->isSelfClose);
    EXPECT_EQ(empty->content, nullptr);
}

TEST(XML, QueriesElements)
{
    XMLParser parser(toBytes(R"(<root id="r"><item class="a">1</item><item class="b">2</item></root>)"));
    auto document = parser.xmlTextToDocument();
    ASSERT_NE(document, nullptr);

    EXPECT_EQ(document->getElementsByTagName("item").size(), 2u);
    EXPECT_EQ(document->getElementsByTagName("root").size(), 1u);
    EXPECT_TRUE(document->getElementsByTagName("missing").empty());
    EXPECT_EQ(document->getElementsByClassName("b").size(), 1u);
    EXPECT_TRUE(document->getElementsByClassName("").empty());

    auto *byId = document->getElementById("r");
    ASSERT_NE(byId, nullptr);
    EXPECT_EQ(byId->tagName, "root");
    EXPECT_EQ(document->getElementById("missing"), nullptr);
    EXPECT_EQ(document->getElementById(""), nullptr);
}

TEST(XML, PrettyPrintEscapesAndPreservesStructure)
{
    XMLParser parser(toBytes(R"(<root id="r"><item>1 &lt; 2</item><empty/></root>)"));
    auto document = parser.xmlTextToDocument();
    ASSERT_NE(document, nullptr);

    auto printed = document->prettyPrint();
    EXPECT_NE(printed.find("<root id=\"r\">"), std::string::npos);
    EXPECT_NE(printed.find("1 &lt; 2"), std::string::npos);
    EXPECT_NE(printed.find("<empty/>"), std::string::npos);
    EXPECT_NE(printed.find("</root>"), std::string::npos);
    EXPECT_EQ(printed.find("1 < 2"), std::string::npos);
}

TEST(XML, SelfClosingRoot)
{
    XMLParser parser(toBytes(R"(<root a="1"/>)"));
    auto document = parser.xmlTextToDocument();
    ASSERT_NE(document, nullptr);
    EXPECT_EQ(document->tagName, "root");
    EXPECT_TRUE(document->isSelfClose);
    ASSERT_NE(document->attribute, nullptr);
    EXPECT_EQ(document->attribute->at("a"), "1");
}

TEST(XML, HtmlModeAllowsUnclosedTags)
{
    XMLParser parser(toBytes("<html><body><p>hello"), true);
    auto document = parser.xmlTextToDocument();
    ASSERT_NE(document, nullptr);
    EXPECT_EQ(document->tagName, "html");

    auto paragraphs = document->getElementsByTagName("p");
    ASSERT_EQ(paragraphs.size(), 1u);
    ASSERT_NE(document->content, nullptr);
    EXPECT_EQ(*document->content, "hello");
}

TEST(XML, RejectsMalformedDocuments)
{
    auto parse = [](std::string_view source) {
        XMLParser parser(toBytes(source));
        return parser.xmlTextToDocument();
    };

    EXPECT_THROW(parse("<a><b></a>"), std::runtime_error);
    EXPECT_THROW(parse("</a>"), std::runtime_error);
    EXPECT_THROW(parse("<a/><b/>"), std::runtime_error);
    EXPECT_THROW(parse("<a x=\"1\" y>"), std::runtime_error);
    EXPECT_THROW(parse("<a>"), std::runtime_error);
    EXPECT_THROW(parse("<!-- unterminated"), std::runtime_error);
    EXPECT_THROW(parse("<![CDATA[unterminated"), std::runtime_error);
    EXPECT_THROW(parse("<a"), std::runtime_error);
    EXPECT_THROW(parse("<a x=\"1></a>"), std::runtime_error);
}

TEST(XML, EmptyDocumentReturnsNull)
{
    XMLParser parser(toBytes("   <!-- only a comment -->  "));
    EXPECT_EQ(parser.xmlTextToDocument(), nullptr);
}

TEST(XML, TokenAttributeParsing)
{
    XMLTok token("item id=\"7\" class='note' data=3", TokType::TagDeclare);
    EXPECT_EQ(token.tagName(), "item");

    auto attributes = token.attribute();
    ASSERT_EQ(attributes.size(), 3u);
    EXPECT_EQ(attributes.at("id"), "7");
    EXPECT_EQ(attributes.at("class"), "note");
    EXPECT_EQ(attributes.at("data"), "3");
}

TEST(XML, EntityDecodingAndEscaping)
{
    EXPECT_EQ(xml::decodeEntities("&amp;&lt;&gt;&quot;&apos;"), "&<>\"'");
    EXPECT_EQ(xml::decodeEntities("&#65;&#x42;"), "AB");
    EXPECT_EQ(xml::decodeEntities("&#x1F600;"), "\xF0\x9F\x98\x80");
    EXPECT_EQ(xml::decodeEntities("&unknown; &#xZZ;"), "&unknown; &#xZZ;");

    EXPECT_EQ(xml::escapeText("a<b>&c"), "a&lt;b&gt;&amp;c");
    EXPECT_EQ(xml::escapeAttribute("a\"b'c&d<e>"), "a&quot;b&apos;c&amp;d&lt;e&gt;");
    EXPECT_EQ(xml::escapeText("plain"), "plain");
}
