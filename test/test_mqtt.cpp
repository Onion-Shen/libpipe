#include "MqttPacket.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace
{
mqtt::Packet roundTrip(const mqtt::Packet &packet)
{
    std::string encoded;
    std::string error;
    EXPECT_TRUE(mqtt::serialize(packet, encoded, &error)) << error;

    mqtt::Packet parsed;
    std::size_t consumed = 0;
    EXPECT_EQ(mqtt::parse(encoded, parsed, consumed, &error), mqtt::Status::Complete) << error;
    EXPECT_EQ(consumed, encoded.size());
    return parsed;
}

void expectParseError(std::string_view bytes, std::string *error = nullptr)
{
    mqtt::Packet packet;
    std::size_t consumed = 0;
    std::string local;
    auto status = mqtt::parse(bytes, packet, consumed, error == nullptr ? &local : error);
    EXPECT_EQ(status, mqtt::Status::Error) << local;
}
} // namespace

TEST(Mqtt, ParsesPingreqIncrementally)
{
    mqtt::Packet packet;
    std::size_t consumed = 0;
    std::string error;

    EXPECT_EQ(mqtt::parse(std::string_view("\xc0", 1), packet, consumed, &error), mqtt::Status::NeedMore);
    EXPECT_EQ(consumed, 0u);

    EXPECT_EQ(mqtt::parse(std::string_view("\xc0\x00", 2), packet, consumed, &error),
              mqtt::Status::Complete);
    EXPECT_EQ(packet.type, mqtt::Type::Pingreq);
    EXPECT_EQ(consumed, 2u);
}

TEST(Mqtt, ConnectRoundTrip)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Connect;
    packet.cleanSession = true;
    packet.keepAlive = 60;
    packet.clientId = "client-1";
    packet.willFlag = true;
    packet.willQos = 1;
    packet.willRetain = true;
    packet.willTopic = "will/topic";
    packet.willPayload = "bye";
    packet.hasUsername = true;
    packet.username = "user";
    packet.hasPassword = true;
    packet.password = "secret";

    auto parsed = roundTrip(packet);
    EXPECT_EQ(parsed.type, mqtt::Type::Connect);
    EXPECT_EQ(parsed.protocolName, "MQTT");
    EXPECT_EQ(parsed.protocolLevel, 4);
    EXPECT_TRUE(parsed.cleanSession);
    EXPECT_EQ(parsed.keepAlive, 60);
    EXPECT_EQ(parsed.clientId, "client-1");
    EXPECT_TRUE(parsed.willFlag);
    EXPECT_EQ(parsed.willQos, 1);
    EXPECT_TRUE(parsed.willRetain);
    EXPECT_EQ(parsed.willTopic, "will/topic");
    EXPECT_EQ(parsed.willPayload, "bye");
    EXPECT_TRUE(parsed.hasUsername);
    EXPECT_EQ(parsed.username, "user");
    EXPECT_TRUE(parsed.hasPassword);
    EXPECT_EQ(parsed.password, "secret");
}

TEST(Mqtt, ConnackRoundTrip)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Connack;
    packet.sessionPresent = true;
    packet.returnCode = 0;

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(packet, encoded));
    EXPECT_EQ(encoded, (std::string("\x20\x02\x01\x00", 4)));

    auto parsed = roundTrip(packet);
    EXPECT_TRUE(parsed.sessionPresent);
    EXPECT_EQ(parsed.returnCode, 0);
}

TEST(Mqtt, PublishRoundTripWithQosAndRetain)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Publish;
    packet.qos = 1;
    packet.retain = true;
    packet.topic = "sensors/temp";
    packet.packetId = 42;
    packet.payload = "21.5";

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(packet, encoded));
    EXPECT_EQ(static_cast<std::uint8_t>(encoded[0]), 0x33);

    auto parsed = roundTrip(packet);
    EXPECT_FALSE(parsed.dup);
    EXPECT_EQ(parsed.qos, 1);
    EXPECT_TRUE(parsed.retain);
    EXPECT_EQ(parsed.topic, "sensors/temp");
    EXPECT_EQ(parsed.packetId, 42);
    EXPECT_EQ(parsed.payload, "21.5");
}

