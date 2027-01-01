// SPDX-License-Identifier: BSD-3-Clause
#include "edi/report.hpp"
#include "scan_progress.hpp"

#include "crysta/calculated_series.hpp"
#include "crysta/dictionary_items.hpp"
#include "edi/report_model.hpp"

#include "crysta/fit_report.hpp"
#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/su_text.hpp"
#include "number_token.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <format>
#include <iomanip>
#include <locale>
#include <limits>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <unordered_map>
#include <vector>

// . The machine half is a straight call into the engine's emitter; everything else here is edi's
// own human view, which is the only reason this file is long. Presentation lives in the product
// core (not in a CLI, not in an example) so every edi surface renders one implementation.

namespace edi {
namespace {

// The refined-parameter table's reserved column widths. Data rows are ASCII, so character width is
// display width. The label column is wide because edi keys results by full identity paths
// (`experiments[wish_1_10].background[10].intensity`) rather than by short engine labels; a
// narrower column would ragged the numeric columns on almost every row.
constexpr int kLabelWidth = 48;
constexpr int kNameWidth = 16;

// The iteration table's columns: iter (7) and time (11), which no dictionary item names, then Rwp
// (10) and reduced χ² (12), whose labels and units are the dictionary's, then the change.
constexpr int kIterWidth = 7;
constexpr int kTimeWidth = 11;
constexpr int kRwpWidth = 10;
constexpr int kChiWidth = 12;

// Human-facing numbers are formatted for reading, not for comparison — the machine record is the
// comparison channel. Still classic-locale, so the two views cannot disagree about a decimal point.
// Rwp and χ² are the dictionary's (metric below); this is for the time and change columns, which have
// no dictionary item, and for a table value cut to its s.u.'s decimals. The sign stays when it rounds
// to zero ("-0.000").
std::string fixed(double value, int precision, int width = 0) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (width > 0) {
        out << std::setw(width);
    }
    out << std::fixed << std::setprecision(precision) << value;
    return out.str();
}

// The dictionary item of an identity path read off the path, for a table printed without its project. A path is a
// root, then a category or a collection's row `<collection>[<id>]`, then the item's name after the last dot
// (`structure.atom_sites[Co].adp_iso` is `atom_site.adp_iso`). An id may hold any character, brackets and dots
// included, so the reading never counts brackets: the category is the word after the last dot before the name, and a
// row's collection a word between a dot and an opening bracket, its plural `s` left out, taken only when the
// dictionary has the name in it. Empty when the dictionary has none.
struct PathItem {
    std::string uid, row, block;  // and the row's id and its structure's or experiment's name, where the path has them
    std::string basis{};          // and the basis label of a size or strain coefficient, which ends its path
};
PathItem read_path(const std::string& path) {
    const std::size_t last = path.rfind('.');
    if (last == std::string::npos) {
        return {};
    }
    const std::string name = path.substr(last + 1);
    const std::string head = path.substr(0, last);
    const auto item = [&name](const std::string& category) {
        for (const std::string& candidate :
             {category, category.ends_with('s') ? category.substr(0, category.size() - 1) : std::string()}) {
            if (candidate.empty()) continue;
            std::string uid = candidate;
            uid.append(".").append(name);
            if (has_item(uid)) {
                return uid;
            }
        }
        return std::string();
    };
    // The block of a root `structures[<name>]` or `experiments[<name>]`, before the dot at `end`.
    const auto block = [&head](std::size_t end) {
        const std::size_t open = head.find('[');
        return open < end && end > 0 && head[end - 1] == ']' ? head.substr(open + 1, end - open - 2) : std::string();
    };
    if (!head.ends_with(']')) {
        const std::size_t dot = head.rfind('.');
        return dot == std::string::npos ? PathItem{} : PathItem{item(head.substr(dot + 1)), {}, block(dot)};
    }
    for (std::size_t open = head.find('['); open != std::string::npos; open = head.find('[', open + 1)) {
        if (const std::size_t dot = head.rfind('.', open); dot != std::string::npos) {
            if (std::string uid = item(head.substr(dot + 1, open - dot - 1)); !uid.empty()) {
                return {uid, head.substr(open + 1, head.size() - open - 2), block(dot)};
            }
            const std::string category = head.substr(dot + 1, open - dot - 1);
            if (category == microstructure::kSizeCoefficientCategory || category == microstructure::kStrainCoefficientCategory)
                return {category + ".value", head.substr(open + 1, head.size() - open - 2), block(dot), name};
        }
    }
    return {};
}

// A number of a fitted parameter: by its dictionary format, or to five decimals for a path the dictionary has
// no item for.
std::string padded_left(std::string text, int width) {
    if (static_cast<int>(text.size()) < width) {
        text.insert(0, static_cast<std::size_t>(width) - text.size(), ' ');
    }
    return text;
}

std::string number_of(const std::string& uid, double value, int width, const std::string& variant = {}) {
    return padded_left(uid.empty() ? fixed(value, 5) : display_text(uid, value, variant), width);
}

// A fit metric of item `uid` by its dictionary format for `variant`, right-aligned to `width` (Rwp in percent, χ²).
std::string metric(const char* uid, double value, int width = 0, const std::string& variant = {}) {
    std::string text = display_text(uid, value, variant);
    if (static_cast<int>(text.size()) < width) {
        text.insert(0, static_cast<std::size_t>(width) - text.size(), ' ');
    }
    return text;
}

// The characters `text` shows, counted as UTF-8 code points.
int shown_width(const std::string& text) {
    int shown = 0;
    for (const char byte : text) {
        shown += (static_cast<unsigned char>(byte) & 0xC0U) != 0x80U ? 1 : 0;
    }
    return shown;
}

// A metric in its column, with at least one space before it when it is as wide as the column (a
// reduced χ² of 140198364.17 would otherwise run into the Rwp before it).
std::string metric_column(const char* uid, double value, int width) {
    std::string text = metric(uid, value, width);
    if (shown_width(text) >= width) {
        text.insert(0, 1, ' ');
    }
    return text;
}

// Pads to `width` characters, counted as UTF-8 code points, so a label with Å or ² keeps the columns aligned.
void append_padded(std::ostringstream& out, const std::string& text, int width) {
    out << text;
    for (int pad = shown_width(text); pad < width; ++pad) {
        out << ' ';
    }
}

// `text` right-aligned to `width` characters, as append_padded counts them.
std::string right_aligned(const std::string& text, int width) {
    return std::string(static_cast<std::size_t>(std::max(0, width - shown_width(text))), ' ') + text;
}

// A metric's dictionary label for `variant`, with its units in brackets when it has some (`Rwp (%)`).
std::string metric_header(const char* uid, const std::string& variant = {}) {
    const std::string units = units_label(uid, variant);
    return units.empty() ? label(uid, variant) : label(uid, variant) + " (" + units + ")";
}

// The width of the iteration table's profile-factor column: its header and a space, the powder width at least.
int rwp_width(const std::string& variant) {
    return std::max(kRwpWidth, shown_width(metric_header("fit_result.prof_wr_factor", variant)) + 1);
}

// The iteration table's header, aligned to iteration_line's columns.
std::string iteration_header(const std::string& variant) {
    return right_aligned("iter", kIterWidth) + right_aligned(metric_header("fit_result.fitting_time"), kTimeWidth) +
           right_aligned(metric_header("fit_result.prof_wr_factor", variant), rwp_width(variant)) +
           right_aligned(metric_header("fit_result.reduced_chi_square"), kChiWidth) + "   change";
}

}  // namespace

bool shown_fitted(const FitResultRecord& record, std::string_view name) {
    return std::ranges::find(record.shown_fitted_names, name) != record.shown_fitted_names.end();
}

// The seam-S18 presentation contract; see report.hpp for the rule. This is its ONE implementation,
// shared by the streaming progress line and the `full` parameter table — and it is public so the
// contract can be exercised on constructed values rather than only on whatever a live fit happens
// to produce.
bool su_undetermined(const Parameter& parameter) { return parameter.uncertainty.get().is_unknown(); }

std::string rank_advice(std::size_t names, std::optional<std::size_t> directions) {
    if (names == 1) return "the data cannot determine it, so fix it";
    const std::string count = directions && *directions > 0 ? std::to_string(*directions) : std::string("at least one");
    return "the data cannot separate them, so " + count + " of them must be fixed";
}

std::string rank_advice(const FitResultRecord& record) {
    return rank_advice(record.rank_undetermined.size(), record.rank_deficiency);
}

bool su_rank_undetermined(const FitResultRecord& record, std::string_view name) {
    return std::ranges::find(record.rank_undetermined, name) != record.rank_undetermined.end();
}

std::string change_percent(double current, double previous) {
    // A percentage of zero is undefined, not infinite, and a non-finite operand cannot yield a
    // meaningful one either. Both blank rather than rendering a number a reader would trust.
    if (previous == 0.0 || !std::isfinite(previous) || !std::isfinite(current)) {
        return {};
    }
    // The denominator is the START value: this column answers "how far has it moved from where it
    // began", so using the refined value would silently change the question.
    const double percent = (current - previous) / std::fabs(previous) * 100.0;
    if (std::fabs(percent) < 0.05) {
        return {};  // immaterial — show nothing rather than noise
    }
    if (std::fabs(percent) >= 1000.0) {
        return table_number(std::fabs(percent), {}, false) + " %";
    }
    return fixed(std::fabs(percent), 1) + "%";
}

