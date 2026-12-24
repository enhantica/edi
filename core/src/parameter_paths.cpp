// SPDX-License-Identifier: BSD-3-Clause
#include "parameter_paths.hpp"

#include <algorithm>
#include <locale>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "identity_bridge.hpp"
#include "edi/categories.hpp"
#include "edi/model.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/symmetry.hpp"

// Lifted verbatim out of adapter.cpp; see the header for what this file is.

namespace edi::detail {

// The 14 profile coefficients in the engine's peak[] slot order (crysta experiment_builder.cpp:31-80:
// Gaussian [0..8], Lorentzian [9..13]) — the same order to_crysta_experiment feeds the builder, so
// build_index and the conversion cannot drift. V1 proves it rather than trusting this comment.
const std::array<std::pair<const char*, PeakSlotField>, 10> kPeakSlots{{
    {"instrument_profile.rise_alpha_0", +[](ExperimentBase& e) -> Parameter& { return e.peak.rise_alpha_0; }},
    {"instrument_profile.rise_alpha_1", +[](ExperimentBase& e) -> Parameter& { return e.peak.rise_alpha_1; }},
    {"instrument_profile.decay_beta_0", +[](ExperimentBase& e) -> Parameter& { return e.peak.decay_beta_0; }},
    {"instrument_profile.decay_beta_1", +[](ExperimentBase& e) -> Parameter& { return e.peak.decay_beta_1; }},
    {"instrument_profile.broad_gauss_sigma_0",
     +[](ExperimentBase& e) -> Parameter& { return e.peak.broad_gauss_sigma_0; }},
    {"instrument_profile.broad_gauss_sigma_1",
     +[](ExperimentBase& e) -> Parameter& { return e.peak.broad_gauss_sigma_1; }},
    {"instrument_profile.broad_gauss_sigma_2",
     +[](ExperimentBase& e) -> Parameter& { return e.peak.broad_gauss_sigma_2; }},
    {"instrument_profile.broad_lorentz_gamma_0",
     +[](ExperimentBase& e) -> Parameter& { return e.peak.broad_lorentz_gamma_0; }},
    {"instrument_profile.broad_lorentz_gamma_1",
     +[](ExperimentBase& e) -> Parameter& { return e.peak.broad_lorentz_gamma_1; }},
    {"instrument_profile.broad_lorentz_gamma_2",
     +[](ExperimentBase& e) -> Parameter& { return e.peak.broad_lorentz_gamma_2; }},
}};

// The six cell identity paths in dictionary order — shared by V1's completion-aware expectations
// and the cached surface's cell-write dispatch, so the two cannot disagree on the path grammar.
const std::array<const char*, 6> kCellPathNames{"length_a",    "length_b",   "length_c",
                                                "angle_alpha", "angle_beta", "angle_gamma"};

std::optional<std::size_t> cell_path_slot(const std::string& path) {
    static const std::string kPrefix = "structure.cell.";
    if (path.compare(0, kPrefix.size(), kPrefix) != 0) return std::nullopt;
    for (std::size_t i = 0; i < kCellPathNames.size(); ++i) {
        if (path.compare(kPrefix.size(), std::string::npos, kCellPathNames[i]) == 0) return i;
    }
    return std::nullopt;
}

// Resolve the INSTRUMENT half of the label grammar — the per-experiment quantities crysta emits
// unprefixed for a single-bank fit and `<bank>.`-prefixed for a joint one. `path_prefix` is the
// edi-owned path root the caller wants (`experiment.` for the single-bank seam,
// `experiments[<bank>].` for a joint one), so both entry points share ONE label table and cannot
// drift apart. Returns nullopt if `label` is not an instrument label at all (the caller then tries
// the structural half) or names a field this experiment does not carry.
// ADR-0129: a broadening label of the structure `key` names (`microstructure.<item>`,
// `microstructure_shape.<item>`, `microstructure_size_coefficient.<label>`, …); its path is the
// structure's row of that category, `microstructure[<structure>].<item>` and so on.
std::optional<ResolvedParameter> resolve_broadening_label(ExperimentBase& experiment, const std::string& key,
                                                          const std::string& rest, const std::string& root) {
    namespace names = edi::microstructure;
    const std::size_t dot = rest.find('.');
    if (dot == std::string::npos) return std::nullopt;
    const std::string category = rest.substr(0, dot);
    const std::string name = rest.substr(dot + 1);
    const auto path = [&](const std::string& structure) { return root + category + "[" + structure + "]." + name; };
    const auto row_field = [&](auto& rows) -> std::optional<ResolvedParameter> {
        for (const auto& row : rows) {
            if (datablock_key(row->structure_id, "structure") != key) continue;
            for (Parameter* parameter : row->parameters()) {
                if (parameter->spec != nullptr && parameter->spec->name == name) {
                    return ResolvedParameter{parameter, path(row->structure_id.value())};
                }
            }
        }
        return std::nullopt;
    };
    const auto coefficient = [&](auto& rows) -> std::optional<ResolvedParameter> {
        for (const auto& row : rows) {
            if (datablock_key(row->structure_id.value(), "structure") == key && row->label.value() == name) {
                return ResolvedParameter{&row->value, path(row->structure_id.value())};
            }
        }
        return std::nullopt;
    };
    if (category == names::kCategory) return row_field(experiment.sample_broadening);
    if (category == names::kShapeCategory) return row_field(experiment.microstructure_shape);
    if (category == names::kSizeCoefficientCategory) return coefficient(experiment.size_coefficients);
    if (category == names::kStrainCoefficientCategory) return coefficient(experiment.strain_coefficients);
    return std::nullopt;
}

// Whether `label` is a broadening label: its first part names one of the microstructure categories.
bool is_broadening_label(const std::string& label) {
    namespace names = edi::microstructure;
    const std::string category = label.substr(0, label.find('.'));
    return label.find('.') != std::string::npos &&
           (category == names::kCategory || category == names::kShapeCategory ||
            category == names::kSizeCoefficientCategory || category == names::kStrainCoefficientCategory);
}

std::optional<ResolvedParameter> resolve_instrument_label(ExperimentBase& experiment,
                                                          const std::string& label,
                                                          const std::string& path_prefix) {
    if (label.rfind("background[", 0) == 0 && !label.empty() && label.back() == ']') {
        const std::size_t index = static_cast<std::size_t>(
            std::stoul(label.substr(11, label.size() - 12)));  // "background[<i>]"
        // The label names a row of the declared model's table by position; its path names the row by its id, as
        // every loop row is named (the owner, 2026-10-11).
        if (experiment.background_type != "line-segment") {
            if (index >= experiment.background_terms.size()) return std::nullopt;
            PolynomialTerm& term = *experiment.background_terms[index];
            return ResolvedParameter{&term.coef, path_prefix + "background[" + term.id.value() + "].coef"};
        }
        if (index >= experiment.background.size()) return std::nullopt;
        LineSegment& point = *experiment.background[index];
        return ResolvedParameter{&point.intensity, path_prefix + "background[" + point.id.value() + "].intensity"};
    }
    // A Pawley intensity names its row of the bank's extracted intensities by position; its path
    // names the row by its structure and its reflection.
    if (label.rfind("extracted_intensity[", 0) == 0 && label.back() == ']') {
        const std::size_t index = static_cast<std::size_t>(std::stoul(label.substr(20, label.size() - 21)));
        if (index >= experiment.extracted_intensities.size()) return std::nullopt;
        ExtractedIntensity& row = *experiment.extracted_intensities[index];
        return ResolvedParameter{&row.f_squared, extracted_intensity_path(row, path_prefix)};
    }
    // An unprefixed scale or texture label names the bank's one link and its one row; a bank of
    // several phases is addressed through `<structure>.scale` / `<structure>.march_*` only, so a
    // bare label never lands on the first phase.
    if (label == "scale") {
        if (experiment.linked_structures.size() != 1) return std::nullopt;
        LinkedStructure& link = experiment.linked_structure();
        return ResolvedParameter{&link.scale,
                                 path_prefix + "linked_structures[" + link.structure_id.value() + "].scale"};
    }
    // A special reflection's term, by the row's id.
    if (label.rfind("special_reflection[", 0) == 0) {
        for (const auto& row : experiment.special_reflections) {
            const std::string stem = "special_reflection[" + row->id.value() + "].";
            if (label.rfind(stem, 0) != 0) continue;
            const std::string term = label.substr(stem.size());
            Parameter* slot = term == "broad_gauss_sigma_0"     ? &row->broad_gauss_sigma_0
                              : term == "broad_lorentz_gamma_0" ? &row->broad_lorentz_gamma_0
                              : term == "calib_d_to_tof_offset" ? &row->calib_d_to_tof_offset
                                                                : nullptr;
            if (slot == nullptr) return std::nullopt;
            std::string path = path_prefix;
            path.append("special_reflections[").append(row->id.value()).append("].").append(term);
            return ResolvedParameter{slot, std::move(path)};
        }
        return std::nullopt;
    }
    // The bank's one link's Sabine extinction, when it declares one.
    if (label == "extinction") {
        if (experiment.linked_structures.size() != 1 || !experiment.linked_structure().has_extinction()) {
            return std::nullopt;
        }
        LinkedStructure& link = experiment.linked_structure();
        return ResolvedParameter{&link.extinction,
                                 path_prefix + "linked_structures[" + link.structure_id.value() + "].extinction"};
    }
    if (label == "march_r" || label == "march_random_fract") {
        if (experiment.preferred_orientation.size() != 1 || experiment.linked_structures.size() != 1) {
            return std::nullopt;
        }
        PrefOrient& row = *experiment.preferred_orientation[0];
        return ResolvedParameter{label == "march_r" ? &row.march_r : &row.march_random_fract,
                                 path_prefix + "preferred_orientation[" + row.structure_id.value() + "]." + label};
    }
    // A single-phase bank's broadening labels name its one link's row.
    if (is_broadening_label(label)) {
        if (experiment.linked_structures.size() != 1) return std::nullopt;
        return resolve_broadening_label(
            experiment, datablock_key(experiment.linked_structure().structure_id, "structure"), label, path_prefix);
    }
    // ONE flat label table: the seam rename made the TOF and CW label sets disjoint (crysta's CW 2θ
    // zero-shift is now "calib_twotheta_offset", its TOF calibration zero "calib_d_to_tof_offset"),
    // so the kind dispatch died with the collision that forced it. Every label leaf equals the edi
    // field leaf. Presence-tracked CW fields keep the fail-closed rule: a label whose field the
    // model never carried stays unresolvable — the abscor1 precedent — never a write to a value the
    // model never had.
    using RequiredField = Parameter& (*)(ExperimentBase&);
    static const std::map<std::string, std::pair<RequiredField, const char*>> kRequired{
        {"calib_d_to_tof_offset",
         {+[](ExperimentBase& e) -> Parameter& { return e.instrument.calib_d_to_tof_offset; },
          "instrument.calib_d_to_tof_offset"}},
        {"calib_d_to_tof_linear",
         {+[](ExperimentBase& e) -> Parameter& { return e.instrument.calib_d_to_tof_linear; },
          "instrument.calib_d_to_tof_linear"}},
        {"calib_d_to_tof_quadratic",
         {+[](ExperimentBase& e) -> Parameter& { return e.instrument.calib_d_to_tof_quadratic; },
          "instrument.calib_d_to_tof_quadratic"}},
        {"calib_d_to_tof_reciprocal",
         {+[](ExperimentBase& e) -> Parameter& { return e.instrument.calib_d_to_tof_reciprocal; },
          "instrument.calib_d_to_tof_reciprocal"}},
        {"rise_alpha_0",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.rise_alpha_0; }, "instrument_profile.rise_alpha_0"}},
        {"rise_alpha_1",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.rise_alpha_1; }, "instrument_profile.rise_alpha_1"}},
        {"decay_beta_0",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.decay_beta_0; }, "instrument_profile.decay_beta_0"}},
        {"decay_beta_1",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.decay_beta_1; }, "instrument_profile.decay_beta_1"}},
        {"broad_gauss_sigma_0",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.broad_gauss_sigma_0; },
          "instrument_profile.broad_gauss_sigma_0"}},
        {"broad_gauss_sigma_1",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.broad_gauss_sigma_1; },
          "instrument_profile.broad_gauss_sigma_1"}},
        {"broad_gauss_sigma_2",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.broad_gauss_sigma_2; },
          "instrument_profile.broad_gauss_sigma_2"}},
        {"broad_lorentz_gamma_0",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.broad_lorentz_gamma_0; },
          "instrument_profile.broad_lorentz_gamma_0"}},
        {"broad_lorentz_gamma_1",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.broad_lorentz_gamma_1; },
          "instrument_profile.broad_lorentz_gamma_1"}},
        {"broad_lorentz_gamma_2",
         {+[](ExperimentBase& e) -> Parameter& { return e.peak.broad_lorentz_gamma_2; },
          "instrument_profile.broad_lorentz_gamma_2"}},
    };
    if (const auto it = kRequired.find(label); it != kRequired.end()) {
        return ResolvedParameter{&it->second.first(experiment), path_prefix + it->second.second};
    }
    using OptionalField = OptionalParameter& (*)(ExperimentBase&);
    static const std::map<std::string, std::pair<OptionalField, const char*>> kPresenceTracked{
        {"calib_twotheta_offset",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.instrument.calib_twotheta_offset; },
          "instrument.calib_twotheta_offset"}},
        {"setup_wavelength",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.instrument.setup_wavelength; },
          "instrument.setup_wavelength"}},
        // The CW line shifts, crysta's instrument[2]/[3].
        {"calib_sample_displacement",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.instrument.calib_sample_displacement; },
          "instrument.calib_sample_displacement"}},
        {"calib_sample_transparency",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.instrument.calib_sample_transparency; },
          "instrument.calib_sample_transparency"}},
        // The X-ray monochromator polarization, crysta's instrument[4]/[5].
        {"setup_polarization_coefficient",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.instrument.setup_polarization_coefficient; },
          "instrument.setup_polarization_coefficient"}},
        {"setup_monochromator_twotheta",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.instrument.setup_monochromator_twotheta; },
          "instrument.setup_monochromator_twotheta"}},
        // The X-ray K-alpha doublet, crysta's instrument[6]/[7].
        {"setup_wavelength_2",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.instrument.setup_wavelength_2; },
          "instrument.setup_wavelength_2"}},
        {"setup_wavelength_2_to_1_ratio",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.instrument.setup_wavelength_2_to_1_ratio; },
          "instrument.setup_wavelength_2_to_1_ratio"}},
        {"broad_gauss_u",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.broad_gauss_u; },
          "instrument_profile.broad_gauss_u"}},
        {"broad_gauss_v",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.broad_gauss_v; },
          "instrument_profile.broad_gauss_v"}},
        {"broad_gauss_w",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.broad_gauss_w; },
          "instrument_profile.broad_gauss_w"}},
        {"broad_lorentz_x",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.broad_lorentz_x; },
          "instrument_profile.broad_lorentz_x"}},
        {"broad_lorentz_y",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.broad_lorentz_y; },
          "instrument_profile.broad_lorentz_y"}},
        {"broad_lorentz_z",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.broad_lorentz_z; },
          "instrument_profile.broad_lorentz_z"}},
        // The pseudo-Voigt mixing, present only on the profiles that carry it.
        {"mixing_eta_0",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.mixing_eta_0; },
          "peak_profile.mixing_eta_0"}},
        {"mixing_eta_1",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.mixing_eta_1; },
          "peak_profile.mixing_eta_1"}},
        // The CW asymmetry coefficients, present only on the rung that carries them.
        {"asym_fcj_sl",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.asym_fcj_1; },
          "instrument_profile.asym_fcj_sl"}},
        {"asym_fcj_dl",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.asym_fcj_2; },
          "instrument_profile.asym_fcj_dl"}},
        {"asym_bb_a0",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.asym_beba_a0; },
          "instrument_profile.asym_bb_a0"}},
        {"asym_bb_b0",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.asym_beba_b0; },
          "instrument_profile.asym_bb_b0"}},
        {"asym_bb_a1",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.asym_beba_a1; },
          "instrument_profile.asym_bb_a1"}},
        {"asym_bb_b1",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.asym_beba_b1; },
          "instrument_profile.asym_bb_b1"}},
        {"asym_bb_limit",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.asym_beba_limit; },
          "instrument_profile.asym_bb_limit"}},
        // The Ikeda-Carpenter storage constant, present only on that profile.
        {"storage_kappa",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.peak.storage_kappa; },
          "instrument_profile.storage_kappa"}},
        {"abscor1",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.absorption.abscor1; },
          "absorption.abscor1"}},
        {"mu_r",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.absorption.mu_r; },
          "absorption.mu_r"}},
        {"suortti_a",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.surface_roughness.suortti_a; },
          "surface_roughness.suortti_a"}},
        {"suortti_b",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.surface_roughness.suortti_b; },
          "surface_roughness.suortti_b"}},
        {"pitschke_a",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.surface_roughness.pitschke_a; },
          "surface_roughness.pitschke_a"}},
        {"pitschke_b",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.surface_roughness.pitschke_b; },
          "surface_roughness.pitschke_b"}},
        {"domain_radius",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.domain_radius; },
          "extinction.domain_radius"}},
        {"mosaic_spread",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.mosaic_spread; },
          "extinction.mosaic_spread"}},
        {"crystal_radius",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.crystal_radius; },
          "extinction.crystal_radius"}},
        {"coefficient",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.coefficient; },
          "extinction.coefficient"}},
        {"coefficient_11",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.coefficient_11; },
          "extinction.coefficient_11"}},
        {"coefficient_22",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.coefficient_22; },
          "extinction.coefficient_22"}},
        {"coefficient_33",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.coefficient_33; },
          "extinction.coefficient_33"}},
        {"coefficient_12",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.coefficient_12; },
          "extinction.coefficient_12"}},
        {"coefficient_13",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.coefficient_13; },
          "extinction.coefficient_13"}},
        {"coefficient_23",
         {+[](ExperimentBase& e) -> OptionalParameter& { return e.extinction.coefficient_23; },
          "extinction.coefficient_23"}},
    };
    if (const auto it = kPresenceTracked.find(label); it != kPresenceTracked.end()) {
        OptionalParameter& field = it->second.first(experiment);
        if (!field) return std::nullopt;
        return ResolvedParameter{&*field, path_prefix + it->second.second};
    }
    // ADR-0129: the TCH Z and crossover items by their leaf, a correction by its category and leaf (crysta's
    // fit-state names), each only when engaged.
    const auto resolve_slot = [&](const auto& slots, auto& owner) -> std::optional<ResolvedParameter> {
        for (const auto& slot : slots) {
            const std::string category = slot.spec->category;
            const bool correction = category == spec::peak_correction_broad_gauss_u.category ||
                                    category == spec::instrument_correction_calib_d_to_tof_linear.category;
            const std::string name = correction ? category + "." + slot.spec->name : std::string(slot.spec->name);
            if (name != label || !(owner.*slot.field)) continue;
            return ResolvedParameter{&*(owner.*slot.field), path_prefix + category + "." + slot.spec->name};
        }
        return std::nullopt;
    };
    if (auto found = resolve_slot(detail::peak_resolution_slots(), experiment.peak)) return found;
    return resolve_slot(detail::instrument_resolution_slots(), experiment.instrument);
}