TEST(Mqtt, PublishUsesMultiByteRemainingLength)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Publish;
    packet.topic = "t";
    packet.payload = std::string(200, 'x');

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(packet, encoded));
    EXPECT_EQ(static_cast<std::uint8_t>(encoded[1]), 0xcb);
    EXPECT_EQ(static_cast<std::uint8_t>(encoded[2]), 0x01);

    mqtt::Packet parsed;
    std::size_t consumed = 0;
    ASSERT_EQ(mqtt::parse(encoded, parsed, consumed), mqtt::Status::Complete);
    EXPECT_EQ(consumed, encoded.size());
    EXPECT_EQ(parsed.payload.size(), 200u);
}

TEST(Mqtt, SubscribeRoundTrip)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Subscribe;
    packet.packetId = 7;
    packet.topics = {{"sensors/+", 1}, {"#", 0}};

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(packet, encoded));
    EXPECT_EQ(static_cast<std::uint8_t>(encoded[0]), 0x82);

    auto parsed = roundTrip(packet);
    ASSERT_EQ(parsed.topics.size(), 2u);
    EXPECT_EQ(parsed.topics[0].topic, "sensors/+");
    EXPECT_EQ(parsed.topics[0].qos, 1);
    EXPECT_EQ(parsed.topics[1].topic, "#");
    EXPECT_EQ(parsed.topics[1].qos, 0);
}

TEST(Mqtt, SubackAndAcksRoundTrip)
{
    mqtt::Packet suback;
    suback.type = mqtt::Type::Suback;
    suback.packetId = 9;
    suback.returnCodes = {0, 1, 2, 0x80};

    auto parsed = roundTrip(suback);
    EXPECT_EQ(parsed.returnCodes, suback.returnCodes);

    mqtt::Packet pubrel;
    pubrel.type = mqtt::Type::Pubrel;
    pubrel.packetId = 5;

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(pubrel, encoded));
    EXPECT_EQ(encoded, (std::string("\x62\x02\x00\x05", 4)));

    parsed = roundTrip(pubrel);
    EXPECT_EQ(parsed.type, mqtt::Type::Pubrel);
    EXPECT_EQ(parsed.packetId, 5);
}

TEST(Mqtt, UnsubscribeRoundTrip)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Unsubscribe;
    packet.packetId = 3;
    packet.topics = {{"a/b", 0}, {"c/#", 0}};

    auto parsed = roundTrip(packet);
    ASSERT_EQ(parsed.topics.size(), 2u);
    EXPECT_EQ(parsed.topics[1].topic, "c/#");
}

TEST(Mqtt, RejectsMalformedPackets)
{
    expectParseError(std::string_view("\xc0\x80\x00", 3));          // non-minimal length
    expectParseError(std::string_view("\x30\x80\x80\x80\x80", 5));  // five length bytes
    expectParseError(std::string_view("\x00\x00", 2));              // reserved type
    expectParseError(std::string_view("\x36\x00", 2));              // PUBLISH QoS 3
    expectParseError(std::string_view("\x38\x00", 2));              // DUP with QoS 0
    expectParseError(std::string_view("\x82\x00", 2));              // SUBSCRIBE without filters
    expectParseError(std::string_view("\x80\x03\x00\x01\x00", 5));  // SUBSCRIBE flags 0
    expectParseError(std::string_view("\x40\x02\x00\x00", 4));      // PUBACK id 0
    expectParseError(std::string_view("\x90\x03\x00\x01\x03", 5));  // SUBACK code 3

    mqtt::Packet packet;
    std::size_t consumed = 0;
    std::string error;
    ASSERT_EQ(mqtt::parse(std::string_view("\x20\x01\x00", 3), packet, consumed, &error),
              mqtt::Status::Error);
    EXPECT_FALSE(error.empty());
}

TEST(Mqtt, RejectsInvalidTopics)
{
    mqtt::Packet publish;
    publish.type = mqtt::Type::Publish;
    publish.topic = "a/#";

    std::string encoded;
    EXPECT_FALSE(mqtt::serialize(publish, encoded));

    mqtt::Packet subscribe;
    subscribe.type = mqtt::Type::Subscribe;
    subscribe.packetId = 1;
    subscribe.topics = {{"a+", 0}};
    EXPECT_FALSE(mqtt::serialize(subscribe, encoded));

    subscribe.topics = {{"a/#/b", 0}};
    EXPECT_FALSE(mqtt::serialize(subscribe, encoded));
}

