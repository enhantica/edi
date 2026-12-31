// SPDX-License-Identifier: BSD-3-Clause
// What the instrument file readers share (ADR-0129): each writes a bank as `.edi` text that edi's own experiment reader
// then reads, so a bank of any format meets every rule a project's experiment does.
#ifndef EDI_INSTRUMENT_TEXT_HPP
#define EDI_INSTRUMENT_TEXT_HPP

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "crysta/project_output.hpp"
#include "edi/ascii_text.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "cif_lexer.hpp"
#include "identity_bridge.hpp"
#include "unicode_text.hpp"
#include "whole_file.hpp"

namespace edi::instrument_text {

using Row = std::vector<double>;

inline std::string lower(std::string text) {
    return ascii_lower(std::move(text));
}

// The whitespace-separated words of a line, up to a `!` or `#` comment.
inline std::vector<std::string> words(const std::string& line) {
    std::istringstream in(line.substr(0, line.find_first_of("!#")));
    std::vector<std::string> out;
    for (std::string word; in >> word;) out.push_back(word);
    return out;
}

// Python's str.split() and str.strip() (GSAS-II's readers): the white space is Unicode's (str.isspace), so an em
// space splits and strips as a space does. Text that is not UTF-8 is split at ASCII white space.
inline std::vector<std::string> python_split(std::string_view text) {
    std::vector<std::string> out;
    const auto decoded = unicode_text::decode_utf8(text);
    if (!decoded) {
        std::istringstream in{std::string(text)};
        for (std::string word; in >> word;) out.push_back(word);
        return out;
    }
    std::u32string word;
    for (char32_t c : *decoded) {
        if (!unicode_text::is_space(c)) {
            word += c;
        } else if (!word.empty()) {
            out.push_back(unicode_text::encode_utf8(word));
            word.clear();
        }
    }
    if (!word.empty()) out.push_back(unicode_text::encode_utf8(word));
    return out;
}

inline std::string python_strip(std::string_view text) {
    const auto decoded = unicode_text::decode_utf8(text);
    if (!decoded) {
        const auto first = text.find_first_not_of(" \t\n\v\f\r");
        if (first == std::string_view::npos) return {};
        return std::string(text.substr(first, text.find_last_not_of(" \t\n\v\f\r") - first + 1));
    }
    std::size_t from = 0, to = decoded->size();
    while (from < to && unicode_text::is_space((*decoded)[from])) ++from;
    while (to > from && unicode_text::is_space((*decoded)[to - 1])) --to;
    return unicode_text::encode_utf8(std::u32string_view(*decoded).substr(from, to - from));
}

// The number grammars of the instrument formats, one per format, each from the format's own reader. Every numeric
// field of a format is read by its grammar, and anything the grammar does not parse is refused.
// - cif: CIF 1.1's numeric value (MAUD writes CIF): [+-] digits [. digits] or . digits, an exponent e or E with an
//   optional sign and any digits, then the standard uncertainty in brackets, handled by decode_field.
// - fortran: a Fortran real (FullProf): the same mantissa, an exponent letter e, d or q (either case) with an optional
//   sign, or a bare sign (`1.0-3`). How a record splits into values is the FullProf reader's (fullprof_irf.cpp).
// - python: Python's float() and int() (GSAS-II's INSTPRM and PRM readers). Python first reads any script's decimal
//   digit as its digit and any Unicode white space as a space, strips the ends, then reads the cif mantissa and
//   exponent with a single underscore allowed between two digits.
// An integer field (`integer`) is the sign and digits alone. An exponent may have any number of digits: a zero
// significand is zero whatever its exponent, one too small for a double reads as zero (as Python and Fortran read
// it), and one too large is no finite number, so it is refused.
enum class Grammar { cif, fortran, python };

// A number as written, exactly: digits × 10^exponent, the digits without leading or trailing zeros.
struct Written {
    bool negative = false;
    std::string digits;
    long long exponent = 0;
    double value = 0.;

