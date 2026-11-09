#ifndef LIBPIPE_TEST_HELPERS_H
#define LIBPIPE_TEST_HELPERS_H

#include "UtilDef.h"

#include <string>
#include <string_view>
#include <vector>

inline std::vector<Util::byte> toBytes(std::string_view text)
{
    return std::vector<Util::byte>(text.begin(), text.end());
}

#endif
