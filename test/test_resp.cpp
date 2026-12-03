#include "RespParser.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace
{
using Status = resp::Parser::Status;
using Type = resp::Type;

void expectComplete(resp::Parser &parser, resp::Value &value, std::string_view input)
{
    parser.addToCache(input);
    ASSERT_EQ(parser.parse(value), Status::Complete);
}
} // namespace

TEST(RespParser, ParsesSimpleStringsAndErrors)
{
    resp::Parser parser;
    resp::Value value;

    expectComplete(parser, value, "+OK\r\n");
    EXPECT_EQ(value.type, Type::SimpleString);
    EXPECT_EQ(value.text, "OK");

    expectComplete(parser, value, "-ERR unknown command\r\n");
    EXPECT_EQ(value.type, Type::Error);
    EXPECT_EQ(value.text, "ERR unknown command");

    EXPECT_EQ(parser.parse(value), Status::NeedMore);
    EXPECT_EQ(parser.bufferedBytes(), 0u);
}

TEST(RespParser, ParsesIntegers)
{
    resp::Parser parser;
    resp::Value value;

    expectComplete(parser, value, ":42\r\n");
    EXPECT_EQ(value.type, Type::Integer);
    EXPECT_EQ(value.integer, 42);

    expectComplete(parser, value, ":-5\r\n");
    EXPECT_EQ(value.type, Type::Integer);
    EXPECT_EQ(value.integer, -5);
}

TEST(RespParser, ParsesBulkStrings)
{
    resp::Parser parser;
    resp::Value value;

    expectComplete(parser, value, "$5\r\nhello\r\n");
    EXPECT_EQ(value.type, Type::BulkString);
    EXPECT_EQ(value.text, "hello");

    expectComplete(parser, value, "$0\r\n\r\n");
    EXPECT_EQ(value.type, Type::BulkString);
    EXPECT_TRUE(value.text.empty());

    expectComplete(parser, value, "$-1\r\n");
    EXPECT_EQ(value.type, Type::Null);
    EXPECT_TRUE(value.text.empty());
}

TEST(RespParser, KeepsNullBytesInBulkStrings)
{
    std::string input = "$3\r\n";
    input.append("a\0b", 3);
    input.append("\r\n");

    resp::Parser parser;
    resp::Value value;
    parser.addToCache(input);
    ASSERT_EQ(parser.parse(value), Status::Complete);
    EXPECT_EQ(value.type, Type::BulkString);
    ASSERT_EQ(value.text.size(), 3u);
    EXPECT_EQ(value.text[0], 'a');
    EXPECT_EQ(value.text[1], '\0');
    EXPECT_EQ(value.text[2], 'b');
}

TEST(RespParser, ParsesArrays)
{
    resp::Parser parser;
    resp::Value value;

    expectComplete(parser, value, "*2\r\n$2\r\nhi\r\n:7\r\n");
    EXPECT_EQ(value.type, Type::Array);
    ASSERT_EQ(value.items.size(), 2u);
    EXPECT_EQ(value.items[0].type, Type::BulkString);
    EXPECT_EQ(value.items[0].text, "hi");
    EXPECT_EQ(value.items[1].type, Type::Integer);
    EXPECT_EQ(value.items[1].integer, 7);

    expectComplete(parser, value, "*0\r\n");
    EXPECT_EQ(value.type, Type::Array);
    EXPECT_TRUE(value.items.empty());

    expectComplete(parser, value, "*-1\r\n");
    EXPECT_EQ(value.type, Type::Null);
}

TEST(RespParser, ParsesNullBooleanDoubleBigNumberAndVerbatim)
{
    resp::Parser parser;
    resp::Value value;

    expectComplete(parser, value, "_\r\n");
    EXPECT_EQ(value.type, Type::Null);

    expectComplete(parser, value, "#t\r\n");
    EXPECT_EQ(value.type, Type::Boolean);
    EXPECT_TRUE(value.boolean);

    expectComplete(parser, value, "#f\r\n");
    EXPECT_EQ(value.type, Type::Boolean);
    EXPECT_FALSE(value.boolean);

    expectComplete(parser, value, ",3.5\r\n");
    EXPECT_EQ(value.type, Type::Double);
    EXPECT_EQ(value.text, "3.5");

    expectComplete(parser, value, ",-2.25\r\n");
    EXPECT_EQ(value.type, Type::Double);
    EXPECT_EQ(value.text, "-2.25");

    expectComplete(parser, value, "(12345678901234567890\r\n");
    EXPECT_EQ(value.type, Type::BigNumber);
    EXPECT_EQ(value.text, "12345678901234567890");

    expectComplete(parser, value, "=7\r\ntxt:abc\r\n");
    EXPECT_EQ(value.type, Type::VerbatimString);
    EXPECT_EQ(value.text, "txt:abc");
}

TEST(RespParser, ParsesResp3Aggregates)
{
    resp::Parser parser;
    resp::Value value;

    expectComplete(parser, value, "%1\r\n+key\r\n:1\r\n");
    EXPECT_EQ(value.type, Type::Map);
    ASSERT_EQ(value.items.size(), 2u);
    EXPECT_EQ(value.items[0].text, "key");
    EXPECT_EQ(value.items[1].integer, 1);

    expectComplete(parser, value, "~2\r\n+a\r\n+b\r\n");
    EXPECT_EQ(value.type, Type::Set);
    EXPECT_EQ(value.items.size(), 2u);

    expectComplete(parser, value, ">1\r\n+msg\r\n");
    EXPECT_EQ(value.type, Type::Push);
    EXPECT_EQ(value.items.size(), 1u);
}

