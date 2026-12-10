// SPDX-License-Identifier: BSD-3-Clause
// The few Unicode rules the instrument file readers need: Python's reading of digits and white space in a number
// (GSAS-II's files), and CIF's canonical caseless matching of codes and names.
#ifndef EDI_UNICODE_TEXT_HPP
#define EDI_UNICODE_TEXT_HPP

#include <optional>
#include <string>
#include <string_view>

namespace edi::unicode_text {

// The code points of UTF-8 text, or nothing when it is not UTF-8.
std::optional<std::u32string> decode_utf8(std::string_view text);
std::string encode_utf8(std::u32string_view text);

// A decimal digit's value (any script's), or -1.
int decimal_digit(char32_t c);
// White space as Python's str.isspace() has it.
bool is_space(char32_t c);

// The key two names share when they match without case: NFD(casefold(NFD(x))), as CIF 2.0 compares codes and names.
// Text that is not UTF-8 is compared by its bytes, ASCII letters folded.
std::string caseless(std::string_view text);

}  // namespace edi::unicode_text

#endif
