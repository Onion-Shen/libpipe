#include "DnsMessage.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace
{
void appendU16(std::string &out, std::uint16_t value)
{
    out.push_back(static_cast<char>((value >> 8) & 0xff));
    out.push_back(static_cast<char>(value & 0xff));
}

void appendU32(std::string &out, std::uint32_t value)
{
    out.push_back(static_cast<char>((value >> 24) & 0xff));
    out.push_back(static_cast<char>((value >> 16) & 0xff));
    out.push_back(static_cast<char>((value >> 8) & 0xff));
    out.push_back(static_cast<char>(value & 0xff));
}

void appendName(std::string &out, std::string_view name)
{
    std::size_t start = 0;
    while (start < name.size())
    {
        auto dot = name.find('.', start);
        auto end = dot == std::string_view::npos ? name.size() : dot;
        auto length = end - start;
        out.push_back(static_cast<char>(length));
        out.append(name.substr(start, length));
        if (dot == std::string_view::npos)
        {
            break;
        }
        start = dot + 1;
    }
    out.push_back('\0');
}

void appendPointer(std::string &out, std::uint16_t offset)
{
    appendU16(out, static_cast<std::uint16_t>(0xc000u | offset));
}

void appendHeader(std::string &out, std::uint16_t id, std::uint16_t flags, std::uint16_t questions,
                  std::uint16_t answers, std::uint16_t authority, std::uint16_t additional)
{
    appendU16(out, id);
    appendU16(out, flags);
    appendU16(out, questions);
    appendU16(out, answers);
    appendU16(out, authority);
    appendU16(out, additional);
}

void appendRecord(std::string &out, std::string_view name, std::uint16_t type, std::uint32_t ttl,
                  std::string_view rdata)
{
    appendName(out, name);
    appendU16(out, type);
    appendU16(out, 1);
    appendU32(out, ttl);
    appendU16(out, static_cast<std::uint16_t>(rdata.size()));
    out.append(rdata);
}
} // namespace

TEST(DnsMessage, ParsesQuery)
{
    std::string wire;
    appendHeader(wire, 0x1234, 0x0100, 1, 0, 0, 0);
    appendName(wire, "www.example.com");
    appendU16(wire, dns::kTypeA);
    appendU16(wire, 1);

    dns::Message message;
    std::string error;
    ASSERT_TRUE(dns::parseMessage(wire, message, &error)) << error;

    EXPECT_EQ(message.header.id, 0x1234);
    EXPECT_FALSE(message.header.isResponse);
    EXPECT_TRUE(message.header.recursionDesired);
    EXPECT_FALSE(message.header.authoritative);
    EXPECT_EQ(message.header.rcode, 0);
    EXPECT_EQ(message.header.questionCount, 1u);
    ASSERT_EQ(message.questions.size(), 1u);
    EXPECT_EQ(message.questions[0].name, "www.example.com");
    EXPECT_EQ(message.questions[0].type, dns::kTypeA);
    EXPECT_EQ(message.questions[0].klass, 1u);
    EXPECT_TRUE(message.answers.empty());
}

TEST(DnsMessage, ResolvesCompressedNames)
{
    std::string wire;
    appendHeader(wire, 0xBEEF, 0x8180, 1, 2, 0, 0);
    appendName(wire, "www.example.com");
    appendU16(wire, dns::kTypeA);
    appendU16(wire, 1);

    // CNAME owner points at the question name; RDATA points at "example.com".
    appendPointer(wire, 12);
    appendU16(wire, dns::kTypeCNAME);
    appendU16(wire, 1);
    appendU32(wire, 300);
    appendU16(wire, 2);
    appendPointer(wire, 16);

    // A owner points at the question name.
    appendPointer(wire, 12);
    appendU16(wire, dns::kTypeA);
    appendU16(wire, 1);
    appendU32(wire, 60);
    appendU16(wire, 4);
    appendU32(wire, 0xC0000201u);

    dns::Message message;
    std::string error;
    ASSERT_TRUE(dns::parseMessage(wire, message, &error)) << error;
    ASSERT_EQ(message.answers.size(), 2u);

    EXPECT_EQ(message.answers[0].name, "www.example.com");
    EXPECT_EQ(message.answers[0].type, dns::kTypeCNAME);
    EXPECT_EQ(message.answers[0].ttl, 300u);
    EXPECT_EQ(message.answers[0].text, "example.com");

    EXPECT_EQ(message.answers[1].name, "www.example.com");
    EXPECT_EQ(message.answers[1].text, "192.0.2.1");
}

