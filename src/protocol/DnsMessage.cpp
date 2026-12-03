#include "DnsMessage.h"

#include <charconv>
#include <string>
#include <utility>

namespace dns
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

std::uint16_t readU16(std::string_view data, std::size_t position)
{
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(static_cast<unsigned char>(data[position])) << 8) |
                                      static_cast<std::uint16_t>(static_cast<unsigned char>(data[position + 1])));
}

std::uint32_t readU32(std::string_view data, std::size_t position)
{
    return (static_cast<std::uint32_t>(static_cast<unsigned char>(data[position])) << 24) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(data[position + 1])) << 16) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(data[position + 2])) << 8) |
           static_cast<std::uint32_t>(static_cast<unsigned char>(data[position + 3]));
}

bool readName(std::string_view message, std::size_t &position, std::string &name, const Limits &limits,
              std::string *error)
{
    std::size_t cursor = position;
    std::size_t nameBytes = 0;
    std::size_t jumps = 0;
    bool followedPointer = false;
    name.clear();

    while (true)
    {
        if (cursor >= message.size())
        {
            return fail(error, "truncated DNS name");
        }

        auto length = static_cast<unsigned char>(message[cursor]);
        if ((length & 0xc0) == 0xc0)
        {
            if (cursor + 1 >= message.size())
            {
                return fail(error, "truncated DNS compression pointer");
            }
            auto pointer = static_cast<std::size_t>(((length & 0x3f) << 8) |
                                                    static_cast<unsigned char>(message[cursor + 1]));
            if (pointer >= message.size())
            {
                return fail(error, "DNS compression pointer out of range");
            }
            if (!followedPointer)
            {
                position = cursor + 2;
                followedPointer = true;
            }
            if (++jumps > 64)
            {
                return fail(error, "DNS compression pointer loop");
            }
            cursor = pointer;
            continue;
        }
        if ((length & 0xc0) != 0)
        {
            return fail(error, "invalid DNS label length");
        }

        ++cursor;
        if (length == 0)
        {
            if (!followedPointer)
            {
                position = cursor;
            }
            return true;
        }

        if (cursor + length > message.size())
        {
            return fail(error, "truncated DNS label");
        }
        nameBytes += length + 1;
        if (nameBytes > limits.maxNameLength)
        {
            return fail(error, "DNS name exceeds limit");
        }
        if (!name.empty())
        {
            name.push_back('.');
        }
        name.append(message.substr(cursor, length));
        cursor += length;
    }
}

std::string formatIpv4(std::string_view data, std::size_t position)
{
    std::string address;
    for (std::size_t index = 0; index < 4; ++index)
    {
        if (index != 0)
        {
            address.push_back('.');
        }
        address += std::to_string(static_cast<unsigned int>(static_cast<unsigned char>(data[position + index])));
    }
    return address;
}

std::string hexGroup(std::uint16_t value)
{
    char buffer[4];
    auto result = std::to_chars(buffer, buffer + 4, value, 16);
    return std::string(buffer, result.ptr);
}

std::string formatIpv6(std::string_view data, std::size_t position)
{
    std::uint16_t groups[8] = {};
    for (std::size_t index = 0; index < 8; ++index)
    {
        groups[index] = readU16(data, position + index * 2);
    }

    std::size_t bestStart = 8;
    std::size_t bestLength = 0;
    std::size_t index = 0;
    while (index < 8)
    {
        if (groups[index] != 0)
        {
            ++index;
            continue;
        }
        auto end = index;
        while (end < 8 && groups[end] == 0)
        {
            ++end;
        }
        if (end - index > bestLength)
        {
            bestLength = end - index;
            bestStart = index;
        }
        index = end;
    }
    if (bestLength < 2)
    {
        bestStart = 8;
        bestLength = 0;
    }

    std::string address;
    for (std::size_t groupIndex = 0; groupIndex < 8; ++groupIndex)
    {
        if (groupIndex == bestStart)
        {
            address += "::";
            groupIndex += bestLength - 1;
            continue;
        }
        if (!address.empty() && address.back() != ':')
        {
            address.push_back(':');
        }
        address += hexGroup(groups[groupIndex]);
    }
    return address;
}

