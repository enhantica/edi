// SPDX-License-Identifier: BSD-3-Clause
// GSAS measured data files. The record formats are those of the GSAS manual (LAUR 86-748, 2004, pages 216-219); which
// layouts are read, and how x and the intensity follow from them, is ADR-0136.
#include "edi/gsas_data.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <istream>
#include <limits>
#include <regex>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

#include "crysta/analysis.hpp"
#include "edi/io.hpp"
#include "cif_lexer.hpp"
#include "gsas_records.hpp"
#include "identity_bridge.hpp"
#include "number_token.hpp"

namespace edi {
namespace detail {
namespace {

constexpr std::string_view blanks = " \t\r";

std::string_view trimmed(std::string_view text) {
    const auto start = text.find_first_not_of(blanks);
    if (start == std::string_view::npos) return {};
    return text.substr(start, text.find_last_not_of(blanks) - start + 1);
}

std::vector<std::string_view> split(std::string_view text) {
    std::vector<std::string_view> words;
    for (auto start = text.find_first_not_of(blanks); start != std::string_view::npos;) {
        const auto stop = std::min(text.find_first_of(blanks, start), text.size());
        words.push_back(text.substr(start, stop - start));
        start = text.find_first_not_of(blanks, stop);
    }
    return words;
}

double number(std::string_view text, const std::string& where) {
    if (const auto value = fullprof_number(text)) return *value;
    throw IoError(where + ": invalid number '" + std::string(text) + "'");
}

std::string in_bank(const std::string& where, const GsasBankRecords& bank) {
    return where + ": GSAS bank " + std::to_string(bank.number);
}

// The line as a BANK record, or false for any other line. A comment or a sentence with the word in it is not one: the
// three numbers and the kind of steps must follow. One that stops after its first number is refused, except in a title.
bool bank_record(const std::string& line, const std::string& where, GsasBankRecords& bank, bool title = false) {
    const std::string_view text = trimmed(line);
    if (!text.starts_with("BANK")) return false;
    const auto words = split(text.substr(4));
    if (words.empty()) return false;
    std::array<int, 3> counts{};
    for (std::size_t i = 0; i < counts.size(); ++i) {
        const auto count = i < words.size() ? fullprof_integer(words[i]) : std::nullopt;
        if (!count || *count < 0) {
            if (i == 0 || title) return false;
            throw IoError(where + ": incomplete GSAS BANK record '" + std::string(text) + "'");
        }
        counts[i] = *count;
    }
    if (words.size() < 4 && title) return false;
    if (words.size() < 4) throw IoError(where + ": incomplete GSAS BANK record '" + std::string(text) + "'");
    bank = {};
    bank.record = text;
    bank.number = counts[0];
    bank.channels = static_cast<std::size_t>(counts[1]);
    bank.binning = words[3];
    // Up to four coefficients, then the record type; both may be left out.
    std::size_t at = 4;
    for (std::string& coefficient : bank.coefficients) {
        if (at == words.size() || !fullprof_number(words[at])) break;
        coefficient = words[at++];
    }
    bank.type = at < words.size() ? std::string(words[at]) : "STD";
    return true;
}

}  // namespace

GsasFileRecords gsas_records(std::istream& file, const std::string& where, bool keep_lines) {
    GsasFileRecords records;
    std::string line;
    const auto next = [&file, &line] {
        if (!std::getline(file, line)) return false;
        if (const auto end = line.find('\x1a'); end != std::string::npos) {  // the end of a DOS text file
            line.resize(end);
            file.setstate(std::ios::eofbit);
        }
        while (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    };
    GsasBankRecords bank;
    // The title may hold any byte, the one that ends a DOS text file too.
    if (std::getline(file, line)) {
        if (bank_record(line, where, bank, true))
            throw IoError(where +
                          ": the first line of a GSAS data file is its title, not a BANK record");
        // Bytes that are no text would spoil a scan's copy, which begins with the title.
        std::ranges::replace_if(
            line, [](char c) { return static_cast<unsigned char>(c) < ' ' || c == '\x7f'; }, ' ');
        records.title = trimmed(line);
        if (bank_record(line, where, bank, true)) records.title.insert(0, "# ");
    }
    std::vector<std::string> comments;
    // Where a line that is neither a comment nor a BANK record belongs.
    enum class Section { preamble, data, after_comment, time_map } section = Section::preamble;
    while (next()) {
        const std::string_view text = trimmed(line);
        if (text.starts_with('#')) {
            if (section == Section::preamble) records.preamble.push_back(line);
            else section = Section::after_comment;
            comments.emplace_back(text);
        } else if (text.starts_with("BANK") && bank_record(line, where, bank)) {
            bank.comments = std::exchange(comments, {});
            records.banks.push_back(std::move(bank));
            section = Section::data;
        } else if (section == Section::preamble) {
            records.preamble.push_back(line);
        } else if (text.starts_with("TIME_MAP")) {
            section = Section::time_map;
        } else if (section == Section::data) {
            if (keep_lines && !text.empty()) records.banks.back().lines.push_back(line);
        } else if (section == Section::after_comment && !text.empty()) {
            throw IoError(in_bank(where, records.banks.back()) + ": data after a comment, outside any bank: '" +
                          std::string(text.substr(0, 60)) + "'");
        }
    }
    if (file.bad()) throw IoError(where + ": the file could not be read to its end");
    records.trailing = std::move(comments);
    return records;
}

GsasColumns gsas_alt_columns(const GsasBankRecords& bank, const std::string& where) {
    GsasColumns columns;
    for (const std::string& line : bank.lines) {
        for (std::size_t start = 0; start < line.size(); start += 20) {
            const auto field = std::string_view(line).substr(start, 20);
            if (trimmed(field).empty()) continue;
            if (field.size() != 20) throw IoError(where + ": incomplete GSAS " + bank.binning + "/ALT record");
            columns.x.push_back(number(trimmed(field.substr(0, 8)), where));
            columns.y.push_back(number(trimmed(field.substr(8, 7)), where));
            columns.sigma.push_back(number(trimmed(field.substr(15)), where));
        }
    }
    return columns;
}

GsasColumns gsas_free_columns(const GsasBankRecords& bank, bool with_sigma, const std::string& where) {
    GsasColumns columns;
    for (const std::string& line : bank.lines) {
        const auto words = split(line);
        if (words.size() != (with_sigma ? 3U : 2U))
            throw IoError(where + ": expected GSAS " + (with_sigma ? "X Y sigma" : "X Y") + " rows, found '" +
                          std::string(trimmed(line).substr(0, 60)) + "'");
        columns.x.push_back(number(words[0], where));
        columns.x_text.emplace_back(words[0]);
        columns.y.push_back(number(words[1], where));
        if (with_sigma) columns.sigma.push_back(number(words[2], where));
    }
    return columns;
}

}  // namespace detail

namespace {

using detail::GsasBankRecords;
using detail::GsasColumns;
using detail::GsasFileRecords;
using detail::in_bank;
using detail::number;
using detail::trimmed;

std::ifstream opened(const std::string& path) {
    std::error_code error;
    std::ifstream file;
    if (std::filesystem::is_regular_file(path, error)) file.open(path, std::ios::binary);
    if (!file.is_open()) throw IoError("cannot read data file '" + path + "'");
    return file;
}

std::optional<double> matched(const std::string& text, const std::regex& pattern, std::size_t group = 1) {
    std::smatch found;
    if (!std::regex_search(text, found, pattern)) return std::nullopt;
    return detail::fullprof_number(found[group].str());
}

#define EDI_GSAS_NUMBER "([0-9]+\\.?[0-9]*(?:[eE][-+]?[0-9]+)?)"

GsasHeader header_of(const GsasFileRecords& records, const std::string& where) {
    static const std::regex primary("^#+\\s*Primary flight path\\s+" EDI_GSAS_NUMBER "\\s*m\\b");
    static const std::regex place("^#+\\s*Total flight path\\s+" EDI_GSAS_NUMBER
                                  "\\s*m\\s*,\\s*tth\\s+" EDI_GSAS_NUMBER
                                  "\\s*deg\\s*,\\s*DIFC\\s+" EDI_GSAS_NUMBER);
    // Only kelvins: a value marked with another unit is not taken.
    static const std::regex temperature("^#+\\s*(?:Sample\\s+)?Temp(?:erature)?\\s*(?:\\(K\\)\\s*)?[=:]\\s*" EDI_GSAS_NUMBER
                                        "(?:\\s*K\\b|\\s*$|\\s+(?!(?:C|F|deg)\\b)[A-Za-z])");
    static const std::regex titled("(?:^|[^A-Za-z0-9_])T\\s*=\\s*" EDI_GSAS_NUMBER "\\s*K(?![A-Za-z0-9])");
    if (records.banks.empty()) throw IoError(where + ": no GSAS BANK record");
    GsasHeader header;
    header.title = records.title;
    const auto positive = [](std::optional<double> value) {
        return value && *value > 0. ? value : std::nullopt;
    };
    std::set<int> numbers;
    for (const GsasBankRecords& bank : records.banks) {
        if (!numbers.insert(bank.number).second)
            throw IoError(where + " holds two banks numbered " + std::to_string(bank.number));
        GsasBankHeader found;
        found.number = bank.number;
        for (const std::string& comment : bank.comments) {
            if (comment.size() > 400) continue;
            if (!found.temperature) found.temperature = matched(comment, temperature);
            if (!header.primary_flight_path) header.primary_flight_path = positive(matched(comment, primary));
            if (comment.find("Total flight path") == std::string::npos) continue;
            found.total_flight_path = positive(matched(comment, place, 1));
            found.twotheta = positive(matched(comment, place, 2));
            found.d_to_tof_linear = positive(matched(comment, place, 3));
        }
        if (bank.number == 0) continue;  // the incident beam monitor
        if (!header.temperature) header.temperature = found.temperature;
        header.banks.push_back(found);
    }
    if (header.banks.empty()) throw IoError(where + " holds only an incident beam monitor (bank 0)");
    if (!header.temperature && header.title.size() <= 400) header.temperature = matched(header.title, titled);
    return header;
}


struct Digits {
    int decimals = 0;     // the place of the last digit: 3 for 1.250, -2 for 5e2
    int significant = 0;  // how many digits there are from the first nonzero one
};

Digits digits_of(std::string_view text) {
    const auto letter = text.find_first_of("eEdD");
    const std::string_view mantissa = text.substr(0, letter);
    Digits digits;
    bool point = false;
    for (const char c : mantissa) {
        if (c == '.') point = true;
        if (c < '0' || c > '9') continue;
        if (point) ++digits.decimals;
        if (c != '0' || digits.significant > 0) ++digits.significant;
    }
    if (letter != std::string_view::npos)
        if (const auto exponent = detail::fullprof_integer(text.substr(letter + 1))) digits.decimals -= *exponent;
    return digits;
}

double half_unit(const std::string& text) { return 0.5 * std::pow(10., -digits_of(text).decimals); }

// How far a written x can be from the value it was rounded from. The finest decimals and the most digits of the bank
// decide, so a fixed number of decimals, a fixed number of digits and dropped trailing zeros are all seen.
struct Rounding {
    int decimals = std::numeric_limits<int>::min();
    int significant = 1;
    double unit = 1.;  // of the written numbers in x

