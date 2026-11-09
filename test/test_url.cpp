#include "URL.h"

#include <gtest/gtest.h>

#include <stdexcept>

TEST(URL, ParsesSimpleHTTP)
{
    URL url("http://example.com/path/to?x=1&y=two#frag");
    EXPECT_EQ(url.scheme, "http");
    EXPECT_EQ(url.host, "example.com");
    EXPECT_EQ(url.portNumber, 80);
    EXPECT_EQ(url.path, "/path/to");
    EXPECT_EQ(url.query, "x=1&y=two");
    EXPECT_EQ(url.requestTarget(), "/path/to?x=1&y=two");
    EXPECT_EQ(url.hostHeader(), "example.com");
    EXPECT_FALSE(url.isHTTPS());
}

TEST(URL, ParsesHTTPSAndExplicitPort)
{
    URL url("HTTPS://Example.COM:8443");
    EXPECT_EQ(url.scheme, "https");
    EXPECT_EQ(url.host, "Example.COM");
    EXPECT_EQ(url.portNumber, 8443);
    EXPECT_EQ(url.path, "/");
    EXPECT_EQ(url.requestTarget(), "/");
    EXPECT_EQ(url.hostHeader(), "Example.COM:8443");
    EXPECT_TRUE(url.isHTTPS());
}

TEST(URL, OmitsDefaultHTTPSPort)
{
    URL url("https://example.com:443/a");
    EXPECT_EQ(url.portNumber, 443);
    EXPECT_EQ(url.hostHeader(), "example.com");
}

TEST(URL, ParsesIPv6Host)
{
    URL url("http://[::1]:8080/hello");
    EXPECT_EQ(url.host, "::1");
    EXPECT_EQ(url.portNumber, 8080);
    EXPECT_EQ(url.path, "/hello");
    EXPECT_EQ(url.hostHeader(), "[::1]:8080");
}

TEST(URL, ParsesIPv6DefaultPort)
{
    URL url("http://[2001:db8::1]/");
    EXPECT_EQ(url.host, "2001:db8::1");
    EXPECT_EQ(url.portNumber, 80);
    EXPECT_EQ(url.hostHeader(), "[2001:db8::1]");
}

TEST(URL, StripsUserInfo)
{
    URL url("http://user:pass@example.com:81/x");
    EXPECT_EQ(url.host, "example.com");
    EXPECT_EQ(url.portNumber, 81);
}

TEST(URL, QueryDictionaryAndDecoding)
{
    URL url("http://example.com/search?q=hello+world&lang=zh%2DCN&empty=");
    auto query = url.queryDic();
    EXPECT_EQ(query["q"], "hello world");
    EXPECT_EQ(query["lang"], "zh-CN");
    EXPECT_EQ(query["empty"], "");
}

TEST(URL, PercentDecode)
{
    EXPECT_EQ(URL::percentDecode("a%20b%2Fc"), "a b/c");
    EXPECT_EQ(URL::percentDecode("a+b"), "a b");
    EXPECT_EQ(URL::percentDecode("%GG"), "%GG");
    EXPECT_EQ(URL::percentDecode("%4"), "%4");
}

TEST(URL, RejectsInvalidURLs)
{
    EXPECT_THROW(URL(""), std::invalid_argument);
    EXPECT_THROW(URL("example.com/path"), std::invalid_argument);
    EXPECT_THROW(URL("://example.com"), std::invalid_argument);
    EXPECT_THROW(URL("1http://example.com"), std::invalid_argument);
    EXPECT_THROW(URL("http://"), std::invalid_argument);
    EXPECT_THROW(URL("http://:80/"), std::invalid_argument);
    EXPECT_THROW(URL("http://example.com:0/"), std::invalid_argument);
    EXPECT_THROW(URL("http://example.com:65536/"), std::invalid_argument);
    EXPECT_THROW(URL("http://example.com:abc/"), std::invalid_argument);
    EXPECT_THROW(URL("http://[::1/"), std::invalid_argument);
    EXPECT_THROW(URL("http://::1/"), std::invalid_argument);
}
