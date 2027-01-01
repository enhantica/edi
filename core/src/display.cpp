// SPDX-License-Identifier: BSD-3-Clause
#include "edi/display.hpp"

// crysta's SDK carries the dictionary from this pin on; drop the guard when the pin moves.
#if __has_include("crysta/dictionary_items.hpp")

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "cif_lexer.hpp"
#include "crysta/dictionary_items.hpp"
#include "crysta/identity.hpp"
#include "crysta/microstructure_units.hpp"
#include "crysta/su_format.hpp"
#include "edi/categories.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/parameter_spec.hpp"
#include "edi/report.hpp"
#include "edi/su_text.hpp"
#include "number_token.hpp"

namespace edi {

namespace {

const crysta::DictionaryItem& item(std::string_view uid) {
    const crysta::DictionaryItem* found = crysta::find_dictionary_item(uid);
    if (found == nullptr) {
        throw std::invalid_argument("crysta's dictionary has no item '" + std::string(uid) + "'");
    }
    return *found;
}

crysta::SuRule rule_of(const std::string& rule) {
    const std::optional<crysta::SuRule> found = crysta::su_rule_from_name(rule);
    if (!found.has_value()) {
        throw std::invalid_argument("_su_format.rule is '" + rule + "', expected iucr_19 or iucr_99");
    }
    return *found;
}

const ParameterSpec& spec_of(const Parameter& parameter) {
    if (parameter.spec == nullptr) {
        throw std::invalid_argument("a parameter without a spec has no dictionary item");
    }
    return *parameter.spec;
}

crysta::Dependence dependence_of(Dependence dependence) {
    switch (dependence) {
        case Dependence::SymmetryFixed:
            return crysta::Dependence::SymmetryFixed;
        case Dependence::SymmetryTied:
            return crysta::Dependence::SymmetryTied;
        case Dependence::Constrained:
            return crysta::Dependence::Constrained;
        case Dependence::Independent:
            break;
    }
    return crysta::Dependence::Independent;
}

crysta::DisplayFormat format_of(const crysta::DictionaryItem& found, std::string_view variant) {
    const std::optional<crysta::DisplayFormat> format = found.format_for(variant);
    if (!format.has_value()) {
        throw std::invalid_argument("dictionary item '" + found.uid + "' has no display format");
    }
    return *format;
}

}  // namespace

std::string uid_of(const ParameterSpec& spec) { return std::string(spec.category) + "." + spec.name; }

bool has_item(std::string_view uid) { return crysta::find_dictionary_item(uid) != nullptr; }

std::string item_dtype(std::string_view uid) {
    const crysta::DictionaryItem* found = crysta::find_dictionary_item(uid);
    return found != nullptr ? found->dtype : std::string();
}

// The dictionary's name with the order of a Bessel integral below the line: j0 is j₀.
static std::string with_index(std::string name) {
    for (std::size_t at = name.find('j'); at != std::string::npos; at = name.find('j', at + 1)) {
        const auto letter = [&](std::size_t i) { return i < name.size() && std::isalnum(static_cast<unsigned char>(name[i])) != 0; };
        if ((at > 0 && letter(at - 1)) || at + 1 >= name.size() || name[at + 1] < '0' || name[at + 1] > '9' || letter(at + 2)) {
            continue;
        }
        name.replace(at + 1, 1, std::string("\xE2\x82") + static_cast<char>(0x80 + (name[at + 1] - '0')));
    }
    return name;
}

std::string label(std::string_view uid, std::string_view variant) { return item(uid).display_name_for(variant); }

// An experiment's agreement row holds its χ², the weighted sum of squared residuals, not the χ² per degree of freedom
// its dictionary entry names.
std::string shown_label(std::string_view uid, std::string_view variant) {
    return uid == "fit_result_bank.chi_square" ? std::string("χ²") : with_index(label(uid, variant));
}

std::string shown_description(std::string_view uid) {
    return uid == "fit_result_bank.chi_square" ? std::string("The experiment's χ², the weighted sum of its squared residuals.") : description(uid);
}

std::string units_label(std::string_view uid, std::string_view variant) {
    if (!variant.empty() && uid == "microstructure_size_coefficient.value") {
        return std::string(crysta::microstructure::size_coefficient_units(variant));
    }
    if (!variant.empty() && uid == "microstructure_strain_coefficient.value") {
        return std::string(crysta::microstructure::strain_coefficient_units(variant));
    }
    return item(uid).display_units_for(variant);
}

std::optional<CoefficientColumn> coefficient_column(std::string_view column) {
    for (const std::string_view category : {microstructure::kSizeCoefficientCategory, microstructure::kStrainCoefficientCategory}) {
        const std::size_t at = column.find(category);
        if (at == std::string_view::npos || (at > 0 && column[at - 1] != '.')) continue;
        const std::string_view row = column.substr(at + category.size());  // .<structure>.<basis>.value
        const std::size_t name = row.rfind('.');
        const std::size_t basis = name == 0 || name == std::string_view::npos ? std::string_view::npos : row.rfind('.', name - 1);
        if (basis == 0 || basis == std::string_view::npos || row.front() != '.' || row.substr(name) != ".value") continue;
        return CoefficientColumn{std::string(category), std::string(row.substr(1, basis - 1)),
                                 std::string(row.substr(basis + 1, name - basis - 1))};
    }
    return std::nullopt;
}

std::string description(std::string_view uid) { return item(uid).description; }

std::string edi_name(std::string_view uid) { return item(uid).edi_tag; }

std::string tooltip(std::string_view uid, std::string_view variant) {
    const crysta::DictionaryItem& found = item(uid);
    return found.display_name_for(variant) + ": " + found.edi_tag;
}

std::vector<DisplayOption> options(std::string_view uid) {
    std::vector<DisplayOption> out;
    for (const crysta::DictionaryOption& option : item(uid).options) {
        out.push_back({option.token, option_label(uid, option.token), option.description});
    }
    return out;
}

// The form factors of a magnetic ion in words, each with its sum.
static std::string form_factor_label(std::string_view token) {
    return token == "j0"       ? "Spin only: ⟨j₀⟩"
           : token == "dipole" ? "Dipole: ⟨j₀⟩ + C₂⟨j₂⟩"
                               : "Extended: ⟨j₀⟩ + C₂⟨j₂⟩ + C₄⟨j₄⟩ + C₆⟨j₆⟩";
}

std::string option_label(std::string_view uid, std::string_view token) {
    const crysta::DictionaryItem& found = item(uid);
    const crysta::DictionaryOption* option = found.option(token);
    if (option == nullptr) {
        throw std::invalid_argument("'" + std::string(token) + "' is not a value of " + found.edi_tag);
    }
    return option->display_name;
}

std::string shown_option_label(std::string_view uid, std::string_view token) {
    const std::string name = option_label(uid, token);
    return uid == "magnetic_form_factor.approximation" ? form_factor_label(token) : with_index(name);
}

std::string stopping_rule_text(std::string_view rule) {
    for (const DisplayOption& known : stopping_rules()) {
        if (known.token == rule) return known.label;
    }
    return std::string(rule);
}

const std::vector<DisplayOption>& stopping_rules() {
    static const std::vector<DisplayOption> rules{
        {"chi_square_change", "χ² change", {}},
        {"shift_su", "Shift/s.u.", {}},
        {"max_iterations", "iteration limit (not converged)", {}},
        {"no_accepted_step", "no step lowered χ² (not converged)", {}},
        {"cancelled", "cancelled", {}},
        {"negative_surface_roughness", "negative surface roughness factor (not successful)", {}},
        {"polish_resumes", "the final polish kept lowering χ² (not converged)", {}},
        {"best_state", "Le Bail cycles raised χ², lowest state kept (not converged)", {}},
        {"rounding_floor", "χ² at rounding level", {}},
        {"stationary", "stationary point", {}},
        {"parameter_tolerance", "parameter step below tolerance", {}},
    };
    return rules;
}

std::string option_tooltip(std::string_view uid, std::string_view token) {
    return item(uid).edi_tag + " " + std::string(token);
}

std::string category_label(std::string_view id) {
    const crysta::DictionaryCategory* found = crysta::find_dictionary_category(id);
    if (found == nullptr) {
        return {};
    }
    return found->loop ? found->loop_title : found->title;
}

bool category_counts_rows(std::string_view id) {
    const crysta::DictionaryCategory* found = crysta::find_dictionary_category(id);
    return found != nullptr && found->count_in_title;
}

std::string category_icon(std::string_view id) {
    const crysta::DictionaryCategory* found = crysta::find_dictionary_category(id);
    return found != nullptr ? found->icon : std::string();
}

std::string category_description(std::string_view id) {
    const crysta::DictionaryCategory* found = crysta::find_dictionary_category(id);
    return found != nullptr ? found->description : std::string();
}

std::string category_tooltip(std::string_view id) {
    // What the group holds, in one plain sentence: the first sentence of the dictionary's description. The `.edi`
    // name belongs to the Text tab, not to a tooltip.
    const crysta::DictionaryCategory* found = crysta::find_dictionary_category(id);
    if (found == nullptr) {
        return {};
    }
    const std::string& text = found->description;
    const std::size_t end = text.find(". ");
    return end == std::string::npos ? text : text.substr(0, end + 1);
}

bool has_category(std::string_view id) { return crysta::find_dictionary_category(id) != nullptr; }

std::pair<int, std::size_t> category_order(std::string_view id) {
    const crysta::DictionaryCategory* found = crysta::find_dictionary_category(id);
    return found != nullptr ? std::pair{found->order, found->declared}
                            : std::pair{std::numeric_limits<int>::max(), std::numeric_limits<std::size_t>::max()};
}

bool category_is_recorded(std::string_view id) {
    // Inputs to the dictionary, as a calculation or a save needs them, but no user writes them: what a Le Bail or Pawley
    // fit extracts (ADR-0114), and what only the program or an import records (ADR-0118).
    static constexpr std::string_view kRecorded[] = {
        "extracted_intensity", "calculator", "crystal_identity", "edi_crystal_identity", "edi_parent_identity", "instrument_file",
        "instrument_file_item", "instrument_profile_table", "parent_space_group", "project_experiment",
        "space_group_magn_transforms"};
    return std::find(std::begin(kRecorded), std::end(kRecorded), id) != std::end(kRecorded);
}

bool category_is_output(std::string_view id) {
    if (category_is_recorded(id)) return true;
    const crysta::DictionaryCategory* found = crysta::find_dictionary_category(id);
    return found != nullptr && found->output;
}

bool item_is_set_by_program(std::string_view tag) {
    static const std::string_view kSet[] = {"_metadata.created", "_metadata.last_modified", "_metadata.timestamp",
                                            "_metadata.path"};
    return std::find(std::begin(kSet), std::end(kSet), tag) != std::end(kSet);
}

namespace {

// A block's text split as crysta's writer orders it: the lines up to its `data_` line, then each item, loop (its
// keys and rows) or multi-line value, with its category's id and whether that category is an output one.
struct TextUnit {
    bool output = false;
    bool loop = false;
    std::string id;
    std::vector<std::string> lines;
    std::size_t begin = 0, end = 0;  // where its lines stand in the text
};
struct TextUnits {
    std::vector<std::string> head;
    std::vector<TextUnit> units;
};

// The category id of an item line, `_cell.length_a 5` giving `cell`.
std::string category_of(const std::string& line) {
    const auto tag = std::string_view(line).substr(0, line.find_first_of(" \t"));
    const auto* item = crysta::find_dictionary_item_by_edi_name(tag);
    if (item != nullptr) return item->category;
    const std::size_t end = tag.starts_with("_iso_") && tag.find('.') == std::string_view::npos
                                ? tag.rfind('_') : tag.find('.');
    return std::string(tag.substr(1, end == std::string_view::npos ? end : end - 1));
}

// The text's lines, each with its place. A line ends in LF, CRLF or a lone CR, as the project reader takes them.
std::vector<std::pair<std::size_t, std::string>> text_lines(const std::string& text) {
    std::vector<std::pair<std::size_t, std::string>> lines;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find_first_of("\r\n", at), text.size());
        lines.emplace_back(at, text.substr(at, end - at));
        at = end + (text.compare(end, 2, "\r\n") == 0 ? 2 : 1);
    }
    return lines;
}

