#include "ZlibWrapper.h"

#include "UtilDef.h"

#include <algorithm>
#include <climits>
#include <cstring>

namespace
{
constexpr size_t kDefaultMaxOutput = 64ull * 1024 * 1024;

bool isValidInput(const void *bytes, size_t len)
{
    return bytes != nullptr && len > 0;
}

int initDeflate(z_stream &stream, int windowBits)
{
    std::memset(&stream, 0, sizeof(stream));
    return deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, windowBits, 8, Z_DEFAULT_STRATEGY);
}

int initInflate(z_stream &stream, int windowBits)
{
    std::memset(&stream, 0, sizeof(stream));
    return inflateInit2(&stream, windowBits);
}

std::vector<Util::byte> deflateBuffer(const void *bytes, size_t len, int windowBits)
{
    if (!isValidInput(bytes, len))
    {
        return {};
    }

    z_stream stream;
    if (initDeflate(stream, windowBits) != Z_OK)
    {
        throwError("deflateInit2 failed");
    }

    stream.next_in = const_cast<Bytef *>(static_cast<const Bytef *>(bytes));
    stream.avail_in = static_cast<uInt>(len);

    std::vector<Util::byte> output(std::max<size_t>(compressBound(static_cast<uLong>(len)), 64));
    int result = Z_OK;
    while (result == Z_OK)
    {
        if (stream.total_out >= output.size())
        {
            output.resize(output.size() * 2);
        }
        stream.next_out = output.data() + stream.total_out;
        stream.avail_out = static_cast<uInt>(output.size() - stream.total_out);
        result = deflate(&stream, Z_FINISH);
    }

    auto size = stream.total_out;
    deflateEnd(&stream);

    if (result != Z_STREAM_END)
    {
        throwError("deflate failed: " + std::to_string(result));
    }

    output.resize(size);
    return output;
}

std::vector<Util::byte> inflateBuffer(const void *bytes, size_t len, int windowBits, size_t maxOutput)
{
    if (!isValidInput(bytes, len))
    {
        return {};
    }
    if (maxOutput == 0)
    {
        maxOutput = kDefaultMaxOutput;
    }

    z_stream stream;
    if (initInflate(stream, windowBits) != Z_OK)
    {
        throwError("inflateInit2 failed");
    }

    stream.next_in = const_cast<Bytef *>(static_cast<const Bytef *>(bytes));
    stream.avail_in = static_cast<uInt>(std::min<size_t>(len, static_cast<size_t>(UINT_MAX)));

    std::vector<Util::byte> output(std::max<size_t>(std::min<size_t>(len * 4 + 64, maxOutput), 64));
    int result = Z_OK;
    while (true)
    {
        if (stream.total_out >= output.size())
        {
            if (output.size() >= maxOutput)
            {
                inflateEnd(&stream);
                throwError("decompressed data exceeds limit");
            }
            output.resize(std::min<size_t>(output.size() * 2, maxOutput));
        }

        stream.next_out = output.data() + stream.total_out;
        stream.avail_out = static_cast<uInt>(output.size() - stream.total_out);
        result = inflate(&stream, Z_NO_FLUSH);

        if (result == Z_STREAM_END)
        {
            break;
        }
        if (result == Z_BUF_ERROR)
        {
            if (stream.total_out < output.size())
            {
                break; // truncated input
            }
            continue; // output buffer exhausted; grow on next iteration
        }
        if (result != Z_OK)
        {
            break;
        }
    }

    auto size = stream.total_out;
    inflateEnd(&stream);

    if (result != Z_STREAM_END)
    {
        throwError("inflate failed: " + std::to_string(result));
    }

    output.resize(size);
    return output;
}
} // namespace

std::vector<Util::byte> Zlib::zlib_compress(const void *bytes, size_t len)
{
    return deflateBuffer(bytes, len, MAX_WBITS);
}

std::vector<Util::byte> Zlib::zlib_uncompress(const void *bytes, size_t len, size_t maxOutput)
{
    return inflateBuffer(bytes, len, MAX_WBITS, maxOutput);
}

std::vector<Util::byte> Zlib::gzip_compress(const void *bytes, size_t len)
{
    return deflateBuffer(bytes, len, MAX_WBITS + 16);
}

std::vector<Util::byte> Zlib::gzip_decompress(const void *bytes, size_t len, size_t maxOutput)
{
    return inflateBuffer(bytes, len, MAX_WBITS + 16, maxOutput);
}

int Zlib::gzlib_compress(Bytef *data, uLong ndata, Bytef *zdata, uLong *nzdata)
{
    if (!data || ndata == 0 || !zdata || !nzdata || *nzdata == 0)
    {
        return -1;
    }

    try
    {
        auto compressed = gzip_compress(data, ndata);
        if (compressed.empty() || compressed.size() > *nzdata)
        {
            return -1;
        }
        std::memcpy(zdata, compressed.data(), compressed.size());
        *nzdata = static_cast<uLong>(compressed.size());
        return 0;
    }
    catch (const std::exception &)
    {
        return -1;
    }
}

int Zlib::gzlib_uncompress(Byte *zdata, uLong nzdata, Byte *data, uLong *ndata)
{
    if (!data || !ndata || *ndata == 0 || !zdata || nzdata == 0)
    {
        return -1;
    }

    try
    {
        auto uncompressed = gzip_decompress(zdata, nzdata, *ndata);
        if (uncompressed.empty() || uncompressed.size() > *ndata)
        {
            return -1;
        }
        std::memcpy(data, uncompressed.data(), uncompressed.size());
        *ndata = static_cast<uLong>(uncompressed.size());
        return 0;
    }
    catch (const std::exception &)
    {
        return -1;
    }
}
