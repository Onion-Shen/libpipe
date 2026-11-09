#include "Strings.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

TEST(Strings, SplitBasic)
{
    auto parts = Strings::split("a,b,c", ",");
    ASSERT_EQ(parts.size(), 3u);
    EXPECT_EQ(parts[0], "a");
    EXPECT_EQ(parts[1], "b");
    EXPECT_EQ(parts[2], "c");
}

TEST(Strings, SplitKeepsEmptyFields)
{
    auto parts = Strings::split("a,,c,", ",");
    ASSERT_EQ(parts.size(), 4u);
    EXPECT_EQ(parts[1], "");
    EXPECT_EQ(parts[3], "");
}

TEST(Strings, SplitMultiCharacterDelimiter)
{
    auto parts = Strings::split("one::two::three", "::");
    ASSERT_EQ(parts.size(), 3u);
    EXPECT_EQ(parts[0], "one");
    EXPECT_EQ(parts[2], "three");
}

TEST(Strings, SplitEmptySource)
{
    EXPECT_TRUE(Strings::split("", ",").empty());
}

TEST(Strings, SplitEmptyDelimiterReturnsWhole)
{
    auto parts = Strings::split("abc", "");
    ASSERT_EQ(parts.size(), 1u);
    EXPECT_EQ(parts[0], "abc");
}

TEST(Strings, JoinStrings)
{
    std::vector<std::string> parts{"a", "b", "c"};
    EXPECT_EQ(Strings::join(parts, "-"), "a-b-c");
    EXPECT_EQ(Strings::join(std::vector<std::string>{}, "-"), "");
}

TEST(Strings, JoinStringViews)
{
    std::vector<std::string_view> parts{"x", "y"};
    EXPECT_EQ(Strings::join(parts, ", "), "x, y");
}

TEST(Strings, CaseConversion)
{
    EXPECT_EQ(Strings::toLowerCase("HeLLo 123"), "hello 123");
    EXPECT_EQ(Strings::toUpperCase("HeLLo 123"), "HELLO 123");
    EXPECT_EQ(Strings::toLowerCase("\xC3\x89"), "\xC3\x89"); // byte-wise ASCII conversion
}

TEST(Strings, PrefixSuffix)
{
    EXPECT_TRUE(Strings::isPrefix("hello", "he"));
    EXPECT_TRUE(Strings::isPrefix("hello", ""));
    EXPECT_FALSE(Strings::isPrefix("he", "hello"));
    EXPECT_TRUE(Strings::isSuffix("hello", "lo"));
    EXPECT_FALSE(Strings::isSuffix("hello", "he"));
}

TEST(Strings, Trim)
{
    EXPECT_EQ(Strings::trimLeft("   abc"), "abc");
    EXPECT_EQ(Strings::trimRight("abc   "), "abc");
    EXPECT_EQ(Strings::trimLeft("...abc", '.'), "abc");
    EXPECT_EQ(Strings::trimRight("abc...", '.'), "abc");
    EXPECT_EQ(Strings::trimLeft(""), "");
    EXPECT_EQ(Strings::trimRight(""), "");
}