std::string format_change(double current, double previous) {
    const std::string percent = change_percent(current, previous);
    if (percent.empty()) return {};
    return percent + (current < previous ? " \u2193" : " \u2191");
}

namespace {

bool in_decimal_range(double value) {
    const double size = std::fabs(value);
    return value == 0.0 || !std::isfinite(value) || (size >= 0.001 && size < 1000.0);
}

// The power of ten of a value's first significant digit.
int power_of(double value) { return static_cast<int>(std::floor(std::log10(std::fabs(value)))); }

std::string exponent_text(int power, bool display) {
    if (!display) return "e" + std::to_string(power);
    static const char* const digits[] = {"\u2070", "\u00B9", "\u00B2", "\u00B3", "\u2074",
                                         "\u2075", "\u2076", "\u2077", "\u2078", "\u2079"};
    std::string out = "\u00D710";
    if (power < 0) out += "\u207B";
    for (const char digit : std::to_string(std::abs(power))) out += digits[digit - '0'];
    return out;
}

// A decimal number's text with its point moved `shift` places left (right for a negative shift), keeping its last digit
// in place: "0.000000000186515" by -10 is "1.86515"; "7453675696" by 9 is "7.453675696".
std::string shifted(const std::string& text, int shift) {
    std::string sign, digits = text;
    if (!digits.empty() && (digits[0] == '-' || digits[0] == '+')) {
        sign = digits.substr(0, 1);
        digits = digits.substr(1);
    }
    const std::size_t dot = digits.find('.');
    std::string whole = dot == std::string::npos ? digits : digits.substr(0, dot);
    std::string fraction = dot == std::string::npos ? std::string() : digits.substr(dot + 1);
    std::string all = whole + fraction;
    long point = static_cast<long>(whole.size()) - shift;  // the point's place in `all`
    if (point <= 0) {
        all.insert(0, static_cast<std::size_t>(1 - point), '0');
        point = 1;
    }
    if (point > static_cast<long>(all.size())) all.append(static_cast<std::size_t>(point) - all.size(), '0');
    std::string left = all.substr(0, static_cast<std::size_t>(point));
    const std::string right = all.substr(static_cast<std::size_t>(point));
    const std::size_t first = left.find_first_not_of('0');
    left = first == std::string::npos ? "0" : left.substr(first);
    return sign + left + (right.empty() ? std::string() : "." + right);
}

// "6.33e-3" as the decimal "0.00633", keeping its digits; any other text is returned as it is.
std::string expanded(const std::string& text) {
    const std::size_t e = text.find_first_of("eE");
    if (e == std::string::npos || e == 0) return text;
    const std::string mantissa = text.substr(0, e);
    const std::string power = text.substr(e + 1);
    const std::size_t start = !mantissa.empty() && (mantissa[0] == '-' || mantissa[0] == '+') ? 1 : 0;
    if (start >= mantissa.size() || mantissa.find_first_not_of("0123456789.", start) != std::string::npos) return text;
    const std::size_t digits = !power.empty() && (power[0] == '-' || power[0] == '+') ? 1 : 0;
    if (digits >= power.size() || power.find_first_not_of("0123456789", digits) != std::string::npos) return text;
    return shifted(mantissa, -std::stoi(power));
}

// A number's text without the zeros that end its fraction, before a power of ten too ("0.500" is "0.5", "5.00×10⁻⁷" is
// "5×10⁻⁷").
std::string trimmed(std::string text) {
    const std::size_t power = text.find("\u00D7");
    if (power != std::string::npos) return trimmed(text.substr(0, power)) + text.substr(power);
    if (text.find('.') == std::string::npos || text.find_first_not_of("+-0123456789.") != std::string::npos) return text;
    text.erase(text.find_last_not_of('0') + 1);
    if (!text.empty() && text.back() == '.') text.pop_back();
    return text;
}

// A decimal text cut to `decimals` places, for digits known to be zeros.
std::string cut(const std::string& text, int decimals) {
    const std::size_t dot = text.find('.');
    if (dot == std::string::npos) return text;
    return decimals <= 0 ? text.substr(0, dot) : text.substr(0, std::min(text.size(), dot + 1 + static_cast<std::size_t>(decimals)));
}

// The power of ten of the last digit a whole-number s.u. text keeps: its last nonzero digit, or one place lower for an
// s.u. starting with 1 (written with two digits). Nothing for a text with a fraction.
std::optional<int> whole_su_place(const std::string& su) {
    if (su.empty() || su.find('.') != std::string::npos) return std::nullopt;
    const std::size_t first = su.find_first_of("123456789");
    if (first == std::string::npos) return std::nullopt;
    const std::size_t last = su.find_last_of("123456789");
    int place = static_cast<int>(su.size() - 1 - last);
    if (su[first] == '1' && first == last) place = std::max(0, place - 1);
    return place;
}

// How many zeros end a whole number's text: a cut at that place never changes the number.
int ending_zeros(const std::string& text) {
    const std::size_t last = text.find_last_not_of('0');
    return text.find('.') != std::string::npos || last == std::string::npos ? 0 : static_cast<int>(text.size() - 1 - last);
}

// The power of ten of the last digit `su_rule` keeps of a whole-number s.u. text: two digits under iucr_99, and under
// iucr_19 for an s.u. starting with 1, else one. The text alone cannot say (80 is one digit or two).
int ruled_su_place(const std::string& su, const std::string& su_rule) {
    const std::size_t first = su.find_first_of("123456789");
    if (first == std::string::npos || su.find('.') != std::string::npos) return 0;
    const int digits = su_rule == "iucr_19" && su[first] != '1' ? 1 : 2;
    return std::max(0, static_cast<int>(su.size() - first) - digits);
}

// A plain decimal text in its shown form (shorter_form). Its digits stay as given; only the zeros of a whole number below
// the power of ten `place`, which the rounding left there, are not significant and may go. A zero or a text that is not a plain decimal is returned as it is.
std::string shown_decimal(const std::string& text, int place) {
    const std::size_t start = !text.empty() && (text[0] == '-' || text[0] == '+') ? 1 : 0;
    const std::size_t first = text.find_first_of("123456789", start);
    if (first == std::string::npos || text.find_first_not_of("0123456789.", start) != std::string::npos) return text;
    const std::size_t dot = std::min(text.find('.'), text.size());
    const int power = first < dot ? static_cast<int>(dot - first) - 1 : -static_cast<int>(first - dot);
    std::string mantissa = shifted(text, power);
    if (dot == text.size()) mantissa = cut(mantissa, power - std::min(place, ending_zeros(text)));
    return shorter_form(mantissa, power);
}

// The digits after the point of a plain decimal text, or nothing for a whole number or another form.
std::optional<int> decimals_of(const std::string& text) {
    const std::size_t start = !text.empty() && (text[0] == '-' || text[0] == '+') ? 1 : 0;
    const std::size_t dot = text.find('.');
    if (dot == std::string::npos || text.find_first_not_of("0123456789.", start) != std::string::npos) return std::nullopt;
    return static_cast<int>(text.size() - dot - 1);
}

// Whether the number a text starts with has no digit but zeros ("0.00", "0.000(1)"); so has a text that starts with none.
bool shows_zero(const std::string& text) {
    const std::size_t start = std::min(text.find_first_not_of(' '), text.size());
    const std::size_t end = text.find_first_not_of("+-.0123456789", start);
    return text.substr(start, end - start).find_first_of("123456789") == std::string::npos;
}

}  // namespace

// A number below 0.0001 always has its power of ten, one from there to 1 never: where the count of digits decided, one
// table could hold both forms of numbers of one size.
constexpr int kLeastPlainPower = -4;

std::string plain_form(const std::string& mantissa, int power) { return shifted(mantissa, -power); }

std::string power_form(const std::string& mantissa, int power) { return mantissa + exponent_text(power, true); }

std::string shorter_form(const std::string& mantissa, int power) {
    if (power < 0) return power < kLeastPlainPower ? power_form(mantissa, power) : plain_form(mantissa, power);
    const std::string plain = plain_form(mantissa, power);
    const std::string scientific = power_form(mantissa, power);
    return shown_width(scientific) < shown_width(plain) ? scientific : plain;
}

std::string table_number(double value, const std::string& decimal, bool display, bool fixed_decimals) {
    if (!std::isfinite(value)) return decimal;
    if (in_decimal_range(value)) {
        const bool exponent = decimal.find_first_of("eE") != std::string::npos;
        std::string text = exponent ? trimmed(expanded(decimal)) : decimal;
        // A format that rounds a nonzero value to zero ("0.00") shows its first three significant digits instead.
        if (value != 0.0 && shows_zero(text)) {
            text = trimmed(expanded(std::format("{:.3g}", value)));
        }
        return display && !fixed_decimals ? trimmed(text) : text;
    }
    if (display) {
        const std::string text = std::format("{:.2e}", value);
        const std::size_t e = text.find('e');
        // The form is chosen with all three digits, so that a round number is written as its neighbours are.
        const std::string form = shorter_form(text.substr(0, e), std::stoi(text.substr(e + 1)));
        return fixed_decimals ? form : trimmed(form);
    }
    const int power = power_of(value);
    const std::string text = std::format("{:.2f}", value / std::pow(10.0, power));
    if (text == "10.00" || text == "-10.00") {  // 9.996e-11 rounds up to 1.00e-10
        return table_number(value >= 0 ? std::pow(10.0, power + 1) : -std::pow(10.0, power + 1), decimal, display);
    }
    return text + exponent_text(power, display);
}

