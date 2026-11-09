#include "WebSocketFrame.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace ws
{
namespace
{
ParseResult error(std::string message)
{
    ParseResult result;
    result.status = ParseStatus::Error;
    result.error = std::move(message);
    return result;
}

bool isKnownOpcode(std::uint8_t opcode)
{
    return opcode == 0x0 || opcode == 0x1 || opcode == 0x2 || opcode == 0x8 || opcode == 0x9 ||
           opcode == 0xA;
}

bool isControlOpcode(std::uint8_t opcode)
{
    return opcode >= 0x8;
}

void appendBigEndian16(std::string &out, std::uint64_t value)
{
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
    out.push_back(static_cast<char>(value & 0xFF));
}

void appendBigEndian64(std::string &out, std::uint64_t value)
{
    for (int shift = 56; shift >= 0; shift -= 8)
    {
        out.push_back(static_cast<char>((value >> shift) & 0xFF));
    }
}
} // namespace

ParseResult parseFrame(std::string_view data, bool requireMask, std::size_t maxPayload)
{
    if (data.size() < 2)
    {
        return {};
    }

    auto first = static_cast<std::uint8_t>(data[0]);
    auto second = static_cast<std::uint8_t>(data[1]);

    Frame frame;
    frame.fin = (first & 0x80) != 0;
    if ((first & 0x70) != 0)
    {
        return error("reserved bits must be zero");
    }

    auto rawOpcode = static_cast<std::uint8_t>(first & 0x0F);
    if (!isKnownOpcode(rawOpcode))
    {
        return error("unknown opcode");
    }
    frame.opcode = static_cast<Opcode>(rawOpcode);
    frame.masked = (second & 0x80) != 0;

    std::uint64_t payloadLength = second & 0x7F;
    std::size_t offset = 2;

    if (payloadLength == 126)
    {
        if (data.size() < 4)
        {
            return {};
        }
        payloadLength = (static_cast<std::uint64_t>(static_cast<std::uint8_t>(data[2])) << 8) |
                        static_cast<std::uint8_t>(data[3]);
        offset = 4;
    }
    else if (payloadLength == 127)
    {
        if (data.size() < 10)
        {
            return {};
        }
        payloadLength = 0;
        for (std::size_t i = 2; i < 10; ++i)
        {
            payloadLength = (payloadLength << 8) | static_cast<std::uint8_t>(data[i]);
        }
        if ((payloadLength & (1ull << 63)) != 0)
        {
            return error("payload length uses the reserved high bit");
        }
        offset = 10;
    }

    if (isControlOpcode(rawOpcode))
    {
        if (!frame.fin)
        {
            return error("control frames must not be fragmented");
        }
        if (payloadLength > kMaxControlPayload)
        {
            return error("control frame payload exceeds 125 bytes");
        }
    }

    if (payloadLength > maxPayload)
    {
        return error("frame payload exceeds limit");
    }

    if (requireMask && !frame.masked)
    {
        return error("client frames must be masked");
    }

    if (frame.masked)
    {
        if (data.size() < offset + 4)
        {
            return {};
        }
        std::copy_n(reinterpret_cast<const std::uint8_t *>(data.data() + offset), 4,
                    frame.maskKey.begin());
        offset += 4;
    }

    if (payloadLength > data.size() - offset)
    {
        return {};
    }

    frame.payload.assign(data.data() + offset, static_cast<std::size_t>(payloadLength));
    if (frame.masked)
    {
        for (std::size_t i = 0; i < frame.payload.size(); ++i)
        {
            frame.payload[i] = static_cast<char>(static_cast<std::uint8_t>(frame.payload[i]) ^
                                                 frame.maskKey[i % 4]);
        }
    }

    ParseResult result;
    result.status = ParseStatus::Complete;
    result.consumed = offset + static_cast<std::size_t>(payloadLength);
    result.frame = std::move(frame);
    return result;
}

std::string buildFrame(Opcode opcode, std::string_view payload, bool fin, bool mask,
                       std::array<std::uint8_t, 4> maskKey)
{
    std::string out;
    out.reserve(payload.size() + 14);

    out.push_back(static_cast<char>((fin ? 0x80 : 0x00) | static_cast<std::uint8_t>(opcode)));

    auto maskBit = static_cast<std::uint8_t>(mask ? 0x80 : 0x00);
    auto length = payload.size();
    if (length < 126)
    {
        out.push_back(static_cast<char>(maskBit | static_cast<std::uint8_t>(length)));
    }
    else if (length <= 0xFFFF)
    {
        out.push_back(static_cast<char>(maskBit | 126));
        appendBigEndian16(out, length);
    }
    else
    {
        out.push_back(static_cast<char>(maskBit | 127));
        appendBigEndian64(out, length);
    }

    if (mask)
    {
        for (auto value : maskKey)
        {
            out.push_back(static_cast<char>(value));
        }
        auto start = out.size();
        out.append(payload);
        for (std::size_t i = 0; i < length; ++i)
        {
            out[start + i] = static_cast<char>(static_cast<std::uint8_t>(payload[i]) ^ maskKey[i % 4]);
        }
    }
    else
    {
        out.append(payload);
    }

    return out;
}

std::string buildClosePayload(std::uint16_t code, std::string_view reason)
{
    if (code == 0 && reason.empty())
    {
        return {};
    }

    auto usableReason = std::min(reason.size(), kMaxControlPayload - 2);
    std::string payload;
    payload.reserve(2 + usableReason);
    appendBigEndian16(payload, code);
    payload.append(reason.substr(0, usableReason));
    return payload;
}

bool isValidUtf8(std::string_view data)
{
    std::size_t i = 0;
    while (i < data.size())
    {
        auto byte = static_cast<std::uint8_t>(data[i]);
        if (byte < 0x80)
        {
            ++i;
            continue;
        }

        std::size_t continuation = 0;
        std::uint32_t minimum = 0;
        std::uint32_t codepoint = 0;

        if ((byte & 0xE0) == 0xC0)
        {
            continuation = 1;
            minimum = 0x80;
            codepoint = byte & 0x1F;
        }
        else if ((byte & 0xF0) == 0xE0)
        {
            continuation = 2;
            minimum = 0x800;
            codepoint = byte & 0x0F;
        }
        else if ((byte & 0xF8) == 0xF0)
        {
            continuation = 3;
            minimum = 0x10000;
            codepoint = byte & 0x07;
        }
        else
        {
            return false;
        }

        if (continuation > data.size() - 1 - i)
        {
            return false;
        }

        for (std::size_t j = 1; j <= continuation; ++j)
        {
            auto next = static_cast<std::uint8_t>(data[i + j]);
            if ((next & 0xC0) != 0x80)
            {
                return false;
            }
            codepoint = (codepoint << 6) | (next & 0x3F);
        }

        if (codepoint < minimum || codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF))
        {
            return false;
        }

        i += continuation + 1;
    }
    return true;
}

bool isValidCloseCode(std::uint16_t code)
{
    if (code >= 3000 && code <= 4999)
    {
        return true;
    }
    switch (code)
    {
    case 1000:
    case 1001:
    case 1002:
    case 1003:
    case 1007:
    case 1008:
    case 1009:
    case 1010:
    case 1011:
        return true;
    default:
        return false;
    }
}
} // namespace ws
