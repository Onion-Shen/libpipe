#include "SyslogMessage.h"

#include <gtest/gtest.h>

#include <string>

namespace
{
std::string parseOk(syslog::Message &message, std::string_view text)
{
    std::string error;
    if (!syslog::parse(text, message, &error))
    {
        return error;
    }
    return {};
}
} // namespace

TEST(Syslog, ParsesRfc5424Header)
{
    syslog::Message message;
    auto error = parseOk(message,
                         "<34>1 2003-10-11T22:14:15.003Z mymachine.example.com su - ID47 - "
                         "BOM'su root' failed for lonvick on /dev/pts/8");
    ASSERT_TRUE(error.empty()) << error;

    EXPECT_TRUE(message.rfc5424);
    EXPECT_EQ(message.facility, 4);
    EXPECT_EQ(message.severity, 2);
    EXPECT_EQ(message.version, "1");
    EXPECT_EQ(message.timestamp, "2003-10-11T22:14:15.003Z");
    EXPECT_EQ(message.hostname, "mymachine.example.com");
    EXPECT_EQ(message.appName, "su");
    EXPECT_TRUE(message.procId.empty());
    EXPECT_EQ(message.msgId, "ID47");
    EXPECT_TRUE(message.structuredData.empty());
    EXPECT_EQ(message.message, "BOM'su root' failed for lonvick on /dev/pts/8");
}

TEST(Syslog, ParsesStructuredData)
{
    syslog::Message message;
    auto error = parseOk(message,
                         "<165>1 2003-10-11T22:14:15.003Z mymachine.example.com evntslog - ID47 "
                         "[exampleSDID@32473 iut=\"3\" eventSource=\"Application\" eventID=\"1011\"] "
                         "An application event log entry");
    ASSERT_TRUE(error.empty()) << error;

    EXPECT_EQ(message.facility, 20);
    EXPECT_EQ(message.severity, 5);
    ASSERT_EQ(message.structuredData.size(), 1u);
    EXPECT_EQ(message.structuredData[0].id, "exampleSDID@32473");
    ASSERT_EQ(message.structuredData[0].params.size(), 3u);
    EXPECT_EQ(message.structuredData[0].params[1].name, "eventSource");
    EXPECT_EQ(message.structuredData[0].params[1].value, "Application");
    EXPECT_EQ(message.message, "An application event log entry");
}

TEST(Syslog, ParsesEscapedAndMultipleStructuredData)
{
    syslog::Message message;
    auto error = parseOk(message, "<13>1 - host app - - [a k=\"v\\\"x\\\\y\\]z\"][b v=\"\"] msg");
    ASSERT_TRUE(error.empty()) << error;

    ASSERT_EQ(message.structuredData.size(), 2u);
    EXPECT_EQ(message.structuredData[0].params[0].value, "v\"x\\y]z");
    EXPECT_EQ(message.structuredData[1].params[0].value, "");
    EXPECT_EQ(message.message, "msg");
}

TEST(Syslog, ParsesRfc3164)
{
    syslog::Message message;
    auto error = parseOk(message, "<13>Feb  5 17:32:18 10.0.0.99 myapp[1234]: test message");
    ASSERT_TRUE(error.empty()) << error;

    EXPECT_FALSE(message.rfc5424);
    EXPECT_EQ(message.facility, 1);
    EXPECT_EQ(message.severity, 5);
    EXPECT_EQ(message.timestamp, "Feb  5 17:32:18");
    EXPECT_EQ(message.hostname, "10.0.0.99");
    EXPECT_EQ(message.appName, "myapp");
    EXPECT_EQ(message.procId, "1234");
    EXPECT_EQ(message.message, "test message");
}

TEST(Syslog, ParsesRfc3164WithoutProcessId)
{
    syslog::Message message;
    ASSERT_TRUE(parseOk(message, "<13>Jan 12 00:00:00 host kernel: boot").empty());
    EXPECT_EQ(message.appName, "kernel");
    EXPECT_TRUE(message.procId.empty());
    EXPECT_EQ(message.message, "boot");
}

