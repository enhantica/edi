// SPDX-License-Identifier: BSD-3-Clause
#include "canonical_encoding.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <map>
#include <limits>
#include <set>
#include <stdexcept>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "edi/categories.hpp"
#include "edi/model.hpp"
#include "parameter_paths.hpp"  // kPeakSlots: the peak[] slot order the encoding walks

// Lifted verbatim out of adapter.cpp; see the header for what this file is.

namespace edi {
namespace {

// --- canonical source encoding (the stale-source guard) ---------------------------------------
//
// An INJECTIVE byte encoding of everything in a Project that can affect the built engine graph, the
// parameter index, a calculation or a refinement. Compared VERBATIM (never hashed), so no digest
// collision can mask a mutation. Doubles are emitted as their exact 64-bit pattern, so -0.0 vs 0.0,
// NaN payloads and full precision all distinguish; strings and containers are length-prefixed, so no
// concatenation of one field can imitate another.
//
// Deliberately TOTAL over the whole Project — including `experiments` and `fitting_mode`, which the
// single-bank handle never reads. Failing closed on an unrelated edit is the conservative direction;
// missing a field is not. Adding a field to edi::Project REQUIRES extending this.
class EncodingSize {
 public:
    explicit EncodingSize(std::size_t limit) : limit_(limit) {}
    void clear() noexcept { used_ = 0; }
    std::size_t size() const noexcept { return used_; }
    void append(const char*, std::size_t count) {
        if (count > limit_ - used_) throw std::length_error("Scientific stamp encoding exceeds capacity");
        used_ += count;
    }
    EncodingSize& operator+=(std::string_view value) { append(nullptr, value.size()); return *this; }
    EncodingSize& operator+=(char) { append(nullptr, 1); return *this; }
 private:
    std::size_t limit_, used_ = 0;
};

// What a fit's result depends on, apart from its points (ADR-0152): the calculation's inputs with each name as the
// number of its first use, so a renamed part reads the same, and each parameter's place in the walk instead of its value.
class ModelText {
 public:
    explicit ModelText(detail::FittedModel& model) : model_(model) {}
    void append(const char* text, std::size_t count) { model_.text.append(text, count); }
    ModelText& operator+=(std::string_view value) { model_.text += value; return *this; }
    ModelText& operator+=(char value) { model_.text += value; return *this; }
    void take(const Parameter& parameter) { model_.values.push_back(&parameter); }
    std::uint64_t number(std::string_view name) {
        return names_.try_emplace(KeyTraits<Structure>::canonical(std::string(name)), names_.size()).first->second;
    }
 private:
    detail::FittedModel& model_;
    std::map<std::string, std::uint64_t> names_;
};
template<class Output>
constexpr bool kModelOnly = std::is_same_v<Output, ModelText>;

void write_u64(char* target, std::uint64_t value) noexcept {
    // Same sixteen lowercase hexadecimal bytes as the canonical source codec.
    // Writing a prepared slot must not call a formatter or allocate.
    constexpr char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < 16; ++i) {
        target[15 - i] = digits[value & 0xf];
        value >>= 4;
    }
}
template<class Output>
void put_u64(Output& out, std::uint64_t value) {
    char buffer[16];
    write_u64(buffer, value);
    out.append(buffer, sizeof buffer);
}

template<class Output>
void put_double(Output& out, double value) {
    put_u64(out, std::bit_cast<std::uint64_t>(value));
}

template<class Output>
void put_text(Output& out, std::string_view value) {
    put_u64(out, value.size());
    out += value;
    out += '\x1e';
}

// A name somebody gave a part, or one that points to it.
template<class Output>
void put_name(Output& out, std::string_view name) {
    if constexpr (kModelOnly<Output>) put_u64(out, out.number(name));
    else put_text(out, name);
}

// What an encoding covers: everything a calculation or a fit can read (the stale-source guard), or
// a calculation's inputs alone (a parameter's VALUE is an input, its uncertainty and free flag
// never are, nor is a bank's joint-fit weight), or those inputs' values without the identity of any
// write, so a copy of a project encodes as the project does.
enum class Scope { Everything, CalculationInputs, CalculationValues };

// A bare number is never a parameter here: an implicit Parameter(double) temporary would carry a
// fresh identity (detail::Epoch) on every call, so no two encodings could ever be equal.
template<class Output>
void put_parameter(Output& out, double value, Scope scope, bool companion = false) = delete;

template<class Output>
void put_parameter(Output& out, const Parameter& parameter, [[maybe_unused]] Scope scope,
                   [[maybe_unused]] bool companion = false) {
    if constexpr (kModelOnly<Output>) {
        out.take(parameter);
    } else {
        // Values alone: -0 calculates as 0, and a value shown and typed back in a field comes back as 0.
        const double value = parameter.value;
        put_double(out, scope == Scope::CalculationValues && value == 0.0 ? 0.0 : value);
        if (scope == Scope::CalculationInputs) {
            put_u64(out, parameter.epoch.value());  // review 9 F1: every admitted write
        }
        if (scope == Scope::Everything) {
            if (companion) out += parameter.uncertainty.get().is_none() ? '-' : parameter.uncertainty.get().is_known() ? 'U' : '?';
            put_double(out, parameter.uncertainty.value_or(0.0));
            out += parameter.free ? '1' : '0';
        }
    }
}

template<class Output>
void put_optional_parameter(Output& out, const OptionalParameter& parameter,
                            Scope scope) {
    out += parameter ? 'P' : '-';  // presence encoded distinctly from a 0 value
    if (parameter) put_parameter(out, *parameter, scope);
}

// Each phase's scale, extinction, peak profile and magnetic d limit.
template<class Output>
void put_phase_scales(Output& out, const ExperimentBase& experiment, Scope scope) {
    for (const auto& link : experiment.linked_structures) {  // one scale per linked structure
        if constexpr (kModelOnly<Output>) {
            if (!link->enabled.get()) continue;
        }
        put_parameter(out, link->scale, scope);
        // A time-of-flight phase's extinction; none adds nothing.
        if (link->has_extinction()) {
            out += 'X';
            put_parameter(out, link->extinction, scope);
        }
        if (!link->fixed_peak_profile.get().empty()) {
            out += 'P';
            put_text(out, link->fixed_peak_profile.get());
        }
        // A manual or full magnetic d limit changes which reflections are calculated.
        if (link->magnetic_d_min_mode.value() == "manual") {
            out += 'M';
            put_double(out, link->magnetic_d_min.get().value_or(0.0));
        } else if (link->magnetic_d_min_mode.value() == "full") {
            out += 'F';
        }
    }
}

// The background: its points, then its model.
template<class Output>
void put_background(Output& out, const ExperimentBase& experiment, Scope scope) {
    put_u64(out, experiment.background.size());
    for (const auto& point_item : experiment.background) {
        const LineSegment& point = *point_item;
        put_name(out, point.id.value());
        put_double(out, point.position);  // NOT a Parameter, but it moves the background
        put_parameter(out, point.intensity, scope);
    }
    // The declared model, its constants and its terms.
    put_text(out, experiment.background_type);
    for (const std::optional<double>* constant :
         {&experiment.background_origin, &experiment.background_x_min, &experiment.background_x_max}) {
        out += constant->has_value() ? 'C' : '-';
        if (constant->has_value()) put_double(out, **constant);
    }
    put_u64(out, experiment.background_terms.size());
    for (const auto& term : experiment.background_terms) {
        put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(term->order)));
        put_parameter(out, term->coef, scope);
    }
}

