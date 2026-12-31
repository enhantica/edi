// SPDX-License-Identifier: BSD-3-Clause
// A powder pattern of a CIF, its columns taken by their names. ADR-0141.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <istream>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string_view>

#include "cif_lexer.hpp"
#include "crysta/analysis.hpp"
#include "crysta/constraints.hpp"
#include "edi/ascii_text.hpp"
#include "instrument_data_detail.hpp"
#include "number_token.hpp"

namespace edi::detail {
namespace {

using cif_lexer::Token;

// The powder dictionary's names (cif_pow.dic 2.5.0) in the older spelling, the preferred ones first. _pd_proc.ls_weight is
// 1/u² of the intensity's s.u. u, and "a weight value of zero is used to indicate a data point not used for refinement".
constexpr std::array<std::string_view, 3> kPositions{"_pd_proc_2theta_corrected", "_pd_meas_2theta_scan", "_pd_meas_time_of_flight"};
constexpr std::size_t kTimeOfFlight = 2;  // of these
constexpr std::array<std::string_view, 5> kIntensities{"_pd_proc_intensity_total", "_pd_proc_intensity_norm", "_pd_proc_intensity_net",
                                                       "_pd_meas_intensity_total", "_pd_meas_counts_total"};
constexpr std::string_view kWeight = "_pd_proc_ls_weight";

constexpr std::size_t kNone = std::string::npos;

struct List {
    std::vector<std::string> tags;  // as written
    std::vector<std::string> names;  // in the older spelling, in lower case
    std::span<const Token> values;
    std::size_t x = kNone, y = kNone, sigma = kNone, weight = kNone;  // the columns of a measured pattern
    [[nodiscard]] bool measured() const { return x != kNone && y != kNone; }
};

struct Text {
    std::string text;
    std::vector<Token> tokens;
    std::vector<List> lists;
    [[nodiscard]] std::size_t line(const Token& token) const {
        return 1 + static_cast<std::size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(token.offset), '\n'));
    }
};

std::string older_spelling(const std::string& tag) {
    std::string name = ascii_lower(tag);
    std::ranges::replace(name, '.', '_');
    return name;
}

std::size_t column(const List& list, std::string_view name) {
    const auto at = std::ranges::find(list.names, name);
    return at == list.names.end() ? kNone : static_cast<std::size_t>(at - list.names.begin());
}

void name_columns(List& list) {
    for (const std::string_view name : kPositions)
        if (list.x == kNone) list.x = column(list, name);
    for (const std::string_view name : kIntensities) {
        const std::size_t y = column(list, name);
        if (y == kNone || list.sigma != kNone) continue;
        for (const char* const suffix : {"_su", "_esd", "_sigma"})
            if (list.sigma == kNone) list.sigma = column(list, std::string(name) + suffix);
        if (list.y == kNone || list.sigma != kNone) list.y = y;
    }
    list.weight = column(list, kWeight);
}

Text read_lists(std::string text, const std::string& where) {
    Text file{std::move(text), {}, {}};
    file.tokens = cif_lexer::tokenize(file.text, where);
    const auto word = [&file](std::size_t i) { return file.tokens[i].quoted ? std::string{} : ascii_lower(file.tokens[i].text); };
    const auto ends = [&word](std::size_t i) {
        const std::string next = word(i);
        return next.starts_with('_') || next == "loop_" || next.starts_with("data_") || next.starts_with("save_");
    };
    const std::size_t size = file.tokens.size();
    for (std::size_t i = 0; i < size;) {
        if (word(i++) != "loop_") continue;
        List list;
        for (; i < size && word(i).starts_with('_'); ++i) {
            list.tags.push_back(file.tokens[i].text);
            list.names.push_back(older_spelling(file.tokens[i].text));
        }
        const std::size_t first = i;
        while (i < size && !ends(i)) ++i;
        list.values = std::span<const Token>(file.tokens).subspan(first, i - first);
        name_columns(list);
        file.lists.push_back(std::move(list));
    }
    return file;
}

// A number and the s.u. that CIF writes after it in brackets, in units of its last digit: 19.00(31).
struct Number {
    std::string value, su;
};

Number split_su(const std::string& text) {
    const std::size_t open = text.find('(');
    if (open == std::string::npos || open == 0 || !text.ends_with(')')) return {text, {}};
    Number number{text.substr(0, open), text.substr(open + 1, text.size() - open - 2)};
    // In the units of the last digit before an exponent, and with that exponent: 1.90E2(3) is 190 with 3.
    const std::size_t end = std::min(number.value.find_first_of("eE"), number.value.size());
    const std::size_t point = number.value.find('.');
    int exponent = 0;
    if (end < number.value.size()) {
        const std::size_t digits = end + (number.value.substr(end + 1, 1) == "+" ? 2 : 1);
        std::from_chars(number.value.data() + digits, number.value.data() + number.value.size(), exponent);
    }
    if (point < end && number.su.find('.') == std::string::npos) exponent -= static_cast<int>(end - point - 1);
    if (exponent != 0) number.su += "e" + std::to_string(exponent);
    return number;
}

