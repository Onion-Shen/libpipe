#include "HTTPCommon.h"
#include "HTTPRecvMsgParser.h"
#include "HTTPReqMsgParser.h"
#include "HTTPRequest.h"
#include "HTTPResponse.h"
#include "ZlibWrapper.h"
#include "test_helpers.h"

#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

TEST(HTTPCommon, Helpers)
{
    EXPECT_TRUE(http::iequals("Content-Length", "content-length"));
    EXPECT_FALSE(http::iequals("abc", "abcd"));

    EXPECT_EQ(http::trim(" \t value \r\n"), "value");
    EXPECT_EQ(http::trim(""), "");

    std::map<std::string, std::string> headers{{"Content-Type", "text/plain"}, {"Connection", "keep-alive"}};
    ASSERT_NE(http::findHeader(headers, "content-type"), nullptr);
    EXPECT_EQ(*http::findHeader(headers, "CONTENT-TYPE"), "text/plain");
    EXPECT_EQ(http::findHeader(headers, "Missing"), nullptr);

    EXPECT_TRUE(http::containsToken("keep-alive, Upgrade", "upgrade"));
    EXPECT_TRUE(http::containsToken("close", "Close"));
    EXPECT_FALSE(http::containsToken("keep-alive", "upgrade"));
    EXPECT_TRUE(http::containsToken(" gzip , deflate ", "gzip"));

    EXPECT_TRUE(http::isValidHeaderText("plain value"));
    EXPECT_FALSE(http::isValidHeaderText("bad\r\nInjected: 1"));

    EXPECT_EQ(http::reasonPhrase(200), "OK");
    EXPECT_EQ(http::reasonPhrase(404), "Not Found");
    EXPECT_EQ(http::reasonPhrase(999), "Unknown");
}

TEST(HTTPCommon, ParsesCookieHeader)
{
    auto cookies = http::parseCookieHeader("session=abc123; theme=dark; empty= ; malformed; key=a=b");
    ASSERT_EQ(cookies.size(), 4u);
    EXPECT_EQ(cookies[0].name, "session");
    EXPECT_EQ(cookies[0].value, "abc123");
    EXPECT_EQ(cookies[1].name, "theme");
    EXPECT_EQ(cookies[1].value, "dark");
    EXPECT_EQ(cookies[2].name, "empty");
    EXPECT_EQ(cookies[2].value, "");
    EXPECT_EQ(cookies[3].name, "key");
    EXPECT_EQ(cookies[3].value, "a=b");

    EXPECT_TRUE(http::parseCookieHeader("").empty());
    EXPECT_TRUE(http::parseCookieHeader(" ; ; ").empty());
}

TEST(HTTPCommon, FormatsSetCookie)
{
    EXPECT_EQ(http::formatSetCookie("session", "abc", "Path=/; HttpOnly"), "session=abc; Path=/; HttpOnly");
    EXPECT_EQ(http::formatSetCookie("a", "1"), "a=1");
    EXPECT_EQ(http::formatSetCookie("a", "1", "  Path=/  "), "a=1; Path=/");

    EXPECT_EQ(http::formatSetCookie("", "1"), "");
    EXPECT_EQ(http::formatSetCookie("bad name", "1"), "");
    EXPECT_EQ(http::formatSetCookie("a", "x;y"), "");
    EXPECT_EQ(http::formatSetCookie("a", "1", "Path=/\r\nInjected: 1"), "");
}

TEST(HTTPRequest, SerializesRequest)
{
    HTTPRequest request;
    request.initParameter();
    request.setRequestLine("GET", "/index.html", "HTTP/1.1");
    request.addRequestHeader("Host", "example.com");

    EXPECT_EQ(request.toRequestMessage(), "GET /index.html HTTP/1.1\r\nHost: example.com\r\n\r\n");
}

TEST(HTTPRequest, AddsContentLengthForBodies)
{
    HTTPRequest request;
    request.setRequestLine("POST", "/submit", "HTTP/1.1");
    request.setBody("abc");
    auto message = request.toRequestMessage();
    EXPECT_NE(message.find("Content-Length: 3\r\n"), std::string::npos);
    EXPECT_TRUE(message.ends_with("\r\n\r\nabc"));
}

TEST(HTTPRequest, PostWithoutBodyGetsZeroContentLength)
{
    HTTPRequest request;
    request.setRequestLine("POST", "/", "HTTP/1.1");
    EXPECT_NE(request.toRequestMessage().find("Content-Length: 0\r\n"), std::string::npos);
}