bool parseRdata(std::string_view message, Record &record, std::size_t start, std::size_t end, const Limits &limits,
                std::string *error)
{
    auto size = end - start;
    switch (record.type)
    {
    case kTypeA:
        if (size != 4)
        {
            return fail(error, "invalid DNS A RDATA length");
        }
        record.text = formatIpv4(message, start);
        return true;
    case kTypeAAAA:
        if (size != 16)
        {
            return fail(error, "invalid DNS AAAA RDATA length");
        }
        record.text = formatIpv6(message, start);
        return true;
    case kTypeCNAME:
    case kTypeNS:
    case kTypePTR:
    {
        std::size_t cursor = start;
        if (!readName(message, cursor, record.text, limits, error))
        {
            return false;
        }
        if (cursor != end)
        {
            return fail(error, "invalid DNS name RDATA");
        }
        return true;
    }
    case kTypeMX:
    {
        if (size < 3)
        {
            return fail(error, "invalid DNS MX RDATA length");
        }
        record.preference = readU16(message, start);
        std::size_t cursor = start + 2;
        if (!readName(message, cursor, record.text, limits, error))
        {
            return false;
        }
        if (cursor != end)
        {
            return fail(error, "invalid DNS MX RDATA");
        }
        return true;
    }
    case kTypeSRV:
    {
        if (size < 7)
        {
            return fail(error, "invalid DNS SRV RDATA length");
        }
        record.priority = readU16(message, start);
        record.weight = readU16(message, start + 2);
        record.port = readU16(message, start + 4);
        std::size_t cursor = start + 6;
        if (!readName(message, cursor, record.text, limits, error))
        {
            return false;
        }
        if (cursor != end)
        {
            return fail(error, "invalid DNS SRV RDATA");
        }
        return true;
    }
    case kTypeTXT:
    {
        std::size_t cursor = start;
        while (cursor < end)
        {
            auto length = static_cast<std::size_t>(static_cast<unsigned char>(message[cursor]));
            ++cursor;
            if (cursor + length > end)
            {
                return fail(error, "truncated DNS TXT string");
            }
            record.strings.emplace_back(message.substr(cursor, length));
            cursor += length;
            if (record.strings.size() > limits.maxTxtStrings)
            {
                return fail(error, "too many DNS TXT strings");
            }
        }
        return true;
    }
    case kTypeSOA:
    {
        std::size_t cursor = start;
        if (!readName(message, cursor, record.mname, limits, error))
        {
            return false;
        }
        if (!readName(message, cursor, record.rname, limits, error))
        {
            return false;
        }
        if (cursor > end || end - cursor != 20)
        {
            return fail(error, "invalid DNS SOA RDATA length");
        }
        record.serial = readU32(message, cursor);
        record.refresh = readU32(message, cursor + 4);
        record.retry = readU32(message, cursor + 8);
        record.expire = readU32(message, cursor + 12);
        record.minimum = readU32(message, cursor + 16);
        return true;
    }
    default:
        return true;
    }
}
} // namespace