std::string input_number(double value) {
    const std::string text = std::format("{:.5e}", value);
    const std::size_t e = text.find('e');
    std::string mantissa = text.substr(0, e);
    // The form is chosen with at least three digits, as in a table: the two then write a round number alike.
    const std::size_t shortest = mantissa.find('.') + 3;
    while (mantissa.size() > shortest && mantissa.back() == '0') mantissa.pop_back();
    return trimmed(shorter_form(mantissa, std::stoi(text.substr(e + 1))));
}

std::pair<std::string, std::string> table_value_su(double value, const std::string& value_text,
                                                   const std::string& su_text, bool display,
                                                   const std::string& su_rule) {
    if (!std::isfinite(value)) return {value_text, su_text};
    const std::string number = expanded(value_text), su = expanded(su_text);
    if (display) {
        const int place = ruled_su_place(su, su_rule);
        // A value is shown to its s.u.'s last decimal: one smaller than its s.u. is written with every digit, which
        // the display rounds as it rounds any other value.
        const std::optional<int> su_decimals = decimals_of(su), value_decimals = decimals_of(number);
        const std::string value_shown = su_decimals && value_decimals && *value_decimals > *su_decimals
                                            ? fixed(value, *su_decimals)
                                            : number;
        return {shown_decimal(value_shown, place), shown_decimal(su, place)};
    }
    if (in_decimal_range(value)) return {number, su};
    const int power = power_of(value);
    const std::string exponent = exponent_text(power, display);
    std::string shown = shifted(number, power);
    std::string shown_su = su.empty() ? su : shifted(su, power);
    // A whole-number pair keeps the digits down to the s.u.'s last one, not the zeros after it.
    if (const std::optional<int> place = whole_su_place(su);
        place.has_value() && number.find('.') == std::string::npos) {
        shown = cut(shown, power - *place);
        shown_su = cut(shown_su, power - *place);
    }
    return {shown + exponent, shown_su.empty() ? shown_su : shown_su + exponent};
}

std::string table_text(double value, const std::string& text, bool display) {
    const std::size_t bracket = text.find('(');
    const std::string number = expanded(text.substr(0, bracket));
    const std::string rest = bracket == std::string::npos ? std::string() : text.substr(bracket);
    // Without an s.u. the value alone decides, whatever notation the text came in ("1.8652e-10").
    if (bracket == std::string::npos) return table_number(value, text, display);
    if (in_decimal_range(value)) return number + rest;
    // A value its s.u. leaves only zeros of stays so; one that rounds up to 0.0001 is of that size.
    if (display && shows_zero(number)) return number + rest;
    // The size of the rounded number, which can be a power of ten above the value's.
    double sized = value;
    if (display) (void)detail::read_number(number, sized);
    const int power = power_of(sized);
    if (display && power < 0 && power >= kLeastPlainPower) return number + rest;
    const std::string scientific = shifted(number, power) + rest + exponent_text(power, display);
    return display && power > 0 && shown_width(scientific) >= shown_width(number + rest) ? number + rest : scientific;
}

RestingNumber resting_number(double value, double su, const std::string& su_rule) {
    if (!std::isfinite(value) || !std::isfinite(su) || su <= 0.0) {
        const std::string digits = expanded(edit_text(value));
        // The form is chosen with at least three digits, as in a table, so that 100000 stays plain.
        const int three = static_cast<int>(digits.size()) - (value < 0.0 ? 4 : 3);
        const std::string shown = std::isfinite(value) ? trimmed(shown_decimal(digits, std::clamp(three, 0, ending_zeros(digits)))) : digits;
        return {shown, {}, shown};
    }
    const SuText rounded = su_text(value, su, su_rule);
    auto [shown, shown_su] = table_value_su(value, rounded.value, rounded.su, true, su_rule);
    return {std::move(shown), std::move(shown_su), table_text(value, rounded.value + "(" + rounded.bracket + ")", true)};
}

std::string typed_number_text(const std::string& text) {
    // Matched on the text as it is: a digit above the line counts only as part of the power of ten (2² is not 22).
    static const std::string space = "(?: |\u00A0|\u2009|\u202F)*", digits = R"((\d+\.?\d*|\.\d+))";
    static const std::regex report("\\s*(-|\u2212|\\+)?" + digits + R"((?:\((?:\d+\.?\d*|\.\d+)\))?)" + space + "(?:×|·|x)" + space +
                                   "10(?:\\^(-|\u2212|\\+)?(\\d+)|(⁻|⁺)?((?:⁰|¹|²|³|⁴|⁵|⁶|⁷|⁸|⁹)+))\\s*");
    std::smatch part;
    if (!std::regex_match(text, part, report)) return text;
    const auto minus = [](const std::string& sign) { return sign.empty() || sign == "+" || sign == "⁺" ? "" : "-"; };
    std::string power = part[4].str();
    if (part[6].matched) {
        static const std::array<std::string, 10> raised{"⁰", "¹", "²", "³", "⁴", "⁵", "⁶", "⁷", "⁸", "⁹"};
        const std::string shown = part[6].str();
        for (std::size_t at = 0; at < shown.size();) {
            const auto digit = std::find_if(raised.begin(), raised.end(), [&](const std::string& one) { return shown.compare(at, one.size(), one) == 0; });
            power += static_cast<char>('0' + (digit - raised.begin()));
            at += digit->size();
        }
    }
    return minus(part[1].str()) + part[2].str() + "e" + minus(part[3].str() + part[5].str()) + power;
}

std::string display_exponents(const std::string& text) {
    std::string out;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t e = text.find('e', at);
        if (e == std::string::npos) break;
        std::size_t end = e + 1;
        if (end < text.size() && (text[end] == '-' || text[end] == '+')) ++end;
        const std::size_t digits = end;
        while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end]))) ++end;
        const bool number_before = e > 0 && std::isdigit(static_cast<unsigned char>(text[e - 1]));
        if (!number_before || end == digits) {
            out += text.substr(at, e + 1 - at);
            at = e + 1;
            continue;
        }
        std::size_t start = e;
        while (start > at && (std::isdigit(static_cast<unsigned char>(text[start - 1])) || text[start - 1] == '.')) --start;
        out += text.substr(at, start - at) + shorter_form(text.substr(start, e - start), std::stoi(text.substr(e + 1, end - e - 1)));
        at = end;
    }
    return out + text.substr(at);
}

namespace {

// edi verbosity -> the engine emitter's. Confined to this TU, like every other crysta contact.
crysta::VerbosityEnum to_engine(VerbosityEnum verbosity) {
    switch (verbosity) {
        case VerbosityEnum::OFF:
            return crysta::VerbosityEnum::Off;
        case VerbosityEnum::COMPACT:
            return crysta::VerbosityEnum::Compact;
        case VerbosityEnum::FULL:
            return crysta::VerbosityEnum::Full;
    }
    return crysta::VerbosityEnum::Off;
}

// edi status -> the engine's. The two sets are deliberately the same shape; this mapping is what
// keeps them from having to be the same TYPE on edi's public surface.
crysta::FitStatus to_engine(FitStatus status) {
    switch (status) {
        case FitStatus::DONE:
            return crysta::FitStatus::Done;
        case FitStatus::MAX_ITER:
            return crysta::FitStatus::MaxIter;
        case FitStatus::NO_STEP:
            return crysta::FitStatus::NoStep;
        case FitStatus::CANCELLED:
            return crysta::FitStatus::Cancelled;
        case FitStatus::ERROR:
            return crysta::FitStatus::Error;
        case FitStatus::UNAVAILABLE:
            return crysta::FitStatus::Unavailable;
        case FitStatus::SUPERSEDED:
            return crysta::FitStatus::Superseded;
        case FitStatus::NOT_PHYSICAL:
            return crysta::FitStatus::NotPhysical;
    }
    return crysta::FitStatus::Error;
}

// edi's per-iteration record -> the engine's. crysta merged its streamed IterationRecord and the
// report's history row into ONE type, so the row is filled by name: only the members the record
// renders (iter / rwp / reduced_chi_square / elapsed_ms / unevaluable_trials) cross here;
// `chi_square` and `parameters` stay at their defaults, exactly as the emitter leaves them unread.
crysta::IterationRecord to_engine(const IterationRecord& record) {
    crysta::IterationRecord row;
    row.iteration = record.iteration;
    row.rwp = record.rwp;
    row.reduced_chi_square = record.reduced_chi_square;
    row.elapsed_ms = record.elapsed_ms;
    row.unevaluable_trials = record.unevaluable_trials;
    return row;
}

}  // namespace

