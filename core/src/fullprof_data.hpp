// SPDX-License-Identifier: BSD-3-Clause
// FullProf's text fields and the ILL powder data layouts (Ins=3, 5 and 6), read by the FullProf project importer and by
// the measured-data route (ADR-0141).
#pragma once

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace edi::detail::fullprof_text {

using Words = std::vector<std::string>;
using Row = std::vector<double>;

std::string trim(std::string_view text);
Words words(std::string_view text);
double number(std::string_view token, const std::string& where);
Row numbers(const Words& fields, const std::string& where);
int integer(double value, const std::string& where);
std::ifstream input(const std::filesystem::path& path);

struct Data {
    std::vector<double> x, y, sigma;
    bool supplied = false;  // a zero uncertainty is the file's own, not made from a zero count
    std::optional<double> temperature;  // K, from an Ins=6 file's Tsample
    std::size_t unread = 0;             // an Ins=0 file's intensities after the last point its header gives

    void push(double coordinate, double intensity, double su) {
        x.push_back(coordinate);
        y.push_back(intensity);
        sigma.push_back(su);
    }
};

struct Grid {
    double first;
    double step;
    std::size_t count;
};

// Every reader names `where` in its refusals.
Grid uniform_grid(double first, double step, double last, const std::string& where);
Grid grid_from_line(const std::string& line, const std::string& where);
std::string data_line(std::istream& file, const std::string& where);
Row packed_columns(std::istream& file, const std::string& where, std::size_t count, std::size_t width);
// Ins=1 (d20 false) and Ins=3 (D1B, D20): pairs of detector count and intensity.
Data weighted_counts(const std::filesystem::path& path, const std::string& where, bool d20);
// An Ins=0 file: a start, step and end in one of its first eight lines, then the intensities in free format. Comments after
// `!` or `#` are passed over.
struct Stepped {
    std::string header;
    Words first_line;                 // the header's fields
    Row values;                       // up to the first line that holds more than numbers
    std::vector<std::size_t> widths;  // how many each line holds
    bool only_numbers = true;
};
std::optional<Stepped> read_stepped(std::istream& file);
Data stepped_data(const std::filesystem::path& path, const std::string& where);
// Ins=5: free format with two monitors.
Data two_axis_data(const std::filesystem::path& path, const std::string& where);
// Ins=6 (D1A, D2B): pairs of detector count and intensity, normalised by the monitors.
Data ial_data(const std::filesystem::path& path, const std::string& where);

}  // namespace edi::detail::fullprof_text