TEST(HTTPRequest, DoesNotDuplicateContentLength)
{
    HTTPRequest request;
    request.setRequestLine("POST", "/", "HTTP/1.1");
    request.addRequestHeader("Content-Length", "12");
    request.setBody("abc");
    auto message = request.toRequestMessage();
    EXPECT_EQ(message.find("Content-Length"), message.rfind("Content-Length"));
    EXPECT_NE(message.find("Content-Length: 12\r\n"), std::string::npos);
}

TEST(HTTPRequest, IgnoresHeaderInjection)
{
    HTTPRequest request;
    request.initParameter();
    request.addRequestHeader("X-Test", "ok\r\nInjected: yes");
    EXPECT_FALSE(request.hasHeader("X-Test"));
    EXPECT_TRUE(request.header.empty());
}

TEST(HTTPResponse, SerializesResponse)
{
    HTTPResponse response;
    response.initParameter();
    response.setBody("hello");

    EXPECT_EQ(response.toResponseMessage(), "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello");
}

TEST(HTTPResponse, CustomReasonAndHeaders)
{
    HTTPResponse response;
    response.setResponseLine("HTTP/1.0", 201, "Made");
    response.addResponseHead("X-A", "1");
    response.setBody("x");

    auto message = response.toResponseMessage();
    EXPECT_TRUE(message.starts_with("HTTP/1.0 201 Made\r\n"));
    EXPECT_NE(message.find("X-A: 1\r\n"), std::string::npos);
    EXPECT_NE(message.find("Content-Length: 1\r\n"), std::string::npos);
}

TEST(HTTPResponse, NoBodyStatuses)
{
    HTTPResponse response;
    response.initParameter();
    response.setResponseLine("HTTP/1.1", 204);
    response.setBody("ignored");

    auto message = response.toResponseMessage();
    EXPECT_EQ(message, "HTTP/1.1 204 No Content\r\n\r\n");
}

TEST(HTTPResponse, HeadSuppressesBodyButKeepsLength)
{
    HTTPResponse response;
    response.initParameter();
    response.setBody("abcdef");

    auto message = response.toResponseMessage(true);
    EXPECT_NE(message.find("Content-Length: 6\r\n"), std::string::npos);
    EXPECT_TRUE(message.ends_with("\r\n\r\n"));
}

TEST(HTTPReqParser, ParsesCompleteRequest)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("GET /path?q=1 HTTP/1.1\r\nHost: example.com\r\nX-Test:  a  \r\n\r\n"));

    EXPECT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    EXPECT_EQ(parser.method, "GET");
    EXPECT_EQ(parser.path, "/path?q=1");
    EXPECT_EQ(parser.version, "HTTP/1.1");
    EXPECT_EQ(parser.header.at("Host"), "example.com");
    EXPECT_EQ(parser.header.at("X-Test"), "a");
}

TEST(HTTPReqParser, ParsesIncrementally)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("GET / HTTP/1.1\r\nHost: exa"));
    EXPECT_EQ(parser.parse(), HTTPReqMsgParser::Status::Incomplete);

    parser.addToCache(std::string_view("mple.com\r\n\r\n"));
    EXPECT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    EXPECT_EQ(parser.header.at("Host"), "example.com");
}

TEST(HTTPReqParser, AcceptsLfOnlyLineEndings)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("GET / HTTP/1.1\nHost: example.com\n\n"));
    EXPECT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    EXPECT_EQ(parser.header.at("Host"), "example.com");
}

TEST(HTTPReqParser, ConsumesBodyIntoRequest)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("POST /echo HTTP/1.1\r\nContent-Length: 5\r\n\r\nhello"));
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);

    HTTPRequest request;
    parser.msg2req(request);
    EXPECT_EQ(request.method, "POST");
    EXPECT_EQ(request.body, "hello");
}

TEST(HTTPReqParser, DecodesChunkedRequestBody)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("POST /echo HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"
                                       "4\r\nWiki\r\n5\r\npedia\r\n0\r\n\r\n"));
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    EXPECT_EQ(parser.header.at("Transfer-Encoding"), "chunked");

    HTTPRequest request;
    parser.msg2req(request);
    EXPECT_EQ(request.body, "Wikipedia");
}