std::string whole_text(std::istream& file) {
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

bool starts_a_block(std::istream& file) {
    std::string line;
    for (bool first = true; std::getline(file, line); first = false) {
        const std::size_t mark = first ? cif_lexer::utf8_bom_size(line) : 0;
        const std::size_t start = line.find_first_not_of(" \t\r", mark);
        if (start != std::string::npos && line[start] != '#') return ascii_lower(line.substr(start, 5)) == "data_";
    }
    return false;
}

}  // namespace

bool is_powder_cif(std::istream& file) {
    if (!starts_a_block(file)) return false;
    file.clear();
    file.seekg(0);
    const std::string text = whole_text(file);
    if (ascii_lower(text).find("_pd_") == std::string::npos) return false;
    try {
        const Text read = read_lists(text, {});
        const bool powder = std::ranges::any_of(read.lists, [](const List& list) {
            return std::ranges::any_of(list.names, [](const std::string& name) { return name.starts_with("_pd_"); });
        });
        return powder;
    } catch (const std::exception&) {
        return true;  // its reader says what is wrong with it
    }
}

bool cif_rows_are_columns(std::istream& file) {
    file.clear();
    file.seekg(0);
    const std::string text = whole_text(file);
    std::set<std::size_t> widths;   // of these lines: a row can go over two of them
    std::vector<std::string> rows;  // the pieces of every line of two or three numbers, as the reader of columns takes them
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        std::istringstream pieces(line);
        std::vector<std::string> row;
        double value = 0.;
        for (std::string piece; row.size() < 4 && pieces >> piece;) {
            if (read_number(piece, value) != NumberToken::ok) row.resize(4);
            row.push_back(piece);
        }
        if (row.size() != 2 && row.size() != 3) continue;
        rows.insert(rows.end(), row.begin(), row.end());
        widths.insert(row.size());
    }
    try {
        const Text read = read_lists(text, {});
        const auto list = std::ranges::find_if(read.lists, &List::measured);
        return list != read.lists.end() && list->x == 0 && list->y == 1 &&
               (list->tags.size() == 2 || (list->tags.size() == 3 && list->sigma == 2)) &&
               widths == std::set{list->tags.size()} &&
               std::ranges::equal(list->values, rows,
                                  [](const Token& token, const std::string& piece) {
                                      return !token.quoted && token.text == piece;
                                  });
    } catch (const std::exception&) {
        return false;
    }
}

