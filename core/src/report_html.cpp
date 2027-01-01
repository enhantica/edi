// SPDX-License-Identifier: BSD-3-Clause
#include "edi/ascii_text.hpp"
#include "edi/report_html.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <regex>
#include <sstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "edi/display.hpp"
#include "edi/report.hpp"
#include "report_json.hpp"
#include "whole_file.hpp"

// The HTML report (edi ADR-0036): the text sections written here from the model, set after the owner's reference
// report (diffraction-lib's, 2026-10-13), and report.js drawing the charts from the model's JSON in the same file.

namespace edi::detail {
extern const char* const kReportJs;  // data/report/report.js, embedded by core/CMakeLists.txt
}  // namespace edi::detail

namespace edi {

namespace {

// plotly.js's Subresource Integrity hash, of the vendored file (the same bytes the web address serves).
constexpr const char* kPlotlyIntegrity = "sha256-fFk7ntoOdKHQczXPicv3pV/8EUkJmAw3Ka+DVFO9sCo=";

constexpr const char* kStyle = R"css(
:root {
  color-scheme: light;
  --paper: #ffffff;
  --page-bg: #8a8a8a;
  --ink: #000000;
  --muted: #5f6368;
  /* The table header and stripes in the docs' code-cell colour, so a report view on a notebook page matches its code
     blocks (the owner, 2026-11-09). */
  --rowshade: #f5f5f5;
  --tableborder: #bec7d0;
  /* The charts' frames, between the tables' border and the grid, and their lighter grid (the owner, 2026-11-08). */
  --chartframe: #d4dce4;
  --chartgrid: #ebf0f8;
  --bw: 0.4pt;
  --body-font: 'Utopia', 'Charter', 'Bitstream Charter', Georgia, 'Times New Roman', serif;
  --head-font: 'PT Sans', 'Trebuchet MS', 'Segoe UI', sans-serif;
  --body-size: 10.04pt;
  --chart-ink: #444444;  /* the charts' text, plotly's own grey */
  /* Links in the brand's colour, the same once visited; a page showing a view (the docs) may set its own. */
  --link: #0084c7;
  --link-hover: #0084c7;
  --colsep: 9pt;
  --wide-colsep: 4pt;
  --lead: 20.4pt;
}
* { box-sizing: border-box; }
a, a:visited { color: var(--link); }
a:hover, a:focus { color: var(--link-hover); }
html { background: var(--page-bg); }
body {
  margin: 0;
  padding: 24px 0;
  background: var(--page-bg);
  color: var(--ink);
  font-family: var(--body-font);
  font-size: var(--body-size);
  font-variant-numeric: lining-nums;
  line-height: var(--lead);
}
.report-shell {
  width: 21.59cm;
  min-height: 27.94cm;
  margin: 0 auto;
  padding: 2.5cm;
  background: var(--paper);
  box-shadow: 0 2px 14px rgb(0 0 0 / 45%);
  display: flex;
  flex-direction: column;
  align-items: stretch;
}
.report-title, h1, h2, h3, h4 { margin: 0; font-family: var(--head-font); font-weight: 400; line-height: 1.2; }
.report-title { margin: 0 0 22.8pt; }
.report-title .t1 { margin: 0 0 14pt; font-size: 14.35pt; line-height: 1.15; }
.report-title .t2 { margin: 0; font-size: 17.22pt; line-height: 1.15; }
.report-title .authors { margin: 7pt 0 0; font-family: var(--body-font); font-size: 10.04pt; color: var(--muted); }
h2 { margin: 16.8pt 0 7pt; font-size: 14.35pt; }
h3 { margin: 17.5pt 0 10.8pt; font-size: 11.96pt; }
h4 { margin: 13.2pt 0 6.2pt; font-size: 10.91pt; }
.section-number { margin-right: 0.5em; }
p { margin: 11.9pt 0 20.4pt; hyphens: auto; text-align: justify; }
p.note { margin: 1.55pt 0 9.5pt; color: var(--muted); text-align: left; }
.record + .record { margin-top: 26px; }
table {
  width: auto;
  max-width: 100%;
  margin: 1.55pt 0 9.5pt;
  border: var(--bw) solid var(--tableborder);
  border-collapse: collapse;
  font-variant-numeric: lining-nums tabular-nums;
}
thead tr { background: var(--rowshade); }
tbody tr:nth-child(even) { background: var(--rowshade); }
tbody tr:nth-child(odd) { background: var(--paper); }
thead th { border-bottom: var(--bw) solid var(--tableborder); }
th, td {
  padding: 0 var(--colsep);
  text-align: left;
  vertical-align: baseline;
  font-weight: 400;
  line-height: var(--lead);
  white-space: nowrap;
}
.numeric { text-align: right; }
.numeric-header { text-align: center; }
.number {
  display: inline-grid;
  grid-template-columns: var(--number-left) 0.35ch var(--number-right);
  white-space: nowrap;
}
.number-left { text-align: right; }
.number-dot { text-align: center; }
.number-right { text-align: left; }
.number-joined { grid-column: 2 / 4; }
.key-value .key { padding-right: 28px; }
.table-scroll { max-width: 100%; margin: 1.55pt 0 9.5pt; overflow-x: auto; }
.table-scroll table { margin: 0; }
.wide-table th, .wide-table td { padding: 0 var(--wide-colsep); }
td.wrap { white-space: normal; }
/* The change and the bounds: right-aligned. */
td.change, th.change { text-align: right; white-space: nowrap; }
/* A poorly determined or strongly correlated parameter's s.u., its reasons in the title (edi ADR-0085). */
td.su-flag, td.su-flag span, .su-flag-term { color: #c8323c; }
table.correlations { border: none; }
table.correlations tbody tr { background: none; }
table.correlations thead tr { background: none; }
table.correlations thead th { border-bottom: none; text-align: center; }
table.correlations td {
  width: 3.2em;
  min-width: 3.2em;
  height: 3.2em;
  padding: 0;
  border: var(--bw) solid var(--tableborder);
  text-align: center;
  vertical-align: middle;
}
/* A figure is spaced as a table is; a structure view is also framed as one, a chart has no border round it (the
   owner, 2026-10-13 and 2026-10-14). */
.figure { margin: 1.55pt 0 9.5pt; }
.pattern-figure, .comparison-figure { position: relative; width: 100%; height: 440px; }
/* A scan's evolution: one chart per parameter, one to a row, its height to its width the app's Evolution tab's (the
   owner, 2026-10-14). */
.evolution-figure { aspect-ratio: 100 / 105; min-width: 0; box-sizing: border-box; overflow: hidden; }
.structure-figure {
  position: relative;
  width: 100%;
  aspect-ratio: 4 / 3;
  overflow: hidden;
  border: var(--bw) solid var(--tableborder);
}
.figure-note {
  display: flex;
  align-items: center;
  justify-content: center;
  color: var(--muted);
  font-family: var(--head-font);
}
.structure-legend {
  position: absolute;
  bottom: 10px;
  left: 10px;
  padding: 6px 10px;
  border: 1px solid #e2e2e2;
  background: rgb(255 255 255 / 70%);
  font: 12px/1.7 var(--head-font);
}
.structure-legend .atom-mark {
  display: inline-block;
  width: 16px;
  height: 16px;
  margin-right: 7px;
  vertical-align: middle;
}
.structure-legend .atom-mark svg { width: 100%; height: 100%; fill: currentColor; }
.axis-letter {
  position: absolute;
  transform: translate(-50%, -50%);
  pointer-events: none;
  font: 700 18px/1 var(--head-font);
}
.atom-label {
  position: absolute;
  transform: translate(-50%, -50%);
  pointer-events: none;
  font: 12px/1 var(--head-font);
  text-shadow: 0 0 2px #fff, 0 0 2px #fff;
}
/* The structure view's and the pattern chart's toolbars, as the app has them. */
.viewer-toolbar { position: absolute; top: 10px; right: 10px; display: flex; gap: 4px; }
.viewer-toolbar .gap { width: 8px; }
.viewer-button {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  width: 30px;
  height: 30px;
  padding: 0;
  border: 1px solid #dcdcdc;
  background: #f4f4f4;
  color: #333;
  cursor: pointer;
  font: 700 16px/1 var(--head-font);
}
.viewer-button:hover { background: #e9e9e9; }
.viewer-button[aria-pressed="true"] { color: #00a3e3; }
.viewer-button:disabled { opacity: 0.4; cursor: default; }
.viewer-button svg { width: 19px; height: 19px; fill: currentColor; }
.viewer-toolbar select {
  height: 30px;
  padding: 0 4px;
  border: 1px solid #dcdcdc;
  background: #f4f4f4;
  color: #333;
  font: 13px/1 var(--head-font);
  cursor: pointer;
}
/* The fitted parameters' column notes: one term to a line, the explanations aligned. */
.column-notes { list-style: disc; margin: 0 0 9.5pt; padding-left: 1.4em; font-size: 0.92em; }
.column-notes .term { display: inline-block; min-width: 4.4em; margin-right: 0.5em; font-weight: 700; }
/* A pattern chart's tick-row label: the structure's icon and name, as the app's chart writes them. */
.pattern-row-label {
  position: absolute;
  transform: translateY(-50%);
  display: inline-flex;
  align-items: center;
  gap: 4px;
  font: 12px/1 var(--head-font);
  white-space: nowrap;
  pointer-events: none;
}
.pattern-row-label svg { width: 16px; height: 16px; fill: currentColor; }
@media (max-width: 700px) {
  html, body { background: var(--paper); }
  body { padding: 0; }
  .report-shell { width: 100%; min-height: 0; padding: 24px 16px 42px; box-shadow: none; }
}
@media print {
  html, body { background: none; }
  body { padding: 0; }
  .report-shell { width: auto; min-height: 0; padding: 0; box-shadow: none; }
}
)css";

// Text as HTML: the five characters with a meaning there written as entities.
std::string escaped(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '"':
                out += "&quot;";
                break;
            case '\'':
                out += "&#39;";
                break;
            default:
                out += c;
        }
    }
    return out;
}

// A row's or a column's title as HTML, the index of the quantity it starts with below the line: Rwp, R Bragg, Uiso (Å²),
// H_G, |F_M⊥|². What follows a comma is a user's name (`Rwp, <experiment>`) and stays as written, as every value does. The
// app's ApplicationInfo::quantityPresentation holds the same names.
std::string quantity_html(std::string_view title) {
    static const std::regex name(
        R"(^(?:(?:(c?R)(?:_?(wp|p|exp|int)|[ _]?(Bragg|F|mag)|-(sigma))|([BU]) ?(iso|eq|aniso|ani)|(H)_([GL]))(?=$|, | \()|(\|F)_(M⊥)(?=\|)))");
    std::cmatch found;
    if (!std::regex_search(title.data(), title.data() + title.size(), found, name)) return escaped(title);
    return found.format("$1$5$7$9<sub>$2$3$4$6$8$10</sub>") + escaped(title.substr(static_cast<std::size_t>(found.length())));
}

// A chart's title as HTML: `Rwp 2.31 % · χ² 1.04`, each part starting with its quantity's name.
std::string figure_title_html(std::string_view title) {
    constexpr std::string_view dot = " \xC2\xB7 ";
    std::string out;
    while (true) {
        const std::size_t end = title.find(dot);
        const std::string_view part = title.substr(0, end);
        const std::size_t name = std::min(part.find(' '), part.size());
        out += quantity_html(part.substr(0, name)) + escaped(part.substr(name));
        if (end == std::string_view::npos) return out;
        out += dot;
        title.remove_prefix(end + dot.size());
    }
}

// Code as the text of a <script> element: a "</script" in it, in any case, would end the element early, so its "/" is
// written as "\/", which JavaScript reads the same inside a string.
std::string script_text(std::string_view code) {
    std::string out;
    out.reserve(code.size());
    for (std::size_t i = 0; i < code.size(); ++i) {
        out += code[i];
        if (code[i] == '<' && i + 7 < code.size() && code[i + 1] == '/') {
            const std::string tag = ascii_lower(std::string(code.substr(i + 2, 6)));
            if (tag == "script") {
                out += '\\';
            }
        }
    }
    return out;
}

std::string base64(std::string_view data) {
    static constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const std::size_t count = std::min<std::size_t>(3, data.size() - i);
        std::uint32_t group = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            group = (group << 8U) | (k < count ? static_cast<unsigned char>(data[i + k]) : 0U);
        }
        for (std::size_t k = 0; k < 4; ++k) {
            out += k <= count ? kDigits[(group >> (18U - 6U * k)) & 0x3FU] : '=';
        }
    }
    return out;
}

