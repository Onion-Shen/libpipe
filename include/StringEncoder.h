#ifndef STRING_ENCODER_H
#define STRING_ENCODER_H

#include <cstddef>
#include <string>

class StringEncoder
{
  public:
    StringEncoder(const char *from, const char *to);
    ~StringEncoder();

    StringEncoder(const StringEncoder &) = delete;
    StringEncoder &operator=(const StringEncoder &) = delete;

    bool valid() const;

    /// Converts the buffer; returns an empty string on unsupported input.
    std::string convert(const char *inBuff, std::size_t inBuffLeft) const;
    std::string convert(const std::string &input) const { return convert(input.data(), input.size()); }

  private:
#ifdef _WIN32
    unsigned int fromCodePage_ = 0;
    unsigned int toCodePage_ = 0;
    bool valid_ = false;
#else
    void *handle_ = nullptr;
#endif
};

#endif