// Resolve the SHARED STRUCTURAL half — the quantities crysta emits once per fit, unprefixed, for
// both the single-bank and joint layouts (cell length, positional basics, per-site Biso/occupancy).
std::optional<ResolvedParameter> resolve_structural_label(Structure& structure,
                                                          const std::string& label,
                                                          const std::string& root) {
    // All six cell labels crysta's free-set builder can emit (cell_symmetry.cpp kLabels). Mapping
    // cell_a alone was fact 5's gap: a Pnma cell_b/cell_c — or any non-cubic independent
    // edge/angle — died at the unmapped-label refusal. crysta only ever emits the INDEPENDENT
    // parameters of the resolved setting; the dependent ones follow through the completion
    // contract (to_completed_crysta_cell above).
    static const std::map<std::string, std::pair<Parameter Cell::*, const char*>> kCell{
        {"cell_length_a", {&Cell::length_a, "length_a"}},
        {"cell_length_b", {&Cell::length_b, "length_b"}},
        {"cell_length_c", {&Cell::length_c, "length_c"}},
        {"cell_angle_alpha", {&Cell::angle_alpha, "angle_alpha"}},
        {"cell_angle_beta", {&Cell::angle_beta, "angle_beta"}},
        {"cell_angle_gamma", {&Cell::angle_gamma, "angle_gamma"}},
    };
    if (const auto it = kCell.find(label); it != kCell.end()) {
        return ResolvedParameter{&(structure.cell.*(it->second.first)),
                                 root + "cell." + it->second.second};
    }
    const std::size_t dot = label.rfind('.');
    if (dot != std::string::npos) {
        const std::string site = label.substr(0, dot);
        const std::string field = label.substr(dot + 1);
        for (auto& atom_item : structure.atom_sites) {
            AtomSite& atom = *atom_item;
            if (atom.id != site) continue;
            // Sites are addressed by their edi label (stable across model edits), not list position.
            const std::string base = root + "atom_sites[" + atom.id + "].";
            if (field == "fract_x") return ResolvedParameter{&atom.fract_x, base + "fract_x"};
            if (field == "fract_y") return ResolvedParameter{&atom.fract_y, base + "fract_y"};
            if (field == "fract_z") return ResolvedParameter{&atom.fract_z, base + "fract_z"};
            if (field == "adp_iso") return ResolvedParameter{&atom.adp_iso, base + "adp_iso"};
            if (field == "occupancy") {
                return ResolvedParameter{&atom.occupancy, base + "occupancy"};
            }
        }
        // An anisotropic site's tensor component, `<site>.adp_<ij>`.
        for (auto& tensor_item : structure.atom_site_aniso) {
            AtomSiteAniso& tensor = *tensor_item;
            if (tensor.id != site) continue;
            const std::string base = root + "atom_site_aniso[" + tensor.id + "].";
            const char* const names[6] = {"adp_11", "adp_22", "adp_33", "adp_12", "adp_13", "adp_23"};
            const std::vector<Parameter*> components = tensor.parameters();
            for (std::size_t k = 0; k < 6; ++k) {
                if (field == names[k]) return ResolvedParameter{components[k], base + names[k]};
            }
        }
        // A magnetic site's moment component, `<site>.crystalaxis_<x|y|z>`.
        for (auto& moment_item : structure.atom_site_moment) {
            AtomSiteMoment& moment = *moment_item;
            if (moment.id != site) continue;
            const std::string base = root + "atom_site_moment[" + moment.id + "].";
            const char* const names[3] = {"crystalaxis_x", "crystalaxis_y", "crystalaxis_z"};
            const std::vector<Parameter*> components = moment.parameters();
            for (std::size_t k = 0; k < 3; ++k) {
                if (field == names[k]) return ResolvedParameter{components[k], base + names[k]};
            }
            // A moment in spherical form: its modulus and angles, the parameters a fit refines.
            const char* const spherical_names[3] = {"spherical_modulus", "spherical_polar", "spherical_azimuthal"};
            const std::vector<Parameter*> spherical = moment.spherical_parameters();
            for (std::size_t k = 0; moment.spherical_form.get() && k < 3; ++k) {
                if (field == spherical_names[k]) return ResolvedParameter{spherical[k], base + spherical_names[k]};
            }
        }
        // A symmetry-mode amplitude, `iso_<type>mode.<number>.value`, as crysta's fit labels it.
        if (field == "value") {
            for (auto& row_item : structure.mode_amplitudes) {
                ModeAmplitude& row = *row_item;
                const std::string category = "iso_" + row.type() + "mode";
                if (site != category + "." + row.number()) continue;
                return ResolvedParameter{&row.value, root + category + "[" + row.number() + "].value"};
            }
        }
        // A magnetic atom type's form-factor coefficient, `<type>.j<n>_coefficient`.
        for (auto& row_item : structure.magnetic_form_factors) {
            MagneticFormFactor& row = *row_item;
            if (row.id != site) continue;
            const std::string base = root + "magnetic_form_factor[" + row.id + "].";
            const char* const names[3] = {"j2_coefficient", "j4_coefficient", "j6_coefficient"};
            const std::vector<Parameter*> coefficients = row.parameters();
            for (std::size_t n = 0; n < 3; ++n) {
                if (field == names[n]) return ResolvedParameter{coefficients[n], base + names[n]};
            }
        }
    }
    return std::nullopt;
}