// The number of characters in UTF-8 text.
std::size_t characters(std::string_view text) {
    return static_cast<std::size_t>(std::count_if(
        text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }));
}

std::string whole(std::size_t number) { return std::to_string(number); }

// A number's text split at its decimal point, as the Report page's tables split it: the sign and whole digits; then the
// decimals with an s.u. bracket, an exponent and units after a space. Absent for a text that is not a number.
struct NumberParts {
    std::string left, right;
    bool dot = false;
};

// Moves `at` past the digits there; how many there were.
std::size_t skip_digits(std::string_view text, std::size_t& at) {
    const std::size_t start = at;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
        ++at;
    }
    return at - start;
}

// Moves `at` past the superscript digits there; how many there were.
std::size_t skip_superscript_digits(std::string_view text, std::size_t& at) {
    std::size_t count = 0;
    for (;;) {
        if (text.substr(at).starts_with("\xC2\xB9") || text.substr(at).starts_with("\xC2\xB2") ||
            text.substr(at).starts_with("\xC2\xB3")) {
            at += 2;
        } else if (text.substr(at, 2) == "\xE2\x81" && at + 2 < text.size() &&
                   (text[at + 2] == '\xB0' || (text[at + 2] >= '\xB4' && text[at + 2] <= '\xB9'))) {
            at += 3;
        } else {
            break;
        }
        ++count;
    }
    return count;
}

// Moves `at` past an exponent, when one is there, and sets `any` for it; false for an exponent without digits.
bool read_exponent(std::string_view text, std::size_t& at, bool& any) {
    // A table's scientific notation, "1.87×10⁻¹⁰" (table_number): the exponent's superscript digits follow the digits.
    if (text.substr(at).starts_with("\xC3\x97" "10")) {
        at += 4;
        if (text.substr(at).starts_with("\xE2\x81\xBB")) at += 3;  // superscript minus
        if (skip_superscript_digits(text, at) == 0) {
            return false;
        }
        any = true;
    } else if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
        ++at;
        if (at < text.size() && (text[at] == '-' || text[at] == '+')) {
            ++at;
        }
        if (skip_digits(text, at) == 0) {
            return false;
        }
        any = true;
    }
    return true;
}

// Moves `at` past an s.u. bracket, when one is there, and sets `any` for it; false for a bracket that is not whole.
bool read_su_bracket(std::string_view text, std::size_t& at, bool& any) {
    if (at < text.size() && text[at] == '(') {
        ++at;
        if (skip_digits(text, at) == 0 || at >= text.size() || text[at] != ')') {
            return false;
        }
        ++at;
        any = true;
    }
    return true;
}

std::optional<NumberParts> number_parts(std::string_view text) {
    std::size_t at = 0;
    if (text.starts_with("\xE2\x88\x92")) {  // U+2212, the minus sign
        at = 3;
    } else if (!text.empty() && (text[0] == '-' || text[0] == '+')) {
        at = 1;
    }
    bool any = skip_digits(text, at) > 0;
    NumberParts parts;
    parts.left = std::string(text.substr(0, at));
    if (at < text.size() && text[at] == '.') {
        parts.dot = true;
        ++at;
    }
    const std::size_t right = at;
    any = skip_digits(text, at) > 0 || any;
    if (!read_su_bracket(text, at, any)) {
        return std::nullopt;
    }
    if (!read_exponent(text, at, any)) {
        return std::nullopt;
    }
    const std::string_view rest = text.substr(at);
    const bool units =
        rest.empty() || (rest.size() >= 2 && rest[0] == ' ' && rest[1] != ' ' && (rest[1] < '0' || rest[1] > '9'));
    if (!units || !any) {
        return std::nullopt;
    }
    parts.right = std::string(text.substr(right));
    return parts;
}

