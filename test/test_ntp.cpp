#include "NtpPacket.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

TEST(Ntp, ParsesHeaderFields)
{
    std::vector<std::uint8_t> bytes(ntp::kPacketSize, 0);
    bytes[0] = 0x23; // leap 0, version 4, mode 3
    bytes[1] = 2;
    bytes[2] = 6;
    bytes[3] = 0xec;
    bytes[4] = 0x00;
    bytes[5] = 0x01;
    bytes[6] = 0x00;
    bytes[7] = 0x00;
    bytes[12] = 'G';
    bytes[13] = 'P';
    bytes[14] = 'S';
    bytes[15] = 0;
    // reference timestamp 0xE1234567.89ABCDEF
    bytes[16] = 0xe1;
    bytes[17] = 0x23;
    bytes[18] = 0x45;
    bytes[19] = 0x67;
    bytes[20] = 0x89;
    bytes[21] = 0xab;
    bytes[22] = 0xcd;
    bytes[23] = 0xef;

    ntp::Packet packet;
    std::string error;
    ASSERT_TRUE(ntp::parse(bytes.data(), bytes.size(), packet, &error)) << error;

    EXPECT_EQ(packet.leap, 0);
    EXPECT_EQ(packet.version, 4);
    EXPECT_EQ(packet.mode, 3);
    EXPECT_EQ(packet.stratum, 2);
    EXPECT_EQ(packet.poll, 6);
    EXPECT_EQ(packet.precision, -20);
    EXPECT_EQ(packet.rootDelay, 0x00010000u);
    EXPECT_EQ(packet.referenceId, 0x47505300u);
    EXPECT_EQ(packet.reference.seconds, 0xe1234567u);
    EXPECT_EQ(packet.reference.fraction, 0x89abcdefu);
}

TEST(Ntp, RejectsInvalidPackets)
{
    ntp::Packet packet;
    std::string error;
    std::vector<std::uint8_t> bytes(ntp::kPacketSize, 0);

    EXPECT_FALSE(ntp::parse(bytes.data(), ntp::kPacketSize - 1, packet, &error));
    EXPECT_FALSE(error.empty());

    bytes[0] = 0x00; // version 0, mode 0
    EXPECT_FALSE(ntp::parse(bytes.data(), bytes.size(), packet, &error));

    bytes[0] = 0x28; // version 5
    EXPECT_FALSE(ntp::parse(bytes.data(), bytes.size(), packet, &error));

    bytes[0] = 0x20; // valid version, reserved mode 0
    EXPECT_FALSE(ntp::parse(bytes.data(), bytes.size(), packet, &error));

    EXPECT_FALSE(ntp::parse(nullptr, 0, packet, &error));
}

TEST(Ntp, SerializesRoundTrip)
{
    ntp::Packet packet;
    packet.leap = 2;
    packet.version = 4;
    packet.mode = 4;
    packet.stratum = 3;
    packet.poll = -6;
    packet.precision = -25;
    packet.rootDelay = 0x00020000u;
    packet.rootDispersion = 0x00030000u;
    packet.referenceId = 0x0a0b0c0du;
    packet.reference = ntp::Timestamp{0x11111111u, 0x22222222u};
    packet.origin = ntp::Timestamp{0x33333333u, 0x44444444u};
    packet.receive = ntp::Timestamp{0x55555555u, 0x66666666u};
    packet.transmit = ntp::Timestamp{0x77777777u, 0x88888888u};

    auto bytes = ntp::serialize(packet);
    ASSERT_EQ(bytes.size(), ntp::kPacketSize);
    EXPECT_EQ(bytes[0], static_cast<std::uint8_t>((2 << 6) | (4 << 3) | 4));

    ntp::Packet parsed;
    ASSERT_TRUE(ntp::parse(bytes.data(), bytes.size(), parsed));
    EXPECT_EQ(parsed.leap, packet.leap);
    EXPECT_EQ(parsed.version, packet.version);
    EXPECT_EQ(parsed.mode, packet.mode);
    EXPECT_EQ(parsed.stratum, packet.stratum);
    EXPECT_EQ(parsed.poll, packet.poll);
    EXPECT_EQ(parsed.precision, packet.precision);
    EXPECT_EQ(parsed.rootDelay, packet.rootDelay);
    EXPECT_EQ(parsed.referenceId, packet.referenceId);
    EXPECT_TRUE(parsed.reference == packet.reference);
    EXPECT_TRUE(parsed.origin == packet.origin);
    EXPECT_TRUE(parsed.receive == packet.receive);
    EXPECT_TRUE(parsed.transmit == packet.transmit);
}