std::string structure_root(const Project& project, const Structure& structure) {
    return project.structures.size() > 1 ? "structures[" + datablock_key(structure.name, "structure") + "]."
                                         : std::string("structure.");
}

namespace {
// The structure a `<structure>.` prefix names in a project of several structures, and the rest.
std::optional<std::pair<Structure*, std::string>> split_structure(Project& project, const std::string& label) {
    if (project.structures.size() < 2) {
        return std::nullopt;
    }
    for (const auto& item : project.structures) {
        const std::string key = datablock_key(item->name, "structure");
        if (label.size() > key.size() + 1 && label.compare(0, key.size(), key) == 0 && label[key.size()] == '.') {
            return std::make_pair(item.get(), label.substr(key.size() + 1));
        }
    }
    return std::nullopt;
}

// A phase-owned label of `experiment` (paths under `root`): `<structure>.scale` is its link's scale,
// `<structure>.march_*` its texture row's.
std::optional<ResolvedParameter> resolve_phase_label(Project& project, ExperimentBase& experiment,
                                                     const std::string& root, const std::string& label) {
    const auto split = split_structure(project, label);
    if (!split) {
        return std::nullopt;
    }
    const std::string key = datablock_key(split->first->name, "structure");
    const std::string& rest = split->second;
    if (rest == "scale") {
        for (const auto& link : experiment.linked_structures) {
            if (datablock_key(link->structure_id, "structure") == key) {
                return ResolvedParameter{&link->scale, root + "linked_structures[" + link->structure_id.value() + "].scale"};
            }
        }
    }
    if (auto broadening = resolve_broadening_label(experiment, key, rest, root)) {
        return broadening;
    }
    if (rest.rfind("special_reflection[", 0) == 0) {  // a phase's special reflection
        return resolve_instrument_label(experiment, rest, root);
    }
    if (rest == "extinction") {  // a time-of-flight phase's extinction
        for (const auto& link : experiment.linked_structures) {
            if (datablock_key(link->structure_id, "structure") == key && link->has_extinction()) {
                return ResolvedParameter{&link->extinction,
                                         root + "linked_structures[" + link->structure_id.value() + "].extinction"};
            }
        }
    }
    if (rest == "march_r" || rest == "march_random_fract") {
        for (const auto& texture : experiment.preferred_orientation) {
            if (datablock_key(texture->structure_id, "structure") == key) {
                std::string path = root;
                path.append("preferred_orientation[").append(texture->structure_id.value()).append("].").append(rest);
                return ResolvedParameter{rest == "march_r" ? &texture->march_r : &texture->march_random_fract, path};
            }
        }
    }
    return std::nullopt;
}

// A structural label of a project of several structures: `<structure>.<label>`.
std::optional<ResolvedParameter> resolve_prefixed_structural(Project& project, const std::string& label) {
    const auto split = split_structure(project, label);
    if (!split) {
        return std::nullopt;
    }
    return resolve_structural_label(*split->first, split->second, structure_root(project, *split->first));
}
}  // namespace

