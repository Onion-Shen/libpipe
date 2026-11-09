#ifndef U8_STRING_H
#define U8_STRING_H

#include <cstddef>
#include <ostream>
#include <string>
#include <string_view>

class U8String
{
  public:
    U8String() = default;
    U8String(const char *src, std::size_t length = std::string::npos);
    explicit U8String(std::string value);

    std::size_t length() const noexcept { return data_.size(); }
    std::size_t unicodeLength() const;

    const std::string &value() const noexcept { return data_; }
    const char *c_str() const noexcept { return data_.c_str(); }

    friend std::ostream &operator<<(std::ostream &stream, const U8String &str);
    friend U8String operator+(const U8String &str, const U8String &otherStr);

  private:
    std::string data_;
};

#endif
