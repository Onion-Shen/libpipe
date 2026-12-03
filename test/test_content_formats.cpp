#include "Csv.h"
#include "FormUrlEncoded.h"
#include "MediaType.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

TEST(MediaType, ParsesTypeSubtypeAndParameters)
{
    mime::MediaType media;
    std::string error;
    ASSERT_TRUE(mime::parseMediaType(" Text/HTML ; Charset=UTF-8; boundary=\"a b\" ", media, &error)) << error;
    EXPECT_EQ(media.type, "text");
    EXPECT_EQ(media.subtype, "html");
    EXPECT_EQ(media.parameter("charset"), "UTF-8");
    EXPECT_EQ(media.parameter("BOUNDARY"), "a b");
    EXPECT_TRUE(media.parameter("missing").empty());
}

TEST(MediaType, LastDuplicateParameterWins)
{
    mime::MediaType media;
    ASSERT_TRUE(mime::parseMediaType("text/plain; charset=ascii; charset=utf-8", media));
    EXPECT_EQ(media.parameters.size(), 1u);
    EXPECT_EQ(media.parameter("charset"), "utf-8");
}

TEST(MediaType, QuotedEscapes)
{
    mime::MediaType media;
    ASSERT_TRUE(mime::parseMediaType("application/json; note=\"a\\\"b\\\\c\"", media));
    EXPECT_EQ(media.parameter("note"), "a\"b\\c");
}

TEST(MediaType, RejectsMalformedValues)
{
    mime::MediaType media;
    std::string error;

    EXPECT_FALSE(mime::parseMediaType("text", media, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(mime::parseMediaType("text/", media, &error));
    EXPECT_FALSE(mime::parseMediaType("text/plain; charset", media, &error));
    EXPECT_FALSE(mime::parseMediaType("text/plain; charset=\"abc", media, &error));
    EXPECT_FALSE(mime::parseMediaType("text/plain garbage", media, &error));
    EXPECT_FALSE(mime::parseMediaType("text/plain; a=b; ", media, &error));
}

TEST(MediaType, EnforcesLimits)
{
    mime::MediaType media;
    mime::MediaTypeLimits limits;
    limits.maxParameters = 1;

    EXPECT_FALSE(mime::parseMediaType("text/plain; a=1; b=2", media, nullptr, limits));

    limits = mime::MediaTypeLimits{};
    limits.maxLength = 8;
    EXPECT_FALSE(mime::parseMediaType("text/plain", media, nullptr, limits));
}

TEST(MediaType, FormatsAndRoundTrips)
{
    mime::MediaType media;
    media.type = "text";
    media.subtype = "plain";
    media.parameters.emplace_back("charset", "utf-8");
    media.parameters.emplace_back("name", "a b;c");

    auto text = mime::formatMediaType(media);
    EXPECT_EQ(text, "text/plain; charset=utf-8; name=\"a b;c\"");

    mime::MediaType reparsed;
    ASSERT_TRUE(mime::parseMediaType(text, reparsed));
    EXPECT_EQ(reparsed.parameter("name"), "a b;c");
}

TEST(FormUrlEncoded, DecodesPercentAndPlus)
{
    std::string out;
    std::string error;
    ASSERT_TRUE(wwwform::percentDecode("a+b%20c%2Fd", out, &error)) << error;
    EXPECT_EQ(out, "a b c/d");
}

TEST(FormUrlEncoded, RejectsMalformedEscapes)
{
    std::string out;
    std::string error;
    EXPECT_FALSE(wwwform::percentDecode("abc%2", out, &error));
    EXPECT_FALSE(wwwform::percentDecode("abc%zz", out, &error));
}


TEST(FormUrlEncoded, ParsesFields)
{
    std::vector<wwwform::Field> fields;
    std::string error;
    ASSERT_TRUE(wwwform::parse("name=Alice&city=New+York&empty=&flag", fields, &error)) << error;
    ASSERT_EQ(fields.size(), 4u);
    EXPECT_EQ(fields[0].name, "name");
    EXPECT_EQ(fields[0].value, "Alice");
    EXPECT_EQ(fields[1].value, "New York");
    EXPECT_EQ(fields[2].name, "empty");
    EXPECT_TRUE(fields[2].value.empty());
    EXPECT_EQ(fields[3].name, "flag");
    EXPECT_TRUE(fields[3].value.empty());
}

TEST(FormUrlEncoded, EmptyAndBlankPairs)
{
    std::vector<wwwform::Field> fields;
    ASSERT_TRUE(wwwform::parse("", fields));
    EXPECT_TRUE(fields.empty());

    ASSERT_TRUE(wwwform::parse("&&a=1&&", fields));
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].value, "1");
}