    // Its plain decimal when whole (`+2`, `0002`, `2.0` and `20e-1` are `2`), never rounded through a double.
    std::optional<std::string> whole() const {
        if (digits.empty()) return std::string("0");
        if (exponent < 0 || exponent > 400) return std::nullopt;
        return (negative ? "-" : "") + digits + std::string(static_cast<std::size_t>(exponent), '0');
    }
};

// Python's text of a number in ASCII: each decimal digit its ASCII digit, each white space a space, the ends
// stripped. Text that is not UTF-8, or holds another non-ASCII character, is no number.
inline std::optional<std::string> python_ascii(std::string_view text) {
    const auto decoded = unicode_text::decode_utf8(text);
    if (!decoded) return std::nullopt;
    std::string out;
    for (char32_t c : *decoded) {
        if (const int digit = unicode_text::decimal_digit(c); digit >= 0) out += static_cast<char>('0' + digit);
        else if (unicode_text::is_space(c)) out += ' ';
        else if (c < 0x80) out += static_cast<char>(c);
        else return std::nullopt;
    }
    const auto first = out.find_first_not_of(' ');
    if (first == std::string::npos) return std::string();
    return out.substr(first, out.find_last_not_of(' ') - first + 1);
}

// The digits of `text` from `at` on, which moves past them. With `underscores`, one between two digits is skipped, and
// one anywhere else marks the number as `broken`.
inline std::string digit_run(std::string_view text, std::size_t& at, bool underscores, bool& broken) {
    const auto is_digit = [&](std::size_t i) { return i < text.size() && text[i] >= '0' && text[i] <= '9'; };
    std::string run;
    while (at < text.size()) {
        if (is_digit(at)) {
            run += text[at++];
        } else if (underscores && text[at] == '_' && !run.empty() && is_digit(at + 1)) {
            ++at;
        } else {
            break;
        }
    }
    if (underscores && at < text.size() && text[at] == '_') broken = true;
    return run;
}

// The exponent at `at`, if one stands there: its digits go to `power`, and `down` says it is negative. False when it
// has a letter or a sign but no digits.
inline bool scan_exponent(std::string_view text, std::size_t& at, Grammar grammar, std::string& power, bool& down,
                          bool& broken) {
    const char letter = ascii_lower(text[at]);
    const bool marker = letter == 'e' || (grammar == Grammar::fortran && letter == 'd');
    if (marker) {
        ++at;
    }
    if (marker || (grammar == Grammar::fortran && (letter == '+' || letter == '-'))) {
        down = at < text.size() && text[at] == '-';
        if (at < text.size() && (text[at] == '+' || text[at] == '-')) ++at;
        power = digit_run(text, at, grammar == Grammar::python, broken);
        if (power.empty()) return false;
    }
    return true;
}

// The exponent as a number, negative when `down`. Its leading zeros say nothing; past fifteen digits it only says
// "beyond any double".
inline long long exponent_value(std::string power, bool down) {
    const std::size_t lead = power.find_first_not_of('0');
    power = lead == std::string::npos ? std::string() : power.substr(lead);
    long long exponent = power.empty() ? 0 : power.size() > 15 ? 1'000'000'000'000'000LL : std::stoll(power);
    if (down) exponent = -exponent;
    return exponent;
}

inline std::optional<Written> scan_number(std::string_view raw, Grammar grammar, bool integer = false) {
    std::string ascii;
    if (grammar == Grammar::python) {
        const auto read = python_ascii(raw);
        if (!read) return std::nullopt;
        ascii = *read;
        raw = ascii;
    }
    const std::string_view text = raw;
    const bool underscores = grammar == Grammar::python;
    std::optional<double> fullprof;
    if (grammar == Grammar::fortran && !integer) {
        fullprof = detail::fullprof_number(text);
        if (!fullprof) return std::nullopt;
    }
    std::size_t at = 0;
    bool broken = false;
    Written out;
    out.negative = at < text.size() && text[at] == '-';
    if (at < text.size() && (text[at] == '+' || text[at] == '-')) ++at;
    const std::string whole = digit_run(text, at, underscores, broken);
    std::string fraction;
    if (!integer && at < text.size() && text[at] == '.') {
        ++at;
        fraction = digit_run(text, at, underscores, broken);
    }
    if (whole.empty() && fraction.empty()) return std::nullopt;
    std::string power;
    bool down = false;
    if (!integer && at < text.size() && !scan_exponent(text, at, grammar, power, down, broken)) return std::nullopt;
    if (broken || at != text.size()) return std::nullopt;
    std::string mantissa = whole + fraction;
    const std::size_t first = mantissa.find_first_not_of('0');
    if (first == std::string::npos) {
        // Zero, whatever its exponent says.
        out.value = out.negative ? -0. : 0.;
        return out;
    }
    long long exponent = exponent_value(power, down);
    exponent -= static_cast<long long>(fraction.size());
    mantissa = mantissa.substr(first);
    const std::size_t last = mantissa.find_last_not_of('0');
    exponent += static_cast<long long>(mantissa.size() - 1 - last);
    mantissa.resize(last + 1);
    out.digits = mantissa;
    out.exponent = exponent;
    if (fullprof) {
        out.value = *fullprof;
        return out;
    }
    const std::string spelled = (out.negative ? "-" : "") + mantissa + "e" + std::to_string(exponent);
    const auto value = detail::fullprof_number(spelled);
    if (!value) return std::nullopt;
    out.value = *value;
    return out;
}

// An integer field as written (`7`, `+7`, `007`), never a decimal that rounds to one.
inline std::optional<long long> integer_word(const std::string& word, Grammar grammar) {
    const auto read = scan_number(word, grammar, true);
    if (!read) return std::nullopt;
    const auto whole = read->whole();
    if (!whole || whole->size() > 18) return std::nullopt;
    return std::stoll(*whole);
}

// One value as an instrument file gives it: a number, or absent (nothing there), or unknown (CIF's unquoted `?` or
// `.`). A CIF number may carry a standard uncertainty in brackets after it, which is dropped; empty brackets, which
// mark a refined value in edi's own files, are no foreign spelling. A quoted CIF field is text (CIF 1.1 §§10 and 13),
// so it is no number, whatever it holds. Fortran and Python fields are their number alone. Anything else is refused by
// the caller, and an absent or unknown value is never read as 0.
struct Decoded {
    enum class Kind { absent, unknown, value } kind = Kind::absent;
    double number = 0.;
    bool known() const { return kind == Kind::value; }
};

inline std::optional<Decoded> decode_field(std::string token, bool quoted, Grammar grammar = Grammar::cif) {
    if (quoted) return std::nullopt;
    const auto first = token.find_first_not_of(" \t");
    if (first == std::string::npos) return Decoded{};
    token = token.substr(first, token.find_last_not_of(" \t") - first + 1);
    if (grammar == Grammar::cif && (token == "?" || token == ".")) return Decoded{Decoded::Kind::unknown, 0.};
    if (grammar == Grammar::cif) {
        if (const auto open = token.find('('); open != std::string::npos) {
            const auto close = token.find(')', open);
            if (close != token.size() - 1 || open == 0 || close == open + 1) return std::nullopt;
            for (std::size_t i = open + 1; i < close; ++i) {
                if (!std::isdigit(static_cast<unsigned char>(token[i]))) return std::nullopt;
            }
            token.erase(open);
        }
    }
    const auto read = scan_number(token, grammar);
    if (!read) return std::nullopt;
    return Decoded{Decoded::Kind::value, read->value};
}

// A field of a line-oriented file as written. In CIF, matching quotes around it make it a quoted field, which is text;
// a Fortran or Python field is never quoted. A blank field is absent.
inline std::optional<Decoded> decode(std::string token, Grammar grammar = Grammar::cif) {
    const auto first = token.find_first_not_of(" \t");
    if (first == std::string::npos) return Decoded{};
    token = token.substr(first, token.find_last_not_of(" \t") - first + 1);
    if (grammar == Grammar::cif && token.size() >= 2 && (token.front() == '\'' || token.front() == '"') &&
        token.back() == token.front()) {
        return std::nullopt;
    }
    return decode_field(token, false, grammar);
}

// A CIF token, as edi's one CIF lexer reads it (cif_lexer.hpp): every reader of CIF text, MAUD's included, reads it
// with that lexer, and refuses what it refuses.
using CifToken = cif_lexer::Token;

inline std::vector<CifToken> cif_tokens(const std::string& text, const std::string& where) {
    return cif_lexer::tokenize(text, where, true);
}

// A CIF token, decoded with its quote bit: a quoted value is text, never a number or unknown.
inline std::optional<Decoded> decode(const CifToken& token) { return decode_field(token.text, token.quoted); }

// A number, as decode() reads one in the format's grammar: every reader's numeric field goes through it.
inline std::optional<double> parse_number(const std::string& word, Grammar grammar) {
    const auto value = decode(word, grammar);
    if (!value || !value->known()) return std::nullopt;
    return value->number;
}

inline bool numeric(const std::vector<std::string>& fields, Grammar grammar) {
    return !fields.empty() &&
           std::all_of(fields.begin(), fields.end(), [&](const auto& w) { return bool(parse_number(w, grammar)); });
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
    Grammar grammar = Grammar::cif;  // the format's number grammar, which every numeric field is read by

    explicit Source(std::string file) : path(std::move(file)) {
        const std::optional<std::string> text = detail::whole_file(path);
        if (!text) throw IoError("cannot read the instrument file " + path);
        split(*text);
    }

    Source(std::string file, const std::string& text) : path(std::move(file)) { split(text); }

    // A line ends at LF, CR LF or a lone CR, as every format's own reader (Python's, Fortran's, CIF's) takes it.
    void split(const std::string& text) {
        std::string line;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\n' || text[i] == '\r') {
                lines.push_back(line);
                line.clear();
                if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
            } else {
                line += text[i];
            }
        }
        if (!line.empty()) lines.push_back(line);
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
        for (const CifToken& token : cif_tokens(joined, path)) {
            const std::size_t first = line_of(token.offset);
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
            const auto value = parse_number(fields[i], grammar);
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
    std::set<std::string> converted;  // the tags whose number is worked out, not the file's own (ADR-0098)
    std::optional<std::array<double, 3>> range;
    std::string note;
    std::string refusal;  // why the bank could not be read (InstrumentBank::refusal); its text is then not read

    // A value the file gives; `from_file` false keeps it on the bank without supplying it (a zero offset, or a term
    // the format has no place for, held at zero).
    void item(const std::string& tag, double value, bool from_file = true) {
        text += tag + " " + number(value) + "\n";
        if (from_file) supplied.insert(tag);
    }
    // Names items whose number an importer worked out: a save gives them six significant digits.
    void computed(std::initializer_list<const char*> tags) { converted.insert(tags.begin(), tags.end()); }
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
        const std::string block = "_edi.schema_version " +
                                  std::to_string(detail::current_experiment_schema_version()) + "\n\ndata_bank" + std::to_string(k + 1) + "\n" + banks[k].text;
        // In a file of several banks one that does not read is refused when chosen; the others stand.
        std::string where = path;
        if (!name.empty()) where.append(" bank ").append(name);
        try {
            InstrumentBank bank{name, instrument_bank_experiment(block, where), banks[k].supplied, banks[k].range,
                                banks[k].note, {}, {}};
            finish_instrument_bank(bank, where, banks[k].converted);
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

// Writes a whole file, or refuses and leaves the one that was there as it was: the text goes into
// a new file beside it and onto the disk before it takes the name. The file keeps its permissions,
// and a link stays a link.
inline void write_text(const std::string& path, const std::string& text) {
    namespace fs = std::filesystem;
    const auto refused = [&path] { return IoError("cannot write " + path); };
    std::error_code error;
    const bool there = fs::exists(path, error);
    const fs::path target = there ? fs::canonical(path, error) : fs::path(path);
    if (error) throw refused();
    if (there &&
        !fs::is_regular_file(target, error)) {  // a device or a pipe holds nothing to lose
        std::ofstream stream(target, std::ios::binary);
        stream << text << std::flush;
        if (!stream) throw refused();
        return;
    }
    // A file the user may not write is not replaced either, though its folder would allow it.
    if (there && !std::ofstream(target, std::ios::binary | std::ios::app)) throw refused();
    fs::path draft;
    int file = -1;
    for (int i = 0; file < 0 && i < 100; ++i) {  // a name nobody uses
        draft = target;
        draft += ".edi-new" + std::to_string(i);
        file = crysta::output::open_new_file(draft);
        if (file < 0 && errno != EEXIST) break;
    }
    if (file < 0) throw refused();
    try {
        if (!crysta::output::write_and_close(file, text)) throw refused();
        if (there) crysta::output::keep_file_access(draft, target);
        crysta::output::flush_to_disk(draft);
        fs::rename(draft, target);
    } catch (const std::exception&) {
        fs::remove(draft, error);
        throw IoError("cannot write " + path + ": the disk did not take the whole file" +
                      (there ? ", and the earlier one is unchanged" : ""));
    }
    try {
        crysta::output::flush_to_disk(target.has_parent_path() ? target.parent_path()
                                                               : fs::path("."));
    } catch (const std::exception&) {
        return;  // the file is whole either way; some network drives cannot flush a folder
    }
}

inline double held(const OptionalParameter& parameter) { return parameter ? parameter->value.get() : 0.; }
inline double held(const Parameter& parameter) { return parameter.value.get(); }

}  // namespace edi::instrument_text

#endif