// A single crystal's extinction and the Miller indices (and wavelengths) it is calculated for.
template<class Output>
void put_single_crystal(Output& out, const ExperimentBase& experiment, Scope scope) {
    put_optional_parameter(out, experiment.extinction.domain_radius, scope);
    put_optional_parameter(out, experiment.extinction.mosaic_spread, scope);
    put_optional_parameter(out, experiment.extinction.crystal_radius, scope);
    put_optional_parameter(out, experiment.extinction.coefficient, scope);
    for (const OptionalParameter* term :
         {&experiment.extinction.coefficient_11, &experiment.extinction.coefficient_22, &experiment.extinction.coefficient_33,
          &experiment.extinction.coefficient_12, &experiment.extinction.coefficient_13, &experiment.extinction.coefficient_23}) {
        put_optional_parameter(out, *term, scope);
    }
    put_text(out, experiment.extinction.type.value_or(""));
    put_text(out, experiment.extinction.mosaic_distribution.value_or(""));
    if constexpr (!kModelOnly<Output>) {  // which reflections there are is a matter of the fit's points
        out += experiment.reflections ? 'R' : '-';
        if (experiment.reflections) {
            put_u64(out, experiment.reflections->size());
            // Ragged columns, which no calculation accepts, still encode without reading past one.
            const std::size_t whole = std::min({experiment.reflections->index_h.size(),
                                                experiment.reflections->index_k.size(),
                                                experiment.reflections->index_l.size()});
            for (std::size_t row = 0; row < whole; ++row) {
                put_u64(out, static_cast<std::uint64_t>(
                                 static_cast<std::int64_t>(experiment.reflections->index_h[row])));
                put_u64(out, static_cast<std::uint64_t>(
                                 static_cast<std::int64_t>(experiment.reflections->index_k[row])));
                put_u64(out, static_cast<std::uint64_t>(
                                 static_cast<std::int64_t>(experiment.reflections->index_l[row])));
            }
            if (whole != experiment.reflections->index_h.size() || whole != experiment.reflections->index_k.size() ||
                whole != experiment.reflections->index_l.size()) {
                put_u64(out, experiment.reflections->index_k.size());
                put_u64(out, experiment.reflections->index_l.size());
            }
            for (const double wavelength : experiment.reflections->wavelength) {
                put_double(out, wavelength);
            }
        }
    }
}

// The preferred-orientation rows — key, fit pair and fixed axis all move P.
template<class Output>
void put_preferred_orientation(Output& out, const ExperimentBase& experiment, Scope scope) {
    put_u64(out, experiment.preferred_orientation.size());
    for (const auto& row : experiment.preferred_orientation) {
        put_name(out, row->structure_id.value());
        put_parameter(out, row->march_r, scope);
        put_parameter(out, row->march_random_fract, scope);
        put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_h)));
        put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_k)));
        put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_l)));
    }
}

// ADR-0129: each phase's broadening row, its model tokens and axis select the model; then the
// coefficients by structure and label.
template<class Output>
void put_microstructure(Output& out, const ExperimentBase& experiment, Scope scope) {
    put_u64(out, experiment.sample_broadening.size());
    for (const auto& row : experiment.sample_broadening) {
        put_name(out, row->structure_id.value());
        for (const auto* token : {&row->size_model, &row->ellipsoid_basis, &row->axial_form,
                                  &row->strain_model}) {
            put_text(out, token->value());
        }
        for (const int index : {row->axis_h.get(), row->axis_k.get(), row->axis_l.get()}) {
            put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(index)));
        }
        for (const Parameter* parameter : row->parameters()) {
            put_parameter(out, *parameter, scope);
        }
    }
    put_u64(out, experiment.microstructure_shape.size());
    for (const auto& row : experiment.microstructure_shape) {
        put_name(out, row->structure_id.value());
        put_text(out, row->shape.value());
        put_text(out, row->shape_axis.value());
        for (const Parameter* parameter : row->parameters()) {
            put_parameter(out, *parameter, scope);
        }
    }
    const auto coefficients = [&](const auto& rows) {
        put_u64(out, rows.size());
        for (const auto& row : rows) {
            put_name(out, row->structure_id.value());
            put_text(out, row->label.value());
            put_parameter(out, row->value, scope);
        }
    };
    coefficients(experiment.size_coefficients);
    coefficients(experiment.strain_coefficients);
}

// The scattering-source selectors choose the form factors, dispersion and scattering
// lengths a calculation reads.
template<class Output>
void put_scattering_sources(Output& out, const ExperimentBase& experiment) {
    for (const auto* selector : {&experiment.xray_form_factor, &experiment.xray_dispersion,
                                 &experiment.neutron_scattering_length}) {
        out += selector->has_value() ? 'S' : '-';
        if (selector->has_value()) put_text(out, **selector);
    }
}

// The four typed axes and all seven CW fields are part of the calculation-affecting source
// state, so they are fingerprinted — a TOF handle whose source is mutated CW-ward (a beam-mode
// flip or any CW field write) is DETECTED as a stale source rather than continuing on stale
// TOF engine state. Presence is encoded distinctly from every value, so engaging an axis at
// its default is still a detected mutation.
template<class Output>
void put_experiment_axes(Output& out, const ExperimentBase& experiment) {
    const auto put_axis = [&out](const auto& axis) {
        out += axis ? 'A' : '-';
        if (axis) put_text(out, token(*axis));
    };
    put_axis(experiment.experiment_type.sample_form);
    put_axis(experiment.experiment_type.beam_mode);
    put_axis(experiment.experiment_type.radiation_probe);
    put_axis(experiment.experiment_type.scattering_type);
}

