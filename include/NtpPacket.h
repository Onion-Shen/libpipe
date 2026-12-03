#ifndef LIBPIPE_NTP_PACKET_H
#define LIBPIPE_NTP_PACKET_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ntp
{
/// NTP packets are fixed-size 48-byte headers; extensions are not decoded.
inline constexpr std::size_t kPacketSize = 48;

/// Seconds between the NTP epoch (1900-01-01) and the Unix epoch (1970-01-01).
inline constexpr std::uint32_t kUnixEpochOffset = 2208988800u;

/**
 * 64-bit NTP timestamp: 32 bits of seconds since 1900 plus a 32-bit binary
 * fraction of a second (`fraction / 2^32` seconds).
 */
struct Timestamp
{
    std::uint32_t seconds = 0;
    std::uint32_t fraction = 0;

    bool operator==(const Timestamp &other) const
    {
        return seconds == other.seconds && fraction == other.fraction;
    }
};

/**
 * Decoded NTPv3/v4 packet header (RFC 5905 section 7.3).
 *
 * All integer fields use host byte order after parsing; `serialize()` puts
 * them back into network byte order. `rootDelay` and `rootDispersion` are
 * kept as their raw 16.16 fixed-point encodings, while `poll` and `precision`
 * are signed 8-bit quantities.
 */
struct Packet
{
    std::uint8_t leap = 0;    ///< 2-bit leap indicator (0..3)
    std::uint8_t version = 4; ///< 3-bit version (this codec accepts 1..4)
    std::uint8_t mode = 3;    ///< 3-bit mode (0 is reserved and rejected)
    std::uint8_t stratum = 0;
    std::int8_t poll = 0;
    std::int8_t precision = 0;
    std::uint32_t rootDelay = 0;
    std::uint32_t rootDispersion = 0;
    std::uint32_t referenceId = 0;
    Timestamp reference;
    Timestamp origin;
    Timestamp receive;
    Timestamp transmit;
};

/**
 * Decodes a packet from network byte order.
 *
 * `size` must be at least `kPacketSize`; trailing bytes (MACs or extension
 * fields) are ignored. Version 0 or 5+, reserved mode 0, and truncated
 * buffers are rejected with `false` and an error string. Never throws.
 */
bool parse(const void *data, std::size_t size, Packet &packet, std::string *error = nullptr);

/// Encodes a packet as exactly 48 bytes in network byte order.
std::vector<std::uint8_t> serialize(const Packet &packet);

/**
 * Converts a Unix timestamp to an NTP timestamp.
 *
 * Seconds before the NTP epoch clamp to 0 and values after 2^32-1 seconds
 * clamp to the maximum, so the conversion never wraps. Nanoseconds outside
 * [0, 999999999] are clamped to 999999999.
 */
Timestamp fromUnixTime(std::int64_t seconds, std::uint32_t nanoseconds);

/**
 * Converts an NTP timestamp to Unix seconds plus nanoseconds.
 *
 * The fraction is truncated (not rounded) to nanoseconds; the result is
 * always representable because the seconds field is unsigned 32-bit.
 */
void toUnixTime(const Timestamp &timestamp, std::int64_t &seconds, std::uint32_t &nanoseconds);
} // namespace ntp

#endif