// A number's part after its point, escaped. Units right after the whole digits (90 deg) keep the space before them,
// which a cell or a grid item would drop at its start.
std::string right_html(const NumberParts& parts) {
    return parts.right.starts_with(' ') ? "&#160;" + escaped(std::string_view(parts.right).substr(1))
                                        : escaped(parts.right);
}

// A column of numbers when every cell of it that has text is a number and one is: its widest parts, in characters.
struct ColumnLayout {
    bool numeric = false;
    std::size_t left = 0, right = 0;
};

std::vector<ColumnLayout> layout_of(const std::vector<std::vector<std::string>>& rows, std::size_t columns) {
    std::vector<ColumnLayout> out(columns);
    for (std::size_t column = 0; column < columns; ++column) {
        std::size_t numbers = 0, others = 0;
        for (const std::vector<std::string>& row : rows) {
            if (column >= row.size() || row[column].empty()) {
                continue;
            }
            if (const std::optional<NumberParts> parts = number_parts(row[column])) {
                ++numbers;
                out[column].left = std::max(out[column].left, characters(parts->left));
                out[column].right = std::max(out[column].right, characters(parts->right));
            } else {
                ++others;
            }
        }
        out[column].numeric = numbers > 0 && others == 0;
    }
    return out;
}

// A value with its units after a space: 90 deg, 3.88 Å.
std::string with_units(const ReportRow& row) {
    if (row.units.empty()) {
        return row.text;
    }
    return row.text + " " + row.units;
}

// A correlation cell's colour: from white at 0 to diffraction-lib's red at -1 or blue at 1, as the Correlations tab
// colours it.
std::string correlation_colour(double value) {
    static constexpr std::array<int, 3> kNegative{0xD7, 0x30, 0x27};
    static constexpr std::array<int, 3> kPositive{0x45, 0x75, 0xB4};
    const std::array<int, 3>& end = value < 0.0 ? kNegative : kPositive;
    const double share = std::min(1.0, std::fabs(value));
    static const char* const kDigits = "0123456789abcdef";
    std::string out = "#";
    for (const int channel : end) {
        const auto mixed = static_cast<unsigned>(std::lround(255.0 + (channel - 255.0) * share));
        out += kDigits[mixed >> 4U];
        out += kDigits[mixed & 0xFU];
    }
    return out;
}

std::string fixed2(double value) {
    std::array<char, 64> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed, 2);
    return {buffer.data(), result.ptr};
}

