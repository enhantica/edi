// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_sequence.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <coroutine>
#include <exception>
#include <format>
#include <functional>
#include <locale>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "edi/selectors.hpp"
#include "edi/sharing.hpp"
#include "edi/background_estimate.hpp"
#include "edi/calculation.hpp"
#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/fittability.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/presentation.hpp"
#include "edi/project_import.hpp"
#include "edi/su_text.hpp"
#include "edi/symmetry.hpp"
#include "assistant_relation_edits.hpp"
#include "canonical_encoding.hpp"
#include "fit_policy.hpp"
#include "identity_bridge.hpp"
#include "json.hpp"
#include "crysta/magnetic_selection.hpp"
#include "crysta/scattering.hpp"
#include "crysta/tokens.hpp"

namespace edi {

const char* family_token(FitSequenceFamily family) {
    switch (family) {
        case FitSequenceFamily::PowderCw: return "powder_cw";
        case FitSequenceFamily::PowderTof: return "powder_tof";
        case FitSequenceFamily::PowderJoint: return "powder_joint";
        case FitSequenceFamily::SingleCrystalCw: return "single_crystal_cw";
        case FitSequenceFamily::SingleCrystalTof: return "single_crystal_tof";
    }
    return "powder_cw";
}

namespace fit_sequence_rules {

std::vector<std::string> tried_directions(const std::vector<std::string>& initial,
                                          const std::vector<std::string>& independents) {
    std::vector<std::string> tried;
    for (const auto& path : initial)
        if (std::find(independents.begin(), independents.end(), path) != independents.end()) tried.push_back(path);
    return tried;
}

bool positive_definite(double t11, double t22, double t33, double t12, double t13, double t23) {
    const double m2 = t11 * t22 - t12 * t12;
    const double m3 = t11 * (t22 * t33 - t23 * t23) - t12 * (t12 * t33 - t23 * t13) + t13 * (t12 * t23 - t22 * t13);
    return t11 > 0.0 && m2 > 0.0 && m3 > 0.0;
}

}  // namespace fit_sequence_rules

bool fit_sequence_supports(const Project& project) {
    const std::string kind = fit_kind(project);
    return !project.sequential_fit.declared() && (kind == "single" || kind == "joint" || kind == "independent");
}

namespace {

using fit_sequence_rules::Pair;

struct Entry {
    ParameterEntry walk;
    std::string unique_name;
};

std::string item_of(const ParameterEntry& entry) { return entry.category + "." + entry.name; }

// What a path's last part names.
std::string_view term_of(std::string_view path) { return path.substr(path.find_last_of('.') + 1); }
// A peak-shape term beyond the Gaussian width, released by itself (ADR-0124).
bool optional_shape(std::string_view path) {
    const auto term = term_of(path);
    return term.starts_with("broad_lorentz_") || term.starts_with("mixing_") || term.starts_with("asym_") ||
           term.starts_with("rise_") || term.starts_with("decay_");
}
// A phase's size and strain terms, which add to the instrument's width.
bool sample_width(std::string_view term) {
    return term == "size_gauss" || term == "size_lorentz" || term == "strain_gauss" || term == "strain_lorentz";
}
// Anything a fit may add to the peak shape by choice: the terms above and every size and strain term of a phase.
bool optional_term(std::string_view path) {
    return optional_shape(path) || path.find("." + std::string(edi::microstructure::kCategory)) != std::string_view::npos;
}
bool lorentzian(std::string_view path) {
    const auto term = term_of(path);
    return term.starts_with("broad_lorentz_") || term == "size_lorentz" || term == "strain_lorentz";
}
// A rise or decay coefficient above the base one (`_1` and up): extra asymmetry, which zero leaves out (the owner,
// 2026-12-20 18:40). The base term is the peak's own rise or decay.
bool higher_order_rise_or_decay(std::string_view term) {
    if (!term.starts_with("rise_") && !term.starts_with("decay_")) return false;
    const auto digits = term.find_last_not_of("0123456789");
    return digits != std::string_view::npos && digits + 1 < term.size() && term[digits] == '_' &&
           term.substr(digits + 1) != "0";
}
// The base term of a higher-order rise or decay coefficient: `rise_alpha_0` for `rise_alpha_1`.
std::string base_term_path(std::string_view path) {
    const auto term = term_of(path);
    return std::string(path.substr(0, path.size() - term.size())) + std::string(term.substr(0, term.find_last_of('_') + 1)) + "0";
}
// Where a held term goes back to zero: a pure Gaussian, a symmetric peak, no strain of that symmetry, no such correction. Anything
// else has no such value and goes back to the project's own. A rise or decay of zero is no peak at all, an exponent of zero
// no correction of its own, and a mosaic spread of zero the largest extinction.
bool neutral_at_zero(std::string_view path) {
    const auto term = term_of(path);
    return term.starts_with("broad_") || sample_width(term) || term.starts_with("mixing_") || term.starts_with("asym_") ||
           higher_order_rise_or_decay(term) || term.starts_with("calib_sample_") ||
           path.find(".absorption.") != std::string_view::npos || (path.find(".surface_roughness.") != std::string_view::npos && term != "suortti_b") ||
           (path.find("extinction") != std::string_view::npos && term != "crystal_radius" && term != "mosaic_spread") ||
           path.find("." + std::string(edi::microstructure::kStrainCoefficientCategory)) != std::string_view::npos;
}

// The value at which a term does nothing, for judging whether the data tell it: one for a March coefficient, no preferred
// orientation, and zero for every other.
double no_effect(std::string_view path) { return term_of(path) == "march_r" ? 1.0 : 0.0; }

bool contains(const std::vector<std::string>& list, const std::string& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

// The tensor a term belongs to and whether the term is on its diagonal; no name for any other term.
std::pair<std::string, bool> tensor_of(const std::string& path) {
    const auto term = term_of(path);
    if ((!term.starts_with("adp_") && !term.starts_with("coefficient_")) || term.size() < 3) return {};
    const char row = term[term.size() - 2], column = term.back();
    if (term[term.size() - 3] != '_' || row < '1' || row > '3' || column < '1' || column > '3') return {};
    return {path.substr(0, path.size() - term.size()), row == column};
}

// The workflow of Auto fit as data (ADR-0124): which group a parameter belongs to, for which kinds of experiment, and
// in which half of its group it is when the group fails as a whole; atoms are halved by how strongly they scatter. The rows
// are read in order, the first that fits counts. A `*` stands for a peak profile's own term.
// X-rays of one wavelength are taken as a synchrotron's, whose peaks are Lorentzian before all; a laboratory has two.
constexpr unsigned kNeutronCw = 1, kXrayTwoLines = 2, kXrayOneLine = 16, kTof = 4, kSingleCrystal = 8;
constexpr unsigned kXrayCw = kXrayTwoLines | kXrayOneLine, kCw = kNeutronCw | kXrayCw, kPowder = kCw | kTof, kAnyKind = kPowder | kSingleCrystal;
// When a parameter nobody ticked is fitted: in every project, only when ticked, where the project has the effect on (a value
// that is not the neutral one), beside an instrument file, or in a phase that is not of magnetic peaks alone. `Given`: in this
// row where its value in the project is not zero, else in the row after it that fits.
enum class When { Always, Ticked, On, WithFile, Nuclear, Given };
// What has to be fixed for the data to tell it: the axis of an experiment the phase is in, or a cell.
enum class Needs { Nothing, Axis, Cell, CellOrLinear };
struct GroupItem {
    std::string_view group, item;
    unsigned kinds = 0;
    int half = 0;
    When when = When::Always;
    Needs needs = Needs::Nothing;
    std::string_view meanwhile{};  // what stays as it is while the group is fitted
};
// Whether rise and decay are fitted without being ticked where no instrument file gives them.
constexpr bool kFitPulse = true;
constexpr When kPulse = kFitPulse ? When::Always : When::Ticked;
constexpr std::array kGroupItems{
    GroupItem{"profile.cell", "cell.", kPowder, 1, When::Always, Needs::Axis},
    GroupItem{"profile.cell", "background.", kPowder, 1},
    GroupItem{"profile.cell", "instrument.calib_twotheta_offset", kCw, 1},
    GroupItem{"profile.cell", "instrument.calib_d_to_tof_offset", kTof, 1},
    GroupItem{"profile.cell", "instrument.calib_sample_", kCw, 1, When::On},
    GroupItem{"profile.cell", "instrument.calib_d_to_tof_", kTof, 1, When::Ticked, Needs::CellOrLinear},
    GroupItem{"profile.cell", "instrument.setup_wavelength_2_to_1_ratio", kCw, 1, When::Ticked},
    GroupItem{"profile.cell", "instrument.setup_wavelength", kCw, 1, When::Ticked, Needs::Cell},
    GroupItem{"profile.cell", "*broad_lorentz_", kXrayOneLine, 2},
    GroupItem{"profile.shape", "*broad_gauss_w", kXrayOneLine, 1},
    GroupItem{"profile.shape", "*broad_gauss_", kXrayOneLine, 1, When::On},
    GroupItem{"profile.cell", "*broad_gauss_sigma_1", kTof, 2, When::Given},
    GroupItem{"profile.shape", "*broad_gauss_", kTof, 1},
    GroupItem{"profile.cell", "*broad_gauss_", kPowder, 2},
    GroupItem{"profile.widths", "microstructure", kPowder, 0, When::WithFile},
    GroupItem{"profile.shape", "*broad_lorentz_", kPowder, 1},
    GroupItem{"profile.shape", "*mixing_", kPowder, 1},
    GroupItem{"profile.shape", "*asym_bb_limit", kCw, 2, When::Ticked},
    GroupItem{"profile.shape", "*asym_", kCw, 2},
    GroupItem{"profile.pulse", "*rise_", kTof, 1, kPulse},
    GroupItem{"profile.pulse", "*decay_", kTof, 2, kPulse},
    GroupItem{"structure.scale", "linked_structure.scale", kAnyKind, 2},
    GroupItem{"structure.coordinates", "atom_site.fract_", kAnyKind, 0, When::Nuclear},
    GroupItem{"structure.effects", "absorption.", kTof, 0, When::On, Needs::Nothing, "linked_structure.scale"},
    GroupItem{"structure.effects", "absorption.", kCw, 0, When::Ticked},
    GroupItem{"structure.effects", "surface_roughness.", kXrayCw, 0, When::On},
    GroupItem{"structure.effects", "preferred_orientation.march_r", kCw, 0, When::On},
    GroupItem{"structure.effects", "linked_structure.extinction", kTof, 0, When::On},
    GroupItem{"structure.effects", "extinction.", kSingleCrystal, 0, When::On},
    GroupItem{"structure.displacements", "atom_site.adp_iso", kAnyKind, 0, When::Nuclear},
    GroupItem{"structure.displacements", "atom_site_aniso.", kAnyKind, 0, When::Nuclear},
    GroupItem{"structure.moments", "atom_site_moment.", kAnyKind},
    GroupItem{"structure.moments", "iso_magneticmode.", kAnyKind},
    GroupItem{"structure.moments", "magnetic_form_factor.", kAnyKind, 0, When::Ticked},
};
// The groups in their order, each with what is fitted beside it from the other part.
struct GroupOrder {
    std::string_view name, with;
};
constexpr std::string_view kScale = "linked_structure.scale", kBackground = "background.";
constexpr std::array kGroupOrder{
    GroupOrder{"profile.cell", kScale},          GroupOrder{"profile.widths", kScale},
    GroupOrder{"profile.shape", kScale},         GroupOrder{"profile.pulse", kScale},
    GroupOrder{"structure.scale", kBackground},  GroupOrder{"structure.coordinates", kBackground},
    GroupOrder{"structure.effects", kBackground}, GroupOrder{"structure.displacements", kBackground},
    GroupOrder{"structure.moments", kBackground},
};
// An effect that is not in the project and is tried once everything is fitted, when no box was ticked. It stays when it
// is `sizes` of its s.u. from nothing, at least `least` from there, and lowers the fit by more than `f`; of several
// datasets one is enough. A powder's s.u. are multiplied first by what its neighbouring points, which are not
// independent, make them too small (J.-F. Bérar and P. Lelann, J. Appl. Cryst. 24, 1 (1991)). With `asked_by_negative` it
// is tried only when a displacement is `sizes` of its s.u. below zero, and stays when none is afterwards.
struct TriedEffect {
    std::string_view name, category, type;
    unsigned kinds = 0;
    double sizes = 0.0, f = 0.0;
    double least = 0.0;  // and it is at least this large, in its own unit
    bool each = false;   // every dataset by itself, else all together
    bool asked_by_negative = false;
};
constexpr std::array kTriedEffects{
    TriedEffect{"effect.surface_roughness", "surface_roughness", "pitschke", kXrayCw, 3.0, 0.0, 0.0, true, true},
    TriedEffect{"effect.absorption", "absorption", "cylinder", kTof, 3.0, 0.0, 0.03, false, false},
    TriedEffect{"effect.extinction", "extinction", "larson-isotropic", kSingleCrystal, 3.0, 4.0, 0.0, false, false},
    // Along the axes of the cell until one helps; it is suggested, not kept.
    TriedEffect{"effect.preferred_orientation", "preferred_orientation", "", kCw, 3.0, 0.0, 0.03, true, false},
};
// The limits of the workflow in one place. `kCoarse`: the relative change of chi-square that ends a fit of the profile
// alone; `kFine`: by how much that change is smaller for a fit that asks whether a term can go. `kSeen`: a phase is seen
// once its scale is this many of its s.u. above zero, the s.u. multiplied by what neighbouring points, which are not
// independent, make it too small; all else of the phase is fitted from then on.
// `kDetermined`: a term is told by the data once it is this many of its s.u. from where it does nothing.
// `kSeenWithCell`: with its cell and atoms free a phase finds something to fit in noise as well; four s.u. are then as rare
// as three of the scale alone.
// `kOtherEnd`: two attempts whose chi-squares differ by more than this share have found different ends.
// `kSamePair`: two terms correlated above it are asked at the end whether one of them can go, if it
// is within `kNear` of its s.u. of the value it would be held at.
// `kSameEnd`: a fit with one term more that ends higher than this times the one without it did not go as far.
// `kRunFits`: a run makes no more fits than these; the examples need 29 at most.
// `kDataPerBackgroundPoint`: a background with more than one point for so many points of data is not fitted unasked.
constexpr std::size_t kRunFits = 60, kDataPerBackgroundPoint = 10;
// The second attempt may always take these iterations: a project that is fitted already needs hardly any for its first fit.
constexpr int kLeastIterations = 20;
// In cell edges: how far from its start a coordinate may end that has a larger s.u. than `kToldCoordinate`, and any other.
constexpr double kFarCoordinate = 0.5, kToldCoordinate = 0.1;
// The step of its stored number may be at most this part of its s.u.
constexpr double kCoordinateStep = 0.1;
constexpr double kCoarse = 1e-2, kFine = 1e-2, kSeen = 3.0, kSeenWithCell = 4.0, kOtherEnd = 0.01, kFarHigher = 2.0, kSamePair = 0.99, kNear = 4.0, kDetermined = 2.0, kSameEnd = 1.001;
bool profile_group(std::string_view name) { return name.starts_with("profile."); }

// The table's row for a parameter; none when only the user's tick brings it in.
const GroupItem* group_item(unsigned kind, const ParameterEntry& entry) {
    const auto item = item_of(entry);
    const bool peak = entry.category == "peak_profile" || entry.category == "instrument_profile";
    for (const auto& row : kGroupItems)
        if ((row.kinds & kind) != 0 && !(row.when == When::Given && entry.parameter && entry.parameter->value.get() == 0) && (row.item.starts_with('*') ? peak && entry.name.starts_with(row.item.substr(1))
                                                                  : item.starts_with(row.item)))
            return &row;
    return nullptr;
}

// The kind of data an experiment has in the table.
unsigned kind_of(const BraggPdExperiment& bank) {
    if (bank.experiment_type.effective_sample_form() == SampleFormEnum::SINGLE_CRYSTAL) return kSingleCrystal;
    if (bank.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) return kTof;
    const auto& second = bank.instrument.setup_wavelength_2_to_1_ratio;
    if (bank.experiment_type.effective_radiation_probe() != RadiationProbeEnum::XRAY) return kNeutronCw;
    return second && second->value.get() > 0 ? kXrayTwoLines : kXrayOneLine;
}

std::vector<const BraggPdExperiment*> fitted_experiments(const Project& project) {
    std::vector<const BraggPdExperiment*> out;
    for (const auto index : fit_context(project))
        if (!project.experiments[index]->calculation_only) out.push_back(project.experiments[index].get());
    return out;
}

void select_scope(Project& project, const FitSequenceOptions& options) {
    if (!fit_sequence_supports(project))
        throw std::invalid_argument("unsupported_fit_kind: Auto fit fits a single, joint or independent project");
    const auto experiments = fitted_experiments(project);
    for (const auto& name : options.experiments)
        if (std::none_of(experiments.begin(), experiments.end(), [&](const auto* experiment) {
                return experiment->name.value() == name;
            }))
            throw std::invalid_argument("invalid_scope: no fitted experiment is named " + name);
    std::vector<std::string> scope = options.experiments;
    if (scope.empty()) {
        if (const auto shown = single_fit_index(project)) scope.emplace_back(project.experiments[*shown]->name.value());
        else if (experiments.size() == 1) scope.emplace_back(experiments.front()->name.value());
    }
    if (scope.size() == 1) {
        // One experiment is the single mode's fit of it, with that mode's scope (ADR-0081 point 5).
        if (std::none_of(experiments.begin(), experiments.end(), [&](const auto* experiment) {
                return experiment->name.value() == scope.front();
            }))
            throw std::invalid_argument("missing_prerequisite: experiment '" + scope.front() +
                                        "' has no measured data; load its data, or choose another experiment to fit");
        project.fitting_mode = "single";
        project.single_fit_experiment = scope.front();
    }
    if (!scope.empty())
        for (auto& experiment : project.experiments)
            if (!contains(scope, experiment->name.value())) experiment->calculation_only = true;
}

bool in_scope(const Project& project, const ParameterEntry& entry, const std::vector<const BraggPdExperiment*>& experiments) {
    return std::any_of(experiments.begin(), experiments.end(), [&](const auto* experiment) {
        return entry.block_kind == "experiment" ? experiment->name.value() == entry.block_name
                                                : detail::takes_structure(project, *experiment, entry.block_name);
    });
}

FitSequenceFamily family_of(const Project& project, bool& xray) {
    const auto experiments = fitted_experiments(project);
    if (experiments.empty()) throw std::invalid_argument("missing_prerequisite: the project has no experiment to fit");
    xray = false;
    std::set<std::pair<SampleFormEnum, BeamModeEnum>> kinds;
    for (const auto* experiment : experiments) {
        const auto& type = experiment->experiment_type;
        if (type.effective_scattering_type() != ScatteringTypeEnum::BRAGG)
            throw std::invalid_argument("unsupported_type: Auto fit fits Bragg experiments only");
        kinds.emplace(type.effective_sample_form(), type.effective_beam_mode());
        xray = xray || type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    }
    const auto [form, beam] = *kinds.begin();
    if (form == SampleFormEnum::SINGLE_CRYSTAL) {
        if (kinds.size() != 1) throw std::invalid_argument("unsupported_type: single crystal mixed with another type");
        return beam == BeamModeEnum::CONSTANT_WAVELENGTH ? FitSequenceFamily::SingleCrystalCw
                                                         : FitSequenceFamily::SingleCrystalTof;
    }
    if (kinds.size() != 1 || experiments.size() > 1) {
        for (const auto& kind : kinds)
            if (kind.first != SampleFormEnum::POWDER)
                throw std::invalid_argument("unsupported_type: powder mixed with single crystal");
        return FitSequenceFamily::PowderJoint;
    }
    return beam == BeamModeEnum::CONSTANT_WAVELENGTH ? FitSequenceFamily::PowderCw : FitSequenceFamily::PowderTof;
}

// A parameter's unit as the machine report writes it: empty for a pure number such as a scale.
std::string unit_of(const ParameterEntry& entry) {
    const Parameter& parameter = *entry.parameter;
    if (parameter.spec && !entry.coefficient_label.empty()) return units_label(uid_of(*parameter.spec), entry.coefficient_label);
    const std::string units = parameter.spec ? std::string(parameter.spec->units) : std::string();
    return units == "dimensionless" ? std::string() : units;
}

std::vector<Entry> entries_of(Project& project) {
    std::vector<Entry> out;
    for (auto& entry : parameter_entries(project)) out.push_back({entry, edi_name_of(entry)});
    return out;
}

// How the sequence fits the S/L and D/L of one Finger-Cox-Jephcoat profile that `group` frees together (ADR-0124):
// tied, or both held when the user set the two apart. An aperture a user relation or alias names is left as it is, and
// so is one the sequence has tied already. A tie an earlier run released holds nothing any more, so it counts as none.
// The plan and every fit ask here, so they agree.
enum class FcjRule { Leave, Tie, HoldBoth };
struct FcjPair {
    const ParameterEntry* sl = nullptr;
    const ParameterEntry* dl = nullptr;
    FcjRule rule = FcjRule::Leave;
};
std::string fcj_owner(const std::string& bank) { return "fcj_sl_" + bank; }
std::string fcj_dependent(const std::string& bank) { return "fcj_dl_" + bank; }

// Whether an enabled constraint names the alias.
bool alias_in_use(const Project& project, const std::string& id) {
    return std::any_of(project.constraints.begin(), project.constraints.end(), [&](const auto& rule) {
        if (!rule->enabled.get()) return false;
        try {
            return contains(detail::constraint_names(rule->expression.value()), id);
        } catch (const std::invalid_argument&) {
            return true;  // unreadable: the fit's own checks report it
        }
    });
}

FcjPair fcj_pair(const Project& project, const std::vector<ParameterEntry>& entries, const std::string& bank,
                 const std::vector<std::string>& group) {
    FcjPair pair;
    for (const auto& entry : entries) {
        if (!entry.parameter || entry.block_name != bank || !contains(group, entry.path)) continue;
        if (entry.name == "asym_fcj_sl") pair.sl = &entry;
        if (entry.name == "asym_fcj_dl") pair.dl = &entry;
    }
    if (!pair.sl || !pair.dl) return pair;
    for (const auto* entry : {pair.sl, pair.dl}) {
        const auto name = edi_name_of(*entry);
        if (entry->parameter->dependence != Dependence::Independent ||
            std::any_of(project.aliases.begin(), project.aliases.end(),
                        [&](const auto& alias) {
                            const std::string id(alias->id.value());
                            const bool own = id == (entry == pair.sl ? fcj_owner(bank) : fcj_dependent(bank));
                            return alias->parameter_unique_name.value() == name && (!own || alias_in_use(project, id));
                        }))
            return pair;
    }
    const double s = pair.sl->parameter->value.get(), d = pair.dl->parameter->value.get();
    pair.rule = s != d && s != 0 && d != 0 ? FcjRule::HoldBoth : FcjRule::Tie;
    return pair;
}

// A retry that holds one member of a tied pair holds the other too: alone it would be fitted without the tie.
// Returns what it took out of `group`.
std::vector<std::string> hold_fcj_partners(Project& project, const std::vector<std::string>& paths,
                                           std::vector<std::string>& group) {
    std::vector<std::string> held;
    const auto entries = parameter_entries(project);
    for (const auto& experiment : project.experiments) {
        const FcjPair pair = fcj_pair(project, entries, std::string(experiment->name.value()), paths);
        if (pair.rule != FcjRule::Tie || contains(group, pair.sl->path) == contains(group, pair.dl->path)) continue;
        held.push_back(contains(group, pair.sl->path) ? pair.sl->path : pair.dl->path);
        std::erase(group, held.back());
    }
    return held;
}

// Whether a fit may vary the parameter at all, by crysta's marks.
bool fittable(const ParameterEntry& entry) {
    return entry.refinable && entry.parameter && entry.parameter->fit_blocker == FitBlocker::None &&
           entry.parameter->dependence == Dependence::Independent && !entry.parameter->fit_idle &&
           !entry.parameter->fit_method_idle;
}

}  // namespace

std::string fit_sequence_missing_data(const Project& project, const FitSequenceOptions& options) {
    // Asked for by name, an experiment matters even where a fit of the whole project leaves it out for having no data.
    std::vector<const BraggPdExperiment*> asked;
    if (options.experiments.empty()) asked = fitted_experiments(project);
    else
        for (const auto& experiment : project.experiments)
            if (!experiment->calculation_only && contains(options.experiments, experiment->name.value()))
                asked.push_back(experiment.get());
    for (const auto* experiment : asked)
        if (!holds_measured_data(*experiment))
            return "missing_prerequisite: experiment '" + std::string(experiment->name.value()) +
                   "' holds no measured data; load it before the fit";
        else if (experiment->data && only_zero_counts(experiment->data->intensity_meas.get()))
            return "missing_prerequisite: every count of '" + std::string(experiment->name.value()) +
                   "' is zero, so there is nothing to fit";
        else if (experiment->reflections && only_zero_counts(experiment->reflections->intensity_meas.get()))
            return "missing_prerequisite: every intensity of '" + std::string(experiment->name.value()) +
                   "' is zero, so there is nothing to fit";
    return {};
}

FitSequenceOptions fit_sequence_options(const std::string& scope, const std::string& givens) {
    const auto read = [](const std::string& text, std::initializer_list<const char*> allowed) {
        if (text.empty()) return json::Object{};
        json::Value value;
        try {
            value = json::parse(text);
        } catch (const std::exception&) {
            throw std::invalid_argument("invalid_scope: not a JSON object");
        }
        const auto& members = value.object("scope");
        for (const auto& [key, item] : members)
            if (std::find_if(allowed.begin(), allowed.end(), [&](const char* name) { return key == name; }) == allowed.end())
                throw std::invalid_argument("invalid_given: unknown member " + key);
        return members;
    };
    const auto list = [](const json::Value& value, const char* what) {
        std::vector<std::string> out;
        for (const auto& item : value.array(what)) out.push_back(item.string(what));
        return out;
    };
    FitSequenceOptions options;
    for (const auto& [key, item] : read(scope, {"experiments"})) options.experiments = list(item, "experiments");
    for (const auto& [key, item] : read(givens, {"fixed", "subset", "anchors", "keep_distinct_adp"})) {
        if (key == "keep_distinct_adp") options.keep_distinct_adp = item.boolean("keep_distinct_adp");
        else if (key == "fixed") options.fixed = list(item, "fixed");
        else if (key == "subset") options.subset = list(item, "subset");
        else options.anchors = list(item, "anchors");
    }
    return options;
}

namespace {

// A given names a parameter by its path or by the unique name list_parameters shows beside it; the plan reads paths.
FitSequenceOptions with_given_paths(Project& project, const FitSequenceOptions& given) {
    FitSequenceOptions options = given;
    std::map<std::string, std::string> path_of;
    for (const auto& entry : entries_of(project)) path_of.emplace(entry.unique_name, entry.walk.path);
    for (auto* list : {&options.fixed, &options.subset})
        for (auto& name : *list)
            if (const auto found = path_of.find(name); found != path_of.end()) name = found->second;
    return options;
}

// What only a user's anchor releases (ADR-0124): without one it cannot be told from the rest.
bool needs_anchor(const std::string& what) {
    return what == "calibration" || what == "wavelength_ratio" || what == "absorption";  // the last two are accepted and change nothing
}

// Refuses a fixed or subset path that names no parameter.
void check_given_paths(const std::vector<Entry>& entries, const FitSequenceOptions& options) {
    std::set<std::string> known;
    for (const auto& entry : entries) known.insert(entry.walk.path);
    for (const auto* list : {&options.fixed, &options.subset})
        for (const auto& path : *list)
            if (!known.contains(path)) throw std::invalid_argument("invalid_given: no parameter has the path " + path);
}

// Refuses an anchor that does not name a fitted experiment and a stage that needs one.
void check_given_anchors(const std::vector<const BraggPdExperiment*>& experiments, const FitSequenceOptions& options,
                         bool joint) {
    for (const auto& anchor : options.anchors) {
        const auto separator = anchor.rfind('.');
        if (separator == std::string::npos && !joint && needs_anchor(anchor)) continue;
        if (separator == std::string::npos || !needs_anchor(anchor.substr(separator + 1)) ||
            std::none_of(experiments.begin(), experiments.end(), [&](const auto* experiment) {
                return experiment->name.value() == anchor.substr(0, separator);
            }))
            throw std::invalid_argument("invalid_given: an anchor must name its fitted experiment and what it fixes: " + anchor);
    }
}

bool tof(const BraggPdExperiment& experiment) {
    return experiment.experiment_type.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
}

bool xray_bank(const BraggPdExperiment& experiment) {
    return experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
}

using EntryRule = std::function<bool(const ParameterEntry&)>;

// Whether the experiment's own axis is fixed: a positive wavelength, or a calibration that nothing moves.
bool anchored_axis(const BraggPdExperiment& bank, const std::vector<Entry>& entries, const EntryRule& fixed_as_anchor,
                   bool hold_calibration) {
    if (!tof(bank)) {
        const auto& wavelength = bank.instrument.setup_wavelength;
        return wavelength && wavelength->dependence != Dependence::Constrained &&
               std::isfinite(wavelength->value.get()) && wavelength->value.get() > 0;
    }
    const auto coefficient = [&](const Entry& entry) {
        return entry.walk.block_name == bank.name.value() && entry.walk.category == "instrument" &&
               entry.walk.name.starts_with("calib_d_to_tof_");
    };
    return std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) {
               return coefficient(entry) && entry.walk.name == "calib_d_to_tof_linear" &&
                      std::isfinite(entry.walk.parameter->value.get()) && entry.walk.parameter->value.get() > 0;
           }) &&
           std::none_of(entries.begin(), entries.end(), [&](const Entry& entry) {
               return coefficient(entry) && (entry.walk.parameter->dependence == Dependence::Constrained ||
                                              (!hold_calibration && !fixed_as_anchor(entry.walk)));
           });
}

// A linear term the project holds fixes the d axis, so the quadratic and reciprocal terms are identifiable
// against it without another anchor (the linear term itself still needs one when it is free).
bool linear_term_held(const BraggPdExperiment& bank, const std::vector<Entry>& entries, const EntryRule& fixed_as_anchor,
                      const EntryRule& requested) {
    return std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) {
        return entry.walk.block_name == bank.name.value() && entry.walk.category == "instrument" &&
               entry.walk.name == "calib_d_to_tof_linear" && std::isfinite(entry.walk.parameter->value.get()) &&
               entry.walk.parameter->value.get() > 0 && fixed_as_anchor(entry.walk) && !requested(entry.walk);
    });
}

// Whether a phase of the experiment fixes its axis: by a fixed cell, or by another experiment with an anchored axis.
bool calibration_anchor(const Project& project, const BraggPdExperiment& bank,
                        const std::vector<const BraggPdExperiment*>& experiments, const std::vector<Entry>& entries,
                        const EntryRule& fixed_as_anchor) {
    for (const auto& phase : project.structures) {
        const std::string structure(phase->name.value());
        if (!detail::takes_structure(project, bank, structure)) continue;
        bool present = false, fixed_cell = true;
        for (const auto& entry : entries) {
            if (entry.walk.block_kind != "structure" || entry.walk.block_name != structure ||
                entry.walk.category != "cell") continue;
            present = true;
            fixed_cell = fixed_cell && std::isfinite(entry.walk.parameter->value.get()) && fixed_as_anchor(entry.walk);
        }
        if (present && fixed_cell) return true;
        for (const auto* other : experiments)
            if (other != &bank && detail::takes_structure(project, *other, structure) &&
                anchored_axis(*other, entries, fixed_as_anchor, false))
                return true;
    }
    return false;
}

bool size_or_strain(const ParameterEntry& entry) {
    return entry.category.starts_with(edi::microstructure::kCategory);
}

// What a user should know when the peaks of `experiment` had the widths of its instrument file and nothing else.
std::string file_width_hint(const BraggPdExperiment& experiment) {
    const std::string& file = experiment.instrument_file_name;
    return "The peak widths of " + experiment.name.value() + " come from its instrument file" +
           (file.empty() ? std::string() : " " + file) +
           " and were not fitted. If the measured peaks are broader than the calculated ones, choose a size or strain model "
           "for the sample and fit again.";
}

// The corrections of a powder at constant wavelength that the project has not and Auto fit does not try: the data do not
// tell them from other faults of the model. Empty when the project has them all.
std::string untried_hint(const std::vector<const BraggPdExperiment*>& experiments) {
    const auto off = [](const OptionalParameter& parameter) { return !parameter || parameter->value.get() == 0.0; };
    bool displacement = false, transparency = false;
    for (const auto* bank : experiments) {
        if ((kind_of(*bank) & kCw) == 0) continue;
        displacement = displacement || off(bank->instrument.calib_sample_displacement);
        transparency = transparency || off(bank->instrument.calib_sample_transparency);
    }
    std::string names;
    for (const auto& [missing, name] : {std::pair{displacement, "sample displacement"}, {transparency, "sample transparency"}})
        if (missing) names += (names.empty() ? "" : ", ") + std::string(name);
    if (names.empty()) return {};
    return "Not tried, because the data alone cannot confirm them: " + names + ". If the sample or the measurement suggests one, add it and fit again.";
}

// How strongly each atom of the project scatters, by its row's path: its electrons for X-rays, else its scattering length.
// Hydrogen is the weakest for both, as its place is told least.
std::map<std::string, double> atom_strengths(Project& project, bool xray) {
    static const auto table = crysta::neutron_table_rows("rauch2003ext");
    std::map<std::string, double> strengths;
    for (const auto& entry : parameter_entries(project)) {
        if (entry.category != "atom_site" && entry.category != "atom_site_aniso") continue;
        const auto row = entry.path.substr(0, entry.path.find_last_of('.'));
        if (strengths.contains(row)) continue;
        for (const auto& structure : project.structures) {
            if (structure->name.value() != entry.block_name) continue;
            for (const auto& site : structure->atom_sites) {
                if (site->id.value() != entry.row_label) continue;
                const std::string type(site->type_symbol);
                for (const auto& key : {type, crysta::ion_element(type)}) {
                    const auto found = std::ranges::find(table, key, &crysta::NeutronTableRow::key);
                    if (found == table.end()) continue;
                    strengths[row] = found->z == 1 ? 0.0 : xray ? found->z : std::abs(found->b_c);
                    break;
                }
            }
        }
    }
    return strengths;
}

// The background points whose intensity changes the background at no fitted point of the data, by their parameters. A point of a
// line-segment background acts up to its neighbours, the first and the last also beyond them. A term of a series acts
// everywhere, and so may one of a type that is not known here.
std::set<const Parameter*> background_without_data(const Project& project) {
    std::set<const Parameter*> found;
    for (const auto index : fit_context(project)) {
        const auto& bank = *project.experiments[index];
        if (!bank.data || bank.calculation_only || bank.background_type != "line-segment" || bank.background.empty()) continue;
        const auto source = capture_pattern(project, index);
        if (!source.x) continue;
        std::vector<double> fitted;
        std::ranges::copy_if(*source.x, std::back_inserter(fitted), [&](double x) {
            return std::isfinite(x) && std::ranges::none_of(source.excluded, [&](const auto& band) { return x >= band.x_min && x <= band.x_max; });
        });
        if (fitted.empty()) continue;
        std::vector<std::pair<double, const Parameter*>> points;
        for (const auto& point : bank.background) points.emplace_back(point->position.get(), &point->intensity);
        std::ranges::stable_sort(points, {}, &std::pair<double, const Parameter*>::first);
        for (std::size_t at = 0; at < points.size(); ++at) {
            const double own = points[at].first;
            const bool first = at == 0, last = at + 1 == points.size();
            if (std::ranges::none_of(fitted, [&](double x) {
                    return x == own || (x < own && (first || x > points[at - 1].first)) || (x > own && (last || x < points[at + 1].first));
                }))
                found.insert(points[at].second);
        }
    }
    return found;
}

// The number of a phase's space group, from its name where the file gives no number; 0 where the name is not known.
int space_group_number(const Structure& structure) {
    if (structure.space_group.it_number) return *structure.space_group.it_number;
    const std::string& code = structure.space_group.coord_system_code;
    try {
        return crysta::space_group_from_file(structure.space_group.name_h_m, code.empty() ? std::nullopt : std::optional<std::string>(code)).it_number;
    } catch (const std::exception&) {
        return 0;
    }
}

// The number of the parent space group a magnetic phase names, by number, name or setting: 0 for one that cannot be read,
// none where the phase names no parent.
std::optional<int> parent_group_number(const Structure& phase) {
    const auto& parent = phase.magnetic->parent;
    if (!detail::declares_magnetic_parent(parent)) return std::nullopt;
    int number = 0;
    const char* end = parent.it_number.data() + parent.it_number.size();
    if (const auto [at, error] = std::from_chars(parent.it_number.data(), end, number); error == std::errc() && at == end) return number;
    try {
        return crysta::parent_group_of(parent).it_number;
    } catch (const std::exception&) {
        return 0;
    }
}

// The parameters a constraint names, those of one that is off included unless `on` is asked. An alias may name its
// parameter in either spelling the engine reads, so each is taken by what its name resolves to.
std::set<const Parameter*> in_constraints(const Project& project, bool on = false) {
    std::set<std::string> ids;
    for (const auto& rule : project.constraints) {
        if (on && !rule->enabled.get()) continue;
        try {
            for (const auto& id : detail::constraint_names(rule->expression.value())) ids.insert(id);
        } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch): the fit's own checks report it
        }
    }
    std::set<const Parameter*> named;
    if (ids.empty()) return named;
    const ActiveView view(project);
    for (const auto& alias : project.aliases)
        if (ids.contains(std::string(alias->id.value())))
            if (const auto* parameter = view.resolve(alias->parameter_unique_name.value())) named.insert(parameter);
    return named;
}

// Why the engine refused a fit, without what the fit's own entry sets before it: the report says that the fit could not run.
std::string refused_by_engine(const std::exception& error) {
    constexpr std::string_view entry = "edi fit failed: ";
    std::string_view said = error.what();
    while (said.starts_with(entry)) said.remove_prefix(entry.size());
    return "engine_refusal: " + std::string(said);
}

// Whether a dataset, or the named one, gives this phase an extinction: its intensities are then not in proportion to |F|^2.
bool has_extinction(const Project& project, const std::string& phase, const std::string& named = {}) {
    return std::ranges::any_of(project.experiments, [&](const auto& bank) {
        if (!named.empty() && bank->name.value() != named) return false;
        if (!detail::takes_structure(project, *bank, phase)) return false;
        if (bank->extinction.type && *bank->extinction.type != "none") return true;
        return std::ranges::any_of(bank->linked_structures, [&](const auto& link) {
            const std::string name(link->structure_id.value());
            return (name == phase || name.empty()) && link->has_extinction();
        });
    });
}

bool is_moment(const std::string& path) { return path.find(".atom_site_moment[") != std::string::npos || path.find(".iso_magneticmode[") != std::string::npos; }

// What a line of a fit's changed starts is about: "Co1, Co2 in cosio moments from ...", "mode 1 moments from ...",
// "asym_fcj_sl from ...", "cosio.iso_magneticmode.1.value from ...".
struct StartTold {
    bool moments = false;
    std::string crystal;             // empty where the line names none
    std::vector<std::string> terms;  // the atoms and modes, or the parts of the one parameter's name
    explicit StartTold(const std::string& line) {
        constexpr std::string_view kMoments = " moments", kIn = " in ", kAnd = ", ";
        std::string what = line.substr(0, line.find(" from "));
        moments = what.ends_with(kMoments);
        if (moments) what.resize(what.size() - kMoments.size());
        if (const auto in = what.rfind(kIn); moments && in != std::string::npos) {
            crystal = what.substr(in + kIn.size());
            what.resize(in);
        }
        const std::string_view between = moments ? kAnd : std::string_view(".");
        for (std::size_t from = 0, to = 0; to != std::string::npos; from = to + between.size()) {
            to = what.find(between, from);
            terms.push_back(what.substr(from, to == std::string::npos ? to : to - from));
        }
    }
    bool names(const ParameterEntry& one) const {
        if (moments) {
            if (!is_moment(one.path) || (!crystal.empty() && crystal != one.block_name)) return false;
            const std::string name = (one.category == "iso_magneticmode" ? "mode " : "") + one.row_label;
            return std::ranges::any_of(terms, [&](const std::string& term) { return term == name || term == one.block_name + "." + name; });
        }
        // Modes at 0 start together: "cosio.iso_magneticmode".
        if (terms.back() == one.category) return terms.size() == 1 || (terms.size() == 2 && terms[0] == one.block_name);
        if (one.name != terms.back()) return false;
        // The name as it is, or with its row, its category and its crystal or dataset before it.
        std::size_t left = terms.size() - 1;
        if (!one.row_label.empty() && (left == 0 || terms[--left] != one.row_label)) return false;
        if (left > 0 && terms[left - 1] == one.category) --left;
        return left == 0 || (left == 1 && terms[0] == one.block_name);
    }
};

// The scale of a phase of magnetic peaks alone on one pattern, and what it follows (ADR-0171 rule 8): scale_mag =
// scale_nuc * (V_nuc / V_mag)^2. crysta multiplies the scale by |F|^2 with no cell-volume term, and a structure factor
// summed over a cell k times larger carries k^2 of the intensity per cell.
struct MagneticScale {
    std::string path, bank, phase;
    bool beside_nuclear = false;      // the pattern has a nuclear phase at all
    std::string leader, leader_path;  // the nuclear phase it belongs to, empty where that is not told
    double factor = 0;
    bool related = false;             // a constraint of the user's names one of the two, and goes first
    bool ruled = false;               // one that is on names this scale
    bool xray = false;                // an X-ray pattern, which does not see moments: this rule leaves it alone
    // What the preparation of a run made of it, once for the whole run.
    bool tied = false;           // its relation is set
    bool leader_fitted = false;  // the run fits the scale it follows
    bool follows() const { return !leader.empty() && !related; }
    // The nuclear phase it belongs to is not known, and no constraint names it.
    bool alone() const { return beside_nuclear && !xray && leader.empty() && !ruled; }
};

// The nuclear phase is the only one on the pattern with the space group the magnetic phase names as its parent; where it
// names none, the only nuclear one there.
std::vector<MagneticScale> magnetic_scales(const Project& project) {
    std::vector<MagneticScale> scales;
    const auto entries = parameter_entries(const_cast<Project&>(project));  // only read
    const auto named = in_constraints(project), named_on = in_constraints(project, true);
    for (const auto* experiment : fitted_experiments(project)) {
        const std::string bank(experiment->name.value());
        const auto scale_of = [&](const Structure& structure) {
            const auto found = std::ranges::find_if(entries, [&](const auto& entry) {
                return entry.category == "linked_structure" && entry.name == "scale" && entry.block_name == bank && entry.row_label == structure.name.value();
            });
            return found == entries.end() ? nullptr : &*found;
        };
        std::vector<const Structure*> nuclear, magnetic;
        for (const auto& structure : project.structures)
            if (detail::takes_structure(project, *experiment, std::string(structure->name.value())))
                (magnetic_only(*structure) ? magnetic : nuclear).push_back(structure.get());
        for (const auto* phase : magnetic) {
            const auto* own = scale_of(*phase);
            if (!own) continue;
            const auto user_sets = [&](const ParameterEntry& entry) { return entry.parameter->dependence != Dependence::Independent || named.contains(entry.parameter); };
            auto& scale = scales.emplace_back();
            scale = {.path = own->path, .bank = bank, .phase = own->row_label, .beside_nuclear = !nuclear.empty(), .leader = {}, .leader_path = {}, .related = user_sets(*own), .ruled = own->parameter->dependence != Dependence::Independent || named_on.contains(own->parameter), .xray = xray_bank(*experiment)};
            if (scale.xray) continue;
            auto parents = nuclear;
            if (const auto parent = parent_group_number(*phase)) std::erase_if(parents, [&](const auto* structure) { return *parent == 0 || space_group_number(*structure) != *parent; });
            if (parents.size() != 1) continue;
            const auto* leads = scale_of(*parents.front());
            const double ratio = detail::cell_volume(*parents.front()) / detail::cell_volume(*phase);
            if (!leads || !(ratio > 0) || !std::isfinite(ratio)) continue;
            scale.leader = leads->row_label;
            scale.leader_path = leads->path;
            scale.factor = ratio * ratio;
            scale.related = scale.related || user_sets(*leads);
        }
    }
    return scales;
}

// Sets the relations of such scales and settles them once. An alias a scale has is used, and new names are free of every id
// of the project. The rows are added here and not by the relation edit of the user: that writes and reads the whole project
// to check the amplitudes of the magnetic modes, which no scale changes.
std::vector<std::string> relate_magnetic_scales(Project& project, const std::vector<MagneticScale*>& scales) {
    const auto entries = parameter_entries(project);
    std::map<const Parameter*, std::string> names;
    for (const auto& slot : named_slots(project)) names.emplace(slot.parameter, slot.unique_name);
    const auto taken = [&](const std::string& id) {
        const auto same = [&](const auto& row) { return row->id.value() == id; };
        return std::ranges::any_of(project.aliases, same) || std::ranges::any_of(project.constraints, same);
    };
    const auto free_id = [&](std::string base) {
        // The letters a constraint can name.
        std::ranges::replace_if(base, [](char c) { return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')); }, '_');
        std::string id = base;
        for (int number = 2; taken(id); ++number) id = base + "_" + std::to_string(number);
        return id;
    };
    const auto entry_of = [&](const std::string& path) -> const ParameterEntry& { return *std::ranges::find(entries, path, &ParameterEntry::path); };
    const auto alias_of = [&](const MagneticScale& scale, const ParameterEntry& entry) {
        const ActiveView view(project);
        const auto row = std::ranges::find_if(project.aliases, [&](const auto& item) { return view.resolve(item->parameter_unique_name.value()) == entry.parameter; });
        if (row != project.aliases.end()) return std::string((*row)->id.value());
        ParameterAlias alias;
        alias.id = free_id("scale_" + scale.bank + "_" + entry.row_label);
        alias.parameter_unique_name = names.at(entry.parameter);
        std::string id(alias.id.value());
        project.aliases.push_back(alias);
        return id;
    };
    std::vector<std::string> expressions;
    expressions.reserve(scales.size());
    for (const auto* scale : scales) {
        const std::string leader = alias_of(*scale, entry_of(scale->leader_path)), follower = alias_of(*scale, entry_of(scale->path));
        ParameterConstraint constraint;
        auto& expression = expressions.emplace_back(follower);
        expression.append(" = ").append(leader).append(" * ").append(detail::relation_number(scale->factor));
        constraint.expression = expression;
        const bool named = std::ranges::any_of(project.constraints, [&](const auto& row) { return row->id.value() == follower; });
        constraint.id = named ? free_id(follower) : follower;
        project.constraints.push_back(constraint);
    }
    complete_relations(project);
    for (const auto* scale : scales) {
        auto& own = *entry_of(scale->path).parameter;
        own.free = false;
        // What it had was of a scale fitted by itself.
        const auto su = entry_of(scale->leader_path).parameter->uncertainty.get().number();
        own.uncertainty = su ? Uncertainty::known(*su * scale->factor) : Uncertainty::none();
    }
    return expressions;
}

FitSequencePlan plan_selected(Project& project, const FitSequenceOptions& options,
                              const std::set<std::string>& generated_backgrounds, const std::vector<MagneticScale>& magnetic) {
    refresh_fittability(project);
    bool xray = false;
    FitSequencePlan plan;
    plan.family = family_of(project, xray);
    const auto experiments = fitted_experiments(project);
    const auto entries = entries_of(project);
    check_given_paths(entries, options);
    const bool joint = experiments.size() > 1;
    check_given_anchors(experiments, options, joint);
    const bool declared = std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) {
        return fittable(entry.walk) && entry.walk.parameter->free && in_scope(project, entry.walk, experiments) &&
               !generated_backgrounds.contains(entry.walk.path);
    });
    // With nothing free, the project's own choices say what to fit (ADR-0124). A loaded instrument file gives the
    // instrument, so its parameters are held, whatever their kind, and the sample's size and strain models are fitted.
    // The zero offset belongs to each measurement and is fitted.
    const bool nothing_free = !declared && options.subset.empty();
    plan.from_selection = !nothing_free;
    std::set<std::string> calibrated;
    if (nothing_free)
        for (const auto* experiment : experiments)
            if (has_instrument_calibration(*experiment)) calibrated.insert(experiment->name.value());
    const EntryRule from_file = [&](const ParameterEntry& walk) {
        return walk.block_kind == "experiment" && calibrated.contains(walk.block_name) && walk.parameter->spec != nullptr &&
               is_instrument_item(*walk.parameter->spec) && !is_zero_offset_tag(walk.parameter->spec->edi_names[0]);
    };
    for (const auto* experiment : experiments) {
        const std::string name(experiment->name.value());
        if (calibrated.contains(name) &&
            std::none_of(entries.begin(), entries.end(), [&](const Entry& entry) {
                return size_or_strain(entry.walk) && entry.walk.block_name == name;
            }))
            plan.hints.push_back(file_width_hint(*experiment));
    }
    if (nothing_free) {
        const auto hint = untried_hint(experiments);
        if (!hint.empty()) plan.hints.push_back(hint);
    }
    const EntryRule requested = [&](const ParameterEntry& walk) {
        if (!fittable(walk) || contains(options.fixed, walk.path) || from_file(walk)) return false;
        if (walk.category == "magnetic_form_factor" && !walk.parameter->free) return false;
        if (!options.subset.empty()) return contains(options.subset, walk.path);
        return !declared || (walk.parameter->free && !generated_backgrounds.contains(walk.path));
    };
    const EntryRule fixed_as_anchor = [&](const ParameterEntry& walk) {
        // A relation can move a non-fittable target when the sequence frees its source.
        if (walk.parameter->dependence == Dependence::Constrained) return false;
        return !fittable(walk) || contains(options.fixed, walk.path) || from_file(walk) ||
               (declared && !walk.parameter->free && !contains(options.subset, walk.path));
    };
    const auto unresolved = [&](const ParameterEntry& walk) {
        const auto scale = std::ranges::find(magnetic, walk.path, &MagneticScale::path);
        if (scale == magnetic.end() || (scale->beside_nuclear && !scale->alone())) return std::string();
        // Fitted with its moments it would trade off with them (ADR-0124). A ticked one beside held moments is told by them.
        const bool moments = std::ranges::any_of(entries, [&](const Entry& entry) { return entry.walk.block_name == scale->phase && is_moment(entry.walk.path) && requested(entry.walk); });
        if (!scale->beside_nuclear) {
            const bool known = std::ranges::any_of(entries, [&](const Entry& entry) { return entry.walk.block_name == scale->phase && entry.walk.path.find(".crystalaxis_") != std::string::npos && entry.walk.parameter->value.get() != 0; });
            return std::string(moments || !known || nothing_free || scale->xray ? "difference_pattern" : "");
        }
        return std::string(moments ? "no_parent_phase" : "");
    };
    const bool single = plan.family == FitSequenceFamily::SingleCrystalCw || plan.family == FitSequenceFamily::SingleCrystalTof;
    const auto bank_of = [&](const ParameterEntry& walk) {
        const auto found = std::find_if(experiments.begin(), experiments.end(), [&](const auto* experiment) {
            return walk.block_kind == "experiment" && experiment->name.value() == walk.block_name;
        });
        return found == experiments.end() ? nullptr : *found;
    };
    // The kinds a parameter is fitted in: its own experiment's, or those of every experiment for a structure's.
    const auto kinds_of = [&](const ParameterEntry& walk) {
        unsigned kinds = 0;
        for (const auto* experiment : experiments) kinds |= kind_of(*experiment);
        const auto* bank = bank_of(walk);
        return bank ? kind_of(*bank) : kinds;
    };
    // An effect is on when any value of its row in the project is not the neutral one.
    const auto on = [&](const ParameterEntry& walk) {
        const bool alone = contains({"instrument", "linked_structure", "peak_profile", "instrument_profile"}, walk.category);
        return std::ranges::any_of(entries, [&](const Entry& entry) {
            const auto& other = entry.walk;
            // The size of the crystal is measured, and never zero.
            return other.name != "crystal_radius" && other.block_kind == walk.block_kind && other.block_name == walk.block_name && other.category == walk.category &&
                   other.row_label == walk.row_label && (item_of(other) == item_of(walk) || !alone) &&
                   other.parameter->value.get() != no_effect(other.path);
        });
    };
    const auto by_itself = [&](const GroupItem* row, const ParameterEntry& walk) {
        if (!row) return false;
        switch (row->when) {
            case When::Always:
            case When::Given: return true;
            case When::Ticked: return false;
            case When::On: return on(walk);
            case When::WithFile: return calibrated.contains(walk.block_name);
            // A phase of magnetic peaks alone tells its moments; the nuclear phase tells where its atoms are and how they move.
            case When::Nuclear:
                return std::ranges::none_of(project.structures, [&](const auto& phase) { return phase->name.value() == walk.block_name && magnetic_only(*phase); });
        }
        return false;
    };
    // A cell that no experiment's own axis fixes, and a calibration or wavelength with nothing to fix it, cannot be told
    // from each other.
    const auto no_anchor = [&](const GroupItem* row, const ParameterEntry& walk) {
        if (single || !row || row->needs == Needs::Nothing) return false;
        if (row->needs == Needs::Axis)
            return joint && std::none_of(experiments.begin(), experiments.end(), [&](const auto* linked) {
                return detail::takes_structure(project, *linked, walk.block_name) &&
                       anchored_axis(*linked, entries, fixed_as_anchor, true);
            });
        const auto* bank = bank_of(walk);
        if (!bank) return false;
        const auto given = [&](const std::string& what) {
            return contains(options.anchors, std::string(bank->name.value()) + "." + what) || (!joint && contains(options.anchors, what));
        };
        if (calibration_anchor(project, *bank, experiments, entries, fixed_as_anchor)) return false;
        return row->needs == Needs::Cell || !(given("calibration") || linear_term_held(*bank, entries, fixed_as_anchor, requested));
    };
    // The cell of a phase of magnetic peaks alone beside a nuclear one is a group of its own after the moments: its peaks tell
    // it only once they are right.
    const auto beside_nuclear = [&](const ParameterEntry& walk) {
        if (single || walk.block_kind != "structure" || walk.category != "cell") return false;
        const auto phase = std::ranges::find_if(project.structures, [&](const auto& item) { return item->name.value() == walk.block_name; });
        if (phase == project.structures.end() || !magnetic_only(**phase)) return false;
        return std::ranges::any_of(experiments, [&](const auto* bank) {
            return detail::takes_structure(project, *bank, walk.block_name) && std::ranges::any_of(project.structures, [&](const auto& other) {
                return !magnetic_only(*other) && detail::takes_structure(project, *bank, std::string(other->name.value()));
            });
        });
    };
    // A background with a point for every few points of data was taken from the data: fitting it would fit nothing else.
    std::map<std::string, std::size_t> background_points;
    for (const auto& entry : entries)
        if (entry.walk.category == "background" && entry.walk.name == "intensity") ++background_points[entry.walk.block_name];
    const auto dense_background = [&](const ParameterEntry& walk) {
        const auto* bank = walk.category == "background" ? bank_of(walk) : nullptr;
        return bank && bank->data && background_points[walk.block_name] * kDataPerBackgroundPoint > bank->data->intensity_meas.size();
    };
    const auto without_data = background_without_data(project);
    std::map<std::string, FitSequenceStage> groups;
    FitSequenceStage magnetic_cells;
    std::map<std::string, std::set<std::string_view>> kept_meanwhile;
    std::map<std::string, std::string> item_at;
    for (const auto& entry : entries) {
        const auto& walk = entry.walk;
        if (!in_scope(project, walk, experiments)) continue;
        // An offset is always fitted, so one the user holds is named.
        const auto* row = group_item(kinds_of(walk), walk);
        if (row && row->group == "profile.cell" && zero_offset_path(walk.path) && fittable(walk) && contains(options.fixed, walk.path))
            plan.held.push_back({walk.path, "profile.cell:user_fixed", walk.parameter->value.get()});
        if (!requested(walk)) continue;
        item_at.emplace(walk.path, item_of(walk));
        const bool estimated = generated_backgrounds.contains(walk.path);
        if (nothing_free && !estimated && !by_itself(row, walk)) continue;
        const std::string group(beside_nuclear(walk) ? std::string_view("structure.moments") : row ? row->group : std::string_view("structure.effects"));
        const auto hold = [&](const std::string& why) { plan.held.push_back({walk.path, std::string(group).append(":").append(why), walk.parameter->value.get()}); };
        if (const auto why = unresolved(walk); !why.empty()) hold(why);
        else if (nothing_free && dense_background(walk)) hold("dense_background");
        else if (without_data.contains(walk.parameter)) hold("no_data");
        else if (no_anchor(row, walk)) hold("no_anchor");
        else {
            auto& stage = beside_nuclear(walk) ? magnetic_cells : groups[group];
            stage.name = group;
            stage.paths.push_back(walk.path);
            stage.parts.resize(2);
            if (row && !row->meanwhile.empty()) kept_meanwhile[group].insert(row->meanwhile);
            if (row && row->half > 0) stage.parts[static_cast<std::size_t>(row->half - 1)].push_back(walk.path);
        }
    }
    if (const auto shape = groups.find("profile.shape"); shape != groups.end()) {
        const auto walks = parameter_entries(project);
        for (const auto* bank : experiments)
            if (const FcjPair pair = fcj_pair(project, walks, std::string(bank->name.value()), shape->second.paths);
                pair.rule == FcjRule::HoldBoth) {
                for (const auto* aperture : {pair.sl, pair.dl}) {
                    // Of two the user ticked one is fitted: they are told only together.
                    if (aperture == pair.sl && !nothing_free) continue;
                    std::erase(shape->second.paths, aperture->path);
                    for (auto& part : shape->second.parts) std::erase(part, aperture->path);
                    plan.held.push_back({aperture->path, "profile.shape:user_apertures", aperture->parameter->value.get()});
                }
            }
    }
    const auto matching = [&](std::string_view item) {
        std::vector<std::string> paths;
        for (const auto& [name, group] : groups)
            std::ranges::copy_if(group.paths, std::back_inserter(paths), [&](const auto& path) { return item_at.at(path).starts_with(item); });
        return paths;
    };
    const auto strengths = atom_strengths(project, std::ranges::any_of(experiments, [](const auto* bank) { return xray_bank(*bank); }));
    for (const auto& [name, with] : kGroupOrder) {
        const auto found = groups.find(std::string(name));
        if (name == "profile.widths" && !calibrated.empty() && calibrated.size() == experiments.size() && found == groups.end())
            plan.stages.push_back({std::string(name), {}, {}, "widths_from_instrument_file"});
        if (found == groups.end() || found->second.paths.empty()) continue;
        auto& stage = found->second;
        // Atoms are halved by how strongly they scatter, the strongest first and hydrogen last; the parts of the other groups
        // are the table's.
        if (stage.parts[0].empty() && stage.parts[1].empty()) {
            const auto row_of = [](const std::string& path) { return path.substr(0, path.find_last_of('.')); };
            const auto strength = [&](const std::string& row) {
                const auto at = strengths.find(row);
                return at == strengths.end() ? 0.0 : at->second;
            };
            std::vector<std::string> rows;
            for (const auto& path : stage.paths)
                if (!contains(rows, row_of(path))) rows.push_back(row_of(path));
            std::ranges::stable_sort(rows, [&](const auto& a, const auto& b) { return strength(a) > strength(b); });
            const std::vector<std::string> front(rows.begin(), rows.begin() + static_cast<std::ptrdiff_t>((rows.size() + 1) / 2));
            for (const auto& path : stage.paths) stage.parts[contains(front, row_of(path)) ? 0 : 1].push_back(path);
        }
        if (stage.parts[0].empty() || stage.parts[1].empty()) stage.parts.clear();
        for (const auto item : kept_meanwhile[stage.name]) {
            const auto held = matching(item);
            stage.meanwhile.insert(stage.meanwhile.end(), held.begin(), held.end());
        }
        plan.stages.push_back(stage);
        plan.stages.back().with = matching(with);
    }
    if (!magnetic_cells.paths.empty()) {
        magnetic_cells.parts.clear();
        magnetic_cells.with = matching(kBackground);
        if (const auto moments = groups.find("structure.moments"); moments != groups.end())
            magnetic_cells.with.insert(magnetic_cells.with.end(), moments->second.paths.begin(), moments->second.paths.end());
        plan.stages.push_back(magnetic_cells);
    }
    return plan;
}

}  // namespace

FitSequencePlan plan_fit_sequence(Project& project, const FitSequenceOptions& given) {
    const FitSequenceOptions options = with_given_paths(project, given);
    Project selected(project);
    select_scope(selected, options);
    return plan_selected(selected, options, {}, magnetic_scales(selected));
}

namespace {

// Runs its action when the scope ends, however it ends.
class FinalAction {
public:
    explicit FinalAction(std::function<void()> action) : action_(std::move(action)) {}
    ~FinalAction() { action_(); }
    FinalAction(const FinalAction&) = delete;
    FinalAction& operator=(const FinalAction&) = delete;

private:
    std::function<void()> action_;
};

struct StageFit {
    FitResultBase result;
    double wss = std::numeric_limits<double>::quiet_NaN();
    std::size_t parameter_count = 0;
    detail::FitRecordLater::Write write_record;  // writes the project's results files for this fit
};

// The fits of a stage may take this many iterations together, or the project's own limit when that is larger. A stage
// that uses them up stops the sequence; one that needs more than kExpectedIterations is reported (ADR-0124). Datasets
// fitted one by one have the budget each. A fit that starts twice for small moments counts both runs, up to twice its
// own limit; its converged end stands.
constexpr int kIterationCeiling = 100;
constexpr int kExpectedIterations = 20;
// The fit of the scales and the background that asks which phases the data show takes this many at most.
constexpr int kPhaseIterations = 20;

// With `bank`, what that dataset has left when the datasets are fitted one by one; else the least any of them has.
int iterations_left(const Project& project, const FitSequenceStageOutcome& outcome, const std::string& bank = {}) {
    const int budget = std::max<int>(project.minimizer_max_iterations, kIterationCeiling);
    if (!bank.empty()) {
        const auto found = outcome.bank_iterations.find(bank);
        return budget - (found == outcome.bank_iterations.end() ? 0 : found->second);
    }
    int spent = outcome.bank_iterations.empty() ? outcome.iterations : 0;
    for (const auto& [name, count] : outcome.bank_iterations) spent = std::max(spent, count);
    return budget - spent;
}

// What each dataset fitted alone has left of its own budget, for the fit that fits them one by one.
std::map<std::string, int> bank_limits(const Project& project, const FitSequenceStageOutcome& outcome,
                                       const std::vector<std::string>& banks) {
    std::map<std::string, int> limits;
    for (const auto& bank : banks) limits[bank] = iterations_left(project, outcome, bank);
    return limits;
}

// The rule that ended a fit, or one of its datasets' own, short of convergence. A fit that finds no better step is done.
std::string unfinished_rule(const FitResultBase& result) {
    for (const auto& bank : result.banks)
        if (!bank.unconverged.empty() && bank.unconverged != "no_accepted_step") return bank.unconverged;
    return result.converged || result.stopping_rule == "no_accepted_step" ? std::string() : result.stopping_rule;
}

// Whether the fit, or one of its datasets' own, stopped because no step lowered it. That is so at a minimum, and also where
// every step runs into something that cannot be calculated: an end like that above another one is no minimum.
bool ended_without_step(const FitResultBase& result) {
    return result.stopping_rule == "no_accepted_step" ||
           std::ranges::any_of(result.banks, [](const auto& bank) { return bank.unconverged == "no_accepted_step"; });
}

// Whether a stage's fits so far took more iterations than one should need, in any one dataset fitted alone.
bool many_iterations(const FitSequenceStageOutcome& outcome) {
    if (outcome.bank_iterations.empty()) return outcome.iterations > kExpectedIterations;
    return std::any_of(outcome.bank_iterations.begin(), outcome.bank_iterations.end(),
                       [](const auto& bank) { return bank.second > kExpectedIterations; });
}

void note_fit(const FitResultBase& result, const std::string& mode, const char* kind, FitSequenceStageOutcome& outcome) {
    std::map<std::string, int> banks;
    if (mode == "independent")
        for (const auto& bank : result.banks) banks[bank.name] += bank.iterations;
    outcome.iterations += result.iterations;
    for (const auto& [bank, count] : banks) outcome.bank_iterations[bank] += count;
    outcome.many_iterations = many_iterations(outcome);
    outcome.fits.push_back({.kind = kind, .chi_square = result.reduced_chi_square, .rwp = result.rwp, .iterations = result.iterations,
                            .stopping_rule = result.stopping_rule, .held = outcome.retry_removed,
                            .bank_iterations = std::move(banks)});
}

// The row of a stage a Stop ended: its last fit was never shown, so nothing measured on that fit stays, nor what was
// held because of it. What the fits before it gave, which were shown, does.
void leave_last_fit_out(FitSequenceStageOutcome& row) {
    row.status = row.reason = "cancelled";
    row.accepted.clear();
    row.chi_square_after = std::numeric_limits<double>::quiet_NaN();
    row.rwp.reset();
    row.stopping_rule.clear();
    row.residual_windows.clear();
    row.pair_first.clear();
    row.pair_second.clear();
    row.pair_correlation = std::numeric_limits<double>::quiet_NaN();
    if (row.fits.empty()) return;
    auto& last = row.fits.back();
    row.retry_removed = last.held;
    if (last.reason == "phase_scales" || last.reason == "scales_first") last.kind = "scales";  // its reason told that
    last.reason = "cancelled";
    last.chi_square = std::numeric_limits<double>::quiet_NaN();
    last.rwp.reset();
    last.stopping_rule.clear();
}

// The sentences on magnetic scales belong to the end the report tells of: another end takes them back.
void drop_scale_warnings(FitSequenceReport& report) {
    std::erase_if(report.hints, [&](const auto& hint) { return contains(report.scale_warnings, hint); });
    report.scale_warnings.clear();
}

// So does the sentence on an estimated background, which only a result has.
void drop_background_note(FitSequenceReport& report) {
    if (const auto note = std::exchange(report.background_note, {}); !note.empty()) std::erase(report.hints, note);
}

// Takes the fitted result out of a report whose project was put back; the stages keep their rows.
void clear_result(FitSequenceReport& report) {
    drop_scale_warnings(report);
    drop_background_note(report);
    report.result.reset();
    report.parameters.clear();
    report.moments.clear();
    report.undetermined.clear();
    report.warnings.clear();
    report.n_points = report.n_free = 0;
    report.rp.reset();
    report.rwp.reset();
    report.rexp.reset();
    report.banks.clear();
    report.relations_added.clear();
    report.relations.clear();
    report.weighted_sum_of_squares = std::numeric_limits<double>::quiet_NaN();
    report.reduced_chi_square = std::numeric_limits<double>::quiet_NaN();
    report.reduced_chi_square_start = std::numeric_limits<double>::quiet_NaN();
}

// A fit looks at every Free flag, those of the experiments left out of the scope too: these are fixed for it. Returns
// the paths it fixed.
std::set<std::string> hold_outside_scope(Project& project) {
    const auto experiments = fitted_experiments(project);
    std::set<std::string> held;
    for (auto& entry : parameter_entries(project)) {
        if (!entry.parameter || !entry.parameter->free || in_scope(project, entry, experiments)) continue;
        held.insert(entry.path);
        entry.parameter->free = false;
    }
    return held;
}

// `start_only` asks for the fit's starting record alone, over the whole scope, and takes no descent step.
StageFit fit_once(Project& candidate, const FitSequenceCallbacks& callbacks, const std::string& mode, int iterations,
                    std::map<std::string, int> bank_limits = {}, bool start_only = false) {
    StageFit outcome;
    std::optional<detail::BankIterationLimits> own_limits;
    if (!bank_limits.empty()) {
        for (const auto& [bank, left] : bank_limits) iterations = std::max(iterations, left);
        own_limits.emplace(std::move(bank_limits));
    }
    // A fit the sequence may not keep leaves the project's results files alone.
    detail::FitRecordLater record_later;
    // The mode picks the entry: several datasets fit jointly, or each alone with its own structures when the project
    // says independent (ADR-0081); the pooled result is the sequence's objective either way.
    candidate.fitting_mode = mode;
    const int declared = candidate.minimizer_max_iterations;
    candidate.minimizer_max_iterations = iterations;
    const auto held_outside_scope = hold_outside_scope(candidate);
    const CancelCallback should_cancel = start_only ? CancelCallback([] { return true; }) : callbacks.should_cancel;
    // The candidate goes on from an earlier fit of the run: a start value that fit changed is told with this one's.
    std::vector<std::string> start_adjustments = candidate.fit_result.start_adjustments;
    if (mode == "independent") {
        require_fittable_free(candidate);
        outcome.result = detail::fit_experiments_independently(
            candidate, callbacks.on_iteration, callbacks.on_start, should_cancel, {},
            start_only ? detail::IndependentProgress::StartOnly : detail::IndependentProgress::Pooled);
    } else {
        outcome.result = mode == "joint" ? candidate.fit_joint(callbacks.on_iteration, callbacks.on_start, should_cancel)
                                         : candidate.fit(callbacks.on_iteration, callbacks.on_start, should_cancel);
    }
    for (auto& moved : candidate.fit_result.start_adjustments)
        if (!contains(start_adjustments, moved)) start_adjustments.push_back(std::move(moved));
    candidate.fit_result.start_adjustments = std::move(start_adjustments);
    outcome.write_record = record_later.take();
    candidate.minimizer_max_iterations = declared;
    if (!held_outside_scope.empty())
        for (auto& entry : parameter_entries(candidate))
            if (held_outside_scope.contains(entry.path)) entry.parameter->free = true;
    const auto& result = outcome.result;
    outcome.parameter_count = result.n_free ? result.n_free : result.values.size();
    // The native objective counts active intensity columns. They have no parameter covariance rows.
    const auto& record = candidate.fit_result;
    if (record.degrees_of_freedom > 0 && record.objective_value) outcome.wss = *record.objective_value;
    return outcome;
}

void set_free(Project& project, const std::set<std::string>& free) {
    const auto experiments = fitted_experiments(project);
    for (auto& entry : parameter_entries(project))
        if (entry.parameter && in_scope(project, entry, experiments)) entry.parameter->free = free.contains(entry.path);
}

// Each dataset's agreement in a fit's result, with its R factors from the fitted experiment.
template <class Result>
std::vector<FitSequenceBank> bank_rows(const Result& result, const Project& fitted) {
    std::vector<FitSequenceBank> rows;
    for (const auto& bank : result.banks) {
        FitSequenceBank row{bank.name, bank.n_points, bank.rwp, bank.chi_square, {}, {}};
        for (const auto& experiment : fitted.experiments)
            if (experiment->name.value() == bank.name) {
                row.rp = experiment->fit_prof_r_factor;
                row.rexp = experiment->fit_prof_wr_expected;
            }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::map<std::string, double> values_of(Project& project) {
    std::map<std::string, double> out;
    for (auto& entry : parameter_entries(project))
        if (entry.parameter) out[entry.path] = entry.parameter->value;
    return out;
}

bool nonnegative_quadratic(double xx, double yy, double zz, double xy, double xz, double yz) {
    const std::array coefficients{xx, yy, zz, xy, xz, yz};
    double scale = 0;
    for (const double value : coefficients) {
        if (!std::isfinite(value)) return false;
        scale = std::max(scale, std::abs(value));
    }
    if (scale == 0) return true;
    const long double divisor = static_cast<long double>(scale);
    // A real symmetric matrix is positive semidefinite exactly when all its principal minors are nonnegative.
    const long double a = static_cast<long double>(xx) / divisor, b = static_cast<long double>(yy) / divisor,
                      c = static_cast<long double>(zz) / divisor, d = static_cast<long double>(xy) / divisor,
                      e = static_cast<long double>(xz) / divisor, f = static_cast<long double>(yz) / divisor;
    const long double xy_minor = a * b - d * d, xz_minor = a * c - e * e, yz_minor = b * c - f * f;
    const long double determinant = a * yz_minor - d * (d * c - e * f) + e * (d * f - e * b);
    return a >= 0 && b >= 0 && c >= 0 && xy_minor >= 0 && xz_minor >= 0 && yz_minor >= 0 && determinant >= 0;
}

// The physical checks on every value the candidate changed (ADR-0124). Empty when all hold, else the failed check.
// The parameters a failed physical check names, of those the fit varied: a scale, an ADP, an occupancy or an extinction
// out of range or a value that is no number, the terms of a displacement tensor, an extinction polynomial or a cell,
// or those of a width that went negative (space-separated). Held at the accepted value they can let the rest of the fit pass. Empty for any other failure.
template <typename Paths>
std::vector<std::string> parameters_checked(const std::string& failure, const Paths& free) {
    const std::string tensor = "check_failed:adp_tensor:";
    std::vector<std::string> held;
    // A check of several values together names what they belong to: a tensor's site, an extinction's bank, a structure.
    const auto take = [&](const std::string& prefix) {
        std::copy_if(free.begin(), free.end(), std::back_inserter(held), [&](const auto& path) { return path.starts_with(prefix); });
    };
    if (failure.starts_with(tensor)) take(failure.substr(tensor.size()) + ".");
    for (const auto& [check, block, category] : {std::array<std::string, 3>{"check_failed:extinction:", "experiment", ".extinction."},
                                                 {"check_failed:cell:", "structure", ".cell."}}) {
        if (!failure.starts_with(check)) continue;
        take(block + category);  // a project's only block has no name in its paths
        take(std::string(block).append("s[").append(failure, check.size()).append("]").append(category));
    }
    if (!held.empty()) return held;
    for (const std::string prefix : {"check_failed:scale:", "check_failed:adp_iso:", "check_failed:occupancy:", "check_failed:extinction:",
                                     "check_failed:non_finite:", "check_failed:width_gauss:", "check_failed:width_lorentz:",
                                     "check_failed:negative:", "check_failed:undetermined:", "check_failed:coordinate:"}) {
        if (!failure.starts_with(prefix)) continue;
        std::istringstream paths(failure.substr(prefix.size()));
        for (std::string path; paths >> path;)
            if (std::find(free.begin(), free.end(), path) != free.end()) held.push_back(path);
    }
    return held;
}

// Whether the bank `name` models extinction with Larson's anisotropic form, whose coefficients are judged together.
bool larson_anisotropic(const std::vector<const BraggPdExperiment*>& experiments, const std::string& name) {
    const auto bank = std::find_if(experiments.begin(), experiments.end(), [&](const auto* experiment) {
        return experiment->name.value() == name;
    });
    return bank != experiments.end() && (*bank)->extinction.type == "larson-anisotropic";
}

// One parameter's value judged on its own (ADR-0124): `<kind>:<path>` for a value that is not physical, else empty.
// The staged fit's check and the plain fit's judgement (ADR-0152) read this one predicate.
std::string scalar_failure(const ParameterEntry& entry, double value, const std::vector<const BraggPdExperiment*>& experiments) {
    if (!std::isfinite(value)) return "non_finite:" + entry.path;
    if (entry.category == "linked_structure" && entry.name == "scale" && (value < 0 || (value == 0 && entry.parameter->free.get())))
        return "scale:" + entry.path;
    if (entry.category == "atom_site" && entry.name == "adp_iso" && value < 0) return "adp_iso:" + entry.path;
    if (entry.category == "atom_site" && entry.name == "occupancy" && (value < 0 || value > 1)) return "occupancy:" + entry.path;
    if (entry.category == "extinction" && value < 0 && !larson_anisotropic(experiments, entry.block_name))
        return "extinction:" + entry.path;
    return {};
}

// A width term that moved: its path, its kind (broad_gauss or broad_lorentz), the phase whose row holds it (empty
// for an instrument term, which every phase of the bank reads), the reflection a special reflection's own term is
// for, and its value.
struct MovedWidth {
    std::string path, kind, phase;
    double value = 0.0;
    std::optional<std::array<int, 3>> hkl{};
};

// The special reflection whose term `entry` is; null for any other term. Only that reflection's width reads it.
const SpecialReflection* special_reflection_of(const std::vector<const BraggPdExperiment*>& experiments, const ParameterEntry& entry) {
    if (entry.category != "special_reflection") return nullptr;
    for (const auto* bank : experiments) {
        for (const auto& row : bank->special_reflections)
            if (entry.parameter == &row->broad_gauss_sigma_0 || entry.parameter == &row->broad_lorentz_gamma_0) return row.get();
    }
    return nullptr;
}

// Whether crysta gives the bank's reflections a Lorentzian width of their own: a TCH profile's X, Y, Z or the gammas,
// with the sample's. The other profiles have none, whatever such terms the bank or a phase still holds.
bool has_lorentzian_width(const BraggPdExperiment& bank) {
    const std::string profile = effective_peak_type(bank);
    return bank.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH ? cwl_profile_slots(profile).lorentz_xy
                                                                          : detail::tof_profile_declares(profile, "broad_lorentz_gamma_0");
}

constexpr std::array kHoldReasons{"engine_refusal:", "physical_check:", "negative:", "undetermined:", "correlated:"};
std::string joined_names(const std::vector<std::string>& paths) {
    std::string names;
    for (const auto& path : paths) names += (names.empty() ? "" : " ") + path;
    return names;
}

// Why a fit held what `failure` names, as the stage's reason says it; its rule is the same without the parameters.
std::string hold_reason(const std::string& failure) {
    const auto check = failure.substr(failure.find(':') + 1);
    const bool own = std::any_of(kHoldReasons.begin(), kHoldReasons.end(), [&](const char* kind) { return check.starts_with(kind); });
    return (own ? "" : "physical_check:") + check;
}
std::string hold_rule_of(const std::string& failure) {
    const auto reason = hold_reason(failure);
    const auto kind = reason.starts_with("physical_check:") ? reason.find(':') + 1 : 0;
    return reason.substr(0, reason.find(':', kind));
}

// A term of an experiment by its name alone, with the experiment where there are several.
std::string short_name(const std::string& name, bool several) {
    return name.substr(name.find_last_of('.') + 1) + (several ? " of " + name.substr(0, name.find('.')) : "");
}

// Why a lower end was not kept, for the user.
std::string refused_words(const std::string& failure) {
    const auto begins = [&](std::string_view with) { return failure.starts_with(with); };
    if (failure == "mixing_outside") return "its peak shape is not physical";
    if (failure == "value_not_physical") return "its value is not physical";
    if (failure == "no_real_improvement:uncertain") return "its s.u. is too large for its value";
    if (failure == "no_real_improvement:small") return "its value is too close to that of no correction";
    if (failure == "no_real_improvement:below_zero") return "a displacement stays below zero with it";
    if (failure == "no_real_improvement" || failure == "not_lower") return "the data do not need it clearly enough";
    if (failure == "too_many_iterations" || begins("not_converged")) return "the fit did not come to an end";
    if (begins("engine_refusal")) return "the pattern cannot be calculated with its values";
    if (begins("check_failed:undetermined") || begins("check_failed:correlated")) return "the data do not determine all its values";
    if (begins("check_failed:negative")) return "a value that cannot be negative is below zero";
    if (begins("check_failed:coordinate")) return "a coordinate the data do not tell is far from its start";
    if (begins("check_failed:component_degraded")) return "one dataset fits worse";
    if (begins("check_failed:")) return "some of its values are not physical";
    return "with what had to be held the fit is worse";
}

// The fitted Lorentzian terms below zero (ADR-0124). Empty when there is none.
std::string negative_lorentzian(Project& fitted, const std::set<std::string>& free) {
    std::string names;
    for (const auto& entry : parameter_entries(fitted))
        if (entry.parameter && free.contains(entry.path) && lorentzian(entry.path) && entry.parameter->value.get() < 0)
            names += (names.empty() ? "negative:" : " ") + entry.path;
    return names;
}

// Whether `parameter` is a copy of a shared value whose fitted member, another one of the group, has an s.u.
bool follows_fitted(Project& project, Parameter& parameter) {
    if (!parametric_shared(project, parameter)) return false;
    const auto group = shared_group(project, parameter);
    return std::ranges::any_of(group, [&](const Parameter* member) {
        return member != &parameter && member->uncertainty.get().value_or(0.0) > 0;
    });
}

bool phase_scale(const ParameterEntry& entry) {
    return entry.parameter && entry.category == "linked_structure" && entry.name == "scale";
}

bool isotropic_displacement(const ParameterEntry& entry) {
    return entry.category == "atom_site" && entry.name == "adp_iso";
}

// The terms a model may do without, or a shift of the axis. Only they are held for being weak, but for the zero offset: it
// says how well the sample or the detector is placed, which is never exactly zero. A scale, a cell, a coordinate, a
// displacement and a magnetic moment never are.
bool may_be_absent(std::string_view path) {
    const auto term = term_of(path);
    if (optional_term(path) || term.starts_with("broad_") || term == "calib_twotheta_offset" || term == "calib_d_to_tof_offset" ||
        term.starts_with("calib_sample_"))
        return true;
    return std::ranges::any_of(std::array{".absorption", ".surface_roughness", ".extinction", ".preferred_orientation["},
                               [&](std::string_view part) { return path.find(part) != std::string_view::npos; });
}

// The parameters of `asked` whose value is less than two of its s.u. (ADR-0124), the least determined first; one without an
// s.u. is not determined at all. Only terms a model may do without are asked, and any other, a zero offset too, that has no
// s.u., unless `any`. Of two that only their correlation leaves undetermined the better one stays: with the other held its
// s.u. shrinks by sqrt(1 - r^2). Empty when the fit determined them all.
std::string undetermined(Project& fitted, const std::vector<fit_sequence_rules::Pair>& pairs, const std::set<std::string>& asked,
                         bool any = false) {
    std::vector<std::pair<double, std::string>> weak;
    std::set<const Parameter*> judged;
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !asked.contains(entry.path)) continue;
        const std::optional<double> su = entry.parameter->uncertainty.get().number();
        if ((zero_offset_path(entry.path) || (!any && !may_be_absent(entry.path))) && su && std::isfinite(*su) && *su > 0) continue;
        // The members of a shared value have one value and one s.u.: the first that has it is judged for all. Sharing
        // that does not apply in this fit exempts nothing.
        if (parametric_shared(fitted, *entry.parameter)) {
            if (!su && follows_fitted(fitted, *entry.parameter)) continue;
            const auto group = shared_group(fitted, *entry.parameter);
            if (std::ranges::any_of(group, [&](const Parameter* member) { return judged.contains(member); })) continue;
            judged.insert(entry.parameter);
        }
        const double ratio = su && std::isfinite(*su) && *su > 0 ? std::abs(entry.parameter->value.get() - no_effect(entry.path)) / *su : 0.0;
        // One below zero is judged at the end of the run.
        if (ratio > 0 && isotropic_displacement(entry) && entry.parameter->value.get() < 0)
            continue;
        if (ratio < kDetermined) weak.emplace_back(ratio, entry.path);
    }
    std::sort(weak.begin(), weak.end());
    std::map<std::pair<std::string, std::string>, double> correlation;
    for (const auto& pair : pairs) correlation[std::minmax(pair.first, pair.second)] = pair.correlation;
    std::vector<std::string> held;
    for (const auto& [ratio, path] : weak) {
        if (std::any_of(held.begin(), held.end(), [&](const auto& other) {
                const auto found = correlation.find(std::minmax(other, path));
                return found != correlation.end() && ratio >= kDetermined * std::sqrt(1 - found->second * found->second);
            })) continue;
        held.push_back(path);
    }
    std::string names;
    for (const auto& path : held) names += (names.empty() ? "undetermined:" : " ") + path;
    return names;
}

// Of the terms a fit left undetermined, the half that the data tell least: the smallest values in
// units of their s.u. One without an s.u. comes after those, as it often lacks it only because of
// them.
std::vector<std::string> least_determined(Project& fitted, std::vector<std::string> weak) {
    std::map<std::string, double> told;
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !contains(weak, entry.path)) continue;
        const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
        const double away = std::abs(entry.parameter->value.get() - no_effect(entry.path));
        if (su > 0) told[entry.path] = away / su;
    }
    std::ranges::stable_sort(weak, {}, [&](const std::string& path) {
        const auto at = told.find(path);
        return at == told.end() ? std::numeric_limits<double>::infinity() : at->second;
    });
    weak.resize((weak.size() + 1) / 2);
    return weak;
}

// The phase a parameter belongs to: its structure, or the one a row of an experiment is about.
std::string phase_of(const ParameterEntry& entry) {
    if (entry.block_kind == "structure") return entry.block_name;
    const bool own = entry.category == "linked_structure" || entry.category == "preferred_orientation" ||
                     entry.category.starts_with(edi::microstructure::kCategory);
    return own ? entry.row_label : std::string();
}

// Whether no fitted experiment has `phase` with a scale other than zero.
bool absent(const Project& project, const std::string& phase) {
    bool found = false;
    const auto experiments = fitted_experiments(project);
    for (const auto& entry : parameter_entries(const_cast<Project&>(project))) {
        if (!phase_scale(entry) || entry.row_label != phase || !in_scope(project, entry, experiments)) continue;
        if (entry.parameter->value.get() != 0) return false;
        found = true;
    }
    return found;
}

// Terms without an s.u. are told only together with others: one of them is held, the rest may then have theirs. First one that
// the model may do without, or an effect that is weak itself and takes the s.u. from the others; a scale and a cell come last.
// Never one of `told`, which cost too much to hold, nor one that `other_fit` says is fitted apart from all of `named`. Empty
// when each of `named` has its s.u.
std::vector<std::string> one_of_several(Project& fitted, const std::vector<std::string>& named, const std::set<std::string>& free,
                                        const std::set<std::string>& told, const std::function<bool(const std::string&)>& other_fit) {
    std::map<std::string, double> ratio;  // of those with an s.u.
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !free.contains(entry.path)) continue;
        const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
        if (su > 0) ratio[entry.path] = std::abs(entry.parameter->value.get() - no_effect(entry.path)) / su;
    }
    const auto without = [&](const std::string& path) { return !ratio.contains(path); };
    if (std::ranges::none_of(named, without)) return {};
    // Those with an s.u. are weak by themselves and are held as they are.
    std::vector<std::string> weak;
    std::ranges::copy_if(named, std::back_inserter(weak), [&](const auto& path) { return !without(path); });
    if (!weak.empty()) return weak;
    // Absorption acts as a scale and a displacement together: with one of these not told it is the one to go.
    const bool as_absorption = std::ranges::any_of(named, [](const auto& path) { return path.ends_with(".scale") || path.ends_with(".adp_iso"); });
    const auto place = [&](const std::string& path) {
        const auto is = [&](std::string_view part) { return path.find(part) != std::string::npos; };
        if (as_absorption && is(".absorption.")) return 0;
        const bool effect = is(".absorption") || is(".surface_roughness") || is(".extinction") || is(".preferred_orientation[");
        const bool moment = is(".atom_site_moment[") || is(".iso_magneticmode[");
        if (without(path) && may_be_absent(path)) return zero_offset_path(path) ? 1 : 0;
        if (!without(path)) return ratio.at(path) < kDetermined && !zero_offset_path(path) && (effect || may_be_absent(path)) ? 1 : 9;
        if (effect) return 1;
        if (moment) return 2;
        if (is(".background")) return 3;
        if (is(".adp_")) return 4;
        if (is(".fract_")) return 5;
        return is(".cell.") || path.ends_with(".scale") ? 7 : 6;
    };
    std::string best;
    for (const auto& path : free)
        if ((contains(named, path) || !without(path)) && !told.contains(path) && !other_fit(path) && place(path) < 9 && (best.empty() || place(path) < place(best))) best = path;
    if (best.empty()) return {};
    // Background points in a part of the pattern that is not fitted have no effect at all: they go together.
    const auto point = best.find(".background[");
    if (point == std::string::npos) return {best};
    const auto pattern = best.substr(0, point + 12);
    std::vector<std::string> points;
    std::ranges::copy_if(named, std::back_inserter(points), [&](const auto& path) { return path.starts_with(pattern) && without(path) && !told.contains(path); });
    return points.empty() ? std::vector<std::string>{best} : points;
}

// How many times its reduced chi-square one more parameter lowers a sum of squares when the data
// tell it (ADR-0124).
constexpr double kTold = 4.0;
// Whether holding this many terms makes the fit worse than that: then the hold does not stand, whatever it was for.
bool costs_too_much(double rise, std::size_t held, double reduced_chi_square) {
    return rise > kTold * static_cast<double>(held) * reduced_chi_square;
}
// Those of `asked` that a fit without a covariance gave no s.u.: the fit could not tell them, and the rest may be fine
// without them. Only when others of them have one: a fit that gave none says nothing about which to hold.
std::string without_su(Project& fitted, const std::set<std::string>& population, const std::set<std::string>& asked) {
    std::set<std::string> missing;
    std::size_t varied = 0;
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !asked.contains(entry.path) || !population.contains(entry.path)) continue;
        ++varied;
        const std::optional<double> su = entry.parameter->uncertainty.get().number();
        if (!su || !std::isfinite(*su) || !(*su > 0)) missing.insert(entry.path);
    }
    if (missing.empty() || missing.size() == varied) return {};
    return undetermined(fitted, {}, missing, true);
}

// A peak shape that touches its limit at one place of the fitted range: the constant term follows the others there. A
// pseudo-Voigt share does so at one end, a squared Gaussian width where it is smallest.
struct Touching {
    std::string bank, level, slope;  // the dataset and the paths of the two terms
    double two_theta = 0.0, limit = 0.0;  // the place, of a width as a d-spacing
    bool width = false;
    double start = 0.0;  // the constant term of a width where its fit begins
    std::map<std::string, double> more{};  // the other terms of a width, each with what one of it adds to the width there
    bool second = false;  // the term that follows with the constant one where a width is tied at two places
    static std::string width_key(const std::string& bank) { return bank + " width"; }
    [[nodiscard]] std::string key() const { return width ? width_key(bank) + (second ? " second" : "") : bank; }
};

// Where the squared Gaussian width of a dataset is smallest over the fitted range, as the fit judges it.
struct Narrowest {
    std::string phase;
    std::array<int, 3> hkl{};
    double d = 0.0, x = 0.0, gauss = std::numeric_limits<double>::infinity(), widest = 0.0;
    bool second = false;  // the second line of a doublet
    [[nodiscard]] bool same(const Narrowest& other) const { return phase == other.phase && hkl == other.hkl && second == other.second; }
};
// The smallest width a tied constant term leaves, of the largest one squared.
constexpr double kNarrowest = 1e-6;
// A dataset's width is tied this many times at most, as another place can be the smallest after a fit.
constexpr int kWidthTies = 10;
// After this many swings between two places both are tied, whatever lies between them.
constexpr std::size_t kSwings = 4;
// A fit with a tied width: its terms, where it was tied and where the smallest width was after it.
struct WidthEnd {
    std::map<std::string, double> terms;
    double tied = 0.0, smallest = 0.0;
};

// A fitted value with its s.u., or with the word that the fit gave none.
std::string fitted_text(double value, const std::optional<double>& su, const std::string& rule) {
    return su ? value_su_text(value, *su, rule) : undetermined_text(value) + " without an s.u.";
}

// The banks whose pseudo-Voigt has a Lorentzian share far outside 0 to 1 at a reflection in the fitted range: the sign of a
// fit that ended in a wrong minimum. Good fits of the examples have up to 0.13, where the share changes with the angle, at an
// end of the pattern; the wrong ends have 0.45 and more. Each bank with the share farthest outside and its angle.
constexpr double kMixingOutside = 0.25;
struct Mixing {
    double share = 0.0, two_theta = 0.0;
    double low = 0.0, high = 0.0;       // the ends of the fitted range
    double at_low = 0.0, at_high = 0.0; // and the share there
};
std::map<std::string, Mixing> mixing_outside(const Project& fitted, const std::set<std::string>& free, double by = kMixingOutside,
                                             const std::map<std::string, Touching>* touching = nullptr) {
    std::map<std::string, Mixing> found;
    for (const auto index : fit_context(fitted)) {
        const auto& bank = *fitted.experiments[index];
        if (bank.calculation_only || !bank.data || bank.effective_beam_mode() != BeamModeEnum::CONSTANT_WAVELENGTH || !cwl_profile_slots(effective_peak_type(bank)).mixing_eta) continue;
        const std::string name(bank.name.value());
        if (std::ranges::none_of(free, [&](const auto& path) {
                return path.find(".mixing_eta_") != std::string::npos && (path.starts_with("experiment.") || path.find("[" + name + "]") != std::string::npos);
            }))
            continue;
        const auto source = capture_pattern(fitted, index);
        if (!source.x) continue;
        const auto included = [&](double x) {
            return std::isfinite(x) && std::ranges::none_of(source.excluded, [&](const auto& band) { return x >= band.x_min && x <= band.x_max; });
        };
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (const double x : *source.x)
            if (included(x)) { low = std::min(low, x); high = std::max(high, x); }
        const auto term = [](const OptionalParameter& parameter) { return parameter ? parameter->value.get() : 0.0; };
        const double eta_0 = term(bank.peak.mixing_eta_0), eta_1 = term(bank.peak.mixing_eta_1);
        double farthest = by;
        for (const double x : bank.refln.position) {
            const double share = eta_0 + eta_1 * x, outside = std::max(-share, share - 1.0);
            if (!(x >= low && x <= high && included(x) && outside > farthest)) continue;
            farthest = outside;
            found[name] = {share, x, low, high, eta_0 + eta_1 * low, eta_0 + eta_1 * high};
        }
        // One that touches its limit at one end of the range is judged at the other end too, with a reflection there or not.
        if (touching && touching->contains(name))
            for (const double x : {low, high}) {
                const double share = eta_0 + eta_1 * x, outside = std::max(-share, share - 1.0);
                if (!(outside > farthest)) continue;
                farthest = outside;
                found[name] = {share, x, low, high, eta_0 + eta_1 * low, eta_0 + eta_1 * high};
            }
    }
    return found;
}

// Sets that as a relation of a copy for one fit; what is returned takes it off again, with the values it led to.
std::function<void()> touch(Project& copy, const std::map<std::string, Touching>& touching) {
    if (touching.empty()) return [] {};
    using namespace assistant::detail;
    std::vector<NativeAliasInput> aliases;
    std::vector<NativeConstraintInput> constraints;
    const auto entries = parameter_entries(copy);
    const auto id_of = [&](const std::string& path) {
        const auto entry = std::ranges::find(entries, path, &ParameterEntry::path);
        if (entry == entries.end()) throw std::invalid_argument("a peak shape term is not in the project");
        const auto name = edi_name_of(*entry);
        for (const auto& row : copy.aliases)
            if (row->parameter_unique_name.value() == name) return std::string(row->id.value());
        const std::string id = "touching_" + std::to_string(aliases.size());
        aliases.push_back({id, path});
        return id;
    };
    for (const auto& [bank, row] : touching) {
        if (row.width && row.more.empty()) continue;  // the constant term alone is held where it is
        const auto level = id_of(row.level), slope = row.width ? std::string() : id_of(row.slope);
        std::string line = level;
        line.append(" = ").append(detail::relation_number(row.limit));
        if (row.width)
            for (const auto& [path, factor] : row.more) line.append(factor > 0 ? " - " : " + ").append(detail::relation_number(std::abs(factor))).append(" * ").append(id_of(path));
        else line.append(" - ").append(detail::relation_number(row.two_theta)).append(" * ").append(slope);
        constraints.push_back({level, line, true});
    }
    auto rows = copy.aliases;
    auto rules = copy.constraints;
    prepare_relation_append(copy, aliases, constraints)();
    complete_relations(copy);
    return [&copy, &touching, rows = std::move(rows), rules = std::move(rules), done = false]() mutable {
        if (std::exchange(done, true)) return;
        copy.aliases = std::move(rows);
        copy.constraints = std::move(rules);
        for (auto& entry : parameter_entries(copy))
            if (entry.parameter && std::ranges::any_of(touching, [&](const auto& row) { return row.second.level == entry.path; })) {
                entry.parameter->dependence = Dependence::Independent;
                entry.parameter->free = false;
                entry.parameter->uncertainty = Uncertainty::none();
            }
    };
}

// How many times too small the s.u. of a powder fit are, as the misfits of neighbouring points go together (Bérar and
// Lelann, 1991): the squares of the summed misfits of each run of one sign, against the sum of the squares.
double neighbour_factor(Project& fitted) {
    double together = 0, single = 0;
    for (const auto* bank : fitted_experiments(fitted)) {
        if (!bank->data) continue;
        const auto& data = *bank->data;
        const std::size_t count = std::min({data.intensity_meas.size(), data.intensity_meas_su.size(), data.intensity_calc.size()});
        double run = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const double off = (data.intensity_meas[i] - data.intensity_calc[i]) / data.intensity_meas_su[i];
            if (!std::isfinite(off) || !(data.intensity_meas_su[i] > 0)) continue;
            if (off * run < 0) {
                together += run * run;
                run = 0;
            }
            run += off;
            single += off * off;
        }
        together += run * run;
    }
    return single > 0 && together > single ? std::sqrt(together / single) : 1.0;
}

// Switches an effect on in one experiment and gives the paths of its parameters; none where the project has the effect or
// the experiment cannot have it.
std::vector<std::string> switch_on(Project& project, ExperimentBase& experiment, const TriedEffect& effect) {
    const auto terms = [&] {
        std::vector<std::string> paths;
        bool neutral = true;
        for (const auto& entry : parameter_entries(project))
            if (entry.parameter && entry.block_kind == "experiment" && entry.block_name == experiment.name.value() && entry.category == effect.category && entry.name != "crystal_radius") {
                paths.push_back(entry.path);
                neutral = neutral && entry.parameter->value.get() == no_effect(entry.path);
            }
        return neutral ? paths : std::vector<std::string>();
    };
    // One that is there and does nothing is tried as the project has it.
    const std::string type(effect.type);
    if (effect.category == "surface_roughness") {
        if (experiment.surface_roughness.declared()) return terms();
        if (!surface_roughness_refusal(experiment).empty()) return {};
        select_surface_roughness(experiment, type);
    } else if (effect.category == "absorption") {
        if (experiment.absorption.type.value_or("none") != "none") return terms();
        select_absorption(experiment, type);
    } else {
        if (experiment.extinction.type.value_or("none") != "none") return terms();
        select_extinction(experiment, type);
    }
    return terms();
}

// Whether an isotropic displacement is this many of its s.u. below zero.
bool displacement_below_zero(Project& fitted, const std::set<std::string>& free, double sizes) {
    return std::ranges::any_of(parameter_entries(fitted), [&](const ParameterEntry& entry) {
        if (!entry.parameter || !free.contains(entry.path) || !isotropic_displacement(entry)) return false;
        const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
        return su > 0 && entry.parameter->value.get() < -sizes * su;
    });
}

// The project with plain widths in place of its own, calculated: where its reflections are when its own widths let
// crysta calculate nothing. None when that is refused too.
// Filled where it stays: a project moved after its calculation no longer counts as calculated.
void with_plain_widths(const Project& project, std::optional<Project>& plain) {
    plain.emplace(project);
    for (const auto& entry : parameter_entries(*plain)) {
        if (entry.parameter == nullptr) continue;
        if (entry.name == "broad_gauss_w") entry.parameter->value = 0.1;
        else if (entry.name == "broad_gauss_sigma_0") entry.parameter->value = 100.0;
        else if (entry.name.starts_with("broad_gauss") || entry.name.starts_with("broad_lorentz")) entry.parameter->value = 0.0;
    }
    try {
        plain->calculate();
    } catch (const std::exception&) {
        plain.reset();
    }
}

// Whether a displacement tensor is positive. `zero`: its terms that are zero and not fitted.
bool tensor_positive(const std::map<std::string, double>& tensor, const std::set<std::string>& zero) {
    const auto get = [&](const char* key) {
        const auto it = tensor.find(key);
        return it == tensor.end() ? std::numeric_limits<double>::quiet_NaN() : it->second;
    };
    std::array<double, 3> along{get("adp_11"), get("adp_22"), get("adp_33")};
    // Along an axis whose terms are all held at zero the atom has no displacement: the others are judged.
    const std::array<std::array<const char*, 3>, 3> axes{{{"adp_11", "adp_12", "adp_13"},
                                                          {"adp_22", "adp_12", "adp_23"},
                                                          {"adp_33", "adp_13", "adp_23"}}};
    for (std::size_t axis = 0; axis < 3; ++axis)
        if (std::ranges::all_of(axes[axis], [&](const char* term) { return zero.contains(term); })) along[axis] = 1.0;
    return fit_sequence_rules::positive_definite(along[0], along[1], along[2], get("adp_12"), get("adp_13"), get("adp_23"));
}

// `every` judges every parameter in scope as moved (a finished fit, judged on its result alone: the owner,
// 2026-12-18); `widths_only` leaves the per-parameter checks to the caller and judges the widths over the fitted range,
// every failing bank and phase named (`first_only` off), where a stage stops at the first.
// `varied` names what the judged fit varied; without it, the candidate's own fit's list says so, and before any fit
// what is free.
// `stopped` ends the walk over the widths early; what it found so far is then no judgement.
std::vector<std::string> physical_failures(Project& accepted, Project& candidate, bool every, bool widths_only, bool first_only,
                                           const std::set<std::string>* varied = nullptr, std::map<std::string, Narrowest>* narrowest = nullptr,
                                           const CancelCallback& stopped = {}) {
    const auto halted = [&stopped] { return stopped && stopped(); };
    const auto before = values_of(accepted);
    const auto experiments = fitted_experiments(candidate);
    const auto entries = parameter_entries(candidate);
    std::set<const Parameter*> varied_here;
    std::set<std::string> listed;
    if (varied == nullptr && candidate.fit_result.held()) {
        listed = varied_by_fit(candidate);
        varied = &listed;
    }
    if (varied != nullptr)
        for (const NamedSlot& slot : named_slots(candidate))
            if (varied->contains(slot.unique_name)) varied_here.insert(slot.parameter);
    const auto was_varied = [&](const Parameter& parameter) {
        return varied != nullptr ? varied_here.contains(&parameter) : parameter.free.get();
    };
    std::set<std::string> changed_cells, changed_profiles, changed_tensors, changed_extinction;
    std::map<std::string, std::vector<MovedWidth>> moved_widths;  // by bank
    // By bank: whose Lorentzian terms are not 0 or were fitted, "" the bank's own.
    std::map<std::string, std::set<std::string>> lorentzian;
    // The same for a special reflection's own terms, by bank: its structure's key and its Laue orbit's.
    std::map<std::string, std::set<std::pair<std::string, std::array<int, 3>>>> special_lorentzian;
    // One h k l of each Laue orbit: a special reflection's row may name any of the orbit's members.
    const auto orbit_keys = [&candidate](const std::string& structure_id, const std::vector<std::array<int, 3>>& hkl) {
        for (const auto& structure : candidate.structures) {
            if (datablock_key(structure->name.value(), "structure") != datablock_key(structure_id, "structure")) continue;
            try {
                return extracted_intensity_keys(*structure, hkl);
            } catch (const std::exception&) {
                break;  // a symmetry that does not resolve: the indices as written
            }
        }
        return hkl;
    };
    const auto orbit_of = [&orbit_keys](const SpecialReflection& row) {
        return orbit_keys(row.structure_id.value(), {{row.index_h.get(), row.index_k.get(), row.index_l.get()}}).front();
    };
    std::map<std::string, std::map<std::string, double>> tensors;
    std::map<std::string, std::set<std::string>> held_at_zero;  // a tensor's terms that are zero and not fitted
    for (const auto& entry : entries) {
        if (!entry.parameter || !in_scope(candidate, entry, experiments)) continue;
        const double value = entry.parameter->value;
        const auto old = before.find(entry.path);
        const bool moved = every || old == before.end() ||
                           (old->second != value && !(std::isnan(old->second) && std::isnan(value)));
        if (entry.category == "atom_site_aniso") {
            const auto prefix = entry.path.substr(0, entry.path.find_last_of('.'));
            tensors[prefix][entry.name] = value;
            if (value == 0 && !was_varied(*entry.parameter)) held_at_zero[prefix].insert(entry.name);
            if (moved) changed_tensors.insert(prefix);
        }
        const SpecialReflection* const special = special_reflection_of(experiments, entry);
        // A term the calculation does not read, as one of a size or strain model not chosen, is no part of the width.
        if (entry.name.starts_with("broad_lorentz") && entry.parameter->fit_blocker != FitBlocker::Data &&
            (value != 0 || was_varied(*entry.parameter))) {
            if (special != nullptr)
                special_lorentzian[entry.block_name].emplace(datablock_key(special->structure_id.value(), "structure"), orbit_of(*special));
            else
                lorentzian[entry.block_name].insert(
                    entry.category.starts_with(edi::microstructure::kCategory) ? datablock_key(entry.row_label, "structure") : std::string());
        }
        // A width term that was fitted is judged where it ended, its start included.
        const bool fitted_width = was_varied(*entry.parameter) && (entry.name.starts_with("broad_gauss") || entry.name.starts_with("broad_lorentz"));
        if (!moved && !fitted_width) continue;
        // A value that is not a number is the caller's finding when only the widths are judged here: the scan of the
        // banks still runs.
        if (!std::isfinite(value) && !widths_only) return {"non_finite:" + entry.path};
        if (entry.category == "cell") changed_cells.insert(entry.block_name);
        // Anything a width reads: the profile, every size and strain term (shape, coefficients, the isotropic terms),
        // a special reflection's own terms and the beam. A cell move reaches the widths through d and the direction, below.
        if (entry.category == "peak_profile" || entry.category == "instrument_profile" || entry.category.starts_with(edi::microstructure::kCategory) ||
            special != nullptr ||
            (entry.category == "instrument" &&
            (entry.name.starts_with("calib_") || entry.name.starts_with("setup_wavelength"))))
            changed_profiles.insert(entry.block_name);
        for (const std::string kind : {"broad_gauss", "broad_lorentz"}) {
            if (!entry.name.starts_with(kind)) continue;
            const bool phase_term = entry.category.starts_with(edi::microstructure::kCategory);
            if (special != nullptr)
                moved_widths[entry.block_name].push_back({entry.path, kind, special->structure_id.value(), value, orbit_of(*special)});
            else
                moved_widths[entry.block_name].push_back({entry.path, kind, phase_term ? entry.row_label : std::string(), value});
        }
        if (widths_only) continue;
        if (entry.category == "extinction" && entry.name.starts_with("coefficient_") &&
            larson_anisotropic(experiments, entry.block_name))
            changed_extinction.insert(entry.block_name);
        // A displacement below zero is judged once, at the end of the run (ADR-0171).
        if (const std::string failure = scalar_failure(entry, value, experiments);
            !failure.empty() && !failure.starts_with("adp_iso:"))
            return {failure};
    }
    for (const auto* bank : experiments) {
        for (const auto& link : bank->linked_structures) {
            for (const auto& structure : changed_cells) {
                if (datablock_key(link->structure_id.value(), "structure") == datablock_key(structure, "structure"))
                    changed_profiles.insert(std::string(bank->name.value()));
            }
        }
    }
    for (const auto* bank : experiments) {
        const std::string name(bank->name.value());
        if (widths_only || !changed_extinction.contains(name)) continue;
        const auto& model = bank->extinction;
        const auto coefficient = [](const OptionalParameter& term) { return term ? term->value.get() : 0.0; };
        // The polynomial uses x12*h*k, so its symmetric matrix has x12/2 in both off-diagonal entries.
        if (!nonnegative_quadratic(coefficient(model.coefficient_11), coefficient(model.coefficient_22),
                                   coefficient(model.coefficient_33), coefficient(model.coefficient_12) / 2,
                                   coefficient(model.coefficient_13) / 2, coefficient(model.coefficient_23) / 2))
            return {"extinction:" + name};
    }
    for (const auto& structure : candidate.structures) {
        if (widths_only || !changed_cells.contains(structure->name.value())) continue;
        const auto& cell = structure->cell;
        const double a = cell.length_a.value, b = cell.length_b.value, c = cell.length_c.value;
        const double deg = std::numbers::pi / 180.0;
        const double alpha = cell.angle_alpha.value, beta = cell.angle_beta.value, gamma = cell.angle_gamma.value;
        if (!(a > 0 && b > 0 && c > 0 && alpha > 0 && alpha < 180 && beta > 0 && beta < 180 &&
              gamma > 0 && gamma < 180 &&
              fit_sequence_rules::positive_definite(1, 1, 1, std::cos(gamma * deg),
                                                     std::cos(beta * deg), std::cos(alpha * deg))))
            return {"cell:" + structure->name.value()};
    }
    for (const auto& prefix : changed_tensors) {
        if (widths_only) break;
        if (!tensor_positive(tensors.at(prefix), held_at_zero[prefix])) return {"adp_tensor:" + prefix};
    }

    std::vector<std::string> failures;
    // Crysta calculates no pattern with a width that is not positive, the very case a finished fit is judged for: the
    // reflections are then placed by the project with plain widths, and the fitted widths judged there.
    std::optional<Project> plain;
    bool plain_asked = false;
    for (const auto index : fit_context(candidate)) {
        if ((first_only && !failures.empty()) || halted()) break;
        const auto& bank = *candidate.experiments[index];
        const std::string name(bank.name.value());
        if (!bank.data || bank.calculation_only || !changed_profiles.contains(name)) continue;
        std::string unavailable = "check_unavailable:width:" + name;
        auto source = capture_pattern(candidate, index);
        if (widths_only && !source.current) {
            if (!std::exchange(plain_asked, true)) with_plain_widths(candidate, plain);
            if (plain) source = capture_pattern(*plain, index);
        }
        const auto& placed = plain && !bank.computed_current() ? *plain->experiments[index] : bank;
        const auto& refln = placed.refln;
        if (!source.current || !source.x || source.x->empty() || refln.position.empty() ||
            refln.position.size() != refln.d_spacing.size()) {
            failures.push_back(unavailable);
            continue;
        }
        const auto included = [&](double x) {
            return std::isfinite(x) && std::none_of(source.excluded.begin(), source.excluded.end(),
                [&](const auto& band) { return x >= band.x_min && x <= band.x_max; });
        };
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (const double x : *source.x)
            if (included(x)) { low = std::min(low, x); high = std::max(high, x); }

        // Each reflection's widths as crysta's calculation composes them: the instrument's terms, Z included, and the
        // phase's isotropic and directional sample terms, for each line of a CW doublet at its own wavelength. A
        // duplicate formula here once missed Z and every directional model. Every reflection is evaluated, as one
        // whose first line falls outside the fitted range may have its second line inside.
        std::map<std::string, std::vector<std::size_t>> rows_of;
        bool rows_usable = true;
        for (std::size_t row = 0; row < refln.position.size() && rows_usable; ++row) {
            const double x = refln.position[row];
            const double d = refln.d_spacing[row];
            rows_usable = std::isfinite(x) && std::isfinite(d) && d > 0 && row < refln.structure_id.size() &&
                          row < refln.index_h.size() && row < refln.index_k.size() && row < refln.index_l.size();
            if (rows_usable) rows_of[refln.structure_id[row]].push_back(row);
        }
        if (!rows_usable) {
            failures.push_back(unavailable);
            continue;
        }
        const auto fitted = [&](double x) { return x >= low && x <= high && included(x); };
        // Every width finding names its bank and its phase, whatever terms moved (`bank:<name> phase:<id>` last), so
        // two phases or two banks failing alike stay two findings and one with no term to name is still said.
        const std::string where = " bank:" + name + " phase:";
        // The moved terms the failing width of `structure_id` reads: the bank's instrument terms and that phase's own
        // (another phase's negative term is not what this width holds), the negative ones alone when there are any;
        // none moved (a cell moved it) leaves the paths empty.
        // `orbit` is the reflection's Laue orbit; none on the ordinary grid, where no special reflection's term holds.
        using Orbit = std::optional<std::array<int, 3>>;
        const auto width_failure = [&](const std::string& kind, const std::string& structure_id, const Orbit& orbit) -> std::string {
            std::vector<const MovedWidth*> terms;
            for (const MovedWidth& term : moved_widths[name]) {
                if (term.kind != kind || (term.hkl && term.hkl != orbit)) continue;
                if (term.phase.empty() || datablock_key(term.phase, "structure") == datablock_key(structure_id, "structure"))
                    terms.push_back(&term);
            }
            const bool some_negative = std::any_of(terms.begin(), terms.end(), [](const MovedWidth* term) { return term->value < 0; });
            std::string paths;
            for (const MovedWidth* term : terms) {
                if (some_negative && !(term->value < 0)) continue;
                paths += (paths.empty() ? "" : " ") + term->path;
            }
            std::string failure = kind == "broad_gauss" ? "width_gauss:" : "width_lorentz:";
            failure += paths;
            failure += where;
            failure += structure_id;
            return failure;
        };
        bool any = false;
        std::vector<std::string> bank_failures;
        const auto add = [&](std::string failure) {
            if (!failure.empty() && std::find(bank_failures.begin(), bank_failures.end(), failure) == bank_failures.end())
                bank_failures.push_back(std::move(failure));
        };
        // A Gaussian width (U tan^2 + V tan + W, or sigma^2) or a Lorentzian one (X tan + Y / cos, or gamma) not positive,
        // anywhere in the fitted range: one term may be negative (V usually is), the width may not. A Lorentzian width of
        // 0 is a pure Gaussian where the profile has no such width, or where every term it reads, a special reflection's own
        // included, is 0 and none was fitted (ADR-0152). Both families are judged, each failing
        // one named; a line crysta has no width for that neither family explains (a width that is not a number among them)
        // names the width itself.
        const bool composed = has_lorentzian_width(bank);
        const auto judge = [&](double gauss, double lorentz, bool valid, const std::string& structure_id, const Orbit& orbit) {
            const bool gauss_failed = gauss <= 0;
            const auto& terms = lorentzian[name];
            const std::string phase = datablock_key(structure_id, "structure");
            const bool pure_gaussian = !composed || (!terms.contains("") && !terms.contains(phase) &&
                                                     !(orbit && special_lorentzian[name].contains({phase, *orbit})));
            const bool lorentz_failed = lorentz < 0 || (lorentz == 0 && !pure_gaussian);
            if (gauss_failed) add(width_failure("broad_gauss", structure_id, orbit));
            if (lorentz_failed) add(width_failure("broad_lorentz", structure_id, orbit));
            if (!gauss_failed && !lorentz_failed && !valid) add("width:" + where.substr(1) + structure_id);
        };
        const auto note = [&](double gauss, const std::string& structure_id, const std::array<int, 3>& hkl, double d, double x, bool second) {
            if (!narrowest || !std::isfinite(gauss)) return;
            auto& at = (*narrowest)[name];
            const double widest = std::max(at.widest, gauss);
            if (gauss < at.gauss) at = {structure_id, hkl, d, x, gauss, 0.0, second};
            at.widest = widest;
        };
        // Each phase's widths over the range, every failure kept: the plain fit reports them all, the staged fit
        // stops at the first (`first_only`).
        const auto phase_widths = [&](const std::string& structure_id, const std::vector<std::size_t>& rows) {
            // A reflection whose first line is in range must have widths there; one outside is read only for a
            // doublet's second line, which may fall inside, and adds nothing when crysta has no width for it.
            for (const bool inside : {true, false}) {
                std::vector<std::size_t> chosen;
                std::vector<std::array<int, 3>> hkl;
                std::vector<double> d;
                for (const std::size_t row : rows) {
                    if (fitted(refln.position[row]) != inside) continue;
                    chosen.push_back(row);
                    hkl.push_back({refln.index_h[row], refln.index_k[row], refln.index_l[row]});
                    d.push_back(refln.d_spacing[row]);
                }
                if (chosen.empty()) continue;
                if (halted()) return;
                std::vector<ReflectionWidth> widths;
                try {
                    widths = reflection_widths(candidate, bank, structure_id, hkl, d);
                } catch (const std::exception&) {
                    if (inside) add("width:" + where.substr(1) + structure_id);  // crysta cannot evaluate a width there (a tensor not positive definite)
                    continue;
                }
                if (widths.size() != chosen.size()) {
                    if (inside) add(unavailable);
                    continue;
                }
                const auto orbits = bank.special_reflections.empty() ? hkl : orbit_keys(structure_id, hkl);
                for (std::size_t i = 0; i < chosen.size(); ++i) {
                    if (inside) {
                        any = true;
                        judge(widths[i].gauss, widths[i].lorentz, widths[i].valid, structure_id, orbits[i]);
                        note(widths[i].gauss, structure_id, hkl[i], d[i], refln.position[chosen[i]], false);
                    }
                    // A CW doublet's second line at its own wavelength, where it falls in the range.
                    if (widths[i].second && fitted(refln.position[chosen[i]] + widths[i].second_shift)) {
                        any = true;
                        judge(widths[i].second_gauss, widths[i].second_lorentz, widths[i].second_valid, structure_id, orbits[i]);
                        note(widths[i].second_gauss, structure_id, hkl[i], d[i], refln.position[chosen[i]] + widths[i].second_shift, true);
                    }
                }
            }
        };
        std::optional<Project> ordinary;
        if (widths_only && !bank.special_reflections.empty()) {
            ordinary.emplace(candidate);
            ordinary->experiments[index]->special_reflections.clear();
        }
        // A finished fit's widths at every measured point too: a term can take the width below zero where the phase has no
        // reflection, past its last one or between two (ADR-0152). A point takes the indices of the nearest reflection,
        // which a width by direction needs, without a special reflection's own terms, which hold at that reflection only.
        // The staged fit judges its reflections alone.
        const auto point_widths = [&](const std::string& structure_id, std::vector<std::size_t> rows) {
            const auto& spacing = placed.data->d_spacing.values();
            if (rows.empty() || spacing.size() != source.x->size() || halted()) return;
            const auto position = [&](std::size_t row) { return refln.position[row]; };
            std::ranges::sort(rows, {}, position);
            std::vector<std::array<int, 3>> hkl;
            std::vector<double> d, at;
            for (std::size_t point = 0; point < spacing.size(); ++point) {
                const double x = (*source.x)[point];
                if (!fitted(x) || !std::isfinite(spacing[point]) || spacing[point] <= 0) continue;
                auto near = std::ranges::lower_bound(rows, x, {}, position);
                if (near == rows.end() || (near != rows.begin() && x - position(*std::prev(near)) < position(*near) - x)) --near;
                hkl.push_back({refln.index_h[*near], refln.index_k[*near], refln.index_l[*near]});
                d.push_back(spacing[point]);
                at.push_back(x);
            }
            try {
                const auto widths = reflection_widths(ordinary ? *ordinary : candidate, ordinary ? *ordinary->experiments[index] : bank,
                                                      structure_id, hkl, d);
                for (std::size_t i = 0; i < widths.size(); ++i) {
                    judge(widths[i].gauss, widths[i].lorentz, true, structure_id, std::nullopt);
                    note(widths[i].gauss, structure_id, hkl[i], d[i], at[i], false);
                }
            } catch (const std::exception&) {
                return;  // the reflections, judged already, say what crysta cannot evaluate
            }
        };
        for (const auto& [structure_id, rows] : rows_of) {
            phase_widths(structure_id, rows);
            if (widths_only) point_widths(structure_id, rows);
            if ((first_only && !bank_failures.empty()) || halted()) break;
        }
        // A bank with no reflection in its range has nothing to judge, whatever another bank found.
        if (!any && bank_failures.empty()) bank_failures.push_back(unavailable);
        for (std::string& failure : bank_failures)
            if (std::find(failures.begin(), failures.end(), failure) == failures.end()) failures.push_back(std::move(failure));
    }
    return failures;
}

// A stage's judgement: the first value or width that is not physical, as `<kind>:<path>` (ADR-0124), or empty.
std::string physical_check(Project& accepted, Project& candidate, bool every = false, bool widths_only = false) {
    const std::vector<std::string> failures = physical_failures(accepted, candidate, every, widths_only, true);
    return failures.empty() ? std::string() : failures.front();
}

// ADR-0124 limits how much a joint stage may raise an individual dataset's weighted sum of squares.
constexpr double kBankAllowance = 0.02;

bool profile_term(const std::string& path) {
    return path.find(".instrument_profile.") != std::string::npos || path.find(".peak_profile.") != std::string::npos;
}
// A pattern the model matches exactly starts at zero, where rounding alone is more than any share of it: per point.
constexpr double kSumRounding = 1e-9;
// Two fits that end at the same minimum differ by less than this share, which no shown digit of the chi-square has.
constexpr double kSameMinimum = 1e-5;
// Two magnetic scales that change by the same factor to this share change alike.
constexpr double kSameScale = 1e-9;

std::string component_check(const std::vector<std::string>& names, const std::vector<BankMetric>& baseline,
                            const std::vector<BankMetric>& trial) {
    for (const auto& name : names) {
        const auto find = [&](const std::vector<BankMetric>& banks) -> const BankMetric* {
            const BankMetric* found = nullptr;
            for (const auto& bank : banks) {
                if (bank.name != name) continue;
                if (found || !bank.n_points || !std::isfinite(bank.chi_square) || bank.chi_square < 0) return nullptr;
                found = &bank;
            }
            return found;
        };
        const auto* before = find(baseline);
        const auto* after = find(trial);
        if (!before || !after || before->n_points != after->n_points) return "check_unavailable:component_metric:" + name;
        const double rounding = kSumRounding * static_cast<double>(before->n_points);
        if (after->chi_square > before->chi_square * (1.0 + kBankAllowance) + rounding)
            return "check_failed:component_degraded:" + name;
    }
    return {};
}

struct Covariance {
    std::set<std::string> population;
    std::vector<Pair> pairs;
    std::string unknown_in_limit;  // a name in a limit the fit ended at that is none of the fitted parameters
    bool available = false;
};

// `owner_of` names the experiment each path's fit belongs to in independent mode: a pair across two experiments
// has no correlation row, by construction, so only the pairs within one experiment are expected.
Covariance covariance_of(const StageFit& fit, const std::map<std::string, std::string>& path_of,
                         const std::map<std::string, std::string>& owner_of = {}) {
    Covariance covariance;
    const auto path = [&](const std::string& name) -> const std::string& {
        const auto mapped = path_of.find(name);
        return mapped == path_of.end() ? name : mapped->second;
    };
    for (const auto& [key, value] : fit.result.values) {
        if (!std::isfinite(value)) return covariance;
        covariance.population.insert(path(key));
    }
    if (covariance.population.size() != fit.parameter_count) return covariance;
    std::vector<std::set<std::string>> limits;  // the parameters of each
    for (const auto& columns : fit.result.limit_columns) {
        auto& limit = limits.emplace_back();
        for (const auto& column : columns) {
            limit.insert(path(column));
            if (!covariance.population.contains(path(column))) covariance.unknown_in_limit = column;
        }
    }
    std::set<std::pair<std::string, std::string>> seen;
    for (const auto& row : fit.result.correlations) {
        const auto& a = path(row.parameter_unique_name_i.value());
        const auto& b = path(row.parameter_unique_name_j.value());
        const double r = row.correlation.get();
        if (a == b || !covariance.population.contains(a) || !covariance.population.contains(b) ||
            !std::isfinite(r) || std::abs(r) > 1 || !seen.emplace(std::min(a, b), std::max(a, b)).second)
            continue;
        Pair pair{std::min(a, b), std::max(a, b), r};
        pair.one_limit = std::ranges::any_of(limits, [&](const auto& limit) { return limit.contains(a) && limit.contains(b); });
        covariance.pairs.push_back(pair);
    }
    std::map<std::string, std::size_t> sizes;
    for (const auto& member : covariance.population) {
        const auto owner = owner_of.find(member);
        ++sizes[owner == owner_of.end() ? std::string() : owner->second];
    }
    std::size_t expected = 0;
    for (const auto& [owner, n] : sizes) expected += n * (n - 1) / 2;
    covariance.available = covariance.pairs.size() == expected;
    return covariance;
}

std::vector<std::string> tie_mixed_sites(Project& trial, const FitSequenceOptions& options,
                                         const std::vector<std::string>& group,
                                         std::vector<std::string>* dependents = nullptr) {
    using namespace assistant::detail;
    const auto experiments = fitted_experiments(trial);
    const auto entries = parameter_entries(trial);
    std::vector<NativeAliasInput> aliases;
    std::vector<NativeConstraintInput> constraints;
    std::vector<std::string> added;
    const auto compact = [](const std::string& expression) {
        auto result = expression;
        std::erase_if(result, [](unsigned char ch) { return std::isspace(ch); });
        return result;
    };
    for (const auto& structure : trial.structures) {
        for (std::size_t i = 0; i < structure->atom_sites.size(); ++i)
            for (std::size_t j = i + 1; j < structure->atom_sites.size(); ++j) {
                const auto& a = *structure->atom_sites[i];
                const auto& b = *structure->atom_sites[j];
                if (is_anisotropic_adp_type(a.adp_type) || a.adp_type != b.adp_type || a.type_symbol == b.type_symbol)
                    continue;
                const auto same = [](double x, double y) { return std::abs(std::remainder(x - y, 1.0)) < 1e-6; };
                if (!same(a.fract_x.value, b.fract_x.value) || !same(a.fract_y.value, b.fract_y.value) ||
                    !same(a.fract_z.value, b.fract_z.value)) continue;
                const auto path = [&](const Parameter& parameter) -> const ParameterEntry& {
                    const auto found = std::find_if(entries.begin(), entries.end(), [&](const ParameterEntry& entry) {
                        return entry.parameter == &parameter;
                    });
                    if (found == entries.end()) throw std::invalid_argument("the mixed site has no ADP path");
                    return *found;
                };
                const auto& first = path(a.adp_iso);
                const auto& second = path(b.adp_iso);
                if (!in_scope(trial, first, experiments) ||
                    (!contains(group, first.path) && !contains(group, second.path)) ||
                    contains(options.fixed, first.path) || contains(options.fixed, second.path)) continue;
                if (a.wyckoff_letter != b.wyckoff_letter || !(a.occupancy.value > 0) || !(b.occupancy.value > 0) ||
                    a.occupancy.value.get() + b.occupancy.value.get() > 1.0 + 1e-6)
                    throw std::invalid_argument("the mixed site identity is ambiguous");
                const auto first_name = edi_name_of(first), second_name = edi_name_of(second);
                const auto existing = std::any_of(trial.constraints.begin(), trial.constraints.end(), [&](const auto& rule) {
                    if (!rule->enabled.get()) return false;
                    const auto expression = compact(rule->expression);
                    for (const auto& left : trial.aliases) {
                        if (left->parameter_unique_name != first_name) continue;
                        for (const auto& right : trial.aliases) {
                            if (right->parameter_unique_name != second_name) continue;
                            const std::string x(left->id.value()), y(right->id.value());
                            std::string equality = x;
                            equality.append("=").append(y);
                            if (expression == equality) return true;
                            equality = y;
                            equality.append("=").append(x);
                            if (expression == equality) return true;
                        }
                    }
                    return false;
                });
                if (existing) continue;
                if (a.adp_iso.dependence != Dependence::Independent || b.adp_iso.dependence != Dependence::Independent)
                    throw std::invalid_argument("a mixed-site ADP already has a different dependency");
                const auto alias = [&](const ParameterEntry& entry) {
                    const std::string id = "biso_" + entry.block_name + "_" + entry.row_label;
                    for (const auto& row : trial.aliases)
                        if (row->id.value() == id) {
                            if (row->parameter_unique_name != edi_name_of(entry))
                                throw std::invalid_argument("a mixed-site alias names a different parameter");
                            return id;
                        }
                    if (std::none_of(aliases.begin(), aliases.end(), [&](const auto& row) { return row.id == id; }))
                        aliases.push_back({id, entry.path});
                    return id;
                };
                // The subset chooses the independent direction. The peer becomes dependent and is never freed.
                const bool keep_second = !contains(group, first.path) && contains(group, second.path);
                const auto owner = alias(keep_second ? second : first);
                const auto dependent = alias(keep_second ? first : second);
                if (dependents) dependents->push_back((keep_second ? first : second).path);
                if (std::any_of(constraints.begin(), constraints.end(), [&](const auto& rule) {
                        return rule.id == owner || rule.id == dependent;
                    })) continue;
                std::string expression = dependent;
                expression.append(" = ").append(owner);
                constraints.push_back({dependent, expression, true});
                added.push_back(expression);
            }
    }
    if (!constraints.empty()) {
        prepare_relation_append(trial, aliases, constraints)();
        complete_relations(trial);
        for (const auto& entry : parameter_entries(trial))
            if (entry.parameter && entry.parameter->dependence != Dependence::Independent && contains(group, entry.path))
                entry.parameter->free = false;
    }
    return added;
}

// The S/L and D/L of one Finger-Cox-Jephcoat profile tied, D/L = S/L, from one common start (ADR-0124): the profile
// depends on them only through H + S and |H - S|, so freeing both leaves the covariance singular. fcj_pair decides
// which profiles, for every fit of the sequence.
// A profile whose names are taken cannot be tied; its two go to `untied`, and the other datasets' are tied all the same.
std::vector<std::string> tie_fcj_apertures(Project& trial, const std::vector<std::string>& group,
                                           std::vector<std::string>* dependents, std::vector<std::string>& untied) {
    using namespace assistant::detail;
    const auto entries = parameter_entries(trial);
    std::vector<NativeAliasInput> aliases;
    std::vector<NativeConstraintInput> constraints;
    std::vector<std::string> added;
    for (const auto& experiment : trial.experiments) {
        const std::string block(experiment->name.value());
        const FcjPair pair = fcj_pair(trial, entries, block, group);
        if (pair.rule != FcjRule::Tie) continue;
        const auto *sl = pair.sl, *dl = pair.dl;
        const double s = sl->parameter->value.get(), d = dl->parameter->value.get();
        const std::string owner = fcj_owner(block), dependent = fcj_dependent(block);
        std::string expression = dependent;
        expression.append(" = ").append(owner);
        // The rows of a tie an earlier run released are used again.
        const auto row_of = [&](const std::string& id) {
            return std::find_if(trial.aliases.begin(), trial.aliases.end(), [&](const auto& item) { return item->id.value() == id; });
        };
        const auto taken = [&](const std::string& id, const ParameterEntry& entry) {
            const auto row = row_of(id);
            return row != trial.aliases.end() && (*row)->parameter_unique_name.value() != edi_name_of(entry);
        };
        const auto rule = std::find_if(trial.constraints.begin(), trial.constraints.end(), [&](const auto& item) { return item->id.value() == dependent; });
        if (taken(owner, *sl) || taken(dependent, *dl) || (rule != trial.constraints.end() && (*rule)->expression.value() != expression)) {
            untied.insert(untied.end(), {sl->path, dl->path});
            continue;
        }
        if (row_of(owner) == trial.aliases.end()) aliases.push_back({owner, sl->path});
        if (row_of(dependent) == trial.aliases.end()) aliases.push_back({dependent, dl->path});
        // One common start: the value they share, or the one that is not 0; never D/L at 0.
        const double start = s != 0 ? s : d;
        sl->parameter->value = start;
        dl->parameter->value = start;
        if (rule != trial.constraints.end()) (*rule)->enabled = true;
        else constraints.push_back({dependent, expression, true});
        added.push_back(expression);
        if (dependents) dependents->push_back(dl->path);
    }
    if (!added.empty()) {
        if (!aliases.empty() || !constraints.empty()) prepare_relation_append(trial, aliases, constraints)();
        else refresh_relations(trial);
        complete_relations(trial);
        for (const auto& entry : parameter_entries(trial))
            if (entry.parameter && entry.parameter->dependence != Dependence::Independent && contains(group, entry.path))
                entry.parameter->free = false;
    }
    return added;
}

// Whether two backgrounds are one model whose values alone may differ: the type, its domain, and the points' positions
// or the terms' orders.
bool same_background_basis(const ExperimentBase& a, const ExperimentBase& b) {
    const auto same_point = [](const auto& x, const auto& y) {
        return x->id.value() == y->id.value() && x->position.get() == y->position.get();
    };
    const auto same_term = [](const auto& x, const auto& y) {
        return x->id.value() == y->id.value() && x->order.get() == y->order.get();
    };
    return a.background_type == b.background_type && a.background_origin == b.background_origin &&
           a.background_x_min == b.background_x_min && a.background_x_max == b.background_x_max &&
           std::equal(a.background.begin(), a.background.end(), b.background.begin(), b.background.end(), same_point) &&
           std::equal(a.background_terms.begin(), a.background_terms.end(), b.background_terms.begin(),
                      b.background_terms.end(), same_term);
}

bool same_background_values(const ExperimentBase& a, const ExperimentBase& b) {
    return same_background_basis(a, b) &&
           std::equal(a.background.begin(), a.background.end(), b.background.begin(),
                      [](const auto& x, const auto& y) { return x->intensity.value.get() == y->intensity.value.get(); }) &&
           std::equal(a.background_terms.begin(), a.background_terms.end(), b.background_terms.begin(),
                      [](const auto& x, const auto& y) { return x->coef.value.get() == y->coef.value.get(); });
}

bool same_relations(const Project& a, const Project& b) {
    return std::equal(a.aliases.begin(), a.aliases.end(), b.aliases.begin(), b.aliases.end(),
                      [](const auto& x, const auto& y) {
                          return x->id.value() == y->id.value() && x->parameter_unique_name == y->parameter_unique_name;
                      }) &&
           std::equal(a.constraints.begin(), a.constraints.end(), b.constraints.begin(), b.constraints.end(),
                      [](const auto& x, const auto& y) {
                          return x->id.value() == y->id.value() && x->expression == y->expression &&
                                 x->enabled.get() == y->enabled.get();
                      });
}

void publish_backgrounds(Project& to, const Project& from) {
    for (std::size_t i = 0; i < to.experiments.size(); ++i) {
        auto& target = *to.experiments[i];
        const auto& source = *from.experiments[i];
        if (target.name.value() != source.name.value()) throw std::logic_error("The fitted experiments do not match");
        if (!same_background_basis(target, source)) restore_background(target, capture_background(source));
    }
}

// Before the first fit, a powder experiment whose project holds no background of its own (a line-segment background
// with fewer than two points, or no polynomial terms) gets the engine's estimate, freed for the background stage and
// held until then (ADR-0124). A background the project holds is the user's and stays as it is.
struct EstimatedBackgrounds {
    std::set<std::string> paths;
    std::vector<std::string> missing, replaced;  // the datasets that had none, and those with a single point
};
EstimatedBackgrounds estimate_missing_backgrounds(Project& project) {
    EstimatedBackgrounds added;
    for (const auto index : fit_context(project)) {
        auto& experiment = *project.experiments[index];
        if (!experiment.data || experiment.calculation_only) continue;
        const bool line_segment = experiment.background_type == "line-segment";
        if (line_segment ? experiment.background.size() >= 2 : !experiment.background_terms.empty()) continue;
        const bool single = line_segment && !experiment.background.empty();
        try {
            const auto options = background_estimate_options(experiment);
            const auto estimate = estimate_background(experiment, options);
            if (estimate.points.empty() && estimate.terms.empty()) continue;
            apply_background_estimate(experiment, estimate, options);
        } catch (const std::exception&) {
            continue;  // an estimate the engine refuses leaves the background as it was
        }
        (single ? added.replaced : added.missing).emplace_back(experiment.name.value());
        for (auto& entry : parameter_entries(project))
            if (entry.parameter && entry.category == "background" &&
                (entry.block_name == experiment.name.value() || project.experiments.size() == 1))
                added.paths.insert(entry.path);
    }
    return added;
}

// What the report says of them; `started` when it gives the reduced chi-square at the start.
std::string background_note(const EstimatedBackgrounds& backgrounds, bool several, bool started) {
    const auto places = [&](const char* before, const std::vector<std::string>& names) {
        std::string text;
        for (const auto& name : names) text.append(text.empty() ? before : ", ").append(name);
        return several ? text : std::string();
    };
    std::string note;
    if (!backgrounds.missing.empty()) note = "The project had no background" + places(" for ", backgrounds.missing) + ": it was estimated first.";
    if (!backgrounds.replaced.empty())
        note += (note.empty() ? "" : " ") + ("The background" + places(" of ", backgrounds.replaced)) + " had a single point: an estimated one took its place.";
    if (!note.empty() && started) note += " The reduced chi-square at the start is with the estimated background.";
    return note;
}

// Validate the full fit image before exchanging any live state. The same prepared exchange can undo a refused
// computed publication. Parameter and block handles stay attached where the fit keeps their rows.
struct SequenceAdoption {
    Project image;
    Project& live;
    std::vector<std::pair<Parameter*, Parameter*>> parameters;
    std::vector<std::size_t> backgrounds, extracted;
    std::vector<std::size_t> mode_families;
    std::vector<std::size_t> effects;  // the experiments in which the run switched an effect on
    bool relations;
    // The project before the first fit, where the fits have shown their values on `live` since; else none.
    std::optional<Project> began;

    SequenceAdoption(Project& target, Project& source, const Project* start)
        : image(target), live(target),
          relations(!same_relations(target, source)) {
        if (image.experiments.size() != source.experiments.size())
            throw std::logic_error("The fitted experiments do not match");
        if (start) began.emplace(*start);
        if (began && began->experiments.size() != image.experiments.size())
            throw std::logic_error("The experiments the fit started from do not match");
        publish_backgrounds(image, source);
        if (relations) {
            image.aliases = source.aliases;
            image.constraints = source.constraints;
            refresh_relations(image);
        }
        for (std::size_t i = 0; i < image.experiments.size(); ++i) take_effects(i, *image.experiments[i], *source.experiments[i]);
        if (!copy_parameter_states(image, source))
            throw std::logic_error("The accepted fit does not map onto the project");
        image.fit_result = source.fit_result;
        std::map<std::string, Parameter*> live_paths;
        for (const auto& entry : parameter_entries(target)) live_paths.emplace(entry.path, entry.parameter);
        std::map<std::string, Parameter*> start_paths = live_paths;
        if (began)
            for (const auto& entry : parameter_entries(*began))
                if (entry.parameter) start_paths[entry.path] = entry.parameter;
        const auto source_entries = parameter_entries(source);
        const auto image_entries = parameter_entries(image);
        for (std::size_t i = 0; i < image.experiments.size(); ++i) {
            if (source.experiments[i]->calculation_only) clear_fit_share(*image.experiments[i]);
            else copy_fit_share(*image.experiments[i], *source.experiments[i]);
            if (!same_background_basis(*live.experiments[i], *image.experiments[i])) backgrounds.push_back(i);
            take_extracted(i);
        }
        for (std::size_t i = 0; i < image_entries.size(); ++i) {
            const auto& entry = image_entries[i];
            entry.parameter->free = source_entries[i].parameter->free.get();
            if (entry.category == "background" &&
                std::any_of(backgrounds.begin(), backgrounds.end(), [&](std::size_t index) {
                    return image.experiments[index]->name.value() == entry.block_name;
                })) continue;
            const auto found = live_paths.find(entry.path);
            if ((entry.category == "surface_roughness" || entry.category == "absorption" || entry.category == "extinction" || entry.category == "preferred_orientation") &&
                std::ranges::any_of(effects, [&](std::size_t index) { return image.experiments[index]->name.value() == entry.block_name; }))
                continue;
            if (found == live_paths.end() || !found->second)
                throw std::logic_error("The fit image has a parameter outside its prepared rows");
            parameters.emplace_back(found->second, entry.parameter);
            start_from(*entry.parameter, *start_paths.at(entry.path));
        }
        // What the fitted copy's estimate came from goes with its rows. An auto-mode background the fit refined is the
        // background now (ADR-0040), as after a single fit: the record is taken on the adopted points and flags, or the
        // next calculation reads them as edited by hand. A shown fit has put them on the project already, and recorded
        // them there. A background the fit left alone keeps its own record.
        for (std::size_t i = 0; i < image.experiments.size(); ++i) {
            auto& bank = *image.experiments[i];
            const auto& fitted = *source.experiments[i];
            bank.background_estimate_mode = fitted.background_estimate_mode;
            bank.background_estimate_inputs = fitted.background_estimate_inputs;
            bank.background_estimate_points = fitted.background_estimate_points;
            if (!same_background_values(*live.experiments[i], bank) || background_as_recorded(*live.experiments[i]))
                record_fitted_background(bank);
        }
        // A moment's components follow its spherical form, and a symmetry-mode family its amplitudes.
        for (std::size_t i = 0; i < image.structures.size(); ++i) {
            auto& staged = *image.structures[i];
            for (std::size_t row = 0; row < staged.atom_site_moment.size(); ++row) {
                auto& to = *target.structures[i]->atom_site_moment[row];
                auto& from = *staged.atom_site_moment[row];
                for (const auto member : {&AtomSiteMoment::crystalaxis_x, &AtomSiteMoment::crystalaxis_y,
                                          &AtomSiteMoment::crystalaxis_z})
                    if (std::none_of(parameters.begin(), parameters.end(),
                                     [&](const auto& pair) { return pair.first == &(to.*member); }))
                        parameters.emplace_back(&(to.*member), &(from.*member));
            }
            if (!staged.mode_amplitudes.empty() && staged.magnetic.get() != target.structures[i]->magnetic.get())
                mode_families.push_back(i);
        }
    }

    // The start one Undo returns to is the value before the first fit, whichever stage's fit the published result came
    // from; a parameter the sequence left as it was carries no start.
    static void start_from(Parameter& fitted, const Parameter& was) {
        // One that had an uncertainty is recorded either way: a value without a row had none.
        if (!was.uncertainty.get().is_none() || fitted.value.get() != was.value.get() || fitted.uncertainty.get() != was.uncertainty.get()) {
            fitted.start_value = was.value.get();
            fitted.start_uncertainty = was.uncertainty.get();
        } else {
            fitted.start_value.reset();
            fitted.start_uncertainty.reset();
        }
    }

    // The rows of a Le Bail or Pawley fit: one by one while they are the same reflections, else all at once. Undo
    // returns them to what they were before the sequence (ADR-0114 §1): moved rows from their starts, replaced rows
    // whole, without the starts an earlier fit left.
    void take_extracted(std::size_t index) {
        auto& held = live.experiments[index]->extracted_intensities;
        auto& wanted = image.experiments[index]->extracted_intensities;
        const auto& was = began ? began->experiments[index]->extracted_intensities : held;
        auto& before_fit = image.experiments[index]->extracted_intensities_before_fit;
        before_fit.reset();
        const auto same_as_wanted = [&wanted](const auto& rows) {
            return std::equal(rows.begin(), rows.end(), wanted.begin(), wanted.end(), [](const auto& x, const auto& y) {
                return x->structure_id.value() == y->structure_id.value() && x->index_h.get() == y->index_h.get() &&
                       x->index_k.get() == y->index_k.get() && x->index_l.get() == y->index_l.get();
            });
        };
        if (same_as_wanted(was)) {
            for (std::size_t row = 0; row < was.size(); ++row) start_from(wanted[row]->f_squared, was[row]->f_squared);
        } else {
            auto& rows = before_fit.emplace();
            rows.reserve(was.size());
            for (const auto& row : was) {
                rows.push_back(*row);
                rows.back().f_squared.start_value.reset();
                rows.back().f_squared.start_uncertainty.reset();
            }
        }
        if (!same_as_wanted(held)) {
            extracted.push_back(index);
            return;
        }
        for (std::size_t row = 0; row < held.size(); ++row)
            parameters.emplace_back(&held[row]->f_squared, &wanted[row]->f_squared);
    }

    void take_effects(std::size_t index, ExperimentBase& to, const ExperimentBase& from) {
        const auto differs = [](const auto& a, const auto& b) { return a.type.value_or("none") != b.type.value_or("none"); };
        const bool rough = differs(to.surface_roughness, from.surface_roughness), absorbs = differs(to.absorption, from.absorption),
                   extinct = differs(to.extinction, from.extinction);
        const bool oriented = !std::ranges::equal(to.preferred_orientation, from.preferred_orientation, [](const auto& a, const auto& b) {
            return a->structure_id.value() == b->structure_id.value() && a->index_h == b->index_h && a->index_k == b->index_k && a->index_l == b->index_l;
        });
        if (oriented) {
            std::vector<std::shared_ptr<PrefOrient>> rows;
            for (const auto& row : from.preferred_orientation) {
                auto copy = std::make_shared<PrefOrient>();
                copy->structure_id = row->structure_id.value();
                copy->march_r = row->march_r;
                copy->march_random_fract = row->march_random_fract;
                copy->index_h = row->index_h.get();
                copy->index_k = row->index_k.get();
                copy->index_l = row->index_l.get();
                rows.push_back(std::move(copy));
            }
            to.preferred_orientation.assign(std::move(rows));
        }
        if (rough) select_surface_roughness(to, from.surface_roughness.type.value_or("none"));
        if (absorbs) select_absorption(to, from.absorption.type.value_or("none"));
        if (extinct) select_extinction(to, from.extinction.type.value_or("none"));
        if (rough || absorbs || extinct || oriented) effects.push_back(index);
    }

    void exchange() noexcept {
        const auto exchange_written = [](auto& lhs, auto& rhs) noexcept {
            if (lhs.get() == rhs.get()) return;
            const auto old = lhs.get();
            lhs = rhs.get();
            rhs = old;
        };
        for (const auto& [target, source] : parameters) {
            if (target->value.get() != source->value.get()) {
                exchange_written(target->value, source->value);
                target->epoch = detail::Epoch();
            }
            exchange_written(target->uncertainty, source->uncertainty);
            exchange_written(target->start_value, source->start_value);
            exchange_written(target->start_uncertainty, source->start_uncertainty);
            exchange_written(target->free, source->free);
            std::swap(target->dependence, source->dependence);
        }
        for (const auto i : backgrounds) {
            auto& target = *live.experiments[i];
            auto& staged = *image.experiments[i];
            std::swap(target.background_type, staged.background_type);
            std::swap(target.background, staged.background);
            std::swap(target.background_terms, staged.background_terms);
            std::swap(target.background_origin, staged.background_origin);
            std::swap(target.background_x_min, staged.background_x_min);
            std::swap(target.background_x_max, staged.background_x_max);
        }
        for (const auto i : effects) {
            std::swap(live.experiments[i]->surface_roughness, image.experiments[i]->surface_roughness);
            std::swap(live.experiments[i]->absorption, image.experiments[i]->absorption);
            std::swap(live.experiments[i]->extinction, image.experiments[i]->extinction);
            std::swap(live.experiments[i]->preferred_orientation, image.experiments[i]->preferred_orientation);
        }
        for (const auto i : mode_families) std::swap(live.structures[i]->magnetic, image.structures[i]->magnetic);
        for (const auto i : extracted) std::swap(live.experiments[i]->extracted_intensities, image.experiments[i]->extracted_intensities);
        for (std::size_t i = 0; i < image.experiments.size(); ++i)
            std::swap(live.experiments[i]->extracted_intensities_before_fit,
                      image.experiments[i]->extracted_intensities_before_fit);
        if (relations) {
            std::swap(live.aliases, image.aliases);
            std::swap(live.constraints, image.constraints);
        }
        const auto exchange_columns = [](auto& lhs, auto& rhs, const auto& columns) noexcept {
            std::apply([&](auto... field) noexcept { (std::swap(lhs.*field, rhs.*field), ...); }, columns);
        };
        for (std::size_t i = 0; i < image.experiments.size(); ++i) {
            auto& target = *live.experiments[i];
            auto& staged = *image.experiments[i];
            exchange_columns(target, staged, FitResultBankCategory::columns);
            std::swap(target.opened_points, staged.opened_points);
            std::swap(target.opened_weight, staged.opened_weight);
            std::swap(target.admission, staged.admission);
            std::swap(target.background_estimate_mode, staged.background_estimate_mode);
            std::swap(target.background_estimate_inputs, staged.background_estimate_inputs);
            std::swap(target.background_estimate_points, staged.background_estimate_points);
            // The prepared image keeps the live phase links in the same order.
            for (std::size_t phase = 0; phase < staged.linked_structures.size(); ++phase)
                exchange_columns(*target.linked_structures[phase], *staged.linked_structures[phase],
                                 FitResultPhaseCategory::columns);
        }
        std::swap(live.fit_result, image.fit_result);
    }
};

}  // namespace

namespace {

// Which part of the sequence goes on next. A part that begins another one or ends only says so here and returns, and this
// loop resumes the next one: the stack stays one part deep however many fits a run makes. A handle returned from
// await_suspend would need a tail call for that, which a compiler may refuse for a large part.
struct Turn {
    std::coroutine_handle<> next;
    void run(std::coroutine_handle<> first) {
        next = first;
        while (next) std::exchange(next, nullptr).resume();
    }
};

// A part of the sequence as a coroutine. It waits before every fit, so one caller can show what the fit starts from
// and have Fit pressed, and another lets it go on at once. A part another one awaits runs inside it.
template <class T>
class Part {
public:
    struct promise_type;
    using Handle = std::coroutine_handle<promise_type>;
    struct Return {
        bool await_ready() const noexcept { return false; }
        void await_suspend(Handle ended) const noexcept { ended.promise().turn->next = ended.promise().caller; }
        void await_resume() const noexcept {}
    };
    struct promise_type {
        std::optional<T> value;
        std::exception_ptr error;
        std::coroutine_handle<> caller;
        Turn* turn = nullptr;
        Part get_return_object() { return Part(Handle::from_promise(*this)); }
        std::suspend_always initial_suspend() noexcept { return {}; }
        Return final_suspend() noexcept { return {}; }
        void unhandled_exception() noexcept { error = std::current_exception(); }
        void return_value(T given) { value.emplace(std::move(given)); }
    };

    explicit Part(Handle handle) noexcept : handle_(handle) {}
    Part(Part&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    Part& operator=(Part&& other) noexcept {
        std::swap(handle_, other.handle_);
        return *this;
    }
    Part(const Part&) = delete;
    Part& operator=(const Part&) = delete;
    ~Part() {
        if (handle_) handle_.destroy();
    }

    void begin(Turn& turn) {
        handle_.promise().turn = &turn;
        turn.run(handle_);
    }
    bool done() const { return handle_.done(); }
    T take() {
        if (handle_.promise().error) std::rethrow_exception(handle_.promise().error);
        auto& value = handle_.promise().value;
        if (!value) throw std::logic_error("a part of the fit sequence was read before it ended");
        return std::move(*value);
    }

    bool await_ready() const noexcept { return false; }
    template <class Caller>
    void await_suspend(std::coroutine_handle<Caller> caller) noexcept {
        handle_.promise().caller = caller;
        handle_.promise().turn = caller.promise().turn;
        handle_.promise().turn->next = handle_;
    }
    T await_resume() { return take(); }

private:
    Handle handle_;
};

}  // namespace

// The sequence between fits. Each step is a member so a caller can run the groups one at a time, or one fit at a time.
// What a fit of the project varies: its Free parameters no relation or symmetry sets.
static std::set<std::string> independent_free(Project& project) {
    const auto experiments = fitted_experiments(project);
    std::set<std::string> free;
    for (const auto& entry : parameter_entries(project))
        if (entry.parameter && entry.parameter->free.get() && entry.parameter->dependence == Dependence::Independent &&
            in_scope(project, entry, experiments))
            free.insert(entry.path);
    return free;
}

// What the run has kept so far. A second attempt from the project's start puts it aside whole.
// What a term held at zero inside a group was in the fit that named it, and the reduced chi-square of that fit and of the
// one after it, which held it.
struct WouldBe {
    double value = 0.0;
    std::optional<double> su;
    double before = std::numeric_limits<double>::quiet_NaN(), after = std::numeric_limits<double>::quiet_NaN();
    // The same as sums of squares for one data point: two fits compare by these, whatever number of terms each has free.
    double point_before = std::numeric_limits<double>::quiet_NaN(), point_after = std::numeric_limits<double>::quiet_NaN();
};
double for_one_point(double wss, const FitResultBase& result) { return wss / static_cast<double>(result.n_points_fitted); }

// Why the offset of an instrument is not fitted, as the last fit that tried or held it told: the rule, and of two that cannot
// be told apart the other one.
struct Because {
    std::string rule, with;
};

struct KeptTerms {
    std::map<std::string, std::string> hold_rule;  // a held parameter -> the rule a kept fit holds it by, which says what is asked again
    std::map<std::string, Because> offset_rules;   // of an offset, what is said of it in the list of the held and in the hints
    std::map<std::string, WouldBe> would_be;       // the terms a fit named and held at zero, each from its latest such fit
    std::map<std::string, std::string> held_last;  // of those, what the last kept fit held itself
    std::set<std::string> given_back;              // the other terms of a group that ended worse with some at zero
    // A term whose own stage was undone or rejected, with why; the report lists it as held when nothing freed it later.
    std::map<std::string, std::string> left_by_stage;
    std::set<std::string> offsets_unfinished;      // the offsets left out by a fit that did not end
    std::map<std::string, double> held_at;       // what a fit held by a check -> the value every later fit holds it at
    std::set<std::string> accepted_free;
    std::optional<FitResultBase> accepted_result;
    detail::FitRecordLater::Write write_record;  // the accepted fit's results files
    double accepted_wss = std::numeric_limits<double>::infinity();
    // Independent mode: each dataset where its own fits left it. A fit covers only the datasets it has something to
    // vary in, so two fits are compared over the datasets of the later one.
    std::map<std::string, BankMetric> bank_state;
    // The lowest sums the sequence has kept, its start included: of all datasets, and of each.
    double lowest_wss = std::numeric_limits<double>::infinity();
    std::map<std::string, double> lowest_bank;
    // What holding a value below zero at zero added to the sums of a kept fit, of each dataset and, under "", of all.
    std::map<std::string, double> hold_cost;
    std::set<std::string> hold_cost_of;  // the terms it is for: with none of them held it is over
    std::map<std::string, std::string> released_in;
    bool any_accepted = false;
    std::vector<fit_sequence_rules::Pair> accepted_pairs;  // the correlations of the kept result
    std::vector<std::string> relations;  // those the kept fits added

    // The weighted sum of squares over every dataset; one that is fitted alone counts where its own fits left it.
    [[nodiscard]] double sum(bool each) const {
        if (!each) return accepted_wss;
        double total = 0;
        for (const auto& [name, bank] : bank_state) total += bank.chi_square;
        return total;
    }
    // The phases among several that the data do not show.
    std::set<std::string> unseen;
};

struct KeptResult : KeptTerms {
    std::unique_ptr<Project> accepted;
};

struct FitSequenceRun::State : KeptResult {
    State(Project& project, const FitSequenceOptions& given);
    State(const State&) = delete;
    State& operator=(const State&) = delete;

    // What the run has taken so far: the time spent in its calls, the plan's included, without a caller's own between
    // two of them, and the iterations of the fits it reports. First, so that the clock starts before the plan.
    std::chrono::steady_clock::time_point entered = std::chrono::steady_clock::now();
    std::chrono::steady_clock::duration spent{};
    int iterations = 0, probe_iterations = 0;

    Project* live = nullptr;                          // the caller's project, written when the run finishes
    const FitSequenceCallbacks none;                  // between calls
    const FitSequenceCallbacks* callbacks = &none;    // the callbacks of the current call
    std::size_t next = 0;  // the first planned stage not begun
    bool finished = false;

    // The fit the sequence waits before: the copy it will fit, whose it is and which of its fits.
    struct Waiting {
        const Project* candidate = nullptr;
        std::string name, kind, mode;
        std::coroutine_handle<> resume;
        std::vector<std::string> fitted;  // the datasets an independent fit has something to vary in; empty: all of them
    };
    std::optional<Waiting> waiting;
    Turn turn;
    std::optional<Part<bool>> part;  // the stage under way, or the closing fits
    bool closing_begun = false;
    FitSequenceStageOutcome stage_outcome;       // the stage under way's
    // The outcome of the stage whose fits are under way, while it waits for its next click or result.
    FitSequenceStageOutcome* under_way = nullptr;
    std::vector<FitSequenceStageOutcome> ended;  // what ended since the caller last took them
    FitSequenceReport before_fit;  // the report as the last run_fit found it: a Stop may take that fit back
    // The last fit's result as its fit left it, for a caller that shows it, and whether the sequence kept it.
    std::shared_ptr<const Project> trial;
    bool trial_kept = false;
    std::optional<FitSequenceTrialAgreement> last_trial;  // the last fit over the whole scope that gave an agreement
    void note_trial(const std::string& stage, const StageFit& fitted, const Project& fitted_project) {
        if (!std::isfinite(fitted.wss) || !(fitted.result.rwp > 0)) return;
        std::vector<std::string> scope;
        scope.reserve(scope.size() + fitted.result.banks.size());
        for (const auto& bank : fitted.result.banks) scope.push_back(bank.name);
        if (scope.empty())
            for (const auto* experiment : fitted_experiments(fitted_project)) scope.emplace_back(experiment->name.value());
        last_trial = FitSequenceTrialAgreement{stage, std::move(scope), fitted.result.reduced_chi_square,
                                               fitted_project.fit_result.prof_r_factor, fitted.result.rwp,
                                               fitted_project.fit_result.prof_wr_expected, {}};
        if (fitted.result.banks.size() > 1) last_trial->banks = bank_rows(fitted.result, fitted_project);
    }
    void note_began(Project& from) {
        began = {{}, independent_free(from)};
        for (const auto& entry : parameter_entries(from))
            if (entry.parameter && entry.parameter->dependence == Dependence::Independent) began.first.emplace(entry.path, entry.parameter->value);
    }
    bool continues = false;  // the fit waited for goes on from where the last one ended
    std::shared_ptr<const Project> returns;  // the result of the fit before that one, where it goes on from that one
    std::pair<std::map<std::string, double>, std::set<std::string>> began;  // what the last fit's solver began from
    // What the stage under way adds, for its shown name: settled at its first click and the same for every later one. Of
    // each click of a fit of everything, what it frees when that is not everything its name says.
    void note_added(const Project& candidate) {
        if (!under_way || !under_way->added.empty()) return;
        Project pressed(candidate);
        const auto& name = under_way->name;
        std::set<std::string> tied;
        for (const auto& entry : parameter_entries(pressed))
            if (entry.parameter && entry.parameter->dependence != Dependence::Independent) tied.insert(entry.path);
        if (name != "everything" && name != "first_fit" && !under_way->tried.empty()) {
            for (const auto& path : under_way->tried)
                if (!tied.contains(path)) under_way->added.push_back(path);
            return;
        }
        const auto free = independent_free(pressed);
        bool all = true;
        const auto covers = [&](const auto& paths) {
            return std::all_of(paths.begin(), paths.end(), [&](const auto& path) { return free.contains(path) || tied.contains(path); });
        };
        if (name == "everything" || name == "first_fit") {
            for (const auto& stage : plan.stages)
                if (stage.skipped.empty()) all = all && covers(stage.paths);
        } else {
            all = covers(accepted_free);
        }
        under_way->subsets.push_back(all ? std::vector<std::string>() : std::vector<std::string>(free.begin(), free.end()));
    }
    // co_await before a fit_once the user would press Fit for.
    struct Press {
        State& state;
        const Project& candidate;
        std::string name, kind, mode;
        bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<> at) {
            auto& next_press = state.waiting.emplace(Waiting{&candidate, std::move(name), std::move(kind), std::move(mode), at, {}});
            state.note_added(candidate);
            // Each press shows the counts of the fit it starts.
            if (state.options.shown) {
                Project counted(candidate);
                state.report_counts(counted);
            }
            if (!state.options.shown || next_press.mode != "independent") return;
            try {
                Project scope(candidate);
                hold_outside_scope(scope);
                const auto each = detail::fit_experiments_independently(
                    scope, {}, {}, {}, {}, detail::IndependentProgress::Scope);
                for (const auto& bank : each.banks) next_press.fitted.push_back(bank.name);
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the fit itself says what is wrong
            }
        }
        void await_resume() const noexcept {}
    };
    Press press(const Project& candidate, const std::string& name, const char* kind) { return {*this, candidate, name, kind, mode}; }
    Part<bool> run_planned(std::size_t index);
    Part<bool> run_closing();
    // Begins the stage after the last one, or the closing fits, up to its first fit.
    void begin_next();
    // Runs the fit the sequence waits before and goes on to the stage's next fit or its end.
    void go_on();
    void settle_part();
    bool started = false;  // the sequence's starting record has been reported

    // What each fit of the run freed, with its stop, and began from: the same one never runs twice, whether it ended or was
    // refused.
    std::size_t run_fits = 0;  // the fits this run has made
    std::set<std::pair<std::pair<std::set<std::string>, bool>, std::map<std::string, double>>> made;
    // The first attempt's result, while the second one runs.
    std::optional<KeptResult> first_end;
    Part<bool> second_of_each(const std::vector<std::string>& ticked, const std::vector<std::string>& scales);
    KeptResult put_aside();
    bool orientation_helps = false;  // a fit with it passed; it is never added unasked
    // How much lower a second attempt has to end, as a share. After the groups the questions at the end are asked again for it.
    double lower_by() const { return plan.from_selection ? kSameMinimum : kOtherEnd; }
    std::map<std::set<std::string>, double> refused_ends;  // where a fit ended that a check refused, by what was free
    std::optional<std::pair<double, std::string>> lower_refused;  // where a lower end was that was not kept, and why
    std::map<std::string, std::pair<double, std::string>> refused_effects;  // where a fit with a correction ended, and why it went
    bool second_kept = false;      // the second attempt is the result
    bool attempt_stopped = false;  // the second one took more iterations than it may
    bool attempts_differ = false;  // the two ends of ticked boxes are not the same
    // Everything in `paths` at once from the project's own start, for ticked boxes after its scales alone; the lower end stays.
    Part<bool> second_attempt(const std::vector<std::string>& paths, const std::string& name);
    Part<bool> begin_again();
    // Whether any phase calculates its intensities from its structure: the profile is then fitted with those.
    bool structure_intensities = false;
    // The phases among several that the data do not show (kSeen): asked once by a fit of the scales and the background, and
    // of a scale that a fit takes below zero. All of such a phase but its scale waits until the kept result shows it.
    bool phases_asked = false;
    std::set<std::string> not_found;  // the phases the first attempt ended without
    // What the question gave: the phases the data do not show and the scales. Every attempt asks it at the project's own start.
    std::optional<std::pair<std::set<std::string>, std::map<std::string, double>>> phases_told;
    Part<bool> ask_phases(Project& candidate, FitSequenceStageOutcome& row);
    // Fits the scales alone, to begin a fit from them. A shown run waits for its own press, and shows the end. The row gets
    // this fit whatever comes of it; the result is why its scales are of no use, empty when they are.
    Part<std::string> fit_scales(Project& scales, FitSequenceStageOutcome& row, std::string reason);
    std::shared_ptr<const Project> scales_from;  // where that fit began: an Undo goes back there
    // Whether a pattern shows `phase`: one where its scale is above zero, or for a phase of magnetic peaks alone the scale it follows there.
    bool seen(const std::string& phase, const Project& fitted, const std::set<std::string>& free, double sizes = kSeen) const;
    bool waits(const std::string& path);
    std::vector<MagneticScale> magnetic;  // every such scale of the run, as its preparation left it
    const MagneticScale* tie_of(const std::string& path) const {
        const auto at = std::ranges::find_if(magnetic, [&](const auto& scale) { return scale.tied && scale.path == path; });
        return at == magnetic.end() ? nullptr : &*at;
    }
    bool tied(const std::string& phase) const { return std::ranges::any_of(magnetic, [&](const auto& scale) { return scale.tied && scale.phase == phase; }); }
    // Whether `phase` follows `leader` in some experiment.
    bool follows(const std::string& phase, const std::string& leader) const { return std::ranges::any_of(magnetic, [&](const auto& scale) { return scale.tied && scale.phase == phase && scale.leader == leader; }); }
    bool stopped = false;  // a fit ended by Stop

    // What one fit of the sequence is asked: to free `paths` beside `with`.
    struct GroupAsk {
        std::string name;
        int part = 0;
        std::vector<std::string> paths{};
        std::set<std::string> with{};
        // Terms it holds, each with the rule and the value: the fit stands while it is as good with them.
        std::map<std::string, std::pair<std::string, double>> holding{};
        bool second = false;                // the second attempt: it is not compared with the scales it begins from
        const KeptResult* below = nullptr;  // it stays only when it ends below this one
        double needed = 0;           // it stands only when it lowers the sum by more than this many reduced chi-squares
        std::optional<int> iterations{};  // it may take this many at most
        bool holds = true;           // it may hold what its checks name and fit again
        bool physical = false;       // what it holds cannot have the value it has: it stands whatever that costs
        bool from_start = false;     // it starts at the project's start, not at the last kept state
        bool profile_alone = false;  // the structure is not fitted with it: it ends early
        bool halves = false;         // its two halves follow when it fails
        std::string phase{};         // it stays only when this phase is seen then
        bool whole = false;          // it is no group: with terms held it is accepted all the same, not reduced
        Project* begins = nullptr;            // it starts at this project instead of the last kept state
        std::set<std::string> scales{};       // these of that project are fitted alone first
        const TriedEffect* effect = nullptr;  // it tries this one, which has to pass its own test
    };
    struct GroupFit {
        std::string failure;  // why it was not kept, else empty
        double gain = std::numeric_limits<double>::quiet_NaN();  // how far it lowered the sum, in reduced chi-squares
        FitSequenceStageOutcome row;
    };
    // Every effect the project has not, each switched on in a copy. Why the last one did not stay; empty when it did.
    Part<std::string> try_effects();
    Part<std::string> try_orientation(const TriedEffect& effect);
    void take_paths(Project& with, const std::vector<std::string>& paths);
    // The row of a kept fit that a later one took the place of.
    static void not_taken(FitSequenceStageOutcome& row, const std::string& why = "higher_end") {
        row.status = "undone";
        // Why it held or refused something stays before it; a note says only why its fit without the terms was refused.
        if (!row.kept_weak) row.reason += (row.reason.empty() ? "" : "; ") + why;
        row.accepted.clear();
    }
    // Why an effect that was fitted does not stay; empty when it does. The row says what was compared.
    std::string effect_test(const TriedEffect& effect, const std::vector<std::string>& paths, Project& fitted, FitSequenceStageOutcome& row) const;
    // The one routine that fits: every group, everything, and each question at the end.
    Part<GroupFit> fit_group(GroupAsk ask);
    // The same; where every dataset is fitted on its own and it fails, once more for the terms of one after the other, so
    // that one dataset does not undo the others. It has failed when one of them did.
    Part<GroupFit> fit_each(GroupAsk ask);
    // A group whole, and in its halves when that fails; beside its own part, or beside all that is kept. Whether any was kept.
    Part<bool> run_group(FitSequenceStage stage, bool beside_all);
    Part<bool> run_everything();
    Part<bool> judge_end();
    // The result has only values that can be: what is still outside its physical range at the very end is held at the limit,
    // and all else fitted once more, until nothing is outside.
    Part<bool> end_physical();
    struct Impossible {
        std::string path, name;
        double value = 0.0, limit = 0.0;
        std::optional<double> su;
        bool displacement = false;
        std::vector<std::string> atoms{};  // whose displacement it is: several where a relation ties them
        std::string rule = "negative";
        std::string because{};  // what cannot be, where that is not the value itself
        double before = 0.0, after = 0.0;  // the reduced chi-square with it fitted and with it held
        std::string bank{};                  // of a pseudo-Voigt term its dataset: its terms are held together
        std::optional<Touching> touching{};
        std::optional<std::string> said{};   // the report's sentence, where it is not the usual one
        std::string what{};                  // the value as it is, in words; empty for the second term of a mixing
        std::string dataset{};               // the block the term is in
    };
    // Of a dataset its peak width, or its pseudo-Voigt mixing: what the holds of its terms are to bring inside its limits.
    struct Shape {
        std::string dataset;
        bool width = false;
        auto operator<=>(const Shape&) const = default;
    };
    static std::optional<Shape> shape_of(const Impossible& row);
    // The run before the first hold for these shapes, to go back to where the holds do not bring them inside.
    struct BeforeHolds {
        std::set<Shape> shapes;
        KeptResult kept;
        std::map<std::string, Touching> touching;
        std::set<std::string> not_touching, cannot_hold;
        std::vector<Impossible> held_impossible;
        std::map<std::string, double> physical_cost;
        double chi_square_impossible = 0.0;
        std::size_t rows = 0;  // of the report's stages
    };
    BeforeHolds before_holds() const;
    std::unique_ptr<Project>* replaced = nullptr;  // takes the first project a kept fit replaces: a copy would have no pattern
    // Holds what is outside until nothing is, or nothing more can be held.
    Part<bool> hold_impossible(std::vector<BeforeHolds>& rounds);
    // Undoes the holds that left their shape outside; false where there are none.
    bool undo_holds(std::vector<BeforeHolds>& rounds);
    // The constant width term of a dataset as it follows the others so that no width goes below zero; none where it is not
    // fitted, or where no such fit was left to make.
    // The constant term tied so that the width is just above zero at one place, and with it a second term for two places.
    std::vector<Touching> width_tie(Project& from, const std::string& bank, const std::map<std::string, ParameterEntry>& free, const std::vector<Narrowest>& places) const;
    // The next tie of a dataset whose smallest width is at `at`. Where the place went past the one it was tied at and back
    // again, it is tied at the smallest place between those two fits, or at both places where no other is between them.
    std::vector<Touching> next_width_tie(const std::string& bank, const std::map<std::string, ParameterEntry>& free, const std::set<std::string>& varied, const Narrowest& at);
    std::map<std::string, std::vector<Narrowest>> width_places;  // where each dataset's width is tied
    std::map<std::string, std::vector<WidthEnd>> width_ends;  // of each dataset's tied fits
    std::map<std::string, int> width_ties;                    // and how many there were
    std::unique_ptr<Project> tie_start;                       // where they begin, if not at the kept result
    std::set<std::string> not_tied;         // the datasets where that did not bring the widths above zero
    std::map<Shape, bool> given_up;  // the shapes not asked any more, and whether holds of theirs were undone
    // The first kind that can still be held, as one hold can put the others right, with those before it that cannot; `every`: all
    // of them, a width without a term to hold among them, which has no path.
    std::vector<Impossible> impossible_values(bool every = false);
    // What the last fit has free: what the kept one has, or everything that was asked where none was kept.
    std::set<std::string> free_at_end() const;
    std::map<std::string, Touching> touching;  // the datasets whose mixing touches its limit at one end of the range
    std::set<std::string> not_touching;        // those where no such fit could be made
    std::set<std::string> cannot_hold;         // the terms of the end no fit could be made without
    std::vector<Impossible> held_impossible;  // what the end holds for that, with the value each had
    std::vector<Impossible> still_impossible;  // what it could not hold, as no fit could be made then
    std::map<std::string, double> physical_cost;  // what these holds add to the sum of squares, of each dataset and, under "", of all
    double chi_square_impossible = std::numeric_limits<double>::quiet_NaN();  // the reduced chi-square before the first of them
    // Sets the magnetic scales that follow a nuclear one, once and before any fit: every fit, trial and attempt begins with
    // these relations and their factors.
    void tie_magnetic_scales();
    // Sets one relation, or those of one phase together where its moments go with them, if every dataset still agrees with the
    // project as opened.
    void tie(const std::vector<MagneticScale*>& scales, const std::set<std::string>& planned);
    // Whether every dataset still agrees when these scales take the value of their relation too: component_check's reason, or empty.
    // `moved`: the project with the relations, where the moments change with them and the pattern does too.
    std::string check_ties(const std::vector<MagneticScale*>& scales, const Project* moved);
    bool listing = false;    // only the list of a shown fit is made: no pattern is calculated for it
    bool unchecked = false;  // and it left out a relation that the run has to check first
    std::vector<std::string> to_check;  // a sentence on each relation the list left out
    // Tells each magnetic-only phase whose scale is neither tied nor among `fitted`: its moments depend on that value.
    void warn_of_held_scales(Project& project, const std::set<std::string>& fitted);
    // Ties what shares one value in this fit: a mixed site's displacements, the two apertures.
    std::string tie_group(Project& candidate, const std::set<std::string>& free, std::vector<std::string>& ties, FitSequenceStageOutcome& outcome,
                          std::vector<std::string>& untied);

    const FitSequenceOptions options;
    FitSequenceReport report;
    EstimatedBackgrounds generated;
    std::unique_ptr<Project> origin;  // the project as it was given, with the background the run estimated
    FitSequencePlan plan;
    std::vector<std::string> bank_names;
    bool joint = false;     // several datasets: per-dataset stages and bank checks
    std::string mode;       // the fit entry every stage uses: single, joint or independent
    std::map<std::string, double> starts;
    std::vector<std::string> ties_before;    // the relations set before the first fit
    std::vector<std::string> why_not_tied;   // and why others were not
    bool prepared = false;                   // they were set
    std::unique_ptr<Project> opened;         // the project without them, where there are any
    std::vector<BankMetric> opened_banks;    // and how it agrees with each dataset, by which each of them was judged
    std::vector<detail::PhaseCurves> curves;  // the patterns with the relations set so far
    std::set<std::string> calculated;        // the datasets whose last calculation describes the project as it is
    bool first_kept = false;  // the fit of everything selected is the result, so no group runs
    // The stage's tried list before any tie, and the directions its attempts so far freed as their own
    // parameters: a retry may make the other member of a mixed site the independent one.
    std::vector<std::string> stage_tried_initial, stage_independents;
    // The project before any relation of the sequence, as the first fit's starting record gives it, and its weighted
    // sum of squares: what the first accepted stage and the reported start are measured from.
    std::optional<FitResultBase> start_record;
    double start_wss = std::numeric_limits<double>::quiet_NaN();
    void take_banks(const std::vector<BankMetric>& banks) {
        for (const auto& bank : banks) {
            bank_state.insert_or_assign(bank.name, bank);
            const auto lowest = lowest_bank.emplace(bank.name, bank.chi_square).first;
            lowest->second = std::min(lowest->second, bank.chi_square);
        }
    }
    // The same datasets at the lowest sum the run has kept of each, its start included, so that small rises do not add up.
    std::vector<BankMetric> lowest_of(std::vector<BankMetric> banks) const {
        for (auto& bank : banks)
            if (const auto at = lowest_bank.find(bank.name); at != lowest_bank.end()) bank.chi_square = std::min(bank.chi_square, at->second);
        return banks;
    }
    // The same datasets as the project was given.
    std::vector<BankMetric> at_start(std::vector<BankMetric> banks) const {
        if (start_record)
            for (auto& bank : banks)
                for (const auto& begun : start_record->pre_fit_banks)
                    if (begun.name == bank.name) bank.chi_square = begun.chi_square;
        return banks;
    }
    // The weighted sum of squares `fitted` is compared with: the accepted one, or the start's before any.
    double baseline_wss(const FitResultBase& fitted) const;
    // The datasets a fit fitted, and those it left out whose values `candidate` changes all the same (a term held at
    // another value, a comparison that puts one back at its start), as the kept result has them and as `candidate` does.
    struct BankChange {
        std::vector<BankMetric> before, after;
        std::vector<std::string> names;
    };
    BankChange bank_change(const FitResultBase& fitted, Project& candidate);
    // Where one dataset stands in `project` as it is: the fit's own points and weighted sum of squares, without a step.
    std::optional<BankMetric> measure_bank(const Project& project, const std::string& bank) const;
    // What a fit is judged on before its result may replace the checkpoint.
    struct Trial {
        const StageFit& fitted;
        Project& candidate;
        Project& from;                   // what its physical checks compare with: where its values started
        std::set<std::string> varied;    // every direction the fit had free
        // cppcheck-suppress uninitMemberVarNoCtor ; a reference, bound where the struct is made
        const std::set<std::string>& told;  // those not judged by their s.u.: holding them costs too much
        const GroupAsk& ask;
        bool from_outside = false;  // it holds a term at its limit whose kept value is beyond that
        std::vector<std::string> moved{};  // those it holds as weak at another value than the one it began from
    };
    // The one acceptance test of the sequence (ADR-0124): every fit passes it, and `adopt` takes nothing that did not. Empty
    // when the fit may replace the checkpoint, else why not. A reason that names parameters is what the caller holds for its
    // refit. `gain` is how far the fit lowered the sum, in units of the reduced chi-square.
    std::string admission(const Trial& judged, Covariance& covariance, double& gain);
    // The reduced chi-square of the data that `path` is fitted to.
    double reduced_for(const Trial& judged, const BankChange& change, const std::string& path) const;
    const Project* admitted = nullptr;  // the fit that passed it last
    std::vector<BankMetric> admitted_banks;  // and every dataset it changes
    // The start's, over the datasets of `fitted`.
    double start_wss_of(const FitResultBase& fitted) const;
    // Where the kept result ended above the start by more than `share` of it: the sum, or with
    // `each` the dataset that rose most. With `less_held`, no rise is one that the terms held as
    // undetermined account for.
    std::optional<FitSequenceRise> rise_above_start(double share, bool each,
                                                    bool less_held = false) const;
    // Where a fit that covers other datasets than the accepted one began, on its own parameter count.
    void note_before(const StageFit& fitted, FitSequenceStageOutcome& outcome) const;
    IterationRecord from_start(IterationRecord pre_fit) const;
    FitSequenceCallbacks pooled();
    std::map<std::string, std::string> path_of;
    std::map<std::string, std::string> owner_of;  // independent mode: path -> the experiment whose fit varies it

    std::function<FitSequenceReport(const std::string&, const std::string&)> restore;
    std::function<Part<FitSequenceReport>(std::string, std::string)> finish;
    std::function<void(const FitSequenceStageOutcome&)> record;
    std::function<void(std::unique_ptr<Project>, StageFit, Covariance, const std::vector<std::string>&,
                       const std::string&)>
        adopt;
    std::function<void(Project&)> report_counts;  // tells the caller what the next fit frees and holds
    // A shown fit's counts, taken when its press is prepared and sent once the caller runs it.
    std::optional<FitSequenceCounts> shown_counts;
    std::function<void(const FitResultBase&)> count_iterations;
    std::function<bool()> cancelled;
    std::function<void(const FitResultBase&)> begin_from;
    std::function<void(const Project&)> sample_start;
    // The value a rule holds a parameter at. A physical check keeps the last kept value; a term the fit can do without goes to
    // where it does nothing, and any other to the project's own value. A higher-order rise or decay does nothing at zero only
    // beside a positive base term.
    double held_value(const std::string& path, std::string_view rule) const {
        const auto values = values_of(*accepted);
        const auto value = [&](const std::map<std::string, double>& of, const std::string& name) {
            const auto at = of.find(name);
            return at == of.end() ? std::numeric_limits<double>::quiet_NaN() : at->second;
        };
        if (rule.starts_with("physical_check:")) return value(values, path);
        // What a fit made of a phase that the pattern does not show says nothing.
        if (rule == "phase_not_seen") return value(starts, path);
        if (no_effect(path) != 0.0) return no_effect(path);
        if (neutral_at_zero(path) && (!higher_order_rise_or_decay(term_of(path)) || value(values, base_term_path(path)) > 0)) return 0.0;
        return value(starts, path);
    }
    // A parameter a stage held out of range or for a correlation and the end did not free again is listed with that
    // rule, as a parameter a skipped stage left is.
    void list_held() {
        const auto values = values_of(*accepted);
        // A shared value's copy follows the one that is fitted: it is held only when that one is.
        std::map<std::string, Parameter*> parameters;
        std::map<const Parameter*, std::string> paths;
        for (const auto& entry : parameter_entries(*accepted))
            if (entry.parameter) {
                parameters.emplace(entry.path, entry.parameter);
                paths.emplace(entry.parameter, entry.path);
            }
        const auto set_by_another = [&](const std::string& path) {
            const auto copy = parameters.find(path);
            if (copy == parameters.end()) return false;
            // So does what a relation sets.
            if (copy->second->dependence == Dependence::Constrained) return true;
            if (!parametric_shared(*accepted, *copy->second)) return false;
            return std::ranges::any_of(shared_group(*accepted, *copy->second), [&](const Parameter* member) {
                const auto found = paths.find(member);
                return member != copy->second && found != paths.end() && accepted_free.contains(found->second);
            });
        };
        // What the plan left out is listed already.
        std::erase_if(report.held, [&](const FitSequenceHeld& row) { return set_by_another(row.path); });
        std::set<std::string> listed;
        for (const auto& row : report.held) listed.insert(row.path);
        auto rules = hold_rule;
        rules.insert(left_by_stage.begin(), left_by_stage.end());
        for (auto& [path, rule] : rules)
            if (const auto told = offset_rules.find(path); told != offset_rules.end()) rule = told->second.rule;
        for (const auto& [path, rule] : rules)
            if (!accepted_free.contains(path) && !listed.contains(path) && !set_by_another(path)) {
                // A correction that was tried and dropped is no part of the project: its own row tells of it.
                if (const auto value = values.find(path); value != values.end())
                    report.held.push_back({path, rule, value->second});
            }
        const auto entries = parameter_entries(*accepted);
        const bool several = accepted->experiments.size() > 1;
        for (const auto& row : report.held) {
            const auto why = offset_rules.find(row.path);
            if (listed.contains(row.path) || why == offset_rules.end() || why->second.with.empty()) continue;
            const auto one = std::ranges::find(entries, row.path, &ParameterEntry::path), with = std::ranges::find(entries, why->second.with, &ParameterEntry::path);
            if (one != entries.end() && with != entries.end())
                report.hints.push_back("Held, as the fit cannot tell it from " + short_name(edi_name_of(*with), several) + ": " + short_name(edi_name_of(*one), several) + ".");
        }
    }
    // A start value one fit of the run changed is not told when a later one held the term: the result does not have it.
    void forget_starts_of_held_terms() {
        const auto entries = parameter_entries(*accepted);
        std::erase_if(accepted->fit_result.start_adjustments, [&](const std::string& moved) {
            const StartTold told(moved);
            bool found = false, free = false;
            for (const ParameterEntry& one : entries) {
                const bool named = told.names(one);
                if (!named || !one.parameter) continue;
                found = true;
                free = free || one.parameter->free;
            }
            return found && !free;
        });
    }
    // The terms fitted along a limit by a relation the project does not get are fixed where they are, without an s.u.: free
    // they would leave the limit. All other s.u. are of that fit, which had these terms free too.
    void fix_what_moved_with_a_limit() {
        if (!accepted_result) return;
        FitResultBase& of = *accepted_result;
        std::map<std::string, std::string> rules;
        for (const auto& [key, row] : touching) {
            if (!row.width) rules.emplace(row.slope, "mixing_outside");
            for (const auto& [path, factor] : row.more) rules.emplace(path, "physical_check:width_gauss");
        }
        // These and what the relation set, for the results files, which are of the fit that had them free.
        std::set<const Parameter*> fixed_now;
        for (auto& entry : parameter_entries(*accepted))
            if (entry.parameter && (rules.contains(entry.path) || std::ranges::any_of(touching, [&](const auto& row) { return row.second.level == entry.path; })))
                for (const auto* one : shared_group(*accepted, *entry.parameter)) fixed_now.insert(one);
        for (const auto& entry : parameter_entries(*accepted))
            if (fixed_now.contains(entry.parameter)) of.fixed_at_end.push_back(edi_name_of(entry));
        std::string fixed;
        for (auto& entry : parameter_entries(*accepted)) {
            if (!entry.parameter || !rules.contains(entry.path) || accepted_free.erase(entry.path) == 0) continue;
            for (auto* one : shared_group(*accepted, *entry.parameter)) one->free = false, one->uncertainty = Uncertainty::none();
            const auto name = edi_name_of(entry);
            report.held.push_back({entry.path, rules.at(entry.path), entry.parameter->value});
            fixed += (fixed.empty() ? "" : ", ") + short_name(name, accepted->experiments.size() > 1);
            const auto& key = of.uncertainty.contains(entry.path) ? entry.path : name;
            of.uncertainty[key] = std::numeric_limits<double>::quiet_NaN();
            if (const auto label = of.engine_labels.find(key); label != of.engine_labels.end()) of.engine_uncertainty[label->second] = std::numeric_limits<double>::quiet_NaN();
            const auto names_it = [&](const FitParameterCorrelation& pair) { return pair.parameter_unique_name_i.value() == name || pair.parameter_unique_name_j.value() == name; };
            std::erase_if(of.correlations, names_it);
            // The project's own rows, which are numbered over all datasets; the result's are numbered in each.
            auto& table = accepted->fit_result.correlations;
            std::vector<ItemVec<FitParameterCorrelation>::Ptr> rows(table.begin(), table.end());
            std::erase_if(rows, [&](const auto& pair) { return names_it(*pair); });
            table.assign(std::move(rows));
        }
        if (!fixed.empty()) report.hints.push_back("Fixed to keep the peak shape within its limit: " + fixed + ". All other uncertainties come from the fit at this limit.");
    }
    // A term held at zero inside a group gets the value and the cost its latest fit told, where the fit that held it was as good
    // as the result within what a dataset may lose: one far from the end says nothing of it. Nor does a fit with the term that is
    // worse than the one without it, as the later one went further in the other terms too.
    void list_would_be() {
        if (!accepted_result) return;
        const double end = for_one_point(accepted_wss, *accepted_result);
        std::map<std::pair<double, double>, std::vector<std::string>> negative;  // those one fit held, by what it costs
        const auto entries = parameter_entries(*accepted);
        const bool several = accepted->experiments.size() > 1;
        const auto listed = [](const std::vector<std::string>& texts) {
            std::string all;
            for (const auto& text : texts) {
                if (!all.empty()) all += ", ";
                all += text;
            }
            return all;
        };
        std::vector<std::string> hardly;
        for (auto& row : report.held) {
            const auto told = would_be.find(row.path);
            // An offset is not held for what its value is.
            if (told == would_be.end() || row.fitted || row.value != 0 || zero_offset_path(row.path) || (row.rule != "negative" && row.rule != "undetermined")) continue;
            if (std::ranges::any_of(held_impossible, [&](const auto& other) { return other.path == row.path; })) continue;
            const auto& was = told->second;
            if (!(std::abs(was.point_after - end) <= kBankAllowance * end) || was.point_before > was.point_after * kSameEnd) continue;
            row.fitted = was.value;
            row.fitted_su = was.su;
            row.chi_square_fitted = was.before;
            row.chi_square_held = was.after;
            const auto entry = std::ranges::find(entries, row.path, &ParameterEntry::path);
            if (entry == entries.end()) continue;
            std::string text = short_name(edi_name_of(*entry), several) + " (fitted ";
            text += fitted_text(was.value, was.su, accepted->su_rule) + ")";
            // Several s.u. below zero is not what the data hardly tell from it.
            const bool below = isotropic_displacement(*entry) || lorentzian(row.path) || phase_scale(*entry);
            if (row.rule == "negative" || (below && was.su && was.value < -kSeen * *was.su)) negative[{was.before, was.after}].push_back(std::move(text));
            else hardly.push_back(std::move(text));
        }
        const auto shown = [](double chi_square) { return display_text("fit_result.reduced_chi_square", chi_square); };
        for (const auto& [cost, texts] : negative)
            report.hints.push_back("Held at 0, as a negative value has no physical meaning: " + listed(texts) + ". The reduced chi-square is " + shown(cost.first) + (texts.size() > 1 ? " with them and " : " with it and ") + shown(cost.second) + " at 0.");
        if (!hardly.empty()) report.hints.push_back("Held at 0, as the data hardly tell " + std::string(hardly.size() > 1 ? "them" : "it") + " from 0: " + listed(hardly) + ".");
    }
    // Of the offsets among `paths`, which are in a pair the fit cannot tell apart, and with what: the strongest pair of each.
    static void note_offsets(const std::vector<std::string>& paths, const std::vector<fit_sequence_rules::Pair>& pairs, std::map<std::string, std::string>& partner) {
        for (const auto& path : paths) {
            if (!zero_offset_path(path)) continue;
            partner.erase(path);
            double strongest = kSamePair;
            for (const auto& pair : pairs)
                if (!pair.one_limit && (pair.first == path || pair.second == path) && std::abs(pair.correlation) > strongest) {
                    strongest = std::abs(pair.correlation);
                    partner[path] = pair.first == path ? pair.second : pair.first;
                }
        }
    }
    // A reason that names terms the data do not tell, with an offset of such a pair under a clause of its own: the offset, then
    // the other one.
    static std::string with_pairs(const std::string& reason, const std::map<std::string, std::string>& partner) {
        const auto at = reason.find("undetermined:");
        if (at == std::string::npos || reason.find(';') != std::string::npos) return reason;
        std::istringstream paths(reason.substr(at + std::string_view("undetermined:").size()));
        const std::string lead = reason.substr(0, at);
        std::vector<std::string> alone;
        std::string pairs;
        for (std::string path; paths >> path;)
            if (const auto other = partner.find(path); other == partner.end()) alone.push_back(path);
            else pairs.append(pairs.empty() ? "" : "; ").append(lead).append("correlated:").append(path).append(" ").append(other->second);
        if (pairs.empty()) return reason;
        return alone.empty() ? pairs : lead + "undetermined:" + joined_names(alone) + "; " + pairs;
    }
    static Because because_of(const std::string& path, const std::string& rule, const std::map<std::string, std::string>& partner) {
        const auto other = rule == "undetermined" || rule == "correlated" ? partner.find(path) : partner.end();
        return other == partner.end() ? Because{rule, {}} : Because{"correlated", other->second};
    }
    // What a fit that was not kept says of the terms it tried, and only of them. Of an offset: what the fit held it for itself,
    // else what ended the fit. One that was refused before it ran says nothing of an offset an earlier one told of, nor does
    // one that did not lower the end: that the data do not tell the offset was known. Any other term keeps what its first
    // stage told. `left`: the terms are left out by their group.
    void leave(const FitSequenceStageOutcome& row, const std::string& failure, const std::map<std::string, std::string>& held,
               const std::map<std::string, std::string>& partner, bool left) {
        std::string why = failure;
        if (why.starts_with("reduced_set_failed:")) why.erase(0, std::string_view("reduced_set_failed:").size());
        const bool at_limit = why == "not_converged:max_iterations";
        why = why.starts_with("check_failed:") ? hold_rule_of(why.substr(0, why.find(';'))) : why.substr(0, why.find_first_of(":;"));
        if (why.empty() || why == "cancelled") return;
        const bool ran = std::ranges::any_of(row.fits, [](const auto& fit) { return !fit.reason.starts_with("engine_refusal: "); });
        const bool tells = ran && why != "no_remaining_subset" && why != "not_lower" && why != "higher_end";
        const auto unfinished = [](const std::string& rule) { return rule == "not_converged" || rule == "max_iterations" || rule == "too_many_iterations"; };
        for (const auto& path : row.tried) {
            if (!zero_offset_path(path)) {
                if (left) left_by_stage.emplace(path, why == "no_remaining_subset" ? refused_by(path) : why);
                continue;
            }
            const std::string rule = at_limit ? "max_iterations" : why;
            const auto own = held.find(path);
            auto one = because_of(path, own == held.end() ? rule : own->second, partner);
            if (own == held.end() ? tells : ran) offset_rules.insert_or_assign(path, std::move(one));
            else offset_rules.emplace(path, std::move(one));
            if (!left) continue;
            left_by_stage.emplace(path, rule);
            if (unfinished(rule) || unfinished(offset_rules.at(path).rule)) offsets_unfinished.insert(path);
        }
    }
    // A step that had nothing left to fit says nothing of its terms: the fit that refused them does.
    std::string refused_by(const std::string& path) const {
        std::string rule = "no_remaining_subset";
        for (const auto& row : report.stages)
            if (contains(row.tried, path) && row.reason.starts_with("check_failed:") && row.reason.find(path) != std::string::npos)
                // Of a pair only the offset, which comes first, is what the fit refused.
                if (const auto told = hold_rule_of(row.reason.substr(0, row.reason.find(';'))); told != "correlated") rule = told;
        return rule;
    }
    static void put_back(Project& project, const std::map<std::string, double>& values, const std::set<std::string>& free) {
        // An automatic background put back is the background now, as after an ordinary Undo (ADR-0040), or its next fit
        // reads it as edited by hand. One that was edited before this stays refused.
        const auto estimated = recorded_backgrounds(project);
        bool moved = false;
        for (auto& entry : parameter_entries(project)) {
            const auto found = values.find(entry.path);
            if (!entry.parameter || found == values.end() || free.contains(entry.path) || !std::isfinite(found->second) ||
                entry.parameter->dependence == Dependence::Constrained)
                continue;
            moved = moved || entry.parameter->value.get() != found->second;
            entry.parameter->value = found->second;
            entry.parameter->uncertainty = Uncertainty::none();
        }
        if (!moved) return;
        complete_relations(project);
        for (auto* experiment : estimated) record_fitted_background(*experiment);
    }
    std::function<void(const std::vector<std::string>&, const std::vector<std::string>&, FitSequenceStageOutcome&)>
        tried_independents;
};

double FitSequenceRun::State::start_wss_of(const FitResultBase& fitted) const {
    if (mode != "independent" || !start_record) return start_wss;
    double sum = 0;
    for (const auto& bank : fitted.banks) {
        const auto& begun = start_record->pre_fit_banks;
        const auto at = std::find_if(begun.begin(), begun.end(), [&](const auto& item) { return item.name == bank.name; });
        if (at == begun.end()) return std::numeric_limits<double>::quiet_NaN();
        sum += at->chi_square;
    }
    return sum;
}

std::optional<FitSequenceRise> FitSequenceRun::State::rise_above_start(double share, bool each,
                                                                       bool less_held) const {
    if (!start_record || !accepted_result) return std::nullopt;
    std::optional<FitSequenceRise> worst;
    double most = 0;
    // What the F-test allows for the terms of `scope` held, for whatever reason, at another value than
    // the project's.
    const auto held_worth = [&](const std::string& scope, double end, std::size_t points) {
        const auto here = [&](const std::string& path) {
            const auto owner = owner_of.find(path);
            return scope.empty() || owner == owner_of.end() || owner->second == scope;
        };
        const auto held = std::ranges::count_if(report.held, [&](const auto& row) {
            const auto start = starts.find(row.path);
            return start != starts.end() && row.value != start->second && here(row.path);
        });
        const double dof = static_cast<double>(points) -
                           static_cast<double>(std::ranges::count_if(accepted_free, here));
        return dof > 0 ? kTold * static_cast<double>(held) * end / dof : 0.0;
    };
    const auto compare = [&](const std::string& scope, double start, double end, std::size_t n_start, std::size_t n_end) {
        if (n_start != n_end) return;  // other points: the two sums are not of one kind
        // What it costs to have only values that can be is no loss of the run.
        double judged = end;
        // One of the project's own values held on the way is still told of: only what is given back does not count it.
        const auto less = [&](const std::map<std::string, double>& costs) {
            if (const auto cost = costs.find(scope); cost != costs.end()) judged -= cost->second;
        };
        less(physical_cost);
        if (less_held) less(hold_cost);
        double limit = start * (1.0 + share) + kSumRounding * static_cast<double>(n_start);
        if (less_held) limit = std::max(limit, start + held_worth(scope, end, n_end));
        if (!(judged > limit) || judged / limit <= most) return;
        most = judged / limit;
        worst = FitSequenceRise{scope, start, end, {}};
    };
    if (!each) compare({}, start_wss, accepted_wss, start_record->n_points_fitted, accepted_result->n_points_fitted);
    else
        for (const auto& begun : start_record->pre_fit_banks)
            if (const auto kept = bank_state.find(begun.name); kept != bank_state.end())
                compare(begun.name, begun.chi_square, kept->second.chi_square, begun.n_points, kept->second.n_points);
    if (!worst) return worst;
    // The rows the plan left out have `<stage>:<reason>`; they stayed at the project's values.
    for (const auto& row : report.held)
        if (const auto start = starts.find(row.path); start != starts.end() && std::isfinite(row.value) && row.value != start->second)
            worst->held.push_back(row);
    return worst;
}

double FitSequenceRun::State::baseline_wss(const FitResultBase& fitted) const {
    if (mode != "independent") return accepted_result ? accepted_wss : start_wss;
    double sum = 0;
    for (const auto& bank : fitted.banks) {
        const auto at = bank_state.find(bank.name);
        if (at == bank_state.end()) return std::numeric_limits<double>::quiet_NaN();
        sum += at->second.chi_square;
    }
    return sum;
}

std::optional<BankMetric> FitSequenceRun::State::measure_bank(const Project& project, const std::string& bank) const {
    // The fit needs one parameter to vary, which it never moves: the first of the dataset's own that it takes.
    for (const auto& [path, owner] : owner_of) {
        if (owner != bank) continue;
        try {
            Project still(project);
            bool varies = false;
            for (auto& entry : parameter_entries(still)) {
                if (!entry.parameter) continue;
                entry.parameter->free = entry.path == path && fittable(entry);
                varies = varies || entry.parameter->free.get();
            }
            if (!varies) continue;
            // The background counts as it stands here: neither estimated again nor compared with its estimate.
            for (const auto& experiment : still.experiments) set_background_estimate_mode(*experiment, "manual");
            still.fitting_mode = mode;
            const auto start = detail::fit_experiments_independently(
                still, {}, {}, {}, {}, detail::IndependentProgress::StartOnly);
            for (const auto& metric : start.pre_fit_banks)
                if (metric.name == bank) return metric;
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): another parameter may do
        }
    }
    return std::nullopt;
}

FitSequenceRun::State::BankChange FitSequenceRun::State::bank_change(const FitResultBase& fitted, Project& candidate) {
    BankChange change;
    if (mode != "independent") {
        // Without a starting record the check has nothing to compare with, and says so.
        if (accepted_result) change.before = accepted_result->banks;
        else if (start_record) change.before = start_record->pre_fit_banks;
        change.after = fitted.banks;
        change.names = bank_names;
        return change;
    }
    change.after = fitted.banks;
    std::set<std::string> done, moved;
    for (const auto& bank : fitted.banks) done.insert(bank.name);
    const auto was = values_of(*accepted);
    for (const auto& [path, value] : values_of(candidate)) {
        const auto owner = owner_of.find(path);
        if (owner == owner_of.end() || done.contains(owner->second)) continue;
        const auto before = was.find(path);
        if (before == was.end() || (before->second != value && !(std::isnan(before->second) && std::isnan(value)))) moved.insert(owner->second);
    }
    for (const auto& bank : moved)
        if (const auto metric = measure_bank(candidate, bank)) change.after.push_back(*metric);
    done.insert(moved.begin(), moved.end());
    for (const auto& bank : done) {
        change.names.push_back(bank);
        if (const auto kept = bank_state.find(bank); kept != bank_state.end()) change.before.push_back(kept->second);
        else if (const auto metric = measure_bank(*accepted, bank)) change.before.push_back(*metric);
    }
    return change;
}

// How far a fit lowered the sum of squares, in units of its reduced chi-square: F for one
// parameter more. A dataset fitted on its own is judged by its own.
double FitSequenceRun::State::reduced_for(const Trial& judged, const BankChange& change,
                                          const std::string& path) const {
    if (mode == "independent")
        if (const auto owner = owner_of.find(path); owner != owner_of.end())
            if (const auto bank =
                    std::ranges::find(change.after, owner->second, &BankMetric::name);
                bank != change.after.end()) {
                const auto free = std::ranges::count_if(judged.varied, [&](const auto& each) {
                    const auto of = owner_of.find(each);
                    return of != owner_of.end() && of->second == owner->second;
                });
                return bank->chi_square /
                       (static_cast<double>(bank->n_points) - static_cast<double>(free));
            }
    return judged.fitted.result.reduced_chi_square;
}

std::string FitSequenceRun::State::admission(const Trial& judged, Covariance& covariance, double& gain) {
    admitted = nullptr;
    gain = std::numeric_limits<double>::quiet_NaN();
    const auto& ask = judged.ask;
    covariance = {};
    const auto& result = judged.fitted.result;
    if (result.status == FitStatus::ERROR) return "engine_refusal";
    const auto unfinished = unfinished_rule(result);
    if (!std::isfinite(judged.fitted.wss)) return unfinished.empty() ? "non_finite_objective" : "not_converged:" + unfinished;
    // Every dataset the candidate changes counts, fitted or not: a missing measure of one leaves the check without its sum.
    const auto change = bank_change(result, judged.candidate);
    double wss = judged.fitted.wss, baseline = baseline_wss(result);
    if (mode == "independent") {
        const auto sum = [&](const std::vector<BankMetric>& banks) {
            if (banks.size() != change.names.size()) return std::numeric_limits<double>::quiet_NaN();
            double total = 0;
            for (const auto& bank : banks) total += bank.chi_square;
            return total;
        };
        wss = sum(change.after);
        baseline = sum(change.before);
    }
    if (!std::isfinite(baseline) || !std::isfinite(wss))
        return unfinished.empty() ? "check_unavailable:objective" : "not_converged:" + unfinished;
    // F for one parameter more. A dataset fitted on its own is judged by its own reduced chi-square.
    gain = (baseline - wss) / reduced_for(judged, change, ask.paths.empty() ? std::string() : ask.paths.front());
    // A fit of Pawley intensities can end a little above its start, and so can one whose start had a value that cannot be. It
    // has risen only when it ends more than 2 % above the lowest sum kept so far, so that small rises do not add up.
    const double rounding = 1e-12 * std::max(1.0, baseline);
    double limit = baseline + rounding;
    if ((result.intensity_columns > 0 && ask.holding.empty()) || judged.from_outside) {
        double lowest = lowest_wss;
        if (mode == "independent") {
            lowest = 0;
            for (const auto& bank : lowest_of(change.before)) lowest += bank.chi_square;
        }
        limit = std::max(limit, lowest * (1.0 + kBankAllowance) + rounding);
    }
    // Whether a kept term can go is asked against the result that has it.
    for (const auto& [path, held] : ask.holding)
        limit += kTold * (mode != "independent" && accepted_result ? accepted_result->reduced_chi_square : reduced_for(judged, change, path));
    // The first group and the fit of everything may cost what the test allows for the terms they hold as weak; a later group
    // that lowers nothing is not needed.
    if (ask.whole || !accepted_result)
        for (const auto& path : judged.moved) limit += kTold * reduced_for(judged, change, path);
    // The second attempt is compared with the first, not with the scales it began from.
    if (ask.second) limit = ask.below ? std::numeric_limits<double>::infinity() : std::max(limit, start_wss_of(result) + rounding);
    const bool rose = wss > limit && !ask.physical;
    // An end without a step above the kept one tells nothing: neither that a term may go nor that it may not.
    if (!ask.physical && !ask.second && !ask.from_start && !ask.below && !judged.from_outside && result.intensity_columns == 0 &&
        ended_without_step(result) && wss > baseline * (1.0 + kSameMinimum) + rounding)
        return "not_converged:no_accepted_step";
    // The first fit's holds may still bring it down, so what the other checks name comes first there. Another fit that ended
    // above where it began is worse whether or not it finished.
    if (rose && !ask.from_start) return "objective_rose";
    if (!unfinished.empty()) return "not_converged:" + unfinished;
    // Nothing it could still hold brings it lower.
    const auto asked = std::ranges::count_if(ask.paths, [&](const auto& path) { return judged.varied.contains(path); });
    if (ask.needed > 0 && !(gain > ask.needed * static_cast<double>(std::max<std::ptrdiff_t>(asked, 1)))) return "not_lower";
    if (const auto check = negative_lorentzian(judged.candidate, judged.varied); !check.empty()) return "check_failed:" + check;
    // A coordinate the pattern does not tell can end anywhere. One that ends far from where the run began is refused, but not
    // where the data tell it: it is an equal position in a cell next to it then.
    std::vector<std::string> far;
    for (const auto& entry : parameter_entries(judged.candidate)) {
        if (!entry.parameter || entry.category != "atom_site" || !entry.name.starts_with("fract_") || !judged.varied.contains(entry.path)) continue;
        const auto begun = starts.find(entry.path);
        if (begun == starts.end()) continue;
        const double away = std::abs(entry.parameter->value.get() - begun->second);
        const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
        // The step between two numbers of its size has to be small beside its s.u., or the number cannot hold the place.
        const double size = std::abs(entry.parameter->value.get()), step = std::nextafter(size, std::numeric_limits<double>::infinity()) - size;
        if (away > kFarCoordinate && !(su > 0 && su < kToldCoordinate && step <= kCoordinateStep * su)) far.push_back(entry.path);
    }
    if (!far.empty()) return "check_failed:coordinate:" + joined_names(far);
    if (const auto check = physical_check(judged.from, judged.candidate); !check.empty())
        return check.starts_with("check_unavailable:") ? check : "check_failed:" + check;
    if (!ask.phase.empty() && !seen(ask.phase, judged.candidate, judged.varied, kSeenWithCell)) return "phase_not_seen";
    covariance = covariance_of(judged.fitted, path_of, owner_of);
    // Every direction the fit varied has to be determined by it, the kept ones as much as the new ones.
    auto varied = judged.varied;
    if (mode == "independent")
        std::erase_if(varied, [&](const std::string& path) {
            const auto owner = owner_of.find(path);
            return owner != owner_of.end() && std::ranges::none_of(result.banks, [&](const auto& bank) { return bank.name == owner->second; });
        });
    // A term whose hold costs too much is not named again, with an s.u. or without.
    for (const auto& path : judged.told) varied.erase(path);
    if (!covariance.available) {
        const auto unknown = without_su(judged.candidate, covariance.population, varied);
        return unknown.empty() ? "missing_covariance" : "check_failed:" + unknown;
    }
    if (!covariance.unknown_in_limit.empty()) return "check_unavailable:limit_parameter:" + covariance.unknown_in_limit;
    // A fit that may hold nothing asks one term alone; what was determined before is not held for that.
    if (ask.holds && !ask.physical)
        if (const auto weak = undetermined(judged.candidate, covariance.pairs, varied); !weak.empty()) return "check_failed:" + weak;
    if (joint && !ask.physical)
        if (const auto check = component_check(change.names, lowest_of(ask.second ? at_start(change.before) : change.before), change.after); !check.empty()) return check;
    if (rose) return "objective_rose";
    if (ask.below) {
        double other = mode == "independent" ? 0 : ask.below->accepted_wss;
        if (mode == "independent")
            for (const auto& bank : change.names)
                if (const auto at = ask.below->bank_state.find(bank); at != ask.below->bank_state.end()) other += at->second.chi_square;
        if (std::isfinite(other) && other > 0) {
            attempts_differ = attempts_differ || (plan.from_selection && std::abs(wss / other - 1.0) > kOtherEnd);
            if (!(wss < other * (1.0 - lower_by()))) return "higher_end";
            // An end whose peak shape is not physical does not replace one whose shape is, unless that one fits more than twice as
            // badly: it is no good end then.
            if (other <= kFarHigher * wss && !mixing_outside(judged.candidate, judged.varied).empty() && mixing_outside(*ask.below->accepted, ask.below->accepted_free).empty()) {
                attempts_differ = false;
                return "mixing_outside";
            }
        }
    }
    admitted = &judged.candidate;
    admitted_banks = change.after;
    return {};
}

// A fit's starting record with the sequence's own start in it, on that fit's parameter count: the
// relations just added may have moved a value, which is not where the project started.
IterationRecord FitSequenceRun::State::from_start(IterationRecord pre_fit) const {
    // The fit starts with the magnetic scales tied: without a figure of the project as opened there is none.
    if (opened && !accepted_result && (!start_record || !pre_fit.objective_value || !(*pre_fit.objective_value > 0)))
        pre_fit.reduced_chi_square = std::numeric_limits<double>::quiet_NaN();
    if (accepted_result || !start_record || !pre_fit.objective_value ||
        !(*pre_fit.objective_value > 0))
        return pre_fit;
    if (mode == "independent") return start_record->pre_fit;
    const double scaled = pre_fit.reduced_chi_square * (start_wss / *pre_fit.objective_value);
    if (start_wss != *pre_fit.objective_value) pre_fit = start_record->pre_fit;
    pre_fit.reduced_chi_square = scaled;
    return pre_fit;
}

// The sequence's start is reported once, from its first fit over the whole scope (the first fit,
// else the group's fit): the same record as the first row's
// chi_square_before. Taken after each press: the callbacks are the ones of the
// call that runs the fit.
FitSequenceCallbacks FitSequenceRun::State::pooled() {
    FitSequenceCallbacks whole = *callbacks;
    whole.on_start = [this](const FitPreamble& preamble) {
        if (std::exchange(started, true)) return;
        FitPreamble shown = preamble;
        shown.pre_fit = from_start(preamble.pre_fit);
        if (callbacks->on_start) callbacks->on_start(shown);
    };
    return whole;
}

void FitSequenceRun::State::note_before(const StageFit& fitted, FitSequenceStageOutcome& outcome) const {
    if (mode != "independent") return;
    std::set<std::string> now, then;
    for (const auto& bank : fitted.result.banks) now.insert(bank.name);
    if (accepted_result)
        for (const auto& bank : accepted_result->banks) then.insert(bank.name);
    if (now == then || !(fitted.result.reduced_chi_square > 0)) return;
    outcome.chi_square_before = baseline_wss(fitted.result) * fitted.result.reduced_chi_square / fitted.wss;
}

namespace {
bool given_as_u(const Project& fitted, const Parameter* parameter);

// What may be missing where a displacement goes below zero, as a list and in words.
std::string displacement_words() {
    return "Look at absorption or surface roughness, the background, the occupancy or atom type, and preferred orientation.";
}
std::vector<std::string> displacement_look_at() {
    return {"absorption or surface roughness", "background", "occupancy or atom type", "preferred orientation"};
}

// Magnetic modes are those of the parent space group: they follow the lengths of the cell, but not an angle or the place of a
// magnetic atom that the parent fixes, although the magnetic group leaves it free. The engine is asked, by a move as large as
// a fit makes, and what it refuses stays where it is. Lengths that may move only together stay free.
void hold_what_modes_refuse(Project& project, FitSequencePlan& plan) {
    if (std::ranges::none_of(project.structures, [](const auto& structure) { return !structure->magnetic->kept_iso.empty(); })) return;
    Project trial(project);
    std::map<std::string, Structure*> asked;
    for (const auto& structure : trial.structures)
        if (!structure->magnetic->kept_iso.empty() && !modes_refuse(*structure)) asked[std::string(structure->name.value())] = structure.get();
    const auto entries = parameter_entries(trial);
    const auto refused = [&](const std::string& path) {
        const auto entry = std::ranges::find(entries, path, &ParameterEntry::path);
        if (entry == entries.end() || !entry->parameter || !asked.contains(entry->block_name)) return false;
        const bool angle = entry->category == "cell" && entry->name.starts_with("angle_");
        const bool place = entry->category == "atom_site" && entry->name.starts_with("fract_");
        if (!angle && !place) return false;
        // Coordinates that follow this one by symmetry would have to move with it: such an atom is not asked.
        if (place && std::ranges::any_of(entries, [&](const auto& other) {
                return other.parameter && other.block_name == entry->block_name && other.row_label == entry->row_label && other.category == "atom_site" &&
                       other.name.starts_with("fract_") && other.parameter->dependence == Dependence::SymmetryTied;
            }))
            return false;
        const double at = entry->parameter->value.get(), step = angle ? 0.05 : 0.002;
        bool no = false;
        for (const double to : {at + step, at - step}) {
            entry->parameter->value = to;
            no = no || modes_refuse(*asked.at(entry->block_name)).has_value();
        }
        entry->parameter->value = at;
        return no;
    };
    for (auto& stage : plan.stages) {
        std::vector<std::string> gone;
        std::ranges::copy_if(stage.paths, std::back_inserter(gone), refused);
        if (gone.empty()) continue;
        const auto values = values_of(project);
        for (const auto& path : gone) {
            std::erase(stage.paths, path);
            for (auto& part : stage.parts) std::erase(part, path);
            plan.held.push_back({path, stage.name + ":modes_keep_it", values.at(path)});
        }
    }
    std::erase_if(plan.stages, [](const auto& stage) { return stage.paths.empty() && stage.skipped.empty(); });
}

}  // namespace

FitSequenceRun::State::State(Project& project, const FitSequenceOptions& given)
    : options(with_given_paths(project, given)) {
    // Every fit runs on a copy; the project is written once, at the end, so restoring it is not writing it.
    restore = [this](const std::string& status, const std::string& reason) {
        report.status = status;
        report.reason = reason;
        report.project_restored = true;
        drop_scale_warnings(report);
        drop_background_note(report);
        report.relations_added.clear();
        // Why nothing was kept, and the last trial's agreement, whenever a stage ran; a Stop reports neither.
        if (status != "cancelled" && !report.stages.empty()) {
            list_held();
            if (!any_accepted) report.trial = last_trial;
        }
        if (status != "cancelled" && origin) warn_of_held_scales(opened ? *opened : *origin, {});
        return report;
    };
    accepted = std::make_unique<Project>(project);
    accepted->fit_result.start_adjustments.clear();  // of the fit before this run
    try {
        select_scope(*accepted, options);
        // A linked file that is not there leaves its experiment without data: refused before any stage is shown.
        if (const auto missing = fit_sequence_missing_data(*accepted, options); !missing.empty())
            throw std::invalid_argument(missing);
        generated = estimate_missing_backgrounds(*accepted);
        magnetic = magnetic_scales(*accepted);
        plan = plan_selected(*accepted, options, generated.paths, magnetic);
        hold_what_modes_refuse(*accepted, plan);
    } catch (const std::invalid_argument& error) {
        restore("refused", error.what());
        finished = true;
        return;
    }
    report.family = plan.family;
    report.held = plan.held;
    report.hints = plan.hints;
    for (const auto* experiment : fitted_experiments(*accepted)) bank_names.emplace_back(experiment->name.value());
    joint = bank_names.size() > 1;
    mode = fit_kind(project) == "independent" ? "independent" : joint ? "joint" : "single";
    report.mode = mode;
    structure_intensities = std::ranges::any_of(accepted->structures, [](const auto& phase) { return !extracts_intensities(*phase); });
    if (mode == "independent")
        for (const auto& entry : parameter_entries(*accepted)) {
            if (entry.block_kind == "experiment") owner_of[entry.path] = entry.block_name;
            else if (entry.block_kind == "structure")
                for (const auto* experiment : fitted_experiments(*accepted))
                    if (detail::takes_structure(*accepted, *experiment, entry.block_name)) owner_of[entry.path] = experiment->name.value();
        }
    report.experiments = bank_names;
    starts = values_of(*accepted);  // the report's Start column: the values before the sequence
    origin = std::make_unique<Project>(*accepted);
    // A background estimated above, for one, makes the calculation the project came with an earlier one.
    if (std::ranges::any_of(magnetic, &MagneticScale::follows))
        for (const auto& fitted : project.experiments) {
            const auto same = std::ranges::find_if(origin->experiments, [&](const auto& item) { return item->name.value() == fitted->name.value(); });
            if (same != origin->experiments.end() && fitted->computed_current() &&
                detail::calculation_values(project.structures, *fitted) == detail::calculation_values(origin->structures, **same))
                calculated.insert(fitted->name.value());
        }

    // cppcheck-suppress passedByValue ; a coroutine keeps its own copy: a reference would outlive the caller's text
    finish = [this](std::string given_status, std::string given_reason) -> Part<FitSequenceReport> {
        if (any_accepted && given_status == "completed" && !cancelled()) {
            co_await judge_end();
            if (co_await begin_again()) {
                given_reason = "everything";
                co_await judge_end();
            }
            co_await end_physical();
        }
        // A Stop during these fits keeps the project as it was, as a Stop in any group does.
        if (cancelled()) co_return restore("cancelled", "cancelled");
        const std::string &status = given_status, &reason = given_reason;
        if (!any_accepted && status != "completed") co_return restore(status, reason);
        if (status == "completed" || status == "handed_back") list_held();
        const auto as_opened = opened ? values_of(*opened) : starts;  // what the report gives as the start
        // Terms the rules hold may cost a little and the result stands, with a note. A larger loss gives the project back.
        // Datasets fitted together are judged by their sum, and one that paid for the others is noted.
        if (any_accepted) {
            const bool each = mode == "independent";
            report.rise = rise_above_start(kBankAllowance, each, true);
            if (report.rise) {
                std::string stage;
                for (const auto* outcome : report.in_order())
                    if (outcome->status == "accepted" || outcome->status == "reduced") stage = outcome->name;
                StageFit no_fit;
                no_fit.result = *accepted_result;
                no_fit.wss = accepted_wss;
                last_trial.reset();
                note_trial(stage, no_fit, *accepted);
                report.trial = last_trial;
                for (auto& row : report.held)
                    if (const auto start = as_opened.find(row.path); start != as_opened.end()) row.value = start->second;
                co_return restore("handed_back", status == "handed_back" ? reason : "objective_rose");
            }
            if (opened && (!start_record || std::ranges::any_of(start_record->pre_fit_banks, [&](const auto& bank) {
                    const auto kept = bank_state.find(bank.name);
                    return kept == bank_state.end() || kept->second.n_points != bank.n_points;
                })))
                report.hints.push_back("The result could not be compared with the project as opened: whether it fits worse is not known.");
            report.rise = rise_above_start(kSameMinimum, each);
            if (!report.rise && !each) report.rise = rise_above_start(kBankAllowance, true);
        }
        if (any_accepted) fix_what_moved_with_a_limit();
        // The record is the last accepted fit's; its iterations are the whole run's, and so is its time, set at the end.
        if (accepted_result) {
            accepted_result->iterations = iterations;
            accepted_result->multistart_probe_iterations = probe_iterations;
            accepted->fit_result.iterations = iterations;
            forget_starts_of_held_terms();
        }
        report.result = accepted_result;
        report.status = status;
        report.reason = reason;
        if (accepted_result) {
            const auto& r = *accepted_result;
            report.n_points = r.n_points_fitted;
            report.n_free = static_cast<std::size_t>(accepted->fit_result.n_free_parameters);
            report.reduced_chi_square = r.reduced_chi_square;
            report.weighted_sum_of_squares = accepted_wss;
            const double dof = static_cast<double>(report.n_points) - static_cast<double>(report.n_free);
            const double start = start_wss_of(r);
            report.reduced_chi_square_start = dof > 0 && std::isfinite(start) ? start / dof
                                                                               : std::numeric_limits<double>::quiet_NaN();
            report.rwp = r.rwp;
            report.banks = bank_rows(r, *accepted);
            report.rp = accepted->fit_result.prof_r_factor;
            report.rexp = accepted->fit_result.prof_wr_expected;
        }
        // A project given back has its own background, so this is said only of a result.
        report.background_note = background_note(generated, bank_names.size() > 1, std::isfinite(report.reduced_chi_square_start));
        if (!report.background_note.empty()) report.hints.insert(report.hints.begin(), report.background_note);
        for (const auto& constraint : accepted->constraints)
            report.relations.push_back({std::string(constraint->id.value()), constraint->expression,
                                        constraint->enabled.get()});
        // The label the machine report gives a parameter: a structure's cell and site values by themselves, an
        // experiment's by its name only when the project has several (the structure's name likewise).
        const auto structures = accepted->structures.size(), experiments = accepted->experiments.size();
        const auto label_of = [&](const std::string& name) {
            std::vector<std::string> parts;
            for (std::size_t at = 0; at <= name.size();) {
                const auto dot = std::min(name.find('.', at), name.size());
                parts.push_back(name.substr(at, dot - at));
                at = dot + 1;
            }
            if (parts.size() >= 3 && parts[1] == "cell")
                return (structures > 1 ? parts[0] + "." : std::string()) + "cell_" + parts[2];
            if (parts.size() >= 4 && (parts[1] == "atom_site" || parts[1] == "atom_site_aniso"))
                return (structures > 1 ? parts[0] + "." : std::string()) + parts[2] + "." + parts.back();
            return (experiments > 1 ? parts[0] + "." : std::string()) + parts.back();
        };
        // Only the directions the fit varied: a flagged component fixed by site symmetry or a relation is not one.
        refresh_fittability(*accepted);
        for (auto& entry : parameter_entries(*accepted)) {
            if (!entry.parameter || !accepted_free.count(entry.path) || !fittable(entry)) continue;
            // The engine's own record of the directions it varied, when it gives one.
            if (accepted_result && !accepted_result->values.empty() && !accepted_result->values.count(entry.path) &&
                !accepted_result->values.count(edi_name_of(entry)))
                continue;
            FitSequenceParameter row{.path = entry.path,
                                     .name = edi_name_of(entry),
                                     .stage = released_in[entry.path],
                                     .value = entry.parameter->value,
                                     .su = std::nullopt,
                                     .su_reason = {},
                                     .unit = unit_of(entry),
                                     .scope = entry.block_name};
            // The machine record's key for the same value (param.<label>); the short form when the engine gave none.
            const auto engine_label = accepted_result ? accepted_result->engine_labels.find(entry.path)
                                                      : std::map<std::string, std::string>::const_iterator{};
            row.label = accepted_result && engine_label != accepted_result->engine_labels.end() ? engine_label->second
                                                                                                 : label_of(row.name);
            if (const auto start = as_opened.find(entry.path); start != as_opened.end()) row.start = start->second;
            const std::optional<double> su = entry.parameter->uncertainty.get().number();
            if (su && std::isfinite(*su) && *su > 0.0) row.su = su;
            else row.su_reason = "not_estimated";
            report.parameters.push_back(std::move(row));
        }
        // A structure described by magnetic modes fits their amplitudes; the moments people read follow from them.
        const bool modes_fitted = std::any_of(accepted_free.begin(), accepted_free.end(), [](const std::string& path) {
            return path.find(".iso_magneticmode[") != std::string::npos;
        });
        for (auto& entry : parameter_entries(*accepted)) {
            if (!modes_fitted || !entry.parameter || entry.category != "atom_site_moment" ||
                entry.parameter->dependence != Dependence::Constrained)
                continue;
            FitSequenceParameter row{.path = entry.path,
                                     .name = edi_name_of(entry),
                                     .stage = "structure.moments",
                                     .value = entry.parameter->value,
                                     .su = std::nullopt,
                                     .su_reason = "set_by_modes",
                                     .unit = unit_of(entry),
                                     .scope = entry.block_name};
            row.label = entry.row_label + "." + entry.name;
            report.moments.push_back(std::move(row));
        }
        // A magnetic moment is never held for being weak: one the data hardly tell is named.
        for (const auto& row : report.parameters)
            if ((row.path.find(".atom_site_moment[") != std::string::npos || row.path.find(".iso_magneticmode[") != std::string::npos) &&
                (!row.su || std::abs(row.value) < kDetermined * *row.su))
                report.undetermined.push_back(row.path);
        std::string hardly_told;
        for (const auto& row : report.parameters)
            if (profile_term(row.path) && row.su && *row.su > 0 && std::abs(row.value) < kDetermined * *row.su) {
                report.undetermined.push_back(row.path);
                hardly_told += (hardly_told.empty() ? "" : ", ") + short_name(row.name, accepted->experiments.size() > 1) + " " + value_su_text(row.value, *row.su, accepted->su_rule);
            }
        if (!hardly_told.empty()) report.hints.push_back("Peak shape terms the data hardly tell from 0: " + hardly_told + ".");
        // One that was held where the project had it is as much the result's as a fitted one; what
        // the user holds is not.
        auto judged = accepted_free;
        for (const auto& row : report.held)
            if (!contains(options.fixed, row.path)) judged.insert(row.path);
        report.warnings = negative_displacements(*accepted, judged, false);
        if (!report.warnings.empty() && report.status == "completed") {
            report.status = "not_physical";
            report.reason = "negative_adp_iso";
        }
        if (report.result) report.result->warnings = report.warnings;
        for (const auto& [name, mixing] : mixing_outside(*accepted, accepted_free)) {
            if (report.status == "completed") {
                report.status = "not_physical";
                report.reason = "mixing_outside";
            }
            const std::string message = "The pseudo-Voigt mixing of " + name + " is outside 0 to 1, " + display_text("peak_profile.mixing_eta_0", mixing.share) + " at " + display_text("refln.two_theta", mixing.two_theta) + "°: this peak shape is not physical.";
            report.hints.push_back(message);
            for (const auto& entry : parameter_entries(*accepted))
                if (entry.parameter && entry.name == "mixing_eta_0" && entry.block_name == name) {
                    FitValueWarning warning;
                    warning.kind = "mixing_outside";
                    warning.path = entry.path;
                    warning.value = mixing.share;
                    warning.message = message;
                    report.warnings.push_back(std::move(warning));
                }
        }
        // The end holds what cannot be at the value it had. Where that is only the project's own, as no kept fit had it free, the
        // fit that named it says what it would be.
        for (auto& row : held_impossible) {
            const auto told = would_be.find(row.path);
            if (row.su || row.rule != "negative" || told == would_be.end() || !(told->second.value < 0)) continue;
            row.value = told->second.value;
            row.su = told->second.su;
            row.before = told->second.before;
            chi_square_impossible = std::min(chi_square_impossible, row.before);
        }
        list_would_be();
        if (!held_impossible.empty() && accepted_result) {
            const auto held_entries = parameter_entries(*accepted);
            for (const auto& row : held_impossible) {
                for (auto& listed : report.held)
                    if (listed.path == row.path) {
                        if (!listed.fitted) {
                            listed.fitted = row.value;
                            listed.fitted_su = row.su;
                            listed.chi_square_fitted = row.before;
                        }
                        listed.chi_square_held = row.after;
                        if (row.displacement) listed.look_at = displacement_look_at();
                    }
                if (row.said) {
                    if (!row.said->empty()) report.hints.push_back(*row.said);
                    continue;
                }
                const auto entry = std::ranges::find(held_entries, row.path, &ParameterEntry::path);
                std::string atoms;
                for (std::size_t i = 0; i < row.atoms.size(); ++i) atoms += (i == 0 ? "" : i + 1 == row.atoms.size() ? " and " : ", ") + row.atoms[i];
                const std::string type = row.displacement && entry != held_entries.end() && given_as_u(*accepted, entry->parameter) ? "U" : "B";
                const std::string what = row.displacement && entry != held_entries.end() ? std::string(type).append(" of ").append(atoms).append(" in ").append(entry->block_name) : row.name;
                report.hints.push_back(what + " is held at " + (row.limit == 0 ? "0" : "1") + ": fitted it would be " +
                                       fitted_text(row.value, row.su, accepted->su_rule) + (row.because.empty() ? ", which has no physical meaning." : ", and " + row.because + ".") +
                                       (row.displacement ? " " + displacement_words() : ""));
            }
            const auto chi_square = [](double value) { return display_text("fit_result.reduced_chi_square", value); };
            if (still_impossible.empty()) report.hints.push_back("With only physical values the reduced chi-square is " + chi_square(accepted_result->reduced_chi_square) + ", without this limit " + chi_square(chi_square_impossible) + ".");
        }
        if (accepted_result && !still_impossible.empty()) {
            if (report.status == "completed") {
                report.status = "not_physical";
                report.reason = still_impossible.front().path.empty() ? "physical_check:width_gauss" : still_impossible.front().rule;
            }
            std::string outside, undone;
            for (const auto& row : still_impossible)
                if (const auto shape = shape_of(row); shape && given_up.contains(*shape) && given_up.at(*shape)) {
                    if (!row.what.empty()) undone += (undone.empty() ? "" : "; ") + row.what;
                } else if (row.path.empty()) report.hints.push_back("A peak width of " + row.bank + " is not above zero, and no fitted term can be held at 0 for it.");
                else if (!row.what.empty()) outside += (outside.empty() ? "" : "; ") + row.what;
            if (!outside.empty()) report.hints.push_back("Auto fit could not end with physical values only, as no fit could be made with these at their limits: " + outside + ".");
            if (!undone.empty()) report.hints.push_back("Auto fit could not end with physical values only, as holding terms did not help here: " + undone + ".");
        }
        // A tensor the project brought along: a fit never ends with one it moved there.
        if (accepted_result) {
            std::map<std::pair<std::string, std::string>, std::pair<std::map<std::string, double>, std::set<std::string>>> tensors;
            std::set<std::pair<std::string, std::string>> of_the_run;  // those with a term that the user does not hold
            for (const auto& entry : parameter_entries(*accepted)) {
                if (!entry.parameter || entry.category != "atom_site_aniso") continue;
                auto& [terms, zero] = tensors[{entry.block_name, entry.row_label}];
                terms[entry.name] = entry.parameter->value.get();
                if (entry.parameter->value.get() == 0 && !accepted_free.contains(entry.path)) zero.insert(entry.name);
                if (judged.contains(entry.path)) of_the_run.emplace(entry.block_name, entry.row_label);
            }
            for (const auto& [atom, tensor] : tensors)
                if (!tensor_positive(tensor.first, tensor.second)) {
                    report.hints.push_back("The displacement tensor of " + atom.second + " in " + atom.first + " is not positive.");
                    if (report.status == "completed" && of_the_run.contains(atom)) {
                        report.status = "not_physical";
                        report.reason = "physical_check:adp_tensor";
                    }
                }
        }
        for (const auto& row : report.stages) {
            if (row.status != "accepted") continue;
            if (row.name == "effect.extinction") report.hints.push_back("Extinction was added: extinction or another loss at the strongest reflections.");
        }
        if (orientation_helps) report.hints.push_back("The fit improves with a correction like preferred orientation: check whether your sample has it.");
        if (run_fits >= kRunFits) report.hints.push_back("Auto fit stopped after " + std::to_string(run_fits) + " fits, the most one run makes: the best result so far is kept.");
        if (attempt_stopped)
            report.hints.push_back("Auto fit stopped its second attempt after twice the iterations of the first one: the first result is kept.");
        if (lower_refused && !second_kept)
            report.hints.push_back("A lower end was found, at a reduced chi-square of " + display_text("fit_result.reduced_chi_square", lower_refused->first) + ", but it was not kept: " + refused_words(lower_refused->second) + ".");
        for (const auto& [effect, end] : refused_effects)
            if (accepted_result && !(orientation_helps && effect == "preferred_orientation") && end.first < accepted_result->reduced_chi_square * (1.0 - kOtherEnd)) {
                std::string called = effect;
                std::ranges::replace(called, '_', ' ');
                report.hints.push_back("With " + called + " the fit was lower, at a reduced chi-square of " + display_text("fit_result.reduced_chi_square", end.first) + ", but it was not kept: " + refused_words(end.second) + ".");
            }
        if (attempts_differ && !(lower_refused && !second_kept))
            report.hints.push_back("The result depends on the start values: two fits of the same parameters ended at a different chi-square, and the lower one is kept. Check the start values.");
        std::set<std::string> dense;
        for (const auto& entry : parameter_entries(*accepted))
            if (std::ranges::any_of(report.held, [&](const auto& row) { return row.rule.ends_with(":dense_background") && row.path == entry.path; }) && dense.insert(entry.block_name).second)
                report.hints.push_back("The background of " + entry.block_name + " is held: it has more than one point for ten data points. Tick it to fit it.");
        std::vector<std::pair<std::string, std::vector<std::string>>> without_data;  // the points of each dataset
        for (const auto& entry : parameter_entries(*accepted))
            if (std::ranges::any_of(report.held, [&](const auto& row) { return row.rule.ends_with(":no_data") && row.path == entry.path; })) {
                if (without_data.empty() || without_data.back().first != entry.block_name) without_data.emplace_back(entry.block_name, std::vector<std::string>{});
                without_data.back().second.push_back(entry.row_label);
            }
        std::string places;
        std::size_t points = 0;
        for (const auto& [bank, rows] : without_data) {
            if (!places.empty()) places += "; ";
            for (std::size_t i = 0; i < rows.size(); ++i) places += (i == 0 ? "" : i + 1 == rows.size() ? " and " : ", ") + rows[i];
            places += " of " + bank;
            points += rows.size();
        }
        if (points > 0) report.hints.push_back((points > 1 ? "These background points have no data in the fitted range and are not fitted: " : "This background point has no data in the fitted range and is not fitted: ") + places + ".");
        for (const auto& row : report.held)
            if (row.rule == "phase_not_seen" && row.path.ends_with(".scale") && row.value == 0)
                for (const auto& entry : parameter_entries(*accepted))
                    if (entry.path == row.path)
                        report.hints.push_back("The pattern of " + entry.block_name + " does not show the phase " + entry.row_label + ": its scale is held at 0.");
        warn_of_held_scales(*accepted, accepted_free);
        for (const auto& phase : unseen)
            if (!absent(*accepted, phase) && !tied(phase))
                report.hints.push_back("The data hardly show the phase " + phase + ": of it only the scale is fitted.");
        // An atom held at occupancy 0 gives no signal: its other terms were not told either.
        for (const auto& row : report.held)
            if (row.path.ends_with(".occupancy") && row.value == 0 && row.rule.starts_with("physical_check:"))
                for (const auto& entry : parameter_entries(*accepted))
                    if (entry.path == row.path)
                        report.hints.push_back("The occupancy of " + entry.row_label + " in " + entry.block_name +
                                               " came out below zero and is held at 0: this atom is not part of the fitted model.");
        std::string refused;
        try {
            adopt_fit_sequence(*live, *accepted);
        } catch (const std::exception& error) {
            clear_result(report);
            refused = std::string("internal_error: ") + error.what();
        }
        if (!refused.empty()) co_return restore("refused", refused);
        // Where the kept result misses each pattern, once for the run: on the row of the last fit it kept.
        if (const auto row = std::ranges::find_if(report.stages.rbegin(), report.stages.rend(), [](const auto& stage) { return stage.status == "accepted" || stage.status == "reduced"; });
            report.result && row != report.stages.rend()) {
            row->residual_windows.clear();
            try {
                // The kept fit has its pattern, unless its values were put back later: then it is calculated once, on a copy.
                std::optional<Project> copy;
                if (std::ranges::any_of(accepted->experiments, [](const auto& bank) { return !bank->computed_current(); })) copy.emplace(*accepted).refresh_calculated_pattern(DueEstimates::Defer);
                const Project& shown = copy ? *copy : *accepted;
                for (const auto index : fit_context(shown)) {
                    const auto& bank = *shown.experiments[index];
                    if (bank.data && !bank.calculation_only)
                        row->residual_windows.push_back(pattern_misfit_json(capture_pattern(shown, index), std::string(bank.name.value()), 8, 3, "stage_fit"));
                }
            } catch (const std::exception&) {  // the figures never undo the fit
                row->residual_windows.clear();
            }
        }
        // Taken after the project has the result, so that the time covers everything the run did for it.
        if (report.result) {
            report.result->elapsed_ms =
                std::chrono::duration<double, std::milli>(spent + (std::chrono::steady_clock::now() - entered)).count();
            accepted->fit_result.fitting_time = live->fit_result.fitting_time = report.result->elapsed_ms / 1000.0;
        }
        if (detail::FitRecordLater::active()) {
            detail::FitRecordLater::keep(std::move(write_record));
        } else if (write_record && report.result) {
            try {
                report.result->results_problem = write_record(*report.result, nullptr);
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the record never undoes the fit
            }
        }
        co_return report;
    };

    for (auto& entry : parameter_entries(*accepted)) path_of[edi_name_of(entry)] = entry.path;

    record = [this](const FitSequenceStageOutcome& outcome) {
        report.stages.push_back(outcome);
        ended.push_back(outcome);
        if (callbacks->on_stage) callbacks->on_stage(outcome);
        if (!callbacks->on_kept || (outcome.status != "accepted" && outcome.status != "reduced")) return;
        if (std::ranges::all_of(fit_context(*accepted), [this](const auto index) { return accepted->experiments[index]->computed_current(); }))
            callbacks->on_kept(*accepted);
    };
    adopt = [this](std::unique_ptr<Project> candidate, StageFit fit, Covariance covariance,
                           const std::vector<std::string>& released, const std::string& stage) {
        if (candidate.get() != std::exchange(admitted, nullptr)) throw std::logic_error("A fit that was not admitted cannot be kept");
        for (const auto& path : released) released_in.emplace(path, stage);
        accepted_free = {released.begin(), released.end()};
        accepted_pairs = std::move(covariance.pairs);
        accepted_wss = fit.wss;
        lowest_wss = std::min(lowest_wss, accepted_wss);
        take_banks(admitted_banks);
        accepted_result = std::move(fit.result);
        write_record = std::move(fit.write_record);
        if (replaced && !*replaced) *replaced = std::move(accepted);
        accepted = std::move(candidate);
        any_accepted = true;
        trial_kept = true;
    };
    report_counts = [this](Project& to_count) {
        if (!callbacks->on_counts && !options.shown) return;
        // A shown press counts on a copy, so the fit it waits for starts from the candidate as it was.
        std::optional<Project> copy;
        if (options.shown) copy.emplace(to_count);
        Project& candidate = copy ? *copy : to_count;
        refresh_fittability(candidate);  // a relation the stage added makes its target a dependent
        const auto experiments = fitted_experiments(candidate);
        const auto hidden = candidate.hidden_parameters();
        FitSequenceCounts counts;
        for (const auto& entry : parameter_entries(candidate)) {
            if (!entry.parameter || entry.parameter->fit_blocker != FitBlocker::None || entry.parameter->fit_method_idle ||
                !in_scope(candidate, entry, experiments) ||
                std::find(hidden.begin(), hidden.end(), entry.parameter) != hidden.end())
                continue;
            ++(entry.parameter->free ? counts.free : counts.fixed);
        }
        if (options.shown) shown_counts = counts;
        else callbacks->on_counts(counts);
    };
    count_iterations = [this](const FitResultBase& result) {
        iterations += result.iterations;
        probe_iterations += result.multistart_probe_iterations;
    };
    cancelled = [this] { return callbacks->should_cancel && callbacks->should_cancel(); };
    // Tried keeps every direction an attempt of this stage freed as its own parameter, in the stage's order; a
    // tied peer that a later attempt makes independent joins it, one dropped earlier stays in it.
    tried_independents = [this](const std::vector<std::string>& group, const std::vector<std::string>& tied,
                                FitSequenceStageOutcome& outcome) {
        for (const auto& path : group)
            if (!contains(tied, path) && !contains(stage_independents, path)) stage_independents.push_back(path);
        outcome.tried = fit_sequence_rules::tried_directions(stage_tried_initial, stage_independents);
    };
    begin_from = [this](const FitResultBase& begun) {
        if (start_record || accepted_result || !begun.pre_fit.objective_value) return;
        start_record = begun;
        start_wss = *begun.pre_fit.objective_value;
        lowest_wss = std::min(lowest_wss, start_wss);
        take_banks(begun.pre_fit_banks);
    };
    // The untouched project's starting record: the fit's own mask and weighted sum of squares, without a step.
    sample_start = [this](const Project& from) {
        if (start_record) return;
        Project untouched(from);
        if (mode == "independent") {
            // Over every measured dataset, on the first fit's own parameters: one it does not fit counts where it stands.
            begin_from(fit_once(untouched, {}, mode, kIterationCeiling, {}, true).result);
            return;
        }
        begin_from(fit_once(untouched, {{}, [] { return true; }, {}, {}, {}, {}}, mode, kIterationCeiling).result);
    };
}

std::string FitSequenceRun::State::tie_group(Project& candidate, const std::set<std::string>& free, std::vector<std::string>& ties,
                                             FitSequenceStageOutcome& outcome, std::vector<std::string>& untied) {
    ties.clear();
    std::vector<std::string> following;  // what any of the relations sets
    const auto tie = [&](const char* group, const char* refused, const auto& relate) -> std::string {
        std::vector<std::string> members;
        std::vector<std::string> tied;
        for (const auto& stage : plan.stages)
            if (stage.name == group)
                std::ranges::copy_if(stage.paths, std::back_inserter(members), [&](const auto& path) { return free.contains(path); });
        if (members.empty()) return {};
        try {
            const auto added = relate(members, &tied);
            ties.insert(ties.end(), added.begin(), added.end());
        } catch (const std::exception&) {
            return refused;
        }
        following.insert(following.end(), tied.begin(), tied.end());
        return {};
    };
    using Paths = std::vector<std::string>;
    std::string refused;
    if (!options.keep_distinct_adp)
        refused = tie("structure.displacements", "mixed_site_relation_refused", [&](const Paths& group, Paths* tied) { return tie_mixed_sites(candidate, options, group, tied); });
    if (refused.empty())
        refused = tie("profile.shape", "fcj_relation_refused", [&](const Paths& group, Paths* tied) { return tie_fcj_apertures(candidate, group, tied, untied); });
    if (!following.empty()) tried_independents(stage_tried_initial, following, outcome);
    return refused;
}

bool FitSequenceRun::State::seen(const std::string& phase, const Project& fitted, const std::set<std::string>& free, double sizes) const {
    const auto entries = parameter_entries(const_cast<Project&>(fitted));
    for (const auto& entry : entries) {
        if (!entry.parameter || entry.category != "linked_structure" || entry.name != "scale" || entry.row_label != phase) continue;
        const auto* tie = tie_of(entry.path);
        const auto& judged = tie ? *std::ranges::find(entries, tie->leader_path, &ParameterEntry::path) : entry;
        const double value = judged.parameter->value.get();
        if (tie && !tie->leader_fitted && value > 0) return true;  // the user gave it
        if (!free.contains(judged.path)) continue;
        const double su = judged.parameter->uncertainty.get().number().value_or(0.0) * neighbour_factor(const_cast<Project&>(fitted));
        if (su > 0 && value > sizes * su) return true;
    }
    return false;
}

Part<std::string> FitSequenceRun::State::fit_scales(Project& scales, FitSequenceStageOutcome& row, std::string reason) {
    if (options.shown) {
        returns = std::exchange(scales_from, nullptr);
        co_await press(scales, row.name, "scales");
        returns = nullptr;
        scales_from = std::make_shared<const Project>(scales);
        note_began(scales);
    } else if (under_way) {
        // Without a press it runs inside the fit that follows: the report has it before that one all the same.
        auto& subsets = under_way->subsets;
        const auto before = subsets.size();
        note_added(scales);
        if (before > 0 && subsets.size() > before) std::rotate(subsets.begin(), subsets.end() - 1, subsets.end());
    }
    FitSequenceCallbacks silent;
    silent.should_cancel = callbacks->should_cancel;
    if (options.shown) silent.on_iteration = callbacks->on_iteration;
    ++run_fits;
    std::string failure;
    try {
        const auto fitted = fit_once(scales, silent, mode, kPhaseIterations);
        const auto& result = fitted.result;
        count_iterations(result);
        // The question is a part of its group. The scales before a second attempt are not: that has a limit of its own.
        if (reason == "phase_scales") note_fit(result, mode, "first", row);
        else row.fits.push_back({.kind = "first", .chi_square = result.reduced_chi_square, .rwp = result.rwp, .iterations = result.iterations,
                                 .stopping_rule = result.stopping_rule});
        if (result.status == FitStatus::CANCELLED || cancelled()) failure = "cancelled";
        else if (result.status == FitStatus::ERROR) failure = "engine_refusal";
        else if (!std::isfinite(fitted.wss)) failure = "non_finite_objective";
        if (!failure.empty()) {  // its numbers are of no use, and none is shown
            row.fits.back().chi_square = std::numeric_limits<double>::quiet_NaN();
            row.fits.back().rwp.reset();
        }
    } catch (const std::exception& error) {
        failure = refused_by_engine(error);
        row.fits.push_back({.kind = "first"});
    }
    if (!failure.empty()) row.fits.back().kind = "scales";
    row.fits.back().reason = failure.empty() ? std::move(reason) : failure;
    if (options.shown) {
        trial = failure.empty() ? std::make_shared<const Project>(scales) : nullptr;
        trial_kept = false;
    }
    co_return std::move(failure);
}

Part<bool> FitSequenceRun::State::ask_phases(Project& candidate, FitSequenceStageOutcome& row) {
    phases_asked = true;
    if (!structure_intensities || accepted->structures.size() < 2) co_return false;
    const auto begin = [&] {
        unseen = phases_told->first;
        // Far from the end this question can be wrong of a phase that the groups did not find: it waits here too, unless that
        // is every phase.
        if (auto both = unseen; !not_found.empty()) {
            both.insert(not_found.begin(), not_found.end());
            if (both.size() < accepted->structures.size()) unseen = std::move(both);
        }
        for (auto& entry : parameter_entries(candidate))
            if (const auto at = phases_told->second.find(entry.path); at != phases_told->second.end()) entry.parameter->value = at->second;
    };
    if (phases_told) {
        begin();
        co_return true;
    }
    std::set<std::string> free, phases;
    for (const auto& stage : plan.stages)
        for (const auto& path : stage.paths)
            if (path.find(".background[") != std::string::npos || (stage.name == "structure.scale" && path.ends_with(".scale"))) free.insert(path);
    try {
        Project scales(*accepted);
        set_free(scales, free);
        // All of them held, tied or outside the scope: there is nothing to ask with.
        if (independent_free(scales).empty()) co_return false;
        scales.minimizer_chi_square_tolerance = kCoarse;
        if (!(co_await fit_scales(scales, row, "phase_scales")).empty()) co_return true;
        // A phase whose scale the user keeps is not asked, nor one of magnetic peaks alone: before its moments are fitted its
        // scale says nothing.
        for (const auto& entry : parameter_entries(scales))
            if (phase_scale(entry) && free.contains(entry.path) &&
                std::ranges::none_of(scales.structures, [&](const auto& item) { return item->name.value() == entry.row_label && magnetic_only(*item); }))
                phases.insert(entry.row_label);
        const auto all = phases.size();
        std::erase_if(phases, [&](const auto& phase) { return seen(phase, scales, free); });
        if (phases.size() == all) phases = unseen;
        else
            for (const auto& scale : magnetic)
                if (scale.tied && !seen(scale.phase, scales, free)) phases.insert(scale.phase);
        // The first group begins from these scales: from one that is far too small, a cell can go anywhere.
        std::map<std::string, double> found;
        for (const auto& entry : parameter_entries(scales))
            if (phase_scale(entry) && free.contains(entry.path) && entry.parameter->value.get() > 0) found[entry.path] = entry.parameter->value.get();
        phases_told.emplace(std::move(phases), std::move(found));
        begin();
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): a fit that cannot run says nothing of the phases
    }
    co_return true;
}

// The phase whose scale `path` is, where its experiment has another phase with a scale above zero; else empty.
std::string other_phase(const Project& project, const std::string& path) {
    std::string experiment, phase;
    const auto entries = parameter_entries(const_cast<Project&>(project));
    for (const auto& entry : entries)
        if (phase_scale(entry) && entry.path == path) {
            experiment = entry.block_name;
            phase = entry.row_label;
        }
    const bool several = std::ranges::any_of(entries, [&](const auto& entry) {
        return phase_scale(entry) && entry.block_name == experiment && entry.row_label != phase && entry.parameter->value.get() > 0;
    });
    return several ? phase : std::string();
}

bool FitSequenceRun::State::waits(const std::string& path) {
    if (unseen.empty() || path.ends_with(".scale")) return false;
    std::string owner;
    for (const auto& entry : parameter_entries(*accepted))
        if (entry.path == path) owner = phase_of(entry);
    if (!unseen.contains(owner)) return false;
    if (seen(owner, *accepted, accepted_free)) unseen.erase(owner);
    return unseen.contains(owner);
}

Part<FitSequenceRun::State::GroupFit> FitSequenceRun::State::fit_group(GroupAsk ask) {
    GroupFit done;
    // The run has made all its fits: nothing more is asked, and what was kept is the end.
    if (run_fits >= kRunFits) {
        done.failure = "too_many_fits";
        co_return std::move(done);
    }
    auto& outcome = done.row;
    const FinalAction waiting_on([this, before = std::exchange(under_way, &outcome)] { under_way = before; });
    outcome.name = ask.name;
    outcome.part = ask.part;
    if (ask.profile_alone) outcome.intensities = structure_intensities ? "structure" : "free";
    std::set<std::string> free(ask.paths.begin(), ask.paths.end());
    free.insert(ask.with.begin(), ask.with.end());
    outcome.chi_square_before = accepted_result ? accepted_result->reduced_chi_square : std::numeric_limits<double>::quiet_NaN();
    auto& failure = done.failure;
    failure = free.empty() ? "nothing_to_fit" : cancelled() ? "cancelled" : "";
    Project& start = ask.begins ? *ask.begins : ask.from_start ? *origin : *accepted;
    if (!ask.scales.empty() && failure.empty()) {
        outcome.tried = ask.paths;
        set_free(start, ask.scales);
        if (!independent_free(start).empty()) {
            // Without its scales the attempt is over: the first one stays.
            failure = co_await fit_scales(start, outcome, "scales_first");
            if (ask.iterations) *ask.iterations = std::max(*ask.iterations - outcome.fits.back().iterations, kLeastIterations);
            if (failure.empty() && run_fits >= kRunFits) failure = "too_many_fits";
        }
        outcome.tried.clear();
    }
    // A value that follows another one since an earlier group is fitted through that one: it is not a term this group tries.
    std::vector<std::string> followers;
    for (const auto& entry : parameter_entries(start))
        if (entry.parameter && entry.parameter->dependence != Dependence::Independent && contains(ask.paths, entry.path)) followers.push_back(entry.path);
    std::ranges::copy_if(ask.paths, std::back_inserter(outcome.tried), [&](const auto& path) { return !contains(followers, path); });
    stage_tried_initial = outcome.tried;
    stage_independents.clear();
    std::unique_ptr<Project> candidate;
    StageFit fitted;
    Covariance covariance;
    std::vector<std::string> ties;
    std::map<std::string, std::string> held_here;  // what this fit holds, and why
    std::map<std::string, std::string> partner;    // of an offset this fit cannot tell from another term, that term
    auto places = held_at;
    for (const auto& path : free) places.erase(path);
    for (const auto& [path, hold] : ask.holding) {
        if (hold.first == "correlated") note_offsets({path}, accepted_pairs, partner);
        free.erase(path);
        held_here[path] = hold.first;
        places[path] = hold.second;
        outcome.retry_removed.push_back(path);
    }
    std::string held_for;
    std::vector<std::string> doubted;  // the phases this fit holds as not seen
    // The fit before the last hold, to go back to when the hold costs more than the F-test allows. One that failed a physical
    // check cannot be the result: then the group is undone.
    struct Before {
        std::unique_ptr<Project> candidate;
        std::set<std::string> free;
        std::map<std::string, double> places;
        std::vector<std::string> held;
        std::string rule, held_for;
        StageFit fitted;
        std::shared_ptr<const Project> shown;  // its result as it ended
    };
    std::optional<Before> before;
    bool taken = false;  // that one is the result: judged again and not repeated
    std::shared_ptr<const Project> passed;  // that one's result, once the last fit made here is behind
    bool earlier_kept = false;
    bool part_waits = false;  // of what was asked, the terms of a phase that is not seen are left for the end
    std::set<std::string> told;  // the terms that stay free because holding them costs too much
    std::set<std::string> own;   // those held at the project's value, as zero cost too much
    // Each is reported as a last trial is, with what the hold cost. Both fits have been made already.
    std::vector<FitSequenceStageOutcome> kept_free;
    // Three fits for each term it has free at most: with it, with it at zero and at the project's value.
    const auto most = 3 * (free.size() + ask.holding.size() + 1);
    std::size_t fits_made = 0;
    // A width below zero and an occupancy outside 0 to 1 go to the limit they crossed. Where the kept value is beyond it too,
    // the fit with them there may end a little above the kept one.
    std::set<std::string> outside;
    std::map<std::string, double> sums_outside;  // the sums of the fit that had them there
    const auto sums_of = [](const StageFit& fit) {
        std::map<std::string, double> of{{std::string(), fit.wss}};
        for (const auto& bank : fit.result.banks) of[bank.name] = bank.chi_square;
        return of;
    };
    std::vector<std::string> impossible;  // what a check named whose hold cost too much, and that check
    std::string impossible_rule;
    // A tensor has no term off its diagonal without those on it: they are held with the first of these.
    const auto with_tensors = [&](std::vector<std::string> paths) {
        for (std::size_t at = 0, count = paths.size(); at < count; ++at)
            if (const auto [tensor, diagonal] = tensor_of(paths[at]); diagonal)
                std::ranges::copy_if(free, std::back_inserter(paths), [&](const auto& path) {
                    const auto other = tensor_of(path);
                    return other.first == tensor && !other.second && !contains(paths, path);
                });
        return paths;
    };
    const auto hold = [&](std::vector<std::string> paths, const std::string& rule) {
        paths = with_tensors(std::move(paths));
        for (const auto& path : paths) {
            free.erase(path);
            held_here[path] = rule;
            places[path] = rule == "undetermined" && own.contains(path) ? starts.at(path) : held_value(path, rule);
            outcome.retry_removed.push_back(path);
        }
        return paths;
    };
    std::set<std::string> with_others;  // what goes with a term a fit named, without a word of its own
    // The terms the next fit holds at zero, as this fit gave them.
    std::vector<std::string> just_held;
    const auto note_held = [&](Project& from, const FitResultBase& result, double wss, const std::vector<std::string>& paths) {
        if (!std::isfinite(result.reduced_chi_square)) return;
        for (const auto& entry : parameter_entries(from)) {
            if (!entry.parameter || !contains(paths, entry.path) || places.at(entry.path) != 0) continue;
            auto su = entry.parameter->uncertainty.get().number();
            if (su && !(std::isfinite(*su) && *su > 0)) su.reset();
            would_be[entry.path] = {.value = entry.parameter->value.get(), .su = su, .before = result.reduced_chi_square, .point_before = for_one_point(wss, result)};
            just_held.push_back(entry.path);
            with_others.erase(entry.path);
        }
    };
    const auto moved = [&] {
        const auto begun = values_of(start);
        std::vector<std::string> paths;
        for (const auto& [path, rule] : held_here)
            if (const auto at = begun.find(path); rule == "undetermined" && !ask.holding.contains(path) && at != begun.end() && at->second != places.at(path))
                paths.push_back(path);
        return paths;
    };
    // A kept term this fit holds is in the kept result as it would be.
    if (accepted_result && !ask.from_start) {
        std::vector<std::string> kept;
        for (const auto& asked : ask.holding)
            if (accepted_free.contains(asked.first)) kept.push_back(asked.first);
        if (!kept.empty()) note_held(*accepted, *accepted_result, accepted_wss, kept);
    }
    const auto note_waiting = [&] {
        for (const auto& stage : plan.stages)
            for (const auto& path : stage.paths)
                if (waits(path)) {
                    hold_rule[path] = "phase_not_seen";
                    if (zero_offset_path(path)) offset_rules[path] = {"phase_not_seen", {}};
                }
    };
    const auto leave_waiting = [&](const char* kind) {
        // The terms of a phase that is not seen wait for the end. The row of what the user ticked names them.
        if (std::vector<std::string> later; kind == std::string_view("first") && ask.name != "weak_terms") {
            std::ranges::copy_if(free, std::back_inserter(later), [this](const std::string& path) { return waits(path); });
            if (!later.empty() && ask.name == "first_fit") {
                for (const auto& path : hold(later, "phase_not_seen")) places.erase(path);
                held_for = "phase_not_seen:" + joined_names(later);
                part_waits = true;
            } else if (!later.empty()) {
                for (const auto& path : later) free.erase(path);
                std::erase_if(outcome.tried, [&](const std::string& path) { return !free.contains(path); });
            }
            if (!later.empty()) set_free(*candidate, free);
            made.emplace(std::pair(free, ask.profile_alone), values_of(*candidate));
        }
    };
    // A fit that fails only a check on parameters it names runs again without them, on from where it ended.
    for (const char* kind = "first"; failure.empty(); kind = "retry") {
        auto last = std::move(candidate);
        const Project* from = before ? before->candidate.get() : last.get();
        const bool goes_on = from && std::isfinite(fitted.wss);
        // A copy has no calculated pattern, which the checks read: the fit that is taken is judged itself.
        candidate = taken ? std::move(last) : std::make_unique<Project>(goes_on ? *from : start);
        covariance = {};
        bool fitted_here = false;
        if (!taken) {
            set_free(*candidate, free);
            put_back(*candidate, places, free);
            if (!goes_on) {
                std::vector<std::string> untied;
                failure = tie_group(*candidate, free, ties, outcome, untied);
                if (failure.empty() && !untied.empty()) {
                    hold(untied, "fcj_relation_refused");
                    held_for += (held_for.empty() ? "" : "; ") + ("fcj_relation_refused:" + joined_names(untied));
                    set_free(*candidate, free);
                    if (std::ranges::none_of(ask.paths, [&](const auto& path) { return free.contains(path); })) failure = "fcj_relation_refused";
                }
            }
            // What a relation sets is not free, whether this fit added it or an earlier one.
            for (auto& entry : parameter_entries(*candidate))
                if (entry.parameter && free.contains(entry.path) && entry.parameter->dependence != Dependence::Independent)
                    entry.parameter->free = false;
            if (failure.empty() && ask.iterations && outcome.iterations >= *ask.iterations) failure = "too_many_iterations";
            if (failure.empty() && iterations_left(*origin, outcome) < 1) failure = "not_converged:max_iterations";
            if (failure.empty() && (fits_made >= most || run_fits >= kRunFits)) failure = "too_many_fits";
            auto values = values_of(*candidate);
            // An axis is no value: without it the trials of one correction look alike.
            for (const auto& bank : candidate->experiments)
                for (const auto& row : bank->preferred_orientation)
                    values[bank->name.value() + "/" + row->structure_id.value()] = 1e6 * row->index_h.get() + 1e3 * row->index_k.get() + row->index_l.get();
            if (failure.empty() && !made.emplace(std::pair(free, ask.profile_alone), std::move(values)).second) failure = "no_remaining_subset";
            ++fits_made;
            if (failure.empty()) ++run_fits;
        }
        if (failure.empty() && !taken) {
            // Shown, the click is of the fit as it runs: what has to be known before it is asked first.
            if (options.shown) {
                if (!phases_asked) {
                    co_await ask_phases(*candidate, outcome);
                    note_waiting();
                }
                leave_waiting(kind);
            }
            continues = goes_on && !passed;
            returns = goes_on ? std::exchange(passed, nullptr) : std::exchange(scales_from, nullptr);
            co_await press(*candidate, outcome.name, kind);
            continues = false;
            returns = passed = nullptr;
            began = decltype(began)();
            try {
                if (!options.shown) {
                    if (!phases_asked) {
                        co_await ask_phases(*candidate, outcome);
                        note_waiting();
                    }
                    leave_waiting(kind);
                }
                if (!start_record && !cancelled()) {
                    // The run's starting record is taken from the project as it was given.
                    Project untied(opened ? *opened : *origin);
                    set_free(untied, free);
                    sample_start(untied);
                }
                if (!cancelled()) {
                    if (!options.shown) report_counts(*candidate);
                    const double declared = candidate->minimizer_chi_square_tolerance;
                    auto untouch = touch(*candidate, touching);
                    const FinalAction untouched([&untouch] { untouch(); });
                    if (ask.profile_alone) candidate->minimizer_chi_square_tolerance = kCoarse;
                    // What a term is worth is told only by a fit that went to its end.
                    else if (!ask.holding.empty()) candidate->minimizer_chi_square_tolerance = declared * kFine;
                    const int left = ask.iterations.value_or(std::numeric_limits<int>::max()) - outcome.iterations;
                    auto each_most = mode == "independent" ? bank_limits(*origin, outcome, bank_names) : std::map<std::string, int>();
                    for (auto& [bank, limit] : each_most) limit = std::min(limit, left);
                    if (options.shown) note_began(*candidate);
                    fitted = fit_once(*candidate, pooled(), mode, std::min(iterations_left(*origin, outcome), left), each_most);
                    candidate->minimizer_chi_square_tolerance = declared;
                    auto with_relation = touching.empty() ? CalculationResult{} : stage_computed(*candidate, {});
                    untouch();
                    if (!touching.empty()) {
                        const auto ends = values_of(*candidate);
                        for (const auto& [bank, row] : touching) places[row.level] = ends.at(row.level);
                        // The pattern was calculated with the relation: with the same values it is the pattern without it.
                        if (with_relation.refusal.empty()) {
                            with_relation.stamps = work_stamps(*candidate);
                            (void)publish(*candidate, std::move(with_relation));
                        }
                    }
                    count_iterations(fitted.result);
                    // The first fit begins at the project's start.
                    if (!accepted_result && kind == std::string_view("first"))
                        outcome.chi_square_before = from_start(fitted.result.pre_fit).reduced_chi_square;
                    if (std::isfinite(fitted.wss)) trial = std::make_shared<const Project>(*candidate);
                    note_trial(outcome.name, fitted, *candidate);
                }
            } catch (const std::exception& error) {
                failure = refused_by_engine(error);
                outcome.fits.push_back({.kind = kind, .reason = failure, .held = outcome.retry_removed});
            }
        }
        if (failure.empty()) {
            const auto& result = fitted.result;
            outcome.chi_square_after = result.reduced_chi_square;
            outcome.rwp = result.rwp;
            if (!taken) note_fit(result, mode, kind, outcome);
            fitted_here = true;
            outcome.stopping_rule = result.stopping_rule;
            note_before(fitted, outcome);
            // The one term a trial at the end is about is judged by what it gains.
            std::vector<std::string> asked;
            std::ranges::copy_if(ask.paths, std::back_inserter(asked), [&](const auto& path) { return free.contains(path); });
            if (ask.needed > 0 && asked.size() == 1) told.insert(asked.front());
            if (result.status == FitStatus::CANCELLED || cancelled()) failure = "cancelled";
            else if (failure = admission({.fitted = fitted, .candidate = *candidate, .from = start, .varied = free, .told = told, .ask = ask, .from_outside = std::ranges::any_of(outside, [&](const auto& path) { return held_here.contains(path); }), .moved = moved()}, covariance, done.gain); ask.effect && (failure.empty() || failure == "not_lower")) {
                const auto test = effect_test(*ask.effect, ask.paths, *candidate, outcome);
                // Datasets fitted one by one: this fit's chi-square may be of other ones than the result's.
                if (const auto why = failure.empty() ? test : failure; !why.empty() && mode != "independent") {
                    const auto [row, first] = refused_effects.try_emplace(std::string(ask.effect->category), result.reduced_chi_square, why);
                    if (!first && result.reduced_chi_square < row->second.first) row->second = {result.reduced_chi_square, why};
                }
                if (const auto colon = test.find(':'); failure.empty() && colon != std::string::npos) outcome.effect_off = test.substr(colon + 1);
                failure = failure.empty() ? test.substr(0, test.find(':')) : "no_real_improvement";
                // An axis that means nothing can lower the fit more than a true one: it is only suggested.
                if (failure.empty() && ask.effect->category == "preferred_orientation") {
                    orientation_helps = true;
                    failure = "only_suggested";
                }
            }
            // What its checks would hold can only raise it: an attempt that is not lower without that is not lower with it.
            const bool joint_second = ask.below && mode != "independent", own_second = ask.below && ask.begins;
            if (((joint_second || own_second) && failure.starts_with("check_failed:")) || (own_second && failure == "objective_rose")) {
                const double other = joint_second ? ask.below->accepted_wss : accepted_wss;
                const auto& kept = joint_second ? ask.below->accepted_free : accepted_free;
                const auto more = std::ranges::count_if(free, [&](const auto& path) { return !kept.contains(path); });
                if (other > 0 && fitted.wss >= other * (1.0 - lower_by()) - kTold * static_cast<double>(more) * fitted.result.reduced_chi_square) {
                    attempts_differ = attempts_differ || (plan.from_selection && fitted.wss > other * (1.0 + kOtherEnd));
                    failure = "higher_end";
                }
            }
            if (failure.starts_with("check_failed:")) refused_ends[free] = fitted.wss;
            if (failure.starts_with("check_failed:undetermined:")) note_offsets(parameters_checked(failure, free), covariance.pairs, partner);
            if (ask.iterations && outcome.iterations >= *ask.iterations && failure.starts_with("not_converged")) failure = "too_many_iterations";
            // The fit's strongest pair is reported, the one that refused it included.
            for (const auto& pair : covariance.pairs)
                if (!std::isfinite(outcome.pair_correlation) || std::abs(pair.correlation) > std::abs(outcome.pair_correlation)) {
                    outcome.pair_first = pair.first;
                    outcome.pair_second = pair.second;
                    outcome.pair_correlation = pair.correlation;
                }
        }
        if (fitted_here && !taken) outcome.fits.back().reason = failure;
        for (const auto& path : std::exchange(just_held, {}))
            if (fitted_here && std::isfinite(fitted.wss)) {
                would_be[path].after = fitted.result.reduced_chi_square;
                would_be[path].point_after = for_one_point(fitted.wss, fitted.result);
            } else would_be.erase(path);
        earlier_kept = std::exchange(taken, false);
        // A hold stands while the fit is as good with it, whatever it is for. Of several terms that cost too much together only
        // the least determined half is held; one that costs too much alone is determined after all and stays free.
        const bool rose = before && fitted_here && costs_too_much(fitted.wss - before->fitted.wss, before->held.size(), before->fitted.result.reduced_chi_square);
        if (auto was = std::exchange(before, std::nullopt);
            was && failure != "cancelled" && !cancelled() &&
            (!fitted_here || rose ||
             (was->rule == "undetermined" && failure == "not_converged:no_accepted_step"))) {
            if (rose) outcome.fits.back().reason = "objective_rose";
            if (was->rule != "undetermined") {
                failure = "objective_rose";
                impossible = was->held;
                impossible_rule = was->rule;
                break;
            }
            for (const auto& path : was->held) {
                would_be.erase(path);
                held_here.erase(path);
                std::erase(outcome.retry_removed, path);
            }
            free = was->free;
            places = was->places;
            held_for = was->held_for;
            const auto refused = std::exchange(failure, {});
            passed = was->shown;
            const auto least = with_tensors(least_determined(*was->candidate, was->held));
            if (least.size() < was->held.size()) {
                const auto fit = was->fitted;
                before = Before{std::move(was->candidate), free, places, {}, was->rule, held_for, fit, was->shown};
                before->held = hold(least, was->rule);
                note_held(*before->candidate, fit.result, fit.wss, before->held);
                held_for += (held_for.empty() ? "" : "; ") + with_pairs("undetermined:" + joined_names(before->held), partner);
                continue;
            }
            // Zero cost too much: the project's own value is asked, where that is another one that can be.
            const auto other = [&](const std::string& path) {
                const auto begun = starts.find(path);
                return begun != starts.end() && !own.contains(path) && begun->second != held_value(path, was->rule) && !(lorentzian(path) && begun->second < 0);
            };
            if (std::ranges::all_of(least, other)) {
                own.insert(least.begin(), least.end());
                const auto fit = was->fitted;
                before = Before{std::move(was->candidate), free, places, {}, was->rule, held_for, fit, was->shown};
                before->held = hold(least, was->rule);
                note_held(*before->candidate, fit.result, fit.wss, before->held);
                held_for += (held_for.empty() ? "" : "; ") + with_pairs("undetermined:" + joined_names(before->held), partner);
                continue;
            }
            told.insert(least.begin(), least.end());
            // A hold with no fit of its own left asks nothing more: the fit before it is the end, whatever else is weak in it,
            // unless it has no covariance, which undoes the group.
            if (!fitted_here && !refused.starts_with("engine_refusal")) told.insert(free.begin(), free.end());
            FitSequenceStageOutcome row;
            row.name = "weak_terms";
            row.kept_weak = true;
            row.status = "accepted";
            row.tried = row.accepted = least;
            row.chi_square_after = was->fitted.result.reduced_chi_square;
            row.rwp = was->fitted.result.rwp;
            if (fitted_here) {
                row.chi_square_before = fitted.result.reduced_chi_square;
                row.gain = (fitted.wss - was->fitted.wss) / row.chi_square_after;
            } else {
                row.reason = refused;
            }
            kept_free.push_back(std::move(row));
            candidate = std::move(was->candidate);
            fitted = was->fitted;
            taken = true;
            continue;
        }
        auto held = parameters_checked(failure, free);
        // The engine names no term. A width that is no number comes from Gaussian terms that pull their sum below zero: those
        // the project has at zero stay there, then those of the dataset it names, then that dataset's other widths. The end
        // asks them all again.
        const bool no_width = failure.starts_with("engine_refusal: ") && ask.holds && !ask.effect;
        if (no_width) {
            const auto begun = values_of(start);
            const auto take = [&](const auto& wanted) {
                if (held.empty()) std::ranges::copy_if(ask.paths, std::back_inserter(held), [&](const auto& path) {
                    return free.contains(path) && path.find(".broad_") != std::string::npos && wanted(path);
                });
            };
            const auto named = [&](const std::string& path) {
                const auto open = path.find("experiments["), close = path.find("].");
                return open == std::string::npos || failure.find("'" + path.substr(open + 12, close - open - 12) + "'") != std::string::npos;
            };
            take([&](const auto& path) { return begun.contains(path) && begun.at(path) == 0; });
            take([&](const auto& path) { return named(path) && path.find(".broad_gauss_") != std::string::npos; });
            take(named);
            if (!held.empty()) {
                failure = "check_failed:engine_refusal:" + joined_names(held);
                fitted.wss = std::numeric_limits<double>::quiet_NaN();  // it begins again
            }
        }
        if (held.empty() || held.size() >= free.size() || !ask.holds || cancelled()) break;
        auto rule = hold_rule_of(failure);
        // Of datasets fitted one by one each has its own fit.
        const auto fit_of = [this](const std::string& path) {
            const auto owner = owner_of.find(path);
            return mode != "independent" || owner == owner_of.end() ? std::string() : owner->second;
        };
        const auto other_fit = [&](const std::string& path) {
            return std::ranges::none_of(held, [&](const auto& one) { return fit_of(one) == fit_of(path); });
        };
        if (rule == "undetermined" && candidate)
            if (auto one = one_of_several(*candidate, held, free, told, other_fit); !one.empty()) {
                held = std::move(one);
                failure = "check_failed:undetermined:" + joined_names(held);
            }
        // Of several phases one whose scale goes below zero is not in the pattern: its scale is held at zero, the nearest value
        // that is physical, and nothing else of it is fitted where no other experiment shows it.
        std::string phase;
        if (failure.starts_with("check_failed:scale:") && candidate) phase = other_phase(*candidate, held.front());
        if (!phase.empty()) {
            rule = "phase_not_seen";
            if (unseen.insert(phase).second) doubted.push_back(phase);
            for (auto& entry : parameter_entries(*candidate))
                if (entry.path == held.front()) entry.parameter->value = 0.0;
            const auto at_zero = held.front();
            std::set<std::string> gone;
            if (absent(*candidate, phase)) gone.insert(phase);
            // With it a phase that follows it goes, where no other pattern shows that one.
            for (const auto& scale : magnetic)
                if (scale.tied && scale.leader_path == at_zero && !seen(scale.phase, *candidate, free)) {
                    gone.insert(scale.phase);
                    if (unseen.insert(scale.phase).second) doubted.push_back(scale.phase);
                }
            for (const auto& entry : parameter_entries(*candidate))
                if (gone.contains(phase_of(entry)) && free.contains(entry.path) && entry.path != at_zero) held.push_back(entry.path);
        }
        // A width below zero goes to zero and an occupancy outside 0 to 1 to the limit it crossed, the nearest value that is
        // physical: that hold has nothing to go back to.
        std::map<std::string, double> limits;
        if (candidate)
            for (const auto& [path, value] : values_of(*candidate))
                if (path.ends_with(".occupancy") && contains(held, path) && (value < 0 || value > 1)) limits[path] = value < 0 ? 0 : 1;
        if (!phase.empty()) limits[held.front()] = 0;
        if (rule == "negative" || !limits.empty()) {
            const auto kept = values_of(start);
            for (const auto& path : held)
                if (const auto at = kept.find(path); at != kept.end() && (at->second < 0 || (limits.contains(path) && at->second > 1))) {
                    outside.insert(path);
                    if (sums_outside.empty() && std::isfinite(fitted.wss)) sums_outside = sums_of(fitted);
                }
        }
        // A fit whose displacement tensor is not physical cannot be the result, so its hold has nothing to go back to: it is judged
        // against the last kept fit.
        Project* named_by = before ? before->candidate.get() : candidate.get();
        if (std::isfinite(fitted.wss) && rule != "negative" && rule != "physical_check:adp_tensor" && phase.empty() && limits.size() < held.size() && !ask.physical) {
            before = Before{std::move(candidate), free, places, held, rule, held_for, fitted, passed ? passed : trial};
            named_by = before->candidate.get();
        }
        const bool names = rule == "negative" || rule == "undetermined";
        held_for += (held_for.empty() ? "" : "; ") + (phase.empty() ? with_pairs(hold_reason(failure), partner) : "phase_not_seen:" + joined_names(held));
        const auto gone = hold(held, rule);
        if (before) before->held = gone;
        for (const auto& [path, limit] : limits) places[path] = limit;
        if (names && named_by && std::isfinite(fitted.wss)) note_held(*named_by, fitted.result, fitted.wss, gone);
        if (no_width)
            for (const auto& path : gone) places[path] = starts.at(path);
        std::vector<std::string> left(free.begin(), free.end());
        const auto partners = hold(hold_fcj_partners(*origin, ask.paths, left), rule);
        with_others.insert(partners.begin(), partners.end());
        failure = free.empty() ? "no_remaining_subset" : "";
    }
    if (failure.empty() && held_for.empty())
        for (const auto& [path, asked] : ask.holding)
            if (const auto other = partner.find(path); asked.first == "correlated" && other != partner.end())
                held_for = "correlated:" + path + " " + other->second;
    outcome.reason = held_for.empty() || failure.empty() ? held_for + with_pairs(failure, partner) : held_for + "; " + with_pairs(failure, partner);
    if (ask.profile_alone && !structure_intensities && failure != "cancelled")
        outcome.reason = "no_structure" + (outcome.reason.empty() ? "" : "; " + outcome.reason);
    if (ask.needed > 0) outcome.gain = done.gain;
    const bool whole = (ask.whole && !part_waits) || outcome.retry_removed.empty();
    outcome.status = failure.empty() ? whole ? "accepted" : "reduced" : failure == "cancelled" ? "cancelled" : "undone";
    if (failure.empty()) {
        auto released = std::vector<std::string>(free.begin(), free.end());
        std::erase_if(released, [&](const std::string& path) { return !covariance.population.contains(path); });
        std::ranges::copy_if(outcome.tried, std::back_inserter(outcome.accepted), [&](const auto& path) { return contains(released, path); });
        for (const auto& path : released) {
            hold_rule.erase(path);
            offset_rules.erase(path);
        }
        for (const auto& [path, rule] : held_here) {
            hold_rule.insert_or_assign(path, rule);
            if (zero_offset_path(path)) offset_rules.insert_or_assign(path, because_of(path, rule, partner));
        }
        std::erase_if(offsets_unfinished, [&](const auto& path) { return contains(released, path) || held_here.contains(path); });
        held_last = held_here;
        // What an earlier group said of these is not of this fit.
        for (const auto& path : with_others) would_be.erase(path);
        held_at = places;
        std::erase_if(hold_cost_of, [&](const auto& path) { return !hold_rule.contains(path); });
        if (!sums_outside.empty()) hold_cost_of.insert(outside.begin(), outside.end());
        if (hold_cost_of.empty()) hold_cost.clear();
        if (!sums_outside.empty())
            for (const auto& [bank, sum] : sums_of(fitted))
                if (const auto then = sums_outside.find(bank); then != sums_outside.end()) hold_cost[bank] = std::max(sum - then->second, 0.0);
        for (const auto& tie : ties)
            if (!contains(report.relations_added, tie)) report.relations_added.push_back(tie);
        adopt(std::move(candidate), std::move(fitted), std::move(covariance), released, ask.name);
        // The fit shown last was the one with the hold: going back to this result is a step of its own.
        if (earlier_kept) trial_kept = false;
    } else if (failure != "cancelled") {
        // Terms at zero that make a group worse than it was undo the others too, which the end asks once more.
        const auto at_zero = [&](const std::string& path) {
            const auto held = held_here.find(path);
            return held != held_here.end() && (held->second == "negative" || held->second == "undetermined") && places.at(path) == 0;
        };
        if (!ask.whole && (failure == "objective_rose" || failure.starts_with("check_failed:component_degraded")) && std::ranges::any_of(ask.paths, at_zero))
            std::ranges::copy_if(ask.paths, std::inserter(given_back, given_back.end()), [&](const auto& path) { return !at_zero(path); });
        const bool left = !ask.from_start && ask.needed == 0;
        auto held = held_here;
        for (const auto& path : impossible) {
            held.insert_or_assign(path, impossible_rule);
            if (left) left_by_stage.insert_or_assign(path, impossible_rule);
        }
        leave(outcome, failure, held, partner, left);
        if (ask.halves) outcome.reason = "group_split; " + outcome.reason;
        for (const auto& phase : doubted) unseen.erase(phase);
    }
    if (failure == "cancelled") {
        stopped = true;
        // As a stopped group: its fit stays in the report, and the listener hears of none.
        leave_last_fit_out(outcome);
        if (!outcome.fits.empty()) report.stages.push_back(outcome);
    } else {
        record(outcome);
        for (auto& row : kept_free)
            if (failure.empty() && free.contains(row.tried.front())) report.stages.push_back(std::move(row));
    }
    co_return std::move(done);
}

Part<FitSequenceRun::State::GroupFit> FitSequenceRun::State::fit_each(GroupAsk ask) {
    auto together = co_await fit_group(ask);
    if (together.failure.empty() || mode != "independent" || stopped) co_return std::move(together);
    std::map<std::string, std::vector<std::string>> of;
    for (const auto& path : ask.paths)
        if (const auto owner = owner_of.find(path); owner != owner_of.end()) of[owner->second].push_back(path);
    if (of.size() < 2) co_return std::move(together);
    ask.from_start = false;
    ask.with.insert(accepted_free.begin(), accepted_free.end());
    std::string failure;
    for (const auto& [name, paths] : of) {
        if (stopped) break;
        ask.paths = paths;
        auto alone = co_await fit_group(ask);
        if (alone.failure.empty()) ask.with.insert(accepted_free.begin(), accepted_free.end());
        else failure = alone.failure;
        together = std::move(alone);
    }
    together.failure = failure;
    co_return std::move(together);
}

Part<bool> FitSequenceRun::State::run_group(FitSequenceStage stage, bool beside_all) {
    if (!stage.skipped.empty()) {
        FitSequenceStageOutcome row;
        row.name = stage.name;
        row.status = "skipped";
        row.reason = stage.skipped;
        record(row);
        co_return false;
    }
    const auto later = [this](const std::string& path) { return waits(path); };
    std::erase_if(stage.paths, later);
    for (auto& half : stage.parts) std::erase_if(half, later);
    // The profile and the structure are fitted one after the other, each beside what its own groups kept.
    const auto beside = [&] {
        std::set<std::string> with;
        for (const auto& other : plan.stages)
            if (beside_all || profile_group(other.name) == profile_group(stage.name))
                std::ranges::copy_if(other.paths, std::inserter(with, with.end()), [&](const auto& path) { return accepted_free.contains(path); });
        if (!beside_all) with.insert(stage.with.begin(), stage.with.end());
        for (const auto& path : stage.meanwhile) with.erase(path);
        return with;
    };
    // What comes from the other part for the first time is one of the terms this group tries.
    if (!beside_all)
        std::ranges::copy_if(stage.with, std::back_inserter(stage.paths), [&](const auto& path) { return !accepted_free.contains(path) && !contains(stage.paths, path); });
    if (stage.paths.empty()) {
        // All of it waits for a phase.
        FitSequenceStageOutcome row;
        row.name = stage.name;
        row.status = "skipped";
        row.reason = "phase_not_seen";
        record(row);
        co_return false;
    }
    const bool alone = profile_group(stage.name) && !beside_all;
    const bool halves = stage.parts.size() == 2 && !stage.parts[0].empty() && !stage.parts[1].empty();
    const auto whole = co_await fit_each({.name = stage.name, .paths = stage.paths, .with = beside(), .profile_alone = alone, .halves = halves});
    const bool all_kept = whole.failure.empty();
    if (all_kept || !halves || stopped) co_return all_kept;
    bool kept = false;
    // What the group brought in from the other part, a scale for example, is asked with its first half and stays free beside
    // the second. Where the first half fails it is asked with the second.
    std::vector<std::string> brought;
    std::ranges::copy_if(stage.paths, std::back_inserter(brought), [&](const auto& path) { return !contains(stage.parts[0], path) && !contains(stage.parts[1], path); });
    stage.parts[0].insert(stage.parts[0].end(), brought.begin(), brought.end());
    for (auto& half : stage.parts) std::erase_if(half, [&](const std::string& path) { return accepted_free.contains(path); });
    for (int half = 1; half <= 2 && !stopped; ++half) {
        if (stage.parts[static_cast<std::size_t>(half - 1)].empty()) continue;
        const auto fit = co_await fit_group({.name = stage.name, .part = half, .paths = stage.parts[static_cast<std::size_t>(half - 1)], .with = beside(), .profile_alone = alone});
        kept = kept || fit.failure.empty();
        if (half == 1 && !fit.failure.empty() && !stage.parts[1].empty())
            std::ranges::copy_if(brought, std::back_inserter(stage.parts[1]), [&](const auto& path) { return !accepted_free.contains(path); });
    }
    co_return kept;
}

Part<bool> FitSequenceRun::State::run_everything() {
    // Every term of the plan, those of a group that failed included: with the whole model free it may pass. What the data did
    // not tell stays held until the end, and so do the cell of a phase they do not show, a tensor that is not physical and
    // the widths that left a peak without one.
    const auto of_the_end = [](const std::string& rule) { return rule == "undetermined" || rule == "engine_refusal" || rule == "physical_check:adp_tensor"; };
    std::vector<std::string> all;
    for (const auto& stage : plan.stages)
        for (const auto& path : stage.paths) {
            const auto rule = hold_rule.find(path);
            if (rule == hold_rule.end() || (!of_the_end(rule->second) && (rule->second != "phase_not_seen" || !waits(path)))) all.push_back(path);
        }
    // The scale of a phase the data still do not show stays at zero there and is asked at the end.
    std::map<std::string, std::pair<std::string, double>> absent_scales;
    if (!plan.from_selection)
        for (const auto& entry : parameter_entries(*accepted))
            if (entry.parameter && phase_scale(entry) && unseen.contains(entry.row_label) && !seen(entry.row_label, *accepted, accepted_free) &&
                (contains(all, entry.path) || accepted_free.contains(entry.path)))
                absent_scales[entry.path] = {"phase_not_seen", 0.0};
    std::erase_if(all, [&](const auto& path) { return absent_scales.contains(path); });
    if (all.empty()) co_return true;
    // With ticked boxes everything together was the first fit, which failed: only what is missing is asked again.
    if (!plan.from_selection && (co_await fit_each({.name = "everything", .paths = all, .holding = absent_scales, .whole = true})).failure.empty()) co_return true;
    // Back to the last good state: the groups come back one by one.
    for (FitSequenceStage stage : plan.stages) {
        if (stopped || !stage.skipped.empty()) continue;
        const auto gone = [&](const std::string& path) { return !contains(all, path) || accepted_free.contains(path); };
        std::erase_if(stage.paths, gone);
        for (auto& half : stage.parts) std::erase_if(half, gone);
        if (!stage.paths.empty()) co_await run_group(std::move(stage), true);
    }
    co_return false;
}

std::string FitSequenceRun::State::effect_test(const TriedEffect& effect, const std::vector<std::string>& paths, Project& fitted,
                                               FitSequenceStageOutcome& row) const {
    const bool powder = effect.kinds != kSingleCrystal;
    const double factor = powder ? neighbour_factor(fitted) : 1.0;
    bool told = false, apart = false, possible = true, sure = false;
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !contains(paths, entry.path)) continue;
        const double su = entry.parameter->uncertainty.get().number().value_or(0.0) * factor;
        const double away = entry.parameter->value.get() - no_effect(entry.path);
        const double sizes = su > 0 ? away / su : 0.0;
        apart = apart || std::abs(sizes) >= effect.sizes;
        sure = sure || std::abs(sizes) > effect.sizes;
        // An orientation is one on either side of 1.
        if (entry.category == "preferred_orientation") {
            told = told || (std::abs(sizes) > effect.sizes && std::abs(away) >= effect.least);
            continue;
        }
        told = told || (sizes > effect.sizes && away >= effect.least);
        // Below zero is no effect at all; roughness has a range of its own.
        if (sizes < -effect.sizes || outside_surface_roughness_range(entry.name, entry.parameter->value.get())) possible = false;
    }
    std::size_t reflections = 0;
    for (const auto* bank : fitted_experiments(fitted)) reflections += powder ? bank->refln.d_spacing.size() : 0;
    const auto structure = static_cast<std::size_t>(std::ranges::count_if(accepted_free, [](const auto& path) { return path.starts_with("structures["); }));
    const std::size_t points = accepted_result ? static_cast<std::size_t>(accepted_result->n_points_fitted) : 0;
    const std::size_t counted = powder ? reflections : points;
    if (counted > structure + paths.size() && accepted_wss > 0) {
        row.f_count = static_cast<int>(counted - structure - paths.size());
        const double fall = row.chi_square_before / row.chi_square_after - 1.0;
        row.f_value = std::max(0.0, fall) * static_cast<double>(*row.f_count) / static_cast<double>(paths.size());
    }
    if (!possible) return "value_not_physical";
    if (effect.asked_by_negative) {
        auto free = accepted_free;
        if (!apart) return "no_real_improvement:uncertain";
        return displacement_below_zero(fitted, free, effect.sizes) ? "no_real_improvement:below_zero" : "";
    }
    return told ? "" : sure ? "no_real_improvement:small" : "no_real_improvement:uncertain";
}

Part<std::string> FitSequenceRun::State::try_effects() {
    std::string last;
    for (const auto& effect : kTriedEffects) {
        if (effect.category == "preferred_orientation") {
            last = co_await try_orientation(effect);
            continue;
        }
        if (effect.asked_by_negative && !displacement_below_zero(*accepted, accepted_free, effect.sizes)) continue;
        const std::size_t count = effect.each ? accepted->experiments.size() : 1;
        for (std::size_t index = 0; index < count && !stopped && !cancelled(); ++index) {
            Project with(*accepted);
            std::vector<std::string> paths;
            for (std::size_t i = 0; i < with.experiments.size(); ++i) {
                auto& experiment = *with.experiments[i];
                if (experiment.calculation_only || (effect.each && i != index) || (kind_of(experiment) & effect.kinds) == 0) continue;
                const auto added = switch_on(with, experiment, effect);
                paths.insert(paths.end(), added.begin(), added.end());
            }
            if (paths.empty()) continue;
            take_paths(with, paths);
            const Project before(with);
            // An extinction with several coefficients can come out below zero in some direction: then those off the diagonal stay
            // at zero, and then each that is below zero itself.
            for (bool diagonal = false; !paths.empty() && !stopped && !cancelled();) {
                Project from(before);
                const auto earlier = trial;
                last = (co_await fit_group({.name = std::string(effect.name), .paths = paths, .with = accepted_free, .needed = effect.f, .holds = false, .whole = true, .begins = &from, .effect = &effect})).failure;
                if (last.empty() || effect.category != "extinction" || !trial || trial == earlier) break;
                const auto values = values_of(const_cast<Project&>(*trial));
                const auto terms = paths.size();
                std::erase_if(paths, [&](const std::string& path) {
                    const bool off = path.ends_with("_12") || path.ends_with("_13") || path.ends_with("_23");
                    return diagonal ? values.at(path) <= 0 : off;
                });
                if (paths.size() == terms && !std::exchange(diagonal, true)) std::erase_if(paths, [&](const std::string& path) { return values.at(path) <= 0; });
                diagonal = true;
                if (paths.size() == terms) break;
            }
        }
    }
    co_return last;
}

// The parameters of a correction that is switched on have a path, a start and a dataset as the project's own have.
void FitSequenceRun::State::take_paths(Project& with, const std::vector<std::string>& paths) {
    for (auto& entry : parameter_entries(with))
        if (contains(paths, entry.path)) {
            path_of[edi_name_of(entry)] = entry.path;
            starts.emplace(entry.path, no_effect(entry.path));
            if (mode == "independent") owner_of[entry.path] = entry.block_name;
        }
}

Part<std::string> FitSequenceRun::State::try_orientation(const TriedEffect& effect) {
    std::string last;
    for (std::size_t index = 0; index < accepted->experiments.size(); ++index) {
        const auto& bank = *accepted->experiments[index];
        if (bank.calculation_only || !bank.data || (kind_of(bank) & effect.kinds) == 0) continue;
        std::vector<std::string> phases;
        for (const auto& link : bank.linked_structures) phases.push_back(link->structure_id.value());
        for (const auto& phase : phases) {
            if (stopped || cancelled()) co_return last;
            const auto structure = std::ranges::find_if(accepted->structures, [&](const auto& item) {
                return datablock_key(item->name.value(), "structure") == datablock_key(phase, "structure");
            });
            // In a cubic phase no test tells a true one from a false one, and a weak phase tells none.
            if (structure == accepted->structures.end() || extracts_intensities(**structure) || tied(phase) || !seen(phase, *accepted, accepted_free)) continue;
            const auto system = crystal_system_name((*structure)->space_group);
            if (system == "cubic" || std::ranges::any_of(accepted->experiments[index]->preferred_orientation, [&](const auto& row) { return row->structure_id.value() == phase; })) continue;
            std::vector<std::array<int, 3>> axes{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
            if (system == "tetragonal" || system == "hexagonal" || system == "trigonal") axes.erase(axes.begin() + 1);
            const Project before(*accepted);
            const auto free = accepted_free;
            for (const auto& axis : axes) {
                if (stopped || cancelled()) co_return last;
                Project with(before);
                auto row = std::make_shared<PrefOrient>();
                row->structure_id = phase;
                row->index_h = axis[0];
                row->index_k = axis[1];
                row->index_l = axis[2];
                with.experiments[index]->preferred_orientation.push_back(row);
                std::vector<std::string> paths;
                for (const auto& entry : parameter_entries(with))
                    if (entry.parameter == &row->march_r) paths.push_back(entry.path);
                take_paths(with, paths);
                last = (co_await fit_group({.name = std::string(effect.name), .paths = paths, .with = free, .needed = effect.f, .holds = false, .whole = true, .begins = &with, .effect = &effect})).failure;
                if (orientation_helps) co_return last;
            }
        }
    }
    co_return last;
}

// The holds the end asks again: what was held while others were still wrong.
static bool asked_again(const std::string& rule) {
    return rule == "undetermined" || rule == "negative" || rule == "engine_refusal" || rule.starts_with("physical_check:");
}

Part<bool> FitSequenceRun::State::judge_end() {
    // A term is undetermined when the fit is as good without it, and that was asked while others still changed. The terms held
    // as that are freed once more from the final result, but for those its own fit held and asked. In two halves when they
    // cannot be fitted together, they stay free where that lowers the fit by more than the test allows.
    // A phase held as not seen is asked first: by its scale alone, then with its cell and atoms, as a cell far off takes the
    // scale from a phase that is there. They stay only when the phase is seen then.
    std::vector<std::string> weak, below_zero, without_width, tensors, scales;
    for (const auto& [path, rule] : hold_rule)
        if (rule == "phase_not_seen" && path.ends_with(".scale") && !accepted_free.contains(path)) scales.push_back(path);
    if (!scales.empty()) co_await fit_group({.name = "weak_terms", .paths = scales, .with = accepted_free, .needed = kTold, .holds = false, .whole = true});
    const auto waiting_phases = unseen;
    for (const auto& phase : waiting_phases) {
        // One that follows another of them is asked with that one.
        if (std::ranges::any_of(waiting_phases, [&](const auto& other) { return follows(phase, other); })) continue;
        std::vector<std::string> terms;
        for (const auto& entry : parameter_entries(*accepted))
            if (const auto rule = hold_rule.find(entry.path); !phase_scale(entry) && (phase_of(entry) == phase || follows(phase_of(entry), phase)) && rule != hold_rule.end() && rule->second == "phase_not_seen")
                terms.push_back(entry.path);
        if (!terms.empty() && !absent(*accepted, phase) && !stopped)
            co_await fit_group({.name = "weak_terms", .paths = std::move(terms), .with = accepted_free, .needed = kTold, .phase = phase, .whole = true});
    }
    for (const auto& [path, rule] : hold_rule)
        if (rule == "phase_not_seen" && !path.ends_with(".scale") && !accepted_free.contains(path) && !waits(path)) weak.push_back(path);
    for (const auto& [path, rule] : hold_rule)
        // A width the last fit took below zero was held on its way, and so were those held for a peak without a width and a
        // tensor that was not physical. Of what that fit held itself only these are asked again, each kind by itself, as the
        // same may well happen again.
        if (asked_again(rule) && !accepted_free.contains(path)) {
            if (!held_last.contains(path)) weak.push_back(path);
            else if (rule == "negative") below_zero.push_back(path);
            else if (rule == "engine_refusal") without_width.push_back(path);
            else if (rule == "physical_check:adp_tensor") tensors.push_back(path);
        }
    const double before = accepted_result->reduced_chi_square;
    std::string last;
    orientation_helps = false;
    if (!plan.from_selection) last = co_await try_effects();
    const auto free_again = [&](std::vector<std::string> paths, double needed = kTold) {
        return fit_group({.name = "weak_terms", .paths = std::move(paths), .with = accepted_free, .needed = needed, .whole = true});
    };
    // All of them together, and in halves when they cannot be fitted together.
    const auto ask_again = [&](const std::vector<std::string>& paths, double needed = kTold) -> Part<std::string> {
        std::string why = paths.empty() ? last : (co_await free_again(paths, needed)).failure;
        if (paths.size() < 2 || why.empty() || why == "not_lower") co_return why;
        auto middle = paths.begin() + static_cast<std::ptrdiff_t>(paths.size() / 2);
        // The terms of one tensor stay together.
        const auto inside = [&] { return middle != paths.begin() && middle != paths.end() && !tensor_of(*middle).first.empty() && tensor_of(*middle).first == tensor_of(*std::prev(middle)).first; };
        while (inside()) ++middle;
        if (middle == paths.end())
            for (--middle; inside();) --middle;
        for (const auto& half : {std::vector<std::string>(paths.begin(), middle), std::vector<std::string>(middle, paths.end())})
            if (!stopped && !half.empty()) why = (co_await free_again(half, needed)).failure;
        co_return why;
    };
    // A zero offset need not lower the fit: it stays unless the fit cannot tell it from the others or does not end with it.
    // One that a fit with others left out because it did not end is asked once by itself: the reason may be another dataset's.
    std::set<std::string> asked_alone;
    const auto ask_offsets = [&]() -> Part<bool> {
        std::vector<std::string> offsets;
        std::ranges::copy_if(weak, std::back_inserter(offsets), zero_offset_path);
        std::erase_if(weak, zero_offset_path);
        if (!offsets.empty() && !stopped) last = co_await ask_again(offsets, 0);
        for (const auto& path : std::set<std::string>(offsets_unfinished))
            if (!stopped && !cancelled() && !accepted_free.contains(path) && !waits(path) && asked_alone.insert(path).second)
                last = (co_await free_again({path}, 0)).failure;
        co_return true;
    };
    co_await ask_offsets();
    if (!stopped) last = co_await ask_again(weak);
    for (auto* paths : {&without_width, &tensors, &below_zero}) {
        std::erase_if(*paths, [&](const auto& path) { return accepted_free.contains(path); });
        if (!stopped) last = co_await ask_again(*paths);
    }
    // Those a group gave back only for the terms it held at zero. No fit spoke against them, so they need not lower the end:
    // a term may start at its best value.
    std::vector<std::string> others;
    std::ranges::copy_if(given_back, std::back_inserter(others), [&](const auto& path) { return !accepted_free.contains(path) && !hold_rule.contains(path) && !waits(path); });
    if (!others.empty() && !stopped) last = co_await ask_again(others, 0);
    // What a question lowered may have been what the others were held for: every term still held is asked once more then,
    // those the last fit held itself too.
    if (!stopped && accepted_result->reduced_chi_square < before) {
        weak.clear();
        for (const auto& [path, rule] : hold_rule)
            if (asked_again(rule) && !accepted_free.contains(path)) weak.push_back(path);
        co_await ask_offsets();
        // All of them together may have been fitted already, and what they gain over the end that is kept now is known then.
        auto all = accepted_free;
        all.insert(weak.begin(), weak.end());
        const auto known = refused_ends.find(all);
        if (!stopped && (known == refused_ends.end() || accepted_wss - known->second > kTold * static_cast<double>(weak.size()) * accepted_result->reduced_chi_square))
            last = co_await ask_again(weak);
    }
    // The kept result once more with one of its terms at `value`, which stays while the test allows it.
    const auto fit_without = [&](const std::string& path, const std::string& rule, double value) {
        return fit_group({.name = "weak_terms", .with = accepted_free, .holding = {{path, {rule, value}}}, .holds = false, .whole = true});
    };
    // Two terms the fit can hardly tell apart are no reason to refuse it. One that the model may do without is held when the
    // fit is as good without it, the less determined of the two; else both stay and the report names the pair. A displacement
    // within two of its s.u. below zero is asked the same of zero. Any other keeps its value, and the report warns of it.
    std::set<std::string> asked;
    while (!stopped && !cancelled()) {
        std::string path, rule;
        double value = 0;
        std::map<std::string, double> near;  // how far a term is from where it would be held, in units of its s.u.
        double least = kDetermined;
        for (const auto& entry : parameter_entries(*accepted)) {
            if (!entry.parameter || !accepted_free.contains(entry.path) || asked.contains(entry.path)) continue;
            const double at = entry.parameter->value.get(), su = entry.parameter->uncertainty.get().number().value_or(0.0);
            if (!(su > 0)) continue;
            if (may_be_absent(entry.path)) near[entry.path] = std::abs(at - held_value(entry.path, "correlated")) / su;
            if (isotropic_displacement(entry) && at < 0 && -at / su < least) {
                least = -at / su;
                path = entry.path;
                rule = "undetermined";
            }
        }
        double strongest = kSamePair;
        for (const auto& pair : accepted_pairs) {
            if (pair.one_limit || !(std::abs(pair.correlation) > strongest)) continue;
            // One many of its s.u. away cannot go: its s.u. has the correlation in it.
            const auto away = [&](const std::string& term) { return near.contains(term) ? near.at(term) : kNear; };
            if (std::min(away(pair.first), away(pair.second)) >= kNear) continue;
            strongest = std::abs(pair.correlation);
            path = away(pair.first) <= away(pair.second) ? pair.first : pair.second;
            rule = "correlated";
            value = held_value(path, rule);
        }
        if (path.empty()) break;
        asked.insert(path);
        last = (co_await fit_without(path, rule, value)).failure;
        // The end has moved: what was refused before may go now.
        if (last.empty()) asked.clear();
    }
    // A pseudo-Voigt mixing that is not physical is asked once more without its slope, then at the nearest limit.
    for (const auto& far : mixing_outside(*accepted, accepted_free)) {
        const std::string& bank = far.first;
        const auto term = [&](std::string_view name) {
            for (const auto& entry : parameter_entries(*accepted))
                if (entry.parameter && entry.name == name && entry.block_name == bank) return std::pair(entry.path, entry.parameter->value.get());
            return std::pair(std::string(), 0.0);
        };
        const auto outside = [&] { return mixing_outside(*accepted, accepted_free).contains(bank); };
        const auto ask = [&](const std::string& path, double value) { return fit_without(path, "mixing_outside", value); };
        if (const auto slope = term("mixing_eta_1"); accepted_free.contains(slope.first) && !stopped) last = (co_await ask(slope.first, 0)).failure;
        const auto level = term("mixing_eta_0");
        const double from = accepted_result->reduced_chi_square;
        if (outside() && term("mixing_eta_1").second == 0 && accepted_free.contains(level.first) && !stopped)
            last = (co_await ask(level.first, level.second > 0.5 ? 1 : 0)).failure;
        // Held there the fit may have come from far off, where the mixing meant nothing: it is asked once more then.
        if (!stopped && !accepted_free.contains(level.first) && accepted_result->reduced_chi_square < from * (1 - kOtherEnd)) last = (co_await free_again({level.first})).failure;
    }
    // The last fit shown was undone: the kept result is the end, and nothing else is left to try.
    if (!last.empty() && !stopped) {
        FitSequenceStageOutcome same;
        same.name = "weak_terms";
        same.status = "skipped";
        same.reason = "same_selection";
        same.chi_square_before = accepted_result->reduced_chi_square;
        report.stages.push_back(std::move(same));
    }
    co_return true;
}

std::set<std::string> FitSequenceRun::State::free_at_end() const {
    if (any_accepted) return accepted_free;
    std::set<std::string> asked;
    for (const auto& stage : plan.stages) asked.insert(stage.paths.begin(), stage.paths.end());
    return asked;
}

std::vector<FitSequenceRun::State::Impossible> FitSequenceRun::State::impossible_values(bool every) {
    const auto varied = free_at_end();
    std::vector<Impossible> found;
    const auto to_hold = [&] { return !every && std::ranges::any_of(found, [&](const auto& row) { return !cannot_hold.contains(row.path); }); };
    std::map<std::string, ParameterEntry> free;
    const auto add = [&](const ParameterEntry& entry, double limit, const std::string& rule = "negative", std::string because = {}) {
        auto su = entry.parameter->uncertainty.get().number();
        // A value the run left as it was has the s.u. of the project.
        if (const auto start = starts.find(entry.path); !su && start != starts.end() && start->second == entry.parameter->value.get())
            for (const auto& given : parameter_entries(*origin))
                if (given.path == entry.path && given.parameter) su = given.parameter->uncertainty.get().number();
        if (su && !(std::isfinite(*su) && *su > 0)) su.reset();
        found.push_back({entry.path, edi_name_of(entry), entry.parameter->value.get(), limit, su, isotropic_displacement(entry), {}, rule, std::move(because)});
        found.back().dataset = entry.block_name;
        if (found.back().displacement)
            for (auto& warning : negative_displacements(*accepted, {entry.path}, false))
                if (warning.path == entry.path) found.back().atoms = std::move(warning.atoms);
        const auto& row = found.back();
        std::string name = row.name;
        if (row.displacement && !row.atoms.empty()) {
            name = given_as_u(*accepted, entry.parameter) ? "U of " : "B of ";
            for (std::size_t i = 0; i < row.atoms.size(); ++i) name += (i == 0 ? "" : i + 1 == row.atoms.size() ? " and " : ", ") + row.atoms[i];
            name += " in " + entry.block_name;
        }
        found.back().what = name + " is " + (su ? value_su_text(row.value, *su, accepted->su_rule) : undetermined_text(row.value));
    };
    const auto entries = parameter_entries(*accepted);
    for (const auto& entry : entries) {
        if (!entry.parameter || entry.parameter->dependence != Dependence::Independent) continue;
        const bool fitted = varied.contains(entry.path);
        if (fitted) free.emplace(entry.path, entry);
        // What the user holds is the user's.
        if (!fitted && ((!hold_rule.contains(entry.path) && !left_by_stage.contains(entry.path)) || contains(options.fixed, entry.path))) continue;
        if (entry.parameter->value.get() < 0 && (isotropic_displacement(entry) || lorentzian(entry.path) || phase_scale(entry))) add(entry, 0.0);
    }
    if (to_hold()) return found;
    // A pseudo-Voigt share outside 0 to 1 touches its limit at the end of the range where it is farthest outside. Where no such
    // fit can be made its slope goes to 0, then the constant term to the limit.
    for (const auto& far : mixing_outside(*accepted, varied, 1e-9, &touching)) {
        const ParameterEntry *slope = nullptr, *level = nullptr;
        for (const auto& [path, entry] : free)
            if (entry.block_name == far.first) {
                if (entry.name == "mixing_eta_1") slope = &entry;
                if (entry.name == "mixing_eta_0") level = &entry;
            }
        const auto& [bank, mixing] = far;
        if (!every && given_up.contains({bank, false})) continue;
        const auto shown = [](double share) { return display_text("peak_profile.mixing_eta_0", share); };
        const auto angle = [](double x) { return display_text("refln.two_theta", x) + "°"; };
        const auto outside = [](double share) { return std::max(-share, share - 1.0); };
        const bool low = outside(mixing.at_low) > outside(mixing.at_high);
        const double x = low ? mixing.low : mixing.high, share = low ? mixing.at_low : mixing.at_high, limit = share < 0.5 ? 0.0 : 1.0;
        const std::string name = "The pseudo-Voigt mixing of " + bank;
        const std::string said = name + " is held at " + (limit == 0 ? "0" : "1") + " at " + angle(x) + ": fitted it would be " + shown(share) + " there, outside 0 to 1.";
        const auto held = [&](const ParameterEntry& entry, double value, std::string sentence) {
            add(entry, value, "mixing_outside");
            found.back().bank = bank;
            found.back().what = sentence.empty() ? "" : "the pseudo-Voigt mixing of " + bank + " is " + shown(share) + " at " + angle(x);
            found.back().said = std::move(sentence);
        };
        const auto touched = touching.find(bank);
        const auto level_entry = std::ranges::find_if(entries, [&](const auto& entry) { return entry.parameter && entry.block_name == bank && entry.name == "mixing_eta_0"; });
        const auto value = [](const ParameterEntry& entry) { return entry.parameter->value.get(); };
        if (slope && touched != touching.end()) {
            // The other end leaves the limits too: both ends are held, or the share is the same everywhere.
            const auto& first = touched->second;
            const bool line = !not_touching.contains(bank) && std::abs(x - first.two_theta) > 0;
            const double steep = line ? (limit - first.limit) / (x - first.two_theta) : 0.0;
            if (level_entry != entries.end()) held(*level_entry, first.limit - steep * first.two_theta, line ? said : name + " is held at " + (first.limit == 0 ? "0" : "1") + " everywhere.");
            held(*slope, steep, "");
        } else if (slope && not_touching.contains(bank)) {
            add(*slope, 0.0, "mixing_outside", "the pseudo-Voigt mixing would be " + shown(share) + " at " + angle(x) + ", outside 0 to 1");
            found.back().what = "the pseudo-Voigt mixing of " + bank + " is " + shown(share) + " at " + angle(x);
        } else if (slope && level && x > 0) {
            held(*level, limit - x * value(*slope), said);
            found.back().touching = Touching{bank, level->path, slope->path, x, limit};
        } else if (slope && x > 0 && level_entry != entries.end()) {
            held(*slope, (limit - value(*level_entry)) / x, said);
        } else if (level) {
            const auto other = std::ranges::find_if(entries, [&](const auto& entry) { return entry.parameter && entry.block_name == bank && entry.name == "mixing_eta_1"; });
            held(*level, std::clamp(limit - (other == entries.end() ? 0.0 : x * value(*other)), 0.0, 1.0), said);
        }
    }
    if (to_hold()) return found;
    // Where a Gaussian width is not above zero, the constant term follows the others so that the smallest just is. Where no such
    // fit can be made the term the fit knows least goes, the constant one never; of two alike the first, and without a fit
    // for that the next one.
    std::map<std::string, Narrowest> narrowest;
    const auto cannot_hold_constant = [&](const std::string& bank) {
        return std::ranges::any_of(entries, [&](const auto& entry) {
            return entry.block_name == bank && (entry.name == "broad_gauss_w" || entry.name == "broad_gauss_sigma_0") && cannot_hold.contains(entry.path);
        });
    };
    if (!every) tie_start.reset();
    for (const auto& failure : physical_failures(*accepted, *accepted, true, true, false, &varied, &narrowest)) {
        const auto at = failure.find(" bank:"), end = failure.find(" phase:");
        if (!failure.starts_with("width_gauss:") || at == std::string::npos || end == std::string::npos) continue;
        const std::string bank = failure.substr(at + 6, end - at - 6);
        if (!every && given_up.contains({bank, true})) continue;
        if (!every && !not_tied.contains(bank)) {
            if (std::ranges::any_of(found, [&](const auto& row) { return row.touching && row.touching->width && row.touching->bank == bank; })) continue;
            const bool tied = touching.contains(Touching::width_key(bank));
            const auto smallest = narrowest.find(bank);
            const auto ties = smallest == narrowest.end() || width_ties[bank] >= kWidthTies || cannot_hold_constant(bank) ? std::vector<Touching>{} : next_width_tie(bank, free, varied, smallest->second);
            if (!ties.empty()) {
                for (const auto& tie : ties) {
                    const auto entry = std::ranges::find(entries, tie.level, &ParameterEntry::path);
                    add(*entry, tie.start, "physical_check:width_gauss");
                    auto& row = found.back();
                    row.what = tie.second ? "" : "a peak width of " + bank + " is not above zero";
                    row.said = "The smallest peak width of " + bank + " is held just above zero, " +
                               "at a d-spacing of " + display_text("refln.d_spacing", tie.two_theta) +
                               " Å: fitted, its square would be below zero there.";
                    row.touching = tie;
                }
                continue;
            }
            // Tied before and outside again: it goes back to where it was, then the terms are asked one by one.
            if (tied) continue;
        }
        const ParameterEntry* least = nullptr;
        double known = std::numeric_limits<double>::infinity();
        for (const auto& [path, entry] : free) {
            if (entry.block_name != bank || !entry.name.starts_with("broad_gauss_") || entry.name == "broad_gauss_w" || entry.name == "broad_gauss_sigma_0" || (!every && cannot_hold.contains(path))) continue;
            const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
            const double sizes = su > 0 ? std::abs(entry.parameter->value.get()) / su : 0.0;
            if (sizes < known * 0.9) {
                known = sizes;
                least = &entry;
            }
        }
        if (least && std::ranges::none_of(found, [&](const auto& row) { return row.path == least->path; })) {
            add(*least, 0.0, "physical_check:width_gauss", "a peak width of " + bank + " would not be above zero");
            found.back().what = "a peak width of " + bank + " is not above zero";
        } else if (!least && every && std::ranges::none_of(found, [&](const auto& row) { return row.path.empty() && row.bank == bank; })) {
            found.emplace_back().bank = bank;
            found.back().dataset = bank;
        }
    }
    return found;
}

std::vector<Touching> FitSequenceRun::State::next_width_tie(const std::string& bank, const std::map<std::string, ParameterEntry>& free, const std::set<std::string>& varied, const Narrowest& at) {
    auto& places = width_places[bank];
    const auto tied = touching.find(Touching::width_key(bank));
    if (tied == touching.end() || places.empty()) return width_tie(*accepted, bank, free, places = {at});
    if (places.size() > 1) {
        // Tied at two places and smaller at a third: that one and the nearer of the two.
        const bool first = std::abs(places.front().d - at.d) < std::abs(places.back().d - at.d);
        return width_tie(*accepted, bank, free, places = {first ? places.front() : places.back(), at});
    }
    auto& ends = width_ends[bank];
    WidthEnd last{.terms = {}, .tied = places.front().d, .smallest = at.d};
    for (const auto& [path, factor] : tied->second.more)
        if (const auto entry = free.find(path); entry != free.end()) last.terms[path] = entry->second.parameter->value.get();
    const auto past = [](const WidthEnd& end) { return end.smallest - end.tied; };
    const auto other = std::find_if(ends.rbegin(), ends.rend(), [&](const auto& end) { return past(end) * past(last) < 0 && end.terms.size() == last.terms.size(); });
    std::vector<Narrowest> to_tie{at};
    if (other != ends.rend()) {
        const double share = std::abs(past(last)) / (std::abs(past(last)) + std::abs(past(*other)));
        if (!tie_start) tie_start = std::make_unique<Project>(*accepted);
        for (auto& entry : parameter_entries(*tie_start))
            if (const auto now = last.terms.find(entry.path); entry.parameter && now != last.terms.end())
                if (const auto then = other->terms.find(entry.path); then != other->terms.end()) entry.parameter->value = now->second + share * (then->second - now->second);
        complete_relations(*tie_start);
        std::map<std::string, Narrowest> narrowest;
        (void)physical_failures(*tie_start, *tie_start, true, true, false, &varied, &narrowest);
        const auto between = narrowest.find(bank);
        if (between != narrowest.end() && ends.size() < kSwings && !between->second.same(at) && !between->second.same(places.front())) to_tie = {between->second};
        else to_tie = {places.front(), at};
    }
    ends.push_back(std::move(last));
    places = std::move(to_tie);
    auto ties = width_tie(tie_start ? *tie_start : *accepted, bank, free, places);
    if (ties.empty() && places.size() > 1) ties = width_tie(*accepted, bank, free, places = {at});
    return ties;
}

std::vector<Touching> FitSequenceRun::State::width_tie(Project& from, const std::string& bank, const std::map<std::string, ParameterEntry>& free, const std::vector<Narrowest>& places) const {
    // The squared width is linear in its terms: what one of each adds there is read from the model itself, whatever its units.
    Project copy(from);
    const auto terms = parameter_entries(copy);
    const auto constant = std::ranges::find_if(terms, [&](const auto& entry) {
        return entry.parameter && entry.block_name == bank && (entry.name == "broad_gauss_w" || entry.name == "broad_gauss_sigma_0") && !entry.parameter->fit_method_idle &&
               entry.parameter->dependence == Dependence::Independent && !contains(options.fixed, entry.path) &&
               (free.contains(entry.path) || hold_rule.contains(entry.path) || left_by_stage.contains(entry.path));
    });
    const auto experiment = std::ranges::find_if(copy.experiments, [&](const auto& item) { return item->name.value() == bank; });
    if (constant == terms.end() || experiment == copy.experiments.end()) return {};
    const auto followed = touching.find(Touching{.bank = bank, .level = {}, .slope = {}, .width = true, .second = true}.key());
    try {
        std::vector<Touching> ties;
        for (const auto& at : places) {
            if (!(at.widest > 0)) return {};
            const auto width = [&] {
                const auto widths = reflection_widths(copy, **experiment, at.phase, {at.hkl}, {at.d});
                return widths.empty() ? std::numeric_limits<double>::quiet_NaN() : at.second ? widths.front().second_gauss : widths.front().gauss;
            };
            const double here = width();
            const auto adds = [&](Parameter& parameter) {
                const double was = parameter.value.get(), by = std::max(std::abs(was), 1e-3);
                parameter.value = was + by;
                complete_relations(copy);
                const double there = width();
                parameter.value = was;
                complete_relations(copy);
                return (there - here) / by;
            };
            const double level = adds(*constant->parameter);
            if (!(std::isfinite(here) && level > 0)) return {};
            const double start = constant->parameter->value.get() + (kNarrowest * at.widest - here) / level;
            Touching tie{.bank = bank, .level = constant->path, .slope = {}, .two_theta = at.d, .limit = start, .width = true, .start = start};
            for (const auto& entry : terms) {
                const bool is_tied = followed != touching.end() && followed->second.level == entry.path;
                if (!entry.parameter || (!free.contains(entry.path) && !is_tied) || entry.path == constant->path || entry.block_name != bank || !entry.name.starts_with("broad_gauss_")) continue;
                const double factor = adds(*entry.parameter) / level;
                if (!std::isfinite(factor)) return {};
                if (factor == 0) continue;
                tie.more[entry.path] = factor;
                tie.limit += factor * entry.parameter->value.get();
            }
            ties.push_back(std::move(tie));
        }
        if (ties.size() < 2) return ties;
        // Both hold where the second term makes up for the difference of the two; the constant one follows it.
        const auto& one = ties.front();
        const auto apart = [&](const std::string& path) {
            const auto of = [&](const Touching& tie) { const auto at = tie.more.find(path); return at == tie.more.end() ? 0.0 : at->second; };
            return of(one) - of(ties.back());
        };
        const ParameterEntry* term = nullptr;
        for (const auto& entry : terms)
            if (one.more.contains(entry.path) && apart(entry.path) != 0 && (!term || entry.name == "broad_gauss_v" || entry.name == "broad_gauss_sigma_1")) term = &entry;
        if (!term) return {};
        const double by = apart(term->path);
        Touching two{.bank = bank, .level = term->path, .slope = {}, .two_theta = ties.back().two_theta, .limit = (one.limit - ties.back().limit) / by, .width = true, .second = true};
        two.start = two.limit;
        for (const auto& entry : terms) {
            if (!one.more.contains(entry.path) || entry.path == term->path || apart(entry.path) == 0) continue;
            two.more[entry.path] = apart(entry.path) / by;
            two.start -= two.more[entry.path] * entry.parameter->value.get();
        }
        ties.front().start -= one.more.at(term->path) * (two.start - term->parameter->value.get());
        ties.back() = std::move(two);
        return ties;
    } catch (const std::exception&) {
        return {};  // no width there to start from
    }
}

std::optional<FitSequenceRun::State::Shape> FitSequenceRun::State::shape_of(const Impossible& row) {
    if (row.rule == "mixing_outside") return Shape{row.dataset, false};
    if (row.path.empty() || row.rule == "physical_check:width_gauss") return Shape{row.dataset, true};
    return std::nullopt;
}

FitSequenceRun::State::BeforeHolds FitSequenceRun::State::before_holds() const {
    return {.shapes = {}, .kept = {static_cast<const KeptTerms&>(*this), nullptr}, .touching = touching, .not_touching = not_touching,
            .cannot_hold = cannot_hold, .held_impossible = held_impossible, .physical_cost = physical_cost, .chi_square_impossible = chi_square_impossible, .rows = report.stages.size()};
}

bool FitSequenceRun::State::undo_holds(std::vector<BeforeHolds>& rounds) {
    std::set<Shape> outside;
    for (const auto& row : impossible_values(true))
        if (auto shape = shape_of(row)) outside.insert(*std::move(shape));
    const auto left = [&](const Shape& shape) { return outside.contains(shape); };
    const auto first = std::ranges::find_if(rounds, [&](const auto& round) { return std::ranges::any_of(round.shapes, left); });
    if (first == rounds.end()) return false;
    // The holds made since that did their work are made again: without a fit left for them they stay, and so do the others.
    const bool others = std::any_of(held_impossible.begin() + static_cast<std::ptrdiff_t>(first->held_impossible.size()), held_impossible.end(), [&](const auto& row) {
        const auto shape = shape_of(row);
        return !shape || !left(*shape);
    });
    if (others && run_fits >= kRunFits) return false;
    std::set<Shape> held;
    for (auto round = first; round != rounds.end(); ++round) held.insert(round->shapes.begin(), round->shapes.end());
    for (const auto& shape : outside)
        if (shape.width && held.contains(shape) && !not_tied.contains(shape.dataset) && touching.contains(Touching::width_key(shape.dataset))) not_tied.insert(shape.dataset);
        else given_up[shape] = held.contains(shape);
    for (std::size_t at = first->rows; at < report.stages.size(); ++at)
        if (report.stages[at].status == "accepted" || report.stages[at].status == "reduced") not_taken(report.stages[at], "value_not_physical");
    static_cast<KeptResult&>(*this) = std::move(first->kept);
    touching = std::move(first->touching);
    not_touching = std::move(first->not_touching);
    cannot_hold = std::move(first->cannot_hold);
    held_impossible = std::move(first->held_impossible);
    physical_cost = std::move(first->physical_cost);
    chi_square_impossible = first->chi_square_impossible;
    rounds.erase(first, rounds.end());
    trial_kept = false;
    made.clear();
    return true;
}

// A hold that leaves its peak shape outside costs the fit and gives nothing for it: it is undone.
Part<bool> FitSequenceRun::State::end_physical() {
    still_impossible.clear();
    cannot_hold.clear();
    given_up.clear();
    width_ties.clear();
    width_ends.clear();
    width_places.clear();
    tie_start.reset();
    not_tied.clear();
    std::vector<BeforeHolds> rounds;
    // Values the fits had before are no reason not to ask again.
    made.clear();
    for (;;) {
        co_await hold_impossible(rounds);
        if (stopped || cancelled() || !undo_holds(rounds)) break;
        // The first fit kept at all was the one with the hold: the terms are fitted without it instead.
        if (!any_accepted) {
            GroupAsk ask{.name = "physical_values", .with = free_at_end(), .whole = true};
            ask.physical = true;
            co_await fit_group(std::move(ask));
        }
    }
    if (!stopped && !cancelled()) still_impossible = impossible_values(true);
    for (auto& [bank, cost] : physical_cost) cost = std::max(cost, 0.0);
    co_return !stopped;
}

Part<bool> FitSequenceRun::State::hold_impossible(std::vector<BeforeHolds>& rounds) {
    const auto sums = [this] {
        std::map<std::string, double> of{{std::string(), accepted_result ? accepted_wss : start_wss}};
        for (const auto& [bank, metric] : bank_state) of[bank] = metric.chi_square;
        return of;
    };
    while (!stopped && !cancelled()) {
        auto wrong = impossible_values();
        std::erase_if(wrong, [&](const auto& row) { return cannot_hold.contains(row.path); });
        if (wrong.empty()) break;
        const auto before = sums();
        const double chi_square = accepted_result ? accepted_result->reduced_chi_square : report.stages.empty() ? std::numeric_limits<double>::quiet_NaN() : report.stages.front().chi_square_before;
        const auto without = [&](const std::vector<Impossible>& rows) {
            GroupAsk ask{.name = "physical_values", .with = free_at_end(), .whole = true};
            ask.physical = true;
            for (const auto& row : rows) {
                if (row.touching && row.touching->width) ask.begins = tie_start.get();
                ask.holding[row.path] = {row.rule, row.limit};
                if (row.touching) touching[row.touching->key()] = *row.touching;
                else if (!row.bank.empty()) touching.erase(row.bank);
            }
            return fit_group(std::move(ask));
        };
        // Those without which no fit could be made: a mixing and a width are asked in another way, the others stay.
        const auto failed = [&](const std::vector<Impossible>& rows) {
            const auto asked_before = not_touching;
            for (const auto& row : rows) {
                if (row.touching && row.touching->second) continue;  // it is asked by itself next
                if (row.bank.empty() || asked_before.contains(row.bank)) cannot_hold.insert(row.path);
                else not_touching.insert(row.bank);
            }
        };
        for (const auto& row : wrong)
            if (row.touching && row.touching->width && !row.touching->second) ++width_ties[row.touching->bank];
        // Without a width term no peak may be left with a width: no fit can begin there, which one pattern tells.
        const auto no_pattern = [&](const std::vector<Impossible>& rows) {
            if (!accepted_result || std::ranges::none_of(rows, [](const auto& row) { return row.rule == "physical_check:width_gauss"; })) return false;
            Project held(tie_start ? *tie_start : *accepted);
            for (auto& entry : parameter_entries(held))
                for (const auto& row : rows)
                    if (entry.parameter && entry.path == row.path) entry.parameter->value = row.limit;
            try {
                complete_relations(held);
                held.calculate();
                return false;
            } catch (const std::exception&) {
                return true;
            }
        };
        std::vector<std::vector<Impossible>> apart;
        for (const auto& row : wrong) {
            const bool second = row.touching && row.touching->second;
            if (second || (!row.bank.empty() && !apart.empty() && apart.back().front().bank == row.bank)) apart.back().push_back(row);
            else apart.push_back({row});
        }
        std::vector<Impossible> held;
        std::optional<BeforeHolds> round;
        if (std::ranges::any_of(wrong, [](const auto& row) { return shape_of(row).has_value(); })) round = before_holds();
        const FinalAction no_more([this] { replaced = nullptr; });
        if (round) replaced = &round->kept.accepted;
        const auto touched = touching;
        if (!no_pattern(wrong) && (co_await without(wrong)).failure.empty()) held = wrong;
        else {
            touching = touched;
            if (apart.size() == 1) failed(wrong);
            else
                for (const auto& rows : apart) {
                    if (stopped || cancelled()) break;
                    const auto then = touching;
                    if (!no_pattern(rows) && (co_await without(rows)).failure.empty()) held.insert(held.end(), rows.begin(), rows.end());
                    else {
                        touching = then;
                        failed(rows);
                    }
                }
        }
        if (held.empty()) continue;
        if (held_impossible.empty()) chi_square_impossible = chi_square;
        for (auto& row : held) {
            row.before = chi_square;
            row.after = accepted_result ? accepted_result->reduced_chi_square : std::numeric_limits<double>::quiet_NaN();
            // With one width term at 0 a fit without another of the same dataset may be possible after all.
            const auto of = [](const std::string& path) { return path.substr(0, path.rfind('.')); };
            if (row.rule == "physical_check:width_gauss")
                std::erase_if(cannot_hold, [&](const auto& path) { return path.find(".broad_gauss_") != std::string::npos && of(path) == of(row.path); });
        }
        if (round) {
            for (const auto& row : held)
                if (auto shape = shape_of(row); shape && std::ranges::none_of(rounds, [&](const auto& other) { return other.shapes.contains(*shape); })) round->shapes.insert(*std::move(shape));
            if (!round->shapes.empty()) rounds.push_back(*std::move(round));
        }
        // A width tied again at another place has the value it had before the first tie.
        for (auto& row : held) {
            const auto earlier = std::ranges::find_if(held_impossible, [&](const auto& other) { return other.path == row.path && row.touching && row.touching->width; });
            if (earlier == held_impossible.end()) continue;
            row.value = earlier->value;
            row.su = earlier->su;
            row.before = earlier->before;
            held_impossible.erase(earlier);
        }
        held_impossible.insert(held_impossible.end(), held.begin(), held.end());
        for (const auto& [bank, sum] : sums())
            if (const auto then = before.find(bank); then != before.end()) physical_cost[bank] += sum - then->second;
    }
    co_return !stopped;
}

// Takes the kept result out; the run is at the project as it was given again.
KeptResult FitSequenceRun::State::put_aside() {
    KeptResult aside = std::move(static_cast<KeptResult&>(*this));
    aside.relations = std::exchange(report.relations_added, ties_before);
    static_cast<KeptResult&>(*this) = {};
    accepted = std::make_unique<Project>(*origin);
    lowest_wss = start_wss;
    if (start_record) take_banks(start_record->pre_fit_banks);
    phases_asked = false;
    trial_kept = false;
    return aside;
}

// The second attempt of datasets fitted one by one: each from the project by itself, and each keeps its own lower end.
Part<bool> FitSequenceRun::State::second_of_each(const std::vector<std::string>& ticked, const std::vector<std::string>& scales) {
    std::map<std::string, std::vector<std::string>> of;
    for (const auto& path : ticked)
        if (const auto owner = owner_of.find(path); owner != owner_of.end()) of[owner->second].push_back(path);
    bool whole = true;
    for (const auto& [bank, terms] : of) {
        std::set<std::string> own;
        std::ranges::copy_if(terms, std::inserter(own, own.end()), [&](const auto& path) { return contains(scales, path); });
        if (!own.empty() && own.size() < terms.size() && !stopped && !cancelled()) {
            Project from(*accepted);
            for (auto& entry : parameter_entries(from))
                if (entry.parameter && contains(terms, entry.path)) entry.parameter->value = starts.at(entry.path);
            // The same limit as for one fit of everything, on this dataset's own iterations.
            std::optional<int> most;
            if (std::ranges::any_of(terms, [&](const auto& path) { return accepted_free.contains(path); })) {
                most = 0;
                for (const auto& row : report.stages)
                    if (const auto at = row.bank_iterations.find(bank); at != row.bank_iterations.end()) *most += 2 * at->second;
            }
            if ((co_await fit_group({.name = "first_fit", .part = 2, .paths = terms, .with = accepted_free, .below = most ? static_cast<const KeptResult*>(this) : nullptr, .iterations = most, .whole = true, .begins = &from, .scales = own})).failure == "too_many_iterations")
                attempt_stopped = true;
        }
        whole = whole && std::ranges::any_of(terms, [&](const auto& path) { return accepted_free.contains(path); });
    }
    made.clear();
    co_return whole && !stopped;
}

// A fit of everything ticked can end in a wrong minimum. The ticked scales alone and then everything, again from the project,
// end right at most starts where the first does not; the lower end is the result. True when an attempt is kept whole: of
// datasets fitted one by one the first may have kept only some.
Part<bool> FitSequenceRun::State::second_attempt(const std::vector<std::string>& paths, const std::string& name) {
    std::vector<std::string> scales;
    for (const auto& stage : plan.stages)
        if (stage.name == "structure.scale") std::ranges::copy_if(stage.paths, std::back_inserter(scales), [](const auto& path) { return path.ends_with(".scale"); });
    if (mode == "independent") co_return co_await second_of_each(paths, scales);
    // Ticked boxes had this fit as their first one: it is made after the scales then.
    const bool after_scales = plan.from_selection;
    if (after_scales && (scales.empty() || scales.size() == paths.size())) co_return first_kept;
    const bool first = any_accepted;
    const auto rows = report.stages.size();
    // Beside a first end that stands, the second attempt may take twice its iterations, after the groups as many as they
    // took. They are the same on every machine.
    std::optional<int> most;
    if (first) {
        most = 0;
        for (const auto& row : report.stages) *most += (plan.from_selection ? 2 : 1) * row.iterations;
    }
    if (first) not_found = unseen;
    KeptResult& aside = first_end.emplace(put_aside());
    const double first_chi_square = aside.accepted_result ? aside.accepted_result->reduced_chi_square : std::numeric_limits<double>::infinity();
    const auto lowest = std::pair(lowest_wss, lowest_bank);
    bool second = !after_scales || ((co_await fit_group({.name = "structure.scale", .paths = std::move(scales)})).failure.empty() && !stopped && !cancelled());
    std::tie(lowest_wss, lowest_bank) = lowest;
    if (most) {
        if (after_scales && report.stages.size() > rows) *most -= report.stages.back().iterations;
        *most = std::max(*most, kLeastIterations);
    }
    if (second) {
        // With nothing ticked the scale of a phase the first attempt ended without stays at zero, and is asked at the end.
        auto asked = paths;
        std::map<std::string, std::pair<std::string, double>> absent_scales;
        if (!plan.from_selection && not_found.size() < accepted->structures.size())
            for (const auto& entry : parameter_entries(*accepted))
                if (entry.parameter && phase_scale(entry) && not_found.contains(entry.row_label) && std::erase(asked, entry.path) > 0) absent_scales[entry.path] = {"phase_not_seen", 0.0};
        auto end = (co_await fit_group({.name = name, .part = 2, .paths = asked, .holding = absent_scales, .second = true, .below = first ? &aside : nullptr, .iterations = most, .whole = true})).failure;
        second = end.empty();
        // The limit is for an attempt that may come to nothing. One that is lower already goes on from where it is.
        if (attempt_stopped = end == "too_many_iterations"; attempt_stopped && trial && report.stages.back().chi_square_after < first_chi_square * (1.0 - kOtherEnd)) {
            const auto reached = values_of(const_cast<Project&>(*trial));
            for (auto& entry : parameter_entries(*accepted))
                if (const auto at = reached.find(entry.path); entry.parameter && at != reached.end() && contains(paths, entry.path)) entry.parameter->value = at->second;
            end = (co_await fit_group({.name = name, .part = 2, .paths = asked, .holding = absent_scales, .second = true, .below = &aside, .whole = true})).failure;
            second = end.empty();
            attempt_stopped = end == "too_many_iterations";
        }
        attempt_stopped = attempt_stopped && plan.from_selection;
        // A lower end that was not kept is said, with what the attempt ended on: a fit it held something of and went on from
        // was no end.
        if (first && !second && end != "higher_end" && !end.starts_with("engine_refusal"))
            if (const double reached = report.stages.back().chi_square_after; reached < first_chi_square * (1.0 - kOtherEnd)) lower_refused.emplace(reached, end);
    }
    if (stopped || cancelled()) co_return false;
    // The rows of the attempt that was not taken.
    for (std::size_t at = second ? 0 : rows; at < (second ? rows : report.stages.size()); ++at) {
        auto& row = report.stages[at];
        if (row.status != "accepted" && row.status != "reduced") continue;
        not_taken(row);
    }
    if (!second) {
        static_cast<KeptResult&>(*this) = std::move(aside);
        report.relations_added = std::exchange(relations, {});
        phases_asked = true;
        // On the screen the way back to it is a fit of its own; after the groups the end is shown as it is.
        if (first && plan.from_selection && options.shown) co_await fit_group({.name = name, .paths = {accepted_free.begin(), accepted_free.end()}, .holds = false, .whole = true});
    }
    first_end.reset();
    // The groups that may follow begin elsewhere: what an attempt has fitted is no fit of theirs.
    made.clear();
    second_kept = second;
    co_return second || first_kept;
}

// The groups go wrong where the first of them holds what only the whole model can tell: a term is still held at the end then,
// or the peak shape there is not physical. Everything is fitted once more from the project's own start in that case. Whether that is the result.
Part<bool> FitSequenceRun::State::begin_again() {
    std::vector<std::string> all;
    bool missing = any_accepted && !mixing_outside(*accepted, accepted_free).empty();
    for (const auto& stage : plan.stages)
        for (const auto& path : stage.paths) {
            // This fit asks for itself which phases the data show.
            all.push_back(path);
            const auto rule = hold_rule.find(path);
            const bool waits = rule != hold_rule.end() && rule->second == "phase_not_seen";
            missing = missing || (!waits && !accepted_free.contains(path) && (rule != hold_rule.end() || left_by_stage.contains(path)));
        }
    // Where the widths are held that left a peak without one, all of them from the start would be refused as well.
    if (std::ranges::any_of(hold_rule, [&](const auto& row) { return row.second == "engine_refusal" && !accepted_free.contains(row.first); })) co_return false;
    if (plan.from_selection || mode == "independent" || !missing || stopped || cancelled()) co_return false;
    co_await second_attempt(all, "everything");
    co_return !stopped && !cancelled() && second_kept;
}

// Without extinction the magnetic peaks go with the scale times the moments squared: with the moments of `phase`
// times `by`, a scale changed by 1 / by^2 leaves them as they are. A copy of the project with such moments, or none
// where one is held, named by a constraint or would be outside its limits.
std::unique_ptr<Project> with_moments(const Project& project, const std::string& phase, double by, const std::set<std::string>& planned) {
    auto scaled = std::make_unique<Project>(project);
    auto& structure = **std::ranges::find_if(scaled->structures, [&](const auto& item) { return item->name.value() == phase; });
    std::set<Parameter*> own, all;  // those a fit frees, and with them the components that follow
    for (const auto& mode : structure.mode_amplitudes)
        if (mode->type() == "magnetic") own.insert(&mode->value);
    const bool modes = !own.empty();
    for (const auto& row : structure.atom_site_moment) {
        for (auto* component : row->parameters()) (modes || row->spherical_form.get() ? all : own).insert(component);
        if (row->spherical_form.get()) (modes ? all : own).insert(&row->spherical_modulus);
    }
    all.insert(own.begin(), own.end());
    const auto named = in_constraints(*scaled);
    for (const auto& entry : parameter_entries(*scaled)) {
        if (!all.contains(entry.parameter)) continue;
        // What the engine itself derives from the amplitudes or the modulus follows them.
        if ((entry.parameter->dependence == Dependence::Constrained && !entry.parameter->computed) || named.contains(entry.parameter)) return nullptr;
        if (own.contains(entry.parameter) && entry.parameter->value.get() != 0 && entry.parameter->dependence != Dependence::SymmetryTied && !planned.contains(entry.path)) return nullptr;
    }
    for (auto* moment : all) {
        if (moment->value.get() == 0) continue;
        const auto su = moment->uncertainty.get().number();
        moment->value = moment->value.get() * by;
        if (su) moment->uncertainty = Uncertainty::known(*su * by);
    }
    if (!moments_admissible(structure)) return nullptr;
    try {
        (void)follow_mode_amplitudes(structure);
    } catch (const std::invalid_argument&) {
        return nullptr;
    }
    return scaled;
}

std::string FitSequenceRun::State::check_ties(const std::vector<MagneticScale*>& scales, const Project* moved) {
    const auto set = [&](const MagneticScale& scale) { return starts.at(scale.leader_path) * scale.factor; };
    // A phase's curve goes with its scale: from the value of its relation to the project's it changes by this.
    const auto move = [&](std::vector<detail::PhaseCurves>& all, const MagneticScale& scale, double by) {
        for (auto& bank : all) {
            if (bank.bank != scale.bank) continue;
            const auto curve = bank.phases.find(scale.phase);
            if (curve == bank.phases.end()) {
                bank.residual.clear();  // nothing to compare
                continue;
            }
            const double share = by * (1.0 - starts.at(scale.path) / set(scale));
            for (std::size_t i = 0; i < bank.residual.size(); ++i) bank.residual[i] += share * curve->second[i];
        }
    };
    const auto agreement = [](const std::vector<detail::PhaseCurves>& all) {
        std::vector<BankMetric> banks;
        banks.reserve(all.size());
        for (const auto& bank : all) banks.push_back(bank.agreement());
        return banks;
    };
    if (opened_banks.empty()) {
        const auto asked = [&](const MagneticScale& scale) { return scale.follows() && starts.at(scale.leader_path) > 0; };
        // Each scale at the value of its relation, as one of 0 has no curve.
        Project all(*origin);
        for (const auto& entry : parameter_entries(all))
            if (const auto scale = std::ranges::find(magnetic, entry.path, &MagneticScale::path); entry.parameter && scale != magnetic.end() && asked(*scale))
                entry.parameter->value = set(*scale);
        // A scale only multiplies the curve of its phase, so the last calculation serves every relation where it is current.
        const auto stored = [&](const std::string& name) -> std::optional<detail::PhaseCurves> {
            if (!calculated.contains(name)) return std::nullopt;
            const auto bank = std::ranges::find_if(origin->experiments, [&](const auto& item) { return item->name.value() == name; });
            auto kept = detail::stored_phase_curves(**bank);
            for (const auto& scale : magnetic) {
                if (!kept || scale.bank != name || !asked(scale)) continue;
                if (const double start = starts.at(scale.path); start != 0) {
                    const auto curve = kept->phases.find(scale.phase);
                    if (curve == kept->phases.end()) return std::nullopt;
                    for (auto& value : curve->second) value *= set(scale) / start;
                } else {
                    auto alone = detail::phase_curves(all, name, scale.phase);
                    if (!alone || alone->rows != kept->rows || !alone->phases.contains(scale.phase)) return std::nullopt;
                    kept->phases[scale.phase] = std::move(alone->phases.find(scale.phase)->second);
                }
            }
            return kept;
        };
        for (const auto& name : bank_names) {
            if (cancelled()) return "cancelled";
            auto bank = stored(name);
            if (!bank) {
                bank = detail::phase_curves(all, name);
                if (!bank) continue;
                std::vector<detail::PhaseCurves> one{std::move(*bank)};
                for (const auto& scale : magnetic)
                    if (asked(scale)) move(one, scale, 1.0);
                bank = std::move(one.front());
            }
            curves.push_back(std::move(*bank));
        }
        opened_banks = agreement(curves);
    }
    auto shifted = curves;
    for (const auto* scale : scales) move(shifted, *scale, -1.0);
    if (moved) {
        // With other moments the phase has another curve: it takes the place of the one above. Without an extinction it is
        // the one the phase had, as its scale and its |F|^2 change against each other.
        const auto& phase = scales.front()->phase;
        for (auto& bank : shifted) {
            const auto scale = std::ranges::find(scales, bank.bank, &MagneticScale::bank);
            if (scale == scales.end()) continue;
            const auto old = bank.phases.find(phase);
            if (old == bank.phases.end()) {
                bank.residual.clear();  // nothing to compare
                continue;
            }
            std::vector<double> curve = old->second;
            if (has_extinction(*moved, phase, bank.bank)) {
                if (cancelled()) return "cancelled";
                auto fresh = detail::phase_curves(*moved, bank.bank, phase);
                if (!fresh || fresh->rows != bank.rows || !fresh->phases.contains(phase)) {
                    bank.residual.clear();
                    continue;
                }
                curve = std::move(fresh->phases.find(phase)->second);
            } else
                for (auto& value : curve) value *= starts.at((*scale)->path) / set(**scale);
            for (std::size_t i = 0; i < bank.residual.size(); ++i) bank.residual[i] += old->second[i] - curve[i];
            old->second = std::move(curve);
        }
    }
    std::vector<std::string> seen_by;  // no other dataset changes
    seen_by.reserve(scales.size());
    for (const auto* scale : scales) seen_by.push_back(scale->bank);
    auto failed = component_check(seen_by, opened_banks, agreement(shifted));
    if (failed.empty()) curves = std::move(shifted);
    return failed;
}

void FitSequenceRun::State::tie(const std::vector<MagneticScale*>& scales, const std::set<std::string>& planned) {
    const auto hold = [&](const std::string& why, const std::string& sentence) {
        for (const auto* scale : scales) {
            report.held.push_back({scale->path, "structure.scale:magnetic_scale_relation_" + why, starts.at(scale->path)});
            why_not_tied.push_back("The scale of " + scale->phase + " in " + scale->bank + " does not follow its nuclear phase: " + sentence);
        }
    };
    for (const auto* scale : scales)
        if (!(starts.at(scale->leader_path) > 0)) {
            if (scales.size() == 1) return hold("leader", "the scale of " + scale->leader + " is not above zero.");
            for (auto* each : scales) tie({each}, planned);
            return;
        }
    auto related = std::make_unique<Project>(*accepted);
    std::vector<std::string> new_ties;
    std::unique_ptr<Project> together;
    bool shared = false;  // other datasets see these moments too
    try {
        new_ties = relate_magnetic_scales(*related, scales);
        // The moments go with the scale where every dataset that sees them changes it alike.
        const auto now = values_of(*related);
        const auto change = [&](const auto* scale) { return now.at(scale->path) / starts.at(scale->path); };
        const double k = change(scales.front());
        const auto alike = [&](const auto* scale) { return std::abs(change(scale) - k) <= kSameScale * k; };
        const auto& phase = scales.front()->phase;
        const auto seeing = std::ranges::count_if(related->experiments, [&](const auto& bank) { return !xray_bank(*bank) && detail::takes_structure(*related, *bank, phase); });
        shared = std::cmp_greater(seeing, scales.size());
        if (k > 0 && std::isfinite(k) && std::ranges::all_of(scales, alike) && !shared) together = with_moments(*related, phase, 1.0 / std::sqrt(k), planned);
    } catch (const std::exception&) {
        if (scales.size() == 1) return hold("refused", "the constraint could not be set.");
    }
    const bool moved = together != nullptr;
    // An extinction goes with the size of the structure factor, so other moments change it and with it the pattern.
    const bool same_pattern = moved && !has_extinction(*accepted, scales.front()->phase);
    if (together) related = std::move(together);
    else if (scales.size() > 1) {
        for (auto* scale : scales) tie({scale}, planned);
        return;
    }
    if (cancelled()) return;
    if (listing && !same_pattern) {
        unchecked = true;
        for (const auto* scale : scales) {
            plan.held.push_back({scale->path, "structure.scale:magnetic_scale_relation_unchecked", starts.at(scale->path)});
            to_check.push_back("The scale of " + scale->phase + " in " + scale->bank + " follows the scale of " + scale->leader +
                               " if chi-square after setting the tie is no more than 2 % higher than at the start in any dataset, else it stays as it is.");
        }
        return;
    }
    const auto failed = same_pattern ? std::string() : check_ties(scales, moved ? related.get() : nullptr);
    if (cancelled()) return;
    if (!failed.empty()) {
        // Each dataset for itself then, with the moments as they are.
        if (scales.size() > 1) {
            for (auto* scale : scales) tie({scale}, planned);
            return;
        }
        const std::string bank = failed.substr(failed.find(':', failed.find(':') + 1) + 1);
        if (failed.starts_with("check_failed:")) return hold("dearer", bank + " would fit more than 2 % worse" + (shared ? ", and the moments, which other datasets see too, cannot change for it alone." : "."));
        return hold("unknown", bank + " could not be compared with and without this constraint.");
    }
    ties_before.insert(ties_before.end(), new_ties.begin(), new_ties.end());
    accepted = std::move(related);
    for (auto* scale : scales) scale->tied = true;
}

void FitSequenceRun::State::tie_magnetic_scales() {
    const auto group = std::ranges::find(plan.stages, "structure.scale", &FitSequenceStage::name);
    for (const auto& scale : magnetic)
        if (scale.alone() && (std::ranges::find(plan.held, scale.path, &FitSequenceHeld::path) != plan.held.end() || (group != plan.stages.end() && contains(group->paths, scale.path))))
            why_not_tied.push_back("The scale of " + scale.phase + " in " + scale.bank + " follows no nuclear phase: no single one there has its parent space group.");
    if (group == plan.stages.end()) return;
    std::set<std::string> planned;
    for (const auto& stage : plan.stages) planned.insert(stage.paths.begin(), stage.paths.end());
    std::map<std::string, std::vector<MagneticScale*>> phases;
    std::vector<std::string> gone;
    for (auto& scale : magnetic)
        if (scale.follows() && contains(group->paths, scale.path)) {
            scale.leader_fitted = contains(group->paths, scale.leader_path);
            phases[scale.phase].push_back(&scale);
            gone.push_back(scale.path);
        }
    if (gone.empty()) return;
    // With nothing left to fit none is tied.
    if (std::ranges::all_of(planned, [&](const auto& path) { return contains(gone, path); })) {
        for (const auto& path : gone) report.held.push_back({path, "structure.scale:magnetic_scale_relation_alone", starts.at(path)});
    } else
        for (const auto& [phase, scales] : phases) tie(scales, planned);
    if (!ties_before.empty()) {
        opened = std::exchange(origin, std::make_unique<Project>(*accepted));
        starts = values_of(*accepted);
        report.start_as_opened = true;
    }
    report.relations_added = ties_before;
    const auto left = [&](const auto& path) { return contains(gone, path); };
    for (auto& stage : plan.stages) {
        for (auto* paths : {&stage.paths, &stage.with, &stage.meanwhile}) std::erase_if(*paths, left);
        for (auto& half : stage.parts) std::erase_if(half, left);
        if (std::ranges::any_of(stage.parts, [](const auto& half) { return half.empty(); })) stage.parts.clear();
    }
    std::erase_if(plan.stages, [](const auto& stage) { return stage.paths.empty() && stage.skipped.empty(); });
    if (std::ranges::all_of(plan.stages, [](const auto& stage) { return stage.paths.empty(); })) plan.stages.clear();
}

void FitSequenceRun::State::warn_of_held_scales(Project& project, const std::set<std::string>& fitted) {
    const auto entries = parameter_entries(project);
    const auto experiments = fitted_experiments(project);
    for (const auto& phase : project.structures) {
        const std::string name(phase->name.value());
        if (!magnetic_only(*phase) || std::ranges::none_of(entries, [&](const auto& entry) {
                return entry.block_name == name && (entry.path.find(".atom_site_moment[") != std::string::npos || entry.path.find(".iso_magneticmode[") != std::string::npos);
            })) continue;
        std::vector<std::string> held;
        std::size_t scales = 0;
        for (const auto& entry : entries) {
            // A link without a name takes the only structure; X-rays do not see moments.
            const auto bank = std::ranges::find_if(experiments, [&](const auto* experiment) { return experiment->name.value() == entry.block_name; });
            if (!phase_scale(entry) || bank == experiments.end() || xray_bank(**bank) || !detail::takes_structure(project, **bank, name) ||
                (entry.row_label != name && !(entry.row_label.empty() && project.structures.size() == 1))) continue;
            ++scales;
            // A scale the run set to 0 has its own sentence.
            const bool gone = &project == accepted.get() && entry.parameter->value.get() == 0 && starts.at(entry.path) != 0;
            if (!gone && !fitted.contains(entry.path) && entry.parameter->dependence == Dependence::Independent) held.push_back(entry.block_name);
        }
        if (held.empty()) continue;
        std::string places;
        for (std::size_t i = 0; scales > 1 && i < held.size(); ++i) {
            places += i == 0 ? " in " : i + 1 == held.size() ? " and " : ", ";
            places += held[i];
        }
        std::string warning = "The scale of the magnetic phase ";
        warning.append(name).append(places).append(" is held at its value in the project: its moments depend on it.");
        report.scale_warnings.push_back(std::move(warning));
        report.hints.push_back(report.scale_warnings.back());
    }
    report.scale_warnings.insert(report.scale_warnings.end(), why_not_tied.begin(), why_not_tied.end());
    report.hints.insert(report.hints.end(), why_not_tied.begin(), why_not_tied.end());
}

Part<bool> FitSequenceRun::State::run_planned(std::size_t index) {
    stage_outcome = {};
    // What the user ticked is fitted at once, as the Fit button does it. When that converges and passes every check it is
    // the result; otherwise the project is as before it and the ticked groups come one by one.
    if (index == 0 && plan.from_selection) {
        std::vector<std::string> ticked;
        for (const auto& stage : plan.stages) ticked.insert(ticked.end(), stage.paths.begin(), stage.paths.end());
        first_kept = (co_await fit_each({.name = "first_fit", .paths = ticked, .from_start = true, .whole = true})).failure.empty();
        if (!stopped && !cancelled()) first_kept = co_await second_attempt(ticked, "first_fit");
        if (first_kept) {
            next = plan.stages.size();
            co_return false;
        }
    }
    auto stage = plan.stages[index];
    // A dataset fitted on its own whose fit of everything ticked is kept has no group to run.
    if (plan.from_selection && mode == "independent") {
        const auto kept = [&](const std::string& path) { return accepted_free.contains(path); };
        std::erase_if(stage.paths, kept);
        for (auto& half : stage.parts) std::erase_if(half, kept);
        if (stage.paths.empty() && stage.skipped.empty()) co_return false;
    }
    if (!stopped) co_await run_group(stage, plan.from_selection);
    if (!report.stages.empty()) stage_outcome = report.stages.back();
    if (stopped || cancelled()) {
        restore("cancelled", "cancelled");
        co_return true;
    }
    co_return false;
}

Part<bool> FitSequenceRun::State::run_closing() {
    bool together = first_kept;
    // The run made all its fits before everything was fitted: what it did not reach is named.
    const bool out_of_fits = !first_kept && run_fits >= kRunFits;
    if (out_of_fits)
        for (const auto& stage : plan.stages)
            for (const auto& path : stage.paths)
                if (!hold_rule.contains(path)) {
                    left_by_stage.emplace(path, "too_many_fits");
                    if (zero_offset_path(path)) offset_rules.emplace(path, Because{"too_many_fits", {}});
                }
    if (!first_kept) together = co_await run_everything() && !plan.from_selection;
    if (stopped || cancelled()) {
        restore("cancelled", "cancelled");
        co_return true;
    }
    // Every fit was given back for what it costs to hold a value of the project that cannot be: the end does not count that.
    if (!any_accepted && !out_of_fits && start_record &&
        std::ranges::any_of(report.stages, [](const auto& row) {
            return row.reason.find("objective_rose") != std::string::npos || row.reason.find("component_degraded") != std::string::npos;
        })) {
        co_await end_physical();
        if (stopped || cancelled()) {
            restore("cancelled", "cancelled");
            co_return true;
        }
    }
    if (!any_accepted || accepted_free.empty()) {
        // Fits ran and none was kept, or none of their terms: the project is given back as it was, with why. Refused is for a
        // run that had nothing to fit, or whose every fit the engine refused.
        std::string why, first_why, engine;
        bool all_refused = true, fits_ran = false;
        for (const auto& row : report.stages) {
            if (row.status == "skipped") continue;
            // A row without a fit only says that none was left to make.
            for (const auto& fit : row.fits) {
                fits_ran = true;
                if (fit.reason.starts_with("engine_refusal: ")) engine = fit.reason;
                else if (fit.reason.find("engine_refusal:") == std::string::npos) all_refused = false;
            }
            if (!row.fits.empty() && !row.fits.back().reason.empty()) (row.name == "first_fit" ? first_why : why) = row.fits.back().reason;
        }
        if (why.empty()) why = first_why;
        const auto undone = std::ranges::find_if(given_up, [](const auto& row) { return row.second; });
        if (!engine.empty() && all_refused) restore("refused", engine);
        else if (!any_accepted && undone != given_up.end()) {
            const auto& [dataset, width] = undone->first;
            report.hints.push_back((width ? "A peak width of " : "The pseudo-Voigt mixing of ") + dataset + (width ? " is not above zero" : " is outside 0 to 1") + ", and holding terms did not help: the project is as it was.");
            restore("handed_back", width ? "physical_check:width_gauss" : "mixing_outside");
        } else if (any_accepted || (why.empty() && fits_ran)) restore("handed_back", "undetermined");
        else if (why.empty()) restore("refused", "no_eligible_parameter");
        else {
            // A check is named, without the parameters.
            const auto check = why.starts_with("check_failed:") ? why.find_first_of(":;", std::string_view("check_failed:").size()) : why.find_first_of(":;");
            restore("handed_back", why.starts_with("not_converged:") ? why : why.substr(0, check));
        }
        co_return true;
    }
    if (out_of_fits) co_await finish("handed_back", "too_many_fits");
    else co_await finish("completed", first_kept ? "first_fit" : together ? "everything" : plan.from_selection ? "ticked_groups" : "groups");
    co_return true;
}

void FitSequenceRun::State::settle_part() {
    if (!part || !part->done()) return;
    auto done = std::move(*part);
    part.reset();
    const bool closing = next >= plan.stages.size() && closing_begun;
    if (closing) finished = true;  // an error in the closing fits ends the run too
    if (done.take()) finished = true;
}

void FitSequenceRun::State::begin_next() {
    if (finished || part) return;
    if (!std::exchange(prepared, true)) {
        tie_magnetic_scales();
        if (cancelled()) {
            restore("cancelled", "cancelled");
            finished = true;
            return;
        }
    }
    if (next < plan.stages.size()) part.emplace(run_planned(next++));
    else {
        closing_begun = true;
        part.emplace(run_closing());
    }
    part->begin(turn);
    settle_part();
}

void FitSequenceRun::State::go_on() {
    if (!waiting) return;
    // The caller's counters show the fit that runs now.
    if (const auto counts = std::exchange(shown_counts, std::nullopt); counts && callbacks->on_counts) callbacks->on_counts(*counts);
    trial.reset();
    scales_from.reset();  // of the click before this one
    trial_kept = false;
    const auto resume = waiting->resume;
    waiting.reset();
    turn.run(resume);
    settle_part();
}

FitSequenceRun::FitSequenceRun(Project& project, const FitSequenceOptions& options)
    : state_(std::make_unique<State>(project, options)) {
    state_->live = &project;  // a sequence with no fit to wait for ends in begin()
    state_->spent = std::chrono::steady_clock::now() - state_->entered;
}
FitSequenceRun::~FitSequenceRun() = default;
FitSequenceRun::FitSequenceRun(FitSequenceRun&&) noexcept = default;
FitSequenceRun& FitSequenceRun::operator=(FitSequenceRun&&) noexcept = default;

const FitSequencePlan& FitSequenceRun::plan() const { return state_->plan; }
std::size_t FitSequenceRun::next_stage() const {
    return state_->part && !state_->closing_begun ? state_->next - 1 : state_->next;
}
bool FitSequenceRun::finished() const { return state_->finished; }
const FitSequenceReport& FitSequenceRun::report() const { return state_->report; }
FitSequenceReport FitSequenceRun::stopped_report() const {
    const auto& now = state_->report;
    // The sequence ended itself on the Stop: its last row says so already.
    if (now.status == "cancelled") return now;
    // The fit that ran last was never delivered: the report is the one from before it, with that fit's row as the
    // stopped one. Its stage may have ended with it, or wait for its next fit.
    FitSequenceReport out = state_->before_fit;
    const auto fitted = [](const FitSequenceStageOutcome& row) { return !row.fits.empty(); };
    const FitSequenceStageOutcome* row = nullptr;
    {
        for (std::size_t at = out.stages.size(); at < now.stages.size() && !row; ++at) {
            if (fitted(now.stages[at])) row = &now.stages[at];
            else out.stages.push_back(now.stages[at]);  // passed over on the way to it
        }
        if (!row && state_->under_way && fitted(*state_->under_way)) row = state_->under_way;
    }
    if (row) {
        FitSequenceStageOutcome stopped = *row;
        leave_last_fit_out(stopped);
        auto& last = stopped.fits.back();
        stopped.iterations = std::max(0, stopped.iterations - last.iterations);
        for (const auto& [bank, count] : last.bank_iterations)
            if (const auto spent = stopped.bank_iterations.find(bank); spent != stopped.bank_iterations.end()) {
                spent->second -= count;
                if (spent->second <= 0) stopped.bank_iterations.erase(spent);
            }
        stopped.many_iterations = many_iterations(stopped);
        last.iterations = 0;
        last.bank_iterations.clear();
        out.stages.push_back(std::move(stopped));
    }
    return out;
}
const Project& FitSequenceRun::accepted() const { return *state_->accepted; }
const std::pair<std::map<std::string, double>, std::set<std::string>>& FitSequenceRun::began() const { return state_->began; }
const std::set<std::string>& FitSequenceRun::accepted_free() const { return state_->accepted_free; }

void FitSequenceRun::begin() {
    // The preparation of the first shown fit is the run's time too.
    auto& state = *state_;
    state.entered = std::chrono::steady_clock::now();
    state.listing = state.options.shown;
    while (!state.finished && !state.waiting) state.begin_next();
    state.spent += std::chrono::steady_clock::now() - state.entered;
}

std::optional<FitSequenceInputs> FitSequenceRun::next_inputs() const {
    if (!state_->waiting) return std::nullopt;
    const auto& waiting = *state_->waiting;
    FitSequenceInputs inputs{waiting.name, waiting.kind, waiting.mode, {}, {}, std::make_shared<Project>(*waiting.candidate)};
    const auto experiments = fitted_experiments(*inputs.project);
    for (const auto* experiment : experiments)
        if (waiting.fitted.empty() || contains(waiting.fitted, std::string(experiment->name.value())))
            inputs.experiments.emplace_back(experiment->name.value());
    inputs.free = independent_free(*inputs.project);
    inputs.notes = state_->to_check;
    if (const auto* stage = state_->under_way) {
        inputs.added = stage->added.empty() ? stage->tried : stage->added;
        if (!stage->subsets.empty()) inputs.subset = stage->subsets.back();
        inputs.held = stage->retry_removed;
        inputs.part = stage->part;
    }
    const auto rows = state_->report.in_order();
    inputs.number = 1 + static_cast<int>(std::count_if(rows.begin(), rows.end(), [](const auto* row) { return row->is_step(); }));
    return inputs;
}

std::optional<FitSequenceStageOutcome> FitSequenceRun::open_row() const {
    if (!state_->waiting || !state_->under_way || state_->under_way->fits.empty()) return std::nullopt;
    auto row = *state_->under_way;
    const auto& last = row.fits.back();
    row.status = "rejected";
    row.reason = last.reason;
    row.chi_square_after = last.chi_square;
    row.rwp = last.rwp;
    return row;
}

std::string FitSequenceRun::next_name() const { return state_->waiting ? state_->waiting->name : std::string(); }

std::shared_ptr<const Project> FitSequenceRun::trial() const { return state_->trial; }

bool FitSequenceRun::intermediate() const {
    return state_->trial && !state_->trial_kept && state_->waiting &&
           state_->continues;
}

std::shared_ptr<const Project> FitSequenceRun::returns() const { return state_->waiting ? state_->returns : state_->scales_from; }

bool FitSequenceRun::gave_back_kept() const {
    return state_->report.project_restored && (state_->any_accepted || state_->report.status == "cancelled");
}

bool FitSequenceRun::rejected() const { return !state_->trial_kept && !intermediate(); }

// The list was made without a relation that needs the patterns: the run begins again and checks it.
bool FitSequenceRun::begin_checked(Project& project) {
    if (!state_->unchecked) return false;
    const auto began = std::chrono::steady_clock::now();
    auto again = std::make_unique<State>(project, state_->options);
    again->spent = state_->spent + (std::chrono::steady_clock::now() - began);
    listed_ = std::exchange(state_, std::move(again));
    return true;
}

std::vector<FitSequenceStageOutcome> FitSequenceRun::run_fit(Project& project, const FitSequenceCallbacks& callbacks) {
    if (state_->finished) throw std::logic_error("The fit sequence has finished");
    const bool again_begun = begin_checked(project);
    auto& state = *state_;
    state.live = &project;
    state.callbacks = &callbacks;
    const FinalAction between([&state] { state.callbacks = &state.none; });
    state.before_fit = state.report;
    state.entered = std::chrono::steady_clock::now();
    while (!state.finished && !state.waiting) state.begin_next();
    if (again_begun) state.before_fit = state.report;
    if (state.waiting) state.go_on();
    else if (again_begun) state.trial_kept = true;  // it ended without a fit, so there is none to take back
    while (!state.finished && !state.waiting) state.begin_next();
    state.spent += std::chrono::steady_clock::now() - state.entered;
    return std::exchange(state.ended, {});
}

FitSequenceStageOutcome FitSequenceRun::run_stage(Project& project, std::size_t index,
                                                  const FitSequenceCallbacks& callbacks) {
    if (!state_->finished) begin_checked(project);
    auto& state = *state_;
    if (state.finished) throw std::logic_error("The fit sequence has finished");
    if (index != next_stage() || index >= state.plan.stages.size())
        throw std::logic_error("Fit sequence stages run in order, one at a time");
    state.live = &project;
    state.callbacks = &callbacks;
    state.entered = std::chrono::steady_clock::now();
    const FinalAction between([&state] { state.callbacks = &state.none; });
    if (!state.part) state.begin_next();
    while (state.waiting) state.go_on();
    state.ended.clear();
    state.spent += std::chrono::steady_clock::now() - state.entered;
    return state.stage_outcome;
}

const FitSequenceReport& FitSequenceRun::finish(Project& project, const FitSequenceCallbacks& callbacks) {
    if (!state_->finished) begin_checked(project);
    auto& state = *state_;
    if (state.finished) return state.report;
    state.live = &project;
    state.callbacks = &callbacks;
    state.entered = std::chrono::steady_clock::now();
    const FinalAction between([&state] { state.callbacks = &state.none; });
    while (!state.finished) {
        while (state.waiting) state.go_on();
        if (!state.finished) state.begin_next();
    }
    state.ended.clear();
    return state.report;
}

FitSequenceReport run_fit_sequence(Project& project, const FitSequenceOptions& options,
                                   const FitSequenceCallbacks& callbacks) {
    FitSequenceRun run(project, options);
    while (!run.finished() && run.next_stage() < run.plan().stages.size())
        run.run_stage(project, run.next_stage(), callbacks);
    return run.finish(project, callbacks);
}

namespace {

json::Value number_or_null(double value) { return std::isfinite(value) ? json::Value(value) : json::Value(nullptr); }
json::Value optional_number(const std::optional<double>& value) {
    return value && std::isfinite(*value) ? json::Value(*value) : json::Value(nullptr);
}
// Only what is known has a key.
void add_known(json::Object& row, const char* key, const std::optional<double>& value) {
    if (value) row.emplace_back(key, number_or_null(*value));
}
void add_known(json::Object& row, const char* key, const std::optional<int>& value) {
    if (value) row.emplace_back(key, *value);
}
json::Value strings(const std::vector<std::string>& list) {
    json::Array out;
    for (const auto& item : list) out.emplace_back(item);
    return out;
}

}  // namespace

void adopt_fit_sequence(Project& live, Project& fitted, bool publish_patterns, bool pattern_required,
                        const Project* start) {
    SequenceAdoption prepared(live, fitted, start);
    if (!publish_patterns) {
        prepared.exchange();
        refresh_fittability(live);
        return;
    }
    auto calculated = stage_computed(fitted, {});
    if (pattern_required && !calculated.refusal.empty())
        throw std::logic_error("The fitted pattern is unavailable");
    auto previous = stage_computed(live, {});
    prepared.exchange();
    try {
        calculated.stamps = work_stamps(live);
        if (publish(live, std::move(calculated)) != PublishOutcome::Published)
            throw std::logic_error("The fitted pattern did not map onto the live project");
    } catch (...) {
        prepared.exchange();
        if (previous.refusal.empty()) {
            previous.stamps = work_stamps(live);
            (void)publish(live, std::move(previous));
        }
        throw;
    }
    // A relation the sequence added sets its parameter now: its Free box goes, as after a relation edit.
    refresh_fittability(live);
}

namespace {

bool single_crystal(const FitSequenceReport& report) { return report.single_crystal(); }

std::pair<const char*, const char*> suggested_action(const FitSequenceReport& report) {
    const auto& reason = report.reason;
    if (reason.find("correlat") != std::string::npos || reason.find("covariance") != std::string::npos)
        return {"reduce_free_parameters", "Hold one of the coupled parameters or supply an independent anchor."};
    if (report.project_restored && report.rise)
        return {"inspect_model", "The result fits worse than the project did at the start; the project is unchanged."};
    if (reason.starts_with("check_failed:") || reason.starts_with("check_unavailable:") ||
        reason.starts_with("mixed_site_"))
        return {"inspect_model", "Check the reported model property or dataset before trying another fit."};
    if (reason == "too_many_fits") return {"inspect_inputs", "The best result so far is kept. Run Auto fit again to go on from it."};
    return {"inspect_inputs", "Check the measured data, fitting mode, and parameters listed in the report."};
}

}  // namespace

std::set<std::string> free_parameters(Project& project) {
    std::set<std::string> names;
    for (const NamedSlot& slot : named_slots(project))
        if (slot.parameter->free.get()) names.insert(slot.unique_name);
    return names;
}

namespace {
std::set<std::string> listed_parameters(Project& fitted, bool unchanged) {
    std::set<std::string> names;
    std::map<std::string, Parameter*> slots;
    for (const NamedSlot& slot : named_slots(fitted)) slots.emplace(slot.unique_name, slot.parameter);
    std::set<const Parameter*> varied;
    for (const auto& row : fitted.fit_result.members) {
        const auto found = slots.find(row->unique_name.value());
        if (found == slots.end() || (unchanged && !holds_fitted_value(fitted, *found->second, *row))) continue;
        varied.insert(found->second);
        // One value, one row: a shared group is varied whole.
        if (parametric_shared(fitted, *found->second))
            for (const Parameter* member : shared_group(fitted, *found->second)) varied.insert(member);
    }
    for (const auto& [name, parameter] : slots)
        if (varied.contains(parameter)) names.insert(name);
    return names;
}
}  // namespace

std::set<std::string> varied_by_fit(Project& fitted) { return listed_parameters(fitted, false); }

std::set<std::string> marked_by_fit(Project& fitted) { return listed_parameters(fitted, true); }

std::set<std::string> marked_now(Project& shown) {
    const std::vector<std::string>& names = shown.fit_result.shown_fitted_names;
    if (names.empty() && names_fitted(shown)) return marked_by_fit(shown);
    std::set<std::string> marked(names.begin(), names.end());
    if (!names_fitted(shown)) {
        for (const NamedSlot& slot : named_slots(shown))
            if (slot.parameter->free.get()) marked.insert(slot.unique_name);
    }
    return marked;
}

crysta::Uncertainty table_uncertainty(const Project& shown, const Parameter& parameter, const std::string& unique_name,
                                      const std::function<const std::set<std::string>&()>& marked) {
    const crysta::Uncertainty& own = parameter.uncertainty.get();
    // A scan dataset's values are not those of the list.
    if (!own.is_none() || parameter.free.get() || !shown.fit_result.shown_fitted_names.empty()) return own;
    const FittedParameter* member = shown.fit_result.member(unique_name);
    if (member == nullptr && shown.sequential_fit.shared.empty()) return own;
    if (!marked().contains(unique_name)) return own;
    if (member != nullptr) return member->uncertainty.get();
    // The list has one row for a shared group, whose members are all varied.
    auto& held = const_cast<Project&>(shown);  // only read
    const std::vector<Parameter*> group = shared_group(held, const_cast<Parameter&>(parameter));
    for (const NamedSlot& slot : named_slots(held))
        if (std::ranges::find(group, slot.parameter) != group.end())
            if (const FittedParameter* row = shown.fit_result.member(slot.unique_name)) return row->uncertainty.get();
    return own;
}

bool names_fitted(const Project& fitted) { return !fitted.fit_result.members.empty(); }

bool widths_unjudged(const Project& fitted) {
    if (fitted.fit_result.members_recorded) return false;
    return std::ranges::any_of(named_slots(const_cast<Project&>(fitted)), [](const NamedSlot& slot) {
        return slot.parameter->spec != nullptr && std::string_view(slot.parameter->spec->name).starts_with("broad_");
    });
}

std::vector<std::string> fit_width_check(Project& fitted, const std::set<std::string>& varied) {
    return physical_failures(fitted, fitted, true, true, false, &varied);
}

namespace {
// Every experiment the check reads has its pattern.
bool patterns_current(const Project& project) {
    return std::ranges::all_of(project.experiments, [](const auto& experiment) {
        return !experiment->data || experiment->calculation_only || experiment->computed_current();
    });
}
}  // namespace

std::shared_ptr<JudgedWidths> judge_fitted_widths(Project& fitted, const CancelCallback& stopped,
                                                  const std::function<void()>& checking) noexcept {
    try {
        const auto halted = [&stopped] { return stopped && stopped(); };
        if (halted() || !patterns_current(fitted)) return nullptr;
        auto judged = std::make_shared<JudgedWidths>();
        judged->varied = varied_by_fit(fitted);
        if (halted()) return nullptr;
        if (checking) checking();
        judged->found = physical_failures(fitted, fitted, true, true, false, &judged->varied, nullptr, stopped);
        return halted() ? nullptr : judged;
    } catch (const std::exception&) {
        return nullptr;  // whoever shows the result judges it, and meets the same refusal there
    }
}

std::vector<std::string> fit_width_check(Project& fitted, const std::set<std::string>& varied, const JudgedWidths* known) {
    // A name of no parameter changes nothing here.
    const auto same_parameters = [&] {
        return std::ranges::all_of(named_slots(fitted), [&](const NamedSlot& slot) {
            return varied.contains(slot.unique_name) == known->varied.contains(slot.unique_name);
        });
    };
    if (known != nullptr && patterns_current(fitted) && unchanged_since(fitted, known->stamps) && same_parameters())
        return known->found;
    return fit_width_check(fitted, varied);
}

std::vector<std::string> fit_width_check(Project& fitted) {
    return fit_width_check(fitted, marked_by_fit(fitted));
}

std::vector<std::string> fit_value_failures(Project& fitted) {
    std::vector<std::string> failures;
    const auto experiments = fitted_experiments(fitted);
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !in_scope(fitted, entry, experiments)) continue;
        const std::string failure = scalar_failure(entry, entry.parameter->value, experiments);
        if (!failure.empty()) failures.push_back(failure);
    }
    return failures;
}

namespace {
// The parameters whose value moves when those `moves` accepts do: what follows them by a relation.
// None when a relation has no value at the moved ones.
std::optional<std::set<std::string>> followers(Project& fitted,
                                const std::function<bool(const ParameterEntry&)>& moves) {
    Project still(fitted), moved(fitted);
    int count = 0;
    for (auto& entry : parameter_entries(moved)) {
        if (!entry.parameter || entry.parameter->dependence == Dependence::Constrained ||
            !moves(entry))
            continue;
        // Unequal steps, so that two of them do not cancel in a relation.
        const double value = entry.parameter->value.get();
        const double step = 1.0 + std::fmod(0.618 * count++, 1.0);
        // A strain coefficient near 1e-9 moves by its own size, not by that of a coordinate.
        const double unit = entry.coefficient_label.empty()
                                ? 1.0
                                : detail::coefficient_unit(entry.category, entry.coefficient_label);
        entry.parameter->value = value + step * std::max(std::abs(value), unit) * 1e-4;
    }
    try {
        complete_relations(still);
        complete_relations(moved);
    } catch (const std::exception&) {
        return std::nullopt;
    }
    const auto before = values_of(still);
    std::set<std::string> paths;
    for (const auto& entry : parameter_entries(moved)) {
        if (!entry.parameter || moves(entry)) continue;
        const auto was = before.find(entry.path);
        if (was != before.end() && was->second != entry.parameter->value.get())
            paths.insert(entry.path);
    }
    return paths;
}

bool given_as_u(const Project& fitted, const Parameter* parameter) {
    for (const auto& structure : fitted.structures)
        for (const auto& atom : structure->atom_sites)
            if (&atom->adp_iso == parameter) return std::string(atom->adp_type).starts_with("U");
    return false;
}
}  // namespace

std::vector<FitValueWarning> negative_displacements(Project& fitted,
                                                    const std::set<std::string>& varied,
                                                    bool clearly) {
    std::vector<FitValueWarning> warnings;
    std::set<std::string> named;
    const auto fitted_one = [&](const ParameterEntry& entry) {
        return varied.contains(entry.path) || varied.contains(edi_name_of(entry));
    };
    const auto entries = parameter_entries(fitted);
    const auto uncertainty = [](const ParameterEntry& entry) {
        auto su = entry.parameter->uncertainty.get().number();
        if (su && !(std::isfinite(*su) && *su > 0)) su.reset();
        return su;
    };
    const auto name = [&](const ParameterEntry& entry, const std::set<std::string>& follow) {
        const double value = entry.parameter->value.get();
        const auto su = uncertainty(entry);
        FitValueWarning row{.kind = "negative_adp_iso",
                            .path = entry.path,
                            .structure = entry.block_name,
                            .atoms = {entry.row_label},
                            .paths = {entry.path},
                            .value = value,
                            .su = su,
                            .message = {},
                            .look_at = displacement_look_at()};
        for (const auto& other : entries) {
            // An atom that follows with another value is judged by that value below.
            if (!other.parameter || !isotropic_displacement(other) || !follow.contains(other.path) ||
                other.parameter->value.get() != value)
                continue;
            row.atoms.push_back(other.block_name == entry.block_name
                                    ? other.row_label
                                    : other.block_name + "." + other.row_label);
            row.paths.push_back(other.path);
        }
        named.insert(row.paths.begin(), row.paths.end());
        const std::string type = given_as_u(fitted, entry.parameter) ? "U" : "B";
        std::string atoms;
        for (const auto& atom : row.atoms) atoms += (atoms.empty() ? "" : ", ") + atom;
        row.message =
            atoms + " in " + row.structure + ": " + type + " = " +
            (su ? value_su_text(value, *su, fitted.su_rule) : undetermined_text(value)) +
            ". A negative " + type +
            " has no physical meaning and usually shows that something else is missing. "
            + displacement_words();
        warnings.push_back(std::move(row));
    };
    bool related = false;
    for (const auto& entry : entries) {
        if (!entry.parameter || !isotropic_displacement(entry) ||
            !(entry.parameter->value.get() < 0))
            continue;
        if (entry.parameter->dependence == Dependence::Constrained) {
            related = true;
            continue;
        }
        const auto su = uncertainty(entry);
        if (!fitted_one(entry) || named.contains(entry.path) ||
            (clearly && !(su && -entry.parameter->value.get() >= 2.0 * *su)))
            continue;
        name(entry, followers(fitted, [&](const auto& other) { return other.path == entry.path; })
                        .value_or(std::set<std::string>{}));
    }
    if (!related) return warnings;
    // One a relation sets is judged by its own value and uncertainty when a varied parameter
    // moves it. Nothing can hold it, so within two uncertainties it is left alone.
    const auto follow = followers(fitted, fitted_one);
    for (const auto& entry : entries) {
        if (!entry.parameter || !isotropic_displacement(entry) ||
            (follow && !follow->contains(entry.path)) ||
            entry.parameter->dependence != Dependence::Constrained || named.contains(entry.path))
            continue;
        const double value = entry.parameter->value.get();
        const auto su = uncertainty(entry);
        if (value < 0 && !(su && -value < 2.0 * *su)) name(entry, {});
    }
    return warnings;
}

const FitSequenceStageOutcome* FitSequenceReport::handed_back_at() const {
    const FitSequenceStageOutcome* at = nullptr;
    if (status != "handed_back" || reason.empty() || project_restored) return at;
    for (auto row = stages.rbegin(); row != stages.rend(); ++row) {
        if (!row->is_step()) continue;
        if (row->status != "undone" || row->reason.find(reason) == std::string::npos) break;
        at = &*row;
    }
    return at;
}

std::vector<const FitSequenceStageOutcome*> FitSequenceReport::in_order() const {
    std::vector<const FitSequenceStageOutcome*> rows;
    rows.reserve(stages.size());
    for (const auto& stage : stages) rows.push_back(&stage);
    return rows;
}

void cancel_fit_sequence_report(FitSequenceReport& report) {
    clear_result(report);
    report.trial.reset();
    report.rise.reset();
    // What the plan left out stays listed, as `<stage>:<reason>`; what a fit held went with that fit.
    std::erase_if(report.held, [](const FitSequenceHeld& row) {
        return row.rule.find(':') == std::string::npos || row.rule.starts_with("physical_check:");
    });
    report.status = report.reason = "cancelled";
    report.project_restored = true;
}

bool fit_sequence_nothing_else(const FitSequenceReport& report) {
    if (report.project_restored || report.stages.empty()) return false;
    const auto& last = report.stages.back();
    return last.name == "weak_terms" && last.status == "skipped" && last.reason == "same_selection";
}

bool zero_offset_path(std::string_view path) {
    return path.ends_with(".instrument.calib_twotheta_offset") || path.ends_with(".instrument.calib_d_to_tof_offset");
}

std::string fit_sequence_report_json(const FitSequenceReport& report) {
    json::Array banks, parameters, stages, relations;
    const auto bank_json = [&](const FitSequenceBank& bank) {
        json::Object item{{"name", bank.name}, {"n_points", static_cast<double>(bank.n_points)},
                          {"rwp", number_or_null(bank.rwp)}, {"chi_square", number_or_null(bank.chi_square)}};
        if (single_crystal(report)) {
            item.emplace_back("rf_squared", optional_number(bank.rp));
            item.emplace_back("wrf_squared", number_or_null(bank.rwp));
        } else {
            item.emplace_back("rp", optional_number(bank.rp));
            item.emplace_back("rexp", optional_number(bank.rexp));
        }
        return item;
    };
    for (const auto& bank : report.banks) banks.emplace_back(bank_json(bank));
    json::Array trial_banks;
    if (report.trial)
        for (const auto& bank : report.trial->banks) trial_banks.emplace_back(bank_json(bank));
    for (const auto& rule : report.relations)
        relations.emplace_back(json::Object{{"id", rule.id}, {"expression", rule.expression}, {"enabled", rule.enabled}});
    for (const auto& row : report.parameters) {
        json::Object item{{"path", row.path}, {"name", row.name}, {"label", row.label}, {"unit", row.unit},
                          {"scope", row.scope}, {"stage", row.stage}, {"start", number_or_null(row.start)},
                          {"value", number_or_null(row.value)}, {"su", optional_number(row.su)}};
        if (!row.su) item.emplace_back("su_reason", row.su_reason.empty() ? "not_estimated" : row.su_reason);
        parameters.emplace_back(std::move(item));
    }
    json::Array held;
    for (const auto& row : report.held) {
        json::Object item{{"path", row.path}, {"rule", row.rule}, {"value", number_or_null(row.value)}};
        if (row.fitted) {
            item.emplace_back("fitted", number_or_null(*row.fitted));
            item.emplace_back("fitted_su", optional_number(row.fitted_su));
            item.emplace_back("chi_square_fitted", optional_number(row.chi_square_fitted));
            item.emplace_back("chi_square_held", optional_number(row.chi_square_held));
            item.emplace_back("look_at", strings(row.look_at));
        }
        held.emplace_back(std::move(item));
    }
    json::Array warnings;
    for (const auto& row : report.warnings)
        warnings.emplace_back(json::Object{{"kind", row.kind},
                                           {"path", row.path},
                                           {"structure", row.structure},
                                           {"atoms", strings(row.atoms)},
                                           {"value", number_or_null(row.value)},
                                           {"su", optional_number(row.su)},
                                           {"message", row.message},
                                           {"look_at", strings(row.look_at)}});
    json::Array moments;
    for (const auto& row : report.moments)
        moments.emplace_back(json::Object{{"path", row.path}, {"name", row.name}, {"label", row.label},
                                          {"unit", row.unit}, {"scope", row.scope}, {"stage", row.stage},
                                          {"value", number_or_null(row.value)}, {"set_by", "magnetic_modes"}});
    for (const auto& stage : report.stages) {
        json::Array windows;
        for (const auto& window : stage.residual_windows) windows.push_back(json::parse(window));
        json::Object row{
            {"name", stage.name}, {"scope", stage.scope}, {"tried", strings(stage.tried)},
            {"accepted", strings(stage.accepted)}, {"status", stage.status},
            {"chi_square_before", number_or_null(stage.chi_square_before)},
            {"chi_square_after", number_or_null(stage.chi_square_after)},
            {"rwp", optional_number(stage.rwp)}, {"iterations", stage.iterations}, {"many_iterations", stage.many_iterations},
            {"pair", stage.pair_first.empty() ? json::Value(nullptr)
                                              : json::Value(json::Object{{"first", stage.pair_first},
                                                                         {"second", stage.pair_second},
                                                                         {"r", number_or_null(stage.pair_correlation)}})},
            {"reason", stage.reason}, {"stopping_rule", stage.stopping_rule},
            {"retry_removed", strings(stage.retry_removed)},
            {"residual_windows", std::move(windows)}};
        if (stage.part) row.emplace_back("part", stage.part);
        if (!stage.intensities.empty()) row.emplace_back("intensities", stage.intensities);
        add_known(row, "f_value", stage.f_value);
        add_known(row, "f_count", stage.f_count);
        add_known(row, "correlation", stage.correlation);
        add_known(row, "gain", stage.gain);
        if (stage.kept_weak) row.emplace_back("kept_weak", true);
        stages.emplace_back(std::move(row));
    }
    json::Array fits;
    std::size_t instance = 0;  // which run of a stage, when two of one name and scope follow each other
    for (const auto* stage : report.in_order()) {
        for (const auto& fit : stage->fits)
            fits.emplace_back(json::Object{{"stage", stage->name}, {"scope", stage->scope},
                                           {"stage_index", static_cast<double>(instance)}, {"kind", fit.kind}, {"reason", fit.reason},
                                           {"chi_square", number_or_null(fit.chi_square)}, {"rwp", optional_number(fit.rwp)},
                                           {"iterations", fit.iterations}, {"stopping_rule", fit.stopping_rule}, {"held", strings(fit.held)}});
        ++instance;
    }
    const double dof = static_cast<double>(report.n_points) - static_cast<double>(report.n_free);
    json::Object result{
        {"schema", "edi.fit-sequence-report/1"},
        {"fits_indexed", true},
        {"status", report.status},
        {"reason", report.reason},
        {"project_restored", report.project_restored},
        {"family", family_token(report.family)},
        {"fitting_mode", report.mode},
        {"scope", strings(report.experiments)},
        {"n_points", static_cast<double>(report.n_points)},
        {"n_free", static_cast<double>(report.n_free)},
        {"degrees_of_freedom", report.n_points ? json::Value(dof) : json::Value(nullptr)},
        {"weighted_sum_of_squares", number_or_null(report.weighted_sum_of_squares)},
        {"reduced_chi_square", number_or_null(report.reduced_chi_square)},
        {"reduced_chi_square_start", number_or_null(report.reduced_chi_square_start)},
        {"rp", optional_number(report.rp)},
        {"rwp", optional_number(report.rwp)},
        {"rexp", optional_number(report.rexp)},
        {"banks", std::move(banks)},
        {"relations", std::move(relations)},
        {"relations_added", strings(report.relations_added)},
        {"parameters", std::move(parameters)},
        {"moments", std::move(moments)},
        {"held", std::move(held)},
        {"undetermined", strings(report.undetermined)},
        {"warnings", std::move(warnings)},
        {"stages", std::move(stages)},
        {"trial", report.trial ? json::Value(json::Object{
                                     {"stage", report.trial->stage},
                                     {"scope", strings(report.trial->scope)},
                                     {"reduced_chi_square",
                                      number_or_null(report.trial->reduced_chi_square)},
                                     {"rp", optional_number(report.trial->rp)},
                                     {"rwp", optional_number(report.trial->rwp)},
                                     {"rexp", optional_number(report.trial->rexp)},
                                     {"banks", std::move(trial_banks)}})
                               : json::Value(nullptr)},
        {"fits", std::move(fits)}};
    if (single_crystal(report)) {
        result.emplace_back("rf_squared", optional_number(report.rp));
        result.emplace_back("wrf_squared", optional_number(report.rwp));
    }
    if (!report.hints.empty()) result.emplace_back("hints", strings(report.hints));
    if (const auto& rise = report.rise) {
        json::Array terms;
        for (const auto& row : rise->held)
            terms.emplace_back(json::Object{{"path", row.path}, {"rule", row.rule}, {"value", number_or_null(row.value)}});
        result.emplace_back("rise", json::Object{{"dataset", rise->scope.empty() ? json::Value(nullptr) : json::Value(rise->scope)},
                                                 {"weighted_sum_of_squares_start", number_or_null(rise->start)},
                                                 {"weighted_sum_of_squares", number_or_null(rise->end)},
                                                 {"held", std::move(terms)}});
    }
    if (report.status == "handed_back") {
        const auto [kind, message] = suggested_action(report);
        result.emplace_back("suggested_action", json::Object{{"kind", kind}, {"message", message}});
    }
    return json::write(result);
}

namespace {

std::string report_number(double value) { return std::isfinite(value) ? std::format("{:f}", value) : std::string("—"); }

std::string report_percent(const std::optional<double>& value) {
    if (!value || !std::isfinite(*value)) return std::string("—");
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text.setf(std::ios::fixed);
    text.precision(2);
    text << *value * 100.0 << " %";
    return text.str();
}

void write_list(std::ostream& out, const std::vector<std::string>& values) {
    for (std::size_t i = 0; i < values.size(); ++i) out << (i == 0 ? "" : ", ") << values[i];
}

// The status, the datasets and the figures of the whole fit.
void write_report_figures(std::ostream& out, const FitSequenceReport& report) {
    out << "Fit: " << report.status;
    if (!report.reason.empty()) out << " (" << report.reason << ")";
    out << "\n";
    if (!report.experiments.empty()) {
        out << "Datasets ";
        write_list(out, report.experiments);
        if (report.experiments.size() > 1 && !report.mode.empty()) out << " (fitted " << (report.mode == "independent" ? "independently" : "jointly") << ")";
        out << "\n";
    }
    out << "Reduced chi-square: ";
    if (std::isfinite(report.reduced_chi_square)) {
        std::ostringstream text;
        text.imbue(std::locale::classic());
        text.precision(4);
        text << report.reduced_chi_square;
        out << text.str();
    } else {
        out << "—";
    }
    const double dof = static_cast<double>(report.n_points) - static_cast<double>(report.n_free);
    out << "  N " << report.n_points << "  P " << report.n_free << "  N − P " << dof << "\n";
    out << "Weighted sum of squares " << report_number(report.weighted_sum_of_squares) << "\n";
    if (std::isfinite(report.reduced_chi_square_start)) {
        std::ostringstream text;
        text.imbue(std::locale::classic());
        text.precision(4);
        text << report.reduced_chi_square_start;
        out << "Reduced chi-square at the start " << text.str() << " (the starting weighted sum of squares over the same N − P)\n";
    }
    if (single_crystal(report)) out << "R(F²) " << report_percent(report.rp) << "  wR(F²) " << report_percent(report.rwp) << "\n";
    else out << "Rp " << report_percent(report.rp) << "  Rwp " << report_percent(report.rwp) << "  Rexp " << report_percent(report.rexp) << "\n";
}

// One line of figures for each dataset.
void write_report_banks(std::ostream& out, const FitSequenceReport& report) {
    for (const auto& bank : report.banks) {
        out << "  " << bank.name << "  ";
        if (single_crystal(report))
            out << "R(F²) " << report_percent(bank.rp) << "  wR(F²) " << report_percent(bank.rwp);
        else
            out << "Rp " << report_percent(bank.rp) << "  Rwp " << report_percent(bank.rwp) << "  Rexp " << report_percent(bank.rexp);
        out << "  WSS " << report_number(bank.chi_square) << "  N " << bank.n_points << "\n";
    }
}

// Where the result ended above the start, with the terms the rules held at another value than the project had.
void write_rise(std::ostream& out, const FitSequenceReport& report) {
    if (!report.rise) return;
    const auto& rise = *report.rise;
    out << (rise.scope.empty() ? "" : "Dataset " + rise.scope + ": ") << "The weighted sum of squares ended above the start: "
        << report_number(rise.start) << " → " << report_number(rise.end) << "\n";
    if (rise.held.empty()) return;
    out << "Held at another value than the project had: ";
    for (std::size_t i = 0; i < rise.held.size(); ++i)
        out << (i == 0 ? "" : ", ") << rise.held[i].path << " at " << report_number(rise.held[i].value);
    out << "\n";
}

// The last trial the run did not keep.
void write_last_trial(std::ostream& out, const FitSequenceReport& report) {
    if (fit_sequence_nothing_else(report))
        out << "The last trial was not kept: the result before it stands.\n";
    if (const auto& t = report.trial) {
        out << "Last trial, not kept (" << t->stage;
        // Named whenever the run had more than one dataset, so a one-bank trial is never read as the joint fit's.
        if (report.experiments.size() > 1 && !t->scope.empty()) {
            out << (t->scope.size() == 1 ? "; dataset" : "; datasets");
            for (std::size_t i = 0; i < t->scope.size(); ++i) out << (i ? ", " : " ") << t->scope[i];
        }
        out << "): reduced chi-square " << report_number(t->reduced_chi_square) << "  ";
        if (single_crystal(report)) out << "R(F²) " << report_percent(t->rp) << "  wR(F²) " << report_percent(t->rwp) << "\n";
        else out << "Rp " << report_percent(t->rp) << "  Rwp " << report_percent(t->rwp) << "  Rexp " << report_percent(t->rexp) << "\n";
        for (const auto& bank : t->banks) {
            out << "  " << bank.name << ": ";
            if (single_crystal(report)) out << "R(F²) " << report_percent(bank.rp) << "  wR(F²) " << report_percent(bank.rwp) << "\n";
            else out << "Rp " << report_percent(bank.rp) << "  Rwp " << report_percent(bank.rwp) << "  Rexp " << report_percent(bank.rexp) << "\n";
        }
    }
}

// The fitted parameters; a value without an uncertainty is followed by a dash.
void write_report_parameters(std::ostream& out, const FitSequenceReport& report) {
    out << "\nParameter | Start | Value | Unit | Step\n";
    for (const auto& row : report.parameters) {
        std::string value;
        try {
            value = row.su ? value_su_text(row.value, *row.su, kReportSuRule) : report_number(row.value);
        } catch (const std::invalid_argument&) {
            value = report_number(row.value);
        }
        if (!row.su) value += " (—)";
        out << row.name << " | " << row.start << " | " << value << " | " << row.unit << " | " << row.stage << "\n";
    }
}

// The residual figures of one dataset, kept as JSON text, with a line for each of its worst peaks.
void write_residual_window(std::ostream& out, const std::string& window) {
    const auto summary = json::parse(window);
    const auto& background = summary.get("background");
    const auto& peaks = summary.get("worst_peaks");
    out << "  " << summary.at("dataset_id").string("dataset") << " residual RMS "
        << report_number(summary.get("weighted_rms").number("residual RMS"));
    if (!background.is_null()) out << "  quiet RMS " << report_number(background.get("weighted_rms").number("quiet RMS"));
    out << "\n";
    if (!peaks.is_null())
        for (const auto& peak : peaks.array("worst peaks"))
            out << "    peak shift " << report_number(peak.get("centroid_shift").number("shift"))
                << "  width " << report_number(peak.get("width_ratio").number("width"))
                << "  intensity " << report_number(peak.get("intensity_ratio").number("intensity")) << "\n";
}

// One row per group and per question at the end, so the text carries what the JSON carries.
void write_stage_row(std::ostream& out, const FitSequenceStageOutcome& stage) {
    out << stage.name;
    if (stage.part) out << ", part " << stage.part;
    if (!stage.intensities.empty()) out << ", intensities " << (stage.intensities == "free" ? "free" : "of the structure");
    if (!stage.scope.empty()) out << " (" << stage.scope << ")";
    out << " | " << stage.status << " | " << report_number(stage.chi_square_before) << " → "
        << report_number(stage.chi_square_after) << " | " << report_percent(stage.rwp) << " | " << stage.iterations
        << (stage.many_iterations ? " (anomaly)" : "") << " | " << stage.reason;
    if (!stage.stopping_rule.empty()) out << " " << stage.stopping_rule;
    out << "\n";
    if (stage.many_iterations)
        out << "  Anomaly: this step took " << stage.iterations << " iterations, more than the " << kExpectedIterations << " expected\n";
    for (const auto& [bank, count] : stage.bank_iterations)
        if (count > kExpectedIterations) out << "    " << bank << " " << count << "\n";
    if (!stage.tried.empty()) {
        out << "  Tried "; write_list(out, stage.tried); out << "\n";
    }
    if (!stage.accepted.empty()) {
        out << "  Accepted "; write_list(out, stage.accepted); out << "\n";
    }
    if (stage.kept_weak) out << "  Weak, but needed by the step before\n";
    if (stage.gain) {
        out << "  A held parameter freed again, or a weak one kept: the sum of squares ";
        if (std::isfinite(*stage.gain))
            out << "fell by " << report_number(*stage.gain) << " times the reduced chi-square";
        else
            out << "is unknown";
        out << "; one parameter is kept free above " << report_number(kTold) << "\n";
    }
    if (!stage.pair_first.empty())
        out << "  Strongest pair " << stage.pair_first << " / " << stage.pair_second
            << " (" << report_number(stage.pair_correlation) << ")\n";
    if (!stage.retry_removed.empty()) {
        out << "  Held "; write_list(out, stage.retry_removed); out << "\n";
    }
    for (const auto& window : stage.residual_windows) write_residual_window(out, window);
}

}  // namespace

std::string fit_sequence_refusal(const FitSequenceReport& report) {
    const bool nothing = report.reason == "no_eligible_parameter" && !report.scale_warnings.empty();
    std::string said = nothing ? "There is nothing to fit" : report.reason;
    for (const auto& warning : report.scale_warnings) said.append(said.ends_with('.') ? " " : ". ").append(warning);
    return said;
}

std::string fit_sequence_report_text(const FitSequenceReport& report) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    write_report_figures(out, report);
    write_report_banks(out, report);
    write_last_trial(out, report);
    write_rise(out, report);
    for (const auto& warning : report.warnings) out << "Warning: " << warning.message << "\n";
    if (report.status == "handed_back") out << suggested_action(report).second << "\n";
    for (const auto& hint : report.hints) out << hint << "\n";
    if (!report.relations.empty()) {
        out << "\nRelations\n";
        for (const auto& rule : report.relations)
            out << rule.id << " | " << rule.expression << (rule.enabled ? "" : " (disabled)") << "\n";
    }
    write_report_parameters(out, report);
    if (!report.held.empty()) {
        out << "\nHeld by a rule | Rule\n";
        for (const auto& row : report.held) {
            out << row.path << " | " << row.rule << " | " << report_number(row.value);
            if (row.fitted)
                for (const auto& number : {row.fitted, row.fitted_su, row.chi_square_fitted, row.chi_square_held})
                    out << " | " << (number ? report_number(*number) : "-");
            out << "\n";
        }
    }
    if (!report.undetermined.empty()) {
        out << "\nNot determined: ";
        write_list(out, report.undetermined);
        out << "\n";
    }
    if (!report.moments.empty()) {
        out << "\nMoment set by the magnetic modes | Value | Unit\n";
        for (const auto& row : report.moments) out << row.name << " | " << report_number(row.value) << " | " << row.unit << "\n";
    }
    out << "\nStep | Status | Chi-square before → after | Rwp | Iterations | Note\n";
    for (const auto* stage : report.in_order()) write_stage_row(out, *stage);
    return out.str();
}

}  // namespace edi