std::optional<ResolvedParameter> resolve_project_label(Project& project, ExperimentBase& experiment,
                                                       const std::string& label) {
    if (auto phase = resolve_phase_label(project, experiment, "experiment.", label)) {
        return phase;
    }
    if (auto structural = resolve_prefixed_structural(project, label)) {
        return structural;
    }
    if (project.structures.size() > 1) {
        // Several structures: a structural label carries its structure's prefix (above); an
        // unprefixed one is the bank's own instrument label or nothing, never structure 0's.
        return resolve_instrument_label(experiment, label, "experiment.");
    }
    return resolve_label(project.structure(), experiment, label);
}

std::optional<ResolvedParameter> resolve_joint_project_label(Project& project, const std::string& label) {
    if (project.structures.size() > 1) {
        // A bank's own label `<bank>.<rest>`, the longest bank name first.
        std::vector<ExperimentBase*> banks;
        for (const auto& item : project.experiments) {
            banks.push_back(item.get());
        }
        std::sort(banks.begin(), banks.end(),
                  [](const ExperimentBase* a, const ExperimentBase* b) { return a->name.value().size() > b->name.value().size(); });
        for (ExperimentBase* bank : banks) {
            const std::string name = datablock_key(bank->name, "experiment");
            if (label.size() <= name.size() + 1 || label.compare(0, name.size(), name) != 0 || label[name.size()] != '.') {
                continue;
            }
            const std::string rest = label.substr(name.size() + 1);
            const std::string root = "experiments[" + bank->name.value() + "].";
            if (auto phase = resolve_phase_label(project, *bank, root, rest)) {
                return phase;
            }
            if (auto instrument = resolve_instrument_label(*bank, rest, root)) {
                return instrument;
            }
        }
        if (auto structural = resolve_prefixed_structural(project, label)) {
            return structural;
        }
        // One bank: crysta emits its instrument labels unprefixed. Anything else names no
        // parameter here, never the first structure's.
        if (project.experiments.size() == 1) {
            ExperimentBase& bank = *project.experiments[0];
            return resolve_instrument_label(bank, label, "experiments[" + bank.name.value() + "].");
        }
        return std::nullopt;
    }
    return resolve_joint_label(project.structure(), project.experiments, label);
}