TEST(Mqtt, SerializerValidatesFlagsAndFields)
{
    mqtt::Packet publish;
    publish.type = mqtt::Type::Publish;
    publish.topic = "t";
    publish.dup = true;
    std::string encoded;
    EXPECT_FALSE(mqtt::serialize(publish, encoded));

    mqtt::Packet connect;
    connect.type = mqtt::Type::Connect;
    connect.clientId = "c";
    connect.hasPassword = true;
    EXPECT_FALSE(mqtt::serialize(connect, encoded));

    connect.hasPassword = false;
    connect.cleanSession = false;
    connect.clientId.clear();
    EXPECT_FALSE(mqtt::serialize(connect, encoded));

    mqtt::Packet none;
    EXPECT_FALSE(mqtt::serialize(none, encoded));
}

TEST(Mqtt, EnforcesLimits)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Publish;
    packet.topic = "t";
    packet.payload = std::string(100, 'x');

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(packet, encoded));

    mqtt::Limits limits;
    limits.maxPacketBytes = 10;

    mqtt::Packet parsed;
    std::size_t consumed = 0;
    EXPECT_EQ(mqtt::parse(encoded, parsed, consumed, nullptr, limits), mqtt::Status::Error);

    limits = mqtt::Limits{};
    limits.maxPayloadBytes = 10;
    ASSERT_TRUE(mqtt::parse(encoded, parsed, consumed, nullptr, limits) == mqtt::Status::Error);
}

TEST(Mqtt, RemainingLengthIsIncremental)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Publish;
    packet.topic = "t";
    packet.payload = std::string(200, 'x');

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(packet, encoded));

    for (std::size_t prefix = 0; prefix < encoded.size(); ++prefix)
    {
        mqtt::Packet partial;
        std::size_t consumed = 0;
        ASSERT_EQ(mqtt::parse(std::string_view(encoded.data(), prefix), partial, consumed),
                  mqtt::Status::NeedMore)
            << "prefix=" << prefix;
        EXPECT_EQ(consumed, 0u);
    }
}

TEST(Mqtt, ParsesPipelinedPackets)
{
    std::string first;
    std::string second;
    ASSERT_TRUE(mqtt::serialize(mqtt::Packet{mqtt::Type::Pingreq}, first));
    ASSERT_TRUE(mqtt::serialize(mqtt::Packet{mqtt::Type::Disconnect}, second));
    std::string encoded = first + second;
    ASSERT_EQ(encoded.size(), 4u);

    mqtt::Packet packet;
    std::size_t consumed = 0;
    ASSERT_EQ(mqtt::parse(encoded, packet, consumed), mqtt::Status::Complete);
    EXPECT_EQ(packet.type, mqtt::Type::Pingreq);
    EXPECT_EQ(consumed, 2u);

    ASSERT_EQ(mqtt::parse(std::string_view(encoded).substr(consumed), packet, consumed),
              mqtt::Status::Complete);
    EXPECT_EQ(packet.type, mqtt::Type::Disconnect);
}

TEST(Mqtt, PublishesEmptyPayload)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Publish;
    packet.topic = "t";

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(packet, encoded));
    EXPECT_EQ(encoded, (std::string("\x30\x03\x00\x01t", 5)));

    auto parsed = roundTrip(packet);
    EXPECT_EQ(parsed.topic, "t");
    EXPECT_TRUE(parsed.payload.empty());
}

TEST(Mqtt, RoundTripsSimpleControlPackets)
{
    for (auto type : {mqtt::Type::Pingresp, mqtt::Type::Disconnect})
    {
        auto parsed = roundTrip(mqtt::Packet{type});
        EXPECT_EQ(parsed.type, type);
    }

    mqtt::Packet unsuback;
    unsuback.type = mqtt::Type::Unsuback;
    unsuback.packetId = 4;
    EXPECT_EQ(roundTrip(unsuback).packetId, 4);

    for (auto type : {mqtt::Type::Puback, mqtt::Type::Pubrec, mqtt::Type::Pubcomp})
    {
        mqtt::Packet ack;
        ack.type = type;
        ack.packetId = 2;
        auto parsed = roundTrip(ack);
        EXPECT_EQ(parsed.type, type);
        EXPECT_EQ(parsed.packetId, 2);
    }
}

TEST(Mqtt, ConnectWithoutOptionalFields)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Connect;
    packet.cleanSession = true;
    packet.clientId = "c";

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(packet, encoded));
    EXPECT_EQ(static_cast<std::uint8_t>(encoded[0]), 0x10);

    auto parsed = roundTrip(packet);
    EXPECT_TRUE(parsed.cleanSession);
    EXPECT_FALSE(parsed.willFlag);
    EXPECT_FALSE(parsed.hasUsername);
    EXPECT_FALSE(parsed.hasPassword);
    EXPECT_EQ(parsed.keepAlive, 0);
    EXPECT_EQ(parsed.clientId, "c");
}

