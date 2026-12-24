// SPDX-License-Identifier: BSD-3-Clause
// GSAS's keyed files, the project (.EXP) and the instrument parameter file (.prm, .iparm), are records of 80 characters
// that start with a 12-character key (GSAS manual, LAUR 86-748, 2004, pages 179 and 220). GSAS for Unix wrote them
// without line ends until April 2001 (its gsasnews.txt); every later file has them.
#ifndef EDI_GSAS_FIXED_RECORDS_HPP
#define EDI_GSAS_FIXED_RECORDS_HPP

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "instrument_text.hpp"

namespace edi::detail {

inline constexpr std::size_t gsas_record_length = 80;

inline bool blank_record(std::string_view text) { return text.find_first_not_of(" \x1a") == std::string_view::npos; }

// Cuts a file without line ends into its records, which become its lines, and says whether it did. A file with line
// ends, or without the text `sign` that every file of its kind holds, stays as it is. Only the keys say where a record
// starts, so each must begin with one of `starts`. After a lost or an extra character the later ones do not, and the
// file is refused.
inline bool cut_fixed_records(instrument_text::Source& file, std::string_view sign,
                              std::initializer_list<std::string_view> starts) {
    // A copy in text mode may have put a line end after the last record.
    if (file.lines.empty() || !std::all_of(file.lines.begin() + 1, file.lines.end(), blank_record)) return false;
    const std::string text = file.lines.front();
    if (text.size() <= gsas_record_length || text.find(sign) == std::string::npos) return false;
    file.lines.clear();
    for (std::size_t at = 0; at < text.size(); at += gsas_record_length) {
        const std::string record = text.substr(at, gsas_record_length);
        file.lines.push_back(record);
        if (blank_record(record)) continue;
        const bool keyed = std::any_of(starts.begin(), starts.end(),
                                       [&](std::string_view start) { return record.starts_with(start); });
        if (record.size() < 12 || !keyed) {
            file.fail("record " + std::to_string(file.lines.size()) + " does not start with a GSAS key: the file has "
                      "no line ends, so its records are 80 characters each, and characters before this one are missing "
                      "or extra", file.lines.size() - 1);
        }
    }
    return true;
}

}  // namespace edi::detail

#endif