// Translate a crysta free_from_model label (residual.cpp grammar) into the edi model parameter +
// its edi-owned path. Returns std::nullopt for a label with no edi field — the caller fails closed
// (a total translation is required before any write-back). Site coordinates/ADP/occupancy resolve
// by the site's edi label (stable across model edits), not list position.
//
// This is the SINGLE-BANK seam: crysta emits instrument labels unprefixed here. The joint seam is
// resolve_joint_label below; the two share the label tables but never each other's grammar.
std::optional<ResolvedParameter> resolve_label(Structure& structure, ExperimentBase& experiment,
                                                const std::string& label) {
    if (auto instrument = resolve_instrument_label(experiment, label, "experiment.")) {
        return instrument;
    }
    return resolve_structural_label(structure, label);
}

// Translate a JOINT crysta label. The label grammar crysta emits is a property of the PROJECT
// SIZE (residual.cpp `free_from_model`): with
// `experiments.size() > 1` every per-bank instrument parameter is namespaced `<bank-name>.<field>`
// (`append_instrument_free`) and the shared structural block is emitted unprefixed exactly once;
// a ONE-experiment project always gets the single-file UNPREFIXED instrument labels instead —
// whatever entry point built it. This resolver mirrors that dispatch exactly, in three stages:
//
//  1. LONGEST-MATCH bank prefix with validation backtracking (the multi-bank grammar). Every bank
//     name that prefixes the label followed by `.` is tried, longest first, and the remainder must
//     resolve as an INSTRUMENT label; otherwise the next-longest candidate is tried. Longest-match
//     (rather than splitting at the first `.`) is what makes the mapping total: crysta forms
//     labels as `name + "." + field`, so some candidate always reproduces the true split even when
//     one bank name prefixes another.
//  2. ONE-BANK projects only: an unprefixed label is tried as that single bank's instrument label
//     (kind-dispatched as everywhere) — the grammar crysta actually emits for that size, not a
//     fallback past a failed prefix match. Unambiguous by construction (there is exactly one
//     bank), and the resolved path keeps the bank-named joint key grammar
//     (`experiments[<bank>].<field>`), so the result shape does not depend on bank count.
//  3. Otherwise the label must be shared structural.
//
// Bank and site namespaces cannot be confused even if a bank were named after a site: their field
// sets are disjoint (`scale/offset/.../abscor1` vs `x/y/z/Biso/occ`), so a site label falls through
// stage 1 by construction, and stage 2's instrument tables cannot claim a `<site>.<field>` label
// (every entry is dot-free). `fit_joint` additionally rejects such a project outright, so the
// ambiguity is unrepresentable rather than merely resolvable. On a MULTI-bank project there is
// still no bank-0 fallback: an unprefixed instrument label names no bank there, resolves to
// nullopt, and the caller fails closed.
std::optional<ResolvedParameter> resolve_joint_label(Structure& structure,
                                                     ItemVec<BraggPdExperiment>& experiments,
                                                     const std::string& label) {
    std::vector<std::size_t> candidates;
    for (std::size_t bank = 0; bank < experiments.size(); ++bank) {
        const std::string& name = experiments[bank]->name;
        if (!name.empty() && label.size() > name.size() + 1 && label.compare(0, name.size(), name) == 0
            && label[name.size()] == '.') {
            candidates.push_back(bank);
        }
    }
    std::sort(candidates.begin(), candidates.end(),
              [&experiments](std::size_t left, std::size_t right) {
                  return experiments[left]->name.size() > experiments[right]->name.size();
              });
    for (const std::size_t bank : candidates) {
        ExperimentBase& experiment = *experiments[bank];
        const std::string field = label.substr(experiment.name.size() + 1);
        if (auto resolved = resolve_instrument_label(
                experiment, field, "experiments[" + experiment.name + "].")) {
            return resolved;
        }
    }
    // ONE-BANK layout: crysta's free_from_model uses the joint (prefixed) grammar only for
    // experiments.size() > 1 — a one-experiment project always emits the single-file UNPREFIXED
    // instrument labels (residual.cpp free_from_model), whatever entry point built it. Mirror
    // that dispatch exactly, for both kinds: with one bank an unprefixed instrument label is
    // unambiguous, and the result path stays bank-named (`experiments[<bank>].<field>`) so the
    // joint key grammar is unchanged. Before this, a one-bank fit_joint died at write-back on
    // 'offset'/'zero' for TOF and CW alike — the pre-existing half of the fact-5 label gap.
    if (experiments.size() == 1) {
        if (auto resolved = resolve_instrument_label(
                *experiments[0], label, "experiments[" + experiments[0]->name + "].")) {
            return resolved;
        }
    }
    return resolve_structural_label(structure, label);
}

}  // namespace edi::detail

