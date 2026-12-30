// SPDX-License-Identifier: BSD-3-Clause
// A powder pattern of a CIF, its columns taken by their names. ADR-0141.
#include <algorithm>
#include <array>
#include <cmath>
#include <istream>
#include <optional>
#include <span>
#include <sstream>
#include <string_view>

#include "cif_lexer.hpp"
#include "edi/ascii_text.hpp"
#include "instrument_data_detail.hpp"
#include "number_token.hpp"

namespace edi::detail {
namespace {

using cif_lexer::Token;

// The powder dictionary's names (cif_pow.dic 2.5.0) in the older spelling, the preferred ones first. _pd_proc.ls_weight is
// 1/u² of the intensity's s.u. u, and "a weight value of zero is used to indicate a data point not used for refinement".
constexpr std::array<std::string_view, 3> kPositions{"_pd_proc_2theta_corrected", "_pd_meas_2theta_scan", "_pd_meas_time_of_flight"};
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
        list.sigma = column(list, std::string(name) + "_su");
        if (list.sigma == kNone) list.sigma = column(list, std::string(name) + "_esd");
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

// Whether the reader of plain columns takes a list's rows for points.
bool looks_like_columns(const List& list) {
    const std::size_t columns = list.tags.size();
    if ((columns != 2 && columns != 3) || list.values.size() < columns) return false;
    double value = 0.;
    return std::ranges::all_of(list.values.first(columns), [&value](const Token& token) {
        return !token.quoted && read_number(token.text, value) == NumberToken::ok;
    });
}

// Whether that reader gets the file right: its one such list is x, intensity and, if given, the s.u., in this order.
bool plain_columns(const Text& file) {
    const auto rows = std::ranges::count_if(file.lists, looks_like_columns);
    const auto right = std::ranges::count_if(file.lists, [](const List& list) {
        return looks_like_columns(list) && list.x == 0 && list.y == 1 && (list.tags.size() == 2 || list.sigma == 2);
    });
    const auto measured = std::ranges::count_if(file.lists, &List::measured);
    return rows == 1 && right == 1 && measured == 1;
}

// A number and the s.u. that CIF writes after it in brackets, in units of its last digit: 19.00(31).
struct Number {
    std::string value, su;
};

Number split_su(const std::string& text) {
    const std::size_t open = text.find('(');
    if (open == std::string::npos || open == 0 || !text.ends_with(')')) return {text, {}};
    Number number{text.substr(0, open), text.substr(open + 1, text.size() - open - 2)};
    const std::size_t point = number.value.find('.');
    if (point != std::string::npos && number.su.find('.') == std::string::npos)
        number.su += "e-" + std::to_string(number.value.size() - point - 1);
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
        return powder && !plain_columns(read);
    } catch (const std::exception&) {
        return true;  // its reader says what is wrong with it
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
    const bool with_su = list.sigma != kNone;
    const bool with_weight = list.weight != kNone;
    const std::string at = file_name + ", line " + (list.values.empty() ? std::string("?") : std::to_string(file.line(list.values[0])));
    if (list.values.empty() || list.values.size() % columns != 0)
        throw IoError(at + ": the list of " + list.tags[list.y] + " holds " + std::to_string(list.values.size()) + " values, which do not fill rows of " +
                      std::to_string(columns) + " columns");
    const std::size_t rows = list.values.size() / columns;
    bool bracketed = !with_su;
    for (std::size_t row = 0; row < rows && bracketed; ++row) {
        const Token& token = list.values[row * columns + list.y];
        bracketed = !split_su(token.text).su.empty() || token.text == "?" || token.text == ".";
    }
    if (!with_su && !with_weight && !bracketed && columns > 2) {
        std::string others;
        for (std::size_t i = 0; i < columns; ++i)
            if (i != list.x && i != list.y) others += (others.empty() ? "" : ", ") + list.tags[i];
        throw IoError(at + ": " + others + " is neither the uncertainty nor the weight of " + list.tags[list.y] +
                      ". Name the column of uncertainties " + list.tags[list.y] + "_su, or leave only the position and the intensity in the list.");
    }
    std::size_t unknown = 0;
    // A value of CIF, or none for `?` and `.`.
    const auto value = [&](std::size_t row, std::size_t i) -> std::optional<double> {
        const Token& token = list.values[row * columns + i];
        if (!token.quoted && (token.text == "?" || token.text == ".")) return std::nullopt;
        double read = 0.;
        if (read_number(split_su(token.text).value, read) != NumberToken::ok || !std::isfinite(read))
            throw IoError(file_name + ", line " + std::to_string(file.line(token)) + ": '" + token.text + "' in the column " + list.tags[i] +
                          " is not a finite number");
        return read;
    };
    InstrumentScan scan;
    const bool weighted = !with_su && !bracketed && with_weight;
    scan.supplied = with_su || bracketed || weighted;
    scan.exact = weighted;
    for (std::size_t row = 0; row < rows; ++row) {
        const std::optional<double> x = value(row, list.x);
        const std::optional<double> y = value(row, list.y);
        std::optional<double> sigma = 0.;
        if (with_su) sigma = value(row, list.sigma);
        else if (weighted) sigma = value(row, list.weight);
        else if (bracketed && y && read_number(split_su(list.values[row * columns + list.y].text).su, *sigma) != NumberToken::ok)
            sigma.reset();
        if (!x || !y || !sigma) {
            ++unknown;
            continue;
        }
        if (weighted && *sigma < 0.) {
            const Token& token = list.values[row * columns + list.weight];
            throw IoError(file_name + ", line " + std::to_string(file.line(token)) + ": the weight " + token.text + " in the column " +
                          list.tags[list.weight] + " is negative");
        }
        scan.x.push_back(*x);
        scan.y.push_back(*y);
        if (weighted) scan.sigma.push_back(*sigma == 0. ? 0. : 1. / std::sqrt(*sigma));
        else scan.sigma.push_back(scan.supplied ? *sigma : std::sqrt(std::max(*y, 0.)));
        scan.x_text.push_back(split_su(list.values[row * columns + list.x].text).value);
    }
    if (weighted && std::ranges::none_of(scan.sigma, [](double sigma) { return sigma > 0.; }))
        throw IoError(at + ": every weight in the column " + list.tags[list.weight] + " is 0, which leaves every point out of a fit");
    const auto say = [&scan](const std::string& part) { scan.note += (scan.note.empty() ? "" : "; ") + part; };
    if (weighted)
        say("the column " + list.tags[list.weight] + " holds weights, so each uncertainty is 1/√weight, and a weight of 0 leaves its point out");
    else if (with_weight)
        say("the uncertainties are those of " + list.tags[with_su ? list.sigma : list.y] + ", and the weights in " +
            list.tags[list.weight] + " are not used");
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