TEST(DnsMessage, FormatsIpv6Addresses)
{
    std::string compressed = std::string(16, '\0');
    compressed[0] = '\x20';
    compressed[1] = '\x01';
    compressed[2] = '\x0d';
    compressed[3] = '\xb8';
    compressed[15] = '\x01';

    std::string loopback = std::string(16, '\0');
    loopback[15] = '\x01';

    std::string unspecified = std::string(16, '\0');

    std::string full = std::string(16, '\0');
    full[0] = '\x20';
    full[1] = '\x01';
    full[2] = '\x0d';
    full[3] = '\xb8';
    full[5] = '\x01';
    full[7] = '\x02';
    full[9] = '\x03';
    full[11] = '\x04';
    full[13] = '\x05';
    full[15] = '\x06';

    std::string wire;
    appendHeader(wire, 1, 0x8180, 0, 4, 0, 0);
    appendRecord(wire, "", dns::kTypeAAAA, 0, compressed);
    appendRecord(wire, "", dns::kTypeAAAA, 0, loopback);
    appendRecord(wire, "", dns::kTypeAAAA, 0, unspecified);
    appendRecord(wire, "", dns::kTypeAAAA, 0, full);

    dns::Message message;
    ASSERT_TRUE(dns::parseMessage(wire, message));
    ASSERT_EQ(message.answers.size(), 4u);
    EXPECT_EQ(message.answers[0].text, "2001:db8::1");
    EXPECT_EQ(message.answers[1].text, "::1");
    EXPECT_EQ(message.answers[2].text, "::");
    EXPECT_EQ(message.answers[3].text, "2001:db8:1:2:3:4:5:6");
}

TEST(DnsMessage, ParsesCommonRecordTypes)
{
    std::string nsData;
    appendName(nsData, "ns.example.com");

    std::string ptrData;
    appendName(ptrData, "host.example.com");

    std::string mxData;
    appendU16(mxData, 10);
    appendName(mxData, "mail.example.com");

    std::string txtData;
    txtData.push_back(5);
    txtData += "hello";
    txtData.push_back(5);
    txtData += "world";
    txtData.push_back(3);
    txtData.append("a\0b", 3);

    std::string soaData;
    appendName(soaData, "ns.example.com");
    appendName(soaData, "hostmaster.example.com");
    appendU32(soaData, 2024010101u);
    appendU32(soaData, 3600);
    appendU32(soaData, 600);
    appendU32(soaData, 86400);
    appendU32(soaData, 300);

    std::string srvData;
    appendU16(srvData, 1);
    appendU16(srvData, 5);
    appendU16(srvData, 443);
    appendName(srvData, "svc.example.com");

    std::string cnameData;
    appendName(cnameData, "alias.example.com");

    std::string unknownData;
    unknownData.push_back(static_cast<char>(0xde));
    unknownData.push_back(static_cast<char>(0xad));

    std::string wire;
    appendHeader(wire, 0x2222, 0x8180, 0, 8, 0, 0);
    appendRecord(wire, "", dns::kTypeNS, 3600, nsData);
    appendRecord(wire, "", dns::kTypePTR, 3600, ptrData);
    appendRecord(wire, "", dns::kTypeMX, 3600, mxData);
    appendRecord(wire, "", dns::kTypeTXT, 60, txtData);
    appendRecord(wire, "", dns::kTypeSOA, 3600, soaData);
    appendRecord(wire, "", dns::kTypeSRV, 60, srvData);
    appendRecord(wire, "", dns::kTypeCNAME, 60, cnameData);
    appendRecord(wire, "", 99, 0, unknownData);

    dns::Message message;
    std::string error;
    ASSERT_TRUE(dns::parseMessage(wire, message, &error)) << error;
    ASSERT_EQ(message.answers.size(), 8u);

    EXPECT_EQ(message.answers[0].text, "ns.example.com");
    EXPECT_EQ(message.answers[1].text, "host.example.com");

    EXPECT_EQ(message.answers[2].preference, 10u);
    EXPECT_EQ(message.answers[2].text, "mail.example.com");

    ASSERT_EQ(message.answers[3].strings.size(), 3u);
    EXPECT_EQ(message.answers[3].strings[0], "hello");
    EXPECT_EQ(message.answers[3].strings[1], "world");
    EXPECT_EQ(message.answers[3].strings[2], std::string("a\0b", 3));

    EXPECT_EQ(message.answers[4].mname, "ns.example.com");
    EXPECT_EQ(message.answers[4].rname, "hostmaster.example.com");
    EXPECT_EQ(message.answers[4].serial, 2024010101u);
    EXPECT_EQ(message.answers[4].refresh, 3600u);
    EXPECT_EQ(message.answers[4].retry, 600u);
    EXPECT_EQ(message.answers[4].expire, 86400u);
    EXPECT_EQ(message.answers[4].minimum, 300u);

    EXPECT_EQ(message.answers[5].priority, 1u);
    EXPECT_EQ(message.answers[5].weight, 5u);
    EXPECT_EQ(message.answers[5].port, 443u);
    EXPECT_EQ(message.answers[5].text, "svc.example.com");

    EXPECT_EQ(message.answers[6].text, "alias.example.com");

    EXPECT_EQ(message.answers[7].type, 99u);
    EXPECT_TRUE(message.answers[7].text.empty());
    ASSERT_EQ(message.answers[7].rdata.size(), 2u);
    EXPECT_EQ(message.answers[7].rdata[0], 0xde);
    EXPECT_EQ(message.answers[7].rdata[1], 0xad);
}

