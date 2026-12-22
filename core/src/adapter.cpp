// SPDX-License-Identifier: BSD-3-Clause
#include <algorithm>
#include <charconv>
#include <iostream>
#include <atomic>
#include <numbers>
#include <array>
#include <bit>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <locale>
#include <memory>
#include <mutex>
#include <sstream>
#include <limits>
#include <cmath>
#ifndef _WIN32
#include <sys/stat.h>
#endif
#include <deque>
#include <numeric>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <optional>
#include <ranges>
#include <regex>
#include <set>
#include <tuple>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <type_traits>
#include <vector>

#include "edi/ascii_text.hpp"
#include "edi/constants.hpp"
#include "edi/file_families.hpp"
#include "edi/nexus.hpp"
#include "edi/online_fetch.hpp"
#include "edi/online_link.hpp"
#include "edi/background_estimate.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/fit_job.hpp"
#include "edi/calculation.hpp"
#include "edi/display.hpp"
#include "edi/presentation.hpp"
#include "edi/scan.hpp"
#include "edi/scan_demand.hpp"
#include "adapter_test_access.hpp"  // edi::detail conversion seam (core/src only; test-only, not installed)
#include "moment_edit.hpp"
#include "number_token.hpp"
#include "canonical_encoding.hpp"
#include "assistant_project_io.hpp"  // edi-only logic: core/src-private, never installed
#include "fullprof_project_io.hpp"
#include "gsas_records.hpp"
#include "crysta/broadening_bases.hpp"
#include "crysta/normal_system.hpp"
#include "import_symmetry.hpp"
#include "crysta/expression.hpp"
#include "crysta/project_spelling.hpp"
#include "identity_bridge.hpp"  // The loader's reach into crysta's identity rules
#include "crysta/derived_values.hpp"
#include "crysta/magnetic.hpp"
#include "crysta/magnetic_irreps.hpp"
#include "crysta/magnetic_modes.hpp"
#include "crysta/magnetic_subgroups.hpp"
#include "crysta/k_search.hpp"
#include "crysta/magnetic_type_iv.hpp"
#include "crysta/adp.hpp"
#include "crysta/analysis.hpp"
#include "crysta/results_publication.hpp"
#include "crysta/background_estimate.hpp"
#include "crysta/calc_method.hpp"
#include "crysta/constraints.hpp"
#include "crysta/cell_metric.hpp"
#include "crysta/cell_symmetry.hpp"
#include "crysta/cif_import.hpp"
#include "crysta/descent.hpp"
#include "crysta/experiment_builder.hpp"
#include "crysta/fit.hpp"
#include "crysta/fit_quality.hpp"
#include "crysta/fit_report.hpp"
#include "crysta/fittability.hpp"
#include "crysta/fullprof_number.hpp"
#include "crysta/identity.hpp"
#include "crysta/legacy_metadata.hpp"
#include "crysta/model.hpp"
#include "crysta/parameter.hpp"
#include "crysta/reflection_admission.hpp"
#include "crysta/scale_estimate.hpp"
#include "crysta/scan_intensities.hpp"
#include "crysta/partype.hpp"
#include "crysta/microstructure_names.hpp"
#include "crysta/pattern.hpp"
#include "crysta/peak.hpp"
#include "crysta/project_record.hpp"
#include "crysta/recompute.hpp"
#include "crysta/residual.hpp"
#include "crysta/peaks/tof_ikeda_carpenter.hpp"
#include "crysta/resolution_table.hpp"
#if __has_include("crysta/cif_report.hpp")
#include "crysta/cif_report.hpp"
#endif
#if __has_include("crysta/dictionary_items.hpp")
#include "crysta/dictionary_items.hpp"
#endif
#if __has_include("crysta/report_settings.hpp")
#include "crysta/project_output.hpp"
#include "crysta/report_settings.hpp"
#endif
#include "crysta/scattering.hpp"
#include "crysta/single_crystal.hpp"
#include "crysta/structure_geometry.hpp"
#include "crysta/symmetry.hpp"
#include "crysta/sample_broadening.hpp"
#include "crysta/weight_fraction.hpp"
#include "crysta/threading.hpp"
#include "crysta/tokens.hpp"
#include "edi/categories.hpp"
#include "edi/edits.hpp"
#include "edi/fittability.hpp"
#include "edi/bruker_data.hpp"
#include "edi/instrument_data.hpp"
#include "edi/gsas_data.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/online_fetch.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/pattern_export.hpp"
#include "edi/selectors.hpp"
#include "edi/sharing.hpp"
#include "edi/data_load.hpp"
#include "edi/structure_scene.hpp"
#include "edi/symmetry.hpp"
#include "edi/threading.hpp"
#include "edi/validation.hpp"
#include "parameter_paths.hpp"
#include "fit_policy.hpp"

// The crysta adapter (ADR-0003): the ONLY edi translation unit that touches the engine, through its
// public API only. Maps the edi model -> crysta model via the public constructors + the public
// TofJorgensenExperiment builder, then calls the public compute_pattern. No engine physics lives here
// (ADR-0009); crysta owns the forward model. The edi->crysta cell/site/experiment conversions are
// defined in `edi::detail` (declared in adapter_test_access.hpp) so a test can inspect them without
// exposing engine storage order in edi's public API.
//
// The logic that operates on edi VALUE TYPES only — the identity-path grammar and label
// resolution (parameter_paths.cpp), the canonical source encoding (canonical_encoding.cpp), the
// boundary checks, bounds, write-back and one-call data sourcing (fit_policy.cpp) — lives on
// edi's side of the ADR-0003 line, where it is unit-testable without the engine. What remains
// here is exactly what must hold a crysta:: type.

namespace edi {

struct SavedScanNames {
    std::shared_ptr<const crysta::SavedScanNames> native;
};

static_assert(std::string_view(crysta::RowSchema<SampleBroadening>::name) == crysta::microstructure::kLoop);
static_assert(std::string_view(crysta::RowSchema<MicrostructureShape>::name) == crysta::microstructure::kShapeLoop);
static_assert(std::string_view(crysta::RowSchema<SizeCoefficient>::name) == crysta::microstructure::kSizeCoefficientLoop);
static_assert(std::string_view(crysta::RowSchema<StrainCoefficient>::name) == crysta::microstructure::kStrainCoefficientLoop);

namespace microstructure {
constinit const std::string_view kCategory = crysta::microstructure::kCategory;
constinit const std::string_view kShapeCategory = crysta::microstructure::kShapeCategory;
constinit const std::string_view kSizeCoefficientCategory = crysta::microstructure::kSizeCoefficientCategory;
constinit const std::string_view kStrainCoefficientCategory = crysta::microstructure::kStrainCoefficientCategory;
std::string label(std::string_view item) { return crysta::microstructure::label(item); }
}  // namespace microstructure

namespace {

// A start value nobody set (edi ADR-0126) crosses as the item crysta declares unknown and writes as `?`: the
// wavelength of a constant-wavelength experiment, the d-to-TOF conversion of a time-of-flight powder.
static_assert(kStartWavelength == crysta::kUnknownWavelength);
static_assert(kStartDtofLinear == crysta::kUnknownDtofLinear);
std::string unknown_items_of(const ExperimentBase& e) {
    if (e.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH && e.instrument.setup_wavelength &&
        e.instrument.setup_wavelength->placeholder)
        return "_instrument.setup_wavelength";
    if (e.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT &&
        e.experiment_type.effective_sample_form() == SampleFormEnum::POWDER && e.instrument.calib_d_to_tof_linear.placeholder)
        return "_instrument.calib_d_to_tof_linear";
    return {};
}

// A rotational mode amplitude: derived from the displacive modes, so it is shown and saved, never edited or fitted.
bool rotational_row(const std::string& id) { return id.starts_with("rotational."); }

crysta::Parameter param(const Parameter& p, const crysta::ParameterType& type, const char* name) {
    crysta::Parameter built(p.value, type, crysta::ParameterLabel(name), p.free, std::nullopt,
                            p.uncertainty);
    built.set_fit_start(p.start_value, p.start_uncertainty);
    return built;
}

// A displacive, occupancy or strain family kept as `_iso_` text becomes the copy's mode basis. Its reference is what
// the host's values give with the text's amplitudes (follow_mode_amplitudes keeps the two together); the copy's
// values then follow the amplitudes the host's rows hold, so every calculation, fit and save uses them. A family
// whose sites no longer match the structure's stays text, and so is saved unchanged.
// A magnetic family's amplitudes take the host rows' free flags, s.u. and fit starts. Its moments
// follow the live amplitudes in the current cell, including after a strain edit with the same coefficients.
void type_magnetic_amplitudes(const Structure& s, crysta::Structure& built) {
    if (built.mode_amplitudes.empty()) return;
    std::map<std::string, crysta::Parameter> given;
    std::vector<double> values;
    for (const crysta::SymmetryModeAmplitude& row : built.mode_amplitudes) {
        double value = row.value.value();
        for (const auto& item : s.mode_amplitudes) {
            if (item->id.value() != "magnetic." + row.id.value()) continue;
            given.emplace(row.id.value(), param(item->value, crysta::MODE_AMPLITUDE, "value"));
            value = item->value.value.get();
        }
        values.push_back(value);
    }
    if (given.empty()) return;
    const crysta::Structure before = built;
    try {
        crysta::set_mode_amplitudes(built, values);
        crysta::sync_mode_amplitudes(built, given);
        for (crysta::SymmetryModeAmplitude& row : built.mode_amplitudes) {
            const auto found = given.find(row.id.value());
            if (found == given.end()) continue;
            row.value.set_fit_start(found->second.start_value(), found->second.start_uncertainty());
        }
    } catch (const std::invalid_argument&) {
        built = before;  // an amplitude crysta refuses leaves the moments as they are; the calculation reports it
    }
}

void type_distortion_amplitudes(const Structure& s, crysta::Structure& built) {
    if (built.kept_iso.empty()) return;
    const crysta::Structure before = built;
    try {
        crysta::type_kept_distortion_families(built);
        if (built.distortion_amplitudes.empty()) return;
        for (crysta::SymmetryModeAmplitude& row : built.distortion_amplitudes) {
            if (rotational_row(row.id.value())) continue;  // listed, never edited or fitted
            for (const auto& item : s.mode_amplitudes) {
                if (item->id.value() == row.id.value()) {
                    // The host's state on the copy's own parameter, so its dictionary tag stays.
                    row.value.set_value(item->value.value.get());
                    row.value.set_free(item->value.free.get());
                    row.value.set_uncertainty(item->value.uncertainty.get());
                    row.value.set_fit_start(item->value.start_value.get(), item->value.start_uncertainty.get());
                }
            }
        }
        crysta::apply_distortion_modes(built);
    } catch (const std::exception&) {
        // A family the host already holds amplitudes for was admitted, so its refusal is an error to report, not
        // a structure to compute without it. A family read but never admitted stays text and the copy atom-based.
        const bool admitted = std::any_of(s.mode_amplitudes.begin(), s.mode_amplitudes.end(), [](const auto& item) {
            return !item->id.value().starts_with("magnetic.");
        });
        if (admitted) throw;
        built = before;
    }
}

crysta::ParameterState state(const Parameter& p) {
    return {p.value, p.free, p.uncertainty, p.start_value, p.start_uncertainty};
}

// Resolve the model's space group through crysta's resolver — two-path selection: an optional
// coordinate-system code selects the exact (name, code) setting; absent (empty) keeps the name-only
// path (ambiguous names keep crysta's candidate-naming error). Every fail-closed decision —
// mismatch, unknown code, no-code ambiguity — stays in crysta's resolver; edi re-implements none of
// it.
//
// The choice between the two paths is crysta's own rule too (crysta::space_group_from_file,
// which its loader also calls). edi's model spells an undeclared code as the empty string, so
// that is the absent code here.
std::optional<crysta::MagneticSettingTransform> claimed_setting(const MagneticDescription& magnetic);

// The table setting a magnetic structure's operators hold: the named one, or that setting moved by the structure's
// BNS transform when only the moved one holds them (type I at a shifted origin). Its Wyckoff
// representatives move with it, so the letters stay the table's.
crysta::SpaceGroup in_claimed_setting(const Structure& s, crysta::SpaceGroup group) {
    const MagneticDescription& magnetic = s.magnetic;
    if (magnetic.operations.empty() || !crysta::operator_defined_symmetry(magnetic.operations, magnetic.centerings, group))
        return group;
    const std::optional<crysta::MagneticSettingTransform> claimed = claimed_setting(magnetic);
    if (!claimed) return group;
    try {
        crysta::SpaceGroup moved = crysta::space_group_in_setting(group, *claimed);
        moved.declared = group.declared;
        if (!crysta::operator_defined_symmetry(magnetic.operations, magnetic.centerings, moved)) return moved;
    } catch (const std::invalid_argument&) {
    }
    return group;
}

crysta::SpaceGroup resolve_group(const Structure& s) {
    const std::string& code = s.space_group.coord_system_code;
    crysta::SpaceGroup group = crysta::space_group_from_file(
        s.space_group.name_h_m, code.empty() ? std::nullopt : std::optional<std::string>(code));
    // A magnetic structure read without `_space_group` (crysta's decision: symmetry from its
    // operators, nothing written back).
    group.declared = s.magnetic->space_group_declared;
    return in_claimed_setting(s, std::move(group));
}

// Every vocabulary token crosses into crysta through crysta's own converter. edi holds the FILE's
// spelling; crysta's table maps it to the model token and refuses a spelling the experiment's beam
// mode does not admit. No model token is built on this side: copying a file spelling straight into
// crysta's model is how a TOF
// `cylinder` reached the engine unconverted and switched reflection folding off, unseen.
std::string crossed(crysta::TokenField field, const crysta::ExperimentBase& built,
                    const std::string& spelling) {
    return crysta::model_token_from_file(field, built.kind, spelling);
}

// The symmetry-completed six cell values. crysta's own per-setting freedom map
// (crysta::cell_freedom) is the single source of the tie: a dependent parameter takes its
// independent leader's value and a symmetry-fixed angle takes its constant, so a cubic cell written
// as `a` alone computes with b = c = a rather than with the default 1.0 Å — the silent-wrong-answer
// path the crysta 501d49ea bump would otherwise open. This is exactly the tie crysta itself applies
// on its refinement path, sourced from the same map, so the forward and refinement cells cannot
// disagree and edi acquires no crystallographic knowledge of its own (ADR-0009).
std::array<double, 6> completed_cell_values(const Cell& cell, const crysta::CellFreedom& freedom) {
    const Parameter* const raw[6] = {&cell.length_a,     &cell.length_b,    &cell.length_c,
                                     &cell.angle_alpha, &cell.angle_beta, &cell.angle_gamma};
    std::array<double, 6> values{};
    for (std::size_t i = 0; i < 6; ++i) {
        const int leader = freedom.follows[i];
        values[i] = leader == crysta::CellFreedom::kFixed
                        ? freedom.fixed[i]
                        : raw[static_cast<std::size_t>(leader)]->value;
    }
    return values;
}

}  // namespace

namespace {

// The engine cell the boundary contract hands crysta: the user's cell parameters (esd + free flags
// verbatim — a free flag on a dependent parameter stays the user's claim, refused by crysta's own
// free-set builder with its own structured error) with the VALUES symmetry-completed per the map
// above. Sits beside — never inside — detail::to_crysta_cell: that seam is the space-group-free raw
// conversion the adapter probe drives with non-resolvable models, and completion requires a
// resolved setting by definition.
crysta::Cell to_completed_crysta_cell(const Cell& c, const crysta::CellFreedom& freedom) {
    const std::array<double, 6> values = completed_cell_values(c, freedom);
    const Parameter* const raw[6] = {&c.length_a, &c.length_b, &c.length_c, &c.angle_alpha, &c.angle_beta, &c.angle_gamma};
    const char* const names[6] = {"a", "b", "c", "alpha", "beta", "gamma"};
    std::vector<crysta::Parameter> cell_params;
    cell_params.reserve(6);
    for (std::size_t i = 0; i < 6; ++i) {
        Parameter completed = *raw[i];
        completed.value = values[i];
        cell_params.push_back(param(completed, crysta::CELL, names[i]));
    }
    return crysta::Cell(std::move(cell_params));
}

// Full structure for calculate(): needs the space group resolved (crysta MVP1: I 2₁3 only). Kept
// internal — the probe inspects cell + atom sites separately (via edi::detail), so it never needs a
// resolvable space group and can use a non-cubic conversion model. The cell crysta computes with is
// the symmetry-COMPLETED cell (fork 2's contract, above): this is the single edi→engine conversion
// choke point, so every consumer — calculate, fit, fit_joint —
// crosses the boundary with a cell that satisfies the model's own space-group ties.
// One `_structure_view` item of a structure, absent while the view has not set it.
std::optional<std::string> view_item(const Structure& s, const char* name) {
    const std::map<std::string, std::string>& view = s.view;
    const auto found = view.find(name);
    return found != view.end() ? std::optional<std::string>(found->second) : std::nullopt;
}

// Type IV uses the written metric even when the spatial family matches a table setting.
crysta::CellFreedom structure_freedom(const Structure& s, const crysta::SpaceGroup& space_group) {
    if (!s.magnetic->operations.empty()) {
        std::vector<std::string> operations;
        std::vector<std::string> centerings;
        for (const auto& [id, xyz] : s.magnetic->operations) operations.push_back(xyz);
        for (const auto& [id, xyz] : s.magnetic->centerings) centerings.push_back(xyz);
        if (crysta::holds_anti_translation(operations, centerings)) {
            return crysta::metric_cell_freedom(operations, centerings)
                .value_or(crysta::CellFreedom{});
        }
        if (crysta::operator_defined_symmetry(s.magnetic->operations, s.magnetic->centerings,
                                              space_group)) {
            // A verified BNS group in moved axes still has its ties; crysta decides it on a structure.
            return crysta::cell_freedom(crysta::Structure(
                detail::to_crysta_cell(s.cell), space_group, {}, [&s](crysta::Structure& built) {
                    built.magnetic_group = s.magnetic->group;
                    built.magnetic_transforms = s.magnetic->transforms;
                    built.magnetic_operations = s.magnetic->operations;
                    built.magnetic_centerings = s.magnetic->centerings;
                }));
        }
    }
    return crysta::cell_freedom(space_group);
}

crysta::KeptDeclaration saved_mode_families(const Structure& structure) {
    if (structure.mode_families.empty()) return {{detail::kModeFamiliesKey}, {{"."}}, false};
    std::string text = structure.mode_families.front();
    for (std::size_t n = 1; n < structure.mode_families.size(); ++n) {
        text += ' ';
        text += structure.mode_families[n];
    }
    if (structure.mode_families.size() > 1) text = "'" + text + "'";
    return {{detail::kModeFamiliesKey}, {{std::move(text)}}, false};
}

bool distortion_declaration(const crysta::KeptDeclaration& declaration, std::string_view family);
bool magnetic_family_declaration(const crysta::KeptDeclaration& declaration);

void type_magnetic_family(const MagneticDescription& magnetic, crysta::Structure& built) {
    const bool same_cell =
        std::ranges::equal(magnetic.mode_family_cell, built.cell.parameters, std::equal_to{},
                           std::identity{}, &crysta::Parameter::value);
    if (same_cell && !crysta::type_kept_symmetry_mode_family(built)) {
        return;
    }
    if (crysta::type_kept_symmetry_mode_family(built, false) || !same_cell ||
        magnetic.mode_family_matrix.empty() ||
        built.iso_magnetic_mode_matrix.get() == magnetic.mode_family_matrix) {
        return;
    }
    // The import check also compares the file's amplitudes with its moments. An amplitude edit can
    // change that comparison while leaving the basis valid at the same cell.
    const auto realigned = built.iso_magnetic_mode_matrix.get();
    built.iso_magnetic_mode_matrix = magnetic.mode_family_matrix;
    try {
        (void)crysta::check_symmetry_mode_basis(built, {}, false);
    } catch (const std::invalid_argument&) {
        built.iso_magnetic_mode_matrix = realigned;
        return;
    }
    std::map<std::string, crysta::Parameter> state;
    for (const crysta::SymmetryModeAmplitude& row : built.mode_amplitudes) {
        state.emplace(row.id.value(), row.value);
    }
    crysta::sync_mode_amplitudes(built, state);
}

enum class StructureModes { All, Nuclear, None };

std::atomic<std::uint64_t> converted_structures{0};

crysta::Structure converted_structure(const Structure& s, StructureModes modes, bool infer_families) {
    converted_structures.fetch_add(1, std::memory_order_relaxed);
    crysta::SpaceGroup space_group = resolve_group(s);
    const crysta::CellFreedom freedom = structure_freedom(s, space_group);
    // Built in place: a crysta structure never moves.
    return crysta::Structure(to_completed_crysta_cell(s.cell, freedom), std::move(space_group),
                             detail::to_crysta_atom_sites(s.atom_sites),
                             [&s, modes, infer_families](crysta::Structure& built) {
                                 // Crysta proves a texture row's key against this identity
                                 built.name = s.name;
                                 built.fixed_target_uncertainty_companions =
                                     s.fixed_target_uncertainty_companions;
                                 // A calculation of this structure (a fit's quality) reads the declared
                                 // scattering lengths from it, as the fit reads them from select_scattering.
                                 built.scattering_lengths_fm = s.scattering_lengths_fm;
                                 // How the view shows it, saved with it: each item crysta's category has.
                                 using View = crysta::StructureViewCategory;
                                 std::apply(
                                     [&](auto... column) {
                                         std::size_t index = 0;
                                         ((built.*column = view_item(s, View::items[index++])), ...);
                                     },
                                     View::columns);
                                 // The bond cutoffs cross presence-faithfully, so crysta's
                                 // writer saves a declared `_geom` and no other.
                                 built.geom.min_bond_distance_cutoff =
                                     s.geom.min_bond_distance_cutoff.get();
                                 built.geom.bond_distance_inc = s.geom.bond_distance_inc.get();
                                 {
                                     std::map<crysta::ElementPair, crysta::GeomBondRule> rules;
                                     for (const auto& [pair, rule] : s.geom.bond_rules.get()) {
                                         rules.emplace(pair, crysta::GeomBondRule{rule.min_distance,
                                                                                  rule.max_distance, rule.enabled});
                                     }
                                     built.geom.bond_rules = std::move(rules);
                                 }
                                 built.atom_site_aniso = detail::to_crysta_atom_site_aniso(s);
                                 detail::to_crysta_magnetic(s, built);
                                 const auto kept_mode = [](const crysta::KeptDeclaration& item) {
                                     return magnetic_family_declaration(item) || distortion_declaration(item, "");
                                 };
                                 if (!infer_families &&
                                     (!s.mode_families.empty() || std::ranges::any_of(built.kept_iso.get(), kept_mode))) {
                                     built.kept_iso.modify([&s](auto& kept) { kept.push_back(saved_mode_families(s)); });
                                 }
                                 // How its intensities are calculated (edi ADR-0114), so crysta's
                                 // writer saves a method that is not Rietveld and no other.
                                 built.calc_method = s.calc_method.value();
                                 built.preserve_crystal_identity = s.preserve_crystal_identity;
                                 // The symmetry the host states (its saved site symmetry, else its
                                 // letters, else its coordinates as they stand) kept on the copy, for
                                 // every expansion, fit and save of it.
                                 std::map<std::string, crysta::AdmittedSite> stated;
                                 for (const auto& site : s.atom_sites) {
                                     const std::string text = site->signed_site_symmetry.value();
                                     if (text.empty()) continue;
                                     auto& kept = stated[site->id.value()];
                                     for (std::size_t start = 0; start <= text.size();) {
                                         const std::size_t end = std::min(text.find(';', start), text.size());
                                         kept.signed_stabiliser.push_back(text.substr(start, end - start));
                                         start = end + 1;
                                     }
                                 }
                                 if (!stated.empty()) built.kept_sites = std::move(stated);
                                 crysta::keep_type_iv_symmetry(built);
                                 if (modes != StructureModes::None) {
                                     type_distortion_amplitudes(s, built);
                                 }
                                 if (modes == StructureModes::All) {
                                     if (!s.magnetic->mode_family_refused) {
                                         type_magnetic_family(*s.magnetic, built);
                                     }
                                     type_magnetic_amplitudes(s, built);
                                 }
                             });
}

// A structure's conversion, kept while the structure stays as it is: one edit asks for it from many pages and checks.
// The whole of what it is made from is compared, so an edited structure is converted again and nothing has to be
// forgotten. A refusal is not kept.
crysta::Structure to_crysta_structure(const Structure& s, StructureModes modes = StructureModes::All,
                                      bool infer_families = false) {
    struct Kept {
        MagneticDescription magnetic;
        std::map<std::string, std::string> view;
        std::unique_ptr<const crysta::Structure> converted;
    };
    static std::mutex guard;
    static std::map<std::string, Kept> kept;
    std::string text = std::to_string(static_cast<int>(modes)) + (infer_families ? "i" : "-") + detail::conversion_text(s);
    {
        const std::scoped_lock lock(guard);
        const auto found = kept.find(text);
        if (found != kept.end() && found->second.magnetic == s.magnetic.get() && found->second.view == s.view.get()) {
            return crysta::Structure(*found->second.converted);
        }
    }
    // NOLINTNEXTLINE(modernize-make-unique) — make_unique would move the built prvalue
    std::unique_ptr<const crysta::Structure> converted(new crysta::Structure(converted_structure(s, modes, infer_families)));
    const std::scoped_lock lock(guard);
    if (kept.size() >= 64) kept.clear();
    const auto at = kept.insert_or_assign(std::move(text), Kept{s.magnetic.get(), s.view.get(), std::move(converted)}).first;
    return crysta::Structure(*at->second.converted);
}

}  // namespace

// ADR-0019: the freedom symmetry leaves, reported per parameter. The cell rows read crysta's
// cell freedom; the coordinate rows read its special positions, with the representative rule: the first axis that names a
// basic carries it, and a later axis of the same basic follows that one. A part crysta cannot
// resolve is reported independent (symmetry.hpp says why).
std::vector<ParameterTie> structure_ties(const Structure& s) {
    std::vector<ParameterTie> ties;
    ties.reserve(6 + 3 * s.atom_sites.size());
    const Parameter* const cell[6] = {&s.cell.length_a,    &s.cell.length_b,   &s.cell.length_c,
                                      &s.cell.angle_alpha, &s.cell.angle_beta, &s.cell.angle_gamma};
    std::optional<crysta::CellFreedom> freedom;
    try {
        // crysta's one symmetry decision (an operator-defined magnetic cell has no ties).
        freedom = crysta::cell_freedom(to_crysta_structure(s, StructureModes::Nuclear));
    } catch (const std::exception&) {
        freedom.reset();
    }
    for (std::size_t i = 0; i < 6; ++i) {
        ParameterTie tie{cell[i]};
        if (freedom.has_value() && freedom->is_fixed(i)) {
            tie.kind = TieKind::Fixed;
            tie.fixed_value = freedom->fixed[i];
        } else if (freedom.has_value() && !freedom->is_independent(i)) {
            tie.kind = TieKind::Follows;
            tie.leader = cell[static_cast<std::size_t>(freedom->follows[i])];
        }
        ties.push_back(tie);
    }
    const std::size_t cell_rows = ties.size();
    try {
        const crysta::Structure engine = to_crysta_structure(s, StructureModes::Nuclear);
        const crysta::PositionalConstraints constraints = engine.positional_constraints();
        const auto& positions = constraints.sites();
        for (std::size_t i = 0; i < s.atom_sites.size(); ++i) {
            const crysta::SpecialPosition& position = positions.at(i).second;
            const Parameter* const fract[3] = {&s.atom_sites[i]->fract_x, &s.atom_sites[i]->fract_y,
                                               &s.atom_sites[i]->fract_z};
            // With every basic at zero a fixed axis reads its constant.
            const auto [cx, cy, cz] = position.evaluate(std::vector<double>(position.n_basic(), 0.0));
            const double constants[3] = {cx, cy, cz};
            const Parameter* representative[3] = {nullptr, nullptr, nullptr};
            for (std::size_t axis = 0; axis < 3; ++axis) {
                ParameterTie tie{fract[axis]};
                if (!position.axis_is_basic(axis)) {
                    tie.kind = TieKind::Fixed;
                    tie.fixed_value = constants[axis];
                } else if (const Parameter*& first = representative[position.axis_basic_index(axis)];
                           first == nullptr) {
                    first = fract[axis];
                } else {
                    tie.kind = TieKind::Follows;
                    tie.leader = first;
                }
                ties.push_back(tie);
            }
        }
    } catch (const std::exception&) {
        // cppcheck-suppress invalidLifetime ; the ties hold parameters, never the local array that found them
        ties.resize(cell_rows);
        for (const auto& site : s.atom_sites) {
            for (const Parameter* axis : {&site->fract_x, &site->fract_y, &site->fract_z}) {
                ties.push_back({axis});
            }
        }
    }
    // The anisotropic tensors: crysta's site-symmetry ties (ADR-0027).
    for (const auto& tensor : s.atom_site_aniso) {
        const AtomSite* site = nullptr;
        for (const auto& candidate : s.atom_sites) {
            if (candidate->id.value() == tensor->id.value()) {
                site = candidate.get();
            }
        }
        if (site == nullptr) {
            continue;
        }
        const std::vector<Parameter*> components = const_cast<AtomSiteAniso&>(*tensor).parameters();
        ties.push_back({&site->adp_iso, TieKind::Follows, components[0], std::nullopt});
        std::vector<ParameterTie> rows;
        rows.reserve(components.size());
        for (const Parameter* component : components) {
            rows.push_back({component});
        }
        try {
            const crysta::Structure engine = to_crysta_structure(s, StructureModes::Nuclear);
            for (const crysta::AtomSite& candidate : engine.atom_sites) {
                if (candidate.site_id.value() != site->id.value()) {
                    continue;
                }
                for (const crysta::AdpTie& tie : crysta::adp_ties(engine, candidate)) {
                    ParameterTie& row = rows[tie.component];
                    if (tie.fixed) {
                        row.kind = TieKind::Fixed;
                        row.fixed_value = 0.0;
                    } else {
                        row.kind = TieKind::Follows;
                        row.leader = components[tie.terms.front().first];
                    }
                }
            }
        } catch (const std::exception&) {
            // An unresolvable setting or site: the components are reported independent.
        }
        ties.insert(ties.end(), rows.begin(), rows.end());
    }
    // The magnetic moments: crysta's ties from the magnetic site symmetry (edi ADR-0078).
    if (!s.atom_site_moment.empty()) {
        // Each site's ties, or none when crysta refuses the structure or an operator.
        std::map<std::string, std::vector<crysta::MomentTie>> site_ties;
        try {
            const crysta::Structure engine = to_crysta_structure(s, StructureModes::Nuclear);
            for (const crysta::AtomSiteMoment& candidate : engine.atom_site_moment) {
                site_ties[candidate.site_id.value()] = crysta::moment_ties(engine, candidate);
            }
        } catch (const std::exception&) {
            site_ties.clear();
        }
        for (const auto& moment : s.atom_site_moment) {
            const std::vector<Parameter*> components = const_cast<AtomSiteMoment&>(*moment).parameters();
            std::vector<ParameterTie> rows;
            rows.reserve(components.size());
            for (const Parameter* component : components) {
                rows.push_back({component});
            }
            const auto found = site_ties.find(moment->id.value());
            if (found != site_ties.end()) {
                for (const crysta::MomentTie& tie : found->second) {
                    ParameterTie& row = rows[tie.component];
                    if (tie.fixed) {
                        row.kind = TieKind::Fixed;
                        row.fixed_value = 0.0;
                    } else {
                        row.kind = TieKind::Follows;
                        row.leader = components[tie.terms.front().first];
                    }
                }
            }
            ties.insert(ties.end(), rows.begin(), rows.end());
        }
    }
    return ties;
}

void check_magnetic_operations(const Structure& structure, const std::string& where) {
    // A refusal names the column and the value as written, as crysta's reader does.
    const std::pair<const std::vector<std::pair<std::string, std::string>>*, const char*> columns[] = {
        {&structure.magnetic->operations, "_space_group_symop_magn_operation.xyz"},
        {&structure.magnetic->centerings, "_space_group_symop_magn_centering.xyz"}};
    for (const auto& [rows, tag] : columns) {
        for (const auto& [id, xyz] : *rows) {
            try {
                (void)crysta::parse_magnetic_operation(xyz);
            } catch (const std::exception& error) {
                std::string message = where;
                message.append(": ").append(tag).append(" '").append(xyz).append("': ").append(error.what());
                throw std::invalid_argument(message);
            }
        }
    }
}

namespace {
Project* project_holding(const Structure& structure);

bool has_declared_modes(const Structure& structure) {
    return std::ranges::any_of(structure.magnetic->kept_iso, [](const auto& declaration) {
        const auto id_tag = crysta::IsoMagneticModeCategory::cif[1];
        return std::ranges::find(declaration.names, id_tag) != declaration.names.end();
    });
}

bool has_kept_modes(const Structure& structure) {
    return std::ranges::find(structure.mode_families, "mag") != structure.mode_families.end() &&
           !structure.magnetic->mode_family_refused && has_declared_modes(structure);
}

bool same_mode_inputs(const Structure& before, const Structure& after) {
    const auto& before_magnetic = *before.magnetic;
    const auto& after_magnetic = *after.magnetic;
    if (before_magnetic.kept_iso != after_magnetic.kept_iso ||
        before_magnetic.operations != after_magnetic.operations ||
        before_magnetic.centerings != after_magnetic.centerings ||
        before_magnetic.parent != after_magnetic.parent ||
        before_magnetic.transforms != after_magnetic.transforms ||
        before_magnetic.k_selection != after_magnetic.k_selection ||
        before_magnetic.propagation_vectors != after_magnetic.propagation_vectors ||
        before_magnetic.irrep_rows != after_magnetic.irrep_rows ||
        before_magnetic.space_group_declared != after_magnetic.space_group_declared ||
        before.space_group.name_h_m.value() != after.space_group.name_h_m.value() ||
        before.space_group.coord_system_code.value() !=
            after.space_group.coord_system_code.value() ||
        before.space_group.it_number != after.space_group.it_number) {
        return false;
    }
    const auto same_parameter = [](const Parameter& a, const Parameter& b) {
        const auto su_a = a.uncertainty.get();
        const auto su_b = b.uncertainty.get();
        return a.value.get() == b.value.get() && a.free.get() == b.free.get() && a.dependence == b.dependence &&
               (su_a == su_b || (su_a && su_b && std::isnan(*su_a) && std::isnan(*su_b)));
    };
    const bool same_cell = std::apply(
        [&](auto... field) { return (same_parameter(before.cell.*field, after.cell.*field) && ...); },
        CellCategory::columns);
    return same_cell &&
           std::ranges::equal(before.atom_site_moment, after.atom_site_moment, [&](const auto& a, const auto& b) {
               return a->id.value() == b->id.value() && a->symmform.value() == b->symmform.value() &&
                      same_parameter(a->crystalaxis_x, b->crystalaxis_x) &&
                      same_parameter(a->crystalaxis_y, b->crystalaxis_y) &&
                      same_parameter(a->crystalaxis_z, b->crystalaxis_z);
           }) &&
           std::ranges::equal(before.atom_sites, after.atom_sites, [&](const auto& a, const auto& b) {
               return a->id.value() == b->id.value() && a->wyckoff_letter.value() == b->wyckoff_letter.value() &&
                      a->signed_site_symmetry.value() == b->signed_site_symmetry.value() &&
                      same_parameter(a->fract_x, b->fract_x) && same_parameter(a->fract_y, b->fract_y) &&
                      same_parameter(a->fract_z, b->fract_z);
           });
}

bool same_relation_declarations(const Project& before, const Project& trial) {
    return std::ranges::equal(before.aliases, trial.aliases, [](const auto& a, const auto& b) {
        return a->id.value() == b->id.value() &&
               a->parameter_unique_name.value() == b->parameter_unique_name.value();
    }) && std::ranges::equal(before.constraints, trial.constraints, [](const auto& a, const auto& b) {
        return a->id.value() == b->id.value() && a->expression.value() == b->expression.value() &&
               a->enabled.get() == b->enabled.get();
    });
}

std::string structure_mode_refusal(BlockTexts& texts, const Structure& structure) {
    try {
        // The writer derives amplitudes again from the moments as written (ADR-0078).
        const auto saved = texts.text(BlockKind::STRUCTURE, structure.name.value());
        if (!has_kept_modes(structure_from_edi_text(saved))) {
            return "The magnetic mode family would not reopen with the moment rounded for saving";
        }
    } catch (const std::exception& error) {
        return std::string("The edited magnetic mode family cannot be saved: ") + error.what();
    }
    return {};
}

std::string mode_amplitude_refusal(const Project* project, const Project& trial) {
    std::optional<Project> baseline;
    const Project* before = project;
    if (project != nullptr && detail::has_magnetic_mode_families(*project)) {
        // Compare both sides after relation completion (ADR-0078).
        baseline.emplace(*project);
        if (apply_relations(*baseline)) before = &*baseline;
    }
    // A copy is never calculated, so its save writes no computed column: whether the mode family reopens reads the
    // structure as written, and the calculated patterns made this save seconds long.
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy drops the calculated patterns
    const Project uncalculated(trial);
    BlockTexts trial_texts(uncalculated);
    std::optional<BlockTexts> before_texts;
    for (const auto& structure : trial.structures) {
        const Structure* previous = nullptr;
        if (before != nullptr) {
            const auto found = std::ranges::find_if(before->structures, [&](const auto& candidate) {
                return candidate->name.value() == structure->name.value();
            });
            if (found != before->structures.end()) previous = found->get();
        }
        if (!has_kept_modes(*structure)) {
            if (previous != nullptr && has_kept_modes(*previous) && has_declared_modes(*structure) &&
                std::ranges::find(structure->mode_families, "mag") != structure->mode_families.end()) {
                return "This edit would make the imported magnetic mode family unreadable";
            }
            continue;
        }
        const bool same_inputs = previous != nullptr && has_kept_modes(*previous) &&
                                 same_mode_inputs(*previous, *structure);
        if (same_inputs && before->su_rule == trial.su_rule && same_relation_declarations(*before, trial)) continue;
        const std::string refusal = structure_mode_refusal(trial_texts, *structure);
        if (!refusal.empty()) {
            // A new tie can change the file's precision at the same live value (ADR-0078).
            if (!same_inputs) return refusal;
            if (!before_texts) before_texts.emplace(*before);
            if (structure_mode_refusal(*before_texts, *previous).empty()) return refusal;
        }
    }
    return {};
}
}  // namespace

bool detail::has_magnetic_moments(const Project& project) {
    return std::ranges::any_of(project.structures, [](const auto& structure) {
        return !structure->atom_site_moment.empty();
    });
}

bool detail::has_magnetic_mode_families(const Project& project) {
    return std::ranges::any_of(project.structures, [](const auto& structure) { return has_kept_modes(*structure); });
}

void detail::check_mode_amplitude_edit(const Project& project, const Project& trial) {
    if (!has_magnetic_mode_families(project) && !has_magnetic_mode_families(trial)) return;
    if (const std::string refusal = mode_amplitude_refusal(&project, trial); !refusal.empty()) {
        throw std::invalid_argument(refusal);
    }
}

void detail::check_mode_amplitude_save(const Project& project) {
    if (!has_magnetic_mode_families(project)) return;
    if (const std::string refusal = mode_amplitude_refusal(nullptr, project); !refusal.empty()) {
        throw std::invalid_argument(refusal);
    }
}

namespace {
template <typename Prepare>
void check_structure_mode_candidate(const Structure& structure, const Structure& edited, Prepare prepare) {
    if (const Project* project = project_holding(structure)) {
        if (edited.atom_site_moment.empty() && !detail::has_magnetic_moments(*project) &&
            !has_kept_modes(edited) && !detail::has_magnetic_mode_families(*project)) return;
        Project trial = *project;
        for (auto& item : trial.structures) {
            if (item->name.value() == structure.name.value()) {
                prepare(*item);
                *item = edited;
                break;
            }
        }
        detail::complete_edit_relations(trial);
        detail::check_mode_amplitude_edit(*project, trial);
    } else if (has_kept_modes(edited) || has_kept_modes(structure)) {
        Project before;
        before.structures.clear();
        before.experiments.clear();
        before.structures.push_back(structure);
        Project trial = before;
        *trial.structures.front() = edited;
        detail::check_mode_amplitude_edit(before, trial);
    }
}

}  // namespace

void detail::check_structure_mode_edit(const Structure& structure, const Structure& edited) {
    check_structure_mode_candidate(structure, edited, [](Structure&) {});
}

void detail::check_related_value_writes(Project& project, const std::vector<std::pair<Parameter*, double>>& writes) {
    if (writes.empty() || (!has_magnetic_moments(project) && !has_magnetic_mode_families(project))) {
        return;
    }
    Project trial = project;
    const auto live = named_slots(project);
    const auto copied = named_slots(trial);
    for (const auto& [parameter, value] : writes) {
        const auto source = std::ranges::find(live, parameter, &NamedSlot::parameter);
        if (source == live.end()) {
            throw std::invalid_argument("The edited parameter is not in this project");
        }
        assign_value(*copied.at(static_cast<std::size_t>(source - live.begin())).parameter, value);
    }
    complete_edit_relations(trial);
    check_mode_amplitude_edit(project, trial);
}

MomentEdit moment_edit(const Project& project, const Structure& s, const AtomSiteMoment& moment,
                       const std::string& form, std::size_t k, double value) {
    MomentEdit out;
    if (k > 2 || !std::isfinite(value)) {
        out.refusal = "That is not a value for this moment";
        return out;
    }
    const std::array<double, 6> cell{s.cell.length_a.value, s.cell.length_b.value,
                                     s.cell.length_c.value, s.cell.angle_alpha.value,
                                     s.cell.angle_beta.value, s.cell.angle_gamma.value};
    const std::array<double, 3> current{moment.crystalaxis_x.value, moment.crystalaxis_y.value,
                                        moment.crystalaxis_z.value};
    const bool cartesian = form == "cartesian";
    const bool spherical = form == "spherical";
    std::array<double, 3> values = current;
    if (cartesian) {
        values = crysta::moment_cartesian(cell, current);
    } else if (spherical) {
        values = moment.spherical_form.get()
                     ? std::array<double, 3>{moment.spherical_modulus.value,
                                             moment.spherical_polar.value,
                                             moment.spherical_azimuthal.value}
                     : crysta::moment_spherical(crysta::moment_cartesian(cell, current));
    }
    values[k] = value;
    if (spherical && values[0] < 0.0) {
        out.refusal = "The modulus |M| cannot be negative";
        return out;
    }
    if (spherical && (values[1] < 0.0 || values[1] > 180.0)) {
        out.refusal = "The polar angle must lie between 0 and 180 degrees";
        return out;
    }
    std::array<double, 3> wanted = values;
    if (cartesian) {
        wanted = crysta::moment_crystal_axis(cell, values);
    } else if (spherical) {
        wanted = crysta::moment_crystal_axis(cell, crysta::moment_from_spherical(values));
    }
    std::vector<crysta::MomentTie> ties;
    try {
        const crysta::Structure engine = to_crysta_structure(s);
        for (const crysta::AtomSiteMoment& candidate : engine.atom_site_moment) {
            if (candidate.site_id.value() == moment.id.value()) {
                ties = crysta::moment_ties(engine, candidate);
            }
        }
    } catch (const std::exception& error) {
        out.refusal = std::string("The magnetic symmetry cannot be resolved: ") + error.what();
        return out;
    }
    // The moment the symmetry keeps: its fixed components at 0, its tied ones from the free ones.
    std::array<double, 3> kept = wanted;
    for (const crysta::MomentTie& tie : ties) {
        if (!tie.fixed && tie.terms.empty()) {
            continue;
        }
        double sum = 0.0;
        for (const auto& [component, coefficient] : tie.terms) {
            sum += coefficient * wanted[component];
        }
        kept[tie.component] = tie.fixed ? 0.0 : sum;
        if (!cartesian && !spherical && tie.component == k) {
            out.refusal = "The site symmetry sets this component";
            return out;
        }
    }
    // Whether the symmetry changed the moment written: only to word a refusal, never to decide one.
    const bool kept_differs = kept != wanted;
    // The write set is the independent components; the others follow their relations. The trial
    // applies every relation of the project, declared constraints included, and must give back the
    // moment asked for.
    const bool spherical_inputs = moment.spherical_form.get();
    const auto inputs = const_cast<AtomSiteMoment&>(moment).moment_inputs();
    const auto wanted_inputs =
        spherical_inputs
            ? spherical ? values : crysta::moment_spherical(crysta::moment_cartesian(cell, wanted))
            : kept;
    std::vector<std::pair<std::size_t, double>> writes;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        if (inputs[i]->dependence == Dependence::Independent) {
            writes.emplace_back(i, wanted_inputs[i]);
        }
    }
    if (writes.empty()) {
        out.refusal = "The site symmetry and the constraints set every component of this moment";
        return out;
    }
    Project trial = project;
    AtomSiteMoment* copied = nullptr;
    std::size_t structure_index = 0;
    for (std::size_t si = 0; si < project.structures.size() && copied == nullptr; ++si) {
        if (&*project.structures[si] != &s) {
            continue;
        }
        structure_index = si;
        Structure& target = *trial.structures[si];
        for (std::size_t mi = 0; mi < s.atom_site_moment.size(); ++mi) {
            if (&*s.atom_site_moment[mi] == &moment) {
                copied = &*target.atom_site_moment[mi];
            }
        }
    }
    if (copied == nullptr) {
        out.refusal = "This moment is not in the project";
        return out;
    }
    const auto trial_inputs = copied->moment_inputs();
    try {
        for (const auto& [i, written] : writes) {
            assign_value(*trial_inputs[i], written);
        }
        if (spherical_inputs) check_spherical_moments(*trial.structures[structure_index]);
        complete_relations(trial);
    } catch (const std::exception& refusal) {
        out.refusal = refusal.what();
        return out;
    }
    // The comparison uses only the trial's final state: its cell and moment after every relation, read in the
    // form the edit was made in, against the values asked for.
    const Structure& final_structure = *trial.structures[structure_index];
    const std::array<double, 6> final_cell{final_structure.cell.length_a.value, final_structure.cell.length_b.value,
                                           final_structure.cell.length_c.value, final_structure.cell.angle_alpha.value,
                                           final_structure.cell.angle_beta.value, final_structure.cell.angle_gamma.value};
    const std::array<double, 3> result{copied->crystalaxis_x.value, copied->crystalaxis_y.value,
                                       copied->crystalaxis_z.value};
    const std::array<double, 3> asked_cartesian =
        cartesian ? values : spherical ? crysta::moment_from_spherical(values) : crysta::moment_cartesian(final_cell, values);
    const std::array<double, 3> landed = crysta::moment_cartesian(final_cell, result);
    const double moved = std::hypot(asked_cartesian[0] - landed[0], asked_cartesian[1] - landed[1],
                                    asked_cartesian[2] - landed[2]);
    const double scale = std::max(1.0, std::hypot(asked_cartesian[0], asked_cartesian[1], asked_cartesian[2]));
    if (moved > 1e-9 * scale) {
        out.refusal = kept_differs ? "The site symmetry does not allow this direction" +
                                         (moment.symmform.value().empty() ? std::string()
                                                                          : " (" + crysta::printed_symmform(moment.symmform.value()) + ")")
                                   : std::string("A constraint on this moment or its cell does not allow this edit");
        return out;
    }
    if (detail::has_magnetic_mode_families(project)) out.refusal = mode_amplitude_refusal(&project, trial);
    if (out.refusal.empty()) {
        out.writes = std::move(writes);
    }
    return out;
}

namespace {
// The cell the calculation uses: the model's cell completed by its space group's ties (a cubic
// structure declares only a), or the cell as written when the group does not resolve.
crysta::Cell completed_cell(const Structure& s) {
    try {
        return to_completed_crysta_cell(s.cell, structure_freedom(s, resolve_group(s)));
    } catch (const std::exception&) {
        return detail::to_crysta_cell(s.cell);
    }
}
}  // namespace

namespace {

// One coordinate of a Wyckoff representative ("1/2*x+1/2*y", "-x+1/4", "1/8") with x, y and z at 0: the sum of its
// terms without a variable.
double coordinate_at_origin(const std::string& expression) {
    double sum = 0.0;
    std::size_t start = 0;
    while (start < expression.size()) {
        std::size_t end = start + 1;
        while (end < expression.size() && expression[end] != '+' && expression[end] != '-') {
            ++end;
        }
        std::string term = expression.substr(start, end - start);
        start = end;
        const double sign = !term.empty() && term.front() == '-' ? -1.0 : 1.0;
        if (!term.empty() && (term.front() == '+' || term.front() == '-')) {
            term.erase(0, 1);
        }
        if (term.empty() || term.find_first_of("xyz") != std::string::npos) {
            continue;
        }
        const std::size_t slash = term.find('/');
        const double value = slash == std::string::npos
                                 ? std::stod(term)
                                 : std::stod(term.substr(0, slash)) / std::stod(term.substr(slash + 1));
        sum += sign * value;
    }
    return sum;
}

}  // namespace

void detail::check_magnetic_parent_record(const crysta::ParentSpaceGroup& reference) {
    crysta::validate_magnetic_parent_reference(reference);
}

void check_magnetic_acceptance(const Structure& structure) {
    crysta::check_magnetic_acceptance(to_crysta_structure(structure));
}

static std::optional<std::string> check_saved_mode_basis(Structure& structure, bool infer_families) {
    if (structure.magnetic->kept_iso.empty()) return std::nullopt;
    crysta::Structure built = to_crysta_structure(structure, StructureModes::None, infer_families);
    std::optional<std::string> why = crysta::type_kept_symmetry_mode_family(built);
    structure.magnetic.modify([&](MagneticDescription& magnetic) {
        magnetic.mode_family_refused = why.has_value();
        magnetic.mode_family_matrix = built.iso_magnetic_mode_matrix.get();
        magnetic.mode_family_cell = built.iso_mode_cell.get();
    });
    return why;
}

std::optional<std::string> check_mode_family(Structure& structure) {
    return check_saved_mode_basis(structure, true);
}

// The fields crysta's completion owns (coordinates, letters, moments and their forms, tensors), copied from a completed
// crysta structure: the one route by which a completion reaches the host after an edit.
void adopt_completed_structure(Structure& structure, const crysta::Structure& engine);
namespace {
// A fit publishes the same fitted values twice, on a trial copy and then on the host. The crysta project the trial
// calculated is kept, and the host's publication takes its result when every bank's inputs and relations are the
// same, instead of calculating the same model again.
struct CalculatedEngine {
    std::vector<std::string> inputs;  // per bank: its calculation inputs, then its relations
    std::unique_ptr<crysta::Project> engine;
};
thread_local CalculatedEngine* kept_engine = nullptr;
}  // namespace

std::atomic<long long>& engine_calculations() {
    static std::atomic<long long> count{0};
    return count;
}

// One fit's publication as a transaction: `publish` (the values, the dependents, the refreshed pattern) and `measure`
// (the fit's quality and correlations, which can refuse) run first on a copy of the host, with `restage` resolving the
// fit's values in that copy; only when all of it succeeds does `publish` run on the host itself. A refusal leaves the
// host and its fit record as they were.
template <typename Publish, typename Restage, typename Measure>
auto publish_fit_transaction(Project& host, std::vector<detail::RefinedValue>& refined, const Publish& publish,
                             const Restage& restage, const Measure& measure) {
    // The trial publication surfaces a refused Calculate; the quality is measured on a copy of the engine project, so
    // the live publication runs on exactly the engine state the trial proved. The trial applies the solved state and
    // proves the host's publication; the quality is then measured on a copy of that fitted engine with every pattern
    // the fit read attached, supplied or embedded, and refuses as a calculation does. Both precede the live write, so
    // a fit on supplied patterns is proven strictly on its solved state (reviews 24 and 25).
    CalculatedEngine kept;
    struct Keep {
        explicit Keep(CalculatedEngine* engine) noexcept { kept_engine = engine; }
        ~Keep() { kept_engine = nullptr; }
        Keep(const Keep&) = delete;
        Keep& operator=(const Keep&) = delete;
    } keep(&kept);
    {
        Project trial(host);
        std::vector<detail::RefinedValue> staged = restage(trial);
        publish(trial, staged, true);
        detail::check_mode_amplitude_edit(host, trial);
    }
    auto measured = measure();
    publish(host, refined, false);
    return measured;
}

void complete_atom_site_moments(Structure& structure, bool restore) {
    if (structure.magnetic->operations.empty()) {
        return;
    }
    // crysta's one completion of a magnetic edit (ADR-0137 B8): it refuses, naming why, a structure its acceptance
    // rule refuses, before anything here changes.
    const crysta::CompletedMagnetic completed =
        crysta::complete_magnetic(to_crysta_structure(structure), crysta::kAdmitSeed, restore);
    adopt_completed_structure(structure, completed.structure);
}

void adopt_completed_structure(Structure& structure, const crysta::Structure& engine) {
    std::vector<std::pair<AtomSiteMoment*, const crysta::AtomSiteMoment*>> moments;
    for (const crysta::AtomSiteMoment& done : engine.atom_site_moment) {
        const auto row = std::ranges::find_if(structure.atom_site_moment, [&](const auto& item) {
            return item->id.value() == done.site_id.value();
        });
        if (row == structure.atom_site_moment.end()) continue;
        AtomSiteMoment& target = **row;
        const Parameter* const components[]{&target.crystalaxis_x, &target.crystalaxis_y, &target.crystalaxis_z};
        for (std::size_t k = 0; k < 3; ++k) {
            if (components[k]->value.get() != done.moment[k].value()) {
                check_moment_component(components[k]->spec, done.moment[k].value());
            }
        }
        moments.emplace_back(&target, &done);
    }
    for (const auto& [row, done] : moments) {
        Parameter* const components[]{&row->crystalaxis_x, &row->crystalaxis_y, &row->crystalaxis_z};
        for (std::size_t k = 0; k < 3; ++k) {
            if (components[k]->value.get() != done->moment[k].value()) {
                components[k]->value = done->moment[k].value();
            }
        }
        if (row->spherical_form.get() != done->spherical_form.get()) {
            row->spherical_form = done->spherical_form.get();
        }
        if (done->spherical_form.get()) {
            const std::vector<Parameter*> spherical = row->spherical_parameters();
            for (std::size_t k = 0; k < 3; ++k) {
                if (spherical[k]->value.get() != done->spherical[k].value()) {
                    spherical[k]->value = done->spherical[k].value();
                }
            }
        }
        if (row->symmform.value() != done->symmform.get()) {
            row->symmform = done->symmform.get();
        }
    }
    // A site in a table setting takes the letter crysta resolves for it when it had none or one
    // the setting lacks (an operator-defined structure takes none, and edi shows none for it). A
    // type IV site: crysta's admitted coordinates and its derived letter, a stale one retracted
    // to `.`.
    if (crysta::type_iv_route(engine)) {
        for (const crysta::AtomSite& done : engine.atom_sites) {
            for (const auto& site : structure.atom_sites) {
                if (site->id.value() != done.site_id.value()) continue;
                Parameter* const axes[3] = {&site->fract_x, &site->fract_y, &site->fract_z};
                for (std::size_t i = 0; i < 3; ++i) {
                    if (axes[i]->value.get() != done.fract[i].value()) axes[i]->value = done.fract[i].value();
                }
                const std::string letter = done.wyckoff_letter.get().empty() ? "." : done.wyckoff_letter.get();
                if (site->wyckoff_letter.value() != letter) site->wyckoff_letter = letter;
                // The admitted symmetry crysta keeps for the site, saved with it.
                std::string symmetry;
                if (const auto kept = engine.kept_sites->find(done.site_id.value()); kept != engine.kept_sites->end()) {
                    for (const std::string& op : kept->second.signed_stabiliser) symmetry += (symmetry.empty() ? "" : ";") + op;
                }
                if (site->signed_site_symmetry.value() != symmetry) site->signed_site_symmetry = symmetry;
            }
        }
        // And crysta's tied displacement tensors (B3): the same completion ties them.
        for (const crysta::AtomSiteAniso& done : engine.atom_site_aniso) {
            for (const auto& tensor : structure.atom_site_aniso) {
                if (tensor->id.value() != done.site_id.value()) continue;
                const std::vector<Parameter*> parameters = tensor->parameters();
                for (std::size_t k = 0; k < 6; ++k) {
                    if (parameters[k]->value != done.adp[k].value()) parameters[k]->value = done.adp[k].value();
                }
            }
        }
        return;
    }
    if (!crysta::operator_defined_symmetry(engine)) {
        for (const crysta::AtomSite& done : engine.atom_sites) {
            for (const auto& site : structure.atom_sites) {
                if (site->id.value() == done.site_id.value() && !done.wyckoff_letter.get().empty() &&
                    site->wyckoff_letter.value() != done.wyckoff_letter.get()) {
                    site->wyckoff_letter = done.wyckoff_letter.get();
                }
            }
        }
    }
}



LetterSource letter_source(const Structure& structure) {
    if (structure.magnetic->operations.empty()) {
        return LetterSource::Table;
    }
    try {
        // The operator route needs the geometry and signed operations only.
        const crysta::Structure engine = to_crysta_structure(structure, StructureModes::None);
        if (crysta::type_iv_route(engine)) return LetterSource::Magnetic;
        return crysta::operator_defined_symmetry(engine) ? LetterSource::None : LetterSource::Table;
    } catch (const std::exception&) {
        return LetterSource::Table;  // a structure crysta refuses keeps its letters as written
    }
}

bool takes_wyckoff_letter(const Structure& structure) { return letter_source(structure) != LetterSource::None; }

std::vector<WyckoffOption> wyckoff_positions(const Structure& structure) {
    if (letter_source(structure) != LetterSource::Table) {
        return {};
    }
    crysta::SpaceGroup group;
    try {
        group = resolve_group(structure);
    } catch (const std::exception&) {
        return {};
    }
    std::vector<WyckoffOption> options;
    for (const auto& [letter, position] : group.wyckoff) {
        WyckoffOption option{letter, position.multiplicity, position.representative, {}};
        std::size_t start = 0;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const std::size_t comma = position.representative.find(',', start);
            option.origin[axis] = coordinate_at_origin(position.representative.substr(start, comma - start));
            start = comma == std::string::npos ? position.representative.size() : comma + 1;
        }
        options.push_back(std::move(option));
    }
    // The table's order: a to z, then the capital letters (`A`, alpha, after `z`).
    std::stable_sort(options.begin(), options.end(), [](const WyckoffOption& one, const WyckoffOption& other) {
        const bool one_capital = !one.letter.empty() && std::isupper(static_cast<unsigned char>(one.letter.front()));
        const bool other_capital =
            !other.letter.empty() && std::isupper(static_cast<unsigned char>(other.letter.front()));
        return one_capital != other_capital ? !one_capital : one.letter < other.letter;
    });
    return options;
}

namespace {

// The elements a new atom may take: those the app styles that crysta's default neutron table and its default X-ray
// form factors both hold, so the atom computes whatever the probe.
const std::vector<std::string>& new_site_elements() {
    static const std::vector<std::string> elements = [] {
        std::vector<std::string> out;
        const crysta::NeutronScattering neutron = crysta::load_neutron_scattering();
        for (const ElementStyle& style : element_style_table()) {
            if (!neutron.b_c.contains(style.symbol)) {
                continue;
            }
            try {
                crysta::xray_scattering({"", "none", 0.0}, {style.symbol});
            } catch (const std::exception&) {
                continue;
            }
            out.push_back(style.symbol);
        }
        return out;
    }();
    return elements;
}

// The types one source's table holds: a neutron table's keys with a scattering length, or an X-ray form-factor
// table's elements, ions (spelled "Fe3+", "O1-") and deuterium ("D", "2H"), found by asking the table for each, as it
// lists none.
const std::vector<std::string>& source_atom_types(bool xray, const std::string& source) {
    static std::map<std::pair<bool, std::string>, std::vector<std::string>> cache;
    static std::mutex mutex;
    const std::lock_guard lock(mutex);
    const auto [at, added] = cache.try_emplace({xray, source});
    if (!added) {
        return at->second;
    }
    std::vector<std::string>& out = at->second;
    if (!xray) {
        for (const auto& [type, length] : crysta::neutron_scattering(source).b_c) {
            if (std::isfinite(length)) {
                out.push_back(type);
            }
        }
        return out;
    }
    const auto held = [&source](const std::string& type) {
        try {
            crysta::xray_scattering({source, "none", 0.0}, {type});
            return true;
        } catch (const std::exception&) {
            return false;
        }
    };
    for (const ElementStyle& style : element_style_table()) {
        if (!held(style.symbol)) {
            continue;
        }
        out.push_back(style.symbol);
        for (const char sign : {'+', '-'}) {
            for (char charge = '1'; charge <= '9'; ++charge) {
                if (const std::string ion = style.symbol + charge + sign; held(ion)) {
                    out.push_back(ion);
                }
            }
        }
    }
    // Any isotope takes its element's form factor; only deuterium is listed, as the common one, and the rest are
    // taken when typed (atom_type_computes), in the Type list as in the Text tab.
    for (const char* isotope : {"D", "2H"}) {
        if (held(isotope)) {
            out.push_back(isotope);
        }
    }
    return out;
}

// The probe and source of each experiment linking `structure`: X-ray or not, and the source the experiment selects,
// empty when it selects none. Empty when no experiment links it.
std::vector<std::pair<bool, std::string>> linked_sources(const Project& project, const Structure& structure) {
    std::vector<std::pair<bool, std::string>> sources;
    for (const auto& experiment : project.experiments) {
        const bool links = std::any_of(experiment->linked_structures.begin(), experiment->linked_structures.end(),
                                       [&structure](const auto& link) {
                                           return link->structure_id.value() == structure.name.value();
                                       });
        if (!links) {
            continue;
        }
        const bool xray = experiment->experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
        const ScatteringSourceItem item =
            xray ? ScatteringSourceItem::XRAY_FORM_FACTOR : ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH;
        sources.emplace_back(xray, scattering_source_value(*experiment, item));  // crysta takes the file's quotes
    }
    return sources;
}

// The source a list or a check reads for an experiment that selects `source`: that one, or its probe's default.
std::string source_or_default(bool xray, const std::string& source) {
    return !source.empty() ? source
                           : supported_scattering_sources(xray ? ScatteringSourceItem::XRAY_FORM_FACTOR
                                                               : ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH)
                                 .front();
}

// Whether one source computes with `type`: an X-ray form factor (an isotope takes its element's), or a finite neutron
// length found as a calculation finds it. A source crysta does not know computes nothing.
bool source_computes(bool xray, const std::string& source, const std::string& type) {
    if (type.empty()) {
        return false;
    }
    try {
        if (xray) {
            crysta::xray_scattering({source, "none", 0.0}, {type});
            return true;
        }
        return std::isfinite(crysta::neutron_scattering(source).length(type));
    } catch (const std::exception&) {
        return false;
    }
}

// What a structure no experiment links may take: computed by both default tables, as a new atom is.
bool unlinked_type_computes(const std::string& type) {
    return source_computes(false, supported_scattering_sources(ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH).front(),
                           type) &&
           source_computes(true, supported_scattering_sources(ScatteringSourceItem::XRAY_FORM_FACTOR).front(), type);
}

// The Type list of a structure no experiment links: the elements a new atom may take, with D and 2H after H, as the
// X-ray and neutron lists offer them.
const std::vector<std::string>& unlinked_atom_types() {
    static const std::vector<std::string> types = [] {
        std::vector<std::string> out = new_site_elements();
        auto at = std::find(out.begin(), out.end(), "H");
        at = at == out.end() ? out.end() : at + 1;
        for (const char* isotope : {"D", "2H"}) {
            if (unlinked_type_computes(isotope)) {
                at = out.insert(at, isotope) + 1;
            }
        }
        return out;
    }();
    return types;
}

}  // namespace

void warm_atom_types() {
    // Each table is asked for every element and ion one by one, about two thousand questions the first time; filled off
    // the GUI thread at start, the Structure page's first build does not wait for them (the owner, 2026-11-23).
    (void)new_site_elements();
    for (const bool xray : {false, true}) {
        const ScatteringSourceItem item = xray ? ScatteringSourceItem::XRAY_FORM_FACTOR : ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH;
        try {
            (void)source_atom_types(xray, supported_scattering_sources(item).front());
        } catch (const std::exception&) {
            // Asked again, and reported, when a structure needs it.
        }
    }
}

std::vector<std::string> atom_types(const Project& project, const Structure& structure) {
    const auto sources = linked_sources(project, structure);
    if (sources.empty()) {
        return unlinked_atom_types();
    }
    std::set<std::string> types;
    for (const auto& [xray, source] : sources) {
        try {
            const std::string chosen = source_or_default(xray, source);
            const std::vector<std::string>& held = source_atom_types(xray, chosen);
            types.insert(held.begin(), held.end());
        } catch (const std::exception&) {
            // A source crysta does not know adds nothing: the loader has already reported it.
        }
    }
    return {types.begin(), types.end()};
}

void check_deuterium_lengths(const std::map<std::string, double>& lengths, const std::string& where) {
    crysta::check_deuterium_lengths(lengths, where);
}

bool atom_type_computes(const Project& project, const Structure& structure, const std::string& type) {
    const auto sources = linked_sources(project, structure);
    if (sources.empty()) {
        return unlinked_type_computes(type);
    }
    // A neutron experiment that selects no source calculates with the structure's own lengths when it declares
    // them, as crysta does.
    const auto& lengths = structure.scattering_lengths_fm.get();
    return std::all_of(sources.begin(), sources.end(), [&](const auto& linked) {
        const auto& [xray, source] = linked;
        if (!xray && source.empty() && !lengths.empty()) {
            try {
                return std::isfinite(crysta::NeutronScattering(lengths).length(type));
            } catch (const std::exception&) {
                return false;
            }
        }
        return source_computes(xray, source_or_default(xray, source), type);
    });
}

namespace {
crysta::WyckoffMatch native_wyckoff_match(const Structure& structure, const AtomSite& site,
                                         const crysta::SpaceGroup& group) {
    const auto cell = completed_cell(structure);
    // Crysta's CIF site policy is 0.01 Angstrom (ADR-0103).
    constexpr double tolerance_angstrom = 0.01;
    std::array<double, 3> tolerance{};
    for (std::size_t axis = 0; axis < tolerance.size(); ++axis) {
        const double length = cell.parameters[axis].value();
        if (!std::isfinite(length) || length <= 0.) {
            throw std::invalid_argument("Automatic Wyckoff assignment needs a valid native cell");
        }
        tolerance[axis] = tolerance_angstrom / length;
    }
    const std::array<double, 3> fract{site.fract_x.value.get(), site.fract_y.value.get(), site.fract_z.value.get()};
    return crysta::wyckoff_position_of(group, fract, tolerance);
}
}  // namespace

namespace {
detail::NativeForm from_engine(crysta::NativeForm form) {
    return {std::move(form.labels), std::move(form.coefficients), form.invariant,
            std::move(form.laue_class), std::move(form.outside), form.reflection, form.equivalent};
}

std::vector<crysta::HklTerm> to_engine(const std::vector<detail::HklTerm>& form) {
    std::vector<crysta::HklTerm> native;
    native.reserve(form.size());
    for (const detail::HklTerm& term : form) native.push_back({term.powers, term.coefficient});
    return native;
}
}  // namespace

detail::NativeForm detail::native_broadening_form(const Structure& structure, int degree,
                                                const std::vector<HklTerm>& form) {
    return from_engine(crysta::native_form(to_crysta_structure(structure), degree, to_engine(form)));
}

detail::NativeForm detail::native_broadening_tensor(const Structure& structure,
                                                  const std::array<double, 6>& tensor) {
    return from_engine(crysta::native_tensor(to_crysta_structure(structure), tensor));
}

std::array<double, 2> detail::isotropic_size_terms(double size, double mixing, bool tof, double difc,
                                                 double wavelength) {
    return crysta::isotropic_size_terms(size, mixing, tof, difc, wavelength);
}

std::array<double, 2> detail::isotropic_strain_terms(double strain, double mixing, bool tof, double difc) {
    return crysta::isotropic_strain_terms(strain, mixing, tof, difc);
}

double detail::peak_window_core(double cutoff) { return (1.0 - crysta::kPeakTaperFraction) * cutoff; }

std::vector<std::array<double, 6>> detail::native_broadening_tensor_basis(const Structure& structure) {
    return crysta::native_tensor_basis(to_crysta_structure(structure));
}

namespace {
// The importer's rank of a set of vectors: crysta's pivoted QR, a direction counting above 1e-9 of the largest.
std::size_t vector_rank(const std::vector<std::vector<double>>& rows) { return crysta::vector_rank(rows, 1e-9); }
}  // namespace

detail::NativeFree detail::native_free_set(const std::vector<std::vector<double>>& source,
                                           const std::vector<bool>& free,
                                           const std::vector<std::vector<double>>& native,
                                           const std::function<void(std::size_t)>& refuse) {
    std::vector<std::vector<double>> spanned;
    for (std::size_t j = 0; j < source.size(); ++j)
        if (free[j]) spanned.push_back(source[j]);
    // A native coefficient is free when the source's free directions reach it whole.
    const std::size_t rank = vector_rank(spanned);
    NativeFree out;
    out.free.assign(native.size(), false);
    out.weights.assign(source.size(), std::vector<double>(native.size(), 0.0));
    std::vector<std::size_t> chosen;
    for (std::size_t i = 0; i < native.size(); ++i) {
        std::vector<std::vector<double>> with = spanned;
        with.push_back(native[i]);
        if (vector_rank(with) == rank) {
            out.free[i] = true;
            chosen.push_back(i);
        }
    }
    const std::size_t n = chosen.size();
    const auto dot = [](const std::vector<double>& a, const std::vector<double>& b) {
        double sum = 0.0;
        for (std::size_t k = 0; k < a.size(); ++k) sum += a[k] * b[k];
        return sum;
    };
    // An orthonormal basis of the class's span, to split each free source direction into the part the class keeps and
    // the part it holds at zero. The kept part must be one the chosen coefficients vary; the rest the class forbids.
    std::vector<std::vector<double>> basis;
    for (const auto& vector : native) crysta::extend_orthonormal(basis, vector, 1e-9);
    for (std::size_t j = 0; j < source.size(); ++j) {
        if (!free[j]) continue;
        std::vector<double> kept(source[j].size(), 0.0);
        for (const auto& b : basis) {
            const double along = dot(source[j], b);
            for (std::size_t k = 0; k < b.size(); ++k) kept[k] += along * b[k];
        }
        // A free direction the class holds at zero would change widths in the source's fit and not here: named.
        if (vector_rank({kept}) == 0) {
            refuse(j);
            continue;
        }
        // kept = sum of weights times the chosen coefficients' vectors, by least squares.
        std::vector<std::vector<double>> columns;
        columns.reserve(chosen.size());
        for (const std::size_t c : chosen) columns.push_back(native[c]);
        const std::vector<double> weights = crysta::least_squares_in_basis(columns, kept);
        std::vector<double> rebuilt(kept.size(), 0.0);
        for (std::size_t a = 0; a < n; ++a) {
            out.weights[j][chosen[a]] = weights[a];
            for (std::size_t k = 0; k < rebuilt.size(); ++k) rebuilt[k] += weights[a] * native[chosen[a]][k];
        }
        double miss = 0.0, size = 0.0;
        for (std::size_t k = 0; k < kept.size(); ++k) {
            miss = std::max(miss, std::abs(rebuilt[k] - kept[k]));
            size = std::max(size, std::abs(kept[k]));
        }
        if (miss > 1e-9 * size) refuse(j);
    }
    return out;
}

std::string detail::monomial_label(const std::array<int, 3>& powers, int degree) {
    return crysta::monomial_term_label(powers, degree);
}

std::vector<double> detail::monomial_vector(int degree, const std::vector<HklTerm>& form) {
    return crysta::monomial_coefficients(degree, to_engine(form));
}

std::string detail::laue_class_name_of(const Structure& structure) {
    return crysta::native_form(to_crysta_structure(structure), 2, {}).laue_class;
}

const std::string& detail::microstructure_category() {
    static const std::string name(crysta::microstructure::kCategory);
    return name;
}
const std::string& detail::microstructure_loop() {
    static const std::string name(crysta::microstructure::kLoop);
    return name;
}
const std::string& detail::microstructure_shape_loop() {
    static const std::string name(crysta::microstructure::kShapeLoop);
    return name;
}
const std::string& detail::microstructure_structure_id_tag() {
    static const std::string name(crysta::microstructure::kStructureIdTag);
    return name;
}
const std::string& detail::size_coefficient_category() {
    static const std::string name(crysta::microstructure::kSizeCoefficientCategory);
    return name;
}
const std::string& detail::strain_coefficient_category() {
    static const std::string name(crysta::microstructure::kStrainCoefficientCategory);
    return name;
}
const std::string& detail::size_coefficient_loop() {
    static const std::string name(crysta::microstructure::kSizeCoefficientLoop);
    return name;
}
const std::string& detail::strain_coefficient_loop() {
    static const std::string name(crysta::microstructure::kStrainCoefficientLoop);
    return name;
}
std::string detail::microstructure_category_of(const std::string& term) {
    return std::string(crysta::microstructure::category_of(term));
}

double detail::fullprof_harmonic_turn(const Structure& structure) {
    return crysta::fullprof_harmonic_turn(to_crysta_structure(structure));
}

std::vector<detail::HklTerm> detail::engine_broadening_form(const Structure& structure, int degree,
                                                        const std::vector<double>& native) {
    const auto form = crysta::engine_form(to_crysta_structure(structure), degree, native);
    std::vector<HklTerm> terms;
    terms.reserve(form.size());
    for (const auto& term : form) terms.push_back({term.powers, term.coefficient});
    return terms;
}

std::string detail::inferred_wyckoff_letter(const Structure& structure, const AtomSite& site) {
    return letter_source(structure) == LetterSource::Table ? native_wyckoff_match(structure, site, resolve_group(structure)).letter
                                         : std::string{};
}

detail::FullProfSiteGeometry detail::fullprof_site_geometry(const Structure& structure, const AtomSite& site) {
    if (letter_source(structure) == LetterSource::Table) {
        const auto group = resolve_group(structure);
        const auto match = native_wyckoff_match(structure, site, group);
        int general = 0;
        for (const auto& [letter, position] : group.wyckoff) {
            general = std::max(general, position.multiplicity);
        }
        return {match.letter, match.fract, match.rotation, general, group.wyckoff.at(match.letter).multiplicity};
    }

    if (letter_source(structure) == LetterSource::Magnetic) {
        // Type IV: crysta's admitted site (ADR-0137 B2), the multiplicity dispatcher's row: its letter, the projected
        // point, and the family order (stabiliser times multiplicity) as the general multiplicity.
        const crysta::Structure engine = to_crysta_structure(structure);
        for (const crysta::AtomSite& candidate : engine.atom_sites) {
            if (candidate.site_id.value() != site.id.value()) continue;
            const crysta::AdmittedSite admitted = crysta::admitted_site(engine, candidate);
            const int multiplicity = static_cast<int>(admitted.multiplicity);
            return {candidate.wyckoff_letter.get(), admitted.coordinates, {1, 0, 0, 0, 1, 0, 0, 0, 1},
                    static_cast<int>(admitted.stabiliser.size()) * multiplicity, multiplicity};
        }
    }
    const std::array<double, 3> fract{site.fract_x.value.get(), site.fract_y.value.get(), site.fract_z.value.get()};
    const auto operators = crysta::magnetic_operations(to_crysta_structure(structure));
    std::vector<std::array<double, 3>> images;
    std::set<std::pair<std::array<int, 9>, std::array<int, 3>>> spatial;
    std::array<double, 3> stabilizer_displacement{};
    std::size_t stabilizer_size = 0;
    constexpr double site_tolerance = 1.e-4;
    for (const auto& op : operators) {
        std::array<int, 3> shift{};
        std::array<double, 3> image = op.translation;
        for (std::size_t i = 0; i < 3; ++i) {
            const int fractional = static_cast<int>(std::lround(op.translation[i] * 24.)) % 24;
            shift[i] = (fractional + 24) % 24;
            for (std::size_t j = 0; j < 3; ++j) {
                image[i] += static_cast<double>(op.rotation[i * 3 + j]) * fract[j];
            }
        }
        if (!spatial.emplace(op.rotation, shift).second) {
            continue;
        }
        const auto same = [&image](const auto& other) {
            for (std::size_t i = 0; i < 3; ++i) {
                if (std::abs(std::remainder(image[i] - other[i], 1.)) > site_tolerance) {
                    return false;
                }
            }
            return true;
        };
        if (same(fract)) {
            ++stabilizer_size;
            for (std::size_t i = 0; i < fract.size(); ++i) {
                stabilizer_displacement[i] += std::remainder(image[i] - fract[i], 1.);
            }
        }
        if (std::none_of(images.begin(), images.end(), same)) {
            images.push_back(image);
        }
    }
    // FullProf computes multiplicity with a fractional tolerance. Project
    // rounded special sites onto that same stabilizer before EDI expands the orbit.
    auto projected = fract;
    if (stabilizer_size > 1) {
        for (std::size_t i = 0; i < projected.size(); ++i) {
            projected[i] += stabilizer_displacement[i] / static_cast<double>(stabilizer_size);
        }
    }
    return {"", projected, {1, 0, 0, 0, 1, 0, 0, 0, 1}, static_cast<int>(spatial.size()), static_cast<int>(images.size())};
}

std::array<double, 6> detail::fullprof_rotated_beta(const std::array<double, 6>& beta,
                                                   const std::array<int, 9>& rotation) {
    return crysta::rotated(beta, rotation);
}

AtomSite new_atom_site(const Structure& structure, const std::function<double()>& random) {
    const auto draw_index = [&random](std::size_t count) {
        return std::min(count - 1, static_cast<std::size_t>(random() * static_cast<double>(count)));
    };
    AtomSite site;
    // The element: one the structure does not hold yet when there is one.
    std::vector<std::string> unused;
    for (const std::string& element : new_site_elements()) {
        const bool held = std::any_of(structure.atom_sites.begin(), structure.atom_sites.end(),
                                      [&element](const auto& existing) { return existing->type_symbol.value() == element; });
        if (!held) {
            unused.push_back(element);
        }
    }
    const std::vector<std::string>& candidates = unused.empty() ? new_site_elements() : unused;
    site.type_symbol = candidates.empty() ? std::string("H") : candidates[draw_index(candidates.size())];
    // The label: the element and the next free number.
    for (int number = 1;; ++number) {
        const std::string label = site.type_symbol.value() + std::to_string(number);
        const bool taken = std::any_of(structure.atom_sites.begin(), structure.atom_sites.end(),
                                       [&label](const auto& existing) { return existing->id.value() == label; });
        if (!taken) {
            site.id = label;
            break;
        }
    }
    // The coordinates: three decimals, drawn again on a special position.
    std::vector<crysta::SymmetryOperation> operations;
    try {
        const crysta::SpaceGroup group = resolve_group(structure);
        operations = crysta::symmetry_operations(group);
        int highest = 0;
        // No letter for symmetry from magnetic operators (edi ADR-0078).
        for (const auto& [letter, position] :
             letter_source(structure) == LetterSource::Table ? group.wyckoff : decltype(group.wyckoff){}) {
            if (position.multiplicity > highest) {
                highest = position.multiplicity;
                site.wyckoff_letter = letter;
            }
        }
    } catch (const std::exception&) {
        operations.clear();
    }
    if (letter_source(structure) == LetterSource::Magnetic) {
        // Type IV: the family's own operations decide a special position; its letter is derived when the site is
        // completed, never chosen here.
        operations.clear();
        for (const crysta::MagneticOperation& op : crysta::magnetic_operations(to_crysta_structure(structure))) {
            crysta::SymmetryOperation spatial;
            spatial.rotation = op.rotation;
            spatial.translation = op.translation;
            operations.push_back(spatial);
        }
    }
    const auto special = [&operations](const std::array<double, 3>& x) {
        for (const crysta::SymmetryOperation& operation : operations) {
            const bool identity = operation.rotation == std::array<int, 9>{1, 0, 0, 0, 1, 0, 0, 0, 1} &&
                                  operation.translation == std::array<double, 3>{0.0, 0.0, 0.0};
            if (identity) {
                continue;
            }
            bool fixed = true;
            for (std::size_t row = 0; row < 3 && fixed; ++row) {
                double image = operation.translation[row];
                for (std::size_t column = 0; column < 3; ++column) {
                    image += operation.rotation[row * 3 + column] * x[column];
                }
                const double shift = image - x[row];
                fixed = std::abs(shift - std::round(shift)) < 1e-6;
            }
            if (fixed) {
                return true;
            }
        }
        return false;
    };
    std::array<double, 3> x{};
    for (int attempt = 0; attempt < 1000; ++attempt) {
        for (double& coordinate : x) {
            coordinate = std::round(random() * 1000.0) / 1000.0;
            if (coordinate >= 1.0) {
                coordinate = 0.0;
            }
        }
        if (!special(x)) {
            break;
        }
    }
    site.fract_x.value = x[0];
    site.fract_y.value = x[1];
    site.fract_z.value = x[2];
    return site;
}

std::optional<std::array<double, 6>> site_u_star(const Structure& s, const AtomSite& site) {
    try {
        const crysta::AdpForm form = crysta::adp_form_of(site.adp_type.value());
        if (!crysta::is_anisotropic(form)) {
            return std::nullopt;
        }
        for (const auto& tensor : s.atom_site_aniso) {
            if (tensor->id.value() != site.id.value()) {
                continue;
            }
            crysta::AdpTensor components{};
            const std::vector<Parameter*> parameters = tensor->parameters();
            for (std::size_t k = 0; k < 6; ++k) {
                components[k] = parameters[k]->value;
            }
            return crysta::u_star_of(form, components, crysta::CellMetric::from_cell(completed_cell(s)));
        }
    } catch (const std::exception&) {
        // an unknown type or an unrealizable cell
    }
    return std::nullopt;
}

namespace {

// The space group crysta resolves for `s`, or crysta's default for a setting it cannot resolve
// (whose sites then carry no stabilizer ties).
crysta::SpaceGroup group_or_default(const Structure& s) {
    try {
        return resolve_group(s);
    } catch (const std::exception&) {
        return crysta::SpaceGroup{};
    }
}

// A one-site crysta structure for `site` at the structure's completed cell and space group, the
// site of type `adp_type`: crysta converts and ties its values (ADR-0027).
crysta::Structure one_site_engine(const Structure& s, const AtomSite& site, const std::string& adp_type,
                                  const crysta::Structure::Finish& finish = {}) {
    std::vector<crysta::AtomSite> sites{crysta::AtomSite(
        site.id.value(), site.type_symbol.value(), site.wyckoff_letter.value(), adp_type,
        param(site.fract_x, crysta::ATOM_POS, "fract_x"), param(site.fract_y, crysta::ATOM_POS, "fract_y"),
        param(site.fract_z, crysta::ATOM_POS, "fract_z"), param(site.occupancy, crysta::OCC, "occupancy"),
        param(site.adp_iso, crysta::ADP, "adp_iso"))};
    return crysta::Structure(completed_cell(s), group_or_default(s), sites, finish);
}

// The tensor rows in the order of their sites, as a loaded file holds them, so a row a type change
// adds sits with its site (the parameter walk lists the rows in this order).
void order_tensor_rows(Structure& s) {
    std::vector<std::shared_ptr<AtomSiteAniso>> ordered;
    for (const auto& site : s.atom_sites) {
        for (const auto& row : s.atom_site_aniso) {
            if (row->id.value() == site->id.value()) {
                ordered.push_back(row);
            }
        }
    }
    bool same = ordered.size() == s.atom_site_aniso.size();
    for (std::size_t i = 0; same && i < ordered.size(); ++i) {
        same = ordered[i] == s.atom_site_aniso[i];
    }
    if (!same && ordered.size() == s.atom_site_aniso.size()) {
        s.atom_site_aniso.assign(std::move(ordered));
    }
}

}  // namespace

void add_missing_aniso_rows(Structure& s) {
    for (const auto& site : s.atom_sites) {
        if (!is_anisotropic_adp_type(site->adp_type.value())) {
            continue;
        }
        bool held = false;
        for (const auto& tensor : s.atom_site_aniso) {
            held = held || tensor->id.value() == site->id.value();
        }
        if (held) {
            continue;
        }
        const crysta::AdpForm form = crysta::adp_form_of(site->adp_type.value());
        const crysta::CellMetric metric = crysta::CellMetric::from_cell(completed_cell(s));
        crysta::AdpTensor components = crysta::components_of(
            form, crysta::u_star_of_iso(crysta::equivalent_iso_form(form), site->adp_iso.value, metric), metric);
        // The site's symmetry exactly: a fixed component is 0, tied ones the same number.
        try {
            const crysta::Structure engine = one_site_engine(s, *site, site->adp_type.value());
            components = crysta::tied_components(engine, engine.atom_sites[0], components);
        } catch (const std::exception&) {
            // a position that names no stabilizer keeps the converted values
        }
        AtomSiteAniso tensor;
        tensor.id = site->id.value();
        const std::vector<Parameter*> parameters = tensor.parameters();
        for (std::size_t k = 0; k < 6; ++k) {
            parameters[k]->value = components[k];
            if (components[k] == 0.0) {
                parameters[k]->uncertainty = std::nullopt;  // an exact zero has no s.u.
            }
        }
        s.atom_site_aniso.push_back(tensor);
    }
    order_tensor_rows(s);
}

void sync_atom_site_aniso(Structure& s) {
    for (std::size_t row = s.atom_site_aniso.size(); row-- > 0;) {
        const std::string& id = s.atom_site_aniso[row]->id.value();
        bool kept = false;
        for (const auto& site : s.atom_sites) {
            kept = kept || (site->id.value() == id && is_anisotropic_adp_type(site->adp_type.value()));
        }
        if (!kept) {
            s.atom_site_aniso.erase_at(row);
        }
    }
    add_missing_aniso_rows(s);
    complete_atom_site_aniso(s);
}

void complete_atom_site_aniso(Structure& s) {
    const crysta::CellMetric metric = crysta::CellMetric::from_cell(completed_cell(s));
    if (s.atom_site_aniso.empty()) {
        return;
    }
    // A type IV structure's tensors are tied by crysta's one completion (ADR-0137 B3, B8), not site by site.
    std::unique_ptr<crysta::CompletedMagnetic> magnetic;
    if (letter_source(s) == LetterSource::Magnetic) {
        try {
            // NOLINTNEXTLINE(modernize-make-unique) — completion owns a non-movable structure.
            magnetic.reset(new crysta::CompletedMagnetic(crysta::complete_magnetic(to_crysta_structure(s))));
        } catch (const std::exception&) {
            // a structure crysta refuses keeps its components; the edit that made it is refused elsewhere
        }
    }
    for (const auto& tensor : s.atom_site_aniso) {
        for (const auto& site : s.atom_sites) {
            if (site->id.value() != tensor->id.value() || !is_anisotropic_adp_type(site->adp_type.value())) {
                continue;
            }
            const crysta::AdpForm form = crysta::adp_form_of(site->adp_type.value());
            crysta::AdpTensor components{};
            const std::vector<Parameter*> parameters = tensor->parameters();
            for (std::size_t k = 0; k < 6; ++k) {
                components[k] = parameters[k]->value;
            }
            // The site's symmetry exactly: a fixed component is 0 and a tied one its expression over the free ones.
            if (magnetic) {
                for (const crysta::AtomSiteAniso& done : magnetic->structure.atom_site_aniso) {
                    if (done.site_id.value() != tensor->id.value()) continue;
                    for (std::size_t k = 0; k < 6; ++k) {
                        components[k] = done.adp[k].value();
                    }
                }
            } else {
                try {
                    const crysta::Structure engine = one_site_engine(s, *site, site->adp_type.value());
                    components = crysta::tied_components(engine, engine.atom_sites[0], components);
                } catch (const std::exception&) {
                    // a position that names no stabilizer keeps its components
                }
            }
            for (std::size_t k = 0; k < 6; ++k) {
                if (parameters[k]->value != components[k]) {
                    parameters[k]->value = components[k];
                }
                // An exact zero has no s.u., as in a new tensor: a fixed 0 read from a file keeps none either, so a
                // project reopened, or holding what it saved, shows its zeros as it did before.
                if (components[k] == 0.0 && !parameters[k]->free.get() &&
                    parameters[k]->uncertainty.get() == std::optional<double>(0.0)) {
                    parameters[k]->uncertainty = std::nullopt;
                }
            }
            // An anisotropic site's adp_iso is its tensor's equivalent value, in the form its type shows it.
            const double equivalent = crysta::iso_of(crysta::equivalent_iso_form(form),
                                                     crysta::u_star_of(form, components, metric), metric);
            // A different equivalent replaces the scalar; the scalar's uncertainty and fit start
            // belonged to that other value (ADR-0027), so they go (absent stays absent, any other
            // uncertainty the present zero of a value with none).
            if (site->adp_iso.value != equivalent) {
                const std::optional<double> before = site->adp_iso.uncertainty;
                site->adp_iso.value = equivalent;
                site->adp_iso.uncertainty = before.has_value() ? std::optional<double>(0.0) : std::nullopt;
                site->adp_iso.start_value = std::nullopt;
                site->adp_iso.start_uncertainty = std::nullopt;
            }
        }
    }
}

static void set_propagation_vectors_checked(Structure& s, std::vector<std::pair<std::string, std::string>> rows) {
    std::set<std::string> ids;
    for (const auto& [id, k] : rows) {
        if (id.empty() || !ids.insert(id).second) {
            throw std::invalid_argument("a propagation vector needs an id of its own; '" + id + "' is empty or taken");
        }
    }
    Structure trial = s;
    trial.magnetic.modify([&rows](MagneticDescription& magnetic) { magnetic.propagation_vectors = rows; });
    // crysta's one completion, on the structure as it would become (ADR-0137 B8): a refusal leaves the prior model.
    // A k with no operators yet has nothing to complete, but its values are still checked.
    if (trial.magnetic->operations.empty()) {
        check_magnetic_acceptance(trial);
    } else {
        try {
            complete_atom_site_moments(trial);
        } catch (const std::invalid_argument& error) {
            // A k this cell and group do not hold is set by the analysis instead (A10).
            throw std::invalid_argument(std::string(error.what()) + "; " + crysta::kMagneticAnalysisRoutes);
        }
    }
    detail::check_structure_mode_edit(s, trial);
    s = trial;  // Structure assigns by copy
    rekey_extracted_intensities(s);
}

namespace {

// Refuses a set of operations whose rotations do not keep this cell's metric, R^T G R = G, read by crysta's exact
// operator reader, so a sheared operation such as `-x-2y` keeps its coefficient.
void require_operations_keep_metric(const Cell& cell, const std::vector<std::pair<std::string, std::string>>& operations) {
    std::vector<std::string> triplets;
    triplets.reserve(operations.size());
    for (const auto& [id, xyz] : operations) {
        triplets.push_back(xyz);
    }
    crysta::check_cell_metric(triplets, {"x,y,z,+1"},
                              {cell.length_a.value, cell.length_b.value, cell.length_c.value, cell.angle_alpha.value,
                               cell.angle_beta.value, cell.angle_gamma.value});
}

}  // namespace

void set_magnetic_symmetry(Structure& s, std::vector<std::pair<std::string, std::string>> operations,
                           std::vector<std::pair<std::string, std::string>> centerings,
                           const std::optional<crysta::MagneticGroupName>& group) {
    if (operations.empty()) {
        throw std::invalid_argument("a magnetic structure needs at least the identity operator");
    }
    // A table edit keeps the group's names only while the operators are still exactly that group's table; otherwise the
    // symmetry comes from the operators alone and the names go (crysta's operator-defined symmetry).
    const auto triplets = [](const std::vector<std::pair<std::string, std::string>>& rows) {
        std::vector<std::string> out;
        out.reserve(rows.size());
        for (const auto& row : rows) {
            out.push_back(row.second);
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    const auto is_table = [&](const crysta::MagneticGroupName& named) {
        if (named.number_bns.empty()) {
            return false;
        }
        try {
            const crysta::MagneticSpaceGroupEntry& entry = crysta::magnetic_space_group(named.number_bns);
            std::vector<std::string> ops = entry.operations;
            std::vector<std::string> centring = entry.centerings;
            std::sort(ops.begin(), ops.end());
            std::sort(centring.begin(), centring.end());
            return ops == triplets(operations) && centring == triplets(centerings);
        } catch (const std::invalid_argument&) {
            return false;
        }
    };
    const auto rows = [](const std::vector<std::pair<std::string, std::string>>& named) {
        std::vector<std::string> out;
        out.reserve(named.size());
        for (const auto& row : named) out.push_back(row.second);
        return out;
    };
    // A type IV group keeps its names while crysta verifies the identity: another coset decomposition or order of the
    // same signed group is the same group. Types I-III keep today's row comparison.
    const auto verifies = [&](const crysta::MagneticGroupName& named) {
        if (named.number_bns.empty()) return false;
        std::string transform = "a,b,c;0,0,0";
        for (const auto& row : s.magnetic->transforms) {
            if (row.second.source == "BNS") transform = row.second.pp_abc;
        }
        try {
            return crysta::magnetic_group_verifies(rows(operations), rows(centerings),
                                                   crysta::magnetic_space_group(named.number_bns), transform);
        } catch (const std::invalid_argument&) {
            return false;
        }
    };
    const bool type_iv = crysta::holds_anti_translation(rows(operations), rows(centerings));
    const bool keeps_names = group.has_value() || (type_iv ? verifies(s.magnetic->group) : is_table(s.magnetic->group));
    const auto replace = [&](MagneticDescription& magnetic) {
        // A parent filled in from the old group goes, all of it, and admission fills it in from the new one.
        if (magnetic.derived.parent_inferred) {
            magnetic.parent.name_h_m_alt.clear();
            magnetic.parent.it_number.clear();
            magnetic.parent.reference_setting.clear();
            magnetic.derived.parent_inferred = false;
        }
        magnetic.operations = operations;
        magnetic.centerings = centerings;
        if (group) {
            // Names the program gives (a group picked by its number, a proposal) come from the table: derived, but the
            // number the user chose.
            if (!(*group == magnetic.group)) {
                magnetic.derived.set_names(*group);
                magnetic.derived.number_bns.clear();
            }
            magnetic.group = *group;
        } else if (!keeps_names) {
            magnetic.derived.set_names(crysta::MagneticGroupName{});
            magnetic.group = crysta::MagneticGroupName{};
        }
    };
    Structure trial = s;
    // A saved site symmetry and letter name the rows they were saved with, which new rows (another group or setting)
    // need not hold: each site's symmetry and letter are then derived again from its coordinates, crysta's for type IV
    // and the table's for types I-III.
    if (operations != s.magnetic->operations || centerings != s.magnetic->centerings) {
        for (const auto& site : trial.atom_sites) {
            if (!site->signed_site_symmetry.value().empty()) site->signed_site_symmetry = std::string();
            if (!site->wyckoff_letter.value().empty()) site->wyckoff_letter = std::string();
        }
    }
    trial.magnetic.modify(replace);
    // The family the new operations form, its table setting, letters and ties (edi ADR-0078), on every edit.
    (void)adopt_magnetic_family_setting(trial, true);
    // crysta's one acceptance rule, as a load applies it, on the structure as it would become: the
    // signed group, the exact family, k, the moment ties, the anisotropic refusal and the metric.
    // A chosen group is always held to the cell as it is now: the acceptance rule reads the cell through the nuclear
    // group's ties, which an edit the previous operators allowed may have left.
    if (group) {
        require_operations_keep_metric(s.cell, operations);
    }
    if (trial.magnetic->operations.empty()) check_magnetic_acceptance(trial);
    complete_atom_site_moments(trial);  // crysta's one completion (ADR-0137 B8); a refusal keeps the prior model
    if (project_holding(s) != nullptr) detail::check_structure_mode_edit(s, trial);
    s = trial;                          // Structure assigns by copy
    rekey_extracted_intensities(s);
}

// The transforms loop's BNS row set to `transform`: the replaced row keeps its id, a new one takes the first free
// number, so no two rows share an id.
static void set_bns_transform(MagneticDescription& magnetic, const std::string& transform) {
    bool kept = false;
    std::erase_if(magnetic.transforms, [&kept](const auto& row) {
        if (row.second.source != "BNS") return false;
        if (!kept) return !(kept = true);  // the first BNS row stays and keeps its id
        return true;
    });
    for (auto& row : magnetic.transforms) {
        if (row.second.source == "BNS") {
            row.second.pp_abc = transform;
            return;
        }
    }
    int next = 1;
    while (std::any_of(magnetic.transforms.begin(), magnetic.transforms.end(),
                       [&next](const auto& row) { return row.first == std::to_string(next); })) {
        ++next;
    }
    magnetic.transforms.push_back({std::to_string(next), crysta::MagneticTransform{transform, "BNS"}});
}

namespace {
// The UNI symbol of a magnetic group's point group, by the dictionary's rule (`_space_group_magn.point_group_name_UNI`):
// the space group's UNI symbol without its lattice, each screw axis as its rotation and each glide as a mirror. A type
// IV group, which has no UNI symbol, has its family's point group with 1', which its anti-translation gives.
std::string point_group_uni(const crysta::MagneticSpaceGroupEntry& entry) {
    const bool type_iv = entry.magnetic_type == 4 || entry.name_uni.empty();
    const std::string& symbol = type_iv ? entry.name_bns : entry.name_uni;
    if (symbol.empty() || std::string("PABCIFR").find(symbol.front()) == std::string::npos) return {};
    std::size_t start = 1;
    if (start + 1 < symbol.size() && symbol[start] == '_') start += 2;  // a BNS lattice subscript: one letter, P_S or C_c
    std::string out;
    for (std::size_t i = start; i < symbol.size(); ++i) {
        const char c = symbol[i];
        if (c == '_' && i + 1 < symbol.size() && std::isdigit(static_cast<unsigned char>(symbol[i + 1]))) {
            ++i;  // a screw's translation: 2_1 is the rotation 2
            continue;
        }
        if (type_iv && c == '\'') continue;
        out += std::string("abcnde").find(c) != std::string::npos ? 'm' : c;
    }
    if (type_iv) out += ".1'";
    return out;
}

crysta::MagneticGroupName group_name(const crysta::MagneticSpaceGroupEntry& entry) {
    crysta::MagneticGroupName name;
    name.number_bns = entry.number_bns;
    name.name_bns = entry.name_bns;
    name.number_og = entry.number_og;
    name.name_og = entry.name_og;
    name.name_uni = entry.name_uni;
    name.point_group_name_uni = point_group_uni(entry);
    return name;
}
}  // namespace

TableMagneticSymbols table_magnetic_symbols(const std::string& number_bns) {
    if (number_bns.empty()) return {};
    try {
        const crysta::MagneticSpaceGroupEntry& entry = crysta::magnetic_space_group(number_bns);
        return {entry.number_og, entry.name_og, entry.transform_bns_to_og, point_group_uni(entry)};
    } catch (const std::invalid_argument&) {
        return {};  // a number the table does not have gives nothing
    }
}

static void set_magnetic_space_group_checked(Structure& s, const std::string& number_bns) {
    const crysta::MagneticSpaceGroupEntry& entry = crysta::magnetic_space_group(number_bns);
    const auto numbered = [](const std::vector<std::string>& triplets) {
        std::vector<std::pair<std::string, std::string>> rows;
        rows.reserve(triplets.size());
        for (std::size_t i = 0; i < triplets.size(); ++i) {
            rows.emplace_back(std::to_string(i + 1), triplets[i]);
        }
        return rows;
    };
    const crysta::MagneticGroupName name = group_name(entry);
    // crysta A10: the group only within this structure's cell, through its held BNS transform, with its
    // propagation vectors and its atoms; a refusal names the reason and points to Crystal → Magnetic. The admitted
    // elements are the group in the structure's own setting, so the held transform stays. One proposal: the
    // group's elements in the held setting, assembled into the trial that crysta compares with the current
    // structure and that is then published.
    std::string transform = "a,b,c;0,0,0";
    for (const auto& row : s.magnetic->transforms) {
        if (row.second.source == "BNS" && !row.second.pp_abc.empty()) transform = row.second.pp_abc;
    }
    std::vector<std::string> elements;
    try {
        elements = crysta::magnetic_group_in_setting(entry, transform);
    } catch (const std::invalid_argument& e) {
        throw std::invalid_argument(entry.name_bns + " needs another magnetic cell: " + e.what() + "; " +
                                    crysta::kMagneticAnalysisRoutes);
    }
    Structure trial = s;
    set_magnetic_symmetry(trial, numbered(elements), numbered({"x,y,z,+1"}), name);
    // The checked, completed proposal is what is published.
    adopt_completed_structure(trial, crysta::admit_magnetic_edit(to_crysta_structure(s), to_crysta_structure(trial)));
    detail::check_structure_mode_edit(s, trial);
    s = trial;  // Structure assigns by copy
    rekey_extracted_intensities(s);
}

namespace {
// Try the BNS family first, then the parent's. Without either, the identity family can still be checked.
std::vector<int> family_numbers(const MagneticDescription& magnetic) {
    std::vector<int> numbers;
    const auto add = [&numbers](const std::string& text) {
        try {
            std::size_t used = 0;
            const int number = std::stoi(text, &used);
            if (used == text.size() && number >= 1 && number <= 230 &&
                std::find(numbers.begin(), numbers.end(), number) == numbers.end()) {
                numbers.push_back(number);
            }
        } catch (const std::exception&) {
        }
    };
    const std::string& bns = magnetic.group.number_bns;
    add(bns.substr(0, bns.find('.')));
    try {
        if (crysta::declares_magnetic_parent(magnetic.parent)) {
            const auto parent = crysta::parent_group_of(magnetic.parent);
            add(std::to_string(parent.it_number));
        } else if (bns.empty() && magnetic.parent.empty()) {
            numbers.push_back(1);
        }
    } catch (const std::invalid_argument&) {
        // A BNS family can still describe the child's own group.
    }
    return numbers;
}

std::string transform_to_standard(const crysta::SpaceGroup& group);

// Two setting transforms are the same setting: the same basis and the same origin within a lattice translation.
bool same_setting(const crysta::MagneticSettingTransform& first, const crysta::MagneticSettingTransform& second) {
    for (std::size_t i = 0; i < 9; ++i) {
        if (std::abs(first.basis[i] - second.basis[i]) > 1e-9) return false;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        const double step = first.origin[i] - second.origin[i];
        if (std::abs(step - std::round(step)) > 1e-9) return false;
    }
    return true;
}

// The BNS row's transform when it parses; a descriptive text row claims nothing.
std::optional<crysta::MagneticSettingTransform> claimed_setting(const MagneticDescription& magnetic) {
    for (const auto& row : magnetic.transforms) {
        if (row.second.source == "BNS") return crysta::parse_setting_transform(row.second.pp_abc);
    }
    return std::nullopt;
}

std::vector<std::string> texts(const std::vector<std::pair<std::string, std::string>>& rows) {
    std::vector<std::string> out;
    out.reserve(rows.size());
    for (const auto& row : rows) out.push_back(row.second);
    return out;
}

// The numbered BNS group, in the setting its transform claims, has exactly these operators.
bool claim_verified(const MagneticDescription& magnetic) {
    try {
        for (const auto& row : magnetic.transforms) {
            if (row.second.source == "BNS") {
                return crysta::magnetic_group_verifies(texts(magnetic.operations), texts(magnetic.centerings),
                                                       crysta::magnetic_space_group(magnetic.group.number_bns),
                                                       row.second.pp_abc);
            }
        }
    } catch (const std::invalid_argument&) {
        // A number outside the magnetic table.
    }
    return false;
}

// Find the table setting with these operations, matching the BNS transform when `as_claimed` is true.
// A setting absent from the table uses its supplied operators directly; the standard setting moved by the claimed
// transform counts as the table's (type I at a shifted origin). So does a setting whose transform differs from the
// claimed one by a symmetry of the group, as -a,-b,c for a,b,c in P4_2/nm'c': the two hold the same operators.
std::optional<SpaceGroupSettingName> family_setting(const MagneticDescription& magnetic, bool as_claimed) {
    const std::optional<crysta::MagneticSettingTransform> claimed = as_claimed ? claimed_setting(magnetic) : std::nullopt;
    const std::vector<SpaceGroupSettingName> settings = space_group_settings();
    for (const int number : family_numbers(magnetic)) {
        std::optional<SpaceGroupSettingName> equivalent;
        for (const SpaceGroupSettingName& setting : settings) {
            if (setting.it_number != number) {
                continue;
            }
            crysta::SpaceGroup group;
            try {
                group = crysta::space_group_from_file(
                    setting.name_h_m, setting.coord_system_code.empty() ? std::nullopt
                                                                        : std::optional<std::string>(setting.coord_system_code));
            } catch (const std::invalid_argument&) {
                continue;
            }
            if (crysta::operator_defined_symmetry(magnetic.operations, magnetic.centerings, group)) {
                // The table setting moved by the claimed BNS transform may hold them: type I at a shifted origin;
                // resolve_group moves the setting the same way.
                bool moved = false;
                if (claimed) {
                    try {
                        moved = !crysta::operator_defined_symmetry(magnetic.operations, magnetic.centerings,
                                                                   crysta::space_group_in_setting(group, *claimed));
                    } catch (const std::invalid_argument&) {
                    }
                }
                if (moved && setting.setting == 0) return setting;
                continue;
            }
            if (claimed) {
                const std::optional<crysta::MagneticSettingTransform> own =
                    crysta::parse_setting_transform(transform_to_standard(group));
                if (!own || !same_setting(*claimed, *own)) {
                    if (!equivalent) equivalent = setting;
                    continue;
                }
            }
            return setting;
        }
        if (equivalent && claim_verified(magnetic)) return equivalent;
    }
    return std::nullopt;
}
}  // namespace

bool bns_transform_consistent(const MagneticDescription& magnetic) {
    std::optional<crysta::MagneticSettingTransform> transform;
    std::string setting_text;
    for (const auto& row : magnetic.transforms) {
        if (row.second.source == "BNS") {
            setting_text = row.second.pp_abc;
            transform = crysta::parse_setting_transform(setting_text);
        }
    }
    const std::string& bns = magnetic.group.number_bns;
    if (!transform || magnetic.operations.empty() || bns.empty()) {
        return true;  // nothing a setting is claimed for, or descriptive text
    }
    // A claimed setting needs a well-formed BNS number, both halves whole digit strings and the family one of the
    // 230: a malformed one with a BNS transform is refused, never read by its numeric prefix.
    const std::size_t dot = bns.find('.');
    const auto digits = [](const std::string& text) {
        return !text.empty() && text.size() <= 6 &&
               std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    };
    if (dot == std::string::npos || !digits(bns.substr(0, dot)) || !digits(bns.substr(dot + 1))) {
        return false;
    }
    int number = 0;
    const char* first = bns.data();
    const char* last = bns.data() + dot;
    if (const auto [end, error] = std::from_chars(first, last, number);
        error != std::errc() || end != last || number < 1 || number > 230) {
        return false;
    }
    // The signed BNS setting can have a different origin from its ordinary family table.
    try {
        if (crysta::magnetic_group_verifies(texts(magnetic.operations), texts(magnetic.centerings),
                                            crysta::magnetic_space_group(bns), setting_text)) {
            return true;
        }
    } catch (const std::invalid_argument&) {
        // A number outside the magnetic table can still name an operators-only model.
    }
    for (const SpaceGroupSettingName& setting : space_group_settings()) {
        if (setting.it_number != number || setting.setting != 0) continue;
        try {
            const crysta::SpaceGroup claimed = crysta::space_group_in_setting(
                crysta::space_group_from_file(setting.name_h_m, setting.coord_system_code.empty()
                                                                    ? std::nullopt
                                                                    : std::optional<std::string>(setting.coord_system_code)),
                *transform);
            // Type IV and settings no table holds stay operators-only: no claim to check against.
            return !crysta::operator_defined_symmetry(magnetic.operations, magnetic.centerings, claimed) ||
                   !family_setting(magnetic, false).has_value();
        } catch (const std::invalid_argument&) {
            return false;
        }
    }
    return true;
}

namespace {
std::vector<std::pair<std::string, std::string>> magnetic_rows_in_setting(const std::vector<std::string>& rows,
                                                                          const crysta::MagneticSettingTransform& transform);
// A signed group as a set: every operation composed with every centring, translations in 24ths modulo the lattice.
using SignedKey = std::tuple<std::array<int, 9>, std::array<int, 3>, int>;
std::set<SignedKey> signed_group(const std::vector<std::string>& operations, const std::vector<std::string>& centerings) {
    std::set<SignedKey> out;
    const std::vector<std::string> shifts = centerings.empty() ? std::vector<std::string>{"x,y,z,+1"} : centerings;
    for (const std::string& operation_text : operations) {
        const crysta::MagneticOperation operation = crysta::parse_magnetic_operation(operation_text);
        for (const std::string& shift_text : shifts) {
            const crysta::MagneticOperation shift = crysta::parse_magnetic_operation(shift_text);
            std::array<int, 3> t{};
            for (std::size_t i = 0; i < 3; ++i) {
                const long steps = std::lround((operation.translation[i] + shift.translation[i]) * 24.0);
                t[i] = static_cast<int>(((steps % 24) + 24) % 24);
            }
            out.emplace(operation.rotation, t, operation.theta * shift.theta);
        }
    }
    return out;
}

// A magnetic structure without a BNS number names its group from its operations: the table group of its family that,
// in the held setting, has the same signed operations. Its names and the setting's transform are kept, so a save, which
// writes no `_space_group`, still carries the family. With a BNS number whose table group these operations are, the
// table fills only the names the file left empty, so the save carries the same identity.
void identify_magnetic_group(Structure& s, const SpaceGroupSettingName& setting) {
    const crysta::MagneticSpaceGroupEntry* numbered = nullptr;
    if (const std::string& bns = s.magnetic->group.number_bns; !bns.empty()) {
        try {
            numbered = &crysta::magnetic_space_group(bns);
        } catch (const std::invalid_argument&) {
            return;  // a number the table does not hold names nothing more
        }
    }
    crysta::SpaceGroup held;
    try {
        held = crysta::space_group_from_file(setting.name_h_m, setting.coord_system_code.empty()
                                                                   ? std::nullopt
                                                                   : std::optional<std::string>(setting.coord_system_code));
    } catch (const std::invalid_argument&) {
        return;
    }
    const std::string transform = transform_to_standard(held);
    const std::optional<crysta::MagneticSettingTransform> parsed = crysta::parse_setting_transform(transform);
    if (!parsed) return;
    std::set<SignedKey> own;
    try {
        own = signed_group(texts(s.magnetic->operations), texts(s.magnetic->centerings));
    } catch (const std::invalid_argument&) {
        return;
    }
    if (numbered != nullptr) {
        // In the setting the group was accepted in: the claimed BNS transform when it gives one (a type I group at a
        // shifted origin, family_setting), else the held setting's own.
        std::vector<crysta::MagneticSettingTransform> settings{*parsed};
        if (const auto claimed = claimed_setting(s.magnetic)) settings.insert(settings.begin(), *claimed);
        const auto same = [&](const crysta::MagneticSettingTransform& in) {
            try {
                return signed_group(texts(magnetic_rows_in_setting(numbered->operations, in)),
                                    texts(magnetic_rows_in_setting(numbered->centerings, in))) == own;
            } catch (const std::invalid_argument&) {
                return false;
            }
        };
        if (std::none_of(settings.begin(), settings.end(), same)) return;
        const crysta::MagneticGroupName table = group_name(*numbered);
        s.magnetic.modify([&table](MagneticDescription& magnetic) {
            crysta::MagneticGroupName& name = magnetic.group;
            crysta::MagneticGroupName& derived = magnetic.derived;
            for (const auto& [kept, from, filled] : {
                     std::tuple{&name.name_bns, &table.name_bns, &derived.name_bns},
                     std::tuple{&name.name_uni, &table.name_uni, &derived.name_uni},
                     std::tuple{&name.number_og, &table.number_og, &derived.number_og},
                     std::tuple{&name.name_og, &table.name_og, &derived.name_og},
                     std::tuple{&name.point_group_name_uni, &table.point_group_name_uni, &derived.point_group_name_uni}}) {
                if (kept->empty()) *kept = *filled = *from;
            }
        });
        return;
    }
    const std::string family = std::to_string(setting.it_number) + ".";
    for (const crysta::MagneticSpaceGroupEntry& entry : crysta::magnetic_space_groups()) {
        if (entry.number_bns.rfind(family, 0) != 0 || entry.magnetic_type == 4) continue;
        try {
            if (signed_group(texts(magnetic_rows_in_setting(entry.operations, *parsed)),
                             texts(magnetic_rows_in_setting(entry.centerings, *parsed))) != own) {
                continue;
            }
        } catch (const std::invalid_argument&) {
            continue;
        }
        const crysta::MagneticGroupName name = group_name(entry);
        s.magnetic.modify([&name, &transform](MagneticDescription& magnetic) {
            // The table names the group the operations are; every name the file gave stays, and only the ones it left
            // out are filled, and marked derived.
            crysta::MagneticGroupName& group = magnetic.group;
            crysta::MagneticGroupName& derived = magnetic.derived;
            for (const auto& [kept, from, filled] : {
                     std::tuple{&group.number_bns, &name.number_bns, &derived.number_bns},
                     std::tuple{&group.name_bns, &name.name_bns, &derived.name_bns},
                     std::tuple{&group.name_uni, &name.name_uni, &derived.name_uni},
                     std::tuple{&group.number_og, &name.number_og, &derived.number_og},
                     std::tuple{&group.name_og, &name.name_og, &derived.name_og},
                     std::tuple{&group.point_group_name_uni, &name.point_group_name_uni, &derived.point_group_name_uni}}) {
                if (kept->empty()) *kept = *filled = *from;
            }
            set_bns_transform(magnetic, transform);
        });
        return;
    }
}
}  // namespace

namespace {
// A group's elements by kind, its translations aside: how many elements of each determinant, trace and time sign.
using PointGroupKinds = std::map<std::tuple<int, int, int>, int>;
PointGroupKinds point_group_kinds(const std::set<SignedKey>& group) {
    std::set<std::pair<std::array<int, 9>, int>> elements;
    for (const auto& [rotation, translation, theta] : group) elements.emplace(rotation, theta);
    PointGroupKinds kinds;
    for (const auto& [r, theta] : elements) {
        const int det = r[0] * (r[4] * r[8] - r[5] * r[7]) - r[1] * (r[3] * r[8] - r[5] * r[6]) + r[2] * (r[3] * r[7] - r[4] * r[6]);
        ++kinds[{det, r[0] + r[4] + r[8], theta}];
    }
    return kinds;
}
}  // namespace

std::string point_group_from_operators(const Structure& structure) {
    if (structure.magnetic->operations.empty()) return {};
    PointGroupKinds own;
    try {
        own = point_group_kinds(signed_group(texts(structure.magnetic->operations), texts(structure.magnetic->centerings)));
    } catch (const std::invalid_argument&) {
        return {};
    }
    // Every table group's kinds, worked out once.
    static const std::vector<std::pair<PointGroupKinds, std::string>> table = [] {
        std::vector<std::pair<PointGroupKinds, std::string>> out;
        for (const crysta::MagneticSpaceGroupEntry& entry : crysta::magnetic_space_groups()) {
            try {
                out.emplace_back(point_group_kinds(signed_group(entry.operations, entry.centerings)), point_group_uni(entry));
            } catch (const std::invalid_argument&) {
            }
        }
        return out;
    }();
    std::string found;
    for (const auto& [kinds, symbol] : table) {
        if (kinds != own || symbol.empty()) continue;
        if (!found.empty() && found != symbol) return {};  // two point groups of one kind count: no single name
        found = symbol;
    }
    return found;
}

void identify_declared_magnetic_family(Structure& s) {
    // A file that declares `_space_group` for a magnetic structure without a BNS number: the declared table setting is
    // its family, whatever its parent says, so the group is named from it before a save drops the declaration.
    if (s.magnetic->operations.empty() || !s.magnetic->group.number_bns.empty() || !s.magnetic->space_group_declared) return;
    crysta::SpaceGroup held;
    try {
        held = resolve_group(s);
    } catch (const std::invalid_argument&) {
        return;
    }
    if (crysta::operator_defined_symmetry(s.magnetic->operations, s.magnetic->centerings, held)) return;
    SpaceGroupSettingName setting;
    setting.it_number = held.it_number;
    setting.name_h_m = s.space_group.name_h_m;
    setting.coord_system_code = s.space_group.coord_system_code;
    identify_magnetic_group(s, setting);
}

bool adopt_magnetic_family_setting(Structure& s, bool after_edit) {
    if (s.magnetic->operations.empty()) {
        return false;
    }
    const std::optional<SpaceGroupSettingName> setting = family_setting(s.magnetic, true);
    if (!setting) {
        // Type IV, or a setting no table holds: the symmetry comes from the operators (held under P 1, no letters).
        s.space_group.name_h_m = "P 1";
        s.space_group.coord_system_code = "";
        s.magnetic.modify([](MagneticDescription& magnetic) { magnetic.space_group_declared = false; });
        // A type IV structure's letters are crysta's, restored from the file or derived by its completion: edi neither
        // clears nor infers them. The operators-only mode of types I-III takes none.
        std::vector<std::string> operations;
        std::vector<std::string> centerings;
        for (const auto& [id, xyz] : s.magnetic->operations) operations.push_back(xyz);
        for (const auto& [id, xyz] : s.magnetic->centerings) centerings.push_back(xyz);
        bool type_iv = false;
        try {
            type_iv = crysta::holds_anti_translation(operations, centerings);
        } catch (const std::invalid_argument&) {
            type_iv = false;  // rows that do not parse are refused by the acceptance rule; they take no letter here
        }
        if (!type_iv) {
            for (const auto& site : s.atom_sites) {
                site->wyckoff_letter = "";
            }
        }
        return false;
    }
    s.space_group.name_h_m = setting->name_h_m;
    s.space_group.coord_system_code = setting->coord_system_code;
    identify_magnetic_group(s, *setting);
    s.magnetic.modify([&setting, after_edit](MagneticDescription& magnetic) {
        magnetic.space_group_declared = true;
        // An edit can supply a parent for a new group. A loaded file keeps only its declared parent.
        if (after_edit && !crysta::declares_magnetic_parent(magnetic.parent) &&
            magnetic.parent.reference_structure.empty()) {
            magnetic.parent.name_h_m_alt = setting->name_h_m;
            magnetic.parent.it_number = std::to_string(setting->it_number);
            magnetic.derived.parent_inferred = true;
            // Its setting too, which the name alone may not tell (R 3 names a hexagonal and a rhombohedral one): a
            // save writes it, so a project read back keeps it.
            if (!setting->coord_system_code.empty())
                magnetic.parent.reference_setting = std::to_string(setting->it_number) + ":" + setting->coord_system_code;
        }
    });
    // The letters from the table again: every site's after an edit changed the setting, a missing one after a read.
    for (const auto& site : s.atom_sites) {
        if (after_edit || site->wyckoff_letter.value().empty() || site->wyckoff_letter.value() == ".") {
            try {
                site->wyckoff_letter = detail::inferred_wyckoff_letter(s, *site);
            } catch (const std::invalid_argument&) {
                site->wyckoff_letter = "";  // a cell the matcher cannot read keeps the site general
            }
        }
    }
    return true;
}

void set_site_type(Structure& s, AtomSite& site, const std::string& type_symbol) {
    site.type_symbol = type_symbol;
    if (crysta::magnetic_ions_for_type(type_symbol).empty()) {
        for (std::size_t row = 0; row < s.atom_site_moment.size(); ++row) {
            if (s.atom_site_moment[row]->id.value() == site.id.value()) {
                s.atom_site_moment.erase_at(row);
                break;
            }
        }
    }
    for (std::size_t row = s.magnetic_form_factors.size(); row-- > 0;) {
        const std::string element = s.magnetic_form_factors[row]->id.value();
        if (std::none_of(s.atom_sites.begin(), s.atom_sites.end(),
                         [&element](const auto& other) { return other->type_symbol.value() == element; })) {
            s.magnetic_form_factors.erase_at(row);
        }
    }
    // The element's default ion may carry fewer terms than the old one.
    fix_unusable_coefficients(s, type_symbol);
}

void fix_unusable_coefficients(Structure& s, const std::string& type_symbol) {
    for (const auto& item : s.magnetic_form_factors) {
        MagneticFormFactor& row = *item;
        if (row.id.value() != type_symbol) continue;
        std::size_t used = 0;
        try {
            used = crysta::magnetic_coefficients_used(row.approximation.value());
        } catch (const std::invalid_argument&) {
            return;  // an approximation crysta refuses is reported where it is used
        }
        std::array<bool, 3> carried{true, true, true};
        bool given = false;
        for (const auto& [symbol, coefficients] : s.magnetic->radial_coefficients) {
            if (symbol != type_symbol) continue;
            const auto whole = [&coefficients](std::size_t term) {
                return std::all_of(coefficients.values.begin() + static_cast<std::ptrdiff_t>(8 * term),
                                   coefficients.values.begin() + static_cast<std::ptrdiff_t>(8 * term + 7),
                                   [](const std::string& value) { return !value.empty(); });
            };
            if (whole(0)) {
                given = true;
                for (std::size_t n = 0; n < 3; ++n) carried[n] = whole(n + 1);
            }
        }
        if (!given) {
            const std::string ion = row.ion.value().empty() ? crysta::magnetic_type_ion(type_symbol) : row.ion.value();
            try {
                carried = crysta::magnetic_ion_table(ion).has;
            } catch (const std::invalid_argument&) {
            }
        }
        const std::vector<Parameter*> coefficients = row.parameters();
        for (std::size_t n = 0; n < coefficients.size(); ++n) {
            if ((n >= used || !carried[n]) && coefficients[n]->free.get()) coefficients[n]->free = false;
        }
        return;
    }
}

bool structure_magnetic(const Structure& s) {
    // A file holding moments without magnetic operators is shown as Magnetic too, so its moments stay visible.
    return !s.magnetic->operations.empty() || !s.atom_site_moment.empty();
}

namespace {

struct ModeFamily {
    std::string_view token;
    const char* type = nullptr;
    crysta::ModeType native;
};

constexpr std::array kModeFamilies{
    ModeFamily{"displ", "displacive", crysta::ModeType::Displacive},
    ModeFamily{"occ", "occupancy", crysta::ModeType::Occupational},
    ModeFamily{"strain", "strain", crysta::ModeType::Strain},
    ModeFamily{"mag", "magnetic", crysta::ModeType::Magnetic},
};

void sync_mode_family_selection(Structure& s) {
    s.mode_families.clear();
    for (const auto& family : kModeFamilies) {
        if (std::ranges::any_of(s.mode_amplitudes, [&family](const auto& row) { return row->type() == family.type; })) {
            s.mode_families.emplace_back(family.token);
        }
    }
}

crysta::ModeType mode_type_of(const std::string& type) {
    if (type == "displacive") return crysta::ModeType::Displacive;
    if (type == "occupancy") return crysta::ModeType::Occupational;
    if (type == "strain") return crysta::ModeType::Strain;
    if (type == "magnetic") return crysta::ModeType::Magnetic;
    throw std::invalid_argument("no mode type '" + type + "': magnetic, displacive, occupancy or strain");
}

const ParameterSpec* amplitude_spec_of(const std::string& type) {
    if (type == "magnetic") return &spec::iso_magneticmode_value;
    if (type == "occupancy") return &spec::iso_occupancymode_value;
    if (type == "strain") return &spec::iso_strainmode_value;
    return &spec::iso_displacivemode_value;
}

bool distortion_declaration(const crysta::KeptDeclaration& declaration, std::string_view family) {
    return std::ranges::any_of(declaration.names, [family](const std::string& name) {
        if (!family.empty()) return crysta::is_distortion_family_name(family, name);
        return std::ranges::any_of(distortion_mode_types(), [&name](const std::string& type) {
            return crysta::is_distortion_family_name(type, name);
        });
    });
}

bool keep_zero_mode_count(const crysta::KeptDeclaration& declaration, const crysta::Structure& built) {
    if (declaration.loop || declaration.names.size() != 1 || declaration.rows.size() != 1 ||
        declaration.rows.front().size() != 1) {
        return false;
    }
    std::string name = declaration.names.front();
    name = ascii_lower(std::move(name));
    return std::ranges::any_of(distortion_mode_types(), [&](const std::string& type) {
        if (name != "_iso_" + type + "mode_number" || built.distortion_modes.get().contains(type)) {
            return false;
        }
        const std::string value = crysta::kept_token_value(declaration.rows.front().front()).value;
        return !value.empty() && value.find_first_not_of('0') == std::string::npos;
    });
}

// The typed copy's amplitude rows, as the host keys them: a magnetic family's first (`magnetic.<number>`), then the
// displacive, occupancy and strain families' (`<type>.<number>`).
std::vector<std::pair<std::string, const crysta::Parameter*>> amplitude_rows_of(const crysta::Structure& built) {
    std::vector<std::pair<std::string, const crysta::Parameter*>> out;
    for (const crysta::SymmetryModeAmplitude& row : built.mode_amplitudes) {
        out.emplace_back("magnetic." + row.id.value(), &row.value);
    }
    for (const crysta::SymmetryModeAmplitude& row : built.distortion_amplitudes) {
        if (rotational_row(row.id.value())) continue;  // kept as the file's text, listed read-only
        out.emplace_back(row.id.value(), &row.value);
    }
    return out;
}

// A new decomposition numbers its own columns, so even the same IDs denote new parameters.
void adopt_amplitude_rows(Structure& s, const crysta::Structure& built, const std::string& family = {}) {
    for (std::size_t i = s.mode_amplitudes.size(); i > 0; --i) {
        if (family.empty() || s.mode_amplitudes[i - 1]->type() == family) {
            s.mode_amplitudes.erase_at(i - 1);
        }
    }
    const std::string prefix = family + ".";
    for (const auto& [id, from] : amplitude_rows_of(built)) {
        if (!family.empty() && !id.starts_with(prefix)) continue;
        ModeAmplitude added;
        added.id = id;
        added.value.spec = amplitude_spec_of(added.type());
        added.value.value = from->value();
        added.value.uncertainty = from->uncertainty();
        added.value.free = from->free();
        s.mode_amplitudes.push_back(added);
    }
}

// The host's family text replaced by the copy's typed families, every other `_iso_` declaration kept.
void adopt_family_text(Structure& s, const crysta::Structure& built, std::string_view family = {}) {
    std::vector<crysta::KeptDeclaration> kept;
    for (const crysta::KeptDeclaration& declaration : s.magnetic->kept_iso) {
        const bool replaced = family.empty()
            ? std::ranges::any_of(built.distortion_modes.get(), [&declaration](const auto& typed) {
                return distortion_declaration(declaration, typed.first);
            })
            : distortion_declaration(declaration, family);
        if (!replaced || keep_zero_mode_count(declaration, built)) kept.push_back(declaration);
    }
    const std::string text = crysta::distortion_family_text(built);
    if (family.empty() && text.find("_iso_rotationalmode_ID") != std::string::npos) {
        std::erase_if(kept, [](const crysta::KeptDeclaration& declaration) {
            return std::all_of(declaration.names.begin(), declaration.names.end(),
                               [](const std::string& name) { return name.starts_with("_iso_rotationalmode_"); });
        });
    }
    if (!text.empty()) {
        for (crysta::KeptDeclaration& declaration : crysta::kept_iso_declarations_of("data_modes\n" + text)) {
            if (family.empty() || distortion_declaration(declaration, family)) {
                kept.push_back(std::move(declaration));
            }
        }
    }
    if (kept != s.magnetic->kept_iso) {
        s.magnetic.modify([&kept](MagneticDescription& magnetic) { magnetic.kept_iso = std::move(kept); });
    }
}

}  // namespace

const std::vector<std::string>& distortion_mode_types() {
    static const std::vector<std::string> kTypes{"displacive", "occupancy", "strain"};
    return kTypes;
}

static void read_mode_amplitude_rows(Structure& s, bool infer_families) {
    if (!s.magnetic->kept_iso.empty() || !s.mode_amplitudes.empty()) {
        s.mode_amplitudes.clear();
        adopt_amplitude_rows(s, to_crysta_structure(s, StructureModes::All, infer_families));
    }
    sync_mode_family_selection(s);
}

void sync_mode_amplitudes(Structure& s) {
    read_mode_amplitude_rows(s, true);
}

bool follow_mode_amplitudes(Structure& s) {
    if (s.mode_amplitudes.empty()) return false;
    for (const auto& row : s.mode_amplitudes) {
        check_finite_mode_amplitude(row->value.spec, row->value.value.get());
    }
    const crysta::Structure built = to_crysta_structure(s);
    bool changed = false;
    const auto take = [&changed](Parameter& to, const crysta::Parameter& from) {
        if (to.value.get() != from.value()) {
            to.value = from.value();
            changed = true;
        }
    };
    // A magnetic family's moments are the ones its amplitudes give; an amplitude crysta refuses left them as they were.
    for (const crysta::SymmetryModeAmplitude& row : built.mode_amplitudes) {
        for (const auto& item : s.mode_amplitudes) {
            if (item->id.value() != "magnetic." + row.id.value()) continue;
            const double wanted = item->value.value.get();
            if (std::abs(wanted - row.value.value()) > 1e-9 * std::max(1.0, std::abs(wanted))) {
                throw std::invalid_argument("magnetic mode " + row.id.value() + " cannot take the amplitude " +
                                            std::to_string(wanted));
            }
        }
    }
    // Likewise each distortion amplitude must be the one the copy holds; one crysta refused is raised.
    for (const auto& item : s.mode_amplitudes) {
        if (item->id.value().starts_with("magnetic.")) continue;
        const double wanted = item->value.value.get();
        const auto row = std::find_if(built.distortion_amplitudes.begin(), built.distortion_amplitudes.end(),
                                      [&item](const crysta::SymmetryModeAmplitude& r) { return r.id.value() == item->id.value(); });
        if (row == built.distortion_amplitudes.end() ||
            std::abs(wanted - row->value.value()) > 1e-9 * std::max(1.0, std::abs(wanted))) {
            throw std::invalid_argument("mode " + item->id.value() + " cannot take the amplitude " + std::to_string(wanted));
        }
    }
    if (!built.mode_amplitudes.empty()) {
        for (const crysta::AtomSiteMoment& row : built.atom_site_moment) {
            for (const auto& item : s.atom_site_moment) {
                if (item->id.value() != row.site_id.value()) continue;
                take(item->crystalaxis_x, row.moment[0]);
                take(item->crystalaxis_y, row.moment[1]);
                take(item->crystalaxis_z, row.moment[2]);
            }
        }
    }
    if (built.distortion_amplitudes.empty()) return changed;
    for (const crysta::AtomSite& site : built.atom_sites) {
        for (const auto& item : s.atom_sites) {
            if (item->id.value() != site.site_id.value()) continue;
            take(item->fract_x, site.fract[0]);
            take(item->fract_y, site.fract[1]);
            take(item->fract_z, site.fract[2]);
            take(item->occupancy, site.occupancy);
        }
    }
    Parameter* const cell[6] = {&s.cell.length_a,    &s.cell.length_b,   &s.cell.length_c,
                                &s.cell.angle_alpha, &s.cell.angle_beta, &s.cell.angle_gamma};
    for (std::size_t k = 0; k < 6 && k < built.cell.parameters.size(); ++k) take(*cell[k], built.cell.parameters[k]);
    const auto before = s.magnetic->kept_iso;
    adopt_family_text(s, built);
    return changed || before != s.magnetic->kept_iso;
}

ModeLabelParts split_mode_label(std::string_view label) {
    ModeLabelParts parts;
    parts.mode = label;
    const auto k_start = label.find('[');
    const auto k_end = label.find(']');
    if (k_start == std::string_view::npos || k_end == std::string_view::npos || k_end < k_start) return parts;
    const auto open = label.find('(', k_end);
    if (open == std::string_view::npos || open == k_end + 1) return parts;
    std::size_t close = open;
    for (int depth = 0; close < label.size(); ++close) {
        depth += label[close] == '(' ? 1 : label[close] == ')' ? -1 : 0;
        if (depth == 0) break;
    }
    if (close == label.size()) return parts;
    std::size_t rest = close + 1;
    if (rest < label.size() && label[rest] == '[') {
        const auto site_end = label.find(']', rest);
        if (site_end == std::string_view::npos || site_end + 1 == label.size()) return parts;
        const auto site = label.substr(rest + 1, site_end - rest - 1);
        const auto colon = site.find(':');
        parts.site = site.substr(0, colon);
        if (colon != std::string_view::npos) {
            const auto details = site.substr(colon + 1);
            parts.wyckoff = details.substr(0, details.find(':'));
        }
        rest = site_end + 1;
    }
    if (rest == label.size()) return parts;
    parts.parent = label.substr(0, k_start);
    parts.k = label.substr(k_start + 1, k_end - k_start - 1);
    parts.irrep = label.substr(k_end + 1, open - k_end - 1);
    parts.direction = label.substr(open, close - open + 1);
    parts.mode = label.substr(rest);
    return parts;
}

namespace {
template <class Row>
void read_mode_label(Row& row) {
    ModeLabelParts parts = split_mode_label(row.label);
    if (!parts.irrep.empty()) {
        row.irrep = std::move(parts.irrep);
        row.direction = std::move(parts.direction);
    }
    row.short_name = std::move(parts.mode);
}
}  // namespace

std::vector<DistortionModeRow> distortion_mode_rows(const Structure& s) {
    std::vector<DistortionModeRow> out;
    if (s.mode_amplitudes.empty()) return out;
    const crysta::Structure built = to_crysta_structure(s);
    for (const auto& [type, family] : built.distortion_modes.get()) {
        const auto& labels = type == "displacive"  ? built.iso_displacive_modes.get()
                             : type == "occupancy" ? built.iso_occupancy_modes.get()
                                                   : built.iso_strain_modes.get();
        for (std::size_t p = 0; p < family.columns.size(); ++p) {
            DistortionModeRow row;
            row.type = type;
            row.number = std::to_string(p + 1);
            row.id = type + "." + row.number;
            row.label = p < labels.size() ? labels[p].second.label : std::string();
            read_mode_label(row);
            for (std::size_t t = 0; t < family.targets.size() && t < family.columns[p].size(); ++t) {
                const std::string& site = family.targets[t].first;
                if (site.empty() || std::abs(family.columns[p][t]) < 1e-12) continue;
                if (std::find(row.sites.begin(), row.sites.end(), site) == row.sites.end()) row.sites.push_back(site);
            }
            for (const auto& item : s.mode_amplitudes) {
                if (item->id.value() == row.id) row.amplitude = &item->value;
            }
            out.push_back(std::move(row));
        }
    }
    return out;
}

namespace {
bool magnetic_family_declaration(const crysta::KeptDeclaration& declaration) {
    return std::ranges::any_of(declaration.names, [](std::string name) {
        name = ascii_lower(std::move(name));
        for (const std::string_view prefix : {"_iso_magneticmode", "_iso_deltamoment", "_iso_moment"}) {
            if (name.starts_with(prefix)) return true;
        }
        return false;
    });
}

// The host's magnetic family text replaced by the copy's, every other `_iso_` declaration kept.
void adopt_magnetic_family_text(Structure& s, const crysta::Structure& built,
                                bool cleared_family = false) {
    if (built.mode_amplitudes.empty() && !cleared_family) return;
    std::vector<crysta::KeptDeclaration> kept;
    for (const crysta::KeptDeclaration& declaration : s.magnetic->kept_iso) {
        if (!magnetic_family_declaration(declaration)) kept.push_back(declaration);
    }
    if (!built.mode_amplitudes.empty()) {
        const std::string text = crysta::stored_symmetry_mode_family_text(built);
        for (crysta::KeptDeclaration& declaration : crysta::kept_iso_declarations_of("data_modes\n" + text)) {
            kept.push_back(std::move(declaration));
        }
    }
    if (kept != s.magnetic->kept_iso || s.magnetic->mode_family_refused ||
        built.iso_magnetic_mode_matrix.get() != s.magnetic->mode_family_matrix ||
        built.iso_mode_cell.get() != s.magnetic->mode_family_cell) {
        s.magnetic.modify([&](MagneticDescription& magnetic) {
            magnetic.kept_iso = std::move(kept);
            magnetic.mode_family_matrix = built.iso_magnetic_mode_matrix.get();
            magnetic.mode_family_cell = built.iso_mode_cell.get();
            magnetic.mode_family_refused = false;
        });
    }
}

// What a conversion moves, as the copy has it: the coordinates, occupancies, cell and moments with their
// uncertainties. Converting to atom-based gives the targets the uncertainties crysta carries from the amplitudes;
// converting to mode-based can place a site at an equivalent position, which the next rebuild then starts from.
void adopt_targets(Structure& s, const crysta::Structure& built, crysta::ModeType mode) {
    const auto take = [](Parameter& to, const crysta::Parameter& from) {
        if (to.value.get() != from.value()) to.value = from.value();
        if (to.uncertainty.get() != from.uncertainty()) to.uncertainty = from.uncertainty();
        if (to.start_value.get()) to.start_value = std::nullopt;
        if (to.start_uncertainty.get()) to.start_uncertainty = std::nullopt;
    };
    if (mode == crysta::ModeType::Displacive || mode == crysta::ModeType::Occupational) {
        for (const crysta::AtomSite& site : built.atom_sites) {
            for (const auto& item : s.atom_sites) {
                if (item->id.value() != site.site_id.value()) continue;
                if (mode == crysta::ModeType::Displacive) {
                    take(item->fract_x, site.fract[0]);
                    take(item->fract_y, site.fract[1]);
                    take(item->fract_z, site.fract[2]);
                } else {
                    take(item->occupancy, site.occupancy);
                }
            }
        }
    } else if (mode == crysta::ModeType::Strain) {
        const auto cell = s.cell.parameters();
        for (std::size_t k = 0; k < cell.size() && k < built.cell.parameters.size(); ++k) {
            take(*cell[k], built.cell.parameters[k]);
        }
    } else {
        for (const crysta::AtomSiteMoment& row : built.atom_site_moment) {
            for (const auto& item : s.atom_site_moment) {
                if (item->id.value() != row.site_id.value()) continue;
                take(item->crystalaxis_x, row.moment[0]);
                take(item->crystalaxis_y, row.moment[1]);
                take(item->crystalaxis_z, row.moment[2]);
                // The amplitudes set the components. A spherical input would overwrite them on reopen.
                if (item->spherical_form.get()) item->spherical_form = false;
                for (auto* parameter : item->spherical_parameters()) {
                    if (parameter->start_value.get()) parameter->start_value = std::nullopt;
                    if (parameter->start_uncertainty.get()) parameter->start_uncertainty = std::nullopt;
                }
            }
        }
    }
}

// The working copy has already accepted the decomposition before a live row or a relation changes.
void adopt_mode_basis(Structure& s, const crysta::Structure& built, crysta::ModeType mode, const std::string& family) {
    detail::discard_mode_relations(s, family);
    adopt_targets(s, built, mode);
    if (mode == crysta::ModeType::Magnetic) {
        adopt_magnetic_family_text(s, built);
    } else {
        adopt_family_text(s, built, family);
    }
    adopt_amplitude_rows(s, built, family);
}

std::map<std::string, std::string> saved_mode_references(const Structure& s) {
    return crysta::suspended_mode_references(s.magnetic->kept_iso);
}

void save_mode_references(Structure& s, const std::map<std::string, std::string>& references) {
    s.magnetic.modify([&](MagneticDescription& magnetic) {
        crysta::set_suspended_mode_references(magnetic.kept_iso, references);
    });
}

bool declares_family(const crysta::KeptDeclaration& item, const ModeFamily& family) {
    return family.native == crysta::ModeType::Magnetic
        ? magnetic_family_declaration(item) : distortion_declaration(item, family.type);
}

}  // namespace

void set_structure_mode_families(Structure& s, const std::vector<std::string>& families,
                                 std::vector<std::string>* changed_references) {
    const auto contains = [](const auto& list, std::string_view family) {
        return std::ranges::find(list, family) != list.end();
    };
    for (const auto& token : families) {
        if (std::ranges::find(kModeFamilies, token, &ModeFamily::token) == kModeFamilies.end()) {
            throw std::invalid_argument("Unknown mode family '" + token + "'");
        }
    }
    if (contains(families, "mag") && !structure_magnetic(s)) {
        throw std::invalid_argument("Magnetic modes require a magnetic structure");
    }
    std::vector<std::string> selected;
    std::vector<ModeFamily> changed;
    for (const auto& family : kModeFamilies) {
        const bool enabled = contains(families, family.token);
        if (enabled) selected.emplace_back(family.token);
        if (enabled != contains(s.mode_families, family.token)) changed.push_back(family);
    }
    if (changed.empty()) return;

    Structure trial = s;
    auto built = to_crysta_structure(s);
    auto references = saved_mode_references(s);
    for (const auto& family : changed) {
        if (contains(selected, family.token)) continue;
        if (family.native == crysta::ModeType::Magnetic) adopt_magnetic_family_text(trial, built);
        else adopt_family_text(trial, built, family.type);
        // The serialized basis and its signed coefficients stay held while its targets are editable.
        built.kept_iso.modify([&](auto& kept) {
            for (const auto& item : trial.magnetic->kept_iso) {
                if (declares_family(item, family)) kept.push_back(item);
            }
        });
        crysta::clear_distortion_modes(built, family.native);
        references[std::string(family.token)] = crysta::mode_reference_signature(built, family.native);
        std::erase(trial.mode_families, family.token);
    }
    std::vector<std::string> rebased;
    for (const auto& family : changed) {
        if (!contains(selected, family.token)) continue;
        trial.mode_families.emplace_back(family.token);
        const auto reference = references.find(std::string(family.token));
        const auto reference_change = reference == references.end() ? crysta::ModeReferenceChange::Basis
            : crysta::compare_mode_reference(built, family.native, reference->second);
        if (reference != references.end()) {
            const auto selection = saved_mode_families(trial);
            built.kept_iso.modify([&](auto& kept) {
                std::erase_if(kept, [&](const auto& item) { return item.names == selection.names; });
                kept.push_back(selection);
            });
        }
        if (reference_change != crysta::ModeReferenceChange::Basis) {
            if (family.native == crysta::ModeType::Magnetic) {
                if (const auto refusal = crysta::type_kept_symmetry_mode_family(built, true)) {
                    throw std::invalid_argument(*refusal);
                }
            } else {
                crysta::type_kept_distortion_families(built);
            }
            if (reference_change == crysta::ModeReferenceChange::Uncertainty) {
                crysta::refresh_mode_uncertainties(built, family.native);
            }
        } else {
            if (family.native == crysta::ModeType::Magnetic && reference != references.end()) {
                crysta::rebase_suspended_magnetic_modes(built);
            } else {
                crysta::decompose_authored_distortion(built, family.native);
            }
            if (reference != references.end()) rebased.emplace_back(family.token);
        }
        if (reference != references.end()) references.erase(reference);
        const std::string prefix = std::string(family.type) + ".";
        const bool has_modes = family.native == crysta::ModeType::Magnetic ? !built.mode_amplitudes.empty()
            : std::ranges::any_of(built.distortion_amplitudes, [&prefix](const auto& row) {
                return row.id.value().starts_with(prefix);
            });
        if (!has_modes) throw std::invalid_argument(std::string("This group has no ") + family.type + " modes");
    }

    // Prepare the result and check it with the relations that will still exist after the edit.
    trial.mode_families = std::move(selected);
    save_mode_references(trial, references);
    for (const auto& family : changed) {
        if (contains(trial.mode_families, family.token)) {
            adopt_mode_basis(trial, built, family.native, family.type);
        } else {
            detail::discard_mode_relations(trial, family.type);
            adopt_targets(trial, built, family.native);
            adopt_amplitude_rows(trial, built, family.type);
        }
    }
    const auto discard_changed = [&changed](Structure& item) {
        for (const auto& family : changed) detail::discard_mode_relations(item, family.type);
    };
    check_structure_mode_candidate(s, trial, discard_changed);

    // Keep the other families' live amplitude rows, including their fit history and table identity.
    const auto family_changed = [&changed](const ModeAmplitude& row) {
        return std::ranges::any_of(changed, [&row](const ModeFamily& family) { return row.type() == family.type; });
    };
    std::vector<ItemVec<ModeAmplitude>::Ptr> rows;
    for (const auto& row : s.mode_amplitudes) {
        if (!family_changed(*row)) rows.push_back(row);
    }
    for (const auto& row : trial.mode_amplitudes) {
        if (family_changed(*row)) rows.push_back(std::make_shared<ModeAmplitude>(*row));
    }
    discard_changed(s);
    s.mode_amplitudes.assign(std::move(rows));
    s.mode_families = std::move(trial.mode_families);
    s.magnetic = trial.magnetic;
    for (const auto& family : changed) adopt_targets(s, built, family.native);
    if (changed_references != nullptr) *changed_references = std::move(rebased);
}

void detail::suspend_text_mode_families(Structure& incoming, const Structure& live,
                                        const Structure& saved, const std::vector<std::string>& listed) {
    std::vector<std::string> remaining;
    for (const auto& token : live.mode_families) {
        if (std::ranges::find(listed, token) != listed.end()) remaining.push_back(token);
    }
    if (remaining == live.mode_families) return;

    Structure suspended = live;
    set_structure_mode_families(suspended, remaining);
    const auto signed_references = saved_mode_references(suspended);
    auto references = saved_mode_references(incoming);
    for (const auto& family : kModeFamilies) {
        const auto token = std::string(family.token);
        if (std::ranges::find(live.mode_families, token) == live.mode_families.end() ||
            std::ranges::find(remaining, token) != remaining.end()) continue;
        references[token] = signed_references.at(token);
        const auto family_items = [&family](const Structure& item) {
            std::vector<crysta::KeptDeclaration> declarations;
            std::ranges::copy_if(item.magnetic->kept_iso, std::back_inserter(declarations),
                                 [&family](const auto& declaration) { return declares_family(declaration, family); });
            return declarations;
        };
        const auto edited = family_items(incoming);
        // Keep intentional edits to the held loops. An unchanged Text view can carry fewer digits
        // than the live parameters, so take those loops from the actual suspension.
        if (edited.empty() || edited == family_items(saved)) {
            const auto held = family_items(suspended);
            incoming.magnetic.modify([&](MagneticDescription& magnetic) {
                std::erase_if(magnetic.kept_iso, [&family](const auto& item) { return declares_family(item, family); });
                magnetic.kept_iso.insert(magnetic.kept_iso.end(), held.begin(), held.end());
            });
        }
    }
    save_mode_references(incoming, references);
}

detail::ModeFamilyRead detail::restore_mode_families(Structure& s, const std::vector<std::string>& listed) {
    // Use the explicit list while reading the saved bases, including an empty selection.
    const auto references = saved_mode_references(s);
    s.mode_families = listed;
    std::erase_if(s.mode_families, [&](const std::string& token) { return references.contains(token); });
    (void)check_saved_mode_basis(s, false);
    read_mode_amplitude_rows(s, false);
    for (const auto& family : kModeFamilies) {
        if (std::ranges::find(s.mode_families, family.token) != s.mode_families.end() ||
            std::ranges::find(listed, family.token) == listed.end() ||
            references.contains(std::string(family.token))) continue;
        if (std::ranges::any_of(s.magnetic->kept_iso, [&family](const auto& item) {
                return declares_family(item, family);
            })) {
            throw std::invalid_argument(std::string("The saved ") + family.type + " mode basis could not be read");
        }
    }
    ModeFamilyRead result;
    result.consumed_reference = std::ranges::any_of(listed, [&](const auto& token) {
        return references.contains(token);
    });
    for (const auto& token : listed) {
        if (std::ranges::find(s.mode_families, token) == s.mode_families.end()) {
            result.activated.push_back(token);
        }
    }
    set_structure_mode_families(s, listed, &result.rebased);
    return result;
}

std::vector<std::string> detail::infer_mode_families(const Structure& structure) {
    std::vector<std::string> listed;
    for (const auto& family : kModeFamilies) {
        if (std::ranges::any_of(structure.magnetic->kept_iso, [&family](const auto& item) {
                return declares_family(item, family);
            })) {
            listed.emplace_back(family.token);
        }
    }
    return listed;
}

void detail::reconcile_text_magnetic_moments(Structure& s) {
    if (std::ranges::find(s.mode_families, "mag") == s.mode_families.end()) return;
    auto built = to_crysta_structure(s, StructureModes::None);
    if (const auto refusal = crysta::type_kept_symmetry_mode_family(built, false)) {
        throw std::invalid_argument(*refusal);
    }
    const auto moments = crysta::symmetry_mode_values(built);
    (void)crysta::check_symmetry_mode_basis(built, moments.amplitudes);
    crysta::sync_mode_amplitudes(built);
    adopt_amplitude_rows(s, built, "magnetic");
}

std::vector<std::string> detail::changed_mode_bases(const Structure& before, const Structure& after) {
    if (before.mode_amplitudes.empty() && after.mode_amplitudes.empty()) return {};
    const auto old = to_crysta_structure(before);
    const auto next = to_crysta_structure(after);
    std::vector<std::string> changed;
    const bool frame_changed = old.parent_space_group.get() != next.parent_space_group.get();
    const auto close = [](double a, double b) {
        return std::abs(a - b) <= 1e-10 * std::max({1.0, std::abs(a), std::abs(b)});
    };
    for (const auto& family : distortion_mode_types()) {
        const auto& old_families = old.distortion_modes.get();
        const auto& next_families = next.distortion_modes.get();
        const auto was = old_families.find(family);
        const auto now = next_families.find(family);
        if (was == old_families.end() && now == next_families.end()) continue;
        if (frame_changed || was == old_families.end() || now == next_families.end() ||
            was->second.targets != now->second.targets || was->second.columns != now->second.columns ||
            was->second.norms != now->second.norms ||
            !std::ranges::equal(was->second.reference, now->second.reference, close)) {
            changed.push_back(family);
        }
    }
    if ((!old.mode_amplitudes.empty() || !next.mode_amplitudes.empty()) &&
        (frame_changed || old.k_selection.get() != next.k_selection.get() ||
         !std::ranges::is_permutation(old.irrep_rows.get(), next.irrep_rows.get()) ||
         old.iso_magnetic_modes.get() != next.iso_magnetic_modes.get() ||
         old.iso_magnetic_mode_matrix.get() != next.iso_magnetic_mode_matrix.get() ||
         old.iso_magnetic_mode_norms.get() != next.iso_magnetic_mode_norms.get() ||
         !std::ranges::is_permutation(old.iso_delta_moments.get(), next.iso_delta_moments.get()) ||
         old.iso_moments.get() != next.iso_moments.get() ||
         old.magnetic_operations.get() != next.magnetic_operations.get() ||
         old.magnetic_centerings.get() != next.magnetic_centerings.get())) {
        changed.emplace_back("magnetic");
    }
    return changed;
}

bool structure_mode_based(const Structure& s) {
    // Mode-based is what crysta admitted: a family it reads gives the structure its amplitude rows (magnetic ones
    // included), while one it refuses stays text and leaves the structure atom-based.
    return !s.mode_families.empty();
}

namespace {
// The transform from a setting of an IT number to its standard one, when the two differ by a signed permutation of
// the axes and no origin shift (the orthorhombic and monoclinic settings): the basis of the standard setting in the
// setting's own, as `_space_group_magn_transforms.Pp_abc` writes it. Empty when no such transform holds.
std::string transform_to_standard(const crysta::SpaceGroup& group) {
    const std::vector<SpaceGroupSettingName> settings = space_group_settings();
    const auto standard = std::find_if(settings.begin(), settings.end(), [&group](const SpaceGroupSettingName& setting) {
        return setting.it_number == group.it_number && setting.setting == 0;
    });
    if (standard == settings.end()) {
        return {};
    }
    crysta::SpaceGroup reference;
    try {
        reference = crysta::space_group_from_file(standard->name_h_m, standard->coord_system_code.empty()
                                                                         ? std::nullopt
                                                                         : std::optional<std::string>(standard->coord_system_code));
    } catch (const std::invalid_argument&) {
        return {};
    }
    using Key = std::pair<std::array<int, 9>, std::array<int, 3>>;
    const auto keys = [](const std::vector<crysta::SymmetryOperation>& operations) {
        std::set<Key> out;
        for (const crysta::SymmetryOperation& operation : operations) {
            std::array<int, 3> t{};
            for (std::size_t i = 0; i < 3; ++i) t[i] = ((static_cast<int>(std::lround(operation.translation[i] * 24.0)) % 24) + 24) % 24;
            out.insert({operation.rotation, t});
        }
        return out;
    };
    const std::set<Key> wanted = keys(crysta::symmetry_operations(reference));
    const std::vector<crysta::SymmetryOperation> own = crysta::symmetry_operations(group);
    std::array<int, 3> order{0, 1, 2};
    do {
        for (int signs = 0; signs < 8; ++signs) {
            // x_standard = M x_setting, M a signed permutation.
            std::array<int, 9> m{};
            for (std::size_t row = 0; row < 3; ++row) m[3 * row + static_cast<std::size_t>(order[row])] = (signs >> row) & 1 ? -1 : 1;
            std::set<Key> mapped;
            for (const crysta::SymmetryOperation& operation : own) {
                // R' = M R M^T, t' = M t (M orthogonal).
                std::array<int, 9> r{};
                std::array<int, 3> t{};
                for (std::size_t i = 0; i < 3; ++i) {
                    for (std::size_t j = 0; j < 3; ++j) {
                        int sum = 0;
                        for (std::size_t k = 0; k < 3; ++k)
                            for (std::size_t l = 0; l < 3; ++l) sum += m[3 * i + k] * operation.rotation[3 * k + l] * m[3 * j + l];
                        r[3 * i + j] = sum;
                    }
                    double shift = 0;
                    for (std::size_t k = 0; k < 3; ++k) shift += m[3 * i + k] * operation.translation[k];
                    t[i] = ((static_cast<int>(std::lround(shift * 24.0)) % 24) + 24) % 24;
                }
                mapped.insert({r, t});
            }
            if (mapped != wanted) continue;
            // The standard basis in the setting's: a_standard_j = sum_i M[j][i] a_i.
            std::string basis;
            for (std::size_t j = 0; j < 3; ++j) {
                for (std::size_t i = 0; i < 3; ++i) {
                    if (m[3 * j + i] != 0) basis += std::string(j ? "," : "") + (m[3 * j + i] < 0 ? "-" : "") + "abc"[i];
                }
            }
            return basis + ";0,0,0";
        }
    } while (std::next_permutation(order.begin(), order.end()));
    // A setting that also moves the origin: the standard mapped through each signed permutation and origin in
    // quarters (crysta's space_group_in_setting) must give the setting's own operations.
    const auto quarter = [](int steps) { return steps == 0 ? std::string("0") : steps == 2 ? std::string("1/2") : std::to_string(steps) + "/4"; };
    std::array<int, 3> axes{0, 1, 2};
    do {
        for (int signs = 0; signs < 8; ++signs) {
            for (int shift = 1; shift < 64; ++shift) {
                crysta::MagneticSettingTransform candidate;
                candidate.basis = {};
                std::string basis;
                for (std::size_t j = 0; j < 3; ++j) {
                    const int sign = (signs >> j) & 1 ? -1 : 1;
                    candidate.basis[3 * static_cast<std::size_t>(axes[j]) + j] = sign;  // column j: new vector j
                    basis += std::string(j ? "," : "") + (sign < 0 ? "-" : "") + "abc"[axes[j]];
                }
                const std::array<int, 3> steps{shift & 3, (shift >> 2) & 3, (shift >> 4) & 3};
                for (std::size_t axis = 0; axis < 3; ++axis) candidate.origin[axis] = steps[axis] / 4.0;
                try {
                    if (keys(crysta::symmetry_operations(crysta::space_group_in_setting(reference, candidate))) == keys(own)) {
                        return basis + ";" + quarter(steps[0]) + "," + quarter(steps[1]) + "," + quarter(steps[2]);
                    }
                } catch (const std::invalid_argument&) {
                }
            }
        }
    } while (std::next_permutation(axes.begin(), axes.end()));
    return {};
}
}  // namespace

void set_structure_magnetic(Structure& s, bool magnetic) {
    if (structure_magnetic(s) == magnetic) {
        return;
    }
    auto nuclear_text = s.magnetic->kept_iso;
    std::erase_if(nuclear_text, magnetic_family_declaration);
    MagneticDescription nuclear;
    nuclear.kept_iso = std::move(nuclear_text);
    nuclear.parent = s.magnetic->parent;

    const crysta::SpaceGroup group = resolve_group(s);
    if (magnetic) {
        // The grey group: the space group's operations with and without time reversal (Pnma -> Pnma1', BNS 62.442).
        const std::string family = std::to_string(group.it_number) + ".";
        const crysta::MagneticSpaceGroupEntry* grey = nullptr;
        for (const crysta::MagneticSpaceGroupEntry& entry : crysta::magnetic_space_groups()) {
            if (entry.magnetic_type == 2 && entry.number_bns.rfind(family, 0) == 0) {
                grey = &entry;
                break;
            }
        }
        if (grey == nullptr) {
            throw std::invalid_argument("space group " + std::to_string(group.it_number) + " has no grey magnetic group");
        }
        const std::string transform = transform_to_standard(group);
        const crysta::MagneticGroupName name = group_name(*grey);
        std::vector<std::pair<std::string, std::string>> operations, centerings;
        if (transform == "a,b,c;0,0,0") {
            for (std::size_t i = 0; i < grey->operations.size(); ++i) operations.emplace_back(std::to_string(i + 1), grey->operations[i]);
            for (std::size_t i = 0; i < grey->centerings.size(); ++i) centerings.emplace_back(std::to_string(i + 1), grey->centerings[i]);
        } else {
            // Another setting: the group's own operations, each with and without time reversal.
            for (const std::string& op : group.operators) {
                operations.emplace_back(std::to_string(operations.size() + 1), op + ",+1");
                operations.emplace_back(std::to_string(operations.size() + 1), op + ",-1");
            }
            centerings.emplace_back("1", "x,y,z,+1");
        }
        Structure trial = s;
        trial.magnetic.modify([&](MagneticDescription& description) {
            description = nuclear;
            if (description.parent.empty()) {
                description.parent.name_h_m_alt = group.name_h_m;
                description.parent.it_number = std::to_string(group.it_number);
                if (!group.coord_system_code.empty()) {
                    description.parent.reference_setting = std::to_string(group.it_number) + ":" + group.coord_system_code;
                }
                description.derived.parent_inferred = true;
            }
            if (!transform.empty()) description.transforms = {{"1", crysta::MagneticTransform{transform, "BNS"}}};
        });
        set_magnetic_symmetry(trial, std::move(operations), std::move(centerings), name);
        detail::check_structure_mode_edit(s, trial);
        s = trial;  // Structure assigns by copy
        rekey_extracted_intensities(s);
        return;
    }
    // Back to Crystal: the magnetic group's own space group (time reversal ignored), declared, and no magnetic data.
    Structure trial = s;
    auto setting = family_setting(trial.magnetic, false);
    if (!setting) setting = family_setting(trial.magnetic, true);
    if (setting) {
        trial.space_group.name_h_m = setting->name_h_m;
        trial.space_group.coord_system_code = setting->coord_system_code;
    } else if (!trial.magnetic->space_group_declared) {
        // Operators-only (type IV, or a setting no table holds): its family number's first setting.
        const std::vector<int> numbers = family_numbers(trial.magnetic);
        const std::vector<SpaceGroupSettingName> settings = space_group_settings();
        const auto found = std::find_if(settings.begin(), settings.end(), [&](const SpaceGroupSettingName& candidate) {
            return !numbers.empty() && candidate.it_number == numbers.front() && candidate.setting == 0;
        });
        if (found == settings.end()) {
            throw std::invalid_argument("the magnetic group names no space group to return to");
        }
        trial.space_group.name_h_m = found->name_h_m;
        trial.space_group.coord_system_code = found->coord_system_code;
    }
    trial.magnetic = std::move(nuclear);
    trial.atom_site_moment.clear();
    trial.magnetic_form_factors.clear();
    for (const auto& site : trial.atom_sites) {
        if (!site->signed_site_symmetry.value().empty()) site->signed_site_symmetry = std::string();
    }
    for (std::size_t i = trial.mode_amplitudes.size(); i > 0; --i) {
        if (trial.mode_amplitudes[i - 1]->type() == "magnetic") trial.mode_amplitudes.erase_at(i - 1);
    }
    const auto crystal_group = resolve_group(trial);
    std::vector<std::string> cleared;
    if (!trial.magnetic->kept_iso.empty()) {
        auto old = to_crysta_structure(s);
        const auto before = crysta::symmetry_operations(crysta::symmetry_group(old));
        const auto after = crysta::symmetry_operations(crystal_group);
        const auto same = [](const auto& a, const auto& b) {
            if (a.rotation != b.rotation) return false;
            for (std::size_t i = 0; i < a.translation.size(); ++i) {
                if (std::abs(std::remainder(a.translation[i] - b.translation[i], 1.0)) > 1e-8) return false;
            }
            return true;
        };
        if (!std::ranges::is_permutation(before, after, same)) {
            for (const auto& family : distortion_mode_types()) {
                if (!old.distortion_modes.get().contains(family)) continue;
                const auto type = mode_type_of(family);
                crysta::clear_distortion_modes(old, type);
                adopt_mode_basis(trial, old, type, family);
                cleared.push_back(family);
            }
            trial.magnetic.modify([](MagneticDescription& description) {
                std::erase_if(description.kept_iso, [](const crysta::KeptDeclaration& declaration) {
                    return std::ranges::any_of(declaration.names, [](std::string_view tag) {
                        if (!tag.starts_with("_iso_")) return false;
                        tag.remove_prefix(5);
                        return tag.starts_with("rotation") || tag.starts_with("deltarotation");
                    });
                });
            });
        }
    }
    sync_mode_family_selection(trial);
    for (const auto& site : trial.atom_sites) {
        site->wyckoff_letter = native_wyckoff_match(trial, *site, crystal_group).letter;
    }
    const auto discard_removed = [&cleared](Structure& item) {
        detail::discard_mode_relations(item, "magnetic", true);
        for (const auto& family : cleared) detail::discard_mode_relations(item, family);
    };
    check_structure_mode_candidate(s, trial, discard_removed);
    discard_removed(s);
    s = trial;  // Structure assigns by copy
    rekey_extracted_intensities(s);
}

std::string held_magnetic_setting(const Structure& s) {
    for (const auto& row : s.magnetic->transforms) {
        if (row.second.source == "BNS") return row.second.pp_abc;
    }
    // No transform given: the held table setting's own, `a,b,c;0,0,0` for the BNS standard.
    if (!structure_magnetic(s) || !s.magnetic->space_group_declared) return {};
    try {
        return transform_to_standard(resolve_group(s));
    } catch (const std::invalid_argument&) {
        return {};
    }
}

namespace {
bool right_handed(const std::string& pp_abc) {
    const auto parsed = crysta::parse_setting_transform(pp_abc);
    if (!parsed) return false;
    const auto& m = parsed->basis;
    const double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
    return det > 0;
}
}  // namespace

std::vector<std::string> magnetic_setting_transforms(const Structure& s) {
    // The tabulated settings of the magnetic group's own space group (time reversal ignored), each as its transform
    // from the BNS standard; built here from crysta's setting table, which names settings but gives no transforms.
    // Only right-handed transforms are offered: a left-handed one (such as b,a,c) mirrors the structure.
    const std::vector<int> numbers = family_numbers(s.magnetic);
    if (numbers.empty()) {
        return {};
    }
    static std::map<int, std::vector<std::string>> cache;
    const int number = numbers.front();
    if (const auto found = cache.find(number); found != cache.end()) {
        return found->second;
    }
    std::vector<std::string> transforms;
    for (const SpaceGroupSettingName& setting : space_group_settings()) {
        if (setting.it_number != number) continue;
        try {
            const std::string transform = transform_to_standard(crysta::space_group_from_file(
                setting.name_h_m,
                setting.coord_system_code.empty() ? std::nullopt : std::optional<std::string>(setting.coord_system_code)));
            if (!transform.empty() && right_handed(transform) &&
                std::find(transforms.begin(), transforms.end(), transform) == transforms.end()) {
                transforms.push_back(transform);
            }
        } catch (const std::invalid_argument&) {
        }
    }
    const auto standard = std::find(transforms.begin(), transforms.end(), "a,b,c;0,0,0");
    if (standard != transforms.end()) std::rotate(transforms.begin(), standard, standard + 1);
    cache.emplace(number, transforms);
    return transforms;
}

namespace {
// Signed operations (`x,y,z,+1`) of the BNS standard mapped through a setting transform, each keeping its sign.
std::vector<std::pair<std::string, std::string>> magnetic_rows_in_setting(const std::vector<std::string>& rows,
                                                                          const crysta::MagneticSettingTransform& transform) {
    // Each operation alone: crysta's mapping puts the identity first, so a list would lose the sign pairing. The
    // identity goes in with it because the mapping refuses a group without one; the operation comes out last.
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& row : rows) {
        const auto comma = row.rfind(',');
        const crysta::SpaceGroup moved = crysta::space_group_in_setting(
            crysta::SpaceGroup(0, "", "", {"x,y,z", row.substr(0, comma)}, {}, "", crysta::LatticeCentering::P),
            transform);
        out.emplace_back(std::to_string(out.size() + 1), moved.operators.back() + row.substr(comma));
    }
    return out;
}
}  // namespace

static void set_magnetic_setting_checked(Structure& s, const std::string& transform) {
    // Use the BNS group's operations in the selected tabulated setting and write its transform as the BNS row.
    if (!structure_magnetic(s) || s.magnetic->group.number_bns.empty()) {
        throw std::invalid_argument("only a Magnetic structure with a magnetic space group has a magnetic setting");
    }
    const crysta::MagneticSpaceGroupEntry& entry = crysta::magnetic_space_group(s.magnetic->group.number_bns);
    // Types I-III take one of the nuclear table's settings. A type IV structure takes any setting of its group that
    // keeps its lattice (a turned or translated one included); crysta refuses, naming why, one that does not.
    if (entry.magnetic_type != 4) {
        const std::vector<std::string> settings = magnetic_setting_transforms(s);
        if (std::find(settings.begin(), settings.end(), transform) == settings.end()) {
            throw std::invalid_argument("the setting " + transform + " is not one of this group's tabulated settings");
        }
    }
    if (entry.magnetic_type == 4) {
        // The structure's own project, when it has one, so no caller can skip its linked inputs.
        const detail::KeyedBase* collection = s.name.owner();
        if (const std::string refusal = setting_change_refusal(collection != nullptr ? collection->host() : nullptr, s);
            !refusal.empty()) {
            throw std::invalid_argument(refusal);
        }
        // A type IV structure is carried into the requested axes whole (cell, sites, tensors, moments, the parent's
        // child transform) with the group's signed operations there, and admitted against the current one in one
        // frame; crysta refuses, naming why, a setting that changes the lattice.
        const crysta::Structure carried = crysta::admit_magnetic_setting_edit(to_crysta_structure(s), transform);
        Structure trial = s;
        trial.magnetic.modify([&carried](MagneticDescription& magnetic) {
            magnetic.operations = carried.magnetic_operations.get();
            magnetic.centerings = carried.magnetic_centerings.get();
            magnetic.transforms = carried.magnetic_transforms.get();
            magnetic.parent = carried.parent_space_group.get();
        });
        // No fit state crosses the change (crysta refuses it); the s.u. of a fit in the old axes are cleared.
        const auto state = [](Parameter& to, const crysta::Parameter& from) {
            if (to.uncertainty.get() != from.uncertainty()) to.uncertainty = from.uncertainty();
        };
        Parameter* const cell[6] = {&trial.cell.length_a,    &trial.cell.length_b,   &trial.cell.length_c,
                                    &trial.cell.angle_alpha, &trial.cell.angle_beta, &trial.cell.angle_gamma};
        for (std::size_t i = 0; i < 6; ++i) {
            if (cell[i]->value.get() != carried.cell.parameters[i].value()) {
                cell[i]->value = carried.cell.parameters[i].value();
            }
            state(*cell[i], carried.cell.parameters[i]);
        }
        adopt_completed_structure(trial, carried);
        for (const crysta::AtomSite& done : carried.atom_sites) {
            for (const auto& site : trial.atom_sites) {
                if (site->id.value() != done.site_id.value()) continue;
                Parameter* const axes[3] = {&site->fract_x, &site->fract_y, &site->fract_z};
                for (std::size_t i = 0; i < 3; ++i) state(*axes[i], done.fract[i]);
            }
        }
        for (const crysta::AtomSiteMoment& done : carried.atom_site_moment) {
            for (const auto& row : trial.atom_site_moment) {
                if (row->id.value() != done.site_id.value()) continue;
                Parameter* const components[3] = {&row->crystalaxis_x, &row->crystalaxis_y, &row->crystalaxis_z};
                for (std::size_t i = 0; i < 3; ++i) state(*components[i], done.moment[i]);
                if (done.spherical_form.get()) {
                    const std::vector<Parameter*> spherical = row->spherical_parameters();
                    for (std::size_t i = 0; i < 3; ++i) state(*spherical[i], done.spherical[i]);
                }
            }
        }
        for (const crysta::AtomSiteAniso& done : carried.atom_site_aniso) {
            for (const auto& tensor : trial.atom_site_aniso) {
                if (tensor->id.value() != done.site_id.value()) continue;
                const std::vector<Parameter*> components = tensor->parameters();
                for (std::size_t k = 0; k < 6; ++k) state(*components[k], done.adp[k]);
            }
        }
        detail::check_structure_mode_edit(s, trial);
        s = trial;  // Structure assigns by copy
        return;
    }
    // A type IV transform is read by crysta's exact parser above; a table setting's here.
    const std::optional<crysta::MagneticSettingTransform> parsed = crysta::parse_setting_transform(transform);
    if (!parsed) throw std::invalid_argument("the setting " + transform + " cannot be read");
    Structure trial = s;
    trial.magnetic.modify([&transform](MagneticDescription& magnetic) { set_bns_transform(magnetic, transform); });
    set_magnetic_symmetry(trial, magnetic_rows_in_setting(entry.operations, *parsed),
                          magnetic_rows_in_setting(entry.centerings, *parsed), trial.magnetic->group);
    // The same admission as a group pick (A10), on the whole proposal: the current structure against the trial in the
    // new setting with its new rows, the one that is published. The checked, completed proposal is what is published.
    adopt_completed_structure(trial, crysta::admit_magnetic_edit(to_crysta_structure(s), to_crysta_structure(trial)));
    detail::check_structure_mode_edit(s, trial);
    s = trial;  // Structure assigns by copy
    rekey_extracted_intensities(s);
}

namespace {
// A10: every refusal of a k or group edit on a structure that is already magnetic names where the analysis is run,
// whichever check made it, so no refusal leaves it out.
template <class Edit>
void with_analysis_routes(const Structure& s, Edit&& edit) {
    try {
        edit();
    } catch (const std::invalid_argument& error) {
        const std::string message = error.what();
        if (s.magnetic->operations.empty() || message.find(crysta::kMagneticAnalysisRoutes) != std::string::npos) throw;
        throw std::invalid_argument(message + "; " + crysta::kMagneticAnalysisRoutes);
    }
}
}  // namespace

void set_propagation_vectors(Structure& s, std::vector<std::pair<std::string, std::string>> rows) {
    with_analysis_routes(s, [&] { set_propagation_vectors_checked(s, std::move(rows)); });
}

void set_magnetic_space_group(Structure& s, const std::string& number_bns) {
    with_analysis_routes(s, [&] { set_magnetic_space_group_checked(s, number_bns); });
}

namespace {
// Fit state is present when a fit freed the parameter or saved a start Undo Fit restores (its value or its s.u.),
// whatever the current value is.
bool holds_fit_state(const Parameter& parameter) {
    return parameter.free.get() || parameter.start_value.get() || parameter.start_uncertainty.get();
}

// Every parameter a fit can free, save a start for and Undo Fit restore (the fit-state slot walk's structure slots).
std::set<const Parameter*> structure_parameters(const Structure& structure) {
    std::set<const Parameter*> out = {&structure.cell.length_a,   &structure.cell.length_b,
                                      &structure.cell.length_c,   &structure.cell.angle_alpha,
                                      &structure.cell.angle_beta, &structure.cell.angle_gamma};
    for (const auto& site : structure.atom_sites) {
        out.insert({&site->fract_x, &site->fract_y, &site->fract_z, &site->occupancy, &site->adp_iso});
    }
    for (const auto& tensor : structure.atom_site_aniso) {
        for (const Parameter* component : const_cast<AtomSiteAniso&>(*tensor).parameters()) out.insert(component);
    }
    for (const auto& moment : structure.atom_site_moment) {
        for (const Parameter* component : const_cast<AtomSiteMoment&>(*moment).parameters()) out.insert(component);
    }
    for (const auto& row : structure.magnetic_form_factors) {
        out.insert({&row->j2_coefficient, &row->j4_coefficient, &row->j6_coefficient});
    }
    return out;
}
}  // namespace

std::string setting_change_refusal(const Project* project, const Structure& structure) {
    // A type IV setting edit carries the model, not fit state or a linked experiment's axis-specific input
    // (decision-records 2026-11-30): each is refused, naming it, rather than left in the old axes.
    const std::set<const Parameter*> parameters = structure_parameters(structure);
    for (const Parameter* parameter : parameters) {
        if (holds_fit_state(*parameter)) {
            return "the structure holds a fit's state (free parameters or the start values Undo Fit restores), which "
                   "another setting would leave in the old axes; fix the free parameters and clear the fit first";
        }
    }
    if (project == nullptr) return {};
    // Aliases resolve as crysta resolves them (the slot id or the unique name; a spelling two parameters share names
    // neither), and fit results name parameters by either spelling.
    const ActiveView view(*project);
    for (const auto& alias : project->aliases) {
        if (parameters.contains(view.resolve(alias->parameter_unique_name.value()))) {
            return "the alias '" + alias->id.value() + "' names a parameter of this structure in its present axes; "
                   "remove it before changing the setting";
        }
    }
    const std::set<std::string> names = view.spellings(parameters);
    const auto names_it = [&names](const FitParameterCorrelation& pair) {
        return names.contains(pair.parameter_unique_name_i.value()) || names.contains(pair.parameter_unique_name_j.value());
    };
    bool fit_names_it = false;
    for (const auto& pair : project->fit_result.correlations) fit_names_it = fit_names_it || names_it(*pair);
    // A scan's files: each file's own table, and the rows read with a file that has none.
    for (const auto& [file, result] : project->fit_result.scan_results) {
        if (result == nullptr) continue;
        if (result->correlations != nullptr && result->correlations->names != nullptr) {
            for (const std::string& name : *result->correlations->names) fit_names_it = fit_names_it || names.contains(name);
        }
        for (const auto& row : result->read_rows) fit_names_it = fit_names_it || (row != nullptr && names_it(*row));
    }
    if (fit_names_it) {
        return "the last fit's results (its correlations or a scan's files) name this structure's parameters in their "
               "present axes; clear the fit before changing the setting";
    }
    const std::string key = datablock_key(structure.name.value(), "structure");
    const auto links = [&](const std::string& id) {
        return datablock_key(id, "structure") == key || (id.empty() && project->structures.size() == 1);
    };
    for (const auto& experiment : project->experiments) {
        bool linked = false;
        for (const auto& link : experiment->linked_structures) linked = linked || links(link->structure_id.value());
        for (const auto& row : experiment->preferred_orientation) {
            if (links(row->structure_id.value())) {
                return "the experiment '" + experiment->name.value() + "' gives this structure a preferred-orientation "
                       "axis in its present axes; another setting would turn that texture, so remove the preferred "
                       "orientation first";
            }
        }
        if (!linked) continue;
        // Indexed inputs it holds: measured reflections, excluded ones, or an external reflection source it reads them
        // from (a path or a data collection entry). A data-free single crystal holds none; a bare file name is only
        // where its data once came from.
        const bool single_crystal = experiment->reflections.has_value();
        const bool measured = single_crystal && !experiment->reflections->index_h.get().empty();
        const bool indexed_file =
            single_crystal && (!experiment->data_path.empty() || !experiment->collection_id.empty() ||
                               !experiment->data_url.empty());
        // Larson's anisotropic extinction is a tensor on the reciprocal axes: held when the model uses a non-zero term,
        // or when a term keeps fit state Undo Fit would restore there.
        const bool anisotropic = experiment->extinction.type.value_or("") == "larson-anisotropic";
        bool anisotropic_extinction = false;
        for (const OptionalParameter* term :
             {&experiment->extinction.coefficient_11, &experiment->extinction.coefficient_22,
              &experiment->extinction.coefficient_33, &experiment->extinction.coefficient_12,
              &experiment->extinction.coefficient_13, &experiment->extinction.coefficient_23}) {
            if (*term) {
                anisotropic_extinction = anisotropic_extinction || holds_fit_state(**term) ||
                                         (anisotropic && (**term).value.get() != 0.0);
            }
        }
        if (anisotropic_extinction) {
            return "the experiment '" + experiment->name.value() + "' holds an anisotropic extinction tensor on this "
                   "structure's present reciprocal axes, or a fit's state on one; another setting would turn it, so clear "
                   "the fit and make it isotropic, or unlink the experiment first";
        }
        if (measured || indexed_file || !experiment->excluded_reflections.empty()) {
            return "the experiment '" + experiment->name.value() + "' holds reflections indexed in this structure's "
                   "present axes; another setting would give them other indices, so unlink it first";
        }
    }
    return {};
}

void set_magnetic_setting(Structure& s, const std::string& transform) {
    with_analysis_routes(s, [&] { set_magnetic_setting_checked(s, transform); });
}

void change_adp_type(Structure& s, AtomSite& site, const std::string& adp_type) {
    if (!is_adp_type(adp_type)) {
        throw std::invalid_argument("adp_type '" + adp_type +
                                    "' is not one of Biso, Uiso, Bani, Uani, beta");
    }
    if (site.adp_type.value() == adp_type) {
        return;
    }
    // crysta's symmetry decision: an operator-defined structure holds no anisotropic site, so the
    // change refuses before anything is written (edi ADR-0078).
    if ((adp_type == "Bani" || adp_type == "Uani" || adp_type == "beta") && letter_source(s) == LetterSource::None) {
        throw std::invalid_argument("site '" + site.id.value() +
                                    "' cannot be anisotropic: the structure's symmetry comes from its magnetic "
                                    "operators, which form no table setting");
    }
    // A one-site crysta structure at this cell and space group: crysta converts the values and
    // applies the site's symmetry ties.
    std::shared_ptr<AtomSiteAniso> held;
    for (const auto& tensor : s.atom_site_aniso) {
        if (tensor->id.value() == site.id.value()) {
            held = tensor;
        }
    }
    crysta::Structure engine = one_site_engine(s, site, site.adp_type.value(), [&held](crysta::Structure& built) {
        if (held) {
            Structure one;
            one.atom_site_aniso.push_back(*held);
            built.atom_site_aniso = detail::to_crysta_atom_site_aniso(one);
        }
    });
    crysta::change_adp_type(engine, engine.atom_sites[0], adp_type);
    // The converted state, value, uncertainty and fit start alike (ADR-0027): crysta
    // rescales what the change only rescales and drops what it cannot carry.
    // An uncertainty the change drops keeps edi's spelling of none: absent stays absent, any
    // other becomes the present zero a fixed value carries.
    const auto take = [](Parameter& to, const crysta::Parameter& from) {
        const std::optional<double> before = to.uncertainty;
        to.value = from.value();
        to.uncertainty = from.uncertainty().has_value() || !before.has_value()
                             ? from.uncertainty()
                             : std::optional<double>(0.0);
        to.start_value = from.start_value();
        to.start_uncertainty = from.start_uncertainty();
    };
    take(site.adp_iso, engine.atom_sites[0].adp_iso);
    site.adp_type = adp_type;
    if (engine.atom_site_aniso.empty()) {
        for (std::size_t i = 0; i < s.atom_site_aniso.size(); ++i) {
            if (s.atom_site_aniso[i]->id.value() == site.id.value()) {
                s.atom_site_aniso.erase_at(i);
                break;
            }
        }
        return;
    }
    if (!held) {
        AtomSiteAniso tensor;
        tensor.id = site.id.value();
        s.atom_site_aniso.push_back(tensor);
        held = s.atom_site_aniso[s.atom_site_aniso.size() - 1];
    }
    const std::vector<Parameter*> components = held->parameters();
    for (std::size_t k = 0; k < 6; ++k) {
        take(*components[k], engine.atom_site_aniso[0].adp[k]);
        if (components[k]->value == 0.0 && !engine.atom_site_aniso[0].adp[k].uncertainty()) {
            components[k]->uncertainty = std::nullopt;  // a component the symmetry fixes at 0
        }
    }
    order_tensor_rows(s);
}

// Review-9 F1 (the lossless prior-state property, edi's landing half): write_back snapshots
// and overwrites the RESULT-LABEL target — the representative — but the basic's snapshot must
// ride an axis whose own prior state the restore may legitimately write back (crysta
// b96a0b1b's rule: the representative when IT is free, else the first free axis), the fitted
// e.s.d. belongs to the declared free axes only, and a fixed representative keeps its own
// uncertainty presence. Runs between write_back and the completions, while every
// non-representative axis still holds its pre-fit state, so the hand-off is lossless.
void rebalance_positional_fit_state(Structure& s) {
    const crysta::Structure engine = to_crysta_structure(s, StructureModes::Nuclear);
    const crysta::PositionalConstraints constraints = engine.positional_constraints();
    const auto& positions = constraints.sites();
    for (std::size_t i = 0; i < s.atom_sites.size(); ++i) {
        const crysta::SpecialPosition& position = positions[i].second;
        Parameter* const fract[3] = {&s.atom_sites[i]->fract_x, &s.atom_sites[i]->fract_y,
                                     &s.atom_sites[i]->fract_z};
        bool seen[3] = {false, false, false};
        int representative[3] = {-1, -1, -1};
        int designated[3] = {-1, -1, -1};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (!position.axis_is_basic(axis)) {
                continue;
            }
            const std::size_t local = position.axis_basic_index(axis);
            const bool is_representative = !seen[local];
            if (is_representative) {
                seen[local] = true;
                representative[local] = static_cast<int>(axis);
            }
            if (fract[axis]->free && (is_representative || designated[local] < 0)) {
                designated[local] = static_cast<int>(axis);
            }
        }
        for (std::size_t local = 0; local < 3; ++local) {
            const int rep = representative[local];
            if (rep < 0 || !fract[rep]->start_value.has_value() || designated[local] < 0) {
                continue;  // not a fit target this landing (or no declared free axis)
            }
            const std::optional<double> fitted_esd =
                fract[static_cast<std::size_t>(rep)]->uncertainty;
            for (std::size_t axis = 0; axis < 3; ++axis) {
                if (!position.axis_is_basic(axis) ||
                    position.axis_basic_index(axis) != local) {
                    continue;
                }
                Parameter& p = *fract[axis];
                if (static_cast<int>(axis) == designated[local]) {
                    if (static_cast<int>(axis) != rep) {
                        // Its own prior state is still intact — snapshot it, then land.
                        p.start_value = p.value;
                        p.start_uncertainty = p.uncertainty;
                        p.uncertainty = fitted_esd;
                    }
                    // designated == representative: write_back already did both.
                } else if (p.free) {
                    // Review-10 F1 (edi follows a CORRECTED crysta, never a known crysta
                    // defect for byte parity): the companion's PRIOR goes to the snapshot
                    // payload and the FITTED e.s.d. lands in its current field, so the model
                    // answers "what did the fit produce" on every declared-free axis (P2) and
                    // agrees with crysta's corrected landing. Until PR4 merges, the float's
                    // main-built writer persists no start_tied payload — the producer-first
                    // phasing exception, named in the ledger, never papered over.
                    p.start_uncertainty = p.uncertainty;
                    p.uncertainty = fitted_esd;
                } else if (static_cast<int>(axis) == rep) {
                    // Fixed representative: the landing stomped its uncertainty — put its own
                    // prior presence back and hand the basic's snapshot to the designated
                    // axis (one snapshot per basic; its value re-derives from the basic).
                    p.uncertainty = p.start_uncertainty;
                    p.start_value.reset();
                    p.start_uncertainty.reset();
                }
            }
        }
    }
}

// Review-9 F1 (edi's undo half — the mirror of crysta's restored-set pass): the snapshot may
// ride a non-representative free axis, so a restored axis derives its basic back onto the
// representative sign-correctly before values complete; a free tied axis that did not restore
// its OWN snapshot takes the restored axis's uncertainty (after a load only the designated
// row exists); a fixed axis's uncertainty is never touched.
void restore_positional_dependents(Structure& s, const std::set<const Parameter*>& restored) {
    const crysta::Structure engine = to_crysta_structure(s, StructureModes::Nuclear);
    const crysta::PositionalConstraints constraints = engine.positional_constraints();
    const auto& positions = constraints.sites();
    for (std::size_t i = 0; i < s.atom_sites.size(); ++i) {
        const crysta::SpecialPosition& position = positions[i].second;
        Parameter* const fract[3] = {&s.atom_sites[i]->fract_x, &s.atom_sites[i]->fract_y,
                                     &s.atom_sites[i]->fract_z};
        bool seen[3] = {false, false, false};
        int representative[3] = {-1, -1, -1};
        int snapshot[3] = {-1, -1, -1};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (!position.axis_is_basic(axis)) {
                continue;
            }
            const std::size_t local = position.axis_basic_index(axis);
            if (!seen[local]) {
                seen[local] = true;
                representative[local] = static_cast<int>(axis);
            }
            if (restored.count(fract[axis]) != 0) {
                snapshot[local] = static_cast<int>(axis);
            }
        }
        for (std::size_t local = 0; local < 3; ++local) {
            if (snapshot[local] < 0) {
                continue;
            }
            const auto snap_axis = static_cast<std::size_t>(snapshot[local]);
            const Parameter& snap = *fract[snap_axis];
            if (representative[local] != snapshot[local]) {
                // The ±1 factors relating each coordinate to this basic, recovered through the
                // PUBLIC evaluate (edi builds against crysta main, which does not yet export
                // axis_sign): with a unit basic, a symbol axis of this local reads exactly its
                // sign. coordinate = sign * basic, and sign is ±1, so basic = coordinate * sign.
                std::vector<double> unit(position.n_basic(), 0.0);
                unit[local] = 1.0;
                const auto [ux, uy, uz] = position.evaluate(unit);
                const double axis_unit[3] = {ux, uy, uz};
                const double basic = snap.value * axis_unit[snap_axis];
                const auto rep_axis = static_cast<std::size_t>(representative[local]);
                fract[rep_axis]->value = basic * axis_unit[rep_axis];
            }
            for (std::size_t axis = 0; axis < 3; ++axis) {
                if (axis == snap_axis || !position.axis_is_basic(axis) ||
                    position.axis_basic_index(axis) != local || !fract[axis]->free ||
                    restored.count(fract[axis]) != 0) {
                    continue;
                }
                // Review-9: each companion restores its OWN captured prior (seeded by the
                // landing in memory and by the loader after a load) — absent and engaged
                // zero stay distinct per axis; the designated value is never spread.
                fract[axis]->uncertainty = fract[axis]->start_uncertainty;
                fract[axis]->start_uncertainty.reset();
            }
        }
    }
}

void seed_positional_start_companions(
    Project& project,
    const std::vector<std::pair<Parameter*, std::optional<std::string>>>& rows,
    const std::string& where) {
    if (rows.empty()) {
        return;
    }
    // Every structure's tied coordinates: where each row's parameter sits (structure, site, axis).
    struct Home {
        std::size_t structure;
        std::size_t site;
        std::size_t axis;
    };
    std::vector<crysta::PositionalConstraints> constraints;
    constraints.reserve(project.structures.size());
    std::map<const Parameter*, Home> homes;
    for (std::size_t k = 0; k < project.structures.size(); ++k) {
        Structure& s = *project.structures[k];
        constraints.push_back(
            to_crysta_structure(s, StructureModes::Nuclear).positional_constraints());
        const auto& positions = constraints.back().sites();
        for (std::size_t i = 0; i < s.atom_sites.size(); ++i) {
            const crysta::SpecialPosition& position = positions[i].second;
            Parameter* const fract[3] = {&s.atom_sites[i]->fract_x, &s.atom_sites[i]->fract_y,
                                         &s.atom_sites[i]->fract_z};
            for (std::size_t axis = 0; axis < 3; ++axis) {
                if (position.axis_is_basic(axis)) {
                    homes.emplace(fract[axis], Home{k, i, axis});
                }
            }
        }
    }
    const auto parse_esd = [&where](const std::string& text) -> std::optional<double> {
        if (text == ".") {
            return std::nullopt;
        }
        // Review-10 F2: the loader's own finite, full-token, classic-locale boundary — a
        // non-finite or partial token, or a locale-dependent spelling, refuses exactly as it
        // would anywhere else in the format.
        return parse_edi_double(text, where + " (_fit_parameter.start_tied)");
    };
    for (const auto& [parameter, token] : rows) {
        const auto home = homes.find(parameter);
        if (home == homes.end()) {
            if (token.has_value() && *token != ".") {
                throw IoError(
                    "analysis.edi: _fit_parameter.start_tied declared on a row that is not a "
                    "tied coordinate: " +
                    where);
            }
            continue;
        }
        Structure& s = *project.structures[home->second.structure];
        const std::size_t site_index = home->second.site;
        const std::size_t row_axis = home->second.axis;
        const crysta::SpecialPosition& position = constraints[home->second.structure].sites()[site_index].second;
        const std::size_t local = position.axis_basic_index(row_axis);
        Parameter* const fract[3] = {&s.atom_sites[site_index]->fract_x,
                                     &s.atom_sites[site_index]->fract_y,
                                     &s.atom_sites[site_index]->fract_z};
        std::map<std::size_t, std::optional<double>> declared;
        const bool token_declared = token.has_value() && *token != ".";
        if (token_declared) {
            const std::string& text = *token;
            std::size_t start = 0;
            while (start <= text.size()) {
                const std::size_t end = text.find(';', start);
                const std::string pair = text.substr(
                    start, end == std::string::npos ? std::string::npos : end - start);
                if (pair.size() < 3 || pair[1] != '=' ||
                    (pair[0] != 'x' && pair[0] != 'y' && pair[0] != 'z')) {
                    throw IoError(std::string("analysis.edi: malformed _fit_parameter.start_tied pair '")
                                      .append(pair).append("': ").append(where));
                }
                if (!declared
                         .emplace(static_cast<std::size_t>(pair[0] - 'x'),
                                  parse_esd(pair.substr(2)))
                         .second) {
                    throw IoError(
                        "analysis.edi: _fit_parameter.start_tied declares an axis more than "
                        "once: " +
                        where);
                }
                if (end == std::string::npos) {
                    break;
                }
                start = end + 1;
            }
        }
        std::size_t consumed = 0;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (axis == row_axis || !position.axis_is_basic(axis) ||
                position.axis_basic_index(axis) != local || !fract[axis]->free) {
                continue;
            }
            if (token_declared) {
                const auto found = declared.find(axis);
                if (found == declared.end()) {
                    throw IoError(
                        "analysis.edi: _fit_parameter.start_tied misses a free tied companion "
                        "axis: " +
                        where);
                }
                fract[axis]->start_uncertainty = found->second;
                ++consumed;
            } else if (token.has_value()) {
                throw IoError(
                    "analysis.edi: _fit_parameter.start_tied declares no companions but the "
                    "model holds a free tied companion axis: " +
                    where);
            } else {
                fract[axis]->start_uncertainty = fract[axis]->uncertainty;
            }
        }
        if (token_declared && consumed != declared.size()) {
            throw IoError(
                "analysis.edi: _fit_parameter.start_tied declares an axis that is not a free "
                "tied companion: " +
                where);
        }
    }
}

namespace detail {
// The conversion for the project's relations, which also admits a bank with no link.
crysta::BraggPdExperiment to_crysta_experiment(const ExperimentBase& e, bool for_relations);
}  // namespace detail

namespace {

// Every structure of the model as crysta's, in order: name and declared scattering lengths included.
// Each is built in place (a crysta structure never moves) and the list copied once, at its size.
// `accept`: a calculation's structures pass crysta's acceptance rule; the relation refresh an edit
// runs reads them as they are.
// A structure by its name alone: a P 1 cell without atoms, for what reads which structures there are and nothing in them.
std::unique_ptr<crysta::Structure> structure_name(const Structure& structure) {
    static const crysta::SpaceGroup triclinic = crysta::resolve_space_group_by_code(1, "");
    // NOLINTNEXTLINE(modernize-make-unique) — make_unique would move the built prvalue
    return std::unique_ptr<crysta::Structure>(
        new crysta::Structure(to_completed_crysta_cell(Cell{}, crysta::cell_freedom(triclinic)), triclinic,
                              std::vector<crysta::AtomSite>{},
                              [&structure](crysta::Structure& named) { named.name = structure.name; }));
}

std::vector<crysta::Structure> structure_values(const std::vector<std::unique_ptr<crysta::Structure>>& built) {
    const auto values = std::views::transform(
        built, [](const std::unique_ptr<crysta::Structure>& structure) -> const crysta::Structure& { return *structure; });
    return {values.begin(), values.end()};
}

// The project's structures by name alone, in its order: what crysta's offer of methods reads of them.
std::vector<crysta::Structure> structure_names(const Project& project) {
    std::vector<std::unique_ptr<crysta::Structure>> built;
    built.reserve(project.structures.size());
    for (const auto& structure : project.structures) built.push_back(structure_name(*structure));
    return structure_values(built);
}

// What a calculation leaves out: the structures no enabled link names, with the aliases and constraints that are
// theirs alone. Each went through a whole calculation as it is now, so its symmetry is proved, its dependents hold
// their values and crysta accepted it; an edited one is another structure and goes through again. crysta keeps its
// name, which the disabled links still give.
struct SetAside {
    std::vector<bool> structures;  // by place in the project; empty when nothing is left out
    std::set<std::string> aliases;
    std::set<std::string> constraints;

    bool holds(std::size_t structure) const { return structure < structures.size() && structures[structure]; }
    bool empty() const { return structures.empty(); }
};

// The structures that went through a whole calculation, each as it was, with the declared relations.
class CalculatedStructures {
   public:
    bool holds(const std::string& text, const MagneticDescription& magnetic) const {
        const std::scoped_lock lock(guard_);
        const auto found = kept_.find(text);
        return found != kept_.end() && found->second == magnetic;
    }
    void add(std::string text, const MagneticDescription& magnetic) {
        const std::scoped_lock lock(guard_);
        if (kept_.size() >= 512) kept_.clear();
        kept_.insert_or_assign(std::move(text), magnetic);
    }

   private:
    mutable std::mutex guard_;
    std::map<std::string, MagneticDescription> kept_;
};
CalculatedStructures& calculated_structures() {
    static CalculatedStructures kept;
    return kept;
}

std::string declared_relations_text(const Project& project) {
    std::string text;
    const auto put = [&text](const std::string& part) { text += std::to_string(part.size()) + ':' + part; };
    for (const auto& alias : project.aliases) {
        put(alias->id.value());
        put(alias->parameter_unique_name.value());
    }
    text += '|';
    for (const auto& constraint : project.constraints) {
        put(constraint->id.value());
        put(constraint->expression.value());
        text += constraint->enabled.get() ? '1' : '0';
    }
    return text + '|';
}

// Every structure a link, a texture row or an extracted intensity makes a calculation read is kept.
std::vector<bool> structures_not_read(const Project& project) {
    std::vector<bool> idle(project.structures.size(), project.structures.size() > 1);
    const auto keep = [&](const std::string& name) {
        for (std::size_t at = 0; at < idle.size(); ++at) {
            if (datablock_key(project.structures[at]->name, "structure") == datablock_key(name, "structure")) idle[at] = false;
        }
    };
    for (std::size_t at = 0; at < idle.size(); ++at) {
        if (!project.structures[at]->calc_method.empty()) idle[at] = false;
    }
    for (const auto& bank : project.experiments) {
        bool enabled = false;
        for (const auto& link : bank->linked_structures) {
            if (!link->enabled.get()) continue;
            enabled = true;
            keep(link->structure_id.value());
        }
        if (!enabled) return {};  // nothing enabled to calculate: crysta decides on the whole project
        for (const auto& row : bank->preferred_orientation) keep(row->structure_id.value());
        for (const auto& row : bank->extracted_intensities) keep(row->structure_id.value());
        if (!bank->preferred_orientation.empty()) keep(bank->linked_structures.front()->structure_id.value());
    }
    return idle;
}

// Which of `idle` the declared relations tie to anything else is kept; the aliases and constraints of the others alone
// are left out with them.
void set_relations_aside(const Project& project, SetAside& aside) {
    const std::size_t none = project.structures.size();
    std::map<std::string, std::size_t> owner;  // alias id -> the structure left out whose parameter it names
    for (const auto& alias : project.aliases) {
        const std::string& name = alias->parameter_unique_name.value();
        std::size_t held = none;
        for (std::size_t at = 0; at < none; ++at) {
            const std::string block = datablock_key(project.structures[at]->name, "structure") + '.';
            if (aside.holds(at) && name.starts_with(block)) held = at;
        }
        // The same id or an experiment of the same name: let crysta read the whole.
        if (!owner.emplace(alias->id.value(), held).second) {
            aside = {};
            return;
        }
        for (const auto& bank : project.experiments) {
            if (held != none && name.starts_with(bank->name.value() + '.')) aside.structures[held] = false;
        }
    }
    const auto names = [](const std::string& expression) {
        std::set<std::string> found;
        for (std::size_t at = 0; at < expression.size();) {
            const auto word = [&](std::size_t i) {
                const auto c = static_cast<unsigned char>(expression[i]);
                return std::isalnum(c) != 0 || c == '_';
            };
            if (!word(at)) {
                ++at;
                continue;
            }
            const std::size_t start = at;
            while (at < expression.size() && word(at)) ++at;
            found.insert(expression.substr(start, at - start));
        }
        return found;
    };
    std::vector<std::pair<std::string, std::set<std::size_t>>> reads;
    for (const auto& constraint : project.constraints) {
        std::set<std::size_t> owners;
        for (const std::string& name : names(constraint->expression.value())) {
            if (const auto found = owner.find(name); found != owner.end()) owners.insert(found->second);
        }
        if (owners.size() > 1) {
            for (const std::size_t at : owners) {
                if (at != none) aside.structures[at] = false;
            }
        }
        reads.emplace_back(constraint->id.value(), std::move(owners));
    }
    for (const auto& [id, at] : owner) {
        if (at != none && aside.holds(at)) aside.aliases.insert(id);
    }
    for (const auto& [id, owners] : reads) {
        if (owners.size() == 1 && *owners.begin() != none && aside.holds(*owners.begin())) aside.constraints.insert(id);
    }
}

SetAside set_aside(const Project& project) {
    SetAside aside{structures_not_read(project), {}, {}};
    if (std::ranges::find(aside.structures, true) == aside.structures.end()) return {};
    const std::string relations = declared_relations_text(project);
    for (std::size_t at = 0; at < aside.structures.size(); ++at) {
        const Structure& structure = *project.structures[at];
        if (aside.structures[at]) {
            aside.structures[at] =
                calculated_structures().holds(relations + detail::conversion_text(structure), structure.magnetic);
        }
    }
    set_relations_aside(project, aside);
    return std::ranges::find(aside.structures, true) == aside.structures.end() ? SetAside{} : aside;
}

// After a whole calculation, its converted structures as they are now.
void remember_calculated(const Project& project, const SetAside& aside) {
    const std::string relations = declared_relations_text(project);
    for (std::size_t at = 0; at < project.structures.size(); ++at) {
        const Structure& structure = *project.structures[at];
        if (!aside.holds(at)) calculated_structures().add(relations + detail::conversion_text(structure), structure.magnetic);
    }
}

std::vector<crysta::Structure> to_crysta_structures(const Project& model, bool accept = true, const SetAside& aside = {}) {
    std::vector<std::unique_ptr<crysta::Structure>> built;
    built.reserve(model.structures.size());
    for (const auto& structure : model.structures) {
        if (aside.holds(built.size())) {
            built.push_back(structure_name(*structure));
            continue;
        }
        // NOLINTNEXTLINE(modernize-make-unique) — make_unique would move the built prvalue
        built.emplace_back(new crysta::Structure(to_crysta_structure(*structure)));
        // A calculation takes a magnetic structure only as crysta's rule admits it, whatever
        // edit reached it (edi ADR-0078).
        if (accept && !built.back()->magnetic_operations->empty()) {
            crysta::check_magnetic_acceptance(*built.back());
        }
    }
    return structure_values(built);
}

crysta::Project build_crysta_project(const Structure& structure, const ExperimentBase& experiment) {
    if (!structure.magnetic->operations.empty()) {
        check_magnetic_acceptance(structure);  // as for every structure a calculation takes
    }
    return crysta::Project(to_crysta_structure(structure), detail::to_crysta_experiment(experiment));
}


crysta::NeutronScattering select_scattering(const Structure& structure) {
    // Honour the model's element->b_c map when supplied; fall back to crysta's default neutron table.
    return structure.scattering_lengths_fm.empty()
               ? crysta::load_neutron_scattering()
               : crysta::NeutronScattering(structure.scattering_lengths_fm);
}

// Make a converted experiment FIT-ready. Historically the forward builder emitted the 3-term
// calibration and crysta's fit path read instrument[3] — the reciprocal term — so this padded a
// fixed 0.0 there. Since crysta's builder stamps the 4-wide instrument itself, and since edi's
// model CARRIES the reciprocal and the conversion passes it through (`d_to_tof_reciprocal`
// below), so the guard here can no longer fire; it stays as a fail-safe for a caller that hands
// in a hand-built 3-term experiment.
void make_fit_ready(crysta::ExperimentBase& built) {
    // The reciprocal pad is TOF-only by construction: the CW instrument layout is with no
    // reciprocal slot — crysta's CW free_from_model reads exactly those, so a CW experiment
    // is already fit-ready as converted and padding it would corrupt the layout.
    if (built.kind != crysta::BeamModeEnum::TimeOfFlight || built.reflections.has_value()) {
        return;
    }
    if (built.instrument.size() < 4) {
        built.instrument.emplace_back(0.0, crysta::CALIBRATION,
                                      crysta::ParameterLabel("calib_d_to_tof_reciprocal"));
    }
}

// ---------------------------------------------------------------------------------------------
// index helpers — the halves that hold crysta::Parameter pointers (Slot/Index, build_index,
// validate_index, cross_check_free_set) stay in this TU (ADR-0003): no crysta type reaches a
// header, a binding or a host. Their edi-only halves — the peak slot table and the identity-path
// grammar (parameter_paths.cpp), the canonical source encoding (canonical_encoding.cpp) and the
// site-identity check (fit_policy.cpp) — moved out in so they are unit-testable without the
// engine. Since retired the CachedForwardModel, nothing in edi_core calls the three
// crysta-holding helpers; the internal probe still exercises them.
// ---------------------------------------------------------------------------------------------


// One indexed parameter: the engine Parameter a mutation must click, and the edi model Parameter
// that mirrors it. Built together in ONE traversal so the two sides cannot drift.
struct Slot {
    crysta::Parameter* engine;
    Parameter* model;
};
using Index = std::map<std::string, Slot>;

// --- the parameter index ------------------------------------------------------------------------
//
// Maps every edi identity path to (engine Parameter, model Parameter). The path grammar is exactly
// the FitResultBase key grammar, so a FitResultBase key is directly usable as a set() path.
// `cproject` must already be in its FINAL storage: these pointers alias its members.
Index build_index(Project& model, crysta::Project& cproject) {
    Index index;
    crysta::Structure& cstructure = cproject.structure();
    crysta::ExperimentBase& cexperiment = cproject.experiment();

    Cell& cell = model.structure().cell;
    Parameter* const model_cell[6] = {&cell.length_a,     &cell.length_b,    &cell.length_c,
                                      &cell.angle_alpha, &cell.angle_beta, &cell.angle_gamma};
    const char* const cell_names[6] = {"length_a",    "length_b",   "length_c",
                                       "angle_alpha", "angle_beta", "angle_gamma"};
    for (std::size_t i = 0; i < 6; ++i) {
        index.emplace(std::string("structure.cell.") + cell_names[i],
                      Slot{&cstructure.cell.parameters[i], model_cell[i]});
    }

    for (std::size_t site = 0; site < model.structure().atom_sites.size(); ++site) {
        AtomSite& atom = *model.structure().atom_sites[site];
        crysta::AtomSite& catom = cstructure.atom_sites[site];
        const std::string base = "structure.atom_sites[" + atom.id + "].";
        index.emplace(base + "fract_x", Slot{&catom.fract[0], &atom.fract_x});
        index.emplace(base + "fract_y", Slot{&catom.fract[1], &atom.fract_y});
        index.emplace(base + "fract_z", Slot{&catom.fract[2], &atom.fract_z});
        index.emplace(base + "occupancy", Slot{&catom.occupancy, &atom.occupancy});
        index.emplace(base + "adp_iso", Slot{&catom.adp_iso, &atom.adp_iso});
    }
    for (std::size_t row = 0; row < model.structure().atom_site_aniso.size(); ++row) {
        AtomSiteAniso& tensor = *model.structure().atom_site_aniso[row];
        crysta::AtomSiteAniso& ctensor = cstructure.atom_site_aniso[row];
        const std::string base = "structure.atom_site_aniso[" + tensor.id + "].";
        const char* const names[6] = {"adp_11", "adp_22", "adp_33", "adp_12", "adp_13", "adp_23"};
        const std::vector<Parameter*> components = tensor.parameters();
        for (std::size_t k = 0; k < 6; ++k) {
            index.emplace(base + names[k], Slot{&ctensor.adp[k], components[k]});
        }
    }

    ExperimentBase& experiment = model.experiment();
    for (std::size_t i = 0; i < detail::kPeakSlots.size(); ++i) {
        // The same engine slot is beta_1 or kappa, depending on the profile.
        if (i == 3 && ikeda_carpenter_slot(experiment)) {
            index.emplace("experiment.instrument_profile.storage_kappa",
                          Slot{&cexperiment.peak[i], &*experiment.peak.storage_kappa});
        } else {
            index.emplace(std::string("experiment.") + detail::kPeakSlots[i].first,
                          Slot{&cexperiment.peak[i], &detail::kPeakSlots[i].second(experiment)});
        }
    }
    index.emplace("experiment.instrument.calib_d_to_tof_offset",
                  Slot{&cexperiment.instrument[0], &experiment.instrument.calib_d_to_tof_offset});
    index.emplace("experiment.instrument.calib_d_to_tof_linear",
                  Slot{&cexperiment.instrument[1], &experiment.instrument.calib_d_to_tof_linear});
    index.emplace("experiment.instrument.calib_d_to_tof_quadratic",
                  Slot{&cexperiment.instrument[2], &experiment.instrument.calib_d_to_tof_quadratic});
    index.emplace("experiment.instrument.calib_d_to_tof_reciprocal",
                  Slot{&cexperiment.instrument[3], &experiment.instrument.calib_d_to_tof_reciprocal});
    // Address a loop row by its id, never its position, as parameter_paths names it.
    index.emplace("experiment.linked_structures[" + experiment.linked_structure().structure_id.value() + "].scale",
                  Slot{&cexperiment.scale(), &experiment.linked_structure().scale});
    if (experiment.linked_structure().has_extinction() && !cexperiment.linked_structures.empty() &&
        cexperiment.linked_structures.at(0).has_extinction()) {
        index.emplace("experiment.linked_structures[" + experiment.linked_structure().structure_id.value() +
                          "].extinction",
                      Slot{&cexperiment.linked_structures.at(0).extinction, &experiment.linked_structure().extinction});
    }
    for (std::size_t i = 0; i < experiment.background.size(); ++i) {
        index.emplace(
            "experiment.background[" + experiment.background[i]->id.value() + "].intensity",
            Slot{&cexperiment.background[i].intensity, &experiment.background[i]->intensity});
    }
    for (std::size_t i = 0; i < experiment.background_terms.size(); ++i) {
        index.emplace("experiment.background[" + experiment.background_terms[i]->id.value() + "].coef",
                      Slot{&cexperiment.background_terms[i].coef, &experiment.background_terms[i]->coef});
    }
    // Presence-tracked: a model that never declared abscor1 has no such path, so a set() on it is an
    // unknown path rather than a silent write to a 0 the model never carried.
    if (experiment.absorption.abscor1 && !cexperiment.absorption.empty()) {
        index.emplace("experiment.absorption.abscor1",
                      Slot{&cexperiment.absorption[0], &*experiment.absorption.abscor1});
    }
    // The CW families carry the single mu_r body at absorption[0] (crysta's cwl layout),
    // refinable exactly as abscor1. The family contract keeps mu_r and the TOF ABSCOR1 mutually
    // exclusive; a hand-built model carrying both fails closed at the injectivity check
    // below rather than silently double-mapping the slot.
    if (experiment.absorption.mu_r && !cexperiment.absorption.empty()) {
        index.emplace("experiment.absorption.mu_r",
                      Slot{&cexperiment.absorption[0], &*experiment.absorption.mu_r});
    }
    // The one preferred-orientation row, crysta's [march_r, march_random_fract] layout.
    if (experiment.preferred_orientation.size() != 0 && cexperiment.texture() != nullptr) {
        PrefOrient& row = *experiment.preferred_orientation[0];
        const std::string texture = "experiment.preferred_orientation[" + row.structure_id.value() + "].";
        index.emplace(texture + "march_r", Slot{cexperiment.texture()->march.data(), &row.march_r});
        index.emplace(texture + "march_random_fract",
                      Slot{cexperiment.texture()->march.data() + 1, &row.march_random_fract});
    }
    // ADR-0129: the microstructure and shape rows and the coefficients, built one to one in this order, under
    // the paths parameter_paths gives them.
    namespace names = crysta::microstructure;
    if (experiment.sample_broadening.size() == cexperiment.sample_broadening.size()) {
        for (std::size_t i = 0; i < experiment.sample_broadening.size(); ++i) {
            SampleBroadening& row = *experiment.sample_broadening[i];
            crysta::PhaseBroadening& crow = cexperiment.sample_broadening[i];
            const std::vector<Parameter*> parameters = row.parameters();
            crysta::Parameter* const engine[6] = {&crow.size_mixing,  &crow.strain_mixing, &crow.isotropic[0],
                                                  &crow.isotropic[1], &crow.isotropic[2],  &crow.isotropic[3]};
            const std::string base =
                "experiment." + std::string(names::kCategory) + "[" + row.structure_id.value() + "].";
            for (std::size_t k = 0; k < 6; ++k) {
                index.emplace(base + parameters[k]->spec->name, Slot{engine[k], parameters[k]});
            }
        }
    }
    if (experiment.microstructure_shape.size() == cexperiment.microstructure_shapes.size()) {
        for (std::size_t i = 0; i < experiment.microstructure_shape.size(); ++i) {
            MicrostructureShape& row = *experiment.microstructure_shape[i];
            crysta::MicrostructureShape& crow = cexperiment.microstructure_shapes[i];
            const std::vector<Parameter*> parameters = row.parameters();
            crysta::Parameter* const engine[7] = {&crow.lengths[0], &crow.lengths[1], &crow.lengths[2], &crow.angles[0],
                                                  &crow.angles[1],  &crow.angles[2],  &crow.tau};
            const std::string base =
                "experiment." + std::string(names::kShapeCategory) + "[" + row.structure_id.value() + "].";
            for (std::size_t k = 0; k < 7; ++k) {
                index.emplace(base + parameters[k]->spec->name, Slot{engine[k], parameters[k]});
            }
        }
    }
    const auto coefficients = [&](auto& rows, auto& engine, std::string_view category) {
        for (std::size_t i = 0; i < rows.size() && i < engine.size(); ++i) {
            auto& row = *rows[i];
            index.emplace("experiment." + std::string(category) + "[" + row.structure_id.value() + "]." +
                              row.label.value(),
                          Slot{&engine[i].value, &row.value});
        }
    };
    coefficients(experiment.size_coefficients, cexperiment.size_coefficients, names::kSizeCoefficientCategory);
    coefficients(experiment.strain_coefficients, cexperiment.strain_coefficients, names::kStrainCoefficientCategory);
    // FullProf's special reflections, row by row in the order they cross.
    for (std::size_t r = 0; r < experiment.special_reflections.size() && r < cexperiment.special_reflections.size(); ++r) {
        SpecialReflection& row = *experiment.special_reflections[r];
        crysta::SpecialReflection& crow = cexperiment.special_reflections[r];
        const std::string base = "experiment.special_reflections[" + row.id.value() + "].";
        index.emplace(base + "broad_gauss_sigma_0", Slot{&crow.broad_gauss_sigma_0, &row.broad_gauss_sigma_0});
        index.emplace(base + "broad_lorentz_gamma_0", Slot{&crow.broad_lorentz_gamma_0, &row.broad_lorentz_gamma_0});
        index.emplace(base + "calib_d_to_tof_offset", Slot{&crow.calib_d_to_tof_offset, &row.calib_d_to_tof_offset});
    }
    return index;
}

// --- V1: sentinel-injection totality proof -------------------------------------------------------
//
// Proves build_index selects exactly the engine Parameter that received each path's edi value, for
// FIXED parameters as well as free ones: assign every path a distinct sentinel in a throwaway copy,
// rebuild the engine project from it, and require each indexed engine Parameter to carry its own
// path's sentinel. Catches transposition, peak[]/background[] off-by-one, wrong site and wrong
// calibration slot. Then injectivity, then whole-tree completeness.
//
// It runs on a COPY, so the live project's clocks are never polluted; edi builds unbounded
// parameters, so any sentinel is legal, and the probe is never evaluated.
[[maybe_unused]] void validate_index(const Project& model, const Index& index, crysta::Project& cproject) {
    std::vector<std::string> paths;
    paths.reserve(index.size());
    for (const auto& entry : index) paths.push_back(entry.first);

    Project probe = model;
    crysta::Project seed = build_crysta_project(probe.structure(), probe.experiment());
    make_fit_ready(seed.experiment());
    Index seed_index = build_index(probe, seed);
    if (seed_index.size() != index.size()) {
        throw std::invalid_argument("edi cached model: index validation failed (unstable index size)");
    }
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto it = seed_index.find(paths[i]);
        if (it == seed_index.end()) {
            throw std::invalid_argument("edi cached model: index validation failed (path '" +
                                        paths[i] + "' is not reproducible)");
        }
        it->second.model->value = 1.0e6 + static_cast<double>(i);
    }

    crysta::Project rebuilt = build_crysta_project(probe.structure(), probe.experiment());
    make_fit_ready(rebuilt.experiment());

    // Check THE INDEX UNDER TEST, not a freshly rebuilt one — otherwise the validator would only be
    // confirming build_index against itself and would accept any wrong mapping handed to it.
    //
    // `cproject` and `rebuilt` are built from the same model shape by the same code, so their
    // traversal orders coincide: a POSITION in collect_parameters() names a slot independently of
    // build_index. So map each indexed engine pointer to its position in the live project, and
    // require the same position in the sentinel-laden rebuild to carry that path's sentinel. A
    // transposed index yields a different position and therefore the wrong sentinel.
    const std::vector<crysta::Parameter*> live_slots = cproject.collect_parameters();
    const std::vector<crysta::Parameter*> rebuilt_slots = rebuilt.collect_parameters();
    if (live_slots.size() != rebuilt_slots.size()) {
        throw std::invalid_argument(
            "edi cached model: index validation failed (engine layout is not reproducible)");
    }
    std::map<const crysta::Parameter*, std::size_t> position;
    for (std::size_t i = 0; i < live_slots.size(); ++i) position.emplace(live_slots[i], i);

    // The cell paths' expected sentinels go through the completion contract (fork 2): a dependent
    // cell parameter's engine slot carries its LEADER's sentinel and a symmetry-fixed angle carries
    // its constant, per crysta's own freedom map — so V1 now also proves the completion is applied
    // through that map, not just that the six slots line up.
    const crysta::CellFreedom freedom =
        structure_freedom(model.structure(), resolve_group(model.structure()));
    std::map<std::string, double> sentinel_of_path;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        sentinel_of_path.emplace(paths[i], 1.0e6 + static_cast<double>(i));
    }
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const crysta::Parameter* engine = index.at(paths[i]).engine;
        const auto slot = position.find(engine);
        if (slot == position.end()) {
            throw std::invalid_argument(
                "edi cached model: index validation failed — path '" + paths[i] +
                "' addresses a parameter outside this project");
        }
        double expected = 1.0e6 + static_cast<double>(i);
        if (const std::optional<std::size_t> cell_index = detail::cell_path_slot(paths[i])) {
            // A dependent cell slot carries its LEADER's sentinel and a fixed angle its constant,
            // so two dependent (or two fixed) slots are value-indistinguishable and a sentinel
            // check alone would accept their transposition. The cell has what no other block has —
            // a canonical addressable layout (cell.parameters[i], dictionary order) — so the six
            // slots are proven by ADDRESS IDENTITY instead, which detects any cell transposition
            // outright; the value check below then proves the completion put the mapped value there.
            if (engine != &cproject.structure().cell.parameters[*cell_index]) {
                throw std::invalid_argument(
                    "edi cached model: index validation failed — path '" + paths[i] +
                    "' does not address its dictionary-order engine cell slot");
            }
            const int leader = freedom.follows[*cell_index];
            if (leader == crysta::CellFreedom::kFixed) {
                expected = freedom.fixed[*cell_index];
            } else {
                // Checked lookup: an index missing its leader's path must be the structured
                // refusal every other defect here gets, never an uncaught std::out_of_range.
                const std::string leader_path =
                    std::string("structure.cell.") + detail::kCellPathNames[static_cast<std::size_t>(leader)];
                const auto leader_sentinel = sentinel_of_path.find(leader_path);
                if (leader_sentinel == sentinel_of_path.end()) {
                    throw std::invalid_argument(
                        "edi cached model: index validation failed — path '" + paths[i] +
                        "' depends on missing leader path '" + leader_path + "'");
                }
                expected = leader_sentinel->second;
            }
        }
        if (rebuilt_slots[slot->second]->value() != expected) {
            throw std::invalid_argument(
                "edi cached model: index validation failed — path '" + paths[i] +
                "' does not address the engine parameter that carries its value");
        }
    }

    // Injectivity: no two paths may address the same engine parameter.
    std::set<const crysta::Parameter*> engines;
    for (const auto& entry : index) {
        if (!engines.insert(entry.second.engine).second) {
            throw std::invalid_argument("edi cached model: index validation failed — path '" +
                                        entry.first + "' aliases another path's engine parameter");
        }
    }

    // Completeness: every engine parameter reachable in the LIVE project is either indexed or one of
    // the deliberately unmapped slots, asserted by address rather than by count.
    crysta::ExperimentBase& cexperiment = cproject.experiment();
    std::set<const crysta::Parameter*> allowed_unmapped;
    if (!model.experiment().absorption.abscor1 && !model.experiment().absorption.mu_r &&
        !cexperiment.absorption.empty()) {
        allowed_unmapped.insert(&cexperiment.absorption[0]);  // absent in the model
    }
    for (const crysta::Parameter* parameter : cproject.collect_parameters()) {
        if (engines.count(parameter) != 0 || allowed_unmapped.count(parameter) != 0) continue;
        throw std::invalid_argument(
            "edi cached model: index validation failed — engine parameter '" + parameter->name() +
            "' is reachable in the project but addressed by no identity path");
    }
}

// --- V2: positional-aware free-set cross-check ---------------------------------------------------
//
// Re-proves, against crysta's OWN label emission, that the translation is total and that the index
// addresses the same parameters the engine will refine. Pointer identity is required only when the
// engine supplies a handle: positional basics are emitted with parameter == nullptr because crysta
// refines them through the constraint basis rather than the site Parameter (residual.hpp:51-58,
// residual.cpp:1590-1594). Requiring identity there would reject any model that frees a coordinate —
// which the acceptance model does; V1 already proves those coordinate pointers independently. Takes
// the free set the caller already computed, so it can run BOTH at construction (best effort) and at
// fit() (where a free set is required anyway and the check therefore always applies).
[[maybe_unused]] void cross_check_free_set(Project& model, const Index& index,
                          const std::vector<crysta::FreeParameter>& free_set) {
    for (const crysta::FreeParameter& free : free_set) {
        const std::optional<detail::ResolvedParameter> resolved =
            detail::resolve_label(model.structure(), model.experiment(), free.label);
        if (!resolved) {
            throw std::invalid_argument(
                "edi cached model: engine free-set label '" + free.label +
                "' does not resolve to an edi model parameter (unmapped engine label)");
        }
        const auto it = index.find(resolved->path);
        if (it == index.end()) {
            throw std::invalid_argument("edi cached model: engine free-set label '" + free.label +
                                        "' resolves to unindexed path '" + resolved->path + "'");
        }
        if (free.parameter == nullptr) {
            if (free.kind != crysta::FreeKind::POSITIONAL_BASIC || free.basic_index < 0) {
                throw std::invalid_argument(
                    "edi cached model: engine free-set label '" + free.label +
                    "' supplied no parameter handle and is not a positional basic");
            }
            continue;  // refined through the constraint basis; V1 covers the coordinate pointer
        }
        if (it->second.engine != free.parameter) {
            throw std::invalid_argument("edi cached model: engine free-set label '" + free.label +
                                        "' addresses a different parameter than path '" +
                                        resolved->path + "'");
        }
    }
}

// An engine experiment never moves, so a std::vector of them may never grow — libc++ refuses to
// instantiate the relocation (crysta #217's macOS build). Each conversion is built in place on the
// heap, and the engine project's list is copied from them once, at its final size.
using BuiltExperiments = std::vector<std::unique_ptr<crysta::BraggPdExperiment>>;

// `experiment` converted, built in place on the heap and appended to `built`.
crysta::BraggPdExperiment& build_on_heap(BuiltExperiments& built, const ExperimentBase& experiment,
                                         bool for_relations = false) {
    // NOLINTNEXTLINE(modernize-make-unique) — make_unique would move the converted prvalue
    std::unique_ptr<crysta::BraggPdExperiment> owned(
        new crysta::BraggPdExperiment(detail::to_crysta_experiment(experiment, for_relations)));
    built.push_back(std::move(owned));
    return *built.back();
}

std::vector<crysta::BraggPdExperiment> experiment_list(const BuiltExperiments& built) {
    const auto values = std::views::transform(
        built, [](const std::unique_ptr<crysta::BraggPdExperiment>& experiment)
                   -> const crysta::BraggPdExperiment& { return *experiment; });
    return std::vector<crysta::BraggPdExperiment>(values.begin(), values.end());
}

}  // namespace

// The declared `_sequential_fit.*` block crosses the boundary field-for-field — the two structs
// mirror each other by construction, and the loop/CSV consumers are crysta's alone. Filled in
// place: the engine's block holds a keyed collection, so it never moves.
namespace {
// The engine carries the setting to the project file and back; an engine older than it has no such item.
template <class Engine>
void carry_save_patterns(bool on, Engine& engine) {
    if constexpr (requires { engine.save_patterns = on; }) engine.save_patterns = on;
}
}  // namespace

void fill_crysta_sequential(const SequentialFitConfig& config,
                            crysta::SequentialFitConfig& converted) {
    carry_save_patterns(config.save_patterns, converted);
    converted.data_dir = config.data_dir;
    converted.file_pattern = config.file_pattern;
    converted.reverse = config.reverse;
    converted.parallel_fits = config.parallel_fits;
    converted.template_file = config.template_file;
    converted.extract.clear();
    converted.extract.reserve(config.extract.size());
    for (const auto& rule : config.extract) {
        converted.extract.push_back({rule->id.value(), rule->target, rule->pattern, rule->required});
    }
    converted.experiments.clear();
    converted.experiments.reserve(config.experiments.size());
    for (const auto& member : config.experiments) {
        converted.experiments.push_back({member->experiment_id.value(), member->file_pattern});
    }
    std::vector<std::string> shared;
    for (const auto& row : config.shared) {
        shared.push_back(row->parameter_unique_name.value());
    }
    converted.set_shared_names(shared);
    converted.starts.clear();
    for (const auto& row : config.starts) {
        if (row->serial == kConsumedFitStart) continue;  // a fit used it; its removal did not finish
        const std::string& point = row->point.value();
        const std::string& name = row->parameter_unique_name.value();
        crysta::ParametricStart start{crysta::parametric_start_id(point, name), point, name, row->value.get()};
        start.serial = row->serial;  // the edit's own number, to tell which edits the fit used
        converted.starts.push_back(start);
    }
}

std::string effective_scan_template_file(const Project& scan, const ScanDatasets& datasets) {
    if (!scan.sequential_fit.template_file.empty() || datasets.files.empty()) {
        return scan.sequential_fit.template_file;
    }
    return datasets.files.front();
}

std::string effective_scan_template_file(const Project& scan) {
    if (!scan.sequential_fit.template_file.empty()) {
        return scan.sequential_fit.template_file;
    }
    try {
        return effective_scan_template_file(scan, scan_datasets(scan));
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — no listing, no template dataset
        return {};
    }
}

void adopt_save_location(Project& project, const std::string& directory) {
    // The base the declaration was read against: an archive's unpacked folder until the first save, else the project.
    const std::string from = project.scan_data_root.empty() ? project.path : project.scan_data_root;
    if (!from.empty() && !project.sequential_fit.data_dir.empty()) {
        project.sequential_fit.data_dir =
            crysta::relink_sequential_data_dir(from, project.sequential_fit.data_dir, directory);
    }
    // Linked data files the same way.
    for (const auto& experiment : project.experiments) {
        if (!from.empty() && !experiment->data_path.empty()) {
            experiment->data_path = crysta::relink_sequential_data_dir(from, experiment->data_path, directory);
        }
    }
    project.path = directory;
    project.metadata.path = directory;
    project.scan_data_root.clear();
}

std::string linked_data_file(const std::string& project_root, const std::string& data_path) {
    const std::filesystem::path declared(data_path);
    return (declared.is_absolute() ? declared : std::filesystem::absolute(std::filesystem::path(project_root)) / declared)
        .lexically_normal()
        .string();
}

bool save_regenerates(const std::string& relative) {
    return crysta::save_regenerates(project_relative_name(relative));
}

std::string linked_data_file(const Project& project, const std::string& data_path) {
    return linked_data_file(project.path.empty() ? project.scan_data_root : project.path, data_path);
}

namespace {
// A local link to a file outside the project's folder: the files an archive's checksum rule covers (ADR-0069).
bool outside_link(const Project& project, const BraggPdExperiment& experiment, std::filesystem::path& file) {
    if (!experiment.collection_id.empty() || !experiment.data_url.empty() || experiment.data_path.empty() ||
        experiment.data_path.starts_with(".edi-link-not-found/"))
        return false;
    file = linked_data_file(project, experiment.data_path);
    const std::string& root = project.path.empty() ? project.scan_data_root : project.path;
    if (root.empty()) return true;
    const std::filesystem::path inside =
        file.lexically_relative(std::filesystem::absolute(std::filesystem::path(root)).lexically_normal());
    return inside.empty() || *inside.begin() == "..";
}
}  // namespace

void record_linked_file_digests(Project& project) {
    for (const auto& experiment : project.experiments) {
        std::filesystem::path file;
        std::error_code error;
        if (!experiment->data_digest.empty() || !outside_link(project, *experiment, file) ||
            !std::filesystem::is_regular_file(file, error))
            continue;
        experiment->data_digest = online::file_sha256(file.string());
    }
}

namespace {
// Size, modification time and change time from one stat: what a checked file must keep to stay proven. Windows reads
// no change time (ADR-0069).
std::string checked_file_state(const std::string& path) {
#ifndef _WIN32
    struct stat status {};
    if (::stat(path.c_str(), &status) != 0 || !S_ISREG(status.st_mode)) return {};
#if defined(__APPLE__)
    const timespec written = status.st_mtimespec, changed = status.st_ctimespec;
#else
    const timespec written = status.st_mtim, changed = status.st_ctim;
#endif
    const auto time = [](const timespec& at) { return std::to_string(at.tv_sec) + '.' + std::to_string(at.tv_nsec); };
    return std::to_string(status.st_size) + ' ' + time(written) + ' ' + time(changed);
#else
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return {};
    const auto size = std::filesystem::file_size(path, error);
    if (error) return {};
    const auto written = std::filesystem::last_write_time(path, error);
    if (error) return {};
    return std::to_string(size) + ' ' + std::to_string(written.time_since_epoch().count());
#endif
}

// What each check found, by file: a file whose state has not moved since is not hashed again, whether it proved to
// be the recorded file or not.
struct CheckedFile {
    std::string digest;
    std::string state;
    std::optional<online::VerifiedView> view;  // empty: the file was not the recorded one
};
std::mutex& checked_files_lock() {
    static std::mutex lock;
    return lock;
}
std::map<std::string, CheckedFile>& checked_files() {
    static std::map<std::string, CheckedFile> files;
    return files;
}

// The outside local link of `experiment` that a recorded SHA-256 governs, a link marked not found included (a file put
// at its place later is not the recorded one by default). Empty for any other link.
std::string recorded_link_file(const Project& project, const BraggPdExperiment& experiment) {
    if (experiment.data_digest.empty() || !experiment.collection_id.empty() || !experiment.data_url.empty() ||
        experiment.data_path.empty())
        return {};
    if (experiment.data_path.starts_with(".edi-link-not-found/")) return linked_data_file(project, experiment.data_path);
    std::filesystem::path file;
    return outside_link(project, experiment, file) ? file.string() : std::string();
}
}  // namespace

std::string checked_linked_file(const std::string& file, const std::string& digest) {
    const auto not_found = [&file] {
        return IoError("Data not found: " + file + " is not the file the project recorded; locate it again");
    };
    const std::string state = checked_file_state(file);
    if (state.empty()) throw not_found();
    {
        const std::lock_guard held(checked_files_lock());
        const auto found = checked_files().find(file);
        if (found != checked_files().end() && found->second.digest == digest && found->second.state == state) {
            if (!found->second.view) throw not_found();
            return found->second.view->path;
        }
    }
    CheckedFile checked{digest, state, std::nullopt};
    // The copy is checked against the digest as it is made; one made earlier is the same bytes, so the source is
    // hashed here as well. A file that moved while it was read is checked again on the next call.
    if (online::file_sha256(file) == digest) {
        try {
            // The user's own file: any name the system allows (a space or an accent), not the cache's names.
            checked.view = online::verified_file_view(digest, file, NameRule::project);
        } catch (const std::invalid_argument&) {
            checked.view.reset();
        }
    }
    if (checked_file_state(file) != state) throw not_found();
    const std::lock_guard held(checked_files_lock());
    // A reader holds only the copy's path (a fit, for its whole run): the copy stays while this process runs, also
    // after a later check of its source fails.
    static std::vector<std::shared_ptr<const void>> leases;
    if (checked.view) leases.push_back(checked.view->lease);
    const auto& kept = checked_files()[file] = std::move(checked);
    if (!kept.view) throw not_found();
    return kept.view->path;
}

void require_recorded_series_file(const Project& project) { (void)recorded_series_view(project); }

std::string recorded_series_view(const Project& project) {
    const BraggPdExperiment* series = hdf5_series_experiment(project);
    if (series == nullptr) return {};
    const std::string file = recorded_link_file(project, *series);
    return file.empty() ? std::string() : checked_linked_file(file, series->data_digest);
}

std::pair<std::string, std::string> recorded_series_link(const Project& project) {
    const BraggPdExperiment* series = hdf5_series_experiment(project);
    if (series == nullptr) return {};
    std::string file = recorded_link_file(project, *series);
    if (file.empty()) return {};
    return {std::move(file), series->data_digest};
}

std::string carried_project_record(const std::string& text) {
    // The writer replaces the structure view category. Remove its items before the writer inserts category
    // separators, so moving that category or omitting its defaults leaves the same carried text.
    std::string carried;
    for (const auto& item : crysta::project_record_items(text)) {
        std::string tag = item.tag;
        tag = ascii_lower(std::move(tag));
        if (tag.starts_with("_structure_view.")) continue;
        for (const auto& line : item.lines) carried += line + '\n';
    }
    return crysta::carried_project_record(carried);
}

std::vector<ProjectRecordItem> project_record_items(const std::string& text) {
    std::vector<ProjectRecordItem> items;
    for (const crysta::ProjectRecordItem& item : crysta::project_record_items(text))
        items.push_back({item.tag, item.value, item.text_field, item.text_closed, item.text});
    return items;
}

bool holds_measured_data(const BraggPdExperiment& experiment) {
    return experiment.data.has_value() ||
           (experiment.reflections.has_value() && experiment.reflections->size() > 0);
}

bool is_gsas_data_file(const std::string& path) {
    // BANK, the bank, channel and record numbers, then the kind of bins (RALF, CONST, SLOG…): never a sentence.
    static const std::regex record("[ \t]*BANK[ \t]*[0-9]+[ \t]+[0-9]+[ \t]+[0-9]+[ \t]+[A-Z][A-Z0-9_]{2}");
    std::ifstream input(path, std::ios::binary);
    // What the file holds decides, not its name. A text file has no zero bytes; an HDF5 file does from its first block.
    std::string start_of_file(4096, '\0');
    input.read(start_of_file.data(), static_cast<std::streamsize>(start_of_file.size()));
    start_of_file.resize(static_cast<std::size_t>(input.gcount()));
    if (start_of_file.find('\0') != std::string::npos) return false;
    input.clear();
    input.seekg(0);
    std::string line;
    // A bank's record stands before its rows, so the search ends with the header: at three lines of numbers together.
    for (int rows = 0; rows < 3 && std::getline(input, line);) {
        const std::string start = line.substr(0, 200);
        if (std::regex_search(start, record, std::regex_constants::match_continuous)) return true;
        if (start.find_first_not_of(" \t\r") == std::string::npos) continue;
        rows = start.find_first_not_of("0123456789+-.eE, \t\r") == std::string::npos ? rows + 1 : 0;
    }
    return false;
}

std::string gsas_data_refusal(const std::string& path, const std::string& name) {
    if (!is_gsas_data_file(path)) return {};
    return std::filesystem::path(name.empty() ? path : name).filename().string() +
           " is a GSAS data file (it has a BANK record). A project cannot link one or read it in place, because its x and "
           "intensities are converted when it is loaded: load it with Copy data into the project.";
}

namespace {
std::string a_data_file_of(const std::string& maker) { return (maker == "ILL" ? "an " : "a ") + maker + " data file"; }
}  // namespace

std::string instrument_data_refusal(const std::string& path, const std::string& name) {
    const std::string maker = instrument_data_maker(path);
    if (maker.empty()) return {};
    return std::filesystem::path(name.empty() ? path : name).filename().string() + " is " + a_data_file_of(maker) +
           ". A project cannot link one or read it in place, because its points are converted when it is "
           "loaded: load it with Copy data into the project.";
}

std::string bruker_data_refusal(const std::string& path, const std::string& name) {
    return is_bruker_data_file(path) ? instrument_data_refusal(path, name) : std::string{};
}

bool is_converted_data_file(const std::string& path) { return is_gsas_data_file(path) || !instrument_data_maker(path).empty(); }

namespace {
std::string lower_extension(const std::string& name) {
    std::string extension = std::filesystem::path(name).extension().string();
    return ascii_lower(std::move(extension));
}
}  // namespace

namespace {
// The extensions of the listed powder families, then the ones only a single crystal's family has.
std::vector<std::string> family_extensions(std::initializer_list<std::string_view> keys, bool reflections) {
    std::vector<std::string> extensions;
    for (const FileFamily& family : measured_file_families(SampleFormEnum::POWDER))
        if (std::ranges::find(keys, std::string_view(family.key)) != keys.end())
            extensions.insert(extensions.end(), family.extensions.begin(), family.extensions.end());
    if (!reflections) return extensions;
    for (const FileFamily& family : measured_file_families(SampleFormEnum::SINGLE_CRYSTAL))
        for (const std::string& extension : family.extensions)
            if (std::ranges::find(extensions, extension) == extensions.end()) extensions.push_back(extension);
    return extensions;
}
}  // namespace

const std::vector<std::string>& text_data_extensions() {
    static const std::vector<std::string> extensions = family_extensions({"text"}, true);
    return extensions;
}

const std::vector<std::string>& gsas_data_extensions() {
    static const std::vector<std::string> extensions = family_extensions({"gsas", "raw"}, false);
    return extensions;
}

const std::vector<std::string>& bruker_data_extensions() {
    static const std::vector<std::string> extensions{".raw", ".brml"};
    return extensions;
}

const std::vector<std::string>& instrument_data_extensions() {
    static const std::vector<std::string> extensions{".raw", ".brml", ".xrdml", ".ras", ".rasx"};
    return extensions;
}

MeasuredFileType measured_file_type(const std::string& name) {
    if (const FileFamily* family = file_family_of(measured_file_families(SampleFormEnum::POWDER), name)) {
        if (family->key == "text") return MeasuredFileType::Text;
        if (family->key == "nexus") return MeasuredFileType::Hdf5;
        if (family->key == "bruker") return MeasuredFileType::Bruker;
        if (family->key == "panalytical") return MeasuredFileType::Panalytical;
        if (family->key == "rigaku") return MeasuredFileType::Rigaku;
        return MeasuredFileType::Gsas;
    }
    // .dat and .txt hold either, and count as text.
    return file_family_of(measured_file_families(SampleFormEnum::SINGLE_CRYSTAL), name) != nullptr ? MeasuredFileType::Reflections :
                                                                                                      MeasuredFileType::None;
}

bool is_folder_measurement(const std::string& name, SampleFormEnum sample) {
    if (lower_extension(name) == ".raw") return false;
    const MeasuredFileType type = measured_file_type(name);
    return type != MeasuredFileType::None && (type != MeasuredFileType::Reflections || sample == SampleFormEnum::SINGLE_CRYSTAL);
}

bool is_folder_measurement_file(const std::string& path, SampleFormEnum sample) {
    if (is_folder_measurement(path, sample)) return true;
    return lower_extension(path) == ".raw" && is_converted_data_file(path);
}

namespace {
// What kind of measured file a scan's file is, for telling a scan's files apart: plain columns (empty), "GSAS", or a
// diffractometer maker.
std::string converted_kind(const std::string& path) { return is_gsas_data_file(path) ? "GSAS" : instrument_data_maker(path); }

std::string is_converted_kind(const std::string& kind) {
    return kind == "GSAS" ? " is a GSAS data file (it has a BANK record)" : " is " + a_data_file_of(kind);
}
}  // namespace

std::string mixed_files_refusal(const std::vector<std::string>& paths) {
    std::map<std::string, std::vector<std::string>> kinds;
    std::vector<std::string> order;
    for (const std::string& path : paths) {
        const std::string kind = converted_kind(path);
        if (kinds[kind].empty()) order.push_back(kind);
        kinds[kind].push_back(path);
    }
    if (kinds.size() == 1) return {};
    // The scan's own kind is the one most files have, plain columns when as many; the first other kind is named.
    std::string own;
    for (const std::string& kind : order)
        if (kinds[kind].size() > kinds[own].size()) own = kind;
    std::string named = own;
    if (own != "" && !kinds[""].empty()) named = "";
    for (const std::string& kind : order)
        if (named == own && kind != own) named = kind;
    const std::string why = named.empty() ? (own == "GSAS" ? " is not a GSAS data file (it has no BANK record) like the others"
                                                           : " is not " + a_data_file_of(own) + " like the others")
                                          : is_converted_kind(named) + ", and the others are not";
    return std::filesystem::path(kinds[named].front()).filename().string() + why +
           ". A scan reads one kind of file. Move it out of the folder, or load the files as separate experiments.";
}

std::string scan_folder_refusal(const std::vector<std::string>& paths) {
    std::map<std::string, std::size_t> counts;
    for (const std::string& path : paths) {
        const MeasuredFileType type = measured_file_type(path);
        if (type != MeasuredFileType::None && type != MeasuredFileType::Hdf5) ++counts[lower_extension(path)];
    }
    // The scan's own kind is the type most files have; the others are what is in the way.
    std::string own;
    for (const auto& [extension, count] : counts)
        if (own.empty() || count > counts.at(own)) own = extension;
    std::string other;
    for (const std::string& path : paths) {
        const std::string extension = lower_extension(path);
        const std::string name = std::filesystem::path(path).filename().string();
        if (extension == own) continue;
        const std::string kind = converted_kind(path);
        if (kind.empty() || own.empty())
            if (const std::string refusal = scan_file_refusal(path); !refusal.empty()) return refusal;
        if (own.empty()) continue;
        const std::string why = std::string(name)
                                    .append(kind.empty() ? " is" : is_converted_kind(kind) + " and")
                                    .append(" not a ")
                                    .append(own)
                                    .append(" file like the others, and a scan reads one kind of file. Move it out of the "
                                            "folder, or load the files as separate experiments.");
        if (!kind.empty()) return why;
        if (other.empty()) other = why;
    }
    if (!other.empty() || own.empty()) return other;
    return mixed_files_refusal(paths);  // all of one extension
}

std::string scan_file_refusal(const std::string& path) {
    // What the file holds comes first: a GSAS file named .h5 is no NeXus file.
    if (const std::string refusal = gsas_data_refusal(path); !refusal.empty()) return refusal;
    if (const std::string refusal = instrument_data_refusal(path); !refusal.empty() || !nexus::has_hdf5_extension(path))
        return refusal;
    return std::filesystem::path(path).filename().string() +
           " is a NeXus or HDF5 file, and a scan of separate files reads text files only. Load the files as separate "
           "experiments, or put the patterns in one NeXus file as a series and load that.";
}

std::string moving_axis_refusal(const BraggPdExperiment& experiment, const std::string& path) {
    if (experiment.reflections.has_value() || !nexus::has_hdf5_extension(path)) return {};
    const bool cw = experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH;
    bool series = false;
    try {
        bool moves = false;
        for (const nexus::Layout& layout : nexus::bank_layouts(path)) {
            if (layout.kind != nexus::Axis::Q && layout.kind != nexus::Axis::DSpacing) continue;
            const nexus::Metadata file = nexus::metadata(path, layout);
            moves = moves || (cw ? !file.wavelength.has_value() : !file.difc.has_value());
            series = series || layout.points() > 1;
        }
        if (!moves) return {};
    } catch (const std::invalid_argument&) {
        return {};  // the reader says what is wrong with the file
    }
    const std::string why = std::filesystem::path(path).filename().string() + " has its x in Q or d and no " +
                            (cw ? "wavelength" : "d-to-TOF calibration") +
                            " of its own, so a fit of the experiment's would move the data when the project is opened again: ";
    // A copied series is still read from its file, so only one pattern can be copied as data.
    return why + (series || !experiment.data_member.empty()
                      ? "add it to the file, or load the first pattern only with Copy data into the project"
                      : "choose Copy data into the project");
}

std::string linked_data_refusal(const BraggPdExperiment& experiment, const std::string& path) {
    std::string refusal = moving_axis_refusal(experiment, path);
    if (!refusal.empty()) return refusal;
    const std::string gsas = gsas_data_refusal(path);
    return gsas.empty() ? instrument_data_refusal(path) : gsas;
}

void read_linked_file(BraggPdExperiment& experiment, const std::string& path,
                      const std::string& where) {
    // An HDF5 series' template holds its template point, read once the project is whole (prepare_hdf5_series).
    if (!experiment.data_member.empty()) return;
    if (const std::string refusal = linked_data_refusal(experiment, path); !refusal.empty()) throw IoError(refusal);
    PlainDataLoad read =
        reading_file(path, [&] { return experiment_with_plain_data(experiment, path, false); });
    if (!read.more.empty())
        throw IoError(
            path +
            " holds several datasets: copy it into the project, one experiment per dataset");
    if (experiment.reflections.has_value()) {
        experiment.reflections = std::move(read.experiment.reflections);
        experiment.calculation_only = !holds_measured_data(experiment);
    } else {
        // Every way a grid arrives after the parse (a project's file, the app's cache, a download,
        // a relocated file) passes here, so the profile is held to its domain over it once, before
        // the experiment takes it.
        if (read.experiment.data)
            refuse_ikeda_carpenter_grid(experiment, *read.experiment.data,
                                        where.empty() ? path : where);
        experiment.data = std::move(read.experiment.data);
        experiment.calculation_only = false;
    }
}

const BraggPdExperiment* hdf5_series_experiment(const Project& project) {
    for (const auto& experiment : project.experiments)
        if (!experiment->data_member.empty()) return experiment.get();
    return nullptr;
}

namespace {

// A NeXus pattern's x must be 2θ in degrees at constant wavelength, time of flight in µs at time of flight.
// What a NeXus axis conversion may use: the file's own values, else the experiment's (InstrumentPreset, in edi's
// units). Each field the file gives wins.
InstrumentPreset known_calibration(const nexus::Metadata& file, const InstrumentPreset& experiment) {
    InstrumentPreset known = experiment;
    if (file.wavelength) known.wavelength = file.wavelength;
    if (file.difc) {
        known.d_to_tof_linear = file.difc;
        known.d_to_tof_quadratic = file.difa.value_or(0.0);
        known.d_to_tof_offset = file.tzero.value_or(0.0);
    }
    return known;
}

// S7, one rule for every route that reads a NeXus pattern (a loaded file, a series' template and its points): the
// file's axis as the x of a powder experiment of `beam_mode`. 2θ in degrees and time of flight in µs stay as they
// are. At constant wavelength Q in Å⁻¹ becomes 2θ = 2·asin(Qλ/4π) and d in Å 2θ = 2·asin(λ/2d); at time of flight d
// becomes TOF = offset + linear·d + quadratic·d², and Q is d = 2π/Q first. Rows are then ordered by x. Throws
// naming the value the conversion needs and does not have, or a point no neutron of that wavelength reaches.
// With no rows it only checks that the conversion can be made.
void to_experiment_axis(const nexus::Layout& layout, const InstrumentPreset& known, BeamModeEnum beam_mode,
                        nexus::Rows& rows) {
    const bool cw = beam_mode == BeamModeEnum::CONSTANT_WAVELENGTH;
    using nexus::Axis;
    if (layout.kind == (cw ? Axis::TwoTheta : Axis::TimeOfFlight)) return;
    if (layout.kind == Axis::TwoTheta || layout.kind == Axis::TimeOfFlight)
        throw std::invalid_argument(layout.axis + " is in " + layout.units + "; a " +
                                    (cw ? std::string("constant-wavelength experiment reads 2θ in degrees")
                                        : std::string("time-of-flight experiment reads time of flight in µs")));
    const std::string what = layout.kind == Axis::Q ? "Q" : "d";
    if (cw && !known.wavelength)
        throw std::invalid_argument(layout.axis + " is " + what + " in " + layout.units +
                                    "; turning it into 2θ needs the wavelength, which neither the file nor the "
                                    "experiment gives");
    if (!cw && !known.d_to_tof_linear)
        throw std::invalid_argument(layout.axis + " is " + what + " in " + layout.units +
                                    "; turning it into time of flight needs the d-to-TOF conversion, which neither "
                                    "the file nor the experiment gives");
    for (double& x : rows.x) {
        const double q = layout.kind == Axis::Q ? x : 2.0 * kPi / x;
        if (cw) {
            const double lambda = *known.wavelength;
            const double sine = q * lambda / (4.0 * kPi);
            if (!(sine <= 1.0 && sine > 0.0)) {
                std::ostringstream text;
                text << layout.axis << ": " << what << " = " << x << " " << layout.units
                     << " is unreachable at wavelength " << lambda << " Å (past Bragg's 2θ = 180°)";
                throw std::invalid_argument(text.str());
            }
            x = 2.0 * std::asin(sine) * 180.0 / kPi;
        } else {
            const double d = layout.kind == Axis::Q ? 2.0 * kPi / x : x;
            if (!(d > 0.0)) throw std::invalid_argument(layout.axis + ": a d of zero or below has no time of flight");
            x = known.d_to_tof_offset.value_or(0.0) + *known.d_to_tof_linear * d +
                known.d_to_tof_quadratic.value_or(0.0) * d * d;
        }
    }
    std::vector<std::size_t> order(rows.x.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&rows](std::size_t a, std::size_t b) { return rows.x[a] < rows.x[b]; });
    const auto reorder = [&order](std::vector<double>& values) {
        if (values.size() != order.size()) return;
        std::vector<double> sorted(values.size());
        for (std::size_t i = 0; i < order.size(); ++i) sorted[i] = values[order[i]];
        values = std::move(sorted);
    };
    reorder(rows.x);
    reorder(rows.y);
    reorder(rows.sigma);
}

struct SeriesFile {
    std::string path;
    nexus::Layout layout;
    InstrumentPreset known;  // what turns its axis into the experiment's x
    std::uint64_t serving = 0;  // the project's registration of a series read in blocks, else 0
};

// The HDF5 file an HDF5 series reads, found as a linked data file is, and its layout, which must hold the saved
// member as a series of patterns on the experiment's axis.
SeriesFile series_file(const Project& project) {
    const BraggPdExperiment* series = hdf5_series_experiment(project);
    if (series == nullptr) throw std::invalid_argument("the project reads no HDF5 series");
    SeriesFile found;
    if (series->data_path.empty()) {
        // Linked from the collection or a web address: the whole file, fetched and checked against the link's digest.
        if (project.linked_series_file.empty())
            throw std::invalid_argument("the series of experiment '" + series->name + "' from " +
                                        (series->collection_id.empty() ? series->data_url : series->collection_id) +
                                        " has not been downloaded");
        found.path = project.linked_series_file;
    } else {
        // An outside file an archive recorded is read only as the checked copy (ADR-0069).
        found.path = recorded_series_view(project);
        if (found.path.empty()) found.path = linked_data_file(project, series->data_path);
    }
    if (!std::filesystem::is_regular_file(found.path))
        throw std::invalid_argument("experiment '" + series->name + "' reads its series from " + found.path +
                                    ", which is not there");
    // A series read in blocks is read through this project's own registration only.
    if (found.path == project.linked_series_file) found.serving = project.linked_series_serving;
    const nexus::ServingScope pin(found.path, found.serving);
    found.layout = nexus::layout(found.path);
    if (found.layout.signal != series->data_member)
        throw std::invalid_argument(found.path + " holds its patterns in " + found.layout.signal + ", not in " +
                                    series->data_member);
    if (found.layout.shape.size() != 2)
        throw std::invalid_argument(series->data_member + " in " + found.path + " is one pattern, not a series");
    if (const std::string refusal = moving_axis_refusal(*series, found.path); !refusal.empty())
        throw std::invalid_argument(refusal);
    found.known = known_calibration(nexus::metadata(found.path, found.layout), experiment_calibration(*series));
    nexus::Rows none;
    to_experiment_axis(found.layout, found.known, series->effective_beam_mode(), none);
    return found;
}

}  // namespace

namespace {
// Match file names with only `*` and `?`, using the same rules as crysta's sequential driver.
bool crysta_glob_match(const std::string& pattern, const std::string& name) {
    std::size_t p = 0;
    std::size_t n = 0;
    std::size_t star = std::string::npos;
    std::size_t star_n = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            star_n = n;
        } else if (star != std::string::npos) {
            p = star + 1;
            n = ++star_n;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') {
        ++p;
    }
    return p == pattern.size();
}

// `name` with its extension spelled as `pattern` spells it, where only the case differs: RUN.XYE under *.xye is RUN.xye.
std::string spelled_as_pattern(const std::string& pattern, const std::string& name) {
    const std::string wanted = std::filesystem::path(pattern).extension().string();
    const std::string held = std::filesystem::path(name).extension().string();
    if (wanted == held || wanted.find_first_of("*?") != std::string::npos || lower_extension(pattern) != lower_extension(name))
        return name;
    return name.substr(0, name.size() - held.size()) + wanted;
}

// Whether a scan's `pattern` selects `name`: crysta's rule, and the case of the extension never matters.
bool scan_glob_match(const std::string& pattern, const std::string& name) {
    return crysta_glob_match(pattern, name) || crysta_glob_match(pattern, spelled_as_pattern(pattern, name));
}

// The files of a one-experiment scan, as crysta lists them, with scan_glob_match's rule for the extension.
crysta::SequentialScanFiles listed_scan_files(
    const crysta::SequentialFitConfig& config,
    const std::function<crysta::SequentialScanFiles(const crysta::SequentialFitConfig&)>& list) {
    crysta::SequentialFitConfig any(config);
    any.file_pattern = std::string("*");
    crysta::SequentialScanFiles files;
    try {
        files = list(any);
    } catch (const std::invalid_argument&) {
        return list(config);  // refuses too, naming the scan's own pattern
    }
    const std::string pattern = config.file_pattern;
    std::erase_if(files.names, [&pattern](const std::string& name) { return !scan_glob_match(pattern, name); });
    return files.names.empty() ? list(config) : files;
}

// Two files of a series of joint fits that would be one point's file.
struct SameSeriesFile : std::invalid_argument {
    SameSeriesFile(const std::string& one, const std::string& other)
        : std::invalid_argument(one + " and " + other +
                                " differ only in the capitals of their extension, so a series cannot tell which of them is "
                                "the point's file. Rename one of them or take it out of the folder.") {}
};

// The points of a series of joint fits, with the same rule: crysta gets the names spelled as the patterns are, and each
// point then names its files as they are on disk. A name a pattern selects as it is stays with that pattern, and two names
// that become one are refused.
crysta::SequentialScanPoints listed_scan_points(const crysta::SequentialFitConfig& config,
                                                const std::vector<std::string>& experiments, const std::string& directory,
                                                const std::vector<std::string>& names) {
    std::vector<std::string> patterns;
    for (const crysta::SequentialFitExperiment& member : config.experiments) patterns.push_back(member.file_pattern.get());
    const std::set<std::string> held(names.begin(), names.end());
    std::map<std::string, std::string> on_disk;
    std::vector<std::string> spelled;
    for (const std::string& name : names) {
        std::string as = name;
        if (std::ranges::none_of(patterns, [&name](const std::string& pattern) { return crysta_glob_match(pattern, name); })) {
            for (const std::string& pattern : patterns) {
                const std::string other = spelled_as_pattern(pattern, name);
                if (!crysta_glob_match(pattern, other)) continue;
                if (held.contains(other)) throw SameSeriesFile(other, name);
                if (const auto taken = on_disk.find(other); taken != on_disk.end()) throw SameSeriesFile(taken->second, name);
                as = other;
                on_disk.emplace(other, name);
                break;
            }
        }
        spelled.push_back(std::move(as));
    }
    crysta::SequentialScanPoints points = crysta::sequential_scan_named_points(config, experiments, directory, spelled);
    const auto restore = [&on_disk](std::vector<std::string>& files) {
        for (std::string& file : files)
            if (const auto found = on_disk.find(file); found != on_disk.end()) file = found->second;
    };
    for (crysta::SequentialScanPoint& point : points.points) restore(point.files);
    for (crysta::SequentialIncompletePoint& point : points.incomplete) restore(point.files);
    return points;
}

// A series' point keys in index order, those the scan's file pattern selects, as a folder scan's pattern selects its
// files: a fit and a listing never reach a point the selection leaves out.
std::vector<std::string> series_keys(const Project& project, const nexus::Layout& layout) {
    const std::string pattern = scan_runtime_config(project).file_pattern;
    std::vector<std::string> keys;
    for (std::size_t i = 0; i < layout.points(); ++i) {
        std::string key = nexus::point_key(layout, i);
        if (pattern.empty() || scan_glob_match(pattern, key)) keys.push_back(std::move(key));
    }
    return keys;
}
}  // namespace

std::shared_ptr<const crysta::ScanPoints> hdf5_series_points(const Project& project) {
    SeriesFile source = series_file(project);
    auto points = std::make_shared<crysta::ScanPoints>();
    points->keys = series_keys(project, source.layout);
    const BeamModeEnum mode = hdf5_series_experiment(project)->effective_beam_mode();
    points->read = [path = std::move(source.path), layout = std::move(source.layout), known = source.known,
                    serving = source.serving, mode, recorded = recorded_series_link(project)](const std::string& key) {
        // Every block comes from the copy checked when the fit began; a recorded file changed since stops the fit.
        if (!recorded.first.empty()) (void)checked_linked_file(recorded.first, recorded.second);
        const nexus::ServingScope pin(path, serving);  // on whichever thread the fit asks from
        nexus::Rows rows = nexus::read_rows(path, layout, nexus::point_index(layout, key));
        to_experiment_axis(layout, known, mode, rows);
        return crysta::ScanPointRows{std::move(rows.x), std::move(rows.y), std::move(rows.sigma)};
    };
    return points;
}

void prepare_hdf5_series(Project& project) {
    check_linked_scan_declaration(project);
    BraggPdExperiment* series = nullptr;
    for (auto& experiment : project.experiments)
        if (!experiment->data_member.empty()) series = experiment.get();
    if (series == nullptr || holds_measured_data(*series)) return;
    // A linked series whose file is not here yet waits for its download; using it says so.
    if (series->data_path.empty() && project.linked_series_file.empty()) return;
    const SeriesFile source = series_file(project);
    std::string chosen = project.sequential_fit.template_file;
    if (chosen.empty()) chosen = nexus::point_key(source.layout, 0);
    set_scan_template_file(project, chosen);
}

namespace {
// `root` is the folder the scan's own is found from: the project's, unless the caller gives one.
ScanDatasets listed_datasets(const Project& project, const ScanDemand* demand, std::string root = {}) {
    if (root.empty()) root = project.path.empty() ? project.scan_data_root : project.path;
    if (hdf5_series_experiment(project) != nullptr) {
        // An HDF5 series: its points are the rows of one dataset, keyed by index; the file stands for the folder.
        SeriesFile source = series_file(project);
        ScanDatasets datasets{std::move(source.path), {}, {}, {}, {}, {}};
        datasets.files = series_keys(project, source.layout);
        if (project.sequential_fit.reverse) std::reverse(datasets.files.begin(), datasets.files.end());
        return datasets;
    }
    crysta::SequentialFitConfig config;
    // A scan read on demand is listed from its file list, as if its folder held every file.
    if (demand != nullptr) {
        SequentialFitConfig runtime = project.sequential_fit;
        runtime.data_dir = demand->folder();
        fill_crysta_sequential(runtime, config);
    } else {
        fill_crysta_sequential(scan_runtime_config(project), config);
    }
    if (config.joint()) {
        // A series of joint fits: its datasets are its points, each a file per experiment.
        std::vector<std::string> experiments;
        for (const auto& experiment : project.experiments) {
            experiments.push_back(experiment->name);
        }
        crysta::SequentialScanFiles held{demand ? demand->folder() : std::string(), demand ? demand->names() : std::vector<std::string>()};
        if (!demand) {
            crysta::SequentialFitConfig any(config);
            any.file_pattern = std::string("*");
            held = crysta::sequential_scan_files(any, root, project.scan_data_root);
        }
        crysta::SequentialScanPoints points = listed_scan_points(config, experiments, held.directory, held.names);
        ScanDatasets datasets{std::move(points.directory), {}, std::move(points.experiments), {}, {}, {}};
        for (crysta::SequentialScanPoint& point : points.points) {
            datasets.files.push_back(point.key);
            datasets.point_files.push_back(std::move(point.files));
        }
        for (crysta::SequentialIncompletePoint& point : points.incomplete) {
            datasets.incomplete.push_back({std::move(point.key), std::move(point.files), std::move(point.reason)});
        }
        return datasets;
    }
    // A project opened from a .zip has no directory of its own yet, only the folder it was unpacked into; its scan is
    // listed from there, as its save carries it (crysta refuses a scan of a project without a directory).
    crysta::SequentialScanFiles files = listed_scan_files(config, [&](const crysta::SequentialFitConfig& wanted) {
        return demand ? crysta::sequential_scan_names(wanted, demand->folder(), demand->names())
                      : crysta::sequential_scan_files(wanted, root, project.scan_data_root);
    });
    return {std::move(files.directory), std::move(files.names), {}, {}, {}, {}};
}
}  // namespace

namespace {
// The listed files as the source a fit reads, in place of crysta's own listing; `ready_file` is called before a file is
// read.
std::shared_ptr<const crysta::ScanPoints> given_scan_points(const ScanDatasets& datasets,
                                                            const std::function<void(const std::string&)>& ready_file) {
    auto points = std::make_shared<crysta::ScanPoints>();
    if (datasets.joint()) {
        auto series = std::make_shared<crysta::SequentialScanPoints>();
        series->directory = datasets.directory;
        series->experiments = datasets.experiments;
        auto files_of = std::make_shared<std::map<std::string, std::vector<std::string>>>();
        for (std::size_t i = 0; i < datasets.files.size(); ++i) {
            series->points.push_back({datasets.files[i], datasets.point_files[i]});
            files_of->emplace(datasets.files[i], datasets.point_files[i]);
        }
        points->series = std::move(series);
        points->ready = [ready_file, files_of](const std::string& key) {
            for (const std::string& file : files_of->at(key)) ready_file(file);
        };
    } else {
        points->files = std::make_shared<crysta::SequentialScanFiles>(
            crysta::SequentialScanFiles{datasets.directory, datasets.files});
        points->ready = ready_file;
    }
    return points;
}

// The files of a scan in a folder, when crysta's own listing would leave some out for the case of their extension;
// nothing for every other scan, which crysta lists itself.
std::shared_ptr<const crysta::ScanPoints> respelled_scan_points(const Project& project) {
    ScanDatasets datasets;
    try {
        datasets = listed_datasets(project, nullptr);
    } catch (const SameSeriesFile&) {
        throw;
    } catch (const std::exception&) {
        return nullptr;  // crysta refuses the same folder with its own reason
    }
    const auto& config = project.sequential_fit;
    const auto other = [](const std::string& pattern, const std::string& name) { return !crysta_glob_match(pattern, name); };
    std::string file;
    if (datasets.joint()) {
        for (std::size_t e = 0; e < datasets.experiments.size() && file.empty(); ++e) {
            const auto member = std::ranges::find_if(config.experiments, [&](const auto& row) {
                return KeyTraits<BraggPdExperiment>::canonical(row->experiment_id.value()) ==
                       KeyTraits<BraggPdExperiment>::canonical(datasets.experiments[e]);
            });
            if (member == config.experiments.end()) continue;
            for (const std::vector<std::string>& files : datasets.point_files)
                if (file.empty() && other((*member)->file_pattern, files[e])) file = files[e];
        }
    } else {
        for (const std::string& name : datasets.files)
            if (file.empty() && other(config.file_pattern, name)) file = name;
    }
    if (file.empty()) return nullptr;
    if (datasets.joint() && fit_kind(project) == "parametric")
        throw std::invalid_argument("edi fit_parametric: the extension of " + file +
                                    " is written with other capitals than the series' pattern, which a Joint fit of a "
                                    "linked series cannot read: rename the file, or load the series with Copy data into the project");
    return given_scan_points(datasets, [](const std::string&) {});
}
}  // namespace

std::shared_ptr<const crysta::ScanPoints> demand_scan_points(const Project& project,
                                                             const std::function<bool()>& cancelled) {
    const std::shared_ptr<ScanDemand> demand = project.linked_scan_demand;
    if (!demand) return nullptr;
    const ScanDatasets datasets = listed_datasets(project, demand.get());
    const auto ready_file = [demand, cancelled](const std::string& file) {
        // The fetcher can observe Stop before returning an unavailable reply.
        bool stopped = false;
        const ScanWaitCancel stop([&] {
            stopped = stopped || (cancelled && cancelled());
            return stopped;
        });
        const auto check_stop = [] {
            if (scan_wait_cancelled()) throw crysta::ScanReadCancelled{};
        };
        try {
            demand->ensure(file);
        } catch (const ScanClosed&) {
            throw crysta::ScanReadCancelled{};
        } catch (const online::Unreachable& error) {
            check_stop();
            throw std::invalid_argument(error.what());
        } catch (...) {
            check_stop();
            throw;
        }
        check_stop();
        const std::string member = (std::filesystem::path(demand->folder()) / file).string();
        if (const std::string refusal = scan_file_refusal(member); !refusal.empty()) throw std::invalid_argument(refusal);
    };
    return given_scan_points(datasets, ready_file);
}

namespace {
// Why a scan cannot read the text file at `path`, or empty: it has no line of x, y and perhaps an s.u., with y not
// negative, as crysta's scan reader takes them. Reading ends at the first such line.
std::string scan_rows_refusal(const std::string& path) {
    const std::string name = std::filesystem::path(path).filename().string();
    std::ifstream input(path);
    if (!input) return name + " could not be read";
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream cells(line);
        cells.imbue(std::locale::classic());
        std::vector<double> numbers;
        bool row = true;
        for (std::string cell; row && cells >> cell;) {
            double number = 0.0;
            row = numbers.size() < 3 && parse_scan_number(cell, number) && std::isfinite(number);
            numbers.push_back(number);
        }
        if (row && numbers.size() >= 2 && numbers[1] >= 0.0) return {};
    }
    return name + " has no measured points that a scan can read: lines with x, y and, if known, the s.u., separated by "
                  "spaces. Take the file out of the selection or the folder, and load the others.";
}

void check_paths_of_scan(const std::vector<std::string>& paths, const std::function<bool()>& stop, bool rows) {
    for (const std::string& path : paths) {
        if (stop && stop()) return;
        std::string refusal = scan_file_refusal(path);
        if (refusal.empty() && rows) refusal = scan_rows_refusal(path);
        if (!refusal.empty()) throw std::invalid_argument(refusal);
    }
}

void check_files_of_scan(const Project& project, const std::function<bool()>& stop, bool rows) {
    if (!project.sequential_fit.declared() || hdf5_series_experiment(project) != nullptr) return;
    // A project not saved yet has no folder, and can still link a scan by its whole path.
    const bool unsaved = project.path.empty() && project.scan_data_root.empty();
    std::optional<ScanDatasets> datasets;
    try {
        datasets = listed_datasets(project, nullptr, unsaved ? scan_runtime_config(project).data_dir : std::string());
    } catch (const SameSeriesFile&) {
        throw;
    } catch (const std::exception&) {
        return;  // nothing can be read from it, and the scan's list and its fit say why
    }
    std::vector<std::string> paths;
    for (const std::string& file : scan_data_files(*datasets))
        paths.push_back((std::filesystem::path(datasets->directory) / file).string());
    check_paths_of_scan(paths, stop, rows);
}
}  // namespace

void check_scan_files(const Project& project, const std::function<bool()>& stop) { check_files_of_scan(project, stop, false); }

void check_new_scan_files(const Project& project, const std::function<bool()>& stop) { check_files_of_scan(project, stop, true); }

void check_new_scan_files(const std::vector<std::string>& paths, const std::function<bool()>& stop) {
    check_paths_of_scan(paths, stop, true);
}

ScanDatasets demand_datasets(const Project& project, const ScanDemand& demand) {
    return listed_datasets(project, &demand);
}

ScanDatasets scan_datasets(const Project& project) {
    ScanDatasets datasets = listed_datasets(project, project.linked_scan_demand.get());
    // The listing names checked views of linked data: it keeps them while anything reads through it.
    if (project.linked_scan_folder_hold || project.linked_series_file_hold)
        datasets.hold = std::make_shared<const std::pair<std::shared_ptr<const void>, std::shared_ptr<const void>>>(
            project.linked_scan_folder_hold, project.linked_series_file_hold);
    return datasets;
}

std::vector<std::string> scan_data_files(const ScanDatasets& datasets) {
    if (!datasets.joint()) {
        return datasets.files;
    }
    std::vector<std::string> files;
    for (const std::vector<std::string>& point : datasets.point_files) {
        files.insert(files.end(), point.begin(), point.end());
    }
    for (const ScanDatasets::IncompletePoint& point : datasets.incomplete) {
        files.insert(files.end(), point.files.begin(), point.files.end());
    }
    return files;
}

PdDataBase read_scan_dataset(const std::string& directory, const std::string& file, BeamModeEnum mode,
                             const InstrumentPreset& known) {
    // A downloaded member is read only as its folder's checked list records it, whichever view asks; a copy changed
    // since, or while it is read, is refused rather than shown or fitted.
    using Stamp = std::pair<std::uintmax_t, std::filesystem::file_time_type>;
    ensure_scan_file(directory, file);  // a scan read on demand fetches it first
    const std::string member = (std::filesystem::path(directory) / file).string();
    const auto stamp = [&member] {
        std::error_code error;
        return Stamp{std::filesystem::file_size(member, error), std::filesystem::last_write_time(member, error)};
    };
    std::optional<Stamp> checked;
    const crysta::PdDataBase read = [&] {
        std::error_code ec;
        if (!nexus::has_hdf5_extension(directory) || !std::filesystem::is_regular_file(directory, ec)) {
            if (const std::optional<std::string> listed = online::listed_member_digest(directory, file)) {
                checked = stamp();
                if (online::file_sha256(member) != *listed)
                    throw std::invalid_argument(file + " changed since it was downloaded: download the project's "
                                                "linked data again");
            }
            if (const std::string refusal = scan_file_refusal(member); !refusal.empty()) throw std::invalid_argument(refusal);
            return crysta::read_sequential_scan_data(member);
        }
        // A point of an HDF5 series: `directory` is its file and `file` the point's key, read as the fit reads it.
        const nexus::Layout layout = nexus::layout(directory);
        nexus::Rows rows = nexus::read_rows(directory, layout, nexus::point_index(layout, file));
        to_experiment_axis(layout, known_calibration(nexus::metadata(directory, layout), known), mode, rows);
        return crysta::read_scan_point_data({std::move(rows.x), std::move(rows.y), std::move(rows.sigma)}, file);
    }();
    if (checked && stamp() != *checked)
        throw std::invalid_argument(file + " changed while it was read: download the project's linked data again");
    PdDataBase data;
    std::vector<double> axis(read.grid.begin(), read.grid.end());
    (mode == BeamModeEnum::CONSTANT_WAVELENGTH ? data.two_theta : data.time_of_flight) = std::move(axis);
    data.intensity_meas = std::vector<double>(read.intensity.begin(), read.intensity.end());
    data.intensity_meas_su = std::vector<double>(read.sigma.begin(), read.sigma.end());
    return data;
}

bool persistable_name(const std::string& name) { return crysta::is_persistable_name(name); }

PlainDataRows read_plain_data(const std::string& path) {
    if (const std::string refusal = gsas_data_refusal(path); !refusal.empty()) throw IoError(refusal);
    if (const std::string refusal = instrument_data_refusal(path); !refusal.empty()) throw IoError(refusal);
    if (const std::string refusal = unread_instrument_data(path); !refusal.empty()) throw IoError(refusal);
    crysta::PlainData read;
    try {
        read = crysta::read_plain_data(path, true);
    } catch (const std::exception& refusal) {
        throw IoError(refusal.what());
    }
    return PlainDataRows{std::move(read.x),          std::move(read.y),         std::move(read.sigma),
                         read.counts.skipped,       read.counts.nonpositive, read.counts.duplicates,
                         read.counts.reordered,     read.counts.derived,     InstrumentPreset{}};
}

PlainDataLoad experiment_with_plain_data(const BraggPdExperiment& experiment,const std::string& path,bool take_file_name) {
    return experiment_with_plain_data(experiment,path,path,take_file_name);
}

PlainDataLoad experiment_with_plain_data(const BraggPdExperiment& experiment, const std::string& reader_path,
                                         const std::string& source_path, bool take_file_name, const DatasetBanks& banks) {
    return experiment_with_read(experiment, read_data_file(data_kind(experiment), reader_path, source_path),
                                take_file_name, banks);
}

DatasetBanks dataset_banks(const Project& project, const BraggPdExperiment& experiment, bool separate) {
    DatasetBanks banks;
    banks.separate = separate;
    for (const ExperimentGroup& group : experiment_groups(project)) {
        for (const DatasetGroup& dataset : group.datasets) {
            const auto selected = [&](std::size_t block) { return project.experiments[block]->name.value() == experiment.name.value(); };
            if (!dataset.banked || std::none_of(dataset.blocks.begin(), dataset.blocks.end(), selected)) continue;
            for (const std::size_t block : dataset.blocks) {
                // A name already taken got a number after it: <dataset>_bank1_2.
                static const std::regex suffix("_(bank[0-9]+)(?:_[0-9]+)?$");
                std::smatch found;
                const std::string& name = project.experiments[block]->name.value();
                if (!std::regex_search(name, found, suffix)) continue;
                if (separate) banks.blocks.try_emplace(found[1].str(), std::make_shared<BraggPdExperiment>(experiment_copy(project, *project.experiments[block])));
                else banks.blocks.try_emplace(found[1].str(), project.experiments[block]);
            }
        }
    }
    return banks;
}

// The experiment's own wavelength and d-to-TOF conversion, unless they are start values nobody set (ADR-0126).
InstrumentPreset experiment_calibration(const BraggPdExperiment& experiment) {
    InstrumentPreset known;
    const auto& instrument = experiment.instrument;
    // An experiment made in Python starts from zeros nobody gave: a zero would put every point at one x.
    if (instrument.setup_wavelength && !instrument.setup_wavelength->placeholder && instrument.setup_wavelength->value > 0.0)
        known.wavelength = instrument.setup_wavelength->value;
    if (!instrument.calib_d_to_tof_linear.placeholder && instrument.calib_d_to_tof_linear.value > 0.0) {
        known.d_to_tof_linear = instrument.calib_d_to_tof_linear.value;
        known.d_to_tof_quadratic = instrument.calib_d_to_tof_quadratic.value;
        known.d_to_tof_offset = instrument.calib_d_to_tof_offset.value;
    }
    return known;
}

void convert_pending_axis(BraggPdExperiment& experiment) {
    if (experiment.pending_axis.empty()) return;
    if (!experiment.data) throw std::invalid_argument("no pattern waits for its axis");
    nexus::Layout layout;
    layout.kind = experiment.pending_axis == "Q" ? nexus::Axis::Q : nexus::Axis::DSpacing;
    layout.units = layout.kind == nexus::Axis::Q ? "1/Angstrom" : "Angstrom";
    layout.axis = experiment.data_file.empty() ? std::string("the file's axis") : experiment.data_file + "'s axis";
    const BeamModeEnum mode = experiment.effective_beam_mode();
    const bool cw = mode == BeamModeEnum::CONSTANT_WAVELENGTH;
    PdDataBase& data = *experiment.data;
    const std::optional<std::vector<double>>& x = cw ? data.two_theta : data.time_of_flight;
    if (!x) throw std::invalid_argument("no pattern waits for its axis");
    nexus::Rows rows;
    rows.x = *x;
    rows.y = static_cast<const std::vector<double>&>(data.intensity_meas);
    rows.sigma = static_cast<const std::vector<double>&>(data.intensity_meas_su);
    to_experiment_axis(layout, experiment_calibration(experiment), mode, rows);
    (cw ? data.two_theta : data.time_of_flight) = std::move(rows.x);
    data.intensity_meas = std::move(rows.y);
    data.intensity_meas_su = std::move(rows.sigma);
    experiment.pending_axis.clear();
}

DataKind data_kind(const BraggPdExperiment& experiment) {
    return DataKind{experiment.reflections.has_value(), experiment.effective_beam_mode(), experiment_calibration(experiment)};
}

struct ReflectionRead {
    crysta::ReflectionFile file;
};

namespace {

// A NeXus pattern's rows taken as crysta's plain-data reader takes a file's (ADR-0130): a non-finite row skipped,
// y <= 0 dropped, a missing sigma sqrt(max(y, 1)), a sigma below 1e-4 made 1 unless `keep_sigma`, a repeated x keeping
// its first row, then sorted by x.
PlainDataRows plain_rows_of(const nexus::Rows& rows, const std::string& path, bool keep_sigma = false) {
    struct Row {
        double x, y, sigma;
        bool derived;
    };
    PlainDataRows out;
    std::vector<Row> kept;
    std::unordered_set<double> seen;
    for (std::size_t i = 0; i < rows.x.size() && i < rows.y.size(); ++i) {
        const double x = rows.x[i];
        const double y = rows.y[i];
        const bool supplied = !rows.sigma.empty();
        const double given = supplied ? rows.sigma[i] : 0.0;
        if (!std::isfinite(x) || !std::isfinite(y) || (supplied && !std::isfinite(given))) {
            ++out.skipped;
            continue;
        }
        if (y <= 0.0) {
            ++out.nonpositive;
            continue;
        }
        if (!seen.insert(x).second) {
            ++out.duplicates;
            continue;
        }
        kept.push_back(supplied ? Row{x, y, given < 1e-4 && !keep_sigma ? 1.0 : given, false}
                                : Row{x, y, std::sqrt(std::max(y, 1.0)), true});
    }
    if (kept.empty()) throw IoError(path + " holds no data rows");
    std::vector<std::size_t> order(kept.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&kept](std::size_t a, std::size_t b) { return kept[a].x < kept[b].x; });
    for (std::size_t i = 0; i < order.size(); ++i) {
        const Row& row = kept[order[i]];
        if (order[i] != i) ++out.reordered;
        if (row.derived) ++out.derived;
        out.x.push_back(row.x);
        out.y.push_back(row.y);
        out.sigma.push_back(row.sigma);
    }
    return out;
}

// One NeXus pattern for a powder experiment of `beam_mode`: its x must be 2θ in degrees, or Q in Å⁻¹ with the file's
// wavelength, at constant wavelength, or time of flight in µs. The file's wavelength or bank calibration presets the
// instrument. A series gives its first point here; loading it as a series is the scan route.
PlainDataRows read_nexus_bank(const std::string& path, const nexus::Layout& layout, BeamModeEnum beam_mode,
                              const InstrumentPreset& known, bool defer_axis) {
    {
        const nexus::Metadata metadata = nexus::metadata(path, layout);
        const bool cw = beam_mode == BeamModeEnum::CONSTANT_WAVELENGTH;
        nexus::Rows rows = nexus::read_rows(path, layout, 0);
        const InstrumentPreset calibration = known_calibration(metadata, known);
        // Kept in the file's axis for the popup when nothing known converts it (DataKind::defer_axis).
        const bool convertible = layout.kind == nexus::Axis::TwoTheta || layout.kind == nexus::Axis::TimeOfFlight ||
                                 (cw ? calibration.wavelength.has_value() : calibration.d_to_tof_linear.has_value());
        const bool keep = defer_axis && !convertible;
        if (!keep) to_experiment_axis(layout, calibration, beam_mode, rows);
        PlainDataRows read = plain_rows_of(rows, path);
        if (keep) read.pending_axis = layout.kind == nexus::Axis::Q ? "Q" : "d";
        if (cw) {
            read.preset.wavelength = metadata.wavelength;
        } else if (metadata.difc) {
            read.preset.d_to_tof_linear = metadata.difc;
            read.preset.d_to_tof_quadratic = metadata.difa.value_or(0.0);
            read.preset.d_to_tof_offset = metadata.tzero.value_or(0.0);
            read.preset.d_to_tof_reciprocal = 0.0;  // the layout has none
        }
        // The detector's angle belongs to the bank whatever its axis came with: a calibrated TOF axis keeps it too.
        if (!cw && metadata.polar_angle) read.preset.twotheta_bank = metadata.polar_angle;
        return read;
    }
}

// A NeXus pattern, or a file's TOF banks: the first bank's pattern holding the others (S7c), each converted to the
// experiment's axis with its own bank's calibration.
PlainDataRows read_nexus_pattern(const std::string& path, BeamModeEnum beam_mode, const InstrumentPreset& known,
                                 bool defer_axis) {
    try {
        const std::vector<nexus::Layout> layouts = nexus::bank_layouts(path);
        PlainDataRows read = read_nexus_bank(path, layouts.front(), beam_mode, known, defer_axis);
        if (layouts.size() > 1) {
            if (beam_mode == BeamModeEnum::CONSTANT_WAVELENGTH)
                throw std::invalid_argument(path + " holds " + std::to_string(layouts.size()) +
                                            " TOF banks, not a constant-wavelength pattern");
            // Each bank is named by its NXdata group: data_bank<k> (crysta's reduced layout) as bank<k>, any other
            // group by its own name, so two banks never share an experiment name.
            std::set<std::string> taken;
            const auto bank_of = [&path, &taken](const nexus::Layout& layout) {
                std::string group = nexus::signal_place(layout.signal).data;
                constexpr std::string_view reduced = "data_bank";
                if (group.size() > reduced.size() && group.compare(0, reduced.size(), reduced) == 0)
                    group.erase(0, std::string_view("data_").size());
                for (char& c : group)
                    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') c = '_';
                if (!taken.insert(group).second)
                    throw std::invalid_argument(path + " holds two banks both named " + group);
                return group;
            };
            read.bank = bank_of(layouts.front());
            for (std::size_t i = 1; i < layouts.size(); ++i) {
                PlainDataRows next = read_nexus_bank(path, layouts[i], beam_mode, known, defer_axis);
                next.bank = bank_of(layouts[i]);
                read.banks.push_back(std::move(next));
            }
        }
        return read;
    } catch (const std::invalid_argument& error) {
        throw IoError(error.what());
    }
}

// A GSAS file's patterns (ADR-0136), the first holding the others as a NeXus file's banks do. Intensities per
// microsecond can have small uncertainties, so these stay as they are.
PlainDataRows read_gsas_pattern(GsasData file, const std::string& where) {
    const bool several = file.patterns.size() > 1;
    const auto rows_of = [several, &where](GsasPattern& pattern) {
        const std::string bank = "bank" + std::to_string(pattern.bank.number);
        PlainDataRows read = plain_rows_of({std::move(pattern.x), std::move(pattern.y), std::move(pattern.sigma)},
                                           several ? where + ": " + bank : where, true);
        read.unweighted = pattern.unweighted;
        read.preset.twotheta_bank = pattern.bank.twotheta;
        read.preset.d_to_tof_linear = pattern.bank.d_to_tof_linear;
        if (several) read.bank = bank;
        return read;
    };
    PlainDataRows read = rows_of(file.patterns.front());
    for (std::size_t i = 1; i < file.patterns.size(); ++i) read.banks.push_back(rows_of(file.patterns[i]));
    return read;
}

// A diffractometer data file's ranges or scans (ADR-0141), the first holding the others as a GSAS file's banks do, each
// with the tube's wavelengths. Their uncertainties are from the counts, so they stay as they are.
PlainDataRows read_instrument_pattern(InstrumentData file, const std::string& where) {
    const bool several = file.scans.size() > 1;
    std::size_t number = 0;
    const auto rows_of = [&](InstrumentScan& scan) {
        const std::string label = "scan" + std::to_string(++number);
        PlainDataRows read = plain_rows_of({std::move(scan.x), std::move(scan.y), std::move(scan.sigma)},
                                           several ? where + ": " + label : where, true);
        const bool own = scan.wavelength.has_value();
        read.preset.wavelength = own ? scan.wavelength : file.header.wavelength;
        read.preset.wavelength_2 = own ? scan.wavelength_2 : file.header.wavelength_2;
        read.preset.wavelength_2_to_1_ratio = own ? scan.wavelength_2_to_1_ratio : file.header.wavelength_2_to_1_ratio;
        if (several) read.bank = label;
        return read;
    };
    PlainDataRows read = rows_of(file.scans.front());
    for (std::size_t i = 1; i < file.scans.size(); ++i) read.banks.push_back(rows_of(file.scans[i]));
    return read;
}
}  // namespace

std::string copy_scan_file(const std::string& from, const std::string& directory, BeamModeEnum beam_mode, bool whole_name,
                           const std::string& as) {
    namespace fs = std::filesystem;
    const fs::path source(from);
    const std::string name = source.filename().string();
    const bool gsas = is_gsas_data_file(from);
    const std::string maker = gsas ? std::string{} : instrument_data_maker(from);
    const bool instrument = !maker.empty();
    const std::string wanted = as.empty() ? name : as;
    const std::string copied = gsas || instrument ? (whole_name ? wanted : fs::path(wanted).stem().string()) + ".xye" : wanted;
    const fs::path target = fs::path(directory) / copied;
    std::error_code error;
    if (fs::exists(target, error))
        throw IoError("Two of the files would be named " + copied + " in the project; a scan's files need distinct names");
    if (!gsas && !instrument) {
        if (!fs::copy_file(source, target, error) || error) throw IoError(name + " could not be copied into the project");
        return copied;
    }
    GsasHeader header;
    std::vector<std::string> comments;
    PlainDataRows rows;
    if (gsas) {
        GsasData file = read_gsas_data(from, beam_mode);
        if (file.patterns.size() > 1)
            throw IoError(name + " holds " + std::to_string(file.patterns.size()) +
                          " detector banks, and a scan reads one pattern from each file. Load the files as separate experiments.");
        header = file.header;
        comments = std::move(file.comments);
        rows = read_gsas_pattern(std::move(file), name);
    } else {
        if (beam_mode != BeamModeEnum::CONSTANT_WAVELENGTH)
            throw IoError(name + " is " + a_data_file_of(maker) + ": it holds patterns in 2θ, measured at constant wavelength");
        InstrumentData file = read_instrument_data(from);
        if (file.scans.size() > 1)
            throw IoError(name + " holds " + std::to_string(file.scans.size()) +
                          " scans, and a scan reads one pattern from each file. Load the files as separate experiments.");
        // The copy is written as a GSAS file's is, with the sample's name for its title.
        header.title = file.header.sample.empty() ? name : file.header.sample;
        header.temperature = file.scans.front().temperature;
        header.banks.emplace_back();
        rows = read_instrument_pattern(std::move(file), name);
    }
    // The scan's reader takes such an uncertainty for a missing one and makes it 1.
    const auto small = std::find_if(rows.sigma.begin(), rows.sigma.end(), [](double sigma) { return sigma < 1e-4; });
    if (small != rows.sigma.end())
        throw IoError(name + " has an uncertainty below 0.0001 at x = " +
                      std::to_string(rows.x[static_cast<std::size_t>(small - rows.sigma.begin())]) +
                      ", which a scan cannot read. Load the files as separate experiments.");
    // Written in series_files.cpp: this file reads a fit's results.csv, which only crysta writes.
    detail::write_plain_copy(target.string(), header, comments, rows.x, rows.y, rows.sigma, name);
    return copied;
}

DataFileRead read_data_file(const DataKind& kind, const std::string& reader_path, const std::string& source_path) {
    DataFileRead read;
    read.source_path = source_path;
    read.kind = kind;
    // Before the kind of experiment or the file's name picks a reader: h k l could be read from a bank's counts too.
    if (is_gsas_data_file(reader_path)) {
        const std::string name = std::filesystem::path(source_path).filename().string();
        if (kind.reflections)
            throw IoError(name + " is a GSAS data file (it has a BANK record): it holds powder patterns, not reflections");
        read.gsas = true;
        read.pattern = read_gsas_pattern(read_gsas_data(reader_path, kind.beam_mode, name), name);
        return read;
    }
    if (const std::string maker = instrument_data_maker(reader_path); !maker.empty()) {
        const std::string name = std::filesystem::path(source_path).filename().string();
        if (kind.reflections) throw IoError(name + " is " + a_data_file_of(maker) + ": it holds powder patterns, not reflections");
        if (kind.beam_mode != BeamModeEnum::CONSTANT_WAVELENGTH)
            throw IoError(name + " is " + a_data_file_of(maker) + ": it holds patterns in 2θ, measured at constant wavelength");
        read.instrument = true;
        read.pattern = read_instrument_pattern(read_instrument_data(reader_path, name), name);
        return read;
    }
    if (!kind.reflections) {
        read.pattern = nexus::has_hdf5_extension(source_path) ? read_nexus_pattern(reader_path, kind.beam_mode, kind.known, kind.defer_axis)
                                                              : read_plain_data(reader_path);
        return read;
    }
    const auto fullprof = [](const std::string& path) {
        auto extension = std::filesystem::path(path).extension().string();
        extension = ascii_lower(std::move(extension));
        return extension == ".int";
    };
    if (fullprof(reader_path) != fullprof(source_path))
        throw IoError("The approved reflection capture must preserve the original FullProf/plain format selector");
    // A single crystal reads reflections: FullProf's .int or a plain h k l F² su [wavelength] file (crysta's
    // reader), taking a FullProf file's wavelength at constant wavelength.
    const bool cw = kind.beam_mode == BeamModeEnum::CONSTANT_WAVELENGTH;
    try {
        read.reflection = std::make_shared<const ReflectionRead>(ReflectionRead{crysta::read_reflection_file(
            reader_path, cw ? crysta::BeamModeEnum::ConstantWavelength : crysta::BeamModeEnum::TimeOfFlight)});
    } catch (const std::invalid_argument& error) {
        // The FIRST reader owns parsing/diagnostics; Edi owns its public
        // file-load exception type, shared by ordinary and captured loads.
        throw IoError(error.what());
    }
    return read;
}

std::string folder_measurement_refusal(const DataKind& kind, const std::string& path) {
    const std::filesystem::path file(path);
    const std::string name = file.filename().string();
    if (!is_folder_measurement_file(path, kind.reflections ? SampleFormEnum::SINGLE_CRYSTAL : SampleFormEnum::POWDER))
        return name + " holds no measured data edi can read";
    try {
        (void)read_data_file(kind, path, path);
        return {};
    } catch (const std::exception& refusal) {
        std::string why = refusal.what();
        const std::string folder = file.parent_path().string() + "/";
        for (auto at = why.find(folder); at != std::string::npos; at = why.find(folder, at)) why.erase(at, folder.size());
        return why.empty() ? name + " could not be read" : why;
    }
}

bool read_fits(const DataFileRead& read, const BraggPdExperiment& experiment) {
    const DataKind now = data_kind(experiment);
    if (read.kind.reflections != now.reflections) return false;
    return (!now.reflections && !read.gsas && !read.instrument) || read.kind.beam_mode == now.beam_mode;
}

namespace {
// Takes a detector's calibration, corrections and profile out of an experiment, so another detector starts from the values
// of a new experiment, its DIFC one to ask for. The sample's terms stay, and so does the beam of constant wavelength.
void clear_detector(BraggPdExperiment& experiment) {
    const bool cw = experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH;
    const bool xray = experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    const BraggPdExperiment fresh = simulation_experiment(
        "fresh", {"powder", cw ? "constant wavelength" : "time-of-flight", xray ? "xray" : "neutron", "bragg"}, std::vector<std::string>{});
    const InstrumentBase held(experiment.instrument);
    // Lorentzian terms stay possible, because the size and strain of a phase can need them.
    const bool lorentzian = !cw && experiment.peak.type && *experiment.peak.type != "tof_jorgensen";
    experiment.peak = fresh.peak;
    experiment.instrument = fresh.instrument;
    if (cw) {
        for (OptionalParameter InstrumentBase::*beam :
             {&InstrumentBase::setup_wavelength, &InstrumentBase::setup_wavelength_2, &InstrumentBase::setup_wavelength_2_to_1_ratio,
              &InstrumentBase::setup_polarization_coefficient, &InstrumentBase::setup_monochromator_twotheta})
            experiment.instrument.*beam = held.*beam;
    }
    experiment.peak_table.assign({});
    experiment.instrument_file_name.clear();
    experiment.instrument_file_format.clear();
    experiment.instrument_file_bank.clear();
    experiment.instrument_file_note.clear();
    experiment.instrument_file_items.assign({});
    experiment.special_reflections.assign({});
    for (const auto& link : experiment.linked_structures) link->fixed_peak_profile = std::string{};
    if (lorentzian) select_peak_profile(experiment, "tof_jorgensen_von_dreele");
}

// Whether clear_detector takes anything out of `experiment`.
bool has_detector_settings(const BraggPdExperiment& experiment) {
    const auto state = [](BraggPdExperiment& of) {
        std::vector<std::pair<double, bool>> values;
        for (const Parameter* parameter : of.instrument.parameters()) values.emplace_back(parameter->value, parameter->free);
        for (const Parameter* parameter : of.peak.parameters()) values.emplace_back(parameter->value, parameter->free);
        return values;
    };
    if (!experiment.instrument_file_name.empty() || !experiment.peak_table.empty() || !experiment.special_reflections.empty()) return true;
    for (const auto& link : experiment.linked_structures)
        if (!link->fixed_peak_profile.get().empty()) return true;
    BraggPdExperiment before(experiment), after(experiment);
    clear_detector(after);
    return before.peak.type != after.peak.type || before.instrument.calib_d_to_tof_law != after.instrument.calib_d_to_tof_law ||
           state(before) != state(after);
}
}  // namespace

PlainDataLoad experiment_with_read(const BraggPdExperiment& experiment, DataFileRead read, bool take_file_name,
                                   const DatasetBanks& banks) {
    if (!read_fits(read, experiment) || (read.kind.reflections && read.reflection == nullptr))
        throw IoError("the data file was read for another kind of experiment");
    const std::string& source_path = read.source_path;
    PlainDataLoad load{BraggPdExperiment(experiment), std::filesystem::path(source_path).filename().string()};
    const auto for_new_data = [](BraggPdExperiment& into) {
        // New data from this file, reflections or a pattern: an earlier link of the experiment's data no longer holds. A
        // caller that links the new file says so itself.
        into.detach_data_source();
        // New data starts with an unknown facility and instrument, which the user chooses (ADR-0054); the previous
        // data's description does not carry over.
        into.description_chosen = true;
        into.instrument.name.clear();
        into.instrument.facility.clear();
    };
    for_new_data(load.experiment);
    if (read.kind.reflections) {
        const bool cw = read.kind.beam_mode == BeamModeEnum::CONSTANT_WAVELENGTH;
        const crysta::ReflectionFile& file = read.reflection->file;
        load.unweighted = file.skipped_unweighted;
        load.skipped_lines = file.skipped_lines;
        load.skipped = file.skipped_lines.size();
        // One experiment per dataset of the file, in the order of their codes.
        std::vector<std::int32_t> codes(file.dataset.begin(), file.dataset.end());
        std::sort(codes.begin(), codes.end());
        codes.erase(std::unique(codes.begin(), codes.end()), codes.end());
        load.dataset_codes = codes;
        const auto rows_of = [&file](std::optional<std::int32_t> code) {
            std::vector<std::int32_t> h, k, l;
            std::vector<double> f2, su, wavelength;
            for (std::size_t i = 0; i < file.index_h.size(); ++i) {
                if (code && file.dataset[i] != *code) {
                    continue;
                }
                h.push_back(file.index_h[i]);
                k.push_back(file.index_k[i]);
                l.push_back(file.index_l[i]);
                f2.push_back(file.intensity[i]);
                su.push_back(file.sigma[i]);
                if (!file.wavelength.empty()) {
                    wavelength.push_back(file.wavelength[i]);
                }
            }
            ReflnDataBase rows;
            rows.index_h = std::move(h);
            rows.index_k = std::move(k);
            rows.index_l = std::move(l);
            rows.intensity_meas = std::move(f2);
            rows.intensity_meas_su = std::move(su);
            rows.wavelength = std::move(wavelength);
            return rows;
        };
        const bool split = codes.size() > 1;
        load.points = file.index_h.size();
        load.experiment.reflections = rows_of(split ? std::optional<std::int32_t>(codes.front()) : std::nullopt);
        // Measured once it holds a reflection, as crysta's setter has it.
        load.experiment.calculation_only = load.experiment.reflections->size() == 0;
        if (cw && file.file_wavelength > 0.0 && load.experiment.instrument.setup_wavelength) {
            load.experiment.instrument.setup_wavelength->value = file.file_wavelength;
            load.experiment.instrument.setup_wavelength->placeholder = false;  // the file supplied it
        }
        load.experiment.data_file = load.file_name;
        if (take_file_name) {
            std::string stem = std::filesystem::path(source_path).stem().string();
            for (char& character : stem) {
                const bool keep = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                                  (character >= '0' && character <= '9') || character == '_' || character == '-';
                character = keep ? character : '_';
            }
            if (persistable_name(stem)) {
                load.experiment.name = stem;
            }
        }
        if (split) {
            const std::string base = load.experiment.name.value();
            load.experiment.name = base + "_" + std::to_string(codes.front());
            for (std::size_t c = 1; c < codes.size(); ++c) {
                BraggPdExperiment next(load.experiment);
                next.name = base + "_" + std::to_string(codes[c]);
                next.reflections = rows_of(codes[c]);
                load.more.push_back(std::move(next));
            }
        }
        return load;
    }
    PlainDataRows& rows = read.pattern;
    load.points = rows.x.size();
    load.unweighted = rows.unweighted;
    load.skipped = rows.skipped;
    load.nonpositive = rows.nonpositive;
    load.duplicates = rows.duplicates;
    load.reordered = rows.reordered;
    load.derived = rows.derived;
    // The beam mode the experiment has now: a pattern's parse does not depend on it.
    const bool cw = experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH;
    load.bin_counts = read.gsas && !cw;
    const BraggPdExperiment blank(load.experiment);
    // The angle and DIFC in a GSAS file can be the plain geometry, so they never replace a calibration: a bank the dataset
    // already has keeps its own, with its profile, and a new bank takes the file's.
    // Without bank numbers to go by, the experiment's calibration belongs to a bank only when no other has a DIFC that near:
    // the two sides of an instrument can have almost the same one.
    const PlainDataRows* matched = nullptr;
    const std::optional<double> known = experiment_calibration(experiment).d_to_tof_linear;
    if (read.gsas && !cw && known && banks.blocks.empty() && !rows.banks.empty()) {
        std::size_t given = 0, near = 0;
        const auto compare = [&](const PlainDataRows& pattern) {
            if (!pattern.preset.d_to_tof_linear) return;
            ++given;
            if (std::abs(*pattern.preset.d_to_tof_linear - *known) > 0.05 * *known) return;
            ++near;
            matched = &pattern;
        };
        compare(rows);
        for (const PlainDataRows& bank : rows.banks) compare(bank);
        if (near != 1) matched = nullptr;
        if (!banks.separate && (given == 0 || near > 1))
            throw IoError(load.file_name + " has " + std::to_string(rows.banks.size() + 1) + " detector banks, and " +
                          (given == 0 ? "gives no DIFC" : "more than one has a DIFC within 5 % of the experiment's") +
                          ", so it does not show which bank the calibration of '" + experiment.name.value() +
                          "' is for. Nothing was changed. Create a new experiment and load the file there.");
        load.calibration_left_out = matched == nullptr;
    }
    // Constant wavelength has no DIFC to go by, and an experiment without a calibration none to compare.
    load.settings_left_out = read.gsas && !rows.banks.empty() && !known && banks.blocks.empty() && !banks.made_for_file &&
                             has_detector_settings(experiment);
    const auto keep_calibration = [&](BraggPdExperiment& into, PlainDataRows& pattern) {
        if (!read.gsas) return;
        const auto own = pattern.bank.empty() ? banks.blocks.end() : banks.blocks.find(pattern.bank);
        if (own != banks.blocks.end()) {
            into = BraggPdExperiment(*own->second);
            for_new_data(into);
        }
        const bool keeps = own != banks.blocks.end() || pattern.bank.empty() || &pattern == matched || banks.made_for_file;
        if (!keeps) clear_detector(into);
        const bool calibrated = !cw && experiment_calibration(into).d_to_tof_linear.has_value();
        if (cw || (keeps && calibrated)) pattern.preset = {};
        if (!cw && !calibrated && !pattern.preset.twotheta_bank && into.instrument.setup_twotheta_bank.value == kStartTwothetaBank)
            load.start_angle = true;
    };
    keep_calibration(load.experiment, rows);
    load.experiment.name = blank.name.value();
    const auto take = [cw, &load](BraggPdExperiment& into, PlainDataRows& pattern) {
        PdDataBase data;
        (cw ? data.two_theta : data.time_of_flight) = std::move(pattern.x);
        data.intensity_meas = std::move(pattern.y);
        data.intensity_meas_su = std::move(pattern.sigma);
        into.data = std::move(data);
        into.calculation_only = false;
        into.data_file = load.file_name;
        into.pending_axis = pattern.pending_axis;
        // The instrument values the file gives preset their fields, which stay editable.
        InstrumentBase& instrument = into.instrument;
        const InstrumentPreset& preset = pattern.preset;
        if (preset.wavelength && instrument.setup_wavelength) {
            instrument.setup_wavelength->value = *preset.wavelength;
            instrument.setup_wavelength->placeholder = false;  // the file supplied it
        }
        // A tube's second line and its ratio, both 0 for a beam of one wavelength, as an X-ray experiment holds them.
        if (preset.wavelength_2_to_1_ratio && into.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY) {
            const bool two = preset.wavelength_2 && *preset.wavelength_2_to_1_ratio > 0.0;
            Parameter second(two ? *preset.wavelength_2 : 0.0);
            second.spec = &spec::instrument_wavelength_2;
            Parameter ratio(two ? *preset.wavelength_2_to_1_ratio : 0.0);
            ratio.spec = &spec::instrument_wavelength_2_to_1_ratio;
            instrument.setup_wavelength_2 = second;
            instrument.setup_wavelength_2_to_1_ratio = ratio;
        }
        if (preset.d_to_tof_offset) instrument.calib_d_to_tof_offset.value = *preset.d_to_tof_offset;
        if (preset.d_to_tof_linear) {
            instrument.calib_d_to_tof_linear.value = *preset.d_to_tof_linear;
            instrument.calib_d_to_tof_linear.placeholder = false;  // the file supplied it
        }
        if (preset.d_to_tof_quadratic) instrument.calib_d_to_tof_quadratic.value = *preset.d_to_tof_quadratic;
        if (preset.d_to_tof_reciprocal) instrument.calib_d_to_tof_reciprocal.value = *preset.d_to_tof_reciprocal;
        if (preset.twotheta_bank) instrument.setup_twotheta_bank.value = *preset.twotheta_bank;
    };
    take(load.experiment, rows);
    if (take_file_name) {
        // The file's stem, with anything a datablock name cannot hold made an underscore; a stem the save would
        // still refuse (a reserved device name) leaves the name as it was.
        std::string stem = std::filesystem::path(source_path).stem().string();
        for (char& character : stem) {
            const bool keep = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                              (character >= '0' && character <= '9') || character == '_' || character == '-';
            character = keep ? character : '_';
        }
        if (persistable_name(stem)) {
            load.experiment.name = stem;
        }
    }
    if (!rows.banks.empty()) {
        // Keep the dataset name alongside the bank blocks so the project can group them (ADR-0134).
        const std::string& name = load.experiment.name.value();
        const std::string base = name.empty() ? KeyTraits<BraggPdExperiment>::canonical(name) : name;
        load.banked_dataset = base;
        load.experiment.name = base + '_' + rows.bank;
        for (PlainDataRows& bank : rows.banks) {
            BraggPdExperiment next(blank);
            keep_calibration(next, bank);
            load.points += bank.x.size();
            load.nonpositive += bank.nonpositive;
            load.unweighted += bank.unweighted;
            take(next, bank);
            next.name = base + '_' + bank.bank;
            load.more.push_back(std::move(next));
        }
    }
    return load;
}

std::vector<std::string> scan_extract_values(const Project& project, const std::string& directory,
                                             const std::string& file) {
    if (hdf5_series_experiment(project) != nullptr)
        throw std::invalid_argument("an HDF5 series has no data files for _sequential_fit extract rules to read");
    crysta::SequentialFitConfig config;
    fill_crysta_sequential(project.sequential_fit, config);
    return crysta::sequential_extract_values(config, (std::filesystem::path(directory) / file).string());
}

namespace {

// A rule's cells are written to the loop as they are: text that needs quotes would not read back.
void require_bare_cell(const std::string& text, const std::string& what) {
    if (text.empty()) {
        throw std::invalid_argument("an extraction rule needs a " + what);
    }
    if (text.find_first_of(" \t") != std::string::npos) {
        throw std::invalid_argument("the " + what + " '" + text + "' holds a space, which the project file cannot: " +
                                    (what == "pattern" ? "write \\s for a space" : "use an underscore"));
    }
    if (crysta::encode_text(text, "extraction rule's " + what) != text) {
        throw std::invalid_argument("the " + what + " '" + text +
                                    "' cannot be written to the project file: it starts with a character or a word "
                                    "the file format reserves");
    }
}

}  // namespace

void check_extract_pattern(const std::string& pattern) {
    require_bare_cell(pattern, "pattern");
    std::size_t groups = 0;
    try {
        groups = std::regex(pattern).mark_count();
    } catch (const std::regex_error& error) {
        throw std::invalid_argument("the pattern '" + pattern + "' is not a regular expression: " + error.what());
    }
    if (groups == 0) {
        throw std::invalid_argument("the pattern '" + pattern +
                                    "' has no group: put the part that is the value in parentheses");
    }
}

void check_extract_target(const Project& project, const SequentialExtractRule* rule, const std::string& target) {
    require_bare_cell(target, "target");
    if (target.find_first_of(",\"") != std::string::npos) {
        throw std::invalid_argument("the target '" + target + "' holds a comma or a quote, which a results column cannot");
    }
    const auto taken = [&target](const std::string& by) {
        throw std::invalid_argument("the target '" + target + "' is already the results column of " + by);
    };
    if (target == "file_path" || target == "point" || target.starts_with("fit_result.")) {
        taken("the fit itself");
    }
    for (const auto& other : project.sequential_fit.extract) {
        if (other.get() != rule && other->target.value() == target) {
            taken("the rule '" + other->id.value() + "'");
        }
    }
    // Every column the fit writes itself (a parameter's, its uncertainty, a derived value such as a moment's spherical
    // form or a phase's weight fraction) is a datablock, a category and an item: three dotted parts or more. A rule
    // keeps to two, so no later edit (a site made magnetic, a phase linked, a datablock added or renamed) can give the
    // fit a column of the same name.
    if (std::count(target.begin(), target.end(), '.') >= 2) {
        throw std::invalid_argument("the target '" + target +
                                    "' has the form of a column the fit writes itself (a datablock, a category and an "
                                    "item); a rule's target has at most two parts, as diffrn.ambient_temperature");
    }
}

namespace {

// crysta writes plain comma-joined cells, with no quoting (its results.csv contract).
std::vector<std::string> split_scan_row(std::string_view line) {
    std::vector<std::string> cells(1);
    for (const char character : line) {
        if (character == ',') {
            cells.emplace_back();
        } else if (character != '\r') {
            cells.back() += character;
        }
    }
    return cells;
}

std::filesystem::path scan_results_path(const Project& project) {
    const auto& root = project.path.empty() ? project.scan_data_root : project.path;
    if (root.empty()) throw std::invalid_argument("the scan has no working directory");
    return std::filesystem::path(root) / "analysis" / "results.csv";
}

namespace {

// The publication lock a reader of the scan's results holds while it reads, so a parametric fit's swap of the set is
// never seen half done. Taking it writes nothing into the project, so a read-only folder takes it too; one that cannot
// be taken refuses the read.
void lock_results_for_reading(const Project& project, std::optional<crysta::PublicationReadLock>& reading) {
    const std::filesystem::path folder = scan_results_path(project).parent_path();
    try {
        reading.emplace(folder);
    } catch (const std::exception& failure) {
        throw std::invalid_argument(std::string("the scan's results cannot be read while they may be published: ") +
                                    failure.what());
    }
}

}  // namespace

// Why each file's fit stopped, from crysta's ledger (`termination`, its fifth column), read in step with
// results.csv: crysta writes a file's ledger row just before its results row, so the k-th of each name the same
// file. Reading both together keeps one row in memory, not the whole scan's. A ledger written before it recorded
// the reason, none, or one whose row names another file gives nothing from there on; a path there that is not a
// regular file throws (scan_state_present).
class LedgerReader {
   public:
    explicit LedgerReader(const std::filesystem::path& path, bool enabled = true) {
        if (!enabled || !scan_state_present(path, "analysis/results-provenance.csv")) {
            return;  // no ledger: no reasons
        }
        input_.open(path, std::ios::binary);
        std::string line;
        if (std::getline(input_, line)) {
            const std::vector<std::string> header = split_scan_row(line);
            usable_ = header.size() == 5 && header[0] == "file_path" && header[4] == "termination";
        }
    }
    std::string next(const std::string& file_cell) {
        std::string line;
        if (!usable_ || !std::getline(input_, line) || input_.eof()) {
            usable_ = false;
            return {};
        }
        std::vector<std::string> cells = split_scan_row(line);
        if (cells.size() != 5 || cells[0] != file_cell) {
            usable_ = false;
            return {};
        }
        return std::move(cells[4]);
    }

   private:
    std::ifstream input_;
    bool usable_ = false;
};

const std::array<const char*, 4> kScanConditionColumns{
    "fit_result.descent", "fit_result.chi_square_tolerance", "fit_result.max_iterations", "fit_result.termination"};

bool has_scan_conditions(const std::vector<std::string>& header) {
    const auto count = std::count_if(kScanConditionColumns.begin(), kScanConditionColumns.end(),
        [&header](const char* name) { return std::find(header.begin(), header.end(), name) != header.end(); });
    if (count != 0 && count != 4) {
        throw std::invalid_argument("analysis/results.csv: its fit-condition columns are incomplete");
    }
    return count == 4;
}

// The results header, its columns resolved by name (crysta's order and any other alike): the file, χ², success and
// iteration columns are required, each extract rule's column is its target's (crysta's name) or its id's, and every
// other column is a parameter value with its `.uncertainty` beside it somewhere. A name twice is refused.
bool is_scan_factor_column(const std::string& name) { return name.starts_with("fit_result.r_"); }

// The folder a scan's result rows name their files under: a linked scan runs from its downloaded copy.
std::string scan_rows_directory(const Project& project) {
    const bool linked = linked_scan_experiment(project) != nullptr && !project.linked_scan_folder.empty();
    return (linked ? project.linked_scan_folder : project.sequential_fit.data_dir) + "/";
}

namespace {
// A Windows folder is written natively and joined to its file with '/': either separator ends a folder name.
constexpr std::string_view kPathSeparators = "/\\";

std::string_view last_folder(std::string_view path) {
    while (!path.empty() && kPathSeparators.find(path.back()) != std::string_view::npos) path.remove_suffix(1);
    const std::size_t slash = path.find_last_of(kPathSeparators);
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// The name a saved row gives one of the scan's files in `directory` (which ends with '/'), or the cell as it is when
// it names none. A linked scan's folder is named by the digest of its file list, so a row written while that folder
// lay elsewhere (another cache, a folder per process, `<digest>.demand` while its files were downloading) names the
// same file. crysta reads its rows by the same rule (current_scan_cell).
std::string recorded_scan_name(const std::string& cell, const std::string& directory) {
    if (cell.starts_with(directory)) return cell.substr(directory.size());
    const std::size_t slash = cell.find_last_of(kPathSeparators);
    if (slash == std::string::npos) return cell;
    std::string_view folder = last_folder(std::string_view(cell).substr(0, slash));
    if (folder.ends_with(".demand")) folder.remove_suffix(std::string_view(".demand").size());
    const std::string_view current = last_folder(directory);
    return folder == current && online::is_digest(current) ? cell.substr(slash + 1) : cell;
}
}  // namespace

void check_scan_header(const Project& project, ScanResultIndex& index) {
    const auto refuse = [](const std::string& why) {
        throw std::invalid_argument("analysis/results.csv: " + why);
    };
    const std::vector<std::string>& header = index.header;
    std::map<std::string, std::size_t> column;
    for (std::size_t i = 0; i < header.size(); ++i) {
        if (!column.emplace(header[i], i).second) {
            refuse("the column '" + header[i] + "' appears twice");
        }
    }
    const auto required = [&](const char* name) {
        const auto found = column.find(name);
        if (found == column.end()) {
            refuse(std::string("the header has no '") + name + "' column");
        }
        return found->second;
    };
    // A series of joint fits names its points; a scan of one experiment its files under the folder.
    const bool joint = project.sequential_fit.joint();
    index.file = required(joint ? "point" : "file_path");
    index.directory = joint ? std::string() : scan_rows_directory(project);
    index.chi = required("fit_result.reduced_chi_square");
    index.success = required("fit_result.success");
    index.iterations = required("fit_result.iterations");
    std::set<std::size_t> taken{index.file, index.chi, index.success, index.iterations};
    if (has_scan_conditions(header)) {
        for (const char* name : kScanConditionColumns) taken.insert(required(name));
    }
    index.extract.clear();
    for (const auto& rule : project.sequential_fit.extract) {
        auto found = column.find(rule->target);
        if (found == column.end()) {
            found = column.find(rule->id.value());
        }
        index.extract.push_back(found == column.end() ? -1 : static_cast<std::ptrdiff_t>(found->second));
        if (found != column.end()) {
            taken.insert(found->second);
        }
    }
    // The agreement factors are values without an s.u. column.
    index.factors.clear();
    for (std::size_t i = 0; i < header.size(); ++i) {
        if (!taken.contains(i) && is_scan_factor_column(header[i])) {
            index.factors.push_back({header[i], i});
            taken.insert(i);
        }
    }
    const bool historical = std::any_of(header.begin(), header.end(), [](const auto& name) {
        return name.find(".peak.") != std::string::npos;
    });
    const auto recorded = historical ? SeriesBankRule(project).recorded_point_columns(header) : header;
    std::set<std::string> migrated;
    // The fixed inputs a fit used and the values it started from, values without an s.u. column.
    index.inputs.clear();
    index.starts.clear();
    for (std::size_t i = 0; i < header.size(); ++i) {
        const bool input = header[i].starts_with("input.");
        if (!taken.contains(i) && (input || header[i].starts_with("start."))) {
            const std::string& name = recorded[i];
            if (!migrated.insert(name).second) {
                refuse("more than one saved column names '" + name + "'");
            }
            (input ? index.inputs : index.starts).push_back({name.substr(6), i});
            taken.insert(i);
        }
    }
    index.parameters.clear();
    for (std::size_t i = 0; i < header.size(); ++i) {
        if (taken.contains(i) || header[i].ends_with(".uncertainty")) {
            continue;
        }
        const auto uncertainty = column.find(header[i] + ".uncertainty");
        if (uncertainty == column.end()) {
            refuse("the parameter column '" + header[i] + "' has no '.uncertainty' column");
        }
        const std::string& name = recorded[i];
        if (!migrated.insert(name).second) {
            refuse("more than one saved column names '" + name + "'");
        }
        index.parameters.push_back({name, i, uncertainty->second});
    }
    for (std::size_t i = 0; i < header.size(); ++i) {
        if (header[i].ends_with(".uncertainty") && !taken.contains(i) &&
            !column.contains(header[i].substr(0, header[i].size() - 12))) {
            refuse("the column '" + header[i] + "' has no value column");
        }
    }
}

}  // namespace

double scan_display_value(const std::string& name, double recorded) {
    return is_scan_factor_column(name) ? recorded * 100.0 : recorded;
}

bool parse_scan_number(std::string_view token, double& value) {
    // The project loader's rule (number_token.hpp): the whole token, the same value on every platform.
    return edi::detail::read_number(std::string(token), value) == edi::detail::NumberToken::ok;
}

ScanPlaces scan_places(const ScanDatasets& datasets) {
    ScanPlaces places;
    places.reserve(datasets.files.size());
    for (std::size_t i = 0; i < datasets.files.size(); ++i) {
        places.emplace(datasets.files[i], i);
    }
    // A series of joint fits: each point's files lead to the point, as the notes name files.
    for (std::size_t i = 0; i < datasets.point_files.size(); ++i) {
        for (const std::string& file : datasets.point_files[i]) {
            places.emplace(file, i);
        }
    }
    return places;
}

static std::string_view scan_derived_column_uid(std::string_view name) {
    if (name.ends_with(".spherical_modulus")) {
        return "atom_site_moment.spherical_modulus";
    }
    if (name.ends_with(".spherical_polar")) {
        return "atom_site_moment.spherical_polar";
    }
    if (name.ends_with(".spherical_azimuthal")) {
        return "atom_site_moment.spherical_azimuthal";
    }
    if (name.ends_with(".weight_fraction")) {
        return "linked_structure.weight_fraction";
    }
    return {};
}

std::string_view scan_derived_column_units(std::string_view name) {
    const std::string_view uid = scan_derived_column_uid(name);
    if (uid.empty()) {
        return {};
    }
    const auto* item = crysta::find_dictionary_item(uid);
    return item != nullptr ? std::string_view(item->display_units) : std::string_view{};
}

bool scan_derived_column(const std::string& name) {
    return !scan_derived_column_uid(name).empty();
}

std::string scan_row_file(const ScanResultIndex& index, const std::vector<std::string>& cells) {
    const std::string name = recorded_scan_name(cells.at(index.file), index.directory);
    return name.find('/') == std::string::npos ? name : std::string();
}

std::pair<std::size_t, ScanResultIndex::Row> scan_row_facts(const Project& /*project*/, const ScanPlaces& places,
                                                           const ScanResultIndex& index,
                                                           const std::vector<std::string>& cells) {
    const auto refuse = [&cells, &index](const std::string& why) {
        throw std::invalid_argument("analysis/results.csv: the row for '" +
                                    (index.file < cells.size() ? cells[index.file] : std::string()) +
                                    "' " + why);
    };
    if (cells.size() != index.header.size()) {
        refuse("has " + std::to_string(cells.size()) + " cells, where the header has " +
               std::to_string(index.header.size()));
    }
    const auto found = places.find(scan_row_file(index, cells));
    if (found == places.end()) {
        refuse("names a file that is not one of the scan's");
    }
    ScanResultIndex::Row row;
    const std::string& success = cells[index.success];
    if (success != "True" && success != "False") {
        refuse("has '" + success + "' for its success, where crysta writes True or False");
    }
    row.converged = success == "True";
    // A failed row (a refused fit) has `nan` for what its fit never produced.
    const auto number = [&row](const std::string& cell, double& value) {
        if (!row.converged && cell == "nan") {
            value = std::numeric_limits<double>::quiet_NaN();
            return true;
        }
        return parse_scan_number(cell, value) && std::isfinite(value);
    };
    if (!number(cells[index.chi], row.reduced_chi_square) || row.reduced_chi_square < 0.0) {
        refuse("has no finite, non-negative reduced chi-square");
    }
    double iterations = 0.0;
    if (!parse_scan_number(cells[index.iterations], iterations) || iterations < 0 ||
        iterations != std::floor(iterations) || iterations > std::numeric_limits<int>::max()) {
        refuse("has no whole iteration count an int holds");
    }
    row.iterations = static_cast<int>(iterations);
    if (has_scan_conditions(index.header)) {
        const auto condition = [&](const char* name) -> const std::string& {
            return cells[static_cast<std::size_t>(std::find(index.header.begin(), index.header.end(), name) - index.header.begin())];
        };
        double tolerance = 0.0, maximum = 0.0;
        const auto& tolerance_text = condition(kScanConditionColumns[1]);
        const auto& maximum_text = condition(kScanConditionColumns[2]);
        if ((!tolerance_text.empty() && (!parse_scan_number(tolerance_text, tolerance) ||
                                        !std::isfinite(tolerance) || tolerance < 0.0)) ||
            (!maximum_text.empty() && (!parse_scan_number(maximum_text, maximum) ||
                                      !std::isfinite(maximum) || maximum < 0.0 ||
                                      maximum != std::floor(maximum) || maximum > std::numeric_limits<int>::max()))) {
            refuse("has invalid recorded fit conditions");
        }
        row.termination = condition(kScanConditionColumns[3]);
        const std::array<std::string_view, 7> reasons{"", "chi_converged", "step_small", "no_accepted_step",
                                                   "max_iter_exhausted", "cancelled", "refused"};
        if (std::find(reasons.begin(), reasons.end(), row.termination) == reasons.end()) {
            refuse("has an unknown fit termination");
        }
    }
    for (const std::ptrdiff_t column : index.extract) {
        row.extracted.push_back(column < 0 ? std::string() : cells[static_cast<std::size_t>(column)]);
    }
    for (const ScanParameterColumns& parameter : index.parameters) {
        double value = 0.0, uncertainty = 0.0;
        // An undefined value or s.u. is `nan` (or, in files written before it was spelled so, empty): a derived
        // value at a moment along z or of no moment, whose angles' s.u. the data do not determine, or a moment
        // component as the moments vanish. It is carried, not refused; only an infinite or negative cell is.
        const std::string& value_cell = cells[parameter.value];
        const bool value_undefined = value_cell == "nan" || value_cell.empty();
        if (!value_undefined && (!parse_scan_number(value_cell, value) || !std::isfinite(value))) {
            refuse("has no finite value for '" + parameter.name + "'");
        }
        // A fitted parameter of a converged row has a value, as crysta's Continue requires of the same row: only the
        // derived columns (a moment's spherical form, a linked structure's weight fraction) may be undefined.
        if (value_undefined && row.converged && !scan_derived_column(parameter.name)) {
            refuse("has no value for the fitted parameter '" + parameter.name + "'");
        }
        const std::string& su_cell = cells[parameter.uncertainty];
        if (su_cell != "nan" && !su_cell.empty() && (!number(su_cell, uncertainty) || uncertainty < 0.0)) {
            refuse("has no finite, non-negative uncertainty for '" + parameter.name + "'");
        }
    }
    // A factor is a non-negative number, `nan` where the point's fit produced none, or empty (not calculated).
    for (const ScanFactorColumn& factor : index.factors) {
        const std::string& cell = cells[factor.value];
        double value = 0.0;
        if (cell != "nan" && !cell.empty() && (!number(cell, value) || value < 0.0)) {
            refuse("has no finite, non-negative value for '" + factor.name + "'");
        }
    }
    return {found->second, std::move(row)};
}

bool scan_state_present(const std::filesystem::path& path, const std::string& label) {
    std::error_code error;
    const std::filesystem::file_status link = std::filesystem::symlink_status(path, error);
    if (link.type() == std::filesystem::file_type::not_found) {
        return false;
    }
    if (link.type() == std::filesystem::file_type::none) {
        throw std::invalid_argument(label + ": cannot tell whether it exists: " + error.message());
    }
    if (!std::filesystem::is_regular_file(std::filesystem::status(path, error))) {
        throw std::invalid_argument(label + ": it is there but is not a regular file");
    }
    // A single or Joint fit's record of itself is not a scan's results; crysta tells, under the publication lock.
    const std::filesystem::path name = path.filename();
    return (name != "results.csv" && name != "results_experiments.csv") ||
           crysta::results_kind(path.parent_path()) != crysta::ResultsKind::FitRecord;
}

std::int64_t read_scan_notes(const Project& project, const ScanPlaces& places, ScanResultIndex& index,
                             std::int64_t from, bool writing) {
    const std::filesystem::path path = scan_results_path(project).parent_path() / "scan-notes.csv";
    if (!scan_state_present(path, "analysis/scan-notes.csv")) {
        return from;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::invalid_argument("analysis/scan-notes.csv cannot be read");
    }
    const auto refuse = [](const std::string& why) {
        throw std::invalid_argument("analysis/scan-notes.csv: " + why +
                                    "; the skipped and refused files cannot be known");
    };
    std::string line;
    std::int64_t end = from;
    if (from == 0) {
        if (!std::getline(input, line)) {
            if (writing && !input.bad()) {
                return 0;  // created by the run, nothing written yet
            }
            refuse(input.bad() ? "it could not be read" : "it is empty");
        }
        if (input.eof()) {
            if (writing) {
                return 0;
            }
            refuse("its header is not complete");
        }
        if (split_scan_row(line) !=
            std::vector<std::string>{"file_path", "negative_points", "skipped_dataset", "refusal"}) {
            refuse("its header is not file_path,negative_points,skipped_dataset,refusal");
        }
        end = input.tellg();
    } else {
        input.seekg(from);
        if (!input) {
            refuse("it could not be read from where the last read stopped");
        }
    }
    const std::string directory = scan_rows_directory(project);
    // A point of a series of joint fits is noted once per file it names.
    const bool joint = project.sequential_fit.joint();
    std::set<std::string> noted_files;
    while (std::getline(input, line)) {
        if (input.eof()) {
            if (writing) {
                break;  // a line still being written
            }
            refuse("its last line is not complete");
        }
        const std::vector<std::string> cells = split_scan_row(line);
        if (cells.size() != 4) {
            refuse("a line has " + std::to_string(cells.size()) + " cells, not 4");
        }
        const auto found = places.find(recorded_scan_name(cells[0], directory));
        if (found == places.end()) {
            if (joint) {
                end = input.tellg();
                continue;  // a file of an incomplete point: listed by crysta, no dataset of its own
            }
            refuse("'" + cells[0] + "' is not one of the scan's files");
        }
        // A count of points: decimal digits only, proved in range before it is converted.
        const std::string& count = cells[1];
        if (count.empty() || count.size() > 12 ||
            !std::all_of(count.begin(), count.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            refuse("the negative_points of '" + cells[0] + "' is '" + count +
                   "', not a whole number of at most 12 digits");
        }
        if (cells[2] != "True" && cells[2] != "False") {
            refuse("the skipped_dataset of '" + cells[0] + "' is '" + cells[2] + "', not True or False");
        }
        ScanResultIndex::Row& row = index.rows[found->second];
        if (row.noted && !joint) {
            refuse("'" + cells[0] + "' is named twice");
        }
        if (joint && !noted_files.insert(cells[0]).second) {
            refuse("'" + cells[0] + "' is named twice");
        }
        row.noted = true;
        row.negative_points = static_cast<std::size_t>(std::stoull(count));
        row.refusal = cells[3];
        // A file with a results row was fitted, whatever an earlier run noted about it.
        if (cells[2] == "True" && row.offset < 0 && !row.skipped) {
            row.skipped = true;  // a point noted for several of its files counts once
            ++index.skipped;
        }
        end = input.tellg();
    }
    if (input.bad()) {
        refuse("it could not be read to its end");
    }
    return end;
}

namespace {

ScanResultIndex index_scan_rows(const Project& project, const ScanDatasets& datasets, const ScanPlaces& places,
                                bool writing);

}  // namespace

void recover_scan_publication(const std::string& directory) {
    crysta::recover_publication(std::filesystem::path(directory) / "analysis");
}

ScanResultIndex index_scan_results(const Project& project, const ScanDatasets& datasets, bool writing) {
    return index_scan_results(project, datasets, scan_places(datasets), writing);
}

namespace {

// A recorded bank row describes the fit that wrote it. Its column list can predate a
// free-flag edit, so validate the stored layout and the file identity independently of resume.
struct RecordedBanks {
    static constexpr std::size_t first_parameter = 7;
    std::map<std::string, std::vector<std::string>> names;
    std::size_t width = 0;
};

RecordedBanks recorded_banks(const Project& project, const std::vector<std::string>& stored,
                             const SeriesBankRule* ownership = nullptr) {
    const std::array<std::string_view, RecordedBanks::first_parameter> fixed{
        "point", "experiment", "file_path", "file_size", "file_modified",
        "fit_result.chi_square", "fit_result.n_data_points"};
    if (stored.size() < fixed.size() || !std::equal(fixed.begin(), fixed.end(), stored.begin()) ||
        std::set<std::string>(stored.begin(), stored.end()).size() != stored.size()) {
        throw std::invalid_argument("analysis/results_experiments.csv: its recorded header is invalid");
    }
    for (std::size_t c = fixed.size(); c < stored.size(); ++c) {
        if (is_scan_factor_column(stored[c])) {
            continue;
        }
        if (stored[c].empty() || stored[c].ends_with(".uncertainty") ||
            c + 1 == stored.size() || stored[c + 1] != stored[c] + ".uncertainty") {
            throw std::invalid_argument("analysis/results_experiments.csv: column '" + stored[c] +
                                        "' has no matching uncertainty column");
        }
        ++c;
    }

    std::vector<std::vector<std::string>> migrated;
    if (std::any_of(stored.begin(), stored.end(), [](const auto& name) { return name.starts_with("peak."); })) {
        if (ownership != nullptr && !ownership->empty()) {
            migrated = ownership->recorded_columns(stored);
        } else {
            migrated = SeriesBankRule(project).recorded_columns(stored);
        }
    }

    RecordedBanks result;
    result.width = stored.size();
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        auto names = migrated.empty() ? stored : migrated[e];
        std::set<std::string> seen;
        for (const auto& name : names) {
            if (!name.empty() && !seen.insert(name).second) {
                throw std::invalid_argument("analysis/results_experiments.csv: more than one column names '" + name + "'");
            }
        }
        result.names.emplace(datablock_key(project.experiments[e]->name, "experiment"), std::move(names));
    }
    return result;
}

std::string recorded_bank_refusal(const std::vector<std::string>& names,
                                  const std::vector<std::string>& cells,
                                  const std::string& file, bool succeeded) {
    const std::size_t slash = file.rfind('/');
    if (cells[2] != file && recorded_scan_name(cells[2], file.substr(0, slash + 1)) != file.substr(slash + 1)) {
        return "records file '" + cells[2] + "', which is not that point's file of experiment '" + cells[1] + "'";
    }
    const auto number = [](const std::string& token, double& value) {
        return parse_scan_number(token, value) && std::isfinite(value);
    };
    double value = 0.0;
    if (cells[5] != "nan" && (!number(cells[5], value) || value < 0.0)) {
        return "has no finite, non-negative chi-square";
    }
    if (!number(cells[6], value) || value < 0.0 || value != std::floor(value)) {
        return "has no whole number of fitted points";
    }
    for (std::size_t c = RecordedBanks::first_parameter; c < names.size(); ++c) {
        const auto& name = names[c];
        if (is_scan_factor_column(name)) {
            if (!cells[c].empty() && cells[c] != "nan" && (!number(cells[c], value) || value < 0.0)) {
                return "has no finite, non-negative agreement factor '" + name + "'";
            }
            continue;
        }
        const auto& cell = cells[c];
        const auto& su = cells[++c];
        if (cell.empty() && su.empty()) {
            continue;  // A bank can lack this column of the stored union.
        }
        if (name.empty()) {
            return "has a populated legacy width with no owner in experiment '" + cells[1] + "'";
        }
        const bool derived = scan_derived_column(name);
        if ((!derived && succeeded && cell == "nan") ||
            ((!derived || !cell.empty()) && cell != "nan" && !number(cell, value)) ||
            ((!derived || !su.empty()) && su != "nan" && (!number(su, value) || value < 0.0))) {
            return "has an invalid value or uncertainty for '" + name + "'";
        }
    }
    return {};
}

// A series of joint fits' bank rows, checked as the point rows are (ADR-0088): every fitted point has one whole row per
// experiment of the project, no row repeats, every row names a point of the series and an experiment of the project, and
// every cell after the file's own columns is a number, `nan` or empty (an undefined s.u.). A last line still being
// written is admitted only while a fit writes. Anything else refuses, so no consumer ever mixes a fitted point's values
// with the template's.
void check_series_bank_rows(const Project& project, const ScanDatasets& datasets, const ScanPlaces& places,
                            const ScanResultIndex& index, bool writing) {
    if (!project.sequential_fit.joint()) {
        return;
    }
    const std::filesystem::path path = scan_results_path(project).parent_path() / "results_experiments.csv";
    const auto refuse = [](const std::string& why) {
        throw std::invalid_argument("analysis/results_experiments.csv: " + why);
    };
    const bool any_fitted = std::any_of(index.rows.begin(), index.rows.end(),
                                        [](const ScanResultIndex::Row& row) { return row.offset >= 0; });
    if (!scan_state_present(path, "analysis/results_experiments.csv")) {
        if (any_fitted) {
            refuse("it is missing, and the fitted points' experiment rows are in it");
        }
        return;
    }
    std::set<std::string> experiments;
    for (const auto& experiment : project.experiments) {
        experiments.insert(datablock_key(experiment->name, "experiment"));
    }
    std::ifstream input(path, std::ios::binary);
    std::string line;
    if (!std::getline(input, line)) {
        if (any_fitted) {
            refuse("it is empty, and the fitted points' experiment rows are in it");
        }
        return;
    }
    const std::vector<std::string> header = split_scan_row(line);
    const auto recorded_header = recorded_banks(project, header);
    std::map<std::string, std::set<std::string>> rows_of;
    std::size_t number = 1;
    while (std::getline(input, line)) {
        ++number;
        if (input.eof()) {
            // No line break: a row still being written.
            if (!writing && !line.empty()) {
                refuse("its last row is unfinished");
            }
            break;
        }
        std::vector<std::string> cells = split_scan_row(line);
        const std::string where = "row " + std::to_string(number);
        if (cells.size() != recorded_header.width) {
            refuse(where + " has " + std::to_string(cells.size()) + " cells for " + std::to_string(recorded_header.width) +
                   " columns");
        }
        const auto place = places.find(cells[0]);
        if (place == places.end() || place->second >= datasets.point_files.size()) {
            refuse(where + " names " + cells[0] + ", which is not a point of the series");
        }
        if (!experiments.contains(cells[1])) {
            refuse(where + " names " + cells[1] + ", which is not an experiment of the project");
        }
        if (!rows_of[cells[0]].insert(cells[1]).second) {
            refuse(where + " repeats point " + cells[0] + " for experiment " + cells[1]);
        }
        // A point results.csv does not record yet is a torn tail: the driver drops it, and so is it left here.
        const bool recorded = place->second < index.rows.size() && index.rows[place->second].offset >= 0;
        if (recorded) {
            const auto bank = std::find(datasets.experiments.begin(), datasets.experiments.end(), cells[1]);
            const auto e = static_cast<std::size_t>(bank - datasets.experiments.begin());
            if (e >= datasets.point_files[place->second].size()) {
                refuse(where + " has no file for its experiment");
            }
            const auto filename = scan_rows_directory(project) + datasets.point_files[place->second][e];
            if (const std::string why = recorded_bank_refusal(recorded_header.names.at(cells[1]), cells, filename,
                                                             index.rows[place->second].converged);
                !why.empty()) {
                std::string message = where;
                message.append(" ").append(why);
                refuse(message);
            }
        }
    }
    // By the points' own keys (`places` also leads each point's files to it).
    for (std::size_t place = 0; place < datasets.files.size() && place < index.rows.size(); ++place) {
        if (index.rows[place].offset < 0) {
            continue;
        }
        const std::string& key = datasets.files[place];
        const auto found = rows_of.find(key);
        const std::size_t have = found == rows_of.end() ? 0 : found->second.size();
        if (have != experiments.size()) {
            refuse("point " + key + " is fitted but has rows for " + std::to_string(have) + " of its " +
                   std::to_string(experiments.size()) + " experiments");
        }
    }
}

}  // namespace

ScanResultIndex index_scan_results(const Project& project, const ScanDatasets& datasets, const ScanPlaces& places,
                                   bool writing) {
    // The rows and notes are read under the publication lock, so a parametric fit's swap of the set is never seen
    // half done (lock_results_for_reading).
    std::optional<crysta::PublicationReadLock> reading;
    try {
        lock_results_for_reading(project, reading);
    } catch (const std::exception& refusal) {
        ScanResultIndex refused;
        refused.error = refusal.what();
        refused.rows.resize(datasets.files.size());
        return refused;
    }
    ScanResultIndex index = index_scan_rows(project, datasets, places, writing);
    if (index.error.empty()) {
        try {
            index.notes_end = read_scan_notes(project, places, index, 0, writing);
            check_series_bank_rows(project, datasets, places, index, writing);
        } catch (const std::exception& refusal) {
            ScanResultIndex error;
            error.error = refusal.what();
            error.rows.resize(datasets.files.size());
            return error;
        }
    }
    return index;
}

ScanNotesReport scan_notes_report(const Project& project) {
    const ScanDatasets datasets = scan_datasets(project);
    const ScanResultIndex index = index_scan_results(project, datasets, false);
    if (!index.error.empty()) {
        throw std::invalid_argument(index.error);
    }
    ScanNotesReport report;
    report.skipped = index.skipped;
    for (std::size_t place = 0; place < index.rows.size(); ++place) {
        const ScanResultIndex::Row& row = index.rows[place];
        report.negative_points += row.negative_points;
        if (!row.refusal.empty()) {
            report.refused.emplace_back(datasets.files[place], row.refusal);
        }
    }
    return report;
}

namespace {

ScanResultIndex index_scan_rows(const Project& project, const ScanDatasets& datasets, const ScanPlaces& places,
                                bool writing) {
    ScanResultIndex index;
    index.rows.resize(datasets.files.size());
    const auto refused = [&datasets](const std::string& why) {
        ScanResultIndex error;
        error.error = "analysis/results.csv: " + why;
        error.rows.resize(datasets.files.size());
        return error;
    };
    // Only a file that is not there is no results; one that is there must read whole: a header, and complete
    // rows. A line still being written is expected only while a run writes (`writing`).
    const std::filesystem::path path = scan_results_path(project);
    try {
        if (!scan_state_present(path, "analysis/results.csv")) {
            return index;
        }
    } catch (const std::exception& refusal) {
        ScanResultIndex error;
        error.error = refusal.what();
        error.rows.resize(datasets.files.size());
        return error;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return refused("cannot be read");
    }
    std::string line;
    if (!std::getline(input, line)) {
        return refused("is empty");
    }
    if (input.eof()) {
        return writing ? index : refused("its header is not complete");
    }
    try {
        index.header = split_scan_row(line);
        check_scan_header(project, index);
        std::int64_t offset = input.tellg();
        index.end = offset;
        const bool inline_conditions = has_scan_conditions(index.header);
        LedgerReader reasons(scan_results_path(project).parent_path() / "results-provenance.csv", !inline_conditions);
        while (std::getline(input, line)) {
            if (input.eof()) {
                if (writing) {
                    break;  // no line break: a row still being written
                }
                throw std::invalid_argument("analysis/results.csv: its last row is not complete");
            }
            const std::int64_t next = input.tellg();
            const std::vector<std::string> cells = split_scan_row(line);
            auto [dataset, row] = scan_row_facts(project, places, index, cells);
            if (index.rows[dataset].offset >= 0) {
                throw std::invalid_argument("analysis/results.csv: '" + datasets.files[dataset] +
                                            "' has two rows");
            }
            if (!inline_conditions) row.termination = reasons.next(cells[index.file]);
            row.offset = offset;
            row.digest = scan_row_digest(cells);
            index.rows[dataset] = std::move(row);
            ++index.fitted;
            offset = next;
            index.end = next;
        }
    } catch (const std::exception& refusal) {
        ScanResultIndex error;
        error.error = refusal.what();
        error.rows.resize(datasets.files.size());
        return error;
    }
    return index;
}

}  // namespace

std::uint64_t scan_row_digest(const std::vector<std::string>& cells) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    const auto mix = [&hash](unsigned char byte) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    };
    for (const std::string& cell : cells) {
        for (const char c : cell) mix(static_cast<unsigned char>(c));
        mix(0x1f);
    }
    return hash;
}

namespace {
// read_scan_row's read, the publication lock held by the caller.
std::vector<std::string> read_scan_row_locked(const Project& project, std::int64_t offset) {
    if (!scan_state_present(scan_results_path(project), "analysis/results.csv")) {
        throw std::invalid_argument("analysis/results.csv is not there; it has no row at byte " +
                                    std::to_string(offset));
    }
    std::ifstream input(scan_results_path(project), std::ios::binary);
    std::string line;
    if (!input || offset < 0 || !input.seekg(offset) || !std::getline(input, line) || input.eof()) {
        throw std::invalid_argument("analysis/results.csv has no complete row at byte " + std::to_string(offset));
    }
    return split_scan_row(line);
}
}  // namespace

std::vector<std::string> read_scan_row(const Project& project, std::int64_t offset) {
    std::optional<crysta::PublicationReadLock> reading;
    lock_results_for_reading(project, reading);
    return read_scan_row_locked(project, offset);
}

namespace {
// The experiment a series column names first, `<experiment>.…` (a single results.csv's qualified bank columns), or
// null.
const BraggPdExperiment* column_bank(const Project& project, const std::string& column) {
    const std::string first = column.substr(0, column.find('.'));
    for (const auto& experiment : project.experiments) {
        if (first == experiment->name.value() || first == datablock_key(experiment->name, "experiment")) {
            return experiment.get();
        }
    }
    return nullptr;
}
// The structure a series column belongs to, by its grammar (reviews 23 and 24): a bank's
// `[<experiment>.]linked_structure.<id>.…` or `[<experiment>.]preferred_orientation.<id>.…`,
// `fit_result.r_bragg.<id>` or `fit_result.r_mag.<id>`; a shared column's datablock when that is a structure's and
// no experiment's; else empty. Ids compare by their datablock spelling.
std::string column_phase(const Project& project, const std::string& column) {
    std::vector<std::string> parts;
    for (std::size_t start = 0; start <= column.size();) {
        const std::size_t end = std::min(column.find('.', start), column.size());
        parts.push_back(column.substr(start, end - start));
        start = end + 1;
    }
    // The full grammar decides (reviews 25 and 26): a qualified bank column is exactly
    // `<experiment>.<category>.<id>.<item>`, an unqualified one `<category>.<id>.<item>`, and an id holds no dot. A
    // bank named like a category, or a phase named like one, can then never be read as the other form.
    const auto category = [](const std::string& token) {
        return token == "linked_structure" || token == "preferred_orientation";
    };
    const bool qualified = parts.size() == 4 && column_bank(project, column) != nullptr && category(parts[1]);
    if (qualified) {
        parts.erase(parts.begin());
    }
    std::string id;
    if (parts.size() == 3 && category(parts[0])) {
        id = parts[1];
    } else if (parts.size() > 2 && parts[0] == "fit_result" && (parts[1] == "r_bragg" || parts[1] == "r_mag")) {
        id = parts[2];
    } else if (!parts.empty() && !qualified && column_bank(project, column) == nullptr) {
        id = parts[0];
    }
    for (const auto& structure : project.structures) {
        if (id == structure->name.value() || id == datablock_key(structure->name, "structure")) {
            return structure->name.value();
        }
    }
    return {};
}
// Whether a series column belongs to a structure no enabled link names: it is in no view, even read back from a
// file written before its link was disabled.
bool names_hidden_structure(const Project& project, const std::string& column) {
    const std::string phase = column_phase(project, column);
    if (phase.empty()) return false;
    if (project.structure_hidden(phase)) return true;
    // A qualified bank column of a phase its own bank leaves disabled.
    const std::size_t dots = static_cast<std::size_t>(std::count(column.begin(), column.end(), '.'));
    const std::string after = column.substr(std::min(column.find('.'), column.size()) + 1);
    const bool qualified =
        dots == 3 && (after.starts_with("linked_structure.") || after.starts_with("preferred_orientation."));
    const BraggPdExperiment* bank = qualified ? column_bank(project, column) : nullptr;
    return bank != nullptr && std::none_of(bank->linked_structures.begin(), bank->linked_structures.end(),
                                           [&](const auto& link) {
                                               return link->enabled.get() &&
                                                      (link->structure_id.value() == phase ||
                                                       (link->structure_id.value().empty() &&
                                                        project.structures.size() == 1));
                                           });
}
// Whether a bank enables the structure a column belongs to; a column of no structure belongs to every bank.
bool bank_enables(const Project& project, const BraggPdExperiment& bank, const std::string& column) {
    const std::string phase = column_phase(project, column);
    if (phase.empty()) return true;
    return std::any_of(bank.linked_structures.begin(), bank.linked_structures.end(), [&](const auto& link) {
        return link->enabled.get() && (link->structure_id.value() == phase ||
                                       (link->structure_id.value().empty() && project.structures.size() == 1));
    });
}
}  // namespace

std::vector<std::string> evolution_parameters(const Project& project, const ScanResultIndex& index) {
    std::vector<std::string> names;
    std::set<std::string> columns;
    // A series of joint fits lists here what results.csv records; its experiments' parameters are
    // evolution_experiment_parameters'.
    std::set<std::string> experiment_blocks;
    if (project.sequential_fit.joint()) {
        for (const auto& experiment : project.experiments) {
            experiment_blocks.insert(datablock_key(experiment->name, "experiment"));
        }
    }
    const std::vector<const Parameter*> hidden = const_cast<Project&>(project).hidden_parameters();
    for (const NamedParameter& parameter : named_parameters(project)) {
        if (experiment_blocks.contains(parameter.unique_name.substr(0, parameter.unique_name.find('.')))) {
            continue;
        }
        // A disabled linked structure's or link's parameter is in no view.
        if (std::find(hidden.begin(), hidden.end(), parameter.parameter) != hidden.end()) continue;
        if (parameter.parameter->free) {
            names.push_back(parameter.unique_name);
            columns.insert(scan_results_column(parameter.unique_name));
        }
    }
    for (const ScanParameterColumns& parameter : index.parameters) {
        if (names_hidden_structure(project, parameter.name)) continue;
        if (columns.insert(parameter.name).second) {
            names.push_back(parameter.name);
        }
    }
    // How well each point fits: its reduced χ², then the agreement factors the file records.
    if (!index.header.empty()) {
        names.emplace_back("fit_result.reduced_chi_square");
    }
    for (const ScanFactorColumn& factor : index.factors) {
        if (names_hidden_structure(project, factor.name)) continue;
        names.push_back(factor.name);
    }
    return names;
}

namespace {

std::filesystem::path scan_experiments_path(const Project& project) {
    return scan_results_path(project).parent_path() / "results_experiments.csv";
}

}  // namespace

std::vector<bool> scan_points_changed(const Project& project, const ScanDatasets& datasets,
                                      const std::vector<std::string>& points) {
    std::optional<crysta::PublicationReadLock> reading;
    lock_results_for_reading(project, reading);
    std::vector<bool> changed(points.size(), false);
    const std::filesystem::path path = scan_experiments_path(project);
    if (!project.sequential_fit.joint() || points.empty() ||
        !scan_state_present(path, "analysis/results_experiments.csv")) {
        return changed;
    }
    std::unordered_map<std::string, std::vector<std::size_t>> wanted;
    for (std::size_t i = 0; i < points.size(); ++i) {
        wanted[points[i]].push_back(i);
    }
    std::ifstream input(path, std::ios::binary);
    std::string line;
    if (!std::getline(input, line)) {
        return changed;
    }
    const std::vector<std::string> header = split_scan_row(line);
    const auto at = [&header](const char* name) {
        return static_cast<std::size_t>(std::find(header.begin(), header.end(), name) - header.begin());
    };
    const std::size_t point = at("point"), file = at("file_path"), size = at("file_size"), modified = at("file_modified");
    if (point >= header.size() || file >= header.size() || size >= header.size() || modified >= header.size()) {
        return changed;
    }
    // A last line still being written has no line break yet and is left for later.
    while (std::getline(input, line) && !input.eof()) {
        const std::vector<std::string> cells = split_scan_row(line);
        if (cells.size() != header.size()) {
            continue;
        }
        const auto found = wanted.find(cells[point]);
        if (found == wanted.end()) {
            continue;
        }
        // The row names the file as crysta wrote it, under the scan's folder; the folder is where it is now.
        const std::string name = std::filesystem::path(cells[file]).filename().string();
        const auto [now_size, now_modified] =
            crysta::sequential_file_receipt((std::filesystem::path(datasets.directory) / name).string());
        if (now_size != cells[size] || now_modified != cells[modified]) {
            for (const std::size_t i : found->second) {
                changed[i] = true;
            }
        }
    }
    return changed;
}

namespace {
// Which file a path names now: a file renamed into its place is another file. Device and inode where the system has
// them, else the file's last write time.
std::string file_identity(const std::filesystem::path& path) {
#ifndef _WIN32
    struct stat status {};
    if (::stat(path.c_str(), &status) == 0) {
        return std::to_string(status.st_dev) + ":" + std::to_string(status.st_ino);
    }
    return {};
#else
    std::error_code error;
    return std::to_string(std::filesystem::last_write_time(path, error).time_since_epoch().count());
#endif
}

// Where each point's rows start in a results file a scan appends a point's rows to together (results_experiments.csv,
// results_intensities.csv), kept per file generation and extended as the file grows (it is only appended to while a
// fit writes), so a point's rows are read by seeking, not by reading the file again (edi ADR-0089 point 7). A
// generation is the file itself and its header: a file put in its place (Reset, a refit, Undo, another project at the
// same path) has the index made again, whatever its size.
struct PointLineIndex {
    std::filesystem::path path;
    std::string identity;
    std::string header_line;
    std::uintmax_t scanned = 0;
    std::vector<std::string> header;
    std::unordered_map<std::string, std::vector<std::int64_t>> starts;
};

// `kept` brought to the end of the file at `path`, made again for another generation or when `again`; the starts of
// `point`'s rows and the header in `starts` and `header`. False when there is no file or no header line yet. `admit`
// refuses a header the reader cannot use. The caller holds the index's lock.
bool point_line_starts(const std::filesystem::path& path, const std::string& point, PointLineIndex& kept, bool again,
                       const std::function<void(const std::vector<std::string>&)>& admit,
                       std::vector<std::string>& header, std::vector<std::int64_t>& starts) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error) {
        return false;
    }
    std::ifstream input(path, std::ios::binary);
    std::string header_line;
    if (!std::getline(input, header_line) || input.eof()) {
        return false;
    }
    const std::string identity = file_identity(path);
    if (kept.path != path || kept.identity != identity || kept.header_line != header_line || size < kept.scanned ||
        again) {
        kept = PointLineIndex{path, identity, header_line, 0, split_scan_row(header_line), {}};
        try {
            admit(kept.header);
        } catch (...) {
            kept = PointLineIndex{};
            throw;
        }
        kept.scanned = static_cast<std::uintmax_t>(input.tellg());
    }
    input.seekg(static_cast<std::streamoff>(kept.scanned));
    std::string line;
    while (true) {
        const std::int64_t start = input.tellg();
        if (!std::getline(input, line) || input.eof()) {
            break;  // a last line without its break is still being written
        }
        kept.starts[line.substr(0, line.find(','))].push_back(start);
        kept.scanned = static_cast<std::uintmax_t>(input.tellg());
    }
    header = kept.header;
    if (const auto found = kept.starts.find(point); found != kept.starts.end()) {
        starts = found->second;
    }
    return true;
}

// The rows of `point` in analysis/results_experiments.csv, by experiment key, and the file's header: one row for every
// experiment of the project, or none. Refuses a malformed, foreign or repeated row, or rows for some experiments only.
std::map<std::string, std::vector<std::string>> point_experiment_rows(const Project& project, const std::string& point,
                                                                      std::vector<std::string>& header_out,
                                                                      const SeriesPointCheck* accepted = nullptr) {
    std::optional<crysta::PublicationReadLock> reading;
    lock_results_for_reading(project, reading);
    // The point's results row and its bank rows from one publication: the row the caller's index accepted must still
    // be the one on disk while the bank rows are read under this lock.
    if (accepted != nullptr && accepted->offset >= 0) {
        bool same = false;
        try {
            same = scan_row_digest(read_scan_row_locked(project, accepted->offset)) == accepted->digest;
        } catch (const std::invalid_argument&) {
            same = false;
        }
        if (!same) {
            throw std::invalid_argument("analysis/results_experiments.csv: point " + point +
                                        " was published again since its results were read: read them again");
        }
    }
    std::map<std::string, std::vector<std::string>> cells_of;
    const std::filesystem::path path = scan_experiments_path(project);
    if (!project.sequential_fit.joint() || !scan_state_present(path, "analysis/results_experiments.csv")) {
        return cells_of;
    }
    static std::mutex mutex;
    static PointLineIndex kept;
    const auto refuse = [&point](const std::string& why) {
        throw std::invalid_argument("analysis/results_experiments.csv: point " + point + " " + why);
    };
    std::set<std::string> experiments;
    for (const auto& experiment : project.experiments) {
        experiments.insert(datablock_key(experiment->name, "experiment"));
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::vector<std::string> header;
        std::vector<std::int64_t> starts;
        {
            const std::scoped_lock lock(mutex);
            const auto admit = [&refuse](const std::vector<std::string>& names) {
                if (names.size() < 2 || names[0] != "point" || names[1] != "experiment") {
                    refuse("cannot be read: the file's header does not start with point and experiment");
                }
            };
            if (!point_line_starts(path, point, kept, attempt > 0, admit, header, starts)) {
                return cells_of;
            }
        }
        cells_of.clear();
        bool stale = false;
        std::ifstream input(path, std::ios::binary);
        std::string line;
        for (const std::int64_t start : starts) {
            const bool read = static_cast<bool>(input.seekg(start)) && static_cast<bool>(std::getline(input, line));
            const std::vector<std::string> cells = read ? split_scan_row(line) : std::vector<std::string>{};
            if (cells.empty() || cells[0] != point) {
                stale = true;
                break;
            }
            // The point's rows refuse rather than drop when damaged (index_scan_results checked the file as read).
            if (cells.size() != header.size()) {
                refuse("has a malformed row");
            }
            if (!experiments.contains(cells[1])) {
                refuse("has a row for " + cells[1] + ", which is not an experiment of the project");
            }
            if (cells_of.contains(cells[1])) {
                refuse("repeats experiment " + cells[1]);
            }
            cells_of.emplace(cells[1], cells);
            input.clear();
        }
        // A point has a row for every experiment or none; anything else is a stale index first, then a damaged file.
        // No rows: the index was just extended to the end of this generation of the file, so it has none.
        if (!stale && (cells_of.empty() || cells_of.size() == experiments.size())) {
            header_out = header;
            return cells_of;
        }
        if (attempt > 0 && !stale) {
            refuse("has rows for " + std::to_string(cells_of.size()) + " of its " + std::to_string(experiments.size()) +
                   " experiments");
        }
    }
    throw std::invalid_argument("analysis/results_experiments.csv: point " + point +
                                " could not be found again");
}

// One point's recorded bank values and uncertainties, keyed by their current identities. A recorded point needs
// every bank's row. Rows of an unrecorded point may still be a torn tail.
std::map<std::string, std::map<std::string, double>> point_experiment_cells(const Project& project,
                                                                          const std::string& point,
                                                                          const SeriesPointCheck& check) {
    std::map<std::string, std::map<std::string, double>> cells_of;
    if (!project.sequential_fit.joint() || !check.recorded) {
        return cells_of;
    }
    const auto refuse = [&point](const std::string& why) {
        throw std::invalid_argument("analysis/results_experiments.csv: point " + point + " " + why);
    };
    const std::filesystem::path path = scan_experiments_path(project);
    if (!scan_state_present(path, "analysis/results_experiments.csv")) {
        refuse("is recorded in results.csv, but the file of its experiments' rows is missing");
    }
    std::vector<std::string> header;
    const auto rows = point_experiment_rows(project, point, header, &check);
    if (rows.size() != project.experiments.size()) {
        refuse("is recorded in results.csv but has rows for " + std::to_string(rows.size()) + " of its " +
               std::to_string(project.experiments.size()) + " experiments");
    }
    const auto recorded = recorded_banks(project, header, &check.rule);
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        const std::string bank = datablock_key(project.experiments[e]->name, "experiment");
        const auto& cells = rows.at(bank);
        const auto& names = recorded.names.at(bank);
        if (e >= check.files.size()) {
            refuse("has no file for experiment '" + bank + "'");
        }
        const auto file = scan_rows_directory(project) + check.files[e];
        if (const std::string why = recorded_bank_refusal(names, cells, file, check.succeeded); !why.empty()) {
            refuse(std::string("'s row for ").append(bank).append(" ").append(why));
        }
        auto& row = cells_of[bank];
        for (std::size_t c = 5; c < cells.size(); ++c) {
            double value = 0.0;
            if (!names[c].empty() && parse_scan_number(cells[c], value) && std::isfinite(value)) {
                row.emplace(names[c], value);
            } else if (cells[c] == "nan" && names[c].ends_with(".uncertainty")) {
                // The fit gave the point no s.u. here: undetermined, which the tables mark.
                row.emplace(names[c], std::numeric_limits<double>::quiet_NaN());
            }
        }
    }
    return cells_of;
}


// A value the point's row holds for the experiment, else the model's.
double point_value(const std::map<std::string, std::map<std::string, double>>& cells_of,
                   const std::string& experiment, const std::string& column, double model_value) {
    const auto row = cells_of.find(experiment);
    if (row == cells_of.end()) {
        return model_value;
    }
    const auto cell = row->second.find(column);
    return cell != row->second.end() ? cell->second : model_value;
}
}  // namespace

void check_series_point_rows(const Project& project, const std::string& point, const SeriesPointCheck& check) {
    static_cast<void>(point_experiment_cells(project, point, check));
}

SeriesPointCheck series_point_check(const SeriesBankRule& rule, const ScanDatasets& datasets,
                                    const ScanResultIndex& index, std::size_t place) {
    SeriesPointCheck check;
    check.rule = rule;
    if (place < datasets.point_files.size()) {
        check.files = datasets.point_files[place];
    }
    if (place < index.rows.size() && index.rows[place].offset >= 0) {
        check.recorded = true;
        check.succeeded = index.rows[place].converged;
        check.offset = index.rows[place].offset;
        check.digest = index.rows[place].digest;
    }
    return check;
}

std::map<std::string, SeriesPointValue> series_point_values(const Project& project, const std::string& point,
                                                            const SeriesPointCheck& check) {
    std::map<std::string, SeriesPointValue> values;
    const auto cells_of = point_experiment_cells(project, point, check);
    if (cells_of.empty()) {
        return values;
    }
    // A per-experiment column is the parameter's results column without its experiment's name.
    for (const NamedSlot& slot : named_slots(const_cast<Project&>(project))) {
        const std::string column = scan_results_column(slot.unique_name);
        const std::size_t dot = column.find('.');
        if (dot == std::string::npos) {
            continue;
        }
        const auto row = cells_of.find(column.substr(0, dot));
        if (row == cells_of.end()) {
            continue;
        }
        const std::string own = column.substr(dot + 1);
        const auto cell = row->second.find(own);
        if (cell == row->second.end()) {
            continue;
        }
        SeriesPointValue& value = values[slot.unique_name];
        value.value = cell->second;
        if (const auto su = row->second.find(own + ".uncertainty"); su != row->second.end()) {
            value.uncertainty = su->second;
        }
    }
    return values;
}

namespace {
// The rows of `point` in one of a Le Bail or Pawley scan's intensity files, read through `kept` (the file's line
// index); none when the file is absent. Refuses a file without the header a scan writes.
std::optional<std::vector<std::vector<std::string>>> point_intensity_file_rows(const std::filesystem::path& path,
                                                                                const std::string& point,
                                                                                const std::vector<std::string>& expected,
                                                                                std::mutex& mutex, PointLineIndex& kept) {
    const std::string label = "analysis/" + path.filename().string();
    if (!scan_state_present(path, label)) {
        return std::nullopt;
    }
    const auto refuse = [&label, &point](const std::string& why) {
        throw std::invalid_argument(label + ": point " + point + " " + why);
    };
    std::vector<std::vector<std::string>> cells_of;
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::vector<std::string> header;
        std::vector<std::int64_t> starts;
        {
            const std::scoped_lock lock(mutex);
            const auto admit = [&refuse, &expected](const std::vector<std::string>& names) {
                if (names != expected) {
                    refuse("cannot be read: the file's header is not the one a scan writes");
                }
            };
            if (!point_line_starts(path, point, kept, attempt > 0, admit, header, starts)) {
                // A recorded point's rows were written before its results.csv row, header first.
                refuse("cannot be read: the file has no header line");
            }
        }
        bool stale = false;
        std::ifstream input(path, std::ios::binary);
        std::string line;
        for (const std::int64_t start : starts) {
            const bool read = static_cast<bool>(input.seekg(start)) && static_cast<bool>(std::getline(input, line));
            std::vector<std::string> cells = read ? split_scan_row(line) : std::vector<std::string>{};
            if (cells.empty() || cells[0] != point) {
                stale = true;
                break;
            }
            cells_of.push_back(std::move(cells));
            input.clear();
        }
        if (stale) {
            cells_of.clear();
            if (attempt > 0) {
                refuse("could not be found again");
            }
            continue;
        }
        break;  // the index reaches the file's end: a point without rows recorded none
    }
    return cells_of;
}
}  // namespace

std::optional<std::vector<std::vector<ExtractedIntensity>>> scan_point_intensities(const Project& project,
                                                                                    const std::string& point,
                                                                                    bool recorded) {
    std::map<std::string, const Structure*> extracting;  // by structure key
    for (const auto& structure : project.structures) {
        try {
            if (extracts_intensities(*structure)) {
                extracting.emplace(datablock_key(structure->name, "structure"), structure.get());
            }
        } catch (const std::exception&) {
            // a method crysta cannot read: the fit refuses it by name
        }
    }
    if (extracting.empty()) {
        return std::nullopt;  // a Rietveld scan writes no intensities
    }
    std::vector<std::vector<ExtractedIntensity>> rows;
    for (const auto& experiment : project.experiments) {
        auto& own = rows.emplace_back();
        for (const auto& row : experiment->extracted_intensities) {
            own.push_back(*row);
        }
    }
    // Only a point results.csv does not record shows the template's rows.
    if (!recorded) {
        return rows;
    }
    const std::filesystem::path analysis = scan_results_path(project).parent_path();
    crysta::ScanIntensityRecord record;
    {
        static std::mutex mutex;
        static PointLineIndex kept;
        record.intensities = point_intensity_file_rows(analysis / crysta::kScanIntensitiesFile, point,
                                                       crysta::scan_intensities_header(), mutex, kept);
    }
    {
        static std::mutex mutex;
        static PointLineIndex kept;
        record.counts = point_intensity_file_rows(analysis / crysta::kScanIntensityCountsFile, point,
                                                  crysta::scan_intensity_counts_header(), mutex, kept);
    }
    // crysta's resume checks the same record with the same call, so a point it would refuse is refused here too.
    crysta::ScanIntensityLayout layout;
    for (const auto& experiment : project.experiments) {
        layout.experiments.push_back(datablock_key(experiment->name, "experiment"));
    }
    std::map<std::string, crysta::Structure> engine;  // for the orbit keys
    for (const auto& [key, structure] : extracting) {
        layout.structures.push_back(key);
        try {
            engine.emplace(key, to_crysta_structure(*structure));
        } catch (const std::exception&) {
            // a structure crysta cannot build: its fit refuses it, and its rows are taken without the key check
        }
    }
    for (const auto& experiment : project.experiments) {
        const ExperimentType& type = experiment->experiment_type;
        if (experiment->reflections || type.effective_sample_form() == SampleFormEnum::SINGLE_CRYSTAL ||
            type.effective_scattering_type() == ScatteringTypeEnum::TOTAL) {
            continue;
        }
        for (const auto& link : experiment->linked_structures) {
            const std::string structure = datablock_key(link->structure_id.value(), "structure");
            if (link->enabled.get() && extracting.contains(structure)) {
                layout.linked.push_back({datablock_key(experiment->name, "experiment"), structure});
            }
        }
    }
    layout.is_orbit_key = [&engine](const std::string& structure, const std::array<int, 3>& hkl) {
        const auto found = engine.find(structure);
        return found == engine.end() || crysta::extracted_intensity_key(found->second, hkl) == hkl;
    };
    const crysta::ScanPointIntensities verified = crysta::verify_scan_point_intensities(layout, point, true, record);
    if (verified.state == crysta::ScanPointIntensities::State::Damaged) {
        throw std::invalid_argument("The scan's intensity record is damaged: " + verified.reason);
    }
    // The point's rows made from the template's as crysta puts them on a model (edi ADR-0114 §6): a row the template
    // holds keeps its free flag and a new Pawley row is free. A group the point counts with no rows shows none, as
    // its fit ended; a group it does not count (no enabled link) keeps the template's rows.
    using Table = std::map<std::array<int, 3>, std::pair<double, std::optional<double>>>;
    std::map<std::pair<std::string, std::string>, Table> recorded_rows;  // (experiment, structure) keys
    for (const auto& [group, count] : verified.groups) {
        recorded_rows[{group.experiment, group.structure}];
    }
    for (const crysta::ScanIntensityRow& row : verified.rows) {
        recorded_rows[{row.experiment, row.structure}][row.hkl] = {row.f_squared, row.f_squared_su};
    }
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        const std::string experiment = datablock_key(project.experiments[e]->name, "experiment");
        std::vector<ExtractedIntensity>& own = rows[e];
        for (const auto& [structure, held] : extracting) {
            const auto found = recorded_rows.find({experiment, structure});
            if (found == recorded_rows.end()) {
                continue;
            }
            std::map<std::array<int, 3>, const ExtractedIntensity*> previous;
            std::vector<ExtractedIntensity> kept_rows;
            for (const ExtractedIntensity& row : own) {
                if (datablock_key(row.structure_id, "structure") == structure) {
                    previous.emplace(std::array<int, 3>{row.index_h.get(), row.index_k.get(), row.index_l.get()}, &row);
                } else {
                    kept_rows.push_back(row);
                }
            }
            const bool pawley = calc_method_token(*held) == "pawley";
            for (const auto& [hkl, cell] : found->second) {
                const auto was = previous.find(hkl);
                ExtractedIntensity row = was != previous.end() ? ExtractedIntensity(*was->second) : ExtractedIntensity();
                if (was == previous.end()) {
                    row.structure_id = held->name.value();
                    row.index_h = hkl[0];
                    row.index_k = hkl[1];
                    row.index_l = hkl[2];
                    row.f_squared.free = pawley;
                }
                row.f_squared.value = cell.first;
                row.f_squared.uncertainty = cell.second;
                kept_rows.push_back(std::move(row));
            }
            own = std::move(kept_rows);
        }
    }
    return rows;
}

std::vector<double> series_point_scales(const Project& project, const std::string& point,
                                        const SeriesPointCheck& check) {
    const auto cells_of = point_experiment_cells(project, point, check);
    std::vector<double> scales;
    for (const auto& experiment : project.experiments) {
        // Each experiment's pattern is divided by its own first enabled link's scale, as fitted at the point.
        double scale = 1.0;
        for (const auto& link : experiment->linked_structures) {
            if (link->enabled.get()) {
                const std::string column =
                    "linked_structure." + datablock_key(link->structure_id.value(), "structure") + ".scale";
                scale = point_value(cells_of, datablock_key(experiment->name, "experiment"), column,
                                    link->scale.value.get());
                break;
            }
        }
        scales.push_back(std::isfinite(scale) && scale > 0.0 ? scale : 1.0);
    }
    return scales;
}

namespace {
// One experiment's pattern at a point of a series on the d axis, divided by its scale: read from its file and put on
// d by the point's own fitted calibration (the template's before the point is fitted), crysta's rule for
// `_data.d_spacing`.
std::pair<std::vector<double>, std::vector<double>> series_experiment_d(
    const Project& project, const ScanDatasets& datasets, std::size_t point, std::size_t place, double scale,
    const std::map<std::string, std::map<std::string, double>>& cells_of) {
    if (place >= project.experiments.size()) {
        throw std::out_of_range("series row: no experiment at place " + std::to_string(place));
    }
    const BraggPdExperiment& experiment = *project.experiments[place];
    const BeamModeEnum mode = experiment.effective_beam_mode();
    const nexus::ServingScope pin(project.linked_series_file, project.linked_series_serving);  // its own series registration
    PdDataBase data = read_scan_dataset(datasets.directory, datasets.point_files.at(point).at(place), mode);
    const std::vector<double>& x = data.axis();
    const std::vector<double>& y = data.intensity_meas.get();
    const InstrumentBase& instrument = experiment.instrument;
    const crysta::BeamModeEnum kind = mode == BeamModeEnum::CONSTANT_WAVELENGTH
                                          ? crysta::BeamModeEnum::ConstantWavelength
                                          : crysta::BeamModeEnum::TimeOfFlight;
    const std::string key = datablock_key(experiment.name, "experiment");
    const double wavelength = point_value(cells_of, key, "instrument.wavelength",
                                          instrument.setup_wavelength ? instrument.setup_wavelength->value.get()
                                                                      : std::numeric_limits<double>::quiet_NaN());
    const double offset =
        point_value(cells_of, key, "instrument.d_to_tof_offset", instrument.calib_d_to_tof_offset.value.get());
    const double linear =
        point_value(cells_of, key, "instrument.d_to_tof_linear", instrument.calib_d_to_tof_linear.value.get());
    const double quadratic = point_value(cells_of, key, "instrument.d_to_tof_quadratic",
                                         instrument.calib_d_to_tof_quadratic.value.get());
    std::vector<double> d(std::min(x.size(), y.size()));
    std::vector<double> intensity(d.size());
    for (std::size_t i = 0; i < d.size(); ++i) {
        d[i] = crysta::measured_point_d_spacing(kind, x[i], offset, linear, quadratic, wavelength);
        intensity[i] = y[i] / scale;
    }
    return {std::move(d), std::move(intensity)};
}
}  // namespace

ScanColumns series_row_columns(const Project& project, const ScanDatasets& datasets, std::size_t point,
                               const std::vector<std::size_t>& experiments, const std::vector<double>& scales,
                               double d_min, double d_max, std::size_t columns, const SeriesPointCheck& check) {
    const auto cells_of = point_experiment_cells(project, datasets.files.at(point), check);
    std::vector<ScanColumns> parts;
    parts.reserve(experiments.size());
    for (const std::size_t place : experiments) {
        const auto [d, intensity] = series_experiment_d(project, datasets, point, place,
                                                        place < scales.size() ? scales[place] : 1.0, cells_of);
        parts.push_back(scan_columns(d, intensity, d_min, d_max, columns));
    }
    return merge_scan_columns(parts);
}

SeriesRowPattern series_row_pattern(const Project& project, const ScanDatasets& datasets, std::size_t point,
                                    const std::vector<std::size_t>& experiments, const std::vector<double>& scales,
                                    const SeriesPointCheck& check) {
    const auto cells_of = point_experiment_cells(project, datasets.files.at(point), check);
    std::vector<std::pair<double, double>> points;
    for (const std::size_t place : experiments) {
        const auto [d, intensity] = series_experiment_d(project, datasets, point, place,
                                                        place < scales.size() ? scales[place] : 1.0, cells_of);
        for (std::size_t i = 0; i < d.size(); ++i) {
            if (std::isfinite(d[i])) {
                points.emplace_back(d[i], intensity[i]);
            }
        }
    }
    std::sort(points.begin(), points.end());
    SeriesRowPattern row;
    row.d.reserve(points.size());
    row.intensity.reserve(points.size());
    for (const auto& [d, intensity] : points) {
        row.d.push_back(d);
        row.intensity.push_back(intensity);
    }
    return row;
}

namespace {

// The experiment columns of a series of joint fits: all of them in `names`, each experiment's in `own` (project order).
struct ExperimentColumns {
    std::vector<std::string> names;
    std::vector<std::vector<std::string>> own;
};

ExperimentColumns experiment_columns(const Project& project, const ScanResultIndex& index,
                                     const ScanDatasets& datasets) {
    ExperimentColumns columns;
    if (!project.sequential_fit.joint()) {
        return columns;
    }
    const std::size_t n = project.experiments.size();
    std::vector<std::string>& names = columns.names;
    names.emplace_back("fit_result.chi_square");
    columns.own.assign(n, {"fit_result.chi_square"});
    std::set<std::string> seen{"fit_result.chi_square"};
    std::vector<std::set<std::string>> seen_own(n, seen);
    // An experiment lists a column only for a phase its own link enables, as the curve reader draws it.
    const auto add = [&](std::size_t e, const std::string& name) {
        if (name.empty() || names_hidden_structure(project, name) ||
            !bank_enables(project, *project.experiments[e], name)) return;
        if (seen.insert(name).second) names.push_back(name);
        if (seen_own[e].insert(name).second) columns.own[e].push_back(name);
    };
    // Every free experiment parameter first, from the columns the series will write, so the list is full before
    // any point is fitted (as evolution_parameters is); an experiment lists only the columns its rows write a value
    // in, since another experiment's parameter leaves its cell empty and so has no curve there.
    try {
        const SeriesBankRule rule(project);
        const auto owned = rule.owned_columns();
        for (std::size_t e = 0; e < n && e < owned.size(); ++e) {
            for (const std::string& name : owned[e]) add(e, name);
        }
    } catch (const std::exception&) {
        // A project the series cannot run yet lists only what is recorded.
    }
    // Then what is recorded that is no longer free: each point the curve draws (complete, not refused, in the same
    // index), through the same checked read of its bank rows, so the list and the curve never disagree.
    if (!index.error.empty()) return columns;
    std::optional<SeriesBankRule> rule;
    try {
        rule.emplace(project);
    } catch (const std::exception&) {
        return columns;
    }
    // A refused read (a point published again elsewhere, a damaged row) leaves the planned list, as the curve reader
    // then draws nothing of the series.
    std::vector<std::set<std::string>> recorded(n);
    try {
        // Point by point as evolution_experiment_series reads them (the places also name each bank's own file).
        for (std::size_t place = 0; place < index.rows.size() && place < datasets.files.size(); ++place) {
            if (index.rows[place].offset < 0 || std::isnan(index.rows[place].reduced_chi_square)) continue;
            const auto cells_of = point_experiment_cells(project, datasets.files[place],
                                                         series_point_check(*rule, datasets, index, place));
            for (std::size_t e = 0; e < n; ++e) {
                const auto found = cells_of.find(datablock_key(project.experiments[e]->name, "experiment"));
                if (found == cells_of.end()) continue;
                for (const auto& [name, value] : found->second) {
                    if (!name.ends_with(".uncertainty") && std::isfinite(value)) recorded[e].insert(name);
                }
            }
        }
    } catch (const std::exception&) {
        return columns;
    }
    for (std::size_t e = 0; e < n; ++e) {
        for (const std::string& name : recorded[e]) add(e, name);
    }
    return columns;
}

}  // namespace

std::vector<std::string> evolution_experiment_parameters(const Project& project, const ScanResultIndex& index,
                                                         const ScanDatasets& datasets) {
    return experiment_columns(project, index, datasets).names;
}

std::vector<std::vector<std::string>> evolution_experiment_parameter_lists(const Project& project,
                                                                           const ScanResultIndex& index,
                                                                           const ScanDatasets& datasets) {
    return experiment_columns(project, index, datasets).own;
}

void evolution_experiment_series(const Project& project, const ScanPlaces& places, const ScanResultIndex& index,
                                 const SeriesBankRule& rule, const ScanDatasets& datasets,
                                 const std::string& parameter, bool by_value,
                                 const std::function<void(std::size_t, const EvolutionPoint&)>& visit) {
    if (!project.sequential_fit.joint() || !index.error.empty()) {
        return;
    }
    // Point by point through the same checked read a fit's new point takes: one rule for every reader.
    for (std::size_t place = 0; place < index.rows.size() && place < datasets.files.size(); ++place) {
        if (index.rows[place].offset >= 0) {
            evolution_experiment_point(project, places, index, rule, datasets, parameter, by_value,
                                       datasets.files[place], visit);
        }
    }
}

void evolution_experiment_point(const Project& project, const ScanPlaces& places, const ScanResultIndex& index,
                                const SeriesBankRule& rule, const ScanDatasets& datasets,
                                const std::string& parameter, bool by_value, const std::string& point_key,
                                const std::function<void(std::size_t, const EvolutionPoint&)>& visit) {
    if (!project.sequential_fit.joint() || !index.error.empty()) {
        return;
    }
    const auto place = places.find(point_key);
    if (place == places.end() || place->second >= index.rows.size()) {
        return;
    }
    // As evolution_experiment_series takes it: a point done and not refused, at its place or extracted value.
    const ScanResultIndex::Row& row = index.rows[place->second];
    if (row.offset < 0 || std::isnan(row.reduced_chi_square)) {
        return;
    }
    EvolutionPoint base;
    base.dataset = place->second;
    base.x = static_cast<double>(place->second + 1);
    const bool extracted = by_value && !project.sequential_fit.extract.empty() && !index.extract.empty();
    if (extracted && (row.extracted.empty() || !parse_scan_number(row.extracted.front(), base.x))) {
        return;
    }
    const auto cells_of =
        point_experiment_cells(project, point_key, series_point_check(rule, datasets, index, place->second));
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        const auto found = cells_of.find(datablock_key(project.experiments[e]->name, "experiment"));
        if (found == cells_of.end()) {
            continue;
        }
        const auto value = found->second.find(parameter);
        if (value == found->second.end()) {
            continue;  // an experiment without the parameter has an empty cell
        }
        // A phase this bank leaves disabled shows no value in it, even one an earlier file recorded.
        if (!bank_enables(project, *project.experiments[e], parameter)) {
            continue;
        }
        EvolutionPoint point = base;
        point.y = scan_display_value(parameter, value->second);
        const auto su = found->second.find(parameter + ".uncertainty");
        point.su = su != found->second.end() ? su->second : std::numeric_limits<double>::quiet_NaN();
        if (std::isfinite(point.x) && std::isfinite(point.y) && std::abs(point.x) <= kScanChartLimit &&
            std::abs(point.y) <= kScanChartLimit) {
            visit(e, point);
        }
    }
}

void evolution_series(const Project& project, const ScanPlaces& places, const ScanResultIndex& index,
                      const std::string& parameter, bool by_value,
                      const std::function<void(const EvolutionPoint&)>& visit) {
    evolution_series(project, places, index, std::vector<std::string>{parameter}, by_value,
                     [&visit](std::size_t, const EvolutionPoint& point) { visit(point); });
}

void evolution_series(const Project& project, const ScanPlaces& places, const ScanResultIndex& index,
                      const std::vector<std::string>& parameters, bool by_value,
                      const std::function<void(std::size_t, const EvolutionPoint&)>& visit) {
    std::optional<crysta::PublicationReadLock> reading;
    lock_results_for_reading(project, reading);
    // Each parameter's value and s.u. columns, by its unique name or its results column; none for one not recorded.
    std::vector<const ScanParameterColumns*> columns(parameters.size(), nullptr);
    // An agreement factor's value column; it has no s.u.
    std::vector<std::optional<std::size_t>> factor_columns(parameters.size());
    bool any = false;
    for (std::size_t i = 0; i < parameters.size(); ++i) {
        // A disabled phase's column shows nothing, whoever asks for it.
        if (names_hidden_structure(project, parameters[i]) ||
            names_hidden_structure(project, scan_results_column(parameters[i]))) {
            continue;
        }
        for (const std::string& name : {parameters[i], scan_results_column(parameters[i])}) {
            for (const ScanParameterColumns& recorded : index.parameters) {
                if (columns[i] == nullptr && recorded.name == name) {
                    columns[i] = &recorded;
                    any = true;
                }
            }
        }
        for (const ScanFactorColumn& factor : index.factors) {
            if (factor.name == parameters[i]) {
                factor_columns[i] = factor.value;
                any = true;
            }
        }
        if (parameters[i] == "fit_result.reduced_chi_square" && !index.header.empty()) {
            factor_columns[i] = index.chi;
            any = true;
        }
    }
    if (!any || !index.error.empty() || !scan_state_present(scan_results_path(project), "analysis/results.csv")) {
        return;
    }
    std::ifstream input(scan_results_path(project), std::ios::binary);
    std::string line;
    // The columns mean what the indexed header says only while the file still has that header.
    if (!std::getline(input, line) || split_scan_row(line) != index.header) {
        return;
    }
    const bool extracted = by_value && !project.sequential_fit.extract.empty() && !index.extract.empty();
    std::int64_t offset = input.tellg();
    while (offset < index.end && std::getline(input, line) && !input.eof()) {
        offset = input.tellg();
        const std::vector<std::string> cells = split_scan_row(line);
        if (cells.size() != index.header.size()) {
            continue;
        }
        const auto place = places.find(scan_row_file(index, cells));
        // A refused file's row holds the values its fit started from, not a result.
        if (place == places.end() || cells[index.chi] == "nan") {
            continue;
        }
        double x = static_cast<double>(place->second + 1);
        if (extracted) {
            const std::ptrdiff_t column = index.extract.front();
            if (column < 0 || !parse_scan_number(cells[static_cast<std::size_t>(column)], x)) {
                continue;
            }
        }
        for (std::size_t i = 0; i < parameters.size(); ++i) {
            EvolutionPoint point;
            point.x = x;
            point.dataset = place->second;
            if (factor_columns[i]) {
                point.su = std::numeric_limits<double>::quiet_NaN();
                // The same admission as the live route, after the percent conversion.
                if (parse_scan_number(cells[*factor_columns[i]], point.y)) {
                    point.y = scan_display_value(parameters[i], point.y);
                    if (std::isfinite(point.x) && std::isfinite(point.y) && std::abs(point.x) <= kScanChartLimit &&
                        std::abs(point.y) <= kScanChartLimit) {
                        visit(i, point);
                    }
                }
                continue;
            }
            if (columns[i] == nullptr || !parse_scan_number(cells[columns[i]->value], point.y)) {
                continue;
            }
            // An undefined s.u. (`nan`) keeps its point, drawn without an error bar.
            const std::string& su_cell = cells[columns[i]->uncertainty];
            const bool undefined_su = su_cell == "nan";
            if (undefined_su) {
                point.su = std::numeric_limits<double>::quiet_NaN();
            } else if (!parse_scan_number(su_cell, point.su)) {
                continue;
            }
            constexpr double kLimit = kScanChartLimit;
            const bool su_ok = undefined_su || (std::isfinite(point.su) && point.su >= 0.0 &&
                                                std::abs(point.y - point.su) <= kLimit &&
                                                std::abs(point.y + point.su) <= kLimit);
            if (std::isfinite(point.x) && std::isfinite(point.y) && su_ok && std::abs(point.x) <= kLimit &&
                std::abs(point.y) <= kLimit) {
                visit(i, point);
            }
        }
    }
}

namespace {
// The patterns a scan selects its files by: one per experiment of a series, else the scan's own.
std::vector<std::string> scan_patterns(const SequentialFitConfig& config) {
    std::vector<std::string> patterns;
    for (const auto& experiment : config.experiments) patterns.push_back(experiment->file_pattern);
    if (patterns.empty()) patterns.push_back(config.file_pattern);
    return patterns;
}

// The spelling crysta admits for a scan file's name: plain, not `.` or `..`, no folder.
bool plain_file_name(const std::string& name) {
    return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\") == std::string::npos;
}

// What a linked source names itself by in a message.
std::string link_source(const ExperimentBase& experiment) {
    return experiment.collection_id.empty() ? experiment.data_url : experiment.collection_id;
}
}  // namespace

const BraggPdExperiment* linked_scan_experiment(const Project& project) {
    for (const auto& experiment : project.experiments)
        if (experiment->data_file_count && *experiment->data_file_count > 1) return experiment.get();
    return nullptr;
}

void check_linked_scan_declaration(const Project& project) {
    for (const auto& experiment : project.experiments)
        if (!experiment->data_member.empty() && !project.sequential_fit.declared())
            throw std::invalid_argument("experiment '" + experiment->name +
                                        "' reads an HDF5 series (_data_source.member) but no "
                                        "_sequential_fit.data_dir is declared");
    const BraggPdExperiment* linked = linked_scan_experiment(project);
    if (linked == nullptr) return;
    if (!project.sequential_fit.declared())
        throw std::invalid_argument("experiment '" + linked->name +
                                    "' links a scan of several files (_data_source.file_count) but no "
                                    "_sequential_fit.data_dir is declared");
    if (!project.path.empty()) {
        std::error_code ec;
        const std::filesystem::path folder = std::filesystem::path(project.path) / project.sequential_fit.data_dir;
        if (std::filesystem::exists(folder, ec))
            throw std::invalid_argument("experiment '" + linked->name + "' links its scan's files from " +
                                        link_source(*linked) + " and the project also holds them in " +
                                        project.sequential_fit.data_dir + "; keep one");
    }
}

SequentialFitConfig scan_runtime_config(const Project& project) {
    SequentialFitConfig config = project.sequential_fit;
    const BraggPdExperiment* linked = linked_scan_experiment(project);
    if (linked == nullptr) return config;
    if (project.linked_scan_folder.empty())
        throw std::invalid_argument("the scan's data from " + link_source(*linked) + " has not been downloaded");
    config.data_dir = project.linked_scan_folder;
    return config;
}

std::string prepare_scan(Project& project, const std::function<std::vector<online::ListedFile>()>& members,
                         const online::MemberFetch& fetch,
                         const std::function<void(const std::shared_ptr<ScanDemand>&)>& listed,
                         const PreviousScanDemand& previous) {
    const BraggPdExperiment* linked = linked_scan_experiment(project);
    if (linked == nullptr) throw std::invalid_argument("the project's scan does not link a source of several files");
    check_linked_scan_declaration(project);
    const online::DataLink link = online::data_link(*linked);
    std::optional<std::string> folder = online::cached_files(link);
    // Not all here yet, in the app: the checked file list now, each file when a view or the fit needs it (the owner,
    // 2026-12-09).
    std::shared_ptr<ScanDemand> demand;
    std::shared_ptr<const void> demand_lease;
    bool adopted = false;
    if (!folder && linked_scans_on_demand()) {
        std::vector<online::ListedFile> listing = members();
        online::check_member_list(link, listing);
        if (previous.demand && !previous.demand->closed() && previous.demand->reads(link, listing)) {
            // The same checked list: its requests already out stay the only ones, within its two slots.
            demand = previous.demand;
            demand_lease = previous.hold;  // already registered
            adopted = true;
        } else {
            // Another list: what the old demand still waits for ends, and its slots with it.
            if (previous.demand) previous.demand->close_and_settle();
            online::VerifiedView view = online::demand_view(link);
            demand = std::make_shared<ScanDemand>(link, std::move(listing), fetch, view.path);
            demand_lease = std::move(view.lease);
        }
        folder = demand->folder();
    } else if (previous.demand) {
        previous.demand->close_and_settle();  // read from the cache now
    }
    if (!folder) folder = online::prepare_files(link, members(), fetch);
    // Every member is fitted by exactly one pattern: the driver then lists exactly the linked files (I13).
    std::vector<std::string> names;
    std::error_code ec;
    if (demand) {
        // Registered while the project's hold on the folder lives.
        if (!adopted)
            demand_lease = std::make_shared<std::pair<std::shared_ptr<const void>, std::shared_ptr<const void>>>(
                std::move(demand_lease), register_scan_demand(demand));
        names = demand->names();
        if (listed) listed(demand);
    } else {
        for (std::filesystem::directory_iterator it(*folder, ec), end; !ec && it != end; it.increment(ec))
            names.push_back(it->path().filename().string());
    }
    if (ec) throw std::invalid_argument("the scan's files at " + *folder + " could not be listed: " + ec.message());
    std::sort(names.begin(), names.end());
    const std::vector<std::string> patterns = scan_patterns(project.sequential_fit);
    for (const std::string& name : names) {
        auto selected = std::count_if(patterns.begin(), patterns.end(),
                                      [&](const std::string& pattern) { return crysta_glob_match(pattern, name); });
        if (selected == 0)
            selected = std::count_if(patterns.begin(), patterns.end(),
                                     [&](const std::string& pattern) { return scan_glob_match(pattern, name); });
        if (selected == 0)
            throw std::invalid_argument(name + " is one of the scan's files, but no _sequential_fit pattern selects it");
        if (selected > 1)
            throw std::invalid_argument(name + " is selected by more than one experiment's _sequential_fit pattern");
    }
    // The template experiment holds the template dataset's data once its file is here, as a copied scan's does. The
    // folder counts as ready only once that read succeeded, so a failed read is tried again next time.
    // Every reader of the scan's files (the listing, a view, the fit and crysta's own folder readers) reads a private
    // view of exactly the verified members, never the shared cache entry.
    const online::VerifiedView view = demand ? online::VerifiedView{*folder, demand_lease} : online::verified_view(link, *folder);
    const std::string before = project.linked_scan_folder;
    const std::shared_ptr<const void> held_before = project.linked_scan_folder_hold;
    const std::shared_ptr<ScanDemand> demand_before = project.linked_scan_demand;
    project.linked_scan_folder = view.path;
    project.linked_scan_folder_hold = view.lease;
    project.linked_scan_demand = demand;
    const std::string chosen = linked_template_file(project);
    try {
        if (!chosen.empty()) {
            if (demand) {
                // The checked list is the scan. The template's file is asked for by what shows or fits it, so a slow
                // or unreadable one holds up none of the other files; one already here is read now.
                if (!std::ranges::binary_search(names, chosen))
                    throw std::invalid_argument("'" + chosen + "' is not one of the linked scan's files");
                if (demand->local(chosen)) {
                    try {
                        read_linked_template(project);
                    } catch (const std::exception&) {
                        // Left without data: the app reports why when it reads the file itself.
                    }
                }
                return view.path;
            }
            read_linked_template(project);
        }
    } catch (...) {
        project.linked_scan_folder = before;
        project.linked_scan_folder_hold = held_before;
        project.linked_scan_demand = demand_before;
        throw;
    }
    return view.path;
}

std::string missing_scan_folder(const Project& project) {
    if (!project.sequential_fit.declared() || linked_scan_experiment(project) != nullptr) return {};
    std::error_code error;
    if (const BraggPdExperiment* series = hdf5_series_experiment(project); series != nullptr) {
        // Its points are in one file, its declared folder only a name. From a collection or the web it is downloaded.
        if (series->data_path.empty()) return {};
        std::string file = linked_data_file(project, series->data_path);
        // An outside file an archive recorded is found only while it is the recorded one (ADR-0069).
        try {
            (void)recorded_series_view(project);
        } catch (const std::exception&) {
            return file;
        }
        return std::filesystem::is_regular_file(file, error) ? std::string() : file;
    }
    const std::string folder = crysta::resolve_sequential_scan_dir(
        project.scan_data_root.empty() ? project.path : project.scan_data_root, project.sequential_fit.data_dir);
    return std::filesystem::exists(folder, error) ? std::string() : std::filesystem::path(folder).lexically_normal().string();
}

void check_scan_template_file(const Project& project, const std::string& file, bool folder_may_be_missing) {
    for (const auto& experiment : project.experiments) {
        if (experiment->data_member.empty()) continue;
        // An HDF5 series: the template is a point key, checked against the points when they are listed. A DanMAX
        // series names its points <file>_<index>, as plaid-xrd exports them.
        const std::size_t cut = file.find_last_of('_');
        const std::string digits = cut == std::string::npos ? file : file.substr(cut + 1);
        if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos ||
            (cut != std::string::npos && (cut == 0 || !plain_file_name(file.substr(0, cut)))))
            throw std::invalid_argument("_sequential_fit.template_file '" + file +
                                        "' is not a point key of decimal digits (or <file>_<digits> for a DanMAX "
                                        "series)");
        return;
    }
    if (linked_scan_experiment(project) != nullptr && project.linked_scan_folder.empty()) {
        // A linked scan not yet prepared: its declaration only, with no network or cache read. Membership is
        // checked once its files are prepared.
        const std::vector<std::string> patterns = scan_patterns(project.sequential_fit);
        if (!plain_file_name(file) ||
            std::none_of(patterns.begin(), patterns.end(),
                         [&](const std::string& pattern) { return scan_glob_match(pattern, file); }))
            throw std::invalid_argument("_sequential_fit.template_file '" + file +
                                        "' is not a file name the scan's pattern selects");
        return;
    }
    crysta::SequentialFitConfig config;
    fill_crysta_sequential(scan_runtime_config(project), config);
    if (scan_glob_match(config.file_pattern, file)) config.file_pattern = std::string("*");  // whatever the extension's case
    const std::string missing = missing_scan_folder(project);
    try {
        crysta::check_sequential_template_file(config, project.scan_data_root.empty() ? project.path : project.scan_data_root,
                                               file, !folder_may_be_missing || missing.empty());
    } catch (const std::exception& refusal) {
        if (missing.empty() || folder_may_be_missing) throw;
        throw std::invalid_argument(std::string(refusal.what()) + " (data not found: " + missing + ")");
    }
}

void set_scan_template_file(Project& project, const std::string& file) {
    check_scan_template_file(project, file);
    if (project.experiments.size() != 1) {
        throw std::invalid_argument("_sequential_fit.template_file: a scan has one template experiment; this project "
                                    "has " + std::to_string(project.experiments.size()));
    }
    // The data are read where the driver reads them (the scan data root of a project whose outputs go
    // elsewhere), and the template then holds measured data: no longer a range or a grid.
    const std::string directory =
        hdf5_series_experiment(project) != nullptr
            ? series_file(project).path
            : crysta::resolve_sequential_scan_dir(
                  project.scan_data_root.empty() ? project.path : project.scan_data_root,
                  scan_runtime_config(project).data_dir);
    const nexus::ServingScope pin(project.linked_series_file, project.linked_series_serving);  // its own series registration
    PdDataBase data = read_scan_dataset(directory, file, project.experiment().effective_beam_mode(),
                                        experiment_calibration(project.experiment()));
    refuse_ikeda_carpenter_grid(project.experiment(), data, file);
    project.experiment().data = std::move(data);
    project.experiment().calculation_only = false;
    project.sequential_fit.template_file = file;
}

std::string linked_template_file(const Project& project) {
    const BraggPdExperiment* linked = linked_scan_experiment(project);
    if (linked == nullptr || holds_measured_data(*linked)) return {};
    return project.experiments.size() == 1 ? project.sequential_fit.template_file : linked->data_file;
}

void read_linked_template(Project& project) {
    const std::string file = linked_template_file(project);
    if (file.empty()) return;
    if (project.experiments.size() == 1) return set_scan_template_file(project, file);
    if (!plain_file_name(file)) throw std::invalid_argument("_data_source.file_name '" + file + "' is not a file name");
    const BraggPdExperiment* linked = linked_scan_experiment(project);
    for (const auto& experiment : project.experiments) {
        if (experiment.get() != linked) continue;
        PdDataBase data = read_scan_dataset(scan_runtime_config(project).data_dir, file, experiment->effective_beam_mode(),
                                            experiment_calibration(*experiment));
        refuse_ikeda_carpenter_grid(*experiment, data, file);
        experiment->data = std::move(data);
        experiment->calculation_only = false;
    }
}

std::string scan_results_column(const std::string& unique_name) {
    const std::string category = ".instrument.";
    const std::size_t at = unique_name.find(category);
    if (at == std::string::npos) {
        return unique_name;
    }
    const std::size_t field = at + category.size();
    for (const std::string prefix : {"calib_", "setup_"}) {
        if (unique_name.compare(field, prefix.size(), prefix) == 0) {
            return unique_name.substr(0, field) + unique_name.substr(field + prefix.size());
        }
    }
    return unique_name;
}

std::string scan_target_unit(const std::string& target) {
    return target == "diffrn.ambient_temperature" ? std::string("K") : std::string();
}

namespace {

// The declared aliases and constraints cross as declared, row for row: crysta reads, checks, saves and
// applies them; edi keeps the text. The experiment sets cross with them.
// `ties` adds the generated phase ties below; a save leaves them out, as they are never written.
void fill_crysta_relations(const Project& model, crysta::Project& converted, const SetAside& aside = {},
                           bool ties = true) {
    converted.aliases.clear();
    converted.aliases.reserve(model.aliases.size());
    // ADR-0129: in a fit or calculation, a relation reading a phase's copy of a shared term whose link takes
    // no part reads the group's leader; a save keeps the alias as declared.
    const std::map<std::string, std::string> redirects =
        ties ? phase_redirects(model) : std::map<std::string, std::string>{};
    for (const auto& alias : model.aliases) {
        if (aside.aliases.contains(alias->id.value())) continue;
        const auto to = redirects.find(alias->parameter_unique_name.value());
        converted.aliases.push_back(
            {alias->id.value(), to == redirects.end() ? alias->parameter_unique_name.value() : to->second});
    }
    converted.constraints.clear();
    converted.constraints.reserve(model.constraints.size());
    for (const auto& constraint : model.constraints) {
        if (aside.constraints.contains(constraint->id.value())) continue;
        converted.constraints.push_back(
            {constraint->id.value(), constraint->expression.value(), constraint->enabled.get()});
    }
    // ADR-0087: the experiment sets cross as declared too; crysta checks and saves them.
    converted.experiment_sets.clear();
    for (const auto& set : model.experiment_sets) {
        converted.experiment_sets.push_back({set->id.value(), set->template_experiment_id.value()});
    }
    converted.experiment_set_members.clear();
    for (const auto& member : model.experiment_set_members) {
        converted.experiment_set_members.push_back({member->experiment_id.value(), member->set_id.value()});
    }
    // ADR-0134: crysta writes the file membership and each bank's dataset identity.
    require_distinct_experiment_files(model);
    std::map<std::string, const ExperimentDataset*> members;
    for (const auto& member : model.experiment_datasets) {
        members[KeyTraits<BraggPdExperiment>::canonical(member->dataset_id.value())] = member.get();
    }
    for (auto& block : converted.experiments) {
        const auto found = members.find(KeyTraits<BraggPdExperiment>::canonical(block.name.value()));
        if (found != members.end()) {
            block.experiment_file = found->second->experiment_id.value();
            block.dataset_id = found->second->shared_dataset;
        }
    }
    // ADR-0129: a shared size or strain term of an experiment's phases follows the first phase that takes
    // part, in every fit and calculation, through ties built here only and never saved.
    if (!ties) return;
    std::set<std::string> taken;
    for (const auto& alias : model.aliases) taken.insert(alias->id.value());
    for (const auto& constraint : model.constraints) taken.insert(constraint->id.value());
    std::size_t group = 0;
    for (const std::vector<std::string>& tied : phase_ties(model)) {
        const auto fresh = [&taken](const std::string& id) {
            if (taken.contains(id)) {
                throw std::invalid_argument("the phases' shared size and strain terms need the id '" + id +
                                            "', which the project's relations already use; rename that alias or "
                                            "constraint");
            }
            return id;
        };
        const std::string leader = fresh("phase_tie_" + std::to_string(group) + "_0");
        converted.aliases.push_back({leader, tied.front()});
        for (std::size_t m = 1; m < tied.size(); ++m) {
            const std::string alias = fresh("phase_tie_" + std::to_string(group) + "_" + std::to_string(m));
            converted.aliases.push_back({alias, tied[m]});
            converted.constraints.push_back({alias, std::string(alias).append(" = ").append(leader), true});
            try {
                crysta::resolve_unique_name(converted, tied[m]).set_free(false);
            } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch): a name crysta does not hold
            }
        }
        ++group;
    }
}

// ADR-0116: a joint fit's shared groups as equality ties, `<member> = <leader>`, built for this fit only and never
// saved or shown: the same relations "Same for all experiments" writes as rows (ADR-0087 point 3).
void append_shared_ties(const Project& model, crysta::Project& converted) {
    if (model.sequential_fit.declared() || model.sequential_fit.shared.empty()) {
        return;
    }
    std::map<std::string, const Parameter*> held;
    for (const NamedParameter& named : named_parameters(model)) {
        held.emplace(named.unique_name, named.parameter);
    }
    // The generated ids must not meet a user's alias or constraint id: one that would refuses the fit.
    std::set<std::string> taken;
    for (const auto& alias : model.aliases) taken.insert(alias->id.value());
    for (const auto& constraint : model.constraints) taken.insert(constraint->id.value());
    const auto fresh = [&taken](const std::string& id) {
        if (taken.contains(id)) {
            throw std::invalid_argument("the joint fit's shared groups need the id '" + id +
                                        "', which the project's relations already use; rename that alias or constraint");
        }
        return id;
    };
    std::size_t group = 0;
    for (const auto& row : model.sequential_fit.shared) {
        const std::string& leader = row->parameter_unique_name.value();
        // Shared by the phases of one experiment: its ties are made above, and no other experiment needs a copy.
        if (shared_by_phases(model, leader)) continue;
        std::string path;
        for (const auto& experiment : model.experiments) {
            const std::string prefix = experiment->name + ".";
            if (leader.rfind(prefix, 0) == 0) path = leader.substr(prefix.size());
        }
        if (path.empty()) {
            continue;
        }
        const std::string leader_alias = fresh("shared_tie_" + std::to_string(group) + "_0");
        converted.aliases.push_back({leader_alias, leader});
        std::size_t member = 1;
        for (const auto& experiment : model.experiments) {
            const std::string name = experiment->name + "." + path;
            if (name == leader) {
                continue;
            }
            // Every experiment holds the group's copy as a parameter a fit can vary (the load admits a group only
            // whole): a copy missing here is a group no longer whole, refused rather than tied in part.
            if (!held.contains(name)) {
                std::string why = "the shared parameter '";
                why += leader;
                why += "' has no free copy '";
                why += name;
                why += "'; share it again or remove it from Shared";
                throw std::invalid_argument(why);
            }
            const std::string alias = fresh("shared_tie_" + std::to_string(group) + "_" + std::to_string(member++));
            converted.aliases.push_back({alias, name});
            std::string expression = alias;
            expression += " = ";
            expression += leader_alias;
            converted.constraints.push_back({alias, std::move(expression), true});
            // The member follows the leader in this fit; its own free flag (the group's) stays in edi's model.
            try {
                crysta::resolve_unique_name(converted, name).set_free(false);
            } catch (const std::invalid_argument&) {
            }
        }
        ++group;
    }
}

// crysta's coded problems as edi's DomainValidationError, each code kept (ADR-0024).
DomainValidationError coded_refusal(const std::vector<crysta::RelationProblem>& problems) {
    std::vector<Diagnostic> diagnostics;
    diagnostics.reserve(problems.size());
    for (const crysta::RelationProblem& problem : problems) {
        diagnostics.push_back({problem.code, Severity::Error, "analysis", problem.message, {}, "crysta"});
    }
    return DomainValidationError(std::move(diagnostics));
}

// A refusal from crysta that carries codes is raised again as coded_refusal; the caller rethrows
// any other exception unchanged.
void raise_coded(const std::exception& error) {
    const std::vector<crysta::RelationProblem> problems = crysta::problems_of(error);
    if (!problems.empty()) {
        throw coded_refusal(problems);
    }
}

#if __has_include("crysta/report_settings.hpp")  // drop the guard when the pin moves
// ADR-0036 §7: the report's settings, its saved-report rows and the two Analysis view items, as crysta writes them.
void copy_report_settings(const Project& model, crysta::Project& cproject) {
    cproject.report_html = model.report_html;
    cproject.report_pdf = model.report_pdf;
    cproject.report_cif = model.report_cif;
    cproject.report_html_offline = model.report_html_offline;
    cproject.report_excluded = model.report_excluded;
    cproject.report_files.clear();
    for (const auto& file : model.report_files) {
        crysta::ReportFile row;
        row.name = file->name.value();
        row.format = file->format.value();
        row.saved = file->saved.value();
        row.project_last_modified = file->project_last_modified.value();
        row.digest = file->digest.value();
        cproject.report_files.push_back(row);
    }
    cproject.correlation_threshold = model.correlation_threshold;
    cproject.refine_ls_threshold_sigma = model.refine_ls_threshold_sigma;
    cproject.pattern_x_axis = model.pattern_x_axis;
    cproject.evolution_error_bars = model.evolution_error_bars;
    cproject.evolution_range = model.evolution_range;
}
#endif

}  // namespace

void check_report_setting(const std::string& tag, const std::string& value) {
    const std::string_view name(tag);
    if (name.starts_with("_report.")) {
        Project scratch;
        detail::read_report_item(name.substr(std::string_view("_report.").size()), value, scratch);
    } else if (name == "_correlation_chart.threshold") {
        (void)detail::read_correlation_threshold(value);
    } else if (name == "_pattern_chart.x_axis") {
        (void)detail::read_pattern_x_axis(value);
    } else if (name == "_evolution_chart.error_bars") {
        (void)detail::read_evolution_error_bars(value);
    } else if (name == "_evolution_chart.range") {
        (void)detail::read_evolution_range(value);
    } else {
        throw std::invalid_argument(tag + " is not a report setting");
    }
}

bool save_report_settings(const Project& model, const std::string& directory) {
#if __has_include("crysta/report_settings.hpp")  // drop the guard when the pin moves
    // Only the report's settings cross: a project of nothing else carries them to crysta's writer.
    const crysta::Project carrier(std::vector<crysta::Structure>{}, std::vector<crysta::BraggPdExperiment>{},
                                  [&model](crysta::Project& project) { copy_report_settings(model, project); });
    return crysta::write_report_settings(carrier, directory);
#else
    (void)model;
    (void)directory;
    throw std::invalid_argument("saving the report settings needs a newer crysta");
#endif
}

std::string report_settings_text(const Project& model) {
#if __has_include("crysta/report_settings.hpp")  // drop the guard when the pin moves
    const crysta::Project carrier(std::vector<crysta::Structure>{}, std::vector<crysta::BraggPdExperiment>{},
                                  [&model](crysta::Project& project) {
                                      copy_report_settings(model, project);
                                      // The defaults effective_report_options takes for a setting left unstated.
                                      project.report_html = std::optional<bool>(model.report_html.value_or(true));
                                      project.report_pdf = std::optional<bool>(model.report_pdf.value_or(false));
                                      project.report_cif = std::optional<bool>(model.report_cif.value_or(false));
                                      project.report_html_offline =
                                          std::optional<bool>(model.report_html_offline.value_or(false));
                                      project.report_excluded =
                                          std::optional<std::string>(model.report_excluded.value_or("data"));
                                  });
    return crysta::report_settings_text(carrier);
#else
    (void)model;
    throw std::invalid_argument("showing the report settings needs a newer crysta");
#endif
}

namespace {

// The engine project a save writes, handed to `use`. Edi does not write — it asks crysta to. Build
// the full engine project from the model through the one conversion choke point (completed cell,
// start-carrying parameters), fill the persistence-only fields the calculation conversion never
// needed, and stamp the loader-grade identity with crysta's own exported stamp. crysta::Project
// cannot move, so it is lent rather than returned. `settle` makes a last change before the calculation, which a
// later one would make stale.
void with_saved_project(const Project& model, const std::function<void(crysta::Project&)>& use,
                        const std::string* source = nullptr,
                        const std::function<void(crysta::Project&)>& settle = {}) {
    BuiltExperiments built_experiments;
    built_experiments.reserve(model.experiments.size());
    for (const auto& e_item : model.experiments) {
        const ExperimentBase& e = *e_item;
        crysta::BraggPdExperiment& built = build_on_heap(built_experiments, e);
        built.calculation_only = e.calculation_only;
        built.fit_n_data_points = e.fit_n_data_points;  // The bank's share of the last fit
        built.fit_prof_r_factor = e.fit_prof_r_factor;
        built.fit_prof_wr_factor = e.fit_prof_wr_factor;
        built.fit_prof_wr_expected = e.fit_prof_wr_expected;
        built.fit_prof_cr_factor = e.fit_prof_cr_factor;
        built.fit_prof_cwr_factor = e.fit_prof_cwr_factor;
        built.fit_chi_square = e.fit_chi_square;
        // Each phase's share; the links crossed in order (convert_experiment).
        for (std::size_t index = 0; index < built.linked_structures.size() && index < e.linked_structures.size();
             ++index) {
            built.linked_structures[index].fit_bragg_r_factor = e.linked_structures[index]->fit_bragg_r_factor;
            built.linked_structures[index].fit_f_r_factor = e.linked_structures[index]->fit_f_r_factor;
            built.linked_structures[index].fit_magnetic_r_factor = e.linked_structures[index]->fit_magnetic_r_factor;
        }
        // Every token of the experiment — the absorption family, the experiment-type axes and the
        // scattering-source selectors — has already crossed, through crysta's converter, in the
        // one conversion both paths share (apply_post_build_fields). The delegated save used to
        // repeat some of them and was the only path to cross two.
        if (const std::optional<PdDataBase>& measured = e.data; measured.has_value()) {
            // The measured columns only: crysta writes computed columns from its own current
            // units (ADR-0073 §6), and a project built for a save has none, so the file keeps
            // today's bytes.
            const PdDataBase& pattern = *measured;
            built.data = crysta::PdDataBase(pattern.axis(), pattern.intensity_meas.get(),
                                            pattern.intensity_meas_su.get());
        }
        // The persisted ABSCOR1 follows the FAMILY, not key presence — a typed family's
        // parameters exist iff the type says so. Under "cylinder" the loader has already
        // canonicalised the coefficient (a missing key defaulted to 0), so it crosses as an
        // ordinary value; under "none" there is nothing to persist.
        if (crysta::absorption_form_of(built.kind, built.absorption_type.get()) ==
            crysta::AbsorptionForm::None) {
            built.absorption.clear();
        }
    }
    crysta::Project cproject(to_crysta_structures(model), experiment_list(built_experiments));
    cproject.fitting_mode =
        crysta::model_token_from_file(crysta::TokenField::FittingMode,
                                      crysta::BeamModeEnum::TimeOfFlight, model.fitting_mode);
    cproject.minimizer_max_iterations = model.minimizer_max_iterations;
    // The declared descent and chi-square tolerance round-trip the same way.
    cproject.minimizer_descent = current_descent_id(model.descent);
    cproject.minimizer_chi_square_tolerance = model.minimizer_chi_square_tolerance;
    cproject.minimizer_stop_rules = model.minimizer_stop_rules;
    cproject.minimizer_shift_tolerance = model.minimizer_shift_tolerance;
    cproject.minimizer_moments_near_zero = model.minimizer_moments_near_zero;
    cproject.minimizer_type = model.minimizer_type;
    // The last fit's result rides the save (crysta writes `_fit_result` iff one is held).
    {
        const FitResultRecord& from = model.fit_result;
        crysta::FitResultRecord& to = cproject.fit_result;
        to.result_kind = from.result_kind;
        to.success = from.success;
        to.message = from.message;
        to.iterations = from.iterations;
        to.fitting_time = from.fitting_time;
        to.reduced_chi_square = from.reduced_chi_square;
        to.objective_name = from.objective_name;
        to.objective_value = from.objective_value;
        to.n_data_points = from.n_data_points;
        to.n_parameters = from.n_parameters;
        to.n_free_parameters = from.n_free_parameters;
        to.degrees_of_freedom = from.degrees_of_freedom;
        to.covariance_available = from.covariance_available;
        to.exit_reason = from.exit_reason;
        to.prof_wr_factor = from.prof_wr_factor;
        to.prof_r_factor = from.prof_r_factor;
        to.prof_wr_expected = from.prof_wr_expected;
        to.prof_cr_factor = from.prof_cr_factor;
        to.prof_cwr_factor = from.prof_cwr_factor;
        to.profile_function = from.profile_function;
        to.background_function = from.background_function;
        to.descent = from.descent;
        to.stopping_rule = from.stopping_rule;
        to.stopping_value = from.stopping_value;
        to.last_shift_su = from.last_shift_su;
        // A scan's per-file pairs are held with no result, so they cross whether or not one is held.
        std::vector<crysta::FitParameterCorrelation> rows;
        rows.reserve(from.correlations.size());
        for (const auto& row : from.correlations) {
            crysta::FitParameterCorrelation& copy = rows.emplace_back();
            copy.id = row->id.value();
            copy.source_kind = row->source_kind.value();
            copy.parameter_unique_name_i = row->parameter_unique_name_i.value();
            copy.parameter_unique_name_j = row->parameter_unique_name_j.value();
            copy.correlation = row->correlation.get();
            copy.file_path = row->file_path.value();
        }
        to.correlations.assign(rows);
    }
    // The declared scan block round-trips through the delegated save exactly as the fitting
    // mode does — a save that dropped it would turn a sequential project into a single one on
    // the next load.
    fill_crysta_sequential(model.sequential_fit, cproject.sequential_fit);
    fill_crysta_relations(model, cproject, {}, false);
    // Review-1 F5/F1: the engine project must know WHERE this model came from. crysta's save
    // carries a scan's data directory and results.csv from the project's own directory and proves
    // the declared data_dir stays inside it; with an empty path it can do neither, so an edi save
    // silently dropped the scan inputs and the results, and the containment rule never ran on the
    // edi save path at all.
    // A project opened from an archive has no directory of its own: its files are carried from the folder it was
    // unpacked into (edi ADR-0052), its reports among them.
    cproject.path = model.path.empty() ? model.scan_data_root : model.path;
    // Scan data read in place (a temporary copy of a read-only project) are carried into the saved one.
    cproject.scan_data_root = model.scan_data_root;
    const auto& saved = model.link()->saved_scan_names;
    cproject.set_saved_scan_names(saved ? saved->native : nullptr);
    // A save that carries its files from another folder (a scratch save writing texts) carries no scan data.
    if (source != nullptr) {
        cproject.path = *source;
        cproject.scan_data_root = std::string();
    }
    // The project identity rides the delegated save. Copy the persisted metadata fields
    // across (the two ProjectMetadata mirrors are distinct C++ types; `path` is engine
    // bookkeeping the record never carries) and ENGAGE persistence — crysta's writer then merges
    // the `_metadata.*` block into a carried project.edi, or creates the record when none
    // exists. Safe to engage from here and only here: edi's loader restores the record's fields,
    // so this save writes back what a load carried in; crysta-native saves stay disengaged and
    // byte-identical.
    cproject.metadata.name = model.metadata.name;
    cproject.metadata.title = model.metadata.title;
    cproject.metadata.description = model.metadata.description;
#if __has_include("crysta/su_format.hpp")  // crysta's SDK; drop the guard when the pin moves
    cproject.metadata.authors = model.metadata.authors;
#endif
    cproject.metadata.created = model.metadata.created;
    cproject.metadata.last_modified = model.metadata.last_modified;
    cproject.metadata.timestamp = model.metadata.timestamp;
    cproject.persist_metadata = true;
#if __has_include("crysta/su_format.hpp")  // drop the guard when the pin moves
    // The delegated writer spells every value with an s.u. by the project's rule.
    cproject.su_rule = model.su_rule;
    cproject.structure_view = model.structure_view.get();
#endif
#if __has_include("crysta/report_settings.hpp")  // drop the guard when the pin moves
    // And writes the report's settings and saved-report rows, and the two Analysis view items.
    copy_report_settings(model, cproject);
#endif
    // Review-9 F1: ONE persisted snapshot row per basic. In memory every free tied axis may
    // carry its own prior state (lossless undo), but the persisted _fit_parameter loop keeps
    // only the designated axis's row — the representative when free, else the first free
    // axis — the same rule capture and landing use in both products.
    for (crysta::Structure& cstructure : cproject.structures) {
        const crysta::PositionalConstraints constraints = cstructure.positional_constraints();
        const auto& positions = constraints.sites();
        for (std::size_t i = 0; i < cstructure.atom_sites.size(); ++i) {
            const crysta::SpecialPosition& position = positions[i].second;
            crysta::AtomSite& site = cstructure.atom_sites[i];
            bool seen[3] = {false, false, false};
            int designated[3] = {-1, -1, -1};
            for (std::size_t axis = 0; axis < 3; ++axis) {
                if (!position.axis_is_basic(axis)) {
                    continue;
                }
                const std::size_t local = position.axis_basic_index(axis);
                const bool is_representative = !seen[local];
                seen[local] = true;
                if (site.fract[axis].free() &&
                    (is_representative || designated[local] < 0)) {
                    designated[local] = static_cast<int>(axis);
                }
            }
            for (std::size_t axis = 0; axis < 3; ++axis) {
                if (!position.axis_is_basic(axis)) {
                    continue;
                }
                if (designated[position.axis_basic_index(axis)] != static_cast<int>(axis)) {
                    // One ROW per basic: rows key on start_value. A companion's esd-only
                    // snapshot stays — it is the start_tied payload once the linked writer
                    // carries the column; main's two-column writer simply ignores it.
                    crysta::Parameter& companion = site.fract[axis];
                    companion.set_fit_start(std::nullopt, companion.start_uncertainty());
                }
            }
        }
    }
    crysta::stamp_canonical_identity(cproject);
    if (settle) settle(cproject);
    // Crysta writes the computed columns of a project whose calculation is current. When edi holds a
    // calculation, the engine project calculates last, after every write above, so the file carries
    // the columns a current calculation gives, exactly as crysta's own save does. A project edi never
    // calculated keeps today's bytes (schema 3), and a refused calculation saves it uncomputed. Each
    // bank's file carries a calculation exactly when its live categories do. The engine calculates
    // every bank together, so when any bank is current the engine project is recalculated, and each
    // bank edi reads as stale is then marked stale in it by an equal-value write to one of its inputs
    // (any input write stales the unit); crysta's writer leaves that bank's computed loops out.
    std::vector<bool> current;
    current.reserve(model.experiments.size());
    for (const auto& item : model.experiments) {
        // A powder bank's calculation is in its data, a single crystal's in its reflections.
        const bool calculated = (item->data.has_value() && !item->data->intensity_calc.empty()) ||
                                (item->reflections.has_value() && !item->reflections->intensity_calc.empty());
        current.push_back(calculated && item->computed_current());
    }
    if (std::find(current.begin(), current.end(), true) != current.end()) {
        // A save writes edi's points: the engine calculates with due estimates deferred, so a bank whose estimate is
        // due calculates with its own points, and its columns are written when edi's calculation of it is current; it
        // stays due, and the next calculation estimates it (ADR-0040).
        try {
            crysta::calculate_project(cproject, crysta::DueEstimates::Defer);
        } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch) — saved uncomputed
        }
        for (std::size_t index = 0; index < current.size(); ++index) {
            if (!current[index]) {
                for (crysta::LinkedStructure& link : cproject.experiments[index].linked_structures) {
                    link.scale.set_value(link.scale.value());
                }
            }
        }
    }
    // The structure file carries the computed structure categories exactly when edi's are
    // current. The engine structure calculates them here (the bank calculation above already
    // did, when it ran), or — when edi's are not current — an equal-value write to one of their
    // inputs stales any the engine holds, and crysta's writer leaves them out.
    for (std::size_t index = 0; index < model.structures.size(); ++index) {
        crysta::Structure& cstructure = cproject.structures.at(index);
        if (model.structures[index]->geometry_current()) {
            if (crysta::geometry_state(cstructure) != crysta::ComputedState::Current) {
                try {
                    crysta::calculate_structure(cstructure);
                } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch) — uncomputed
                }
            }
        } else {
            crysta::Geom& geom = cstructure.geom;
            geom.bond_distance_inc = std::optional<double>(geom.bond_distance_inc.get());
        }
    }
    use(cproject);
}

}  // namespace

void refresh_agreement_records(Project& project) {
    if (!project.fit_result.held()) {
        return;
    }
    with_saved_project(project, [&project](crysta::Project& engine) {
        try {
            crysta::calculate_project(engine, crysta::DueEstimates::Defer);
        } catch (const std::invalid_argument&) {
            return;  // nothing calculated: the records stay as they are
        }
        crysta::refresh_agreement_records(engine);
        for (const auto& item : project.experiments) {
            for (const crysta::BraggPdExperiment& bank : engine.experiments) {
                if (bank.name.value() != item->name.value()) {
                    continue;
                }
                item->fit_n_data_points = bank.fit_n_data_points.get();
                item->fit_prof_r_factor = bank.fit_prof_r_factor.get();
                item->fit_prof_wr_factor = bank.fit_prof_wr_factor.get();
                item->fit_prof_wr_expected = bank.fit_prof_wr_expected.get();
                item->fit_prof_cr_factor = bank.fit_prof_cr_factor.get();
                item->fit_prof_cwr_factor = bank.fit_prof_cwr_factor.get();
                item->fit_chi_square = bank.fit_chi_square.get();
                auto link = item->linked_structures.begin();
                for (const crysta::LinkedStructure& phase : bank.linked_structures) {
                    if (link == item->linked_structures.end()) {
                        break;
                    }
                    (*link)->fit_bragg_r_factor = phase.fit_bragg_r_factor.get();
                    (*link)->fit_f_r_factor = phase.fit_f_r_factor.get();
                    (*link)->fit_magnetic_r_factor = phase.fit_magnetic_r_factor.get();
                    ++link;
                }
            }
        }
        FitResultRecord& result = project.fit_result;
        const crysta::FitResultRecord& fitted = engine.fit_result;
        result.prof_wr_factor = fitted.prof_wr_factor.get();
        result.prof_r_factor = fitted.prof_r_factor.get();
        result.prof_wr_expected = fitted.prof_wr_expected.get();
        result.prof_cr_factor = fitted.prof_cr_factor.get();
        result.prof_cwr_factor = fitted.prof_cwr_factor.get();
        result.reduced_chi_square = fitted.reduced_chi_square.get();
        result.objective_value = fitted.objective_value.get();
        result.n_data_points = fitted.n_data_points.get();
        result.degrees_of_freedom = fitted.degrees_of_freedom.get();
    });
}

void remember_saved_scan_names(Project& model) {
    if (crysta::has_legacy_saved_result_names(model.path)) {
        with_saved_project(model, [&model](const crysta::Project& project) {
            auto names = crysta::load_saved_scan_names(project);
            model.link()->saved_scan_names = names ? std::make_shared<SavedScanNames>(SavedScanNames{std::move(names)})
                                                  : nullptr;
        });
    }
}

void replace_project_files(const std::string& root, const std::vector<std::pair<std::string, std::string>>& files,
                           const std::vector<std::string>& based_on,
                           const std::function<std::string(std::size_t, const std::string&)>& rebase,
                           const std::function<void()>& check) {
    crysta::output::replace_files(root, files, based_on, rebase, check);
}

std::shared_ptr<void> lock_project(const std::string& root) {
    return std::make_shared<crysta::output::ProjectLock>(std::filesystem::path(root));
}

std::shared_ptr<void> lock_projects(const std::vector<std::string>& roots) {
    std::vector<std::string> keys;
    std::vector<std::filesystem::path> ordered;
    for (const std::string& root : roots) {
        if (root.empty()) continue;
        const std::string key = crysta::output::ProjectLock::key(root);
        if (std::find(keys.begin(), keys.end(), key) != keys.end()) continue;
        keys.push_back(key);
        ordered.emplace_back(root);
    }
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        return crysta::output::ProjectLock::key(a) < crysta::output::ProjectLock::key(b);
    });
    auto held = std::make_shared<std::vector<std::unique_ptr<crysta::output::ProjectLock>>>();
    held->reserve(ordered.size());
    for (const auto& root : ordered) held->push_back(std::make_unique<crysta::output::ProjectLock>(root));
    return held;
}

void publish_folder(const std::string& staged, const std::string& root,
                    const std::function<void(const std::string&)>& check_previous) {
    crysta::output::FolderSwap swap{std::filesystem::path(root)};
    swap.adopt(std::filesystem::path(staged));
    swap.publish([&check_previous](const std::filesystem::path& previous) {
        if (check_previous) check_previous(previous.string());
    });
}

void change_project_files(const std::string& root, const std::vector<std::pair<std::string, std::string>>& files,
                          const std::vector<std::string>& removed) {
    crysta::output::change_files(root, files, removed);
}

std::shared_ptr<void> set_project_aside(const std::string& root) {
    auto swap = std::make_shared<crysta::output::FolderSwap>(std::filesystem::path(root));
    swap->set_aside();
    return swap;
}

void finish_project_aside(const std::shared_ptr<void>& aside) {
    if (aside) static_cast<crysta::output::FolderSwap*>(aside.get())->finish();
}

void recover_project_writes(const std::string& root) {
    crysta::output::recover_project_writes(std::filesystem::path(root));
}

bool stopped_save_beside(const std::string& path) {
    std::filesystem::path folder = std::filesystem::absolute(std::filesystem::path(path)).lexically_normal();
    if (folder.filename().empty()) folder = folder.parent_path();
    // The holders crysta's folder swap makes, the earlier project in `previous`.
    const std::string prefix = "." + folder.filename().string() + ".crysta-save-";
    std::error_code error;
    for (std::filesystem::directory_iterator at(folder.parent_path(), error), end; !error && at != end; at.increment(error)) {
        std::error_code ignored;
        if (at->path().filename().string().starts_with(prefix) && std::filesystem::is_directory(at->path() / "previous", ignored))
            return true;
    }
    return false;
}

void settle_project(const std::string& root) {
    const std::filesystem::path folder(root);
    const crysta::output::ProjectLock lock{folder};
    crysta::output::recover_project_writes(folder);
    std::error_code error;
    if (std::filesystem::is_directory(folder / "analysis", error)) crysta::recover_publication(folder / "analysis");
}

bool write_staged_scan_file(const Project& model, const std::filesystem::path& path,
                            const std::string& text, SavedScanFile kind) {
    const auto& saved = model.link()->saved_scan_names;
    if (saved && kind != SavedScanFile::Other) {
        return crysta::output::write_temporary_file(
            path, crysta::canonical_saved_scan_csv(*saved->native, kind == SavedScanFile::BankResults, text));
    }
    return crysta::output::write_temporary_file(path, text);
}

std::string scan_file_text(const Project& model, const std::string& text, SavedScanFile kind) {
    const auto& saved = model.link()->saved_scan_names;
    if (saved && kind != SavedScanFile::Other) {
        return crysta::canonical_saved_scan_csv(*saved->native, kind == SavedScanFile::BankResults, text);
    }
    return text;
}

void save_project_via_crysta(const Project& model, const std::string& directory, const std::string* source,
                             std::vector<std::string>* migrated_results) {
    // crysta::save_project does the write: staging, atomic publish and fail-closed validation are its own.
    with_saved_project(
        model,
        [&directory, migrated_results](crysta::Project& project) {
            try {
                if (migrated_results != nullptr) {
                    crysta::save_project(project, directory, *migrated_results);
                } else {
                    crysta::save_project(project, directory);
                }
            } catch (const std::exception& error) {
                raise_coded(error);
                throw;
            }
        },
        source,
        [](crysta::Project& project) {
            // A magnetic structure writes no `_space_group`: its magnetic space group stands in its place (edi
            // ADR-0078). Its symmetry was settled before, so only the written file changes.
            // Only a structure whose BNS number names its family drops the declaration: without one the declared
            // group is the only identity a reload could find again, so it stays written.
            for (std::size_t at = 0; at < project.structures.size(); ++at) {
                crysta::Structure& structure = project.structures[at];
                if (!structure.magnetic_operations->empty() && !structure.magnetic_group->number_bns.empty()) {
                    structure.space_group.modify([](crysta::SpaceGroup& group) { group.declared = false; });
                }
            }
        });
}

namespace online {
std::string sha256_hex(std::string_view bytes) {
    return crysta::sha256_hex(bytes);
}
}  // namespace online

std::string scan_template_identity(const Project& model) {
    std::string identity;
    with_saved_project(model, [&identity](const crysta::Project& project) {
        identity = crysta::scan_template_identity(project);
    });
    return identity;
}

std::optional<std::string> replace_scan_run_template(std::string_view record, std::string_view before,
                                                     std::string_view after) {
    return crysta::replace_scan_run_template(record, before, after);
}

std::string saved_scan_template_identity(const Project& model) {
    const auto& root = model.path.empty() ? model.scan_data_root : model.path;
    return root.empty() ? std::string() : crysta::saved_scan_template_identity(root);
}

SaveSpelling save_spelling(const Project& model) {
    SaveSpelling out;
#if __has_include("crysta/dictionary_items.hpp")  // drop the guard when the pin moves
    // A project a save would refuse keeps the rule's spelling: there is nothing written to match.
    try {
        with_saved_project(model, [&out](crysta::Project& project) {
            const crysta::SaveSpelling spelling = crysta::save_spelling(project);
            out.all_exact = spelling.all_exact;
            out.exact_cells.assign(spelling.exact_cells.begin(), spelling.exact_cells.end());
        });
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the rule's spelling stands
    }
#else
    static_cast<void>(model);
#endif
    return out;
}

SaveSpelling input_spelling(const Project& model) {
    // A copy has no current computed-source claim. The engine validates input spelling without
    // recalculating patterns just to paint fields (ADR-0094, feedback 93).
    const Project inputs(model);  // NOLINT(performance-unnecessary-copy-initialization): the copy drops the claim
    return save_spelling(inputs);
}

std::string cif_report_text(const Project& model) {
#if __has_include("crysta/cif_report.hpp")  // drop the guard when the pin moves
    std::string text;
    with_saved_project(model, [&text](crysta::Project& project) { text = crysta::cif_report(project); });
    return text;
#else
    (void)model;
    throw std::invalid_argument("the CIF report needs a newer crysta");
#endif
}

std::string cif_structure_text(const Project& model, std::size_t index) {
    Project bare;
    bare.metadata = model.metadata;
    bare.structures.clear();
    bare.structures.push_back(std::make_shared<Structure>(*model.structures[index]));
    bare.experiments.clear();
    return cif_report_text(bare);
}

namespace detail {

// crysta's one token decoder and its kept `_iso_` declarations, for the loader (identity_bridge.hpp).
FixedPeakProfile parse_fixed_peak_profile(std::string_view token) {
    return crysta::parse_fixed_peak_profile(token);
}

std::string format_fixed_peak_profile(const FixedPeakProfile& profile) {
    return crysta::format_fixed_peak_profile(profile);
}

bool is_kept_marker(const std::string& lexeme) {
    const crysta::KeptTokenKind kind = crysta::kept_token_value(lexeme).kind;
    return kind == crysta::KeptTokenKind::Unknown || kind == crysta::KeptTokenKind::Inapplicable;
}

std::vector<crysta::KeptDeclaration> kept_iso_declarations_of(const std::string& text) {
    auto kept = crysta::kept_iso_declarations_of(text);
    (void)crysta::suspended_mode_references(kept);
    return kept;
}

// ADR-0016: crysta's identity table and representable-id domain, for the
// loader (identity_bridge.hpp) — one decision for both products.
const char* identity_category(const std::string& tag) {
    for (const crysta::IdentityColumn& column : crysta::identity_columns()) {
        if (tag == column.tag) {
            return column.category;
        }
    }
    return nullptr;
}

void require_representable_id(const std::string& value, const std::string& category,
                              const std::string& where) {
    crysta::require_representable_id(value, category, where);
}

std::vector<std::string> constraint_names(const std::string& expression) {
    const crysta::ConstraintStatement statement = crysta::parse_constraint(expression);
    std::vector<std::string> out{statement.lhs};
    out.insert(out.end(), statement.rhs.references().begin(), statement.rhs.references().end());
    return out;
}

// The engine's own physical domains (crysta/cell_metric.hpp), for the loader.
std::string cell_domain_message(double a, double b, double c, double alpha_deg, double beta_deg,
                                double gamma_deg) {
    return crysta::cell_domain_message(a, b, c, alpha_deg, beta_deg, gamma_deg);
}

std::string wavelength_domain_message(double wavelength) {
    return crysta::wavelength_domain_message(wavelength);
}

namespace {
std::vector<crysta::TofSpecialRow> tof_special_rows(const std::vector<TofSpecialTerms>& specials) {
    std::vector<crysta::TofSpecialRow> rows;
    rows.reserve(specials.size());
    for (const TofSpecialTerms& row : specials) rows.push_back({row.sigma_0, row.gamma_0, row.offset, row.name});
    return rows;
}
}  // namespace

std::string tof_calibration_load_message(double zero, double dtt1, double dtt2, bool grid_known, double tof_min,
                                         double tof_max, const std::vector<TofSpecialTerms>& specials) {
    return crysta::tof_calibration_load_message(zero, dtt1, dtt2, grid_known, tof_min, tof_max,
                                                tof_special_rows(specials));
}

std::string ikeda_carpenter_load_message(const std::array<double, 14>& peak, double twotheta_bank, double zero,
                                         double dtt1, double dtt2, bool grid_known, double tof_min, double tof_max,
                                         const std::vector<TofSpecialTerms>& specials) {
    return crysta::ikeda_carpenter_load_message(peak, twotheta_bank, zero, dtt1, dtt2, grid_known, tof_min, tof_max,
                                                tof_special_rows(specials));
}

// The names are crysta's dictionary's; against an SDK without them every name is current.
std::string current_edi_name(const std::string& tag, bool every_name) {
#if __has_include("crysta/dictionary_items.hpp")  // drop the guard when the pin moves
    return crysta::current_edi_name(tag, every_name);
#else
    static_cast<void>(every_name);
    return tag;
#endif
}

bool is_numeric_dictionary_name(const std::string& tag) {
    const auto* item = crysta::find_dictionary_item_by_edi_name(crysta::current_edi_name(tag, true));
    return item != nullptr && (item->dtype == "float" || item->dtype == "int");
}

bool is_single_row_dictionary_name(const std::string& tag) {
    const auto* item = crysta::find_dictionary_item_by_edi_name(crysta::current_edi_name(tag, true));
    const auto* category = item == nullptr ? nullptr : crysta::find_dictionary_category(item->category);
    return category != nullptr && !category->loop;
}

bool is_instrument_dictionary_tag(std::string_view tag) {
    const auto* item = tag.size() > 1 && tag.front() == '_' ? crysta::find_dictionary_item(tag.substr(1)) : nullptr;
    return item != nullptr && item->role == "instrument";
}

std::optional<double> fullprof_number(std::string_view token) { return crysta::fullprof_number(token); }
std::optional<int> fullprof_integer(std::string_view token) { return crysta::fullprof_integer(token); }

const char* resolution_table_problem(const ExperimentBase& experiment) {
    const bool tof = experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    const bool table = experiment.peak.resolution_kind == "table";
    const bool crossover = tof && experiment.instrument.calib_d_to_tof_law == "crossover";
    return crysta::detail::resolution_table_problem(
        tof, table, crossover, experiment.peak_table, [](const auto& row) -> const PeakTableRow& { return *row; });
}

std::vector<double> cwl_pseudo_voigt_fcj_peak(const std::vector<double>& two_theta, double centre,
                                            double fwhm, double eta, double s_over_l, double d_over_l) {
    return crysta::cwl_pseudo_voigt_fcj_peak(two_theta, centre, fwhm, eta, s_over_l, d_over_l);
}

std::string structure_view_refusal(const std::string& item, const std::string& value) {
    return crysta::structure_view_refusal(item, value);
}

void check_propagation_vector(const std::string& text, const std::string& id) {
    (void)crysta::read_propagation_vector(text, id);
}

bool is_structure_view_item(const std::string& item) {
    return std::ranges::find(crysta::StructureViewCategory::items, item) != crysta::StructureViewCategory::items.end();
}

int experiment_schema_version(std::string_view token) { return crysta::experiment_schema_version(token); }

int current_experiment_schema_version() { return crysta::current_experiment_schema; }

bool has_legacy_experiment_widths(std::string_view version) {
    return experiment_schema_version(version) < 5;
}

ProjectItemSpelling project_item_spelling(const std::string& tag, int version, bool every_name) {
    const std::string_view moved = crysta::project_item_name(tag, version);
    if (moved != tag) return {std::string(moved), false};
    const bool retired = version != 0 && crysta::project_item_is_retired(tag);
    return {retired ? tag : current_edi_name(tag, every_name), retired};
}

std::string project_item_value(std::string_view tag, std::string_view value, int version) {
    return std::string(crysta::project_value(tag, value, version));
}

std::vector<std::pair<std::string, std::string>> legacy_isotropic_terms(int version) {
    return crysta::legacy_isotropic_terms(version);
}

std::string microstructure_term_name(const std::string& experiment, const std::string& entry, const std::string& term) {
    return crysta::microstructure_term_name(experiment, entry, term);
}

// The link an older experiment's terms move to: the first enabled one, as the older fit moved only the phases taking
// part, else the first.
const LinkedStructure& legacy_width_owner(const ExperimentBase& experiment) {
    std::vector<bool> enabled;
    for (const auto& link : experiment.linked_structures) enabled.push_back(link->enabled.get());
    return *experiment.linked_structures[crysta::legacy_lead_link(enabled)];
}

std::array<std::pair<std::string, std::string>, 2> legacy_tch_terms() {
    std::array<std::pair<std::string, std::string>, 2> out;
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = {crysta::kLegacyTchTerms[i].first, crysta::kIsotropicBroadening[crysta::kLegacyTchTerms[i].second]};
    }
    return out;
}

bool moves_legacy_tch_widths(std::string_view stated_width_model) {
    return crysta::microstructure::moves_legacy_tch_widths(stated_width_model);
}

std::optional<std::string> legacy_isotropic_conflict(const std::function<bool(const std::string&)>& in_loop) {
    return crysta::legacy_isotropic_conflict(in_loop);
}

void group_legacy_isotropic(Project& project, const LegacyWidthTerms& legacy) {
    for (const auto& experiment : project.experiments) {
        const auto moved = legacy.find(experiment->name.value());
        if (moved == legacy.end() || experiment->linked_structures.size() < 2) {
            continue;
        }
        const LinkedStructure& lead = legacy_width_owner(*experiment);
        crysta::LegacyIsotropicGroup group;
        group.experiment = datablock_key(experiment->name.value(), "experiment");
        group.follower_only_jvd = &lead != experiment->linked_structures.front().get() &&
                                  experiment->peak.type == "tof_jorgensen_von_dreele";
        // The lead phase first: its copies carry the older names, the others follow it.
        group.entries.push_back(datablock_key(lead.structure_id.value(), "structure"));
        for (const auto& link : experiment->linked_structures) {
            if (link.get() != &lead) group.entries.push_back(datablock_key(link->structure_id.value(), "structure"));
        }
        std::array<std::string, 4> old_names;
        for (std::size_t t = 0; t < kIsotropicTerms.size(); ++t) {
            for (const auto& [old_name, term] : moved->second) {
                if (term == crysta::kIsotropicBroadening[t]) {
                    group.moved[t] = true;
                    old_names[t] = old_name;
                }
            }
            for (const auto& row : experiment->sample_broadening) {
                const Parameter& copy = (*row).*kIsotropicTerms[t];
                group.in_use[t] = group.in_use[t] || in_use(copy);
                group.lead_free[t] =
                    group.lead_free[t] ||
                    (datablock_key(row->structure_id.value(), "structure") == group.entries.front() && copy.free.get());
            }
        }
        std::vector<crysta::LegacyRelation> aliases;
        for (const auto& alias : project.aliases) {
            aliases.push_back({alias->id.value(), alias->parameter_unique_name.value(), true});
        }
        std::vector<crysta::LegacyRelation> constraints;
        for (const auto& row : project.constraints) {
            constraints.push_back({row->id.value(), row->expression.value(), row->enabled.get()});
        }
        const crysta::LegacyIsotropicPlan plan = crysta::plan_legacy_isotropic(group, aliases, constraints);
        if (plan.unkept_fit) {
            fail_domain(experiment->name.value(), "legacy-follower-width",
                        "cannot preserve the legacy fit for _peak." + old_names[*plan.unkept_fit] +
                            " when the first linked structure is disabled and '" + lead.structure_id.value() +
                            "' is enabled. Enable the first link before migration, or declare the width "
                            "per phase and fit it again.");
        }
        for (const crysta::LegacyRelation& row : plan.aliases) {
            ParameterAlias alias;
            alias.id = row.id;
            alias.parameter_unique_name = row.text;
            project.aliases.push_back(alias);
        }
        for (const crysta::LegacyRelation& row : plan.constraints) {
            ParameterConstraint constraint;
            constraint.id = row.id;
            constraint.expression = row.text;
            constraint.enabled = row.enabled;
            project.constraints.push_back(constraint);
        }
        for (const std::string& name : plan.shared) {
            const bool listed =
                std::any_of(project.sequential_fit.shared.begin(), project.sequential_fit.shared.end(),
                            [&name](const auto& row) { return row->parameter_unique_name.value() == name; });
            if (!listed) {
                ParametricSharedParameter row;
                row.parameter_unique_name = name;
                project.sequential_fit.shared.push_back(row);
            }
        }
    }
}


// An older project's name of such a term and the name it now reads as, the lead phase's copy (the first enabled phase): the unique name
// `<experiment>.peak.<term>`, or with `slot_ids` the `_fit_parameter.id` `<experiment>.<term>`. Only for the
// experiments whose file declared the terms the older way.
std::map<std::string, std::string> legacy_isotropic_names(const Project& project, const LegacyWidthTerms& legacy,
                                                          bool slot_ids) {
    std::map<std::string, std::string> out;
    for (const auto& experiment : project.experiments) {
        const auto terms = legacy.find(experiment->name.value());
        if (terms == legacy.end() || experiment->linked_structures.empty()) {
            continue;
        }
        const std::string key = datablock_key(experiment->name.value(), "experiment");
        const std::string entry = datablock_key(legacy_width_owner(*experiment).structure_id.value(), "structure");
        crysta::add_legacy_term_names(out, key, entry, terms->second, slot_ids);
    }
    return out;
}

std::string current_parameter_reference(const std::map<std::string, std::string>& legacy,
                                        const std::map<std::string, int>& versions, const std::string& name) {
    return crysta::current_parameter_reference(legacy, versions, name);
}

std::string project_constraint_expression(const std::string& expression,
                                          const std::function<std::string(const std::string&)>& resolve) {
    return crysta::project_constraint_expression(expression, resolve);
}

std::string saved_result_profile(std::string_view value) {
    return project_item_value("_peak_profile.function", value, 5);
}

std::size_t magnetic_coefficients_used(const std::string& approximation) {
    return crysta::magnetic_coefficients_used(approximation);
}

void replace_file(const std::string& root, const std::string& file, const std::string& text) {
    crysta::output::replace_file(root, file, text);
}

std::string one_row_category(const std::string& tag) {
#if __has_include("crysta/dictionary_items.hpp")  // drop the guard when the pin moves
    return crysta::one_row_category(tag);
#else
    return tag.starts_with("_instrument_profile.") || tag.starts_with("_peak_profile.")
               ? tag.substr(0, tag.find('.'))
               : std::string();
#endif
}

std::vector<std::string> name_variants(const std::string& tag) {
#if __has_include("crysta/dictionary_items.hpp")  // drop the guard when the pin moves
    return crysta::name_variants(tag);
#else
    static_cast<void>(tag);
    return {};
#endif
}

bool is_retired_metadata_tag(const std::string& tag) { return crysta::is_retired_metadata_tag(tag); }

std::vector<std::string> apply_legacy_metadata(
    const std::vector<std::pair<std::string, std::string>>& record, Project& project) {
    std::vector<crysta::LegacyExperiment> experiments;
    for (const auto& experiment : project.experiments) {
        experiments.push_back(
            {experiment->name, experiment->experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY,
             experiment->effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT});
    }
    const crysta::LegacyMetadata converted = crysta::legacy_project_metadata(record, experiments);
    std::size_t index = 0;
    for (const auto& experiment : project.experiments) {
        const crysta::LegacyDescription& description = converted.experiments[index++];
        for (const auto& [field, value] :
             {std::pair{&experiment->experiment_type.dimensionality, &description.dimensionality},
              std::pair{&experiment->experiment_type.polarisation, &description.polarisation},
              std::pair{&experiment->instrument.name, &description.instrument_name},
              std::pair{&experiment->instrument.facility, &description.facility}}) {
            if (field->empty() && !value->empty()) {
                *field = *value;
            }
        }
    }
    std::vector<std::string> warnings;
    warnings.reserve(converted.notices.size());
    for (const crysta::LegacyNotice& notice : converted.notices) {
        warnings.push_back("project.edi " + notice.tag + " is retired (" + notice.detail + ")");
    }
    return warnings;
}

bool is_cif_names(const std::vector<std::string>& tags) {
    return crysta::classify_names(tags) == crysta::TextKind::Cif;
}

std::string cif_to_edi(const std::string& text, bool experiment, const std::string& where,
                       std::vector<std::string>& notes) {
    return crysta::cif_to_edi(text, experiment ? crysta::DocumentKind::Experiment : crysta::DocumentKind::Structure,
                              where, &notes, true);
}

#if !__has_include("crysta/dictionary_items.hpp")  // drop with the guards below when the pin moves
// The `.edi` files of a folder, sorted, as an SDK without crysta's rule lists them.
static std::vector<std::string> sorted_edi_paths(const std::string& folder) {
    std::vector<std::string> paths;
    if (std::filesystem::is_directory(folder)) {
        for (const auto& entry : std::filesystem::directory_iterator(folder)) {
            if (entry.is_regular_file() && entry.path().extension() == ".edi") {
                paths.push_back(entry.path().string());
            }
        }
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}
#endif

std::vector<std::string> project_structure_files(const std::string& folder, std::vector<std::string>* hidden) {
#if __has_include("crysta/dictionary_items.hpp")  // drop the guard when the pin moves
    return crysta::project_structure_files(folder, hidden);
#else
    static_cast<void>(hidden);
    return sorted_edi_paths(folder);
#endif
}

std::vector<std::string> project_experiment_files(const std::string& folder) {
#if __has_include("crysta/dictionary_items.hpp")  // drop the guard when the pin moves
    return crysta::project_experiment_files(folder);
#else
    return sorted_edi_paths(folder);
#endif
}

#if __has_include("crysta/report_settings.hpp")  // drop the guard when the pin moves
void read_report_item(std::string_view item, const std::string& value, Project& project) {
    const crysta::ReportItemValue read = crysta::read_report_item(item, value);
    if (item == "html") {
        project.report_html = read.flag;
    } else if (item == "pdf") {
        project.report_pdf = read.flag;
    } else if (item == "cif") {
        project.report_cif = read.flag;
    } else if (item == "html_offline") {
        project.report_html_offline = read.flag;
    } else {
        project.report_excluded = read.keys;
    }
}
double read_correlation_threshold(const std::string& value) { return crysta::read_correlation_threshold(value); }
std::string read_pattern_x_axis(const std::string& value) { return crysta::read_pattern_x_axis(value); }
bool read_evolution_error_bars(const std::string& value) { return crysta::read_evolution_error_bars(value); }
std::string read_evolution_range(const std::string& value) { return crysta::read_evolution_range(value); }
std::string read_report_file_format(const std::string& value) { return crysta::read_report_file_format(value); }
#else
namespace {
[[noreturn]] void needs_newer_crysta() {
    throw std::invalid_argument("the report settings need a newer crysta");
}
}  // namespace
void read_report_item(std::string_view, const std::string&, Project&) { needs_newer_crysta(); }
double read_correlation_threshold(const std::string&) { needs_newer_crysta(); }
std::string read_pattern_x_axis(const std::string&) { needs_newer_crysta(); }
bool read_evolution_error_bars(const std::string&) { needs_newer_crysta(); }
std::string read_evolution_range(const std::string&) { needs_newer_crysta(); }
std::string read_report_file_format(const std::string&) { needs_newer_crysta(); }
#endif

double read_threshold_sigma(const std::string& value, const char* tag) {
    return crysta::read_threshold_sigma(value, tag);
}
std::string read_threshold_basis(const std::string& value) { return crysta::read_threshold_basis(value); }
std::string read_reflns_merge(const std::string& value, bool time_of_flight) {
    if (crysta::read_merge_mode(value) != crysta::MergeMode::None && time_of_flight) {
        throw std::invalid_argument("a time-of-flight single crystal merges no reflections: _reflns.merge '" + value +
                                    "' must be none");
    }
    return value;
}
std::string read_reflns_absences(const std::string& value) {
    crysta::read_absences_excluded(value);
    return value;
}
std::string read_region_axis(const std::string& value) { return crysta::read_region_axis(value); }
const char* single_crystal_resolution_key() { return crysta::kSinThetaOverLambdaMaxKey; }
double read_single_crystal_resolution(const std::string& value) {
    return crysta::read_sin_theta_over_lambda_max(value);
}
bool is_retired_descent(const std::string& value) { return crysta::is_retired_descent(value); }

// Edi's refusals spell an id exactly as crysta's do (edi/model.hpp).
std::string printable_id(const std::string& id) { return crysta::printable_id(id); }

}  // namespace detail

// ADR-0016: the one name -> path composition is crysta's.
std::string entity_path(const std::string& directory, const std::string& kind,
                        const std::string& name) {
    if (kind != "structure" && kind != "experiment") {
        throw std::invalid_argument("entity_path: the kind must be 'structure' or 'experiment', not '" +
                                    kind + "'");
    }
    return crysta::entity_path(std::filesystem::path(directory) / (kind + "s"),
                               crysta::datablock_key(name, kind), kind)
        .string();
}

namespace detail {

crysta::Cell to_crysta_cell(const Cell& c) {
    std::vector<crysta::Parameter> cell_params;
    cell_params.push_back(param(c.length_a, crysta::CELL, "a"));
    cell_params.push_back(param(c.length_b, crysta::CELL, "b"));
    cell_params.push_back(param(c.length_c, crysta::CELL, "c"));
    cell_params.push_back(param(c.angle_alpha, crysta::CELL, "alpha"));
    cell_params.push_back(param(c.angle_beta, crysta::CELL, "beta"));
    cell_params.push_back(param(c.angle_gamma, crysta::CELL, "gamma"));
    return crysta::Cell(std::move(cell_params));
}

// The anisotropic sites' tensors, in their declared types.
void to_crysta_magnetic(const Structure& s, crysta::Structure& built) {
    const MagneticDescription& magnetic = s.magnetic;
    if (!magnetic.empty()) {
        if (!magnetic.group.empty()) {
            built.magnetic_group = magnetic.group;
        }
        if (!magnetic.parent.empty()) {
            // `_parent_space_group.derived` is no item of the magnetic CIF dictionary, so it is not written.
            auto parent = magnetic.parent;
            parent.derived.clear();
            built.parent_space_group = parent;
        }
        built.magnetic_transforms = magnetic.transforms;
        built.magnetic_operations = magnetic.operations;
        built.magnetic_centerings = magnetic.centerings;
        built.propagation_vectors = magnetic.propagation_vectors;
        built.irrep_rows = magnetic.irrep_rows;
        if (!magnetic.k_selection.empty()) {
            built.k_selection = magnetic.k_selection;
        }
        built.iso_mode_cell = magnetic.mode_family_cell;
        built.magnetic_radial_coefficients = magnetic.radial_coefficients;
        if (!magnetic.kept_iso.empty()) {
            built.kept_iso = magnetic.kept_iso;
        }
    }
    std::vector<crysta::MagneticFormFactor> form_factors;
    form_factors.reserve(s.magnetic_form_factors.size());
    for (const auto& item : s.magnetic_form_factors) {
        const MagneticFormFactor& f = *item;
        form_factors.emplace_back(
            f.id.value(), f.ion.value(), f.approximation.value(),
            std::array<crysta::Parameter, 3>{param(f.j2_coefficient, crysta::MAGNETIC_FORM_FACTOR, "j2_coefficient"),
                                             param(f.j4_coefficient, crysta::MAGNETIC_FORM_FACTOR, "j4_coefficient"),
                                             param(f.j6_coefficient, crysta::MAGNETIC_FORM_FACTOR, "j6_coefficient")});
    }
    built.magnetic_form_factors = form_factors;
    std::vector<crysta::AtomSiteMoment> rows;
    rows.reserve(s.atom_site_moment.size());
    const bool optional_uncertainties =
        !s.mode_families.empty() || !magnetic.kept_iso.empty() ||
        std::ranges::any_of(detail::kMomentTargetUncertainties, [&](const char* tag) {
            return s.fixed_target_uncertainty_companions.contains(tag);
        });
    for (const auto& item : s.atom_site_moment) {
        const AtomSiteMoment& m = *item;
        crysta::AtomSiteMoment& row = rows.emplace_back(
            m.id.value(), std::array<crysta::Parameter, 3>{
                              param(m.crystalaxis_x, crysta::MAGNETIC_MOMENT, "crystalaxis_x"),
                              param(m.crystalaxis_y, crysta::MAGNETIC_MOMENT, "crystalaxis_y"),
                              param(m.crystalaxis_z, crysta::MAGNETIC_MOMENT, "crystalaxis_z")});
        row.symmform = m.symmform;
        // A bare fixed value in a legacy edi project reads as zero uncertainty.
        // Leave those implicit zeros in the original file spelling.
        if (!optional_uncertainties) {
            for (crysta::Parameter& component : row.moment) {
                if (!component.free() && component.uncertainty() == 0.0) {
                    component.set_uncertainty(std::nullopt);
                }
            }
        }
        if (m.spherical_form.get()) {  // the modulus and angles are the parameters, the components follow them
            row.spherical = {param(m.spherical_modulus, crysta::MAGNETIC_MOMENT, "spherical_modulus"),
                             param(m.spherical_polar, crysta::MOMENT_ANGLE, "spherical_polar"),
                             param(m.spherical_azimuthal, crysta::MOMENT_ANGLE, "spherical_azimuthal")};
            row.spherical_form = true;
        }
    }
    built.atom_site_moment = rows;
}

std::vector<crysta::AtomSiteAniso> to_crysta_atom_site_aniso(const Structure& s) {
    std::vector<crysta::AtomSiteAniso> rows;
    rows.reserve(s.atom_site_aniso.size());
    for (const auto& item : s.atom_site_aniso) {
        const AtomSiteAniso& t = *item;
        rows.emplace_back(t.id.value(),
                          std::array<crysta::Parameter, 6>{
                              param(t.adp_11, crysta::ADP, "adp_11"), param(t.adp_22, crysta::ADP, "adp_22"),
                              param(t.adp_33, crysta::ADP, "adp_33"), param(t.adp_12, crysta::ADP, "adp_12"),
                              param(t.adp_13, crysta::ADP, "adp_13"), param(t.adp_23, crysta::ADP, "adp_23")});
    }
    return rows;
}

std::vector<crysta::AtomSite> to_crysta_atom_sites(const ItemVec<AtomSite>& atoms) {
    std::vector<crysta::AtomSite> sites;
    sites.reserve(atoms.size());
    for (const auto& a_item : atoms) {
        const AtomSite& a = *a_item;
        // The site's own `adp_type` crosses through crysta's converter. An undeclared one is the
        // vocabulary's first word, which is what crysta has always been handed for an edi site.
        const std::vector<std::string> adp_types = crysta::file_tokens(
            crysta::TokenField::AdpType, crysta::BeamModeEnum::TimeOfFlight);
        sites.emplace_back(a.id, a.type_symbol, a.wyckoff_letter,
                           crysta::model_token_from_file(
                               crysta::TokenField::AdpType, crysta::BeamModeEnum::TimeOfFlight,
                               a.adp_type.empty() ? adp_types.front() : a.adp_type.value()),
                           param(a.fract_x, crysta::ATOM_POS, "fract_x"),
                           param(a.fract_y, crysta::ATOM_POS, "fract_y"),
                           param(a.fract_z, crysta::ATOM_POS, "fract_z"),
                           param(a.occupancy, crysta::OCC, "occupancy"),
                           param(a.adp_iso, crysta::ADP, "b_iso"));
    }
    return sites;
}

namespace {
// The engine experiment is built around one scale. It is seeded from the first row, and
// apply_post_build_fields then writes every link, so no phase is dropped. A bank with no link has no scale to
// seed: it converts with none, and crysta decides what it admits (background alone, no fit).
const Parameter& seed_scale(const ExperimentBase& e) {
    if (e.linked_structures.empty()) {
        static const Parameter no_scale{};
        return no_scale;
    }
    return e.linked_structures[0]->scale;
}
}  // namespace

// Fields the public TofJorgensenExperiment builder has no setter for, applied to the built
// experiment. They are plain public members of crysta::ExperimentBase, so this needs no
// engine change. Unlike make_fit_ready above these are genuine model content — they belong on EVERY
// converted experiment, forward and fit alike (`peak_type` in particular selects the Lorentzian
// profile in crysta's forward kernel too, so omitting it would silently drop it from calculate()).
//
// Every one of these is load-bearing for a joint fit:
//   name          the joint free-set label prefix (`<bank>.<field>`) — without it labels collide;
//   peak_type     selects the Jorgensen-von-Dreele Lorentzian free block; crysta defaults to plain
//                 `tof_jorgensen`, under which a bracketed Lorentzian coefficient is REJECTED, so
//                 omitting this silently changes the free set (or hard-errors);
//   absorption    the per-bank ABSCOR1; absent/0 means mu*R = 0, i.e. A == 1;
//   dataset_weight, excluded_regions  the per-bank joint weight and mask;
//   data_file     the plain-data file the measured data came from, which the save writes back.
void apply_post_build_fields(const ExperimentBase& e, crysta::ExperimentBase& built) {
    built.name = e.name;
    // Each token below crosses through crysta's converter (crossed, above).
    if (e.peak.type) {
        built.peak_type = crossed(crysta::TokenField::PeakType, built, *e.peak.type);
    }
    // crysta's own beam_mode field holds the declared token; empty = the source declared none.
    built.beam_mode =
        crossed(crysta::TokenField::BeamMode, built,
                e.experiment_type.beam_mode ? token(*e.experiment_type.beam_mode) : std::string());
    // The radiation crosses on the CALCULATE path too — crysta selects the X-ray f0 amplitudes
    // and intensity unit from it. Only the declared token crosses, as for beam_mode.
    built.radiation_probe = crossed(crysta::TokenField::RadiationProbe, built,
                                    e.experiment_type.radiation_probe
                                        ? token(*e.experiment_type.radiation_probe)
                                        : std::string());
    // The other two declared axes cross on every path as well. They used to cross only on the
    // delegated save, so the model a calculation read differed from the one crysta's own loader
    // builds from the same file.
    built.sample_form = crossed(
        crysta::TokenField::SampleForm, built,
        e.experiment_type.sample_form ? token(*e.experiment_type.sample_form) : std::string());
    built.scattering_type =
        crossed(crysta::TokenField::ScatteringType, built,
                e.experiment_type.scattering_type ? token(*e.experiment_type.scattering_type)
                                                  : std::string());
    // The instrument registry token has no file tag; crysta declares it from the beam mode and
    // the radiation wherever an experiment is constructed, and it is an input of the computed
    // units, so a conversion declares it by crysta's own rule (the fingerprint of a file edi
    // saves then matches the one crysta computes on loading it).
    built.instrument_type = crysta::default_instrument_type(built.kind, built.is_xray());
    // ADR-0014: the declared X-ray source selectors, so crysta chooses the tables.
    built.xray_form_factor =
        crossed(crysta::TokenField::XrayFormFactor, built, e.xray_form_factor.value_or(""));
    built.xray_dispersion =
        crossed(crysta::TokenField::XrayDispersion, built, e.xray_dispersion.value_or(""));
    // The declared neutron source, so crysta chooses the table.
    built.neutron_scattering_length = crossed(crysta::TokenField::NeutronScatteringLength, built,
                                              e.neutron_scattering_length.value_or(""));
    built.unknown_items = unknown_items_of(e);
    // ADR-0054: the description crosses as declared, so a save writes it back.
    built.dimensionality =
        crossed(crysta::TokenField::Dimensionality, built, e.experiment_type.dimensionality);
    built.polarisation = crossed(crysta::TokenField::Polarisation, built, e.experiment_type.polarisation);
    built.instrument_name = e.instrument.name;
    built.facility = e.instrument.facility;
    // ADR-0129: the instrument resolution crosses as held; crysta composes it with the sample part and checks
    // the laws, the table and the file record against the experiment's family.
    built.gauss_law = e.peak.gauss_law;
    built.lorentz_law = e.peak.lorentz_law;
    built.resolution_kind = e.peak.resolution_kind;
    built.width_model = e.peak.width_model;
    built.tof_calibration_law = e.instrument.calib_d_to_tof_law;
    // ADR-0129: the crossover items and the corrections, by their dictionary tags in crysta's order. A correction
    // category crosses as its family's whole list (an item the model never engaged is 0 and fixed) when it holds
    // any; the crossover items cross under the crossover law.
    {
        const bool tof = e.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
        const bool crossover = tof && e.instrument.calib_d_to_tof_law == "crossover";
        const auto tagged = [](const OptionalParameter& field, const crysta::ParameterType& type, const char* tag) {
            Parameter zero;
            zero.uncertainty = std::nullopt;
            const Parameter& held = field ? *field : zero;
            const std::string leaf = std::string(tag).substr(std::string(tag).find('.') + 1);
            crysta::Parameter out(held.value, type, crysta::ParameterLabel(leaf, "", tag), held.free, std::nullopt,
                                  held.uncertainty);
            out.set_fit_start(held.start_value, held.start_uncertainty);
            return out;
        };
        using Family = detail::ResolutionFamily;
        const auto wanted = [&](Family family) {
            switch (family) {
            case Family::CorrectionTof: return tof;
            case Family::CorrectionCwl: return !tof;
            case Family::CorrectionCrossover: return crossover;
            default: return false;
            }
        };
        const auto corrections = [&](const auto& slots, const auto& owner, const crysta::ParameterType& type) {
            std::vector<crysta::Parameter> out;
            bool held = false;
            for (const auto& slot : slots) {
                if (!wanted(slot.family)) continue;
                held = held || bool(owner.*slot.field);
                out.push_back(tagged(owner.*slot.field, type, slot.tag));
            }
            if (!held) out.clear();
            return out;
        };
        built.peak_correction = corrections(detail::peak_resolution_slots(), e.peak, crysta::PROFILE);
        built.instrument_correction =
            corrections(detail::instrument_resolution_slots(), e.instrument, crysta::CALIBRATION);
        std::vector<crysta::Parameter> items;
        if (crossover) {
            for (const auto& slot : detail::instrument_resolution_slots()) {
                if (slot.family == Family::Crossover) {
                    items.push_back(tagged(e.instrument.*slot.field, crysta::CALIBRATION, slot.tag));
                }
            }
            for (const auto& slot : detail::peak_resolution_slots()) {
                if (slot.family == Family::Crossover) items.push_back(tagged(e.peak.*slot.field, crysta::PROFILE, slot.tag));
            }
        }
        built.crossover = std::move(items);
    }
    {
        std::vector<crysta::PeakTableRow> knots;
        knots.reserve(e.peak_table.size());
        for (const auto& row : e.peak_table) {
            crysta::PeakTableRow& knot = knots.emplace_back();
            knot.id = row->id.value();
            knot.two_theta = row->two_theta.get();
            knot.d_spacing = row->d_spacing.get();
            knot.broad_gauss_fwhm = row->broad_gauss_fwhm.get();
            knot.broad_gauss_variance = row->broad_gauss_variance.get();
            knot.broad_lorentz_fwhm = row->broad_lorentz_fwhm.get();
            knot.rise_alpha = row->rise_alpha.get();
            knot.decay_beta = row->decay_beta.get();
            knot.centre_shift = row->centre_shift.get();
        }
        built.peak_table = knots;
    }
    built.instrument_file_name = e.instrument_file_name;
    built.instrument_file_format = e.instrument_file_format;
    built.instrument_file_bank = e.instrument_file_bank;
    built.instrument_file_note = e.instrument_file_note;
    {
        std::vector<crysta::InstrumentFileItemRow> supplied;
        supplied.reserve(e.instrument_file_items.size());
        for (const auto& row : e.instrument_file_items) {
            crysta::InstrumentFileItemRow& item = supplied.emplace_back();
            item.id = row->id.value();
            item.tag = row->tag.value();
            item.value = row->value.value();
        }
        built.instrument_file_items = supplied;
    }
    built.dataset_weight = e.dataset_weight;
    built.data_file = e.data_file;
    built.data_path = e.data_path;  // a linked data file
    built.collection_id = e.collection_id;
    built.data_digest = e.data_digest;
    built.data_url = e.data_url;
    built.data_bytes = e.data_bytes;
    built.data_blocks_digest = e.data_blocks_digest;
    built.data_blocks = e.data_blocks;
    built.data_member = e.data_member;
    built.data_file_count = e.data_file_count;
    // ADR-0040: the estimate settings, with the mode in force and, in auto mode, what the points came from, so a save
    // writes edi's mode and digests and the engine estimates again only what edi would.
    if (e.background_estimate_mode) {
        built.background_estimate_mode = background_estimate_mode(e);
        if (built.background_estimate_mode.get().value_or("") == "auto") {
            built.background_estimate_inputs = e.background_estimate_inputs;
            built.background_estimate_points = e.background_estimate_points;
        }
    }
    built.background_estimate_method = e.background_estimate_method;
    built.background_estimate_width = e.background_estimate_width;
    built.background_estimate_smoothness = e.background_estimate_smoothness;
    built.background_estimate_n_points = e.background_estimate_n_points;
    built.background_estimate_tolerance = e.background_estimate_tolerance;
    built.background_estimate_in_peaks = e.background_estimate_in_peaks;
    built.background_estimate_use_model = e.background_estimate_use_model;
    built.background_estimate_max_terms = e.background_estimate_max_terms;
    std::vector<crysta::ExcludedRegion> regions;
    regions.reserve(e.excluded_regions.size());
    for (const auto& region : e.excluded_regions) {
        regions.emplace_back(region->first.get(), region->second.get());
        regions.back().id = region->id.value();
    }
    built.excluded_regions = regions;
    // The declared background model, its constants and its terms, through crysta's converter like
    // every token; crysta refuses a model holding another type's rows or constants.
    built.background_type = crossed(crysta::TokenField::BackgroundType, built, e.background_type);
    built.background_origin = e.background_origin;
    built.background_x_min = e.background_x_min;
    built.background_x_max = e.background_x_max;
    {
        std::vector<crysta::PolynomialTerm> terms;
        terms.reserve(e.background_terms.size());
        for (const auto& term : e.background_terms) {
            terms.emplace_back(term->order.get(), param(term->coef, crysta::BACKGROUND, "coef"));
            terms.back().id = term->id.value();
        }
        built.background_terms.assign(terms);
    }
    // The declared family token crosses on the CALCULATE path too — crysta's CW kernel
    // resolves it (cwl_absorption_form on `absorption_type`), while its TOF derivation stays
    // structural (a present pair IS the cylinder). Same expression the delegated save uses.
    //
    // Through crysta's converter. The TOF file spells the Hewat cylinder `cylinder`; crysta's
    // model token is `cylinder-hewat`, and only that token lets the reflection sum fold.
    built.absorption_type =
        crossed(crysta::TokenField::AbsorptionType, built, e.absorption.type.value_or("none"));
    const crysta::AbsorptionForm absorption_form =
        crysta::absorption_form_of(built.kind, built.absorption_type.get());

    // AbsorptionBase: crysta expects [abscor1].
    built.absorption.clear();
    // TOF only, and — review-8 F4 — only for the CYLINDER family: a typed family's
    // parameters exist iff the type says so, for the CALCULATION exactly as for
    // persistence. crysta's own loader fills ABSCOR1 for a TOF cylinder block and leaves
    // both a CW block's and a type-none block's absorption EMPTY (F-d-ABS reversed), so the
    // conversion mirrors exactly that — a declared no-absorption project computes with no
    // absorption, before and after its round trip alike. Under "cylinder" the model holds
    // ABSCOR1 (loader/factory canonical); value_or guards a hand-built partial
    // model only.
    if (built.kind == crysta::BeamModeEnum::TimeOfFlight &&
        absorption_form == crysta::AbsorptionForm::CylinderHewat) {
        built.absorption.push_back(
            param(e.absorption.abscor1.value_or(Parameter{}), crysta::CORRECTION, "abscor1"));
    }
    // The CW families carry the single mu_r body — [0]=mu_r, crysta's cwl layout, the same
    // typed-family rule as the TOF ABSCOR1 (parameters exist iff the type says so).
    if (built.kind == crysta::BeamModeEnum::ConstantWavelength &&
        absorption_form != crysta::AbsorptionForm::None) {
        built.absorption.push_back(
            param(e.absorption.mu_r.value_or(Parameter{}), crysta::CORRECTION, "mu_r"));
    }
    // The linked structures (phases) cross row by row: id, scale and whether each takes part. The
    // first keeps the scale the experiment was built with; every other is converted the same way.
    std::vector<crysta::LinkedStructure> links;
    links.reserve(e.linked_structures.size());
    for (const auto& link : e.linked_structures) {
        if (links.empty() && !built.linked_structures.empty()) {
            crysta::LinkedStructure first(built.linked_structures.at(0));
            first.structure_id = link->structure_id.value();
            first.enabled = link->enabled.get();
            links.push_back(first);
        } else {
            links.emplace_back(link->structure_id.value(),
                               param(link->scale, crysta::SCALE, "scale"), link->enabled.get());
        }
        links.back().fixed_peak_profile = parse_fixed_peak_profile(link->fixed_peak_profile.get());
        links.back().magnetic_d_min_mode = link->magnetic_d_min_mode.value();
        links.back().magnetic_d_min = link->magnetic_d_min.get();
        // A time-of-flight phase's Sabine extinction crosses with its link.
        links.back().extinction.set_free(false);
        links.back().extinction.set_value(0.0);
        if (link->has_extinction() && e.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) {
            links.back().extinction = param(link->extinction, crysta::CORRECTION, "extinction");
        }
    }
    built.linked_structures.assign(links);
    // Every preferred-orientation row crosses as crysta's layout — [march_r, march_random_fract],
    // the fixed axis and the structure it names. crysta's loader refuses a TOF row; a hand-built
    // model reaching here with one fails closed rather than silently dropping it.
    std::vector<crysta::PreferredOrientation> textures;
    if (e.preferred_orientation.size() != 0 && built.kind != crysta::BeamModeEnum::ConstantWavelength) {
        throw std::invalid_argument("experiment '" + e.name +
                                    "': preferred orientation is constant-wavelength only");
    }
    for (const auto& item : e.preferred_orientation) {
        const PrefOrient& row = *item;
        // Review-2 F1: the row's key must name a structure it changes — a key mutated after
        // insertion is refused here, before any calculation or save crosses the boundary.
        const bool linked = std::any_of(
            e.linked_structures.begin(), e.linked_structures.end(), [&](const auto& link) {
                return !link->structure_id.value().empty() &&
                       link->structure_id.value() == row.structure_id.value();
            });
        if (!linked) {
            const std::string first =
                e.linked_structures.size() == 1 ? e.linked_structure().structure_id.value() : std::string();
            if (first.empty() && e.linked_structures.size() == 1) {
                fail_domain("experiment '" + e.name + "'", "preferred-orientation-structure",
                            "_preferred_orientation.structure_id '" + row.structure_id.value() +
                                "' cannot be proven: the experiment declares no linked structure");
            }
            fail_domain("experiment '" + e.name + "'", "preferred-orientation-structure",
                        "_preferred_orientation.structure_id '" + row.structure_id.value() +
                            "' does not name the linked structure '" + first + "'");
        }
        // Review-3 F1: the domain, as a structured error before anything crosses (crysta's own
        // boundary repeats it): finite r > 0, finite f in [0, 1], a nonzero axis.
        const double r = row.march_r.value;
        const double f = row.march_random_fract.value;
        const auto out_of_bound = [](int index) {  // review-4 F2: the loader's Miller-index bound
            return index > kPreferredOrientationAxisBound || index < -kPreferredOrientationAxisBound;
        };
        if (!std::isfinite(r) || !(r > 0.0) || !std::isfinite(f) || f < 0.0 || f > 1.0 ||
            (row.index_h == 0 && row.index_k == 0 && row.index_l == 0) ||
            out_of_bound(row.index_h) || out_of_bound(row.index_k) || out_of_bound(row.index_l)) {
            fail_domain("experiment '" + e.name + "'", "preferred-orientation-domain",
                        "preferred orientation needs a finite march_r > 0, a finite "
                        "march_random_fract in [0, 1] and a nonzero texture axis whose components "
                        "lie within the Miller-index bound " +
                            std::to_string(kPreferredOrientationAxisBound));
        }
        textures.emplace_back(row.structure_id.value(), param(row.march_r, crysta::CORRECTION, "march_r"),
                              param(row.march_random_fract, crysta::CORRECTION, "march_random_fract"),
                              std::array<int, 3>{row.index_h, row.index_k, row.index_l});
    }
    built.preferred_orientations.assign(textures);
    // ADR-0129: each structure's size and strain model and the models' coefficients. A row or a
    // coefficient must name a structure the experiment links; crysta checks the rest.
    {
        const auto linked = [&](const std::string& id) {
            return std::any_of(e.linked_structures.begin(), e.linked_structures.end(), [&](const auto& link) {
                return datablock_key(link->structure_id.value(), "structure") == datablock_key(id, "structure");
            });
        };
        std::vector<crysta::PhaseBroadening> rows;
        for (const auto& item : e.sample_broadening) {
            const SampleBroadening& row = *item;
            if (!linked(row.structure_id.value())) {
                fail_domain("experiment '" + e.name + "'", "sample-broadening-structure",
                            std::string(crysta::microstructure::kStructureIdTag) + " '" + row.structure_id.value() +
                                "' is not a structure the experiment links");
            }
            crysta::PhaseBroadening built_row(
                row.structure_id.value(), param(row.size_mixing, crysta::PROFILE, "size_mixing"),
                param(row.strain_mixing, crysta::PROFILE, "strain_mixing"),
                {param(row.broad_gauss_size, crysta::PROFILE, "size_gauss"),
                 param(row.broad_gauss_strain, crysta::PROFILE, "strain_gauss"),
                 param(row.broad_lorentz_size, crysta::PROFILE, "size_lorentz"),
                 param(row.broad_lorentz_strain, crysta::PROFILE, "strain_lorentz")});
            built_row.size_model = row.size_model.value();
            built_row.ellipsoid_basis = row.ellipsoid_basis.value();
            built_row.axial_form = row.axial_form.value();
            built_row.axis = std::array<int, 3>{row.axis_h.get(), row.axis_k.get(), row.axis_l.get()};
            built_row.strain_model = row.strain_model.value();
            rows.push_back(std::move(built_row));
        }
        std::vector<crysta::MicrostructureShape> shapes;
        for (const auto& item : e.microstructure_shape) {
            const MicrostructureShape& row = *item;
            if (!linked(row.structure_id.value())) {
                fail_domain("experiment '" + e.name + "'", "sample-broadening-structure",
                            std::string(crysta::microstructure::kShapeStructureIdTag) + " '" + row.structure_id.value() +
                                "' is not a structure the experiment links");
            }
            crysta::MicrostructureShape built_row(
                row.structure_id.value(),
                {param(row.length_1, crysta::PROFILE, "length_1"), param(row.length_2, crysta::PROFILE, "length_2"),
                 param(row.length_3, crysta::PROFILE, "length_3")},
                {param(row.angle_1, crysta::PROFILE, "angle_1"), param(row.angle_2, crysta::PROFILE, "angle_2"),
                 param(row.angle_3, crysta::PROFILE, "angle_3")},
                param(row.size_tau, crysta::PROFILE, "size_tau"));
            built_row.shape = row.shape.value();
            built_row.shape_axis = row.shape_axis.value();
            shapes.push_back(std::move(built_row));
        }
        built.microstructure_shapes.assign(shapes);
        built.sample_broadening.assign(rows);
        const auto coefficients = [&](const auto& from, auto& to, const char* category) {
            using Built = typename std::remove_reference_t<decltype(to)>::value_type;
            std::vector<Built> out;
            for (const auto& item : from) {
                if (!linked(item->structure_id.value())) {
                    fail_domain("experiment '" + e.name + "'", "broadening-coefficient-structure",
                                std::string(category) + ".structure_id '" + item->structure_id.value() +
                                    "' is not a structure the experiment links");
                }
                out.emplace_back(item->structure_id.value(), item->label.value(),
                                 param(item->value, crysta::PROFILE, "value"));
            }
            to.assign(out);
        };
        coefficients(e.size_coefficients, built.size_coefficients, crysta::microstructure::kSizeCoefficientLoop);
        coefficients(e.strain_coefficients, built.strain_coefficients, crysta::microstructure::kStrainCoefficientLoop);
    }
    // The intensities a Le Bail or Pawley fit holds (edi ADR-0114), row by row; crysta decides which rows it
    // reads. A project whose structures are all Rietveld has none.
    if (!e.extracted_intensities.empty()) {
        std::vector<crysta::ExtractedIntensity> rows;
        rows.reserve(e.extracted_intensities.size());
        for (const auto& item : e.extracted_intensities) {
            rows.emplace_back(item->structure_id.value(),
                              std::array<int, 3>{item->index_h.get(), item->index_k.get(), item->index_l.get()},
                              param(item->f_squared, crysta::INTENSITY, "f_squared"));
        }
        built.extracted_intensities.assign(rows);
    }
    // FullProf's special reflections, row by row; crysta keys each by its orbit.
    if (!e.special_reflections.empty()) {
        if (e.effective_beam_mode() != BeamModeEnum::TIME_OF_FLIGHT) {
            throw std::invalid_argument("experiment '" + e.name.value() +
                                        "': special reflections are time-of-flight only");
        }
        std::vector<crysta::SpecialReflection> rows;
        rows.reserve(e.special_reflections.size());
        for (const auto& item : e.special_reflections) {
            rows.emplace_back(item->structure_id.value(),
                              std::array<int, 3>{item->index_h.get(), item->index_k.get(), item->index_l.get()},
                              param(item->broad_gauss_sigma_0, crysta::PROFILE, "broad_gauss_sigma_0"),
                              param(item->broad_lorentz_gamma_0, crysta::PROFILE, "broad_lorentz_gamma_0"),
                              param(item->calib_d_to_tof_offset, crysta::CALIBRATION, "calib_d_to_tof_offset"));
        }
        built.special_reflections.assign(rows);
    }
}

// The CW conversion: crysta has no named CW builder at b9aee906, so the adapter uses the public
// ExperimentBase constructor with the documented CW vector layout — peak = [U, V, W, X, Y] and
// instrument = (calib_twotheta_offset, setup_wavelength, calib_sample_displacement,
// calib_sample_transparency) since — then sets the kind/beam-mode fields the constructor does not
// take. No value transformation happens here beyond marshalling (Fork 2's parity gate is what
// would catch one). A programmatic CW model with a missing field fails closed; a loaded one cannot
// reach that error (the per-family registry requires all seven).
crysta::BraggPdExperiment to_crysta_cwl_experiment(const ExperimentBase& e, bool /*for_relations*/) {
    require_peak_slots_fit_type(e);
    const auto required = [&](const OptionalParameter& field,
                              const char* name) -> const Parameter& {
        if (!field.has_value()) {
            throw std::invalid_argument("constant-wavelength experiment '" + e.name +
                                        "' is missing required field " + name);
        }
        return *field;
    };
    std::vector<crysta::Parameter> peak;
    peak.reserve(5);
    peak.push_back(param(required(e.peak.broad_gauss_u, "instrument_profile.broad_gauss_u"), crysta::PROFILE, "broad_gauss_u"));
    peak.push_back(param(required(e.peak.broad_gauss_v, "instrument_profile.broad_gauss_v"), crysta::PROFILE, "broad_gauss_v"));
    peak.push_back(param(required(e.peak.broad_gauss_w, "instrument_profile.broad_gauss_w"), crysta::PROFILE, "broad_gauss_w"));
    // Every other slot the DECLARED profile carries, in crysta's dictionary order (its
    // peak_tags_for, ADR-0080) — exactly the slots crysta's loader would hold, whether or not a
    // programmatic model engaged them (an absent optional one takes the loader's default).
    const auto slot = [&](const OptionalParameter& field, const char* name,
                          double fallback) {
        Parameter value;
        value.value = fallback;
        peak.push_back(param(field ? *field : value, crysta::PROFILE, name));
    };
    const std::string declared = effective_peak_type(e);
    const CwlProfileSlots slots = cwl_profile_slots(declared);
    if (slots.lorentz_xy) {
        peak.push_back(param(required(e.peak.broad_lorentz_x, "instrument_profile.broad_lorentz_x"), crysta::PROFILE, "broad_lorentz_x"));
        peak.push_back(param(required(e.peak.broad_lorentz_y, "instrument_profile.broad_lorentz_y"), crysta::PROFILE, "broad_lorentz_y"));
    } else if (slots.mixing_eta) {
        slot(e.peak.mixing_eta_0, "mixing_eta_0", 0.0);
        slot(e.peak.mixing_eta_1, "mixing_eta_1", 0.0);
    }
    if (slots.fcj) {
        slot(e.peak.asym_fcj_1, "asym_fcj_sl", 0.0);
        slot(e.peak.asym_fcj_2, "asym_fcj_dl", 0.0);
    } else if (slots.beba) {
        slot(e.peak.asym_beba_a0, "asym_bb_a0", 0.0);
        slot(e.peak.asym_beba_b0, "asym_bb_b0", 0.0);
        slot(e.peak.asym_beba_a1, "asym_bb_a1", 0.0);
        slot(e.peak.asym_beba_b1, "asym_bb_b1", 0.0);
        slot(e.peak.asym_beba_limit, "asym_bb_limit", 180.0);
    }
    // Z, crysta's optional trailing TCH slot, after every other slot. A fixed 0 is the same as none,
    // so it is left out and a project without Z saves as before.
    if (slots.lorentz_xy && e.peak.broad_lorentz_z &&
        in_use(*e.peak.broad_lorentz_z)) {
        peak.push_back(param(*e.peak.broad_lorentz_z, crysta::PROFILE, "broad_lorentz_z"));
    }
    // Every other slot must be the declared profile's: one it does not carry would be dropped here,
    // from a calculation, a fit and a save alike, so it is refused instead.
    require_peak_slots_fit_type(e);
    std::vector<crysta::Parameter> instrument;
    instrument.reserve(8);
    instrument.push_back(param(required(e.instrument.calib_twotheta_offset, "instrument.calib_twotheta_offset"), crysta::CALIBRATION,
                               "calib_twotheta_offset"));
    instrument.push_back(
        param(required(e.instrument.setup_wavelength, "instrument.setup_wavelength"), crysta::INSTRUMENT, "setup_wavelength"));
    // The two line shifts at instrument[2]/[3], crysta's 4-wide CW layout — an absent one takes
    // the loader's default 0, exactly what crysta's loader would hold (and its writer omits a
    // fixed zero with no uncertainty, so a model that never declared them saves unchanged — hence
    // the fallback carries NO uncertainty, not Parameter{}'s present 0).
    Parameter undeclared_shift;
    undeclared_shift.uncertainty = std::nullopt;
    instrument.push_back(param(e.instrument.calib_sample_displacement.value_or(undeclared_shift),
                               crysta::CALIBRATION, "calib_sample_displacement"));
    instrument.push_back(param(e.instrument.calib_sample_transparency.value_or(undeclared_shift),
                               crysta::CALIBRATION, "calib_sample_transparency"));
    // An X-ray experiment's monochromator polarization at instrument[4]/[5] and its K-alpha doublet
    // at [6]/[7], crysta's 8-wide X-ray layout; absent takes the loader's default 0 under the same
    // no-uncertainty rule. A neutron experiment stays 4-wide, as crysta's loader builds it.
    if (e.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY) {
        instrument.push_back(param(e.instrument.setup_polarization_coefficient.value_or(undeclared_shift),
                                   crysta::CALIBRATION, "setup_polarization_coefficient"));
        instrument.push_back(param(e.instrument.setup_monochromator_twotheta.value_or(undeclared_shift),
                                   crysta::CALIBRATION, "setup_monochromator_twotheta"));
        instrument.push_back(param(e.instrument.setup_wavelength_2.value_or(undeclared_shift),
                                   crysta::CALIBRATION, "setup_wavelength_2"));
        instrument.push_back(param(e.instrument.setup_wavelength_2_to_1_ratio.value_or(undeclared_shift),
                                   crysta::CALIBRATION, "setup_wavelength_2_to_1_ratio"));
    }
    std::vector<crysta::LineSegment> background;
    background.reserve(e.background.size());
    for (const auto& point : e.background) {
        background.emplace_back(point->position,
                                param(point->intensity, crysta::BACKGROUND, "intensity"));
        background.back().id = point->id.value();
    }
    crysta::BraggPdExperiment built(std::move(peak), std::move(instrument),
                             param(seed_scale(e), crysta::SCALE, "scale"), background);
    built.cutoff_fwhm = e.peak.cutoff_fwhm;
    built.kind = crysta::BeamModeEnum::ConstantWavelength;  // before the post-build fill: the
    // TOF-only abscor guard reads it
    apply_post_build_fields(e, built);
    if (!e.peak.type) {
        built.peak_type = "cwl_tch_pseudo_voigt";  // never leave the TOF default on a CW experiment
    }
    return crysta::BraggPdExperiment(built);  // a copy: an experiment never moves
}

// The ONE admission rule for the X-ray monochromator polarization and K-alpha doublet on an experiment
// that is not
// X-ray CW (a view over another family's experiment, or X-ray state whose radiation or beam mode
// was changed after loading). A member that says nothing beyond crysta's
// default (value 0, fixed, no uncertainty, no fit start) is the default every reader applies, so
// it is inert and not converted; one that says something is refused by name, never dropped. Every
// calculation, fit (single and joint) and delegated save converts through here, so all of them
// apply it; crysta's own boundary applies the same rule to its native storage.
void require_polarization_family(const ExperimentBase& e) {
    if (e.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH &&
        e.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY) {
        return;
    }
    // Review-3 F1: the member's identity is the storage slot checked, never the parameter's
    // descriptor, which a native caller may leave null or point at another parameter's spec.
    for (const auto& [name, slot] :
         {std::pair<const char*, const OptionalParameter*>{
              "setup_polarization_coefficient", &e.instrument.setup_polarization_coefficient},
          std::pair<const char*, const OptionalParameter*>{
              "setup_monochromator_twotheta", &e.instrument.setup_monochromator_twotheta},
          std::pair<const char*, const OptionalParameter*>{"setup_wavelength_2",
                                                           &e.instrument.setup_wavelength_2},
          std::pair<const char*, const OptionalParameter*>{
              "setup_wavelength_2_to_1_ratio", &e.instrument.setup_wavelength_2_to_1_ratio}}) {
        if (!*slot) {
            continue;
        }
        const Parameter& p = **slot;
        if (p.value != 0.0 || p.free || p.uncertainty.has_value() || p.start_value.has_value()) {
            throw std::invalid_argument(
                "experiment '" + e.name + "' carries _instrument." + name +
                (p.free ? " (free)" : "") +
                " but is not an X-ray constant-wavelength experiment — the " +
                (std::string(name).starts_with("setup_wavelength_2") ? "K-alpha doublet"
                                                                     : "monochromator polarization") +
                " is X-ray CW only: reset it to 0 and fixed, or declare the experiment X-ray CW");
        }
    }
}

// A single crystal's measured reflections as crysta reads them.
crysta::ReflectionFile reflection_file(const ExperimentBase& e) {
    if (!e.reflections) {
        throw std::invalid_argument("experiment '" + e.name + "' holds no single-crystal reflections");
    }
    const ReflnDataBase& measured = *e.reflections;
    crysta::ReflectionFile rows;
    rows.index_h = measured.index_h;
    rows.index_k = measured.index_k;
    rows.index_l = measured.index_l;
    rows.intensity = measured.intensity_meas;
    rows.sigma = measured.intensity_meas_su;
    rows.wavelength = measured.wavelength;
    return rows;
}

crysta::BeamModeEnum single_crystal_kind(const ExperimentBase& e) {
    return e.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH ? crysta::BeamModeEnum::ConstantWavelength
                                                                         : crysta::BeamModeEnum::TimeOfFlight;
}

// Why crysta refuses the first single crystal's reflection table (a column without one value per reflection), or
// empty. A calculation asks it before anything is cleared, so a refused table leaves every computed column as it
// was.
std::string reflection_refusal(const Project& project) {
    for (const auto& bank_item : project.experiments) {
        const ExperimentBase& bank = *bank_item;
        if (!bank.reflections) {
            continue;
        }
        crysta::BraggPdExperiment scratch = crysta::single_crystal_experiment(single_crystal_kind(bank));
        scratch.name = bank.name;
        try {
            crysta::set_measured_reflections(scratch, reflection_file(bank));
        } catch (const std::invalid_argument& error) {
            return error.what();
        }
    }
    return {};
}

// A single crystal crosses as crysta's single-crystal form: its wavelength (constant wavelength),
// extinction, linked structures and measured reflections.
crysta::BraggPdExperiment to_crysta_single_crystal(const ExperimentBase& e) {
    const bool cw = e.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH;
    crysta::BraggPdExperiment built = crysta::single_crystal_experiment(single_crystal_kind(e));
    built.name = e.name;
    built.beam_mode = crossed(crysta::TokenField::BeamMode, built,
                              e.experiment_type.beam_mode ? token(*e.experiment_type.beam_mode) : std::string());
    built.radiation_probe = crossed(crysta::TokenField::RadiationProbe, built,
                                    e.experiment_type.radiation_probe ? token(*e.experiment_type.radiation_probe)
                                                                      : std::string());
    built.scattering_type = crossed(crysta::TokenField::ScatteringType, built,
                                    e.experiment_type.scattering_type ? token(*e.experiment_type.scattering_type)
                                                                      : std::string());
    built.neutron_scattering_length = crossed(crysta::TokenField::NeutronScatteringLength, built,
                                              e.neutron_scattering_length.value_or(""));
    // ADR-0054: the description crosses as declared, so a save writes it back.
    built.dimensionality =
        crossed(crysta::TokenField::Dimensionality, built, e.experiment_type.dimensionality);
    built.polarisation = crossed(crysta::TokenField::Polarisation, built, e.experiment_type.polarisation);
    built.instrument_name = e.instrument.name;
    built.facility = e.instrument.facility;
    built.dataset_weight = e.dataset_weight;
    if (cw) {
        if (!e.instrument.setup_wavelength) {
            throw std::invalid_argument("single crystal '" + e.name + "' declares no wavelength");
        }
        built.instrument[0] = param(*e.instrument.setup_wavelength, crysta::INSTRUMENT, "setup_wavelength");
    }
    // After the wavelength: crysta reads a value written after the declaration as supplied (ADR-0140).
    built.unknown_items = unknown_items_of(e);
    built.extinction_type = crossed(crysta::TokenField::ExtinctionType, built, e.extinction.type.value_or("none"));
    built.extinction_model = crossed(crysta::TokenField::ExtinctionModel, built,
                                     e.extinction.mosaic_distribution.value_or("gaussian"));
    built.reflns_threshold_sigma = e.reflns_threshold_sigma;
    built.reflns_threshold_basis = e.reflns_threshold_basis;
    // Which reflections a fit uses: the exclusions by range and by indices, the merge mode and the absences.
    built.reflns_merge = e.reflns_merge;
    built.reflns_absences = e.reflns_absences;
    {
        std::vector<crysta::ExcludedRegion> regions;
        regions.reserve(e.excluded_regions.size());
        for (const auto& region : e.excluded_regions) {
            regions.emplace_back(region->first.get(), region->second.get());
            regions.back().id = region->id.value();
            regions.back().axis = region->axis.value();
        }
        built.excluded_regions = regions;
        std::vector<crysta::ExcludedReflection> omitted;
        omitted.reserve(e.excluded_reflections.size());
        for (const auto& row : e.excluded_reflections) {
            omitted.emplace_back(row->index_h.get(), row->index_k.get(), row->index_l.get());
            omitted.back().id = row->id.value();
        }
        built.excluded_reflections = omitted;
        built.admission = e.admission;
    }
    // A linked reflection file crosses as a powder's linked file does, so a save writes the link, not the rows.
    built.data_file = e.data_file;
    built.data_path = e.data_path;
    built.collection_id = e.collection_id;
    built.data_digest = e.data_digest;
    built.data_url = e.data_url;
    built.data_bytes = e.data_bytes;
    built.data_blocks_digest = e.data_blocks_digest;
    built.data_blocks = e.data_blocks;
    built.data_member = e.data_member;
    built.data_file_count = e.data_file_count;
    if (e.extinction.domain_radius) {
        built.extinction[0] = param(*e.extinction.domain_radius, crysta::CORRECTION, "domain_radius");
    }
    if (e.extinction.mosaic_spread) {
        built.extinction[1] = param(*e.extinction.mosaic_spread, crysta::CORRECTION, "mosaic_spread");
    }
    if (e.extinction.crystal_radius) {
        built.extinction[2] = param(*e.extinction.crystal_radius, crysta::CORRECTION, "crystal_radius");
    }
    if (e.extinction.coefficient) {
        built.extinction[3] = param(*e.extinction.coefficient, crysta::CORRECTION, "coefficient");
    }
    std::size_t slot = 4;
    for (const auto& [name, term] :
         {std::pair{"coefficient_11", &e.extinction.coefficient_11}, std::pair{"coefficient_22", &e.extinction.coefficient_22},
          std::pair{"coefficient_33", &e.extinction.coefficient_33}, std::pair{"coefficient_12", &e.extinction.coefficient_12},
          std::pair{"coefficient_13", &e.extinction.coefficient_13}, std::pair{"coefficient_23", &e.extinction.coefficient_23}}) {
        if (*term) {
            built.extinction[slot] = param(**term, crysta::CORRECTION, name);
        }
        ++slot;
    }
    std::vector<crysta::LinkedStructure> links;
    for (const auto& link : e.linked_structures) {
        links.emplace_back(link->structure_id.value(), param(link->scale, crysta::SCALE, "scale"),
                           link->enabled.get());
    }
    built.linked_structures.assign(links);
    crysta::set_measured_reflections(built, reflection_file(e));
    // A data-free single crystal's resolution limit, which crysta generates its reflections up to. It
    // follows the reflections, whose setter clears it.
    built.sin_theta_over_lambda_max = e.sin_theta_over_lambda_max;
    return crysta::BraggPdExperiment(built);  // a copy: an experiment never moves
}

crysta::BraggPdExperiment to_crysta_experiment(const ExperimentBase& e, bool for_relations) {
    check_resolution_table(e, "experiment " + e.name.value());
    if (e.reflections) {
        return to_crysta_single_crystal(e);
    }
    require_polarization_family(e);
    if (e.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH) {
        return to_crysta_cwl_experiment(e, for_relations);
    }
    crysta::TofJorgensenExperiment builder;
    builder.alpha0(state(e.peak.rise_alpha_0))
        .alpha1(state(e.peak.rise_alpha_1))
        .beta0(state(e.peak.decay_beta_0))
        .beta1(state(e.peak.decay_beta_1))
        .sigma0(state(e.peak.broad_gauss_sigma_0))
        .sigma1(state(e.peak.broad_gauss_sigma_1))
        .sigma2(state(e.peak.broad_gauss_sigma_2))
        // The size and strain terms are each phase's: the sample-broadening rows below carry them.
        .size_g(crysta::ParameterState{})
        .strain_g(crysta::ParameterState{})
        .gamma0(state(e.peak.broad_lorentz_gamma_0))
        .gamma1(state(e.peak.broad_lorentz_gamma_1))
        .gamma2(state(e.peak.broad_lorentz_gamma_2))
        .size_l(crysta::ParameterState{})
        .strain_l(crysta::ParameterState{})
        .zero(state(e.instrument.calib_d_to_tof_offset))
        .dtt1(state(e.instrument.calib_d_to_tof_linear))
        .dtt2(state(e.instrument.calib_d_to_tof_quadratic))
        .d_to_tof_reciprocal(state(e.instrument.calib_d_to_tof_reciprocal))
        .scale(state(seed_scale(e)))
        .setup_twotheta_bank(e.instrument.setup_twotheta_bank.value)
        .cutoff_fwhm(e.peak.cutoff_fwhm);
    // Ikeda-Carpenter's kappa takes beta1's slot under its own tag. The declared profile decides which one the slot
    // holds, so a kappa missing on Ikeda-Carpenter, or left on another profile, is refused rather than read as the
    // other quantity.
    if (ikeda_carpenter_slot(e)) {
        builder.storage_kappa(state(*e.peak.storage_kappa));
    }

    std::vector<crysta::LineSegment> background;
    background.reserve(e.background.size());
    for (const auto& point : e.background) {
        background.emplace_back(point->position,
                                param(point->intensity, crysta::BACKGROUND, "intensity"));
        background.back().id = point->id.value();
    }
    builder.background(std::move(background));
    crysta::BraggPdExperiment built = builder.build();
    apply_post_build_fields(e, built);
    return crysta::BraggPdExperiment(built);  // a copy: an experiment never moves
}

crysta::BraggPdExperiment to_crysta_experiment(const ExperimentBase& e) {
    return to_crysta_experiment(e, false);
}

}  // namespace detail

namespace {

// One column crysta published, shared into edi's model — the same buffer.
template <typename T>
ComputedColumn<T> shared_column(const crysta::Column<T>& column) {
    return ComputedColumn<T>(column.buffer());
}

// `calc_status` crosses as its file and Python spelling (`incl` / `excl`, seam S4).
ComputedColumn<std::string> status_column(const crysta::Column<crysta::CalcStatus>& column) {
    auto tokens = std::make_shared<std::vector<std::string>>();
    tokens->reserve(column.size());
    for (const crysta::CalcStatus status : column) {
        tokens->emplace_back(crysta::calc_status_token(status));
    }
    return ComputedColumn<std::string>(std::move(tokens));
}

}  // namespace

namespace {
// The experiment node a handed-out data object came from, while it is still that node.
PdDataBase* live_source(const PdDataBase& object) noexcept {
    ExperimentBase* experiment = object.source.experiment();
    if (experiment == nullptr || !experiment->data.has_value() ||
        experiment->data->epoch.value() != object.source.node()) {
        return nullptr;
    }
    return &*experiment->data;
}

}  // namespace

void ExperimentBase::detach_data_source() noexcept {
    online::clear_data_link(*this);
}

void ExperimentBase::replace_powder_data(std::optional<PdDataBase> incoming) {
    if (incoming) {
        // Points without intensities are a calculation grid: they save as one, never as data.
        calculation_only = incoming->intensity_meas.get().empty();
        incoming->clear_computed();
        incoming->epoch = detail::Epoch();
    }
    data = std::move(incoming);
    refln.clear();
    if (!reflections) {
        detach_data_source();
    }
}

void PdDataBase::write_column(detail::Written<std::vector<double>> PdDataBase::* column,
                              std::vector<double> values) {
    if (PdDataBase* node = live_source(*this); node != nullptr && node != this) {
        ExperimentBase& experiment = *source.experiment();
        const bool changed = (node->*column).get() != values;
        node->*column = values;
        node->written = detail::Epoch();
        if (changed) {
            experiment.detach_data_source();
        }
        if (column == &PdDataBase::intensity_meas && !values.empty()) {
            experiment.calculation_only = false;
        }
    }
    this->*column = std::move(values);
    clear_computed();
    written = detail::Epoch();
}

void PdDataBase::write_axis(
    detail::Written<std::optional<std::vector<double>>> PdDataBase::* axis,
    std::optional<std::vector<double>> values) {
    if (PdDataBase* node = live_source(*this); node != nullptr && node != this) {
        const bool changed = (node->*axis).get() != values;
        node->*axis = values;
        node->written = detail::Epoch();
        if (changed) {
            source.experiment()->detach_data_source();
        }
    }
    this->*axis = std::move(values);
    clear_computed();
    written = detail::Epoch();
}

bool PdDataBase::computed_current() const {
    const PdDataBase* node = live_source(*this);
    return node != nullptr && node != this && source.experiment()->computed_current() &&
           node->d_spacing.buffer() == d_spacing.buffer() &&
           node->intensity_calc.buffer() == intensity_calc.buffer() &&
           node->intensity_bkg.buffer() == intensity_bkg.buffer() &&
           node->calc_status.buffer() == calc_status.buffer();
}

// The one geometry read. crysta computes; every column below is crysta's own buffer, shared.
StructureGeometry structure_geometry(const Structure& structure, const ViewWindow& window) {
    const crysta::Structure engine = to_crysta_structure(structure);
    crysta::ViewWindow engine_window;
    engine_window.min = window.min;
    engine_window.max = window.max;
    const crysta::StructureGeometry computed =
        crysta::compute_structure_geometry(engine, engine_window);
    StructureGeometry out;
    out.window = window;
    out.space_group_symop.operation_xyz = shared_column(computed.space_group_symop.operation_xyz);
    const crysta::ExpandedAtomSites& atoms = computed.expanded_atom_sites;
    const crysta::ExpandedAtomSiteMoments& moments = computed.expanded_atom_site_moments;
    out.expanded_atom_site_moments.atom_site_id = shared_column(moments.atom_site_id);
    out.expanded_atom_site_moments.site_symmetry = shared_column(moments.site_symmetry);
    out.expanded_atom_site_moments.crystalaxis_x = shared_column(moments.crystalaxis_x);
    out.expanded_atom_site_moments.crystalaxis_y = shared_column(moments.crystalaxis_y);
    out.expanded_atom_site_moments.crystalaxis_z = shared_column(moments.crystalaxis_z);
    out.expanded_atom_sites.atom_site_id = shared_column(atoms.atom_site_id);
    out.expanded_atom_sites.site_symmetry = shared_column(atoms.site_symmetry);
    out.expanded_atom_sites.fract_x = shared_column(atoms.fract_x);
    out.expanded_atom_sites.fract_y = shared_column(atoms.fract_y);
    out.expanded_atom_sites.fract_z = shared_column(atoms.fract_z);
    out.expanded_atom_sites.cartn_x = shared_column(atoms.cartn_x);
    out.expanded_atom_sites.cartn_y = shared_column(atoms.cartn_y);
    out.expanded_atom_sites.cartn_z = shared_column(atoms.cartn_z);
    out.expanded_atom_sites.occupancy = shared_column(atoms.occupancy);
    out.expanded_atom_sites.u_iso = shared_column(atoms.u_iso);
    out.expanded_atom_sites.cluster_id = shared_column(atoms.cluster_id);
    const crysta::GeomBonds& bonds = computed.geom_bond;
    out.geom_bond.expanded_atom_site_id_1 = shared_column(bonds.expanded_atom_site_id_1);
    out.geom_bond.expanded_atom_site_id_2 = shared_column(bonds.expanded_atom_site_id_2);
    out.geom_bond.atom_site_label_1 = shared_column(bonds.atom_site_label_1);
    out.geom_bond.atom_site_label_2 = shared_column(bonds.atom_site_label_2);
    out.geom_bond.site_symmetry_1 = shared_column(bonds.site_symmetry_1);
    out.geom_bond.site_symmetry_2 = shared_column(bonds.site_symmetry_2);
    out.geom_bond.distance = shared_column(bonds.distance);
    out.atom_sites_cartn_transform.matrix = computed.atom_sites_cartn_transform.matrix;
    out.atom_sites_cartn_transform.axes = computed.atom_sites_cartn_transform.axes;
    return out;
}

namespace {
// The project that holds `structure`, reached through its sites' link to their project (edi ADR-0024)
// and checked to hold this very structure; null otherwise.
Project* project_holding(const Structure& structure) {
    Project* project = static_cast<const detail::KeyedBase&>(structure.atom_sites).host();
    if (project == nullptr) {
        return nullptr;
    }
    for (const auto& item : project->structures) {
        if (item.get() == &structure) {
            return project;
        }
    }
    return nullptr;
}

// Before a geometry is computed for a project-owned structure, its relations set the coordinates and the
// cell, as a calculation sets them (edi ADR-0024). A relation that cannot hold, or a value outside its
// range, refuses the read with crysta's code and leaves the model as it was.
Project* relations_applied(const Structure& structure) {
    Project* project = project_holding(structure);
    if (project != nullptr) {
        refresh_relations(*project);
        complete_relations(*project);
    }
    return project;
}

// Whether a source's relations still hold for its holder, now owned by `live` (null: no project), edi
// ADR-0024. The owner must be the same project, or none both times, so a structure that moved, left
// or outlived its project is stale. The collections must be the same records, so a first row in a
// collection that had none, or a replaced collection, is a change; then their rows must encode equal.
// `now`: the live project's relations, for a caller that asks about several structures.
bool relations_unchanged(const Project* live, const std::shared_ptr<const detail::ProjectLink>& owner,
                         const std::shared_ptr<const detail::Membership>& aliases,
                         const std::shared_ptr<const detail::Membership>& constraints,
                         const std::string& relations, const std::string* now = nullptr) {
    if (live == nullptr) {
        return owner == nullptr;
    }
    return owner.get() == live->link().get() && aliases == live->aliases.record() &&
           constraints == live->constraints.record() &&
           (now != nullptr ? *now : detail::relation_inputs(live->aliases, live->constraints)) == relations;
}

// Structure::geometry_current for a structure of `project`, whose relations are `relations`.
bool geometry_current_in(const Project& project, const Structure& structure, const std::string& relations) {
    const std::shared_ptr<const detail::GeometrySource>& source = structure.geometry_source;
    return source != nullptr && detail::geometry_inputs(structure) == source->inputs &&
           relations_unchanged(&project, source->owner, source->aliases, source->constraints, source->relations,
                               &relations);
}

template <typename Source>
void record_relations(Source& source, const Project* project) {
    if (project != nullptr) {
        source.owner = project->link();
        source.aliases = project->aliases.record();
        source.constraints = project->constraints.record();
        source.relations = detail::relation_inputs(project->aliases, project->constraints);
    }
}

// Computes the structure's default-window geometry and records what it was computed from: with the
// project's declared relations when a project calculates it. A refusal leaves the structure with no
// geometry and rethrows.
void store_geometry(Structure& structure, const Project* project = nullptr) {
    structure.geometry = StructureGeometry{};
    structure.geometry_source.reset();
    // The inputs are read before the computation, so a write during it leaves the result stale.
    detail::GeometrySource source{detail::geometry_inputs(structure)};
    record_relations(source, project);
    structure.geometry = structure_geometry(structure, ViewWindow{});
    structure.geometry_source =
        std::make_shared<const detail::GeometrySource>(std::move(source));
}
}  // namespace

WindowGeometry window_geometry(const Structure& structure, const ViewWindow& window) {
    WindowGeometry out;
    // crysta's window check first, so a refused window applies no relation and writes nothing.
    crysta::ViewWindow checked;
    checked.min = window.min;
    checked.max = window.max;
    crysta::require_view_window(checked);
    const Project* project = relations_applied(structure);
    // The inputs are read before the computation, so a write during it leaves the result stale.
    detail::GeometrySource source{detail::geometry_inputs(structure)};
    record_relations(source, project);
    out.source = std::make_shared<const detail::GeometrySource>(std::move(source));
    out.geometry = structure_geometry(structure, window);
    return out;
}

bool window_geometry_current(const Structure& structure, const WindowGeometry& result) {
    const std::shared_ptr<const detail::GeometrySource>& source = result.source;
    return source != nullptr && detail::geometry_inputs(structure) == source->inputs &&
           relations_unchanged(project_holding(structure), source->owner, source->aliases,
                               source->constraints, source->relations);
}

double default_min_bond_distance_cutoff() {
    return crysta::Geom::kDefaultMinBondDistanceCutoff;
}
double default_bond_distance_inc() {
    return crysta::Geom::kDefaultBondDistanceInc;
}

ElementPair element_pair(std::string a, std::string b) {
    return crysta::element_pair(std::move(a), std::move(b));
}
std::string bond_element(const std::string& type_symbol) {
    return crysta::bond_element(type_symbol);
}
std::string bond_rule_refusal(const ElementPair& pair, const BondRule& rule) {
    return crysta::geom_bond_rule_refusal(pair, {rule.min_distance, rule.max_distance, rule.enabled});
}
std::pair<double, double> automatic_bond_range(const Geom& geom, const ElementPair& pair) {
    return crysta::automatic_bond_range(geom.min_bond_distance_cutoff->value_or(default_min_bond_distance_cutoff()),
                                        geom.bond_distance_inc->value_or(default_bond_distance_inc()), pair.first,
                                        pair.second);
}
std::vector<ElementPair> structure_element_pairs(const Structure& structure) {
    std::vector<std::string> types;
    for (const auto& site : structure.atom_sites) {
        types.push_back(site->type_symbol.value());
    }
    return crysta::element_pairs(types);
}
std::vector<BondPairRow> bond_pair_rows(const Structure& structure) {
    std::vector<BondPairRow> rows;
    std::set<ElementPair> listed;
    const auto add = [&](const ElementPair& pair) {
        BondPairRow row;
        row.pair = pair;
        std::tie(row.automatic_min, row.automatic_max) = automatic_bond_range(structure.geom, pair);
        const auto declared = structure.geom.bond_rules->find(pair);
        row.overridden = declared != structure.geom.bond_rules->end();
        row.rule = row.overridden ? declared->second : BondRule{row.automatic_min, row.automatic_max, true};
        rows.push_back(row);
        listed.insert(pair);
    };
    for (const ElementPair& pair : structure_element_pairs(structure)) add(pair);
    for (const auto& [pair, rule] : structure.geom.bond_rules.get()) {
        if (!listed.contains(pair)) add(pair);
    }
    return rows;
}

// crysta reads the method token: it is never compared as text here.
std::string calc_method_token(const Structure& structure) {
    return crysta::calc_method_token(crysta::calc_method_of(structure.calc_method.value()));
}

bool extracts_intensities(const Structure& structure) {
    return crysta::extracts_intensities(crysta::calc_method_of(structure.calc_method.value()));
}

IntensityCounts extracted_intensity_counts(const Project& project, const std::string& experiment) {
    std::map<std::string, crysta::CalcMethod> methods;
    for (const auto& structure : project.structures) {
        try {
            methods.emplace(datablock_key(structure->name, "structure"),
                            crysta::calc_method_of(structure->calc_method.value()));
        } catch (const std::exception&) {
            // a method crysta cannot read: its rows count in neither
        }
    }
    IntensityCounts counts;
    for (const auto& held : project.experiments) {
        if (!experiment.empty() && held->name.value() != experiment) continue;
        for (const auto& row : held->extracted_intensities) {
            const auto method = methods.find(datablock_key(row->structure_id, "structure"));
            if (method == methods.end()) continue;
            counts.pawley += method->second == crysta::CalcMethod::Pawley ? 1 : 0;
            counts.le_bail += method->second == crysta::CalcMethod::LeBail ? 1 : 0;
        }
    }
    return counts;
}

std::vector<std::array<int, 3>> extracted_intensity_keys(const Structure& structure,
                                                         const std::vector<std::array<int, 3>>& hkls) {
    const crysta::Structure built = to_crysta_structure(structure);
    std::vector<std::array<int, 3>> keys;
    keys.reserve(hkls.size());
    for (const std::array<int, 3>& hkl : hkls) {
        keys.push_back(crysta::extracted_intensity_key(built, hkl));
    }
    return keys;
}

bool Structure::geometry_current() const {
    const std::shared_ptr<const detail::GeometrySource>& source = geometry_source;
    return source != nullptr && detail::geometry_inputs(*this) == source->inputs &&
           relations_unchanged(project_holding(*this), source->owner, source->aliases, source->constraints,
                               source->relations);
}

const StructureGeometry& Structure::current_geometry() {
    if (!geometry_current()) {
        store_geometry(*this, relations_applied(*this));
    }
    return geometry;
}

const PdDataBase& PdDataBase::computed_for_read() const {
    static const PdDataBase none;
    const PdDataBase* node = live_source(*this);
    if (node == nullptr || node == this) {
        return none;
    }
    ExperimentBase* experiment = source.experiment();
    experiment->ensure_computed();
    return experiment->data.has_value() ? *experiment->data : none;
}

const PowderReflnDataBase& PowderReflnDataBase::computed_for_read() const {
    static const PowderReflnDataBase none;
    ExperimentBase* experiment = source.experiment();
    if (experiment == nullptr) {
        return none;
    }
    experiment->ensure_computed();
    return experiment->refln;
}

void ExperimentBase::ensure_computed() {
    if (computed_current()) {
        return;
    }
    const detail::KeyedBase* collection = name.owner();
    Project* project = collection != nullptr ? collection->host() : nullptr;
    if (project == nullptr) {
        throw std::invalid_argument("experiment '" + name.value() +
                                    "' is not held by a project, so its computed categories "
                                    "cannot be calculated; add it to a project first");
    }
    project->calculate();
}

bool PowderReflnDataBase::computed_current() const {
    const ExperimentBase* experiment = source.experiment();
    return experiment != nullptr && experiment->computed_current() &&
           experiment->refln.structure_id.buffer() == structure_id.buffer() &&
           experiment->refln.d_spacing.buffer() == d_spacing.buffer() &&
           experiment->refln.f_calc.buffer() == f_calc.buffer() &&
           experiment->refln.position.buffer() == position.buffer();
}

bool ExperimentBase::computed_current() const {
    const std::shared_ptr<const detail::ComputedSource>& source = computed_source;
    if (!source || !source->experiments || !source->structures) {
        return false;
    }
    // Still held by the collection it was calculated in: a copy, a removed row and a row of
    // another project are never current.
    if (!peak.row.attached() || peak.row.record() != source->experiments.get()) {
        return false;
    }
    // No editor transaction since.
    if (!source->edits || source->edits->epoch.value() != source->edits_at) {
        return false;
    }
    const auto* structures = dynamic_cast<const ItemVec<Structure>*>(source->structures->owner);
    const detail::KeyedBase* rows = name.owner();
    return structures != nullptr && detail::calculation_inputs(*structures, *this) == source->inputs &&
           relations_unchanged(rows != nullptr ? rows->host() : nullptr, source->owner, source->aliases,
                               source->constraints, source->relations);
}

namespace {
// refresh_relations, then apply_relations, on one converted copy of the project.
void settle_relations(Project& project, const SetAside& aside = {});
}  // namespace

void Project::calculate(DueEstimates due) {
    // A single crystal's reflection table is admitted before anything is touched: a refused one leaves every
    // computed column and the geometry as they were.
    if (const std::string why = detail::reflection_refusal(*this); !why.empty()) {
        throw std::invalid_argument(why);
    }
    detail::require_shared_names(*this);
    if (due == DueEstimates::Run) {
        refresh_background_estimates(*this);  // ADR-0040: auto background mode re-estimates first
    }
    // The reference shape (diffraction-lib Analysis.calculate): no arguments — every input is
    // read from the model (grid = the data node's engaged axis, bank angle and
    // cutoff = the experiment's declared values, scattering = the structure's declared map or the
    // built-in table), and the output lands in the model too.
    //
    // Edi computes none of it. One engine project carries every bank; crysta's current-result
    // path calculates them together and publishes all or none, and edi shares the published
    // columns into its model, each bank with the record of what it was calculated from
    // (ExperimentBase::computed_current). A refusal clears every bank's computed
    // categories: no earlier result may stay readable beside a model the
    // calculation refused.
    const auto clear_banks = [this] {
        for (auto& bank_item : experiments) {
            if (bank_item->data.has_value()) {
                bank_item->data->clear_computed();
            }
            if (bank_item->reflections.has_value()) {
                bank_item->reflections->clear_computed();
            }
            bank_item->refln.clear();
            bank_item->computed_source.reset();
        }
    };
    const SetAside aside = set_aside(*this);
    try {
        // Every dependent at its relation's value before anything reads it, the geometry included, by
        // crysta's applier; relations that cannot hold refuse the calculation with crysta's code and
        // leave no computed category, as crysta's own calculation does.
        settle_relations(*this, aside);
    } catch (...) {
        clear_banks();
        for (const auto& structure_item : structures) {
            structure_item->geometry = StructureGeometry{};
            structure_item->geometry_source.reset();
        }
        throw;
    }
    // Every structure's computed geometry is part of a calculation. Its own refusal — a `geom`
    // value out of range, a site the one-digit symmetry code cannot reach — leaves that structure
    // without geometry and does not stop the pattern, as in crysta: a geometry read raises it by
    // name.
    const std::string relations = aside.empty() ? std::string() : detail::relation_inputs(aliases, constraints);
    for (std::size_t at = 0; at < structures.size(); ++at) {
        const auto& structure_item = structures[at];
        // A structure left out keeps the geometry computed from it as it is.
        if (aside.holds(at) && geometry_current_in(*this, *structure_item, relations)) continue;
        try {
            store_geometry(*structure_item, this);
        } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch) — see above
        }
    }
    try {
        publish_calculation(due);
    } catch (...) {
        clear_banks();
        throw;
    }
    remember_calculated(*this, aside);
}

namespace {
// The engine experiments a calculation runs on: one per bank, each with its data node. Shared by
// calculate() and the parity dump, so the dump is of the very model a
// calculation reads.
// `data_required` false lets a powder bank without a data node cross as calculation only, for work that reads
// data only where an experiment has some (the scale start after a method switch).
BuiltExperiments calculation_banks(const ItemVec<BraggPdExperiment>& experiments, bool data_required = true) {
    BuiltExperiments banks;
    banks.reserve(experiments.size());
    for (const auto& bank_item : experiments) {
        const BraggPdExperiment& bank = *bank_item;
        if (bank.reflections.has_value()) {  // a single crystal: its reflections cross with it
            build_on_heap(banks, bank);
            continue;
        }
        if (!bank.data.has_value() && !data_required) {
            build_on_heap(banks, bank).calculation_only = true;
            continue;
        }
        if (!bank.data.has_value()) {
            throw std::invalid_argument(
                "edi calculate: experiment carries no data node — a loaded project always has "
                "one (measured data or a _data_range grid); assign a data node first");
        }
        crysta::BraggPdExperiment& built = build_on_heap(banks, bank);
        built.data = crysta::PdDataBase(bank.data->axis(), bank.data->intensity_meas.get(),
                                        bank.data->intensity_meas_su.get());
    }
    return banks;
}

crysta::BeamModeEnum crysta_kind(BeamModeEnum mode) {
    return mode == BeamModeEnum::CONSTANT_WAVELENGTH ? crysta::BeamModeEnum::ConstantWavelength
                                                     : crysta::BeamModeEnum::TimeOfFlight;
}
}  // namespace

namespace {

// The whole model as one engine project, for its relations: the structure, every bank (no data
// needed) and the declared aliases and constraints.
struct RelationProject {
    BuiltExperiments banks;
    std::unique_ptr<crysta::Project> project;
};

RelationProject relation_project(const Project& model, const SetAside& aside = {}) {
    RelationProject converted;
    // Every structure of the project (its phases), so each one's relations are compiled.
    std::vector<crysta::Structure> structures = to_crysta_structures(model, false, aside);
    converted.banks.reserve(model.experiments.size());
    for (const auto& bank_item : model.experiments) {
        crysta::BraggPdExperiment& built = build_on_heap(converted.banks, *bank_item, true);
        // crysta's project needs every bank to link a structure. A bank with no link has no scale
        // of its own, so here it links the first structure, disabled, under a scale no edi parameter
        // names: the link reads nothing.
        if (bank_item->linked_structures.empty() && !structures.empty()) {
            built.linked_structures.assign(std::vector<crysta::LinkedStructure>{crysta::LinkedStructure(
                structures.front().name.value(), param(Parameter{}, crysta::SCALE, "scale"), false)});
        }
    }
    converted.project =
        std::make_unique<crysta::Project>(std::move(structures), experiment_list(converted.banks));
    fill_crysta_relations(model, *converted.project, aside);
    // Each dependent marked and at its relation's value, so a derived value composes it through the
    // relation instead of reading it as an input of its own. Relations that cannot hold leave it as
    // written; a calculation refuses them.
    try {
        // The model already warned that a dependent's free flag is ignored; this copy drops it quietly.
        const crysta::RelationGraph graph = crysta::compile_relations(*converted.project, false);
        for (const crysta::Relation& relation : graph.relations()) {
            relation.target->set_free(false);
        }
        crysta::apply_relations(*converted.project, false);
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch)
    }
    return converted;
}

}  // namespace

namespace {

// The structure `link` names in the project that holds it, or null.
const Structure* linked_structure_of(const LinkedStructure& link) {
    const detail::Membership* membership = link.row.record();
    const detail::KeyedBase* owner = membership != nullptr ? membership->owner : nullptr;
    const Project* model = owner != nullptr ? owner->host() : nullptr;
    if (model == nullptr) {
        return nullptr;
    }
    for (const auto& structure : model->structures) {
        if (structure->name.value() == link.structure_id.value() ||
            (link.structure_id.value().empty() && model->structures.size() == 1)) {
            return structure.get();
        }
    }
    return nullptr;
}

// The reflections each experiment's fit admits: the engine's admission as the fit starts.
using Admissions = std::vector<std::shared_ptr<const crysta::SingleCrystalReduction>>;

// The reflections the single-crystal residual just admitted on the engine, one entry per experiment.
Admissions residual_admissions(const crysta::Project& engine) {
    Admissions admitted;
    for (const auto& experiment : engine.experiments) admitted.push_back(experiment.admission.get());
    return admitted;
}

// The fit's record counts the reflections the fit admitted, at whatever cell the fit ended on.
void admit_for_record(crysta::Project& engine, const Admissions& admitted) {
    for (std::size_t i = 0; i < engine.experiments.size() && i < admitted.size(); ++i)
        engine.experiments[i].admission = admitted[i];
}

// After the record is written: each experiment keeps its fit's population with its share of the record.
void keep_admission(Project& project, const crysta::Project& engine, const Admissions& admitted) {
    for (const auto& experiment : project.experiments) {
        for (std::size_t i = 0; i < engine.experiments.size() && i < admitted.size(); ++i) {
            if (engine.experiments[i].name == experiment->name.value()) experiment->admission = admitted[i];
        }
    }
}

}  // namespace

bool links_magnetic_structure(const LinkedStructure& link) {
    const Structure* structure = linked_structure_of(link);
    return structure != nullptr && structure->atom_site_moment.size() != 0;
}

namespace {
// The experiment holding `link`, or null when no project holds it.
const ExperimentBase* experiment_of(const LinkedStructure& link) {
    const detail::Membership* membership = link.row.record();
    const detail::KeyedBase* owner = membership != nullptr ? membership->owner : nullptr;
    const Project* model = owner != nullptr ? owner->host() : nullptr;
    if (model == nullptr) {
        return nullptr;
    }
    for (const auto& item : model->experiments) {
        if (static_cast<const detail::KeyedBase*>(&item->linked_structures) == owner) {
            return item.get();
        }
    }
    return nullptr;
}

bool single_crystal(const ExperimentBase& experiment) {
    return experiment.experiment_type.effective_sample_form() != SampleFormEnum::POWDER;
}
}  // namespace

std::optional<std::string> magnetic_d_limit_refusal(const LinkedStructure& link) {
    const ExperimentBase* experiment = experiment_of(link);
    if (experiment != nullptr && single_crystal(*experiment)) {
        return "the magnetic d limit applies to powder patterns, not to a single crystal";
    }
    return std::nullopt;
}

bool takes_magnetic_d_limit(const LinkedStructure& link) {
    const ExperimentBase* experiment = experiment_of(link);
    return experiment != nullptr && !single_crystal(*experiment) && links_magnetic_structure(link);
}

namespace {
// A d crysta reads from `link`'s structure and measured powder pattern; absent without them.
template <typename Read>
std::optional<double> measured_range_d(const LinkedStructure& link, Read read) {
    const ExperimentBase* experiment = experiment_of(link);
    if (experiment == nullptr || single_crystal(*experiment) || !experiment->data || !links_magnetic_structure(link)) {
        return std::nullopt;
    }
    try {
        crysta::BraggPdExperiment converted = detail::to_crysta_experiment(*experiment, false);
        converted.data = crysta::PdDataBase(experiment->data->axis(), experiment->data->intensity_meas.get(),
                                            experiment->data->intensity_meas_su.get());
        return read(to_crysta_structure(*linked_structure_of(link)), converted);
    } catch (const std::exception&) {  // an experiment crysta refuses has no range
        return std::nullopt;
    }
}
}  // namespace

std::optional<double> smallest_measured_d(const LinkedStructure& link) {
    // crysta's own generator span: a manual d there keeps every reflection the pattern paints.
    return measured_range_d(link, [](const crysta::Structure& structure, const crysta::BraggPdExperiment& experiment) {
        return crysta::smallest_measured_d(structure, experiment);
    });
}

std::optional<double> measured_d_min(const LinkedStructure& link) {
    return measured_range_d(link, [](const crysta::Structure& structure, const crysta::BraggPdExperiment& experiment) {
        return crysta::measured_d_min(structure, experiment);
    });
}

std::optional<MagneticReflectionCount> magnetic_reflection_count(const LinkedStructure& link) {
    const ExperimentBase* experiment = experiment_of(link);
    if (experiment == nullptr || single_crystal(*experiment) || !experiment->data || !links_magnetic_structure(link)) {
        return std::nullopt;
    }
    try {
        crysta::BraggPdExperiment converted = detail::to_crysta_experiment(*experiment, false);
        converted.data = crysta::PdDataBase(experiment->data->axis(), experiment->data->intensity_meas.get(),
                                            experiment->data->intensity_meas_su.get());
        const std::optional<crysta::MagneticReflectionCount> count =
            crysta::magnetic_reflection_count(to_crysta_structure(*linked_structure_of(link)), converted);
        if (!count) {
            return std::nullopt;
        }
        return MagneticReflectionCount{count->kept, count->all};
    } catch (const std::exception&) {  // an experiment crysta refuses has no count
        return std::nullopt;
    }
}

std::optional<double> manual_start_d(const LinkedStructure& link) {
    if (const std::optional<double> derived = derived_magnetic_d_min(link)) {
        return derived;
    }
    return smallest_measured_d(link);
}

std::optional<double> magnetic_d_min_in_use(const LinkedStructure& link) {
    // A single crystal lists its measured reflections: no limit applies.
    if (const ExperimentBase* experiment = experiment_of(link); experiment != nullptr && single_crystal(*experiment)) {
        return std::nullopt;
    }
    // A typed d is the link's own, so it reads also when the link is no longer held by its project.
    if (link.magnetic_d_min_mode.value() == "manual") {
        return link.magnetic_d_min.get();
    }
    if (link.magnetic_d_min_mode.value() == "full") {
        return std::nullopt;  // every reflection
    }
    return derived_magnetic_d_min(link);
}

std::optional<double> derived_magnetic_d_min(const LinkedStructure& link) {
    if (!links_magnetic_structure(link)) {
        return std::nullopt;
    }
    try {
        const double d = crysta::automatic_magnetic_d_min(to_crysta_structure(*linked_structure_of(link)));
        return d > 0.0 ? std::optional<double>(d) : std::nullopt;
    } catch (const std::exception&) {  // a structure crysta refuses derives nothing
        return std::nullopt;
    }
}

// The model's relations as crysta's project with the correlations between scales the last fit stored, by the unique
// names crysta resolves.
namespace {
RelationProject fraction_project(const Project& model) {
    RelationProject converted = relation_project(model);
    std::vector<crysta::FitParameterCorrelation> rows;
    for (const auto& row : model.fit_result.correlations) {
        crysta::FitParameterCorrelation& copy = rows.emplace_back();
        copy.id = row->id.value();
        copy.parameter_unique_name_i = row->parameter_unique_name_i.value();
        copy.parameter_unique_name_j = row->parameter_unique_name_j.value();
        copy.correlation = row->correlation.get();
        copy.file_path = row->file_path.value();
    }
    converted.project->fit_result.correlations.assign(rows);
    return converted;
}
}  // namespace

std::optional<WeightFraction> weight_fraction(const LinkedStructure& link) {
    const detail::Membership* membership = link.row.record();
    const detail::KeyedBase* owner = membership != nullptr ? membership->owner : nullptr;
    const Project* model = owner != nullptr ? owner->host() : nullptr;
    if (model == nullptr) {
        return std::nullopt;
    }
    std::size_t index = 0;
    bool found = false;
    for (const auto& item : model->experiments) {
        if (static_cast<const detail::KeyedBase*>(&item->linked_structures) == owner) {
            found = true;
            break;
        }
        ++index;
    }
    if (!found) {
        return std::nullopt;
    }
    RelationProject converted = fraction_project(*model);
    const std::optional<crysta::WeightFraction> fraction = crysta::weight_fraction(
        *converted.project, converted.project->experiments[index], link.structure_id.value());
    if (!fraction) {
        return std::nullopt;
    }
    return WeightFraction{fraction->value, fraction->uncertainty};
}

std::vector<std::optional<WeightFraction>> weight_fractions(const Project& model, std::size_t experiment) {
    if (experiment >= model.experiments.size()) throw std::invalid_argument("the project has no such experiment");
    const auto& links = model.experiments[experiment]->linked_structures;
    std::vector<std::optional<WeightFraction>> out(links.size());
    RelationProject converted = fraction_project(model);
    crysta::Project& project = *converted.project;
    // The seeds' covariance once for every link, not once per link.
    std::optional<crysta::SeedCovariance> sigma;
    for (std::size_t i = 0; i < links.size(); ++i) {
        try {
            if (!sigma) sigma = crysta::seed_covariance(project);
            const std::optional<crysta::WeightFraction> fraction = crysta::weight_fraction(
                project, project.experiments[experiment], links[i]->structure_id.value(), *sigma);
            if (fraction) out[i] = WeightFraction{fraction->value, fraction->uncertainty};
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — that link shows no fraction
        }
    }
    return out;
}

namespace {
// The model's relations as crysta's project, with the held fit's correlations, so crysta's seed
// covariance reads what the fit left (crysta's rule for an undefined s.u.).
// Without a held fit the stored pairs still correlate the supplied s.u. (crysta reads them so too).
RelationProject relation_project_with_fit(const Project& model) {
    RelationProject converted = relation_project(model);
    std::vector<crysta::FitParameterCorrelation> rows;
    for (const auto& row : model.fit_result.correlations) {
        crysta::FitParameterCorrelation& copy = rows.emplace_back();
        copy.id = row->id.value();
        copy.parameter_unique_name_i = row->parameter_unique_name_i.value();
        copy.parameter_unique_name_j = row->parameter_unique_name_j.value();
        copy.correlation = row->correlation.get();
        copy.file_path = row->file_path.value();
    }
    converted.project->fit_result.correlations.assign(rows);
    if (model.fit_result.held()) {
        converted.project->fit_result.result_kind = std::string("held");  // a fit is held
    }
    return converted;
}
}  // namespace

std::vector<CrystalliteQuantity> crystallite_values(const Project& project, const ExperimentBase& experiment,
                                                    const std::string& structure_id) {
    const auto experiment_key = datablock_key(experiment.name, "experiment");
    const auto structure_key = datablock_key(structure_id, "structure");
    RelationProject converted = relation_project_with_fit(project);
    std::vector<CrystalliteQuantity> out;
    for (const crysta::DerivedValue& value : crysta::derived_values(*converted.project)) {
        if (value.category == crysta::microstructure::kShapeLoop && datablock_key(value.datablock, "experiment") == experiment_key &&
            datablock_key(value.row, "structure") == structure_key) {
            out.push_back({value.item, value.value, value.uncertainty});
        }
    }
    return out;
}

std::vector<std::array<double, 4>> apparent_size_uncertainties(const Project& project, const ExperimentBase& experiment,
                                                               const std::string& structure_id,
                                                               const std::vector<std::array<int, 3>>& hkl) {
    std::size_t index = 0;
    for (const auto& held : project.experiments) {
        if (held.get() == &experiment) break;
        ++index;
    }
    std::vector<std::array<double, 4>> out;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    if (index >= project.experiments.size()) return std::vector<std::array<double, 4>>(hkl.size(), {nan, nan, nan, nan});
    RelationProject converted = relation_project_with_fit(project);
    for (const crysta::ApparentSize& su :
         crysta::apparent_size_uncertainties(*converted.project, index, structure_id, hkl)) {
        out.push_back({su.lvol, su.larea, su.apparent, su.strain});
    }
    return out;
}

std::vector<ReflectionWidth> reflection_widths(const Project& project, const ExperimentBase& experiment,
                                               const std::string& structure_id,
                                               const std::vector<std::array<int, 3>>& hkl,
                                               const std::vector<double>& d_spacing) {
    std::size_t index = 0;
    for (const auto& held : project.experiments) {
        if (held.get() == &experiment) break;
        ++index;
    }
    if (index >= project.experiments.size()) return {};
    RelationProject converted = relation_project(project);
    const crysta::BraggPdExperiment& built = converted.project->experiments.at(index);
    const auto key = datablock_key(structure_id, "structure");
    for (const crysta::LinkedStructure& link : built.linked_structures) {
        if (!link.enabled.get() || datablock_key(link.structure_id.value(), "structure") != key) continue;
        const crysta::Structure* structure = crysta::linked_structure_of(*converted.project, built, link);
        if (structure == nullptr) return {};
        std::vector<ReflectionWidth> out;
        for (const crysta::ReflectionWidth& width : crysta::reflection_widths(*structure, built, hkl, d_spacing)) {
            out.push_back({width.gauss, width.lorentz, width.fwhm, width.valid, width.second, width.second_shift,
                           width.second_valid});
        }
        return out;
    }
    return {};
}

std::array<double, 81> moment_input_covariance(const Project& model, std::size_t structure,
                                               const std::string& site) {
    RelationProject converted = relation_project_with_fit(model);
    return crysta::moment_input_covariance(*converted.project, structure, site);
}

void check_spherical_moments(const Structure& structure) {
    const crysta::Structure native = to_crysta_structure(structure);
    for (const crysta::AtomSiteMoment& moment : native.atom_site_moment) {
        if (moment.spherical_form.get()) (void)crysta::spherical_moment_map(native, moment);
    }
}

bool follow_spherical_moments(Structure& structure) {
    const Cell& cell = structure.cell;
    const std::array<double, 6> lengths{cell.length_a.value,    cell.length_b.value,   cell.length_c.value,
                                        cell.angle_alpha.value, cell.angle_beta.value, cell.angle_gamma.value};
    bool changed = false;
    for (const auto& item : structure.atom_site_moment) {
        AtomSiteMoment& moment = *item;
        if (!moment.spherical_form.get()) continue;
        const std::array<double, 3> components = crysta::moment_crystal_axis(
            lengths, crysta::moment_from_spherical({moment.spherical_modulus.value.get(), moment.spherical_polar.value.get(),
                                                    moment.spherical_azimuthal.value.get()}));
        Parameter* const targets[3] = {&moment.crystalaxis_x, &moment.crystalaxis_y, &moment.crystalaxis_z};
        for (std::size_t k = 0; k < 3; ++k) {
            if (targets[k]->value.get() != components[k]) {
                targets[k]->value = components[k];
                changed = true;
            }
        }
    }
    return changed;
}

SphericalMoment spherical_moment(const AtomSiteMoment& moment) {
    const detail::KeyedBase* owner = moment.id.owner();
    const Structure* structure = owner != nullptr ? owner->holder() : nullptr;
    if (structure == nullptr) {
        throw std::invalid_argument("the moment belongs to no structure, so its spherical form has no cell");
    }
    const auto quantity = [](const crysta::DerivedQuantity& value) {
        return DerivedQuantity{value.value, value.uncertainty};
    };
    const Project* model = owner->host();
    if (model != nullptr) {
        std::size_t index = 0;
        for (const auto& held : model->structures) {
            if (held.get() == structure) {
                break;
            }
            ++index;
        }
        RelationProject converted = relation_project_with_fit(*model);
        if (index < converted.project->structures.size()) {
            const crysta::Structure& engine = converted.project->structures.at(index);
            for (const crysta::AtomSiteMoment& row : engine.atom_site_moment) {
                if (row.site_id.value() == moment.id.value()) {
                    const crysta::SphericalMoment form =
                        crysta::spherical_moment(converted.project.get(), engine, row);
                    return {quantity(form.modulus), quantity(form.polar), quantity(form.azimuth)};
                }
            }
        }
    }
    // No project: the components' s.u. taken as uncorrelated, as crysta does for a lone structure.
    const Cell& cell = structure->cell;
    const std::array<double, 6> lengths{cell.length_a.value,    cell.length_b.value,   cell.length_c.value,
                                        cell.angle_alpha.value, cell.angle_beta.value, cell.angle_gamma.value};
    const std::array<double, 3> components{moment.crystalaxis_x.value, moment.crystalaxis_y.value,
                                           moment.crystalaxis_z.value};
    const std::array<double, 3> form = crysta::moment_spherical(crysta::moment_cartesian(lengths, components));
    const std::array<double, 3> su_in{moment.crystalaxis_x.uncertainty.get().value_or(0.0),
                                      moment.crystalaxis_y.uncertainty.get().value_or(0.0),
                                      moment.crystalaxis_z.uncertainty.get().value_or(0.0)};
    std::array<std::optional<double>, 3> su{};
    if (su_in[0] != 0.0 || su_in[1] != 0.0 || su_in[2] != 0.0) {
        const std::array<double, 3> uncorrelated = crysta::moment_spherical_su(lengths, components, su_in);
        for (std::size_t k = 0; k < 3; ++k) {
            if (std::isfinite(uncorrelated[k])) {
                su[k] = uncorrelated[k];
            }
        }
    }
    return {{form[0], su[0]}, {form[1], su[1]}, {form[2], su[2]}};
}

namespace {

// Uncertainties alone is a reopened fit's: its dependents' values are the ones it saved, and
// recomputing them would move each by round-off on every reopen.
enum class Completion : std::uint8_t { Values, ValuesAndUncertainties, Uncertainties };

// Every dependent of `converted` set from its relation by crysta's one applier, then copied onto
// the model by unique name: its value, and after a fit its e.s.d., keeping the one it held before
// the fit for undo (a dependent has no fit-start row, so nothing is written for it).
std::set<const Parameter*> copy_dependents(crysta::Project& converted, Project& model,
                                           Completion completion, bool from_file = false,
                                           const SetAside& aside = {}) {
    const crysta::RelationGraph relations = crysta::apply_relations(converted, false);
    std::map<std::string, Parameter*> by_name;
    for (const NamedSlot& slot : named_slots(model)) {
        by_name.emplace(slot.unique_name, slot.parameter);
    }
    // Refuse newly derived moments before copying any dependents. Older files keep their loader semantics.
    if (!from_file && detail::has_magnetic_moments(model)) {
        for (const crysta::Relation& relation : relations.relations()) {
            const auto found = by_name.find(relation.target_name);
            if (found != by_name.end() && found->second->value.get() != relation.target->value()) {
                check_moment_component(found->second->spec, relation.target->value());
            }
        }
    }
    // Which dependents a fitted seed moves (crysta's relation graph): one with no s.u. from crysta
    // is then undefined, never edi's present zero of a fixed value (crysta's rule for an undefined
    // s.u.); one no seed moves keeps edi's spelling.
    std::vector<bool> moved(relations.relations().size(), false);
    if (completion != Completion::Values) {
        const crysta::SeedCovariance sigma = crysta::seed_covariance(converted);
        const std::size_t n = sigma.seeds.size();
        const std::vector<double> rows = relations.derivatives(sigma.seeds);
        for (std::size_t r = 0; r < moved.size(); ++r) {
            for (std::size_t k = 0; k < n; ++k) {
                moved[r] = moved[r] || rows[(r * n) + k] != 0.0;
            }
        }
    }
    std::set<const Parameter*> dependents;
    std::size_t index = 0;
    for (const crysta::Relation& relation : relations.relations()) {
        const bool seeded = moved[index++];
        const auto found = by_name.find(relation.target_name);
        if (found == by_name.end()) {
            continue;
        }
        Parameter& target = *found->second;
        dependents.insert(&target);
        if (completion != Completion::Uncertainties && target.value.get() != relation.target->value()) {
            target.value = relation.target->value();
        }
        if (completion != Completion::Values) {
            target.start_uncertainty = target.uncertainty.get();
            // A present zero is edi's fixed value with no s.u.; crysta reads it as none, which is no change.
            if (relation.target->uncertainty().has_value() || seeded ||
                target.uncertainty.get() != std::optional<double>(0.0)) {
                target.uncertainty = relation.target->uncertainty();
            }
        }
    }
    // A Mode-based structure's values just written are the ones its amplitudes give: the family text written with
    // them names those amplitudes, so the two still agree (follow_mode_amplitudes).
    for (std::size_t i = 0; i < model.structures.size() && i < converted.structures.size(); ++i) {
        if (!aside.holds(i) && !model.structures[i]->mode_amplitudes.empty()) adopt_family_text(*model.structures[i], converted.structures.at(i));
    }
    return dependents;
}

Dependence dependence_of(crysta::Dependence source) {
    switch (source) {
        case crysta::Dependence::SymmetryFixed: return Dependence::SymmetryFixed;
        case crysta::Dependence::SymmetryTied: return Dependence::SymmetryTied;
        case crysta::Dependence::Constrained: return Dependence::Constrained;
        case crysta::Dependence::Independent: break;
    }
    return Dependence::Independent;
}

// crysta's wording for why a dependent's free flag is ignored.
std::string dependent_source(const crysta::Relation& relation) {
    switch (relation.source) {
        case crysta::Dependence::SymmetryFixed: return "fixed by symmetry";
        case crysta::Dependence::SymmetryTied: return "constrained by symmetry";
        case crysta::Dependence::Constrained: return "constrained by '" + relation.declared + "'";
        case crysta::Dependence::Independent: break;
    }
    return "independent";
}

// Every parameter's mark from crysta's graph; a dependent's free flag cleared, with crysta's warning
// when there is a sink to give it to. From a file, a constrained dependent's bracket with a nonzero s.u.
// is that s.u., not a free flag, so it goes without the warning.
void mark_dependents(Project& model, const crysta::RelationGraph& relations,
                     const WarningSink& warn, bool from_file = false, const SetAside& aside = {}) {
    std::set<const Parameter*> left;  // a structure left out keeps its marks
    for (std::size_t at = 0; at < model.structures.size(); ++at) {
        if (!aside.holds(at)) continue;
        for (const Parameter* parameter : model.structures[at]->parameters()) left.insert(parameter);
    }
    std::map<std::string, Parameter*> by_name;
    for (const NamedSlot& slot : named_slots(model)) {
        if (left.contains(slot.parameter)) continue;
        slot.parameter->dependence = Dependence::Independent;
        by_name.emplace(slot.unique_name, slot.parameter);
    }
    for (const crysta::Relation& relation : relations.relations()) {
        const auto found = by_name.find(relation.target_name);
        // ADR-0116: a shared group's generated tie, across experiments or a phase's copies (ADR-0129), leaves its
        // member independent, its free flag the group's.
        if (found == by_name.end() || relation.constraint_id.rfind("shared_tie_", 0) == 0 ||
            relation.constraint_id.rfind("phase_tie_", 0) == 0) {
            continue;
        }
        Parameter& target = *found->second;
        target.dependence = dependence_of(relation.source);
        if (target.free.get()) {
            target.free = false;
            const bool saved_su = from_file && relation.source == crysta::Dependence::Constrained &&
                                  target.uncertainty.get().value_or(0.0) != 0.0;
            if (warn && !saved_su) {
                warn("crysta.domain.dependent_free_ignored: parameter '" + relation.target_name + "' is " +
                     dependent_source(relation) + "; free = True is ignored and it stays dependent (cannot be fitted: " +
                     std::string(crysta::fit_reason(crysta::dependence_blocker(relation.source))) + ")");
            }
        }
    }
}

}  // namespace

std::string relation_problem(const Project& project) {
    if (project.structures.empty()) return {};
    try {
        const RelationProject converted = relation_project(project, set_aside(project));
        const std::vector<crysta::RelationProblem> problems = crysta::relation_problems(*converted.project);
        if (!problems.empty()) throw coded_refusal(problems);
    } catch (const std::exception& refusal) {
        return refusal.what();
    }
    return {};
}

std::vector<std::string> added_problems(std::vector<std::string> before, const std::vector<std::string>& after) {
    std::vector<std::string> added;
    for (const std::string& problem : after) {
        const auto kept = std::find(before.begin(), before.end(), problem);
        if (kept == before.end()) {
            added.push_back(problem);
        } else {
            before.erase(kept);
        }
    }
    return added;
}

std::vector<std::string> relation_problems(const Project& project) {
    if (project.structures.empty()) return {};
    std::vector<std::string> out;
    try {
        const RelationProject converted = relation_project(project);
        for (const crysta::RelationProblem& problem : crysta::relation_problems(*converted.project))
            out.push_back(problem.code + ": " + problem.message);
    } catch (const std::exception& refusal) {
        out.push_back(refusal.what());
    }
    return out;
}

namespace {
// The project converted, its relations checked and its dependents marked; none when it cannot be converted, which a
// calculation refuses.
std::optional<RelationProject> checked_relations(Project& project, const WarningSink& warn, bool from_file,
                                                 const SetAside& aside = {}) {
    if (project.structures.empty()) {
        return std::nullopt;
    }
    std::optional<RelationProject> converted;
    try {
        converted = relation_project(project, aside);
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — a calculation refuses it
        return std::nullopt;
    }
    const std::vector<crysta::RelationProblem> problems = crysta::relation_problems(*converted->project);
    if (!problems.empty()) {
        throw coded_refusal(problems);
    }
    mark_dependents(project, crysta::compile_relations(*converted->project, false), warn, from_file,
                    aside);
    return converted;
}
}  // namespace

void refresh_relations(Project& project, const WarningSink& warn, bool from_file) {
    (void)checked_relations(project, warn, from_file);
}

namespace {
FitBlocker fit_blocker_of(crysta::FitBlocker blocker) {
    switch (blocker) {
        case crysta::FitBlocker::Descriptor: return FitBlocker::Descriptor;
        case crysta::FitBlocker::Symmetry: return FitBlocker::Symmetry;
        case crysta::FitBlocker::Constraint: return FitBlocker::Constraint;
        case crysta::FitBlocker::Data: return FitBlocker::Data;
        case crysta::FitBlocker::Capability: return FitBlocker::Capability;
        case crysta::FitBlocker::Locked:  // edi gives crysta no lock (ADR-0129)
        case crysta::FitBlocker::None: break;
    }
    return FitBlocker::None;
}

// crysta's reason with its detail, or for a blocker given alone its reason; empty when fittable. An idle mark with a
// detail is the method's (crysta's method_idle_parameters reads it so).
void mark(Parameter& parameter, crysta::FitBlocker blocker, std::string reason = {}, bool idle = false,
          bool method_idle = false) {
    parameter.fit_blocker = fit_blocker_of(blocker);
    parameter.fit_reason = reason.empty() ? std::string(crysta::fit_reason(blocker)) : std::move(reason);
    parameter.fit_idle = idle;
    parameter.fit_method_idle = method_idle;
}
}  // namespace

bool is_descriptor(const std::string& uid) { return crysta::is_descriptor(uid); }

std::string fit_reason(FitBlocker blocker) {
    switch (blocker) {
        case FitBlocker::Descriptor: return std::string(crysta::fit_reason(crysta::FitBlocker::Descriptor));
        case FitBlocker::Symmetry: return std::string(crysta::fit_reason(crysta::FitBlocker::Symmetry));
        case FitBlocker::Constraint: return std::string(crysta::fit_reason(crysta::FitBlocker::Constraint));
        case FitBlocker::Data: return std::string(crysta::fit_reason(crysta::FitBlocker::Data));
        case FitBlocker::Capability: return std::string(crysta::fit_reason(crysta::FitBlocker::Capability));
        case FitBlocker::None: break;
    }
    return {};
}

namespace {
// A Pawley structure's intensities are fitted (edi ADR-0114 §5): every row of one is free in the project a fit runs, a
// saved row without a free mark included, and the fit's write-back keeps them free. When every row of the structure in
// an experiment is held, they stay held and the link's scale is fitted instead. Every "anything to fit?"
// question asks it of the same project, so a check never refuses what the fit itself would run.
void free_pawley_intensities(crysta::Project& project) {
    for (const crysta::Structure& structure : project.structures) {
        if (crysta::calc_method_of(structure) != crysta::CalcMethod::Pawley) continue;
        const std::string id = crysta::structure_link_id(structure);
        for (crysta::BraggPdExperiment& experiment : project.experiments) {
            // Rows that are all held stay held: fixed relative intensities, as FullProf's Jbt=3 gives them.
            bool any_row = false;
            bool all_held = true;
            for (const crysta::ExtractedIntensity& row : experiment.extracted_intensities) {
                if (crysta::same_structure_id(row.structure_id.get(), id)) {
                    any_row = true;
                    all_held = all_held && !row.f_squared.free();
                }
            }
            if (any_row && all_held) {
                continue;
            }
            for (crysta::ExtractedIntensity& row : experiment.extracted_intensities) {
                if (crysta::same_structure_id(row.structure_id.get(), id) && !row.f_squared.free()) {
                    row.f_squared.set_free(true);
                }
            }
        }
    }
}
}  // namespace

bool fits_intensities(Project& project) {
    const bool extracting = std::any_of(project.structures.begin(), project.structures.end(), [](const auto& structure) {
        try {
            return extracts_intensities(*structure);
        } catch (const std::exception&) {  // an unknown token: the fit refuses it by name
            return false;
        }
    });
    if (!extracting) {
        return false;
    }
    try {
        RelationProject converted = relation_project(project);
        free_pawley_intensities(*converted.project);
        return crysta::fits_intensities(*converted.project);
    } catch (const std::exception&) {
        return false;  // a project crysta cannot read: its fit says why
    }
}

void refresh_fittability(Project& project) {
    // Every parameter a page or a fit names, fittable until the rule says otherwise; a descriptor by its entry alone.
    std::vector<Parameter*> parameters;
    std::set<const Parameter*> seen;
    std::vector<std::pair<std::string, Parameter*>> named;
    for (const NamedSlot& slot : named_slots(project)) {
        named.emplace_back(slot.unique_name, slot.parameter);
        if (seen.insert(slot.parameter).second) {
            parameters.push_back(slot.parameter);
        }
    }
    for (const ParameterEntry& entry : parameter_entries(project)) {
        if (seen.insert(entry.parameter).second) {
            parameters.push_back(entry.parameter);
        }
    }
    for (Parameter* parameter : parameters) {
        mark(*parameter, crysta::FitBlocker::None);
        const ParameterSpec* spec = parameter->spec;
        if (spec != nullptr && crysta::is_descriptor(std::string(spec->category) + "." + spec->name)) {
            mark(*parameter, crysta::FitBlocker::Descriptor);
        }
    }
    // The extracted rows are in no walk: each is answered through its own crysta parameter (edi ADR-0114), and
    // one crysta cannot answer is one no fitted experiment can determine.
    std::vector<std::pair<Parameter*, const crysta::ExtractedIntensity*>> rows;
    for (const auto& experiment : project.experiments) {
        for (const auto& row : experiment->extracted_intensities) {
            mark(row->f_squared, crysta::FitBlocker::Data);
        }
    }
    if (project.structures.empty()) {
        return;
    }
    std::optional<crysta::Fittability> rule;
    RelationProject converted;
    try {
        converted = relation_project(project);
        // An experiment that links nothing crosses with a placeholder link to the first structure, which is no use of it.
        std::vector<std::size_t> fitted;
        for (const std::size_t index : fit_context(project)) {
            if (!project.experiments[index]->linked_structures.empty()) {
                fitted.push_back(index);
            }
        }
        rule = crysta::fittability(*converted.project, fitted);
        // The banks crossed in the model's order, each with its rows in order (apply_post_build_fields).
        for (std::size_t e = 0; e < project.experiments.size() && e < converted.project->experiments.size(); ++e) {
            const auto& held = project.experiments[e]->extracted_intensities;
            std::size_t index = 0;
            for (const crysta::ExtractedIntensity& row : converted.project->experiments[e].extracted_intensities) {
                if (index >= held.size()) {
                    break;
                }
                rows.emplace_back(&held[index++]->f_squared, &row);
            }
        }
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — a calculation or fit says why
        return;
    }
    // Each row on its own, so a row crysta has no answer for keeps its mark and never costs the others theirs.
    for (const auto& [parameter, row] : rows) {
        try {
            const crysta::FitEligibility& status = rule->status(row->f_squared);
            mark(*parameter, status.blocker, status.reason(), status.idle, status.idle && !status.detail.empty());
        } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch) — stays not determined
        }
    }
    std::set<const Parameter*> answered;
    for (const auto& [unique_name, parameter] : named) {
        const crysta::FitEligibility* status = rule->status(unique_name);
        if (parameter->fit_blocker == FitBlocker::Descriptor || status == nullptr) {
            continue;
        }
        mark(*parameter, status->blocker, status->reason(), status->idle, status->idle && !status->detail.empty());
        answered.insert(parameter);
    }
    // A parameter crysta's model does not hold (an inert slot of the other beam mode), or one of an experiment no fit
    // uses, is one no fitted experiment can determine.
    for (Parameter* parameter : parameters) {
        if (parameter->fit_blocker != FitBlocker::Descriptor && !answered.contains(parameter)) {
            mark(*parameter, crysta::FitBlocker::Data);
        }
    }
}

void restore_dependent_uncertainties(Project& project) {
    if (project.structures.empty() || !project.fit_result.held()) {
        return;
    }
    RelationProject converted = relation_project_with_fit(project);
    crysta::restore_dependent_uncertainties(*converted.project);
    copy_dependents(*converted.project, project, Completion::Uncertainties, true);
}

namespace {
// `converted` is `project` as relation_project gives it.
void complete_relations(Project& project, RelationProject& converted, const SetAside& aside = {}) {
    copy_dependents(*converted.project, project, Completion::Values, false, aside);
    mark_dependents(project, crysta::compile_relations(*converted.project, false), {}, false, aside);
    // A type IV structure's coordinate, cell and ADP edits end in crysta's one completion too (ADR-0137 B8): its
    // moment ties follow the edited values, and each site keeps the symmetry its letter states (a value is never
    // read as a new symmetry). Types I-III keep today's path.
    for (std::size_t at = 0; at < project.structures.size(); ++at) {
        Structure& structure = *project.structures[at];
        if (!aside.holds(at) && letter_source(structure) == LetterSource::Magnetic) complete_atom_site_moments(structure, true);
    }
}
}  // namespace

void complete_relations(Project& project) {
    if (project.structures.empty()) {
        return;
    }
    // crysta completes a converted copy, so a refusal leaves this model as it was; one with codes
    // (a non-finite value, a value outside a physical domain) keeps them.
    try {
        RelationProject converted = relation_project(project);
        complete_relations(project, converted);
    } catch (const std::exception& error) {
        raise_coded(error);
        throw;
    }
}

std::vector<detail::RelationDirection> detail::relation_directions(Project& model, const std::string& program,
                                                                   bool symmetry,
                                                                   const std::set<const Parameter*>& idle) {
    if (!symmetry && std::none_of(model.constraints.begin(), model.constraints.end(),
                                  [](const auto& constraint) { return constraint->enabled.get(); })) {
        return {};
    }
    RelationProject converted = relation_project(model);
    const auto graph = crysta::compile_relations(*converted.project);
    std::map<std::string, const Parameter*> native;
    std::vector<const Parameter*> native_seeds;
    std::vector<const crysta::Parameter*> seeds;
    for (const auto& slot : named_slots(model)) {
        native.emplace(slot.unique_name, slot.parameter);
        if (slot.parameter->free.get()) {
            native_seeds.push_back(slot.parameter);
            seeds.push_back(&crysta::resolve_unique_name(*converted.project, slot.unique_name));
        }
    }
    if (seeds.empty()) {
        return {};
    }
    enum class DependenceOrder { Constant, Linear, Nonlinear };
    using Order = DependenceOrder;
    using Kind = crysta::ExpressionNodeKind;
    std::map<const crysta::Parameter*, Order> known;
    for (const auto* seed : seeds) {
        known.emplace(seed, Order::Linear);
    }
    // An anisotropic site's isotropic value is its tensor's equivalent, worked out from the tensor: no tie for a
    // program to hold, as every program works it out itself.
    std::set<const Parameter*> equivalent_iso;
    for (const auto& structure : model.structures) {
        for (const auto& site : structure->atom_sites) {
            const auto kind = site->adp_type.value();
            if (kind != "Uiso" && kind != "Biso") equivalent_iso.insert(&site->adp_iso);
        }
    }
    const auto derivatives = graph.derivatives(seeds);
    std::vector<RelationDirection> result;
    for (std::size_t r = 0; r < graph.relations().size(); ++r) {
        const auto& relation = graph.relations()[r];
        std::vector<Order> nodes;
        for (const auto& node : relation.expression.nodes()) {
            Order order = Order::Constant;
            switch (node.kind) {
                case Kind::Literal:
                    break;
                case Kind::Reference:
                    if (const auto found = known.find(relation.references[node.reference]); found != known.end()) {
                        order = found->second;
                    }
                    break;
                case Kind::Negate:
                    order = nodes[node.lhs];
                    break;
                case Kind::Add:
                case Kind::Subtract:
                    order = std::max(nodes[node.lhs], nodes[node.rhs]);
                    break;
                case Kind::Multiply:
                    order = nodes[node.lhs] == Order::Constant || nodes[node.rhs] == Order::Constant
                                ? std::max(nodes[node.lhs], nodes[node.rhs]) : Order::Nonlinear;
                    break;
                case Kind::Divide:
                    order = nodes[node.rhs] == Order::Constant ? nodes[node.lhs] : Order::Nonlinear;
                    break;
                case Kind::PowerConstant:
                    if (node.value == 1.) {
                        order = nodes[node.lhs];
                        break;
                    }
                    if (node.value == 0.) {
                        break;
                    }
                    [[fallthrough]];
                case Kind::Call:
                    order = nodes[node.lhs] == Order::Constant ? Order::Constant : Order::Nonlinear;
                    break;
            }
            nodes.push_back(order);
        }
        const auto order = nodes.at(nodes.size() - 1);
        known.emplace(relation.target, order);
        if (const auto target = native.find(relation.target_name);
            target != native.end() && (equivalent_iso.contains(target->second) || idle.contains(target->second))) {
            continue;
        }
        const bool tie = relation.source == crysta::Dependence::Constrained ||
                         (symmetry && relation.source == crysta::Dependence::SymmetryTied);
        if (!tie || order == Order::Constant) {
            continue;
        }
        if (order == Order::Nonlinear) {
            throw IoError(program + " export: nonlinear constraint " + relation.target_name + " requires fixed export");
        }
        std::optional<std::size_t> active;
        for (std::size_t k = 0; k < seeds.size(); ++k) {
            if (derivatives[r * seeds.size() + k] == 0.) {
                continue;
            }
            if (active) {
                throw IoError(program + " export: constraint " + relation.target_name +
                              " combines multiple free parameters; use fixed export");
            }
            active = k;
        }
        if (active) {
            result.push_back({native.at(relation.target_name), native_seeds[*active],
                              derivatives[r * seeds.size() + *active], relation.target_name});
        }
    }
    return result;
}

bool apply_relations(Project& project) {
    if (project.structures.empty()) {
        return false;
    }
    try {
        const SetAside aside = set_aside(project);
        RelationProject converted = relation_project(project, aside);
        complete_relations(project, converted, aside);
        return true;
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — a calculation says why
        return false;
    }
}

namespace {
void settle_relations(Project& project, const SetAside& aside) {
    std::optional<RelationProject> converted = checked_relations(project, {}, false, aside);
    if (!converted) {
        return;
    }
    try {
        complete_relations(project, *converted, aside);
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — a calculation says why
    }
}
}  // namespace

void detail::complete_edit_relations(Project& candidate) {
    try {
        complete_relations(candidate);
    } catch (const MomentComponentRangeError&) {
        throw;
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — Calculate reports an incomplete graph.
    }
}

void restore_dependents(Project& project, const std::set<const Parameter*>& restored) {
    RelationProject converted = relation_project(project);
    const crysta::RelationGraph relations = crysta::compile_relations(*converted.project, false);
    copy_dependents(*converted.project, project, Completion::Values);
    std::map<std::string, Parameter*> by_name;
    for (const NamedSlot& slot : named_slots(project)) {
        by_name.emplace(slot.unique_name, slot.parameter);
    }
    for (const crysta::Relation& relation : relations.relations()) {
        const auto found = by_name.find(relation.target_name);
        if (found == by_name.end()) {
            continue;
        }
        Parameter& target = *found->second;
        if (restored.contains(&target)) {
            continue;  // its own start row gave its e.s.d. back already
        }
        target.uncertainty = target.start_uncertainty.get();
        target.start_uncertainty = std::nullopt;
    }
}

int background_max_order(const std::string& type) {
    return crysta::background_max_order(crysta::background_form_of(type));
}

std::vector<AdpDefinitenessWarning> adp_definiteness_warnings(const Project& project) {
    std::vector<AdpDefinitenessWarning> out;
    for (const auto& structure : project.structures) {
        if (structure->atom_site_aniso.empty()) {
            continue;  // no tensor to warn about
        }
        try {
            const crysta::Project engine(to_crysta_structure(*structure), std::vector<crysta::BraggPdExperiment>{});
            for (const crysta::AdpDefinitenessWarning& warning : crysta::adp_definiteness_warnings(engine)) {
                for (const auto& tensor : structure->atom_site_aniso) {
                    if (tensor->id.value() == warning.site) {
                        out.push_back({tensor.get(), warning.message});
                    }
                }
            }
        } catch (const std::exception&) {
            // a structure that does not convert is refused where it is calculated
        }
    }
    return out;
}

namespace {
std::mutex engine_warnings_mutex;
std::vector<std::string> engine_warnings;
}  // namespace

namespace {
std::atomic<int> message_level{1};  // 0 error, 1 warning, 2 info, 3 debug
std::atomic<bool> engine_collected{false};

int level_rank(const std::string& word) {
    static const std::array<std::string_view, 4> words{"error", "warning", "info", "debug"};
    for (std::size_t rank = 0; rank < words.size(); ++rank) {
        if (word == words[rank]) return static_cast<int>(rank);
    }
    return -1;
}

// A scan repeats the same diagnostic for every frame, so each one is printed once per fit.
std::mutex printed_mutex;
std::set<std::string> printed;

// The starting values a fit moved off zero (crysta's zero-start notices), each as "Co2 moments from 0 to 1 μB",
// kept for the fit's result whatever the message level.
std::vector<std::string> start_adjustments;
// The free parameters whose s.u. the fit could not compute (crysta's su_undefined), by crysta's names (`Co1.crystalaxis_x`).
std::vector<std::string> undefined_su;

void begin_fit_messages() {
    const std::lock_guard<std::mutex> lock(printed_mutex);
    printed.clear();
    start_adjustments.clear();
    undefined_su.clear();
}

void note_start_adjustment(const std::string& code, const std::string& message) {
    if (code == "crysta.fit.su_undefined") {
        static const std::regex names(R"(free parameter\(s\) (.*?): )");
        std::smatch found;
        if (!std::regex_search(message, found, names)) return;
        const std::lock_guard<std::mutex> lock(printed_mutex);
        std::stringstream list(found[1].str());
        for (std::string name; std::getline(list, name, ',');) {
            name.erase(0, name.find_first_not_of(' '));
            if (std::find(undefined_su.begin(), undefined_su.end(), name) == undefined_su.end()) undefined_su.push_back(name);
        }
        return;
    }
    if (code != "crysta.fit.zero_start" && code != "crysta.fit.fcj_zero_start" && code != "crysta.fit.moment_zero_start") {
        return;
    }
    static const std::regex site(R"(site '([^']+)': its free moment components start at (\S+ \S+) instead of 0)");
    static const std::regex parameter(R"(free parameter '([^']+)' starts at (\S+) instead of 0)");
    std::smatch found;
    std::string text = message;
    if (std::regex_search(message, found, site)) {
        text = found[1].str() + " moments from 0 to " + found[2].str();
    } else if (std::regex_search(message, found, parameter)) {
        text = found[1].str() + " from 0 to " + found[2].str();
    }
    const std::lock_guard<std::mutex> lock(printed_mutex);
    if (std::find(start_adjustments.begin(), start_adjustments.end(), text) == start_adjustments.end()) {
        start_adjustments.push_back(text);
    }
}

void print_engine_diagnostics() {
    crysta::set_diagnostic_handler(
        [](const std::string& severity, const std::string& code, const std::string& message) {
            note_start_adjustment(code, message);
            if (!log_shows(severity)) return;
            const std::lock_guard<std::mutex> lock(printed_mutex);
            if (printed.insert(code + '\n' + message).second) {
                std::cerr << severity << ' ' << code << ": " << message << '\n';
            }
        });
}
}  // namespace

void set_log_level(const std::string& level) {
    const int rank = level_rank(level);
    if (rank < 0) {
        throw std::invalid_argument("log level '" + level + "' is not one of error, warning, info, debug");
    }
    message_level = rank;
    if (!engine_collected) print_engine_diagnostics();
}

std::string log_level() {
    static const std::array<const char*, 4> words{"error", "warning", "info", "debug"};
    return words[static_cast<std::size_t>(message_level.load())];
}

bool log_shows(const std::string& severity) {
    const int rank = level_rank(severity);
    return rank <= 0 || rank <= message_level;
}

void collect_engine_warnings() {
    engine_collected = true;
    crysta::set_diagnostic_handler([](const std::string& severity, const std::string& code, const std::string& message) {
        note_start_adjustment(code, message);
        if (!log_shows(severity)) return;
        if (code == "crysta.domain.adp_not_positive_definite" || code == "crysta.domain.constraint_range") {
            return;
        }
        const std::lock_guard<std::mutex> lock(engine_warnings_mutex);
        if (std::find(engine_warnings.begin(), engine_warnings.end(), message) == engine_warnings.end()) {
            engine_warnings.push_back(message);
        }
    });
}

std::vector<std::string> take_engine_warnings() {
    const std::lock_guard<std::mutex> lock(engine_warnings_mutex);
    std::vector<std::string> taken;
    taken.swap(engine_warnings);
    return taken;
}

std::vector<std::string> extinction_type_tokens() {
    return crysta::file_tokens(crysta::TokenField::ExtinctionType, crysta::BeamModeEnum::ConstantWavelength);
}

std::vector<std::string> mosaic_distribution_tokens() {
    return crysta::file_tokens(crysta::TokenField::ExtinctionModel, crysta::BeamModeEnum::ConstantWavelength);
}

std::vector<std::string> reflns_threshold_basis_tokens() { return {"intensity", "amplitude"}; }

std::vector<std::string> reflns_merge_tokens() { return crysta::merge_mode_names(); }
std::vector<std::string> reflns_absences_tokens() { return {"exclude", "include"}; }
std::vector<std::string> excluded_region_axis_tokens() { return {"d_spacing", "sin_theta_over_lambda"}; }

void set_reflns_merge(ExperimentBase& experiment, std::optional<std::string> mode) {
    if (!mode) {
        experiment.reflns_merge.reset();
        return;
    }
    if (!experiment.reflections) {
        throw std::invalid_argument("_reflns.merge applies to a single crystal only");
    }
    const crysta::MergeMode merged = crysta::read_merge_mode(*mode);
    // Equivalents measured at their own wavelengths are different observations (their extinction differs).
    if (merged != crysta::MergeMode::None && experiment.effective_beam_mode() != BeamModeEnum::CONSTANT_WAVELENGTH) {
        throw std::invalid_argument("a time-of-flight single crystal merges no reflections: _reflns.merge must be none");
    }
    experiment.reflns_merge = crysta::merge_mode_name(merged);
}

void set_reflns_absences(ExperimentBase& experiment, std::optional<std::string> absences) {
    if (!absences) {
        experiment.reflns_absences.reset();
        return;
    }
    if (!experiment.reflections) {
        throw std::invalid_argument("_reflns.absences applies to a single crystal only");
    }
    crysta::read_absences_excluded(*absences);
    experiment.reflns_absences = *absences;
}

std::string check_excluded_region_axis(const ExperimentBase& experiment, const std::string& axis) {
    if (!experiment.reflections) {
        if (!axis.empty()) {
            throw std::invalid_argument("a powder's excluded region is on its pattern's axis: it takes no axis");
        }
        return axis;
    }
    return crysta::read_region_axis(axis);
}

namespace {
ReflectionAdmission admission_of(const crysta::SingleCrystalReduction& reduced);
}  // namespace

std::optional<ReflectionAdmission> reflection_admission(const Project& project, std::size_t experiment) {
    if (experiment >= project.experiments.size()) {
        return std::nullopt;
    }
    const std::optional<ReflnDataBase>& measured = project.experiments[experiment]->reflections;
    if (!measured.has_value() || measured->index_h.get().empty()) {
        return std::nullopt;
    }
    const BuiltExperiments banks = calculation_banks(project.experiments);
    crysta::Project engine(to_crysta_structures(project), experiment_list(banks));
    engine.refine_ls_threshold_sigma = project.refine_ls_threshold_sigma;
    return admission_of(crysta::reduce_reflections(engine, experiment));
}

std::optional<ReflectionAdmission> fitted_reflection_admission(const Project& project, std::size_t experiment) {
    if (experiment < project.experiments.size()) {
        const ExperimentBase& held = *project.experiments[experiment];
        if (held.admission != nullptr && held.reflections.has_value() &&
            held.admission->status.size() == held.reflections->index_h.get().size()) {
            return admission_of(*held.admission);
        }
    }
    return reflection_admission(project, experiment);
}

namespace {
ReflectionAdmission admission_of(const crysta::SingleCrystalReduction& reduced) {
    ReflectionAdmission out;
    out.status.reserve(reduced.status.size());
    for (const crysta::ReflectionStatus status : reduced.status) {
        out.status.push_back(crysta::include_status_code(status));
        out.excluded_by_indices.push_back(status == crysta::ReflectionStatus::ExcludedHkl);
        out.reason.emplace_back(status == crysta::ReflectionStatus::ExcludedHkl     ? "excluded_indices"
                                : status == crysta::ReflectionStatus::ExcludedRange ? "excluded_range"
                                : status == crysta::ReflectionStatus::Absent        ? "absent"
                                : status == crysta::ReflectionStatus::BelowCutoff   ? "below_cutoff"
                                                                                    : "used");
    }
    out.measured = reduced.measured;
    out.unique = reduced.unique;
    out.used = reduced.used;
    out.excluded = reduced.excluded;
    out.absent = reduced.absent;
    out.r_int = reduced.r_int;
    out.r_sigma = reduced.r_sigma;
    out.absent_mean_i_over_sigma = reduced.absent_mean_i_over_sigma;
    return out;
}
}  // namespace

std::array<int, 3> reflection_class(const Project& project, std::size_t experiment, const std::array<int, 3>& hkl) {
    if (experiment >= project.experiments.size()) {
        throw std::out_of_range("reflection class: no experiment " + std::to_string(experiment));
    }
    const BuiltExperiments banks = calculation_banks(project.experiments);
    const crysta::Project engine(to_crysta_structures(project), experiment_list(banks));
    return crysta::reflection_class(engine, experiment, hkl);
}

// The direct beam's region, or a time-of-flight pattern's unreliable ends, crysta's rule (edi ADR-0126
// §4), on the pattern's arrays.
std::vector<std::pair<double, double>> direct_beam_regions(bool constant_wavelength, const std::vector<double>& x,
                                                           const std::vector<double>& y) {
    return crysta::detect_direct_beam_regions(
        constant_wavelength ? crysta::BeamModeEnum::ConstantWavelength : crysta::BeamModeEnum::TimeOfFlight, x, y);
}

namespace {
// crysta's estimate on the project a calculation would build; none for a project it cannot take yet (no structure,
// an incomplete instrument).
std::optional<crysta::CommonScaleEstimate> common_scale_estimate_of(const Project& project, std::size_t experiment) {
    if (experiment >= project.experiments.size()) {
        return std::nullopt;
    }
    const BuiltExperiments banks = calculation_banks(project.experiments);
    crysta::Project engine(to_crysta_structures(project), experiment_list(banks));
    fill_crysta_relations(project, engine);
    engine.refine_ls_threshold_sigma = project.refine_ls_threshold_sigma;
    try {
        return crysta::common_scale_estimate(engine, experiment);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}
}  // namespace

std::optional<double> common_scale_factor(const Project& project, std::size_t experiment) {
    const auto estimate = common_scale_estimate_of(project, experiment);
    return estimate ? std::optional<double>(estimate->factor) : std::nullopt;
}

CommonScaleOutcome apply_common_scale(Project& project, std::size_t experiment, bool start_background) {
    CommonScaleOutcome outcome;
    const auto estimate = common_scale_estimate_of(project, experiment);
    if (!estimate) {
        return outcome;
    }
    outcome.overlap = estimate->overlap;
    ExperimentBase& bank = *project.experiments[experiment];
    // A powder without background points starts with one at the measured baseline, so the calculation's floor sits
    // where the data's does; an existing background, or an automatic one, is left as it is.
    if (start_background && estimate->baseline && bank.data && !bank.calculation_only && bank.background_type == "line-segment" &&
        bank.background.empty() && bank.background_estimate_mode.value_or("manual") != "auto") {
        const std::vector<double>& axis = bank.data->axis();
        if (!axis.empty()) {
            auto point = std::make_shared<LineSegment>();
            point->position = axis.front();
            point->intensity.value = *estimate->baseline;
            bank.background.push_back(point);
            outcome.background_started = true;
        }
    }
    for (const auto& link : bank.linked_structures) {
        if (link->enabled.get()) {
            link->scale.value = link->scale.value.get() * estimate->factor;
            outcome.applied = true;
        }
    }
    return outcome;
}

namespace {
void adopt_extracted_intensities(Project& project, const crysta::Project& converted, bool fitted = false);
void forget_extracted_fit_starts(Project& project);

// The structure's place in the project, which crysta's project keeps.
std::optional<std::size_t> structure_place(const Project& project, const Structure& structure) {
    for (std::size_t at = 0; at < project.structures.size(); ++at) {
        if (project.structures[at].get() == &structure) {
            return at;
        }
    }
    return std::nullopt;
}
}  // namespace

CalcMethodChoice calc_method_choice(const Project& project, const Structure& structure) {
    CalcMethodChoice choice;
    try {
        choice.current = calc_method_token(structure);
    } catch (const std::exception& error) {
        choice.current = structure.calc_method.value();
        choice.tokens = {choice.current};
        choice.reason = error.what();
        return choice;
    }
    const std::optional<std::size_t> at = structure_place(project, structure);
    if (!at) {
        choice.tokens = {choice.current};
        choice.reason = "the structure is not in the project";
        return choice;
    }
    try {
        // Only the links and the experiments' types matter to crysta's offer: no measured data crosses.
        BuiltExperiments banks;
        banks.reserve(project.experiments.size());
        for (const auto& bank : project.experiments) {
            build_on_heap(banks, *bank, true);
        }
        const crysta::Project engine(structure_names(project), experiment_list(banks));
        const crysta::CalcMethodOptions options = crysta::calc_method_options(engine, engine.structures.at(*at));
        for (const crysta::CalcMethod method : options.offered) {
            choice.tokens.emplace_back(crysta::calc_method_token(method));
        }
        choice.reason = options.reason;
    } catch (const std::exception& error) {
        choice.tokens = {choice.current};
        choice.reason = error.what();
    }
    return choice;
}

CalcMethodOutcome select_calc_method(Structure& structure, const std::string& token) {
    if (Project* project = project_holding(structure)) {
        return select_calc_method(*project, structure, token);
    }
    const crysta::CalcMethod method = crysta::calc_method_of(token);
    structure.calc_method =
        method == crysta::CalcMethod::Rietveld ? std::string() : std::string(crysta::calc_method_token(method));
    return {};
}

std::string calc_method_link_refusal(const Project& project, const ExperimentBase& experiment,
                                     const Structure& structure) {
    // Only Le Bail and Pawley are refused, and only on a single crystal or total scattering: nothing to ask otherwise.
    const bool powder_bragg = !experiment.reflections.has_value() &&
                              experiment.experiment_type.effective_scattering_type() == ScatteringTypeEnum::BRAGG;
    const std::optional<std::size_t> at = structure_place(project, structure);
    if (powder_bragg || !at) {
        return {};
    }
    try {
        if (!extracts_intensities(structure)) {
            return {};
        }
        // crysta's offer with the structure linked here: the method it holds is refused when crysta offers Rietveld
        // alone.
        const std::string key = datablock_key(structure.name, "structure");
        const bool linked = std::any_of(experiment.linked_structures.begin(), experiment.linked_structures.end(),
                                        [&key](const auto& link) {
                                            return datablock_key(link->structure_id, "structure") == key;
                                        });
        BuiltExperiments banks;
        banks.reserve(project.experiments.size());
        for (const auto& bank : project.experiments) {
            crysta::BraggPdExperiment& built = build_on_heap(banks, *bank, true);
            if (bank.get() == &experiment && !linked) {
                std::vector<crysta::LinkedStructure> links(built.linked_structures.begin(), built.linked_structures.end());
                links.emplace_back(structure.name.value(), param(Parameter{}, crysta::SCALE, "scale"), true);
                built.linked_structures.assign(links);
            }
        }
        const crysta::Project engine(structure_names(project), experiment_list(banks));
        const crysta::CalcMethodOptions options = crysta::calc_method_options(engine, engine.structures.at(*at));
        const crysta::CalcMethod held = crysta::calc_method_of(structure.calc_method.value());
        if (std::find(options.offered.begin(), options.offered.end(), held) == options.offered.end()) {
            return options.reason;
        }
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

CalcMethodOutcome select_calc_method(Project& project, Structure& structure, const std::string& token) {
    const crysta::CalcMethod method = crysta::calc_method_of(token);
    const std::optional<std::size_t> at = structure_place(project, structure);
    if (!at) {
        throw std::invalid_argument("the structure is not in the project");
    }
    // Everything is worked out on crysta's copy first, so a refusal writes nothing here. Only the scale start reads
    // measured data, and only of the experiments that have some.
    const BuiltExperiments banks = calculation_banks(project.experiments, false);
    crysta::Project engine(to_crysta_structures(project, false), experiment_list(banks));
    fill_crysta_relations(project, engine);
    engine.refine_ls_threshold_sigma = project.refine_ls_threshold_sigma;
    crysta::Structure& converted = engine.structures.at(*at);
    const bool to_rietveld = method == crysta::CalcMethod::Rietveld &&
                             crysta::extracts_intensities(crysta::calc_method_of(converted));
    crysta::set_calc_method(engine, converted, method);
    // ADR-0114 §2: back on Rietveld, each enabled link with measured data starts from crysta's least-squares scale.
    CalcMethodOutcome outcome;
    std::vector<std::pair<Parameter*, double>> starts;
    if (to_rietveld) {
        const std::string key = datablock_key(structure.name, "structure");
        for (std::size_t e = 0; e < project.experiments.size(); ++e) {
            const ExperimentBase& experiment = *project.experiments[e];
            if (experiment.calculation_only || !experiment.data.has_value()) {
                continue;
            }
            for (const auto& link : experiment.linked_structures) {
                if (!link->enabled.get() || datablock_key(link->structure_id, "structure") != key) {
                    continue;
                }
                std::optional<double> start;
                try {
                    start = crysta::rietveld_scale_start(engine, e, converted.name.value());
                } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — reported as no start
                }
                if (start) {
                    starts.emplace_back(&link->scale, *start);
                    outcome.scaled.push_back(experiment.name.value());
                } else {
                    outcome.unscaled.push_back(experiment.name.value());
                }
            }
        }
    }
    // The writes, which cannot refuse: the token, every experiment's rows as crysta left them, the scale starts.
    structure.calc_method =
        method == crysta::CalcMethod::Rietveld ? std::string() : std::string(crysta::calc_method_token(method));
    adopt_extracted_intensities(project, engine);
    for (const auto& [scale, value] : starts) {
        scale->value = value;
    }
    return outcome;
}

void rekey_extracted_intensities(Structure& structure) {
    Project* project = project_holding(structure);
    const std::optional<std::size_t> at = project != nullptr ? structure_place(*project, structure) : std::nullopt;
    if (!at) {
        return;
    }
    const std::string key = datablock_key(structure.name, "structure");
    const bool held = std::any_of(project->experiments.begin(), project->experiments.end(), [&key](const auto& bank) {
        return std::any_of(bank->extracted_intensities.begin(), bank->extracted_intensities.end(),
                           [&key](const auto& row) { return datablock_key(row->structure_id, "structure") == key; });
    });
    if (!held) {
        return;  // a Rietveld structure, or one no fit has given rows yet: nothing to convert
    }
    try {
        // Only the symmetry and the rows matter here: no measured data crosses.
        BuiltExperiments banks;
        banks.reserve(project->experiments.size());
        for (const auto& bank : project->experiments) {
            build_on_heap(banks, *bank, true);
        }
        crysta::Project engine(to_crysta_structures(*project, false), experiment_list(banks));
        crysta::rekey_extracted_intensities(engine, engine.structures.at(*at).name.value());
        adopt_extracted_intensities(*project, engine);
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the calculation names the row it cannot read
    }
}

namespace {

// The labels crysta's size and strain models need for `row` on `structure` (ADR-0129); throws crysta's
// reason when the structure's Laue class does not offer the row's model, shape or axis.
std::pair<std::vector<std::string>, std::vector<std::string>> broadening_labels_of(const Structure& structure,
                                                                                   const SampleBroadening& row) {
    const auto value = [](const Parameter& parameter, const char* name) {
        return crysta::Parameter(parameter.value, crysta::PROFILE, crysta::ParameterLabel(name));
    };
    crysta::PhaseBroadening built(row.structure_id.value(), value(row.size_mixing, "size_mixing"),
                                  value(row.strain_mixing, "strain_mixing"));
    built.size_model = row.size_model.value();
    built.ellipsoid_basis = row.ellipsoid_basis.value();
    built.axial_form = row.axial_form.value();
    built.axis = std::array<int, 3>{row.axis_h.get(), row.axis_k.get(), row.axis_l.get()};
    built.strain_model = row.strain_model.value();
    return crysta::sample_broadening_labels(to_crysta_structure(structure), built);
}

// The structure's coefficient rows in `rows` made `labels`, in their order: a kept label keeps its row.
template <typename Row>
void conform_coefficients(ItemVec<Row>& rows, const std::string& structure_id, const std::vector<std::string>& labels) {
    const std::string key = datablock_key(structure_id, "structure");
    const auto mine = [&key](const Row& row) { return datablock_key(row.structure_id.value(), "structure") == key; };
    for (std::size_t i = rows.size(); i-- > 0;) {
        if (mine(*rows[i]) && std::find(labels.begin(), labels.end(), rows[i]->label.value()) == labels.end()) {
            rows.erase_at(i);
        }
    }
    for (const std::string& label : labels) {
        const bool held = std::any_of(rows.begin(), rows.end(), [&](const std::shared_ptr<Row>& row) {
            return mine(*row) && row->label.value() == label;
        });
        if (!held) {
            rows.push_back(std::make_shared<Row>(structure_id, label));
        }
    }
}

}  // namespace

std::vector<std::string> detail::sample_broadening_size_labels(const Structure& structure,
                                                              const SampleBroadening& row) {
    return broadening_labels_of(structure, row).first;
}

namespace {
// An Isotropic size model's Lorentzian and Gaussian FWHMs in 1/Å, every reflection alike: the beam's widths turned
// back as crysta turns them (CW (180/π)·λ/cos θ, TOF DIFC·d² with the Gaussian a variance). Empty when the beam's
// scale is unknown.
// A crystallite size, in µm, so large that the width it adds is far below any pattern's resolution: where a new
// size model starts when the phase had no size, so the switch leaves the pattern as it was.
constexpr double kNoWidthSize = 1.e9;

// The largest size-distribution parameter tau crysta computes a crystallite shape with (its crystallite_shape.hpp
// tau_max): a sphere's 16/9 is above a cylinder's and a prism's, whose body is a hexagonal prism in the trigonal and
// hexagonal classes and a box otherwise. A copy of crysta's values until crysta's public interface gives them.
double shape_tau_limit(const Structure& structure, const std::string& shape) {
    if (shape == "cylinder") return 1.468168702987;
    if (shape != "prism") return 16. / 9.;
    const std::string laue = crysta::native_form(to_crysta_structure(structure), 2, {}).laue_class;
    const bool hexagonal = laue.starts_with("-3") || laue.starts_with("6/");
    return hexagonal ? 1.401384083045 : 4. / 3.;
}

// The beam's scale an isotropic size converts with: DIFC on time of flight, the wavelength on constant wavelength.
// Empty when it is unknown.
std::optional<double> isotropic_size_scale(const ExperimentBase& experiment) {
    if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) {
        const double difc = experiment.instrument.calib_d_to_tof_linear.value.get();
        if (!(difc > 0.)) return std::nullopt;
        return difc;
    }
    if (!experiment.instrument.setup_wavelength.has_value()) return std::nullopt;
    const double wavelength = experiment.instrument.setup_wavelength->value.get();
    if (!(wavelength > 0.)) return std::nullopt;
    return wavelength;
}

std::optional<std::pair<double, double>> isotropic_size_widths(const ExperimentBase& experiment,
                                                               const SampleBroadening& row) {
    const auto scale = isotropic_size_scale(experiment);
    if (!scale) return std::nullopt;
    const auto fwhm = crysta::isotropic_fwhms(
        crysta::IsotropicPart::Size, row.broad_gauss_size.value.get(), row.broad_lorentz_size.value.get(),
        experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT, *scale);
    return std::pair{fwhm[0], std::sqrt(std::max(0., fwhm[1]))};
}

// The integral breadths {βL, βV} (1/Å) of the Voigt an Isotropic size model's terms give; empty when the beam's scale
// is unknown.
std::optional<std::array<double, 2>> isotropic_size_breadths(const ExperimentBase& experiment,
                                                            const SampleBroadening& row) {
    const auto widths = isotropic_size_widths(experiment, row);
    if (!widths) return std::nullopt;
    return crysta::voigt_breadths(widths->first, widths->second * widths->second);
}
// A Uniaxial's axis as the app writes it, "[001]" or "[1 -1 0]": its three indices, or nothing.
std::optional<std::array<int, 3>> parse_axis(const std::string& text) {
    std::string inner;
    for (const char c : text) {
        if (c != '[' && c != ']') inner += c;
    }
    std::array<int, 3> axis{};
    std::istringstream words(inner);
    std::vector<std::string> parts;
    for (std::string word; words >> word;) parts.push_back(word);
    if (parts.size() == 1 && parts[0].size() == 3 && std::all_of(parts[0].begin(), parts[0].end(), ::isdigit)) {
        for (std::size_t i = 0; i < 3; ++i) axis[i] = parts[0][i] - '0';
        return axis;
    }
    if (parts.size() != 3) return std::nullopt;
    for (std::size_t i = 0; i < 3; ++i) {
        try {
            std::size_t used = 0;
            axis[i] = std::stoi(parts[i], &used);
            if (used != parts[i].size()) return std::nullopt;
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }
    return axis;
}

// The Isotropic terms {Gaussian, Lorentzian} with these FWHMs in 1/Å, the inverse of isotropic_size_widths; empty
// when the beam's scale is unknown.
std::optional<std::array<double, 2>> isotropic_terms_of(const ExperimentBase& experiment, double fwhm_l,
                                                         double fwhm_g) {
    const auto scale = isotropic_size_scale(experiment);
    if (!scale) return std::nullopt;
    return crysta::isotropic_terms(crysta::IsotropicPart::Size, fwhm_l, fwhm_g * fwhm_g,
                                   experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT, *scale);
}

// Whether a carry between the Isotropic terms and a size model cannot hold both lines of a CW doublet: the Isotropic
// terms give each line the same width per 1/cos θ, a size model gives each line its own wavelength's, so with a
// second line at another wavelength only the first would keep its width.
bool doublet_carry_inexact(const ExperimentBase& experiment) {
    if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) return false;
    const auto& instrument = experiment.instrument;
    if (!instrument.setup_wavelength_2.has_value() || !instrument.setup_wavelength_2_to_1_ratio.has_value()) return false;
    if (instrument.setup_wavelength_2_to_1_ratio->value.get() == 0.) return false;
    const double second = instrument.setup_wavelength_2->value.get();
    return second > 0. && (!instrument.setup_wavelength.has_value() ||
                           second != instrument.setup_wavelength->value.get());
}

// The Isotropic terms a size equals when it is a sphere: an Ellipsoid in its Cartesian frame whose diagonal terms are
// equal and the rest 0 (1e-4/D in 1/Å, D in µm, split by the size mixing), or an ellipsoid crystallite with equal
// lengths and no tilt (βL = 1/(2 LA), βV = 1/(τ LV) with LA = 2L/3, LV = 3L/4, ADR-0129). Empty for any other
// size, and for one too large to add width.
std::optional<std::array<double, 2>> sphere_terms(const ExperimentBase& experiment, const SampleBroadening& row,
                                                  const MicrostructureShape* shape) {
    const std::string key = datablock_key(row.structure_id.value(), "structure");
    if (row.size_model.value() == "ellipsoid" && row.ellipsoid_basis.value() == "reciprocal") {
        std::optional<double> diagonal;
        for (const auto& coefficient : experiment.size_coefficients) {
            if (datablock_key(coefficient->structure_id.value(), "structure") != key) continue;
            const std::string& label = coefficient->label.value();
            const double value = coefficient->value.value.get();
            if (label == "S11" || label == "S22" || label == "S33") {
                if (diagonal && *diagonal != value) return std::nullopt;
                diagonal = value;
            } else if (value != 0.) {
                return std::nullopt;
            }
        }
        if (!diagonal || !(*diagonal > 0.)) return std::nullopt;
        const double width = 1.e-4 * std::sqrt(*diagonal);
        const double mixing = row.size_mixing.value.get();
        return isotropic_terms_of(experiment, mixing * width, (1. - mixing) * width);
    }
    if (row.size_model.value() == "shape" && shape != nullptr && shape->shape.value() == "ellipsoid") {
        const double length = shape->length_1.value.get();
        if (shape->length_2.value.get() != length || shape->length_3.value.get() != length) return std::nullopt;
        for (const Parameter* angle : {&shape->angle_1, &shape->angle_2, &shape->angle_3}) {
            if (angle->value.get() != 0.) return std::nullopt;
        }
        const double tau = shape->size_tau.value.get();
        if (!(length > 0.) || length >= 1.e11 || !(tau > 0.)) return std::nullopt;
        const double beta_l = 0.1 * 3. / (4. * length);  // 1/Å
        const double beta_v = 16. * beta_l / (9. * tau);
        // The Voigt with these breadths; none wider in βV than βL has no Gaussian part.
        const auto fwhm = crysta::voigt_fwhms(beta_l, beta_v);
        return isotropic_terms_of(experiment, fwhm[0], std::sqrt(fwhm[1]));
    }
    return std::nullopt;
}

}  // namespace

void select_sample_broadening(ExperimentBase& experiment, Structure& structure, const std::string& item,
                              const std::string& token) {
    // A Uniaxial's axis, "[001]" or "[h k l]" (the app's Shape axis cell): set as it is, never [000].
    if (item == "axis") {
        const auto parsed = parse_axis(token);
        if (!parsed) throw std::invalid_argument("the axis '" + token + "' is not three indices, as [001] or [1 -1 0]");
        // The axis admission every entry point shares, with the structure's Laue class.
        const std::optional<std::array<int, 3>> axis = admit_structure_axis(
            structure,
            {static_cast<double>((*parsed)[0]), static_cast<double>((*parsed)[1]), static_cast<double>((*parsed)[2])});
        if (const auto row = phase_row(experiment.sample_broadening, structure.name);
            row && row->size_model.value() == "uniaxial") {
            row->axis_h = (*axis)[0];
            row->axis_k = (*axis)[1];
            row->axis_l = (*axis)[2];
            return;
        }
        throw std::invalid_argument("structure '" + structure.name + "' has no Uniaxial size, whose axis this is");
    }
    const std::set<std::string>* tokens = sample_broadening_tokens(item);
    if (tokens == nullptr) {
        throw std::invalid_argument("'" + item + "' is not a size or strain choice");
    }
    if (!tokens->contains(token)) {
        throw std::invalid_argument(crysta::microstructure::tag(item) + " '" + token + "' is not one of its tokens");
    }
    // An Ellipsoid's frame is what an importer read, so the model reproduces its source (ADR-0129); it is
    // never chosen.
    if (item == "size_ellipsoid_form") {
        throw std::invalid_argument(crysta::microstructure::tag(item) +
                                    " is set by an import so the model reproduces its source; it is not a choice");
    }
    const std::string key = datablock_key(structure.name, "structure");
    const bool linked = std::any_of(experiment.linked_structures.begin(), experiment.linked_structures.end(),
                                    [&key](const auto& link) {
                                        return datablock_key(link->structure_id.value(), "structure") == key;
                                    });
    if (!linked) {
        throw std::invalid_argument("experiment '" + experiment.name + "' does not link structure '" + structure.name +
                                    "'");
    }
    const std::shared_ptr<SampleBroadening> held = phase_row(experiment.sample_broadening, structure.name);
    const std::shared_ptr<MicrostructureShape> held_shape = phase_row(experiment.microstructure_shape, structure.name);
    const bool shape_item = item == "shape" || item == "shape_axis";
    SampleBroadening next = held ? *held : SampleBroadening();
    next.structure_id = structure.name;
    MicrostructureShape next_shape = held_shape ? *held_shape : MicrostructureShape();
    next_shape.structure_id = structure.name;
    if (shape_item && next.size_model.value() != "shape") {
        throw std::invalid_argument("structure '" + structure.name + "' has no Crystallite shape size model; choose " +
                                    "it before its " + item);
    }
    // A sphere keeps its size across a switch (owner, 2026-12-06: a switch keeps the pattern): an Ellipsoid or a
    // crystallite that is a sphere becomes the Isotropic terms it equals, which the new model then starts from.
    // Through the Isotropic terms a sphere reaches another size model exactly, as both scale with each line's
    // wavelength; a model that reads the Isotropic terms themselves cannot hold a doublet, so that carry refuses.
    const bool reads_terms = token == "isotropic" || token == "uniaxial";
    const std::string inexact = "structure '" + structure.name + "': its size cannot move to " + token +
                                " exactly, as the Isotropic terms give both lines of the doublet one width per " +
                                "1/cos θ and a size model gives each line its own wavelength's; choose None first, " +
                                "or set the size terms to 0 and fixed";
    bool from_sphere = false;
    if (item == "size_model" && token != next.size_model.value() && token != "harmonic" && token != "none") {
        if (const auto terms = sphere_terms(experiment, next, held_shape.get())) {
            const bool width = (*terms)[0] != 0. || (*terms)[1] != 0.;  // a zero width is the same on both lines
            if (width && reads_terms && doublet_carry_inexact(experiment)) throw std::invalid_argument(inexact);
            from_sphere = true;
            next.broad_gauss_size.value = (*terms)[0];
            next.broad_lorentz_size.value = (*terms)[1];
            next.broad_gauss_size.free = false;
            next.broad_lorentz_size.free = false;
        }
    }
    const bool new_shape = item == "size_model" && token == "shape" && next.size_model.value() != "shape";
    // Switching a model leaves the pattern as it was (owner, 2026-12-06). A new shape takes over an Isotropic size
    // as a sphere with the same widths: crysta's sphere of diameter L has LA = 2L/3 and LV = 3L/4, so
    // βL = 1/(2 LA) fixes L and βV = 1/(τ LV) fixes τ, 16/9 for a pure Lorentzian. A size too Gaussian for τ ≥ 1 keeps its
    // integral breadth at τ = 1. The isotropic terms go to 0 and fixed, so the width moves to the shape rather
    // than being dropped. With no size the shape is so large that it adds no width. A switch adds its parameters
    // fixed: what is fitted stays the user's choice.
    std::optional<double> start;
    std::optional<double> start_tau;
    if (new_shape) {
        if (in_use(next.broad_gauss_size) || in_use(next.broad_lorentz_size)) {
            const bool sized = next.broad_gauss_size.value.get() != 0. || next.broad_lorentz_size.value.get() != 0.;
            if (sized && !from_sphere && doublet_carry_inexact(experiment)) throw std::invalid_argument(inexact);
            // The volume-weighted size (nm), 1/βV, admits the start; the same breadths seed it.
            const auto breadths = isotropic_size_breadths(experiment, next);  // 1/Å
            const double lvol = breadths ? 0.1 / (*breadths)[1] : std::numeric_limits<double>::quiet_NaN();
            if (!breadths || !(lvol > 0.) || !std::isfinite(lvol)) {
                throw std::invalid_argument("structure '" + structure.name +
                                            "' has an isotropic size with no positive apparent size to start a "
                                            "crystallite shape from; set its terms to 0 and fixed first");
            }
            const double beta_l = (*breadths)[0];
            const double beta_v = (*breadths)[1];
            const double tau = beta_l > 0. ? 16. * beta_l / (9. * beta_v) : 0.;
            if (tau >= 1.) {
                start = 0.1 * 3. / (4. * beta_l);
                start_tau = std::min(tau, 16. / 9.);
            } else {
                start = 0.1 * 4. / (3. * beta_v);
                start_tau = 1.;
            }
            for (Parameter* term : {&next.broad_gauss_size, &next.broad_lorentz_size}) {
                term->value = 0.;
                term->free = false;
            }
        } else {
            start = kNoWidthSize * 1.e3;  // nm: a shape so large that it adds no width
            start_tau = 1.;
        }
        // A new shape starts afresh: a shape left in memory by an earlier switch is never written, so it does not
        // come back either, with or without a save between.
        next_shape = MicrostructureShape();
        next_shape.structure_id = structure.name;
    }
    // A new ellipsoid starts as a sphere with the width the phase has now (ADR-0129: its FWHM is 1e-4/D in
    // 1/Å, D in µm, split by the size mixing): an Isotropic size moves into it exactly. With no size its tensor starts
    // at 0, no size broadening (ADR-0129). A new Uniaxial reads the isotropic size beside its own
    // term, which starts at 0, so it needs nothing.
    const std::string key_of_phase = datablock_key(structure.name, "structure");
    const bool new_size_model = item == "size_model" && next.size_model.value() != token;
    // A spheroid (a Uniaxial's GSAS-II form) starts as the same sphere, its two sizes equal.
    const bool new_spheroid = item == "size_axial_form" && token == "spheroid" && next.size_model.value() == "uniaxial" &&
                              next.axial_form.value() != "spheroid";
    const bool new_ellipsoid = (new_size_model && token == "ellipsoid") || new_spheroid;
    std::optional<double> sphere;
    std::optional<double> sphere_mixing;
    if (new_ellipsoid) {
        if (in_use(next.broad_gauss_size) || in_use(next.broad_lorentz_size)) {
            const bool sized = next.broad_gauss_size.value.get() != 0. || next.broad_lorentz_size.value.get() != 0.;
            if (sized && !from_sphere && doublet_carry_inexact(experiment)) throw std::invalid_argument(inexact);
            const auto widths = isotropic_size_widths(experiment, next);
            const double width = widths ? widths->first + widths->second : 0.;
            if (!widths || !(width > 0.) || !std::isfinite(width)) {
                throw std::invalid_argument("structure '" + structure.name +
                                            "' has an isotropic size with no positive width to start an "
                                            "ellipsoid from; set its terms to 0 and fixed first");
            }
            sphere = 1.e-4 / width;
            sphere_mixing = widths->first / width;
            for (Parameter* term : {&next.broad_gauss_size, &next.broad_lorentz_size}) {
                term->value = 0.;
                term->free = false;
            }
        } else if (new_spheroid) {
            sphere = kNoWidthSize;  // sizes too large to add width, shown as ∞
        }
    }
    // A model the user picks computes on its own law; an import's law goes with the model it came with.
    if (new_size_model) {
        next.ellipsoid_basis = std::string("reciprocal");
        next.axial_form = std::string("platelet");
    }
    if (shape_item) {
        set_microstructure_shape_token(next_shape, item, token);
    } else {
        set_sample_broadening_token(next, item, token);
    }
    // A new shape starts as an ellipsoid with equal lengths, a sphere in every class, so the widths above hold.
    if (start) {
        next_shape.shape = std::string("ellipsoid");
        for (Parameter* length : {&next_shape.length_1, &next_shape.length_2, &next_shape.length_3}) {
            length->value = *start;
            length->free = false;
        }
        for (Parameter* angle : {&next_shape.angle_1, &next_shape.angle_2, &next_shape.angle_3}) {
            angle->value = 0.;
            angle->free = false;
        }
        next_shape.size_tau.value = start_tau.value_or(1.);  // set with start
        next_shape.size_tau.free = false;
    }
    // The lengths the class shares are one length (crysta ties them the same way): a cubic shape has one, a
    // uniaxial one or a cylinder the first across and the third along.
    if (next.size_model.value() == "shape" && (new_shape || item == "shape")) {
        const int count = crystallite_shape_fields(structure, next_shape.shape.value())[0];
        if (count == 1) {
            const double length = start ? *start : next_shape.length_1.value.get();
            for (Parameter* length_n : {&next_shape.length_1, &next_shape.length_2, &next_shape.length_3}) {
                length_n->value = length;
            }
        } else if (count == 2) {
            next_shape.length_2.value = next_shape.length_1.value.get();
        }
        // A tau the new body cannot take would stop the calculation, so it moves to that body's largest.
        const double most = shape_tau_limit(structure, next_shape.shape.value());
        if (next_shape.size_tau.value.get() > most) next_shape.size_tau.value = most;
    }
    // Throws before any change when the structure's class does not offer the choice.
    const auto [size_labels, strain_labels] = broadening_labels_of(structure, next);
    if (next.size_model.value() == "shape") {
        crystallite_shape_fields(structure, next_shape.shape.value());  // throws for a shape the class does not offer
    }
    // The coefficients the new model drops are admitted as a phase's removal is: an alias reading one refuses before
    // anything changes, and a listed group of one goes after.
    std::function<void()> follow;
    if (Project* project = experiment.sample_broadening.host()) {
        std::set<const Parameter*> going;
        const auto gone = [&](const auto& coefficients, const auto& labels) {
            for (const auto& coefficient : coefficients) {
                if (datablock_key(coefficient->structure_id.value(), "structure") != key_of_phase) continue;
                if (std::find(labels.begin(), labels.end(), coefficient->label.value()) == labels.end())
                    going.insert(&coefficient->value);
            }
        };
        gone(experiment.size_coefficients, size_labels);
        gone(experiment.strain_coefficients, strain_labels);
        // A phase that leaves Shape drops its shape row, which a save would not write either.
        if (held_shape && next.size_model.value() != "shape") {
            for (Parameter MicrostructureShape::*member :
                 {&MicrostructureShape::length_1, &MicrostructureShape::length_2, &MicrostructureShape::length_3,
                  &MicrostructureShape::angle_1, &MicrostructureShape::angle_2, &MicrostructureShape::angle_3,
                  &MicrostructureShape::size_tau})
                going.insert(&((*held_shape).*member));
        }
        follow = admit_parameter_removal(*project, going);
    }
    std::shared_ptr<SampleBroadening> row = held;
    if (!row) {
        row = std::make_shared<SampleBroadening>();
        row->structure_id = structure.name;
    }
    if (!shape_item) {
        (*row).*sample_broadening_field(item) = token;
    }
    if (new_size_model) {
        row->ellipsoid_basis = next.ellipsoid_basis;
        row->axial_form = next.axial_form;
    }
    for (Parameter SampleBroadening::*member : {&SampleBroadening::broad_gauss_size, &SampleBroadening::broad_lorentz_size}) {
        ((*row).*member).value = (next.*member).value.get();
        ((*row).*member).free = (next.*member).free.get();
    }
    if (!held) {
        experiment.sample_broadening.push_back(row);
    }
    if (next.size_model.value() == "shape") {
        std::shared_ptr<MicrostructureShape> shape = held_shape;
        if (!shape) {
            shape = std::make_shared<MicrostructureShape>();
            shape->structure_id = structure.name;
        }
        if (shape_item) {
            (*shape).*microstructure_shape_field(item) = token;
        }
        if (new_shape) {
            shape->shape = next_shape.shape;
        }
        if (new_shape || item == "shape") {
            for (Parameter MicrostructureShape::*member :
                 {&MicrostructureShape::length_1, &MicrostructureShape::length_2, &MicrostructureShape::length_3,
                  &MicrostructureShape::angle_1, &MicrostructureShape::angle_2, &MicrostructureShape::angle_3,
                  &MicrostructureShape::size_tau}) {
                ((*shape).*member).value = (next_shape.*member).value.get();
                ((*shape).*member).free = (next_shape.*member).free.get();
            }
        }
        if (!held_shape) {
            experiment.microstructure_shape.push_back(shape);
        }
    } else if (held_shape) {
        std::vector<std::shared_ptr<MicrostructureShape>> kept;
        for (const auto& shape : experiment.microstructure_shape)
            if (shape != held_shape) kept.push_back(shape);
        experiment.microstructure_shape.assign(std::move(kept));
    }
    if (sphere_mixing) {
        row->size_mixing.value = *sphere_mixing;
    }
    conform_coefficients(experiment.size_coefficients, structure.name, size_labels);
    conform_coefficients(experiment.strain_coefficients, structure.name, strain_labels);
    // The sphere in the ellipsoid's terms: the diagonal of the inverse-squared size tensor, whose diagonal terms
    // together are its trace in every Laue class (crysta's invariant_tensor_basis).
    if (sphere) {
        for (const auto& coefficient : experiment.size_coefficients) {
            if (datablock_key(coefficient->structure_id.value(), "structure") != key_of_phase) continue;
            const std::string& label = coefficient->label.value();
            const bool diagonal = label == "S11" || label == "S22" || label == "S33";
            coefficient->value.value = label == "D_perp" || label == "D_par" ? *sphere
                                       : diagonal                           ? 1. / (*sphere * *sphere)
                                                                            : 0.;
            coefficient->value.free = false;
        }
    }
    if (follow) follow();
}

std::array<int, 3> admit_axis(const std::array<double, 3>& hkl) { return crysta::admit_axis(hkl); }

std::array<int, 3> admit_structure_axis(const Structure& structure, const std::array<double, 3>& hkl) {
    return crysta::admit_structure_axis(to_crysta_structure(structure), hkl);
}

std::array<int, 2> crystallite_shape_fields(const Structure& structure, const std::string& shape) {
    return crysta::shape_field_counts(to_crysta_structure(structure), shape);
}

bool crystallite_shape_field_independent(const std::array<int, 2>& counts, const std::string& field) {
    return crysta::shape_field_independent(counts, field);
}

void set_sample_broadening_token(SampleBroadening& row, const std::string& item, const std::string& token) {
    // A platelet or needle Uniaxial reads the isotropic size beside its own term.
    const bool reads_size = item == "size_model" && token == "uniaxial";
    if ((item == "size_model" || item == "strain_model") && token != "isotropic" && !reads_size) {
        const bool size = item == "size_model";
        const std::array<const Parameter*, 2> terms =
            size ? std::array<const Parameter*, 2>{&row.broad_gauss_size, &row.broad_lorentz_size}
                 : std::array<const Parameter*, 2>{&row.broad_gauss_strain, &row.broad_lorentz_strain};
        if (std::any_of(terms.begin(), terms.end(),
                        [](const Parameter* term) { return in_use(*term); })) {
            const std::string kind = size ? "size" : "strain";
            throw std::invalid_argument("structure '" + row.structure_id.value() + "' has isotropic " + kind +
                                        " broadening; set its terms to 0 and fixed before choosing another " + kind +
                                        " model");
        }
    }
    row.*sample_broadening_field(item) = token;
}

void set_microstructure_shape_token(MicrostructureShape& row, const std::string& item, const std::string& token) {
    row.*microstructure_shape_field(item) = token;
}

detail::WrittenText SampleBroadening::* sample_broadening_field(const std::string& item) {
    static const std::map<std::string, detail::WrittenText SampleBroadening::*> fields{
        {"size_model", &SampleBroadening::size_model},
        {"strain_model", &SampleBroadening::strain_model},
        {"size_ellipsoid_form", &SampleBroadening::ellipsoid_basis},
        {"size_axial_form", &SampleBroadening::axial_form}};
    const auto found = fields.find(item);
    if (found == fields.end()) throw std::invalid_argument("'" + item + "' is not a microstructure choice");
    return found->second;
}

detail::WrittenText MicrostructureShape::* microstructure_shape_field(const std::string& item) {
    static const std::map<std::string, detail::WrittenText MicrostructureShape::*> fields{
        {"shape", &MicrostructureShape::shape}, {"shape_axis", &MicrostructureShape::shape_axis}};
    const auto found = fields.find(item);
    if (found == fields.end()) throw std::invalid_argument("'" + item + "' is not a crystallite shape choice");
    return found->second;
}

void settle_isotropic_models(ExperimentBase& experiment) {
    const bool tof = experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    for (const auto& row : experiment.sample_broadening) {
        const std::string id = row->structure_id.value();
        const std::string key = datablock_key(id, "structure");
        const auto mu = std::find_if(
            experiment.strain_coefficients.begin(), experiment.strain_coefficients.end(), [&](const auto& coefficient) {
                return datablock_key(coefficient->structure_id.value(), "structure") == key &&
                       coefficient->label.value() == "mu";
            });
        if (row->strain_model.value() == "isotropic" && mu != experiment.strain_coefficients.end()) {
            const double xi = row->strain_mixing.value.get();
            const bool mu_free = (*mu)->value.free.get(), xi_free = row->strain_mixing.free.get();
            if (!crysta::mu_freedom_repeatable(mu_free, xi, xi_free)) {
                throw std::invalid_argument("structure '" + id +
                                            "' fits only one of its microstrain mu and its Lorentzian fraction, which "
                                            "the isotropic Gaussian and Lorentzian strain terms cannot repeat; free "
                                            "both or fix both");
            }
            const crysta::MuStrainTerms terms =
                crysta::mu_strain_terms((*mu)->value.value.get(), mu_free, xi, xi_free, tof,
                                        experiment.instrument.calib_d_to_tof_linear.value.get());
            row->broad_gauss_strain.value = terms.values[0];
            row->broad_gauss_strain.free = terms.free[0];
            row->broad_lorentz_strain.value = terms.values[1];
            row->broad_lorentz_strain.free = terms.free[1];
            row->strain_mixing.value = 0.;
            row->strain_mixing.free = false;
            experiment.strain_coefficients.erase_at(
                static_cast<std::size_t>(std::distance(experiment.strain_coefficients.begin(), mu)));
        }
        const auto settle = [&](const std::string& kind, auto& model, const Parameter& gauss, const Parameter& lorentz,
                                const char* gauss_name, const char* lorentz_name) {
            // FullProf's platelet/needle model reads the isotropic size as its own isotropic part (Y + LorSiz f).
            const crysta::IsotropicReading reading = crysta::isotropic_reading(
                in_use(gauss) || in_use(lorentz), model.value(), kind == "size" && reads_isotropic_size(*row));
            if (reading == crysta::IsotropicReading::Unchanged) return;
            if (reading == crysta::IsotropicReading::Isotropic) {
                model = std::string("isotropic");
                return;
            }
            throw std::invalid_argument(std::string("structure '")
                                            .append(id)
                                            .append("' sets ")
                                            .append(crysta::microstructure::kLoop)
                                            .append(".")
                                            .append(in_use(gauss) ? gauss_name : lorentz_name)
                                            .append(" beside the ")
                                            .append(kind)
                                            .append(" model '")
                                            .append(model.value())
                                            .append("'; an isotropic and an anisotropic ")
                                            .append(kind)
                                            .append(" model are not set together"));
        };
        settle("size", row->size_model, row->broad_gauss_size, row->broad_lorentz_size, "size_gauss",
               "size_lorentz");
        settle("strain", row->strain_model, row->broad_gauss_strain, row->broad_lorentz_strain, "strain_gauss",
               "strain_lorentz");
    }
    drop_unused_microstructure_rows(experiment);
}

// A phase with neither a size nor a strain model, and no isotropic term set, has no row in a saved file, so it
// has none in the project either: what is saved reopens as the same project.
void drop_unused_microstructure_rows(ExperimentBase& experiment) {
    for (std::size_t i = experiment.sample_broadening.size(); i-- > 0;) {
        const SampleBroadening& row = *experiment.sample_broadening[i];
        if (!row_written(row) && !row.size_mixing.free.get() && !row.strain_mixing.free.get()) {
            experiment.sample_broadening.erase_at(i);
        }
    }
}

std::vector<std::pair<std::string, std::string>> move_tch_lorentz(ExperimentBase& experiment, Project* project,
                                                                 const std::function<void(const std::string&)>& on_kept,
                                                                 bool preserve_fixed_zero) {
    std::vector<std::pair<std::string, std::string>> moved;
    if (experiment.effective_beam_mode() != BeamModeEnum::CONSTANT_WAVELENGTH || experiment.linked_structures.empty()) {
        return moved;
    }
    struct Kind {
        OptionalParameter PeakBase::*from;
        Parameter SampleBroadening::*to;
        detail::WrittenText SampleBroadening::*model;
        const char* old_name;
        const char* new_name;
        const char* kind;
    };
    // X and Y in crysta::kLegacyTchTerms' order, each with the term it reads as.
    static const std::array<Kind, 2> kKinds{{
        {&PeakBase::broad_lorentz_x, kIsotropicTerms[crysta::kLegacyTchTerms[0].second],
         &SampleBroadening::strain_model,
         crysta::kLegacyTchTerms[0].first, crysta::kIsotropicBroadening[crysta::kLegacyTchTerms[0].second], "strain"},
        {&PeakBase::broad_lorentz_y, kIsotropicTerms[crysta::kLegacyTchTerms[1].second], &SampleBroadening::size_model,
         crysta::kLegacyTchTerms[1].first, crysta::kIsotropicBroadening[crysta::kLegacyTchTerms[1].second], "size"},
    }};
    const auto row_of = [&experiment](const std::string& id) { return phase_row(experiment.sample_broadening, id); };
    for (const Kind& kind : kKinds) {
        OptionalParameter& source = experiment.peak.*kind.from;
        if (!source || (!preserve_fixed_zero && source->value.get() == 0. && !source->free.get())) continue;
        // X tan θ and Y / cos θ add to every phase's Lorentzian strain and size, which read the same way, so each
        // phase's term takes their sum. A phase whose model of that kind reads no isotropic term cannot hold it, so
        // the term stays an instrument term, named through `on_kept` (or refused without it). FullProf's platelet and
        // needle model reads the isotropic size as its own (Y + LorSiz f), so it takes Y.
        bool kept = false;
        for (const auto& link : experiment.linked_structures) {
            const auto row = row_of(link->structure_id.value());
            if (row == nullptr) continue;
            const std::string& model = ((*row).*kind.model).value();
            const bool reads = !crysta::microstructure::has_own_model(model) ||
                               (std::string(kind.kind) == "size" && reads_isotropic_size(*row));
            if (!reads) {
                const std::string message =
                    "experiment '" + experiment.name.value() + "' sets the TCH " + (kind.kind[1] == 't' ? "X" : "Y") +
                    " (_peak." + kind.old_name + "), which is each phase's Lorentzian " + kind.kind +
                    ", while structure '" + link->structure_id.value() + "' has the " + kind.kind + " model '" + model +
                    "', which has no isotropic " + kind.kind + " term";
                if (!on_kept) {
                    throw std::invalid_argument(message + "; set it to 0, or the structure's " + kind.kind +
                                                " model to isotropic");
                }
                on_kept(message + ", so it stays an instrument term (Peak profile · Instrument)");
                kept = true;
                break;
            }
        }
        if (kept) continue;
        for (const auto& link : experiment.linked_structures) {
            auto row = row_of(link->structure_id.value());
            if (row == nullptr) {
                row = std::make_shared<SampleBroadening>();
                row->structure_id = link->structure_id.value();
                experiment.sample_broadening.push_back(row);
            }
            Parameter& term = (*row).*kind.to;
            const double held = term.value.get();
            const std::optional<double> held_su = term.uncertainty.get();
            const std::optional<double> su = source->uncertainty.get();
            term.value = held + source->value.get();
            term.uncertainty = held == 0. || !held_su ? su : su ? std::optional<double>(std::hypot(*held_su, *su)) : held_su;
            term.free = term.free.get() || source->free.get();
            detail::WrittenText& phase_model = (*row).*kind.model;
            if (phase_model.value() == "none" && in_use(term)) {
                phase_model = std::string("isotropic");
            }
        }
        // One X or Y is one parameter: its copies in two or more phases fit as one shared group, named after the
        // first enabled phase's copy, as an older file's are (io.cpp, group_legacy_isotropic).
        if (project != nullptr && source->free.get() && experiment.linked_structures.size() > 1) {
            const std::string name = detail::microstructure_term_name(
                datablock_key(experiment.name.value(), "experiment"),
                datablock_key(detail::legacy_width_owner(experiment).structure_id.value(), "structure"), kind.new_name);
            const bool listed = std::any_of(project->sequential_fit.shared.begin(),
                                            project->sequential_fit.shared.end(), [&name](const auto& row) {
                                                return row->parameter_unique_name.value() == name;
                                            });
            if (!listed) {
                ParametricSharedParameter row;
                row.parameter_unique_name = name;
                project->sequential_fit.shared.push_back(row);
            }
        }
        source->value = 0.;
        source->uncertainty = 0.;
        source->free = false;
        moved.emplace_back(kind.old_name, kind.new_name);
    }
    return moved;
}

void rekey_sample_broadening(Structure& structure) {
    Project* project = project_holding(structure);
    if (project == nullptr) {
        return;
    }
    const std::string key = datablock_key(structure.name, "structure");
    for (const auto& experiment : project->experiments) {
        for (const auto& row : experiment->sample_broadening) {
            if (datablock_key(row->structure_id.value(), "structure") != key) {
                continue;
            }
            try {
                const auto [size_labels, strain_labels] = broadening_labels_of(structure, *row);
                conform_coefficients(experiment->size_coefficients, structure.name, size_labels);
                conform_coefficients(experiment->strain_coefficients, structure.name, strain_labels);
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the calculation names the record
            }
        }
    }
}

void set_reflns_threshold_sigma(ExperimentBase& experiment, std::optional<double> sigma) {
    experiment.reflns_threshold_sigma =
        sigma ? std::optional<double>(crysta::check_threshold_sigma(*sigma, "_reflns.threshold_sigma"))
              : std::nullopt;
}

void set_reflns_threshold_basis(ExperimentBase& experiment, std::optional<std::string> basis) {
    experiment.reflns_threshold_basis =
        basis ? std::optional<std::string>(crysta::read_threshold_basis(*basis)) : std::nullopt;
}

void set_refine_ls_threshold_sigma(Project& project, std::optional<double> sigma) {
    project.refine_ls_threshold_sigma =
        sigma ? std::optional<double>(crysta::check_threshold_sigma(*sigma, "_refine_ls.threshold_sigma"))
              : std::nullopt;
}

void set_sin_theta_over_lambda_max(ExperimentBase& experiment, std::optional<double> limit) {
    if (!limit) {
        experiment.sin_theta_over_lambda_max.reset();
        return;
    }
    // The same rule as reading `_data_range.sin_theta_over_lambda_max`.
    const std::string key = crysta::kSinThetaOverLambdaMaxKey;
    if (!experiment.reflections || experiment.effective_beam_mode() != BeamModeEnum::CONSTANT_WAVELENGTH) {
        throw std::invalid_argument(key + " applies to a constant-wavelength single crystal only");
    }
    if (!experiment.reflections->index_h.get().empty()) {
        throw std::invalid_argument(key + " beside measured reflections, which are what it calculates");
    }
    if (!std::isfinite(*limit) || !(*limit > 0.0)) {
        throw std::invalid_argument(key + " must be a finite number above 0");
    }
    experiment.sin_theta_over_lambda_max = limit;
}

std::string reflns_threshold_expression(const ExperimentBase& experiment) {
    crysta::BraggPdExperiment crystal = crysta::single_crystal_experiment(crysta::BeamModeEnum::ConstantWavelength);
    crystal.reflns_threshold_sigma = experiment.reflns_threshold_sigma;
    crystal.reflns_threshold_basis = experiment.reflns_threshold_basis;
    return crysta::threshold_expression(crystal);
}

std::vector<std::string> absorption_file_tokens(BeamModeEnum mode) {
    return crysta::file_tokens(crysta::TokenField::AbsorptionType, crysta_kind(mode));
}

std::string absorption_file_token(BeamModeEnum mode, const std::string& token) {
    const crysta::BeamModeEnum kind = crysta_kind(mode);
    const std::vector<std::string> spellings =
        crysta::file_tokens(crysta::TokenField::AbsorptionType, kind);
    if (std::find(spellings.begin(), spellings.end(), token) != spellings.end()) {
        return token;
    }
    const std::vector<std::string> registry =
        crysta::model_tokens(crysta::TokenField::AbsorptionType, kind);
    if (std::find(registry.begin(), registry.end(), token) != registry.end()) {
        return crysta::file_token_from_model(crysta::TokenField::AbsorptionType, kind, token);
    }
    std::string spelled;
    for (std::size_t i = 0; i < spellings.size(); ++i) {
        spelled += i == 0 ? "" : (i + 1 == spellings.size() ? " or " : ", ");
        spelled += spellings[i];
    }
    throw std::invalid_argument(
        std::string("unknown ") +
        (mode == BeamModeEnum::CONSTANT_WAVELENGTH ? "CW" : "TOF") + " _absorption.type '" +
        token + "' (the registry spells " + spelled + ")");
}

void register_engine_peak_type(const std::string& token, BeamModeEnum mode) {
    if (crysta::PeakFactory::rows().count(token) == 0) {
        crysta::PeakFactory::register_type(token, {{crysta_kind(mode), true}, nullptr});
    }
}

std::string absorption_registry_token(BeamModeEnum mode, const std::string& file_token) {
    return crysta::model_token_from_file(crysta::TokenField::AbsorptionType, crysta_kind(mode),
                                         file_token);
}

std::string engine_model_dump(const Project& project) {
    const BuiltExperiments banks = calculation_banks(project.experiments);
    crysta::Project engine(to_crysta_structures(project), experiment_list(banks));
    fill_crysta_relations(project, engine);
    return crysta::model_dump(engine);
}

bool engine_folds_reflections(const Project& project) {
    const BuiltExperiments banks = calculation_banks(project.experiments);
    const crysta::Project engine(to_crysta_structures(project), experiment_list(banks));
    return crysta::folds_reflections(engine);
}

std::vector<double> single_crystal_nuclear_share(const Project& project, std::size_t experiment_index) {
    if (experiment_index >= project.experiments.size() || !project.experiments[experiment_index]->reflections) {
        return {};
    }
    // The calculated F² with the moments as they are, or all at zero.
    const auto f_squared = [&](bool zero_moments) {
        const BuiltExperiments banks = calculation_banks(project.experiments);
        crysta::Project engine(to_crysta_structures(project), experiment_list(banks));
        fill_crysta_relations(project, engine);
        if (zero_moments) {
            // Every parameter takes its related value first, then the relations go: a constraint fixing a moment
            // would otherwise set it again before the calculation, and the nuclear part would equal the total.
            crysta::apply_relations(engine, false);
            engine.aliases.clear();
            engine.constraints.clear();
        }
        bool moments = false;
        for (crysta::Structure& structure : engine.structures) {
            for (crysta::AtomSiteMoment& row : structure.atom_site_moment) {
                for (crysta::Parameter& component : row.moment) {
                    moments = moments || component.value() != 0.0;
                    if (zero_moments) {
                        component.set_value(0.0);
                    }
                }
            }
        }
        if (!moments) {
            return std::vector<double>();
        }
        const crysta::Column<double>& column =
            crysta::current(engine, engine.experiments.at(experiment_index), crysta::DueEstimates::Defer)
                .refln()
                .f_squared_calc;
        return std::vector<double>(column.begin(), column.end());
    };
    try {
        const std::vector<double> total = f_squared(false);
        const std::vector<double> nuclear = total.empty() ? total : f_squared(true);
        if (total.empty() || nuclear.size() != total.size()) {
            return {};
        }
        std::vector<double> share(total.size());
        for (std::size_t i = 0; i < share.size(); ++i) {
            share[i] = total[i] > 0.0 ? std::clamp(nuclear[i] / total[i], 0.0, 1.0) : 1.0;
        }
        return share;
    } catch (const std::exception&) {
        return {};
    }
}

std::uint64_t engine_structure_factor_evaluations() noexcept {
    return crysta::structure_factor_evaluations();
}

std::uint64_t engine_symmetry_answers() noexcept { return crysta::symmetry_answers_worked_out(); }

std::uint64_t structure_conversions() noexcept { return converted_structures.load(std::memory_order_relaxed); }

void Project::publish_calculation(DueEstimates due) {
    const BuiltExperiments banks = calculation_banks(experiments);
    std::vector<std::shared_ptr<const detail::ComputedSource>> sources;
    sources.reserve(experiments.size());
    for (const auto& bank_item : experiments) {
        // What this bank is calculated from, read before anything is published.
        sources.push_back(std::make_shared<const detail::ComputedSource>(detail::ComputedSource{
            detail::calculation_inputs(structures, *bank_item), experiments.record(),
            structures.record(), edits_.record(), edits_.record()->epoch.value(), link(), aliases.record(),
            constraints.record(), detail::relation_inputs(aliases, constraints)}));
    }
    const SetAside aside = set_aside(*this);
    // Within a fit's last publication (kept_engine) the engine its trial calculated is reused when this project has
    // the same values: the trial is a copy, so every write identity differs and only the values can be compared.
    std::vector<std::string> inputs;
    if (kept_engine != nullptr) {
        inputs.reserve(experiments.size() + 1);
        for (const auto& bank_item : experiments) inputs.push_back(detail::calculation_values(structures, *bank_item));
        inputs.push_back(detail::relation_values(aliases, constraints));
    }
    std::unique_ptr<crysta::Project> built;
    const bool reuse = kept_engine != nullptr && kept_engine->engine && kept_engine->inputs == inputs;
    if (!reuse) {
        built = std::make_unique<crysta::Project>(to_crysta_structures(*this, true, aside), experiment_list(banks));
        fill_crysta_relations(*this, *built, aside);
        ++engine_calculations();
    }
    crysta::Project& engine = built ? *built : *kept_engine->engine;

    std::vector<PdDataBase> data;
    std::vector<PowderReflnDataBase> reflections;
    data.reserve(experiments.size());
    reflections.reserve(experiments.size());
    for (std::size_t index = 0; index < experiments.size(); ++index) {
        const crysta::ComputedUnits& units = crysta::current(
            engine, engine.experiments[index],
            due == DueEstimates::Run ? crysta::DueEstimates::Run : crysta::DueEstimates::Defer);
        // A calculation holding an infinity is not a result (crysta's one test, the residual included): the bank
        // is calculated and holds nothing, as a save writes it and a reopen reads it, and no view shows the values.
        if (crysta::holds_infinite(engine.experiments[index])) {
            data.emplace_back();
            reflections.emplace_back();
            continue;
        }
        if (const std::optional<ReflnDataBase>& measured = experiments[index]->reflections; measured.has_value()) {
            // A single crystal: its calculated F² and geometry, one value per measured reflection.
            const crysta::ComputedRefln& refln = units.refln();
            PdDataBase none;
            data.push_back(std::move(none));
            PowderReflnDataBase rows;
            rows.d_spacing = shared_column(refln.d_spacing);
            rows.sin_theta_over_lambda = shared_column(refln.sin_theta_over_lambda);
            rows.f_squared_calc = shared_column(refln.intensity_calc);
            // Without measured reflections crysta generated them: keep their Miller indices too.
            if (measured->size() == 0) {
                rows.index_h = shared_column(refln.index_h);
                rows.index_k = shared_column(refln.index_k);
                rows.index_l = shared_column(refln.index_l);
            }
            reflections.push_back(std::move(rows));
            continue;
        }
        const crysta::ComputedData& computed = units.data();
        PdDataBase columns;
        columns.d_spacing = shared_column(computed.d_spacing);
        columns.intensity_calc = shared_column(computed.intensity_calc);
        columns.intensity_bkg = shared_column(computed.intensity_bkg);
        columns.calc_status = status_column(computed.calc_status);
        columns.component_intensities_net = shared_column(computed.component_intensities_net);
        columns.component_intensities_magnetic = shared_column(computed.component_intensities_magnetic);
        columns.component_intensities_nuclear = shared_column(computed.component_intensities_nuclear);
        columns.component_order = shared_column(computed.component_order);
        columns.residual = shared_column(crysta::residual(engine.experiments[index]));
        data.push_back(std::move(columns));

        const crysta::ComputedRefln& refln = units.refln();
        PowderReflnDataBase rows;
        rows.structure_id = shared_column(refln.structure_id);
        rows.d_spacing = shared_column(refln.d_spacing);
        rows.sin_theta_over_lambda = shared_column(refln.sin_theta_over_lambda);
        rows.index_h = shared_column(refln.index_h);
        rows.index_k = shared_column(refln.index_k);
        rows.index_l = shared_column(refln.index_l);
        rows.f_calc = shared_column(refln.f_calc);
        rows.f_squared_calc = shared_column(refln.f_squared_calc);
        rows.f_m_perp_squared_calc = shared_column(refln.f_m_perp_squared_calc);
        rows.f_squared_total_calc = shared_column(refln.f_squared_total_calc);
        rows.f_squared_meas = shared_column(refln.f_squared_meas);
        rows.f_squared_meas_su = shared_column(refln.f_squared_meas_su);
        rows.position = shared_column(refln.position);
        rows.size_lvol = shared_column(refln.size_lvol);
        rows.size_larea = shared_column(refln.size_larea);
        rows.strain = shared_column(refln.strain);
        reflections.push_back(std::move(rows));
    }
    for (std::size_t index = 0; index < experiments.size(); ++index) {
        BraggPdExperiment& bank = *experiments[index];
        if (bank.reflections) {
            bank.reflections->d_spacing = std::move(reflections[index].d_spacing);
            bank.reflections->sin_theta_over_lambda = std::move(reflections[index].sin_theta_over_lambda);
            bank.reflections->intensity_calc = std::move(reflections[index].f_squared_calc);
            bank.reflections->generated_index_h = std::move(reflections[index].index_h);
            bank.reflections->generated_index_k = std::move(reflections[index].index_k);
            bank.reflections->generated_index_l = std::move(reflections[index].index_l);
            bank.computed_source = std::move(sources[index]);
            continue;
        }
        PdDataBase& target = *bank.data;  // NOLINT(bugprone-unchecked-optional-access): a powder always holds its pattern or grid
        target.d_spacing = std::move(data[index].d_spacing);
        target.intensity_calc = std::move(data[index].intensity_calc);
        target.intensity_bkg = std::move(data[index].intensity_bkg);
        target.calc_status = std::move(data[index].calc_status);
        target.component_intensities_net = std::move(data[index].component_intensities_net);
        target.component_intensities_magnetic = std::move(data[index].component_intensities_magnetic);
        target.component_intensities_nuclear = std::move(data[index].component_intensities_nuclear);
        target.component_order = std::move(data[index].component_order);
        target.residual = std::move(data[index].residual);
        bank.refln = std::move(reflections[index]);
        bank.computed_source = std::move(sources[index]);
    }
    for (auto& bank : experiments) {
        bank->carried_calculation = false;
    }
    if (kept_engine != nullptr && !kept_engine->engine && built) {
        kept_engine->inputs = std::move(inputs);
        kept_engine->engine = std::move(built);
    }
}
// --- (edi ADR-0020 §1): the publication transaction -------------------------------

namespace {
void capture_work_memberships(const Project& live,WorkStamps& stamps,
                              std::shared_ptr<const detail::EditRecord> edits) {
    stamps.experiments = live.experiments.record();
    stamps.structures = live.structures.record();
    stamps.experiments_generation = live.experiments.generation();
    stamps.structures_generation = live.structures.generation();
    stamps.edits = std::move(edits);
    stamps.edits_at = stamps.edits->epoch.value();
    stamps.aliases = live.aliases.record();
    stamps.constraints = live.constraints.record();
}
}

WorkStamps work_stamps(const Project& live) {
    WorkStamps stamps;
    stamps.experiment_inputs.reserve(live.experiments.size());
    for (const auto& bank_item : live.experiments) {
        stamps.experiment_inputs.push_back(detail::calculation_inputs(live.structures, *bank_item));
    }
    stamps.structure_inputs.reserve(live.structures.size());
    for (const auto& structure_item : live.structures) {
        stamps.structure_inputs.push_back(detail::geometry_inputs(*structure_item));
    }
    capture_work_memberships(live,stamps,live.edits_.record());
    stamps.relations = detail::relation_inputs(live.aliases, live.constraints);
    return stamps;
}

WorkStamps work_stamps(const Project& live,std::size_t construction_bytes) {
    std::size_t used=0;
    const auto charge=[&](std::size_t bytes){if(bytes>construction_bytes-used)throw std::length_error("Scientific stamp capture exceeds capacity");used+=bytes;};
    charge(sizeof(WorkStamps));
    for(const auto count:{live.experiments.size(),live.structures.size()}) {
        if(count>(construction_bytes-used)/sizeof(std::string))throw std::length_error("Scientific stamp rows exceed capacity");
        charge(count*sizeof(std::string));
    }
    if(!live.aliases.empty())charge(detail::relation_name_preparation_bytes(live,construction_bytes-used));
    // Count and write share the original canonical traversals. No scientific
    // model is copied and no callback can alter the source between these passes.
    for(const auto& experiment:live.experiments){charge(detail::calculation_inputs_size(live.structures,*experiment,construction_bytes-used));charge(1);}
    for(const auto& structure:live.structures){charge(detail::geometry_inputs_size(*structure,construction_bytes-used));charge(1);}
    charge(detail::relation_inputs_size(live.aliases,live.constraints,construction_bytes-used));charge(1);
    WorkStamps stamps;
    stamps.experiment_inputs.reserve(live.experiments.size());
    for(const auto& experiment:live.experiments) {
        std::string inputs;inputs.reserve(detail::calculation_inputs_size(live.structures,*experiment,construction_bytes));
        detail::calculation_inputs_into(inputs,live.structures,*experiment);stamps.experiment_inputs.push_back(std::move(inputs));
    }
    stamps.structure_inputs.reserve(live.structures.size());
    for(const auto& structure:live.structures) {
        std::string inputs;inputs.reserve(detail::geometry_inputs_size(*structure,construction_bytes));
        detail::geometry_inputs_into(inputs,*structure);stamps.structure_inputs.push_back(std::move(inputs));
    }
    stamps.relations.reserve(detail::relation_inputs_size(live.aliases,live.constraints,construction_bytes));
    detail::relation_inputs_into(stamps.relations,live.aliases,live.constraints);
    capture_work_memberships(live,stamps,live.edits_.record());
    return stamps;
}

WorkSnapshot snapshot_for_work(const Project& live) {
    // The stamps first, then the copy: a write after this call is newer than both.
    WorkStamps stamps = work_stamps(live);
    WorkSnapshot snapshot{live, std::move(stamps)};
    // The copy keeps no reference to a live record: what it shares with the live project is
    // immutable buffers only.
    for (const auto& bank_item : snapshot.project.experiments) {
        bank_item->computed_source.reset();
    }
    detail::GeometrySource copied;
    record_relations(copied, &snapshot.project);
    for (std::size_t at = 0; at < snapshot.project.structures.size(); ++at) {
        Structure& structure = *snapshot.project.structures[at];
        const bool current = geometry_current_in(live, *live.structures[at], snapshot.stamps.relations);
        structure.geometry_source.reset();
        // A geometry the live structure holds now describes the copy too, recorded against the copy alone.
        if (current) {
            detail::GeometrySource source = copied;
            source.inputs = detail::geometry_inputs(structure);
            structure.geometry_source = std::make_shared<const detail::GeometrySource>(std::move(source));
        }
    }
    return snapshot;
}

namespace {
// The calculation's own two trace events: Calculating now, Calculated when the call returns.
class CalculationTrace {
   public:
    explicit CalculationTrace(const WorkSnapshot& snapshot) : snapshot_(snapshot) {
        if (snapshot_.trace) {
            snapshot_.trace(work::EventKind::Calculating);
        }
    }
    ~CalculationTrace() {
        // A destructor must not throw: a trace sink that fails loses this event rather than ending the program.
        try {
            if (snapshot_.trace) {
                snapshot_.trace(work::EventKind::Calculated);
            }
        } catch (...) {
        }
    }
    CalculationTrace(const CalculationTrace&) = delete;
    CalculationTrace& operator=(const CalculationTrace&) = delete;

   private:
    const WorkSnapshot& snapshot_;
};
}  // namespace

namespace {
// crysta's refusal of a type symbol no scattering table holds, in the user's words: the symbol and the element a
// case fix gives. A symbol that names an element keeps crysta's own message.
std::string type_symbol_refusal(const std::string& refusal) {
    static const std::string missing = "no neutron scattering length for element '";
    const std::size_t at = refusal.find(missing);
    if (at == std::string::npos) return refusal;
    const std::size_t from = at + missing.size();
    const std::size_t to = refusal.find('\'', from);
    if (to == std::string::npos) return refusal;
    const std::string symbol = refusal.substr(from, to - from);
    if (symbol.empty() || names_element(symbol)) return refusal;
    std::string text = "Type symbol " + symbol + " is not an element name";
    if (const std::string fixed = element_case(symbol); fixed != symbol) text += "; did you mean " + fixed + "?";
    return text;
}
}  // namespace

CalculationResult calculate(WorkSnapshot& snapshot, const work::CancelToken& token) {
    const CalculationTrace traced(snapshot);
    CalculationResult result;
    result.stamps = snapshot.stamps;
    if (token.cancelled()) {
        result.cancelled = true;
        return result;
    }
    // A refused reflection table changes nothing: publish keeps what is shown.
    if (std::string why = detail::reflection_refusal(snapshot.project); !why.empty()) {
        result.refusal = std::move(why);
        result.kept = true;
        return result;
    }
    const auto& experiments = snapshot.project.experiments;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> previous_estimates;
    previous_estimates.reserve(experiments.size());
    for (const auto& bank : experiments) {
        previous_estimates.emplace_back(bank->background_estimate_inputs, bank->background_estimate_points);
    }
    std::string refusal;
    try {
        snapshot.project.calculate(snapshot.estimates);
    } catch (const std::exception& error) {
        refusal = type_symbol_refusal(error.what());
    } catch (...) {
        refusal = "the calculation failed";
    }
    if (refusal.empty() == false && refusal.find_first_not_of(' ') == std::string::npos) {
        refusal = "the calculation was refused";
    }
    if (token.cancelled()) {
        result.cancelled = true;
        return result;
    }
    result = stage_computed(snapshot.project, std::move(result.stamps), std::move(refusal));
    for (std::size_t index = 0; index < experiments.size(); ++index) {
        const auto& bank = *experiments[index];
        const auto [inputs, points] = previous_estimates[index];
        if (bank.background_estimate_inputs != inputs || bank.background_estimate_points != points) {
            result.backgrounds.push_back({index, inputs, points, capture_background(bank)});
        }
    }
    return result;
}

namespace {
// What the user reads: the wavelength and the reflection it cannot reach, in plain words (the owner, 2026-12-03);
// another reason keeps crysta's words.
std::string plain_wavelength_refusal(double value, const std::string& reason) {
    static const std::regex reflection(R"(reflection (-?\d+) (-?\d+) (-?\d+) is beyond the reach)");
    std::smatch found;
    if (!std::regex_search(reason, found, reflection))
        return "the calculation cannot hold this wavelength: " + reason;
    std::ostringstream text;
    text << value << " Å is too long for this data: reflection (" << found[1] << " " << found[2] << " " << found[3]
         << ") cannot be reached. Enter the wavelength the data was measured with.";
    return text.str();
}
}  // namespace

std::string wavelength_refusal(const Project& live, const Parameter& parameter, double value) {
    std::size_t holder = live.experiments.size();
    bool second = false;
    for (std::size_t index = 0; index < live.experiments.size(); ++index) {
        const InstrumentBase& instrument = live.experiments[index]->instrument;
        if (instrument.setup_wavelength && &*instrument.setup_wavelength == &parameter) {
            holder = index;
        } else if (instrument.setup_wavelength_2 && &*instrument.setup_wavelength_2 == &parameter) {
            holder = index;
            second = true;
        }
    }
    if (holder == live.experiments.size()) {
        return {};
    }
    try {
        WorkSnapshot candidate = snapshot_for_work(live);
        return wavelength_refusal_in(candidate.project, holder, second, value);
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the calculation reports it
    }
    return {};
}

std::string wavelength_refusal_in(Project& project, std::size_t holder, bool second, double value) {
    try {
        InstrumentBase& instrument = project.experiments[holder]->instrument;
        assign_value(second ? *instrument.setup_wavelength_2 : *instrument.setup_wavelength, value);
        // The engine project as Project::calculate prepares and builds it, every dependent at its value.
        settle_relations(project);
        const BuiltExperiments banks = calculation_banks(project.experiments);
        crysta::Project engine(to_crysta_structures(project), experiment_list(banks));
        fill_crysta_relations(project, engine);
        // Every bank: a relation can move another bank's cell or range with this wavelength.
        for (std::size_t index = 0; index < project.experiments.size(); ++index) {
            if (const std::optional<std::string> refusal =
                    crysta::reflection_list_refusal(engine, engine.experiments[index])) {
                return plain_wavelength_refusal(value, *refusal);
            }
        }
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the calculation reports it
    }
    return {};
}

CalculationResult stage_computed(const Project& calculated, WorkStamps stamps, std::string refusal) {
    CalculationResult result;
    result.stamps = std::move(stamps);
    result.refusal = std::move(refusal);
    // The dependents as the calculation completed them, so the live project holds them beside the arrays.
    for (const NamedParameter& dependent : named_dependents(calculated)) {
        result.completed.emplace_back(dependent.unique_name, dependent.parameter->value.get());
    }
    // The geometry is staged whatever the pattern did, as Project::calculate() stores it first.
    result.geometry.reserve(calculated.structures.size());
    const std::string relations = detail::relation_inputs(calculated.aliases, calculated.constraints);
    for (const auto& structure_item : calculated.structures) {
        if (geometry_current_in(calculated, *structure_item, relations)) {
            result.geometry.emplace_back(structure_item->geometry);
        } else {
            result.geometry.emplace_back(std::nullopt);
        }
    }
    if (result.refusal.empty()) {
        for (const auto& bank_item : calculated.experiments) {
            if (!bank_item->computed_current()) {
                // Project::refresh_calculated_pattern() clears what it cannot calculate, and keeps no message.
                result.refusal = "the model cannot be calculated";
            }
        }
    }
    if (!result.refusal.empty()) {
        return result;
    }
    result.data.reserve(calculated.experiments.size());
    result.refln.reserve(calculated.experiments.size());
    for (const auto& bank_item : calculated.experiments) {
        if (bank_item->reflections.has_value()) {  // a single crystal's calculated F², by reflection
            PowderReflnDataBase rows;
            rows.d_spacing = bank_item->reflections->d_spacing;
            rows.sin_theta_over_lambda = bank_item->reflections->sin_theta_over_lambda;
            rows.f_squared_calc = bank_item->reflections->intensity_calc;
            rows.index_h = bank_item->reflections->generated_index_h;
            rows.index_k = bank_item->reflections->generated_index_k;
            rows.index_l = bank_item->reflections->generated_index_l;
            result.data.emplace_back();
            result.refln.push_back(std::move(rows));
            continue;
        }
        PdDataBase columns;
        if (bank_item->data.has_value()) {
            const PdDataBase& computed = *bank_item->data;
            columns.d_spacing = computed.d_spacing;
            columns.intensity_calc = computed.intensity_calc;
            columns.intensity_bkg = computed.intensity_bkg;
            columns.calc_status = computed.calc_status;
            columns.component_intensities_net = computed.component_intensities_net;
            columns.component_intensities_magnetic = computed.component_intensities_magnetic;
            columns.component_intensities_nuclear = computed.component_intensities_nuclear;
            columns.component_order = computed.component_order;
            columns.residual = computed.residual;
        }
        result.data.push_back(std::move(columns));
        result.refln.push_back(bank_item->refln);
    }
    return result;
}

bool unchanged_since(const Project& live, const WorkStamps& stamps) {
    const std::shared_ptr<detail::EditRecord>& edits = live.edits_.record();
    if (live.experiments.record() != stamps.experiments ||
        live.structures.record() != stamps.structures ||
        live.experiments.generation() != stamps.experiments_generation ||
        live.structures.generation() != stamps.structures_generation || edits != stamps.edits ||
        edits->epoch.value() != stamps.edits_at || live.aliases.record() != stamps.aliases ||
        live.constraints.record() != stamps.constraints ||
        detail::relation_inputs(live.aliases, live.constraints) != stamps.relations) {
        return false;
    }
    if (stamps.experiment_inputs.size() != live.experiments.size() ||
        stamps.structure_inputs.size() != live.structures.size()) {
        return false;
    }
    for (std::size_t index = 0; index < live.experiments.size(); ++index) {
        if (detail::calculation_inputs(live.structures, *live.experiments[index]) !=
            stamps.experiment_inputs[index]) {
            return false;
        }
    }
    for (std::size_t index = 0; index < live.structures.size(); ++index) {
        if (detail::geometry_inputs(*live.structures[index]) != stamps.structure_inputs[index]) {
            return false;
        }
    }
    return true;
}

PublishOutcome publish(Project& live, CalculationResult&& result) {
    const WorkStamps& stamps = result.stamps;
    const std::size_t banks = live.experiments.size();
    const std::size_t structures = live.structures.size();
    // --- preflight: nothing the result depends on was written since the snapshot -----------------
    if (result.cancelled || !unchanged_since(live, stamps)) {
        return PublishOutcome::Superseded;
    }
    if (result.kept) {  // refused before anything was calculated: nothing to write
        return PublishOutcome::Published;
    }
    if (result.geometry.size() != structures) {
        return PublishOutcome::Superseded;
    }
    const bool refused = !result.refusal.empty();
    if (!refused && (result.data.size() != banks || result.refln.size() != banks)) {
        return PublishOutcome::Superseded;
    }
    for (std::size_t index = 0; index < banks; ++index) {
        if (!refused && !live.experiments[index]->data.has_value() &&
            !live.experiments[index]->reflections.has_value()) {
            return PublishOutcome::Superseded;
        }
    }
    for (const auto& update : result.backgrounds) {
        if (update.experiment >= banks) {
            return PublishOutcome::Superseded;
        }
        const auto& bank = *live.experiments[update.experiment];
        if (bank.background_estimate_inputs != update.previous_inputs ||
            bank.background_estimate_points != update.previous_points) {
            return PublishOutcome::Superseded;
        }
    }
    for (const auto& update : result.backgrounds) {
        restore_background(*live.experiments[update.experiment], update.estimate);
    }
    // --- the dependents the calculation completed (edi ADR-0024) --------------------------------
    // A relation edited before the snapshot leaves the live dependents behind the copy the arrays were
    // calculated from: they are written first, and the arrays are then current against them. The sources
    // below read these values, so they follow the writes; should one of them fail, each value written is
    // still the one its relation gives.
    if (!result.completed.empty()) {
        std::map<std::string, Parameter*> by_name;
        for (const NamedSlot& slot : named_slots(live)) {
            by_name.emplace(slot.unique_name, slot.parameter);
        }
        for (const auto& [name, value] : result.completed) {
            const auto found = by_name.find(name);
            if (found != by_name.end() && found->second->value.get() != value) {
                found->second->value = value;
            }
        }
    }
    // --- the sources, encoded from the live project as the arrays describe it --------------------
    std::vector<std::shared_ptr<const detail::ComputedSource>> sources(banks);
    if (!refused) {
        for (std::size_t index = 0; index < banks; ++index) {
            sources[index] = std::make_shared<const detail::ComputedSource>(detail::ComputedSource{
                detail::calculation_inputs(live.structures, *live.experiments[index]), stamps.experiments,
                stamps.structures, stamps.edits, stamps.edits_at, live.link(), stamps.aliases,
                stamps.constraints, stamps.relations});
        }
    }
    std::vector<std::shared_ptr<const detail::GeometrySource>> geometry_sources(structures);
    for (std::size_t index = 0; index < structures; ++index) {
        if (result.geometry[index].has_value()) {
            geometry_sources[index] = std::make_shared<const detail::GeometrySource>(
                detail::GeometrySource{detail::geometry_inputs(*live.structures[index]), live.link(),
                                       stamps.aliases, stamps.constraints, stamps.relations});
        }
    }
    // --- the write pass: the state Project::calculate() on the live project would have left ------
    for (std::size_t index = 0; index < structures; ++index) {
        Structure& structure = *live.structures[index];
        std::optional<StructureGeometry>& geometry = result.geometry[index];
        structure.geometry = geometry.has_value() ? std::move(*geometry) : StructureGeometry{};
        structure.geometry_source = std::move(geometry_sources[index]);
    }
    for (std::size_t index = 0; index < banks; ++index) {
        BraggPdExperiment& bank = *live.experiments[index];
        if (refused) {
            if (bank.data.has_value()) {
                bank.data->clear_computed();
            }
            if (bank.reflections.has_value()) {
                bank.reflections->clear_computed();
            }
            bank.refln.clear();
            bank.computed_source.reset();
            continue;
        }
        bank.carried_calculation = false;
        if (bank.reflections.has_value()) {
            bank.reflections->d_spacing = std::move(result.refln[index].d_spacing);
            bank.reflections->sin_theta_over_lambda = std::move(result.refln[index].sin_theta_over_lambda);
            bank.reflections->intensity_calc = std::move(result.refln[index].f_squared_calc);
            bank.reflections->generated_index_h = std::move(result.refln[index].index_h);
            bank.reflections->generated_index_k = std::move(result.refln[index].index_k);
            bank.reflections->generated_index_l = std::move(result.refln[index].index_l);
            bank.computed_source = std::move(sources[index]);
            continue;
        }
        PdDataBase& target = *bank.data;  // NOLINT(bugprone-unchecked-optional-access): a powder always holds its pattern or grid
        target.d_spacing = std::move(result.data[index].d_spacing);
        target.intensity_calc = std::move(result.data[index].intensity_calc);
        target.intensity_bkg = std::move(result.data[index].intensity_bkg);
        target.calc_status = std::move(result.data[index].calc_status);
        target.component_intensities_net = std::move(result.data[index].component_intensities_net);
        target.component_intensities_magnetic = std::move(result.data[index].component_intensities_magnetic);
        target.component_intensities_nuclear = std::move(result.data[index].component_intensities_nuclear);
        target.component_order = std::move(result.data[index].component_order);
        target.residual = std::move(result.data[index].residual);
        bank.refln = std::move(result.refln[index]);
        bank.computed_source = std::move(sources[index]);
    }
    return PublishOutcome::Published;
}

void mark_calculation_current(Project& live, const std::vector<bool>& experiments, const std::vector<bool>& structures) {
    const WorkStamps stamps = work_stamps(live);
    for (std::size_t index = 0; index < live.experiments.size() && index < experiments.size(); ++index) {
        if (!experiments[index]) continue;
        live.experiments[index]->computed_source = std::make_shared<const detail::ComputedSource>(detail::ComputedSource{
            detail::calculation_inputs(live.structures, *live.experiments[index]), stamps.experiments,
            stamps.structures, stamps.edits, stamps.edits_at, live.link(), stamps.aliases, stamps.constraints,
            stamps.relations});
    }
    for (std::size_t index = 0; index < live.structures.size() && index < structures.size(); ++index) {
        if (!structures[index]) continue;
        live.structures[index]->geometry_source = std::make_shared<const detail::GeometrySource>(
            detail::GeometrySource{detail::geometry_inputs(*live.structures[index]), live.link(), stamps.aliases,
                                   stamps.constraints, stamps.relations});
    }
}

void Project::refresh_calculated_pattern(DueEstimates due) {
    // / crysta — contract in model.hpp. A refusal clears EVERY bank: no computed column may
    // describe a model the calculation refused (calculate() clears them itself).
    try {
        calculate(due);
    } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch) — cleared, not raised
    }
}

namespace {

// . The engine's reporting types become edi's HERE, in the adapter — the only place allowed to touch
// crysta (ADR-0003). Everything on edi's side of this line trades in edi value types, which is what
// keeps the public surface engine-free and independently compilable.
edi::IterationRecord to_edi(const crysta::IterationRecord& record) {
    return {record.iteration, record.rwp, record.reduced_chi_square, record.elapsed_ms,
            record.unevaluable_trials, {},
            std::isfinite(record.chi_square) ? std::optional<double>(record.chi_square) : std::nullopt, record.dof};
}

std::vector<edi::IterationRecord> to_edi(const std::vector<crysta::IterationRecord>& history) {
    std::vector<edi::IterationRecord> converted;
    converted.reserve(history.size());
    for (const crysta::IterationRecord& record : history) {
        converted.push_back(to_edi(record));
    }
    return converted;
}

edi::FitStatus to_edi(crysta::FitStatus status) {
    switch (status) {
        case crysta::FitStatus::Done:
            return edi::FitStatus::DONE;
        case crysta::FitStatus::MaxIter:
            return edi::FitStatus::MAX_ITER;
        case crysta::FitStatus::NoStep:
            return edi::FitStatus::NO_STEP;
        case crysta::FitStatus::Cancelled:
            return edi::FitStatus::CANCELLED;
        case crysta::FitStatus::Error:
            return edi::FitStatus::ERROR;
        case crysta::FitStatus::Unavailable:
            return edi::FitStatus::UNAVAILABLE;
        case crysta::FitStatus::Superseded:
            return edi::FitStatus::SUPERSEDED;
    }
    return edi::FitStatus::ERROR;
}

// Sum of w·yobs² over the rows the provider uses at its present state, as crysta's own records sum it for Rwp.
template <typename Provider>
double observation_weight(Provider& provider) {
    const std::vector<double>& weights = provider.weights();
    const std::vector<double>& observed = provider.observed();
    std::vector<char> outside;
    if constexpr (requires(const Provider& p) { p.outside_domain(); }) outside = std::as_const(provider).outside_domain();
    double sum = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i)
        if (i >= outside.size() || outside[i] == 0) sum += weights[i] * observed[i] * observed[i];
    return sum;
}

// Wrap an edi-typed subscriber as the engine's callback. An ABSENT subscriber yields an EMPTY engine
// callback, so the engine's own `if (on_iteration)` guard means no crossing at all — that is the
// zero-overhead guarantee, and it is a call-count property rather than a timing one.
// `paths` names the engine's parameter columns by edi identity path (identity_paths, below); a streamed
// record carries the step's values under them.
crysta::IterationCallback to_engine_callback(const IterationCallback& subscriber,
                                             double dof,
                                             std::chrono::steady_clock::time_point started,
                                             std::vector<std::string> paths,
                                             std::function<double()> weight) {
    if (!subscriber) {
        return {};
    }
    return [subscriber, dof, started, paths = std::move(paths), weight = std::move(weight)](const crysta::IterationRecord& progress) {
        // The engine's raw progress carries chi_square; a subscriber sees the SAME derived values
        // the history and the machine record carry, so the streaming and after-the-fact views of
        // one iteration never disagree.
        const double elapsed_ms = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - started)
                                      .count();
        // The engine divides by the dof at the record's own state (a Pawley row entering or a window
        // change moves it), so take its value; `dof` is only for a record without one.
        const double reduced = progress.dof > 0.0 ? progress.reduced_chi_square : progress.chi_square / dof;
        IterationRecord record{progress.iteration, progress.rwp, reduced, elapsed_ms,
                               progress.unevaluable_trials, {},
                               std::isfinite(progress.chi_square) ? std::optional<double>(progress.chi_square) : std::nullopt,
                               progress.dof > 0.0 ? progress.dof : dof, weight()};
        if (progress.parameters.size() == paths.size()) {
            for (std::size_t index = 0; index < paths.size(); ++index) {
                if (!paths[index].empty()) {
                    record.values[paths[index]] = progress.parameters[index];
                }
            }
        }
        subscriber(record);
    };
}

// What the fit will start away from 0 (crysta's zero-start table), one message each, for the preamble.
template <typename Provider>
std::vector<std::string> zero_start_messages(Provider& provider) {
    std::vector<std::string> messages;
    // The starts the fit takes, from crysta's one table (a site whose free moment components are all 0).
    const std::vector<double> values = provider.values();
    for (const crysta::ZeroStart& start : crysta::zero_starts(provider.labels(), values)) {
        messages.push_back(start.message);
    }
    return messages;
}

// The engine's parameter columns by edi identity path, through the resolver the fit's result is
// translated with; empty where a label does not resolve (the result's translation then refuses the
// fit). Only for a subscriber: with none, nothing is resolved.
template <typename Resolve>
std::vector<std::string> identity_paths(const IterationCallback& subscriber,
                                        const std::vector<std::string>& labels, Resolve resolve) {
    std::vector<std::string> paths;
    if (!subscriber) {
        return paths;
    }
    paths.reserve(labels.size());
    for (const std::string& label : labels) {
        std::optional<detail::ResolvedParameter> resolved = resolve(label);
        paths.push_back(resolved ? resolved->path : std::string());
    }
    return paths;
}

// THE FIT-COMPLETION TAIL, shared by all three fit paths — the part a NEW fit path could forget. Each path
// spells its own `detail::write_back` and then hands off here. Completing a fit writes BOTH halves of the
// model — the fitted values and the stored calculated pattern that sits beside them. Only the values were
// written, so `data->intensity_calc` kept the PRE-FIT series and every consumer reading it after a fit read
// the model the fit had just replaced, silently. The refresh is `calculate()`, the ORDINARY model-only
// forward path, so the stored pattern equals a fresh calculate at the fitted state; this changes WHEN the
// series is written, never what the engine computes. It runs LAST, after the value write-back and every
// completion pass, because the pattern must describe the model a SAVE would serialise. The three paths share
// one function rather than three agreeing copies: a fourth entry point cannot forget a step it never spells.
// The extracted rows a fit left in crysta's project, taken into each edi experiment of the same name (edi ADR-0114
// §1): in place while they are the same rows, else replaced, so a walk of both projects names the same parameters and
// a Pawley intensity's label names its row. Their values, free flags and s.u. are crysta's. Taking a fit's rows
// (`fitted`, after forget_extracted_fit_starts) a moved intensity keeps the value it started from, and replaced rows
// are kept whole, so undo gives both back; a calculation leaves the starts as they are.
void adopt_extracted_intensities(Project& project, const crysta::Project& converted, bool fitted) {
    for (const auto& item : project.experiments) {
        ExperimentBase& to = *item;
        const crysta::ExperimentBase* from = nullptr;
        for (const crysta::BraggPdExperiment& bank : converted.experiments) {
            if (bank.name.value() == to.name.value()) {
                from = &bank;
            }
        }
        if (from == nullptr || (from->extracted_intensities.size() == 0 && to.extracted_intensities.empty())) {
            continue;
        }
        const auto take = [](Parameter& target, const crysta::Parameter& source) {
            if (target.value.get() != source.value()) {
                target.value = source.value();
            }
            if (target.free.get() != source.free()) {
                target.free = source.free();
            }
            if (target.uncertainty.get() != source.uncertainty()) {
                target.uncertainty = source.uncertainty();
            }
        };
        bool same = from->extracted_intensities.size() == to.extracted_intensities.size();
        std::size_t index = 0;
        for (const crysta::ExtractedIntensity& row : from->extracted_intensities) {
            if (!same) {
                break;
            }
            const ExtractedIntensity& held = *to.extracted_intensities[index++];
            const std::array<int, 3>& hkl = row.hkl.get();
            same = held.structure_id.value() == row.structure_id.get() && held.index_h.get() == hkl[0] &&
                   held.index_k.get() == hkl[1] && held.index_l.get() == hkl[2];
        }
        if (same) {
            index = 0;
            for (const crysta::ExtractedIntensity& row : from->extracted_intensities) {
                Parameter& held = to.extracted_intensities[index++]->f_squared;
                const double was = held.value.get();
                const std::optional<double> was_su = held.uncertainty.get();
                take(held, row.f_squared);
                // The fit's start is the state it moved the row from, recorded the first time the value or its
                // uncertainty moves, so Undo returns both.
                if (fitted && !held.start_value.has_value() &&
                    (held.value.get() != was || held.uncertainty.get() != was_su)) {
                    held.start_value = was;
                    held.start_uncertainty = was_su;
                }
            }
            continue;
        }
        if (fitted && !to.extracted_intensities_before_fit) {
            std::vector<ExtractedIntensity> before;
            before.reserve(to.extracted_intensities.size());
            for (const auto& held : to.extracted_intensities) {
                before.push_back(*held);
            }
            to.extracted_intensities_before_fit = std::move(before);
        }
        std::vector<std::shared_ptr<ExtractedIntensity>> rows;
        rows.reserve(from->extracted_intensities.size());
        for (const crysta::ExtractedIntensity& row : from->extracted_intensities) {
            auto made = std::make_shared<ExtractedIntensity>();
            made->structure_id = row.structure_id.get();
            made->index_h = row.hkl.get()[0];
            made->index_k = row.hkl.get()[1];
            made->index_l = row.hkl.get()[2];
            take(made->f_squared, row.f_squared);
            rows.push_back(std::move(made));
        }
        to.extracted_intensities.assign(std::move(rows));
    }
}

// A fit begins: the rows' starts and the rows kept for undo belong to the fit before it.
void forget_extracted_fit_starts(Project& project) {
    for (const auto& experiment : project.experiments) {
        experiment->extracted_intensities_before_fit.reset();
        for (const auto& row : experiment->extracted_intensities) {
            row->f_squared.start_value.reset();
            row->f_squared.start_uncertainty.reset();
        }
    }
}

// A Pawley intensity is fit state of its row, never an entry of the fit's parameter record or its correlations
// (edi ADR-0114).
bool recorded_in_fit(const Parameter* parameter) {
    return parameter == nullptr || parameter->spec != &spec::extracted_intensity_f_squared;
}

// The free columns the fit varied, Pawley intensities included, as crysta counts them for its own record: every
// value its result reports and the intensity columns not held at 0.
std::size_t fitted_columns(const FitResultBase& outcome) {
    return outcome.engine_values.size() + outcome.intensity_columns;
}

void publish_fit_state(Project& project, crysta::Project& converted, const std::vector<detail::RefinedValue>& refined,
                       bool surface_refusal = false, const std::vector<PdDataBase>* supplied = nullptr) {
    // The extracted rows as the fit left them, with their s.u., before anything walks the model.
    adopt_extracted_intensities(project, converted, true);
    // A shared size or strain term of an experiment's phases is one value again, idle phases included.
    equalize_phase_groups(project);
    for (const auto& structure : project.structures) {  // every structure (phase)
        rebalance_positional_fit_state(*structure);  // review-9 F1: lossless snapshot hand-off
    }
    // Every dependent as crysta completed it on the fit's own project (Wyckoff followers, cell
    // siblings and constrained parameters), values and e.s.d.s.
    const std::set<const Parameter*> dependents =
        copy_dependents(converted, project, Completion::ValuesAndUncertainties);
    // An s.u. belongs to the latest fit: a parameter this fit gave none (fixed, free in a phase it left out, or a
    // dependent no fitted parameter reaches, which crysta cleared) has none. Its prior s.u. becomes a start row at
    // its own value, as in crysta, so undo gives it back after a save and load too. Without an s.u. it gets no
    // row: an earlier fit's row would make undo restore a value this fit never moved.
    std::set<const Parameter*> fitted;
    for (const detail::RefinedValue& item : refined) {
        fitted.insert(item.resolved.target);
    }
    for (const NamedSlot& slot : named_slots(project)) {
        Parameter& p = *slot.parameter;
        if (fitted.contains(&p)) {
            continue;
        }
        if (dependents.contains(&p)) {
            // Its prior s.u. needs a row when crysta cleared it, and on a constrained dependent, whose s.u. a save
            // keeps, so undo after a reload gives it back.
            const bool kept = p.dependence == Dependence::Constrained && p.start_uncertainty.get().value_or(0.0) != 0.0;
            const bool cleared = !p.uncertainty.get().has_value() && p.start_uncertainty.get().value_or(0.0) != 0.0;
            if (kept || cleared) {
                p.start_value = p.value.get();
            }
            continue;
        }
        // A present zero is how edi spells a fixed value with no s.u., so it is neither cleared nor given a row.
        if (p.uncertainty.get().value_or(0.0) != 0.0) {
            p.start_value = p.value.get();
            p.start_uncertainty = p.uncertainty.get();
            p.uncertainty = std::optional<double>();
        } else {
            p.start_value.reset();
            p.start_uncertainty.reset();
        }
    }
    // A fit may refine auto-mode points; they are the background now (ADR-0040).
    for (const auto& experiment : project.experiments) {
        record_fitted_background(*experiment);
    }
    // The pattern follows the model it describes. A fit's trial publication raises a Calculate the model refuses
    // instead of clearing it, so the fit refuses before the live model is touched. It is owed only when every
    // experiment carries its own pattern: a fit on supplied patterns of a model without one publishes its values
    // with no computed result, as before.
    const bool owed = std::all_of(project.experiments.begin(), project.experiments.end(),
                                  [](const auto& experiment) { return experiment->data.has_value(); });
    if (surface_refusal && owed) {
        project.calculate();
        return;
    }
    // Some banks with their own pattern and some on the caller's: the banks without one borrow the pattern the fit
    // read for one calculation, so the banks that keep a pattern get their fitted result with every bank and
    // relation in place; the borrowed nodes go again after it. A supplied-only model keeps no output.
    const bool some = std::any_of(project.experiments.begin(), project.experiments.end(),
                                  [](const auto& experiment) { return experiment->data.has_value(); });
    if (some && supplied != nullptr && supplied->size() == project.experiments.size()) {
        // What a borrowed bank held before: its reflection rows and its calculation record go back with the node,
        // so nothing of the temporary input stays. The give-back is owned before the first borrow.
        struct Borrowed {
            std::size_t bank = 0;
            decltype(BraggPdExperiment::refln) refln;
            decltype(BraggPdExperiment::computed_source) source;
            decltype(BraggPdExperiment::carried_calculation) carried;
        };
        std::vector<Borrowed> borrowed;
        const auto give_back = [&] {
            for (Borrowed& held : borrowed) {
                BraggPdExperiment& bank = *project.experiments[held.bank];
                bank.data.reset();
                bank.refln = std::move(held.refln);
                bank.computed_source = std::move(held.source);
                bank.carried_calculation = held.carried;
            }
            borrowed.clear();
        };
        try {
            for (std::size_t e = 0; e < project.experiments.size(); ++e) {
                BraggPdExperiment& bank = *project.experiments[e];
                if (!bank.data.has_value() && !bank.reflections.has_value()) {
                    borrowed.push_back({e, bank.refln, bank.computed_source, bank.carried_calculation});
                    bank.data = (*supplied)[e];
                }
            }
            if (surface_refusal) {
                project.calculate();
            } else {
                project.refresh_calculated_pattern();
            }
        } catch (...) {
            give_back();
            throw;
        }
        give_back();
        return;
    }
    // Every bank on the caller's patterns: the quality measured after this trial, and before the live write,
    // calculates the fitted engine with every pattern the fit read and refuses there (publish_fit_transaction,
    // reviews 24 and 25); the host keeps no pattern of its own to calculate here.
    project.refresh_calculated_pattern();
}

// The R factors of the fit that ran on `fitted` (its engine project, at the fitted values), over the measured
// patterns the fit read, one per bank: the caller's, which need not be the model's embedded data. A deque, because
// crysta's data node can't be moved and a vector may relocate its elements.
// The project a fit's trial publication calculated (publish_fit_transaction), when its banks hold the patterns the fit
// read, point for point, and each has its calculation: null otherwise.
const crysta::Project* published_calculation(const std::deque<crysta::PdDataBase>& measured) {
    if (kept_engine == nullptr || !kept_engine->engine) return nullptr;
    const crysta::Project& engine = *kept_engine->engine;
    if (engine.experiments.size() != measured.size()) return nullptr;
    for (std::size_t bank = 0; bank < measured.size(); ++bank) {
        const crysta::BraggPdExperiment& experiment = engine.experiments[bank];
        if (!experiment.data.has_value() || !experiment.computed().present()) return nullptr;
        if (experiment.data->grid.values() != measured[bank].grid.values() ||
            experiment.data->intensity.values() != measured[bank].intensity.values() ||
            experiment.data->sigma.values() != measured[bank].sigma.values())
            return nullptr;
    }
    return &engine;
}

crysta::FitQuality fitted_quality(crysta::Project& fitted, const std::deque<crysta::PdDataBase>& measured,
                                  std::size_t n_free) {
    for (std::size_t bank = 0; bank < fitted.experiments.size() && bank < measured.size(); ++bank) {
        fitted.experiments[bank].data = measured[bank];
        fitted.experiments[bank].calculation_only = false;
        fitted.experiments[bank].explicit_grid = false;
        // The quality describes the points the fit ran with, never an estimate from these data (ADR-0040).
        if (fitted.experiments[bank].background_estimate_mode.get()) {
            crysta::set_background_estimate_mode(fitted.experiments[bank], "manual");
        }
    }
    crysta::calculate_project(fitted);
    return crysta::fit_quality(fitted, n_free);
}

// The fit's parameter correlations as crysta computes them over the project it fitted (crysta::fit_correlations:
// diffraction-lib's pairs from the covariance, by unique name, in crysta's shortest form), as edi's rows. One
// computation serves the app, Python and both CLIs.
// ADR-0034: what a scan run makes of its files' results: each file's bundle by file, the files this run fitted, the
// rows read with a file, and the last file's columns with their resolved names.
struct ScanRunResults {
    std::map<std::string, std::shared_ptr<const ScanFileResult>> results;
    std::set<std::string> fitted;
    std::vector<FitParameterCorrelation> read_rows;
    std::vector<std::string> labels;
    std::shared_ptr<const std::vector<std::string>> names;
};

// ADR-0034: a scan file's results from its fit. The correlations are numbers (I1 to I4); the names are resolved only
// when the file's columns differ from the previous file's, and are otherwise shared (I5).
std::shared_ptr<const ScanFileResult> scan_file_result(crysta::Project& project, const crysta::FitResultBase& result,
                                                       ScanRunResults& scan) {
    auto bundle = std::make_shared<ScanFileResult>();
    std::optional<std::vector<double>> values = crysta::correlation_values(result);
    if (!values) {
        return bundle;
    }
    if (!scan.names || scan.labels != result.covariance_labels) {
        std::optional<std::vector<std::string>> names = crysta::covariance_unique_names(project, result.covariance_labels);
        if (!names) {
            return bundle;
        }
        scan.names = std::make_shared<const std::vector<std::string>>(std::move(*names));
        scan.labels = result.covariance_labels;
    }
    auto table = std::make_shared<CorrelationTable>();
    table->names = scan.names;
    table->values = std::make_shared<const std::vector<double>>(std::move(*values));
    bundle->correlations = std::move(table);
    return bundle;
}

// ADR-0034: the record after a scan run. Its results by file are the run's. When this run fitted the template, the
// saved loop holds the template's rows made from its table (I6), and the other files' read rows move into their bundles
// as read (I7); otherwise the loop keeps the rows read with the files this run did not fit.
void settle_scan_results(FitResultRecord& record, ScanRunResults& scan, const std::string& template_file) {
    record.scan_results = std::move(scan.results);
    if (!template_file.empty() && scan.fitted.contains(template_file)) {
        std::vector<FitParameterCorrelation> template_rows;
        const auto found = record.scan_results.find(template_file);
        if (found != record.scan_results.end() && found->second && found->second->correlations) {
            template_rows = correlation_rows(*found->second->correlations, template_file);
        }
        std::vector<FitParameterCorrelation> others;
        for (const FitParameterCorrelation& row : scan.read_rows) {
            if (!scan.fitted.contains(row.file_path.value())) {
                others.push_back(row);
            }
        }
        hold_template_rows(record, template_rows, others, template_file);
        return;
    }
    std::vector<ItemVec<FitParameterCorrelation>::Ptr> rows;
    for (const FitParameterCorrelation& row : scan.read_rows) {
        if (!scan.fitted.contains(row.file_path.value())) {
            rows.push_back(std::make_shared<FitParameterCorrelation>(row));
        }
    }
    record.correlations.assign(std::move(rows));
}

// The dropped directions and the parameters loading on them, by engine label for the record and by identity path for the
// caller; a parametric series' points with theirs (one path per label, as the result's own labels map).
void carry_rank(FitResultBase& outcome, const crysta::FitResultBase& result) {
    outcome.rank_deficiency = result.rank_deficiency;
    outcome.engine_undetermined_columns = result.undetermined_columns;
    std::map<std::string, std::string> path_of;
    for (const auto& [path, engine] : outcome.engine_labels) path_of.emplace(engine, path);
    const auto paths = [&path_of](const std::vector<std::string>& labels) {
        std::vector<std::string> out;
        for (const std::string& label : labels)
            if (const auto found = path_of.find(label); found != path_of.end()) out.push_back(found->second);
        return out;
    };
    const auto by_path = [&path_of](const std::map<std::string, double>& by_label) {
        std::map<std::string, double> out;
        for (const auto& [label, value] : by_label)
            if (const auto found = path_of.find(label); found != path_of.end()) out[found->second] = value;
        return out;
    };
    outcome.undetermined_columns = paths(result.undetermined_columns);
    outcome.series_points.clear();
    if (!result.series) return;
    for (const crysta::FitResultBase::SeriesPoint& point : result.series->points) {
        outcome.series_points.push_back({point.point, by_path(point.values), by_path(point.uncertainty),
                                         paths(point.undetermined_columns), point.values, point.uncertainty,
                                         point.undetermined_columns, point.rank_deficiency});
    }
}

// The record's undefined s.u. by unique names, from the fitted engine project whose labels crysta's notice used.
void name_undefined_su(Project& project, crysta::Project& fitted) {
    FitResultRecord& record = project.fit_result;
    record.undefined_su_names.clear();
    if (record.undefined_su.empty()) return;
    if (const auto names = crysta::covariance_unique_names(fitted, record.undefined_su)) {
        for (const std::string& name : *names)
            if (!name.empty()) record.undefined_su_names.push_back(name);
    }
}

std::vector<FitParameterCorrelation> crysta_correlations(crysta::Project& fitted, const crysta::FitResultBase& result) {
    std::vector<FitParameterCorrelation> rows;
    for (const crysta::FitParameterCorrelation& pair : crysta::fit_correlations(fitted, result)) {
        FitParameterCorrelation& row = rows.emplace_back();
        row.source_kind = pair.source_kind.get();
        row.parameter_unique_name_i = pair.parameter_unique_name_i.get();
        row.parameter_unique_name_j = pair.parameter_unique_name_j.get();
        row.correlation = pair.correlation.get();
    }
    return rows;
}

// An agreement factor over no signal or no weight is not a number. The record holds none for it, which a save leaves
// out.
std::optional<double> finite_factor(double value) {
    return std::isfinite(value) ? std::optional<double>(value) : std::nullopt;
}

// A factor over no points is none too, never the zero an empty sum gives.
std::optional<double> factor_over(std::size_t points, double value) {
    return points > 0 ? finite_factor(value) : std::nullopt;
}

// The fit's result as the project records it (`_fit_result`, diffraction-lib's names, each experiment's share and
// each phase's), from what the fit returned — the same numbers the reports print — with the R factors and the
// parameter correlations crysta computed. The status label is crysta's machine-record spelling; the profile function
// is the peak type the experiments share (left out when they differ), the background edi's only one.
// The fit's pooled Rwp and chi-square on the calculation it publishes (`quality`): crysta's pooled factors, each
// bank's sums weighted as the fit weighted it (crysta PhaseSumResidual), so a bank that matches exactly still counts
// its observed intensity. Empty when the calculation holds no pattern of the project (a single crystal), so the fit's
// own figures stay.
struct PublishedAgreement {
    double rwp = 0.0;
    double chi_square = 0.0;
    std::size_t n_points = 0;
};
std::optional<PublishedAgreement> published_agreement(const Project& project, const crysta::FitQuality& quality) {
    std::size_t banks = 0;
    for (const crysta::ProfileFactors& bank : quality.experiments) {
        for (const auto& experiment : project.experiments) {
            // A single crystal's fit counts only the reflections it selects (threshold sigma), so its own
            // figures stay.
            if (experiment->name == bank.experiment && experiment->reflections) return std::nullopt;
            if (experiment->name == bank.experiment && bank.n_points > 0) ++banks;
        }
    }
    if (banks == 0 || banks != quality.experiments.size()) return std::nullopt;
    return PublishedAgreement{quality.pooled.rwp, quality.pooled.chi_square, quality.pooled.n_points};
}

void record_fit_result(Project& project, FitResultBase& outcome, std::size_t considered,
                       const std::vector<FitParameterCorrelation>& correlations, const crysta::FitQuality& quality) {
    // The fit's Rwp and chi-square describe the calculation it publishes, the one the user sees; the
    // fit's result takes them too, so its status, the command line and Python report the same.
    if (const std::optional<PublishedAgreement> agreement = published_agreement(project, quality)) {
        const std::size_t free = outcome.n_free > 0 ? outcome.n_free : fitted_columns(outcome);
        const double dof = detail::reduced_chi_square_dof(agreement->n_points, free);
        outcome.rwp = agreement->rwp;
        outcome.reduced_chi_square = dof > 0.0 ? agreement->chi_square / dof : 0.0;
        outcome.n_points_fitted = agreement->n_points;
        for (BankMetric& bank : outcome.banks) {
            for (const crysta::ProfileFactors& factors : quality.experiments) {
                if (factors.experiment == bank.name) {
                    bank.n_points = factors.n_points;
                    bank.rwp = factors.rwp;
                    bank.chi_square = factors.chi_square;
                }
            }
        }
    }
    FitResultRecord record;
    record.result_kind = "deterministic";
    record.success = outcome.status == FitStatus::DONE;
    switch (outcome.status) {
        case FitStatus::DONE: record.exit_reason = "done"; break;
        case FitStatus::MAX_ITER: record.exit_reason = "max_iter"; break;
        case FitStatus::NO_STEP: record.exit_reason = "no_step"; break;
        case FitStatus::CANCELLED: record.exit_reason = "cancelled"; break;
        case FitStatus::ERROR: record.exit_reason = "error"; break;
        case FitStatus::UNAVAILABLE: record.exit_reason = "unavailable"; break;
        case FitStatus::SUPERSEDED: record.exit_reason = "superseded"; break;
    }
    record.message = record.exit_reason;
    record.iterations = outcome.iterations;
    record.stopping_rule = outcome.stopping_rule;
    record.stopping_value = finite_factor(outcome.stopping_value);
    record.last_shift_su = finite_factor(outcome.last_shift_su);
    record.fitting_time = outcome.elapsed_ms / 1000.0;
    record.reduced_chi_square = finite_factor(outcome.reduced_chi_square);
    // A parametric series gives its own count of free parameters (all points' and the shared ones); a Pawley fit
    // counts its intensity columns too.
    const std::size_t n_free = outcome.n_free > 0 ? outcome.n_free : fitted_columns(outcome);
    record.objective_name = "chi_square";
    record.objective_value =
        finite_factor(outcome.reduced_chi_square * detail::reduced_chi_square_dof(outcome.n_points_fitted, n_free));
    record.n_data_points = static_cast<int>(outcome.n_points_fitted);
    // diffraction-lib's n_parameters is every parameter the fit considered (its structures' and its experiments'
    // parameters, the active profile family only): the engine project the fit ran on, the count crysta's own
    // CLI fit writes. edi's Project.parameters walk lists every profile family's fields, whatever the beam
    // mode, so it is not that count. n_free_parameters is the ones it varied.
    record.n_parameters = static_cast<int>(considered);
    record.n_free_parameters = static_cast<int>(n_free);
    record.degrees_of_freedom =
        outcome.n_points_fitted > n_free ? static_cast<int>(outcome.n_points_fitted - n_free) : 0;
    record.covariance_available = !outcome.uncertainty.empty();
    record.prof_wr_factor = finite_factor(outcome.rwp);
    std::optional<std::string> profile;
    bool shared = true;
    for (const auto& experiment_item : project.experiments) {
        const std::optional<std::string>& type = experiment_item->peak.type;
        shared = shared && type.has_value() && (!profile.has_value() || *profile == *type);
        profile = type;
    }
    if (shared && profile.has_value()) {
        record.profile_function = *profile;
    }
    // Review-6 F11: the background model the banks declared, left out when they differ, as the profile above.
    std::optional<std::string> background;
    bool same_background = true;
    for (const auto& experiment_item : project.experiments) {
        const std::string& type = experiment_item->background_type;
        same_background = same_background && (!background.has_value() || *background == type);
        background = type;
    }
    if (same_background && background.has_value()) {
        record.background_function = *background;
    }
    record.descent = outcome.descent;  // review-1 F3: the descent that produced it
    const std::size_t pooled = quality.pooled.n_points;
    record.prof_r_factor = factor_over(pooled, quality.pooled.rp);
    record.prof_wr_expected = factor_over(pooled, quality.pooled.rexp);
    record.prof_cr_factor = factor_over(pooled, quality.pooled.crp);
    record.prof_cwr_factor = factor_over(pooled, quality.pooled.cwrp);
    const std::vector<ItemVec<FitParameterCorrelation>::Ptr> rows = numbered_correlations(correlations);
    outcome.correlations.clear();
    for (const auto& row : rows) {
        outcome.correlations.push_back(*row);
    }
    record.correlations.assign(rows);
    {
        const std::lock_guard<std::mutex> lock(printed_mutex);
        record.start_adjustments = start_adjustments;
        record.undefined_su = undefined_su;
    }
    // The parameters a dropped direction leaves undetermined, as crysta's result names them, whatever its notices said.
    for (const std::string& label : outcome.engine_undetermined_columns) {
        if (std::find(record.undefined_su.begin(), record.undefined_su.end(), label) == record.undefined_su.end()) {
            record.undefined_su.push_back(label);
        }
    }
    project.fit_result = std::move(record);
    for (const auto& experiment_item : project.experiments) {
        ExperimentBase& experiment = *experiment_item;
        clear_fit_share(experiment);
        for (const crysta::ProfileFactors& bank : quality.experiments) {
            if (bank.experiment == experiment.name) {
                experiment.fit_n_data_points = static_cast<int>(bank.n_points);
                experiment.fit_prof_r_factor = factor_over(bank.n_points, bank.rp);
                experiment.fit_prof_wr_factor = factor_over(bank.n_points, bank.rwp);
                experiment.fit_prof_wr_expected = factor_over(bank.n_points, bank.rexp);
                experiment.fit_prof_cr_factor = factor_over(bank.n_points, bank.crp);
                experiment.fit_prof_cwr_factor = factor_over(bank.n_points, bank.cwrp);
                experiment.fit_chi_square = factor_over(bank.n_points, bank.chi_square);
            }
        }
        // A bank the fit reported keeps the fit's own points, Rwp and chi-square, the numbers the report prints.
        for (const BankMetric& bank : outcome.banks) {
            if (bank.name == experiment.name) {
                experiment.fit_n_data_points = static_cast<int>(bank.n_points);
                experiment.fit_prof_wr_factor = factor_over(bank.n_points, bank.rwp);
                experiment.fit_chi_square = factor_over(bank.n_points, bank.chi_square);
            }
        }
        for (const auto& link : experiment.linked_structures) {
            const std::string& linked = link->structure_id.value();
            const std::string structure = KeyTraits<Structure>::canonical(
                linked.empty() && !project.structures.empty() ? project.structures.front()->name.value() : linked);
            for (const crysta::PhaseFactors& phase : quality.phases) {
                if (link->enabled.get() && phase.experiment == experiment.name &&
                    KeyTraits<Structure>::canonical(phase.structure) == structure) {
                    link->fit_bragg_r_factor = finite_factor(phase.r_bragg);
                    link->fit_f_r_factor = finite_factor(phase.r_f);
                    link->fit_magnetic_r_factor =
                        phase.r_magnetic ? finite_factor(*phase.r_magnetic) : std::optional<double>{};
                }
            }
        }
    }
}

}  // namespace

void set_scan_file_start_observer(ScanFileStartObserver observer) { crysta::set_scan_file_start_observer(observer); }

void adopt_scan_file_result(FitResultRecord& record, const std::string& file,
                            std::shared_ptr<const ScanFileResult> result, const std::string& template_file) {
    record.scan_results[file] = std::move(result);
    if (!template_file.empty() && file == template_file) {
        const std::shared_ptr<const ScanFileResult>& adopted = record.scan_results[file];
        std::vector<FitParameterCorrelation> template_rows;
        if (adopted && adopted->correlations) {
            template_rows = correlation_rows(*adopted->correlations, file);
        }
        std::vector<FitParameterCorrelation> others;
        others.reserve(record.correlations.size());
        for (const auto& row : record.correlations) {
            others.push_back(*row);
        }
        hold_template_rows(record, template_rows, others, template_file);
        return;
    }
    // Another file's fit replaces the rows read with it; the rest stay as they are.
    const auto named = [&file](const auto& row) { return row->file_path.value() == file; };
    if (std::none_of(record.correlations.begin(), record.correlations.end(), named)) {
        return;
    }
    std::vector<ItemVec<FitParameterCorrelation>::Ptr> kept;
    for (const auto& row : record.correlations) {
        if (!named(row)) {
            kept.push_back(row);
        }
    }
    record.correlations.assign(std::move(kept));
}

std::string single_crystal_forbidden_tag(const std::string& tag) { return crysta::single_crystal_forbidden_tag(tag); }

std::vector<FitParameterCorrelation> correlation_rows(const CorrelationTable& table, const std::string& file) {
    std::vector<FitParameterCorrelation> rows;
    if (!table.names || !table.values) {
        return rows;
    }
    const std::vector<std::string>& names = *table.names;
    const std::vector<double>& values = *table.values;
    rows.reserve(values.size());
    for (std::size_t i = 0; i + 1 < names.size(); ++i) {
        for (std::size_t j = i + 1; j < names.size() && rows.size() < values.size(); ++j) {
            FitParameterCorrelation& row = rows.emplace_back();
            row.id = std::to_string(rows.size());
            row.source_kind = std::string("deterministic");
            row.parameter_unique_name_i = names[i];
            row.parameter_unique_name_j = names[j];
            row.correlation = values[rows.size() - 1];
            row.file_path = file;
        }
    }
    return rows;
}

std::vector<ExperimentTypeTokens> supported_experiment_types() {
    std::vector<ExperimentTypeTokens> out;
    for (const crysta::ExperimentTypeChoice& choice : crysta::supported_experiment_types()) {
        out.push_back({choice.sample_form, choice.beam_mode, choice.radiation_probe, choice.scattering_type});
    }
    return out;
}

std::vector<std::string> descent_ids() { return crysta::descent_ids(); }

std::string default_descent() { return crysta::kDefaultDescent; }
bool runs_two_trials(const std::string& descent) {
    return descent == crysta::kAutoDescent || descent == crysta::kTwoTrialDescent;
}
std::string current_descent_id(const std::string& id) { return crysta::current_descent_id(id); }
double default_chi_square_tolerance() { return crysta::kDefaultChiSquareTolerance; }
double default_shift_tolerance() { return crysta::kDefaultShiftTolerance; }

// Validate a descent id at EDI's boundary — against the linked crysta registry (never a
// transcribed set), naming the registered ids on refusal. edi never passes an unknown id
// through for crysta to reject: the engine's own message is correct but reaches the user from
// the wrong surface. Empty means "no selection" (the historical default path). Called by the
// surface setter (bindings) and again before any fit work below — defense in depth for a value
// that is model state and could have been set from C++ directly.
void validate_descent(const std::string& descent, const std::string& where) {
    if (descent.empty()) {
        return;
    }
    // The default's former id is accepted as the default it now names.
    const std::string current = current_descent_id(descent);
    const std::vector<std::string>& ids = crysta::descent_ids();
    if (std::find(ids.begin(), ids.end(), current) != ids.end()) {
        return;
    }
    std::string registered;
    for (const std::string& id : ids) {
        registered += (registered.empty() ? "" : ", ") + id;
    }
    throw std::invalid_argument(where + ": unknown descent '" + descent +
                                "' (registered descents: " + registered + ")");
}

namespace {

// The project's declared minimization conditions as one crysta request — the descent
// (`_minimizer.descent`, empty -> crysta's default), the bounded iteration budget and the
// chi-square stop (`_minimizer.chi_square_tolerance`, 0 -> crysta's default), the stop rule and the moment-zero
// option (crysta's own reading of the declared items).
crysta::DescentRequest declared_request(const Project& project) {
    crysta::DescentRequest request;
    if (!project.descent.empty()) {
        request.descent = current_descent_id(project.descent);
    }
    request.max_iterations = detail::bounded_max_iterations(project.minimizer_max_iterations);
    if (project.minimizer_chi_square_tolerance > 0.0) {
        request.chi_square_tolerance = project.minimizer_chi_square_tolerance;
    }
    request.stop = crysta::declared_stop_test(project.minimizer_stop_rules, project.minimizer_shift_tolerance);
    request.moment_zero_trial = crysta::declared_moment_zero_trial(project.minimizer_moments_near_zero);
    return request;
}


}  // namespace

namespace {
// ADR-0040: an auto-mode background is estimated from the experiment's own measured pattern before a fit (the
// no-argument fits refresh first). A fit of other measurements, or one whose estimate is overdue, would solve with
// a background that does not belong to the data it fits, so it is refused before anything is built.
void require_auto_background_for(const ExperimentBase& experiment, const std::vector<double>& grid,
                                 const std::vector<double>& observed) {
    if (background_estimate_mode(experiment) != "auto") {
        return;
    }
    const bool own = experiment.data.has_value() && experiment.data->axis() == grid &&
                     experiment.data->intensity_meas.get() == observed;
    if (!own || background_estimate_due(experiment)) {
        throw std::invalid_argument("experiment '" + experiment.name +
                                    "': its background is estimated automatically from its own measured data, so a "
                                    "fit of other data cannot use it; set background_estimate.mode to manual, or fit "
                                    "the experiment's own data");
    }
}

// A single or Joint fit records itself in the two results files, from the
// engine project that holds its fitted values and the patterns calculated from them, whose agreement factors the
// files carry. Nothing reads the record back as the model.
// A project opened from a zip without a folder of its own (the web app's) works in the folder it was unpacked into;
// the record goes there, where its Save reads the project from.
void write_engine_fit_record(const Project& model, crysta::Project& engine, const crysta::FitResultBase& result) {
    const std::string& root = model.path.empty() ? model.scan_data_root : model.path;
    if (root.empty() || model.sequential_fit.declared() || detail::WithoutFitRecord::active() ||
        crysta::classify_fit_status(result) == crysta::FitStatus::Cancelled) {  // the last finished fit's files stay
        return;
    }
    engine.path = root;
    engine.fitting_mode = model.fitting_mode.empty() ? std::string("single") : model.fitting_mode;
    engine.minimizer_max_iterations = model.minimizer_max_iterations;
    if (detail::FitRecordLater::active()) {
        auto kept = std::make_shared<std::pair<crysta::Project, crysta::FitResultBase>>(std::move(engine), result);
        detail::FitRecordLater::keep([kept] { crysta::write_fit_record(kept->first, kept->second); });
        return;
    }
    crysta::write_fit_record(engine, result);
}
}  // namespace

namespace {
thread_local const std::function<void()>* fit_work_ended = nullptr;

void tell_fit_work_ended() {
    if (fit_work_ended != nullptr && *fit_work_ended) (*fit_work_ended)();
}
}  // namespace

FitResultBase Project::fit(const std::vector<double>& grid, const std::vector<double>& observed,
                           const std::vector<double>& sigma, const IterationCallback& on_iteration,
                           const PreambleCallback& on_start, const CancelCallback& should_cancel) {
    begin_fit_messages();
    // Boundary checks (clean fail-closed messages before any engine contact — ADR-0003 pt 5): a
    // structured ValueError, never a partial/silent result. The model is written only on success.
    // The checks themselves are edi-side policy (fit_policy.cpp).
    validate_descent(descent, "edi fit");
    // A single crystal fits its own measured reflections: no pattern crosses.
    const bool single_crystal = experiments.size() == 1 && experiment().reflections.has_value();
    if (!single_crystal) {
        detail::validate_fit_request(grid, observed, sigma, *this);
    }
    if (!experiments.empty() && !single_crystal) {
        require_auto_background_for(experiment(), grid, observed);  // the one experiment a single fit fits
    }
    try {
        // Stateless rebuild-per-fit: the same single crysta-touching build path
        // (build_crysta_project + select_scattering) the forward accessors use — no persistent
        // CachedForwardModel (a later C09 slice), and nothing here forecloses it.
        // A project of several structures (phases), or an experiment that disables its one link, fits
        // through crysta's phase-sum residual over every structure; any other through the
        // single-structure residual, as before.
        const bool phases = structures.size() > 1 || experiment().linked_structures.size() != 1 ||
                            !experiment().linked_structure().enabled.get();
        crysta::Project project = [&]() -> crysta::Project {
            if (phases) {
                return crysta::Project(to_crysta_structures(*this),
                                       std::vector<crysta::BraggPdExperiment>{detail::to_crysta_experiment(experiment())});
            }
            return build_crysta_project(structure(), experiment());
        }();
        free_pawley_intensities(project);  // edi ADR-0114 §5
        fill_crysta_relations(*this, project);
        Admissions admitted;  // what the single-crystal residual admits, read once it is built
        // The atom-site rule on exactly this fit's participants: the selected bank's enabled phases.
        detail::require_populated_participants(project, "edi fit");
        if (!single_crystal) {
            // The advisory needs the fitted range even when the caller supplied the pattern.
            project.experiment().data = crysta::PdDataBase(grid, observed, sigma);
        }
        const std::size_t considered = project.collect_parameters().size();  // _fit_result
        make_fit_ready(project.experiment());

        // Measured pattern -> mask the model's excluded regions, exactly as the crysta CLI does
        // (apply_exclusions on the loaded project's regions); the caller supplies grid/observed/sigma.
        crysta::ResidualPattern measured{grid, observed, sigma};
        // Points as READ, before the mask — the caller-owned authority for `n_points_loaded`. It
        // must be taken here: apply_exclusions replaces `measured`, and the provider only ever
        // sees the masked pattern.
        const std::size_t n_points_loaded =
            single_crystal ? experiment().reflections->size()  // NOLINT(bugprone-unchecked-optional-access): single_crystal tested it
                           : measured.grid.size();
        if (!single_crystal) {
            measured = crysta::apply_exclusions(measured, excluded_region_ranges(experiment().excluded_regions));
        }
        if (measured.grid.empty() && !single_crystal) {
            throw std::invalid_argument(
                "edi fit: no measured data remains after applying the excluded regions");
        }

        // Free set from the model's own bracket flags (the crysta CLI `--free model` path); the
        // adapter already propagated each Parameter.free into the crysta model, so this is
        // byte-identical to the CLI's free_from_model on the same project.
        std::vector<crysta::FreeParameter> free = crysta::free_from_model(project);
        // A Le Bail or Pawley structure has its intensities to fit at a fixed cell and profile.
        if (free.empty() && !crysta::fits_intensities(project)) {
            throw std::invalid_argument(
                "edi fit: no free parameters (mark parameters refinable via their free flags)");
        }

        if (!single_crystal) {
            crysta::apply_declared_starts(project);
        }

        const auto finish = [&](auto& provider) -> FitResultBase {

            // Pre-fit values, captured from the provider BEFORE the minimizer runs — the same
            // labels()/values() pairing the crysta CLI uses to build its own start column. Held as raw
            // engine labels here and translated below through the same resolver as the refined values,
            // so `start` and `values` end up sharing one key set and no engine label escapes.
            std::map<std::string, double> start_by_label;
            {
                const std::vector<std::string>& labels = provider.labels();
                const std::vector<double> values = provider.values();
                for (std::size_t index = 0; index < labels.size() && index < values.size(); ++index) {
                    start_by_label[labels[index]] = values[index];
                }
            }

            // dof for a record that carries none, from the MASKED length and the shared columns; the
            // engine's records, the starting one included, carry their own with the Pawley rows counted.
            const double dof = detail::reduced_chi_square_dof(provider.n_data(), provider.labels().size());
            // Pre-fit record: the initial model's Rwp/reduced-chi2 at the start params, via crysta's
            // shared residual seam — no fit, no numerics change. Always computed (engine-side, not a
            // host crossing) so the post-hoc report can render the starting row; the streamed surface
            // additionally gets it in the preamble below.
            const crysta::IterationRecord crysta_pre_fit = crysta::pre_fit_record(provider, dof);
            const IterationRecord pre_fit{crysta_pre_fit.iteration, crysta_pre_fit.rwp,
                                          crysta_pre_fit.reduced_chi_square, crysta_pre_fit.elapsed_ms,
                                          crysta_pre_fit.unevaluable_trials, {},
                                          std::isfinite(crysta_pre_fit.chi_square) ? std::optional<double>(crysta_pre_fit.chi_square) : std::nullopt,
                                          crysta_pre_fit.dof > 0.0 ? crysta_pre_fit.dof : dof,
                                          observation_weight(provider)};
            // Preamble: fired ONCE here — after the provider is built (so the counts are
            // known) and the pre-fit is evaluated, BEFORE the LM loop. Empty callback => no host
            // crossing. Single-bank path: `banks` empty, mode single (mirrors crysta).
            if (on_start) {
                on_start(FitPreamble{/*joint=*/false, /*banks=*/{}, n_points_loaded, provider.n_data(),
                                     provider.n_free(), pre_fit, zero_start_messages(provider)});
            }
            const std::vector<std::string> paths =
                identity_paths(on_iteration, provider.labels(), [this](const std::string& label) {
                    return detail::resolve_project_label(*this, experiment(), label);
                });
            const auto fit_start = std::chrono::steady_clock::now();
            crysta::IterationHistoryCollector collector(dof, fit_start);
            // The subscriber is composed ON TOP of the always-on collector, so history exists whether
            // or not anyone subscribed, and an absent subscriber crosses no host boundary at all.
            // (F-bound) /: the project's declared `_minimizer.*` conditions — the iteration budget
            // (absent: the historical 50 cap), the descent and the chi-square stop. A declared
            // descent, tolerance or stop rule goes through crysta's registry entry point
            // (DescentRequest, id validated above), and so does a project declaring none: the request
            // then carries crysta's defaults (fast descent and ladder, the default stop rules), the
            // same fit the project-analysis path and the CLI run. The request's seed/polish pair mirrors
            // `separable_linear=true` exactly (crysta descent.hpp).
            crysta::DescentRequest request =
                declared_request(*this);
            crysta::FitResultBase result = [&] {
                request.on_iteration =
                    collector.callback(to_engine_callback(on_iteration, dof, fit_start, paths,
                                                          [&provider] { return observation_weight(provider); }));
                request.should_cancel = should_cancel;
                return crysta::fit_problem(provider, request);
            }();
            const double weight = observation_weight(provider);
            tell_fit_work_ended();
            // The fit keeps every site's symmetry from its start: crysta writes the values and names any type
            // IV site that reached a special position; nothing is re-classified.
            crysta::finalize_fit(project, result);
            const double elapsed_ms = std::chrono::duration<double, std::milli>(
                                          std::chrono::steady_clock::now() - fit_start)
                                          .count();
            // The rows a Le Bail or Pawley fit made, first: a Pawley intensity's label names its row.
            forget_extracted_fit_starts(*this);
            adopt_extracted_intensities(*this, project, true);

            // Translate EVERY crysta result label to an edi-owned parameter (path + write-back target)
            // FIRST, total and fail-closed: an unmapped/unknown label is a structured error, never a
            // silent drop or a raw-label passthrough. Only once the whole result resolves do we build the
            // edi-owned FitResultBase and apply the model write-back — so no crysta engine label ever
            // crosses the `import edi` boundary and a partial/garbled result can never mutate the model.
            std::vector<detail::RefinedValue> refined;
            refined.reserve(result.values.size());
            for (const auto& [label, value] : result.values) {
                std::optional<detail::ResolvedParameter> resolved =
                    detail::resolve_project_label(*this, experiment(), label);
                if (!resolved) {
                    throw std::invalid_argument(
                        "edi fit: crysta result label '" + label +
                        "' does not resolve to an edi model parameter (unmapped engine label)");
                }
                const auto found = result.uncertainty.find(label);
                refined.push_back({std::move(*resolved), value,
                                   found != result.uncertainty.end() ? found->second : 0.0, label});
            }

            FitResultBase outcome;
            outcome.rwp = result.rwp;
            outcome.observation_weight = weight;
            outcome.reduced_chi_square = result.reduced_chi_square;
            outcome.iterations = result.iterations;
            outcome.converged = result.converged;
            outcome.stopping_rule = result.stopping_rule;
            outcome.stopping_value = result.stopping_value;
            outcome.last_shift_su = result.last_shift_su;
            outcome.multistart_probes_started = result.multistart_probes_started;
            outcome.multistart_probes_pruned = result.multistart_probes_pruned;
            outcome.multistart_probe_iterations = result.multistart_probe_iterations;
            outcome.multistart_survivor = result.multistart_survivor;
            outcome.fast_descent = result.fast_descent;
            outcome.n_points_loaded = n_points_loaded;
            outcome.n_points_fitted = provider.n_data();
            outcome.iterations_history = to_edi(collector.history());
            outcome.pre_fit = pre_fit;
            outcome.elapsed_ms = elapsed_ms;
            outcome.status = to_edi(crysta::classify_fit_status(result));
            // The engine's boundary-contact counters, verbatim — never recomputed and never
            // defaulted: a zero here is the engine's zero, not edi's.
            outcome.unevaluable_trials = result.unevaluable_trials;
            outcome.terminal_unevaluable_trials = result.terminal_unevaluable_trials;
            // Engine-keyed copies for the machine record (see FitResultBase::engine_values).
            outcome.engine_values = result.values;
            outcome.engine_uncertainty = result.uncertainty;
            outcome.intensity_columns = result.intensity_columns;
            outcome.descent = result.descent;
            outcome.reflections_folded = result.reflections_folded;
            outcome.structure_factor_evaluations = result.structure_factor_evaluations;
            // Key the result by the edi-owned identity path (no crysta label leaked).
            for (const detail::RefinedValue& item : refined) {
                if (!recorded_in_fit(item.resolved.target)) {
                    continue;
                }
                outcome.values[item.resolved.path] = item.value;
                outcome.uncertainty[item.resolved.path] = item.uncertainty;
                outcome.engine_labels[item.resolved.path] = item.label;
            }
            carry_rank(outcome, result);
            // The pre-fit values, translated through the SAME resolver so `start` is keyed identically
            // to `values`. A label that resolved above always resolves here (same model, same grammar).
            for (const auto& [label, value] : start_by_label) {
                std::optional<detail::ResolvedParameter> resolved =
                    detail::resolve_project_label(*this, experiment(), label);
                if (resolved && recorded_in_fit(resolved->target)) {
                    outcome.start[resolved->path] = value;
                }
            }
            // `banks` stays EMPTY on the single-bank path: crysta reports no per-bank block for a
            // single-file fit, and fabricating one from the global metrics would be edi inventing a
            // number the engine never produced.

            // Write the refined value/esd back onto the edi model Parameters (all labels resolved above).
            // One transaction: proven on a copy, then published, then recorded.
            const auto publish = [&](Project& host, std::vector<detail::RefinedValue>& items, bool trial) {
                detail::write_back(items);
                crysta::write_fit_result_into(project, result);  // crysta completes the dependents
                publish_fit_state(host, project, items, trial);
            };
            const auto restage = [&](Project& trial) {
                std::vector<detail::RefinedValue> staged;
                for (const auto& [label, value] : result.values) {
                    std::optional<detail::ResolvedParameter> resolved =
                        detail::resolve_project_label(trial, trial.experiment(), label);
                    if (!resolved) throw std::invalid_argument("edi fit: crysta result label '" + label + "' does not resolve");
                    const auto found = result.uncertainty.find(label);
                    staged.push_back({std::move(*resolved), value,
                                      found != result.uncertainty.end() ? found->second : 0.0, label});
                }
                return staged;
            };
            std::optional<crysta::Project> calculated;  // the fitted project with its patterns, for the record
            const auto measure = [&] {
                const std::deque<crysta::PdDataBase> fitted_patterns =
                    single_crystal ? std::deque<crysta::PdDataBase>{}
                                   : std::deque<crysta::PdDataBase>{crysta::PdDataBase(grid, observed, sigma)};
                // The quality describes the pattern the fit publishes (published_calculation), else a recalculation.
                if (const crysta::Project* published = published_calculation(fitted_patterns)) {
                    calculated.emplace(*published);
                    admit_for_record(*calculated, admitted);
                    return std::make_pair(crysta_correlations(project, result),
                                          crysta::fit_quality(*calculated, fitted_columns(outcome)));
                }
                crysta::Project& engine_copy = calculated.emplace(project);  // `project` stays as the trial left it
                admit_for_record(engine_copy, admitted);
                return std::make_pair(crysta_correlations(project, result),
                                      fitted_quality(engine_copy, fitted_patterns, fitted_columns(outcome)));
            };
            const auto [correlations, quality] = publish_fit_transaction(*this, refined, publish, restage, measure);
            record_fit_result(*this, outcome, considered, correlations, quality);
            keep_admission(*this, *calculated, admitted);
            name_undefined_su(*this, project);
            write_engine_fit_record(*this, calculated.value(), result);
            return outcome;
        };
        if (single_crystal) {
            project.refine_ls_threshold_sigma = refine_ls_threshold_sigma;  // the fit's cutoff (edi ADR-0050)
            crysta::SingleCrystalResidual provider(project, std::move(free));
            admitted = residual_admissions(project);
            return finish(provider);
        }
        if (phases) {
            crysta::PhaseSumResidual provider(project);
            return finish(provider);
        }
        // Delegate the ENTIRE LM loop to crysta's public minimizer at the CLI defaults
        // (separable_linear, max_iter 50, CutoffPolicy::Off, SolverRung::Lm, chi2/param tol) — the
        // defaults fit_problem already carries, so the fit is bit-comparable to the CLI oracle.
        // The one structure's declared scattering lengths; a phase fit reads each phase's own.
        crysta::NeutronScattering scattering = select_scattering(structure());
        crysta::PowderBraggResidual provider(project, scattering, std::move(measured),
                                             experiment().instrument.setup_twotheta_bank.value, experiment().peak.cutoff_fwhm,
                                             std::move(free));
        return finish(provider);
    } catch (const std::invalid_argument&) {
        throw;  // already a clean, structured ValueError — surface as-is.
    } catch (const ValidationError&) {
        throw;  // a coded refusal keeps its codes
    } catch (const std::exception& error) {
        // Any other engine/model failure on the fit path fails closed as a structured ValueError.
        throw std::invalid_argument(std::string("edi fit failed: ") + error.what());
    }
}

detail::PresentAgreement detail::present_agreement(const Project& alone) {
    const BuiltExperiments banks = calculation_banks(alone.experiments);
    crysta::Project engine(to_crysta_structures(alone), experiment_list(banks));
    fill_crysta_relations(alone, engine);
    engine.refine_ls_threshold_sigma = alone.refine_ls_threshold_sigma;  // the reflections a fit would use
    crysta::calculate_project(engine, crysta::DueEstimates::Defer);
    const crysta::FitQuality quality = crysta::fit_quality(engine, 0);
    PresentAgreement out;
    if (quality.experiments.size() != 1) return out;
    const crysta::ProfileFactors& own = quality.experiments.front();
    out.n_points = own.n_points;
    out.chi_square = finite_factor(own.chi_square);
    // With no parameter fitted, rexp² is the number of points over the sum of w·yobs².
    if (own.rexp > 0.0) out.observation_weight = static_cast<double>(own.n_points) / (own.rexp * own.rexp);
    return out;
}

FitResultBase Project::fit_independent(const IterationCallback& on_iteration,
                                          const PreambleCallback& on_start,
                                          const ScanStartCallback& on_scan_start,
                                          const FileCompleteCallback& on_file_complete,
                                          const CancelCallback& should_cancel,
                                          const FileFittedCallback& on_file_fitted) {
    begin_fit_messages();
    if (fitting_mode == "independent" && !sequential_fit.declared()) {
        // edi ADR-0081: without a scan, each experiment fits alone.
        require_fittable_free(*this);
        return detail::fit_experiments_independently(*this, on_iteration, on_start, should_cancel);
    }
    refresh_background_estimates(*this);  // ADR-0040: auto background mode re-estimates first
    // Review-2 F2: this entry serves EXACTLY `independent`, and it reaches the shared scan body
    // DIRECTLY. It used to delegate to fit_sequential(), which accepted either scan mode — so
    // an `independent` project also succeeded through the explicitly sequential entry, whose
    // shipped binding promises it raises. Sharing an implementation is right; making the public
    // mode-specific entries aliases of each other is what opened the escape.
    if (fitting_mode != "independent") {
        throw std::invalid_argument("edi fit_independent: _fitting_mode.type is '" +
                                    fitting_mode +
                                    "' - this entry point serves exactly the 'independent' mode");
    }
    return fit_scan(on_iteration, on_start, on_scan_start, on_file_complete, should_cancel, on_file_fitted);
}

FitResultBase Project::fit_parametric(const IterationCallback& on_iteration,
                                     const PreambleCallback& on_start,
                                     const ScanStartCallback& on_scan_start,
                                     const FileCompleteCallback& on_file_complete,
                                     const CancelCallback& should_cancel,
                                     const FileFittedCallback& on_file_fitted,
                                     const ParametricIterateCallback& on_iterate) {
    begin_fit_messages();
    refresh_background_estimates(*this);
    if (fit_kind(*this) != "parametric") {
        throw std::invalid_argument("edi fit_parametric: _fitting_mode.type is '" + fitting_mode +
                                    "' - this entry point serves exactly the 'joint' mode over a declared scan");
    }
    crysta::ParametricIterateCallback forward;
    if (on_iterate) {
        forward = [&on_iterate](const crysta::ParametricIterate& iterate) {
            ParametricIterate out;
            out.iteration = iterate.iteration;
            out.reduced_chi_square = iterate.reduced_chi_square;
            out.points.reserve(iterate.points.size());
            for (const crysta::ParametricIterate::Point& point : iterate.points) {
                ParametricIterate::IteratePoint copy{point.name,        {},          point.grid, point.calculated,
                                                     point.experiments, point.offsets};
                for (std::size_t i = 0; i < point.parameters.size() && i < point.values.size(); ++i) {
                    if (!point.parameters[i].empty()) copy.values[point.parameters[i]] = point.values[i];
                }
                out.points.push_back(std::move(copy));
            }
            on_iterate(out);
        };
    }
    const crysta::ParametricIterateScope scope(std::move(forward));
    return fit_scan(on_iteration, on_start, on_scan_start, on_file_complete, should_cancel, on_file_fitted);
}

FitResultBase Project::fit_sequential(const IterationCallback& on_iteration,
                                         const PreambleCallback& on_start,
                                         const ScanStartCallback& on_scan_start,
                                         const FileCompleteCallback& on_file_complete,
                                         const CancelCallback& should_cancel,
                                         const FileFittedCallback& on_file_fitted) {
    begin_fit_messages();
    refresh_background_estimates(*this);  // ADR-0040: auto background mode re-estimates first
    // Serves EXACTLY `sequential` — the scan family is no longer accepted here.
    if (fitting_mode != "sequential") {
        throw std::invalid_argument("edi fit_sequential: _fitting_mode.type is '" +
                                    fitting_mode +
                                    "' - this entry point serves exactly the 'sequential' mode");
    }
    return fit_scan(on_iteration, on_start, on_scan_start, on_file_complete, should_cancel, on_file_fitted);
}

namespace {

// ---: the scan-event observation seam -------------------------------------------------
//
// crysta's driver exposes no per-file hook. It appends each file's row to analysis/results.csv
// before fitting the next file, so edi detects completion by reading newly appended rows.
// Iteration numbers can restart within a fit and cannot identify a completed file.
// Enumerate regular files with the same glob, sorting and optional reverse order as the driver
// so the announced file count matches the files it will fit, unless the directory changes mid-call.

// The scan walk's size. nullopt when the walk is not resolvable (missing directory, fs error):
// that state is crysta's refusal to make, and a preamble for it would be a fabrication — the
// caller skips the event and lets the driver refuse.
std::optional<int> count_scan_files(const std::filesystem::path& scan_dir,
                                    const std::string& pattern) {
    std::error_code error;
    if (!std::filesystem::is_directory(scan_dir, error) || error) {
        return std::nullopt;
    }
    int count = 0;
    std::filesystem::directory_iterator it(scan_dir, error);
    if (error) {
        return std::nullopt;
    }
    for (const std::filesystem::directory_entry& entry : it) {
        if (entry.is_regular_file(error) && !error &&
            scan_glob_match(pattern, entry.path().filename().string())) {
            ++count;
        }
    }
    return count;
}

// A series of joint fits' size: its complete points, as crysta lists them; nullopt when they cannot be listed.
std::optional<int> count_series_points(const Project& project, const crysta::SequentialFitConfig& config,
                                       const std::string& working_root) {
    std::vector<std::string> names;
    names.reserve(project.experiments.size());
    for (const auto& experiment : project.experiments) {
        names.push_back(experiment->name);
    }
    try {
        return static_cast<int>(
            crysta::sequential_scan_points(config, names, working_root, project.scan_data_root).points.size());
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// The one numeric-cell device for this reader, mirroring io.cpp's `to_double` device-for-device:
// a classic-("C")-locale-imbued istringstream, fully consumed or refused. BOTH properties are
// load-bearing and neither may be traded for the other:
//   * portable — supported libc++ versions on macOS lack the floating-point std::from_chars
//     overload, so use the shared stream parser on every platform;
//   * locale-independent — never strtod/std::stod, which honour the ambient LC_NUMERIC, so a
//     comma-decimal locale would silently mis-parse the committed `4.8056` cell.
template <typename Value>
bool parse_csv_cell(const std::string& cell, Value& out) {
    std::istringstream stream(cell);
    stream.imbue(std::locale::classic());
    stream >> out;
    return !stream.fail() && stream.eof();
}

// A number cell reads as the project loader reads one (number_token.hpp): a stream read of a double diverges between
// the platforms' libraries.
bool parse_csv_cell(const std::string& cell, double& out) {
    return edi::detail::read_number(cell, out) == edi::detail::NumberToken::ok;
}

// A results row's file, as the scan's events name it: its file_path cell without the directory.
std::string scan_file_name(const std::string& file_path) {
    const std::size_t slash = file_path.rfind('/');
    return slash == std::string::npos ? file_path : file_path.substr(slash + 1);
}

// One results.csv row's facts for the per-file event. The row shape is crysta's own contract
// (cells file_path, reduced_chi_square, success, iterations...); a row that does not parse
// yields nullopt and fires nothing — the driver's own resume validation is the authority on
// malformed files, never this reader. The live event hands over the cells directly (crysta's
// on_file_complete); only the preamble's resume rows are read from the file.
std::optional<ScanFileRecord> scan_record_from_cells(const std::vector<std::string>& cells) {
    if (cells.size() < 4) {
        return std::nullopt;
    }
    ScanFileRecord record;
    record.cells = cells;
    record.file_name = scan_file_name(cells[0]);
    record.converged = cells[2] == "True";
    if (!record.converged && cells[1] == "nan") {
        record.reduced_chi_square = std::numeric_limits<double>::quiet_NaN();  // a refused fit
    } else if (!parse_csv_cell(cells[1], record.reduced_chi_square)) {
        return std::nullopt;
    }
    if (!parse_csv_cell(cells[3], record.iterations)) {
        return std::nullopt;
    }
    return record;
}

// A committed results.csv line (plain comma-joined cells) as a record — the resume read.
std::optional<ScanFileRecord> scan_record_from_row(const std::string& line) {
    std::vector<std::string> cells;
    std::size_t start = 0;
    while (start <= line.size()) {
        const std::size_t comma = line.find(',', start);
        if (comma == std::string::npos) {
            cells.push_back(line.substr(start));
            break;
        }
        cells.push_back(line.substr(start, comma - start));
        start = comma + 1;
    }
    return scan_record_from_cells(cells);
}

// Every currently committed data row (header skipped). A missing or unreadable file reads as zero rows (the same
// view crysta's driver takes of a fresh scan) and a path that is not a regular file throws; a torn or foreign file
// is the driver's own fail-closed refusal, which edi does not preempt here. A legacy header also
// admits its sidecar before a preamble is published. On a dry run the driver copies that sidecar
// into the output tree, so both the source and destination must have a supported kind.
std::vector<ScanFileRecord> read_scan_rows(const std::filesystem::path& csv_path,
                                          const std::filesystem::path& output_csv) {
    std::vector<ScanFileRecord> rows;
    const auto admit_sidecar = [](const std::filesystem::path& csv) {
        scan_state_present(csv.parent_path() / "results-provenance.csv", "analysis/results-provenance.csv");
    };
    if (!scan_state_present(csv_path, "analysis/results.csv")) {
        // With no retained results the driver still checks its output-side legacy path.
        admit_sidecar(output_csv);
        return rows;
    }
    std::ifstream in(csv_path);
    if (!in) {
        return rows;
    }
    std::string line;
    bool header = true;
    std::optional<std::size_t> termination;
    while (std::getline(in, line)) {
        if (header) {
            const auto columns = split_scan_row(line);
            if (!has_scan_conditions(columns)) {
                admit_sidecar(csv_path);
                if (output_csv != csv_path) admit_sidecar(output_csv);
            }
            const auto found = std::find(columns.begin(), columns.end(), kScanConditionColumns[3]);
            if (found != columns.end()) termination = static_cast<std::size_t>(found - columns.begin());
            header = false;
            continue;
        }
        if (line.empty()) {
            continue;
        }
        std::optional<ScanFileRecord> record = scan_record_from_row(line);
        if (record.has_value()) {
            if (termination && *termination < record->cells.size()) record->termination = record->cells[*termination];
            rows.push_back(std::move(*record));
        }
    }
    return rows;
}

// A scan file's pattern as crysta's fit left it on `fitted`: the measured and computed columns shared, not copied,
// the reflections grouped as capture_pattern groups them, the excluded regions and phase places from the template
// `model`. What a calculation of that file at its fitted values would show, without calculating it again.
PatternSource fitted_scan_pattern(const Project& model, const crysta::Project& fitted, std::size_t index) {
    PatternSource source;
    const ExperimentBase& experiment =
        index < model.experiments.size() ? *model.experiments[index] : model.experiment();
    const crysta::BraggPdExperiment& engine = fitted.experiments[index];
    for (const auto& [start, end] : excluded_region_ranges(experiment.excluded_regions)) {
        source.excluded.push_back({std::min(start, end), std::max(start, end)});
    }
    // The axis is titled by its data item's dictionary label and units (edi ADR-0051).
    const char* const axis =
        experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH ? "data.two_theta" : "data.time_of_flight";
    source.x_title = label(axis) + " (" + units_label(axis) + ")";
    const crysta::ComputedView view = crysta::peek(fitted, engine);
    const auto shared = [](const crysta::ColumnSnapshot<double>& column) -> PatternSource::Column {
        return column.empty() ? nullptr : column.buffer();
    };
    source.x = shared(view.data.axis);
    source.meas = shared(view.data.intensity_meas);
    source.su = shared(view.data.intensity_meas_su);
    source.current = view.data_state == crysta::ComputedState::Current &&
                     view.refln_state == crysta::ComputedState::Current && !crysta::holds_infinite(engine);
    if (!source.current) {
        return source;
    }
    source.calc = shared(view.data.intensity_calc);
    source.bkg = shared(view.data.intensity_bkg);
    source.resid = shared(view.data.residual);
    std::vector<std::string> names;
    names.reserve(model.structures.size());
    for (const auto& structure : model.structures) {
        names.push_back(structure->name);
    }
    source.phases = group_reflections(view.refln.structure_id.values(), view.refln.position.values(),
                                      view.refln.index_h.values(), view.refln.index_k.values(),
                                      view.refln.index_l.values(), names, view.refln.f_squared_calc.values(),
                                      view.refln.f_m_perp_squared_calc.values());
    // Each structure's curve, which crysta's snapshot leaves out, from the fit's own computed columns.
    const crysta::ComputedData& computed = engine.computed().data();
    source.components = structure_components(computed.component_order.values(), computed.component_intensities_net.values(),
                                             view.data.axis.size(), names, computed.component_intensities_magnetic.values(),
                                             computed.component_intensities_nuclear.values());
    mark_undivided_magnetic(source, model);
    source.contributions = pattern_contributions(
        model, experiment, computed.component_order.values(), computed.component_intensities_net.values(),
        computed.component_intensities_magnetic.values(), computed.component_intensities_nuclear.values(), source.calc,
        source.bkg);
    return source;
}

// Every experiment's pattern of a fitted file: a series point draws whichever bank is selected (the owner, 2026-12-09).
std::vector<PatternSource> fitted_scan_patterns(const Project& model, const crysta::Project& fitted) {
    std::vector<PatternSource> patterns;
    patterns.reserve(fitted.experiments.size());
    for (std::size_t e = 0; e < fitted.experiments.size(); ++e) patterns.push_back(fitted_scan_pattern(model, fitted, e));
    return patterns;
}

}  // namespace

// The ONE scan implementation. Both public scan entries reach it after proving their own exact
// token, so the code stays single while the public surface stays mode-specific.
struct SeriesBankRule::Rule {
    crysta::SeriesRowRule rule;
};

SeriesBankRule::SeriesBankRule(const Project& project) {
    // The experiments as fit_scan builds them for a series, over the same structures, relations and declaration.
    Project& self = const_cast<Project&>(project);
    const bool phases =
        self.structures.size() > 1 || std::any_of(self.experiments.begin(), self.experiments.end(), [](const auto& experiment) {
            return experiment->linked_structures.size() != 1 || !experiment->linked_structure().enabled.get();
        });
    BuiltExperiments built;
    for (const auto& experiment_item : self.experiments) {
        make_fit_ready(build_on_heap(built, *experiment_item));
    }
    crysta::Project cproject = [&]() -> crysta::Project {
        if (phases) {
            return crysta::Project(to_crysta_structures(self), experiment_list(built));
        }
        return crysta::Project(to_crysta_structure(self.structure()), experiment_list(built));
    }();
    fill_crysta_relations(self, cproject);
    fill_crysta_sequential(self.sequential_fit, cproject.sequential_fit);
    cproject.path = project.path;
    cproject.scan_data_root = project.scan_data_root;
    const auto& saved = project.link()->saved_scan_names;
    cproject.set_saved_scan_names(saved ? saved->native : nullptr);
    rule_ = std::make_shared<const Rule>(Rule{crysta::SeriesRowRule(cproject)});
}

const std::vector<std::string>& SeriesBankRule::header() const {
    static const std::vector<std::string> none;
    return rule_ ? rule_->rule.header() : none;
}

std::vector<std::vector<std::string>> SeriesBankRule::owned_columns() const {
    return rule_ ? rule_->rule.owned_columns() : std::vector<std::vector<std::string>>{};
}

std::vector<std::vector<std::string>> SeriesBankRule::recorded_columns(
    const std::vector<std::string>& stored_header) const {
    if (!rule_) {
        throw std::invalid_argument("analysis/results_experiments.csv cannot be checked: no series rule");
    }
    return rule_->rule.recorded_columns(stored_header);
}

std::vector<std::string> SeriesBankRule::recorded_point_columns(const std::vector<std::string>& stored_header) const {
    if (!rule_) {
        throw std::invalid_argument("analysis/results.csv cannot be checked: no series rule");
    }
    return rule_->rule.recorded_point_columns(stored_header);
}

std::string SeriesBankRule::refusal(const std::vector<std::string>& row, const std::vector<std::string>& point_files,
                                    bool succeeded) const {
    return rule_ ? rule_->rule.refusal(row, point_files, succeeded) : std::string("cannot be checked: no series rule");
}

std::vector<std::string> Project::series_experiments_header() const { return SeriesBankRule(*this).header(); }


FitResultBase Project::fit_scan(const IterationCallback& on_iteration,
                                   const PreambleCallback& /*on_start*/,
                                   const ScanStartCallback& on_scan_start,
                                   const FileCompleteCallback& on_file_complete,
                                   const CancelCallback& should_cancel,
                                   const FileFittedCallback& on_file_fitted) {
    begin_fit_messages();
    refresh_background_estimates(*this);  // ADR-0040: auto background mode re-estimates first
    // The ONE native entry point the `sequential` fitting mode delegates to. The whole loop, the
    // carry-forward/resume state (the CSV) and the results.csv writer are crysta's — one
    // crysta::fit_project call on the converted project (criterion 6's one writer, literal); edi
    // contributes conversion, translation and these boundary refusals, nothing else. Review-1 F6:
    // `on_start` stays UNFIRED. A preamble carries the pre-fit chi-square of the fit it precedes;
    // a scan's first fit is against the first scan FILE, whose provider only crysta's loop
    // builds, so edi could only report the template's number — a value no fit in this run uses.
    // The per-file iteration callbacks below are forwarded instead, renumbered into ONE
    // scan-level sequence: the raw per-file numbering restarted at 1 for every file, so a
    // subscriber saw several ascending runs presented as one descent, and the record's own rule
    // (history indexed 1..N, length == iterations) could not hold over it. Internal invariant:
    // only the two public scan entries call this, each having proved its own exact token. Kept as
    // a refusal rather than an assert because it is the last line of defence if a future caller
    // is added.
    if (!is_scan_fitting_mode(fit_kind(*this))) {
        throw std::invalid_argument("edi fit_scan: _fitting_mode.type is '" + fitting_mode +
                                    "' - the scan body serves only 'sequential' and 'independent'");
    }
    require_fittable_free(*this);  // ADR-0053: a free flag the fit cannot honour is refused by name
    // A series of joint fits (one file pattern per experiment) fits each point over every experiment.
    const bool joint = sequential_fit.joint();
    if (experiments.size() != 1 && !joint) {
        throw std::invalid_argument(
            "edi fit_sequential: the project has " + std::to_string(experiments.size()) +
            " experiments (a sequential fit iterates scan data files against exactly one "
            "template experiment)");
    }
    // An unsaved archive still owns its extracted working tree (ADR-0052).
    // A dry run keeps its separate output path and data root.
    const std::string& working_root = path.empty() ? scan_data_root : path;
    if (working_root.empty()) {
        throw std::invalid_argument(
            "edi fit_sequential: this project has no directory (never loaded or saved) - the "
            "scan data_dir and analysis/results.csv resolve against it; load or save_as first");
    }
    if (!sequential_fit.declared()) {
        throw std::invalid_argument(
            "edi fit_sequential: the project declares no _sequential_fit.data_dir - a "
            "sequential fit needs the scan directory");
    }
    validate_descent(descent, "edi fit_sequential");
    // crysta reads a local scan's files itself while it fits; one read on demand is checked file by file as it arrives.
    if (!linked_scan_demand) check_scan_files(*this, should_cancel);
    try {
        // Stateless rebuild-per-fit, the single-bank shape: one crysta Project over the
        // structures and the template experiment, with the identity and declarations the
        // sequential driver reads (structure names and experiment name feed the results.csv
        // column grammar; the scan block and iteration bound are the declared inputs).
        // Several structures (phases) are all handed over, as the single fit does, and crysta
        // fits each scan file through its phase-sum residual.
        const bool phases =
            structures.size() > 1 || std::any_of(experiments.begin(), experiments.end(), [](const auto& experiment) {
                return experiment->linked_structures.size() != 1 || !experiment->linked_structure().enabled.get();
            });
        BuiltExperiments built;
        crysta::Project cproject = [&]() -> crysta::Project {
            if (joint) {
                // Every experiment, as a joint fit builds them; crysta reads each point's files into them.
                for (const auto& experiment_item : experiments) {
                    make_fit_ready(build_on_heap(built, *experiment_item));
                }
                if (phases) {
                    return crysta::Project(to_crysta_structures(*this), experiment_list(built));
                }
                return crysta::Project(to_crysta_structure(structure()), experiment_list(built));
            }
            if (phases) {
                return crysta::Project(to_crysta_structures(*this),
                                       std::vector<crysta::BraggPdExperiment>{detail::to_crysta_experiment(experiment())});
            }
            return build_crysta_project(structure(), experiment());
        }();
        free_pawley_intensities(cproject);  // edi ADR-0114 §5
        detail::require_populated_participants(cproject, "edi fit_sequential");
        fill_crysta_relations(*this, cproject);
        if (!joint) {
            make_fit_ready(cproject.experiment());
        }
        // Review-1 F4: forward the DECLARED mode, never a hard-coded one — pinning
        // "sequential" here would have run an `independent` project chained, silently answering
        // a different question than the project declares.
        cproject.fitting_mode = crysta::model_token_from_file(
            crysta::TokenField::FittingMode, crysta::BeamModeEnum::TimeOfFlight, fitting_mode);
        cproject.minimizer_max_iterations = minimizer_max_iterations;
        // Crysta's driver runs every inner fit under the declared descent and
        // tolerance and records them in the same analysis/results.csv row.
        cproject.minimizer_descent = current_descent_id(descent);
        cproject.minimizer_chi_square_tolerance = minimizer_chi_square_tolerance;
        cproject.minimizer_stop_rules = minimizer_stop_rules;
        cproject.minimizer_shift_tolerance = minimizer_shift_tolerance;
        cproject.minimizer_moments_near_zero = minimizer_moments_near_zero;
        cproject.minimizer_type = minimizer_type;
        const SequentialFitConfig runtime = scan_runtime_config(*this);  // a linked scan reads its cache folder
        fill_crysta_sequential(runtime, cproject.sequential_fit);
        // A saved Parallel fits count above the fit's cores runs at them, as a saved Cores count above the machine's runs
        // at its cores (the owner, 2026-11-30). Only this fit's copy is clamped, against the cores the fit was started
        // with (this thread's, set when Fit was asked for); the project keeps its count through every save.
        if (const int budget = crysta::threading::thread_count_setting(); budget > 0)
            cproject.sequential_fit.parallel_fits = std::min(cproject.sequential_fit.parallel_fits.get(), budget);
        cproject.path = working_root;
        // An HDF5 series is read point by point through the HDF5 reader, in place of the folder listing, once its
        // file outside the project is proven the one the project recorded.
        if (hdf5_series_experiment(*this) != nullptr) {
            require_recorded_series_file(*this);
            cproject.scan_points = hdf5_series_points(*this);
        }
        // A linked scan read on demand fetches each file as the fit reaches it.
        if (linked_scan_demand) cproject.scan_points = demand_scan_points(*this, should_cancel);
        else if (hdf5_series_experiment(*this) == nullptr) {
            if (const auto given = respelled_scan_points(*this)) cproject.scan_points = given;
        }

        // The scan's own preamble and per-file completion events. The walk mirrors
        // crysta's (the helpers above) and the resume rows come from results.csv, read ONCE, for
        // the preamble only. An unresolvable walk fires nothing — crysta's driver is about to
        // refuse it with the authoritative message, and a preamble for a scan that cannot start
        // would report a fabrication. The per-file completion event is crysta's own
        // on_file_complete, fired with the row it just appended — no file polling and no CSV
        // parsing mid-scan (the retired watcher re-read the whole file per file: quadratic). The
        // two populations split by construction: the preamble carries the rows already
        // committed, and crysta fires only the rows this call appends.
        const std::filesystem::path project_root(working_root);
        // A dry run reads the scan data in place (scan_data_root) while results.csv lives
        // under `path`, the scratch directory that receives what the fit writes.
        const std::filesystem::path data_root(scan_data_root.empty() ? working_root : scan_data_root);
        cproject.scan_data_root = scan_data_root;
        const auto& saved = link()->saved_scan_names;
        cproject.set_saved_scan_names(saved ? saved->native : nullptr);
        const std::filesystem::path csv_path = project_root / "analysis" / "results.csv";
        // The retained state is proven before anything is published: every state file the run reads, here and (for
        // a dry run that starts from the loaded project's results) there, is absent or a regular file.
        for (const char* name : {"results.csv", "scan-notes.csv"}) {
            scan_state_present(project_root / "analysis" / name, std::string("analysis/") + name);
            if (!scan_data_root.empty()) {
                scan_state_present(data_root / "analysis" / name, std::string("analysis/") + name);
            }
        }
        bool preamble_delivered = false;
        std::optional<ScanPreamble> held_preamble;  // sent at the scan's own decision (crysta::ScanPassScope)
        if (on_scan_start) {
            const crysta::ScanPoints* source = cproject.scan_points.get().get();
            const std::optional<int> total_files =
                source != nullptr && source->series ? std::optional<int>(static_cast<int>(source->series->points.size()))
                : source != nullptr && source->files ? std::optional<int>(static_cast<int>(source->files->names.size()))
                : joint ? count_series_points(*this, cproject.sequential_fit, working_root)
                : cproject.scan_points.get() != nullptr
                    ? std::optional<int>(static_cast<int>(cproject.scan_points.get()->keys.size()))
                    : count_scan_files(data_root / runtime.data_dir, runtime.file_pattern);
            if (total_files.has_value()) {
                ScanPreamble scan_preamble;
                scan_preamble.total_files = *total_files;
                // The rows THEMSELVES, not counts over them: a consumer needs the prior
                // failures' NAMES and χ² values to report the scan it is resuming (gate 6),
                // and counts alone could only ever be paired with this call's facts.
                // A dry run's results under `path` start as the loaded project's committed rows
                // (crysta seeds them when absent), so its resume state is read from there.
                const std::filesystem::path resume_csv =
                    scan_state_present(csv_path, "analysis/results.csv") || scan_data_root.empty()
                        ? csv_path
                        : data_root / "analysis" / "results.csv";
                scan_preamble.completed_rows = read_scan_rows(resume_csv, csv_path);
                held_preamble = std::move(scan_preamble);
                preamble_delivered = true;
            }
        }
        // The preamble goes out when crysta's scan driver takes its decision, before its first fit: a new pass
        // (a complete scan, a pending start on a fitted point, a Joint fit of the scan) carries none of the rows there.
        const crysta::ScanPassScope scan_pass([&held_preamble, &on_scan_start](bool new_pass) {
            if (!held_preamble) return;
            held_preamble->new_pass = new_pass;
            if (new_pass) held_preamble->completed_rows.clear();
            on_scan_start(*held_preamble);
            held_preamble.reset();
        });

        const auto fit_start = std::chrono::steady_clock::now();
        // Amends review-1 F6 WITHOUT repealing it: the iteration SUBSCRIBER receives scan-level
        // renumbered records — one ascending sequence — but ONLY when this call DELIVERED the
        // honest whole-scan preamble (ScanPreamble above), which is exactly what F6's refusal
        // was missing. A caller subscribing on_iteration alone gets what it always got —
        // nothing. It is the FULL-verbosity diagnostic stream; surfaces suppress it by
        // default.
        // The RETAINED history is bounded by one file. `file_history` holds the file in flight
        // and `last_file_history` the last file crysta committed; the terminal record carries
        // the history of the fit its result describes (the last committed file, or the file a
        // cancel stopped), indexed 1..N with N that fit's own iteration count — so a long scan
        // never holds the whole scan's iterations.
        auto scan_steps = std::make_shared<int>(0);
        auto file_history = std::make_shared<std::vector<IterationRecord>>();
        auto last_file_history = std::make_shared<std::vector<IterationRecord>>();
        // A Joint fit reports its accepted rounds before it writes any file's row: those rounds are the series'
        // history, which the per-file events that follow must not replace.
        auto series_history = std::make_shared<std::vector<IterationRecord>>();
        auto completed_files = std::make_shared<std::size_t>(0);
        crysta::IterationCallback engine_callback =
            [scan_steps, file_history, series_history, completed_files, fit_start, &on_iteration,
             preamble_delivered](const crysta::IterationRecord& progress) {
                const double elapsed_ms = std::chrono::duration<double, std::milli>(
                                              std::chrono::steady_clock::now() - fit_start)
                                              .count();
                IterationRecord record{++*scan_steps, progress.rwp, progress.reduced_chi_square,
                                       elapsed_ms, progress.unevaluable_trials};
                if (on_iteration && preamble_delivered) {
                    on_iteration(record);
                }
                record.iteration = static_cast<int>(file_history->size()) + 1;
                file_history->push_back(record);
                if (*completed_files == 0) series_history->push_back(record);
            };
        // ADR-0034: each file's results, by file: those an earlier run kept (a resume fits only the rest), then this
        // run's, each made once by its file's fit and shared from then on. The rows read with a file stay as read.
        auto scan = std::make_shared<ScanRunResults>();
        scan->results = fit_result.scan_results;
        for (const auto& pair : fit_result.correlations) {
            if (!pair->file_path.empty()) {
                scan->read_rows.push_back(*pair);
            }
        }
        // Each file's event carries its own fit result, so its correlations are crysta's from its covariance, as a
        // single fit's are, over the template project its labels name.
        // Where the termination cell sits in a row: by the header, since derived columns may follow the conditions.
        auto termination_at = std::make_shared<std::optional<std::size_t>>();
        const crysta::FileResultCallback engine_file_result =
            [file_history, last_file_history, completed_files, scan, &on_file_complete, &cproject,
             termination_at](const std::vector<std::string>& row, const crysta::FitResultBase& file_result) {
                ++*completed_files;
                std::swap(*last_file_history, *file_history);
                file_history->clear();
                std::optional<ScanFileRecord> record = scan_record_from_cells(row);
                if (!record.has_value()) {
                    return;
                }
                record->result = scan_file_result(cproject, file_result, *scan);
                for (const auto& factors : file_result.profile_agreement) {
                    record->factors.push_back({factors.experiment, factors.rp, factors.rwp});
                }
                scan->results[record->file_name] = record->result;
                scan->fitted.insert(record->file_name);
                if (on_file_complete) {
                    if (!termination_at->has_value()) {
                        std::ifstream header_in(std::filesystem::path(cproject.path.get()) / "analysis" / "results.csv");
                        std::string first;
                        if (std::getline(header_in, first)) {
                            const std::vector<std::string> columns = split_scan_row(first);
                            const auto found = std::find(columns.begin(), columns.end(), kScanConditionColumns[3]);
                            if (found != columns.end()) {
                                *termination_at = static_cast<std::size_t>(found - columns.begin());
                            }
                        }
                    }
                    record->termination =
                        termination_at->has_value() && **termination_at < row.size() ? row[**termination_at] : std::string();
                    on_file_complete(*record);
                }
            };
        // ADR-0145: each fitted pattern of a sequential fit saved as CSV, here, so the app, Python and the command line
        // save the same files, each from the fit's own result. A parametric fit saves none: its patterns are saved with
        // Save data after it.
        const bool parametric = fit_kind(*this) == "parametric";
        std::optional<FittedPatternFiles> pattern_files;
        if (sequential_fit.save_patterns && !parametric) pattern_files.emplace(*this, working_root);
        crysta::FileFittedCallback engine_file_fitted;
        if (on_file_fitted || pattern_files) {
            engine_file_fitted = [this, &on_file_fitted, &pattern_files, parametric](
                                     const std::vector<std::string>& row, const crysta::Project& fitted) {
                if (row.empty()) {
                    return;
                }
                // The name the file's completion event carries, which the followed pattern is
                // matched to.
                const std::string file = scan_file_name(row[0]);
                if (pattern_files) pattern_files->fitted(file, fitted_scan_patterns(*this, fitted));
                // A parametric fit's points are shown from its iterations; its solved patterns are only saved.
                if (on_file_fitted && !parametric)
                    on_file_fitted(file, [this, &fitted] { return fitted_scan_patterns(*this, fitted); });
            };
        }
        // The one Fit entry of a scan (app, Python and CLI alike): crysta's drivers use each point's pending starts and
        // remove them from their copy as the point's row is written. Whatever this run leaves pending comes back to
        // this project, however the run ends.
        struct ReturnStarts {
            ReturnStarts(Project& model_in, const crysta::Project& engine_in)
                : model(model_in), engine(engine_in), before(engine_in.sequential_fit.starts.to_vector()) {}
            ReturnStarts(const ReturnStarts&) = delete;
            ReturnStarts& operator=(const ReturnStarts&) = delete;
            ReturnStarts(ReturnStarts&&) = delete;
            ReturnStarts& operator=(ReturnStarts&&) = delete;
            Project& model;                // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members): one call's guard
            const crysta::Project& engine;  // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members): as above
            std::vector<crysta::ParametricStart> before;
            ~ReturnStarts() {
                // Exactly the edits the run used: those it was given that its copy no longer holds, by each edit's own
                // number, so an edit made since the run took its copy is kept, even with the same value. Found by search,
                // with nothing allocated, so the consumption cannot fail here.
                const auto still_left = [this](std::uint64_t serial) {
                    return std::any_of(engine.sequential_fit.starts.begin(), engine.sequential_fit.starts.end(),
                                       [serial](const crysta::ParametricStart& start) { return start.serial.get() == serial; });
                };
                const auto used = [this, &still_left](std::uint64_t serial) {
                    return std::any_of(before.begin(), before.end(), [serial](const crysta::ParametricStart& start) {
                               return start.serial.get() == serial;
                           }) &&
                           !still_left(serial);
                };
                auto& starts = model.sequential_fit.starts;
                // The commit, which cannot fail: each used edit is marked consumed, so no later fit takes it whatever
                // happens to its removal. Then the removal, which may need memory.
                for (std::size_t i = starts.size(); i-- > 0;) {
                    if (used(starts[i]->serial)) starts[i]->serial = kConsumedFitStart;
                }
                try {
                    for (std::size_t i = starts.size(); i-- > 0;) {
                        if (starts[i]->serial == kConsumedFitStart) starts.erase_at(i);
                    }
                } catch (...) {  // NOLINT(bugprone-empty-catch): a destructor cannot throw; a marked edit stays out of every fit
                }
            }
        } return_starts{*this, cproject};
        const crysta::FitResultBase result = crysta::fit_project(
            cproject, engine_callback, should_cancel, crysta::FileCompleteCallback{}, engine_file_fitted,
            engine_file_result);
        const double elapsed_ms = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - fit_start)
                                      .count();
        // A stopped run keeps the files it wrote.
        // crysta has committed the run by now: its rows are on disk and are the fit's. The outcome's own transfer
        // below (labels, history, the record) never turns that into a failed fit: if it fails, the outcome says what
        // crysta's result says, and the values are read from the results files.
        try {

        // The rows the series' last point holds, first, unless the scan was cancelled: a Pawley intensity's
        // label names its row.
        if (!result.cancelled) {
            forget_extracted_fit_starts(*this);
            adopt_extracted_intensities(*this, cproject, true);
        }

        // Translate the terminal result exactly as fit does: every crysta label resolves to
        // an edi parameter BEFORE any write-back, fail-closed; a completed-scan resume returns
        // empty maps and mutates nothing.
        std::vector<detail::RefinedValue> refined;
        refined.reserve(result.values.size());
        for (const auto& [label, value] : result.values) {
            std::optional<detail::ResolvedParameter> resolved =
                joint ? detail::resolve_joint_project_label(*this, label)
                      : detail::resolve_project_label(*this, experiment(), label);
            if (!resolved) {
                // The scan's results are published by now and are the fit's: a label edi cannot place is left out
                // of the values it reports, said as a warning, never an error that would drop the published fit.
                std::cerr << "warning edi.fit.unmapped_label: crysta result label '" << label
                          << "' does not resolve to an edi model parameter; its value is in the results files\n";
                continue;
            }
            const auto found = result.uncertainty.find(label);
            refined.push_back({std::move(*resolved), value,
                               found != result.uncertainty.end() ? found->second : 0.0, label});
        }

        // Review-1 F3 at this boundary: a completed-scan resume runs no solve. crysta marks that
        // state by leaving `rwp` unavailable (a quiet NaN — results.csv has no Rwp column to
        // recover it from), and the facts that describe a SOLVE must not be invented for a call
        // that performed none: no wall-clock time, and no iterations, which is also the only
        // value consistent with the empty history such a call produces.
        // crysta recovers the terminal result from its row (Rwp unavailable) when the terminal file
        // was not fitted by this call: on a completed scan, or after a gap filled before a file
        // fitted earlier. Its history is that file's and not known now, so none is reported, and
        // its iterations are the row's. Whether this call solved anything is its own completed
        // files, not the terminal record: fitting time is real when any file was fitted, none
        // otherwise (reading the CSV is not fitting time).
        const bool recovered = std::isnan(result.rwp);
        const bool solved = *completed_files > 0 || !recovered;
        FitResultBase outcome;
        // The scan mode that ran (sequential, independent or joint), as crysta's own record names it.
        outcome.mode = effective_fitting_mode(*this);
        if (result.series) {
            outcome.iterations_history = *series_history;  // the series' accepted rounds, one fit
        } else if (!recovered) {
            outcome.iterations_history = result.cancelled ? *file_history : *last_file_history;
        }
        outcome.rwp = result.rwp;
        outcome.reduced_chi_square = result.reduced_chi_square;
        outcome.iterations = recovered || result.series ? result.iterations
                                                        : static_cast<int>(outcome.iterations_history.size());
        outcome.converged = result.converged;
        outcome.stopping_rule = result.stopping_rule;
        outcome.stopping_value = result.stopping_value;
        outcome.last_shift_su = result.last_shift_su;
        outcome.multistart_probes_started = result.multistart_probes_started;
        outcome.multistart_probes_pruned = result.multistart_probes_pruned;
        outcome.multistart_probe_iterations = result.multistart_probe_iterations;
        outcome.multistart_survivor = result.multistart_survivor;
        outcome.fast_descent = result.fast_descent;
        outcome.elapsed_ms = solved ? elapsed_ms : 0.0;
        if (pattern_files) {
            outcome.patterns_saved = pattern_files->files();
            outcome.patterns_problem = pattern_files->problem();
        }
        outcome.status = to_edi(crysta::classify_fit_status(result));
        outcome.unevaluable_trials = result.unevaluable_trials;
        outcome.terminal_unevaluable_trials = result.terminal_unevaluable_trials;
        outcome.engine_values = result.values;
        outcome.engine_uncertainty = result.uncertainty;
        outcome.intensity_columns = result.intensity_columns;
        outcome.descent = result.descent;
        outcome.reflections_folded = result.reflections_folded;
        outcome.structure_factor_evaluations = result.structure_factor_evaluations;
        for (const detail::RefinedValue& item : refined) {
            if (!recorded_in_fit(item.resolved.target)) {
                continue;
            }
            outcome.values[item.resolved.path] = item.value;
            outcome.uncertainty[item.resolved.path] = item.uncertainty;
            outcome.engine_labels[item.resolved.path] = item.label;
            // The last point's seed, as its results row saves it; none from a parametric replay.
            if (const auto start = result.start.find(item.label); start != result.start.end()) {
                outcome.start[item.resolved.path] = start->second;
            }
        }
        carry_rank(outcome, result);
        // `banks`, `pre_fit` and the point counts stay at their defaults (a Joint fit's counts are set
        // below): they are per-single-fit facts, and the per-file fits that own them ran inside crysta.
        // Reporting the last file's counts as the scan's would be edi inventing a number.

        // A cancelled scan is a partial state, not a result — crysta wrote no row for the unfinished file
        // and no value into its own caller, and edi mirrors that: the model keeps its pre-scan values, and
        // results.csv is the resume point. A scan fit never writes the template: the model keeps its
        // values and the results are in the results files, which a shown dataset reads.
        if (!result.cancelled) {
            // crysta gives the R factors of the scan's template file when this call fitted it; otherwise there is
            // nothing to record, and an earlier fit's result would be stale. Each file's results are the scan's.
            if (result.series) {
                // A parametric series is one fit: its points, free parameters and reduced chi-square are the
                // series'; the agreement factors are its template file's when that was fitted.
                FitResultBase recorded = outcome;
                recorded.n_points_fitted = result.series->n_observed;
                recorded.n_free = result.series->n_free;
                recorded.reduced_chi_square = result.reduced_chi_square;
                crysta::FitQuality quality;
                if (result.scan_quality) {
                    quality = *result.scan_quality;
                    recorded.rwp = quality.pooled.rwp;
                } else {
                    constexpr double unknown = std::numeric_limits<double>::quiet_NaN();
                    quality.pooled.rp = quality.pooled.rwp = quality.pooled.rexp = unknown;
                    quality.pooled.chi_square = quality.pooled.crp = quality.pooled.cwrp = unknown;
                    recorded.rwp = unknown;
                }
                record_fit_result(*this, recorded, cproject.collect_parameters().size(), {}, quality);
                // The result the caller receives is the series' too: its counts and statistics, not the last file's.
                outcome.n_points_fitted = recorded.n_points_fitted;
                outcome.n_free = recorded.n_free;
                outcome.reduced_chi_square = recorded.reduced_chi_square;
                outcome.rwp = recorded.rwp;
            } else if (result.scan_quality) {
                // The record describes the template file, not the file the scan ended on.
                const crysta::ProfileFactors& pooled = result.scan_quality->pooled;
                FitResultBase recorded = outcome;
                recorded.n_points_fitted = pooled.n_points;
                recorded.rwp = pooled.rwp;
                const std::size_t n_free = fitted_columns(recorded);
                recorded.reduced_chi_square =
                    pooled.n_points > n_free ? pooled.chi_square / static_cast<double>(pooled.n_points - n_free) : 0.0;
                record_fit_result(*this, recorded, cproject.collect_parameters().size(), {}, *result.scan_quality);
            } else {
                clear_fit_result(*this);
            }
            settle_scan_results(fit_result, *scan, effective_scan_template_file(*this));
        } else if (*completed_files > 0) {
            // Each file this run completed has its row in results.csv, so its results are kept as well; a resume
            // skips that file and could not make them again. The unfinished file has none, and the rest of the
            // record stays as it was.
            settle_scan_results(fit_result, *scan, effective_scan_template_file(*this));
        }
        return outcome;
        } catch (...) {
            FitResultBase committed;
            committed.status = to_edi(crysta::classify_fit_status(result));
            committed.iterations = result.iterations;
            committed.reduced_chi_square = result.reduced_chi_square;
            // The fit's own metrics; its history did not reach this outcome, and the outcome says so.
            committed.rwp = result.rwp;
            committed.history_unavailable = true;
            committed.converged = result.converged;
            try {
                committed.descent = result.descent;
                committed.mode = effective_fitting_mode(*this);
                std::cerr << "warning edi.fit.transfer: the scan's results were written, but its outcome could not be "
                             "made in full; its values are in the results files\n";
            } catch (...) {  // NOLINT(bugprone-empty-catch): the outcome stands without its mode or the warning
            }
            return committed;
        }
    } catch (const std::invalid_argument&) {
        throw;
    } catch (const ValidationError&) {
        throw;  // a coded refusal keeps its codes
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("edi fit_sequential failed: ") + error.what());
    }
}

namespace {
thread_local FitSolverClock* joint_solver_clock = nullptr;

FitWorkStage to_edi(crysta::FitWorkStage stage) {
    switch (stage) {
        case crysta::FitWorkStage::Background:
            return FitWorkStage::Background;
        case crysta::FitWorkStage::AutoProbes:
            return FitWorkStage::AutoProbes;
        case crysta::FitWorkStage::Jacobian:
            return FitWorkStage::Jacobian;
        case crysta::FitWorkStage::Step:
            return FitWorkStage::Step;
        case crysta::FitWorkStage::Polish:
            return FitWorkStage::Polish;
        case crysta::FitWorkStage::Statistics:
            return FitWorkStage::Statistics;
    }
    return FitWorkStage::Step;
}
}  // namespace

struct FitWorkScope::Held {
    Held(FitWorkCallback callback, std::function<void()> end)
        : ended(std::move(end)), scope([callback = std::move(callback)](const crysta::FitWorkProgress& progress) {
              if (callback) callback({to_edi(progress.stage), progress.done, progress.total});
          }) {}
    std::function<void()> ended;
    crysta::FitWorkScope scope;
    FitSolverClock* previous = joint_solver_clock;
    const std::function<void()>* previous_ended = std::exchange(fit_work_ended, &ended);
};

FitWorkScope::FitWorkScope(FitWorkCallback callback, std::function<void()> ended)
    : held_(std::make_unique<Held>(std::move(callback), std::move(ended))) {}

FitWorkScope::FitWorkScope(FitWorkCallback callback, std::function<void()> ended, FitSolverClock& clock)
    : held_(std::make_unique<Held>(std::move(callback), std::move(ended))) {
    joint_solver_clock = &clock;
}

FitWorkScope::~FitWorkScope() {
    joint_solver_clock = held_->previous;
    fit_work_ended = held_->previous_ended;
}

FitResultBase Project::fit_joint(const std::vector<PdDataBase>& patterns,
                                 const IterationCallback& on_iteration,
                                 const PreambleCallback& on_start,
                                 const CancelCallback& should_cancel) {
    begin_fit_messages();
    // Boundary checks first — every one of these is a clean, structured ValueError raised BEFORE any
    // engine contact, so a malformed request can never partially mutate the model (ADR-0003 pt 5).
    // The checks themselves are edi-side policy (fit_policy.cpp).
    validate_descent(descent, "edi fit_joint");
    detail::require_shared_names(*this);
    // Single crystals fit their own reflections together (crysta's stacked single-crystal residual).
    const bool single_crystals =
        !experiments.empty() && std::all_of(experiments.begin(), experiments.end(), [](const auto& experiment) {
            return experiment->reflections.has_value();
        });
    if (!single_crystals) {
        detail::validate_joint_request(*this, experiments, patterns);
    }
    for (std::size_t index = 0; index < experiments.size() && index < patterns.size(); ++index) {
        require_auto_background_for(*experiments[index], patterns[index].axis(),
                                    patterns[index].intensity_meas.get());
    }
    try {
        // Stateless rebuild-per-fit, the same shape as the single-bank path: one crysta Project over
        // the shared structure and EVERY loaded bank, so crysta's own free_from_model dispatches to
        // its joint builder and derives the column layout ([shared structural | per-bank instrument]).
        // edi never composes a free vector; it only marshals each Parameter's free flag.
        BuiltExperiments built;
        built.reserve(experiments.size());
        for (const auto& experiment_item : experiments) {
            make_fit_ready(build_on_heap(built, *experiment_item));
        }
        // A project of several structures (phases), or a bank that disables its one link, fits through
        // crysta's phase-sum residual over every structure; any other through the joint residual.
        const bool phases =
            structures.size() > 1 ||
            std::any_of(experiments.begin(), experiments.end(), [](const auto& experiment) {
                return experiment->linked_structures.size() != 1 || !experiment->linked_structure().enabled.get();
            });
        if (single_crystals && phases) {
            throw std::invalid_argument(
                "edi fit_joint: single crystals fit over one structure, each linking it once and enabled");
        }
        crysta::Project project = [&]() -> crysta::Project {
            if (phases) {
                return crysta::Project(to_crysta_structures(*this), experiment_list(built));
            }
            return crysta::Project(to_crysta_structure(structure()), experiment_list(built));
        }();
        free_pawley_intensities(project);  // edi ADR-0114 §5
        fill_crysta_relations(*this, project);
        Admissions admitted;  // what the single-crystal residual admits, read once it is built
        append_shared_ties(*this, project);  // ADR-0116: shared across the experiments, for this fit only
        // The atom-site rule on exactly this fit's participants: every bank's enabled phases.
        detail::require_populated_participants(project, "edi fit_joint");
        const std::size_t considered = project.collect_parameters().size();  // _fit_result
        project.fitting_mode = crysta::model_token_from_file(
            crysta::TokenField::FittingMode, crysta::BeamModeEnum::TimeOfFlight,
            fitting_mode.empty() ? std::string("joint") : fitting_mode);

        // One masked pattern per bank, in `experiments` order. The joint residual's constructor does
        // NOT apply exclusions (only its from_model helper does, and that reads data embedded in the
        // project), so edi masks each bank itself — exactly the call the single-bank path makes.
        std::vector<crysta::ResidualPattern> measured;
        measured.reserve(patterns.size());
        // Points as READ across every bank, before any mask — the caller-owned authority for
        // `n_points_loaded`.
        std::size_t n_points_loaded = 0;
        if (single_crystals) {
            for (const auto& experiment : experiments) {
                n_points_loaded += experiment->reflections->size();  // NOLINT(bugprone-unchecked-optional-access): single_crystals tested each
            }
        }
        for (std::size_t bank = 0; bank < patterns.size(); ++bank) {
            n_points_loaded += patterns[bank].axis().size();
            crysta::ResidualPattern pattern{patterns[bank].axis(), patterns[bank].intensity_meas,
                                            patterns[bank].intensity_meas_su};
            pattern = crysta::apply_exclusions(pattern, excluded_region_ranges(experiments[bank]->excluded_regions));
            if (pattern.grid.empty()) {
                throw std::invalid_argument(
                    "edi fit_joint: no measured data remains for bank '" +
                    experiments[bank]->name + "' after applying its excluded regions");
            }
            measured.push_back(std::move(pattern));
        }

        if (!single_crystals) {
            for (std::size_t bank = 0; bank < patterns.size(); ++bank) {
                project.experiments[bank].data = crysta::PdDataBase(
                    patterns[bank].axis(), patterns[bank].intensity_meas.get(), patterns[bank].intensity_meas_su.get());
            }
            crysta::apply_declared_starts(project);
        }

        const auto finish = [&](auto& provider) -> FitResultBase {
            if (provider.n_free() == 0 && !crysta::fits_intensities(project)) {
                throw std::invalid_argument("edi fit_joint: no free parameters (mark parameters "
                                            "refinable via their free flags)");
            }

            // Pre-fit values — captured before the minimizer, translated below (see the single bank
            // path for the rationale). Joint labels carry their `<bank>.` prefix and resolve through
            // resolve_joint_label, exactly as the refined values do.
            std::map<std::string, double> start_by_label;
            {
                const std::vector<std::string>& labels = provider.labels();
                const std::vector<double> values = provider.values();
                for (std::size_t index = 0; index < labels.size() && index < values.size(); ++index) {
                    start_by_label[labels[index]] = values[index];
                }
            }

            const auto bank_metrics = [&] {
                std::vector<BankMetric> metrics;
                for (const crysta::BankMetric& metric : provider.bank_metrics(provider.values())) {
                    metrics.push_back({metric.name, metric.n_points, metric.rwp, metric.chi_square});
                }
                return metrics;
            };
            auto starting_banks = bank_metrics();
            const double dof = detail::reduced_chi_square_dof(provider.n_data(), provider.n_free());
            // Pre-fit record at the joint start params — the shared residual seam, no fit.
            const crysta::IterationRecord crysta_pre_fit = crysta::pre_fit_record(provider, dof);
            const IterationRecord pre_fit{crysta_pre_fit.iteration, crysta_pre_fit.rwp,
                                          crysta_pre_fit.reduced_chi_square, crysta_pre_fit.elapsed_ms,
                                          crysta_pre_fit.unevaluable_trials, {},
                                          std::isfinite(crysta_pre_fit.chi_square) ? std::optional<double>(crysta_pre_fit.chi_square) : std::nullopt,
                                          crysta_pre_fit.dof > 0.0 ? crysta_pre_fit.dof : dof,
                                          observation_weight(provider)};
            // Preamble: fired ONCE before the loop with the joint bank names + counts.
            if (on_start) {
                std::vector<std::string> bank_names;
                bank_names.reserve(experiments.size());
                for (const auto& bank_item : experiments) {
                    bank_names.push_back(bank_item->name);
                }
                on_start(FitPreamble{/*joint=*/true, std::move(bank_names), n_points_loaded,
                                     provider.n_data(), provider.n_free(), pre_fit, zero_start_messages(provider)});
            }
            const std::vector<std::string> paths =
                identity_paths(on_iteration, provider.labels(), [this](const std::string& label) {
                    return detail::resolve_joint_project_label(*this, label);
                });
            const auto fit_start = std::chrono::steady_clock::now();
            FitSolverClock* const clock = joint_solver_clock;
            if (clock != nullptr) clock->start(fit_start);
            crysta::IterationHistoryCollector collector(dof, fit_start);
            // (F-bound) /: the same declared conditions through the same registry entry point as the
            // single-bank path above.
            crysta::DescentRequest request =
                declared_request(*this);
            crysta::FitResultBase result = [&] {
                request.on_iteration =
                    collector.callback(to_engine_callback(on_iteration, dof, fit_start, paths,
                                                          [&provider] { return observation_weight(provider); }));
                request.should_cancel = should_cancel;
                return crysta::fit_problem(provider, request);
            }();
            const double weight = observation_weight(provider);
            tell_fit_work_ended();
            // The fit keeps every site's symmetry from its start: crysta writes the values and names any type
            // IV site that reached a special position; nothing is re-classified.
            crysta::finalize_fit(project, result);
            const auto fit_end = std::chrono::steady_clock::now();
            if (clock != nullptr) clock->finish(fit_end);
            const double elapsed_ms =
                std::chrono::duration<double, std::milli>(fit_end - fit_start).count();

            // The rows a Le Bail or Pawley fit made, first: a Pawley intensity's label names its row.
            forget_extracted_fit_starts(*this);
            adopt_extracted_intensities(*this, project, true);

            // Translate EVERY joint label to an edi-owned parameter FIRST — total and fail-closed. Only
            // once the whole result resolves is the outcome built and the model written, so no crysta
            // label crosses the boundary and a partial/garbled result can never mutate the model.
            std::vector<detail::RefinedValue> refined;
            refined.reserve(result.values.size());
            for (const auto& [label, value] : result.values) {
                std::optional<detail::ResolvedParameter> resolved =
                    detail::resolve_joint_project_label(*this, label);
                if (!resolved) {
                    throw std::invalid_argument(
                        "edi fit_joint: crysta result label '" + label +
                        "' does not resolve to an edi model parameter (unmapped engine label)");
                }
                const auto found = result.uncertainty.find(label);
                refined.push_back({std::move(*resolved), value,
                                   found != result.uncertainty.end() ? found->second : 0.0, label});
            }

            FitResultBase outcome;
            outcome.rwp = result.rwp;
            outcome.observation_weight = weight;
            outcome.reduced_chi_square = result.reduced_chi_square;
            outcome.iterations = result.iterations;
            outcome.converged = result.converged;
            outcome.stopping_rule = result.stopping_rule;
            outcome.stopping_value = result.stopping_value;
            outcome.last_shift_su = result.last_shift_su;
            outcome.multistart_probes_started = result.multistart_probes_started;
            outcome.multistart_probes_pruned = result.multistart_probes_pruned;
            outcome.multistart_probe_iterations = result.multistart_probe_iterations;
            outcome.multistart_survivor = result.multistart_survivor;
            outcome.fast_descent = result.fast_descent;
            outcome.banks = bank_metrics();
            outcome.pre_fit_banks = std::move(starting_banks);
            outcome.n_points_loaded = n_points_loaded;
            outcome.n_points_fitted = provider.n_data();
            outcome.iterations_history = to_edi(collector.history());
            outcome.pre_fit = pre_fit;
            outcome.elapsed_ms = elapsed_ms;
            outcome.status = to_edi(crysta::classify_fit_status(result));
            outcome.unevaluable_trials = result.unevaluable_trials;
            outcome.terminal_unevaluable_trials = result.terminal_unevaluable_trials;
            outcome.engine_values = result.values;
            outcome.engine_uncertainty = result.uncertainty;
            outcome.intensity_columns = result.intensity_columns;
            outcome.descent = result.descent;
            outcome.reflections_folded = result.reflections_folded;
            outcome.structure_factor_evaluations = result.structure_factor_evaluations;
            for (const detail::RefinedValue& item : refined) {
                if (!recorded_in_fit(item.resolved.target)) {
                    continue;
                }
                outcome.values[item.resolved.path] = item.value;
                outcome.uncertainty[item.resolved.path] = item.uncertainty;
                outcome.engine_labels[item.resolved.path] = item.label;
            }
            carry_rank(outcome, result);
            for (const auto& [label, value] : start_by_label) {
                std::optional<detail::ResolvedParameter> resolved =
                    detail::resolve_joint_project_label(*this, label);
                if (resolved && recorded_in_fit(resolved->target)) {
                    outcome.start[resolved->path] = value;
                }
            }
            // One transaction: proven on a copy, then published, then recorded.
            std::deque<crysta::PdDataBase> fitted_patterns;
            for (const PdDataBase& pattern : patterns) {
                fitted_patterns.emplace_back(pattern.axis(), pattern.intensity_meas.get(), pattern.intensity_meas_su.get());
            }
            const auto publish = [&](Project& host, std::vector<detail::RefinedValue>& items, bool trial) {
                detail::write_back(items);
                crysta::write_fit_result_into(project, result);  // crysta completes the dependents
                publish_fit_state(host, project, items, trial, &patterns);
            };
            const auto restage = [&](Project& trial) {
                std::vector<detail::RefinedValue> staged;
                for (const auto& [label, value] : result.values) {
                    std::optional<detail::ResolvedParameter> resolved = detail::resolve_joint_project_label(trial, label);
                    if (!resolved) throw std::invalid_argument("edi fit: crysta result label '" + label + "' does not resolve");
                    const auto found = result.uncertainty.find(label);
                    staged.push_back({std::move(*resolved), value,
                                      found != result.uncertainty.end() ? found->second : 0.0, label});
                }
                return staged;
            };
            std::optional<crysta::Project> calculated;  // the fitted project with its patterns, for the record
            const auto measure = [&] {
                // The quality describes the pattern the fit publishes: the trial's calculation at the published
                // values, when it holds every pattern the fit read. Otherwise the fitted project is calculated again.
                if (const crysta::Project* published = published_calculation(fitted_patterns)) {
                    calculated.emplace(*published);
                    admit_for_record(*calculated, admitted);
                    return std::make_pair(crysta_correlations(project, result),
                                          crysta::fit_quality(*calculated, fitted_columns(outcome)));
                }
                crysta::Project& engine_copy = calculated.emplace(project);  // `project` stays as the trial left it
                admit_for_record(engine_copy, admitted);
                return std::make_pair(crysta_correlations(project, result),
                                      fitted_quality(engine_copy, fitted_patterns, fitted_columns(outcome)));
            };
            auto [correlations, quality] = publish_fit_transaction(*this, refined, publish, restage, measure);
            record_fit_result(*this, outcome, considered, correlations, quality);
            keep_admission(*this, *calculated, admitted);
            name_undefined_su(*this, project);
            write_engine_fit_record(*this, calculated.value(), result);
            // Before shared items this copied bank 0 into the single-bank mirror (the loader set it
            // up that way), so `experiment` never reports stale values after a joint refinement.
            // `experiment()` IS the first bank now, so nothing is copied back: that
            // self-assignment was a write that staled bank 0's fresh calculation.
            return outcome;
        };
        if (single_crystals) {
            project.refine_ls_threshold_sigma = refine_ls_threshold_sigma;  // the fit's cutoff (edi ADR-0050)
            std::vector<crysta::FreeParameter> free = crysta::free_from_model(project);
            crysta::SingleCrystalResidual provider(project, std::move(free));
            admitted = residual_admissions(project);
            return finish(provider);
        }
        if (phases) {
            crysta::PhaseSumResidual provider(project);
            return finish(provider);
        }
        // Delegate the ENTIRE joint LM loop to crysta's public minimizer at its documented defaults
        // (separable_linear, max_iter 50, CutoffPolicy::Off, SolverRung::Lm, chi2/param tolerances) —
        // the same settings `crysta fit <project> --rung lm` resolves to, so the fit is comparable to
        // the published path. The provider is move-only; it owns the per-bank sub-projects, built
        // from its own copy of the project.
        crysta::NeutronScattering scattering = select_scattering(structure());  // the one structure's
        std::optional<crysta::JointBraggResidual> joint;
        try {
            joint.emplace(project, scattering, std::move(measured));
        } catch (const std::exception& error) {
            raise_coded(error);  // a relation between banks keeps its code
            throw;
        }
        return finish(*joint);
    } catch (const std::invalid_argument&) {
        throw;  // already a clean, structured ValueError — surface as-is.
    } catch (const ValidationError&) {
        throw;  // a coded refusal keeps its codes
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("edi fit_joint failed: ") + error.what());
    }
}

std::string crystal_system_name(const SpaceGroup& space_group) {
    Structure structure;
    structure.space_group = space_group;
    return crysta::crystal_system_name(crysta::cell_freedom(resolve_group(structure)).system);
}

int space_group_it_number(const SpaceGroup& space_group) {
    Structure structure;
    structure.space_group = space_group;
    return resolve_group(structure).it_number;
}

std::vector<SpaceGroupSettingName> space_group_settings() {
    std::vector<SpaceGroupSettingName> settings;
    for (const crysta::SpaceGroupSettingName& entry : crysta::space_group_settings()) {
        settings.push_back({entry.it_number, entry.name_h_m, entry.coord_system_code, entry.setting});
    }
    return settings;
}

namespace {
const std::vector<SpaceGroupSettingName>& cached_settings() {
    static const std::vector<SpaceGroupSettingName> settings = space_group_settings();
    return settings;
}
std::string unspaced(const std::string& name) {
    std::string out;
    for (const char c : name) {
        if (c != ' ' && c != '\t') {
            out += c;
        }
    }
    return out;
}
template <class Pick>
std::optional<SpaceGroupSettingName> lowest_setting(Pick pick) {
    const SpaceGroupSettingName* found = nullptr;
    for (const SpaceGroupSettingName& setting : cached_settings()) {
        if (pick(setting) && (found == nullptr || setting.setting < found->setting)) {
            found = &setting;
        }
    }
    return found != nullptr ? std::optional<SpaceGroupSettingName>(*found) : std::nullopt;
}
}  // namespace

bool same_space_group_name(const std::string& a, const std::string& b) { return unspaced(a) == unspaced(b); }

std::optional<SpaceGroupSettingName> space_group_setting_for_name(const std::string& name) {
    const std::string wanted = unspaced(name);
    return lowest_setting([&wanted](const SpaceGroupSettingName& s) { return unspaced(s.name_h_m) == wanted; });
}

std::optional<SpaceGroupSettingName> space_group_setting_for_number(int it_number) {
    return lowest_setting([it_number](const SpaceGroupSettingName& s) { return s.it_number == it_number; });
}

std::optional<SpaceGroupSettingName> space_group_setting_for_code(int it_number, const std::string& code) {
    return lowest_setting(
        [it_number, &code](const SpaceGroupSettingName& s) { return s.it_number == it_number && s.coord_system_code == code; });
}

std::optional<SpaceGroupSettingName> detail::unambiguous_space_group_alias(const std::string& name) {
    const auto aliases = crysta::space_groups_named(name);
    if (aliases.size() != 1) {
        return std::nullopt;
    }
    return space_group_setting_for_code(aliases.front().it_number, aliases.front().coord_system_code);
}

namespace {

int fullprof_determinant(const std::array<int, 9>& r) {
    return r[0] * (r[4] * r[8] - r[5] * r[7]) - r[1] * (r[3] * r[8] - r[5] * r[6]) +
           r[2] * (r[3] * r[7] - r[4] * r[6]);
}

std::string fullprof_magnetic_xyz(const crysta::MagneticOperation& operation) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    for (std::size_t i = 0; i < 3; ++i) {
        if (i != 0) {
            text << ',';
        }
        bool term = false;
        for (std::size_t j = 0; j < 3; ++j) {
            const int value = operation.rotation[3 * i + j];
            if (value == 0) {
                continue;
            }
            if (value < 0) {
                text << '-';
            } else if (term) {
                text << '+';
            }
            if (std::abs(value) != 1) {
                text << std::abs(value) << '*';
            }
            text << "xyz"[j];
            term = true;
        }
        double shift = operation.translation[i] - std::floor(operation.translation[i]);
        if (std::abs(shift) > 1.e-10 && std::abs(1. - shift) > 1.e-10) {
            bool fraction = false;
            for (int denominator = 2; denominator <= 48; ++denominator) {
                const auto numerator = std::round(shift * denominator);
                if (std::abs(shift - numerator / denominator) < 1.e-10) {
                    text << '+' << static_cast<int>(numerator) << '/' << denominator;
                    fraction = true;
                    break;
                }
            }
            if (!fraction) {
                text << '+' << std::setprecision(std::numeric_limits<double>::max_digits10) << shift;
            }
        }
    }
    text << ',' << (operation.theta == 1 ? "+1" : "-1");
    return text.str();
}

}  // namespace

std::string detail::fullprof_signed_operator(const std::string& spatial, const std::string& moment) {
    auto operation = crysta::parse_magnetic_operation(spatial + ",+1");
    auto axial = moment;
    for (char& variable : axial) {
        if (variable >= 'u' && variable <= 'w') {
            variable = static_cast<char>('x' + variable - 'u');
        }
    }
    const auto transformed = crysta::parse_magnetic_operation(axial + ",+1");
    const int determinant = fullprof_determinant(operation.rotation);
    for (const int sign : {1, -1}) {
        bool matches = transformed.translation == std::array<double, 3>{};
        for (std::size_t i = 0; i < operation.rotation.size(); ++i) {
            matches = matches && transformed.rotation[i] == sign * determinant * operation.rotation[i];
        }
        if (matches) {
            operation.theta = sign;
            return fullprof_magnetic_xyz(operation);
        }
    }
    throw IoError("FullProf magnetic moment operator is not an axial signed copy of " + spatial);
}

std::string detail::fullprof_inverted_operator(const std::string& operation) {
    auto inverted = crysta::parse_magnetic_operation(operation);
    for (auto& v : inverted.rotation) {
        v = -v;
    }
    for (auto& v : inverted.translation) {
        v = -v;
    }
    return fullprof_magnetic_xyz(inverted);
}

std::optional<MagneticDescription> detail::fullprof_magnetic_overlay_group(
    const Structure& structure, const std::vector<FullProfEnumeratedMoment>& moments) {
    // An enumerated P1 magnetic overlay can preserve the nuclear parameterization
    // if every nuclear symmetry operation maps its sites, moments and directions.
    MagneticDescription result;
    result.centerings.emplace_back("1", "x,y,z,+1");
    for (const auto& spatial : crysta::symmetry_operations(resolve_group(structure))) {
        for (std::size_t i = 0; i < spatial.rotation.size(); ++i) {
            if (i % 4 != 0 && spatial.rotation[i] != 0) {
                return std::nullopt;
            }
        }
        const auto determinant = fullprof_determinant(spatial.rotation);
        const auto maps = [&](int theta) {
            for (const auto& from : moments) {
                const auto matches = [&](const auto& to) {
                    if (from.ion != to.ion || from.occupancy != to.occupancy || from.b_iso != to.b_iso ||
                        from.b_iso_code != to.b_iso_code) {
                        return false;
                    }
                    for (std::size_t i = 0; i < 3; ++i) {
                        const double sign = spatial.rotation[4 * i];
                        const double mapped = sign * from.position[i] + spatial.translation[i];
                        const double gain = theta * determinant * sign;
                        if (std::abs(std::remainder(mapped - to.position[i], 1.)) >= 1.e-5 ||
                            std::abs(gain * from.moment[i] - to.moment[i]) >= 1.e-5 ||
                            std::abs(gain * from.codes[i] - to.codes[i]) >= 1.e-5) {
                            return false;
                        }
                    }
                    return true;
                };
                if (std::count_if(moments.begin(), moments.end(), matches) != 1) {
                    return false;
                }
            }
            return true;
        };
        const bool positive = maps(1);
        const bool negative = maps(-1);
        if (!positive && !negative) {
            return std::nullopt;
        }
        for (const auto sign : {1, -1}) {
            if ((sign == 1 && positive) || (sign == -1 && negative)) {
                result.operations.emplace_back(std::to_string(result.operations.size() + 1),
                    fullprof_magnetic_xyz({spatial.rotation, spatial.translation, sign}));
            }
        }
    }
    return result;
}

detail::FullProfMagneticOperators detail::fullprof_magnetic_operators(const Structure& structure) {
    check_magnetic_acceptance(structure);
    const auto& magnetic = structure.magnetic.get();
    std::vector<crysta::MagneticOperation> operators;
    operators.reserve(magnetic.operations.size());
    for (const auto& row : magnetic.operations) {
        operators.push_back(crysta::parse_magnetic_operation(row.second));
    }
    const std::array<int, 9> inversion{-1, 0, 0, 0, -1, 0, 0, 0, -1};
    FullProfMagneticOperators result;
    for (const auto& row : magnetic.centerings) {
        const auto operation = crysta::parse_magnetic_operation(row.second);
        if (operation.theta < 0) {
            result.anti_centerings.push_back(operation.translation);
        } else if (operation.translation != std::array<double, 3>{}) {
            result.centerings.push_back(operation.translation);
        }
    }
    result.centrosymmetric = std::any_of(operators.begin(), operators.end(), [&](const auto& operation) {
        return operation.theta == 1 && operation.rotation == inversion &&
            operation.translation == std::array<double, 3>{};
    });
    for (const auto& operation : operators) {
        if (!result.centrosymmetric || fullprof_determinant(operation.rotation) > 0) {
            result.operators.push_back(fullprof_magnetic_xyz(operation));
        }
    }
    return result;
}

std::vector<int> detail::fullprof_orbit_multiplicities(const Structure& structure,
                                                     const std::vector<std::array<int, 3>>& hkls) {
    std::vector<std::array<int, 9>> rotations;
    for (const auto& row : structure.magnetic->operations) {
        rotations.push_back(crysta::parse_magnetic_operation(row.second).rotation);
    }
    if (rotations.empty()) {
        rotations.push_back({1, 0, 0, 0, 1, 0, 0, 0, 1});
    }
    std::vector<std::vector<std::array<int, 3>>> orbits;
    std::vector<std::array<int, 3>> members;
    for (const auto& hkl : hkls) {
        std::set<std::array<int, 3>> orbit;
        for (const auto& rotation : rotations) {
            std::array<int, 3> image{};
            for (std::size_t j = 0; j < 3; ++j) {
                image[j] = hkl[0] * rotation[j] + hkl[1] * rotation[3 + j] + hkl[2] * rotation[6 + j];
            }
            orbit.insert(image);
            orbit.insert({-image[0], -image[1], -image[2]});
        }
        orbits.emplace_back(orbit.begin(), orbit.end());
        members.push_back(hkl);
        members.insert(members.end(), orbit.begin(), orbit.end());
    }
    const std::vector<std::array<int, 3>> keys = extracted_intensity_keys(structure, members);
    std::vector<int> multiplicities;
    std::size_t at = 0;
    for (const auto& orbit : orbits) {
        const std::array<int, 3> own = keys[at];
        multiplicities.push_back(static_cast<int>(
            std::count(keys.begin() + static_cast<std::ptrdiff_t>(at) + 1,
                       keys.begin() + static_cast<std::ptrdiff_t>(at + 1 + orbit.size()), own)));
        at += 1 + orbit.size();
    }
    return multiplicities;
}

crysta::MagneticGroupName detail::fullprof_magnetic_group(const std::string& bns) {
    const auto& entry = crysta::magnetic_space_group(bns);
    crysta::MagneticGroupName name;
    name.number_bns = entry.number_bns;
    name.name_bns = entry.name_bns;
    name.name_uni = entry.name_uni;
    name.number_og = entry.number_og;
    name.name_og = entry.name_og;
    return name;
}

std::vector<std::string> detail::fullprof_magnetic_operations(const std::string& bns, const std::string& pp_abc) {
    return crysta::magnetic_group_in_setting(crysta::magnetic_space_group(bns), pp_abc);
}

std::string detail::fullprof_mode_k(const std::string& child_transform) {
    crysta::MagneticSettingTransform transform;
    try {
        transform = crysta::read_magnetic_child_transform(child_transform);
    } catch (const std::invalid_argument&) {
        return "";
    }
    std::string found;
    int candidates = 0;
    for (int halves = 1; halves < 8; ++halves) {
        const std::array<int, 3> half{halves & 1, (halves >> 1) & 1, (halves >> 2) & 1};
        bool whole = true;
        for (std::size_t column = 0; column < 3 && whole; ++column) {
            double sum = 0.;
            for (std::size_t row = 0; row < 3; ++row) sum += 0.5 * half[row] * transform.basis[row * 3 + column];
            whole = std::abs(sum - std::round(sum)) < 1e-9;
        }
        if (!whole) continue;
        ++candidates;
        found = std::string(half[0] != 0 ? "1/2" : "0") + "," + (half[1] != 0 ? "1/2" : "0") + "," +
                (half[2] != 0 ? "1/2" : "0");
    }
    return candidates == 1 ? found : "";
}

std::optional<double> detail::fullprof_default_neutron_length(const std::string& type) {
    static const auto sears = crysta::neutron_scattering("sears1992");
    const auto found = sears.b_c.find(crysta::ion_element(type));
    return found == sears.b_c.end() ? std::nullopt : std::optional<double>(found->second);
}

std::optional<double> detail::import_atomic_mass(const std::string& type_symbol) {
    return crysta::atomic_mass(type_symbol);
}

void assign_space_group_setting(SpaceGroup& group, const SpaceGroupSettingName& setting, bool declare_number) {
    group.name_h_m = setting.name_h_m;
    group.coord_system_code = setting.coord_system_code;
    if (declare_number || group.it_number.has_value()) {
        group.it_number = setting.it_number;
    }
}

std::vector<std::array<int, 9>> space_group_rotations(const SpaceGroup& space_group) {
    Structure structure;
    structure.space_group = space_group;
    std::vector<std::array<int, 9>> rotations;
    for (const crysta::SymmetryOperation& operation : crysta::symmetry_operations(resolve_group(structure))) {
        rotations.push_back(operation.rotation);
    }
    return rotations;
}

// The engine owns the policy; edi forwards through the one TU allowed to hold a crysta
// call (ADR-0003). See edi/threading.hpp for the contract.
void apply_engine_thread_defaults() noexcept { crysta::threading::apply_process_thread_defaults(); }

EngineThreading engine_threading() noexcept {
    return {crysta::threading::parallel_backend(), crysta::threading::parallel_workers(), crysta::threading::wasm_simd()};
}

void set_engine_threads(int count) noexcept { crysta::threading::set_thread_count(count); }

int engine_threads_setting() noexcept { return crysta::threading::thread_count_setting(); }

struct JointRoundHeld {
    explicit JointRoundHeld(JointRoundCallback callback) : scope(std::move(callback)) {}
    crysta::JointRoundScope scope;
};
JointRoundScope::JointRoundScope(JointRoundCallback callback)
    : held_(std::make_unique<JointRoundHeld>(std::move(callback))) {}
JointRoundScope::~JointRoundScope() = default;

void set_scan_workers(int count) noexcept { crysta::threading::set_scan_workers(count); }

int scan_workers_setting() noexcept { return crysta::threading::scan_workers_setting(); }

namespace {
std::atomic<int> cores_preference{-1};  // -1: never set
}  // namespace

void set_cores_for_fitting(int count) noexcept {
    cores_preference.store(std::max(count, 0));
    crysta::threading::set_thread_count(cores_for_fitting());
}

int machine_cores() noexcept { return crysta::threading::visible_concurrency(); }

int auto_cores() noexcept { return crysta::threading::auto_fitting_threads(); }

int cores_for_fitting() noexcept {
    const int count = cores_preference.load();
    if (count < 0) return 0;
    if (count > 0) return std::min(count, machine_cores());  // a count saved on a larger machine
    return auto_cores();
}

void apply_cores_for_mode(const std::string& mode) noexcept {
    const int cores = cores_for_fitting();
    if (cores == 0) return;
    crysta::threading::set_thread_count(cores);
    crysta::threading::set_scan_workers(mode == "independent" || mode == "parametric" ? cores : 1);
}

CoresBudget cores_budget_for_mode(const std::string& mode) noexcept {
    const int cores = cores_for_fitting();
    if (cores == 0) return {};
    if (mode == "independent" || mode == "parametric") return {cores, cores};
    return {cores, mode == "sequential" ? 1 : 0};  // a single or Joint fit reads no scan workers
}

// Both counts are the calling thread's own, so fits on other threads, or a fit its own callback starts, keep theirs.
struct ScopedCores::Held {
    Held(int threads, int scan_workers) : threads(threads), scan_workers(scan_workers) {}
    crysta::threading::ScopedThreadCount threads;
    crysta::threading::ScopedScanWorkers scan_workers;
};

ScopedCores::ScopedCores(const CoresBudget& budget) {
    if (budget.threads <= 0) return;
    held_ = std::make_unique<Held>(budget.threads, budget.scan_workers > 0 ? budget.scan_workers : 0);
}

ScopedCores::~ScopedCores() = default;

namespace {

static_assert(kDefaultBackgroundTolerance == crysta::kDefaultBackgroundTolerance);
static_assert(kAutoModelBelowShare == crysta::kAutoModelBelowShare);

crysta::BackgroundEstimateOptions engine_estimate_options(const BackgroundEstimateOptions& options) {
    crysta::BackgroundEstimateOptions out;
    out.method = options.method;
    out.width = options.width;
    out.smoothness = options.smoothness;
    out.n_points = options.n_points;
    out.tolerance = options.tolerance;
    out.in_peaks = options.in_peaks;
    out.use_model = options.use_model;
    out.max_terms = options.max_terms;
    return out;
}

// The pattern an estimate reads: the measured pattern on the whole axis, with the calculated one when
// the experiment holds it (stale or not, as diffraction-lib reads it: subtracting the calculated peaks
// stays right after a background edit). crysta keeps the points outside the excluded regions.
crysta::BackgroundEstimateInput engine_estimate_input(const ExperimentBase& experiment, const std::string& use_model) {
    if (!experiment.data.has_value() || experiment.data->intensity_meas.get().empty()) {
        return {};
    }
    const PdDataBase& data = *experiment.data;
    return crysta::background_estimate_input(data.axis(), data.intensity_meas.get(), data.intensity_calc.values(),
                                             data.intensity_bkg.values(),
                                             excluded_region_ranges(experiment.excluded_regions), use_model);
}

BackgroundEstimate from_engine(const crysta::BackgroundEstimate& estimate, bool used_model) {
    BackgroundEstimate out;
    out.method = estimate.method;
    out.model_choice = estimate.model_choice;
    out.model_reason = estimate.model_reason;
    out.width = estimate.width;
    out.noise = estimate.noise;
    out.used_model = used_model;
    out.warnings = estimate.warnings;
    for (const auto& [name, value] : estimate.backend_params) {
        if (name == "lam") {
            out.smoothness = value;
        } else if (name == "max_half_window") {
            out.half_window = static_cast<int>(value);
        }
    }
    out.summary = crysta::background_estimate_summary(estimate);
    return out;
}

}  // namespace

std::vector<std::string> background_estimator_methods() { return crysta::background_estimator_methods(); }

BackgroundEstimate background_estimate_defaults(const ExperimentBase& experiment,
                                                const BackgroundEstimateOptions& options) {
    const crysta::BackgroundEstimateInput input = engine_estimate_input(experiment, options.use_model);
    return from_engine(crysta::background_estimate_defaults(input, engine_estimate_options(options)),
                       input.used_model);
}

BackgroundEstimate estimate_background(const ExperimentBase& experiment, const BackgroundEstimateOptions& options) {
    const crysta::BackgroundEstimateInput input = engine_estimate_input(experiment, options.use_model);
    if (experiment.background_type != "line-segment") {
        // A polynomial about its origin, a Chebyshev series over its domain: the declared ones, else the middle
        // and the range of the included data.
        const double first = input.x.empty() ? 0.0 : input.x.front();
        const double last = input.x.empty() ? 1.0 : input.x.back();
        const crysta::BackgroundEstimate estimate = crysta::estimate_background_series(
            input, engine_estimate_options(options), experiment.background_type,
            experiment.background_origin.value_or(0.5 * (first + last)), experiment.background_x_min.value_or(first),
            experiment.background_x_max.value_or(last));
        BackgroundEstimate out = from_engine(estimate, input.used_model);
        out.origin = estimate.origin;
        out.x_min = estimate.x_min;
        out.x_max = estimate.x_max;
        for (std::size_t m = 0; m < estimate.coefficients.size(); ++m) {
            PolynomialTerm term;
            term.id = std::to_string(m);  // named by its order
            term.order = static_cast<int>(m);
            term.coef.value = estimate.coefficients[m];
            term.coef.free = false;
            out.terms.push_back(std::move(term));
        }
        return out;
    }
    crysta::BackgroundEstimate estimate = crysta::estimate_background_points(input, engine_estimate_options(options));
    if (estimate.anchor_x.size() > static_cast<std::size_t>(kMostEstimatedBackgroundPoints) && !options.n_points) {
        BackgroundEstimateOptions bounded = options;
        bounded.n_points = kMostEstimatedBackgroundPoints;
        estimate = crysta::estimate_background_points(input, engine_estimate_options(bounded));
    }
    BackgroundEstimate out = from_engine(estimate, input.used_model);
    for (std::size_t i = 0; i < estimate.anchor_x.size(); ++i) {
        LineSegment point;
        point.id = std::to_string(i + 1);
        point.position = estimate.anchor_x[i];
        point.intensity.value = estimate.anchor_y[i];
        point.intensity.free = false;
        out.points.push_back(std::move(point));
    }
    return out;
}

namespace {

// What the points came from: 0 is no record (manual), kStaleEstimate "estimate at the next calculation". The digests
// are crysta's, so a file either product saves reads the same in both (ADR-0040).
constexpr std::uint64_t kNoRecord = 0;
constexpr std::uint64_t kStaleEstimate = 1;

std::uint64_t inputs_digest(const ExperimentBase& experiment, const BackgroundEstimateOptions& options) {
    // A series' basis, as crysta's own experiment digest has it.
    crysta::BackgroundSeriesBasis basis;
    if (experiment.background_type == "polynomial") {
        basis = {experiment.background_type, experiment.background_origin, {}, {}};
    } else if (experiment.background_type == "chebyshev") {
        basis = {experiment.background_type, {}, experiment.background_x_min, experiment.background_x_max};
    }
    return crysta::background_estimate_inputs_digest(engine_estimate_input(experiment, "ignore"),
                                                     engine_estimate_options(options), basis);
}

std::uint64_t points_digest(const ExperimentBase& experiment) {
    std::vector<crysta::BackgroundPointValues> points;
    if (experiment.background_type != "line-segment") {
        // A polynomial's or Chebyshev's terms, the order in place of a position, as the engine reads them.
        for (const auto& term : experiment.background_terms) {
            points.push_back({term->id.value(), static_cast<double>(term->order.get()), term->coef.value.get(),
                              term->coef.free.get()});
        }
        return crysta::background_points_digest(points);
    }
    points.reserve(experiment.background.size());
    for (const auto& point : experiment.background) {
        points.push_back({point->id.value(), point->position.get(), point->intensity.value.get(),
                          point->intensity.free.get()});
    }
    return crysta::background_points_digest(points);
}

bool declares_auto(const ExperimentBase& experiment) {
    return experiment.background_estimate_mode && *experiment.background_estimate_mode == "auto";
}

bool edited_by_hand(const ExperimentBase& experiment) {
    return experiment.background_estimate_points != kNoRecord &&
           experiment.background_estimate_points != points_digest(experiment);
}

bool has_included_points(const ExperimentBase& experiment) {
    return !engine_estimate_input(experiment, "ignore").x.empty();
}

}  // namespace

BackgroundEstimateOptions background_estimate_options(const ExperimentBase& experiment) {
    BackgroundEstimateOptions options;
    options.method = experiment.background_estimate_method.value_or("auto");
    options.width = experiment.background_estimate_width;
    options.smoothness = experiment.background_estimate_smoothness;
    options.n_points = experiment.background_estimate_n_points;
    options.tolerance = experiment.background_estimate_tolerance;
    options.in_peaks = experiment.background_estimate_in_peaks.value_or("move");
    options.use_model = experiment.background_estimate_use_model.value_or("auto");
    options.max_terms = experiment.background_estimate_max_terms;
    return options;
}

// ADR-0040: the declared mode; an auto-mode background whose rows differ from the estimate is refused, never read as
// manual.
std::string background_estimate_mode(const ExperimentBase& experiment) {
    return declares_auto(experiment) ? "auto" : "manual";
}

void set_background_estimate_mode(ExperimentBase& experiment, const std::string& mode) {
    if (mode != "manual" && mode != "auto") {
        throw std::invalid_argument("background_estimate.mode must be manual or auto, got '" + mode + "'.");
    }
    experiment.background_estimate_mode = mode;
    const bool automatic = mode == "auto";
    experiment.background_estimate_inputs = automatic ? kStaleEstimate : kNoRecord;
    experiment.background_estimate_points = automatic ? points_digest(experiment) : kNoRecord;
}

void set_background_estimate_method(ExperimentBase& experiment, const std::string& method) {
    crysta::resolve_background_estimator_method(method);
    experiment.background_estimate_method = method;
}

void set_background_estimate_width(ExperimentBase& experiment, std::optional<double> width) {
    crysta::BackgroundEstimateOptions check;
    check.width = width;
    crysta::validate_background_estimate_options(check);
    experiment.background_estimate_width = width;
}

void set_background_estimate_smoothness(ExperimentBase& experiment, std::optional<double> smoothness) {
    crysta::BackgroundEstimateOptions check;
    check.smoothness = smoothness;
    crysta::validate_background_estimate_options(check);
    experiment.background_estimate_smoothness = smoothness;
}

void set_background_estimate_n_points(ExperimentBase& experiment, std::optional<int> n_points) {
    crysta::BackgroundEstimateOptions check;
    check.n_points = n_points;
    crysta::validate_background_estimate_options(check);
    experiment.background_estimate_n_points = n_points;
}

void set_background_estimate_tolerance(ExperimentBase& experiment, std::optional<double> tolerance) {
    crysta::BackgroundEstimateOptions check;
    check.tolerance = tolerance;
    crysta::validate_background_estimate_options(check);
    experiment.background_estimate_tolerance = tolerance;
}

void set_background_estimate_in_peaks(ExperimentBase& experiment, const std::string& in_peaks) {
    crysta::BackgroundEstimateOptions check;
    check.in_peaks = in_peaks;
    crysta::validate_background_estimate_options(check);
    experiment.background_estimate_in_peaks = in_peaks;
}

void rebaseline_background_estimate(ExperimentBase& experiment) {
    if (declares_auto(experiment)) {
        experiment.background_estimate_inputs = kStaleEstimate;
        experiment.background_estimate_points = points_digest(experiment);
    }
}

void record_fitted_background(ExperimentBase& experiment) {
    if (declares_auto(experiment) && experiment.background_estimate_points != kNoRecord) {
        experiment.background_estimate_points = points_digest(experiment);
    }
}

void retain_background_estimate(ExperimentBase& experiment) {
    if (!declares_auto(experiment)) return;
    experiment.background_estimate_inputs = inputs_digest(experiment, background_estimate_options(experiment));
    experiment.background_estimate_points = points_digest(experiment);
}

void invalidate_background_estimate(ExperimentBase& experiment) {
    if (!declares_auto(experiment)) return;
    experiment.background_estimate_inputs = kStaleEstimate;
}

void require_background_edit(const ExperimentBase& experiment) {
    if (background_estimate_mode(experiment) == "auto") {
        throw std::invalid_argument(
            "the background is estimated automatically (background_estimate.mode is auto); set "
            "background_estimate.mode to manual before editing its points or terms");
    }
}

std::vector<const Parameter*> estimated_background_values(const ExperimentBase& experiment) {
    std::vector<const Parameter*> values;
    if (background_estimate_mode(experiment) == "auto") {
        for (const auto& point : experiment.background) {
            values.push_back(&point->intensity);
        }
        for (const auto& term : experiment.background_terms) {
            values.push_back(&term->coef);
        }
    }
    return values;
}

void set_background_estimate_max_terms(ExperimentBase& experiment, std::optional<int> max_terms) {
    crysta::BackgroundEstimateOptions check;
    check.max_terms = max_terms;
    crysta::validate_background_estimate_options(check);
    experiment.background_estimate_max_terms = max_terms;
}

void set_background_estimate_use_model(ExperimentBase& experiment, const std::string& use_model) {
    crysta::BackgroundEstimateOptions check;
    check.use_model = use_model;
    crysta::validate_background_estimate_options(check);
    experiment.background_estimate_use_model = use_model;
}

std::uint64_t parse_background_digest(const std::string& text) { return crysta::parse_background_digest(text); }

void settle_loaded_background_estimate(ExperimentBase& experiment) {
    if (!declares_auto(experiment)) {
        experiment.background_estimate_inputs = kNoRecord;
        experiment.background_estimate_points = kNoRecord;
        return;
    }
    if (experiment.background_estimate_points == kNoRecord) {
        experiment.background_estimate_points = points_digest(experiment);
    }
    if (experiment.background_estimate_inputs == kNoRecord) {
        experiment.background_estimate_inputs = kStaleEstimate;
    }
}

void apply_background_estimate(ExperimentBase& experiment, const BackgroundEstimate& estimate,
                               const BackgroundEstimateOptions& options) {
    if (!estimate.terms.empty()) {
        set_background_terms(experiment, estimate.terms);
        // The origin or domain the terms are about, when the experiment declared none.
        if (experiment.background_type == "polynomial") {
            if (!experiment.background_origin) {
                experiment.background_origin = estimate.origin;
            }
        } else if (!experiment.background_x_min || !experiment.background_x_max) {
            experiment.background_x_min = estimate.x_min;
            experiment.background_x_max = estimate.x_max;
        }
        experiment.background_estimate_inputs = inputs_digest(experiment, options);
        experiment.background_estimate_points = points_digest(experiment);
        return;
    }
    if (estimate.points.empty()) {
        return;  // nothing measured: the points stay
    }
    set_background_points(experiment, estimate.points);
    experiment.background_estimate_inputs = inputs_digest(experiment, options);
    experiment.background_estimate_points = points_digest(experiment);
}

bool background_estimate_due(const ExperimentBase& experiment) {
    if (!declares_auto(experiment)) {
        return false;
    }
    if (edited_by_hand(experiment)) {
        return true;
    }
    if (!has_included_points(experiment)) {
        return false;
    }
    return experiment.background_estimate_inputs !=
           inputs_digest(experiment, background_estimate_options(experiment));
}

bool background_estimates_due(const Project& project) {
    return std::any_of(project.experiments.begin(), project.experiments.end(),
                       [](const auto& experiment) { return background_estimate_due(*experiment); });
}

bool refresh_background_estimates(Project& project, std::vector<std::pair<std::string, std::string>>* reasons) {
    if (!background_estimates_due(project)) {
        return false;
    }
    // crysta estimates, on the project a calculation would build, against the peaks of its current model; the
    // conversion carries each experiment's digests, so the engine estimates exactly the experiments due here.
    const BuiltExperiments banks = calculation_banks(project.experiments);
    crysta::Project engine(to_crysta_structures(project), experiment_list(banks));
    fill_crysta_relations(project, engine);
    std::vector<std::pair<std::size_t, std::string>> engine_reasons;
    crysta::refresh_background_estimates(engine, reasons != nullptr ? &engine_reasons : nullptr);
    if (reasons != nullptr) {
        for (const auto& [index, reason] : engine_reasons) {
            reasons->emplace_back(project.experiments[index]->name, reason);
        }
    }
    bool changed = false;
    for (std::size_t index = 0; index < project.experiments.size(); ++index) {
        ExperimentBase& experiment = *project.experiments[index];
        if (!background_estimate_due(experiment)) {
            continue;
        }
        if (edited_by_hand(experiment)) {
            // The engine refuses such an experiment before anything is written; never reached.
            throw std::invalid_argument("experiment '" + experiment.name +
                                        "': its background points or terms differ from the estimate while "
                                        "background_estimate.mode is auto; set background_estimate.mode to manual to "
                                        "keep them, or estimate again");
        }
        const crysta::BraggPdExperiment& estimated = engine.experiments[index];
        if (experiment.background_type != "line-segment") {
            std::vector<PolynomialTerm> terms;
            for (const crysta::PolynomialTerm& from : estimated.background_terms) {
                PolynomialTerm term;
                term.id = from.id.value();
                term.order = from.order.get();
                term.coef.value = from.coef.value();
                term.coef.free = from.coef.free();
                terms.push_back(std::move(term));
            }
            set_background_terms(experiment, terms);
            experiment.background_origin = estimated.background_origin.get();
            experiment.background_x_min = estimated.background_x_min.get();
            experiment.background_x_max = estimated.background_x_max.get();
            experiment.background_estimate_inputs = estimated.background_estimate_inputs.get();
            experiment.background_estimate_points = points_digest(experiment);
            changed = true;
            continue;
        }
        std::vector<LineSegment> points;
        points.reserve(estimated.background.size());
        for (const crysta::LineSegment& from : estimated.background) {
            LineSegment point;
            point.id = from.id.value();
            point.position = from.position.get();
            point.intensity.value = from.intensity.value();
            point.intensity.free = from.intensity.free();
            points.push_back(std::move(point));
        }
        set_background_points(experiment, points);
        experiment.background_estimate_inputs = estimated.background_estimate_inputs.get();
        experiment.background_estimate_points = points_digest(experiment);
        changed = true;
    }
    return changed;
}

std::uint64_t background_estimate_basis(const ExperimentBase& experiment) {
    std::uint64_t basis = inputs_digest(experiment, background_estimate_options(experiment));
    const auto mix = [&basis](std::uint64_t value) { basis = (basis ^ value) * 0x100000001b3ULL; };
    mix(points_digest(experiment));
    mix(experiment.background_estimate_inputs);
    mix(experiment.background_estimate_points);
    mix(std::hash<std::string>{}(experiment.background_type));
    mix(std::hash<std::string>{}(experiment.background_estimate_mode.value_or(std::string())));
    return basis;
}

BackgroundState capture_background(const ExperimentBase& experiment) {
    BackgroundState state;
    state.type = experiment.background_type;
    for (const auto& point : experiment.background) {
        state.points.push_back(*point);
    }
    for (const auto& term : experiment.background_terms) {
        state.terms.push_back(*term);
    }
    state.origin = experiment.background_origin;
    state.x_min = experiment.background_x_min;
    state.x_max = experiment.background_x_max;
    state.mode = experiment.background_estimate_mode;
    state.inputs = experiment.background_estimate_inputs;
    state.written = experiment.background_estimate_points;
    return state;
}

void restore_background(ExperimentBase& experiment, const BackgroundState& state) {
    // The whole typed state, the type included: an undo after a type change gives back the type with its rows, never
    // one type's rows in another's model.
    experiment.background_type = state.type;
    experiment.background.clear();
    experiment.background_terms.clear();
    if (state.type == "line-segment") {
        set_background_points(experiment, state.points);
    } else {
        set_background_terms(experiment, state.terms);
    }
    experiment.background_origin = state.origin;
    experiment.background_x_min = state.x_min;
    experiment.background_x_max = state.x_max;
    experiment.background_estimate_mode = state.mode;
    experiment.background_estimate_inputs = state.inputs;
    experiment.background_estimate_points = state.written;
}

}  // namespace edi

// The magnetic popup (ADR-0078).
namespace edi {

std::vector<MagneticPreset> magnetic_presets(const Structure& parent) {
    std::vector<MagneticPreset> out;
    const crysta::Structure engine = to_crysta_structure(parent);
    for (const crysta::PresetPropagationVector& p : crysta::special_propagation_vectors(engine)) {
        std::string cell;
        try {
            const std::string transform = crysta::magnetic_cell_of(crysta::symmetry_group(engine), p.k_text).child_transform;
            cell = transform.substr(0, transform.find(';'));
        } catch (const std::invalid_argument&) {
            cell.clear();  // beyond the cell limit: the popup says so when it is chosen
        }
        out.push_back({p.k_text, p.label, cell});
    }
    return out;
}

std::vector<std::string> magnetic_star_arms(const Structure& parent, const std::string& k) {
    return crysta::star_of(crysta::symmetry_group(to_crysta_structure(parent)), k);
}

namespace {

using FractionalPoint = std::array<double, 3>;

bool same_fractional_point(const FractionalPoint& left, const FractionalPoint& right,
                           double tolerance) {
    for (std::size_t axis = 0; axis < left.size(); ++axis) {
        if (!(std::abs(std::remainder(left[axis] - right[axis], 1.0)) <= tolerance)) return false;
    }
    return true;
}

template <class Scalar>
FractionalPoint affine_point(const std::array<Scalar, 9>& basis, FractionalPoint image,
                             const FractionalPoint& point) {
    for (std::size_t axis = 0; axis < image.size(); ++axis) {
        for (std::size_t column = 0; column < image.size(); ++column) {
            image[axis] += basis[3 * axis + column] * point[column];
        }
    }
    return image;
}

struct SiteImage {
    std::string species;
    double occupancy = 0.0;
    FractionalPoint position{};
};

constexpr double kLatticeTolerance = 1e-9;
constexpr double kParentPositionTolerance = 1e-4;
constexpr double kParentOccupancyTolerance = 1e-6;

std::vector<FractionalPoint> lattice_offsets(const std::array<double, 9>& basis,
                                             std::size_t limit) {
    std::vector<FractionalPoint> offsets(1);
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        for (std::size_t generator = 0; generator < 3; ++generator) {
            FractionalPoint offset = offsets[i];
            for (std::size_t axis = 0; axis < 3; ++axis) {
                offset[axis] = std::remainder(offset[axis] + basis[3 * axis + generator], 1.0);
            }
            if (std::none_of(offsets.begin(), offsets.end(), [&](const auto& previous) {
                    return same_fractional_point(offset, previous, kLatticeTolerance);
                })) {
                if (offsets.size() == limit) return {};
                offsets.push_back(offset);
            }
        }
    }
    return offsets;
}

bool same_site_images(const std::vector<SiteImage>& parent, const std::vector<SiteImage>& child) {
    if (parent.size() != child.size()) return false;
    const auto unmatched = parent.size();
    std::vector<std::vector<std::size_t>> candidates(parent.size());
    for (std::size_t i = 0; i < parent.size(); ++i) {
        const auto& image = parent[i];
        for (std::size_t j = 0; j < child.size(); ++j) {
            const auto& other = child[j];
            if (image.species == other.species &&
                std::abs(image.occupancy - other.occupancy) <= kParentOccupancyTolerance &&
                same_fractional_point(image.position, other.position, kParentPositionTolerance)) {
                candidates[i].push_back(j);
            }
        }
        if (candidates[i].empty()) return false;
    }

    // Distinct admitted images can coincide. Find a one-to-one assignment even
    // when an image has several possible counterparts within the tolerance.
    std::vector<std::size_t> owners(child.size(), unmatched);
    const auto assign = [&](auto& visit, std::size_t i, std::vector<bool>& seen) -> bool {
        for (const std::size_t j : candidates[i]) {
            if (seen[j]) continue;
            seen[j] = true;
            if (owners[j] == unmatched || visit(visit, owners[j], seen)) {
                owners[j] = i;
                return true;
            }
        }
        return false;
    };
    for (std::size_t i = 0; i < parent.size(); ++i) {
        std::vector<bool> seen(child.size());
        if (!assign(assign, i, seen)) return false;
    }
    return true;
}

bool parent_atoms_match(const crysta::Structure& parent, const crysta::Structure& child,
                        const crysta::MagneticSettingTransform& transform) {
    const auto parent_images = crysta::site_image_positions(parent);
    const auto child_images = crysta::site_image_positions(child);
    std::vector<SiteImage> child_atoms;
    for (std::size_t i = 0; i < child_images.size(); ++i) {
        const auto& site = child.atom_sites[i];
        if (site.occupancy.value() <= 0) continue;
        for (const auto& image : child_images[i]) {
            child_atoms.push_back({site.type_symbol.get(), site.occupancy.value(), image});
        }
    }
    if (child_atoms.empty()) return false;

    std::size_t parent_count = 0;
    for (std::size_t i = 0; i < parent_images.size(); ++i) {
        if (parent.atom_sites[i].occupancy.value() > 0) {
            parent_count += parent_images[i].size();
        }
    }
    const auto& p = transform.basis;
    std::array<double, 9> inverse{};
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t col = 0; col < 3; ++col) {
            const std::size_t r1 = (col + 1) % 3, r2 = (col + 2) % 3;
            const std::size_t c1 = (row + 1) % 3, c2 = (row + 2) % 3;
            inverse[3 * row + col] = p[3 * r1 + c1] * p[3 * r2 + c2] - p[3 * r1 + c2] * p[3 * r2 + c1];
        }
    }
    const double determinant = p[0] * inverse[0] + p[1] * inverse[3] + p[2] * inverse[6];
    const double count = std::abs(determinant) * static_cast<double>(parent_count);
    if (!std::isfinite(count) || std::abs(count - static_cast<double>(child_atoms.size())) > 1e-5) return false;
    for (double& value : inverse) value /= determinant;

    // Integer parent translations in child coordinates, and child translations
    // modulo the conventional parent cell. The latter identify centring aliases
    // within the same parent site when the child is in a primitive basis.
    const auto shifts = lattice_offsets(inverse, child_atoms.size());
    const auto folds = lattice_offsets(p, parent_count);
    if (shifts.empty() || folds.empty()) return false;

    FractionalPoint origin = transform.origin;
    for (double& component : origin) component = -component;
    const auto offset = affine_point(inverse, {}, origin);
    std::vector<SiteImage> carried;
    for (std::size_t i = 0; i < parent_images.size(); ++i) {
        const auto& site = parent.atom_sites[i];
        if (site.occupancy.value() <= 0) continue;
        std::vector<FractionalPoint> representatives;
        for (const auto& position : parent_images[i]) {
            const bool alias = std::ranges::any_of(representatives, [&](const auto& previous) {
                const FractionalPoint difference{position[0] - previous[0],
                                                 position[1] - previous[1],
                                                 position[2] - previous[2]};
                // The zero fold does not identify distinct image representatives.
                return std::any_of(folds.begin() + 1, folds.end(), [&](const auto& fold) {
                    return same_fractional_point(difference, fold, kLatticeTolerance);
                });
            });
            if (alias) continue;
            representatives.push_back(position);
            const auto base = affine_point(inverse, offset, position);
            for (const auto& shift : shifts) {
                const FractionalPoint image{base[0] + shift[0], base[1] + shift[1],
                                            base[2] + shift[2]};
                carried.push_back({site.type_symbol.get(), site.occupancy.value(), image});
                if (carried.size() > child_atoms.size()) return false;
            }
        }
    }
    return same_site_images(carried, child_atoms);
}

bool parent_metric_matches(const Structure& parent, const Structure& child,
                           const crysta::MagneticSettingTransform& transform) {
    const auto tensor = [](const Structure& structure) {
        const auto metric = crysta::CellMetric::from_cell(completed_cell(structure));
        const auto [a, b, c] = metric.lengths();
        const auto [alpha, beta, gamma] = metric.angles_deg();
        constexpr double rad = std::numbers::pi / 180;
        const double ab = a * b * std::cos(gamma * rad);
        const double ac = a * c * std::cos(beta * rad);
        const double bc = b * c * std::cos(alpha * rad);
        return std::array<double, 9>{a * a, ab, ac, ab, b * b, bc, ac, bc, c * c};
    };
    const auto parent_metric = tensor(parent);
    const auto child_metric = tensor(child);
    for (std::size_t i = 0; i < 3; ++i) {
        for (std::size_t j = i; j < 3; ++j) {
            double carried = 0;
            for (std::size_t m = 0; m < 3; ++m) {
                for (std::size_t n = 0; n < 3; ++n) {
                    carried += transform.basis[3 * m + i] * parent_metric[3 * m + n] *
                               transform.basis[3 * n + j];
                }
            }
            // Compare against the lengths of both child axes so a rounded right angle has the same
            // tolerance.
            if (std::abs(carried - child_metric[3 * i + j]) >
                1e-3 * std::sqrt(child_metric[4 * i] * child_metric[4 * j]))
                return false;
        }
    }
    return true;
}

MagneticParentMatch match_parent(const Structure& child, const Structure& parent) {
    const auto& declared = child.magnetic->parent;
    if (!structure_magnetic(child) || structure_magnetic(parent) || declared.derived == "true" ||
        child.magnetic->propagation_vectors.empty()) {
        return MagneticParentMatch::None;
    }
    const auto parent_model = to_crysta_structure(parent, StructureModes::None);
    if (!declared.reference_structure.empty()) {
        return crysta::matches_magnetic_parent_reference(declared, parent_model)
                   ? MagneticParentMatch::Exact
                   : MagneticParentMatch::None;
    }
    if (!crysta::declares_magnetic_parent(declared)) {
        return MagneticParentMatch::None;
    }
    try {
        const auto transform = crysta::read_magnetic_child_transform(declared.child_transform_pp_abc);
        const auto child_model = to_crysta_structure(child, StructureModes::None);
        const auto setting = crysta::parent_group_of(child_model);
        const auto& candidate = crysta::symmetry_group(parent_model);
        if (setting.it_number == candidate.it_number &&
            setting.coord_system_code == candidate.coord_system_code &&
            parent_metric_matches(parent, child, transform) &&
            parent_atoms_match(parent_model, child_model, transform)) {
            return MagneticParentMatch::Exact;
        }
    } catch (const std::invalid_argument&) {
        return MagneticParentMatch::None;
    }
    return MagneticParentMatch::None;
}

}  // namespace

std::optional<SpaceGroupSettingName> magnetic_parent_setting(const Structure& structure) {
    if (!crysta::declares_magnetic_parent(structure.magnetic->parent)) {
        return std::nullopt;
    }
    crysta::Structure child(completed_cell(structure), resolve_group(structure), {});
    child.parent_space_group = structure.magnetic->parent;
    child.magnetic_operations = structure.magnetic->operations;
    child.magnetic_centerings = structure.magnetic->centerings;
    const auto group = crysta::parent_group_of(child);
    return space_group_setting_for_code(group.it_number, group.coord_system_code);
}

std::vector<bool> magnetic_parent_asymmetric_sites(const Structure& structure) {
    try {
        if (crysta::declares_magnetic_parent(structure.magnetic->parent)) {
            return crysta::parent_asymmetric_sites(to_crysta_structure(structure, StructureModes::None));
        }
    } catch (const std::invalid_argument&) {
        // Without a resolved parent, keep the listed sites.
    }
    return std::vector<bool>(structure.atom_sites.size(), true);
}

MagneticParentMatch magnetic_parent_match(const Structure& child, const Structure& parent) {
    return match_parent(child, parent);
}

bool magnetic_parent_recorded(const Structure& child, const Structure& parent) {
    const auto& declared = child.magnetic->parent;
    const std::size_t transform_end = declared.reference_structure.find('\n');
    if (transform_end == std::string::npos || !structure_magnetic(child) || structure_magnetic(parent)) {
        return false;
    }
    try {
        const auto parent_model = to_crysta_structure(parent, StructureModes::None);
        const auto& offered = crysta::symmetry_group(parent_model);
        const auto recorded = crysta::magnetic_parent_reference_group(declared);
        if (recorded.it_number != offered.it_number || recorded.coord_system_code != offered.coord_system_code) {
            return false;
        }
        const auto sites = [](const Structure& structure) {
            std::map<std::string, std::string> species;
            for (const auto& site : structure.atom_sites) species[site->id.value()] = site->type_symbol.value();
            return species;
        };
        return sites(structure_from_edi_text(declared.reference_structure.substr(transform_end + 1))) == sites(parent);
    } catch (const std::exception&) {
        return false;  // a record or a structure that cannot be read names no parent
    }
}

bool magnetic_child_matches_parent(const Structure& child, const Structure& parent) {
    return match_parent(child, parent) == MagneticParentMatch::Exact;
}

std::vector<MagneticModeLabel> magnetic_mode_labels(const Structure& structure) {
    std::vector<MagneticModeLabel> out;
    for (const crysta::KeptDeclaration& declaration : structure.magnetic->kept_iso) {
        const auto& names = declaration.names;
        const auto id = std::find(names.begin(), names.end(), "_iso_magneticmode_ID");
        const auto label = std::find(names.begin(), names.end(), "_iso_magneticmode_label");
        if (!declaration.loop || id == names.end() || label == names.end()) continue;
        const auto id_column = static_cast<std::size_t>(id - names.begin());
        const auto label_column = static_cast<std::size_t>(label - names.begin());
        out.reserve(declaration.rows.size());
        for (const auto& cells : declaration.rows) {
            MagneticModeLabel row;
            row.number = crysta::kept_token_value(cells.at(id_column)).value;
            row.label = crysta::kept_token_value(cells.at(label_column)).value;
            read_mode_label(row);
            out.push_back(std::move(row));
        }
        break;
    }
    return out;
}

std::vector<SymmetryModeRow> symmetry_modes(const Structure& structure) {
    const crysta::SymmetryModes modes = crysta::magnetic_modes(to_crysta_structure(structure));
    std::vector<SymmetryModeRow> out;
    out.reserve(modes.modes.size());
    for (const crysta::SymmetryMode& mode : modes.modes) {
        std::string k = mode.k_text;
        if (mode.support.size() > 1) {
            k.clear();
            for (const std::string& sector : mode.support) k += (k.empty() ? "" : " + ") + sector;
        }
        MagneticModeLabel label;
        label.label = mode.name;
        label.irrep = mode.irrep;
        label.direction = mode.direction;
        read_mode_label(label);
        out.push_back({mode.name, std::move(label.irrep), std::move(label.direction), k,
                       mode.orbit, mode.primary, mode.amplitude_as, mode.amplitude_ap,
                       mode.uncertainty_as, mode.norm, std::move(label.short_name)});
    }
    return out;
}

std::vector<SymmetryModeMoment> symmetry_mode_moments(const Structure& structure,
                                                      const std::vector<double>& amplitudes_as) {
    const crysta::Structure native = to_crysta_structure(structure);
    const std::vector<std::array<double, 3>> moments = crysta::moments_from_amplitudes(native, amplitudes_as);
    std::vector<SymmetryModeMoment> out;
    out.reserve(moments.size());
    std::size_t r = 0;
    for (const crysta::AtomSiteMoment& row : native.atom_site_moment) {
        out.push_back({row.site_id.value(), moments[r++]});
    }
    return out;
}

std::vector<std::string> magnetic_default_sites(const Structure& parent) {
    std::vector<std::string> out;
    for (const auto& site : parent.atom_sites) {
        if (!crysta::magnetic_type_ion(site->type_symbol.value()).empty()) {
            out.push_back(site->id.value());
        }
    }
    return out;
}

struct MagneticEngineGraph {
    explicit MagneticEngineGraph(const Structure& s) : parent(to_crysta_structure(s)) {}
    crysta::Structure parent;
    crysta::MagneticSubgroupGraph graph;
    crysta::MagneticIrreps irreps;
};

std::string magnetic_parent_key(const Structure& structure) {
    const crysta::Structure s = to_crysta_structure(structure);
    std::string key;
    const auto number = [&key](double v) {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%a;", v);
        key += buffer;
    };
    key += s.name.value() + "|" + s.space_group->name_h_m + "|" + s.space_group->coord_system_code + "|";
    for (const auto& p : s.cell.parameters) number(p.value());
    for (const crysta::AtomSite& site : s.atom_sites) {
        key += "|" + site.site_id.value() + "," + site.type_symbol.get() + "," + site.adp_type.get() + ",";
        for (const auto& f : site.fract) number(f.value());
        number(site.occupancy.value());
        number(site.adp_iso.value());
    }
    for (const crysta::AtomSiteAniso& row : s.atom_site_aniso) {
        key += "|" + row.site_id.value() + ",";
        for (const auto& u : row.adp) number(u.value());
    }
    for (const auto* rows : {&s.magnetic_operations.get(), &s.magnetic_centerings.get(), &s.propagation_vectors.get()}) {
        key += "|";
        for (const auto& [id, text] : *rows) key.append(id).append("=").append(text).append(";");
    }
    key += "|" + s.magnetic_group->number_bns;
    // The declared neutron scattering lengths the conversion carries and a calculation reads.
    key += "|";
    for (const auto& [symbol, length] : s.scattering_lengths_fm.get()) {
        key += symbol + "=";
        number(length);
    }
    return key;
}

MagneticCandidateGraph magnetic_candidate_graph(const Structure& parent, const std::string& k,
                                                const std::vector<std::string>& sites,
                                                bool with_zero_moment_groups) {
    return magnetic_candidate_graph(parent, std::vector<std::string>{k}, sites, with_zero_moment_groups);
}

namespace {
std::string display_order_parameter(const crysta::MagneticIrreps& irreps,
                                    const crysta::IsotropyEntry& entry) {
    if (entry.blocks.empty()) return entry.irrep + " " + entry.direction;
    std::string text;
    std::size_t start = 0;
    int parameter = 0;
    for (const std::size_t block : entry.blocks) {
        const std::size_t end = entry.direction.find('|', start);
        std::string direction = entry.direction.substr(start, end - start);
        int next = parameter;
        for (char& ch : direction) {
            if (ch >= 'a' && ch <= 'z') {
                next = std::max(next, parameter + ch - 'a' + 1);
                if (parameter + ch <= 'z') ch = static_cast<char>(parameter + ch);
            }
        }
        text += (text.empty() ? "" : " + ") + irreps.irreps.at(block).label + " " + direction;
        parameter = next;
        start = end == std::string::npos ? entry.direction.size() : end + 1;
    }
    return text;
}
}  // namespace

MagneticCandidateGraph magnetic_candidate_graph(const Structure& parent, const std::vector<std::string>& ks,
                                                const std::vector<std::string>& sites,
                                                bool with_zero_moment_groups, bool with_irreps) {
    if (ks.empty()) {
        throw std::invalid_argument("no propagation vector is selected");
    }
    auto engine = std::make_shared<MagneticEngineGraph>(parent);
    if (ks.size() == 1) {
        engine->graph = crysta::magnetic_subgroups(engine->parent, ks.front(), sites, with_zero_moment_groups);
    } else {
        std::vector<std::pair<std::string, std::string>> rows;
        rows.reserve(ks.size());
        for (const std::string& k : ks) {
            rows.emplace_back("k" + std::to_string(rows.size() + 1), k);
        }
        const crysta::KSelection selection = crysta::select_k(engine->parent.space_group.get(), rows);
        engine->graph = crysta::magnetic_subgroups(engine->parent, selection, sites, with_zero_moment_groups);
    }
    MagneticCandidateGraph out;
    out.members = ks;
    out.cell = engine->graph.cell.child_transform;
    out.parent_cells = engine->graph.cell.parent_cells;
    out.sites = sites;
    out.parent_key = magnetic_parent_key(parent);
    if (const auto& grey = engine->graph.parent_grey) {
        out.parent.bns = grey->number_bns;
        out.parent.name = grey->name_bns;
        out.parent.type = grey->magnetic_type;
        out.parent.row = 0;
        out.parent.moment_allowed = false;
        out.parent.transform_to_bns = grey->transform_to_bns;
    }
    std::map<std::string, std::size_t> seen;
    for (const crysta::MagneticSubgroupClass& c : engine->graph.classes) {
        MagneticCandidateNode node;
        node.bns = c.number_bns;
        node.name = c.name_bns;
        node.type = c.magnetic_type;
        node.row = c.row;
        node.embedding = ++seen[c.number_bns];
        node.domains = c.domains;
        node.net_moment = c.net_moment_allowed;
        node.moment_allowed = c.moment_allowed;
        node.subgroups = c.subgroups;
        node.transform_to_bns = c.transform_to_bns;
        out.nodes.push_back(std::move(node));
    }
    out.engine = engine;
    for (std::size_t i = 0; i < out.nodes.size(); ++i) {
        if (out.nodes[i].bns.empty()) {
            continue;
        }
        try {
            out.nodes[i].moments = magnetic_candidate_moments(out, i);
        } catch (const std::exception& refusal) {
            out.nodes[i].moments = refusal.what();
        }
    }
    if (with_irreps) find_magnetic_irreps(out);
    return out;
}

void find_magnetic_irreps(MagneticCandidateGraph& out) {
    if (out.irreps_found) return;
    if (!out.engine) throw std::invalid_argument("no magnetic groups have been found");
    out.irreps_found = true;
    // After the graph, so a refusal here leaves the graph itself intact: only symmetry modes need the irreps.
    try {
        auto engine = std::make_shared<MagneticEngineGraph>(*out.engine);
        engine->irreps = crysta::magnetic_irreps(engine->parent, engine->graph, out.sites);
        const auto& irreps = engine->irreps;
        std::set<std::string> inactive;
        for (const crysta::MagneticIrrep& irrep : irreps.irreps) {
            if (std::all_of(irrep.modes_per_orbit.begin(), irrep.modes_per_orbit.end(),
                            [](std::size_t modes) { return modes == 0; })) {
                inactive.insert(irrep.label);
            }
        }
        out.irrep_point = irreps.k_label;
        for (const crysta::MagneticIrrep& irrep : irreps.irreps) {
            out.irrep_real_dimension = std::max(out.irrep_real_dimension, irrep.real_dimension);
        }
        for (std::size_t i = 0; i < out.nodes.size() && i < irreps.needs.size(); ++i) {
            out.nodes[i].needs = irreps.needs[i];
        }
        for (std::size_t i = 0; i < out.nodes.size() && i < irreps.isotropy.size(); ++i) {
            for (const crysta::IsotropyEntry& entry : irreps.isotropy[i]) {
                if (engine->graph.selection.members.size() > 1 && entry.member != 0) continue;
                std::string text = display_order_parameter(irreps, entry);
                if (inactive.count(entry.irrep) != 0) {
                    text += " · inactive";
                }
                out.nodes[i].isotropy.push_back(std::move(text));
            }
        }
        out.engine = std::move(engine);
    } catch (const std::exception& refusal) {
        out.isotropy_refusal = refusal.what();
    }
}

std::string magnetic_candidate_moments(const MagneticCandidateGraph& graph, std::size_t node) {
    if (!graph.engine || node >= graph.engine->graph.classes.size()) {
        throw std::invalid_argument("no such magnetic group");
    }
    std::string out;
    for (const auto& [label, form] : crysta::magnetic_child_moment_forms(
             graph.engine->parent, graph.engine->graph, node, graph.sites)) {
        if (!out.empty()) out += " · ";
        out.append(label).append(" ").append(crysta::printed_symmform(form));
    }
    return out;
}

namespace {
// An experiment's inputs for a magnetic batch's binding: its hash, none for a bank with no measured data, and a
// refusal, never a stand-in value, for a bank whose inputs cannot be read.
std::optional<std::uint64_t> bank_inputs(const Project& project, std::size_t experiment) {
    const auto& bank = *project.experiments[experiment];
    if (!bank.data.has_value() || bank.data->intensity_meas.get().empty()) return std::nullopt;
    return magnetic_fit_inputs_hash(project, experiment);
}
}  // namespace

// Whether a link's or a texture row's structure id names `parent`: the same id, or none while the parent is the
// project's one structure, as crysta resolves a lone link.
bool names_structure(const Project& project, const std::string& id, const std::string& parent) {
    return id == parent ||
           (id.empty() && project.structures.size() == 1 && project.structures.front()->name.value() == parent);
}

// The parent's free flags on a candidate child (defined below, with its helpers).
void carry_free_flags(const Structure& parent, Structure& child);

namespace {
// Add records the primary for a multi-arm selection, even if it is the only alternative.
// The choice indexes this class's own alternatives; one that does not refuses rather than standing for another.
crysta::OrderChoice order_choice(const std::vector<std::vector<crysta::IsotropyEntry>>& isotropy, std::size_t node,
                                 bool multi_arm, bool chosen_order_only, std::size_t primary_choice, const std::string& name) {
    crysta::OrderChoice out;
    std::size_t alternatives = 0;
    std::optional<std::size_t> chosen;
    if (node < isotropy.size()) {
        const auto& entries = isotropy[node];
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (multi_arm && entries[i].member != 0) continue;
            if (alternatives == primary_choice) chosen = i;
            ++alternatives;
        }
    }
    if (!chosen && !(alternatives == 0 && primary_choice == 0)) {
        throw std::invalid_argument("order parameter " + std::to_string(primary_choice + 1) + " is not one of the " +
                                    std::to_string(alternatives) + " of " + name);
    }
    if (alternatives == 0 || (alternatives == 1 && !multi_arm && !chosen_order_only)) return out;
    out.primary_choice = chosen;
    if (chosen_order_only) out.admits = "listed";
    return out;
}
void check_magnetic_add_stop(const crysta::SearchStop& stop) {
    if (stop.stop_requested()) throw std::invalid_argument("magnetic candidate preparation cancelled");
}
}  // namespace

std::shared_ptr<const PreparedMagneticCandidates> prepare_magnetic_candidates(
    const Project& project, std::size_t parent_index, const MagneticCandidateGraph& candidates,
    const std::vector<std::size_t>& nodes, bool start_moments, bool chosen_order_only,
    const std::vector<std::size_t>& primary_choices, const crysta::SearchStop& stop,
    const std::function<void(std::size_t)>& progress, MagneticParameters parameters) {
    check_magnetic_add_stop(stop);
    const bool modes = parameters == MagneticParameters::SymmetryModes;
    if (modes && candidates.engine && !candidates.irreps_found) {
        MagneticCandidateGraph complete = candidates;
        find_magnetic_irreps(complete);
        return prepare_magnetic_candidates(project, parent_index, complete, nodes, start_moments, chosen_order_only,
                                           primary_choices, stop, progress, parameters);
    }
    if (modes && !candidates.isotropy_refusal.empty()) {
        throw std::invalid_argument("symmetry modes are not available here: " + candidates.isotropy_refusal);
    }
    if (!candidates.engine) {
        throw std::invalid_argument("no magnetic groups have been found");
    }
    if (parent_index >= project.structures.size()) {
        throw std::invalid_argument("the project has no such structure");
    }
    if (nodes.empty()) {
        throw std::invalid_argument("select at least one magnetic group to add");
    }
    // One order-parameter choice per selected group, or none at all.
    if (modes && !primary_choices.empty() && primary_choices.size() != nodes.size()) {
        throw std::invalid_argument(std::to_string(primary_choices.size()) + " order-parameter choices were given for " +
                                    std::to_string(nodes.size()) + " magnetic groups");
    }
    const Structure& parent = *project.structures[parent_index];
    const std::string parent_name = parent.name.value();
    // The graph is bound to the parent it was built from: a parent edited, undone, renamed or replaced at the same row
    // since then refuses rather than building children of another model.
    if (magnetic_parent_key(parent) != candidates.parent_key) {
        throw std::invalid_argument("the structure changed since its magnetic groups were found; find them again");
    }
    auto prepared = std::make_shared<PreparedMagneticCandidates>();
    prepared->parent = parent_name;
    prepared->parent_key = candidates.parent_key;
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        for (const auto& link : project.experiments[e]->linked_structures) {
            if (names_structure(project, link->structure_id.value(), parent_name)) {
                prepared->banks.push_back({e, project.experiments[e]->name, bank_inputs(project, e)});
                break;
            }
        }
    }
    // Powder only: a single-crystal link, enabled or not, refuses the whole Add.
    for (const auto& experiment : project.experiments) {
        for (const auto& link : experiment->linked_structures) {
            if (names_structure(project, link->structure_id.value(), parent_name) &&
                experiment->experiment_type.effective_sample_form() != SampleFormEnum::POWDER) {
                throw std::invalid_argument(
                    "the parent is linked to a single-crystal experiment, whose reflections are indexed "
                    "in the parent cell; adding magnetic candidates to it is not supported yet");
            }
        }
    }
    const Structure* parent_found = nullptr;
    for (const auto& s : project.structures) {
        if (s->name.value() == parent_name) parent_found = s.get();
    }
    if (parent_found == nullptr) throw std::invalid_argument("the parent structure is no longer in the project");
    const Structure& parent_structure = *parent_found;
    const crysta::Structure& engine = candidates.engine->parent;
    const crysta::MagneticSubgroupGraph& graph = candidates.engine->graph;
    const std::vector<std::string>& sites = candidates.sites;
    std::set<std::string> names;
    for (const auto& s : project.structures) {
        names.insert(s->name.value());
    }
    // A size or strain model's coefficients belong to the parent's Laue class; a candidate's class differs, so they are
    // not carried (ADR-0129).
    for (const auto& experiment : project.experiments) {
        for (const auto& row : experiment->sample_broadening) {
            if (names_structure(project, row->structure_id.value(), parent_name) &&
                (crysta::microstructure::has_own_model(row->size_model.value()) ||
                 crysta::microstructure::has_own_model(row->strain_model.value()))) {
                throw std::invalid_argument("'" + parent_name + "' has a size or strain model in experiment '" +
                                            experiment->name.value() +
                                            "'; set both models to none before finding its magnetic structure");
            }
        }
    }
    const std::array<long long, 3> m = graph.cell.multipliers;
    const double n = static_cast<double>(graph.cell.parent_cells);
    const crysta::MagneticIrreps& irreps = candidates.engine->irreps;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        check_magnetic_add_stop(stop);
        if (nodes[i] >= graph.classes.size()) {
            throw std::invalid_argument("no such magnetic group");
        }
        const crysta::MagneticSubgroupClass& c = graph.classes[nodes[i]];
        std::string bns = c.number_bns;
        std::replace(bns.begin(), bns.end(), '.', '_');
        std::string name = parent_name;
        name.append("_").append(bns);
        for (int suffix = 2; names.contains(name); ++suffix) {
            name = parent_name;
            name.append("_").append(bns).append("_").append(std::to_string(suffix));
        }
        names.insert(name);
        crysta::OrderChoice choice;
        if (modes) {
            choice = order_choice(irreps.isotropy, nodes[i], graph.selection.members.size() > 1, chosen_order_only,
                                  primary_choices.empty() ? 0 : primary_choices[i], c.name_bns + " " + c.number_bns);
        }
        const std::string text =
            modes ? crysta::magnetic_child_text(engine, graph, nodes[i], sites, start_moments, name, choice, irreps)
                  : crysta::magnetic_child_moments_text(engine, graph, nodes[i], sites, start_moments, name);
        Structure child = structure_from_edi_text(text, name);
        // The first child, the enabled one, takes the parent's free flags where its parameters are the parent's: each
        // site's occupancy and ADPs, and the cell when it is the parent's. The parent's link is disabled and its
        // parameters leave the fit, so without them the child started fixed (owner, 2026-11-27).
        if (i == 0) carry_free_flags(parent_structure, child);
        prepared->add(child, modes && chosen_order_only && choice.admits != "listed");
        for (std::size_t e = 0; e < project.experiments.size(); ++e) {
            const auto& experiment = project.experiments[e];
            for (const auto& link : experiment->linked_structures) {
                if (!names_structure(project, link->structure_id.value(), parent_name)) {
                    continue;
                }
                prepared->links.push_back({e, name, link->scale.value.get() / (n * n), i == 0,
                                           i == 0 && link->scale.free.get()});
            }
            for (const auto& row : experiment->preferred_orientation) {
                if (!names_structure(project, row->structure_id.value(), parent_name)) {
                    continue;
                }
                // The same reciprocal direction in the child's basis: h_child = Dᵀ h_parent, reduced.
                std::array<long long, 3> h{m[0] * row->index_h.get(), m[1] * row->index_k.get(),
                                           m[2] * row->index_l.get()};
                const long long g = std::gcd(std::gcd(std::llabs(h[0]), std::llabs(h[1])), std::llabs(h[2]));
                for (long long& x : h) {
                    x /= g == 0 ? 1 : g;
                }
                for (const long long x : h) {
                    if (std::llabs(x) > 1000) {
                        throw std::invalid_argument(
                            "the texture axis (" + std::to_string(row->index_h.get()) + "," +
                            std::to_string(row->index_k.get()) + "," + std::to_string(row->index_l.get()) +
                            ") becomes (" + std::to_string(h[0]) + "," + std::to_string(h[1]) + "," +
                            std::to_string(h[2]) + ") in the magnetic cell, beyond the 1000 limit");
                    }
                }
                // Each child gets the parent's values, uncertainties and free flags.
                PreparedMagneticCandidates::Texture texture;
                texture.experiment = e;
                texture.structure = name;
                texture.march_r = row->march_r.value.get();
                texture.march_random_fract = row->march_random_fract.value.get();
                texture.march_r_free = row->march_r.free.get();
                texture.march_random_fract_free = row->march_random_fract.free.get();
                texture.axis = {static_cast<int>(h[0]), static_cast<int>(h[1]), static_cast<int>(h[2])};
                texture.march_r_uncertainty = row->march_r.uncertainty.get();
                texture.march_random_fract_uncertainty = row->march_random_fract.uncertainty.get();
                prepared->textures.push_back(std::move(texture));
            }
        }
        check_magnetic_add_stop(stop);
        if (progress) progress(i + 1);
    }
    check_magnetic_candidates(project, *prepared);
    check_magnetic_add_stop(stop);
    return prepared;
}

void check_magnetic_candidates(const Project& project, const PreparedMagneticCandidates& prepared) {
    const std::vector<std::shared_ptr<const Structure>> children = prepared.children();
    const auto powder = [&project](std::size_t index) {
        return project.experiments[index]->experiment_type.effective_sample_form() == SampleFormEnum::POWDER;
    };
    if (std::none_of(project.structures.begin(), project.structures.end(),
                     [&prepared](const auto& held) { return held->name.value() == prepared.parent; })) {
        throw std::invalid_argument("the parent structure '" + prepared.parent + "' is not in the project");
    }
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        for (const auto& link : project.experiments[e]->linked_structures) {
            if (names_structure(project, link->structure_id.value(), prepared.parent) && !powder(e)) {
                throw std::invalid_argument(
                    "the parent is linked to a single-crystal experiment, whose reflections are indexed "
                    "in the parent cell; adding magnetic candidates to it is not supported yet");
            }
        }
    }
    std::set<std::string> names;
    for (const auto& structure : children) {
        const std::string& name = structure->name.value();
        if (name.empty() || !names.insert(name).second) {
            throw std::invalid_argument("the candidates need distinct names; '" + name + "' is empty or repeated");
        }
        for (const auto& held : project.structures) {
            if (held->name.value() == name) {
                throw std::invalid_argument("a structure named '" + name + "' is already in the project");
            }
        }
        check_magnetic_acceptance(*structure);  // every candidate, enabled or not
    }
    // The exact batch the live parent implies, derived from the parent and the candidates' own cells, never from the
    // prepared rows: for each powder experiment linking the parent, one link per candidate at the parent's scale over
    // N², enabled for the first candidate only; for each of the parent's texture rows, one row per candidate with its
    // values and flags and the axis in the candidate's cell. The prepared rows must be exactly these.
    if (children.empty()) {
        throw std::invalid_argument("the batch adds no magnetic structure");
    }
    const Structure& parent = [&]() -> const Structure& {
        for (const auto& held : project.structures) {
            if (held->name.value() == prepared.parent) return *held;
        }
        throw std::invalid_argument("the parent structure '" + prepared.parent + "' is not in the project");
    }();
    // Bound to the sources it was built from: the parent's content, and the same experiments linking it, each by
    // row, name and inputs, so a parent edited or a bank replaced at the same row refuses.
    if (magnetic_parent_key(parent) != prepared.parent_key) {
        throw std::invalid_argument("the structure changed since its magnetic groups were found; find them again");
    }
    std::vector<PreparedMagneticCandidates::Bank> banks;
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        for (const auto& link : project.experiments[e]->linked_structures) {
            if (names_structure(project, link->structure_id.value(), prepared.parent)) {
                banks.push_back({e, project.experiments[e]->name, bank_inputs(project, e)});
                break;
            }
        }
    }
    const auto same_bank = [](const PreparedMagneticCandidates::Bank& a, const PreparedMagneticCandidates::Bank& b) {
        return a.experiment == b.experiment && a.name == b.name && a.inputs == b.inputs;
    };
    if (!std::equal(banks.begin(), banks.end(), prepared.banks.begin(), prepared.banks.end(), same_bank)) {
        throw std::invalid_argument("the experiments linking the structure changed since the batch was built; add again");
    }
    const std::array<double, 6> parent_cell{parent.cell.length_a.value.get(),   parent.cell.length_b.value.get(),
                                            parent.cell.length_c.value.get(),   parent.cell.angle_alpha.value.get(),
                                            parent.cell.angle_beta.value.get(), parent.cell.angle_gamma.value.get()};
    const crysta::Structure engine_parent = to_crysta_structure(parent);
    std::array<long long, 3> m{0, 0, 0};
    for (const auto& structure : children) {
        if (structure->magnetic->operations.empty()) {
            throw std::invalid_argument("'" + structure->name.value() + "' is not a magnetic structure");
        }
        const auto mine = crysta::select_k(engine_parent.space_group.get(),
                                           structure->magnetic->propagation_vectors).multipliers;
        const std::array<double, 6> cell{structure->cell.length_a.value.get(),   structure->cell.length_b.value.get(),
                                         structure->cell.length_c.value.get(),   structure->cell.angle_alpha.value.get(),
                                         structure->cell.angle_beta.value.get(), structure->cell.angle_gamma.value.get()};
        for (std::size_t i = 0; i < 3; ++i) {
            const double ratio = cell[i] / parent_cell[i];
            if (!std::isfinite(ratio) || std::abs(ratio - static_cast<double>(mine[i])) > 1e-9 * ratio ||
                std::abs(cell[3 + i] - parent_cell[3 + i]) > 1e-9 * parent_cell[3 + i]) {
                throw std::invalid_argument("'" + structure->name.value() +
                                            "' is not in the magnetic cell its propagation vectors need");
            }
        }
        if (m != std::array<long long, 3>{0, 0, 0} && mine != m) {
            throw std::invalid_argument("the candidates of one batch share one magnetic cell");
        }
        m = mine;
    }
    const double n = static_cast<double>(m[0] * m[1] * m[2]);
    // The link's free scale goes to the first candidate only, as preparation gives it; each candidate's texture
    // keeps the parent's free flags and uncertainties.
    using LinkKey = std::tuple<std::size_t, std::string, bool, bool>;
    std::multiset<LinkKey> expected_links;
    std::map<LinkKey, double> expected_scale;
    using TextureKey = std::tuple<std::size_t, std::string, double, double, bool, bool, std::array<int, 3>,
                                  std::optional<double>, std::optional<double>>;
    std::multiset<TextureKey> expected_textures;
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        const auto& experiment = project.experiments[e];
        for (const auto& link : experiment->linked_structures) {
            if (!names_structure(project, link->structure_id.value(), prepared.parent)) continue;
            for (std::size_t i = 0; i < children.size(); ++i) {
                const LinkKey key{e, children[i]->name.value(), i == 0, i == 0 && link->scale.free.get()};
                expected_links.insert(key);
                expected_scale[key] = link->scale.value.get() / (n * n);
            }
        }
        for (const auto& row : experiment->preferred_orientation) {
            if (!names_structure(project, row->structure_id.value(), prepared.parent)) continue;
            std::array<long long, 3> h{m[0] * row->index_h.get(), m[1] * row->index_k.get(),
                                       m[2] * row->index_l.get()};
            const long long g = std::gcd(std::gcd(std::llabs(h[0]), std::llabs(h[1])), std::llabs(h[2]));
            for (long long& x : h) x /= g == 0 ? 1 : g;
            for (std::size_t i = 0; i < children.size(); ++i) {
                expected_textures.insert({e, children[i]->name.value(), row->march_r.value.get(),
                                          row->march_random_fract.value.get(), row->march_r.free.get(),
                                          row->march_random_fract.free.get(),
                                          {static_cast<int>(h[0]), static_cast<int>(h[1]), static_cast<int>(h[2])},
                                          row->march_r.uncertainty.get(), row->march_random_fract.uncertainty.get()});
            }
        }
    }
    std::multiset<LinkKey> links;
    for (const auto& link : prepared.links) {
        const LinkKey key{link.experiment, link.structure, link.enabled, link.scale_free};
        const auto scale = expected_scale.find(key);
        if (scale == expected_scale.end() || !(std::abs(link.scale - scale->second) <= 1e-12 * scale->second)) {
            throw std::invalid_argument("the link of '" + link.structure + "' to experiment " +
                                        std::to_string(link.experiment + 1) +
                                        " is not one the parent's links give");
        }
        links.insert(key);
    }
    if (links != expected_links) {
        throw std::invalid_argument("the batch's links are not one per candidate for each experiment linking the "
                                    "parent, the first candidate's enabled");
    }
    std::multiset<TextureKey> textures;
    for (const auto& texture : prepared.textures) {
        textures.insert({texture.experiment, texture.structure, texture.march_r, texture.march_random_fract,
                         texture.march_r_free, texture.march_random_fract_free, texture.axis,
                         texture.march_r_uncertainty, texture.march_random_fract_uncertainty});
    }
    if (textures != expected_textures) {
        throw std::invalid_argument("the batch's texture rows are not the parent's, carried to each candidate's cell");
    }
    for (const auto& [e, name, march_r, random, r_free, random_free, axis, r_su, random_su] : expected_textures) {
        if (axis == std::array<int, 3>{0, 0, 0}) {
            throw std::invalid_argument("the texture axis of '" + name + "' is zero");
        }
        for (const int x : axis) {
            if (std::abs(x) > 1000) {
                throw std::invalid_argument("the texture axis of '" + name + "' is (" + std::to_string(axis[0]) + "," +
                                            std::to_string(axis[1]) + "," + std::to_string(axis[2]) +
                                            "), beyond the 1000 limit");
            }
        }
    }
}

namespace {
// The engine project a calculation would build, and the parent's structure in it. The project as Find k reads it:
// only what participates. A disabled link, its texture row and the relations edi::ActiveView hides are left out, so
// crysta's one-phase k search sees the experiment's enabled phases.
//
// Bound to `phase`, each experiment keeps only that phase's link, enabled or not, and its texture row, and no relation
// (their values are already applied): crysta's bank context reads one link, so a valid bank that also enables other
// phases is searched as the phase's own. The other phases stay in the edi-side veto, which reads the edi project.
// Keeps an experiment's broadening rows and coefficients (ADR-0129) of the structures `keep` names, as the
// texture rows are kept.
template <class Keep>
void keep_broadening(BraggPdExperiment& experiment, const Keep& keep) {
    const auto filter = [&](auto& loop, const auto& id_of) {
        using Ptr = typename std::remove_reference_t<decltype(loop)>::Ptr;
        std::vector<Ptr> rows;
        for (const auto& row : loop)
            if (keep(id_of(*row))) rows.push_back(row);
        loop.assign(std::move(rows));
    };
    filter(experiment.sample_broadening, [](const SampleBroadening& row) { return row.structure_id.value(); });
    filter(experiment.microstructure_shape, [](const MicrostructureShape& row) { return row.structure_id.value(); });
    filter(experiment.size_coefficients, [](const auto& row) { return row.structure_id.value(); });
    filter(experiment.strain_coefficients, [](const auto& row) { return row.structure_id.value(); });
}

Project participating(const Project& project, const std::string& phase = {}) {
    Project out(project);
    if (!phase.empty()) {
        out.aliases.assign(std::vector<ItemVec<ParameterAlias>::Ptr>{});
        out.constraints.assign(std::vector<ItemVec<ParameterConstraint>::Ptr>{});
        for (const auto& experiment : out.experiments) {
            std::vector<ItemVec<LinkedStructure>::Ptr> links;
            for (const auto& link : experiment->linked_structures)
                if (names_structure(project, link->structure_id.value(), phase)) links.push_back(link);
            std::vector<ItemVec<PrefOrient>::Ptr> texture;
            for (const auto& row : experiment->preferred_orientation)
                if (names_structure(project, row->structure_id.value(), phase)) texture.push_back(row);
            experiment->linked_structures.assign(std::move(links));
            experiment->preferred_orientation.assign(std::move(texture));
            keep_broadening(*experiment, [&](const std::string& id) { return names_structure(project, id, phase); });
        }
        return out;
    }
    const ActiveView view(project);
    std::vector<ItemVec<ParameterAlias>::Ptr> aliases;
    for (const auto& alias : out.aliases)
        if (view.shown(*alias)) aliases.push_back(alias);
    std::vector<ItemVec<ParameterConstraint>::Ptr> constraints;
    for (const auto& constraint : out.constraints)
        if (view.shown(*constraint)) constraints.push_back(constraint);
    out.aliases.assign(std::move(aliases));
    out.constraints.assign(std::move(constraints));
    for (const auto& experiment : out.experiments) {
        std::vector<ItemVec<LinkedStructure>::Ptr> links;
        for (const auto& link : experiment->linked_structures)
            if (link->enabled.get()) links.push_back(link);
        std::vector<ItemVec<PrefOrient>::Ptr> texture;
        for (const auto& row : experiment->preferred_orientation) {
            const bool read = std::any_of(links.begin(), links.end(), [&](const auto& link) {
                return link->structure_id.value() == row->structure_id.value();
            });
            if (read || row->structure_id.value().empty()) texture.push_back(row);
        }
        experiment->linked_structures.assign(std::move(links));
        experiment->preferred_orientation.assign(std::move(texture));
        const auto& kept = experiment->linked_structures;
        keep_broadening(*experiment, [&](const std::string& id) {
            return std::any_of(kept.begin(), kept.end(), [&](const auto& link) {
                return link->structure_id.value() == id;
            });
        });
    }
    return out;
}

struct KEngine {
    explicit KEngine(const Project& project, const std::string& phase = {})
        : active(participating(project, phase)),
          banks(calculation_banks(active.experiments)),
          engine(to_crysta_structures(active), experiment_list(banks)) {
        fill_crysta_relations(active, engine);
    }
    Project active;  // first: the banks read it
    BuiltExperiments banks;
    crysta::Project engine;
};

const crysta::Structure& engine_structure(const crysta::Project& engine, const std::string& name) {
    for (const crysta::Structure& s : engine.structures) {
        if (s.name.value() == name) return s;
    }
    throw std::invalid_argument("the project has no structure '" + name + "'");
}

void require_experiment(const Project& project, std::size_t experiment, std::size_t parent) {
    if (experiment >= project.experiments.size()) throw std::invalid_argument("the project has no such experiment");
    if (parent >= project.structures.size()) throw std::invalid_argument("the project has no such structure");
}
}  // namespace

void prepare_magnetic_bank(Project& model, std::size_t experiment, bool require_residual) {
    if (experiment >= model.experiments.size()) {
        throw std::invalid_argument("the project has no such experiment");
    }
    const auto bank = model.experiments[experiment];
    if (!bank->data || bank->data->intensity_meas.get().empty()) {
        throw std::invalid_argument("the experiment has no measured pattern");
    }
    if (!model.constraints.empty() || !model.experiment_sets.empty()) {
        complete_relations(model);
    }
    std::vector<ItemVec<Structure>::Ptr> phases;
    for (const auto& structure : model.structures) {
        if (std::ranges::any_of(bank->linked_structures, [&](const auto& link) {
                return names_structure(model, link->structure_id.value(), structure->name.value());
            })) {
            phases.push_back(structure);
        }
    }
    model.experiments.assign({bank});
    model.structures.assign(std::move(phases));
    model.constraints.clear();
    model.aliases.clear();
    model.experiment_set_members.clear();
    model.experiment_sets.clear();
    model.experiment_datasets.clear();
    if (require_residual) {
        model.calculate();
    } else {
        model.refresh_calculated_pattern();
    }
}

std::uint64_t magnetic_fit_inputs_hash(const Project& project, std::size_t experiment) {
    if (experiment >= project.experiments.size()) throw std::invalid_argument("the project has no such experiment");
    const KEngine k(project);
    return crysta::fit_inputs_hash(k.engine, k.engine.experiments.at(experiment));
}

std::vector<MagneticPeak> magnetic_unexplained_peaks(const Project& project, std::size_t experiment,
                                                     std::size_t parent) {
    require_experiment(project, experiment, parent);
    const BraggPdExperiment& source = *project.experiments[experiment];
    if (!source.data.has_value() || source.data->intensity_calc.empty()) {
        throw std::invalid_argument("the experiment has no calculated curve; fit it and keep the fit first");
    }
    const PdDataBase& data = *source.data;
    const std::vector<double>& x = data.axis();
    const std::vector<double>& observed = data.intensity_meas.get();
    const std::vector<double>& sigma = data.intensity_meas_su.get();
    const std::vector<double>& calculated = data.intensity_calc.values();
    std::vector<bool> included(x.size(), true);
    const std::vector<std::string>& status = data.calc_status.values();
    for (std::size_t i = 0; i < included.size() && i < status.size(); ++i) included[i] = status[i] == "incl";
    const KEngine k(project, project.structures[parent]->name.value());  // bound to the phase
    const crysta::Structure& structure = engine_structure(k.engine, project.structures[parent]->name.value());
    std::vector<MagneticPeak> out;
    for (const crysta::UnexplainedPeak& p : crysta::unexplained_peaks(structure, k.engine.experiments.at(experiment), x,
                                                                      observed, calculated, sigma, included)) {
        out.push_back({p.x, p.d, p.tolerance, p.significance, p.half_width, false, true});
    }
    return out;
}

std::vector<std::string> magnetic_candidates_without_intensity(const Project& project,
                                                               const PreparedMagneticCandidates& prepared,
                                                               const crysta::SearchStop& stop) {
    check_magnetic_add_stop(stop);
    const std::vector<std::shared_ptr<const Structure>> children = prepared.children();
    std::vector<std::size_t> experiments;
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        const auto& experiment = project.experiments[e];
        if (experiment->experiment_type.effective_sample_form() != SampleFormEnum::POWDER) continue;
        if (!experiment->data.has_value() || experiment->data->axis().empty()) continue;
        for (const auto& link : experiment->linked_structures) {
            if (names_structure(project, link->structure_id.value(), prepared.parent)) {
                experiments.push_back(e);
                break;
            }
        }
    }
    std::vector<std::string> out;
    if (experiments.empty()) return out;
    // Each candidate is read in the bank Add makes for it: every row naming the parent there names the candidate. Its
    // texture weighs reflections and removes none, so it is left out, as are the rows Add does not carry.
    Project bound = participating(project, prepared.parent);
    for (const auto& experiment : bound.experiments) {
        experiment->preferred_orientation.assign(std::vector<ItemVec<PrefOrient>::Ptr>{});
        experiment->extracted_intensities.assign(std::vector<ItemVec<ExtractedIntensity>::Ptr>{});
        experiment->special_reflections.assign(std::vector<ItemVec<SpecialReflection>::Ptr>{});
    }
    for (const auto& candidate : children) {
        check_magnetic_add_stop(stop);
        const std::string name = candidate->name.value();
        bound.structures.assign({std::make_shared<Structure>(*candidate)});
        for (const auto& experiment : bound.experiments) {
            for (const auto& link : experiment->linked_structures) link->structure_id = name;
            for (const auto& row : experiment->sample_broadening) row->structure_id = name;
        }
        const KEngine k(bound, name);
        const crysta::Structure& engine = engine_structure(k.engine, name);
        bool none = true;
        for (const std::size_t e : experiments) {
            const auto& data = project.experiments[e]->data;
            if (!data.has_value()) continue;  // filtered above; keeps the access checked for clang-tidy
            none = none && crysta::lacks_magnetic_intensity(engine, k.engine.experiments.at(e), data->axis());
        }
        if (none) out.push_back(candidate->name.value());
    }
    return out;
}

namespace {
// A child row's parent site: the same id, else the id before its `_<n>` orbit suffix (magnetic_child_text).
const AtomSite* parent_site_of(const Structure& parent, const std::string& id) {
    for (const auto& site : parent.atom_sites) {
        if (site->id.value() == id) return site.get();
    }
    const std::size_t cut = id.rfind('_');
    if (cut == std::string::npos) return nullptr;
    for (const auto& site : parent.atom_sites) {
        if (site->id.value() == id.substr(0, cut)) return site.get();
    }
    return nullptr;
}
const AtomSiteAniso* parent_aniso_of(const Structure& parent, const std::string& site) {
    for (const auto& row : parent.atom_site_aniso) {
        if (row->id.value() == site) return row.get();
    }
    return nullptr;
}
}  // namespace

void carry_free_flags(const Structure& parent, Structure& child) {
    for (auto& site : child.atom_sites) {
        const AtomSite* from = parent_site_of(parent, site->id.value());
        if (from == nullptr) continue;
        site->occupancy.free = from->occupancy.free.get();
        site->adp_iso.free = from->adp_iso.free.get();
        const AtomSiteAniso* tensor = parent_aniso_of(parent, from->id.value());
        if (tensor == nullptr) continue;
        for (auto& row : child.atom_site_aniso) {
            if (row->id.value() != site->id.value()) continue;
            row->adp_11.free = tensor->adp_11.free.get();
            row->adp_22.free = tensor->adp_22.free.get();
            row->adp_33.free = tensor->adp_33.free.get();
            row->adp_12.free = tensor->adp_12.free.get();
            row->adp_13.free = tensor->adp_13.free.get();
            row->adp_23.free = tensor->adp_23.free.get();
        }
    }
    const Cell& a = parent.cell;
    Cell& b = child.cell;
    const auto same = [](const Parameter& x, const Parameter& y) { return std::abs(x.value.get() - y.value.get()) <= 1e-9; };
    if (same(a.length_a, b.length_a) && same(a.length_b, b.length_b) && same(a.length_c, b.length_c) &&
        same(a.angle_alpha, b.angle_alpha) && same(a.angle_beta, b.angle_beta) && same(a.angle_gamma, b.angle_gamma)) {
        b.length_a.free = a.length_a.free.get();
        b.length_b.free = a.length_b.free.get();
        b.length_c.free = a.length_c.free.get();
        b.angle_alpha.free = a.angle_alpha.free.get();
        b.angle_beta.free = a.angle_beta.free.get();
        b.angle_gamma.free = a.angle_gamma.free.get();
    }
}

std::vector<MagneticPeak> magnetic_mark_candidates(const Project& project, std::size_t experiment, std::size_t parent) {
    require_experiment(project, experiment, parent);
    const BraggPdExperiment& source = *project.experiments[experiment];
    if (!source.data.has_value() || source.data->intensity_meas.get().empty()) {
        throw std::invalid_argument("the experiment has no measured pattern");
    }
    const PdDataBase& data = *source.data;
    const std::vector<double>& x = data.axis();
    // The mask is the experiment's excluded regions on its axis, whether or not anything has been calculated.
    std::vector<bool> included(x.size(), true);
    for (const auto& region : source.excluded_regions) {
        if (!region->axis.value().empty()) continue;
        const double lo = std::min(region->first.get(), region->second.get());
        const double hi = std::max(region->first.get(), region->second.get());
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (x[i] >= lo && x[i] <= hi) included[i] = false;
        }
    }
    const KEngine k(project, project.structures[parent]->name.value());  // bound to the phase
    const std::string parent_name = project.structures[parent]->name.value();
    const crysta::Structure& structure = engine_structure(k.engine, parent_name);
    // Every other phase the experiment links and enables: a peak at its allowed lines is not pre-marked.
    std::vector<const crysta::Structure*> others;
    for (const auto& link : source.linked_structures) {
        // A lone link with no id is the parent's own.
        if (!link->enabled.get() || link->structure_id.value() == parent_name ||
            (link->structure_id.value().empty() && project.structures.size() == 1))
            continue;
        others.push_back(&engine_structure(k.engine, link->structure_id.value()));
    }
    // A peak on an allowed reflection is suggested only where a calculated curve leaves it unexplained: the residual
    // of the calculation the experiment holds, at the same inputs. Without one, only forbidden-line peaks are
    // offered; any observed peak can still be marked by hand.
    std::vector<crysta::UnexplainedPeak> residual;
    if (source.computed_current() && data.intensity_calc.values().size() == x.size()) {
        try {
            residual = crysta::unexplained_peaks(structure, k.engine.experiments.at(experiment), x,
                                                 data.intensity_meas.get(), data.intensity_calc.values(),
                                                 data.intensity_meas_su.get(), included);
        } catch (const std::invalid_argument&) {
            residual.clear();  // a curve that cannot be read offers no suggestion
        }
    }
    // Every other enabled phase's allowed lines over the measured range: a suggestion there is listed but never
    // pre-marked, whether the detector or the residual found it.
    std::vector<double> other_lines;
    {
        // The detectors' own points (reviews 30 and 31): the included samples with a finite position and intensity and
        // a positive uncertainty. Each other phase's lines are the ones the calculation paints on them, where it paints them.
        const std::vector<double>& sigma = data.intensity_meas_su.get();
        std::vector<double> points;
        for (std::size_t i = 0; i < x.size(); ++i)
            if (included[i] && std::isfinite(x[i]) && i < sigma.size() && sigma[i] > 0.0 &&
                i < data.intensity_meas.get().size() && std::isfinite(data.intensity_meas.get()[i]))
                points.push_back(x[i]);
        if (!points.empty())
            for (const crysta::Structure* phase : others) {
                const std::vector<double> lines =
                    crysta::allowed_d_spacings(*phase, k.engine.experiments.at(experiment), points);
                other_lines.insert(other_lines.end(), lines.begin(), lines.end());
            }
    }
    const auto on_other_line = [&other_lines](double d, double tolerance) {
        return std::any_of(other_lines.begin(), other_lines.end(),
                           [&](double line) { return std::abs(line - d) <= tolerance; });
    };
    std::vector<MagneticPeak> out;
    for (const crysta::UnexplainedPeak& p : crysta::forbidden_peaks(structure, k.engine.experiments.at(experiment), x,
                                                                    data.intensity_meas.get(),
                                                                    data.intensity_meas_su.get(), included, others)) {
        const bool unexplained =
            std::any_of(residual.begin(), residual.end(), [&p](const crysta::UnexplainedPeak& r) {
                return std::abs(r.d - p.d) <= std::max(r.tolerance, p.tolerance);
            });
        out.push_back({p.x, p.d, p.tolerance, p.significance, p.half_width, p.on_allowed_reflection,
                       (!p.on_allowed_reflection || unexplained) && !on_other_line(p.d, p.tolerance), true});
    }
    // An excess the difference curve shows clearly above its own noise, with the instrument's width, that is not an
    // observed maximum above already: a suggestion of its own.
    for (const crysta::UnexplainedPeak& r : residual) {
        const bool listed = std::any_of(out.begin(), out.end(), [&r](const MagneticPeak& p) {
            return std::abs(r.d - p.d) <= std::max(r.tolerance, p.tolerance);
        });
        if (!listed) {
            out.push_back({r.x, r.d, r.tolerance, r.significance, r.half_width, r.on_allowed_reflection,
                           !on_other_line(r.d, r.tolerance)});
        }
    }
    std::sort(out.begin(), out.end(), [](const MagneticPeak& a, const MagneticPeak& b) { return a.x < b.x; });
    return out;
}

MagneticPeak magnetic_peak_at(const Project& project, std::size_t experiment, std::size_t parent, double x) {
    require_experiment(project, experiment, parent);
    const KEngine k(project, project.structures[parent]->name.value());  // bound to the phase
    const crysta::Structure& structure = engine_structure(k.engine, project.structures[parent]->name.value());
    const crysta::UnexplainedPeak p = crysta::peak_at(structure, k.engine.experiments.at(experiment), x);
    return {p.x, p.d, p.tolerance, 0.0, p.half_width, false, false};
}

MagneticPeak magnetic_peak_near(const Project& project, std::size_t experiment, std::size_t parent, double x) {
    const MagneticPeak exact = magnetic_peak_at(project, experiment, parent, x);
    const BraggPdExperiment& source = *project.experiments[experiment];
    if (!source.data.has_value()) return exact;
    const std::vector<double>& axis = source.data->axis();
    const std::vector<double>& y = source.data->intensity_meas.get();
    if (axis.size() != y.size() || axis.size() < 3) return exact;
    const auto excluded = [&source](double at) {
        for (const auto& region : source.excluded_regions) {
            if (!region->axis.value().empty()) continue;
            if (at >= std::min(region->first.get(), region->second.get()) &&
                at <= std::max(region->first.get(), region->second.get()))
                return true;
        }
        return false;
    };
    // The nearest measured maximum whose own half width holds the click (reviews 30 and 31): maxima are taken
    // outward from the click, nearest first, with no cap, since the width varies along the pattern (a TOF width
    // can grow as d²). The first that holds the click is the nearest such one.
    const KEngine k(project, project.structures[parent]->name.value());  // bound to the phase
    const crysta::Structure& structure = engine_structure(k.engine, project.structures[parent]->name.value());
    const auto& engine_experiment = k.engine.experiments.at(experiment);
    const auto maximum = [&](std::size_t i) {
        return i > 0 && i + 1 < axis.size() && !excluded(axis[i]) && !excluded(axis[i - 1]) && !excluded(axis[i + 1]) &&
               std::isfinite(y[i]) && std::isfinite(y[i - 1]) && std::isfinite(y[i + 1]) &&
               // above the sample before and not below the one after: a flat run gives none, a plateau counts once
               y[i] > y[i - 1] && y[i] >= y[i + 1];
    };
    std::vector<std::size_t> order(axis.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return std::abs(axis[a] - x) < std::abs(axis[b] - x);
    });
    for (const std::size_t i : order) {
        if (!maximum(i)) continue;
        crysta::UnexplainedPeak here;
        try {
            here = crysta::peak_at(structure, engine_experiment, axis[i]);
        } catch (const std::invalid_argument&) {
            continue;  // outside the calibration's range
        }
        if (std::abs(axis[i] - x) > std::max(here.half_width, 1e-9)) continue;
        return {here.x, here.d, here.tolerance, 0.0, here.half_width, false, false, true};
    }
    return exact;
}

std::vector<MagneticKRow> magnetic_k_search(
    const Project& project, std::size_t experiment, std::size_t parent,
    const std::vector<MagneticPeak>& peaks, bool multi, crysta::SearchStop stop,
    const std::function<void(MagneticKProgress)>& progress, std::size_t multi_display_limit) {
    crysta::PropagationSearchControl control{
        .stop = std::move(stop),
        .progress =
            [&progress](const crysta::PropagationSearchProgress& update) {
                if (progress) progress({update.considered, update.members, update.sets});
            },
        .record_traversal = false,
    };
    require_experiment(project, experiment, parent);
    const KEngine k(project, project.structures[parent]->name.value());  // bound to the phase
    const crysta::Structure& structure =
        engine_structure(k.engine, project.structures[parent]->name.value());
    std::vector<crysta::UnexplainedPeak> in;
    in.reserve(peaks.size());
    for (const MagneticPeak& p : peaks)
        in.push_back(
            {p.x, p.d, p.tolerance, p.significance, p.half_width, p.on_allowed_reflection});
    std::vector<MagneticKRow> out;
    for (const crysta::PropagationVectorRow& r : crysta::search_propagation_vectors(
             structure, k.engine.experiments.at(experiment), in, control)) {
        MagneticKRow row;
        row.k = r.k_text;
        row.label = r.label;
        row.stage = r.stage;
        row.explained = r.explained;
        row.worst_misfit = r.worst_misfit;
        row.equally_good = r.equally_good;
        using V = crysta::PropagationVectorRow::Verdict;
        row.verdict = r.verdict == V::Buildable        ? "buildable"
                      : r.verdict == V::OverLimit      ? "over the limit"
                      : r.verdict == V::Incommensurate ? "incommensurate"
                                                       : "underdetermined";
        row.parent_cells = r.parent_cells;
        row.undetermined = r.undetermined;
        row.estimate = r.estimate;
        row.roles = r.roles;
        out.push_back(std::move(row));
    }
    if (!multi) return out;
    const std::size_t full_singles = static_cast<std::size_t>(std::count_if(
        out.begin(), out.end(), [&](const MagneticKRow& row) {
            return row.verdict == "buildable" && row.explained == peaks.size();
        }));
    // The candidates are the arms of every buildable row's star; crysta walks their sets across
    // stars and scores each by the peaks its allowed sectors index, each peak once.
    const crysta::SpaceGroup group = crysta::symmetry_group(structure);
    std::vector<std::string> candidates;
    for (const MagneticKRow& single : out) {
        if (single.verdict != "buildable") continue;
        try {
            for (const std::string& arm : crysta::star_of(group, single.k))
                candidates.push_back(arm);
        } catch (const std::invalid_argument&) {
            candidates.push_back(single.k);
        }
    }
    control.minimum_ranked_members = 2;
    if (multi_display_limit > full_singles) {
        control.ranked_limit = multi_display_limit - full_singles;
    }
    std::vector<MagneticKRow> sets;
    const bool need_sets = !candidates.empty() &&
                           (multi_display_limit == 0 || full_singles < multi_display_limit);
    const auto ranked = need_sets ? crysta::search_propagation_sets(structure, candidates, in, control).rows
                                  : std::vector<crysta::PropagationSetRow>{};
    for (const crysta::PropagationSetRow& r : ranked) {
        MagneticKRow set;
        set.k = r.members.front();
        set.members = r.members;
        set.explained = r.explained;
        set.parent_cells = r.parent_cells;
        set.equally_good = r.equally_good;
        set.verdict = "buildable";
        sets.push_back(std::move(set));
    }
    const auto key = [](const MagneticKRow& r) {
        return std::tuple(-static_cast<long long>(r.explained), r.members.size(),
                          r.members.empty() ? 0LL : r.parent_cells);
    };
    out.insert(out.end(), sets.begin(), sets.end());
    // A single k keeps the search's own order among its equals.
    std::stable_sort(out.begin(), out.end(), [&key](const MagneticKRow& a, const MagneticKRow& b) {
        return key(a) < key(b);
    });
    return out;
}

}  // namespace edi
