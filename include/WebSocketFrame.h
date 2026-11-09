#ifndef LIBPIPE_WEBSOCKET_FRAME_H
#define LIBPIPE_WEBSOCKET_FRAME_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ws
{
enum class Opcode : std::uint8_t
{
    Continuation = 0x0,
    Text = 0x1,
    Binary = 0x2,
    Close = 0x8,
    Ping = 0x9,
    Pong = 0xA
};

inline constexpr std::size_t kMaxControlPayload = 125;
inline constexpr std::size_t kDefaultMaxPayload = 16u * 1024u * 1024u;

struct Frame
{
    bool fin = true;
    Opcode opcode = Opcode::Text;
    bool masked = false;
    std::array<std::uint8_t, 4> maskKey{};
    std::string payload;
};

enum class ParseStatus
{
    Incomplete = 0,
    Complete,
    Error
};

struct ParseResult
{
    ParseStatus status = ParseStatus::Incomplete;
    std::size_t consumed = 0;
    Frame frame;
    std::string error;
};

/// Parses one frame from `data`. requireMask enforces the client-to-server rule.
ParseResult parseFrame(std::string_view data, bool requireMask = true,
                       std::size_t maxPayload = kDefaultMaxPayload);

std::string buildFrame(Opcode opcode, std::string_view payload, bool fin = true, bool mask = false,
                       std::array<std::uint8_t, 4> maskKey = {});

std::string buildClosePayload(std::uint16_t code, std::string_view reason = {});

bool isValidUtf8(std::string_view data);
bool isValidCloseCode(std::uint16_t code);
} // namespace ws

#endif
