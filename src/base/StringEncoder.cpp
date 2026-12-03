#include "StringEncoder.h"

#include <cmath>
#include <cstring>

#ifdef _WIN32
#include <windows.h>

#include <algorithm>
#include <cctype>
#else
#include <cerrno>
#ifdef LIBPIPE_HAVE_ICONV
#include <iconv.h>
#endif
#endif

#ifdef _WIN32
namespace
{
std::string normalizeName(const char *name)
{
    std::string normalized = name ? name : "";
    normalized.erase(std::remove_if(normalized.begin(), normalized.end(),
                                    [](char ch) { return ch == '-' || ch == '_' || ch == ' '; }),
                     normalized.end());
    for (auto &ch : normalized)
    {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return normalized;
}

unsigned int codePageFor(const char *name)
{
    auto normalized = normalizeName(name);

    if (normalized == "UTF8")
    {
        return CP_UTF8;
    }
    if (normalized == "ASCII" || normalized == "USASCII")
    {
        return 20127;
    }
    if (normalized == "LATIN1" || normalized == "ISO88591")
    {
        return 28591;
    }
    if (normalized == "UTF16" || normalized == "UTF16LE")
    {
        return 1200;
    }
    if (normalized == "UTF16BE")
    {
        return 1201;
    }
    if (normalized == "GBK" || normalized == "GB2312" || normalized == "CP936")
    {
        return 936;
    }
    if (normalized == "BIG5")
    {
        return 950;
    }
    if (normalized == "SJIS" || normalized == "SHIFTJIS")
    {
        return 932;
    }
    return CP_ACP;
}
} // namespace
#endif

StringEncoder::StringEncoder(const char *from, const char *to)
{
#ifdef _WIN32
    fromCodePage_ = codePageFor(from);
    toCodePage_ = codePageFor(to);
    valid_ = true;
#else
#ifdef LIBPIPE_HAVE_ICONV
    auto handle = iconv_open(to, from);
    if (handle != reinterpret_cast<iconv_t>(-1))
    {
        handle_ = handle;
    }
#else
    (void)from;
    (void)to;
#endif
#endif
}

StringEncoder::~StringEncoder()
{
#ifndef _WIN32
#ifdef LIBPIPE_HAVE_ICONV
    if (handle_)
    {
        iconv_close(static_cast<iconv_t>(handle_));
        handle_ = nullptr;
    }
#endif
#endif
}

bool StringEncoder::valid() const
{
#ifdef _WIN32
    return valid_;
#else
#ifdef LIBPIPE_HAVE_ICONV
    return handle_ != nullptr;
#else
    return false;
#endif
#endif
}

std::string StringEncoder::convert(const char *inBuff, std::size_t inBuffLeft) const
{
    if (!valid() || (!inBuff && inBuffLeft > 0))
    {
        return {};
    }

    if (inBuffLeft == 0)
    {
        return {};
    }

#ifdef _WIN32
    auto flags = MB_ERR_INVALID_CHARS;
    auto wideLength = MultiByteToWideChar(fromCodePage_, flags, inBuff, static_cast<int>(inBuffLeft), nullptr, 0);
    if (wideLength <= 0)
    {
        return {};
    }

    std::wstring wide(static_cast<std::size_t>(wideLength), L'\0');
    if (MultiByteToWideChar(fromCodePage_, flags, inBuff, static_cast<int>(inBuffLeft), wide.data(), wideLength) <= 0)
    {
        return {};
    }

    auto outputLength =
        WideCharToMultiByte(toCodePage_, 0, wide.data(), wideLength, nullptr, 0, nullptr, nullptr);
    if (outputLength <= 0)
    {
        return {};
    }

    std::string output(static_cast<std::size_t>(outputLength), '\0');
    if (WideCharToMultiByte(toCodePage_, 0, wide.data(), wideLength, output.data(), outputLength, nullptr, nullptr) <= 0)
    {
        return {};
    }

    return output;
#else
#ifdef LIBPIPE_HAVE_ICONV
    auto handle = static_cast<iconv_t>(handle_);
    iconv(handle, nullptr, nullptr, nullptr, nullptr);

    std::string output(inBuffLeft * 2 + 16, '\0');
    char *input = const_cast<char *>(inBuff);
    auto inputLeft = inBuffLeft;
    char *out = output.data();
    auto outputLeft = output.size();

    while (true)
    {
        auto result = iconv(handle, &input, &inputLeft, &out, &outputLeft);
        if (result != static_cast<std::size_t>(-1))
        {
            break;
        }

        if (errno != E2BIG)
        {
            return {};
        }

        auto used = output.size() - outputLeft;
        output.resize(output.size() * 2);
        out = output.data() + used;
        outputLeft = output.size() - used;
    }

    output.resize(output.size() - outputLeft);
    return output;
#else
    return {};
#endif
#endif
}
