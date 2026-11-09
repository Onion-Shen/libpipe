#include "WebSocketFrame.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>

namespace
{
constexpr std::array<std::uint8_t, 4> kMask{0x11, 0x22, 0x33, 0x44};
}

TEST(WebSocketFrame, RoundTripShortText)
{
    auto frameData = ws::buildFrame(ws::Opcode::Text, "hello");
    auto result = ws::parseFrame(frameData, false);

    ASSERT_EQ(result.status, ws::ParseStatus::Complete);
    EXPECT_EQ(result.consumed, frameData.size());
    EXPECT_EQ(result.frame.opcode, ws::Opcode::Text);
    EXPECT_TRUE(result.frame.fin);
    EXPECT_FALSE(result.frame.masked);
    EXPECT_EQ(result.frame.payload, "hello");
}

TEST(WebSocketFrame, RoundTripWithMask)
{
    auto frameData = ws::buildFrame(ws::Opcode::Binary, "payload", true, true, kMask);
    ASSERT_GT(frameData.size(), 6u);

    // Header: 2 bytes + 4-byte key, then the XOR-masked payload.
    EXPECT_EQ(static_cast<unsigned char>(frameData[2]), 0x11u);
    EXPECT_EQ(static_cast<unsigned char>(frameData[3]), 0x22u);
    EXPECT_EQ(static_cast<unsigned char>(frameData[6]), static_cast<unsigned char>('p' ^ 0x11));

    auto result = ws::parseFrame(frameData, true);
    ASSERT_EQ(result.status, ws::ParseStatus::Complete);
    EXPECT_TRUE(result.frame.masked);
    EXPECT_EQ(result.frame.maskKey, kMask);
    EXPECT_EQ(result.frame.payload, "payload");
}

TEST(WebSocketFrame, RoundTripMediumAndLongPayloads)
{
    std::string medium(300, 'm');
    auto mediumFrame = ws::buildFrame(ws::Opcode::Binary, medium);
    auto mediumResult = ws::parseFrame(mediumFrame, false);
    ASSERT_EQ(mediumResult.status, ws::ParseStatus::Complete);
    EXPECT_EQ(mediumResult.frame.payload, medium);
    // 126 extended-length encoding: 2 header + 2 length bytes.
    EXPECT_EQ(static_cast<unsigned char>(mediumFrame[1]) & 0x7F, 126u);

    std::string large(70000, 'L');
    auto largeFrame = ws::buildFrame(ws::Opcode::Binary, large);
    auto largeResult = ws::parseFrame(largeFrame, false);
    ASSERT_EQ(largeResult.status, ws::ParseStatus::Complete);
    EXPECT_EQ(largeResult.frame.payload, large);
    EXPECT_EQ(static_cast<unsigned char>(largeFrame[1]) & 0x7F, 127u);
}

TEST(WebSocketFrame, ParsesConcatenatedFrames)
{
    auto first = ws::buildFrame(ws::Opcode::Text, "one");
    auto second = ws::buildFrame(ws::Opcode::Text, "two");
    auto both = first + second;

    auto firstResult = ws::parseFrame(both, false);
    ASSERT_EQ(firstResult.status, ws::ParseStatus::Complete);
    EXPECT_EQ(firstResult.consumed, first.size());
    EXPECT_EQ(firstResult.frame.payload, "one");

    auto secondResult = ws::parseFrame(std::string_view(both).substr(firstResult.consumed), false);
    ASSERT_EQ(secondResult.status, ws::ParseStatus::Complete);
    EXPECT_EQ(secondResult.frame.payload, "two");
}

TEST(WebSocketFrame, IncompletePrefixes)
{
    auto frameData = ws::buildFrame(ws::Opcode::Text, "incomplete payload", true, true, kMask);
    for (std::size_t length = 0; length < frameData.size(); ++length)
    {
        auto result = ws::parseFrame(std::string_view(frameData).substr(0, length), true);
        EXPECT_EQ(result.status, ws::ParseStatus::Incomplete) << "prefix length " << length;
    }
}

TEST(WebSocketFrame, RejectsUnmaskedClientFrames)
{
    auto frameData = ws::buildFrame(ws::Opcode::Text, "client");
    auto result = ws::parseFrame(frameData, true);
    EXPECT_EQ(result.status, ws::ParseStatus::Error);
    EXPECT_FALSE(result.error.empty());
}

