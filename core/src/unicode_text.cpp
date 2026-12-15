// SPDX-License-Identifier: BSD-3-Clause
#include "unicode_text.hpp"

#include <algorithm>
#include <cstdint>

#include "unicode_data.hpp"

namespace edi::unicode_text {
namespace {

using namespace unicode_data;

// Where a code point sits among sorted keys, or count when it is not one of them.
std::size_t find(const char32_t* keys, std::size_t count, char32_t c) {
    const char32_t* at = std::lower_bound(keys, keys + count, c);
    return at != keys + count && *at == c ? static_cast<std::size_t>(at - keys) : count;
}

int combining_class(char32_t c) {
    const std::size_t at = find(combining_keys, combining_count, c);
    return at == combining_count ? 0 : combining_classes[at];
}

// Hangul syllables decompose by the formula of the Unicode standard (§3.12).
constexpr char32_t kSBase = 0xAC00, kLBase = 0x1100, kVBase = 0x1161, kTBase = 0x11A7;
constexpr char32_t kVCount = 21, kTCount = 28, kSCount = 11172;

void decompose(char32_t c, std::u32string& out) {
    if (c >= kSBase && c < kSBase + kSCount) {
        const char32_t s = c - kSBase;
        out += static_cast<char32_t>(kLBase + s / (kVCount * kTCount));
        out += static_cast<char32_t>(kVBase + (s % (kVCount * kTCount)) / kTCount);
        if (s % kTCount != 0) out += static_cast<char32_t>(kTBase + s % kTCount);
        return;
    }
    const std::size_t at = find(decomposition_keys, decomposition_count, c);
    if (at == decomposition_count) {
        out += c;
        return;
    }
    out.append(decomposition_chars + decomposition_starts[at], decomposition_chars + decomposition_starts[at + 1]);
}

// NFD: every code point decomposed, then each run of combining marks put in canonical order (a stable sort by class).
std::u32string nfd(const std::u32string& text) {
    std::u32string out;
    for (char32_t c : text) decompose(c, out);
    for (std::size_t i = 0; i < out.size();) {
        if (combining_class(out[i]) == 0) {
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < out.size() && combining_class(out[end]) != 0) ++end;
        std::stable_sort(out.begin() + static_cast<std::ptrdiff_t>(i), out.begin() + static_cast<std::ptrdiff_t>(end),
                         [](char32_t a, char32_t b) { return combining_class(a) < combining_class(b); });
        i = end;
    }
    return out;
}

std::u32string casefold(const std::u32string& text) {
    std::u32string out;
    for (char32_t c : text) {
        const std::size_t at = find(folding_keys, folding_count, c);
        if (at == folding_count) out += c;
        else out.append(folding_chars + folding_starts[at], folding_chars + folding_starts[at + 1]);
    }
    return out;
}

}  // namespace

std::optional<std::u32string> decode_utf8(std::string_view text) {
    std::u32string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto byte = static_cast<unsigned char>(text[i]);
        std::size_t length = byte < 0x80 ? 1 : (byte >> 5) == 0x6 ? 2 : (byte >> 4) == 0xE ? 3 : (byte >> 3) == 0x1E ? 4 : 0;
        if (length == 0 || i + length > text.size()) return std::nullopt;
        char32_t c = length == 1 ? byte : byte & (0x7F >> length);
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next >> 6) != 0x2) return std::nullopt;
            c = (c << 6) | (next & 0x3F);
        }
        // An overlong form, a surrogate or a code point past U+10FFFF is not UTF-8.
        static constexpr char32_t kLeast[] = {0, 0, 0x80, 0x800, 0x10000};
        if (c < kLeast[length] || (c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF) return std::nullopt;
        out += c;
        i += length;
    }
    return out;
}

std::string encode_utf8(std::u32string_view text) {
    std::string out;
    for (char32_t c : text) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

int decimal_digit(char32_t c) {
    const char32_t* at = std::upper_bound(digit_zeros, digit_zeros + digit_zero_count, c);
    if (at == digit_zeros) return -1;
    const char32_t zero = *(at - 1);
    return c - zero < 10 ? static_cast<int>(c - zero) : -1;
}

bool is_space(char32_t c) { return find(spaces, space_count, c) != space_count; }

std::string caseless(std::string_view text) {
    const auto decoded = decode_utf8(text);
    if (!decoded) {
        std::string out(text);
        for (char& c : out) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        return out;
    }
    return encode_utf8(nfd(casefold(nfd(*decoded))));
}

}  // namespace edi::unicode_text