std::string machine_report(const Project& /*project*/, const FitResultBase& result,
                           VerbosityEnum verbosity) {
    // A scan's report is one of its fits, whole and named: the one the scan is judged by.
    const FitResultBase& outcome = result.whole();
    crysta::FitReport report;
    report.kind = crysta::RecordKind::Fit;
    report.status = to_engine(outcome.status);
    // Which refinement ran, not what the project could hold: `banks` is populated by the joint path
    // and left empty by the single-bank one, exactly as crysta emits mode=joint only from its joint
    // path. Deriving this from `project.experiments` instead would label a single-bank refine of a
    // multi-bank project as joint.
    report.joint = !outcome.banks.empty();
    report.mode = outcome.mode;  // independent experiments name their mode (ADR-0081)
    report.converged = outcome.converged;
    report.n_points_loaded = outcome.n_points_loaded;
    report.n_points_fitted = outcome.n_points_fitted;
    // The count of refined parameters, taken from the engine-keyed map so it can never disagree with
    // the number of `param.*` rows below it.
    report.n_free = outcome.engine_values.size();
    report.iterations = outcome.iterations;
    report.history_unavailable = outcome.history_unavailable;
    report.where = outcome.where;
    report.scan = result.scan_outcome != nullptr;
    // Schema 7: a fit record must name the descent flow that ran; carried verbatim from
    // the engine result.
    report.descent = outcome.descent;
    report.reduced_chi_square = outcome.reduced_chi_square;
    report.rwp = outcome.rwp;
    // What stopped the fit, its value and the last step's largest shift/s.u., as the engine gave them.
    report.stopping_rule = outcome.stopping_rule;
    report.stopping_value = outcome.stopping_value;
    report.last_shift_su = outcome.last_shift_su;
    // The two-trial probe accounting, as crysta emits it for the same fit.
    report.multistart_prune = runs_two_trials(outcome.descent);
    report.multistart_probes_started = outcome.multistart_probes_started;
    report.multistart_probes_pruned = outcome.multistart_probes_pruned;
    report.multistart_probe_iterations = outcome.multistart_probe_iterations;
    report.multistart_survivor = outcome.multistart_survivor.empty() ? "none" : outcome.multistart_survivor;
    report.fast_descent = outcome.fast_descent;
    // `cutoff_policy` is LEFT EMPTY on purpose, which omits the row: edi exposes no cutoff-policy
    // control, and a surface that cannot vary a field must not emit a constant for it. It shows up
    // as a plain added line when diffing against crysta — the honest representation of a capability
    // edi does not have, rather than a field that looks aligned while hiding the asymmetry. The
    // boundary-contact counters are the ENGINE's values carried through the outcome — never edi
    // defaults: a record that always said 0 would erase exactly the signal that distinguishes
    // boundary-limited convergence from an interior optimum.
    report.unevaluable_trials = outcome.unevaluable_trials;
    report.terminal_unevaluable_trials = outcome.terminal_unevaluable_trials;
    // The parameters with a zero derivative, the dropped directions and the parameters they leave undetermined, by
    // engine label like `param.*`.
    report.zero_jacobian_columns = outcome.engine_zero_jacobian_columns;
    report.rank_deficiency = outcome.rank_deficiency;
    report.undetermined_columns = outcome.engine_undetermined_columns;
    if (report.scan) {
        // The time of every fit of the call, not of the one reported.
        std::ostringstream whole;
        whole.imbue(std::locale::classic());
        whole << result.elapsed_ms;
        report.elapsed_ms = std::numeric_limits<double>::quiet_NaN();
        report.extra.emplace_back("x-edi.scan_elapsed_ms", whole.str());
    } else {
        report.elapsed_ms = outcome.elapsed_ms;
    }
    if (!outcome.values_of.empty()) {  // a parametric series: one fit of all its datasets, one dataset's values
        report.extra.emplace_back("x-edi.series_free", std::to_string(outcome.n_free));
        report.extra.emplace_back("x-edi.values_of", outcome.values_of);
    }
    if (!outcome.status_before_save.empty())
        report.extra.emplace_back("x-edi.status_before_save", outcome.status_before_save);
    const auto say = [&report](const char* key, std::string text) {  // a report's value is one line
        std::ranges::replace_if(text, [](char c) { return c == '\n' || c == '\r'; }, ' ');
        if (!text.empty()) report.extra.emplace_back(key, std::move(text));
    };
    say("x-edi.patterns_problem", result.patterns_problem);
    say("x-edi.results_problem", result.results_problem);
    for (const IterationRecord& record : outcome.iterations_history) {
        report.history.push_back(to_engine(record));
    }
    // Engine labels, not edi identity paths: the record is crysta's artifact and must use crysta's
    // parameter identity on every surface, or the per-parameter rows could never be compared.
    report.values = outcome.engine_values;
    report.uncertainty = outcome.engine_uncertainty;
    // A parametric series lists every point's own parameters under its point and counts them all, as crysta does.
    std::vector<crysta::FitResultBase::SeriesPoint> points;
    points.reserve(outcome.series_points.size());
    for (const SeriesPointResult& point : outcome.series_points) {
        points.push_back({point.point, point.engine_values, point.engine_uncertainty, point.engine_undetermined_columns,
                          point.rank_deficiency, point.engine_zero_jacobian_columns});
    }
    crysta::apply_series_points(report, std::move(points), outcome.n_free);
    for (const BankMetric& bank : outcome.banks) {
        report.banks.push_back({bank.name, bank.n_points, bank.rwp, bank.chi_square});
    }
    // edi's own key: how many parameter pairs the fit's correlations hold (analysis.edi's
    // `_fit_parameter_correlation` rows).
    report.extra.emplace_back("x-edi.correlations", std::to_string(outcome.correlations.size()));
    return crysta::format_fit_report(report, to_engine(verbosity));
}

std::string error_report(VerbosityEnum verbosity) {
    // Rendered by the same engine emitter as every other shape, so the failure record cannot drift
    // from the contract the success records follow.
    return crysta::format_fit_report(crysta::make_error_report(), to_engine(verbosity));
}

std::string with_calculated_series(const std::string& text,
                                   const std::map<std::string, std::pair<std::vector<double>, std::vector<double>>>& series,
                                   const std::vector<std::string>& not_physical) {
    std::map<std::string, crysta::CalculatedSeries> blocks;
    for (const auto& [name, values] : series) {
        const bool left_out = std::find(not_physical.begin(), not_physical.end(), name) != not_physical.end();
        blocks[name] = {values.first, values.second, left_out};
    }
    return crysta::with_calculated_series(text, blocks);
}

std::optional<std::string> cif_experiment_file(const std::string& folder, const std::string& block) {
    const auto file = crysta::cif_experiment_file(folder, block);
    return file ? std::optional<std::string>(file->string()) : std::nullopt;
}

std::string calc_report(std::size_t n_points, double checksum, double elapsed_ms,
                        VerbosityEnum verbosity) {
    // The engine's own calc record: make_calc_report + the shared emitter, exactly the path
    // `crysta <dir> calc` renders through, so the bytes cannot drift from crysta's.
    return crysta::format_fit_report(crysta::make_calc_report(n_points, checksum, elapsed_ms),
                                     to_engine(verbosity));
}

namespace {

// Scan-line building blocks, file-internal: the two public renderers below are the surface. The
// bar width is fixed — the packet's ~80-column budget; a real-terminal measurement narrowing it
// changes this ONE constant.
constexpr int kScanBarCells = 14;

// `MmSSs` / `Ss` / `HhMMmSSs`, rounded to whole seconds — a progress line reads as a clock, not
// a measurement (the machine record carries exact elapsed_ms; this channel is the human one).
std::string scan_duration(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0 ||
        seconds >= static_cast<double>(std::numeric_limits<long long>::max()) - 1) return "-";
    const long long total = std::llround(seconds);
    char buffer[48];
    if (total < 60) {
        std::snprintf(buffer, sizeof buffer, "%llds", total);
    } else if (total < 3600) {
        std::snprintf(buffer, sizeof buffer, "%lldm%02llds", total / 60, total % 60);
    } else {
        std::snprintf(buffer, sizeof buffer, "%lldh%02lldm%02llds", total / 3600,
                      (total % 3600) / 60, total % 60);
    }
    return buffer;
}

// The display stem (fs::path::stem semantics on a bare name): the scan file's extension is walk
// plumbing, not identity — the owner's requested line names files as `cosio_213K`, never `.dat`.
std::string scan_display_name(const std::string& file_name) {
    const std::size_t dot = file_name.rfind('.');
    return dot != std::string::npos && dot > 0 ? file_name.substr(0, dot) : file_name;
}

// Review-1 F2: a duration whose population differs from the line's counts must SAY so, or the
// reader takes it for the scan's. `measured` is what the clock covered, `population` the count
// the rest of the line reports; equal means a fresh scan and the text is unchanged.
std::string scan_elapsed_suffix(const std::string& duration, int measured, int population) {
    return measured < population ? duration + " this run" : duration;
}

std::string scan_elapsed(double seconds, int measured, int population) {
    return scan_elapsed_suffix(scan_duration(seconds), measured, population);
}

std::optional<double> scan_eta(int completed, std::optional<int> total, double elapsed,
                               int measured) {
    if (!total || measured <= 0 || completed >= *total) return std::nullopt;
    return elapsed / measured * (*total - completed);
}

// Terminal columns are counted in characters: the bar's blocks and the ellipsis are one column each but
// several UTF-8 bytes.
std::size_t text_width(const std::string& text) {
    std::size_t width = 0;
    for (const char ch : text) width += (static_cast<unsigned char>(ch) & 0xC0) != 0x80;
    return width;
}

// The first `count` characters of `text`.
std::string text_prefix(const std::string& text, std::size_t count) {
    std::size_t at = 0;
    for (std::size_t seen = 0; at < text.size(); ++at) {
        if ((static_cast<unsigned char>(text[at]) & 0xC0) != 0x80 && seen++ == count) break;
    }
    return text.substr(0, at);
}