bool parseMessage(std::string_view message, Message &out, std::string *error, const Limits &limits)
{
    if (error != nullptr)
    {
        error->clear();
    }
    if (message.size() < 12)
    {
        return fail(error, "DNS message is shorter than the header");
    }

    Message parsed;
    parsed.header.id = readU16(message, 0);
    auto flags = readU16(message, 2);
    parsed.header.isResponse = (flags & 0x8000u) != 0;
    parsed.header.opcode = static_cast<std::uint8_t>((flags >> 11) & 0x0fu);
    parsed.header.authoritative = (flags & 0x0400u) != 0;
    parsed.header.truncated = (flags & 0x0200u) != 0;
    parsed.header.recursionDesired = (flags & 0x0100u) != 0;
    parsed.header.recursionAvailable = (flags & 0x0080u) != 0;
    parsed.header.authenticatedData = (flags & 0x0020u) != 0;
    parsed.header.checkingDisabled = (flags & 0x0010u) != 0;
    parsed.header.rcode = static_cast<std::uint8_t>(flags & 0x000fu);
    parsed.header.questionCount = readU16(message, 4);
    parsed.header.answerCount = readU16(message, 6);
    parsed.header.authorityCount = readU16(message, 8);
    parsed.header.additionalCount = readU16(message, 10);

    if (static_cast<std::size_t>(parsed.header.questionCount) > limits.maxQuestions)
    {
        return fail(error, "DNS question count exceeds limit");
    }
    auto recordCount = static_cast<std::size_t>(parsed.header.answerCount) +
                       static_cast<std::size_t>(parsed.header.authorityCount) +
                       static_cast<std::size_t>(parsed.header.additionalCount);
    if (recordCount > limits.maxRecords)
    {
        return fail(error, "DNS record count exceeds limit");
    }

    std::size_t position = 12;
    parsed.questions.reserve(parsed.header.questionCount);
    for (std::uint16_t index = 0; index < parsed.header.questionCount; ++index)
    {
        Question question;
        if (!readName(message, position, question.name, limits, error))
        {
            return false;
        }
        if (position > message.size() || message.size() - position < 4)
        {
            return fail(error, "truncated DNS question");
        }
        question.type = readU16(message, position);
        question.klass = readU16(message, position + 2);
        position += 4;
        parsed.questions.push_back(std::move(question));
    }

    auto parseSection = [&](std::uint16_t count, std::vector<Record> &records, const char *section) -> bool {
        records.reserve(count);
        for (std::uint16_t index = 0; index < count; ++index)
        {
            Record record;
            if (!readName(message, position, record.name, limits, error))
            {
                return false;
            }
            if (position > message.size() || message.size() - position < 10)
            {
                return fail(error, std::string("truncated DNS ") + section + " record");
            }
            record.type = readU16(message, position);
            record.klass = readU16(message, position + 2);
            record.ttl = readU32(message, position + 4);
            auto dataLength = static_cast<std::size_t>(readU16(message, position + 8));
            position += 10;
            if (dataLength > message.size() - position)
            {
                return fail(error, std::string("truncated DNS ") + section + " RDATA");
            }

            auto dataStart = position;
            auto dataEnd = dataStart + dataLength;
            record.rdata.resize(dataLength);
            for (std::size_t byte = 0; byte < dataLength; ++byte)
            {
                record.rdata[byte] = static_cast<std::uint8_t>(static_cast<unsigned char>(message[dataStart + byte]));
            }
            if (!parseRdata(message, record, dataStart, dataEnd, limits, error))
            {
                return false;
            }
            position = dataEnd;
            records.push_back(std::move(record));
        }
        return true;
    };

    if (!parseSection(parsed.header.answerCount, parsed.answers, "answer"))
    {
        return false;
    }
    if (!parseSection(parsed.header.authorityCount, parsed.authority, "authority"))
    {
        return false;
    }
    if (!parseSection(parsed.header.additionalCount, parsed.additional, "additional"))
    {
        return false;
    }

    out = std::move(parsed);
    return true;
}

const char *recordTypeName(std::uint16_t type) noexcept
{
    switch (type)
    {
    case kTypeA:
        return "A";
    case kTypeNS:
        return "NS";
    case kTypeCNAME:
        return "CNAME";
    case kTypeSOA:
        return "SOA";
    case kTypePTR:
        return "PTR";
    case kTypeMX:
        return "MX";
    case kTypeTXT:
        return "TXT";
    case kTypeAAAA:
        return "AAAA";
    case kTypeSRV:
        return "SRV";
    case kTypeOPT:
        return "OPT";
    default:
        return "Unknown";
    }
}
} // namespace dns