namespace edi {

// The app's parameter rows. Each path is the one the label resolvers above give the field — the
// key a fit result carries — and only a field no fit label reaches (the TOF bank angle, the second
// ABSCOR coefficient, a texture row after the first) is spelled here, in the same
// `<root><category>.<field>` shape.
std::vector<ParameterEntry> parameter_entries(Project& project) {
    std::vector<ParameterEntry> entries;
    const auto path_of = [](const std::optional<detail::ResolvedParameter>& resolved,
                            const Parameter* field, const std::string& spelled) {
        return resolved.has_value() && resolved->target == field ? resolved->path : spelled;
    };
    for (const auto& structure : project.structures) {
        // A site's tensor components are listed with the site, after its own fields, whatever order
        // the two loops are in (the owner, 2026-10-07): they are collected here and placed below.
        std::vector<ParameterEntry> tensor_entries;
        std::vector<ParameterEntry> structure_entries;
        for (const Category& category : structure_categories(*structure)) {
            std::size_t moment_row = 0;
            std::size_t moment_column = 0;
            for (std::size_t i = 0; i < category.fields.size(); ++i) {
                const CategoryField& field = category.fields[i];
                ParameterEntry entry{field.parameter, "", "structure", structure->name, category.id, "", field.name,
                                     field.refinable};
                const std::string root = detail::structure_root(project, *structure);
                if (category.id == "atom_site") {
                    entry.row_label = structure->atom_sites[i / 5]->id;
                    entry.path = path_of(
                        detail::resolve_structural_label(*structure, entry.row_label + "." + field.name, root),
                        field.parameter, root + "atom_sites[" + entry.row_label + "]." + field.name);
                } else if (category.id == "atom_site_aniso") {
                    entry.row_label = structure->atom_site_aniso[i / 6]->id;
                    entry.path = path_of(
                        detail::resolve_structural_label(*structure, entry.row_label + "." + field.name, root),
                        field.parameter, root + "atom_site_aniso[" + entry.row_label + "]." + field.name);
                    tensor_entries.push_back(entry);
                    continue;
                } else if (category.id == "atom_site_moment") {
                    const AtomSiteMoment& row = *structure->atom_site_moment[moment_row];
                    entry.row_label = row.id;
                    if (++moment_column == (row.spherical_form.get() ? 6 : 3)) {
                        ++moment_row;
                        moment_column = 0;
                    }
                    entry.path = path_of(
                        detail::resolve_structural_label(*structure, entry.row_label + "." + field.name, root),
                        field.parameter, root + "atom_site_moment[" + entry.row_label + "]." + field.name);
                } else if (category.id == "magnetic_form_factor") {
                    // A magnetic atom type's form-factor coefficients, after its moments: only those its approximation
                    // uses (C2 for dipole, all three beyond it, none for j0), so a coefficient the pattern cannot
                    // depend on is not listed to edit or fit (edi #110).
                    const MagneticFormFactor& row = *structure->magnetic_form_factors[i / 3];
                    std::size_t used = 3;
                    try {
                        used = detail::magnetic_coefficients_used(row.approximation.value());
                    } catch (const std::invalid_argument&) {
                        // an approximation crysta refuses is reported where it is used; its coefficients stay listed
                    }
                    if (i % 3 >= used) continue;
                    entry.row_label = row.id;
                    entry.path = path_of(
                        detail::resolve_structural_label(*structure, entry.row_label + "." + field.name, root),
                        field.parameter, root + "magnetic_form_factor[" + entry.row_label + "]." + field.name);
                } else if (category.id.starts_with("iso_") && category.id.ends_with("mode")) {
                    // A Mode-based structure's amplitudes, after its other values, each row a mode by its number.
                    std::size_t row = 0;
                    for (const auto& amplitude : structure->mode_amplitudes) {
                        if ("iso_" + amplitude->type() + "mode" != category.id) continue;
                        if (row++ == i) entry.row_label = amplitude->number();
                    }
                    entry.path = path_of(
                        detail::resolve_structural_label(*structure, category.id + "." + entry.row_label + ".value", root),
                        field.parameter, root + category.id + "[" + entry.row_label + "].value");
                } else {
                    entry.path = path_of(
                        detail::resolve_structural_label(*structure, category.id + "_" + field.name, root),
                        field.parameter, root + category.id + "." + field.name);
                }
                structure_entries.push_back(entry);
            }
        }
        for (std::size_t i = 0; i < structure_entries.size(); ++i) {
            entries.push_back(structure_entries[i]);
            const bool site_ends = structure_entries[i].category == "atom_site" &&
                                   (i + 1 == structure_entries.size() ||
                                    structure_entries[i + 1].row_label != structure_entries[i].row_label ||
                                    structure_entries[i + 1].category != "atom_site");
            if (!site_ends) {
                continue;
            }
            for (const ParameterEntry& tensor : tensor_entries) {
                if (tensor.row_label == structure_entries[i].row_label) {
                    entries.push_back(tensor);
                }
            }
        }
    }
    const bool joint = project.experiments.size() > 1;
    for (const auto& experiment : project.experiments) {
        const std::string prefix = joint ? "experiments[" + experiment->name + "]." : std::string("experiment.");
        // Every value the experiment carries, the coefficients its profile does not use included (edi ADR-0053).
        for (const Category& category : experiment_categories(*experiment, true)) {
            std::vector<CategoryField> fields = category.fields;
            fields.insert(fields.end(), category.asymmetry.begin(), category.asymmetry.end());
            for (std::size_t i = 0; i < fields.size(); ++i) {
                const CategoryField& field = fields[i];
                ParameterEntry entry{field.parameter, "", "experiment", experiment->name, category.id, "", field.name,
                                     field.refinable};
                std::string label = field.name;
                std::string spelled = prefix + category.id + "." + field.name;
                // A loop row is named by its id, never its position (the owner, 2026-10-11); the engine's label
                // still counts rows.
                if (category.id == "background") {
                    entry.row_label = experiment->background_type == "line-segment"
                                          ? experiment->background[i]->id.value()
                                          : experiment->background_terms[i]->id.value();
                    label = "background[" + std::to_string(i) + "]";
                    spelled = prefix + "background[" + entry.row_label + "]." + field.name;
                } else if (category.id == "preferred_orientation") {
                    entry.row_label = experiment->preferred_orientation[i / 2]->structure_id.value();
                    spelled = prefix + "preferred_orientation[" + entry.row_label + "]." + field.name;
                } else if (detail::is_broadening_label(category.id + ".")) {
                    // ADR-0129: a field of a structure's microstructure or shape row, or one of its
                    // coefficients, named by the structure, and a coefficient by its label.
                    namespace names = edi::microstructure;
                    std::string structure;
                    std::string leaf = field.name;
                    const auto find_row = [&](const auto& rows) {
                        for (const auto& row : rows) {
                            for (Parameter* parameter : row->parameters()) {
                                if (parameter == field.parameter) structure = row->structure_id.value();
                            }
                        }
                    };
                    const auto find_coefficient = [&](const auto& rows) {
                        for (const auto& row : rows) {
                            if (&row->value == field.parameter) {
                                structure = row->structure_id.value();
                                entry.coefficient_label = row->label.value();
                                leaf = entry.coefficient_label;
                            }
                        }
                    };
                    if (category.id == names::kCategory) find_row(experiment->sample_broadening);
                    else if (category.id == names::kShapeCategory) find_row(experiment->microstructure_shape);
                    else if (category.id == names::kSizeCoefficientCategory) find_coefficient(experiment->size_coefficients);
                    else find_coefficient(experiment->strain_coefficients);
                    entry.row_label = structure;
                    entry.path = std::string(prefix).append(category.id).append("[").append(structure).append("].").append(leaf);
                    entries.push_back(entry);
                    continue;
                } else if (category.id == "linked_structure") {
                    // A loop category as the two above: its one field per row is that row's scale, named by
                    // its structure (the app names a loop row's parameter by its row, edi ADR-0017 §8).
                    label = "scale";
                    entry.row_label = experiment->linked_structures[i]->structure_id.value();
                    entry.path = prefix + "linked_structures[" + entry.row_label + "].scale";
                    entries.push_back(entry);
                    continue;
                }
                entry.path = path_of(detail::resolve_instrument_label(*experiment, label, prefix), field.parameter,
                                     spelled);
                entries.push_back(entry);
            }
        }
        // A TOF phase's extinction and its special reflections, after the categories: the phase-ratio
        // rows hold one scale each, and the special reflections have no group of their own.
        for (const auto& link : experiment->linked_structures) {
            if (!link->has_extinction()) continue;
            const std::string row = link->structure_id.value();
            std::string path = prefix;
            path.append("linked_structures[").append(row).append("].extinction");
            entries.push_back({&link->extinction, std::move(path), "experiment",
                               experiment->name, "linked_structure", row, "extinction", true});
        }
        for (const auto& special : experiment->special_reflections) {
            const std::string row = special->id.value();
            std::string row_path = prefix;
            row_path.append("special_reflections[").append(row).append("].");
            for (const auto& [name, parameter] :
                 {std::pair<const char*, Parameter*>{"broad_gauss_sigma_0", &special->broad_gauss_sigma_0},
                  std::pair<const char*, Parameter*>{"broad_lorentz_gamma_0", &special->broad_lorentz_gamma_0},
                  std::pair<const char*, Parameter*>{"calib_d_to_tof_offset", &special->calib_d_to_tof_offset}}) {
                std::string path = row_path;
                path.append(name);
                entries.push_back({parameter, std::move(path), "experiment",
                                   experiment->name, "special_reflection", row, name, true});
            }
        }
    }
    return entries;
}

std::vector<DescriptorEntry> model_descriptors(Project& project) {
    std::vector<DescriptorEntry> entries;
    for (const auto& structure : project.structures) {
        const std::string root = detail::structure_root(project, *structure);
        for (const auto& [key, length] : structure->scattering_lengths_fm.get()) {
            std::string path = root;
            path.append("scattering_length[").append(key).append("].length_fm");
            entries.push_back({"scattering_length.length_fm", path, "structure", structure->name, "scattering_length",
                               key, "length_fm", length});
        }
    }
    const bool joint = project.experiments.size() > 1;
    for (const auto& experiment : project.experiments) {
        if (experiment->reflections.has_value()) {
            continue;  // a single crystal carries none of them
        }
        const std::string prefix = joint ? "experiments[" + experiment->name + "]." : std::string("experiment.");
        const auto add = [&](const std::string& category, const std::string& row, const std::string& name,
                             double value) {
            std::string at = prefix;
            at.append(category);
            if (row.empty()) {
                at.append(".");
            } else {
                at.append("[").append(row).append("].");
            }
            at.append(name);
            std::string unique = category;
            unique.append(".").append(name);
            entries.push_back({unique, at, "experiment", experiment->name, category, row, name, value});
        };
        add("peak_profile", "", "cutoff_widths", experiment->peak.cutoff_fwhm);
        if (experiment->background_type == "line-segment") {
            for (const auto& point : experiment->background) {
                add("background", point->id.value(), "position", point->position.get());
            }
        } else {
            for (const auto& term : experiment->background_terms) {
                add("background", term->id.value(), "order", term->order.get());
            }
        }
        for (const auto& [name, field] : {std::pair{"origin", &experiment->background_origin},
                                          std::pair{"x_min", &experiment->background_x_min},
                                          std::pair{"x_max", &experiment->background_x_max}}) {
            if (field->has_value()) {
                add("background", "", name, **field);
            }
        }
        for (const auto& row : experiment->preferred_orientation) {
            add("preferred_orientation", row->structure_id.value(), "index_h", row->index_h.get());
            add("preferred_orientation", row->structure_id.value(), "index_k", row->index_k.get());
            add("preferred_orientation", row->structure_id.value(), "index_l", row->index_l.get());
        }
        for (const auto& row : experiment->sample_broadening) {
            const std::string category(edi::microstructure::kCategory);
            add(category, row->structure_id.value(), "size_index_h", row->axis_h.get());
            add(category, row->structure_id.value(), "size_index_k", row->axis_k.get());
            add(category, row->structure_id.value(), "size_index_l", row->axis_l.get());
        }
    }
    return entries;
}

std::string extracted_intensity_path(const ExtractedIntensity& row, const std::string& prefix) {
    return prefix + "extracted_intensities[" + row.structure_id.value() + " " + std::to_string(row.index_h.get()) + " " +
           std::to_string(row.index_k.get()) + " " + std::to_string(row.index_l.get()) + "].f_squared";
}

namespace {
// `from`: the rows to hold, each by reference.
void copy_extracted_rows(ExperimentBase& to, const std::vector<const ExtractedIntensity*>& from) {
    const auto take = [](Parameter& target, const Parameter& source) {
        if (target.value.get() != source.value.get()) {
            target.value = source.value.get();
            target.epoch = detail::Epoch();
        }
        if (target.free.get() != source.free.get()) {
            target.free = source.free.get();
        }
        if (target.uncertainty.get() != source.uncertainty.get()) {
            target.uncertainty = source.uncertainty.get();
        }
        if (target.start_value.get() != source.start_value.get()) {
            target.start_value = source.start_value.get();
        }
        if (target.start_uncertainty.get() != source.start_uncertainty.get()) {
            target.start_uncertainty = source.start_uncertainty.get();
        }
        if (target.fitted.get() != source.fitted.get()) {
            target.fitted = source.fitted.get();
        }
    };
    bool same = to.extracted_intensities.size() == from.size();
    for (std::size_t i = 0; same && i < to.extracted_intensities.size(); ++i) {
        const ExtractedIntensity& held = *to.extracted_intensities[i];
        const ExtractedIntensity& wanted = *from[i];
        same = held.structure_id.value() == wanted.structure_id.value() && held.index_h.get() == wanted.index_h.get() &&
               held.index_k.get() == wanted.index_k.get() && held.index_l.get() == wanted.index_l.get();
    }
    if (same) {
        for (std::size_t i = 0; i < to.extracted_intensities.size(); ++i) {
            take(to.extracted_intensities[i]->f_squared, from[i]->f_squared);
        }
        return;
    }
    std::vector<std::shared_ptr<ExtractedIntensity>> rows;
    rows.reserve(from.size());
    for (const ExtractedIntensity* wanted : from) {
        auto row = std::make_shared<ExtractedIntensity>();
        row->structure_id = wanted->structure_id.value();
        row->index_h = wanted->index_h.get();
        row->index_k = wanted->index_k.get();
        row->index_l = wanted->index_l.get();
        take(row->f_squared, wanted->f_squared);
        rows.push_back(std::move(row));
    }
    to.extracted_intensities.assign(std::move(rows));
}
}  // namespace

void copy_extracted_intensities(ExperimentBase& to, const ExperimentBase& from) {
    std::vector<const ExtractedIntensity*> rows;
    rows.reserve(from.extracted_intensities.size());
    for (const auto& row : from.extracted_intensities) {
        rows.push_back(row.get());
    }
    copy_extracted_rows(to, rows);
}

void copy_extracted_intensities(ExperimentBase& to, const std::vector<ExtractedIntensity>& from) {
    std::vector<const ExtractedIntensity*> rows;
    rows.reserve(from.size());
    for (const ExtractedIntensity& row : from) {
        rows.push_back(&row);
    }
    copy_extracted_rows(to, rows);
}

bool copy_parameter_states(Project& to, Project& from) {
    const std::vector<ParameterEntry> targets = parameter_entries(to);
    const std::vector<ParameterEntry> sources = parameter_entries(from);
    if (targets.size() != sources.size() || to.experiments.size() != from.experiments.size()) {
        return false;
    }
    for (std::size_t i = 0; i < targets.size(); ++i) {
        if (targets[i].path != sources[i].path || targets[i].parameter == nullptr || sources[i].parameter == nullptr) {
            return false;
        }
    }
    // The extracted rows are fit state too, not in the walks above: a fit makes and drops them (edi ADR-0114 §1).
    for (std::size_t i = 0; i < to.experiments.size(); ++i) {
        copy_extracted_intensities(*to.experiments[i], *from.experiments[i]);
        to.experiments[i]->extracted_intensities_before_fit = from.experiments[i]->extracted_intensities_before_fit;
    }
    for (std::size_t i = 0; i < targets.size(); ++i) {
        Parameter& target = *targets[i].parameter;
        const Parameter& source = *sources[i].parameter;
        if (target.value.get() != source.value.get()) {
            target.value = source.value.get();
            target.epoch = detail::Epoch();
        }
        if (target.uncertainty.get() != source.uncertainty.get()) {
            target.uncertainty = source.uncertainty.get();
        }
        if (target.start_value.get() != source.start_value.get()) {
            target.start_value = source.start_value.get();
        }
        if (target.start_uncertainty.get() != source.start_uncertainty.get()) {
            target.start_uncertainty = source.start_uncertainty.get();
        }
        if (target.fitted.get() != source.fitted.get()) {
            target.fitted = source.fitted.get();
        }
    }
    // A moment fitted in spherical form shows the components its fitted modulus and angles give.
    for (const auto& structure : to.structures) {
        (void)follow_spherical_moments(*structure);
    }
    // A Mode-based structure's values follow its amplitudes, with the family text that goes with them.
    for (std::size_t i = 0; i < to.structures.size() && i < from.structures.size(); ++i) {
        Structure& structure = *to.structures[i];
        if (structure.mode_amplitudes.empty()) continue;
        const auto& modes = *from.structures[i]->magnetic;
        if (structure.magnetic->kept_iso != modes.kept_iso ||
            structure.magnetic->mode_family_refused != modes.mode_family_refused ||
            structure.magnetic->mode_family_matrix != modes.mode_family_matrix ||
            structure.magnetic->mode_family_cell != modes.mode_family_cell) {
            structure.magnetic.modify([&modes](MagneticDescription& magnetic) {
                magnetic.kept_iso = modes.kept_iso;
                magnetic.mode_family_refused = modes.mode_family_refused;
                magnetic.mode_family_matrix = modes.mode_family_matrix;
                magnetic.mode_family_cell = modes.mode_family_cell;
            });
        }
        try {
            (void)follow_mode_amplitudes(structure);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) the calculation reports a family it refuses
        }
    }
    return true;
}

