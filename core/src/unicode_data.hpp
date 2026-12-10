// SPDX-License-Identifier: BSD-3-Clause
// The Unicode tables unicode_text.cpp reads, generated from Python's unicodedata (tools/unicode/generate_tables.py).
#ifndef EDI_UNICODE_DATA_HPP
#define EDI_UNICODE_DATA_HPP

#include <cstddef>
#include <cstdint>

namespace edi::unicode_data {

extern const char32_t digit_zeros[];
extern const std::size_t digit_zero_count;
extern const char32_t spaces[];
extern const std::size_t space_count;
extern const char32_t folding_keys[];
extern const std::uint16_t folding_starts[];
extern const char32_t folding_chars[];
extern const std::size_t folding_count;
extern const char32_t decomposition_keys[];
extern const std::uint16_t decomposition_starts[];
extern const char32_t decomposition_chars[];
extern const std::size_t decomposition_count;
extern const char32_t combining_keys[];
extern const std::uint8_t combining_classes[];
extern const std::size_t combining_count;

}  // namespace edi::unicode_data

#endif