// `text` from its first character that is no blank.
std::string unindented(const std::string& text) { return text.substr(std::min(text.find_first_not_of(" \t"), text.size())); }

// Whether `text` starts with `word`, given in small letters: CIF's own words stand in either case.
bool starts_with_word(std::string_view text, std::string_view word) {
    return text.size() >= word.size() && std::equal(word.begin(), word.end(), text.begin(), [](char expected, char found) {
        return expected == (found >= 'A' && found <= 'Z' ? static_cast<char>(found - 'A' + 'a') : found);
    });
}
bool opens_loop(const std::string& text) {
    return starts_with_word(text, "loop_") && (text.size() == 5 || text[5] == ' ' || text[5] == '\t');
}

TextUnits text_units(const std::string& text, const std::vector<std::string>& fixed = {}) {
    TextUnits out;
    const auto lines = text_lines(text);
    const auto opens_block = [](const std::string& line) { return starts_with_word(line, "data_"); };
    bool next_block = false;
    bool in_text_field = false;
    // The heading is the first data_ line outside a text field: a line of a description can start so too.
    std::size_t before_body = 0;
    for (std::size_t i = 0; i < lines.size() && before_body == 0; ++i) {
        if (lines[i].second.starts_with(';'))
            in_text_field = !in_text_field;
        else if (!in_text_field && opens_block(lines[i].second))
            before_body = i + 1;
    }
    in_text_field = false;
    bool in_loop_keys = false;
    bool after_blank = false;
    const auto name_loop = [&](const std::string& key) {
        TextUnit& unit = out.units.back();
        if (!unit.id.empty() || !key.starts_with('_')) return;
        unit.id = category_of(key);
        unit.output = category_is_output(unit.id);
    };
    for (const auto& [at, line] : lines) {
        if (before_body > 0) {
            out.head.push_back(line);
            --before_body;
            continue;
        }
        const auto add = [&out, begin = at, &added = line] {
            TextUnit& unit = out.units.back();
            if (unit.lines.empty()) unit.begin = begin;
            unit.lines.push_back(added);
            unit.end = begin + added.size();
        };
        if (in_text_field) {
            add();
            in_text_field = !line.starts_with(';');
            continue;
        }
        const std::string start = unindented(line);
        if (!next_block && !out.head.empty() && opens_block(start)) {
            out.units.push_back({});
            next_block = true;
        }
        if (next_block) {  // its items are not the first block's, so they stay one piece without a category
            add();
            continue;
        }
        if (start.empty()) {
            after_blank = true;
            continue;
        }
        if (opens_loop(start)) {
            out.units.push_back({});
            out.units.back().loop = true;
            name_loop(unindented(start.substr(5)));
            in_loop_keys = true;
        } else if (start.starts_with('_')) {
            // After a blank line a name with a value is an item, and a bare one still the loop's.
            const std::string tag = start.substr(0, start.find_first_of(" \t"));
            const std::string rest = unindented(start.substr(tag.size()));
            in_loop_keys = in_loop_keys && (!after_blank || rest.empty() || rest.starts_with('#'));
            if (in_loop_keys) {
                name_loop(start);
            } else {
                const std::string id = category_of(start);
                out.units.push_back({category_is_output(id) || item_is_set_by_program(tag), false, id, {}, 0, 0});
            }
        } else if (out.units.empty()) {
            out.units.push_back({});
        } else if (!start.starts_with('#')) {
            in_loop_keys = false;
        }
        after_blank = false;
        in_text_field = line.starts_with(';');
        add();
    }
    for (TextUnit& unit : out.units) {
        unit.output = unit.output || std::find(fixed.begin(), fixed.end(), unit.id) != fixed.end();
    }
    return out;
}