TEST(Ntp, ConvertsUnixEpoch)
{
    auto timestamp = ntp::fromUnixTime(0, 0);
    EXPECT_EQ(timestamp.seconds, ntp::kUnixEpochOffset);
    EXPECT_EQ(timestamp.fraction, 0u);

    std::int64_t seconds = 0;
    std::uint32_t nanoseconds = 0;
    ntp::toUnixTime(timestamp, seconds, nanoseconds);
    EXPECT_EQ(seconds, 0);
    EXPECT_EQ(nanoseconds, 0u);

    auto modern = ntp::fromUnixTime(1577836800, 500000000);
    EXPECT_EQ(modern.seconds, 3786825600u);
    EXPECT_EQ(modern.fraction, 0x80000000u);

    ntp::toUnixTime(modern, seconds, nanoseconds);
    EXPECT_EQ(seconds, 1577836800);
    EXPECT_EQ(nanoseconds, 500000000u);

    auto clamped = ntp::fromUnixTime(-3000000000LL, 0);
    EXPECT_EQ(clamped.seconds, 0u);
}

TEST(Ntp, AcceptsBoundaryVersionsAndModes)
{
    std::vector<std::uint8_t> bytes(ntp::kPacketSize, 0);
    ntp::Packet packet;

    bytes[0] = static_cast<std::uint8_t>((1 << 3) | 7); // version 1, mode 7
    ASSERT_TRUE(ntp::parse(bytes.data(), bytes.size(), packet));
    EXPECT_EQ(packet.version, 1);
    EXPECT_EQ(packet.mode, 7);

    bytes[0] = static_cast<std::uint8_t>((4 << 3) | 7); // version 4, mode 7
    ASSERT_TRUE(ntp::parse(bytes.data(), bytes.size(), packet));
    EXPECT_EQ(packet.version, 4);
    EXPECT_EQ(packet.mode, 7);
}

TEST(Ntp, IgnoresTrailingExtensionBytes)
{
    ntp::Packet original;
    original.mode = 4;
    original.stratum = 1;
    original.transmit = ntp::Timestamp{0xabcdef01u, 0x23456789u};

    auto bytes = ntp::serialize(original);
    bytes.resize(ntp::kPacketSize + 16, 0xaa); // pretend an extension/MAC follows

    ntp::Packet parsed;
    ASSERT_TRUE(ntp::parse(bytes.data(), bytes.size(), parsed));
    EXPECT_TRUE(parsed.transmit == original.transmit);
}

TEST(Ntp, ClampsNanosecondsAndHandlesPreEpochTimes)
{
    auto capped = ntp::fromUnixTime(0, 1500000000);
    auto almostFull = ntp::fromUnixTime(0, 999999999);
    EXPECT_EQ(capped.fraction, almostFull.fraction);

    ntp::Timestamp zero;
    std::int64_t seconds = 0;
    std::uint32_t nanoseconds = 1;
    ntp::toUnixTime(zero, seconds, nanoseconds);
    EXPECT_EQ(seconds, -static_cast<std::int64_t>(ntp::kUnixEpochOffset));
    EXPECT_EQ(nanoseconds, 0u);
}
