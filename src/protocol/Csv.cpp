#include "Csv.h"

#include <utility>

namespace csv
{
namespace
{
bool isNewline(char ch)
{
    return ch == '\n' || ch == '\r';
}

bool fail(std::string *error, std::string message)
{
    if (error != nullptr)
    {
        *error = std::move(message);
    }
    return false;
}

void skipBom(std::string_view text, std::size_t &position)
{
    // Excel and many exporters prepend a UTF-8 BOM. Treating it as part of the
    // first header name would break every downstream lookup.
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xef &&
        static_cast<unsigned char>(text[1]) == 0xbb && static_cast<unsigned char>(text[2]) == 0xbf)
    {
        position = 3;
    }
}

void consumeNewline(std::string_view text, std::size_t &position)
{
    if (text[position] == '\r' && position + 1 < text.size() && text[position + 1] == '\n')
    {
        position += 2;
    }
    else
    {
        ++position;
    }
}
} // namespace

bool parse(std::string_view text, std::vector<std::vector<std::string>> &rows, std::string *error,
           const Limits &limits)
{
    rows.clear();

    if (text.size() > limits.maxTextBytes)
    {
        return fail(error, "CSV text is too large");
    }

    std::size_t position = 0;
    skipBom(text, position);

    while (position < text.size())
    {
        // Blank lines carry no fields; skipping them avoids a spurious
        // one-column row for trailing or decorative newlines.
        if (isNewline(text[position]))
        {
            consumeNewline(text, position);
            continue;
        }

        std::vector<std::string> row;
        while (true)
        {
            std::string field;
            if (position < text.size() && text[position] == '"')
            {
                ++position;
                while (true)
                {
                    if (position >= text.size())
                    {
                        return fail(error, "unterminated quoted field");
                    }

                    auto ch = text[position++];
                    if (ch == '"')
                    {
                        // "" is an escaped quote; a lone quote closes the field.
                        if (position < text.size() && text[position] == '"')
                        {
                            field.push_back('"');
                            ++position;
                        }
                        else
                        {
                            break;
                        }
                    }
                    else
                    {
                        field.push_back(ch);
                    }

                    if (field.size() > limits.maxFieldBytes)
                    {
                        return fail(error, "CSV field is too large");
                    }
                }

                if (position < text.size() && text[position] != ',' && !isNewline(text[position]))
                {
                    // RFC 4180 forbids anything between the closing quote and
                    // the separator; accepting it would silently merge fields.
                    return fail(error, "unexpected character after closing quote");
                }
            }
            else
            {
                while (position < text.size() && text[position] != ',' && !isNewline(text[position]))
                {
                    if (text[position] == '"')
                    {
                        // A quote only has meaning at the start of a quoted
                        // field; elsewhere it is almost certainly corruption.
                        return fail(error, "unexpected quote in unquoted field");
                    }
                    field.push_back(text[position++]);
                    if (field.size() > limits.maxFieldBytes)
                    {
                        return fail(error, "CSV field is too large");
                    }
                }
            }

            row.push_back(std::move(field));
            if (row.size() > limits.maxColumns)
            {
                return fail(error, "too many CSV columns");
            }

            if (position < text.size() && text[position] == ',')
            {
                ++position;
                continue;
            }
            break;
        }

        if (rows.size() >= limits.maxRows)
        {
            return fail(error, "too many CSV rows");
        }
        rows.push_back(std::move(row));

        if (position < text.size())
        {
            consumeNewline(text, position);
        }
    }
    return true;
}

std::string format(const std::vector<std::vector<std::string>> &rows)
{
    std::string out;
    for (std::size_t rowIndex = 0; rowIndex < rows.size(); ++rowIndex)
    {
        if (rowIndex != 0)
        {
            out += "\r\n";
        }

        const auto &row = rows[rowIndex];
        for (std::size_t column = 0; column < row.size(); ++column)
        {
            if (column != 0)
            {
                out.push_back(',');
            }

            const auto &field = row[column];
            // Quote only when needed so simple tables stay readable and match
            // common exporters' output.
            bool quote = field.find_first_of(",\"\r\n") != std::string::npos;
            if (!quote)
            {
                out += field;
                continue;
            }

            out.push_back('"');
            for (auto ch : field)
            {
                if (ch == '"')
                {
                    out += "\"\"";
                }
                else
                {
                    out.push_back(ch);
                }
            }
            out.push_back('"');
        }
    }
    return out;
}
} // namespace csv