TEST(HTTPReqParser, DecodesChunkedRequestBodyIncrementally)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nWi"));
    EXPECT_EQ(parser.parse(), HTTPReqMsgParser::Status::Incomplete);

    parser.addToCache(std::string_view("ki\r\n0\r\n\r\n"));
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);

    HTTPRequest request;
    parser.msg2req(request);
    EXPECT_EQ(request.body, "Wiki");
}

TEST(HTTPReqParser, DecodesChunkedExtensionsAndTrailers)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"
                                       "3;name=value\r\nabc\r\n0\r\nX-Trailer: 1\r\n\r\n"));
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);

    HTTPRequest request;
    parser.msg2req(request);
    EXPECT_EQ(request.body, "abc");
}

TEST(HTTPReqParser, HandlesPipelinedRequestAfterChunked)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("POST /first HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n\r\n"
                                       "GET /second HTTP/1.1\r\n\r\n"));

    HTTPRequest first;
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    parser.msg2req(first);
    EXPECT_EQ(first.body, "ok");

    HTTPRequest second;
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    parser.msg2req(second);
    EXPECT_EQ(second.path, "/second");
}

TEST(HTTPReqParser, TakeRemainingAfterChunked)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nx\r\n0\r\n\r\nNEXT"));
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    EXPECT_EQ(parser.takeRemaining(), "NEXT");
}

TEST(HTTPReqParser, RejectsContentLengthWithChunked)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view(
        "POST / HTTP/1.1\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n"));
    EXPECT_EQ(parser.parse(), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parser.errorStatus(), 400);
}

TEST(HTTPReqParser, RejectsInvalidChunkFraming)
{
    auto parseError = [](std::string_view text) {
        HTTPReqMsgParser parser;
        parser.addToCache(text);
        auto status = parser.parse();
        return std::make_pair(status, parser.errorStatus());
    };

    auto invalidSize = parseError("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\nZZ\r\n");
    EXPECT_EQ(invalidSize.first, HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(invalidSize.second, 400);

    auto missingTerminator =
        parseError("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nxY\r\n0\r\n\r\n");
    EXPECT_EQ(missingTerminator.first, HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(missingTerminator.second, 400);
}

TEST(HTTPReqParser, EnforcesChunkedBodyLimit)
{
    HTTPReqMsgParser parser;
    parser.setLimits(1024, 4);
    parser.addToCache(std::string_view("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n5\r\n"));
    EXPECT_EQ(parser.parse(), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parser.errorStatus(), 413);
}

TEST(HTTPReqParser, MergesDuplicateHeaders)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("GET / HTTP/1.1\r\nX-Test: 1\r\nX-Test: 2\r\n\r\n"));
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    EXPECT_EQ(parser.header.at("X-Test"), "1, 2");
}

TEST(HTTPReqParser, HandlesPipelinedRequests)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view(
        "GET /first HTTP/1.1\r\n\r\nGET /second HTTP/1.1\r\nContent-Length: 2\r\n\r\nok"));

    HTTPRequest first;
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    parser.msg2req(first);
    EXPECT_EQ(first.path, "/first");

    HTTPRequest second;
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    parser.msg2req(second);
    EXPECT_EQ(second.path, "/second");
    EXPECT_EQ(second.body, "ok");

    EXPECT_EQ(parser.parse(), HTTPReqMsgParser::Status::Incomplete);
}

TEST(HTTPReqParser, KeepsPipelinedBytesAfterBodylessRequest)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("GET /a HTTP/1.1\r\n\r\nGET /b HTTP/1.1\r\n\r\n"));

    HTTPRequest first;
    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    parser.msg2req(first);

    ASSERT_EQ(parser.parse(), HTTPReqMsgParser::Status::Complete);
    EXPECT_EQ(parser.path, "/b");
}

TEST(HTTPReqParser, ReportsErrors)
{
    auto parse = [](std::string_view text) {
        HTTPReqMsgParser parser;
        parser.addToCache(text);
        return parser.parse();
    };

    EXPECT_EQ(parse("GET /\r\n\r\n"), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parse("GET / HTTP/1.1 extra\r\n\r\n"), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parse("GET / FTP/1.1\r\n\r\n"), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parse("GET / HTTP/1.1\r\nBadHeader\r\n\r\n"), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parse("GET / HTTP/1.1\r\nBad Name: x\r\n\r\n"), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parse("GET / HTTP/1.1\r\nContent-Length: -1\r\n\r\n"), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parse("GET / HTTP/1.1\r\nContent-Length: abc\r\n\r\n"), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parse("POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 1\r\n\r\n"), 
              HTTPReqMsgParser::Status::Error);
}

