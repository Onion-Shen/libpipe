#include "U8String.h"

#include <cstring>

U8String::U8String(const char *src, std::size_t length)
{
    if (!src)
    {
        return;
    }

    if (length == std::string::npos)
    {
        length = std::strlen(src);
    }

    data_.assign(src, length);
}

U8String::U8String(std::string value) : data_(std::move(value))
{
}

std::size_t U8String::unicodeLength() const
{
    std::size_t count = 0;
    for (auto ch : data_)
    {
        if ((static_cast<unsigned char>(ch) & 0xC0) != 0x80)
        {
            ++count;
        }
    }
    return count;
}

std::ostream &operator<<(std::ostream &stream, const U8String &str)
{
    stream << str.data_;
    return stream;
}

U8String operator+(const U8String &str, const U8String &otherStr)
{
    return U8String(str.data_ + otherStr.data_);
}
