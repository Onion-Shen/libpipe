#ifndef LIBPIPE_FORM_URL_ENCODED_H
#define LIBPIPE_FORM_URL_ENCODED_H

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace wwwform
{
/**
 * Limits for one form body.
 *
 * The limits are applied after decoding, so a short `%XX` payload cannot
 * expand past them. `maxBodyBytes` bounds the raw input and protects the
 * caller from being handed a giant buffer before parsing starts.
 */
struct Limits
{
    std::size_t maxPairs = 1024;
    std::size_t maxNameBytes = 4096;
    std::size_t maxValueBytes = 1024u * 1024u;
    std::size_t maxBodyBytes = 16u * 1024u * 1024u;
};

/// One decoded name/value pair. Duplicate names are preserved in order.
struct Field
{
    std::string name;
    std::string value;
};

/**
 * Decodes HTML `application/x-www-form-urlencoded` data.
 *
 * `+` is converted to a space and each `%XX` pair is decoded as one byte.
 * The output is treated as opaque bytes (usually UTF-8), not validated as
 * text, so binary values survive unchanged. A `%` that is not followed by
 * two hex digits is rejected; this is stricter than lenient URL parsers but
 * prevents silently corrupting data.
 *
 * `maxBytes == 0` disables the decoded-size check. Returns false and fills
 * `error` on a malformed escape or when the limit is exceeded.
 */
bool percentDecode(std::string_view text, std::string &out, std::string *error = nullptr,
                   std::size_t maxBytes = 0);

/**
 * Encodes bytes for a form body.
 *
 * Alphanumerics and `*-._` are emitted verbatim; every other byte becomes
 * `%XX` with uppercase hex digits, which is what WHATWG form encoding
 * requires (the query-string variant keeping `~` is not used here). When
 * `plusForSpace` is true a space becomes `+`; otherwise it is `%20`.
 */
void percentEncode(std::string_view text, std::string &out, bool plusForSpace = false);

/**
 * Parses a complete form body into ordered fields.
 *
 * Pairs are separated by `&` and split at the first `=`; a pair without `=`
 * is a name with an empty value. Completely empty pairs (e.g. from `&&` or a
 * trailing `&`) are skipped, while `a=` and `=b` produce an empty value or
 * name respectively. Field order and duplicates are preserved.
 *
 * On failure the partially built vector is cleared, never returned half
 * parsed.
 */
bool parse(std::string_view body, std::vector<Field> &fields, std::string *error = nullptr,
           const Limits &limits = Limits{});

/// Serializes fields as `name=value&name=value`, preserving order and duplicates.
std::string encode(const std::vector<Field> &fields);
} // namespace wwwform

#endif
