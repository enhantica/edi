// SPDX-License-Identifier: BSD-3-Clause
// A powder pattern whose CIF list gives each point a weight in place of an uncertainty. ADR-0141.
#include <array>
#include <cmath>
#include <istream>
#include <limits>
#include <sstream>

#include "edi/ascii_text.hpp"
#include "fullprof_data.hpp"
#include "instrument_data_detail.hpp"
#include "number_token.hpp"

namespace edi::detail {
namespace {

using fullprof_text::Words;
using fullprof_text::words;

// cif_pow.dic, _pd_proc.ls_weight: "Weight applied to each profile point", 1/u² of the intensity's s.u. u, and "A weight
// value of zero is used to indicate a data point not used for refinement".
bool is_weight(std::string tag) {
    tag = ascii_lower(std::move(tag));
    return tag == "_pd_proc_ls_weight" || tag == "_pd_proc.ls_weight";
}

struct WeightedList {
    std::array<std::string, 3> tags;
    std::size_t weight = 0;    // its place among the tags
    std::size_t first_row = 0;  // the line of the first row, from 1
};

// The next list of three columns, one of them a weight, read up to its first row, which `line` then holds. The column
// reader takes such rows for x, intensity and uncertainty.
bool next_weighted_list(std::istream& file, WeightedList& list, std::string& line, std::size_t& number) {
    std::vector<std::string> tags;
    bool in_loop = false;
    while (std::getline(file, line)) {
        ++number;
        const Words fields = words(line);
        if (fields.empty() || fields[0].starts_with('#')) continue;
        std::size_t next = 0;
        if (ascii_lower(fields[0]) == "loop_") {
            in_loop = true;
            tags.clear();
            next = 1;
        }
        while (in_loop && next < fields.size() && fields[next].starts_with('_')) tags.push_back(fields[next++]);
        if (!in_loop || next == fields.size()) continue;
        in_loop = false;
        if (next != 0 || tags.size() != 3) continue;
        for (std::size_t i = 0; i < tags.size(); ++i) {
            if (!is_weight(tags[i])) continue;
            list = {{tags[0], tags[1], tags[2]}, i, number};
            return true;
        }
    }
    return false;
}

bool ends_list(const std::string& field) {
    const std::string word = ascii_lower(field);
    return word.starts_with('_') || word == "loop_" || word.starts_with("data_") || word.starts_with("save_");
}

}  // namespace

bool is_weighted_cif(std::istream& file) {
    std::string line;
    // A CIF starts with a data block. A file of columns is told by its first line that is no comment.
    Words fields;
    while (fields.empty() || fields[0].starts_with('#')) {
        if (!std::getline(file, line)) return false;
        fields = words(line);
    }
    if (!ascii_lower(fields[0]).starts_with("data_")) return false;
    WeightedList list;
    std::size_t number = 0;
    return next_weighted_list(file, list, line, number);
}

InstrumentData read_weighted_cif(const std::string& bytes, const std::string& file_name) {
    std::istringstream file(bytes);
    WeightedList list;
    std::string line;
    std::size_t number = 0;
    if (!next_weighted_list(file, list, line, number)) throw IoError(file_name + " holds no list with a column of weights");
    const std::size_t x_column = list.weight == 0 ? 1 : 0;
    const std::size_t y_column = list.weight == 2 ? 1 : 2;
    const std::string& weights = list.tags[list.weight];
    InstrumentScan scan;
    scan.supplied = true;
    do {
        const Words fields = words(line);
        if (!fields.empty() && ends_list(fields[0])) break;
        if (!fields.empty() && !fields[0].starts_with('#')) {
            const std::string where = file_name + ", line " + std::to_string(number);
            if (fields.size() != 3)
                throw IoError(where + ": a row of " + std::to_string(fields.size()) + " values in a list of 3 columns");
            // An unknown value of CIF: its row is passed over and counted, as in a file of columns.
            const auto value = [&](std::size_t column) {
                if (fields[column] == "?" || fields[column] == ".") return std::numeric_limits<double>::quiet_NaN();
                double read = 0.0;
                if (read_number(fields[column], read) != NumberToken::ok || !std::isfinite(read))
                    throw IoError(where + ": '" + fields[column] + "' in the column " + list.tags[column] + " is not a finite number");
                return read;
            };
            const double weight = value(list.weight);
            if (weight < 0.0)
                throw IoError(where + ": the weight " + fields[list.weight] + " in the column " + weights + " is negative");
            scan.x.push_back(value(x_column));
            scan.y.push_back(value(y_column));
            scan.sigma.push_back(weight == 0.0 ? 0.0 : 1.0 / std::sqrt(weight));
            scan.x_text.push_back(fields[x_column]);
        }
        ++number;
    } while (std::getline(file, line));
    scan.note = "the column " + weights + " holds weights, so each uncertainty is 1/√weight, and a weight of 0 leaves its point out";
    std::istringstream again(bytes);
    std::size_t lists = 0;
    for (WeightedList any; next_weighted_list(again, any, line, number);) ++lists;
    if (lists > 1) scan.note += "; the first of the file's " + std::to_string(lists) + " such lists was read, from line " + std::to_string(list.first_row);
    InstrumentData data;
    data.header.format = "CIF with weights";
    data.scans.push_back(std::move(scan));
    return data;
}

}  // namespace edi::detail