// A unit after `previous` as a save writes it: one category's items one after another, one blank line between
// categories and around each loop (the owner, 2026-10-27).
void append_unit(std::string& out, const TextUnit* previous, const TextUnit& unit) {
    const bool together = previous != nullptr && !unit.loop && !previous->lines.empty() && !previous->loop &&
                          previous->id == unit.id && !unit.id.empty();
    if (!out.empty() && !together && !out.ends_with("\n\n")) {
        out += '\n';
    }
    for (const std::string& line : unit.lines) {
        out.append(line).push_back('\n');
    }
}

// The units of one kind.
void append_units(std::string& out, const TextUnits& split, bool output) {
    const TextUnit* previous = nullptr;
    for (const TextUnit& unit : split.units) {
        if (unit.output != output) {
            continue;
        }
        append_unit(out, previous, unit);
        previous = &unit;
    }
}

// Where the quoted text that opens at `at` closes: at the same quote with white space or the end after it.
std::size_t closing_quote(const std::string& text, std::size_t at) {
    std::size_t end = text.find(text[at], at + 1);
    while (end != std::string::npos && end + 1 < text.size() &&
           std::string_view(" \t\r\n").find(text[end + 1]) == std::string_view::npos) {
        end = text.find(text[at], end + 1);
    }
    return end;
}

