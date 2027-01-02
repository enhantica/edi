// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The loader's entry points to crysta through adapter.cpp (ADR-0003), including identity rules (ADR-0016).
// Private to core/src.

namespace crysta {
struct KeptDeclaration;
struct ParentSpaceGroup;
}

namespace edi {
struct BraggPdExperiment;
struct ExperimentBase;
struct LinkedStructure;
struct Structure;
class Project;
}  // namespace edi

namespace edi::detail {

inline constexpr char kModeFamiliesKey[] = "_edi_structure.mode_families";
inline constexpr char kModeReferenceKey[] = "_edi_structure.mode_reference";
inline constexpr std::array kMomentTargetUncertainties{
    "_atom_site_moment.crystalaxis_x_uncertainty",
    "_atom_site_moment.crystalaxis_y_uncertainty",
    "_atom_site_moment.crystalaxis_z_uncertainty"};

// Remove fit relations that name coordinates replaced by a mode conversion.
void discard_mode_relations(Structure& structure, const std::string& family,
                            bool remove_magnetic_rows = false);
void discard_mode_starts(Structure& structure, const std::string& family);
std::vector<std::string> changed_mode_bases(const Structure& before, const Structure& after);
void reconcile_text_magnetic_moments(Structure& structure);
struct ModeFamilyRead {
    bool consumed_reference = false;
    std::vector<std::string> rebased;
    std::vector<std::string> activated;
};
std::vector<std::string> infer_mode_families(const Structure& structure);
void suspend_text_mode_families(Structure& incoming, const Structure& live, const Structure& saved,
                               const std::vector<std::string>& listed);
ModeFamilyRead restore_mode_families(Structure& structure, const std::vector<std::string>& listed);


// Whether a lone token is crysta's unknown or inapplicable marker (`?`, `.`) and not a literal; throws
// std::invalid_argument for text that is no token on its own.
bool is_kept_marker(const std::string& lexeme);
using FixedPeakProfile = std::map<std::string, double, std::less<>>;
FixedPeakProfile parse_fixed_peak_profile(std::string_view token);
std::string format_fixed_peak_profile(const FixedPeakProfile& profile);

// The `_iso_` declarations a magnetic text holds, kept as crysta reads them (edi ADR-0078); throws
// std::invalid_argument for a loop that mixes them with other names.
std::vector<crysta::KeptDeclaration> kept_iso_declarations_of(const std::string& text);
// Why the BNS transform a type IV file gives as an item does not agree with its row in the loop; empty when it does.
std::string bns_declarations_differ(const MagneticDescription& magnetic, const std::string& item);

// The sample microstructure's file names, crysta's (ADR-0129): the per-phase category, the loop and shape-loop
// prefixes, its structure-id column, the coefficient categories, and the category a phase term is listed under.
const std::string& microstructure_category();
const std::string& microstructure_loop();
const std::string& microstructure_shape_loop();
const std::string& microstructure_structure_id_tag();
const std::string& size_coefficient_category();
const std::string& strain_coefficient_category();
const std::string& size_coefficient_loop();
const std::string& strain_coefficient_loop();
std::string microstructure_category_of(const std::string& term);

std::size_t magnetic_coefficients_used(const std::string& approximation);
// Validates the embedded Crystal document and its agreement with the outer parent declaration.
void check_magnetic_parent_record(const crysta::ParentSpaceGroup& reference);
// Whether the file gives a name, number or setting for the parent space group.
bool declares_magnetic_parent(const crysta::ParentSpaceGroup& parent);
// Throws std::invalid_argument when the declared parent names no single space group setting.
void require_magnetic_parent_group(const crysta::ParentSpaceGroup& parent);

// The category a loop column's identity names, or nullptr when `tag` is not an identity column.
const char* identity_category(const std::string& tag);

// Refuses (std::invalid_argument) an identity value no writer can re-emit (crysta's domain).
void require_representable_id(const std::string& value, const std::string& category,
                              const std::string& where);

// The alias a constraint sets and the aliases its right-hand side references, read by crysta's own
// grammar; std::invalid_argument when the text is no constraint (the loader keeps such a rule for repair).
std::vector<std::string> constraint_names(const std::string& expression);
// The right-hand side `text` of a constraint at the values of its aliases, as a calculation evaluates it.
double constraint_value(const std::string& text, const std::map<std::string, double>& values);

// Crysta's physical domains, so edi's readers admit exactly what the engine's calculation
// admits — the refusal text, or empty when admissible.
std::string cell_domain_message(double a, double b, double c, double alpha_deg, double beta_deg,
                                double gamma_deg);
std::string wavelength_domain_message(double wavelength);

// One special reflection's additions to the bank's TOF terms, and the name a refusal gives the row.
struct TofSpecialTerms {
    double sigma_0 = 0.0;
    double gamma_0 = 0.0;
    double offset = 0.0;
    std::string name;
};

// Crysta's reader checks of a TOF bank and its special rows: the calibration for every profile, and
// the Ikeda-Carpenter domain over its 14 profile slots. The refusal text, or empty when admissible.
std::string tof_calibration_load_message(double zero, double dtt1, double dtt2, bool grid_known, double tof_min,
                                         double tof_max, const std::vector<TofSpecialTerms>& specials);
std::string ikeda_carpenter_load_message(const std::array<double, 14>& peak, double twotheta_bank, double zero,
                                         double dtt1, double dtt2, bool grid_known, double tof_min, double tof_max,
                                         const std::vector<TofSpecialTerms>& specials);
// The same over one experiment's own values, for a grid from `tof_min` to `tof_max`: what a reader refuses it for, or
// empty.
std::string tof_domain_problem(const BraggPdExperiment& experiment, bool grid_known, double tof_min, double tof_max);

// The current `.edi` name `tag` reads as by crysta's dictionary: an older `.edi` spelling's, and with `every_name` (a
// structure or experiment block) any name an item lists, `.edi` or CIF, in either notation; else `tag` itself.
std::string current_edi_name(const std::string& tag, bool every_name);

// Whether crysta's dictionary lists the item `tag` names, in any of its names, or `tag` is the `id` of a table it lists.
bool is_dictionary_name(const std::string& tag);

// Dictionary checks for the instrument reader. Instrument item tags must be canonical .edi names.
bool is_numeric_dictionary_name(const std::string& tag);
bool is_single_row_dictionary_name(const std::string& tag);
bool is_instrument_dictionary_tag(std::string_view tag);

std::optional<double> fullprof_number(std::string_view token);
std::optional<int> fullprof_integer(std::string_view token);
const char* resolution_table_problem(const ExperimentBase& experiment);
std::vector<double> cwl_pseudo_voigt_fcj_peak(const std::vector<double>& two_theta, double centre,
                                            double fwhm, double eta, double s_over_l, double d_over_l);

// Versioned `.edi` spellings and fit references share the native loader's migration table.
int experiment_schema_version(std::string_view token);
int current_experiment_schema_version();  // the one written, but for a surface roughness
int newest_experiment_schema_version();   // the newest one read
bool experiment_schema_is_newer(std::string_view token);  // newer than the newest one read
// Whether a file of this version holds its size and strain numbers in the units of before (ADR-0129).
bool holds_older_units(std::string_view version);
// How such a file's number becomes the present one: a coefficient's, by its loop or category and its basis label,
// and a reflection's strain. A number whose unit stayed comes back as it is.
using NumberChange = std::function<double(double)>;
NumberChange coefficient_unit_change(std::string_view category, std::string_view label);
// A coefficient's text of such a file as the exact product, every digit kept, in the spelling the present file has.
std::string coefficient_text_in_present_unit(std::string_view category, std::string_view label, const std::string& given);
// The same for a program that takes a coefficient in those scaled units (FullProf's SZ, GSAS-II's microstrain): the
// present number of one scaled unit, and a present number as the scaled one.
double coefficient_unit(std::string_view category, std::string_view label);
double scaled_coefficient(std::string_view category, std::string_view label, double present);
NumberChange reflection_strain_unit_change();
// A coefficient as a constraint of an older analysis file names it, and the constraint rewritten so that it sets the
// same physical value in the present units; nullopt where the text already does. `coefficient` gives nothing for a
// name that is another parameter's.
struct CoefficientName {
    std::string category, label;
};
std::optional<std::string> constraint_in_present_units(
    const std::string& text, const std::function<std::optional<CoefficientName>(const std::string&)>& coefficient);
bool has_legacy_experiment_widths(std::string_view version);
struct ProjectItemSpelling {
    std::string name;
    bool retired = false;
};
ProjectItemSpelling project_item_spelling(const std::string& tag, int version, bool every_name);
std::string project_item_value(std::string_view tag, std::string_view value, int version);
std::vector<std::pair<std::string, std::string>> legacy_isotropic_terms(int version);
// `<experiment>.microstructure.<entry>.<term>`, the phase row `entry`'s copy of a microstructure term.
std::string microstructure_term_name(const std::string& experiment, const std::string& entry, const std::string& term);
using LegacyWidthTerms = std::map<std::string, std::vector<std::pair<std::string, std::string>>>;
const LinkedStructure& legacy_width_owner(const ExperimentBase& experiment);
// The TCH X and Y before experiment schema 5 and the isotropic term each reads as in every phase (old, new), in
// crysta::kLegacyTchTerms' order.
std::array<std::pair<std::string, std::string>, 2> legacy_tch_terms();
// crysta::microstructure::moves_legacy_tch_widths: whether an older file's TCH X and Y move to the phases.
bool moves_legacy_tch_widths(std::string_view stated_width_model);
// crysta::legacy_isotropic_conflict: why an older experiment's isotropic terms cannot move into its phases.
std::optional<std::string> legacy_isotropic_conflict(const std::function<bool(const std::string&)>& in_loop);
// ADR-0129, after the analysis is read: an older experiment's term, now every linked phase's copy, is one shared group
// across its phases (crysta::plan_legacy_isotropic). Throws ValidationError when a follower-only JvD lead cannot keep
// a Lorentzian term's older fit.
void group_legacy_isotropic(Project& project, const LegacyWidthTerms& legacy);
std::map<std::string, std::string> legacy_isotropic_names(const Project& project, const LegacyWidthTerms& legacy,
                                                        bool slot_ids);
std::string current_parameter_reference(const std::map<std::string, std::string>& legacy,
                                        const std::map<std::string, int>& versions, const std::string& name);
std::string project_constraint_expression(const std::string& expression,
                                          const std::function<std::string(const std::string&)>& resolve);
std::string saved_result_profile(std::string_view value);

// Why `value` cannot be the `_structure_view` item `item` by crysta's dictionary (its tokens, a flag, a number in the
// range the view draws), or empty when it can.
std::string structure_view_refusal(const std::string& item, const std::string& value);

// Whether `item` is one of crysta's `_structure_view` items; another program's (diffraction-lib's `show_labels`) is not.
bool is_structure_view_item(const std::string& item);

// One propagation vector row read as crysta admits it (its exact value, its denominator bound); throws
// std::invalid_argument naming why not.
void check_propagation_vector(const std::string& text, const std::string& id);

// Replaces `file`, inside the folder `root`, with `text`, whole or not at all, by crysta's writer (its
// output::replace_file); throws std::invalid_argument when it cannot write.
void replace_file(const std::string& root, const std::string& file, const std::string& text);

// The scan folder `data_dir`, declared in a project at `from`, as a project at `to` writes it (crysta's
// relink_sequential_data_dir).
std::string relinked_scan_folder(const std::string& from, const std::string& data_dir, const std::string& to);

// crysta's rule for the uncertainties a project's own pattern is written with, applied in place;
// what it changed, or nothing.
std::string judge_written_uncertainties(const std::vector<double>& intensity,
                                        std::vector<double>& uncertainty);

// The one-row category (`_peak`, `_cell`) whose item `tag` names by crysta's dictionary, by any of its names; empty for
// an item of a loop category or a name no item lists. Such an item written as a loop column is refused.
std::string one_row_category(const std::string& tag);

// The site types whose own names include `tag`, an ADP name that spells its item for those types only
// (`_atom_site_U_iso_or_equiv`: Uiso and Uani); empty for a name every type shares.
std::vector<std::string> name_variants(const std::string& tag);

// Whether `tags`, the names a structure or experiment text spells as edi's reader reads them, are
// a CIF's by crysta's rule: they name items and none is `.edi`-only.
bool is_cif_names(const std::vector<std::string>& tags);

// A CIF text read by crysta as one structure, or one experiment, and written back as the `.edi`
// text a save would write; what crysta reports goes to `notes`. Throws std::invalid_argument when
// crysta refuses the text and std::runtime_error when it breaks the CIF grammar, the message led
// by `where`.
std::string cif_to_edi(const std::string& text, bool experiment, const std::string& where,
                       std::vector<std::string>& notes);

// A project's structure files by crysta's rule, sorted: each `.edi` and `.cif` in `folder`, the
// suffix in any case; a `.cif` beside a `.edi` of the same name goes to `hidden` instead.
std::vector<std::string> project_structure_files(const std::string& folder,
                                                 std::vector<std::string>* hidden = nullptr);
// A project's experiment files by the same rule.
std::vector<std::string> project_experiment_files(const std::string& folder);

}  // namespace edi::detail

