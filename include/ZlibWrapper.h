#ifndef ZLIB_WRAPPER_H
#define ZLIB_WRAPPER_H

#include "UtilDef.h"

#include <zlib.h>

#include <cstddef>
#include <vector>

namespace Zlib
{
/// zlib (deflate) format.
std::vector<Util::byte> zlib_compress(const void *bytes, size_t len);
std::vector<Util::byte> zlib_uncompress(const void *bytes, size_t len, size_t maxOutput = 64ull * 1024 * 1024);

/// gzip format.
std::vector<Util::byte> gzip_compress(const void *bytes, size_t len);
std::vector<Util::byte> gzip_decompress(const void *bytes, size_t len, size_t maxOutput = 64ull * 1024 * 1024);

/**
 * gzip compress into a caller-provided buffer.
 * @return 0 on success, -1 on error.
 */
int gzlib_compress(Bytef *data, uLong ndata, Bytef *zdata, uLong *nzdata);

/**
 * gzip uncompress into a caller-provided buffer.
 * @return 0 on success, -1 on error.
 */
int gzlib_uncompress(Byte *zdata, uLong nzdata, Byte *data, uLong *ndata);
} // namespace Zlib

#endif