// The names of an item or a loop and its values, a loop's row after row, as the project reader takes them: comments
// left out, and a text field one value. The tokens stand in `written`, the unit after a heading of `heading` characters.
struct UnitValues {
    std::string written;
    std::size_t heading = 0;
    std::vector<cif_lexer::Token> names, values;
};
UnitValues unit_values(const std::string& text, const TextUnit& unit) {
    // The heading decides what `[`, `{` and three quotes open. A block cut from a file of several has lost it, and only
    // a file with the CIF 2.0 one holds a list.
    const std::size_t end = cif_lexer::cif2_heading_end(text);
    for (const std::string& heading : {end == std::string::npos ? std::string() : text.substr(0, end), std::string("#\\#CIF_2.0\n")}) {
        UnitValues out{heading + text.substr(unit.begin, unit.end - unit.begin), heading.size(), {}, {}};
        try {
            std::vector<cif_lexer::Token> tokens = cif_lexer::tokenize(out.written, {});
            for (std::size_t k = unit.loop ? 1 : 0; k < tokens.size(); ++k) {
                const bool bare = !tokens[k].quoted && !tokens[k].compound;
                const bool name = bare && tokens[k].text.starts_with('_');
                // What follows the values on their line is another item's.
                if ((name && !out.values.empty()) || (bare && opens_loop(tokens[k].text))) break;
                (name ? out.names : out.values).push_back(std::move(tokens[k]));
            }
            // Of any other number of values it is not known which is whose, so none is shown and none is changed.
            const std::size_t width = out.names.size();
            const bool whole = unit.loop ? width > 0 && out.values.size() % width == 0 : width == 1 && out.values.size() <= 1;
            return whole ? out : UnitValues{};
        } catch (const IoError&) {
            continue;
        }
    }
    return {};  // not CIF: the reader refuses this text and says why
}