// The constant-wavelength widths, mixing and asymmetry, then the storage term.
template<class Output>
void put_constant_wavelength_peak(Output& out, const ExperimentBase& experiment, Scope scope) {
    put_optional_parameter(out, experiment.peak.broad_gauss_u, scope);
    put_optional_parameter(out, experiment.peak.broad_gauss_v, scope);
    put_optional_parameter(out, experiment.peak.broad_gauss_w, scope);
    put_optional_parameter(out, experiment.peak.broad_lorentz_x, scope);
    put_optional_parameter(out, experiment.peak.broad_lorentz_y, scope);
    // Z only when it differs from none (a fixed 0), so a project without Z encodes as before.
    if (const OptionalParameter& z = experiment.peak.broad_lorentz_z; z && in_use(*z)) {
        put_optional_parameter(out, z, scope);
    }
    put_optional_parameter(out, experiment.peak.mixing_eta_0, scope);
    put_optional_parameter(out, experiment.peak.mixing_eta_1, scope);
    put_optional_parameter(out, experiment.peak.asym_fcj_1, scope);
    put_optional_parameter(out, experiment.peak.asym_fcj_2, scope);
    put_optional_parameter(out, experiment.peak.asym_beba_a0, scope);
    put_optional_parameter(out, experiment.peak.asym_beba_b0, scope);
    put_optional_parameter(out, experiment.peak.asym_beba_a1, scope);
    put_optional_parameter(out, experiment.peak.asym_beba_b1, scope);
    put_optional_parameter(out, experiment.peak.asym_beba_limit, scope);
    // Written only when declared, so every other experiment's encoding stays as it was; the tag
    // differs from the next field's 'P' or '-'.
    if (experiment.peak.storage_kappa) {
        out += 'K';
        put_parameter(out, *experiment.peak.storage_kappa, scope);
    }
}

// Each link's structure, and whether it takes part (written only when it can differ from
// the one link of a single-phase experiment).
template<class Output>
void put_phase_names(Output& out, const ExperimentBase& experiment) {
    for (const auto& link : experiment.linked_structures) {
        if constexpr (kModelOnly<Output>) {
            if (!link->enabled.get()) continue;
        }
        put_name(out, link->structure_id.value());
        if constexpr (!kModelOnly<Output>) {
            if (experiment.linked_structures.size() > 1 || !link->enabled.get()) {
                put_text(out, link->enabled.get() ? "enabled" : "disabled");
            }
        }
    }
}

template<class Output>
void put_excluded_regions(Output& out, const ExperimentBase& experiment) {
    put_u64(out, experiment.excluded_regions.size());
    for (const auto& region : experiment.excluded_regions) {
        put_text(out, region->id.value());
        put_double(out, region->first);
        put_double(out, region->second);
        // A single crystal's axis; a powder's is empty and leaves its encoding as it was.
        if (!region->axis.value().empty()) {
            put_text(out, region->axis.value());
        }
    }
}

// ADR-0129: the TCH Z, the crossover items and the corrections, each by its tag; none adds nothing.
template<class Output>
void put_resolution_items(Output& out, const ExperimentBase& experiment, Scope scope) {
    const auto put_resolution_slots = [&](const auto& slots, const auto& owner) {
        for (const auto& slot : slots) {
            if (!(owner.*slot.field)) continue;
            out += 'Z';
            put_text(out, slot.tag);
            put_parameter(out, *(owner.*slot.field), scope);
        }
    };
    put_resolution_slots(detail::peak_resolution_slots(), experiment.peak);
    put_resolution_slots(detail::instrument_resolution_slots(), experiment.instrument);
}

// ADR-0129: the width laws, the resolution table and the TOF calibration law; the defaults add nothing.
template<class Output>
void put_width_laws(Output& out, const ExperimentBase& experiment) {
    if (experiment.peak.gauss_law != "tan_theta" || experiment.peak.lorentz_law != "tan_theta" || experiment.peak.resolution_kind != "law" ||
        experiment.instrument.calib_d_to_tof_law != "polynomial" || !experiment.peak_table.empty()) {
        out += 'R';
        put_text(out, experiment.peak.gauss_law);
        put_text(out, experiment.peak.lorentz_law);
        put_text(out, experiment.peak.resolution_kind);
        put_text(out, experiment.instrument.calib_d_to_tof_law);
        put_u64(out, experiment.peak_table.size());
        for (const auto& row : experiment.peak_table) {
            put_text(out, row->id.value());
            for (const auto* cell : {&row->two_theta, &row->d_spacing, &row->broad_gauss_fwhm, &row->broad_gauss_variance,
                                     &row->broad_lorentz_fwhm, &row->rise_alpha, &row->decay_beta, &row->centre_shift}) {
                put_double(out, *cell);
            }
        }
    }
}

// The extracted intensities a Le Bail or Pawley structure is calculated with (edi ADR-0114); none adds nothing.
template<class Output>
void put_extracted_intensities(Output& out, const ExperimentBase& experiment, Scope scope) {
    if (!experiment.extracted_intensities.empty()) {
        out += 'I';
        put_u64(out, experiment.extracted_intensities.size());
        for (const auto& row : experiment.extracted_intensities) {
            put_name(out, row->structure_id.value());
            put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_h.get())));
            put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_k.get())));
            put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_l.get())));
            put_parameter(out, row->f_squared, scope);
        }
    }
}

// FullProf's special reflections; none adds nothing.
template<class Output>
void put_special_reflections(Output& out, const ExperimentBase& experiment, Scope scope) {
    if (!experiment.special_reflections.empty()) {
        out += 'S';
        put_u64(out, experiment.special_reflections.size());
        for (const auto& row : experiment.special_reflections) {
            put_name(out, row->structure_id.value());
            put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_h.get())));
            put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_k.get())));
            put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_l.get())));
            put_parameter(out, row->broad_gauss_sigma_0, scope);
            put_parameter(out, row->broad_lorentz_gamma_0, scope);
            put_parameter(out, row->calib_d_to_tof_offset, scope);
        }
    }
}

// ADR-0040: in auto mode the estimate settings decide the points a calculation uses, so they are its
// inputs; what the points came from (the two digests) is not.
template<class Output>
void put_background_estimate(Output& out, const ExperimentBase& experiment) {
    put_text(out, experiment.background_estimate_mode.value_or(""));
    put_text(out, experiment.background_estimate_method.value_or(""));
    for (const std::optional<double>* value :
         {&experiment.background_estimate_width, &experiment.background_estimate_smoothness}) {
        out += value->has_value() ? 'G' : '-';
        if (value->has_value()) {
            put_double(out, **value);
        }
    }
    put_u64(out, static_cast<std::uint64_t>(experiment.background_estimate_n_points.value_or(0)));
    out += experiment.background_estimate_tolerance.has_value() ? 'G' : '-';
    if (experiment.background_estimate_tolerance.has_value()) {
        put_double(out, *experiment.background_estimate_tolerance);
    }
    put_text(out, experiment.background_estimate_in_peaks.value_or(""));
    put_text(out, experiment.background_estimate_use_model.value_or(""));
    put_u64(out, static_cast<std::uint64_t>(experiment.background_estimate_max_terms.value_or(0)));
}

