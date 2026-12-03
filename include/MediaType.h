#ifndef LIBPIPE_MEDIA_TYPE_H
#define LIBPIPE_MEDIA_TYPE_H

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mime
{
/**
 * Limits for a single media type value.
 *
 * Parsing is intentionally strict because the same helper is used on
 * Content-Type / Content-Disposition headers from untrusted peers.
 */
struct MediaTypeLimits
{
    std::size_t maxLength = 8192;   ///< Maximum bytes of the whole input value
    std::size_t maxParameters = 64; ///< Maximum distinct parameters (duplicates do not count)
    std::size_t maxTokenBytes = 512; ///< Maximum bytes of a type, subtype, name or value token
};

/**
 * A parsed media type, e.g. `Text/HTML; Charset="utf-8"`.
 *
 * `type` and `subtype` are lower-cased per RFC 7231. Parameter names are
 * lower-cased as well; parameter values keep their original case because
 * many values (boundaries, filenames) are case-sensitive. Parameters are kept
 * in first-seen order and duplicate names are collapsed with last-wins
 * semantics, matching how HTTP stack implementations resolve them.
 */
struct MediaType
{
    std::string type;
    std::string subtype;
    std::vector<std::pair<std::string, std::string>> parameters;

    /// Case-insensitive parameter lookup; returns an empty string when absent.
    std::string parameter(std::string_view name) const;
};

/**
 * Parses an RFC 7231 media type value.
 *
 * Grammar: `type "/" subtype *( OWS ";" OWS name "=" ( token / quoted-string ) )`.
 * Tokens follow the HTTP `tchar` set, OWS is SP/HTAB, and quoted-string
 * supports backslash escapes plus HTAB but rejects CR/LF and other control
 * bytes. Surrounding whitespace is ignored.
 *
 * On failure `mediaType` is reset to an empty value, `error` (when non-null)
 * receives a short reason, and false is returned. Parsing never throws.
 */
bool parseMediaType(std::string_view value, MediaType &mediaType, std::string *error = nullptr,
                    const MediaTypeLimits &limits = MediaTypeLimits{});

/**
 * Serializes a media type as `type/subtype; name=value`.
 *
 * Values that are not valid tokens are quoted and internal `"`/`\` are
 * escaped. Parameter order is preserved, so a parse → format round trip is
 * stable for well-formed input.
 */
std::string formatMediaType(const MediaType &mediaType);
} // namespace mime

#endif
