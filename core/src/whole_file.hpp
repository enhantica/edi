// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_WHOLE_FILE_HPP
#define EDI_WHOLE_FILE_HPP

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

namespace edi::detail {

// Every byte of the file at `path`, read in binary mode, or nothing when it cannot be opened or read. Each caller says
// why in its own words. Read through rdbuf rather than istreambuf_iterator, which GCC 14 reports as a null dereference
// once inlined.
inline std::optional<std::string> whole_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream bytes;
    bytes << in.rdbuf();
    if (in.bad()) return std::nullopt;
    return std::move(bytes).str();
}

}  // namespace edi::detail

#endif
