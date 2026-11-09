#include "Crypto.h"

#include "UtilDef.h"

#include <openssl/evp.h>

#include <algorithm>
#include <cctype>
#include <vector>

std::string Crypto::sha1(const void *data, size_t len)
{
    if (!data && len > 0)
    {
        return {};
    }

    unsigned char digest[EVP_MAX_MD_SIZE]{};
    unsigned int digestLength = 0;

    auto *context = EVP_MD_CTX_new();
    if (!context)
    {
        throwError("EVP_MD_CTX_new failed");
    }

    auto ok = EVP_DigestInit_ex(context, EVP_sha1(), nullptr) == 1 &&
              EVP_DigestUpdate(context, data, len) == 1 &&
              EVP_DigestFinal_ex(context, digest, &digestLength) == 1;
    EVP_MD_CTX_free(context);

    if (!ok)
    {
        throwError("SHA1 calculation failed");
    }

    return std::string(reinterpret_cast<const char *>(digest), digestLength);
}

std::string Crypto::sha1(std::string_view data)
{
    return sha1(data.data(), data.size());
}

std::string Crypto::b64encode(std::string_view buffer, bool newline)
{
    if (buffer.empty())
    {
        return {};
    }

    std::vector<char> output(4 * ((buffer.size() + 2) / 3) + 1, '\0');
    auto written = EVP_EncodeBlock(reinterpret_cast<unsigned char *>(output.data()),
                                   reinterpret_cast<const unsigned char *>(buffer.data()),
                                   static_cast<int>(buffer.size()));
    if (written < 0)
    {
        throwError("base64 encode failed");
    }

    std::string encoded(output.data(), static_cast<size_t>(written));
    if (newline)
    {
        encoded += '\n';
    }
    return encoded;
}

std::string Crypto::b64decode(std::string_view buffer, bool newline)
{
    (void)newline;

    std::string compact;
    compact.reserve(buffer.size());
    for (auto ch : buffer)
    {
        if (!std::isspace(static_cast<unsigned char>(ch)))
        {
            compact.push_back(ch);
        }
    }

    if (compact.empty() || compact.size() % 4 != 0)
    {
        return {};
    }

    std::vector<unsigned char> output((compact.size() / 4) * 3 + 1, 0);
    auto written = EVP_DecodeBlock(output.data(), reinterpret_cast<const unsigned char *>(compact.data()),
                                   static_cast<int>(compact.size()));
    if (written < 0)
    {
        return {};
    }

    // EVP_DecodeBlock always returns full 3-byte groups; strip '=' padding.
    auto padding = compact.size() - compact.find_last_not_of('=') - 1;
    if (padding >= 3)
    {
        return {};
    }
    return std::string(reinterpret_cast<const char *>(output.data()), static_cast<size_t>(written) - padding);
}

std::string Crypto::sha1Base64(std::string_view data)
{
    return b64encode(sha1(data));
}
