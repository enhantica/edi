// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <initializer_list>
#include <string>
#include <string_view>

namespace edi::detail {

// The pieces one after another, in one allocation: a chain of `+` allocates for each of its steps.
inline std::string joined(std::initializer_list<std::string_view> pieces) {
    std::size_t length = 0;
    for (const std::string_view piece : pieces) length += piece.size();
    std::string out;
    out.reserve(length);
    for (const std::string_view piece : pieces) out += piece;
    return out;
}

}  // namespace edi::detail