// The last `count` characters of `text`.
std::string text_suffix(const std::string& text, std::size_t count) {
    const std::size_t width = text_width(text);
    return width <= count ? text : text.substr(text_prefix(text, width - count).size());
}

// A name shortened in the middle to `width` characters, the cut marked with an ellipsis.
std::string shortened_middle(const std::string& name, std::size_t width) {
    if (text_width(name) <= width) return name;
    if (width == 0) return "";
    const std::size_t keep = width - 1, head = (keep + 1) / 2;
    return text_prefix(name, head) + "…" + text_suffix(name, keep - head);
}

// The Progress column: a bar of block characters, two spaces, the percentage right-aligned in six, two spaces
// and the count of completed files.
constexpr int kScanTableBarCells = 10;
// Below this many characters for the file name, the File column is dropped.
constexpr std::size_t kScanTableFileMinimum = 12;
// Off a terminal, realistic fixed reserves: a duration `59m59s`, or `9h59m59s` when the run's first estimate is
// over an hour; a chi-square `99.99` and its range `99.99-99.99`.
constexpr std::size_t kScanTableDurationWidth = 6;
constexpr std::size_t kScanTableLongDurationWidth = 8;
constexpr std::size_t kScanTableNumberWidth = 5;
// On a terminal, a column shrinks only after its values have stayed narrower this long (seconds of the run).
constexpr double kScanTableShrinkDelay = 2.0;
// On a terminal, at most about ten updates a second; the final row is always drawn.
constexpr double kScanTableUpdateInterval = 0.1;

// A chi-square as the fit tables show it: its item's format for 0.001 <= |x| < 1000, else three significant
// digits in e-notation (`1.87e-10`, `7.45e9`); zero is `0`.
std::string scan_number(double value) {
    if (!std::isfinite(value)) return {};
    if (value == 0.0) return "0";
    return table_number(value, display_text("fit_result.reduced_chi_square", value), false);
}

// The columns in their groups, Progress │ OK Failed │ Elapsed Left │ Chi2 Chi2 range │ File: the number columns
// right-aligned under right-aligned headings, Progress (the bar, the percent and the count) and File
// left-aligned, two spaces within a group and ` │ ` between groups. File, last, takes what the terminal leaves.
const std::vector<std::string> kScanHeadings{"Progress", "OK", "Failed", "Elapsed", "Left", "Chi2", "Chi2 range", "File"};
constexpr std::array<bool, 8> kScanRight{false, true, true, true, true, true, true, false};
constexpr std::array<int, 8> kScanGroup{0, 1, 1, 2, 2, 3, 3, 4};
constexpr std::size_t kScanFile = 7;

// What the table holds during one run: whether it rewrites a terminal, the column widths it last drew, since
// when each column's values have been narrower, the columns shown, and the width of the row last drawn. The
// heading starts a run.
struct ScanTableState {
    bool terminal = false;
    std::optional<bool> long_run;
    std::vector<std::size_t> widths;
    std::vector<std::optional<double>> narrow_since;
    std::vector<bool> visible;
    std::size_t row_width = 0;
    bool heading_pending = false;  // a width changed since the heading was last drawn
    std::optional<double> last_draw;
};
ScanTableState& scan_table_state() {
    static ScanTableState state;
    return state;
}

std::size_t scan_separator(std::size_t before, std::size_t after) {
    return kScanGroup[before] == kScanGroup[after] ? 2 : 3;  // "  " or " │ "
}

// The columns shown at these widths: File needs kScanTableFileMinimum characters, then Chi2 range, Chi2 and Left
// drop in turn; Progress, OK, Failed and Elapsed always stay, and the line never wraps.
std::vector<bool> scan_visible(const std::vector<std::size_t>& widths, std::size_t budget) {
    std::vector<bool> visible(widths.size(), true);
    const auto fixed = [&] {
        std::size_t used = 0, previous = kScanFile;
        for (std::size_t i = 0; i < kScanFile; ++i) {
            if (!visible[i]) continue;
            used += (previous != kScanFile ? scan_separator(previous, i) : 0) + widths[i];
            previous = i;
        }
        return std::pair{used, previous};
    };
    const auto [used, last] = fixed();
    if (used + scan_separator(last, kScanFile) + kScanTableFileMinimum > budget) visible[kScanFile] = false;
    for (std::size_t omit : {std::size_t{6}, std::size_t{5}, std::size_t{4}}) {
        if (fixed().first > budget) visible[omit] = false;
    }
    return visible;
}

// One line at these widths, every separator kept even beside an empty cell.
std::string scan_line(const std::vector<std::string>& values, const std::vector<std::size_t>& widths,
                      const std::vector<bool>& visible, std::size_t budget) {
    std::string line;
    std::size_t previous = kScanFile;
    for (std::size_t i = 0; i < kScanFile; ++i) {
        if (!visible[i]) continue;
        if (previous != kScanFile) line += scan_separator(previous, i) == 2 ? "  " : " │ ";
        const std::string& value = i < values.size() ? values[i] : std::string{};
        const std::size_t shown = text_width(value);
        const std::string pad(shown < widths[i] ? widths[i] - shown : 0, ' ');
        line += kScanRight[i] ? pad + value : value + pad;
        previous = i;
    }
    if (visible[kScanFile]) {
        line += scan_separator(previous, kScanFile) == 2 ? "  " : " │ ";
        const std::size_t used = text_width(line);
        if (values.size() > kScanFile) line += shortened_middle(values[kScanFile], budget > used ? budget - used : 0);
    }
    return text_width(line) > budget ? text_prefix(line, budget) : line;
}

std::size_t scan_budget(std::size_t columns) {
    return columns > 0 ? columns - 1 : std::numeric_limits<std::size_t>::max();
}

// Off a terminal, the realistic reserves, each at least its heading, widened once by a wider value.
void scan_fixed_widths(ScanTableState& state, std::optional<int> total, const std::vector<std::string>& values) {
    const auto digits = std::to_string(total && *total > 0 ? *total : std::numeric_limits<int>::max()).size();
    const std::size_t duration =
        state.long_run.value_or(false) ? kScanTableLongDurationWidth : kScanTableDurationWidth;
    const std::vector<std::size_t> reserve{kScanTableBarCells + 2 + 6 + 2 + 2 * digits + 1, std::max<std::size_t>(2, digits),
                                           std::max<std::size_t>(6, digits), duration, duration, kScanTableNumberWidth,
                                           2 * kScanTableNumberWidth + 1, 0};
    state.widths.resize(reserve.size(), 0);
    for (std::size_t i = 0; i < kScanFile; ++i) {
        state.widths[i] = std::max({state.widths[i], reserve[i], text_width(kScanHeadings[i]),
                                    // cppcheck-suppress containerOutOfBounds ; values[i] is read only below values.size()
                                    i < values.size() ? text_width(values[i]) : std::size_t{0}});
    }
}

void append_scan_part(std::string& line, const std::string& part) {
    if (!line.empty()) {
        line += " · ";
    }
    line += part;
}

}  // namespace

std::string scan_progress_line(int completed, std::optional<int> total_files,
                               double elapsed_seconds, int measured_completed, int ok_count,
                               int fail_count, const std::string& file_name,
                               double reduced_chi_square) {
    std::string line;
    if (total_files.has_value() && *total_files > 0) {
        const int filled = static_cast<int>(std::lround(kScanBarCells * static_cast<double>(completed) / *total_files));
        std::string bar = "[";
        for (int cell = 0; cell < filled; ++cell) {
            bar += "█";
        }
        for (int cell = filled; cell < kScanBarCells; ++cell) {
            bar += "░";
        }
        bar += "]";
        append_scan_part(line, bar);
        append_scan_part(line, std::to_string(completed) + "/" + std::to_string(*total_files));
        const int percent =
            static_cast<int>(std::lround(100.0 * completed / *total_files));
        append_scan_part(line, std::to_string(percent) + "%");
    } else {
        // N unknown: a bare count, NO percentage and NO eta — degrade rather than guess.
        append_scan_part(line, std::to_string(completed) + " files");
    }
    append_scan_part(line,
                     "elapsed " + scan_elapsed(elapsed_seconds, measured_completed, completed));
    if (const auto eta = scan_eta(completed, total_files, elapsed_seconds, measured_completed)) {
        append_scan_part(line, "eta " + scan_duration(*eta));
    }
    append_scan_part(line, std::to_string(ok_count) + " ok");
    append_scan_part(line, std::to_string(fail_count) + " fail");
    if (!total_files.has_value() || completed < *total_files) {
        append_scan_part(line, scan_display_name(file_name));
        append_scan_part(line, label("fit_result.reduced_chi_square") + " " +
                                   display_text("fit_result.reduced_chi_square", reduced_chi_square));
    }
    return line;
}