TEST(DnsMessage, ParsesAuthorityAndAdditionalSections)
{
    std::string wire;
    appendHeader(wire, 0x3333, 0x8180, 1, 0, 1, 1);
    appendName(wire, "example.com");
    appendU16(wire, dns::kTypeA);
    appendU16(wire, 1);
    ASSERT_EQ(wire.size(), 29u);

    appendPointer(wire, 12);
    appendU16(wire, dns::kTypeNS);
    appendU16(wire, 1);
    appendU32(wire, 3600);

    std::string nsData;
    appendName(nsData, "ns.example.com");
    appendU16(wire, static_cast<std::uint16_t>(nsData.size()));
    ASSERT_EQ(wire.size(), 41u);
    auto nsOffset = static_cast<std::uint16_t>(wire.size());
    wire += nsData;
    ASSERT_EQ(wire.size(), 57u);

    appendPointer(wire, nsOffset);
    appendU16(wire, dns::kTypeA);
    appendU16(wire, 1);
    appendU32(wire, 60);
    appendU16(wire, 4);
    appendU32(wire, 0x01020304u);

    dns::Message message;
    std::string error;
    ASSERT_TRUE(dns::parseMessage(wire, message, &error)) << error;

    ASSERT_EQ(message.authority.size(), 1u);
    EXPECT_EQ(message.authority[0].name, "example.com");
    EXPECT_EQ(message.authority[0].type, dns::kTypeNS);
    EXPECT_EQ(message.authority[0].text, "ns.example.com");

    ASSERT_EQ(message.additional.size(), 1u);
    EXPECT_EQ(message.additional[0].name, "ns.example.com");
    EXPECT_EQ(message.additional[0].text, "1.2.3.4");
}

TEST(DnsMessage, DecodesHeaderFlags)
{
    std::string wire;
    appendHeader(wire, 7, 0x8383, 0, 0, 0, 0);

    dns::Message message;
    ASSERT_TRUE(dns::parseMessage(wire, message));
    EXPECT_TRUE(message.header.isResponse);
    EXPECT_TRUE(message.header.truncated);
    EXPECT_TRUE(message.header.recursionDesired);
    EXPECT_TRUE(message.header.recursionAvailable);
    EXPECT_EQ(message.header.rcode, 3u);

    std::string opcodeWire;
    appendHeader(opcodeWire, 8, 0x9000, 0, 0, 0, 0);
    ASSERT_TRUE(dns::parseMessage(opcodeWire, message));
    EXPECT_TRUE(message.header.isResponse);
    EXPECT_EQ(message.header.opcode, 2u);
}