template<class Output>
void put_reflection_choice(Output& out, const ExperimentBase& experiment, Scope scope) {
    // A single crystal's observed threshold (edi ADR-0050): it changes the observed counts and R(gt), never a
    // calculated value, so it is no calculation input.
    if (scope == Scope::Everything) {
        out += experiment.reflns_threshold_sigma.has_value() ? 'G' : '-';
        if (experiment.reflns_threshold_sigma.has_value()) {
            put_double(out, *experiment.reflns_threshold_sigma);
        }
        put_text(out, experiment.reflns_threshold_basis.value_or(""));
    }
    // Which reflections a single crystal's fit uses: not a calculated value either, and written only when declared.
    if (scope == Scope::Everything) {
        if (experiment.reflns_merge.has_value()) {
            out += 'M';
            put_text(out, *experiment.reflns_merge);
        }
        if (experiment.reflns_absences.has_value()) {
            out += 'A';
            put_text(out, *experiment.reflns_absences);
        }
        if (!experiment.excluded_reflections.empty()) {
            out += 'X';
            put_u64(out, experiment.excluded_reflections.size());
            for (const auto& row : experiment.excluded_reflections) {
                put_text(out, row->id.value());
                put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_h.get())));
                put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_k.get())));
                put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(row->index_l.get())));
            }
        }
    }
}

template<class Output>
void put_experiment(Output& out, const ExperimentBase& experiment, Scope scope) {
    for (const auto& slot : detail::kPeakSlots) {
        put_text(out, slot.first);
        put_parameter(out, slot.second(const_cast<ExperimentBase&>(experiment)), scope);
    }
    put_parameter(out, experiment.instrument.calib_d_to_tof_offset, scope);
    put_parameter(out, experiment.instrument.calib_d_to_tof_linear, scope);
    put_parameter(out, experiment.instrument.calib_d_to_tof_quadratic, scope);
    put_parameter(out, experiment.instrument.calib_d_to_tof_reciprocal, scope);
    put_phase_scales(out, experiment, scope);
    put_background(out, experiment, scope);
    put_parameter(out, experiment.instrument.setup_twotheta_bank, scope);
    put_double(out, experiment.peak.cutoff_fwhm);
    put_optional_parameter(out, experiment.absorption.abscor1, scope);
    put_optional_parameter(out, experiment.absorption.mu_r, scope);  // The CW body
    // The declared surface roughness model and its two parameters; none adds nothing.
    if (const SurfaceRoughnessBase& roughness = experiment.surface_roughness; roughness.type && roughness.declared()) {
        const bool suortti = *roughness.type == "suortti";
        put_text(out, *roughness.type);
        put_optional_parameter(out, suortti ? roughness.suortti_a : roughness.pitschke_a, scope);
        put_optional_parameter(out, suortti ? roughness.suortti_b : roughness.pitschke_b, scope);
    }
    put_single_crystal(out, experiment, scope);
    put_preferred_orientation(out, experiment, scope);
    put_microstructure(out, experiment, scope);
    out += experiment.absorption.type ? 'T' : '-';
    if (experiment.absorption.type) put_text(out, *experiment.absorption.type);
    put_name(out, experiment.name.value());
    put_scattering_sources(out, experiment);
    out += experiment.peak.type ? 'P' : '-';
    if (experiment.peak.type) put_text(out, *experiment.peak.type);
    put_experiment_axes(out, experiment);
    put_constant_wavelength_peak(out, experiment, scope);
    put_optional_parameter(out, experiment.instrument.setup_wavelength, scope);
    put_optional_parameter(out, experiment.instrument.calib_twotheta_offset, scope);
    put_optional_parameter(out, experiment.instrument.calib_sample_displacement, scope);
    put_optional_parameter(out, experiment.instrument.calib_sample_transparency, scope);
    put_optional_parameter(out, experiment.instrument.setup_polarization_coefficient, scope);
    put_optional_parameter(out, experiment.instrument.setup_monochromator_twotheta, scope);
    put_optional_parameter(out, experiment.instrument.setup_wavelength_2, scope);
    put_optional_parameter(out, experiment.instrument.setup_wavelength_2_to_1_ratio, scope);
    put_phase_names(out, experiment);
    if (scope == Scope::Everything) {
        put_double(out, experiment.dataset_weight);  // joint-fit weighting, never a calculation input
    }
    if constexpr (!kModelOnly<Output>) put_excluded_regions(out, experiment);
    put_resolution_items(out, experiment, scope);
    put_width_laws(out, experiment);
    if constexpr (!kModelOnly<Output>) put_extracted_intensities(out, experiment, scope);  // the fit's own result
    put_special_reflections(out, experiment, scope);
    if constexpr (!kModelOnly<Output>) put_background_estimate(out, experiment);  // its points tell
    // A simulated single crystal's resolution limit decides which reflections it calculates.
    // Written only when declared, so every other experiment's encoding stays as it was.
    if (experiment.sin_theta_over_lambda_max.has_value()) {
        out += 'S';
        put_double(out, *experiment.sin_theta_over_lambda_max);
    }
    put_reflection_choice(out, experiment, scope);
    // `ExperimentBase::data` is DELIBERATELY NOT ENCODED: the encoding fingerprints the
    // model content, and embedded data alters nothing a forward calculation computes.
}

// The bond cutoffs, presence included (an unset one and its default are different models: only a
// declared one is saved).
template<class Output>
void put_geom(Output& out, const Geom& geom) {
    for (const std::optional<double>* value :
         {&geom.min_bond_distance_cutoff.get(), &geom.bond_distance_inc.get()}) {
        out += value->has_value() ? 'G' : '-';
        if (value->has_value()) {
            put_double(out, **value);
        }
    }
    // The per-pair bond rules, only when declared, so a structure without any encodes as before.
    if (!geom.bond_rules->empty()) {
        out += 'R';
        put_u64(out, geom.bond_rules->size());
        for (const auto& [pair, rule] : geom.bond_rules.get()) {  // std::map: key-ordered
            put_text(out, pair.first);
            put_text(out, pair.second);
            put_double(out, rule.min_distance);
            put_double(out, rule.max_distance);
            out += rule.enabled ? 'T' : 'F';
        }
    }
}

// A geometry input with the identity of its last write. The identity alone would do: no two
// writes share one. The value stays in the encoding so that it reads as what it is.
template<class Output>
void put_written(Output& out, const detail::Written<double>& field) {
    put_double(out, field.get());
    put_u64(out, field.written());
}
template<class Output>
void put_written(Output& out, const detail::WrittenText& field) {
    put_text(out, field.value());
    put_u64(out, field.written());
}