TEST(WebSocketFrame, RejectsProtocolViolations)
{
    auto textFrame = ws::buildFrame(ws::Opcode::Text, "x");

    auto reserved = textFrame;
    reserved[0] = static_cast<char>(static_cast<unsigned char>(reserved[0]) | 0x40);
    EXPECT_EQ(ws::parseFrame(reserved, false).status, ws::ParseStatus::Error);

    auto unknownOpcode = textFrame;
    unknownOpcode[0] = static_cast<char>(0x83);
    EXPECT_EQ(ws::parseFrame(unknownOpcode, false).status, ws::ParseStatus::Error);

    auto fragmentedPing = ws::buildFrame(ws::Opcode::Ping, "x", false);
    EXPECT_EQ(ws::parseFrame(fragmentedPing, false).status, ws::ParseStatus::Error);

    auto oversizedPing = ws::buildFrame(ws::Opcode::Ping, std::string(126, 'x'));
    EXPECT_EQ(ws::parseFrame(oversizedPing, false).status, ws::ParseStatus::Error);

    auto tooLarge = ws::buildFrame(ws::Opcode::Text, std::string(32, 'x'));
    EXPECT_EQ(ws::parseFrame(tooLarge, false, 16).status, ws::ParseStatus::Error);
}

TEST(WebSocketFrame, ClosePayload)
{
    auto payload = ws::buildClosePayload(1000, "bye");
    ASSERT_EQ(payload.size(), 5u);
    EXPECT_EQ(static_cast<unsigned char>(payload[0]), 0x03u);
    EXPECT_EQ(static_cast<unsigned char>(payload[1]), 0xE8u);
    EXPECT_EQ(payload.substr(2), "bye");

    EXPECT_EQ(ws::buildClosePayload(0, ""), "");

    auto truncated = ws::buildClosePayload(1000, std::string(200, 'x'));
    EXPECT_EQ(truncated.size(), ws::kMaxControlPayload);

    auto frameData = ws::buildFrame(ws::Opcode::Close, payload, true, true, kMask);
    auto result = ws::parseFrame(frameData, true);
    ASSERT_EQ(result.status, ws::ParseStatus::Complete);
    EXPECT_EQ(result.frame.opcode, ws::Opcode::Close);
    EXPECT_EQ(result.frame.payload, payload);
}

TEST(WebSocketFrame, Utf8Validation)
{
    EXPECT_TRUE(ws::isValidUtf8(""));
    EXPECT_TRUE(ws::isValidUtf8("plain ascii"));
    EXPECT_TRUE(ws::isValidUtf8("\xC3\xA9"));
    EXPECT_TRUE(ws::isValidUtf8("\xF0\x9F\x98\x80"));
    EXPECT_TRUE(ws::isValidUtf8("\xF4\x8F\xBF\xBF"));

    EXPECT_FALSE(ws::isValidUtf8("\x80"));
    EXPECT_FALSE(ws::isValidUtf8("\xC0\xAF"));
    EXPECT_FALSE(ws::isValidUtf8("\xED\xA0\x80"));
    EXPECT_FALSE(ws::isValidUtf8("\xE2\x82"));
    EXPECT_FALSE(ws::isValidUtf8("\xF4\x90\x80\x80"));
    EXPECT_FALSE(ws::isValidUtf8("\xC3\x28"));
}

TEST(WebSocketFrame, CloseCodeValidation)
{
    EXPECT_TRUE(ws::isValidCloseCode(1000));
    EXPECT_TRUE(ws::isValidCloseCode(1001));
    EXPECT_TRUE(ws::isValidCloseCode(1011));
    EXPECT_TRUE(ws::isValidCloseCode(3000));
    EXPECT_TRUE(ws::isValidCloseCode(4999));

    EXPECT_FALSE(ws::isValidCloseCode(999));
    EXPECT_FALSE(ws::isValidCloseCode(1004));
    EXPECT_FALSE(ws::isValidCloseCode(1005));
    EXPECT_FALSE(ws::isValidCloseCode(1006));
    EXPECT_FALSE(ws::isValidCloseCode(1012));
    EXPECT_FALSE(ws::isValidCloseCode(2999));
    EXPECT_FALSE(ws::isValidCloseCode(5000));
}
