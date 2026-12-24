// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <string>

namespace edi {

/// The letters A to Z in lower or upper case, any other byte unchanged. File suffixes, format names, CIF names and
/// element symbols are compared with these: `std::tolower` follows the user's language, and in Turkish leaves `I` as
/// it is (ADR-0144).
constexpr char ascii_lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
constexpr char ascii_upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

/// What a character of a file is: ASCII only, every byte of another script none of these. `std::isalpha` and its like
/// follow the user's language too, and are undefined for a negative `char`, which such a byte is on most platforms.
constexpr bool ascii_digit(char c) { return c >= '0' && c <= '9'; }
constexpr bool ascii_capital(char c) { return c >= 'A' && c <= 'Z'; }
constexpr bool ascii_letter(char c) { return ascii_capital(ascii_upper(c)); }
constexpr bool ascii_alnum(char c) { return ascii_letter(c) || ascii_digit(c); }
constexpr bool ascii_hex_digit(char c) { return ascii_digit(c) || (ascii_lower(c) >= 'a' && ascii_lower(c) <= 'f'); }
constexpr bool ascii_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }  // \t \n \v \f \r

inline std::string ascii_lower(std::string text) {
    for (char& c : text) c = ascii_lower(c);
    return text;
}

}  // namespace edi