TEST(DnsMessage, RejectsMalformedMessages)
{
    dns::Message message;
    std::string error;

    EXPECT_FALSE(dns::parseMessage("", message, &error));
    EXPECT_FALSE(error.empty());

    std::string truncated;
    appendHeader(truncated, 1, 0, 1, 0, 0, 0);
    EXPECT_FALSE(dns::parseMessage(truncated, message, &error));

    std::string loop;
    appendHeader(loop, 1, 0, 1, 0, 0, 0);
    appendPointer(loop, 12);
    EXPECT_FALSE(dns::parseMessage(loop, message, &error));

    std::string reserved;
    appendHeader(reserved, 1, 0, 1, 0, 0, 0);
    reserved.push_back(static_cast<char>(0x40));
    EXPECT_FALSE(dns::parseMessage(reserved, message, &error));

    std::string pointerOutOfRange;
    appendHeader(pointerOutOfRange, 1, 0, 1, 0, 0, 0);
    appendPointer(pointerOutOfRange, 0x3fff);
    EXPECT_FALSE(dns::parseMessage(pointerOutOfRange, message, &error));

    std::string badA;
    appendHeader(badA, 1, 0x8180, 0, 1, 0, 0);
    appendRecord(badA, "", dns::kTypeA, 0, std::string("\x01\x02\x03", 3));
    EXPECT_FALSE(dns::parseMessage(badA, message, &error));

    std::string rdataOverrun;
    appendHeader(rdataOverrun, 1, 0x8180, 0, 1, 0, 0);
    appendName(rdataOverrun, "");
    appendU16(rdataOverrun, dns::kTypeA);
    appendU16(rdataOverrun, 1);
    appendU32(rdataOverrun, 0);
    appendU16(rdataOverrun, 4);
    EXPECT_FALSE(dns::parseMessage(rdataOverrun, message, &error));

    std::string badTxt;
    appendHeader(badTxt, 1, 0x8180, 0, 1, 0, 0);
    appendRecord(badTxt, "", dns::kTypeTXT, 0, std::string("\x05" "ab", 3));
    EXPECT_FALSE(dns::parseMessage(badTxt, message, &error));

    std::string badSoa;
    appendHeader(badSoa, 1, 0x8180, 0, 1, 0, 0);
    std::string soaData;
    appendName(soaData, "a");
    appendName(soaData, "b");
    appendU32(soaData, 1);
    appendRecord(badSoa, "", dns::kTypeSOA, 0, soaData);
    EXPECT_FALSE(dns::parseMessage(badSoa, message, &error));

    std::string label(63, 'a');
    std::string oversized;
    appendHeader(oversized, 1, 0, 1, 0, 0, 0);
    appendName(oversized, label + "." + label + "." + label + "." + label);
    appendU16(oversized, dns::kTypeA);
    appendU16(oversized, 1);
    EXPECT_FALSE(dns::parseMessage(oversized, message, &error));
}

TEST(DnsMessage, EnforcesLimits)
{
    std::string wire;
    appendHeader(wire, 1, 0x0100, 1, 0, 0, 0);
    appendName(wire, "www.example.com");
    appendU16(wire, dns::kTypeA);
    appendU16(wire, 1);

    dns::Message message;
    {
        dns::Limits limits;
        limits.maxQuestions = 0;
        EXPECT_FALSE(dns::parseMessage(wire, message, nullptr, limits));
    }
    {
        dns::Limits limits;
        limits.maxNameLength = 5;
        EXPECT_FALSE(dns::parseMessage(wire, message, nullptr, limits));
    }
    {
        dns::Limits limits;
        limits.maxRecords = 0;
        std::string response;
        appendHeader(response, 1, 0x8180, 0, 1, 0, 0);
        appendRecord(response, "", dns::kTypeA, 0, std::string("\x01\x02\x03\x04", 4));
        EXPECT_FALSE(dns::parseMessage(response, message, nullptr, limits));
    }
    {
        dns::Limits limits;
        limits.maxTxtStrings = 0;
        std::string txt;
        appendHeader(txt, 1, 0x8180, 0, 1, 0, 0);
        std::string txtData(1, '\x02');
        txtData += "hi";
        appendRecord(txt, "", dns::kTypeTXT, 0, txtData);
        EXPECT_FALSE(dns::parseMessage(txt, message, nullptr, limits));
    }
}

TEST(DnsMessage, NamesRecordTypes)
{
    EXPECT_STREQ(dns::recordTypeName(dns::kTypeA), "A");
    EXPECT_STREQ(dns::recordTypeName(dns::kTypeCNAME), "CNAME");
    EXPECT_STREQ(dns::recordTypeName(dns::kTypeTXT), "TXT");
    EXPECT_STREQ(dns::recordTypeName(dns::kTypeAAAA), "AAAA");
    EXPECT_STREQ(dns::recordTypeName(dns::kTypeOPT), "OPT");
    EXPECT_STREQ(dns::recordTypeName(99), "Unknown");
}
