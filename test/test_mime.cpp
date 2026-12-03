#include "MultipartParser.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

TEST(Multipart, ExtractsBoundaryFromContentType)
{
    std::string boundary;
    std::string error;

    ASSERT_TRUE(mime::extractBoundary("multipart/form-data; boundary=abc123", boundary, &error)) << error;
    EXPECT_EQ(boundary, "abc123");

    ASSERT_TRUE(mime::extractBoundary("Multipart/Mixed; charset=utf-8; boundary=\"a b;c\"", boundary, &error))
        << error;
    EXPECT_EQ(boundary, "a b;c");

    EXPECT_FALSE(mime::extractBoundary("application/json; boundary=abc", boundary, &error));
    EXPECT_FALSE(error.empty());

    EXPECT_FALSE(mime::extractBoundary("multipart/form-data", boundary, &error));
    EXPECT_FALSE(mime::extractBoundary("multipart/form-data; boundary=", boundary, &error));
    EXPECT_FALSE(mime::extractBoundary("multipart/form-data; boundary=a\r\nInjected: 1", boundary, &error));
    EXPECT_FALSE(mime::extractBoundary("multipart/form-data; boundary=\"" + std::string(71, 'x') + "\"", boundary,
                                       &error));
}

TEST(Multipart, ParsesSimpleParts)
{
    const std::string contentType = "multipart/form-data; boundary=frontier";
    const std::string body = "--frontier\r\n"
                             "Content-Disposition: form-data; name=\"field1\"\r\n"
                             "\r\n"
                             "value1\r\n"
                             "--frontier\r\n"
                             "Content-Disposition: form-data; name=\"file\"; filename=\"a.txt\"\r\n"
                             "Content-Type: text/plain\r\n"
                             "\r\n"
                             "hello\r\n"
                             "--frontier--\r\n";

    std::vector<mime::Part> parts;
    std::string error;
    ASSERT_TRUE(mime::parseMultipartContent(contentType, body, parts, &error)) << error;
    ASSERT_EQ(parts.size(), 2u);

    EXPECT_EQ(parts[0].name(), "field1");
    EXPECT_EQ(parts[0].filename(), "");
    EXPECT_EQ(parts[0].body, "value1");

    EXPECT_EQ(parts[1].name(), "file");
    EXPECT_EQ(parts[1].filename(), "a.txt");
    EXPECT_EQ(parts[1].contentType(), "text/plain");
    EXPECT_EQ(parts[1].body, "hello");
    EXPECT_EQ(parts[1].header("CONTENT-TYPE"), "text/plain");
    EXPECT_EQ(parts[1].header("missing"), "");
}

TEST(Multipart, IgnoresPreambleAndEpilogue)
{
    const std::string body = "preamble text\r\n"
                             "--b\r\n"
                             "\r\n"
                             "payload\r\n"
                             "--b--\r\n"
                             "epilogue text";

    std::vector<mime::Part> parts;
    ASSERT_TRUE(mime::parseMultipart(body, "b", parts));
    ASSERT_EQ(parts.size(), 1u);
    EXPECT_TRUE(parts[0].headers.empty());
    EXPECT_EQ(parts[0].body, "payload");
}

TEST(Multipart, PreservesBinaryBodies)
{
    std::string body = "--b\r\n"
                       "\r\n";
    body.append("a\0b\r\nc", 6);
    body.append("\r\n--b--");

    std::vector<mime::Part> parts;
    ASSERT_TRUE(mime::parseMultipart(body, "b", parts));
    ASSERT_EQ(parts.size(), 1u);
    ASSERT_EQ(parts[0].body.size(), 6u);
    EXPECT_EQ(parts[0].body[0], 'a');
    EXPECT_EQ(parts[0].body[1], '\0');
    EXPECT_EQ(parts[0].body[2], 'b');
    EXPECT_EQ(parts[0].body.substr(3), "\r\nc");
}

TEST(Multipart, IgnoresBoundaryLikeContent)
{
    const std::string body = "--b\r\n"
                             "\r\n"
                             "line1\r\n"
                             "--bX still content\r\n"
                             "--b--";

    std::vector<mime::Part> parts;
    ASSERT_TRUE(mime::parseMultipart(body, "b", parts));
    ASSERT_EQ(parts.size(), 1u);
    EXPECT_EQ(parts[0].body, "line1\r\n--bX still content");
}