// An item's name in its category, `_cell.length_a` giving `length_a`.
std::string name_of(const cif_lexer::Token& tag) { return tag.text.substr(tag.text.find('.') + 1); }

bool is_text_field(const cif_lexer::Token& value, const std::string& written) {
    return value.quoted && written[value.offset] == ';';
}

// A value as an editor shows it: a list as written, any other without its quotes.
std::string shown_value(const cif_lexer::Token& value, const std::string& written) {
    return value.compound ? written.substr(value.offset, value.end - value.offset) : value.text;
}

// A text field, as crysta writes a long description: a line break inside a paragraph is a space, an empty line a
// paragraph break.
std::string paragraphs(const std::string& field) {
    std::string value;
    std::size_t breaks = 0;
    std::istringstream in(field);
    for (std::string piece; std::getline(in, piece);) {
        if (piece.empty()) {
            breaks += value.empty() ? 0U : 1U;
            continue;
        }
        if (!value.empty()) value += breaks > 0 ? std::string(breaks, '\n') : std::string(" ");
        breaks = 0;
        value += piece;
    }
    return value;
}

// `value` spelled so that it reads back as the same text, in a file with the CIF 2.0 heading and in one without. crysta
// says which text needs quotes. A bare `?` or `.` stands for no value, as the file shows it, and a list (`was` is the
// spelling it replaces) stays one.
std::string written_value(const std::string& value, const std::string& was) {
    if (value == "?" || value == "." || (value.starts_with('[') && was.starts_with('['))) return value;
    // CIF 2.0 opens a table with `{`, which crysta's rule leaves bare.
    if (value.find_first_of("'\"") == std::string::npos && !value.starts_with('{') &&
        crysta::is_representable_id(value) && crysta::bare_is_legal(value)) {
        return value;
    }
    const bool holds_double = value.find('"') != std::string::npos;
    for (const char quote : {holds_double ? '\'' : '"', holds_double ? '"' : '\''}) {
        const std::string spelled = quote + value + quote;
        // Three quotes at the start open a longer string in CIF 2.0.
        const bool longer = spelled.starts_with(std::string(3, quote));
        if (!longer && closing_quote(spelled, 0) == spelled.size() - 1) return spelled;
    }
    return "\n;" + value + "\n;";  // a text field
}

}  // namespace

std::vector<std::string> text_category_ids(const std::string& text) {
    std::vector<std::string> ids;
    for (const TextUnit& unit : text_units(text).units) {
        if (!unit.id.empty() && std::find(ids.begin(), ids.end(), unit.id) == ids.end()) {
            ids.push_back(unit.id);
        }
    }
    return ids;
}

TextCategory text_category(const std::string& text, std::string_view id) {
    TextCategory out;
    for (const TextUnit& unit : text_units(text).units) {
        if (unit.id != id || unit.lines.empty()) {
            continue;
        }
        const UnitValues read = unit_values(text, unit);
        const std::string& written = read.written;
        const std::size_t width = read.names.size();
        for (const cif_lexer::Token& name : read.names) out.names.push_back(name_of(name));
        if (unit.loop) {
            out.loop = true;
            for (std::size_t k = 0; k < read.values.size(); k += width) {
                std::vector<std::string>& row = out.rows.emplace_back();
                for (std::size_t n = 0; n < width; ++n) row.push_back(shown_value(read.values[k + n], written));
            }
            continue;
        }
        if (width == 0) continue;
        if (out.rows.empty()) {
            out.rows.emplace_back();
        }
        const bool given = !read.values.empty();
        const bool field = given && is_text_field(read.values.front(), written);
        out.rows.front().push_back(!given  ? std::string()
                                   : field ? paragraphs(read.values.front().text)
                                           : shown_value(read.values.front(), written));
    }
    return out;
}