std::string edi_name_of(const ParameterEntry& entry) {
    // A size or strain coefficient is one of several rows of its structure: its basis label tells them apart, as
    // the fit's own names do (pattern.microstructure_strain_coefficient.LaMnO3.S040.value).
    return entry.block_name + "." + entry.category + (entry.row_label.empty() ? "" : "." + entry.row_label) +
           (entry.coefficient_label.empty() ? "" : "." + entry.coefficient_label) + "." + entry.name;
}

std::vector<std::string> standing_warnings(Project& project, bool ranges) {
    std::vector<std::string> out;
    for (const ParameterEntry& entry : ranges ? parameter_entries(project) : std::vector<ParameterEntry>{}) {
        const Parameter* parameter = entry.parameter;
        if (parameter == nullptr || parameter->spec == nullptr) {
            continue;
        }
        const double value = parameter->value;
        if (value < parameter->spec->range.min || value > parameter->spec->range.max) {
            std::ostringstream message;
            message.imbue(std::locale::classic());
            message << edi_name_of(entry) << " = " << value << " is outside its admissible range ["
                    << parameter->spec->range.min << ", " << parameter->spec->range.max << "]; "
                    << (parameter->dependence == Dependence::Independent ? "it is kept"
                                                                         : "a constraint derives it, and it is kept");
            out.push_back(message.str());
        }
    }
    for (AdpDefinitenessWarning& warning : adp_definiteness_warnings(project)) {
        out.push_back(std::move(warning.message));
    }
    return out;
}

}  // namespace edi