TEST(Mqtt, RejectsInconsistentConnectFlags)
{
    mqtt::Packet connect;
    connect.type = mqtt::Type::Connect;
    connect.cleanSession = true;
    connect.clientId = "c";

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(connect, encoded));
    ASSERT_EQ(static_cast<std::uint8_t>(encoded[1]), 13); // single-byte remaining length

    // Fixed header is 2 bytes, then 2-byte name length + "MQTT" + level, so
    // the CONNECT flags byte sits at index 9.
    auto withFlag = [&encoded](std::uint8_t bit) {
        auto copy = encoded;
        copy[9] = static_cast<char>(static_cast<std::uint8_t>(copy[9]) | bit);
        return copy;
    };

    expectParseError(withFlag(0x01)); // reserved flag
    expectParseError(withFlag(0x08)); // will QoS without will flag
    expectParseError(withFlag(0x40)); // password without username

    connect.willFlag = true;
    connect.willQos = 3;
    EXPECT_FALSE(mqtt::serialize(connect, encoded));
}

TEST(Mqtt, RejectsInvalidBehaviourBytes)
{
    expectParseError(std::string_view("\x20\x02\x02\x00", 4)); // CONNACK reserved bits
    expectParseError(std::string_view("\x90\x02\x00\x01", 4)); // SUBACK without codes
    expectParseError(std::string_view("\x32\x05\x00\x01t\x00\x00", 7)); // PUBLISH id 0
}

TEST(Mqtt, RejectsInvalidUtf8Strings)
{
    // Overlong encoding of '/' in the topic.
    expectParseError(std::string_view("\x30\x05\x00\x03\xc0\x80\x41", 7));
    // U+0000 embedded in the topic.
    expectParseError(std::string_view("\x30\x05\x00\x03" "a\x00" "b", 7));
}

TEST(Mqtt, ValidatesTopicFilterWildcards)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Subscribe;
    packet.packetId = 1;
    packet.topics = {{"sport/+/player1", 1}, {"$SYS/#", 0}, {"+", 0}, {"a//b", 0}};

    auto parsed = roundTrip(packet);
    ASSERT_EQ(parsed.topics.size(), 4u);
    EXPECT_EQ(parsed.topics[0].topic, "sport/+/player1");
    EXPECT_EQ(parsed.topics[1].topic, "$SYS/#");
    EXPECT_EQ(parsed.topics[2].topic, "+");
    EXPECT_EQ(parsed.topics[3].topic, "a//b");
}

TEST(Mqtt, EnforcesTopicAndStringLimits)
{
    mqtt::Packet subscribe;
    subscribe.type = mqtt::Type::Subscribe;
    subscribe.packetId = 1;
    subscribe.topics = {{"a", 0}, {"b", 0}};

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(subscribe, encoded));

    mqtt::Packet parsed;
    std::size_t consumed = 0;
    mqtt::Limits limits;
    limits.maxTopics = 1;
    EXPECT_EQ(mqtt::parse(encoded, parsed, consumed, nullptr, limits), mqtt::Status::Error);

    mqtt::Packet publish;
    publish.type = mqtt::Type::Publish;
    publish.topic = "tt";
    ASSERT_TRUE(mqtt::serialize(publish, encoded));

    limits = mqtt::Limits{};
    limits.maxStringBytes = 1;
    EXPECT_EQ(mqtt::parse(encoded, parsed, consumed, nullptr, limits), mqtt::Status::Error);

    limits = mqtt::Limits{};
    limits.maxRemainingLength = 1;
    EXPECT_EQ(mqtt::parse(encoded, parsed, consumed, nullptr, limits), mqtt::Status::Error);
}

TEST(Mqtt, NeedsMoreWhenBodyIsTruncated)
{
    mqtt::Packet packet;
    packet.type = mqtt::Type::Publish;
    packet.topic = "t";
    packet.payload = "hello";

    std::string encoded;
    ASSERT_TRUE(mqtt::serialize(packet, encoded));

    mqtt::Packet parsed;
    std::size_t consumed = 7;
    EXPECT_EQ(mqtt::parse(std::string_view(encoded).substr(0, encoded.size() - 1), parsed, consumed),
              mqtt::Status::NeedMore);
    EXPECT_EQ(consumed, 0u);
}