std::string with_text_value(const std::string& text, std::string_view id, std::size_t row, std::string_view name,
                            const std::string& value) {
    for (const TextUnit& unit : text_units(text).units) {
        if (unit.id != id || unit.lines.empty()) {
            continue;
        }
        const UnitValues read = unit_values(text, unit);
        const std::string& written = read.written;
        const std::size_t width = read.names.size();
        const auto found = std::ranges::find(read.names, name, name_of);
        const auto column = static_cast<std::size_t>(found - read.names.begin());
        if (column == width || (unit.loop && row >= read.values.size() / width)) {
            continue;
        }
        // Only the value's own characters change; the comments, the other values and the layout are the user's.
        const std::size_t place = unit.loop ? row * width + column : 0;
        const bool given = place < read.values.size();
        std::size_t begin = given ? read.values[place].offset : found->end;
        const std::size_t end = given ? read.values[place].end : found->end;
        std::string spelled = written_value(value, written.substr(begin, end - begin));
        if (spelled.starts_with('\n')) {  // a text field, which starts its line
            while (written[begin - 1] == ' ' || written[begin - 1] == '\t') --begin;
            if (written[begin - 1] == '\n') spelled.erase(0, 1);
        } else if (!unit.loop && (!given || is_text_field(read.values[place], written)) &&
                   written.find_first_not_of(" \t\r\n", found->end) >= begin) {  // on the item's line
            begin = found->end;
            spelled.insert(0, 1, ' ');
        }
        return text.substr(0, unit.begin + begin - read.heading) + spelled + text.substr(unit.begin + end - read.heading);
    }
    return text;
}

std::vector<std::string> fixed_categories(const ExperimentBase& experiment) {
    return experiment.calculation_only ? std::vector<std::string>{} : std::vector<std::string>{"experiment_type"};
}

std::string input_categories_text(const std::string& text, const std::vector<std::string>& fixed) {
    const TextUnits split = text_units(text, fixed);
    std::string out;
    for (const std::string& line : split.head) {
        out.append(line).push_back('\n');
    }
    append_units(out, split, false);
    return out;
}

std::string with_output_categories(const std::string& edited, const std::string& full,
                                   const std::vector<std::string>& fixed) {
    std::string out = edited;
    if (!out.empty() && !out.ends_with('\n')) {
        out.push_back('\n');
    }
    append_units(out, text_units(full, fixed), true);
    return out;
}

std::string display_text(const Parameter& parameter, const std::string& su_rule, std::string_view variant, bool exact) {
    return display_text(parameter, parameter.uncertainty.get(), su_rule, variant, exact);
}

std::string display_text(const Parameter& parameter, const crysta::Uncertainty& su, const std::string& su_rule,
                         std::string_view variant, bool exact) {
    const crysta::DictionaryItem& found = item(uid_of(spec_of(parameter)));
    // A size or strain coefficient as its file spells it: 6.52e-9(84).
    const crysta::FileNumbers numbers(found.uid == "microstructure_size_coefficient.value" ||
                                      found.uid == "microstructure_strain_coefficient.value");
    if (exact && su.is_known() && *su != 0.0) return crysta::exact_value_iucr_su(parameter.value, *su, rule_of(su_rule));
    return crysta::display_text(parameter.value, su.number(),
                                parameter.dependence == Dependence::SymmetryFixed, found, rule_of(su_rule),
                                variant);
}

std::string display_text(std::string_view uid, double value, std::string_view variant) {
    const crysta::DictionaryItem& found = item(uid);
    return crysta::format_display(value, format_of(found, variant));
}

std::string edit_text(double value) {
    // The fewest digits that read back the same: 17 of them would write 0.1 as 0.10000000000000001.
    std::string text;
    for (int digits = std::numeric_limits<double>::digits10; digits <= std::numeric_limits<double>::max_digits10; ++digits) {
        text = crysta::format_display(value, {crysta::DisplayFormat::Kind::Significant, digits});
        std::istringstream input(text);
        input.imbue(std::locale::classic());
        double read = 0.0;
        if (input >> read && read == value) break;
    }
    return text;
}

namespace {
// Whether an item is a statistic, whose fixed decimals stay as they are: "6.70 %" beside "6.72 %".
bool is_statistic(std::string_view uid) {
    return uid.starts_with("fit_result") || uid.starts_with("fit_parameter_correlation") || uid.starts_with("correlation_chart");
}

std::string number_text(std::string_view uid, double value, std::string_view variant, bool display, bool statistic) {
    const crysta::DisplayFormat format = format_of(item(uid), variant);
    const std::string text = crysta::format_display(value, format);
    return table_number(shown_number(uid, value, variant), text, display,
                        statistic || format.kind == crysta::DisplayFormat::Kind::Percent);
}
}  // namespace

std::string shown_text(std::string_view uid, double value, std::string_view variant, bool display) {
    return number_text(uid, value, variant, display, is_statistic(uid));
}

double shown_number(std::string_view uid, double value, std::string_view variant) {
    if (format_of(item(uid), variant).kind != crysta::DisplayFormat::Kind::Percent) return value;
    // To the digits a ratio is known to: 100 times 0.143217 is 14.321700000000002.
    const std::string text = crysta::format_display(
        100.0 * value, {crysta::DisplayFormat::Kind::Significant, std::numeric_limits<double>::digits10});
    double percent = 0.0;
    return detail::read_number(text, percent) == detail::NumberToken::ok ? percent : 100.0 * value;
}

