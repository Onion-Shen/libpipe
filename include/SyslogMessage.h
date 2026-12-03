#ifndef LIBPIPE_SYSLOG_MESSAGE_H
#define LIBPIPE_SYSLOG_MESSAGE_H

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace syslog
{
/// One `name="value"` pair inside a structured-data element (RFC 5424).
struct StructuredDataParam
{
    std::string name;
    std::string value;
};

/// One `[id name="value" ...]` structured-data element (RFC 5424).
struct StructuredDataElement
{
    std::string id;
    std::vector<StructuredDataParam> params;
};

/**
 * A decoded syslog message.
 *
 * Both RFC 5424 and the older BSD/RFC 3164 format map onto the same struct:
 * - `facility` and `severity` come from `<PRI>` (`PRI / 8`, `PRI % 8`).
 * - `rfc5424` records which grammar produced the message.
 * - RFC 5424 NILVALUE (`-`) fields become empty strings; `version` is `"1"`
 *   for RFC 5424 and empty for RFC 3164.
 * - RFC 3164 has no structured data, so the vector stays empty; `appName`
 *   and `procId` are filled from `TAG` and `TAG[pid]:` respectively.
 * - `message` is the free-form remainder without its leading separator space.
 */
struct Message
{
    int facility = -1; ///< 0..23, derived from PRI
    int severity = -1; ///< 0..7, derived from PRI
    bool rfc5424 = false;
    std::string version;
    std::string timestamp;
    std::string hostname;
    std::string appName;
    std::string procId;
    std::string msgId;
    std::vector<StructuredDataElement> structuredData;
    std::string message;
};

/**
 * Limits for a single syslog line.
 *
 * `maxFields` bounds both the header field count and the number of structured
 * data elements; `maxSdParams` bounds parameters per element. `maxFieldBytes`
 * is applied to every header field, SD id, parameter name and parameter value.
 */
struct Limits
{
    std::size_t maxBytes = 64u * 1024u;
    std::size_t maxFields = 64;
    std::size_t maxFieldBytes = 4096;
    std::size_t maxSdParams = 64;
};

/**
 * Parses one syslog message.
 *
 * Format selection is based on the bytes after `<PRI>`: a leading `1 ` selects
 * RFC 5424, everything else must start with an RFC 3164 `Mmm dd hh:mm:ss`
 * timestamp. RFC 5424 structured data understands the `\"`, `\\` and `\]`
 * escapes and rejects any other escape. Unknown versions, PRI > 191,
 * malformed SD and truncated headers produce `false` plus a reason; parsing
 * never throws.
 */
bool parse(std::string_view text, Message &message, std::string *error = nullptr,
           const Limits &limits = Limits{});

/**
 * Serializes a message back to text.
 *
 * `rfc5424` selects RFC 5424; otherwise RFC 3164 is emitted. Empty fields use
 * NILVALUE for RFC 5424, and a missing facility/severity falls back to
 * facility 1 (`user`) / severity 5 (`notice`). Note that RFC 3164 has no
 * escaping mechanism, so CR/LF inside fields are the caller's responsibility.
 */
std::string format(const Message &message);
} // namespace syslog

#endif
