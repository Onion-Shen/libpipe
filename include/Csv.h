#ifndef LIBPIPE_CSV_H
#define LIBPIPE_CSV_H

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace csv
{
/**
 * Limits for one CSV document.
 *
 * They are enforced while parsing, so a malicious document is rejected before
 * memory use grows without bound. `maxFieldBytes` counts decoded bytes, not
 * the quoted source representation.
 */
struct Limits
{
    std::size_t maxRows = 100000;
    std::size_t maxColumns = 4096;
    std::size_t maxFieldBytes = 1024u * 1024u;
    std::size_t maxTextBytes = 64u * 1024u * 1024u;
};

/**
 * Parses RFC 4180-style CSV into a rectangular-ish table.
 *
 * The accepted dialect is deliberately practical:
 * - comma separates fields, CRLF / LF / lone CR terminate records;
 * - a field may be double-quoted, `""` inside quotes is a literal quote, and
 *   quoted fields may contain commas and line breaks;
 * - a UTF-8 BOM at the start of the document is skipped;
 * - completely blank lines are ignored instead of producing empty rows;
 * - a trailing newline does not create an extra row;
 * - text after a closing quote (other than a separator) is rejected.
 *
 * Rows are not padded to a common width; ragged input is preserved. Parsing
 * never throws, and on failure `rows` is left cleared with `error` describing
 * the first problem found.
 */
bool parse(std::string_view text, std::vector<std::vector<std::string>> &rows,
           std::string *error = nullptr, const Limits &limits = Limits{});

/**
 * Serializes rows as CSV with CRLF record separators.
 *
 * A field is quoted when it contains a comma, quote, CR or LF; embedded
 * quotes become `""`. No header or column-count normalization is applied, and
 * no trailing record separator is emitted. `parse(format(rows))` round trips
 * the table for every row/field combination the parser accepts.
 */
std::string format(const std::vector<std::vector<std::string>> &rows);
} // namespace csv

#endif
