#include "MqttPacket.h"

#include <utility>

namespace mqtt
{
namespace
{
bool fail(std::string *error, std::string message)
{
    if (error != nullptr)
    {
        *error = std::move(message);
    }
    return false;
}

bool validUtf8(std::string_view text)
{
    // MQTT strings must be well-formed UTF-8 and must not contain U+0000 or
    // UTF-16 surrogates. The decoder also rejects overlong encodings and code
    // points above U+10FFFF, so invalid strings never reach topic matching or
    // application code.
    std::size_t index = 0;
    while (index < text.size())
    {
        auto byte = static_cast<unsigned char>(text[index]);
        if (byte < 0x80)
        {
            if (byte == 0)
            {
                return false;
            }
            ++index;
            continue;
        }

        int length = 0;
        std::uint32_t codePoint = 0;
        if ((byte & 0xe0) == 0xc0)
        {
            length = 2;
            codePoint = byte & 0x1f;
        }
        else if ((byte & 0xf0) == 0xe0)
        {
            length = 3;
            codePoint = byte & 0x0f;
        }
        else if ((byte & 0xf8) == 0xf0)
        {
            length = 4;
            codePoint = byte & 0x07;
        }
        else
        {
            return false;
        }

        if (index + static_cast<std::size_t>(length) > text.size())
        {
            return false;
        }
        for (int offset = 1; offset < length; ++offset)
        {
            auto continuation = static_cast<unsigned char>(text[index + offset]);
            if ((continuation & 0xc0) != 0x80)
            {
                return false;
            }
            codePoint = (codePoint << 6) | (continuation & 0x3f);
        }

        if ((length == 2 && codePoint < 0x80) || (length == 3 && codePoint < 0x800) ||
            (length == 4 && codePoint < 0x10000) || codePoint > 0x10ffff ||
            (codePoint >= 0xd800 && codePoint <= 0xdfff) || codePoint == 0)
        {
            return false;
        }
        index += static_cast<std::size_t>(length);
    }
    return true;
}

bool validTopicName(std::string_view topic)
{
    return !topic.empty() && topic.find_first_of("+#") == std::string_view::npos && validUtf8(topic);
}

bool validTopicFilter(std::string_view filter)
{
    if (filter.empty() || !validUtf8(filter))
    {
        return false;
    }

    // MQTT 3.1.1 wildcard rules: '+' must occupy an entire level, and '#' must
    // be the last character, optionally preceded by '/'. A '#' anywhere else
    // would make matching ambiguous.
    for (std::size_t index = 0; index < filter.size(); ++index)
    {
        auto ch = filter[index];
        if (ch == '#')
        {
            if (index + 1 != filter.size())
            {
                return false;
            }
            if (index > 0 && filter[index - 1] != '/')
            {
                return false;
            }
        }
        else if (ch == '+')
        {
            auto levelStart = index == 0 || filter[index - 1] == '/';
            auto levelEnd = index + 1 == filter.size() || filter[index + 1] == '/';
            if (!levelStart || !levelEnd)
            {
                return false;
            }
        }
    }
    return true;
}

class Reader
{
  public:
    Reader(std::string_view body, const Limits &limits, std::string *error)
        : body_(body), limits_(limits), error_(error)
    {
    }

    bool readU8(std::uint8_t &value)
    {
        if (position_ >= body_.size())
        {
            return fail(error_, "truncated MQTT packet");
        }
        value = static_cast<std::uint8_t>(body_[position_++]);
        return true;
    }

    bool readU16(std::uint16_t &value)
    {
        if (position_ + 2 > body_.size())
        {
            return fail(error_, "truncated MQTT packet");
        }
        value = static_cast<std::uint16_t>((static_cast<std::uint16_t>(body_[position_]) << 8) |
                                           static_cast<unsigned char>(body_[position_ + 1]));
        position_ += 2;
        return true;
    }

    bool readString(std::string &value, const char *what)
    {
        // MQTT strings and binary blobs share the 2-byte big-endian length
        // prefix; strings additionally have to be valid UTF-8.
        std::uint16_t length = 0;
        if (!readU16(length))
        {
            return false;
        }
        if (length > limits_.maxStringBytes)
        {
            return fail(error_, std::string(what) + " is too long");
        }
        if (position_ + length > body_.size())
        {
            return fail(error_, std::string("truncated ") + what);
        }
        std::string_view field = body_.substr(position_, length);
        position_ += length;
        if (!validUtf8(field))
        {
            return fail(error_, std::string(what) + " has invalid UTF-8");
        }
        value.assign(field);
        return true;
    }

