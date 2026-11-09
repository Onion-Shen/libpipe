#include "Crypto.h"

#include <gtest/gtest.h>

#include <string>

namespace
{
std::string hex(const std::string &bytes)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string output;
    output.reserve(bytes.size() * 2);
    for (auto ch : bytes)
    {
        auto value = static_cast<unsigned char>(ch);
        output.push_back(digits[value >> 4]);
        output.push_back(digits[value & 0x0F]);
    }
    return output;
}
} // namespace

TEST(Crypto, Sha1KnownVector)
{
    auto digest = Crypto::sha1("abc");
    EXPECT_EQ(digest.size(), 20u);
    EXPECT_EQ(hex(digest), "a9993e364706816aba3e25717850c26c9cd0d89d");
}

TEST(Crypto, Sha1EmptyInput)
{
    EXPECT_EQ(hex(Crypto::sha1("")), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
}

TEST(Crypto, Sha1BinarySafe)
{
    const char data[] = {'a', '\0', 'b'};
    auto digest = Crypto::sha1(data, sizeof(data));
    EXPECT_EQ(digest.size(), 20u);
    EXPECT_EQ(hex(digest), hex(Crypto::sha1(std::string(data, sizeof(data)))));
}

TEST(Crypto, Base64Encode)
{
    EXPECT_EQ(Crypto::b64encode("abc"), "YWJj");
    EXPECT_EQ(Crypto::b64encode("ab"), "YWI=");
    EXPECT_EQ(Crypto::b64encode("a"), "YQ==");
    EXPECT_EQ(Crypto::b64encode(""), "");
    EXPECT_EQ(Crypto::b64encode("abc", true), "YWJj\n");
}

TEST(Crypto, Base64Decode)
{
    EXPECT_EQ(Crypto::b64decode("YWJj"), "abc");
    EXPECT_EQ(Crypto::b64decode("YWI="), "ab");
    EXPECT_EQ(Crypto::b64decode("YWJj\n"), "abc");
    EXPECT_EQ(Crypto::b64decode(" YWJj "), "abc");
    EXPECT_EQ(Crypto::b64decode(""), "");
    EXPECT_EQ(Crypto::b64decode("not base64!"), "");
    EXPECT_EQ(Crypto::b64decode("====="), "");
}

TEST(Crypto, Base64RoundTripBinary)
{
    std::string data;
    for (int value = 0; value < 256; ++value)
    {
        data.push_back(static_cast<char>(value));
    }
    EXPECT_EQ(Crypto::b64decode(Crypto::b64encode(data)), data);
}

TEST(Crypto, WebSocketAcceptVector)
{
    const std::string key = "dGhlIHNhbXBsZSBub25jZQ==";
    EXPECT_EQ(Crypto::sha1Base64(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"),
              "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}
