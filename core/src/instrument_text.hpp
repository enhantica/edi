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


// One value as an instrument file gives it, decoded the same way by every reader: a number, quoted or not, a standard
// uncertainty in brackets after it dropped; absent (nothing there); or unknown (an unquoted `?` or `.`). Nothing else
// is a value: the caller refuses it, and an absent or unknown value is never read as 0.
struct Decoded {
    enum class Kind { absent, unknown, value } kind = Kind::absent;
    double number = 0.;
    bool known() const { return kind == Kind::value; }
};

inline std::optional<Decoded> decode(std::string token) {
    const auto first = token.find_first_not_of(" \t");
    if (first == std::string::npos) return Decoded{};
    token = token.substr(first, token.find_last_not_of(" \t") - first + 1);
    if (token == "?" || token == ".") return Decoded{Decoded::Kind::unknown, 0.};
    if (token.size() >= 2 && (token.front() == '\'' || token.front() == '"') && token.back() == token.front()) {
        token = token.substr(1, token.size() - 2);
    }
    if (const auto open = token.find('('); open != std::string::npos) {
        const auto close = token.find(')', open);
        if (close != token.size() - 1 || open == 0) return std::nullopt;
        for (std::size_t i = open + 1; i < close; ++i) {
            if (!std::isdigit(static_cast<unsigned char>(token[i]))) return std::nullopt;
        }
        token = token.substr(0, open);
    }
    double value = 0.;
    const char* end = token.data() + token.size();
    const auto [stop, error] = std::from_chars(token.data(), end, value);
    if (error != std::errc{} || stop != end || !std::isfinite(value)) return std::nullopt;
    return Decoded{Decoded::Kind::value, value};
}

// A CIF token and where it lies in the text. Comments are skipped; a quoted value is one token without its quotes, and
// a quote closes only before white space; a semicolon text field (a `;` opening a line, to the next) is one token.
// Lines end in `\n` or, as MAUD's database writes them, `\r`. Every reader of CIF text, MAUD's included, reads it
// with this one tokenizer.
struct CifToken {
    std::string text;
    std::size_t begin = 0, end = 0;
    bool quoted = false;
};

inline std::vector<CifToken> cif_tokens(const std::string& text) {
    std::vector<CifToken> out;
    std::size_t i = 0;
    const auto newline = [](char c) { return c == '\n' || c == '\r'; };
    const auto space = [&](char c) { return c == ' ' || c == '\t' || newline(c); };
    while (i < text.size()) {
        if (space(text[i])) {
            ++i;
        } else if (text[i] == '#') {
            while (i < text.size() && !newline(text[i])) ++i;
        } else if (text[i] == ';' && (i == 0 || newline(text[i - 1]))) {
            std::size_t close = i + 1;
            while (close < text.size() && !(text[close] == ';' && newline(text[close - 1]))) ++close;
            const std::size_t value_end = close < text.size() ? close - 1 : text.size();
            out.push_back({text.substr(i + 1, value_end - i - 1), i, std::min(close + 1, text.size()), true});
            i = std::min(close + 1, text.size());
        } else if (text[i] == '\'' || text[i] == '"') {
            const char quote = text[i];
            std::size_t j = i + 1;
            while (j < text.size() && !(text[j] == quote && (j + 1 == text.size() || space(text[j + 1])))) ++j;
            out.push_back({text.substr(i + 1, j - i - 1), i, std::min(j + 1, text.size()), true});
            i = std::min(j + 1, text.size());
        } else {
            std::size_t j = i;
            while (j < text.size() && !space(text[j])) ++j;
            out.push_back({text.substr(i, j - i), i, j, false});
            i = j;
        }
    }
    return out;
}

// A number, as decode() reads one: every reader's numeric field goes through it.
inline std::optional<double> parse_number(const std::string& word) {
    const auto value = decode(word);
    if (!value || !value->known()) return std::nullopt;
    return value->number;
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

    Source(std::string file, const std::string& text) : path(std::move(file)) {
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
        }
    }

    // The CIF tokens of each line, from cif_tokens over the whole file (tokenize()): a token sits on the line it
    // starts on, and the lines inside a semicolon text field hold none and are marked `in_text`.
    std::vector<std::vector<CifToken>> line_tokens;
    std::vector<bool> in_text;

    void tokenize() {
        std::string joined;
        std::vector<std::size_t> starts;
        for (const auto& line : lines) {
            starts.push_back(joined.size());
            joined += line + "\n";
        }
        line_tokens.assign(lines.size(), {});
        in_text.assign(lines.size(), false);
        const auto line_of = [&](std::size_t at) {
            return static_cast<std::size_t>(std::upper_bound(starts.begin(), starts.end(), at) - starts.begin()) - 1;
        };
        for (const CifToken& token : cif_tokens(joined)) {
            const std::size_t first = line_of(token.begin);
            line_tokens[first].push_back(token);
            const std::size_t last = line_of(token.end == 0 ? 0 : token.end - 1);
            for (std::size_t k = first + 1; k <= last && k < lines.size(); ++k) in_text[k] = true;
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
    // A decoded value: given, it is supplied; unknown, the tag is named with `?` (the experiment's own then stays);
    // absent, the tag is left out.
    void put(const std::string& tag, const Decoded& value) {
        if (value.known()) item(tag, value.number);
        else if (value.kind == Decoded::Kind::unknown) line(tag + " ?");
    }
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