std::vector<std::string> reflection_hover_lines(int h, int k, int l, double meas, double su, double calc, bool squared,
                                                const std::string& su_rule) {
    const char* const measured = squared ? "refln.intensity_meas" : "refln.f_meas";
    const char* const calculated = squared ? "refln.intensity_calc" : "refln.f_calc";
    std::vector<std::string> lines{std::to_string(h) + " " + std::to_string(k) + " " + std::to_string(l)};
    if (std::isfinite(meas) && std::isfinite(su) && su > 0.0) {
        const SuText text = su_text(meas, su, su_rule);
        lines.push_back(label(measured) + ": " + text.value + " \xC2\xB1 " + text.su);
    } else if (std::isfinite(meas)) {
        lines.push_back(label(measured) + ": " + display_text(measured, meas));
    }
    if (std::isfinite(calc)) {
        lines.push_back(label(calculated) + ": " + display_text(calculated, calc));
    }
    return lines;
}

double display_step(const Parameter& parameter, std::string_view variant) {
    return display_step(uid_of(spec_of(parameter)), parameter.value, variant);
}

double display_step(std::string_view uid, double value, std::string_view variant) {
    const crysta::DictionaryItem& found = item(uid);
    return crysta::display_step(value, format_of(found, variant));
}

std::string statistic_text(std::string_view uid, std::optional<double> value, std::string_view variant) {
    if (!value || !std::isfinite(*value)) return std::string(kNoValue);
    const std::string units = units_label(uid, variant);
    const std::string number = number_text(uid, *value, variant, true, true);
    return units.empty() ? number : number + " " + units;
}

std::pair<double, double> slider_limits(double value, double half_width, double step, double lower, double upper) {
    double unit = std::pow(10.0, std::floor(std::log10(half_width)));
    if (step > unit) unit = step;
    // Whole units are counted against a power of ten, so 379 hundredths prints as 3.79 rather than 3.7900000000000005.
    const int exponent = static_cast<int>(std::lround(std::log10(unit)));
    const double scale = std::pow(10.0, std::abs(exponent));
    const auto at = [&](double units) { return exponent < 0 ? units / scale : units * scale; };
    const auto count = [&](double x) { return exponent < 0 ? x * scale : x / scale; };
    // A limit already on a whole unit stays there despite rounding in the division.
    constexpr double kSlack = 1e-9;
    const auto down = [&](double x) { return at(std::floor(count(x) + kSlack)); };
    const auto up = [&](double x) { return at(std::ceil(count(x) - kSlack)); };
    const double width = std::max(2.0 * half_width, unit);
    // A value outside its range (kept as loaded) slides from the nearer limit.
    const double centre = std::clamp(value, lower, upper);
    double from = down(centre - half_width);
    double to = up(centre + half_width);
    if (from < lower) {
        from = lower;
        to = std::max(to, up(lower + width));
    }
    if (to > upper) {
        to = upper;
        from = std::min(from, down(upper - width));
    }
    return {std::max(from, lower), std::min(to, upper)};
}

FileText file_text(const Parameter& parameter, const std::string& su_rule, bool exact) {
    const crysta::DictionaryItem& found = item(uid_of(spec_of(parameter)));
    const crysta::WrittenText text =
        crysta::written_text(parameter.value, parameter.uncertainty.get(), parameter.free.get(),
                             dependence_of(parameter.dependence), found, rule_of(su_rule), exact, parameter.given);
    return {text.value, text.su};
}

FileText fitted_text(std::string_view uid, double value, double su, const std::string& su_rule) {
    const crysta::WrittenText text =
        crysta::written_text(value, su, true, crysta::Dependence::Independent, item(uid), rule_of(su_rule));
    return {text.value, text.su};
}

FileText table_spelling(const Parameter& parameter, double su, const std::string& su_rule) {
    FileText text = file_text(parameter, su_rule);
    if (text.su.empty() && su != 0.0 && std::isfinite(su) && !parameter.free.get() &&
        parameter.dependence == Dependence::Independent)
        text = fitted_text(uid_of(*parameter.spec), parameter.value.get(), su, su_rule);
    return text;
}

std::unordered_map<const Parameter*, std::string> parameter_variants(const Structure& structure) {
    std::unordered_map<const Parameter*, std::string> variants;
    for (const auto& site : structure.atom_sites) {
        variants.emplace(&site->adp_iso, site->adp_type.value());
        for (const auto& tensor : structure.atom_site_aniso) {
            if (tensor->id.value() == site->id.value()) {
                for (const Parameter* component : tensor->parameters()) {
                    variants.emplace(component, site->adp_type.value());
                }
            }
        }
    }
    return variants;
}

