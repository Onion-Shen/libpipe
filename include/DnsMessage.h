#ifndef LIBPIPE_DNS_MESSAGE_H
#define LIBPIPE_DNS_MESSAGE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dns
{
inline constexpr std::uint16_t kTypeA = 1;
inline constexpr std::uint16_t kTypeNS = 2;
inline constexpr std::uint16_t kTypeCNAME = 5;
inline constexpr std::uint16_t kTypeSOA = 6;
inline constexpr std::uint16_t kTypePTR = 12;
inline constexpr std::uint16_t kTypeMX = 15;
inline constexpr std::uint16_t kTypeTXT = 16;
inline constexpr std::uint16_t kTypeAAAA = 28;
inline constexpr std::uint16_t kTypeSRV = 33;
inline constexpr std::uint16_t kTypeOPT = 41;

struct Header
{
    std::uint16_t id = 0;
    bool isResponse = false;
    std::uint8_t opcode = 0;
    bool authoritative = false;
    bool truncated = false;
    bool recursionDesired = false;
    bool recursionAvailable = false;
    bool authenticatedData = false;
    bool checkingDisabled = false;
    std::uint8_t rcode = 0;
    std::uint16_t questionCount = 0;
    std::uint16_t answerCount = 0;
    std::uint16_t authorityCount = 0;
    std::uint16_t additionalCount = 0;
};

struct Question
{
    std::string name;
    std::uint16_t type = 0;
    std::uint16_t klass = 0;
};

struct Record
{
    std::string name;
    std::uint16_t type = 0;
    std::uint16_t klass = 0;
    std::uint32_t ttl = 0;
    /// A/AAAA textual address, CNAME/NS/PTR target, MX/SRV target host.
    std::string text;
    std::uint16_t preference = 0; // MX
    std::uint16_t priority = 0;   // SRV
    std::uint16_t weight = 0;     // SRV
    std::uint16_t port = 0;       // SRV
    /// TXT payload chunks.
    std::vector<std::string> strings;
    /// SOA fields.
    std::string mname;
    std::string rname;
    std::uint32_t serial = 0;
    std::uint32_t refresh = 0;
    std::uint32_t retry = 0;
    std::uint32_t expire = 0;
    std::uint32_t minimum = 0;
    /// Raw RDATA as received; names here may still be compressed.
    std::vector<std::uint8_t> rdata;
};

struct Message
{
    Header header;
    std::vector<Question> questions;
    std::vector<Record> answers;
    std::vector<Record> authority;
    std::vector<Record> additional;
};

struct Limits
{
    std::size_t maxQuestions = 1024;
    std::size_t maxRecords = 4096;
    std::size_t maxNameLength = 255;
    std::size_t maxTxtStrings = 256;
};

/// Parses a DNS message (RFC 1035 wire format) without the TCP length prefix.
/// Names are decompressed for questions and for record fields; unknown record
/// types keep only their raw RDATA.
bool parseMessage(std::string_view message, Message &out, std::string *error = nullptr,
                  const Limits &limits = Limits{});

const char *recordTypeName(std::uint16_t type) noexcept;
} // namespace dns

#endif