    bool readBinary(std::string &value, std::size_t maxBytes, const char *what)
    {
        std::uint16_t length = 0;
        if (!readU16(length))
        {
            return false;
        }
        if (length > maxBytes)
        {
            return fail(error_, std::string(what) + " is too long");
        }
        if (position_ + length > body_.size())
        {
            return fail(error_, std::string("truncated ") + what);
        }
        value.assign(body_.substr(position_, length));
        position_ += length;
        return true;
    }

    bool readRemaining(std::string &value, std::size_t maxBytes, const char *what)
    {
        auto remaining = body_.size() - position_;
        if (remaining > maxBytes)
        {
            return fail(error_, std::string(what) + " is too long");
        }
        value.assign(body_.substr(position_));
        position_ = body_.size();
        return true;
    }

    bool atEnd() const
    {
        return position_ == body_.size();
    }

    bool requireEnd()
    {
        return atEnd() || fail(error_, "unexpected trailing bytes in MQTT packet");
    }

  private:
    std::string_view body_;
    std::size_t position_ = 0;
    const Limits &limits_;
    std::string *error_;
};

bool appendString(std::string &out, std::string_view value, bool utf8, const char *what,
                  std::string *error)
{
    if (value.size() > 65535)
    {
        return fail(error, std::string(what) + " is too long");
    }
    if (utf8 && !validUtf8(value))
    {
        return fail(error, std::string(what) + " has invalid UTF-8");
    }
    out.push_back(static_cast<char>((value.size() >> 8) & 0xff));
    out.push_back(static_cast<char>(value.size() & 0xff));
    out.append(value);
    return true;
}

void appendU16(std::string &out, std::uint16_t value)
{
    out.push_back(static_cast<char>(value >> 8));
    out.push_back(static_cast<char>(value & 0xff));
}

void encodeRemainingLength(std::size_t value, std::string &out)
{
    do
    {
        auto byte = static_cast<std::uint8_t>(value % 128);
        value /= 128;
        if (value > 0)
        {
            byte |= 0x80;
        }
        out.push_back(static_cast<char>(byte));
    } while (value > 0);
}

bool parseConnect(Reader &reader, Packet &packet, const Limits &limits, std::string *error)
{
    if (!reader.readString(packet.protocolName, "protocol name"))
    {
        return false;
    }
    if (packet.protocolName != "MQTT")
    {
        return fail(error, "unsupported MQTT protocol name");
    }

    if (!reader.readU8(packet.protocolLevel))
    {
        return false;
    }
    if (packet.protocolLevel != 4)
    {
        return fail(error, "unsupported MQTT protocol level");
    }

    std::uint8_t connectFlags = 0;
    if (!reader.readU8(connectFlags))
    {
        return false;
    }
    if ((connectFlags & 0x01) != 0)
    {
        return fail(error, "reserved CONNECT flag is set");
    }

    packet.cleanSession = (connectFlags & 0x02) != 0;
    packet.willFlag = (connectFlags & 0x04) != 0;
    packet.willQos = static_cast<std::uint8_t>((connectFlags >> 3) & 0x03);
    packet.willRetain = (connectFlags & 0x20) != 0;
    packet.hasPassword = (connectFlags & 0x40) != 0;
    packet.hasUsername = (connectFlags & 0x80) != 0;

    if (packet.willQos > 2)
    {
        return fail(error, "invalid will QoS");
    }
    if (!packet.willFlag && (packet.willQos != 0 || packet.willRetain))
    {
        return fail(error, "will QoS/retain set without will flag");
    }
    if (packet.hasPassword && !packet.hasUsername)
    {
        return fail(error, "password flag requires username flag");
    }

    if (!reader.readU16(packet.keepAlive))
    {
        return false;
    }
    if (!reader.readString(packet.clientId, "client id"))
    {
        return false;
    }
    if (packet.clientId.empty() && !packet.cleanSession)
    {
        // Without a clean session the broker must be able to resume state, so
        // an empty client id would be ambiguous.
        return fail(error, "empty client id requires a clean session");
    }

    if (packet.willFlag)
    {
        if (!reader.readString(packet.willTopic, "will topic"))
        {
            return false;
        }
        if (!validTopicName(packet.willTopic))
        {
            return fail(error, "invalid will topic");
        }
        if (!reader.readBinary(packet.willPayload, limits.maxPayloadBytes, "will payload"))
        {
            return false;
        }
    }

    if (packet.hasUsername && !reader.readString(packet.username, "username"))
    {
        return false;
    }
    if (packet.hasPassword && !reader.readBinary(packet.password, limits.maxPayloadBytes, "password"))
    {
        return false;
    }

    return reader.requireEnd();
}

bool parseConnack(Reader &reader, Packet &packet, std::string *error)
{
    std::uint8_t ackFlags = 0;
    if (!reader.readU8(ackFlags) || !reader.readU8(packet.returnCode))
    {
        return false;
    }
    if ((ackFlags & 0xfe) != 0)
    {
        return fail(error, "invalid CONNACK acknowledge flags");
    }
    if (packet.returnCode > 5)
    {
        return fail(error, "invalid CONNACK return code");
    }
    packet.sessionPresent = (ackFlags & 0x01) != 0;
    return reader.requireEnd();
}

bool parsePublish(Reader &reader, Packet &packet, const Limits &limits, std::string *error)
{
    packet.dup = (packet.flags & 0x08) != 0;
    packet.qos = static_cast<std::uint8_t>((packet.flags >> 1) & 0x03);
    packet.retain = (packet.flags & 0x01) != 0;

    if (packet.qos == 3)
    {
        // QoS is two bits but value 3 is reserved, not "best effort of 3".
        return fail(error, "invalid PUBLISH QoS");
    }
    if (packet.qos == 0 && packet.dup)
    {
        // A QoS 0 message is never retransmitted, so DUP is meaningless and
        // indicates a malformed or malicious sender.
        return fail(error, "DUP is not allowed for QoS 0");
    }

    if (!reader.readString(packet.topic, "topic"))
    {
        return false;
    }
    if (!validTopicName(packet.topic))
    {
        return fail(error, "invalid PUBLISH topic");
    }

    if (packet.qos > 0)
    {
        if (!reader.readU16(packet.packetId))
        {
            return false;
        }
        if (packet.packetId == 0)
        {
            return fail(error, "PUBLISH packet id must be non-zero");
        }
    }

    return reader.readRemaining(packet.payload, limits.maxPayloadBytes, "payload");
}

bool parseAck(Reader &reader, Packet &packet, std::uint8_t expectedFlags, std::string *error)
{
    if (packet.flags != expectedFlags)
    {
        return fail(error, "invalid fixed-header flags for acknowledgement");
    }
    if (!reader.readU16(packet.packetId))
    {
        return false;
    }
    if (packet.packetId == 0)
    {
        return fail(error, "packet id must be non-zero");
    }
    return reader.requireEnd();
}

bool parseSubscribe(Reader &reader, Packet &packet, const Limits &limits, std::string *error)
{
    if (packet.flags != 0x02)
    {
        return fail(error, "invalid fixed-header flags for SUBSCRIBE");
    }
    if (!reader.readU16(packet.packetId))
    {
        return false;
    }
    if (packet.packetId == 0)
    {
        return fail(error, "SUBSCRIBE packet id must be non-zero");
    }

    while (!reader.atEnd())
    {
        if (packet.topics.size() >= limits.maxTopics)
        {
            return fail(error, "too many topic filters");
        }

        TopicFilter filter;
        if (!reader.readString(filter.topic, "topic filter"))
        {
            return false;
        }
        if (!validTopicFilter(filter.topic))
        {
            return fail(error, "invalid topic filter");
        }
        if (!reader.readU8(filter.qos))
        {
            return false;
        }
        if (filter.qos > 2)
        {
            return fail(error, "invalid requested QoS");
        }
        packet.topics.push_back(std::move(filter));
    }

    if (packet.topics.empty())
    {
        return fail(error, "SUBSCRIBE has no topic filters");
    }
    return true;
}

bool parseSuback(Reader &reader, Packet &packet, const Limits &limits, std::string *error)
{
    if (packet.flags != 0)
    {
        return fail(error, "invalid fixed-header flags for SUBACK");
    }
    if (!reader.readU16(packet.packetId))
    {
        return false;
    }
    if (packet.packetId == 0)
    {
        return fail(error, "SUBACK packet id must be non-zero");
    }

    while (!reader.atEnd())
    {
        std::uint8_t code = 0;
        if (!reader.readU8(code))
        {
            return false;
        }
        if (code != 0 && code != 1 && code != 2 && code != 0x80)
        {
            return fail(error, "invalid SUBACK return code");
        }
        if (packet.returnCodes.size() >= limits.maxTopics)
        {
            return fail(error, "too many SUBACK return codes");
        }
        packet.returnCodes.push_back(code);
    }

    if (packet.returnCodes.empty())
    {
        return fail(error, "SUBACK has no return codes");
    }
    return true;
}

bool parseUnsubscribe(Reader &reader, Packet &packet, const Limits &limits, std::string *error)
{
    if (packet.flags != 0x02)
    {
        return fail(error, "invalid fixed-header flags for UNSUBSCRIBE");
    }
    if (!reader.readU16(packet.packetId))
    {
        return false;
    }
    if (packet.packetId == 0)
    {
        return fail(error, "UNSUBSCRIBE packet id must be non-zero");
    }

    while (!reader.atEnd())
    {
        if (packet.topics.size() >= limits.maxTopics)
        {
            return fail(error, "too many topic filters");
        }

        TopicFilter filter;
        if (!reader.readString(filter.topic, "topic filter"))
        {
            return false;
        }
        if (!validTopicFilter(filter.topic))
        {
            return fail(error, "invalid topic filter");
        }
        packet.topics.push_back(std::move(filter));
    }

    if (packet.topics.empty())
    {
        return fail(error, "UNSUBSCRIBE has no topic filters");
    }
    return true;
}

bool parseUnsuback(Reader &reader, Packet &packet, std::string *error)
{
    if (packet.flags != 0)
    {
        return fail(error, "invalid fixed-header flags for UNSUBACK");
    }
    if (!reader.readU16(packet.packetId))
    {
        return false;
    }
    if (packet.packetId == 0)
    {
        return fail(error, "UNSUBACK packet id must be non-zero");
    }
    return reader.requireEnd();
}

bool parseEmpty(Reader &reader, Packet &packet, std::string *error)
{
    if (packet.flags != 0)
    {
        return fail(error, "invalid fixed-header flags");
    }
    return reader.requireEnd();
}

bool parseBody(std::string_view body, Packet &packet, const Limits &limits, std::string *error)
{
    Reader reader(body, limits, error);
    switch (packet.type)
    {
    case Type::Connect:
        if (packet.flags != 0)
        {
            return fail(error, "invalid fixed-header flags for CONNECT");
        }
        return parseConnect(reader, packet, limits, error);
    case Type::Connack:
        if (packet.flags != 0)
        {
            return fail(error, "invalid fixed-header flags for CONNACK");
        }
        return parseConnack(reader, packet, error);
    case Type::Publish:
        return parsePublish(reader, packet, limits, error);
    case Type::Puback:
        return parseAck(reader, packet, 0, error);
    case Type::Pubrec:
        return parseAck(reader, packet, 0, error);
    case Type::Pubrel:
        return parseAck(reader, packet, 0x02, error);
    case Type::Pubcomp:
        return parseAck(reader, packet, 0, error);
    case Type::Subscribe:
        return parseSubscribe(reader, packet, limits, error);
    case Type::Suback:
        return parseSuback(reader, packet, limits, error);
    case Type::Unsubscribe:
        return parseUnsubscribe(reader, packet, limits, error);
    case Type::Unsuback:
        return parseUnsuback(reader, packet, error);
    case Type::Pingreq:
    case Type::Pingresp:
    case Type::Disconnect:
        return parseEmpty(reader, packet, error);
    default:
        return fail(error, "unsupported MQTT packet type");
    }
}

bool serializeConnect(const Packet &packet, std::string &body, std::string *error)
{
    auto protocolName = packet.protocolName.empty() ? std::string("MQTT") : packet.protocolName;
    auto protocolLevel = packet.protocolLevel == 0 ? std::uint8_t{4} : packet.protocolLevel;
    if (protocolName != "MQTT" || protocolLevel != 4)
    {
        return fail(error, "serialization supports MQTT 3.1.1 only");
    }
    if (packet.willQos > 2)
    {
        return fail(error, "invalid will QoS");
    }
    if (!packet.willFlag && (packet.willQos != 0 || packet.willRetain))
    {
        return fail(error, "will QoS/retain set without will flag");
    }
    if (packet.hasPassword && !packet.hasUsername)
    {
        return fail(error, "password flag requires username flag");
    }
    if (packet.clientId.empty() && !packet.cleanSession)
    {
        // Same rule as the parser: persistence requires an identity.
        return fail(error, "empty client id requires a clean session");
    }

    std::uint8_t connectFlags = 0;
    if (packet.cleanSession)
    {
        connectFlags |= 0x02;
    }
    if (packet.willFlag)
    {
        connectFlags |= 0x04;
        connectFlags |= static_cast<std::uint8_t>((packet.willQos & 0x03) << 3);
        if (packet.willRetain)
        {
            connectFlags |= 0x20;
        }
    }
    if (packet.hasPassword)
    {
        connectFlags |= 0x40;
    }
    if (packet.hasUsername)
    {
        connectFlags |= 0x80;
    }

    if (!appendString(body, protocolName, true, "protocol name", error))
    {
        return false;
    }
    body.push_back(static_cast<char>(protocolLevel));
    body.push_back(static_cast<char>(connectFlags));
    appendU16(body, packet.keepAlive);
    if (!appendString(body, packet.clientId, true, "client id", error))
    {
        return false;
    }
    if (packet.willFlag)
    {
        if (!validTopicName(packet.willTopic))
        {
            return fail(error, "invalid will topic");
        }
        if (!appendString(body, packet.willTopic, true, "will topic", error) ||
            !appendString(body, packet.willPayload, false, "will payload", error))
        {
            return false;
        }
    }
    if (packet.hasUsername && !appendString(body, packet.username, true, "username", error))
    {
        return false;
    }
    if (packet.hasPassword && !appendString(body, packet.password, false, "password", error))
    {
        return false;
    }
    return true;
}

bool serializePublish(const Packet &packet, std::uint8_t &flags, std::string &body, std::string *error)
{
    if (packet.qos > 2)
    {
        return fail(error, "invalid PUBLISH QoS");
    }
    if (packet.qos == 0 && packet.dup)
    {
        return fail(error, "DUP is not allowed for QoS 0");
    }
    if (!validTopicName(packet.topic))
    {
        return fail(error, "invalid PUBLISH topic");
    }
    if (packet.qos > 0 && packet.packetId == 0)
    {
        return fail(error, "PUBLISH packet id must be non-zero");
    }

    flags = static_cast<std::uint8_t>((packet.dup ? 0x08 : 0) | ((packet.qos & 0x03) << 1) |
                                      (packet.retain ? 0x01 : 0));
    if (!appendString(body, packet.topic, true, "topic", error))
    {
        return false;
    }
    if (packet.qos > 0)
    {
        appendU16(body, packet.packetId);
    }
    body.append(packet.payload);
    return true;
}

bool serializeTopicList(const Packet &packet, std::string &body, bool withQos, std::string *error)
{
    if (packet.packetId == 0)
    {
        return fail(error, "packet id must be non-zero");
    }
    if (packet.topics.empty())
    {
        return fail(error, "topic list is empty");
    }

    appendU16(body, packet.packetId);
    for (const auto &topic : packet.topics)
    {
        if (!validTopicFilter(topic.topic))
        {
            return fail(error, "invalid topic filter");
        }
        if (withQos && topic.qos > 2)
        {
            return fail(error, "invalid requested QoS");
        }
        if (!appendString(body, topic.topic, true, "topic filter", error))
        {
            return false;
        }
        if (withQos)
        {
            body.push_back(static_cast<char>(topic.qos));
        }
    }
    return true;
}
} // namespace

Status parse(std::string_view data, Packet &packet, std::size_t &consumed, std::string *error,
             const Limits &limits)
{
    consumed = 0;
    packet = Packet{};
    if (error != nullptr)
    {
        error->clear();
    }

    if (data.empty())
    {
        return Status::NeedMore;
    }

    std::size_t remainingLength = 0;
    std::size_t multiplier = 1;
    std::size_t position = 1;
    std::size_t lengthBytes = 0;
    // Remaining length is a base-128 varint with at most four bytes. Parsing
    // it byte-by-byte lets us return NeedMore without consuming partial input.
    while (true)
    {
        if (position >= data.size())
        {
            return Status::NeedMore;
        }

        auto byte = static_cast<std::uint8_t>(data[position++]);
        ++lengthBytes;
        remainingLength += static_cast<std::size_t>(byte & 0x7f) * multiplier;
        if ((byte & 0x80) == 0)
        {
            break;
        }
        if (lengthBytes == 4)
        {
            fail(error, "malformed MQTT remaining length");
            return Status::Error;
        }
        multiplier *= 128;
    }

    if (lengthBytes > 1 && (static_cast<std::uint8_t>(data[position - 1]) & 0x7f) == 0)
    {
        // MQTT requires the shortest encoding; a trailing zero continuation is
        // a classic parsing-differential bug, so reject it up front.
        fail(error, "non-minimal MQTT remaining length");
        return Status::Error;
    }
    if (remainingLength > limits.maxRemainingLength)
    {
        fail(error, "MQTT packet is too large");
        return Status::Error;
    }

    auto total = position + remainingLength;
    if (data.size() < total)
    {
        return Status::NeedMore;
    }
    if (total > limits.maxPacketBytes)
    {
        fail(error, "MQTT packet exceeds size limit");
        return Status::Error;
    }

    auto typeValue = static_cast<std::uint8_t>(data[0]) >> 4;
    if (typeValue == 0 || typeValue > 14)
    {
        fail(error, "invalid MQTT packet type");
        return Status::Error;
    }

    packet.type = static_cast<Type>(typeValue);
    packet.flags = static_cast<std::uint8_t>(data[0] & 0x0f);
    if (!parseBody(data.substr(position, remainingLength), packet, limits, error))
    {
        packet = Packet{};
        return Status::Error;
    }

    consumed = total;
    return Status::Complete;
}

bool serialize(const Packet &packet, std::string &out, std::string *error)
{
    out.clear();
    if (error != nullptr)
    {
        error->clear();
    }

    std::string body;
    std::uint8_t flags = 0;

    switch (packet.type)
    {
    case Type::Connect:
        if (!serializeConnect(packet, body, error))
        {
            return false;
        }
        break;
    case Type::Connack:
        if (packet.returnCode > 5)
        {
            return fail(error, "invalid CONNACK return code");
        }
        body.push_back(static_cast<char>(packet.sessionPresent ? 0x01 : 0x00));
        body.push_back(static_cast<char>(packet.returnCode));
        break;
    case Type::Publish:
        if (!serializePublish(packet, flags, body, error))
        {
            return false;
        }
        break;
    case Type::Puback:
    case Type::Pubrec:
    case Type::Pubcomp:
        if (packet.packetId == 0)
        {
            return fail(error, "packet id must be non-zero");
        }
        appendU16(body, packet.packetId);
        break;
    case Type::Pubrel:
        if (packet.packetId == 0)
        {
            return fail(error, "packet id must be non-zero");
        }
        flags = 0x02;
        appendU16(body, packet.packetId);
        break;
    case Type::Subscribe:
        flags = 0x02;
        if (!serializeTopicList(packet, body, true, error))
        {
            return false;
        }
        break;
    case Type::Suback:
        if (packet.packetId == 0)
        {
            return fail(error, "packet id must be non-zero");
        }
        if (packet.returnCodes.empty())
        {
            return fail(error, "SUBACK has no return codes");
        }
        appendU16(body, packet.packetId);
        for (auto code : packet.returnCodes)
        {
            if (code != 0 && code != 1 && code != 2 && code != 0x80)
            {
                return fail(error, "invalid SUBACK return code");
            }
            body.push_back(static_cast<char>(code));
        }
        break;
    case Type::Unsubscribe:
        flags = 0x02;
        if (!serializeTopicList(packet, body, false, error))
        {
            return false;
        }
        break;
    case Type::Unsuback:
        if (packet.packetId == 0)
        {
            return fail(error, "packet id must be non-zero");
        }
        appendU16(body, packet.packetId);
        break;
    case Type::Pingreq:
    case Type::Pingresp:
    case Type::Disconnect:
        break;
    default:
        return fail(error, "unsupported MQTT packet type");
    }

    if (body.size() > 268435455u)
    {
        return fail(error, "MQTT packet is too large");
    }

    std::string packetBytes;
    packetBytes.reserve(body.size() + 5);
    packetBytes.push_back(static_cast<char>((static_cast<std::uint8_t>(packet.type) << 4) | flags));
    encodeRemainingLength(body.size(), packetBytes);
    packetBytes.append(body);
    out = std::move(packetBytes);
    return true;
}
} // namespace mqtt
