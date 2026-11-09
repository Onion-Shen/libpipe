#ifndef CRYPTO_H
#define CRYPTO_H

#include <cstddef>
#include <string>
#include <string_view>

namespace Crypto
{
std::string b64encode(std::string_view buffer, bool newline = false);
std::string b64decode(std::string_view buffer, bool newline = false);

/// Raw 20-byte SHA-1 digest (binary safe).
std::string sha1(const void *data, size_t len);
std::string sha1(std::string_view data);

/// Base64(SHA-1(data)) convenience helper.
std::string sha1Base64(std::string_view data);
} // namespace Crypto

#endif
