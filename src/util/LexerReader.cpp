#include "LexerReader.h"

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <utility>

LexerReader::LexerReader(std::string filePath)
{
    std::ifstream input(filePath, std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("cannot open file: " + filePath);
    }

    input.seekg(0, std::ios::end);
    auto size = input.tellg();
    if (size < 0)
    {
        throw std::runtime_error("cannot read file: " + filePath);
    }

    data_.resize(static_cast<std::size_t>(size));
    input.seekg(0, std::ios::beg);
    if (!data_.empty())
    {
        input.read(data_.data(), static_cast<std::streamsize>(data_.size()));
        if (!input)
        {
            throw std::runtime_error("cannot read file: " + filePath);
        }
    }
}

LexerReader::LexerReader(std::vector<Util::byte> binaryData)
{
    data_.assign(reinterpret_cast<const char *>(binaryData.data()), binaryData.size());
}

void LexerReader::consume(std::size_t count) noexcept
{
    offset_ = std::min(offset_ + count, data_.size());
}