namespace detail {
std::string scan_progress_heading(const std::string& project_name, bool sequential,
                                  std::optional<int> total_files, bool resumed, std::size_t columns) {
    (void)resumed;  // Elapsed is headed `Elapsed` always and counts this run only
    std::string name = project_name;
    for (char& ch : name) if (static_cast<unsigned char>(ch) < 32 || ch == 127) ch = ' ';
    // A new run: on a terminal the columns start at their headings' widths and fit the values as they come;
    // off one, at the realistic reserves.
    auto& state = scan_table_state();
    state = {};
    state.terminal = columns > 0;
    if (state.terminal) {
        for (const auto& heading : kScanHeadings) state.widths.push_back(text_width(heading));
    } else {
        scan_fixed_widths(state, total_files, {});
    }
    state.narrow_since.assign(state.widths.size(), std::nullopt);
    state.visible = scan_visible(state.widths, scan_budget(columns));
    return std::string(sequential ? "Sequential fit: " : "Independent fit: ") + name + "\n\n" +
        scan_line(kScanHeadings, state.widths, state.visible, scan_budget(columns));
}

namespace {

// The Progress column: the bar and the percent when the total is known, then the count.
std::string progress_cell(int completed, std::optional<int> total_files) {
    const bool known = total_files && *total_files > 0;
    std::string progress;
    if (known) {
        const double fraction = std::clamp(static_cast<double>(completed) / *total_files, 0.0, 1.0);
        const int filled = static_cast<int>(std::lround(kScanTableBarCells * fraction));
        for (int cell = 0; cell < kScanTableBarCells; ++cell) progress += cell < filled ? "█" : "░";
        std::ostringstream percent;
        percent.imbue(std::locale::classic());
        percent << std::fixed << std::setprecision(1) << 100.0 * fraction << '%';
        const std::string text = percent.str();
        progress += "  " + std::string(text.size() < 6 ? 6 - text.size() : 0, ' ') + text;
    }
    // The count follows the percent, right-aligned in the width the total gives it.
    const auto digits = std::to_string(known ? *total_files : std::numeric_limits<int>::max()).size();
    const std::string count = std::to_string(completed) + (known ? "/" + std::to_string(*total_files) : "");
    progress += (progress.empty() ? "" : "  ") + std::string(count.size() < 2 * digits + 1 ? 2 * digits + 1 - count.size() : 0, ' ') + count;
    return progress;
}

// On a terminal every column fits its current value (never narrower than its heading); a narrower value
// shrinks it only after kScanTableShrinkDelay, so alternating lengths do not flicker.
// Says whether a width changed.
bool fit_terminal_widths(ScanTableState& state, const std::vector<std::string>& values, double elapsed_seconds) {
    if (state.widths.size() != kScanHeadings.size()) {
        state.widths.clear();
        for (const auto& heading : kScanHeadings) state.widths.push_back(text_width(heading));
        state.narrow_since.assign(state.widths.size(), std::nullopt);
    }
    bool changed = false;
    for (std::size_t i = 0; i < kScanFile; ++i) {
        const std::size_t wanted = std::max(text_width(kScanHeadings[i]), text_width(values[i]));
        if (wanted > state.widths[i]) {
            state.widths[i] = wanted;
            state.narrow_since[i].reset();
            changed = true;
        } else if (wanted < state.widths[i]) {
            std::optional<double>& since = state.narrow_since[i];
            if (!since) {
                since = elapsed_seconds;
            } else if (elapsed_seconds - *since >= kScanTableShrinkDelay) {
                state.widths[i] = wanted;
                state.narrow_since[i].reset();
                changed = true;
            }
        } else {
            state.narrow_since[i].reset();
        }
    }
    return changed;
}

// The text that draws the row over the last one, with the heading when it is to be drawn again.
std::string drawn_scan_row(ScanTableState& state, const std::vector<std::string>& values,
                           const std::vector<bool>& visible, std::size_t budget) {
    const std::string row = scan_line(values, state.widths, visible, budget);
    std::string out;
    if (state.heading_pending) {
        state.heading_pending = false;
        // The heading line and the row redrawn together: up to the heading, clear it, reprint both.
        out = "\r\x1b[2K\x1b[1A\r\x1b[2K" + scan_line(kScanHeadings, state.widths, visible, budget) + "\n" + row;
    } else {
        out = "\r" + row;
        const std::size_t shown = text_width(row);
        if (shown < state.row_width) out.append(state.row_width - shown, ' ');
    }
    state.row_width = text_width(row);
    return out;
}

}  // namespace

std::string scan_progress_row(int completed, std::optional<int> total_files,
                              double elapsed_seconds, int measured_completed, int ok_count,
                              int fail_count, double reduced_chi_square, double chi2_low, double chi2_high,
                              const std::string& file_name, std::size_t columns, bool final_row) {
    const std::string progress = progress_cell(completed, total_files);
    const auto range = std::isfinite(chi2_low) && std::isfinite(chi2_high)
        ? scan_number(chi2_low) + "-" + scan_number(chi2_high) : std::string{};
    const auto eta = final_row ? std::optional<double>{} : scan_eta(completed, total_files, elapsed_seconds, measured_completed);
    const std::vector<std::string> values{
        progress, std::to_string(ok_count), std::to_string(fail_count), scan_duration(elapsed_seconds),
        eta ? scan_duration(*eta) : "", scan_number(reduced_chi_square), range, scan_display_name(file_name)};
    auto& state = scan_table_state();
    const auto budget = scan_budget(columns);
    if (!state.long_run) state.long_run = elapsed_seconds + eta.value_or(0.0) >= 3600.0;
    if (!state.terminal) {
        // One complete line per completion at the fixed widths.
        scan_fixed_widths(state, total_files, values);
        return scan_line(values, state.widths, scan_visible(state.widths, budget), budget);
    }
    bool changed = fit_terminal_widths(state, values, elapsed_seconds);
    const auto visible = scan_visible(state.widths, budget);
    changed = changed || visible != state.visible;
    state.visible = visible;
    state.heading_pending = state.heading_pending || changed;
    const bool last_row = final_row || (total_files && *total_files > 0 && completed >= *total_files);
    if (!last_row && state.last_draw && elapsed_seconds - *state.last_draw < kScanTableUpdateInterval) {
        return {};  // throttled: the next drawn update shows these values' widths
    }
    state.last_draw = elapsed_seconds;
    return drawn_scan_row(state, values, visible, budget);
}

std::string scan_progress_rewrite(const std::string& line, std::size_t previous_width,
                                  std::size_t columns) {
    const auto budget = columns > 0 ? columns - 1 : std::numeric_limits<std::size_t>::max();
    std::string visible = text_width(line) > budget ? text_prefix(line, budget) : line;
    const auto erase_width = std::min(previous_width, budget);
    const auto shown = text_width(visible);
    if (shown < erase_width) visible.append(erase_width - shown, ' ');
    return "\r" + visible;
}

std::size_t scan_progress_width(const std::string& line) { return text_width(line); }
}  // namespace detail

std::string scan_summary(int total_files, int ok_count, int fail_count, double chi2_min,
                         double chi2_max, double elapsed_seconds, int measured_completed) {
    std::string line;
    append_scan_part(line, "scan");
    append_scan_part(line, std::to_string(total_files) + " files");
    append_scan_part(line, std::to_string(ok_count) + " converged");
    append_scan_part(line, std::to_string(fail_count) + " failed");
    // A non-finite bound means the scan's committed rows produced no χ² at all: the group
    // renders NOTHING rather than a number no fit produced — the same blank rule format_change
    // follows. (the caller's fold now spans the resume rows too, so a resumed scan
    // reaches this blank only when nothing anywhere recorded one.)
    if (std::isfinite(chi2_min) && std::isfinite(chi2_max)) {
        append_scan_part(line, label("fit_result.reduced_chi_square") + " " +
                                   display_text("fit_result.reduced_chi_square", chi2_min) + "-" +
                                   display_text("fit_result.reduced_chi_square", chi2_max));
    }
    // The duration is the ONE quantity history cannot supply, so it is rendered on its own
    // basis or not at all: nothing fitted this call means no duration to report (a completed
    // scan re-run as a no-op would otherwise print `0s` as the scan's time), and a partial
    // resume says which run the number describes.
    if (measured_completed > 0) {
        append_scan_part(line,
                         scan_elapsed_suffix(scan_duration(elapsed_seconds), measured_completed,
                                             ok_count + fail_count));
    }
    line += "\n";
    return line;
}

std::string iteration_line(const IterationRecord& record, double previous_reduced_chi2, const std::string& variant) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setw(kIterWidth) << record.iteration << fixed(record.elapsed_ms / 1000.0, 3, kTimeWidth)
        << metric("fit_result.prof_wr_factor", record.rwp, rwp_width(variant), variant)
        << metric_column("fit_result.reduced_chi_square", record.reduced_chi_square, kChiWidth) << "   "
        << format_change(record.reduced_chi_square, previous_reduced_chi2);
    return out.str();
}

// File-internal: its binding left the surface; stream_header renders the starting row
// through it.
static std::string pre_fit_line(const IterationRecord& pre_fit, const std::string& variant) {
    // The starting row (iteration 0): iter (7) and time (11) columns blank, only Rwp (10) and
    // reduced χ² (12); no change column (there is no previous basis). Aligned to iteration_line's
    // widths so the pre-fit row and the iteration rows share one column grid.
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::string(kIterWidth + kTimeWidth, ' ')
        << metric("fit_result.prof_wr_factor", pre_fit.rwp, rwp_width(variant), variant)
        << metric_column("fit_result.reduced_chi_square", pre_fit.reduced_chi_square, kChiWidth);
    return out.str();
}