    void see(std::string_view text) {
        const Digits digits = digits_of(text);
        decimals = std::max(decimals, digits.decimals);
        significant = std::max(significant, digits.significant);
    }
    double at(double x) const {
        const double written = std::abs(x) / unit;
        const double by_decimals = std::pow(10., -decimals);
        const double by_digits = written > 0. ? std::pow(10., std::floor(std::log10(written)) + 1. - significant) : 0.;
        return 0.5 * unit * std::max(by_decimals, by_digits);
    }
};

struct Bank {
    const GsasBankRecords& records;
    std::string where;
    GsasColumns points;  // x as written, empty for STD and ESD
    Rounding rounding;

    [[noreturn]] void refuse(const std::string& why) const { throw IoError(where + " " + why); }
    double coefficient(std::size_t i) const {
        const std::string& text = records.coefficients.at(i);
        if (text.empty()) refuse("has an incomplete BANK record: '" + records.record + "'");
        return number(text, where);
    }
};

// Fixed-width records without x: `per_line` fields of `width` columns. The padding after the last point is left out.
template <typename Take>
void fixed_fields(const Bank& bank, std::size_t per_line, std::size_t width, const Take& take) {
    const std::size_t channels = bank.records.channels;
    std::size_t read = 0;
    for (std::size_t l = 0; l < bank.records.lines.size(); ++l) {
        if (read >= channels) bank.refuse("has more data records than its " + std::to_string(channels) + " points need");
        const std::string_view line = std::string_view(bank.records.lines[l]).substr(0, per_line * width);
        const std::size_t filled = (trimmed(line).empty() ? 0 : line.find_last_not_of(" \t") + width) / width;
        if (filled < per_line && l + 1 < bank.records.lines.size())
            bank.refuse("has an incomplete record before its last one: '" + std::string(line) + "'");
        for (std::size_t i = 0; i < filled && read < channels; ++i, ++read) take(line.substr(i * width, width));
    }
    if (read < channels)
        bank.refuse("is truncated: " + std::to_string(read) + " points, and its BANK record says " + std::to_string(channels));
}

GsasColumns alt_points(const Bank& bank, bool mantid) {
    GsasColumns points = detail::gsas_alt_columns(bank.records, bank.where);
    const std::size_t channels = bank.records.channels;
    if (points.x.size() < channels)
        bank.refuse("is truncated: " + std::to_string(points.x.size()) + " points, and its BANK record says " +
                    std::to_string(channels));
    for (std::size_t i = channels; i < points.x.size(); ++i)
        if (points.x[i] != 0. || points.x.size() - channels > 3)
            bank.refuse("has " + std::to_string(points.x.size()) + " points, and its BANK record says " + std::to_string(channels));
    for (auto* column : {&points.x, &points.y, &points.sigma}) column->resize(channels);
    // Written without a decimal point, the intensities and their uncertainties have four implied decimals by the GSAS
    // manual, and three in Mantid's files.
    bool pointed = false, whole = false;
    for (const std::string& line : bank.records.lines) {
        for (std::size_t start = 0; start + 20 <= line.size(); start += 20) {
            for (const auto& [at, width] : std::array<std::pair<std::size_t, std::size_t>, 2>{{{8, 7}, {15, 5}}}) {
                const std::string_view field = std::string_view(line).substr(start + at, width);
                if (field.find_first_of("123456789") == std::string_view::npos) continue;
                (field.find('.') == std::string_view::npos ? whole : pointed) = true;
            }
        }
    }
    if (pointed && whole) bank.refuse("writes some intensities with a decimal point and some without, so their scale is not decided");
    if (whole)
        for (auto* column : {&points.y, &points.sigma})
            for (double& value : *column) value /= mantid ? 1000. : 10000.;
    return points;
}

Bank read_points(const GsasBankRecords& records, const std::string& where, bool mantid) {
    Bank bank{records, in_bank(where, records), {}, {}};
    if (records.channels == 0) bank.refuse("has no points");
    const std::string& type = records.type;
    const bool own_x = type == "ALT" || type == "FXY" || type == "FXYE";
    const bool constant = records.binning == "CONS" || records.binning == "CONST";
    const bool tof_steps = records.binning == "RALF" || records.binning == "SLOG";
    if ((!own_x && type != "STD" && type != "ESD") || !(constant || (tof_steps && own_x)))
        bank.refuse("has the GSAS layout " + records.binning + "/" + type +
                    ", which edi does not read. It reads CONST with STD, ESD, ALT, FXY and FXYE records, and RALF and SLOG "
                    "with ALT, FXY and FXYE. Export each bank to its own text file with the columns x, y and s.u., for time "
                    "of flight with the intensity per microsecond, and load that file.");
    GsasColumns& points = bank.points;
    if (type == "STD") {
        // The mean counts of NCTR counters.
        fixed_fields(bank, 10, 8, [&](std::string_view field) {
            const std::string_view counters = trimmed(field.substr(0, 2));
            const double n = counters.empty() ? 1. : std::max(1., number(counters, bank.where));
            const double y = number(trimmed(field.substr(std::min<std::size_t>(2, field.size()))), bank.where);
            points.y.push_back(y);
            points.sigma.push_back(std::sqrt(std::max(y, 0.) / n));
        });
    } else if (type == "ESD") {
        fixed_fields(bank, 5, 16, [&](std::string_view field) {
            points.y.push_back(number(trimmed(field.substr(0, 8)), bank.where));
            points.sigma.push_back(number(trimmed(field.substr(std::min<std::size_t>(8, field.size()))), bank.where));
        });
    } else if (type == "ALT") {
        points = alt_points(bank, mantid);
        for (const std::string& line : records.lines)
            for (std::size_t start = 0; start + 20 <= line.size(); start += 20)
                bank.rounding.see(trimmed(std::string_view(line).substr(start, 8)));
    } else {
        points = detail::gsas_free_columns(records, type == "FXYE", bank.where);
        if (points.x.size() < records.channels)
            bank.refuse("is truncated: " + std::to_string(points.x.size()) + " points, and its BANK record says " +
                        std::to_string(records.channels));
        if (type == "FXY")
            for (const double y : points.y) points.sigma.push_back(std::sqrt(std::max(y, 0.)));
        for (const std::string& line : records.lines) {
            const std::string_view text = trimmed(line);
            bank.rounding.see(text.substr(0, text.find_first_of(" \t")));
        }
    }
    return bank;
}

// Settles the file's own uncertainties while the intensities are still the counts of each bin, since one value for every
// row is no longer one after the division by the bin widths. A column that crysta's rule calls missing takes the square
// roots of the counts, and a point that was not measured a zero. Returns what to say about such a column.
std::string settle_uncertainties(GsasColumns& points) {
    using crysta::SuppliedUncertainty;
    const std::vector<SuppliedUncertainty> judged = crysta::judge_uncertainties(points.sigma, points.y);
    const bool missing = std::ranges::find(judged, SuppliedUncertainty::Usable) == judged.end();
    const std::vector<double> counting = crysta::counting_uncertainties(points.y);
    crysta::PlainDataCounts counts;
    counts.same_uncertainty = crysta::same_uncertainty(points.sigma, points.y);
    for (std::size_t i = 0; i < judged.size(); ++i) {
        if (judged[i] == SuppliedUncertainty::Unmeasured) {
            points.sigma[i] = 0.;
        } else if (missing) {
            points.sigma[i] = counting[i];
            ++counts.replaced;
        }
    }
    return missing ? crysta::uncertainties_note(counts, counts.replaced) : std::string{};
}

constexpr const char* undecided = ", so its intensity per microsecond is not decided";

// A value and how far it can be from the true one.
struct Measured {
    double value = 0.;
    double error = 0.;
};

// The first bin as the BANK record of a RALF or SLOG bank has it.
struct FirstBin {
    Measured start;
    Measured width;
};

FirstBin first_bin(const Bank& bank) {
    const auto& written = bank.records.coefficients;
    const double start = bank.coefficient(0);
    if (bank.records.binning == "RALF")
        return {{start / 32., half_unit(written[0]) / 32.}, {bank.coefficient(1) / 32., half_unit(written[1]) / 32.}};
    const double ratio = bank.coefficient(2);
    return {{start, half_unit(written[0])}, {start * ratio, start * half_unit(written[2]) + ratio * half_unit(written[0])}};
}

// The steps of the `n` points from `from` when one law holds for all of them within the rounding of x, else neither.
// Taken over many points, a width does not carry the rounding of the two beside it, which matters for x written to 0.1 µs.
struct Steps {
    std::optional<double> step;   // the same difference
    std::optional<double> ratio;  // the same ratio