TEST(FormUrlEncoded, EnforcesLimits)
{
    std::vector<wwwform::Field> fields;
    wwwform::Limits limits;
    limits.maxPairs = 1;
    EXPECT_FALSE(wwwform::parse("a=1&b=2", fields, nullptr, limits));

    limits = wwwform::Limits{};
    limits.maxValueBytes = 3;
    EXPECT_FALSE(wwwform::parse("a=abcd", fields, nullptr, limits));
}

TEST(FormUrlEncoded, EncodesAndRoundTrips)
{
    std::vector<wwwform::Field> fields{{"name", "Alice Smith"}, {"sym", "a&b=c"}, {"empty", ""}};
    auto body = wwwform::encode(fields);
    EXPECT_EQ(body, "name=Alice+Smith&sym=a%26b%3Dc&empty=");

    std::vector<wwwform::Field> reparsed;
    ASSERT_TRUE(wwwform::parse(body, reparsed));
    ASSERT_EQ(reparsed.size(), fields.size());
    EXPECT_EQ(reparsed[1].value, "a&b=c");
}

TEST(Csv, ParsesQuotedFieldsAndNewlines)
{
    std::vector<std::vector<std::string>> rows;
    std::string error;
    ASSERT_TRUE(csv::parse("a,b,c\r\n\"x,y\",\"he said \"\"hi\"\"\",\"line\nbreak\"\r\n1,2,3\n", rows,
                           &error))
        << error;
    ASSERT_EQ(rows.size(), 3u);
    EXPECT_EQ(rows[0], (std::vector<std::string>{"a", "b", "c"}));
    EXPECT_EQ(rows[1], (std::vector<std::string>{"x,y", "he said \"hi\"", "line\nbreak"}));
    EXPECT_EQ(rows[2], (std::vector<std::string>{"1", "2", "3"}));
}

TEST(Csv, HandlesBomBlankLinesAndTrailingComma)
{
    std::vector<std::vector<std::string>> rows;
    ASSERT_TRUE(csv::parse("\xef\xbb\xbf" "a,b\n\n\nc,\n", rows));
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0], (std::vector<std::string>{"a", "b"}));
    EXPECT_EQ(rows[1], (std::vector<std::string>{"c", ""}));
}

TEST(Csv, RejectsMalformedInput)
{
    std::vector<std::vector<std::string>> rows;
    std::string error;
    EXPECT_FALSE(csv::parse("a,\"unterminated", rows, &error));
    EXPECT_FALSE(csv::parse("a,\"b\"c", rows, &error));
    EXPECT_FALSE(csv::parse("a,b\"c", rows, &error));
}

TEST(Csv, EnforcesLimits)
{
    std::vector<std::vector<std::string>> rows;
    csv::Limits limits;
    limits.maxColumns = 2;
    EXPECT_FALSE(csv::parse("a,b,c", rows, nullptr, limits));

    limits = csv::Limits{};
    limits.maxFieldBytes = 2;
    EXPECT_FALSE(csv::parse("abc", rows, nullptr, limits));
}

TEST(Csv, FormatsAndRoundTrips)
{
    std::vector<std::vector<std::string>> rows{{"a", "b,c"}, {"say \"hi\"", "line\nbreak"}, {"", "x"}};
    auto text = csv::format(rows);
    EXPECT_EQ(text, "a,\"b,c\"\r\n\"say \"\"hi\"\"\",\"line\nbreak\"\r\n,x");

    std::vector<std::vector<std::string>> reparsed;
    ASSERT_TRUE(csv::parse(text, reparsed));
    EXPECT_EQ(reparsed, rows);
}

TEST(MediaType, HandlesEmptyQuotedValuesAndWhitespace)
{
    mime::MediaType media;
    ASSERT_TRUE(mime::parseMediaType("  text/plain ;  charset = \"\"  ", media));
    ASSERT_EQ(media.parameters.size(), 1u);
    EXPECT_EQ(media.parameters[0].first, "charset");
    EXPECT_EQ(media.parameters[0].second, "");
    EXPECT_EQ(mime::formatMediaType(media), "text/plain; charset=\"\"");
}