std::string stream_header(const FitPreamble& preamble, const std::string& project_name, const std::string& variant) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (preamble.joint) {
        std::string banks;
        for (std::size_t index = 0; index < preamble.banks.size(); ++index) {
            banks += (index == 0 ? "" : ", ") + preamble.banks[index];
        }
        out << "edi fit: joint project " << project_name << ", " << preamble.banks.size()
            << (preamble.banks.size() == 1 ? " bank (" : " banks (") << banks << "), ";
    } else {
        out << "edi fit: project " << project_name << ", ";
    }
    // BOTH counts, as the contract names them: reduced chi-square is normalised by the FITTED
    // count, so showing only the loaded one invites a wrong recomputation.
    out << preamble.n_points_fitted << " pts fitted / " << preamble.n_points_loaded << " loaded"
        << (preamble.n_points_unmeasured > 0 ? " (" + std::to_string(preamble.n_points_unmeasured) + " not measured, with empty bins)" : "") << ", "
        << preamble.n_free << " free\n";
    // The iteration-table header, then the pre-fit starting row — so the first iteration's
    // improvement over the initial model is visible (edi used to print a header then nothing for ~30
    // s).
    out << iteration_header(variant) << '\n';
    out << pre_fit_line(preamble.pre_fit, variant) << '\n';
    return out.str();
}

std::string summary_line(const FitResultBase& outcome, const std::string& variant) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    // The two metrics by their dictionary labels and units for `variant` (`reduced χ² 1.23 · Rwp 4.56 %`).
    const auto shown = [&variant](const char* uid, double value) {
        const std::string units = units_label(uid, variant);
        return label(uid, variant) + " " + metric(uid, value, 0, variant) + (units.empty() ? "" : " " + units);
    };
    // A fit that ended on values of no specimen did stop, so "not converged" would name the wrong trouble.
    const char* ended = outcome.converged                            ? "converged"
                        : outcome.status == FitStatus::NOT_PHYSICAL ? "not physical (negative surface roughness factor)"
                                                                     : "not converged";
    out << "  done · " << ended << (outcome.where.empty() ? "" : " in '" + outcome.where + "'") << " · "
        << outcome.iterations << " iters · " << shown("fit_result.reduced_chi_square", outcome.reduced_chi_square)
        << " · " << shown("fit_result.prof_wr_factor", outcome.rwp) << " · "
        << fixed(outcome.elapsed_ms / 1000.0, 2) << " s\n";
    return out.str();
}

std::string scan_outcome_line(const FitResultBase& outcome) {
    const FitOutcome& ended = outcome.whole();
    if (ended.status != FitStatus::NOT_PHYSICAL) return {};
    return "Not physical: the fit of '" + ended.where + "' ended with a negative surface roughness factor\n";
}

std::string crystallite_text(const CrystalliteQuantity& quantity, const std::string& su_rule) {
    const crysta::Uncertainty& su = quantity.uncertainty;
    if (su.is_known() && *su > 0. && std::isfinite(quantity.value)) return value_su_text(quantity.value, *su, su_rule);
    return display_text("microstructure_shape." + quantity.item, quantity.value);
}

std::string sample_broadening_summary(const Project& project) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    for (const auto& experiment : project.experiments) {
        for (const auto& row : experiment->sample_broadening) {
            // A disabled phase takes no part.
            if (!ActiveView::links_of(*experiment, row->structure_id.value())) continue;
            const std::string& size = row->size_model.value();
            const std::string& strain = row->strain_model.value();
            if (size == "none" && strain == "none") continue;
            out << "  " << experiment->name << " · " << row->structure_id.value() << " · size " << size;
            if (size == "shape") {
                for (const auto& shape : experiment->microstructure_shape) {
                    if (shape->structure_id.value() == row->structure_id.value()) out << " (" << shape->shape.value() << ")";
                }
            }
            out << " · strain " << strain << '\n';
            const auto values = crystallite_values(project, *experiment, row->structure_id.value());
            std::map<std::string, std::string> lvol, larea;
            for (const auto& value : values) {
                const std::string text = crystallite_text(value, project.su_rule);
                if (value.item.starts_with("crystallite_lvol_")) lvol[value.item.substr(17)] = text;
                else if (value.item.starts_with("crystallite_larea_")) larea[value.item.substr(18)] = text;
            }
            for (const auto& [axis, text] : lvol) {
                out << "    axis " << axis << " · LVol " << text << " nm · LArea " << larea[axis] << " nm\n";
            }
        }
    }
    return out.str();
}