TEST(HTTPReqParser, ReportsErrorStatusAndMessage)
{
    HTTPReqMsgParser parser;
    parser.addToCache(std::string_view("GET / HTTP/1.1\r\nTransfer-Encoding: gzip\r\n\r\n"));
    EXPECT_EQ(parser.parse(), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(parser.errorStatus(), 501);
    EXPECT_FALSE(parser.errorMessage().empty());
}

TEST(HTTPReqParser, EnforcesLimits)
{
    HTTPReqMsgParser headerLimited;
    headerLimited.setLimits(16, 1024);
    headerLimited.addToCache(std::string_view("GET / HTTP/1.1\r\nLong: aaaaaaaaaaaa\r\n\r\n"));
    EXPECT_EQ(headerLimited.parse(), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(headerLimited.errorStatus(), 431);

    HTTPReqMsgParser bodyLimited;
    bodyLimited.setLimits(1024, 4);
    bodyLimited.addToCache(std::string_view("POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\n"));
    EXPECT_EQ(bodyLimited.parse(), HTTPReqMsgParser::Status::Error);
    EXPECT_EQ(bodyLimited.errorStatus(), 413);
}

TEST(HTTPRecvParser, ParsesContentLengthResponse)
{
    HTTPRecvMsgParser parser;
    parser.addToCache(std::string_view("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhel"));

    EXPECT_FALSE(parser.is_parse_msg());
    parser.addToCache(std::string_view("lo"));
    ASSERT_TRUE(parser.is_parse_msg());

    auto response = parser.msg2res();
    ASSERT_NE(response, nullptr);
    EXPECT_EQ(response->version, "HTTP/1.1");
    EXPECT_EQ(response->statusCode, 200);
    EXPECT_EQ(response->reason, "OK");
    EXPECT_EQ(response->body, "hello");
    ASSERT_NE(response->headerValue("Content-Length"), nullptr);
    EXPECT_EQ(*response->headerValue("Content-Length"), "5");
}

TEST(HTTPRecvParser, DecodesChunkedBody)
{
    HTTPRecvMsgParser parser;
    parser.addToCache(
        std::string_view("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nWiki\r\n5\r\npedia\r\n0\r\n\r\n"));

    ASSERT_TRUE(parser.is_parse_msg());
    auto response = parser.msg2res();
    ASSERT_NE(response, nullptr);
    EXPECT_EQ(response->body, "Wikipedia");
}

TEST(HTTPRecvParser, DecodesChunkedWithExtensionsAndTrailers)
{
    HTTPRecvMsgParser parser;
    parser.addToCache(std::string_view("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                                       "3;name=value\r\nabc\r\n0\r\nX-Trailer: 1\r\n\r\n"));

    ASSERT_TRUE(parser.is_parse_msg());
    auto response = parser.msg2res();
    ASSERT_NE(response, nullptr);
    EXPECT_EQ(response->body, "abc");
}

TEST(HTTPRecvParser, RequiresEofForDelimitedBody)
{
    HTTPRecvMsgParser parser;
    parser.addToCache(std::string_view("HTTP/1.1 200 OK\r\n\r\nbody-until-eof"));
    EXPECT_FALSE(parser.is_parse_msg());

    parser.markEof();
    ASSERT_TRUE(parser.is_parse_msg());
    auto response = parser.msg2res();
    ASSERT_NE(response, nullptr);
    EXPECT_EQ(response->body, "body-until-eof");
}

TEST(HTTPRecvParser, HeadAndNoContentCompleteWithoutBody)
{
    HTTPRecvMsgParser headParser;
    headParser.method = "HEAD";
    headParser.addToCache(std::string_view("HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n"));
    ASSERT_TRUE(headParser.is_parse_msg());
    auto headResponse = headParser.msg2res();
    ASSERT_NE(headResponse, nullptr);
    EXPECT_EQ(headResponse->body, "");

    HTTPRecvMsgParser noContentParser;
    noContentParser.addToCache(std::string_view("HTTP/1.1 204 No Content\r\n\r\n"));
    ASSERT_TRUE(noContentParser.is_parse_msg());
    EXPECT_EQ(noContentParser.msg2res()->body, "");
}

TEST(HTTPRecvParser, DecompressesGzipBody)
{
    const std::string plain = "compressed response body";
    auto compressed = Zlib::gzip_compress(plain.data(), plain.size());
    ASSERT_FALSE(compressed.empty());

    std::string message = "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: ";
    message += std::to_string(compressed.size());
    message += "\r\n\r\n";
    message.append(reinterpret_cast<const char *>(compressed.data()), compressed.size());

    HTTPRecvMsgParser parser;
    parser.addToCache(message);
    ASSERT_TRUE(parser.is_parse_msg());
    auto response = parser.msg2res();
    ASSERT_NE(response, nullptr);
    EXPECT_EQ(response->body, plain);
}

TEST(HTTPRecvParser, ReportsMalformedResponses)
{
    auto parse = [](std::string_view text) {
        HTTPRecvMsgParser parser;
        parser.addToCache(text);
        parser.is_parse_msg();
        return parser.hasError();
    };

    EXPECT_TRUE(parse("BAD\r\n\r\n"));
    EXPECT_TRUE(parse("HTTP/1.1 abc OK\r\n\r\n"));
    EXPECT_TRUE(parse("HTTP/1.1 200 OK\r\nBadHeader\r\n\r\n"));
    EXPECT_TRUE(parse("HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n"));
    EXPECT_TRUE(parse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nZZ\r\n"));
}

TEST(HTTPRecvParser, EnforcesLimits)
{
    HTTPRecvMsgParser headerLimited;
    headerLimited.setLimits(16, 1024);
    headerLimited.addToCache(std::string_view("HTTP/1.1 200 OK\r\nLong: aaaaaaaaaaaa\r\n\r\n"));
    headerLimited.is_parse_msg();
    EXPECT_TRUE(headerLimited.hasError());

    HTTPRecvMsgParser bodyLimited;
    bodyLimited.setLimits(1024, 4);
    bodyLimited.addToCache(std::string_view("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n"));
    bodyLimited.is_parse_msg();
    EXPECT_TRUE(bodyLimited.hasError());
}

TEST(Zlib, GzipRoundTrip)
{
    std::string data = "hello gzip";
    data.push_back('\0');
    data += "binary tail";

    auto compressed = Zlib::gzip_compress(data.data(), data.size());
    ASSERT_FALSE(compressed.empty());
    auto restored = Zlib::gzip_decompress(compressed.data(), compressed.size());
    EXPECT_EQ(std::string(reinterpret_cast<const char *>(restored.data()), restored.size()), data);
}

TEST(Zlib, ZlibRoundTrip)
{
    std::string data(10000, 'x');
    auto compressed = Zlib::zlib_compress(data.data(), data.size());
    ASSERT_FALSE(compressed.empty());
    auto restored = Zlib::zlib_uncompress(compressed.data(), compressed.size());
    EXPECT_EQ(restored.size(), data.size());
}

TEST(Zlib, RejectsCorruptAndTruncatedInput)
{
    std::string garbage = "not a deflate stream";
    EXPECT_THROW(Zlib::gzip_decompress(garbage.data(), garbage.size()), std::exception);

    auto compressed = Zlib::gzip_compress("abcdef", 6);
    ASSERT_GT(compressed.size(), 4u);
    EXPECT_THROW(Zlib::gzip_decompress(compressed.data(), compressed.size() - 4), std::exception);
}

TEST(Zlib, EnforcesOutputLimit)
{
    std::string data(4096, 'a');
    auto compressed = Zlib::gzip_compress(data.data(), data.size());
    EXPECT_THROW(Zlib::gzip_decompress(compressed.data(), compressed.size(), 16), std::exception);
}

TEST(Zlib, FixedBufferHelpers)
{
    const std::string plain = "fixed buffer payload";
    std::vector<Bytef> compressed(plain.size() * 2 + 64);
    uLong compressedSize = static_cast<uLong>(compressed.size());
    ASSERT_EQ(Zlib::gzlib_compress(reinterpret_cast<Bytef *>(const_cast<char *>(plain.data())), plain.size(),
                                  compressed.data(), &compressedSize),
              0);

    std::vector<Bytef> restored(plain.size() + 1);
    uLong restoredSize = static_cast<uLong>(restored.size());
    ASSERT_EQ(Zlib::gzlib_uncompress(compressed.data(), compressedSize, restored.data(), &restoredSize), 0);
    EXPECT_EQ(std::string(reinterpret_cast<char *>(restored.data()), restoredSize), plain);

    uLong tooSmall = 2;
    EXPECT_EQ(Zlib::gzlib_compress(reinterpret_cast<Bytef *>(const_cast<char *>(plain.data())), plain.size(),
                                  compressed.data(), &tooSmall),
              -1);
}