// The static report's style sheet, in the subset a rich-text engine reads: lengths in px at 96 to the inch, the HTML
// report's points times 4/3.
constexpr const char* kDocumentStyle = R"css(
h2, h3, h4 { font-weight: normal; }
h2 { font-size: 14.35pt; margin-top: 22.4px; margin-bottom: 9.3px; }
h3 { font-size: 11.96pt; margin-top: 23.3px; margin-bottom: 14.4px; }
h4 { font-size: 10.91pt; margin-top: 17.6px; margin-bottom: 8.3px; }
p { margin-top: 0px; margin-bottom: 0px; }
p.description { margin-top: 15.9px; margin-bottom: 27.2px; }
p.note { margin-top: 2.1px; margin-bottom: 12.7px; color: #5f6368; }
p.t1 { font-size: 14.35pt; margin-bottom: 18.7px; }
p.t2 { font-size: 17.22pt; }
p.authors { margin-top: 9.3px; color: #5f6368; }
p.after-title { margin-bottom: 30.4px; }
table { margin-top: 2.1px; margin-bottom: 12.7px; }
)css";

constexpr const char* kRowShade = "#ebf0f8";
constexpr const char* kPaper = "#ffffff";
// The static tables' borders: finer and lighter than the HTML report's, which print bolder (the owner, 2026-10-14).
// Written as a side's shorthand, as Qt rounds a side's width alone to whole pixels.
constexpr const char* kTableBorder = "#d3d9df";
constexpr const char* kDocumentBorderWidth = "0.5px";

// A cell of a static table: its HTML, its alignment, the columns it spans and its padding at each side, in px.
struct DocumentCell {
    std::string html;
    const char* align = "left";
    std::size_t span = 1;
    double left = 4.0, right = 4.0;
};

class Writer {
public:
    // The HTML report's text sections; with `figure_width`, the static report's, its figures that wide.
    explicit Writer(const ReportModel& model, std::optional<double> figure_width = std::nullopt)
        : model_(model), figure_width_(figure_width) {}

    std::string body() {
        if (!document()) {
            out_ += "<main class=\"report-shell\">\n";
        }
        title_block();
        for (const ReportSection section : model_.sections) {
            ++section_;
            if (!document()) {
                out_ += "<section id=\"" + std::string(report_section_name(section)) + "\">\n";
            }
            switch (section) {
                case ReportSection::Summary:
                    summary();
                    break;
                case ReportSection::Analysis:
                    heading(2, number(), "Analysis");
                    for (std::size_t i = 0; i < model_.analysis.size(); ++i) {
                        category(model_.analysis[i], 3);
                        // No fitted values to list before a fit, or where a scan's template was refused.
                        if (model_.analysis[i].id == "fit_result" && model_.fitted) fitted_parameters();
                    }
                    for (const ReportCategory& part : model_.relations) {
                        category(part, 3);
                    }
                    break;
                case ReportSection::Structures:
                    heading(2, number(), "Structures");
                    for (std::size_t i = 0; i < model_.structures.size(); ++i) {
                        record(model_.structures[i].id, model_.structures[i].categories, i, "structure");
                    }
                    break;
                case ReportSection::Experiments:
                    heading(2, number(), "Experiments");
                    for (std::size_t i = 0; i < model_.experiments.size(); ++i) {
                        record(model_.experiments[i].id, model_.experiments[i].categories, i, "pattern");
                    }
                    break;
                case ReportSection::Correlations:
                    heading(2, number(), category_label("fit_parameter_correlation"));
                    correlations();
                    break;
                case ReportSection::Evolution:
                    heading(2, number(), "Evolution");
                    note("The fitted parameters across the scan\xE2\x80\x99s datasets");
                    // One chart per parameter, as the Evolution tab lists them (report.js draws each).
                    if (model_.evolution && !model_.evolution->empty()) {
                        evolution_figures();
                    }
                    break;
            }
            if (!document()) {
                out_ += "</section>\n";
            }
        }
        if (!document()) {
            out_ += "</main>\n";
        }
        return std::move(out_);
    }

    // One part of the report for a notebook (edi ADR-0079), with the HTML report's own pieces.
    std::string view(const ReportView& part) {
        out_ += "<main class=\"report-view\">\n";
        switch (part.kind) {
            case ReportViewKind::Pattern: {
                if (part.index >= model_.experiments.size()) {
                    throw std::invalid_argument("report view: no experiment " + whole(part.index));
                }
                if (!charts()) {
                    note("The charts are left out of this report");
                    break;
                }
                out_ += "<div class=\"figure pattern-figure\" data-index=\"" + whole(part.index) + "\"";
                if (part.x_min) {
                    out_ += " data-x-min=\"" + shortest(*part.x_min) + "\"";
                }
                if (part.x_max) {
                    out_ += " data-x-max=\"" + shortest(*part.x_max) + "\"";
                }
                out_ += "></div>\n";
                break;
            }
            case ReportViewKind::Structure:
                if (part.index >= model_.structures.size()) {
                    throw std::invalid_argument("report view: no structure " + whole(part.index));
                }
                if (!charts()) {
                    note("The charts are left out of this report");
                    break;
                }
                out_ += "<div class=\"figure structure-figure\" data-index=\"" + whole(part.index) + "\"></div>\n";
                break;
            case ReportViewKind::FitResults:
                for (const ReportCategory& category_part : model_.analysis) {
                    if (category_part.id == "fit_result") {
                        category(category_part, 3);
                    }
                }
                // No fitted values to list where the fit produced none (a refused scan dataset).
                if (model_.fitted) fitted_parameters();
                break;
            case ReportViewKind::Correlations:
                heading(3, "", category_label("fit_parameter_correlation"));
                correlations();
                break;
            case ReportViewKind::Evolution:
                heading(3, "", "Evolution");
                if (model_.evolution && !model_.evolution->empty()) {
                    evolution_figures();
                } else {
                    note("No scan results to show");
                }
                break;
            case ReportViewKind::Parameters:
                parameters(part.parameters);
                break;
            case ReportViewKind::Comparison:
                comparison(part);
                break;
            case ReportViewKind::Relations:
                if (model_.relations.empty()) {
                    note("No aliases or constraints");
                }
                for (const ReportCategory& category_part : model_.relations) {
                    category(category_part, 3);
                }
                break;
        }
        out_ += "</main>\n";
        return std::move(out_);
    }

private:
    bool document() const { return figure_width_.has_value(); }

    // A comparison view's figure: the experiment's chart styles from the model, the two patterns and their difference
    // in the figure's data, as JSON.
    void comparison(const ReportView& part) {
        if (part.index >= model_.experiments.size()) {
            throw std::invalid_argument("report view: no experiment " + whole(part.index));
        }
        const ReportComparison* data = part.comparison ? &*part.comparison : nullptr;
        if (data == nullptr || data->x.empty() || data->reference.size() != data->x.size() ||
            data->candidate.size() != data->x.size()) {
            throw std::invalid_argument("report view: a comparison needs x, reference and candidate of one length");
        }
        if (!charts()) {
            note("The charts are left out of this report");
            return;
        }
        const auto number = [](double value) { return std::isfinite(value) ? shortest(value) : std::string("null"); };
        const auto values = [&number](const std::vector<double>& column) {
            std::string out = "[";
            for (std::size_t i = 0; i < column.size(); ++i) {
                out += (i > 0 ? "," : "") + number(column[i]);
            }
            return out + "]";
        };
        std::vector<double> difference(data->x.size());
        for (std::size_t i = 0; i < difference.size(); ++i) {
            difference[i] = data->candidate[i] - data->reference[i];
        }
        const std::string json = "{\"x\":" + values(data->x) + ",\"reference\":{\"name\":" +
                                 json_text(data->reference_label) + ",\"y\":" + values(data->reference) +
                                 "},\"candidate\":{\"name\":" + json_text(data->candidate_label) +
                                 ",\"y\":" + values(data->candidate) +
                                 "},\"difference\":{\"name\":\"Difference\",\"y\":" + values(difference) + "}}";
        out_ += "<div class=\"figure comparison-figure\" data-index=\"" + whole(part.index) + "\" data-comparison=\"" +
                escaped(json) + "\"></div>\n";
    }

    // Text as a JSON string.
    static std::string json_text(std::string_view text) {
        std::string out = "\"";
        for (const char c : text) {
            if (c == '"' || c == '\\') {
                out += '\\';
                out += c;
            } else if (static_cast<unsigned char>(c) < 0x20) {
                out += ' ';
            } else {
                out += c;
            }
        }
        return out + "\"";
    }

    static std::string shortest(double value) {
        std::array<char, 32> buffer{};
        const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
        return {buffer.data(), result.ptr};
    }

    // A parameter's documentation, as the app links its name (Session::documentationUrl): the parameters page at the
    // item's anchor; none without a dictionary item.
    static std::string documentation(const std::string& uid) {
        if (uid.empty()) return {};
        std::string anchor = uid;
        std::replace(anchor.begin(), anchor.end(), '_', '-');
        std::replace(anchor.begin(), anchor.end(), '.', '-');
        return "https://easydiffraction.org/physics/parameters/#" + anchor;
    }

    // The parameter list as diffraction-lib's tables show it: free, fittable or every parameter, each row numbered,
    // placed by datablock, category and entry, its name linked to its documentation, its value and s.u. apart, its
    // admissible range and units, and for the last two whether it is free.
    void parameters(ReportParameterSet which) {
        const char* title = which == ReportParameterSet::Free       ? "Free parameters"
                            : which == ReportParameterSet::Fittable ? "Fittable parameters"
                                                                    : "Parameters";
        heading(3, "", title);
        ReportTable list;
        list.wrap_names = true;
        list.columns = {"#", "datablock", "category", "entry", "parameter", "value", "s.u.", "min", "max", "units"};
        if (which != ReportParameterSet::Free) {
            list.columns.emplace_back("free");
        }
        for (const ReportParameter& parameter : model_.parameters) {
            if ((which == ReportParameterSet::Free && !parameter.free) ||
                (which == ReportParameterSet::Fittable && !parameter.fittable)) {
                continue;
            }
            std::vector<std::string> row{whole(list.rows.size() + 1), parameter.datablock, parameter.category,
                                         parameter.entry, parameter.name, parameter.value_cell, parameter.su_cell,
                                         parameter.min_cell, parameter.max_cell, parameter.units};
            if (which != ReportParameterSet::Free) {
                row.emplace_back(parameter.free ? "Yes" : "No");
            }
            std::vector<std::string> links(row.size());
            links[4] = documentation(parameter.uid);
            list.rows.push_back(std::move(row));
            list.links.push_back(std::move(links));
        }
        if (list.rows.empty()) {
            note(which == ReportParameterSet::Free ? "No free parameters" : "No parameters");
            return;
        }
        table(list);
    }

    // A fitted parameter's name as the app's Analysis table has it, its block in words where the app draws an icon.
    static std::string fitted_name(const ReportParameter& parameter) {
        std::string name = parameter.datablock.empty() ? std::string() : parameter.datablock + " \u00B7 ";
        if (!parameter.entry.empty()) name += parameter.entry + " ";
        return name + parameter.label;
    }

    // A bound as the app's table shows it: none for an unbounded mode amplitude.
    static std::string bound(const ReportParameter& parameter, const std::string& cell) {
        const bool amplitude = parameter.category.starts_with("iso_") && parameter.category.ends_with("mode");
        return amplitude && cell.ends_with("inf") ? std::string() : cell;
    }

    // How far the fit moved a parameter, signed as the app writes it.
    static std::string signed_change(const ReportParameter& parameter) {
        if (!parameter.start) return {};
        const std::string percent = change_percent(parameter.value, *parameter.start);
        if (percent.empty()) return {};
        const char* sign = parameter.value > *parameter.start ? "+" : parameter.value < *parameter.start ? "\u2212" : "";
        return sign + display_exponents(percent);
    }

    // The fitted parameters after the fit's summary, in the columns of the app's Analysis table, then what four of them
    // mean. The report and the fit_results view have the same table (ADR-0036).
    void fitted_parameters() {
        ReportTable list;
        list.wrap_names = true;
        list.columns = {"#", "name", "start", "value", "", "s.u.", "change", "min", "max"};
        for (const ReportParameter& parameter : model_.parameters) {
            if (!parameter.fitted) continue;
            std::vector<std::string> row{whole(list.rows.size() + 1), fitted_name(parameter), parameter.start_cell,
                                         parameter.value_cell,        parameter.units,        parameter.su_cell,
                                         signed_change(parameter),    bound(parameter, parameter.min_cell),
                                         bound(parameter, parameter.max_cell)};
            std::vector<std::string> links(row.size());
            links[1] = documentation(parameter.uid);
            list.rows.push_back(std::move(row));
            list.links.push_back(std::move(links));
            std::string reasons;
            if (parameter.su_poor) reasons = su_poor_text();
            if (!parameter.su_partner.empty()) {
                SuMarks marks;
                marks.partner = parameter.su_partner;
                marks.correlation = parameter.su_correlation;
                reasons += (reasons.empty() ? "" : "\n") + su_correlated_text(marks);
            }
            su_reasons_.push_back(std::move(reasons));
        }
        if (list.rows.empty()) {
            su_reasons_.clear();
            return;
        }
        heading(3, "", category_label("fit_result_parameter"));
        su_column_ = 5;
        right_from_ = 6;
        table(list);
        right_from_ = static_cast<std::size_t>(-1);
        su_column_ = static_cast<std::size_t>(-1);
        su_reasons_.clear();
        // What the four columns mean, one term to a line, as diffraction-lib lists them (fitted_columns).
        if (!document()) out_ += "<ul class=\"column-notes\">\n";
        for (const auto& [term, meaning] : fitted_columns()) {
            // The change is signed here; the text report draws arrows, which its meaning explains after a colon.
            column_note(term, escaped(term == "change" ? meaning.substr(0, meaning.find(':')) : meaning));
        }
        const bool undefined = std::any_of(model_.parameters.begin(), model_.parameters.end(), [](const auto& parameter) {
            return parameter.fitted && parameter.su_cell == kUndefinedSu;
        });
        if (undefined) {
            std::string meaning(kUndefinedSuNote);
            // The sentences the app's fit results have; a report saved before they were in it has the names alone.
            std::vector<std::string> notes = model_.rank_notes;
            if (notes.empty()) {
                std::vector<UndeterminedParameter> unnamed;
                for (const ReportParameter& parameter : model_.parameters) {
                    if (!parameter.su_rank && !(parameter.fitted && parameter.su_cell == kUndefinedSu)) continue;
                    const bool atom = parameter.category.starts_with("atom_site");
                    UndeterminedParameter& one = unnamed.emplace_back();
                    // An earlier report labels every size or strain coefficient "Value"; its full name has the basis,
                    // before the last dot.
                    std::string label = parameter.label;
                    if (parameter.category == microstructure::kSizeCoefficientCategory || parameter.category == microstructure::kStrainCoefficientCategory) {
                        const std::string path = parameter.unique_name.substr(0, parameter.unique_name.rfind('.'));
                        if (const auto dot = path.rfind('.'); dot != std::string::npos) label = path.substr(dot + 1);
                    }
                    one.term = {parameter.unique_name, parameter.category, parameter.name, label, parameter.entry, parameter.datablock, !atom, {}, {}};
                    one.by_rank = parameter.su_rank;
                }
                notes = rank_notes(undetermined_names(unnamed), model_.rank_deficiency);
            }
            if (!notes.empty()) meaning += "; where the fit's rank shows it:";
            for (const std::string& note : notes) meaning += " " + escaped(note);
            column_note(kUndefinedSu, meaning);
        }
        const bool flagged = std::any_of(model_.parameters.begin(), model_.parameters.end(), [](const auto& parameter) {
            return parameter.fitted && (parameter.su_poor || !parameter.su_partner.empty());
        });
        if (flagged) {
            column_note("s.u.", document() ? "in red: a poorly determined or strongly correlated parameter"
                                           : "in red: a poorly determined or strongly correlated parameter; its title says why",
                        true);
        }
        if (!document()) out_ += "</ul>\n";
    }

    // One line under the fitted parameters: a term, red for a marked s.u., and what it means, as HTML.
    void column_note(std::string_view term, const std::string& meaning, bool flagged = false) {
        if (document()) {
            out_ += "<p class=\"note\"><b>" + (flagged ? red(escaped(term)) : escaped(term)) + "</b>\u2002" + meaning + "</p>\n";
            return;
        }
        out_ += std::string("<li><span class=\"term") + (flagged ? " su-flag-term" : "") + "\">" + escaped(term) + "</span>" +
                meaning + "</li>\n";
    }

    // The static report's red, the web's su-flag.
    static std::string red(const std::string& html) { return "<span style=\"color: #c8323c\">" + html + "</span>"; }

    std::string number() const { return whole(section_) + "."; }

    bool charts() const {
        return std::any_of(model_.contents.begin(), model_.contents.end(),
                           [](const ReportContentsItem& item) { return item.key == "charts" && item.included; });
    }

    void heading(int level, const std::string& number, std::string_view text) {
        const std::string tag = "h" + std::to_string(level);
        out_ += "<" + tag + ">";
        if (!number.empty()) {
            // The static report spaces the number with two no-break spaces, as its engine has no inline margins.
            out_ += document() ? number + "\xC2\xA0\xC2\xA0" : "<span class=\"section-number\">" + number + "</span>";
        }
        out_ += escaped(text) + "</" + tag + ">\n";
    }

    void note(std::string_view text) { out_ += "<p class=\"note\">" + escaped(text) + "</p>\n"; }

    // The title block: what it is, then the project's title (its short name without one) and its authors.
    void title_block() {
        if (document()) {
            out_ += "<p class=\"t1\">EasyDiffraction Report</p>\n";
            out_ += "<p class=\"t2\">" + escaped(model_.title.empty() ? model_.name : model_.title) + "</p>\n";
            if (!model_.authors.empty()) {
                out_ += "<p class=\"authors\">" + escaped(model_.authors) + "</p>\n";
            }
            out_ += "<p class=\"after-title\"></p>\n";
            return;
        }
        out_ += "<header class=\"report-title\">\n<div class=\"t1\">EasyDiffraction Report</div>\n";
        out_ += "<h1 class=\"t2\">" + escaped(model_.title.empty() ? model_.name : model_.title) + "</h1>\n";
        if (!model_.authors.empty()) {
            out_ += "<div class=\"authors\">" + escaped(model_.authors) + "</div>\n";
        }
        out_ += "</header>\n";
    }

    void summary() {
        heading(2, number(), "Project summary");
        if (!model_.description.empty()) {
            out_ += (document() ? "<p class=\"description\">" : "<p>") + escaped(model_.description) + "</p>\n";
        }
        const auto joined = [](const std::vector<std::string>& ids) {
            std::string text;
            for (const std::string& id : ids) {
                text += (text.empty() ? "" : ", ") + id;
            }
            return text;
        };
        key_values({{"Short name", model_.name},
                    {"Structures", joined(model_.structure_ids)},
                    {"Experiments", joined(model_.experiment_ids)},
                    {"Generated", model_.generated}});
    }

    // A structure or an experiment: its numbered heading, its figure when the report has charts, then its categories.
    void record(const std::string& id, const std::vector<ReportCategory>& categories, std::size_t index,
                const char* figure) {
        if (!document()) {
            out_ += "<article class=\"record\">\n";
        }
        heading(3, number() + whole(index + 1) + ".", id);
        if (charts() && document()) {
            // The figure's image, by its kind and index: a structure view framed as a table is, a chart with no border.
            const bool structure = std::string_view(figure) == "structure";
            DocumentCell cell{(structure ? std::string() : figure_caption(index)) + "<img src=\"" + std::string(figure) + "-" + whole(index) + "\" width=\"" +
                                  fixed2(figure_width_.value_or(0.0)) + "\">",
                              "left", 1, 0.0, 0.0};
            document_table(nullptr, {{cell}}, false, structure);
        } else if (charts()) {
            out_ += "<div class=\"figure " + std::string(figure) + "-figure\" data-index=\"" + whole(index) +
                    "\"></div>\n";
        }
        for (const ReportCategory& part : categories) {
            category(part, 4);
        }
        if (!document()) {
            out_ += "</article>\n";
        }
    }

    // A chart's title over its image in the static report, as text a reader can find and copy: the image leaves it out.
    std::string figure_caption(std::size_t index) const {
        const ReportExperiment& experiment = model_.experiments.at(index);
        std::string out;
        const auto line = [&out](const std::string& html) {
            if (!html.empty()) out += html + "<br>";
        };
        if (experiment.single_crystal) {
            line(figure_title_html(experiment.single_crystal->title));
            line(escaped(experiment.single_crystal->statistics));
        } else {
            line(figure_title_html(experiment.pattern.title));
        }
        return out;
    }

    // A scan's evolution charts, one to a row with no border round them: in the HTML report a column of figures, in
    // the static report their images, each a table of its own so a page break never splits a chart.
    void evolution_figures() {
        if (!model_.evolution) return;
        const std::size_t count = model_.evolution->size();
        if (!document()) {
            out_ += "<div class=\"evolution-grid\">\n";
            for (std::size_t index = 0; index < count; ++index) {
                out_ += "<div class=\"figure evolution-figure\" data-index=\"" + whole(index) + "\"></div>\n";
            }
            out_ += "</div>\n";
            return;
        }
        for (std::size_t index = 0; index < count; ++index) {
            const ReportEvolution& series = (*model_.evolution)[index];
            const DocumentCell cell{
                figure_title_html(series.name + (series.units.empty() ? "" : " (" + series.units + ")")) + "<br><img src=\"evolution-" + whole(index) + "\" width=\"" + fixed2(figure_width_.value_or(0.0)) + "\">", "left", 1, 0.0,
                0.0};
            document_table(nullptr, {{cell}}, false, false);
        }
    }

    // A numeric cell of the static report as two cells, so the column's points line up: the sign and whole digits
    // to the right, then the point and the rest to the left. A header wider than the numbers widens them outwards,
    // never between the digits and the point. A number without a point gives the point's place to what follows its
    // digits, as the HTML report does; a cell that is not a number spans both.
    static std::vector<DocumentCell> number_cells(const std::string& text, double pad) {
        const std::optional<NumberParts> parts = number_parts(text);
        if (!parts) {
            return {{escaped(text), "right", 2, pad, pad}};
        }
        return {{escaped(parts->left), "right", 1, pad, 0.0},
                {(parts->dot ? "." : "") + right_html(*parts), "left", 1, 0.0, pad}};
    }

    // A static table: the frame on its outer cells' edges (unless `framed` is false), the header shaded with a line
    // under it, the body's even rows shaded, as the HTML report's tables are; `header` may be null. Cells never wrap.
    void document_table(const std::vector<DocumentCell>* header, const std::vector<std::vector<DocumentCell>>& rows,
                        bool shaded = true, bool framed = true) {
        out_ += "<table cellspacing=\"0\" cellpadding=\"0\" style=\"border-collapse: collapse\">\n";
        const std::size_t total = rows.size() + (header != nullptr ? 1 : 0);
        std::size_t at = 0;
        const auto edge = [framed](const char* side) {
            return framed ? std::string("border-") + side + ": " + kDocumentBorderWidth + " solid " + kTableBorder +
                                "; "
                          : std::string();
        };
        const auto row_html = [&](const std::vector<DocumentCell>& row, bool head, std::size_t body_index) {
            const char* shade = !shaded ? kPaper : head || body_index % 2 == 1 ? kRowShade : kPaper;
            out_ += "<tr>";
            for (std::size_t k = 0; k < row.size(); ++k) {
                const DocumentCell& cell = row[k];
                std::string style = "padding-left: " + fixed2(cell.left) + "px; padding-right: " + fixed2(cell.right) +
                                    "px; padding-top: 3px; padding-bottom: 3px; white-space: nowrap; font-weight: normal; ";
                if (at == 0) {
                    style += edge("top");
                }
                if (at + 1 == total || head) {
                    style += edge("bottom");
                }
                if (k == 0) {
                    style += edge("left");
                }
                if (k + 1 == row.size()) {
                    style += edge("right");
                }
                const char* tag = head ? "th" : "td";
                out_ += std::string("<") + tag + " bgcolor=\"" + shade + "\" align=\"" + cell.align + "\"";
                if (cell.span > 1) {
                    out_ += " colspan=\"" + whole(cell.span) + "\"";
                }
                out_ += " style=\"" + style + "\">" + cell.html + "</" + tag + ">";
            }
            out_ += "</tr>\n";
            ++at;
        };
        if (header != nullptr) {
            out_ += "<thead>\n";
            row_html(*header, true, 0);
            out_ += "</thead>\n";
        }
        out_ += "<tbody>\n";
        for (std::size_t i = 0; i < rows.size(); ++i) {
            row_html(rows[i], false, i);
        }
        out_ += "</tbody>\n</table>\n";
    }

    // One category: its heading, its labelled values, then its table.
    void category(const ReportCategory& part, int level) {
        heading(level, "", part.title);
        std::vector<std::pair<std::string, std::string>> rows;
        rows.reserve(part.rows.size());
        for (const ReportRow& row : part.rows) {
            rows.emplace_back(row.label, with_units(row));
        }
        key_values(rows);
        table(part.table);
    }

    void cell(const std::string& text, const ColumnLayout& column, const char* key = nullptr) {
        const std::optional<NumberParts> parts = column.numeric ? number_parts(text) : std::nullopt;
        if (key != nullptr) {
            out_ += "<td class=\"key\">" + quantity_html(text) + "</td>";
            return;
        }
        if (!parts) {
            out_ += column.numeric ? "<td class=\"numeric\">" : "<td>";
            out_ += escaped(text) + "</td>";
            return;
        }
        // A number without a point gives the point's place to what follows its digits, so 611(16) stays together and
        // its digits still end where the column's points are.
        out_ += "<td class=\"numeric\"><span class=\"number\" style=\"--number-left: " + whole(column.left) +
                "ch; --number-right: " + whole(column.right) + "ch\"><span class=\"number-left\">" +
                escaped(parts->left) + "</span>";
        if (parts->dot) {
            out_ += "<span class=\"number-dot\">.</span><span class=\"number-right\">";
        } else {
            out_ += "<span class=\"number-right number-joined\">";
        }
        out_ += right_html(*parts) + "</span></span></td>";
    }

    void key_values(const std::vector<std::pair<std::string, std::string>>& rows) {
        if (rows.empty()) {
            return;
        }
        std::vector<std::vector<std::string>> values;
        values.reserve(rows.size());
        for (const auto& row : rows) {
            values.push_back({row.second});
        }
        const ColumnLayout column = layout_of(values, 1).front();
        if (document()) {
            std::vector<std::vector<DocumentCell>> cells;
            for (const auto& [label, value] : rows) {
                std::vector<DocumentCell> row{{quantity_html(label), "left", 1, 8.0, 37.3}};
                if (column.numeric) {
                    const std::vector<DocumentCell> number = number_cells(value, 8.0);
                    row.insert(row.end(), number.begin(), number.end());
                } else {
                    row.push_back({escaped(value), "left", 1, 8.0, 8.0});
                }
                cells.push_back(std::move(row));
            }
            document_table(nullptr, cells);
            return;
        }
        out_ += "<table class=\"key-value\">\n<tbody>\n";
        for (const auto& [label, value] : rows) {
            out_ += "<tr>";
            cell(label, {}, "key");
            cell(value, column);
            out_ += "</tr>\n";
        }
        out_ += "</tbody>\n</table>\n";
    }

    // A table of the static report, a number in two cells.
    void static_table(const ReportTable& data, const std::vector<ColumnLayout>& columns) {
        std::vector<DocumentCell> header;
        header.reserve(data.columns.size());
        for (std::size_t i = 0; i < data.columns.size(); ++i) {
            const bool number = columns[i].numeric && i < right_from_;
            header.push_back({quantity_html(data.columns[i]), number ? "center" : i >= right_from_ ? "right" : "left",
                              number ? 2U : 1U});
        }
        std::vector<std::vector<DocumentCell>> cells;
        for (std::size_t r = 0; r < data.rows.size(); ++r) {
            const std::vector<std::string>& row = data.rows[r];
            std::vector<DocumentCell> line;
            for (std::size_t i = 0; i < columns.size(); ++i) {
                const std::string text = i < row.size() ? row[i] : std::string();
                if (i >= right_from_) {
                    line.push_back({escaped(text), "right"});
                } else if (columns[i].numeric) {
                    std::vector<DocumentCell> number = number_cells(text, 4.0);
                    if (i == su_column_ && r < su_reasons_.size() && !su_reasons_[r].empty()) {
                        for (DocumentCell& part : number) part.html = red(part.html);
                    }
                    line.insert(line.end(), number.begin(), number.end());
                } else {
                    line.push_back({escaped(text)});
                }
            }
            cells.push_back(std::move(line));
        }
        document_table(&header, cells);
    }

    // The web table's opening and its column headings, up to its first row.
    void table_head(const ReportTable& data, const std::vector<ColumnLayout>& columns) {
        out_ += "<table class=\"wide-table\">\n<thead>\n<tr>";
        for (std::size_t i = 0; i < data.columns.size(); ++i) {
            out_ += i >= right_from_ ? "<th class=\"change\">" : columns[i].numeric ? "<th class=\"numeric-header\">" : "<th>";
            out_ += quantity_html(data.columns[i]) + "</th>";
        }
        out_ += "</tr>\n</thead>\n<tbody>\n";
    }

    // A cell of text that links to a web address or may wrap as a name; `name` for a cell in a column of names.
    void name_cell(const std::string& text, const std::string& link, bool wrap_names, bool name) {
        // A long name may wrap after an underscore (<wbr> adds nothing to copied text).
        std::string shown = escaped(text);
        if (wrap_names) {
            for (std::size_t at = shown.find('_'); at != std::string::npos; at = shown.find('_', at + 6)) {
                shown.insert(at + 1, "<wbr>");
            }
        }
        out_ += wrap_names && name ? "<td class=\"wrap\">" : "<td>";
        out_ += link.empty() ? shown
                             : "<a href=\"" + escaped(link) + "\" target=\"_blank\" rel=\"noopener\">" + shown + "</a>";
        out_ += "</td>";
    }

    // Marks the cell written from `at` on red, `reasons` in its title.
    void mark_su(std::size_t at, const std::string& reasons) {
        const std::size_t open = out_.find("<td", at);
        if (open != std::string::npos) {
            out_.insert(open + 3, " title=\"" + escaped(reasons) + "\"");
            const std::size_t quote = out_.find("class=\"", open);
            if (quote != std::string::npos && quote < out_.find('>', open)) {
                out_.insert(quote + 7, "su-flag ");
            } else {
                out_.insert(open + 3, " class=\"su-flag\"");
            }
        }
    }

    // Row `r` of the web table; `names` tells which columns hold names.
    void table_row(const ReportTable& data, std::size_t r, const std::vector<ColumnLayout>& columns,
                   const std::vector<bool>& names) {
        const std::vector<std::string>& row = data.rows[r];
        out_ += "<tr>";
        for (std::size_t i = 0; i < columns.size(); ++i) {
            const std::string text = i < row.size() ? row[i] : std::string();
            const std::string link = r < data.links.size() && i < data.links[r].size() ? data.links[r][i] : "";
            if (i >= right_from_) {
                out_ += "<td class=\"change\">" + escaped(text) + "</td>";
                continue;
            }
            if ((!link.empty() || (data.wrap_names && names[i])) && !columns[i].numeric) {
                name_cell(text, link, data.wrap_names, names[i]);
            } else {
                const std::size_t at = out_.size();
                cell(text, columns[i]);
                // A poorly determined or strongly correlated parameter's s.u., red, its reasons in the title.
                if (i == su_column_ && r < su_reasons_.size() && !su_reasons_[r].empty()) {
                    mark_su(at, su_reasons_[r]);
                }
            }
        }
        out_ += "</tr>\n";
    }

    void table(const ReportTable& data) {
        if (data.rows.empty()) {
            return;
        }
        const std::vector<ColumnLayout> columns = layout_of(data.rows, data.columns.size());
        if (document()) {
            static_table(data, columns);
            return;
        }
        // Every row, however long the table, as the PDF prints them (the owner, 2026-10-14).
        out_ += "<div class=\"table-scroll\">";
        table_head(data, columns);
        // Only a column of names may wrap, after an underscore; a change such as "1.3% ↓", a unit or a number stays on
        // one line.
        std::vector<bool> names(columns.size(), false);
        for (const std::vector<std::string>& row : data.rows) {
            for (std::size_t i = 0; i < columns.size() && i < row.size(); ++i) {
                names[i] = names[i] || row[i].find('_') != std::string::npos;
            }
        }
        for (std::size_t r = 0; r < data.rows.size(); ++r) {
            table_row(data, r, columns, names);
        }
        out_ += "</tbody>\n</table></div>\n";
    }

    // The correlation chart, as the Correlations tab draws it: the lower triangle, each cell coloured from red at -1
    // to blue at 1 and labelled with its value, the parameters numbered down the left and along the top, every cell
    // bordered.
    void correlations() {
        const std::optional<ReportCorrelations>& matrix = model_.correlations;
        if (!matrix || matrix->labels.size() < 2 || matrix->values.size() != matrix->labels.size() * matrix->labels.size()) {
            note(matrix && !matrix->empty_text.empty() ? matrix->empty_text : "No correlations yet");
            return;
        }
        const std::size_t count = matrix->labels.size();
        if (document()) {
            document_correlations(*matrix);
            return;
        }
        out_ += "<div class=\"table-scroll\"><table class=\"correlations\">\n<thead>\n<tr><th></th>";
        for (std::size_t column = 0; column < count; ++column) {
            out_ += "<th>" + whole(column + 1) + "</th>";
        }
        out_ += "</tr>\n</thead>\n<tbody>\n";
        for (std::size_t row = 0; row < count; ++row) {
            out_ += "<tr><th>" + whole(row + 1) + "\xC2\xA0\xC2\xA0" + escaped(matrix->labels[row]) + "</th>";
            for (std::size_t column = 0; column < count; ++column) {
                const double value = matrix->values[row * count + column];
                if (!std::isfinite(value)) {
                    out_ += "<td></td>";
                    continue;
                }
                // Light text on the strongest cells' full colour.
                out_ += "<td style=\"background: " + correlation_colour(value) +
                        (std::fabs(value) >= 0.5 ? "; color: #f5f5f5" : "") + "\">" + fixed2(value) + "</td>";
            }
            out_ += "</tr>\n";
        }
        out_ += "</tbody>\n</table></div>\n";
    }

    // The correlation chart of the static report: the same cells, each bordered and 3.2 em wide.
    void document_correlations(const ReportCorrelations& matrix) {
        const std::size_t count = matrix.labels.size();
        std::string border;
        for (const char* side : {"top", "right", "bottom", "left"}) {
            border +=
                std::string("border-") + side + ": " + kDocumentBorderWidth + " solid " + kTableBorder + "; ";
        }
        out_ += "<table cellspacing=\"0\" cellpadding=\"0\" style=\"border-collapse: collapse\">\n<thead>\n<tr><th></th>";
        for (std::size_t column = 0; column < count; ++column) {
            out_ += "<th align=\"center\" style=\"font-weight: normal\">" + whole(column + 1) + "</th>";
        }
        out_ += "</tr>\n</thead>\n<tbody>\n";
        for (std::size_t row = 0; row < count; ++row) {
            out_ += "<tr><th align=\"left\" valign=\"middle\" style=\"font-weight: normal; white-space: nowrap; "
                    "padding-right: 8px\">" +
                    whole(row + 1) + "\xC2\xA0\xC2\xA0" + escaped(matrix.labels[row]) + "</th>";
            for (std::size_t column = 0; column < count; ++column) {
                const double value = matrix.values[row * count + column];
                const std::string size = "width=\"43\" style=\"padding-top: 13px; padding-bottom: 13px; ";
                if (!std::isfinite(value)) {
                    // An empty cell keeps its border, as in the HTML report and the preview (the owner, 2026-10-13).
                    out_ += "<td ";
                    out_ += size;
                    out_ += border;
                    out_ += "\"></td>";
                    continue;
                }
                const std::string text = std::fabs(value) >= 0.5 ? "<span style=\"color: #f5f5f5\">" + fixed2(value) +
                                                                       "</span>"
                                                                 : fixed2(value);
                out_ += "<td align=\"center\" valign=\"middle\" bgcolor=\"";
                out_ += correlation_colour(value);
                out_ += "\" ";
                out_ += size;
                out_ += border;
                out_ += "\">";
                out_ += text;
                out_ += "</td>";
            }
            out_ += "</tr>\n";
        }
        out_ += "</tbody>\n</table>\n";
    }

    const ReportModel& model_;
    std::optional<double> figure_width_;
    std::string out_;
    // The first of the last columns, texts set to the right: the change and the bounds (fitted_parameters); none
    // otherwise.
    std::size_t right_from_ = static_cast<std::size_t>(-1);
    // The s.u. column with marks in red, and each row's reasons (fitted_parameters); none otherwise.
    std::size_t su_column_ = static_cast<std::size_t>(-1);
    std::vector<std::string> su_reasons_;
    std::size_t section_ = 0;
};

}  // namespace

