// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <string>

namespace edi {

/// The letters A to Z in lower or upper case, any other byte unchanged. File suffixes, format names, CIF names and
/// element symbols are compared with these: `std::tolower` follows the user's language, and in Turkish leaves `I` as
/// it is (ADR-0144).
constexpr char ascii_lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
constexpr char ascii_upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

inline std::string ascii_lower(std::string text) {
    for (char& c : text) c = ascii_lower(c);
    return text;
}

}  // namespace edi