    explicit operator bool() const { return step || ratio; }
    // Of the bin with its centre at `x`.
    double centred(double x) const {
        if (step) return *step;
        const double r = ratio.value_or(1.);  // set whenever step is not
        return 2. * x * (r - 1.) / (r + 1.);
    }
};

Steps steps_of(const Bank& bank, const std::vector<double>& x, std::size_t from, std::size_t n) {
    Steps steps;
    if (n < 2) return steps;
    const double first = x[from], last = x[from + n - 1], count = static_cast<double>(n - 1);
    const auto holds = [&](const auto& law) {
        for (std::size_t i = 0; i < n; ++i)
            if (std::abs(x[from + i] - law(static_cast<double>(i))) > 2.1 * bank.rounding.at(last)) return false;
        return true;
    };
    const double step = (last - first) / count;
    if (holds([&](double i) { return first + i * step; })) {
        steps.step = step;
    } else if (first > 0.) {
        const double growth = std::log(last / first) / count;
        if (holds([&](double i) { return first * std::exp(i * growth); })) steps.ratio = std::exp(growth);
    }
    return steps;
}

// How many points from `from` on follow one law.
std::size_t section_length(const Bank& bank, const std::vector<double>& x, std::size_t from) {
    const std::size_t left = x.size() - from;
    if (left < 3 || steps_of(bank, x, from, left)) return left;
    std::size_t good = 2, bad = 3;
    while (bad < left && steps_of(bank, x, from, bad)) {
        good = bad;
        bad = std::min(left, 2 * bad);
    }
    while (bad - good > 1) {
        const std::size_t middle = good + (bad - good) / 2;
        (steps_of(bank, x, from, middle) ? good : bad) = middle;
    }
    return good;
}

// The largest part of its width by which the rounding of the centres can change a bin, and by which the first bin
// of the BANK record may differ from the one the x give: the record is a summary of the data, and the x are the data.
constexpr double width_tolerance = 0.05;

// The widths of touching bins from their centres and the first bin in the BANK record. Evenly spaced centres alone do not
// decide them: bins of 20, 10, 20 and 10 µs have them too. So a section of one step or ratio counts only when its first width
// is also the one that follows from the edge before it. Any other bin ends as far after its centre as it starts before it.
std::vector<double> widths_of_centres(const Bank& bank, const std::vector<double>& x) {
    const FirstBin header = first_bin(bank);
    // The edge follows from the first centre too, which can be the more exact: Mantid rounds a SLOG start to 1 µs.
    const double half = bank.records.binning == "SLOG" ? x.front() * bank.coefficient(2) / (2. + bank.coefficient(2))
                                                      : 0.5 * header.width.value;
    const double half_error = bank.records.binning == "SLOG" ? 0.5 * x.front() * half_unit(bank.records.coefficients[2])
                                                            : 0.5 * header.width.error;
    Measured edge{x.front() - half, half_error + bank.rounding.at(x.front())};
    if (header.start.error < edge.error) edge = header.start;
    std::vector<double> widths;
    widths.reserve(x.size());
    while (widths.size() < x.size()) {
        const std::size_t i = widths.size();
        const double rounding = bank.rounding.at(x[i]);
        // From the edge before it, and for the first bin from the record when that is the more exact.
        Measured width{2. * (x[i] - edge.value), 2. * (edge.error + rounding)};
        if (i == 0 && 2. * half_error < width.error) width = {2. * half, 2. * half_error};
        const std::size_t length = section_length(bank, x, i);
        if (length > 2) {
            const Steps steps = steps_of(bank, x, i, length);
            const double last = x[i + length - 1], end = bank.rounding.at(last);
            const double of_steps = 2. * end / static_cast<double>(length - 1);
            const bool decided = i == 0 || width.error <= width_tolerance * width.value;
            if (decided && std::abs(steps.centred(x[i]) - width.value) <= width.error + of_steps + 1e-9 * x[i]) {
                for (std::size_t k = i; k < i + length; ++k) widths.push_back(steps.centred(x[k]));
                edge = {last + 0.5 * widths.back(), end + 0.5 * of_steps};
                continue;
            }
        }
        if (!(width.value > 0.) || width.error > width_tolerance * width.value)
            bank.refuse("does not decide the width of the bin at x = " + std::format("{:f}", x[i]) +
                        ": the rounding of its x is too coarse, or its bins do not touch" + undecided);
        widths.push_back(width.value);
        edge = {edge.value + width.value, edge.error + 2. * rounding};
    }
    return widths;
}

// Whether the records of a RALF or SLOG bank hold the bins' centres; false when they hold their starts. The BANK record
// has the first bin's start and width.
bool holds_centres(const Bank& bank, double first, bool mantid) {
    const auto [start, width] = first_bin(bank);
    const double slack = 1e-9 * std::abs(first) + bank.rounding.at(first) + start.error;
    const bool at_start = std::abs(first - start.value) <= slack;
    const bool at_centre = std::abs(first - start.value - 0.5 * width.value) <= slack + 0.5 * width.error;
    // Mantid writes centres; its SLOG record rounds the start to 1 µs, which can fit both.
    if (at_centre && (mantid || !at_start)) return true;
    if (at_start && !at_centre && !mantid) return false;
    bank.refuse("does not say whether its x are the starts or the centres of the bins: its first x is " + std::format("{:f}", first) +
                " and its BANK record is '" + bank.records.record + "'" + undecided);
}

void to_time_of_flight(Bank& bank, bool mantid, bool multiplied) {
    GsasColumns& points = bank.points;
    const std::string& type = bank.records.type;
    const bool constant = bank.records.binning == "CONS" || bank.records.binning == "CONST";
    std::vector<double>& x = points.x;
    std::vector<double> widths;
    bool centres = false;
    if (x.empty()) {
        const double start = bank.coefficient(0), step = bank.coefficient(1);
        if (!(step > 0.)) bank.refuse("has no positive step in its BANK record: '" + bank.records.record + "'");
        for (std::size_t i = 0; i < points.y.size(); ++i) x.push_back(start + static_cast<double>(i) * step);
        widths.assign(x.size(), step);
    } else {
        if (type == "ALT") {
            bank.rounding.unit = mantid ? 1. / 16. : 1. / 32.;  // Mantid drops the decimals instead of rounding
            for (double& value : x) value /= 32.;
        }
        for (std::size_t i = 1; i < x.size(); ++i)
            if (!(x[i] > x[i - 1])) bank.refuse("has an x that does not increase, at " + std::format("{:f}", x[i]));
        if (constant) {
            if (x.size() < 2) bank.refuse("has too few points to give its bin widths" + std::string(undecided));
            const Steps steps = steps_of(bank, x, 0, x.size());
            if (!steps.step) bank.refuse("says constant steps in its BANK record, and its x have others" + std::string(undecided));
            widths.assign(x.size(), *steps.step);
        } else {
            centres = holds_centres(bank, x.front(), mantid);
        }
    }
    if (mantid && type == "ALT" && multiplied)
        bank.refuse("is said to be multiplied by the bin widths, which Mantid does not do for ALT records" + std::string(undecided));
    // The format holds the counts of each bin, so every file is divided by the widths, whether or not Mantid says that it
    // multiplied by them.
    if (centres) {
        widths = widths_of_centres(bank, x);  // the x stay as written, but for ALT's
    } else {
        if (widths.empty()) {
            // Starts: the last record only closes the bin before it.
            if (x.size() < 2) bank.refuse("has too few points to give its bin widths" + std::string(undecided));
            // The x give every width, so the record's first bin only has to agree with them within the tolerance
            // (GSAS-II reads the x alone); a record further off describes other bins than the file holds.
            const Measured width = first_bin(bank).width;
            if (std::abs(x[1] - x[0] - width.value) >
                width.error + 2. * bank.rounding.at(x[1]) + 1e-9 * x[1] + width_tolerance * (x[1] - x[0]))
                bank.refuse("has a first bin of width " + std::format("{:f}", width.value) + " in its BANK record and of width " +
                            std::format("{:f}", x[1] - x[0]) + " in its x, more than " + std::format("{:f}", width_tolerance * 100.) +
                            "% apart" + undecided);
            for (std::size_t i = 0; i + 1 < x.size(); ++i) widths.push_back(x[i + 1] - x[i]);
            for (auto* column : {&points.x, &points.y, &points.sigma}) column->pop_back();
        }
        for (std::size_t i = 0; i < x.size(); ++i) x[i] += 0.5 * widths[i];
        points.x_text.clear();
    }
    for (std::size_t i = 0; i < x.size(); ++i) {
        points.y[i] /= widths[i];
        points.sigma[i] /= widths[i];
    }
}

void to_two_theta(Bank& bank) {
    std::vector<double>& x = bank.points.x;
    if (bank.records.binning == "RALF" || bank.records.binning == "SLOG")
        bank.refuse("holds time-of-flight data (" + bank.records.binning + "), not a constant-wavelength pattern");
    if (x.empty()) {
        const double start = bank.coefficient(0), step = bank.coefficient(1);
        if (!(step > 0.)) bank.refuse("has no positive step in its BANK record: '" + bank.records.record + "'");
        for (std::size_t i = 0; i < bank.points.y.size(); ++i) x.push_back((start + static_cast<double>(i) * step) / 100.);
        return;
    }
    // Hundredths of a degree, for ALT in 1/32 of that.
    bank.points.x_text.clear();
    for (double& value : x) value /= bank.records.type == "ALT" ? 3200. : 100.;
}

}  // namespace

GsasHeader read_gsas_header(const std::string& path) {
    std::ifstream file = opened(path);
    const std::string where = std::filesystem::path(path).filename().string();
    return header_of(detail::gsas_records(file, where, false), where);
}

namespace {
// Whether crysta's reader of plain columns takes the line as a point: two or three numbers and
// nothing else, however far it is indented, a comma between them or the decimal mark. That reader
// takes a path alone, so its rule is asked here.
bool first_row(const std::string& line) {
    return std::ranges::any_of(std::string_view(" ."), [&line](char comma) {
        std::string text = line;
        for (char& c : text) c = c == ',' ? comma : c == ';' ? ' ' : c;
        std::istringstream pieces(text);
        double number = 0.;
        std::size_t numbers = 0;
        for (std::string piece; pieces >> piece; ++numbers)
            if (detail::read_number(piece, number) != detail::NumberToken::ok) return false;
        return numbers == 2 || numbers == 3;
    });
}
}  // namespace

GsasBankHeader read_bank_heading(const std::string& path) {
    static const std::regex form("^#*\\s*(?:Total flight path\\s+" EDI_GSAS_NUMBER
                                 "\\s*m\\s*,\\s*)?(?:tth\\s+" EDI_GSAS_NUMBER
                                 "\\s*(?:deg)?)?\\s*,?\\s*(?:DIFC\\s+" EDI_GSAS_NUMBER ")?\\s*$");
    // The points are read already: a file that no longer opens has no known heading.
    std::ifstream file(path, std::ios::binary);
    GsasBankHeader found;
    for (std::string line; std::getline(file, line);) {
        // crysta's reader takes a byte-order mark away at the start of any line.
        while (const std::size_t mark = cif_lexer::utf8_bom_size(line)) line.erase(0, mark);
        if (first_row(line)) break;
        if (line.size() > 400) continue;
        if (const auto angle = matched(line, form, 2); angle && *angle > 0.)
            found.twotheta = angle;
        if (const auto difc = matched(line, form, 3); difc && *difc > 0.)
            found.d_to_tof_linear = difc;
    }
    return found;
}

#undef EDI_GSAS_NUMBER

GsasData read_gsas_data(const std::string& path, BeamModeEnum beam_mode, const std::string& name) {
    std::ifstream file = opened(path);
    const std::string where = name.empty() ? std::filesystem::path(path).filename().string() : name;
    const GsasFileRecords records = detail::gsas_records(file, where);
    GsasData data;
    data.header = header_of(records, where);
    bool mantid = false, multiplied = false;
    const auto see = [&](const std::vector<std::string>& comments) {
        for (const std::string& comment : comments) {
            const std::string_view text = trimmed(std::string_view(comment).substr(std::min(comment.find_first_not_of('#'), comment.size())));
            mantid = mantid || text.starts_with("File generated by Mantid");
            multiplied = multiplied || text.starts_with("with Y multiplied by the bin width");
            data.comments.push_back(comment);
        }
    };
    for (const GsasBankRecords& bank : records.banks) see(bank.comments);
    see(records.trailing);
    auto header = data.header.banks.begin();
    for (const GsasBankRecords& found : records.banks) {
        if (found.number == 0) continue;  // the incident beam monitor
        Bank bank = read_points(found, where, mantid);
        const bool derived = found.type == "STD" || found.type == "FXY";
        std::string uncertainties = derived ? std::string{} : settle_uncertainties(bank.points);
        if (beam_mode == BeamModeEnum::CONSTANT_WAVELENGTH) to_two_theta(bank);
        else to_time_of_flight(bank, mantid, multiplied);
        GsasPattern pattern;
        pattern.bank = *header++;
        pattern.derived = derived;
        pattern.uncertainties = std::move(uncertainties);
        const GsasColumns& points = bank.points;
        // Beside points with an uncertainty, a zero one says that the point was not measured, and the point is kept.
        const bool weighted = !pattern.derived && std::any_of(points.sigma.begin(), points.sigma.end(), [](double s) { return s > 0.; });
        for (std::size_t i = 0; i < points.x.size(); ++i) {
            if (points.y[i] > 0. && !(points.sigma[i] > 0.) && !(weighted && points.sigma[i] == 0.)) {
                ++pattern.unweighted;
                continue;
            }
            pattern.x.push_back(points.x[i]);
            pattern.y.push_back(points.y[i]);
            pattern.sigma.push_back(points.sigma[i]);
            if (!points.x_text.empty()) pattern.x_text.push_back(points.x_text[i]);
        }
        data.patterns.push_back(std::move(pattern));
    }
    return data;
}

}  // namespace edi