const std::array<const char*, 3>& report_library_files() {
    static const std::array<const char*, 3> kFiles{"report/vendor/plotly-cartesian-3.7.0.min.js",
                                                   "report/vendor/three-0.160.1.module.min.js",
                                                   "report/vendor/three-0.160.1-OrbitControls.js"};
    return kFiles;
}

ReportLibraries read_report_libraries(const std::filesystem::path& data_dir) {
    const auto read = [&data_dir](const char* name) {
        const std::filesystem::path path = data_dir / name;
        std::optional<std::string> text = detail::whole_file(path);
        if (!text) throw std::runtime_error("cannot read the report library " + path.string());
        return std::move(*text);
    };
    const auto& files = report_library_files();
    return {read(files[0]), read(files[1]), read(files[2])};
}

namespace {

// The view's page: the report's paper, no page shell round it. It sets its own fonts, the app's (Noto Sans, then the
// system's sans), as it is shown in pages that set none of theirs, a notebook in Colab for one (the owner, 2026-11-10).
constexpr const char* kViewStyle = R"css(
:root {
  --body-font: 'Noto Sans', system-ui, -apple-system, 'Segoe UI', Roboto, 'Helvetica Neue', Arial, sans-serif;
  --head-font: 'Noto Sans', system-ui, -apple-system, 'Segoe UI', Roboto, 'Helvetica Neue', Arial, sans-serif;
}
html, body { background: var(--paper); padding: 0; font-family: var(--body-font); }
.report-view { padding: 8px 12px; }
.report-view > h3:first-child { margin-top: 0; }
/* A notebook page's tables fill its width, as the site's do (owner record 2026-11-09); a saved report keeps its own. */
.report-view table { width: 100%; }
/* The correlations sized to their content: the names beside the matrix, not the matrix at the far right. */
.report-view table.correlations { width: auto; }
.report-view td.wrap { white-space: normal; }
.report-view td.change, .report-view th.change { text-align: right; white-space: nowrap; }
.report-view td.su-flag, .report-view td.su-flag span, .report-view .su-flag-term { color: #c8323c; }
)css";

// A whole report document round `body`: the style, the libraries, the model's JSON and report.js.
std::string report_document(const ReportModel& model, const ReportLibraries& libraries, const std::string& body,
                            const char* extra_style) {
    const bool embedded = !libraries.plotly.empty();
    if (embedded == libraries.three.empty() || embedded == libraries.orbit_controls.empty()) {
        throw std::invalid_argument("report_html: give all three chart libraries, or none");
    }
    const auto module_url = [embedded](const std::string& text, const char* url) {
        return embedded ? "data:text/javascript;base64," + base64(text) : std::string(url);
    };
    std::string out = "<!doctype html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
                      "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n";
    out += "<title>" + escaped(model.title.empty() ? model.name : model.title) + "</title>\n";
    out += "<style>" + std::string(kStyle) + (extra_style != nullptr ? std::string(extra_style) : std::string()) +
           "</style>\n";
    // three.js's modules, mapped to their web addresses or carried as data URLs, so report.js imports them by name.
    out += "<script type=\"importmap\">{\"imports\": {\"three\": \"" + module_url(libraries.three, kReportThreeUrl) +
           "\", \"three/addons/controls/OrbitControls.js\": \"" +
           module_url(libraries.orbit_controls, kReportOrbitControlsUrl) + "\"}}</script>\n";
    out += "</head>\n<body>\n";
    out += body;
    // The model's JSON has no literal <, > or &, so it cannot end this element. A group the report leaves out is not
    // named in the file at all: its contents entry stays with the app's Contents boxes.
    ReportModel embedded_model = model;
    std::erase_if(embedded_model.contents, [](const ReportContentsItem& item) { return !item.included; });
    out += "<script type=\"application/json\" id=\"edi-report-model\">" + detail::report_html_model_json(embedded_model) +
           "</script>\n";
    if (embedded) {
        out += "<script>" + script_text(libraries.plotly) + "</script>\n";
    } else {
        out += "<script src=\"" + std::string(kReportPlotlyUrl) + "\" integrity=\"" + kPlotlyIntegrity +
               "\" crossorigin=\"anonymous\"></script>\n";
    }
    out += "<script type=\"module\">\n" + script_text(detail::kReportJs) + "</script>\n";
    out += "</body>\n</html>\n";
    return out;
}

}  // namespace

