#ifndef LIBPIPE_MQTT_PACKET_H
#define LIBPIPE_MQTT_PACKET_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mqtt
{
/// MQTT 3.1.1 control packet types (the high nibble of the fixed header).
enum class Type : std::uint8_t
{
    None = 0,
    Connect = 1,
    Connack = 2,
    Publish = 3,
    Puback = 4,
    Pubrec = 5,
    Pubrel = 6,
    Pubcomp = 7,
    Subscribe = 8,
    Suback = 9,
    Unsubscribe = 10,
    Unsuback = 11,
    Pingreq = 12,
    Pingresp = 13,
    Disconnect = 14
};

enum class Status
{
    Complete = 0, ///< A whole packet is available; `consumed` is valid
    NeedMore,     ///< The buffer ends inside the packet; feed more bytes
    Error         ///< The bytes cannot form a valid MQTT 3.1.1 packet
};

/**
 * Limits enforced while parsing.
 *
 * `maxRemainingLength` is the protocol's own cap (268435455). `maxPacketBytes`
 * additionally bounds the whole packet including the fixed header, which is
 * what a server usually wants; `maxPayloadBytes` bounds PUBLISH payloads and
 * the CONNECT will payload. `maxTopics` bounds SUBSCRIBE/UNSUBSCRIBE filters
 * and SUBACK return codes. `maxStringBytes` can be lowered below the on-wire
 * 65535 limit for stricter deployments.
 */
struct Limits
{
    std::size_t maxRemainingLength = 268435455;
    std::size_t maxPacketBytes = 16u * 1024u * 1024u;
    std::size_t maxStringBytes = 65535;
    std::size_t maxPayloadBytes = 16u * 1024u * 1024u;
    std::size_t maxTopics = 1024;
};

/// One SUBSCRIBE/UNSUBSCRIBE entry; `qos` is the requested QoS (ignored for UNSUBSCRIBE).
struct TopicFilter
{
    std::string topic;
    std::uint8_t qos = 0;
};

/**
 * Decoded MQTT 3.1.1 packet.
 *
 * Only the fields relevant to `type` are meaningful; everything else keeps its
 * default value. Field mapping:
 * - CONNECT: protocolName, protocolLevel, cleanSession, willFlag, willQos,
 *   willRetain, hasUsername, hasPassword, keepAlive, clientId, willTopic,
 *   willPayload, username, password.
 * - CONNACK: sessionPresent, returnCode.
 * - PUBLISH: dup, qos, retain, topic, packetId (QoS > 0), payload.
 * - PUBACK/PUBREC/PUBREL/PUBCOMP: packetId.
 * - SUBSCRIBE: packetId, topics (topic + qos).
 * - SUBACK: packetId, returnCodes.
 * - UNSUBSCRIBE: packetId, topics (topic only).
 * - UNSUBACK: packetId.
 * - PINGREQ/PINGRESP/DISCONNECT: no payload.
 *
 * `flags` keeps the raw low nibble of the first byte for diagnostics; typed
 * fields are the preferred way to inspect a packet.
 */
struct Packet
{
    Type type = Type::None;
    std::uint8_t flags = 0;

    // CONNECT
    std::string protocolName;
    std::uint8_t protocolLevel = 0;
    bool cleanSession = false;
    bool willFlag = false;
    std::uint8_t willQos = 0;
    bool willRetain = false;
    bool hasUsername = false;
    bool hasPassword = false;
    std::uint16_t keepAlive = 0;
    std::string clientId;
    std::string willTopic;
    std::string willPayload;
    std::string username;
    std::string password; ///< Binary data on the wire, so no UTF-8 validation

    // CONNACK
    bool sessionPresent = false;
    std::uint8_t returnCode = 0;

    // PUBLISH
    bool dup = false;
    std::uint8_t qos = 0;
    bool retain = false;
    std::string topic;
    std::string payload;

    // Acknowledgement and subscription packets
    std::uint16_t packetId = 0;
    std::vector<TopicFilter> topics;
    std::vector<std::uint8_t> returnCodes;
};

/**
 * Parses one MQTT packet from a byte buffer.
 *
 * The function is incremental: when the declared remaining length exceeds the
 * available bytes it returns `NeedMore` without consuming anything. On
 * `Complete`, `consumed` is the total packet size (fixed header + body), so
 * pipelined packets can be parsed by advancing the input view.
 *
 * Validation covers MQTT 3.1.1 rules that are cheap to check and commonly
 * exploited: the remaining length must be minimally encoded in at most four
 * bytes, fixed-header flags must match the packet type, CONNECT flag
 * combinations must be consistent, PUBLISH topics may not contain wildcards,
 * topic filters must place `+` on a whole level and `#` only at the end,
 * packet ids must be non-zero, strings must be valid UTF-8 without U+0000,
 * and all configured limits apply. Parsing never throws.
 */
Status parse(std::string_view data, Packet &packet, std::size_t &consumed,
             std::string *error = nullptr, const Limits &limits = Limits{});

/**
 * Encodes a packet, including fixed header and remaining length.
 *
 * Only MQTT 3.1.1 is supported: CONNECT requires protocol "MQTT" and level 4
 * (defaults are filled in when empty/zero). The serializer applies the same
 * semantic checks as the parser and returns false with an error string for
 * invalid flag combinations, topics, packet ids or an unsupported type.
 */
bool serialize(const Packet &packet, std::string &out, std::string *error = nullptr);
} // namespace mqtt

#endif
