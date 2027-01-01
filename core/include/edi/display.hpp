// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "crysta/uncertainty.hpp"

// What a surface shows for a `.edi` item: its label, units, description and `.edi` name, a selector's
// option names, a category's title and icon, and a number rounded for display. Everything comes from
// crysta's dictionary; no surface keeps a label table or a rounding of its own. Engine-free like the
// rest of edi's public surface (ADR-0003); display.cpp calls crysta.
//
// An item is named by its uid, `category.name` (`cell.length_a`, `experiment_type.beam_mode`). A
// `variant` is the token of the value an item's label or rounding depends on: an atom site's ADP type
// for the ADP items, `doublet` for the first wavelength of an X-ray doublet.

namespace edi {

class Project;
struct Parameter;
struct ParameterSpec;
struct ExperimentBase;
struct Structure;

/// One value of a selector: the token the file holds, the name shown, a description.
struct DisplayOption {
    std::string token;
    std::string label;
    std::string description;
};

/// The uid of a parameter kind, `category.name`.
std::string uid_of(const ParameterSpec& spec);

/// Whether the dictionary has an item with this uid.
bool has_item(std::string_view uid);
/// Whether the dictionary has a category of this id.
bool has_category(std::string_view id);
/// The dictionary's type of item `uid`: `float`, `int`, `bool`, `string` or `enum`; empty for an item it does not
/// hold.
std::string item_dtype(std::string_view uid);

/// The short label every surface shows for item `uid`. Each of these throws std::invalid_argument
/// for a uid the dictionary does not hold.
std::string label(std::string_view uid, std::string_view variant = {});
/// The label and the description the screens and the report show: the dictionary's, except where an item's meaning in
/// edi differs from its entry (an experiment's χ²), and with the order of a Bessel integral below the line (j₀).
std::string shown_label(std::string_view uid, std::string_view variant = {});
std::string shown_description(std::string_view uid);
/// The item's units as shown ("Å", "deg"), empty when it has none. A size or strain coefficient's depend on which it is,
/// so its `variant` is its basis label (`S400`, `D_perp`).
std::string units_label(std::string_view uid, std::string_view variant = {});
/// The size or strain coefficient a results column holds, by the column's name alone, so that a column of a model the
/// project no longer has can be named with its unit too. `[experiment.]category.structure.basis.value`.
struct CoefficientColumn {
    std::string category, structure, basis;
};
std::optional<CoefficientColumn> coefficient_column(std::string_view column);
/// The item's one-line description.
std::string description(std::string_view uid);
/// The `.edi` name the file holds, e.g. `_atom_site.wyckoff_letter`.
std::string edi_name(std::string_view uid);
/// The tooltip of a label: the label and the `.edi` item it names, `WP: _atom_site.wyckoff_letter`.
std::string tooltip(std::string_view uid, std::string_view variant = {});

/// A selector's values in dictionary order.
std::vector<DisplayOption> options(std::string_view uid);
/// The name shown for one value of a selector. Throws std::invalid_argument for a token that is
/// not one of its values.
std::string option_label(std::string_view uid, std::string_view token);
/// The same as the screens show it: the approximations of a magnetic form factor in words, each with its sum.
std::string shown_option_label(std::string_view uid, std::string_view token);
/// Every token `_fit_result.stopping_rule` takes with the words for it, the one source of the Report page, the written
/// reports and the Fit result; the words for one of them, or the token itself for one not listed.
const std::vector<DisplayOption>& stopping_rules();
std::string stopping_rule_text(std::string_view rule);
/// The tooltip of a selector: its `.edi` name and the current token, `_peak_profile.function cwl_gaussian`.
std::string option_tooltip(std::string_view uid, std::string_view token);

/// A category's group title: a loop's title for its rows, else its title. Empty for an id the
/// dictionary does not hold.
std::string category_label(std::string_view id);
/// Whether a category's title carries its row count ("Measured data (N)").
bool category_counts_rows(std::string_view id);
/// A category's Font Awesome icon name; empty for an id the dictionary does not hold.
std::string category_icon(std::string_view id);
/// A category's description.
std::string category_description(std::string_view id);
/// What a category holds, the first sentence of its description, as a group title's tooltip says it (no `.edi` name).
std::string category_tooltip(std::string_view id);
/// Where a category sorts by crysta's dictionary, as it sets the files' order: its order number, then its place in the
/// dictionary for equal numbers. A category the dictionary does not hold comes last.
std::pair<int, std::size_t> category_order(std::string_view id);
/// Whether the program or a data file supplies a category rather than the user: its dictionary mark is output, or it
/// holds the intensities a Le Bail or Pawley fit extracts or a record only the program or an import writes.
bool category_is_output(std::string_view id);
/// Whether a category is such an input in crysta's dictionary that only a fit, the program or an import writes.
bool category_is_recorded(std::string_view id);
/// Whether the program writes an item of an input category (the project's times and location), so no user edits
/// it: `_metadata.created`, for example.
bool item_is_set_by_program(std::string_view tag);
/// The input categories of an experiment the user may not edit now, shown as its outputs are: its type once it holds
/// measured data, powder, single crystal or a scan's (the owner, 2026-10-27).
std::vector<std::string> fixed_categories(const ExperimentBase& experiment);
/// A block's `.edi` text with only its input categories, as the Text tab's Editable shows it; `fixed` names input
/// categories shown with the outputs instead (fixed_categories).
std::string input_categories_text(const std::string& text, const std::vector<std::string>& fixed = {});
/// An edit of input_categories_text(full, fixed) with the output and fixed categories of `full` after it, so an apply
/// keeps the measured data, the results and the fixed categories the edit did not show.
std::string with_output_categories(const std::string& edited, const std::string& full,
                                   const std::vector<std::string>& fixed = {});
/// One category as a block's text holds it, for a group the app makes from the dictionary: its item names and its
/// values as written (quotes removed), a row per loop row, or one row for single items.
struct TextCategory {
    bool loop = false;
    std::vector<std::string> names;
    std::vector<std::vector<std::string>> rows;
};
/// The categories a block's text holds, by id, in the text's order.
std::vector<std::string> text_category_ids(const std::string& text);
TextCategory text_category(const std::string& text, std::string_view id);
/// The text with one value of a category replaced, spelled as the writer spells a value.
std::string with_text_value(const std::string& text, std::string_view id, std::size_t row, std::string_view name,
                            const std::string& value);

/// What a surface shows for a parameter: a value the space group fixes as its exact fraction, a value
/// with a nonzero s.u. as `value(su)` by the project's rule (`iucr_19` or `iucr_99`), any other by its
/// dictionary format. Throws std::invalid_argument for a parameter without a spec.
/// `exact`, when a save writes the value with every digit (shown_spelling): the value and s.u. as the file spells them.
std::string display_text(const Parameter& parameter, const std::string& su_rule,
                         std::string_view variant = {}, bool exact = false);
/// The same with the s.u. `su` in place of the parameter's own, as for a value fixed after its fit (table_uncertainty).
std::string display_text(const Parameter& parameter, const crysta::Uncertainty& su, const std::string& su_rule,
                         std::string_view variant = {}, bool exact = false);
/// A value of a numeric item without an s.u., by the item's dictionary format.
std::string display_text(std::string_view uid, double value, std::string_view variant = {});
/// The same value as a display shows it, by the app's one rule for numbers: a decimal when 0.001 <= |x| < 1000, else
/// three significant digits, by table_number's choice of form ("4680", "8.4×10⁻⁶"; "4.68e3", "8.40e-6" without `display`). Only
/// a statistic and a percentage keep the zeros at their end.
std::string shown_text(std::string_view uid, double value, std::string_view variant = {}, bool display = true);
// The number that text writes: the value, or a hundred times it where the item is shown in percent (0.1432 as 14.32).
double shown_number(std::string_view uid, double value, std::string_view variant = {});
/// A stored value as an editor starts from it: the fewest digits, 15 to 17, that read back the same number.
std::string edit_text(double value);
/// What every surface shows for an agreement factor the data leave undefined, as over no merged group (ADR-0095).
inline constexpr std::string_view kNoValue = "—";
/// A statistic of item `uid` as a summary line shows it: the number by its dictionary format with the item's units
/// ("1.23 %"), or kNoValue when it has no finite value.
std::string statistic_text(std::string_view uid, std::optional<double> value, std::string_view variant = {});
/// A single crystal's reflection as its chart's hover reads it (edi ADR-0049): its Miller indices, the measured value
/// with its s.u. by `su_rule` (alone, by its format, without one) and the calculated value by its format, each named by
/// its dictionary label, in F² (`squared`) or F. A value that is not finite is left out.
std::vector<std::string> reflection_hover_lines(int h, int k, int l, double meas, double su, double calc, bool squared,
                                                const std::string& su_rule);
/// One unit of the last digit a parameter shows: a slider's step.
double display_step(const Parameter& parameter, std::string_view variant = {});
/// The same for a value of a numeric item.
double display_step(std::string_view uid, double value, std::string_view variant = {});
/// The Analysis slider's limits: value ± half_width, widened outward to whole multiples of one unit of the half
/// width's leading digit, or of `step` when that is larger, so both limit boxes read round numbers. They never leave
/// the parameter's admissible range [`lower`, `upper`]: a side cut at a limit gives its width to the other side, and the
/// span is at least one unit (a B iso of 0 with limits 0 and 10 slides from 0 up, never below 0).
std::pair<double, double> slider_limits(double value, double half_width, double step,
                                        double lower = -std::numeric_limits<double>::infinity(),
                                        double upper = std::numeric_limits<double>::infinity());

/// A parameter's value and s.u. as the project file and the Text tab spell them under `su_rule`.
struct FileText {
    std::string value;  ///< the file's value without its bracket, e.g. "3.89087"
    std::string su;     ///< the bracket as a decimal, e.g. "0.00013"; empty without one, "0" for an engaged zero
};

/// What an input field, the slider and the Analysis table show for a parameter (edi ADR-0051): the
/// value exactly as a save writes it, the s.u. apart, so a field reads as the Text tab does. Throws
/// std::invalid_argument for a parameter without a spec.
FileText file_text(const Parameter& parameter, const std::string& su_rule, bool exact = false);
/// The same for a value of item `uid` without an s.u. (a setting, a range limit, a table cell): the value as a save
/// writes it, with all its digits when `exact`. Throws std::invalid_argument for a uid the dictionary does not
/// hold.
std::string file_text(std::string_view uid, double value, bool exact = false);

/// A fitted value and its s.u. as a table shows them apart: the value rounded by its s.u. under `su_rule`, the s.u.
/// as a decimal (`3.89087` and `0.00013`), as file_text spells a free parameter.
FileText fitted_text(std::string_view uid, double value, double su, const std::string& su_rule);

/// What the report and the app's table spell for a parameter shown with the s.u. `su`, 0 for none: the file's text, but
/// for an independent value fixed after its fit, which the file writes without an s.u., the value and the s.u. of that
/// fit. A value symmetry ties to another keeps an empty s.u.
FileText table_spelling(const Parameter& parameter, double su, const std::string& su_rule);

/// The variant each parameter of `project` reads by: an atom site's ADP type for its isotropic ADP and for its
/// tensor's components, and `doublet` for the first wavelength while an X-ray doublet's second line has a positive
/// intensity ratio, and a size or strain coefficient's basis label. A parameter without one is absent. The app, the report, the CLI and Python all take labels,
/// units and rounding by it.
std::unordered_map<const Parameter*, std::string> parameter_variants(const Project& project);
/// The same for one structure, in a project or not.
std::unordered_map<const Parameter*, std::string> parameter_variants(const Structure& structure);
/// The same for one experiment, in a project or not.
std::unordered_map<const Parameter*, std::string> parameter_variants(const ExperimentBase& experiment);

/// What a save of a project writes exactly (crysta's save_spelling): every value, or the cell of each named structure
/// and each named value, which rounded would not load or not calculate. A field shows the value as the save writes it.
struct SaveSpelling {
    bool all_exact = false;
    std::vector<std::string> exact_cells;   ///< structure names
    std::vector<std::string> exact_values;  ///< unique names of parameters
};
SaveSpelling save_spelling(const Project& project);
/// Widget spelling validates the inputs' round trip only. Never reconstructs a calculated pattern;
/// Save/Text/export keep save_spelling's full output-preservation validation.
SaveSpelling input_spelling(const Project& project);
/// Which values an input field and Python show with every digit: those the project's files hold so, while its numbers
/// are the ones last read or saved; otherwise those input_spelling names, asked once for the same numbers. The save's
/// own answer can hold more, as it also calculates; it is known once the project is saved. Owner thread.
SaveSpelling shown_spelling(const Project& project);
/// The same with input_spelling's answer already made, on a copy with the same numbers.
SaveSpelling shown_spelling(const Project& project, const SaveSpelling& asked);
/// Notes which values of `project`, just read from its files or saved to them, those files hold with every digit: the
/// ones longer than their s.u. gives them. Notes nothing for files whose s.u. are not rounded as a save rounds them:
/// what they hold says nothing of the next save.
void note_written_digits(const Project& project);
/// Whether `spelling` writes `parameter` of `project` exactly.
bool written_exactly(const SaveSpelling& spelling, const Project& project, const Parameter& parameter);
/// Every parameter of `project` that `spelling` writes exactly, from one walk: for a caller that asks for many.
std::unordered_set<const Parameter*> exact_parameters(const SaveSpelling& spelling, const Project& project);

/// A number with `decimals` decimals, as `fixed N` shows one: for a table column that keeps one number of decimals
/// for every row, chosen from its values.
std::string fixed_text(double value, int decimals);

/// A value whose s.u. the data could not determine, so no s.u. rounds it: seven significant digits, which keep what the
/// data do fix readable, such as the sum of two parameters they cannot tell apart.
std::string undetermined_text(double value);

/// A number inside a sentence or a suggested constraint: at most six significant digits, no zeros at the end.
std::string sentence_text(double value);

/// The exact fraction a value the space group fixes shows as (`1/3`), or nullopt.
std::optional<std::string> exact_fraction(double value);

}  // namespace edi