namespace edi::detail {

// Whether `tag` is one of the project record's five retired `_metadata` tags (ADR-0054).
bool is_retired_metadata_tag(const std::string& tag);

// The retired tags a project record carries (tag and value as written), converted onto the
// project's experiments by crysta's one conversion: an item an experiment declares stands, one it
// leaves out takes the converted value. Returns one warning per retired tag; throws
// std::invalid_argument naming a tag or value crysta refuses.
std::vector<std::string> apply_legacy_metadata(
    const std::vector<std::pair<std::string, std::string>>& record, Project& project);

// ADR-0036 §7: the report's settings, checked by crysta's rules; each throws std::invalid_argument naming the item.
// `_report.<item>` with its decoded value, stated into `project`; an item the category does not have is refused.
void read_report_item(std::string_view item, const std::string& value, Project& project);
// `_correlation_chart.threshold`, `_pattern_chart.x_axis` and a `_report_file.format`, checked.
double read_correlation_threshold(const std::string& value);
// A single crystal's `_reflns.threshold_sigma`/`_refine_ls.threshold_sigma` (`tag`) and `_reflns.threshold_basis`,
// checked by crysta's rules (edi ADR-0050).
double read_threshold_sigma(const std::string& value, const char* tag);
// The engine-owned calculation-only reflection limit and retired descent vocabulary.
const char* single_crystal_resolution_key();
double read_single_crystal_resolution(const std::string& value);
bool is_retired_descent(const std::string& value);
std::string read_threshold_basis(const std::string& value);
// A single crystal's `_reflns.merge` (refused on time of flight unless none), `_reflns.absences` and
// `_excluded_region.axis`, checked by crysta's rules; each returns the value as written.
std::string read_reflns_merge(const std::string& value, bool time_of_flight);
std::string read_reflns_absences(const std::string& value);
std::string read_region_axis(const std::string& value);
std::string read_pattern_x_axis(const std::string& value);
// The Evolution chart's `_evolution_chart.error_bars` (`true`/`false`) and `_evolution_chart.range` (`values` or
// `values_su`), checked.
bool read_evolution_error_bars(const std::string& value);
std::string read_evolution_range(const std::string& value);
std::string read_report_file_format(const std::string& value);

}  // namespace edi::detail