TEST(MediaType, RejectsEmptyPartsAndControlCharacters)
{
    mime::MediaType media;
    std::string error;

    EXPECT_FALSE(mime::parseMediaType("/plain", media, &error));
    EXPECT_FALSE(mime::parseMediaType("text/", media, &error));
    EXPECT_FALSE(mime::parseMediaType("text/plain; =x", media, &error));
    EXPECT_FALSE(mime::parseMediaType("text/plain; a=\"x\ny\"", media, &error));
    EXPECT_FALSE(mime::parseMediaType("text/plain; a=\"x", media, &error));
}

TEST(MediaType, EnforcesTokenLimit)
{
    mime::MediaType media;
    mime::MediaTypeLimits limits;
    limits.maxTokenBytes = 3;
    EXPECT_TRUE(mime::parseMediaType("abc/def", media, nullptr, limits));
    EXPECT_FALSE(mime::parseMediaType("abcd/def", media, nullptr, limits));
}

TEST(FormUrlEncoded, DecodesUtf8BytesAndEncodesReservedCharacters)
{
    std::string out;
    std::string error;
    ASSERT_TRUE(wwwform::percentDecode("%E4%B8%AD%E6%96%87", out, &error)) << error;
    EXPECT_EQ(out, "\xe4\xb8\xad\xe6\x96\x87");

    wwwform::percentEncode("a b~", out, false);
    EXPECT_EQ(out, "a%20b%7E");

    wwwform::percentEncode("a b", out, true);
    EXPECT_EQ(out, "a+b");
}

TEST(FormUrlEncoded, EnforcesDecodedSizeLimit)
{
    std::string out;
    std::string error;
    EXPECT_FALSE(wwwform::percentDecode("abcd", out, &error, 3));
    EXPECT_TRUE(wwwform::percentDecode("abc", out, &error, 3));
    EXPECT_EQ(out, "abc");
}

TEST(FormUrlEncoded, PreservesEmptyNamesAndDuplicates)
{
    std::vector<wwwform::Field> fields;
    ASSERT_TRUE(wwwform::parse("=v&a=1&a=2", fields));
    ASSERT_EQ(fields.size(), 3u);
    EXPECT_TRUE(fields[0].name.empty());
    EXPECT_EQ(fields[0].value, "v");
    EXPECT_EQ(fields[1].name, "a");
    EXPECT_EQ(fields[1].value, "1");
    EXPECT_EQ(fields[2].value, "2");
}

TEST(FormUrlEncoded, EnforcesBodyAndNameLimits)
{
    std::vector<wwwform::Field> fields;
    wwwform::Limits limits;
    limits.maxBodyBytes = 3;
    EXPECT_FALSE(wwwform::parse("a=12", fields, nullptr, limits));

    limits = wwwform::Limits{};
    limits.maxNameBytes = 1;
    EXPECT_FALSE(wwwform::parse("ab=1", fields, nullptr, limits));
}

TEST(Csv, HandlesEmptyDocumentAndLoneCarriageReturns)
{
    std::vector<std::vector<std::string>> rows;
    ASSERT_TRUE(csv::parse("", rows));
    EXPECT_TRUE(rows.empty());

    ASSERT_TRUE(csv::parse("a,b\rc,d\r", rows));
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[1], (std::vector<std::string>{"c", "d"}));
}

TEST(Csv, QuotedFieldsMayContainCrLf)
{
    std::vector<std::vector<std::string>> rows;
    ASSERT_TRUE(csv::parse("\"a\r\nb\",c\r\n", rows));
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0][0], "a\r\nb");
    EXPECT_EQ(rows[0][1], "c");

    std::vector<std::vector<std::string>> reparsed;
    ASSERT_TRUE(csv::parse(csv::format(rows), reparsed));
    EXPECT_EQ(reparsed, rows);
}

TEST(Csv, EnforcesRowColumnTextAndFieldLimits)
{
    std::vector<std::vector<std::string>> rows;

    csv::Limits limits;
    limits.maxRows = 1;
    EXPECT_FALSE(csv::parse("a\nb\n", rows, nullptr, limits));

    limits = csv::Limits{};
    limits.maxTextBytes = 3;
    EXPECT_FALSE(csv::parse("a,b\n", rows, nullptr, limits));

    limits = csv::Limits{};
    limits.maxColumns = 1;
    EXPECT_FALSE(csv::parse("a,b", rows, nullptr, limits));

    limits = csv::Limits{};
    limits.maxFieldBytes = 2;
    EXPECT_FALSE(csv::parse("\"abc\"", rows, nullptr, limits));
}

TEST(Csv, FormatsRaggedRowsWithoutPadding)
{
    std::vector<std::vector<std::string>> rows{{"a"}, {"b", "c", "d"}};
    EXPECT_EQ(csv::format(rows), "a\r\nb,c,d");
}