std::unordered_map<const Parameter*, std::string> parameter_variants(const ExperimentBase& experiment) {
    std::unordered_map<const Parameter*, std::string> variants;
    const InstrumentBase& instrument = experiment.instrument;
    if (experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY &&
        instrument.setup_wavelength && instrument.setup_wavelength_2_to_1_ratio &&
        instrument.setup_wavelength_2_to_1_ratio->value.get() > 0.0) {
        variants.emplace(&*instrument.setup_wavelength, "doublet");
    }
    // A phase's isotropic size and strain terms are in the beam's units (degrees, or microseconds per a power of d).
    const char* beam = experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT ? "time-of-flight"
                                                                                        : "constant wavelength";
    for (const auto& row : experiment.sample_broadening) {
        for (const Parameter* term :
             {&row->broad_gauss_size, &row->broad_gauss_strain, &row->broad_lorentz_size, &row->broad_lorentz_strain}) {
            variants.emplace(term, beam);
        }
    }
    for (const auto& row : experiment.size_coefficients) variants.emplace(&row->value, row->label.value());
    for (const auto& row : experiment.strain_coefficients) variants.emplace(&row->value, row->label.value());
    return variants;
}

std::unordered_map<const Parameter*, std::string> parameter_variants(const Project& project) {
    std::unordered_map<const Parameter*, std::string> variants;
    for (const auto& structure : project.structures) {
        variants.merge(parameter_variants(*structure));
    }
    for (const auto& experiment : project.experiments) {
        variants.merge(parameter_variants(*experiment));
    }
    return variants;
}

bool written_exactly(const SaveSpelling& spelling, const Project& project, const Parameter& parameter) {
    if (spelling.all_exact) {
        return true;
    }
    for (const auto& structure : project.structures) {
        if (std::find(spelling.exact_cells.begin(), spelling.exact_cells.end(), structure->name.value()) ==
            spelling.exact_cells.end()) {
            continue;
        }
        for (const Parameter* cell : {&structure->cell.length_a, &structure->cell.length_b, &structure->cell.length_c,
                                      &structure->cell.angle_alpha, &structure->cell.angle_beta,
                                      &structure->cell.angle_gamma}) {
            if (cell == &parameter) {
                return true;
            }
        }
    }
    if (spelling.exact_values.empty()) {
        return false;
    }
    // named_slots hands out pointers; nothing is changed.
    const auto slots = named_slots(const_cast<Project&>(project));
    const auto slot = std::ranges::find(slots, &parameter, &NamedSlot::parameter);
    return slot != slots.end() && std::ranges::find(spelling.exact_values, slot->unique_name) != spelling.exact_values.end();
}

std::unordered_set<const Parameter*> exact_parameters(const SaveSpelling& spelling, const Project& project) {
    std::unordered_set<const Parameter*> exact;
    // named_slots hands out pointers; nothing is changed.
    if (spelling.all_exact || !spelling.exact_values.empty()) {
        const std::unordered_set<std::string> names(spelling.exact_values.begin(), spelling.exact_values.end());
        for (const NamedSlot& slot : named_slots(const_cast<Project&>(project)))
            if (spelling.all_exact || names.contains(slot.unique_name)) exact.insert(slot.parameter);
    }
    for (const auto& structure : project.structures) {
        if (std::ranges::find(spelling.exact_cells, structure->name.value()) == spelling.exact_cells.end()) continue;
        for (const Parameter* cell : {&structure->cell.length_a, &structure->cell.length_b, &structure->cell.length_c,
                                      &structure->cell.angle_alpha, &structure->cell.angle_beta,
                                      &structure->cell.angle_gamma})
            exact.insert(cell);
    }
    return exact;
}

std::string file_text(std::string_view uid, double value, bool exact) {
    return crysta::written_text(value, crysta::Uncertainty::none(), false, crysta::Dependence::Independent, item(uid),
                                crysta::SuRule::Iucr19, exact)
        .value;
}

std::string sentence_text(double value) {
    char digits[32];
    const auto end = std::to_chars(digits, digits + sizeof(digits), value, std::chars_format::general, 6).ptr;
    return std::string(digits, end);
}

std::string fixed_text(double value, int decimals) {
    return crysta::format_display(value, crysta::DisplayFormat{crysta::DisplayFormat::Kind::Fixed, decimals});
}

std::string undetermined_text(double value) {
    char digits[32];
    const auto end = std::to_chars(digits, digits + sizeof(digits), value, std::chars_format::general, 7).ptr;
    return std::string(digits, end);
}

std::optional<std::string> exact_fraction(double value) { return crysta::exact_fraction(value); }

}  // namespace edi

#endif
