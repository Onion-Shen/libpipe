#ifndef LIBPIPE_MULTIPART_H
#define LIBPIPE_MULTIPART_H

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mime
{
struct Limits
{
    std::size_t maxParts = 1024;
    std::size_t maxHeaderBytes = 16u * 1024u;
    std::size_t maxHeaderCount = 128;
    std::size_t maxPartBytes = 64u * 1024u * 1024u;
};

struct Part
{
    /// Header names are kept as received; lookups are case-insensitive.
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;

    std::string header(std::string_view name) const;
    std::string contentType() const;
    std::string dispositionParameter(std::string_view parameter) const;
    std::string name() const;
    std::string filename() const;
};

/// Extracts the boundary parameter from a multipart Content-Type value.
bool extractBoundary(std::string_view contentType, std::string &boundary, std::string *error = nullptr);

/// Splits a complete multipart body into parts. Preamble and epilogue are
/// ignored. Boundary lines require CRLF or bare LF terminators.
bool parseMultipart(std::string_view body, std::string_view boundary, std::vector<Part> &parts,
                    std::string *error = nullptr, const Limits &limits = Limits{});

/// Convenience wrapper that reads the boundary from `contentType`.
bool parseMultipartContent(std::string_view contentType, std::string_view body, std::vector<Part> &parts,
                           std::string *error = nullptr, const Limits &limits = Limits{});
} // namespace mime

#endif