TEST(Multipart, ToleratesLfOnlyLineEndings)
{
    const std::string body = "--b\n"
                             "X-Note: value\n"
                             "\n"
                             "hello\n"
                             "--b--";

    std::vector<mime::Part> parts;
    ASSERT_TRUE(mime::parseMultipart(body, "b", parts));
    ASSERT_EQ(parts.size(), 1u);
    EXPECT_EQ(parts[0].header("x-note"), "value");
    EXPECT_EQ(parts[0].body, "hello");
}

TEST(Multipart, AllowsEmptyPartBody)
{
    const std::string body = "--b\r\n"
                             "\r\n"
                             "--b--";

    std::vector<mime::Part> parts;
    ASSERT_TRUE(mime::parseMultipart(body, "b", parts));
    ASSERT_EQ(parts.size(), 1u);
    EXPECT_TRUE(parts[0].body.empty());
}

TEST(Multipart, UnfoldsHeaderContinuations)
{
    const std::string body = "--b\r\n"
                             "X-Long: one\r\n"
                             "\ttwo\r\n"
                             "\r\n"
                             "data\r\n"
                             "--b--";

    std::vector<mime::Part> parts;
    ASSERT_TRUE(mime::parseMultipart(body, "b", parts));
    ASSERT_EQ(parts.size(), 1u);
    EXPECT_EQ(parts[0].header("X-Long"), "one two");
}

TEST(Multipart, HandlesQuotedParameterEscapes)
{
    const std::string body = "--b\r\n"
                             "Content-Disposition: form-data; name=\"f\"; filename=\"a\\\"b\\\\c.txt\"\r\n"
                             "\r\n"
                             "x\r\n"
                             "--b--";

    std::vector<mime::Part> parts;
    ASSERT_TRUE(mime::parseMultipart(body, "b", parts));
    ASSERT_EQ(parts.size(), 1u);
    EXPECT_EQ(parts[0].filename(), "a\"b\\c.txt");
}

TEST(Multipart, RejectsMalformedBodies)
{
    std::vector<mime::Part> parts;
    std::string error;

    EXPECT_FALSE(mime::parseMultipart("no boundary here", "b", parts, &error));
    EXPECT_FALSE(error.empty());

    EXPECT_FALSE(mime::parseMultipart("--b\r\n\r\nbody", "b", parts, &error));
    EXPECT_FALSE(mime::parseMultipart("--b\r\nNoColonHeader\r\n\r\nbody\r\n--b--", "b", parts, &error));
    EXPECT_FALSE(mime::parseMultipart("--b\r\n continuation\r\n\r\nbody\r\n--b--", "b", parts, &error));
    EXPECT_FALSE(mime::parseMultipart("--b\r\n\r\nbody\r\n--bX\r\n", "b", parts, &error));
}

TEST(Multipart, EnforcesLimits)
{
    std::vector<mime::Part> parts;

    {
        mime::Limits limits;
        limits.maxParts = 1;
        const std::string body = "--b\r\n\r\none\r\n--b\r\n\r\ntwo\r\n--b--";
        EXPECT_FALSE(mime::parseMultipart(body, "b", parts, nullptr, limits));
    }

    {
        mime::Limits limits;
        limits.maxHeaderBytes = 4;
        const std::string body = "--b\r\nContent-Type: text/plain\r\n\r\nx\r\n--b--";
        EXPECT_FALSE(mime::parseMultipart(body, "b", parts, nullptr, limits));
    }

    {
        mime::Limits limits;
        limits.maxHeaderCount = 1;
        const std::string body = "--b\r\nA: 1\r\nB: 2\r\n\r\nx\r\n--b--";
        EXPECT_FALSE(mime::parseMultipart(body, "b", parts, nullptr, limits));
    }

    {
        mime::Limits limits;
        limits.maxPartBytes = 2;
        const std::string body = "--b\r\n\r\nhello\r\n--b--";
        EXPECT_FALSE(mime::parseMultipart(body, "b", parts, nullptr, limits));
    }
}
