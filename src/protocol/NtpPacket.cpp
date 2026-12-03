#include "NtpPacket.h"

namespace ntp
{
namespace
{
// NTP is defined on the wire as big-endian (network order); these helpers keep
// the byte-level conversion explicit instead of relying on packed structs,
// which would depend on compiler layout and host endianness.
std::uint32_t readU32(const std::uint8_t *data)
{
    return (static_cast<std::uint32_t>(data[0]) << 24) | (static_cast<std::uint32_t>(data[1]) << 16) |
           (static_cast<std::uint32_t>(data[2]) << 8) | static_cast<std::uint32_t>(data[3]);
}

void writeU32(std::uint8_t *data, std::uint32_t value)
{
    data[0] = static_cast<std::uint8_t>(value >> 24);
    data[1] = static_cast<std::uint8_t>(value >> 16);
    data[2] = static_cast<std::uint8_t>(value >> 8);
    data[3] = static_cast<std::uint8_t>(value);
}

Timestamp readTimestamp(const std::uint8_t *data)
{
    return Timestamp{readU32(data), readU32(data + 4)};
}

void writeTimestamp(std::uint8_t *data, const Timestamp &timestamp)
{
    writeU32(data, timestamp.seconds);
    writeU32(data + 4, timestamp.fraction);
}

bool fail(std::string *error, const char *message)
{
    if (error != nullptr)
    {
        *error = message;
    }
    return false;
}
} // namespace

bool parse(const void *data, std::size_t size, Packet &packet, std::string *error)
{
    if (data == nullptr || size < kPacketSize)
    {
        return fail(error, "NTP packet is truncated");
    }

    const auto *bytes = static_cast<const std::uint8_t *>(data);
    auto flags = bytes[0];
    packet.leap = static_cast<std::uint8_t>(flags >> 6);
    packet.version = static_cast<std::uint8_t>((flags >> 3) & 0x07);
    packet.mode = static_cast<std::uint8_t>(flags & 0x07);

    if (packet.version < 1 || packet.version > 4)
    {
        return fail(error, "unsupported NTP version");
    }
    if (packet.mode == 0)
    {
        // Mode 0 is reserved; accepting it would let malformed traffic look
        // like a valid clock update.
        return fail(error, "invalid NTP mode");
    }

    packet.stratum = bytes[1];
    packet.poll = static_cast<std::int8_t>(bytes[2]);
    packet.precision = static_cast<std::int8_t>(bytes[3]);
    packet.rootDelay = readU32(bytes + 4);
    packet.rootDispersion = readU32(bytes + 8);
    packet.referenceId = readU32(bytes + 12);
    packet.reference = readTimestamp(bytes + 16);
    packet.origin = readTimestamp(bytes + 24);
    packet.receive = readTimestamp(bytes + 32);
    packet.transmit = readTimestamp(bytes + 40);
    return true;
}

std::vector<std::uint8_t> serialize(const Packet &packet)
{
    std::vector<std::uint8_t> out(kPacketSize, 0);
    out[0] = static_cast<std::uint8_t>(((packet.leap & 0x03) << 6) | ((packet.version & 0x07) << 3) |
                                       (packet.mode & 0x07));
    out[1] = packet.stratum;
    out[2] = static_cast<std::uint8_t>(packet.poll);
    out[3] = static_cast<std::uint8_t>(packet.precision);
    writeU32(out.data() + 4, packet.rootDelay);
    writeU32(out.data() + 8, packet.rootDispersion);
    writeU32(out.data() + 12, packet.referenceId);
    writeTimestamp(out.data() + 16, packet.reference);
    writeTimestamp(out.data() + 24, packet.origin);
    writeTimestamp(out.data() + 32, packet.receive);
    writeTimestamp(out.data() + 40, packet.transmit);
    return out;
}

Timestamp fromUnixTime(std::int64_t seconds, std::uint32_t nanoseconds)
{
    Timestamp timestamp;
    auto ntpSeconds = seconds + static_cast<std::int64_t>(kUnixEpochOffset);
    // The wire field is unsigned, so out-of-range times are clamped instead of
    // wrapping into a plausible-looking but wrong date.
    if (ntpSeconds <= 0)
    {
        timestamp.seconds = 0;
    }
    else if (ntpSeconds > 0xffffffffLL)
    {
        timestamp.seconds = 0xffffffffu;
    }
    else
    {
        timestamp.seconds = static_cast<std::uint32_t>(ntpSeconds);
    }

    if (nanoseconds >= 1000000000u)
    {
        nanoseconds = 999999999u;
    }
    // fraction = ns / 1e9 * 2^32, computed in 64 bits to avoid overflow.
    timestamp.fraction =
        static_cast<std::uint32_t>((static_cast<std::uint64_t>(nanoseconds) << 32) / 1000000000u);
    return timestamp;
}

void toUnixTime(const Timestamp &timestamp, std::int64_t &seconds, std::uint32_t &nanoseconds)
{
    seconds = static_cast<std::int64_t>(timestamp.seconds) - static_cast<std::int64_t>(kUnixEpochOffset);
    // Inverse of the encoding above; truncation keeps the result within the
    // nanosecond range without a rounding branch.
    nanoseconds =
        static_cast<std::uint32_t>((static_cast<std::uint64_t>(timestamp.fraction) * 1000000000u) >> 32);
}
} // namespace ntp
