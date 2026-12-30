// SPDX-License-Identifier: BSD-3-Clause
// The ILL layouts are FullProf's, as WinPLOTR's user guide gives them ("The data files format"). The monitor ratio
// normalises an Ins=5 or Ins=6 file's uncertainties linearly, as FullProf does (ADR-0141).
#include "fullprof_data.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <locale>
#include <regex>
#include <sstream>

#include "edi/io.hpp"
#include "identity_bridge.hpp"
#include "instrument_data_detail.hpp"

namespace edi::detail {
namespace fullprof_text {

namespace fs = std::filesystem;




std::string trim(std::string_view text) {
    const auto start = text.find_first_not_of(" \t\r\n");
    return start == text.npos ? std::string{} : std::string(text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1));
}

Words words(std::string_view text) {
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    Words result;
    for (std::string word; in >> word;) {
        result.push_back(std::move(word));
    }
    return result;
}

double number(std::string_view token, const std::string& where) {
    if (const auto value = detail::fullprof_number(token)) return *value;
    throw IoError(where + ": invalid FullProf number '" + std::string(token) + "'");
}

Row numbers(const Words& fields, const std::string& where) {
    Row result;
    result.reserve(fields.size());
    for (const auto& field : fields) {
        result.push_back(number(field, where));
    }
    return result;
}

int integer(double value, const std::string& where) {
    if (std::trunc(value) != value || value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) {
        throw IoError(where + ": expected an integer");
    }
    return static_cast<int>(value);
}

std::ifstream input(const fs::path& path) {
    std::error_code error;
    if (!fs::is_regular_file(path, error)) {
        throw IoError("Missing or unreadable FullProf input " + path.string());
    }
    std::ifstream file(path);
    file.imbue(std::locale::classic());
    if (!file) {
        throw IoError("Unable to read FullProf input " + path.string());
    }
    return file;
}

Data ial_data(const fs::path& path, const std::string& where) {
    auto file = input(path);
    const auto line = [&] {
        std::string text;
        if (!std::getline(file, text)) {
            throw IoError(where + ": truncated D1A/D2B data");
        }
        return text;
    };
    line();
    const auto header = line();
    if (header.size() < 24) {
        throw IoError(where + ": incomplete D1A/D2B header");
    }
    const double step = number(trim(std::string_view(header).substr(16, 8)), where);
    const double first = number(trim(line()), where);
    const auto monitor = numbers(words(line()), where);
    if (monitor.size() < 2 || step <= 0.) {
        throw IoError(where + ": invalid D1A/D2B monitor or step");
    }
    const double norm = monitor[1] < 1. ? 1. : monitor[0] / monitor[1];
    Data result;
    if (monitor.size() >= 3 && monitor[2] > 0.) {
        result.temperature = monitor[2];
    }
    bool terminated = false;
    for (std::string text; std::getline(file, text);) {
        if (trim(text) == "-1000") {
            terminated = true;
            break;
        }
        if (!text.empty() && text.back() == '\r') {
            text.pop_back();
        }
        if (text.empty() || text.size() > 80 || text.size() % 8 != 0) {
            throw IoError(where + ": invalid fixed-width D1A/D2B weight and intensity pairs");
        }
        for (std::size_t i = 0; i < text.size(); i += 8) {
            const auto pair = std::string_view(text).substr(i, 8);
            const auto weight = number(trim(pair.substr(0, 2)), where);
            const auto intensity = number(trim(pair.substr(2)), where);
            const auto y = intensity <= 0.00001 ? 1. : intensity;
            result.push(first + static_cast<double>(result.x.size()) * step, y,
                        std::sqrt(norm * y / (weight == 0. ? 1. : weight)));
        }
    }
    if (!terminated) {
        throw IoError(where + ": missing D1A/D2B end marker");
    }
    return result;
}


Grid uniform_grid(double first, double step, double last, const std::string& where) {
    const double count = std::floor((last - first) / step + 1.5);
    if (!std::isfinite(first) || !std::isfinite(last) || step <= 0. || first > last ||
        !(count >= 1.) || count > 10000000.) {
        throw IoError(where + ": invalid FullProf start, step and end");
    }
    return {first, step, static_cast<std::size_t>(count)};
}

Grid grid_from_line(const std::string& line, const std::string& where) {
    const auto fields = words(std::string_view(line).substr(0, line.find_first_of("!#")));
    if (fields.size() < 3) {
        throw IoError(where + ": expected the FullProf start, step and end header");
    }
    return uniform_grid(number(fields[0], where), number(fields[1], where), number(fields[2], where), where);
}

std::string data_line(std::istream& file, const std::string& where) {
    std::string line;
    if (!std::getline(file, line)) {
        throw IoError(where + ": truncated FullProf data");
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return line;
}

Row packed_columns(std::istream& file, const std::string& where, std::size_t count, std::size_t width) {
    Row result;
    result.reserve(count);
    while (result.size() < count) {
        const auto line = data_line(file, where);
        const auto columns = std::min<std::size_t>(10, count - result.size());
        if (line.size() < columns * width) {
            throw IoError(where + ": incomplete fixed-width FullProf data record");
        }
        for (std::size_t i = 0; i < columns; ++i) {
            result.push_back(number(trim(std::string_view(line).substr(i * width, width)), where));
        }
    }
    return result;
}

Data weighted_counts(const fs::path& path, const std::string& where, bool d20) {
    auto file = input(path);
    Grid grid;
    const std::size_t stride = d20 ? 10 : 8;
    if (d20) {
        const auto runs = words(data_line(file, where));
        if (runs.empty() || number(runs.front(), where) != 1.) {
            throw IoError(where + ": expected a single ILL run");
        }
        data_line(file, where);
        data_line(file, where);
        const auto header = words(data_line(file, where));
        const auto count = words(data_line(file, where));
        if (header.size() < 9 || count.empty()) {
            throw IoError(where + ": incomplete ILL D20 time and step header");
        }
        const int n = integer(number(count.front(), where), where);
        const auto first = number(header[2], where);
        const auto step = number(header[8], where);
        if (n < 1) {
            throw IoError(where + ": invalid ILL D20 point count");
        }
        grid = uniform_grid(first, step, first + (n - 1) * step, where);
    } else {
        grid = grid_from_line(data_line(file, where), where);
    }
    Data result;
    while (result.x.size() < grid.count) {
        const auto line = data_line(file, where);
        const auto columns = std::min<std::size_t>(10, grid.count - result.x.size());
        if (line.size() < stride * columns) {
            throw IoError(where + ": incomplete FullProf weight and intensity record: the file holds fewer than the " +
                          std::to_string(grid.count) + " points its header gives");
        }
        for (std::size_t i = 0; i < columns; ++i) {
            const auto pair = std::string_view(line).substr(i * stride, stride);
            const auto fields = words(pair);
            const auto weight = std::max(1., number(fields.size() == 2 ? fields[0] : trim(pair.substr(0, 2)),
                                                   where));
            const auto intensity = number(fields.size() == 2 ? fields[1] : trim(pair.substr(2)), where);
            const auto y = intensity > 0.00001 ? intensity : 1.;
            result.push(grid.first + static_cast<double>(result.x.size()) * grid.step, y, std::sqrt(y / weight));
        }
    }
    return result;
}

std::optional<Stepped> read_stepped(std::istream& file) {
    std::string line;
    Words fields;
    const auto next = [&] {
        while (std::getline(file, line)) {
            fields = words(std::string_view(line).substr(0, line.find_first_of("!#")));
            if (!fields.empty()) return true;
        }
        return false;
    };
    Stepped read;
    for (int i = 0; i <= 7 && next(); ++i) {
        if (fields.size() < 3 || fields[0].find_first_of("0123456789+-.") != 0) continue;
        read.header = trim(line);
        read.first_line = fields;
        break;
    }
    if (read.header.empty()) return std::nullopt;
    while (next()) {
        Row row;
        for (const std::string& field : fields)
            if (const auto value = detail::fullprof_number(field)) row.push_back(*value);
        if (row.size() != fields.size()) {
            read.only_numbers = false;
            continue;
        }
        read.widths.push_back(row.size());
        if (read.only_numbers) read.values.insert(read.values.end(), row.begin(), row.end());
    }
    return read;
}

Data stepped_data(const fs::path& path, const std::string& where) {
    auto file = input(path);
    const std::optional<Stepped> read = read_stepped(file);
    if (!read) {
        throw IoError(where + ": expected the FullProf start, step and end header");
    }
    const Grid grid = grid_from_line(read->header, where);
    if (read->values.size() < grid.count) {
        throw IoError(where + ": the line '" + read->header + "' is a start, step and end of " + std::to_string(grid.count) +
                      " points, and the file holds " + std::to_string(read->values.size()) + " intensities");
    }
    Data result;
    for (std::size_t i = 0; i < grid.count; ++i) {
        const double y = read->values[i];
        result.push(grid.first + static_cast<double>(i) * grid.step, y, std::sqrt(std::max(1., y)));
    }
    result.unread = read->values.size() - grid.count;
    return result;
}

Data two_axis_data(const fs::path& path, const std::string& where) {
    auto file = input(path);
    for (int i = 0; i < 3; ++i) {
        data_line(file, where);
    }
    const auto header = numbers(words(data_line(file, where)), where);
    if (header.size() < 6) {
        throw IoError(where + ": incomplete two-axis FullProf monitor header");
    }
    const auto grid = grid_from_line(data_line(file, where), where);
    if (static_cast<double>(grid.count) != header[0]) {
        throw IoError(where + ": two-axis FullProf data count disagrees with the grid");
    }
    const auto y = packed_columns(file, where, grid.count, 8);
    const bool supplied = header[3] != 0.;
    const auto uncertainties = supplied ? packed_columns(file, where, grid.count, 8) : Row{};
    const double monitor_ratio = header[4] > 1. && header[5] > 1. ? header[4] / header[5] : 1.;
    Data result;
    result.supplied = supplied;
    // FullProf makes a small uncertainty 1. A zero beside others says that the point was not measured, and stays.
    const bool weighted = std::any_of(uncertainties.begin(), uncertainties.end(), [](double value) { return value != 0.; });
    for (std::size_t i = 0; i < grid.count; ++i) {
        const auto intensity = supplied ? std::max(y[i], 0.0001) : y[i];
        const auto sigma = !supplied                              ? std::sqrt(intensity * monitor_ratio)
                           : weighted && uncertainties[i] == 0.   ? 0.
                           : std::abs(uncertainties[i]) < 0.001 ? 1.
                                                                  : std::abs(uncertainties[i]);
        result.push(grid.first + static_cast<double>(i) * grid.step, intensity, sigma);
    }
    return result;
}

}  // namespace fullprof_text

namespace {

using namespace fullprof_text;

bool all_numbers(const Words& fields) {
    return !fields.empty() && std::all_of(fields.begin(), fields.end(), [](const std::string& f) { return fullprof_number(f).has_value(); });
}

bool whole(const std::string& field) {
    const auto value = fullprof_number(field);
    return value && std::trunc(*value) == *value;
}

// The first lines of a text file, without line ends.
std::vector<std::string> head_lines(std::istream& file, std::size_t count) {
    std::vector<std::string> lines;
    for (std::string line; lines.size() < count && std::getline(file, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line.substr(0, 200));
    }
    return lines;
}

// Whether a file is FullProf's Ins=0: a line of only a start, step and end, then rows of intensities. Rows of two or three
// numbers are x, intensity and uncertainty, and stay so. Only the last row of enough intensities can be as short.
bool is_stepped(std::istream& file) {
    const std::optional<Stepped> read = read_stepped(file);
    if (!read || read->first_line.size() != 3 || !all_numbers(read->first_line) || read->widths.empty()) return false;
    std::size_t count = 0;
    try {
        count = grid_from_line(read->header, {}).count;
    } catch (const IoError&) {
        return false;
    }
    const auto a_point = [](std::size_t width) { return width == 2 || width == 3; };
    const bool enough = read->values.size() >= count;
    const auto last = read->widths.end() - (enough && read->widths.size() > 1 ? 1 : 0);
    return count > 1 && (enough || read->only_numbers) && std::none_of(read->widths.begin(), last, a_point);
}

// Detector count and intensity pairs, `width` characters each.
bool pair_row(const std::string& line, std::size_t width) {
    if (line.empty() || line.size() > 10 * width || line.size() % width != 0) return false;
    for (std::size_t i = 0; i < line.size(); i += width) {
        const std::string pair = line.substr(i, width);
        if (!whole(trim(pair.substr(0, 2))) || !fullprof_number(trim(pair.substr(2)))) return false;
    }
    return true;
}

const char* layout_name(int layout) {
    switch (layout) {
        case 0: return "FullProf Ins=0";
        case 3: return "ILL D1B/D20, FullProf Ins=3";
        case 5: return "ILL two-axis with monitors, FullProf Ins=5";
        default: return "ILL D1A/D2B, FullProf Ins=6";
    }
}

}  // namespace

int ill_layout(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return ill_layout(file);
}

int ill_layout(std::istream& file) {
    const std::vector<std::string> lines = head_lines(file, 6);
    if (lines.size() < 5) return 0;
    std::vector<Words> fields;
    fields.reserve(lines.size());
    for (const std::string& line : lines) fields.push_back(words(line));
    // Ins=3: the run count, a date and time, the numors, nine or more numbers, then the point count. Text may follow the
    // run count and the numors.
    static const std::regex date(R"(\s*\d{1,2}-[A-Za-z]{3}-\d{2,4}\s+\d{1,2}:\d{2}:\d{2}.*)");
    if (!fields[0].empty() && whole(fields[0][0]) && std::regex_match(lines[1], date) && !fields[2].empty() &&
        whole(fields[2][0]) && fields[3].size() >= 9 && all_numbers(fields[3]) && !fields[4].empty() && whole(fields[4][0]))
        return 3;
    // Ins=6: a title, a fixed-width line with the step in columns 17 to 24, the start, the monitors, then pairs.
    if (lines[1].size() >= 24 && all_numbers(fields[1]) && fullprof_number(trim(lines[1].substr(16, 8))) && fields[2].size() == 1 &&
        all_numbers(fields[2]) && fields[3].size() >= 2 && fields[3].size() <= 4 && all_numbers(fields[3]) && pair_row(lines[4], 8))
        return 6;
    // Ins=5: three text lines, n with the monitors, then a start, step and end that give n points.
    const Words grid = words(lines[4].substr(0, lines[4].find_first_of("!#")));
    if (fields[3].size() >= 6 && all_numbers(fields[3]) && whole(fields[3][0]) && whole(fields[3][3]) && grid.size() == 3 &&
        all_numbers(grid)) {
        const auto start = fullprof_number(grid[0]);
        const auto step = fullprof_number(grid[1]);
        const auto end = fullprof_number(grid[2]);
        const auto count = fullprof_number(fields[3][0]);
        if (start && step && end && count && *step > 0. && std::floor((*end - *start) / *step + 1.5) == *count) return 5;
    }
    return 0;
}

bool is_fullprof_steps(std::istream& file) { return is_stepped(file); }

InstrumentData read_fullprof(const std::string& path, const std::string& file_name) {
    const int layout = ill_layout(path);
    InstrumentData file;
    file.header.format = layout_name(layout);
    const std::string where = file_name + " (" + file.header.format + ")";
    const Data data = layout == 0   ? stepped_data(path, where)
                      : layout == 3 ? weighted_counts(path, where, true)
                      : layout == 5 ? two_axis_data(path, where)
                                    : ial_data(path, where);
    if (layout == 5 || layout == 6) {
        std::ifstream input(path, std::ios::binary);
        file.header.sample = trim(head_lines(input, 1).front());
    }
    InstrumentScan scan;
    scan.x = data.x;
    scan.y = data.y;
    scan.sigma = data.sigma;
    scan.supplied = data.supplied;
    scan.temperature = data.temperature;
    if (data.unread > 0)
        scan.note = "the header gives " + std::to_string(data.x.size()) + " points, and the file's last " +
                    std::to_string(data.unread) + " values after them were not read";
    file.scans.push_back(std::move(scan));
    return file;
}

}  // namespace edi::detail