std::string report_html(const ReportModel& model, const ReportLibraries& libraries) {
    return report_document(model, libraries, Writer(model).body(), nullptr);
}

std::string report_view_html(const ReportModel& model, const ReportView& view, const ReportLibraries& libraries) {
    if (view.x_min && view.x_max && !(*view.x_max > *view.x_min)) {
        throw std::invalid_argument("report view: x_max must be above x_min");
    }
    // Only what the view draws travels with it: the other charts and structure views are left empty, which the reader
    // reads as a report without those figures.
    ReportModel part = model;
    for (std::size_t i = 0; i < part.experiments.size(); ++i) {
        const bool charted = view.kind == ReportViewKind::Pattern || view.kind == ReportViewKind::Comparison;
        if (!charted || i != view.index) {
            part.experiments[i].pattern = ReportPattern{};
            part.experiments[i].single_crystal.reset();
        }
    }
    for (std::size_t i = 0; i < part.structures.size(); ++i) {
        if (view.kind != ReportViewKind::Structure || i != view.index) {
            ReportStructure& structure = part.structures[i];
            structure.scene = StructureScene{};
            structure.drawing = SceneDrawing{};
            structure.along.clear();
            structure.labels.clear();
            structure.variants.clear();
        }
    }
    const std::string body = Writer(part).view(view);
    // The tables are written into the body; the page's script reads only the charts' groups.
    part.parameters.clear();
    return report_document(part, libraries, body, kViewStyle);
}