std::string parameter_table(const FitResultBase& outcome, const Project* project) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    // Per-bank metrics exist for a joint refinement only — the engine reports no per-bank block for
    // a single-bank fit, so there is nothing truthful to print there.
    if (!outcome.banks.empty()) {
        const std::string variant = project != nullptr ? metric_variant(*project) : std::string();
        out << "\n  per-bank " << metric_header("fit_result_bank.prof_wr_factor", variant) << ":";
        for (const BankMetric& bank : outcome.banks) {
            out << "   " << bank.name << ' ' << metric("fit_result_bank.prof_wr_factor", bank.rwp, 0, variant);
        }
        out << '\n';
    }
    // The structures whose intensities come from the pattern, by name and method (edi ADR-0114); a project whose
    // structures are all Rietveld prints what it always printed.
    if (project != nullptr) {
        std::string methods;
        for (const auto& structure : project->structures) {
            if (project->structure_hidden(structure->name.value())) continue;  // no enabled link reads it
            std::string token;
            try {
                token = calc_method_token(*structure);
            } catch (const std::exception&) {
                token = structure->calc_method.value();
            }
            if (token != "rietveld") {
                methods += (methods.empty() ? "" : ", ") + structure->name.value() + " " +
                           option_label("structure.calc_method", token);
            }
        }
        if (!methods.empty()) {
            out << "\n  calculation: " << methods << '\n';
        }
    }
    // Pawley intensities are counted with the rest but not listed: they stay in the experiment's extracted rows.
    const std::size_t intensities = outcome.intensity_columns;
    // A parametric series counts as the solver does: the shared parameters and every point's own.
    const std::size_t free = outcome.series_points.empty() ? outcome.values.size() + intensities : outcome.n_free;
    out << "\n  refined parameters (" << free << " free";
    if (intensities > 0) {
        out << ", " << intensities << " of them Pawley intensities, not listed";
    }
    out << "):\n";
    // With the project, each row is its parameter's, found by the result path (parameter_entries walks the paths a fit
    // result carries): its item, an ADP labelled and rounded by its site's type, and a value and its s.u. by the
    // project's rule. Without it, the item is read off the path, with the default rule and the items' base entries.
    std::map<std::string, std::string> variants;
    std::map<std::string, std::string> uids;
    // Each result path's parameter, for its correlation mark (su_marks).
    std::map<std::string, const Parameter*> parameters;
    std::unordered_map<const Parameter*, SuMarks> marks;
    std::string rule = kDefaultSuRule;
    if (project != nullptr) {
        rule = project->su_rule;
        const std::unordered_map<const Parameter*, std::string> by_parameter = parameter_variants(*project);
        // The walk only reads; it hands out writable parameters for the app's editors. A result names a block's
        // parameter under either root, by the fit that made it: `experiment.` for the one block a single-bank fit
        // builds (the first), `experiments[<name>].` for a joint fit even with one bank. Each entry answers to the
        // walk's own path first, then to both roots. The root is cut off as the string the walk spelled it, since a
        // block's name may hold brackets and dots.
        const std::vector<ParameterEntry> entries = parameter_entries(const_cast<Project&>(*project));
        std::map<std::string, std::string> first_block;  // block kind -> its first block's name
        for (const ParameterEntry& entry : entries) {
            first_block.emplace(entry.block_kind, entry.block_name);
        }
        const auto keys_of = [&first_block](const ParameterEntry& entry) {
            std::vector<std::string> keys{entry.path};
            // A structure's named root is its datablock key, as structure_root spells it; an experiment's its name.
            const std::string named =
                entry.block_kind + "s[" +
                (entry.block_kind == "structure" ? datablock_key(entry.block_name, "structure") : entry.block_name) +
                "]";
            std::optional<std::string> rest;
            if (entry.path.starts_with(named + ".")) {
                rest = entry.path.substr(named.size());
            } else if (entry.path.starts_with(entry.block_kind + ".")) {
                rest = entry.path.substr(entry.block_kind.size());
            }
            if (rest.has_value()) {
                keys.push_back(named + *rest);
                if (first_block.at(entry.block_kind) == entry.block_name) {
                    keys.push_back(entry.block_kind + *rest);
                }
            }
            return keys;
        };
        marks = su_marks(*project);
        for (const ParameterEntry& entry : entries) {
            for (const std::string& key : keys_of(entry)) {
                parameters.emplace(key, entry.parameter);
                if (const auto found = by_parameter.find(entry.parameter); found != by_parameter.end()) {
                    variants.emplace(key, found->second);
                }
                if (const std::string uid = entry.category + "." + entry.name; has_item(uid)) {
                    uids.emplace(key, uid);
                }
            }
        }
    }
    // The rows are made first so that a name or path as long as its column widens it.
    struct Row {
        std::string name, path, rest;
    };
    std::vector<Row> rows;
    bool any_undefined = false;
    // The parameters the rank names, for the note under the table.
    std::vector<UndeterminedParameter> ranked;
    std::unordered_map<const Parameter*, FitTerm> terms;
    // The flagged rows' reasons, as notes under the table: the app shows these s.u. values red (edi ADR-0085).
    std::vector<std::string> flagged;
    int name_width = kNameWidth;
    int path_width = kLabelWidth;
    // The s.u. column widens to hold "undetermined" when a row reads it.
    int su_width = 10;
    // The rows: the result's own parameters, then a series' earlier points' own ones, under their point.
    // Every row is a fitted parameter, so a missing s.u. is an undetermined one.
    struct RowInput {
        std::string shown, path;
        double value = 0.0;
        std::optional<double> start, su;
        const std::vector<std::string>* undetermined = nullptr;
        const std::vector<std::string>* without_data = nullptr;  // those whose derivative was zero everywhere
        std::string dataset{};  // the one of a series the value belongs to; empty for a shared value
    };
    const auto su_in = [](const std::map<std::string, double>& map, const std::string& path) {
        const auto found = map.find(path);
        return found == map.end() ? std::nullopt : std::optional<double>(found->second);
    };
    // The result's maps hold an unknown s.u. as NaN, or leave it out; a scan's hold the solver's 0, and an earlier
    // point's keep a number beside a name the rank gives.
    const auto undetermined = [](const RowInput& input) {
        return !input.su || std::isnan(*input.su) || *input.su == 0.0 ||
               std::ranges::find(*input.undetermined, input.path) != input.undetermined->end();
    };
    std::vector<RowInput> inputs;
    inputs.reserve(outcome.values.size());
    // std::map iterates sorted by identity path, which is the stable display order.
    for (const auto& [path, value] : outcome.values) {
        inputs.push_back({path, path, value, su_in(outcome.start, path), su_in(outcome.uncertainty, path),
                          &outcome.undetermined_columns, &outcome.zero_jacobian_columns});
        if (!outcome.series_points.empty() && outcome.series_points.back().values.contains(path))
            inputs.back().dataset = outcome.series_points.back().point;
    }
    // An earlier point shows only its undetermined parameters; the rest are in its results row.
    for (std::size_t k = 0; k + 1 < outcome.series_points.size(); ++k) {
        const SeriesPointResult& point = outcome.series_points[k];
        for (const auto& [path, value] : point.values) {
            if (std::ranges::find(point.undetermined_columns, path) == point.undetermined_columns.end()) continue;
            inputs.push_back({point.point + ":" + path, path, value, std::nullopt, su_in(point.uncertainty, path),
                              &point.undetermined_columns, &point.zero_jacobian_columns, point.point});
        }
    }
    for (const RowInput& input : inputs) {
        if (undetermined(input)) {
            su_width = std::max(su_width, static_cast<int>(kUndefinedSu.size()) + 2);
        }
    }
    for (const RowInput& input : inputs) {
        const std::string& path = input.path;
        const double value = input.value;
        // A start only where the fit recorded one (a scan's is not, an earlier point's never): else Start and Change
        // are blank, never the fitted value.
        const double start = input.start.value_or(std::numeric_limits<double>::quiet_NaN());
        const double su = input.su.value_or(std::numeric_limits<double>::quiet_NaN());
        // The dictionary's label and units name the row; the identity path stays its identity.
        const auto uid_it = uids.find(path);
        const PathItem read = read_path(path);
        const std::string uid = uid_it != uids.end() ? uid_it->second : read.uid;
        const auto variant_it = variants.find(path);
        const std::string variant = !read.basis.empty() ? read.basis : variant_it == variants.end() ? std::string() : variant_it->second;
        std::string name = uid.empty() ? std::string() : label(uid, variant);
        if (!read.basis.empty()) name = coefficient_name(uid.substr(0, uid.find('.')), read.basis);
        if (const std::string units = uid.empty() ? std::string() : units_label(uid, variant); !units.empty()) {
            name += ", " + units;
        }
        // A value with an s.u. is rounded by it, as a file writes it, and the s.u. by the uncertainty rule, never by
        // the value's own format.
        std::string value_cell = number_of(uid, value, 13, variant);
        std::string su_cell = number_of(uid, su, su_width, variant);
        if (!uid.empty() && std::isfinite(su) && su > 0.0 && std::isfinite(value)) {
            const FileText fitted = fitted_text(uid, value, su, rule);
            const auto [value_text, su_text] = table_value_su(value, fitted.value, fitted.su, false);
            value_cell = padded_left(value_text, 13);
            su_cell = padded_left(su_text, su_width);
        } else if (!in_decimal_range(value)) {
            value_cell = padded_left(table_number(value, {}, false), 13);
        }
        if (undetermined(input)) {
            su_cell = padded_left(std::string(kUndefinedSu), su_width);
            any_undefined = true;
            if (std::ranges::find(*input.undetermined, path) != input.undetermined->end()) {
                UndeterminedParameter& one = ranked.emplace_back();
                if (project != nullptr && terms.empty()) terms = placed_terms(*project);
                const auto parameter = parameters.find(path);
                const auto term = parameter == parameters.end() ? terms.end() : terms.find(parameter->second);
                if (term != terms.end()) {
                    one.term = term->second;
                } else {
                    const std::size_t dot = read.uid.find('.');
                    one.term = {path, read.uid.substr(0, dot), dot == std::string::npos ? std::string() : read.uid.substr(dot + 1),
                                !read.basis.empty() ? read.basis : read.uid.empty() ? path : label(read.uid, {}), read.row, read.block, path.starts_with("experiment"), {}, {}};
                }
                one.by_rank = true;
                one.dataset = input.dataset;
                one.without_data = std::ranges::find(*input.without_data, path) != input.without_data->end();
                // A point moved since is another place, of which the fit said nothing.
                if (one.without_data && one.term.position) {
                    const auto at = outcome.background_positions.find(path);
                    one.without_data = at != outcome.background_positions.end() && at->second == *one.term.position;
                }
                one.kept_value = input.start && *input.start == value;
            }
        }
        name_width = std::max(name_width, shown_width(name) + 1);
        path_width = std::max(path_width, shown_width(input.shown) + 1);
        std::string reasons;
        const crysta::DictionaryItem* item = uid.empty() ? nullptr : crysta::find_dictionary_item(uid);
        if (item != nullptr && !item->near_zero && std::isfinite(su) && su > 0.0 && std::fabs(su) > std::fabs(value)) {
            reasons = su_poor_text();
        }
        if (const auto parameter = parameters.find(path); parameter != parameters.end()) {
            if (const auto mark = marks.find(parameter->second); mark != marks.end() && !mark->second.partner.empty()) {
                reasons += (reasons.empty() ? "" : "; ") + su_correlated_text(mark->second);
            }
        }
        if (!reasons.empty()) flagged.push_back(std::string(input.shown).append(": ").append(reasons));
        std::string line = !input.start              ? padded_left("", 13)
                           : in_decimal_range(start) ? number_of(uid, start, 13, variant)
                                                     : padded_left(table_number(start, {}, false), 13);
        line.append(value_cell).append(su_cell).append(reasons.empty() ? "   " : " ! ");
        if (input.start) line.append(format_change(value, start));
        rows.push_back({name, input.shown, line});
    }
    out << "  ";
    append_padded(out, "name", name_width);
    append_padded(out, "parameter", path_width);
    out << std::setw(13) << "start" << std::setw(13) << "value" << std::setw(su_width) << "s.u." << "   change\n";
    for (const Row& row : rows) {
        out << "  ";
        append_padded(out, row.name, name_width);
        append_padded(out, row.path, path_width);
        out << row.rest << '\n';
    }
    out << '\n';
    for (const auto& [term, meaning] : fitted_columns()) {
        out << "  ";
        append_padded(out, "- " + term, 10);
        out << meaning << '\n';
    }
    if (any_undefined) {
        out << "  - " << kUndefinedSu << ' ' << kUndefinedSuNote;
        const std::vector<std::string> notes = rank_notes(undetermined_names(ranked), outcome.rank_deficiency);
        out << (notes.empty() ? "\n" : "; where the fit's rank shows it:\n");
        for (const std::string& note : notes) out << "      " << note << '\n';
    }
    if (!flagged.empty()) {
        out << "  - !       a poorly determined or strongly correlated parameter:\n";
        for (const std::string& line : flagged) out << "      " << line << '\n';
    }
    return out.str();
}

const std::vector<std::pair<std::string, std::string>>& fitted_columns() {
    static const std::vector<std::pair<std::string, std::string>> columns{
        {"start", "the value before the fit"},
        {"value", "the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest"},
        {"s.u.", "its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix"},
        {"change", "how far the fit moved it, in % of the start: \xE2\x86\x91 up, \xE2\x86\x93 down"},
    };
    return columns;
}

std::string metric_variant(const Project& project) {
    const bool single_crystal =
        !project.experiments.empty() &&
        std::all_of(project.experiments.begin(), project.experiments.end(),
                    [](const auto& experiment) { return experiment->reflections.has_value(); });
    return single_crystal ? token(SampleFormEnum::SINGLE_CRYSTAL) : std::string();
}

std::string progress_report(const IterationRecord& record) {
    // The machine streamed record is crysta's artifact — rendered by the shared engine emitter, not
    // by edi presentation — so `edi fit --report machine --stream` and `crysta fit --stream` emit
    // one implementation. `iter`/`rwp`/`reduced_chi_square` are contract; `elapsed_ms` is informational.
    return crysta::format_fit_report(crysta::make_progress_report(to_engine(record)),
                                     crysta::VerbosityEnum::Compact);
}

}  // namespace edi