TEST(RespParser, AcceptsInputOneByteAtATime)
{
    const std::string input = "*2\r\n$3\r\nfoo\r\n:12\r\n";
    resp::Parser parser;
    resp::Value value;

    for (std::size_t index = 0; index < input.size(); ++index)
    {
        parser.addToCache(std::string_view(input).substr(index, 1));
        const auto status = parser.parse(value);
        if (index + 1 < input.size())
        {
            EXPECT_EQ(status, Status::NeedMore);
        }
        else
        {
            ASSERT_EQ(status, Status::Complete);
        }
    }

    EXPECT_EQ(value.type, Type::Array);
    ASSERT_EQ(value.items.size(), 2u);
    EXPECT_EQ(value.items[0].text, "foo");
    EXPECT_EQ(value.items[1].integer, 12);
}

TEST(RespParser, LeavesPipelinedValuesBuffered)
{
    resp::Parser parser;
    resp::Value value;
    parser.addToCache("+OK\r\n+READY\r\n");

    ASSERT_EQ(parser.parse(value), Status::Complete);
    EXPECT_EQ(value.text, "OK");
    EXPECT_EQ(parser.bufferedBytes(), 8u);

    ASSERT_EQ(parser.parse(value), Status::Complete);
    EXPECT_EQ(value.text, "READY");
    EXPECT_EQ(parser.bufferedBytes(), 0u);
}

TEST(RespParser, TakeRemainingReturnsUnreadBytes)
{
    resp::Parser parser;
    resp::Value value;
    parser.addToCache("+OK\r\nPING");

    ASSERT_EQ(parser.parse(value), Status::Complete);
    EXPECT_EQ(parser.takeRemaining(), "PING");
    EXPECT_EQ(parser.bufferedBytes(), 0u);
}

TEST(RespParser, RejectsMalformedInput)
{
    {
        resp::Parser parser;
        resp::Value value;
        parser.addToCache("?bad\r\n");
        EXPECT_EQ(parser.parse(value), Status::Error);
        EXPECT_FALSE(parser.errorMessage().empty());
    }

    {
        resp::Parser parser;
        resp::Value value;
        parser.addToCache(":notanumber\r\n");
        EXPECT_EQ(parser.parse(value), Status::Error);
    }

    {
        resp::Parser parser;
        resp::Value value;
        parser.addToCache("$3\r\nabcXX");
        EXPECT_EQ(parser.parse(value), Status::Error);
    }

    {
        resp::Parser parser;
        resp::Value value;
        parser.addToCache("#x\r\n");
        EXPECT_EQ(parser.parse(value), Status::Error);
    }

    {
        resp::Parser parser;
        resp::Value value;
        parser.addToCache("(12a\r\n");
        EXPECT_EQ(parser.parse(value), Status::Error);
    }

    {
        resp::Parser parser;
        resp::Value value;
        parser.addToCache("_x\r\n");
        EXPECT_EQ(parser.parse(value), Status::Error);
    }
}

TEST(RespParser, EnforcesNestingDepth)
{
    resp::Parser parser(2, 16u * 1024u * 1024u, 1000000, 64u * 1024u, 64u * 1024u * 1024u);
    resp::Value value;
    parser.addToCache("*1\r\n*1\r\n*1\r\n:1\r\n");
    EXPECT_EQ(parser.parse(value), Status::Error);
    EXPECT_FALSE(parser.errorMessage().empty());
}

TEST(RespParser, EnforcesElementLimit)
{
    resp::Parser parser(32, 16u * 1024u * 1024u, 2, 64u * 1024u, 64u * 1024u * 1024u);
    resp::Value value;
    parser.addToCache("*3\r\n:1\r\n:2\r\n:3\r\n");
    EXPECT_EQ(parser.parse(value), Status::Error);

    resp::Parser mapParser(32, 16u * 1024u * 1024u, 2, 64u * 1024u, 64u * 1024u * 1024u);
    mapParser.addToCache("%2\r\n+a\r\n:1\r\n+b\r\n:2\r\n");
    EXPECT_EQ(mapParser.parse(value), Status::Error);
}

TEST(RespParser, EnforcesBulkLineAndBufferLimits)
{
    {
        resp::Parser parser(32, 4, 1000000, 64u * 1024u, 64u * 1024u * 1024u);
        resp::Value value;
        parser.addToCache("$5\r\nhello\r\n");
        EXPECT_EQ(parser.parse(value), Status::Error);
    }

    {
        resp::Parser parser(32, 16u * 1024u * 1024u, 1000000, 4, 64u * 1024u * 1024u);
        resp::Value value;
        parser.addToCache("+toolong\r\n");
        EXPECT_EQ(parser.parse(value), Status::Error);
    }

    {
        resp::Parser parser(32, 16u * 1024u * 1024u, 1000000, 64u * 1024u, 4);
        resp::Value value;
        parser.addToCache("123456");
        EXPECT_EQ(parser.parse(value), Status::Error);
    }
}

TEST(RespParser, ReportsTruncatedValueAtEof)
{
    resp::Parser parser;
    resp::Value value;
    parser.addToCache("$5\r\nhello");
    parser.markEof();
    EXPECT_EQ(parser.parse(value), Status::Error);
    EXPECT_FALSE(parser.errorMessage().empty());
}

TEST(RespParser, ResetClearsState)
{
    resp::Parser parser;
    resp::Value value;
    parser.addToCache("?bad\r\n");
    ASSERT_EQ(parser.parse(value), Status::Error);

    parser.reset();
    EXPECT_TRUE(parser.errorMessage().empty());
    expectComplete(parser, value, "+OK\r\n");
    EXPECT_EQ(value.text, "OK");
}