std::string fnv1a64(std::string_view bytes) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char c : bytes) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3ULL;
    }
    static const char* const kDigits = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kDigits[hash & 0xFU];
        hash >>= 4U;
    }
    return out;
}

std::string report_digest(ReportModel model, std::string_view format, const ReportLibraries& libraries) {
    model.generated.clear();
    // An update of edi alone leaves a saved report current. The version is replaced, not dropped: every report saved
    // before releases were named holds this text, and its digest must still match.
    for (ReportCategory& category : model.analysis) {
        if (category.id != "software") continue;
        for (ReportRow& row : category.rows) {
            if (row.label == "Framework") row.text = "edi 0.0.0-dev";
        }
    }
    if (format == "html") {
        return fnv1a64(report_html(model, libraries));
    }
    if (format == "pdf") {
        return fnv1a64(report_to_json(model) + report_static_html(model, 0.0));
    }
    return {};
}

std::string report_static_html(const ReportModel& model, double figure_width) {
    std::string out = "<html>\n<head>\n<meta charset=\"utf-8\">\n";
    out += "<title>" + escaped(model.title.empty() ? model.name : model.title) + "</title>\n";
    out += "<style>" + std::string(kDocumentStyle) + "</style>\n</head>\n<body>\n";
    out += Writer(model, figure_width).body();
    out += "</body>\n</html>\n";
    return out;
}

}  // namespace edi
