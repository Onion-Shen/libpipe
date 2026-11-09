#include "JSONParser.h"
#include "JSObject.h"
#include "test_helpers.h"

#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <string>

namespace
{
std::shared_ptr<JSObject> parse(std::string_view text)
{
    JSONParser parser(toBytes(text));
    return parser.tokenToJSObject();
}
} // namespace

TEST(JSON, ParsesObjectAndValues)
{
    auto root = parse(R"({"name":"alice","age":30,"scores":[1,2.5,-3e2],"ok":true,"nil":null})");
    ASSERT_NE(root, nullptr);
    ASSERT_EQ(root->objectType, TokenType::Map);

    auto *map = dynamic_cast<JSMap *>(root.get());
    ASSERT_NE(map, nullptr);

    auto name = std::dynamic_pointer_cast<JSString>(map->objectForKey("name"));
    ASSERT_NE(name, nullptr);
    EXPECT_EQ(name->value(), "alice");

    auto age = std::dynamic_pointer_cast<JSNumber>(map->objectForKey("age"));
    ASSERT_NE(age, nullptr);
    EXPECT_EQ(age->objectType, TokenType::Integer);
    EXPECT_EQ(age->integerValue(), 30);
    EXPECT_DOUBLE_EQ(age->floatValue(), 30.0);

    auto scores = std::dynamic_pointer_cast<JSArray>(map->objectForKey("scores"));
    ASSERT_NE(scores, nullptr);
    ASSERT_EQ(scores->objects().size(), 3u);
    EXPECT_EQ(std::dynamic_pointer_cast<JSNumber>(scores->objects()[0])->integerValue(), 1);
    EXPECT_DOUBLE_EQ(std::dynamic_pointer_cast<JSNumber>(scores->objects()[1])->floatValue(), 2.5);
    EXPECT_DOUBLE_EQ(std::dynamic_pointer_cast<JSNumber>(scores->objects()[2])->floatValue(), -300.0);

    auto ok = std::dynamic_pointer_cast<JSNumber>(map->objectForKey("ok"));
    ASSERT_NE(ok, nullptr);
    EXPECT_EQ(ok->objectType, TokenType::Boolean);
    EXPECT_TRUE(ok->booleanValue());

    auto nil = map->objectForKey("nil");
    ASSERT_NE(nil, nullptr);
    EXPECT_EQ(nil->objectType, TokenType::Null);
    EXPECT_EQ(nil->toString(), "null");
}

TEST(JSON, ParsesNestedContainers)
{
    auto root = parse(R"({"a":{"b":[{"c":1}]}})");
    auto *map = dynamic_cast<JSMap *>(root.get());
    ASSERT_NE(map, nullptr);
    auto a = std::dynamic_pointer_cast<JSMap>(map->objectForKey("a"));
    ASSERT_NE(a, nullptr);
    auto b = std::dynamic_pointer_cast<JSArray>(a->objectForKey("b"));
    ASSERT_NE(b, nullptr);
    ASSERT_EQ(b->objects().size(), 1u);
    auto c = std::dynamic_pointer_cast<JSMap>(b->objects()[0]);
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(std::dynamic_pointer_cast<JSNumber>(c->objectForKey("c"))->integerValue(), 1);
}

TEST(JSON, ParsesEmptyContainers)
{
    auto object = parse("{}");
    ASSERT_EQ(object->objectType, TokenType::Map);
    EXPECT_EQ(object->toString(), "{}");

    auto array = parse("[]");
    ASSERT_EQ(array->objectType, TokenType::Array);
    EXPECT_EQ(array->toString(), "[]");
}

TEST(JSON, DecodesStringEscapes)
{
    auto root = parse(R"("a\nb\t\"c\\d\/e\u00e9\uD83D\uDE00")");
    auto *text = dynamic_cast<JSString *>(root.get());
    ASSERT_NE(text, nullptr);

    const std::string expected = "a\nb\t\"c\\d/e\xC3\xA9\xF0\x9F\x98\x80";
    EXPECT_EQ(text->value(), expected);
}

TEST(JSON, SerializesEscapedStrings)
{
    EXPECT_EQ(JSString::escape("a\"b\\c\n"), R"("a\"b\\c\n")");
    EXPECT_EQ(JSString::escape(std::string("\x01", 1)), R"("\u0001")");
    EXPECT_EQ(JSString::escape("plain"), R"("plain")");
}

TEST(JSON, SerializesRoundTrip)
{
    auto root = parse(R"({"b":[true,null,"x\n"],"a":1.5})");
    EXPECT_EQ(root->toString(), R"({"a":1.5,"b":[true,null,"x\n"]})");
}

TEST(JSON, DuplicateKeysKeepLastValue)
{
    auto root = parse(R"({"a":1,"a":2})");
    auto *map = dynamic_cast<JSMap *>(root.get());
    ASSERT_NE(map, nullptr);
    EXPECT_EQ(map->entries().size(), 1u);
    EXPECT_EQ(std::dynamic_pointer_cast<JSNumber>(map->objectForKey("a"))->integerValue(), 2);
}

TEST(JSON, NumberGrammar)
{
    auto integer = parse("-42");
    EXPECT_EQ(integer->objectType, TokenType::Integer);
    EXPECT_EQ(integer->toString(), "-42");

    auto floating = parse("6.25e+2");
    EXPECT_EQ(floating->objectType, TokenType::Float);
    EXPECT_DOUBLE_EQ(std::dynamic_pointer_cast<JSNumber>(floating)->floatValue(), 625.0);

    auto zero = parse("0");
    EXPECT_EQ(zero->toString(), "0");
}

TEST(JSON, EmptyInputReturnsNull)
{
    JSONParser parser(toBytes("   \n\t "));
    EXPECT_EQ(parser.tokenToJSObject(), nullptr);
}

TEST(JSON, RejectsMalformedInput)
{
    EXPECT_THROW(parse("01"), std::runtime_error);
    EXPECT_THROW(parse("-"), std::runtime_error);
    EXPECT_THROW(parse("1."), std::runtime_error);
    EXPECT_THROW(parse("1e"), std::runtime_error);
    EXPECT_THROW(parse("[1,]"), std::runtime_error);
    EXPECT_THROW(parse("{\"a\":1,}"), std::runtime_error);
    EXPECT_THROW(parse("{\"a\" 1}"), std::runtime_error);
    EXPECT_THROW(parse("{a:1}"), std::runtime_error);
    EXPECT_THROW(parse("[1 2]"), std::runtime_error);
    EXPECT_THROW(parse("[1"), std::runtime_error);
    EXPECT_THROW(parse("true false"), std::runtime_error);
    EXPECT_THROW(parse("\"unterminated"), std::runtime_error);
    EXPECT_THROW(parse(R"("\q")"), std::runtime_error);
    EXPECT_THROW(parse(R"("\u12")"), std::runtime_error);
    EXPECT_THROW(parse(R"("\uD800")"), std::runtime_error);
    EXPECT_THROW(parse("nul"), std::runtime_error);
    EXPECT_THROW(parse("@"), std::runtime_error);
}