TEST(Syslog, RejectsMalformedMessages)
{
    syslog::Message message;
    std::string error;

    EXPECT_FALSE(syslog::parse("no priority", message, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(syslog::parse("<200>hello", message, &error));
    EXPECT_FALSE(syslog::parse("<13>2 nonsense", message, &error));
    EXPECT_FALSE(syslog::parse("<13>1 - host", message, &error));
    EXPECT_FALSE(syslog::parse("<13>1 - host app - - [a x=\"1\"", message, &error));
    EXPECT_FALSE(syslog::parse("<13>1 - host app - - [a x=\"a\\q\"]", message, &error));
    EXPECT_FALSE(syslog::parse("<13>not a timestamp", message, &error));
}

TEST(Syslog, EnforcesLimits)
{
    syslog::Message message;
    syslog::Limits limits;
    limits.maxBytes = 8;
    EXPECT_FALSE(syslog::parse("<13>1 - host app - - msg", message, nullptr, limits));

    limits = syslog::Limits{};
    limits.maxSdParams = 1;
    EXPECT_FALSE(syslog::parse("<13>1 - - - - - [a x=\"1\" y=\"2\"]", message, nullptr, limits));
}

TEST(Syslog, FormatsRfc5424RoundTrip)
{
    syslog::Message message;
    message.facility = 4;
    message.severity = 2;
    message.rfc5424 = true;
    message.timestamp = "2023-01-01T00:00:00Z";
    message.hostname = "host";
    message.appName = "app";
    message.procId = "42";
    message.msgId = "ID";
    message.structuredData.push_back({"sd@1", {{"k", "a\"b]c"}}});
    message.message = "hello";

    auto text = syslog::format(message);
    EXPECT_EQ(text, "<34>1 2023-01-01T00:00:00Z host app 42 ID [sd@1 k=\"a\\\"b\\]c\"] hello");

    syslog::Message reparsed;
    ASSERT_TRUE(parseOk(reparsed, text).empty());
    EXPECT_EQ(reparsed.structuredData[0].params[0].value, "a\"b]c");
    EXPECT_EQ(reparsed.message, "hello");
}

TEST(Syslog, FormatsRfc3164RoundTrip)
{
    syslog::Message message;
    message.facility = 1;
    message.severity = 5;
    message.timestamp = "Feb  5 17:32:18";
    message.hostname = "10.0.0.99";
    message.appName = "myapp";
    message.procId = "1234";
    message.message = "test message";

    auto text = syslog::format(message);
    EXPECT_EQ(text, "<13>Feb  5 17:32:18 10.0.0.99 myapp[1234]: test message");

    syslog::Message reparsed;
    ASSERT_TRUE(parseOk(reparsed, text).empty());
    EXPECT_EQ(reparsed.appName, "myapp");
    EXPECT_EQ(reparsed.message, "test message");
}

TEST(Syslog, AcceptsPriorityBoundaries)
{
    syslog::Message message;
    ASSERT_TRUE(parseOk(message, "<0>1 - - - - - -").empty());
    EXPECT_EQ(message.facility, 0);
    EXPECT_EQ(message.severity, 0);

    ASSERT_TRUE(parseOk(message, "<191>1 - - - - - -").empty());
    EXPECT_EQ(message.facility, 23);
    EXPECT_EQ(message.severity, 7);
}

TEST(Syslog, ParsesAllNilHeaderValues)
{
    syslog::Message message;
    ASSERT_TRUE(parseOk(message, "<34>1 - - - - - -").empty());
    EXPECT_TRUE(message.rfc5424);
    EXPECT_TRUE(message.timestamp.empty());
    EXPECT_TRUE(message.hostname.empty());
    EXPECT_TRUE(message.appName.empty());
    EXPECT_TRUE(message.procId.empty());
    EXPECT_TRUE(message.msgId.empty());
    EXPECT_TRUE(message.structuredData.empty());
    EXPECT_TRUE(message.message.empty());
}

TEST(Syslog, ParsesStructuredDataWithoutParameters)
{
    syslog::Message message;
    ASSERT_TRUE(parseOk(message, "<34>1 - host app - - [id] payload").empty());
    ASSERT_EQ(message.structuredData.size(), 1u);
    EXPECT_EQ(message.structuredData[0].id, "id");
    EXPECT_TRUE(message.structuredData[0].params.empty());
    EXPECT_EQ(message.message, "payload");
}

TEST(Syslog, RejectsTruncatedHeaderAndBadTimestamp)
{
    syslog::Message message;
    std::string error;

    EXPECT_FALSE(syslog::parse("<13>1 - - - - -", message, &error));
    EXPECT_FALSE(error.empty());

    EXPECT_FALSE(syslog::parse("<13>Feb  5 17-32-18 host app: x", message, &error));
    EXPECT_FALSE(error.empty());
}

TEST(Syslog, EnforcesFieldAndElementLimits)
{
    syslog::Message message;

    syslog::Limits limits;
    limits.maxFieldBytes = 3;
    EXPECT_FALSE(syslog::parse("<13>1 - host app - - - msg", message, nullptr, limits));

    limits = syslog::Limits{};
    limits.maxFields = 1;
    EXPECT_FALSE(syslog::parse("<13>1 - h a - - [one][two]", message, nullptr, limits));
}

TEST(Syslog, FormatsNilValuesForRfc5424)
{
    syslog::Message message;
    message.facility = 4;
    message.severity = 2;
    message.rfc5424 = true;

    EXPECT_EQ(syslog::format(message), "<34>1 - - - - - -");

    message.message = "hello";
    syslog::Message reparsed;
    ASSERT_TRUE(parseOk(reparsed, syslog::format(message)).empty());
    EXPECT_EQ(reparsed.message, "hello");
}
