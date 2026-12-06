// SPDX-License-Identifier: BSD-3-Clause
// What the instrument file readers share (ADR-0129): each writes a bank as `.edi` text that edi's own experiment reader
// then reads, so a bank of any format meets every rule a project's experiment does.
#ifndef EDI_INSTRUMENT_TEXT_HPP
#define EDI_INSTRUMENT_TEXT_HPP

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/instrument_file.hpp"
#include "edi/io.hpp"

namespace edi::instrument_text {

using Row = std::vector<double>;

inline std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

// The whitespace-separated words of a line, up to a `!` or `#` comment.
inline std::vector<std::string> words(const std::string& line) {
    std::istringstream in(line.substr(0, line.find_first_of("!#")));
    std::vector<std::string> out;
    for (std::string word; in >> word;) out.push_back(word);
    return out;
}

inline std::optional<double> parse_number(const std::string& word) {
    double value = 0.;
    const char* end = word.data() + word.size();
    const auto [stop, error] = std::from_chars(word.data(), end, value);
    if (error != std::errc{} || stop != end || !std::isfinite(value)) return std::nullopt;
    return value;
}

inline bool numeric(const std::vector<std::string>& fields) {
    return !fields.empty() && std::all_of(fields.begin(), fields.end(), [](const auto& w) { return bool(parse_number(w)); });
}

// The shortest text that reads back as the same double.
inline std::string number(double value) {
    char buffer[32];
    const auto [end, error] = std::to_chars(buffer, buffer + sizeof buffer, value);
    if (error != std::errc{}) throw std::logic_error("a number could not be written");
    std::string text(buffer, end);
    if (text.find_first_of(".en") == std::string::npos) text += '.';
    return text;
}

// The file's lines, and the error every refusal raises, naming the file and the line.
struct Source {
    std::string path;
    std::vector<std::string> lines;

    explicit Source(std::string file) : path(std::move(file)) {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw IoError("cannot read the instrument file " + path);
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
        }
    }

    [[noreturn]] void fail(const std::string& what, std::size_t line) const {
        throw IoError(path + ":" + std::to_string(line + 1) + ": " + what);
    }
    Row numbers(const std::vector<std::string>& fields, std::size_t from, std::size_t line) const {
        Row out;
        for (std::size_t i = from; i < fields.size(); ++i) {
            const auto value = parse_number(fields[i]);
            if (!value) fail("'" + fields[i] + "' is not a number", line);
            out.push_back(*value);
        }
        return out;
    }
};

// The `.edi` text of one bank and the tags the file gave.
struct Bank {
    std::string name;  // empty for a one-bank file
    std::string text;
    std::set<std::string> supplied;
    std::optional<std::array<double, 3>> range;
    std::string note;
    std::string refusal;  // why the bank could not be read (InstrumentBank::refusal); its text is then not read

    // A value the file gives; `from_file` false keeps it on the bank without supplying it (a zero offset, or a term
    // the format has no place for, held at zero).
    void item(const std::string& tag, double value, bool from_file = true) {
        text += tag + " " + number(value) + "\n";
        if (from_file) supplied.insert(tag);
    }
    void line(const std::string& text_line) { text += text_line + "\n"; }
};

// One bank of a file of `count`, composed by `build`: in a file of several, a bank that does not parse is refused
// only when chosen, its siblings standing; a file's only bank refuses the file.
template <class Build>
Bank compose_bank(std::size_t count, Build&& build) {
    if (count <= 1) return build();
    try {
        return build();
    } catch (const std::exception& error) {
        Bank refused;
        refused.refusal = error.what();
        return refused;
    }
}

// Reads each bank's text as an experiment, works out its profile (finish_instrument_bank) and gathers them as the
// file: the one path every format's bank takes.
inline InstrumentFile instrument_file(const std::string& path, const std::string& format, const std::vector<Bank>& banks) {
    InstrumentFile out;
    out.name = std::filesystem::path(path).filename().string();
    out.format = format;
    for (std::size_t k = 0; k < banks.size(); ++k) {
        const std::string& name = banks[k].name;
        if (!banks[k].refusal.empty()) {
            InstrumentBank refused;
            refused.name = name;
            refused.refusal = banks[k].refusal;
            out.banks.push_back(std::move(refused));
            continue;
        }
        const std::string block = "_edi.schema_version 3\n\ndata_bank" + std::to_string(k + 1) + "\n" + banks[k].text;
        // In a file of several banks one that does not read is refused when chosen; the others stand.
        const std::string where = path + (name.empty() ? "" : " bank " + name);
        try {
            InstrumentBank bank{name, instrument_bank_experiment(block, where), banks[k].supplied, banks[k].range,
                                banks[k].note, {}, {}};
            finish_instrument_bank(bank, where);
            out.banks.push_back(std::move(bank));
        } catch (const std::exception& error) {
            if (banks.size() == 1) throw;
            InstrumentBank refused;
            refused.name = name;
            refused.refusal = error.what();
            out.banks.push_back(std::move(refused));
        }
    }
    return out;
}

// Writes a whole file, or refuses.
inline void write_text(const std::string& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) throw IoError("cannot write " + path);
    file << text;
    if (!file) throw IoError("cannot write " + path);
}

inline double held(const OptionalParameter& parameter) { return parameter ? parameter->value.get() : 0.; }
inline double held(const Parameter& parameter) { return parameter.value.get(); }

}  // namespace edi::instrument_text

#endif