// The magnetic description's text (edi ADR-0078): every category crysta reads.
template<class Output>
void put_magnetic(Output& out, const MagneticDescription& magnetic) {
    const auto pairs = [&out](const std::vector<std::pair<std::string, std::string>>& rows) {
        put_u64(out, rows.size());
        for (const auto& [id, text] : rows) {
            put_text(out, id);
            put_text(out, text);
        }
    };
    pairs(magnetic.operations);
    pairs(magnetic.centerings);
    pairs(magnetic.propagation_vectors);
    put_text(out, magnetic.parent.name_h_m_alt);
    put_text(out, magnetic.parent.it_number);
    put_text(out, magnetic.parent.transform_pp_abc);
    put_text(out, magnetic.parent.child_transform_pp_abc);
    if (!magnetic.k_selection.empty() || !magnetic.irrep_rows.empty()) {
        put_text(out, "k_selection");
        put_text(out, magnetic.k_selection.admits);
        put_u64(out, magnetic.irrep_rows.size());
        for (const auto& [id, row] : magnetic.irrep_rows) {
            put_text(out, id);
            put_text(out, row.dimension);
            put_text(out, row.small_dimension);
            put_text(out, row.direction_type);
            put_text(out, row.action);
            put_text(out, row.modes_number);
            put_text(out, row.presence);
            put_text(out, row.direction);
        }
    }
    // Given form-factor coefficients are calculation inputs; a structure without them keeps its bytes.
    if (!magnetic.radial_coefficients.empty()) {
        put_text(out, "atom_type_scat");
        put_u64(out, magnetic.radial_coefficients.size());
        for (const auto& [symbol, given] : magnetic.radial_coefficients) {
            put_text(out, symbol);
            for (const std::string& value : given.values) put_text(out, value);
        }
    }
}

template<class Output>
void put_structure(Output& out, const Structure& structure, Scope scope) {
    put_name(out, structure.name.value());
    put_text(out, structure.space_group.name_h_m);
    // The code changes the resolved setting
    put_text(out, structure.space_group.coord_system_code);
    // The number says the symbol again, and may be filled in later.
    if constexpr (kModelOnly<Output>) {
        out += '-';
    } else {
        out += structure.space_group.it_number ? 'N' : '-';
        if (structure.space_group.it_number) {
            put_u64(out, static_cast<std::uint64_t>(static_cast<std::int64_t>(*structure.space_group.it_number)));
        }
    }
    const auto& declared_companions = structure.fixed_target_uncertainty_companions;
    const bool companions = scope == Scope::Everything && !declared_companions.empty();
    if (companions) {
        out += 'U';
        put_u64(out, declared_companions.size());
        for (const auto& tag : declared_companions) put_text(out, tag);
    }
    for (const Parameter* cell :
         {&structure.cell.length_a, &structure.cell.length_b, &structure.cell.length_c,
          &structure.cell.angle_alpha, &structure.cell.angle_beta, &structure.cell.angle_gamma}) {
        put_parameter(out, *cell, scope, companions);
    }
    put_u64(out, structure.atom_sites.size());
    for (const auto& site_item : structure.atom_sites) {
        const AtomSite& site = *site_item;
        put_name(out, site.id.value());
        put_text(out, site.type_symbol);
        if constexpr (!kModelOnly<Output>) put_text(out, site.wyckoff_letter);  // the coordinates and the symbol give it
        put_text(out, site.adp_type);  // An input of F and the pattern
        put_parameter(out, site.fract_x, scope, companions);
        put_parameter(out, site.fract_y, scope, companions);
        put_parameter(out, site.fract_z, scope, companions);
        put_parameter(out, site.occupancy, scope, companions);
        put_parameter(out, site.adp_iso, scope);
    }
    // The anisotropic sites' tensors: an input of F and the pattern.
    put_u64(out, structure.atom_site_aniso.size());
    for (const auto& tensor_item : structure.atom_site_aniso) {
        AtomSiteAniso& tensor = *tensor_item;
        put_name(out, tensor.id.value());
        for (const Parameter* component : {&tensor.adp_11, &tensor.adp_22, &tensor.adp_33, &tensor.adp_12, &tensor.adp_13, &tensor.adp_23}) {
            put_parameter(out, *component, scope);
        }
    }
    // The magnetic description and moments: inputs of the magnetic intensity (edi ADR-0078). A
    // structure without them adds nothing, so its identity is unchanged.
    if (!structure.atom_site_moment.empty() || !static_cast<const MagneticDescription&>(structure.magnetic).empty()) {
        put_magnetic(out, structure.magnetic);
        put_u64(out, structure.atom_site_moment.size());
        for (const auto& moment_item : structure.atom_site_moment) {
            AtomSiteMoment& moment = *moment_item;
            put_name(out, moment.id.value());
            for (const Parameter* component : moment.parameters()) {
                put_parameter(out, *component, scope);
            }
            if (moment.spherical_form.get()) {  // a spherical moment's own parameters; absent for every other row
                put_text(out, "spherical");
                for (const Parameter* value : moment.spherical_parameters()) put_parameter(out, *value, scope);
            }
        }
    }
    // The magnetic form factors, an input of the magnetic intensity; none adds nothing.
    if (!structure.magnetic_form_factors.empty()) {
        put_u64(out, structure.magnetic_form_factors.size());
        for (const auto& row_item : structure.magnetic_form_factors) {
            MagneticFormFactor& row = *row_item;
            put_text(out, row.id.value());
            put_text(out, row.ion.value());
            put_text(out, row.approximation.value());
            for (const Parameter* coefficient : row.parameters()) {
                put_parameter(out, *coefficient, scope);
            }
        }
    }
    // A Mode-based structure's amplitudes, which move its values; none adds nothing.
    if (!structure.mode_amplitudes.empty()) {
        put_u64(out, structure.mode_amplitudes.size());
        for (const auto& row_item : structure.mode_amplitudes) {
            put_text(out, row_item->id.value());
            put_parameter(out, row_item->value, scope);
        }
    }
    put_u64(out, structure.scattering_lengths_fm.size());
    for (const auto& entry : structure.scattering_lengths_fm) {  // std::map: key-ordered
        put_text(out, entry.first);
        put_double(out, entry.second);
    }
    // How the intensities are calculated (edi ADR-0114), an input of the pattern; Rietveld adds nothing, so a
    // Rietveld structure's identity is unchanged.
    if (!structure.calc_method.empty()) {
        out += 'C';
        put_text(out, structure.calc_method.value());
    }
    // `geom` is model state a save persists, but no pattern or reflection reads a bond cutoff,
    // so it is not a CALCULATION input (crysta's computed-input table agrees).
    if (scope == Scope::Everything) {
        if (!structure.mode_families.empty()) {
            out += 'M';
            put_u64(out, structure.mode_families.size());
            for (const auto& family : structure.mode_families) put_text(out, family);
        }
        put_geom(out, structure.geom);
    }
}

}  // namespace

