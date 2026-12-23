// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_SELECTORS_HPP
#define EDI_SELECTORS_HPP

// The categories whose type a user selects, the options each offers for an experiment's type, and
// the one write each selection makes. The options are always computed here, never listed by a
// surface, so the app never offers a type the model cannot hold. The Python setters keep their own
// rules unchanged (owner, 2026-09-27); where a rule is shared the function below reproduces it and a
// parity test holds the two equal.

#include <array>
#include <functional>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

#include "edi/model.hpp"

namespace edi {

// The `_scattering_source` items (edi ADR-0014): which exist depends on the radiation probe.
enum class ScatteringSourceItem : std::uint8_t {
    NEUTRON_SCATTERING_LENGTH, XRAY_FORM_FACTOR, XRAY_DISPERSION, NEUTRON_RESONANCE
};
inline constexpr std::array kScatteringSourceItems{
    ScatteringSourceItem::XRAY_FORM_FACTOR, ScatteringSourceItem::XRAY_DISPERSION,
    ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH, ScatteringSourceItem::NEUTRON_RESONANCE};

// The `.edi` tag of a scattering-source item, e.g. "_scattering_source.neutron_scattering_length".
inline std::string scattering_source_tag(ScatteringSourceItem item) {
    switch (item) {
        case ScatteringSourceItem::XRAY_FORM_FACTOR: return "_scattering_source.xray_form_factor";
        case ScatteringSourceItem::XRAY_DISPERSION: return "_scattering_source.xray_dispersion";
        case ScatteringSourceItem::NEUTRON_RESONANCE: return "_scattering_source.neutron_resonance";
        case ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH: break;
    }
    return "_scattering_source.neutron_scattering_length";
}

// The items an experiment of this probe carries, in `.edi` order.
inline std::vector<ScatteringSourceItem> scattering_source_items(RadiationProbeEnum probe) {
    if (probe == RadiationProbeEnum::XRAY) {
        return {ScatteringSourceItem::XRAY_FORM_FACTOR, ScatteringSourceItem::XRAY_DISPERSION};
    }
    return {ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH, ScatteringSourceItem::NEUTRON_RESONANCE};
}

// The experiment's own field for an item.
inline std::optional<std::string>& scattering_source_field(ExperimentBase& experiment, ScatteringSourceItem item) {
    switch (item) {
        case ScatteringSourceItem::XRAY_FORM_FACTOR: return experiment.xray_form_factor;
        case ScatteringSourceItem::XRAY_DISPERSION: return experiment.xray_dispersion;
        case ScatteringSourceItem::NEUTRON_RESONANCE: return experiment.neutron_resonance;
        case ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH: break;
    }
    return experiment.neutron_scattering_length;
}
inline const std::optional<std::string>& scattering_source_field(const ExperimentBase& experiment,
                                                                 ScatteringSourceItem item) {
    return scattering_source_field(const_cast<ExperimentBase&>(experiment), item);
}

// The known values of an item, the default first (ADR-0014).
inline std::vector<std::string> supported_scattering_sources(ScatteringSourceItem item) {
    switch (item) {
        case ScatteringSourceItem::XRAY_FORM_FACTOR: return {"wk1995", "it1992"};
        case ScatteringSourceItem::XRAY_DISPERSION: return {"cromer-liberman", "sasaki1989", "it1992", "none"};
        case ScatteringSourceItem::NEUTRON_RESONANCE: return {"calculated", "none"};
        case ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH: break;
    }
    return {"rauch2003ext", "sears1992"};
}

// Why a value may not be set on an item, as the loader reports it (a schema code and message), or
// nothing when it may. One rule for the loader and select_scattering_source: an item of the other
// probe is refused, then a value outside the item's known set.
struct ScatteringSourceRefusal {
    std::string code;
    std::string message;
};
inline std::optional<ScatteringSourceRefusal> scattering_source_refusal(RadiationProbeEnum probe,
                                                                        ScatteringSourceItem item,
                                                                        const std::string& value) {
    const std::string tag = scattering_source_tag(item);
    const bool resonance = item == ScatteringSourceItem::NEUTRON_RESONANCE;
    const bool neutron_item = resonance || item == ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH;
    if (neutron_item && probe == RadiationProbeEnum::XRAY) {
        return ScatteringSourceRefusal{"neutron-source-on-xray",
                                       tag + " is declared on an X-ray experiment — " +
                                           (resonance ? "neutron resonances are"
                                                      : "the neutron scattering-length source is") +
                                           " neutron only"};
    }
    if (!neutron_item && probe != RadiationProbeEnum::XRAY) {
        return ScatteringSourceRefusal{"xray-source-on-non-xray",
                                       tag + " is declared on a non-X-ray experiment — the scattering-"
                                             "source selectors are X-ray only"};
    }
    const std::vector<std::string> known = supported_scattering_sources(item);
    for (const std::string& token : known) {
        if (token == value) {
            return std::nullopt;
        }
    }
    std::string names;
    for (const std::string& token : known) {
        names += (names.empty() ? "" : " | ") + token;
    }
    return ScatteringSourceRefusal{neutron_item ? "unknown-neutron-source" : "unknown-xray-source",
                                   tag + " '" + value + "' is not a known " + (resonance ? "value" : "source") +
                                       " (" + names + ")"};
}

// The item's value on this experiment: the declared token, or empty when absent (the default,
// the first known value, applies).
std::string scattering_source_value(const ExperimentBase& experiment, ScatteringSourceItem item);

// The atom types whose neutron scattering length depends on the wavelength in this experiment (ADR-0014 rule 6): over
// the enabled structures calculated from their atoms, each type once, whatever the experiment's selector says. Empty
// for an X-ray experiment and for structures that state their own lengths.
std::vector<std::string> resonant_atom_types(const Project& project, const ExperimentBase& experiment);

// The peak profiles an experiment of this beam mode can use: the shipped ones in their `.edi` order,
// then any registered extension for the mode.
std::vector<std::string> supported_peak_profiles(BeamModeEnum mode);
/// Visit the same supported profile catalog without copying its tokens.
void visit_supported_peak_profiles(BeamModeEnum mode, const std::function<void(const std::string&)>& visitor);
// The profile a new experiment of this beam mode gets: the TCH pseudo-Voigt for constant wavelength.
std::string default_peak_profile(BeamModeEnum mode);
// The absorption families of a beam mode, as a file spells them: CW none / cylinder-hewat /
// cylinder-lobanov (the mu_r body), TOF none / cylinder (ABSCOR1). Read from crysta's
// vocabulary table (ADR-0017).
// FIRST capacity contract carried from assistant77ba02de selectors.hpp: the
// unchanged integrated058166 Crysta tokens.cpp AbsorptionType table has CW3 /
// TOF2 entries, longest16 bytes. Its initializer-list6 strings, copied
// Spelling-vector6, result capacity4 and three same() argument temporaries can
// overlap. This bounds logical owning payload, not allocator RSS; the options
// themselves continue to come exclusively from Crysta's vocabulary.
inline constexpr std::size_t absorption_option_count_bound=3, absorption_option_bytes_bound=16;
inline constexpr std::size_t absorption_options_preparation_bytes=
    3*sizeof(std::vector<std::string>)+19*(sizeof(std::string)+absorption_option_bytes_bound);
std::vector<std::string> supported_absorption_families(BeamModeEnum mode);
// The background models edi computes through crysta.
std::vector<std::string> supported_background_types();
// crysta is edi's only minimizer; another declared value warns at load and runs crysta.
std::vector<std::string> supported_minimizer_types();
// The declared fitting modes (model.hpp is_declared_fitting_mode), in `.edi` order.
std::vector<std::string> supported_fitting_modes();
// The fitting modes that apply to a project (model.hpp's definitions; the owner, 2026-10-11): a declared scan's two
// modes and `single`, which fits the shown dataset and makes it the template; `joint` for several experiments;
// else `single`.
std::vector<std::string> applicable_fitting_modes(const Project& project);
// The registered descent flows (model.hpp descent_ids, crysta's registration order).
std::vector<std::string> supported_descents();

// Switch the peak profile: refuses an unknown token and a token of the other beam mode, engages the
// optional fields the new profile declares at the loader's defaults (asymmetry 0, the Berar-Baldinozzi
// limit 180) and drops the ones it does not; fields both profiles share keep their values and free
// flags.
void select_peak_profile(ExperimentBase& experiment, const std::string& token);
// ADR-0129: engages the TCH Z at 0 when `token` is a TCH profile and the block does not hold it yet (tch_z_missing).
void engage_tch_z(PeakBase& peak, const std::string& token);
bool tch_z_missing(const PeakBase& peak, const std::string& token);
// The peak block reshaped to what a constant-wavelength token carries: the slots it keeps stay as
// they are, the ones it adds start at their defaults, the rest are cleared. A TOF token keeps the whole
// family, except Ikeda-Carpenter's kappa, engaged only on that profile, which also fixes beta_1.
// select_peak_profile and the Python `peak_profile.function` setter call it.
void conform_peak_slots(PeakBase& peak, const std::string& token);
// Switch the absorption family within the experiment's beam mode, with the Python
// AbsorptionBase.type setter's vocabulary and messages (a TOF "cylinder-hewat" is its "cylinder"),
// then apply the family contract (apply_absorption_family).
void select_absorption(ExperimentBase& experiment, const std::string& token);
// A single crystal's extinction types and their labels: None and Isotropic Becker-Coppens type I, type II
// and mixed (edi ADR-0049), and the mosaic distributions' (Gaussian, Lorentzian).
std::vector<std::string> extinction_type_labels();
// The same labels as the selector shows them: Becker-Coppens types end in "(analytical)", Larson's in "(empirical)".
// The tokens and the report keep the plain names.
std::vector<std::string> extinction_type_choice_labels();
std::vector<std::string> mosaic_distribution_labels();
// Switch a single crystal's extinction type (apply_extinction_type) or its mosaic distribution, which
// only a type with a mosaic spread carries.
void select_extinction(ExperimentBase& experiment, const std::string& token);
void select_mosaic_distribution(ExperimentBase& experiment, const std::string& token);
// A single crystal's observed threshold (edi ADR-0050), checked by crysta's rules: n finite and not below 0, the
// basis `intensity` or `amplitude`, and the threshold's labels (I, F); empty clears. The fit's cutoff the same way.
std::vector<std::string> reflns_threshold_basis_labels();
void set_reflns_threshold_sigma(ExperimentBase& experiment, std::optional<double> sigma);
void set_reflns_threshold_basis(ExperimentBase& experiment, std::optional<std::string> basis);
void set_refine_ls_threshold_sigma(Project& project, std::optional<double> sigma);
// A single crystal's merge mode and absences setting, checked by crysta's rules (a time-of-flight single crystal
// merges nothing); empty clears. An excluded region's axis: a single crystal's names `d_spacing` or
// `sin_theta_over_lambda`, a powder's is empty. Each returns or stores crysta's spelling.
void set_reflns_merge(ExperimentBase& experiment, std::optional<std::string> mode);
void set_reflns_absences(ExperimentBase& experiment, std::optional<std::string> absences);
std::string check_excluded_region_axis(const ExperimentBase& experiment, const std::string& axis);
// Which measured reflections of a single crystal a fit uses and why: per row its `_refln.include_status` code
// (`o` used, `x` excluded, `-` absent, `<` below the fit's cutoff), the counts, Rint and R-sigma (none when
// undefined) and the absences' mean I/su. None for a powder or a single crystal without measured reflections.
struct ReflectionAdmission {
    std::vector<char> status;
    std::vector<bool> excluded_by_indices;
    // Per row why it is used or not: `used`, `excluded_indices`, `excluded_range`, `absent` or `below_cutoff`.
    std::vector<std::string> reason;
    std::size_t measured = 0;
    std::size_t unique = 0;
    std::size_t used = 0;
    std::size_t excluded = 0;
    std::size_t absent = 0;
    std::optional<double> r_int;
    std::optional<double> r_sigma;
    double absent_mean_i_over_sigma = 0.0;
};
std::optional<ReflectionAdmission> reflection_admission(const Project& project, std::size_t experiment);
// The admission the experiment's recorded fit used: the population held with its fit share in this session, else the
// same as reflection_admission. The report and the Fit page show a fit's counts and used reflections by it.
std::optional<ReflectionAdmission> fitted_reflection_admission(const Project& project, std::size_t experiment);
// The class an h k l of single crystal `experiment` belongs to under its merge mode, as the admission groups and
// excludes by: the indices themselves without merging, one key for all equivalents with a merged mode. Throws when
// the experiment is not in the project or its structure is missing.
std::array<int, 3> reflection_class(const Project& project, std::size_t experiment, const std::array<int, 3>& hkl);
// The factor that brings an experiment's calculation to its data's level, every phase scale multiplied by it and
// the background held (crysta's common scale: a powder's peak height above its baseline, a single crystal's
// least squares); none without one. apply_common_scale first gives a powder without background points one point at
// the measured baseline (never replacing a background, never in automatic mode), then multiplies the enabled phase
// scales by the factor; it reports whether it scaled, whether it started the background, and how well the
// calculated and measured peaks line up (a powder's overlap, 1 when they coincide).
struct CommonScaleOutcome {
    bool applied = false;
    bool background_started = false;
    std::optional<double> overlap;
};
std::optional<double> common_scale_factor(const Project& project, std::size_t experiment);
// With `start_background` (the default) a powder without background points first gets one at the measured baseline;
// a load whose background step is off passes false, so the scale touches nothing but the scales (edi ADR-0126).
CommonScaleOutcome apply_common_scale(Project& project, std::size_t experiment, bool start_background = true);
// A simulated single crystal's resolution limit: above 0 and finite, on a constant-wavelength
// single crystal without measured reflections; empty clears. Its reach is checked when it is calculated.
void set_sin_theta_over_lambda_max(ExperimentBase& experiment, std::optional<double> limit);
// A powder's calculation range as diffraction-lib names it (two_theta_* or time_of_flight_*): its grid's first
// and last points and its step. The bounds are the grid's own, so they read the same before and after a save: a
// maximum between two points reads back as the last point below it. Without a grid they come from the d-spacing
// window 0.5 to 10 angstrom through the instrument, with 1000 points; a measured pattern's range is its own. No
// step for a single point or an uneven grid.
struct PdCalculationRange {
    double min = 0.0;
    double max = 0.0;
    std::optional<double> step;
};
enum class PdRangeValue { Min, Max, Step };
PdCalculationRange pd_calculation_range(const ExperimentBase& experiment);
// One of the three set and the grid built again from it and the other two; refused for measured data.
void set_pd_calculation_range(ExperimentBase& experiment, PdRangeValue which, double value);
// The expression the threshold makes, as CIF writes it (`I>2u(I)`).
std::string reflns_threshold_expression(const ExperimentBase& experiment);
// Switch the background model as diffraction-lib's `_replace_background` does: the new type starts empty, and the
// old type's points or terms and its constants are removed. The constants the new type needs start from the measured
// axis: the polynomial origin at the middle of its range, the Chebyshev domain at its ends (1, and 0..1, without
// data). Refuses a type edi does not compute.
void select_background_type(ExperimentBase& experiment, const std::string& token);
// A new term for a polynomial or Chebyshev background: the lowest order the experiment does not hold, coefficient 0.
// Refused for a line-segment background and when every order the type admits is held.
PolynomialTerm next_background_term(const ExperimentBase& experiment);
// Ids for a line-segment background's points from their positions (the owner, 2026-10-11): each position rounded to
// whole units (2θ 24.873 → `25`), one more decimal only for the points that would share an id, until they differ.
std::vector<std::string> position_point_ids(const ExperimentBase& experiment);
// The background points renamed to `ids`, in their order; each rename carries the aliases and correlations that
// name the point (the rename-propagation rule). Refused, with nothing renamed, when the count differs or two ids are
// equal or empty.
void set_background_point_ids(ExperimentBase& experiment, const std::vector<std::string>& ids);
// Ids for a polynomial's or Chebyshev's terms from their orders (`0`, `1`, ...), which no two terms share.
std::vector<std::string> order_term_ids(const ExperimentBase& experiment);
// The terms renamed to `ids`, in their order, as set_background_point_ids renames the points.
void set_background_term_ids(ExperimentBase& experiment, const std::vector<std::string>& ids);
// A line-segment background's points replaced at once by copies of `points` (an estimate, or undo putting
// back the points it replaced). Refused, with nothing written, on another background type or when two
// points share an id.
void set_background_points(ExperimentBase& experiment, const std::vector<LineSegment>& points);
// A polynomial or Chebyshev background's terms replaced at once by copies of `terms` (an estimate, or undo putting
// back the terms it replaced). Refused, with nothing written, on a line-segment background.
void set_background_terms(ExperimentBase& experiment, const std::vector<PolynomialTerm>& terms);
// A term's order, refused outside 0..background_max_order of the experiment's type or when another term holds it.
void set_background_term_order(ExperimentBase& experiment, PolynomialTerm& term, int order);
// The polynomial background's origin: finite and not zero (crysta's rule).
void set_background_origin(ExperimentBase& experiment, double origin);
// One end of the Chebyshev background's domain (`end`: x_max, else x_min): finite, x_min below x_max.
void set_background_domain(ExperimentBase& experiment, bool end, double value);
// Set one scattering-source item under scattering_source_refusal (the loader's rule and message).
// An empty token clears the item back to its default.
void select_scattering_source(ExperimentBase& experiment, ScatteringSourceItem item,
                              const std::string& token);
// A structure's calculation method (edi ADR-0114): the tokens crysta offers it, Rietveld first; its own token; and
// crysta's reason when it offers Rietveld alone (a link to a single crystal or a total-scattering experiment), else
// empty. When crysta cannot read the project yet, the structure's own token alone, with crysta's refusal as the reason.
struct CalcMethodChoice {
    std::vector<std::string> tokens;
    std::string current;
    std::string reason;
};
CalcMethodChoice calc_method_choice(const Project& project, const Structure& structure);
// What a switch did to the scales: after a switch to Rietveld, the experiments in which an enabled link of the structure,
// with measured data, took crysta's scale start, and those in which it kept its scale because crysta gives none.
struct CalcMethodOutcome {
    std::vector<std::string> scaled;
    std::vector<std::string> unscaled;
};
// Switch the structure's method through crysta's set_calc_method: a token crysta does not offer is refused with its
// reason and nothing changes. The structure's extracted rows follow crysta (cleared in every experiment on a switch to
// Rietveld, freed from Le Bail to Pawley). After a switch to Rietveld every enabled link of the structure, in an
// experiment with measured data, takes crysta's rietveld_scale_start. Atoms, displacements, moments and their free
// flags are never changed.
CalcMethodOutcome select_calc_method(Project& project, Structure& structure, const std::string& token);
// The same through the project that holds the structure (the Python `Structure.calc_method` setter). A structure no
// project holds has no links or rows: it takes any token crysta knows.
CalcMethodOutcome select_calc_method(Structure& structure, const std::string& token);
// After a change of the structure's space group, setting, magnetic group or propagation vectors: its extracted rows in
// every experiment of the project holding it move to their orbit keys under the new symmetry, through crysta's
// rekey (rows that land on one orbit merge). Nothing without a project or rows. It never refuses, so the symmetry
// edit that calls it stays whole: when crysta cannot read the project the rows stay, and its calculation says why.
void rekey_extracted_intensities(Structure& structure);
// ADR-0129: set one token of the microstructure row of `structure` in `experiment` (`item` one
// of size_model, strain_model, axial_form, or "axis" for a Uniaxial's axis written [001] or [1 -1 0]; never an import-set
// ellipsoid_basis), or of its crystallite shape row (shape, shape_axis, for a
// structure whose size model is a shape), creating the row when the structure has none. Refuses, before any change, a token crysta does not know, a structure the experiment does not link, and a
// model, shape or axis the structure's Laue class does not offer, with crysta's reason. Then the coefficient rows are
// made the new models' labels: a label both models have keeps its value, a new one starts at 0, the rest go.
void select_sample_broadening(ExperimentBase& experiment, Structure& structure, const std::string& item,
                              const std::string& token);
// ADR-0129: on reading, a kind's isotropic terms are its Isotropic model. A row declaring none with such a term
// set reads as Isotropic, an anisotropic model beside one refuses, and an older strain row's one-microstrain coefficient
// `mu` becomes the same isotropic terms with its fit freedom (crysta::isotropic_strain_terms), refusing a freedom the
// two terms cannot repeat. Throws std::invalid_argument naming the structure.
void settle_isotropic_models(ExperimentBase& experiment);
// A phase with neither model and no isotropic term set has no row (ADR-0129), as in a saved file.
void drop_unused_microstructure_rows(ExperimentBase& experiment);
// A structure's row in a per-phase loop (sample_broadening, microstructure_shape), matched by its canonical structure
// key; empty when it has none. A loop holds at most one row per structure.
template <class Rows>
auto phase_row(const Rows& rows, const std::string& structure_id) -> std::decay_t<decltype(*rows.begin())> {
    const std::string key = datablock_key(structure_id, "structure");
    for (const auto& row : rows) {
        if (datablock_key(row->structure_id.value(), "structure") == key) return row;
    }
    return nullptr;
}
// A constant-wavelength TCH profile's Lorentzian X tan(theta) and Y / cos(theta) add to every phase's Isotropic Lorentzian
// strain and size terms, so a non-zero or free X or Y adds to each linked phase's term, with its freedom, and is left at
// 0 and fixed. When a phase's model of that kind reads no isotropic term (Stephens strain, a shape), that term stays on the
// instrument, named through `on_kept`, or refused by name (std::invalid_argument) without it; FullProf's platelet/needle
// size model reads the isotropic size and takes Y. With `project`, a
// free term moved into two or more phases is listed as one shared group, as an older file's is. Returns the moved pairs,
// old and new term name (`broad_lorentz_x` and `strain_lorentz`, `broad_lorentz_y` and `size_lorentz`).
std::vector<std::pair<std::string, std::string>> move_tch_lorentz(
    ExperimentBase& experiment, Project* project = nullptr,
    const std::function<void(const std::string&)>& on_kept = {}, bool preserve_fixed_zero = false);
// A Uniaxial's axis [h k l] as every edi entry point admits it (file, FullProf and GSAS-II imports, the app's cell,
// Python): three integers, not all zero, each at most kPreferredOrientationAxisBound in magnitude, kept as written.
// crysta::admit_axis applies the rule. Throws std::invalid_argument naming why.
std::array<int, 3> admit_axis(const std::array<double, 3>& hkl);
// The same axis for `structure`, also kept by every rotation of its Laue class, as equivalent reflections must share a
// width (crysta::admit_structure_axis): the rule a selector and an import apply. Python's per-index setters pass
// through other axes, so they apply admit_axis and leave the class to the calculation.
std::array<int, 3> admit_structure_axis(const Structure& structure, const std::array<double, 3>& hkl);
// Set one token of `row` (`item` as select_sample_broadening's) by the model rules: leaving a kind's Isotropic model is
// refused while its terms are not 0 and fixed, so no term is dropped unseen. The token itself is not checked.
void set_sample_broadening_token(SampleBroadening& row, const std::string& item, const std::string& token);
// Set the shape or shape_axis token of a crystallite shape row. The token itself is not checked.
void set_microstructure_shape_token(MicrostructureShape& row, const std::string& item, const std::string& token);
// The token field of a microstructure row or a shape row an item names; throws std::invalid_argument for another item.
detail::WrittenText SampleBroadening::* sample_broadening_field(const std::string& item);
detail::WrittenText MicrostructureShape::* microstructure_shape_field(const std::string& item);
// The lengths and orientation angles a crystallite shape has in the structure's Laue class, {lengths, angles}: one
// length is length_1, two are length_1 and length_3 (crysta::shape_field_counts). Throws std::invalid_argument for a
// shape the class does not offer.
std::array<int, 2> crystallite_shape_fields(const Structure& structure, const std::string& shape);
// Whether a microstructure_shape field is its own parameter for those counts (crysta::shape_field_independent).
bool crystallite_shape_field_independent(const std::array<int, 2>& counts, const std::string& field);
// After a change of the structure's space group: its coefficient rows in every experiment move to the labels of the
// new Laue class the same way. Like rekey_extracted_intensities it never refuses: a record the new class cannot take
// stays, and crysta's calculation names it.
void rekey_sample_broadening(Structure& structure);
// Why the structure cannot be linked to the experiment as it is (a Le Bail or Pawley structure on a single crystal or a
// total-scattering experiment), crysta's reason; empty when it can.
std::string calc_method_link_refusal(const Project& project, const ExperimentBase& experiment,
                                     const Structure& structure);
// The fitting mode a fit runs: the declared one, else `single` (the Python Analysis.fit dispatch's
// fall-through for an undeclared mode).
inline std::string effective_fitting_mode(const Project& project) {
    return project.fitting_mode.empty() ? std::string("single") : project.fitting_mode;
}
// The fit the mode runs: the mode, except Joint over a declared scan, which fits every pattern of the scan as one
// fit (`parametric`, the scan kind beside `sequential` and `independent`).
inline std::string fit_kind(const Project& project) {
    const std::string mode = effective_fitting_mode(project);
    return mode == "joint" && project.sequential_fit.declared() ? std::string("parametric") : mode;
}
// Whether the project fits a scan: a scan mode with a declared scan. Independent without one fits each experiment
// alone (ADR-0081).
inline bool fits_a_scan(const Project& project) {
    return is_scan_fitting_mode(fit_kind(project)) && project.sequential_fit.declared();
}
// The declared fitting mode, one of supported_fitting_modes() (the Python fitting_mode setter's rule).
void set_fitting_mode(Project& project, const std::string& mode);
// The descent flow: a registered id or empty for the engine default (the Python descent setter's
// rule, over validate_descent).
void set_descent(Project& project, const std::string& id);

}  // namespace edi

#endif  // EDI_SELECTORS_HPP
