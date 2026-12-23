// SPDX-License-Identifier: BSD-3-Clause
#include "pattern_index.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace edi::detail {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kHeader = "file,dataset,experiment,state,reduced_chi_square,iterations";

// The rows of a CSV text: cells between commas, one in quotes may hold commas, line ends and
// doubled quotes. A last line without its end was cut off while it was written, and is left out.
std::vector<std::vector<std::string>> csv_rows(std::string_view text) {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row(1);
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c != '"') {
                row.back() += c;
            } else if (i + 1 < text.size() && text[i + 1] == '"') {
                row.back() += '"';
                ++i;
            } else {
                quoted = false;
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            row.emplace_back();
        } else if (c == '\n') {
            if (!row.back().empty() && row.back().back() == '\r') row.back().pop_back();
            rows.push_back(std::exchange(row, std::vector<std::string>(1)));
        } else {
            row.back() += c;
        }
    }
    return rows;
}

std::string cell(const std::string& text) {
    if (text.find_first_of(",\"\r\n") == std::string::npos) return text;
    std::string out = "\"";
    for (const char c : text) out += c == '"' ? "\"\"" : std::string(1, c);
    return out + "\"";
}

// The file's text, nothing when it is not there.
std::optional<std::string> file_text(const fs::path& path) {
    std::error_code error;
    if (!fs::exists(path, error) && !error) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (in.bad()) throw std::runtime_error("cannot read " + path.string());
    return text;
}

std::optional<int> whole_number(const std::string& text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

// from_chars for doubles is missing on the oldest macOS the app runs on. NaN for a cell that holds
// no number.
double real(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double value = 0.0;
    return in >> value && in.peek() == std::istringstream::traits_type::eof()
               ? value
               : std::numeric_limits<double>::quiet_NaN();
}

}  // namespace

bool PatternFit::same(const PatternFit& other) const {
    if (iterations != other.iterations) return false;
    if (!std::isfinite(reduced_chi_square) || !std::isfinite(other.reduced_chi_square))
        return std::isfinite(reduced_chi_square) == std::isfinite(other.reduced_chi_square);
    return std::abs(reduced_chi_square - other.reduced_chi_square) <=
           1e-3 * std::max(std::abs(reduced_chi_square), std::abs(other.reduced_chi_square));
}

std::optional<std::vector<PatternEntry>> read_pattern_index(const std::string& root) {
    const std::optional<std::string> text = file_text(fs::path(root) / kPatternsIndex);
    if (!text) return std::nullopt;
    const std::vector<std::vector<std::string>> rows = csv_rows(*text);
    if (rows.empty() || pattern_index_text({}) != text->substr(0, kHeader.size() + 1))
        throw std::runtime_error(std::string(kPatternsIndex) +
                                 " is not an index of saved patterns");
    std::vector<PatternEntry> entries;
    std::map<std::string, std::size_t> place;
    for (std::size_t r = 1; r < rows.size(); ++r) {
        const std::vector<std::string>& row = rows[r];
        const std::string& state = row.size() == 6 ? row[3] : std::string();
        // A name, not a path: what is listed here may be removed.
        const bool plain = !row[0].empty() && row[0] != "." && row[0] != ".." &&
                           row[0].find_first_of("/\\") == std::string::npos;
        if ((state != "current" && state != "pending" && state != "removed") || !plain)
            throw std::runtime_error(std::string(kPatternsIndex) + " has a damaged line " +
                                     std::to_string(r + 1));
        PatternEntry entry{row[0], row[1], row[2], state == "current", std::nullopt};
        if (const std::optional<int> iterations = whole_number(row[5]))
            entry.fit = PatternFit{real(row[4]), *iterations};
        const auto [at, fresh] = place.try_emplace(entry.file, entries.size());
        if (fresh) entries.emplace_back();
        entries[at->second] = std::move(entry);
        if (state == "removed") entries[at->second].file.clear();
    }
    std::erase_if(entries, [](const PatternEntry& entry) { return entry.file.empty(); });
    return entries;
}

std::string pattern_index_line(const PatternEntry& entry, bool gone) {
    const char* state = gone ? "removed" : entry.current ? "current" : "pending";
    return cell(entry.file) + "," + cell(entry.dataset) + "," + cell(entry.experiment) + "," +
           state + "," +
           (entry.fit
                ? std::format("{:.17g},{}", entry.fit->reduced_chi_square, entry.fit->iterations)
                : ",") +
           "\n";
}

std::string pattern_index_text(const std::vector<PatternEntry>& entries) {
    std::string out = std::string(kHeader) + "\n";
    for (const PatternEntry& entry : entries) out += pattern_index_line(entry);
    return out;
}

std::optional<std::map<std::string, std::optional<PatternFit>>> pattern_fits(
    const std::string& root) {
    const std::optional<std::string> text = file_text(fs::path(root) / "analysis" / "results.csv");
    if (!text) return std::nullopt;
    std::map<std::string, std::optional<PatternFit>> fits;
    const std::vector<std::vector<std::string>> rows = csv_rows(*text);
    if (rows.empty()) return fits;
    const auto column = [&header = rows.front()](std::string_view name) {
        return static_cast<std::size_t>(std::find(header.begin(), header.end(), name) -
                                        header.begin());
    };
    const std::size_t chi = column("fit_result.reduced_chi_square");
    const std::size_t iterations = column("fit_result.iterations");
    const std::size_t termination = column("fit_result.termination");
    for (std::size_t r = 1; r < rows.size(); ++r) {
        const std::vector<std::string>& row = rows[r];
        const std::string dataset = row[0].substr(row[0].rfind('/') + 1);  // npos + 1 is 0
        if (termination < row.size() && row[termination] == "not_physical") {
            fits[dataset] = std::nullopt;
            continue;
        }
        PatternFit fit;
        fit.reduced_chi_square = real(chi < row.size() ? row[chi] : std::string());
        fit.iterations =
            whole_number(iterations < row.size() ? row[iterations] : std::string()).value_or(0);
        fits[dataset] = fit;
    }
    return fits;
}

}  // namespace edi::detail