namespace detail {

std::string canonical_encoding(const Project& project) {
    std::string out;
    out.reserve(4096);
    // TOTAL over the PLURAL storage — count-prefixed, so an emptied collection is encoded
    // state (a detectable mutation), never a throw from a singular view.
    put_u64(out, project.structures.size());
    for (const auto& structure_item : project.structures) {
        put_structure(out, *structure_item, Scope::Everything);
    }
    put_u64(out, project.experiments.size());
    for (const auto& experiment_item : project.experiments) {
        put_experiment(out, *experiment_item, Scope::Everything);
    }
    put_text(out, project.fitting_mode);
    out += project.refine_ls_threshold_sigma.has_value() ? 'G' : '-';
    if (project.refine_ls_threshold_sigma.has_value()) {
        put_double(out, *project.refine_ls_threshold_sigma);
    }
    // The declared scan block is fit-relevant state exactly as the mode is — two sequential
    // projects differing only in data_dir/pattern/order/extract rules must never share an
    // encoding.
    put_text(out, project.sequential_fit.data_dir);
    put_text(out, project.sequential_fit.file_pattern);
    put_text(out, project.sequential_fit.reverse ? "1" : "0");
    put_u64(out, project.sequential_fit.extract.size());
    for (const auto& rule : project.sequential_fit.extract) {
        put_text(out, rule->id.value());
        put_text(out, rule->target);
        put_text(out, rule->pattern);
        put_text(out, rule->required ? "1" : "0");
    }
    // A series of joint fits' patterns are fit-relevant as the scan's own pattern is; a project
    // without them encodes exactly as before.
    if (!project.sequential_fit.experiments.empty()) {
        put_u64(out, project.sequential_fit.experiments.size());
        for (const auto& member : project.sequential_fit.experiments) {
            put_text(out, member->experiment_id.value());
            put_text(out, member->file_pattern);
        }
    }
    return out;
}

template<class Output>
void geometry_inputs_write(Output& out, const Structure& structure) {
    // Crysta's geometry inputs and no other field: the space group, the six cell values, the site
    // rows with each site's id, type symbol, Wyckoff letter, ADP type, coordinates, occupancy and
    // ADP, and `geom`. The letter is one because a geometry read applies the relations, and the
    // letter selects a site's symmetry relation. The structure's name and its scattering lengths are
    // pattern inputs only, so put_structure is not reused here: a write to one of them must leave
    // the geometry current.
    //
    // Each input is encoded with the identity of its last write. Every one of them records its
    // own writes — a parameter's value, a text field, a site's id, `geom`'s two values, and the
    // site collection through its generation — so an equal-value assignment, a self-assignment,
    // a whole-object assignment, and removing a row and adding the same object back each leave a
    // different encoding. No object identity is encoded: an object's identity also renews on
    // writes to its non-input fields.
    out.clear();
    put_written(out, structure.space_group.name_h_m);
    put_written(out, structure.space_group.coord_system_code);
    for (const Parameter* cell :
         {&structure.cell.length_a, &structure.cell.length_b, &structure.cell.length_c,
          &structure.cell.angle_alpha, &structure.cell.angle_beta, &structure.cell.angle_gamma}) {
        put_written(out, cell->value);
    }
    put_u64(out, structure.atom_sites.size());
    put_u64(out, structure.atom_sites.generation());
    for (const auto& site_item : structure.atom_sites) {
        const AtomSite& site = *site_item;
        put_text(out, site.id.value());
        put_u64(out, site.id.written());
        put_written(out, site.type_symbol);
        put_written(out, site.wyckoff_letter);
        put_written(out, site.adp_type);
        for (const Parameter* value :
             {&site.fract_x, &site.fract_y, &site.fract_z, &site.occupancy, &site.adp_iso}) {
            put_written(out, value->value);
        }
    }
    // The tensors are geometry inputs too: the app's ellipsoids are drawn from them.
    put_u64(out, structure.atom_site_aniso.size());
    put_u64(out, structure.atom_site_aniso.generation());
    for (const auto& tensor_item : structure.atom_site_aniso) {
        AtomSiteAniso& tensor = *tensor_item;
        put_text(out, tensor.id.value());
        put_u64(out, tensor.id.written());
        for (const Parameter* component : {&tensor.adp_11, &tensor.adp_22, &tensor.adp_33, &tensor.adp_12, &tensor.adp_13, &tensor.adp_23}) {
            put_written(out, component->value);
        }
    }
    // The moments are geometry inputs: the app draws the moments in the cell (edi ADR-0078).
    if (!structure.atom_site_moment.empty() || !static_cast<const MagneticDescription&>(structure.magnetic).empty()) {
        put_magnetic(out, structure.magnetic);
        put_u64(out, structure.magnetic.written());
        put_u64(out, structure.atom_site_moment.size());
        put_u64(out, structure.atom_site_moment.generation());
        for (const auto& moment_item : structure.atom_site_moment) {
            AtomSiteMoment& moment = *moment_item;
            put_text(out, moment.id.value());
            put_u64(out, moment.id.written());
            for (const Parameter* component : moment.parameters()) {
                put_written(out, component->value);
            }
        }
    }
    // A form factor's ion is checked with the structure, so it is a geometry input as crysta records.
    if (!structure.magnetic_form_factors.empty()) {
        put_u64(out, structure.magnetic_form_factors.size());
        put_u64(out, structure.magnetic_form_factors.generation());
        for (const auto& row_item : structure.magnetic_form_factors) {
            MagneticFormFactor& row = *row_item;
            put_text(out, row.id.value());
            put_u64(out, row.id.written());
            put_text(out, row.ion.value());
            put_u64(out, row.ion.written());
            put_text(out, row.approximation.value());
            put_u64(out, row.approximation.written());
            for (const Parameter* coefficient : row.parameters()) {
                put_written(out, coefficient->value);
            }
        }
    }
    // The amplitudes move the atoms and the cell.
    if (!structure.mode_amplitudes.empty()) {
        put_u64(out, structure.mode_amplitudes.size());
        put_u64(out, structure.mode_amplitudes.generation());
        for (const auto& row_item : structure.mode_amplitudes) {
            put_text(out, row_item->id.value());
            put_u64(out, row_item->id.written());
            put_written(out, row_item->value.value);
        }
    }
    put_geom(out, structure.geom);
    put_u64(out, structure.geom.min_bond_distance_cutoff.written());
    put_u64(out, structure.geom.bond_distance_inc.written());
    if (!structure.geom.bond_rules->empty()) put_u64(out, structure.geom.bond_rules.written());

}

void geometry_inputs_into(std::string& out, const Structure& structure) { geometry_inputs_write(out, structure); }
std::size_t geometry_inputs_size(const Structure& structure, std::size_t limit) {
    EncodingSize out(limit); geometry_inputs_write(out, structure); return out.size();
}

std::string geometry_inputs(const Structure& structure) {
    std::string out;
    out.reserve(1024);
    geometry_inputs_into(out, structure);
    return out;
}

std::string conversion_text(const Structure& structure) {
    std::string out;
    out.reserve(4096);
    put_structure(out, structure, Scope::Everything);
    // What the stale-source encoding leaves out.
    const auto put_number = [&out](const std::optional<double>& value) {
        out += value.has_value() ? 'V' : '-';
        if (value.has_value()) put_double(out, *value);
    };
    const auto put_uncertainty = [&](const Uncertainty& state) {
        if (state.is_unknown()) out += '?';
        put_number(state.number());
    };
    const auto put_state = [&](const Parameter& parameter) {
        put_uncertainty(parameter.uncertainty.get());
        put_number(parameter.start_value.get());
        put_uncertainty(parameter.start_uncertainty.get());
        put_u64(out, static_cast<std::uint64_t>(parameter.dependence));
    };
    const Cell& cell = structure.cell;
    for (const Parameter* value : {&cell.length_a, &cell.length_b, &cell.length_c, &cell.angle_alpha, &cell.angle_beta,
                                   &cell.angle_gamma}) {
        put_state(*value);
    }
    for (const auto& site : structure.atom_sites) {
        put_text(out, site->signed_site_symmetry.value());
        for (const Parameter* value : {&site->fract_x, &site->fract_y, &site->fract_z, &site->occupancy, &site->adp_iso}) {
            put_state(*value);
        }
    }
    for (const auto& tensor : structure.atom_site_aniso) {
        for (const Parameter* value : {&tensor->adp_11, &tensor->adp_22, &tensor->adp_33, &tensor->adp_12, &tensor->adp_13,
                                       &tensor->adp_23}) {
            put_state(*value);
        }
    }
    put_u64(out, structure.atom_site_moment.size());
    for (const auto& moment : structure.atom_site_moment) {
        put_text(out, moment->symmform.value());
        out += moment->spherical_form.get() ? 'S' : '-';
        for (const Parameter* value : {&moment->crystalaxis_x, &moment->crystalaxis_y, &moment->crystalaxis_z,
                                       &moment->spherical_modulus, &moment->spherical_polar, &moment->spherical_azimuthal}) {
            put_state(*value);
        }
    }
    for (const auto& row : structure.magnetic_form_factors) {
        for (const Parameter* value : {&row->j2_coefficient, &row->j4_coefficient, &row->j6_coefficient}) put_state(*value);
    }
    for (const auto& row : structure.mode_amplitudes) put_state(row->value);
    put_u64(out, structure.fixed_target_uncertainty_companions.size());
    for (const std::string& tag : structure.fixed_target_uncertainty_companions) put_text(out, tag);
    out += structure.preserve_crystal_identity ? 'P' : '-';
    return out;
}

template<class Output>
void calculation_inputs_write(Output& out, const ItemVec<Structure>& structures,
                             const ExperimentBase& experiment, Scope scope = Scope::CalculationInputs) {
    out.clear();
    put_u64(out, structures.size());
    for (const auto& structure_item : structures) {
        put_structure(out, *structure_item, scope);
    }
    put_experiment(out, experiment, scope);
    out += experiment.calculation_only ? 'C' : 'M';
    // The data node: its grid is the calculation's grid (crysta: `PdDataBase.grid`), and its
    // measured intensities and uncertainties are part of the `_data` category the computed columns
    // sit in, so a write to them is a write to that category (conservative). The arrays go in as
    // their bytes, in one append each, after their length. Two encodings are still equal exactly
    // when every number has the same bit
    // pattern (-0.0 vs 0.0 and NaN payloads distinguish); one snprintf per number cost 18 ms per
    // encoding at 50 000 points, on the thread that publishes a calculation. Compared in memory
    // only, never saved.
    const auto put_values = [&out](const std::vector<double>& values) {
        put_u64(out, values.size());
        if (values.size() > std::numeric_limits<std::size_t>::max() / sizeof(double))
            throw std::length_error("Scientific column size overflows");
        out.append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(double));
    };
    out += experiment.data ? 'D' : '-';
    if (experiment.data) {
        for (const auto* axis : {&experiment.data->two_theta, &experiment.data->time_of_flight}) {
            out += axis->has_value() ? 'A' : '-';
            if (axis->has_value()) {
                put_values(**axis);
            }
        }
        put_values(experiment.data->intensity_meas);
        put_values(experiment.data->intensity_meas_su);
    }
    if (scope == Scope::CalculationValues) return;
    // Identities: every object's epoch, so replacing a structure, a row, a category or
    // the data node, or assigning one whole, is a write even when every value is equal.
    for (const auto& structure_item : structures) {
        const Structure& structure = *structure_item;
        put_u64(out, structure.epoch.value());
        put_u64(out, structure.cell.epoch.value());
        put_u64(out, structure.space_group.epoch.value());
        for (const auto& site : structure.atom_sites) {
            put_u64(out, site->epoch.value());
        }
        for (const auto& tensor : structure.atom_site_aniso) {
            put_u64(out, tensor->epoch.value());
        }
    }
    for (const std::uint64_t epoch :
         {experiment.epoch.value(), experiment.experiment_type.epoch.value(),
          experiment.peak.epoch.value(), experiment.instrument.epoch.value()}) {
        put_u64(out, epoch);
    }
    for (const auto& link : experiment.linked_structures) {
        put_u64(out, link->epoch.value());
    }
    put_u64(out, experiment.absorption.epoch.value());
    // None adds nothing, as in the values above.
    if (experiment.surface_roughness.declared()) put_u64(out, experiment.surface_roughness.epoch.value());
    put_u64(out, experiment.extinction.epoch.value());
    for (const auto& point : experiment.background) {
        put_u64(out, point->epoch.value());
    }
    for (const auto& term : experiment.background_terms) {
        put_u64(out, term->epoch.value());
    }
    for (const auto& row : experiment.preferred_orientation) {
        put_u64(out, row->epoch.value());
    }
    for (const auto& row : experiment.sample_broadening) {
        put_u64(out, row->epoch.value());
    }
    for (const auto& row : experiment.microstructure_shape) {
        put_u64(out, row->epoch.value());
    }
    for (const auto& row : experiment.size_coefficients) {
        put_u64(out, row->epoch.value());
    }
    for (const auto& row : experiment.strain_coefficients) {
        put_u64(out, row->epoch.value());
    }
    for (const auto& row : experiment.special_reflections) {
        put_u64(out, row->epoch.value());
    }
    if (experiment.data) {
        put_u64(out, experiment.data->epoch.value());
        put_u64(out, experiment.data->written.value());
    }

}


