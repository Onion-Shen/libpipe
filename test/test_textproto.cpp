#include "IrcMessage.h"
#include "TextLineParser.h"

#include <gtest/gtest.h>

#include <string>

TEST(TextLineParser, SplitsLfAndCrLf)
{
    textproto::LineParser parser;
    parser.addToCache("alpha\nbeta\r\ngamma");
    parser.markEof();

    std::string line;
    ASSERT_EQ(parser.nextLine(line), textproto::LineParser::Status::Complete);
    EXPECT_EQ(line, "alpha");
    ASSERT_EQ(parser.nextLine(line), textproto::LineParser::Status::Complete);
    EXPECT_EQ(line, "beta");
    ASSERT_EQ(parser.nextLine(line), textproto::LineParser::Status::Complete);
    EXPECT_EQ(line, "gamma");
    EXPECT_EQ(parser.nextLine(line), textproto::LineParser::Status::End);
}

TEST(TextLineParser, HandlesPartialInputIncrementally)
{
    textproto::LineParser parser;
    parser.addToCache("par");
    std::string line;
    EXPECT_EQ(parser.nextLine(line), textproto::LineParser::Status::NeedMore);

    parser.addToCache("tial\r\n");
    ASSERT_EQ(parser.nextLine(line), textproto::LineParser::Status::Complete);
    EXPECT_EQ(line, "partial");
    EXPECT_EQ(parser.nextLine(line), textproto::LineParser::Status::NeedMore);
    EXPECT_EQ(parser.bufferedBytes(), 0u);
}

TEST(TextLineParser, ReturnsEmptyLines)
{
    textproto::LineParser parser;
    parser.addToCache("\r\n\n");
    std::string line;
    ASSERT_EQ(parser.nextLine(line), textproto::LineParser::Status::Complete);
    EXPECT_TRUE(line.empty());
    ASSERT_EQ(parser.nextLine(line), textproto::LineParser::Status::Complete);
    EXPECT_TRUE(line.empty());
}

TEST(TextLineParser, EndOnlyAfterEof)
{
    textproto::LineParser parser;
    std::string line;
    EXPECT_EQ(parser.nextLine(line), textproto::LineParser::Status::NeedMore);
    parser.markEof();
    EXPECT_EQ(parser.nextLine(line), textproto::LineParser::Status::End);
}

TEST(TextLineParser, RejectsOversizedLine)
{
    textproto::LineParser parser(4, 64);
    parser.addToCache("12345");
    std::string line;
    EXPECT_EQ(parser.nextLine(line), textproto::LineParser::Status::Error);
    EXPECT_FALSE(parser.errorMessage().empty());
}

TEST(TextLineParser, RejectsOversizedBuffer)
{
    textproto::LineParser parser(4, 8);
    parser.addToCache("123456789");
    std::string line;
    EXPECT_EQ(parser.nextLine(line), textproto::LineParser::Status::Error);
    EXPECT_FALSE(parser.errorMessage().empty());
}

TEST(TextLineParser, TakeRemainingReturnsUnreadBytes)
{
    textproto::LineParser parser;
    parser.addToCache("first\r\nsecond");

    std::string line;
    ASSERT_EQ(parser.nextLine(line), textproto::LineParser::Status::Complete);
    EXPECT_EQ(line, "first");
    EXPECT_EQ(parser.takeRemaining(), "second");
    EXPECT_EQ(parser.bufferedBytes(), 0u);
}

TEST(IrcMessage, ParsesCommandWithoutParams)
{
    irc::Message message;
    std::string error;
    ASSERT_TRUE(irc::parseMessage("PING", message, &error)) << error;
    EXPECT_EQ(message.command, "PING");
    EXPECT_TRUE(message.prefix.empty());
    EXPECT_TRUE(message.params.empty());
    EXPECT_FALSE(message.hasTrailing);
}

TEST(IrcMessage, ParsesPrefixParamsAndTrailing)
{
    irc::Message message;
    std::string error;
    ASSERT_TRUE(irc::parseMessage(":nick!user@host PRIVMSG #channel :hello world", message, &error)) << error;
    EXPECT_EQ(message.prefix, "nick!user@host");
    EXPECT_EQ(message.command, "PRIVMSG");
    ASSERT_EQ(message.params.size(), 1u);
    EXPECT_EQ(message.params[0], "#channel");
    EXPECT_TRUE(message.hasTrailing);
    EXPECT_EQ(message.trailing, "hello world");
}

TEST(IrcMessage, ParsesTrailingOnlyAndEmptyTrailing)
{
    irc::Message message;
    ASSERT_TRUE(irc::parseMessage("PING :token with spaces", message));
    EXPECT_EQ(message.command, "PING");
    EXPECT_TRUE(message.hasTrailing);
    EXPECT_EQ(message.trailing, "token with spaces");

    ASSERT_TRUE(irc::parseMessage("PRIVMSG #c :", message));
    EXPECT_TRUE(message.hasTrailing);
    EXPECT_TRUE(message.trailing.empty());
}

TEST(IrcMessage, ParsesMultipleMiddleParams)
{
    irc::Message message;
    ASSERT_TRUE(irc::parseMessage("MODE #channel +o nick", message));
    ASSERT_EQ(message.params.size(), 3u);
    EXPECT_EQ(message.params[0], "#channel");
    EXPECT_EQ(message.params[1], "+o");
    EXPECT_EQ(message.params[2], "nick");
    EXPECT_FALSE(message.hasTrailing);
}

TEST(IrcMessage, RejectsMalformedLines)
{
    irc::Message message;
    std::string error;
    EXPECT_FALSE(irc::parseMessage("", message, &error));
    EXPECT_FALSE(error.empty());

    EXPECT_FALSE(irc::parseMessage(":onlyprefix", message, &error));
    EXPECT_FALSE(irc::parseMessage("   ", message, &error));
    EXPECT_FALSE(irc::parseMessage("BAD-CMD", message, &error));
}

TEST(IrcMessage, RoundTripsThroughFormatter)
{
    const std::string line = ":nick!user@host PRIVMSG #channel :hello world";
    irc::Message message;
    ASSERT_TRUE(irc::parseMessage(line, message));
    EXPECT_EQ(irc::formatMessage(message), line);

    const std::string numeric = ":server 001 nick :Welcome to IRC";
    ASSERT_TRUE(irc::parseMessage(numeric, message));
    EXPECT_EQ(irc::formatMessage(message), numeric);
}
