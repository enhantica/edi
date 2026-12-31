// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <cstddef>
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

/// Natural order of names: runs of digits compare by value, so bank2 stands before bank10.
inline bool natural_less(const std::string& a, const std::string& b) {
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() && j < b.size()) {
        const bool da = a[i] >= '0' && a[i] <= '9';
        const bool db = b[j] >= '0' && b[j] <= '9';
        if (da && db) {
            const std::size_t ei = a.find_first_not_of("0123456789", i);
            const std::size_t ej = b.find_first_not_of("0123456789", j);
            std::string na = a.substr(i, ei == std::string::npos ? std::string::npos : ei - i);
            std::string nb = b.substr(j, ej == std::string::npos ? std::string::npos : ej - j);
            na.erase(0, std::min(na.find_first_not_of('0'), na.size()));
            nb.erase(0, std::min(nb.find_first_not_of('0'), nb.size()));
            if (na.size() != nb.size()) return na.size() < nb.size();
            if (na != nb) return na < nb;
            i = ei == std::string::npos ? a.size() : ei;
            j = ej == std::string::npos ? b.size() : ej;
            continue;
        }
        if (a[i] != b[j]) return a[i] < b[j];
        ++i;
        ++j;
    }
    return a.size() - i < b.size() - j;
}

}  // namespace edi