void calculation_inputs_into(std::string& out, const ItemVec<Structure>& structures, const ExperimentBase& experiment) {
    calculation_inputs_write(out, structures, experiment);
}
std::size_t calculation_inputs_size(const ItemVec<Structure>& structures, const ExperimentBase& experiment, std::size_t limit) {
    EncodingSize out(limit); calculation_inputs_write(out, structures, experiment); return out.size();
}

std::string calculation_values(const ItemVec<Structure>& structures, const ExperimentBase& experiment) {
    std::string out;
    calculation_inputs_write(out, structures, experiment, Scope::CalculationValues);
    return out;
}

FittedModel fitted_model(const Project& project, const std::vector<std::size_t>& experiments) {
    FittedModel model;
    ModelText out(model);
    std::set<const Structure*> used;
    for (const std::size_t index : experiments)
        for (const auto& link : project.experiments[index]->linked_structures)
            for (const auto& structure : project.structures)
                if (link->enabled.get() && links_structure(*project.experiments[index], *link, structure->name.value())) used.insert(&*structure);
    for (const auto& structure : project.structures)
        if (used.contains(&*structure)) put_structure(out, *structure, Scope::CalculationValues);
    for (const std::size_t index : experiments) put_experiment(out, *project.experiments[index], Scope::CalculationValues);
    return model;
}