InstrumentData read_powder_cif(const std::string& bytes, const std::string& file_name) {
    const Text file = read_lists(bytes, file_name);
    const auto chosen = std::ranges::find_if(file.lists, &List::measured);
    if (chosen == file.lists.end())
        throw IoError(file_name + " has no list of a measured pattern: one that names a position, such as _pd_meas.2theta_scan, and a "
                                  "measured or processed intensity, such as _pd_proc.intensity_total");
    const List& list = *chosen;
    const std::size_t columns = list.tags.size();
    const std::string at = file_name + ", line " + (list.values.empty() ? std::string("?") : std::to_string(file.line(list.values[0])));
    if (list.values.empty() || list.values.size() % columns != 0)
        throw IoError(at + ": the list of " + list.tags[list.y] + " holds " + std::to_string(list.values.size()) + " values, which do not fill rows of " +
                      std::to_string(columns) + " columns");
    const std::size_t rows = list.values.size() / columns;
    const auto unknown_at = [&](std::size_t row, std::size_t i) {
        const Token& token = list.values[row * columns + i];
        return !token.quoted && (token.text == "?" || token.text == ".");
    };
    // A column that gives nothing is no column.
    const auto given = [&](std::size_t i) {
        for (std::size_t row = 0; row < rows && i != kNone; ++row)
            if (!unknown_at(row, i)) return true;
        return false;
    };
    const bool with_su = given(list.sigma);
    const bool with_weight = given(list.weight);
    bool bracketed = false;
    for (std::size_t row = 0; row < rows && !bracketed; ++row) bracketed = !split_su(list.values[row * columns + list.y].text).su.empty();
    if (list.sigma == kNone && list.weight == kNone && !bracketed && columns > 2) {
        std::string others;
        for (std::size_t i = 0; i < columns; ++i)
            if (i != list.x && i != list.y) others += (others.empty() ? "" : ", ") + list.tags[i];
        throw IoError(at + ": " + others + " is neither the uncertainty nor the weight of " + list.tags[list.y] +
                      ". Name the column of uncertainties " + list.tags[list.y] + "_su, or leave only the position and the intensity in the list.");
    }
    for (const std::size_t used : {list.x, list.y, list.sigma, list.weight}) {
        const std::string_view name = used == kNone ? std::string_view{} : std::string_view(list.names[used]);
        for (std::size_t i = 0; i < columns && used != kNone; ++i)
            if (i != used && list.names[i] == name)
                throw IoError(at + ": the list has two columns of the same item, " + list.tags[used] + " and " + list.tags[i] + ". Keep one of them.");
    }
    std::size_t unknown = 0, left_out = 0, by_weight = 0;
    // A value of CIF, or none for `?` and `.`.
    const auto value = [&](std::size_t row, std::size_t i) -> std::optional<double> {
        if (unknown_at(row, i)) return std::nullopt;
        const Token& token = list.values[row * columns + i];
        double read = 0.;
        if (read_number(split_su(token.text).value, read) != NumberToken::ok || !std::isfinite(read))
            throw IoError(file_name + ", line " + std::to_string(file.line(token)) + ": '" + token.text + "' in the column " + list.tags[i] +
                          " is not a finite number");
        return read;
    };
    InstrumentScan scan;
    scan.axis = list.tags[list.x];
    scan.time_of_flight = list.names[list.x] == kPositions[kTimeOfFlight];
    const bool weighted = !with_su && !bracketed && with_weight;
    scan.supplied = with_su || bracketed || with_weight;
    for (std::size_t row = 0; row < rows; ++row) {
        const std::optional<double> x = value(row, list.x);
        const std::optional<double> y = value(row, list.y);
        const std::optional<double> weight = with_weight ? value(row, list.weight) : std::nullopt;
        if (weight && *weight < 0.) {
            const Token& token = list.values[row * columns + list.weight];
            throw IoError(file_name + ", line " + std::to_string(file.line(token)) + ": the weight " + token.text + " in the column " +
                          list.tags[list.weight] + " is negative");
        }
        left_out += weight == 0. ? 1U : 0U;
        double read = 0.;
        std::optional<double> bracket;
        const Token& intensity = list.values[row * columns + list.y];
        const std::string in_brackets = split_su(intensity.text).su;
        if (read_number(in_brackets, read) == NumberToken::ok) bracket = read;
        const std::optional<double> su = with_su ? value(row, list.sigma) : std::nullopt;
        if (su && bracket) {
            const std::string column =
                split_su(list.values[row * columns + list.sigma].text).value;
            if (std::abs(*su - *bracket) >
                std::max(crysta::half_last_digit(column), crysta::half_last_digit(in_brackets)))
                throw IoError(
                    std::format("{}, line {}: {} gives another uncertainty in its brackets than "
                                "{} in the column {}",
                                file_name, file.line(intensity), intensity.text, column,
                                list.tags[list.sigma]));
        }
        const std::optional<crysta::StatedUncertainty> sigma =
            scan.supplied ? crysta::stated_uncertainty(su, bracket, weight)
                          : crysta::StatedUncertainty{std::sqrt(std::max(y.value_or(0.), 0.)),
                                                      crysta::UncertaintyOrigin::Made};
        by_weight += !su && !bracket && weight > 0. ? 1U : 0U;
        if (!x || !y || !sigma) {
            ++unknown;
            continue;
        }
        scan.x.push_back(*x);
        scan.y.push_back(*y);
        scan.sigma.push_back(sigma->value);
        scan.origins.push_back(sigma->origin);
        scan.x_text.push_back(split_su(list.values[row * columns + list.x].text).value);
    }
    if (left_out > 0 && left_out == rows)
        throw IoError(at + ": every weight in the column " + list.tags[list.weight] + " is 0, which leaves every point out of a fit");
    const auto say = [&scan](const std::string& part) { scan.note += (scan.note.empty() ? "" : "; ") + part; };
    if (weighted)
        say("the column " + list.tags[list.weight] + " holds weights, so each uncertainty is 1/√weight");
    else if (with_weight)
        say("the uncertainties are those of " + list.tags[with_su ? list.sigma : list.y] + ", and the weights in " +
            list.tags[list.weight] + " only leave points out");
    if (!weighted && by_weight > 0) say("points without one take 1/√weight: " + std::to_string(by_weight));
    if (left_out > 0)
        say(std::to_string(left_out) + (left_out == 1 ? " point has" : " points have") + " a weight of 0 and " +
            (left_out == 1 ? "is" : "are") + " left out of the fit");
    if (const auto lists = std::ranges::count_if(file.lists, &List::measured); lists > 1)
        say("the first of the file's " + std::to_string(lists) + " lists of a measured pattern was read, from line " +
            std::to_string(file.line(list.values[0])));
    if (unknown > 0) say(std::to_string(unknown) + (unknown == 1 ? " row" : " rows") + " with an unknown value (? or .) skipped");
    InstrumentData data;
    data.header.format = "CIF";
    data.scans.push_back(std::move(scan));
    return data;
}

}  // namespace edi::detail