std::string calculation_inputs(const ItemVec<Structure>& structures, const ExperimentBase& experiment) {
    std::string out;
    out.reserve(4096);
    calculation_inputs_into(out, structures, experiment);
    return out;
}

std::string relation_inputs(const ItemVec<ParameterAlias>& aliases,
                            const ItemVec<ParameterConstraint>& constraints) {
    return relation_inputs(aliases, constraints, nullptr);
}
template<class Output>
void relation_inputs_write(Output& out, const ItemVec<ParameterAlias>& aliases,
                           const ItemVec<ParameterConstraint>& constraints, std::vector<RelationValueSlot>* values) {
    if (values) { values->clear(); values->reserve(aliases.size()); }
    out.clear();
    put_u64(out, aliases.generation());
    put_u64(out, aliases.size());
    for (const auto& alias : aliases) {
        put_text(out, alias->id.value());
        put_written(out, alias->parameter_unique_name);
    }
    put_u64(out, constraints.generation());
    put_u64(out, constraints.size());
    for (const auto& constraint : constraints) {
        put_text(out, constraint->id.value());
        put_written(out, constraint->expression);
        put_u64(out, constraint->enabled.get() ? 1 : 0);
        put_u64(out, constraint->enabled.written());
    }
    // An expression reads only aliases, so the parameters they name are every source a relation has,
    // in any block or bank. Each one's value and last write are inputs of whatever the relations reach.
    if (const Project* project = aliases.host(); project != nullptr && !aliases.empty()) {
        std::map<std::string, const Parameter*> by_name;
        for (const NamedParameter& named : named_parameters(*project)) {
            by_name.emplace(named.unique_name, named.parameter);
        }
        for (const auto& alias : aliases) {
            const auto found = by_name.find(alias->parameter_unique_name.value());
            put_u64(out, found != by_name.end() ? 1 : 0);
            if (found != by_name.end()) {
                if (values) values->push_back({found->second, out.size()});
                put_written(out, found->second->value);
            }
        }
    }
}

std::string relation_values(const ItemVec<ParameterAlias>& aliases, const ItemVec<ParameterConstraint>& constraints) {
    std::string out;
    put_u64(out, aliases.size());
    for (const auto& alias : aliases) {
        put_text(out, alias->id.value());
        put_text(out, alias->parameter_unique_name.value());
    }
    put_u64(out, constraints.size());
    for (const auto& constraint : constraints) {
        put_text(out, constraint->id.value());
        put_text(out, constraint->expression.value());
        put_u64(out, constraint->enabled.get() ? 1 : 0);
    }
    if (const Project* project = aliases.host(); project != nullptr && !aliases.empty()) {
        std::map<std::string, const Parameter*> by_name;
        for (const NamedParameter& named : named_parameters(*project)) by_name.emplace(named.unique_name, named.parameter);
        for (const auto& alias : aliases) {
            const auto found = by_name.find(alias->parameter_unique_name.value());
            put_u64(out, found != by_name.end() ? 1 : 0);
            if (found != by_name.end()) put_double(out, found->second->value.get());
        }
    }
    return out;
}

std::string relation_inputs(const ItemVec<ParameterAlias>& aliases,
                            const ItemVec<ParameterConstraint>& constraints,
                            std::vector<RelationValueSlot>* values) {
    std::string out; relation_inputs_write(out, aliases, constraints, values); return out;
}
void relation_inputs_into(std::string& out,const ItemVec<ParameterAlias>& aliases,const ItemVec<ParameterConstraint>& constraints) {
    relation_inputs_write(out,aliases,constraints,nullptr);
}
std::size_t relation_inputs_size(const ItemVec<ParameterAlias>& aliases,
                                const ItemVec<ParameterConstraint>& constraints, std::size_t limit) {
    EncodingSize out(limit); relation_inputs_write(out, aliases, constraints, nullptr); return out.size();
}

void refresh_relation_values(std::string& encoding,
                              const std::vector<RelationValueSlot>& values) noexcept {
    for (const auto& slot : values) {
        auto* target = encoding.data() + slot.offset;
        write_u64(target, std::bit_cast<std::uint64_t>(slot.parameter->value.get()));
        write_u64(target + 16, slot.parameter->value.written());
    }
}

}  // namespace detail
// ADR-0018: the table view of every non-loop category, instantiated whole, so each schema's one
// generation is compiled over exactly its columns.
template class OneRow<CellCategory>;
template class OneRow<SpaceGroupCategory>;
template class OneRow<GeomCategory>;
template class OneRow<StructureCategory>;
template class OneRow<CrystalIdentityCategory>;
template class OneRow<ExperimentTypeCategory>;
template class OneRow<ScatteringSourceCategory>;
template class OneRow<PeakProfileCategory>;
template class OneRow<InstrumentProfileCategory>;
template class OneRow<InstrumentCategory>;
template class OneRow<AbsorptionCategory>;
template class OneRow<SurfaceRoughnessCategory>;
template class OneRow<ExtinctionCategory>;
template class OneRow<BackgroundCategory>;
template class OneRow<JointFitCategory>;
template class OneRow<DataSourceCategory>;
template class OneRow<InstrumentFileCategory>;
template class OneRow<PeakCorrectionCategory>;
template class OneRow<InstrumentCorrectionCategory>;
template class OneRow<ReflnsCategory>;
template class OneRow<BackgroundEstimateCategory>;
template class OneRow<DataRangeCategory>;
template class OneRow<FittingModeCategory>;
template class OneRow<SuFormatCategory>;
template class OneRow<ReportSettingsCategory>;
template class OneRow<CorrelationChartCategory>;
template class OneRow<RefineLsCategory>;
template class OneRow<PatternChartCategory>;
template class OneRow<EvolutionChartCategory>;
template class OneRow<MinimizerCategory>;
template class OneRow<SequentialFitCategory>;
template class OneRow<FitResultCategory>;
template class OneRow<FitResultBankCategory>;
template class OneRow<FitResultPhaseCategory>;
template class OneRow<MetadataCategory>;
template class OneRow<ProjectStateCategory>;

}  // namespace edi
