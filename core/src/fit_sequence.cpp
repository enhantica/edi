// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_sequence.hpp"

#include <algorithm>
#include <array>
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
#include "sequence_undo.hpp"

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

int term_order(const std::string& path) {
    const auto name = path.substr(path.find_last_of('.') + 1);
    // Caglioti W is the constant term, then V, then U.
    static const std::map<std::string, int> named{
        {"broad_gauss_w", 0}, {"broad_gauss_v", 1}, {"broad_gauss_u", 2},
        {"broad_lorentz_x", 0}, {"broad_lorentz_y", 1},
        {"calib_d_to_tof_offset", 0}, {"calib_d_to_tof_linear", 1}, {"calib_d_to_tof_quadratic", 2},
        {"calib_d_to_tof_reciprocal", 3},
        {"asym_bb_a0", 0}, {"asym_bb_b0", 1}, {"asym_bb_a1", 2}, {"asym_bb_b1", 3},
        {"adp_11", 0}, {"adp_22", 0}, {"adp_33", 0}, {"adp_12", 1}, {"adp_13", 1}, {"adp_23", 1},
        {"coefficient_11", 0}, {"coefficient_22", 0}, {"coefficient_33", 0},
        {"coefficient_12", 1}, {"coefficient_13", 1}, {"coefficient_23", 1}};
    if (const auto found = named.find(name); found != named.end()) return found->second;
    // A trailing index (sigma_0, gamma_1, eta_0, fcj_1, alpha_0) is the order.
    if (!name.empty() && std::isdigit(static_cast<unsigned char>(name.back()))) return name.back() - '0';
    return 0;
}

std::vector<std::string> tried_directions(const std::vector<std::string>& initial,
                                          const std::vector<std::string>& independents) {
    std::vector<std::string> tried;
    for (const auto& path : initial)
        if (std::find(independents.begin(), independents.end(), path) != independents.end()) tried.push_back(path);
    return tried;
}

std::vector<std::string> correlation_drops(const std::vector<std::string>& accepted,
                                           const std::vector<std::string>& added, std::vector<Pair> pairs,
                                           const std::vector<std::string>& anchors, double limit) {
    const std::set<std::string> old(accepted.begin(), accepted.end());
    std::set<std::string> fresh(added.begin(), added.end());
    const std::set<std::string> anchored(anchors.begin(), anchors.end());
    std::erase_if(pairs, [&](const Pair& pair) { return !(std::fabs(pair.correlation) > limit); });
    std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
        const auto x = std::fabs(a.correlation), y = std::fabs(b.correlation);
        if (x != y) return x > y;
        return std::tie(a.first, a.second) < std::tie(b.first, b.second);
    });
    // Which member of a pair goes: an anchor is kept, then the lower-order term, then the earlier path.
    const auto keeps_first = [&](const std::string& a, const std::string& b) {
        if (anchored.count(a) != anchored.count(b)) return anchored.count(a) > 0;
        if (term_order(a) != term_order(b)) return term_order(a) < term_order(b);
        return a < b;
    };
    std::vector<std::string> dropped;
    for (const auto& pair : pairs) {
        const bool first_new = fresh.count(pair.first) > 0, second_new = fresh.count(pair.second) > 0;
        const bool first_gone = std::find(dropped.begin(), dropped.end(), pair.first) != dropped.end();
        const bool second_gone = std::find(dropped.begin(), dropped.end(), pair.second) != dropped.end();
        if (first_gone || second_gone) continue;  // the edge is already broken
        const bool both_kept = !first_new && !second_new && old.count(pair.first) > 0 && old.count(pair.second) > 0;
        if (pair.one_limit && (both_kept || (pair.from_limit && first_new && second_new))) continue;
        if (!first_new && !second_new) throw std::domain_error("correlated_accepted_parameters");
        std::string drop;
        if (first_new && second_new) drop = keeps_first(pair.first, pair.second) ? pair.second : pair.first;
        else drop = first_new ? pair.first : pair.second;
        if (anchored.count(drop) && !(first_new && second_new)) throw std::domain_error("correlated_anchor");
        dropped.push_back(drop);
        fresh.erase(drop);
    }
    return dropped;
}

bool plateau(double previous, double current, double relative) {
    return std::isfinite(previous) && std::isfinite(current) &&
           std::fabs(current - previous) <= relative * std::max(1.0, std::fabs(previous));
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
bool width_term(std::string_view path) {
    const auto term = term_of(path);
    return term.starts_with("broad_") || sample_width(term);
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
// An optional broadening, mixing or asymmetry term, which starts at zero when a stage first releases it. Not an FCJ
// aperture, of a pair or alone: near zero the profile depends on its square, so a fit from there cannot move it. Not a
// base rise or decay: with it at zero there is no peak.
bool starts_at_zero(std::string_view path) {
    const auto term = term_of(path);
    return lorentzian(path) || sample_width(term) || term.starts_with("mixing_") || term.starts_with("asym_bb_") ||
           higher_order_rise_or_decay(term) ||
           path.find("." + std::string(edi::microstructure::kStrainCoefficientCategory)) != std::string_view::npos;
}
// Where a held term goes back to zero: a pure Gaussian, a symmetric peak, no moment along that direction, no strain
// of that symmetry. Anything
// else has no such value and keeps the one it had before its stage. A rise or decay of zero is no peak at all.
bool neutral_at_zero(std::string_view path) {
    const auto term = term_of(path);
    return term.starts_with("broad_") || sample_width(term) || term.starts_with("mixing_") || term.starts_with("asym_") ||
           higher_order_rise_or_decay(term) || path.find(".atom_site_moment[") != std::string_view::npos || path.find(".iso_magneticmode[") != std::string_view::npos ||
           path.find("." + std::string(edi::microstructure::kStrainCoefficientCategory)) != std::string_view::npos;
}

bool contains(const std::vector<std::string>& list, const std::string& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

// The stage of a peak profile parameter, by its name.
std::string peak_stage_of(const std::string& name) {
    if (name.starts_with("asym_") && name != "asym_bb_limit") return "asymmetry";
    if (name.starts_with("rise_") || name.starts_with("decay_")) return "asymmetry";
    if (name.starts_with("broad_") || name.starts_with("mixing_")) return "profile";
    return {};
}

// The stage of a parameter that only a powder fit frees: the cell, background, instrument and peak shape.
std::string powder_stage_of(bool xray, const ParameterEntry& entry) {
    const auto item = item_of(entry);
    const auto& category = entry.category;
    const auto& name = entry.name;
    if (category == "cell") return "scale";
    if (category == "background") return "background";
    if (item == "instrument.calib_twotheta_offset" || item == "instrument.calib_d_to_tof_offset") return "scale";
    if (category == "instrument" && name.starts_with("calib_d_to_tof_")) return "calibration";
    if (category == "peak_profile" || category == "instrument_profile") return peak_stage_of(name);
    if (xray && item == "instrument.setup_wavelength_2_to_1_ratio") return "wavelength_ratio";
    if (xray && category == "absorption") return "absorption";
    return {};
}

// The stage a parameter belongs to in its family, or empty when the standard sequence never frees it (occupancy,
// texture, wavelength, sample displacement and the like need an explicit request).
std::string stage_of(FitSequenceFamily family, bool xray, const ParameterEntry& entry) {
    const auto& category = entry.category;
    const auto& name = entry.name;
    const bool single = family == FitSequenceFamily::SingleCrystalCw || family == FitSequenceFamily::SingleCrystalTof;
    if (category == "linked_structure" && name == "scale") return "scale";
    if (category == "atom_site" && (name == "fract_x" || name == "fract_y" || name == "fract_z")) return "coordinates";
    if ((category == "atom_site" && name == "adp_iso") || category == "atom_site_aniso") return "adp";
    // The magnetic stage comes last, after the nuclear structure: the magnetic mode amplitudes, or the moment
    // components where no mode drives them, and form-factor coefficients only where the project frees them
    // (ADR-0124).
    if (category == "atom_site_moment" || category == "iso_magneticmode" || category == "magnetic_form_factor")
        return "magnetic";
    if (single) return category == "extinction" ? "extinction" : std::string();
    return powder_stage_of(xray, entry);
}

std::vector<std::string> stage_order(FitSequenceFamily family, bool xray) {
    switch (family) {
        case FitSequenceFamily::SingleCrystalCw:
        case FitSequenceFamily::SingleCrystalTof: return {"scale", "extinction", "coordinates", "adp", "magnetic"};
        case FitSequenceFamily::PowderTof:
            return {"scale", "background", "calibration", "profile", "asymmetry", "asymmetry_release", "adp",
                    "coordinates", "magnetic"};
        case FitSequenceFamily::PowderJoint:
            return {"scale", "background", "calibration", "profile", "asymmetry", "asymmetry_release",
                    "wavelength_ratio", "absorption", "adp", "coordinates", "magnetic"};
        case FitSequenceFamily::PowderCw:
            if (xray) return {"scale", "background", "profile", "asymmetry", "asymmetry_release", "wavelength_ratio",
                              "absorption", "adp", "coordinates", "magnetic"};
            return {"scale", "background", "profile", "asymmetry", "asymmetry_release", "adp", "coordinates", "magnetic"};
    }
    return {};
}

// Stages whose parameters belong to one experiment each; a joint fit runs them per experiment, in project order.
bool data_local(const std::string& stage) {
    return stage == "background" || stage == "calibration" || stage == "profile" || stage == "asymmetry" ||
           stage == "asymmetry_release" || stage == "wavelength_ratio" || stage == "absorption";
}

// Groups released only on a user's anchor (ADR-0124: an unanchored release is not identifiable).
bool needs_anchor(const std::string& stage) {
    return stage == "calibration" || stage == "wavelength_ratio" || stage == "absorption";
}

std::vector<const BraggPdExperiment*> fitted_experiments(const Project& project) {
    std::vector<const BraggPdExperiment*> out;
    for (const auto index : fit_context(project))
        if (!project.experiments[index]->calculation_only) out.push_back(project.experiments[index].get());
    return out;
}

void select_scope(Project& project, const FitSequenceOptions& options) {
    if (!fit_sequence_supports(project))
        throw std::invalid_argument("unsupported_fit_kind: the standard sequence fits a single, joint or independent project");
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
            throw std::invalid_argument("unsupported_type: the sequence fits Bragg experiments only");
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
std::string unit_of(const Parameter& parameter) {
    const std::string units = parameter.spec ? std::string(parameter.spec->units) : std::string();
    return units == "dimensionless" ? std::string() : units;
}

std::vector<Entry> entries_of(Project& project) {
    std::vector<Entry> out;
    for (auto& entry : parameter_entries(project)) out.push_back({entry, edi_name_of(entry)});
    return out;
}

// How the sequence refines the S/L and D/L of one Finger-Cox-Jephcoat profile that `group` frees together (ADR-0124):
// tied, or S/L alone when the user set the two apart. An aperture a user relation or alias names is left as it is, and
// so is one the sequence has tied already. A tie an earlier run released holds nothing any more, so it counts as none.
// The plan and every fit ask here, so they agree.
enum class FcjRule { Leave, Tie, HoldDl };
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
    pair.rule = s != d && s != 0 && d != 0 ? FcjRule::HoldDl : FcjRule::Tie;
    return pair;
}

// A retry that holds one member of a tied pair holds the other too: alone it would be refined without the tie.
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
            throw std::invalid_argument("invalid_given: an anchor must name its fitted experiment and stage: " + anchor);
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

// Adds each structure's free cell to the joint scale stage, with the anchored experiment it is fitted on first. Returns
// a skipped stage for each cell that no experiment anchors.
std::vector<FitSequenceStage> add_joint_cells(const Project& project,
                                              const std::vector<const BraggPdExperiment*>& experiments,
                                              const std::vector<Entry>& entries, const EntryRule& requested,
                                              const EntryRule& fixed_as_anchor, FitSequenceStage& planned) {
    std::vector<FitSequenceStage> unanchored;
    for (const auto& structure : project.structures) {
        std::vector<std::string> cell;
        for (const auto& entry : entries)
            if (entry.walk.category == "cell" && entry.walk.block_name == structure->name.value() &&
                in_scope(project, entry.walk, experiments) && requested(entry.walk))
                cell.push_back(entry.walk.path);
        if (cell.empty()) continue;
        const auto anchor = std::find_if(experiments.begin(), experiments.end(), [&](const auto* linked) {
            return detail::takes_structure(project, *linked, structure->name.value()) &&
                   anchored_axis(*linked, entries, fixed_as_anchor, true);
        });
        if (anchor == experiments.end()) unanchored.push_back({"cell", {}, {}, "no_anchor"});
        else {
            planned.paths.insert(planned.paths.end(), cell.begin(), cell.end());
            planned.cell_anchors.push_back({std::string((*anchor)->name.value()), std::move(cell)});
        }
    }
    return unanchored;
}

// The rule that held a parameter its own stage left out: `<stage>:<skip reason>`.
std::string left_out_rule(const FitSequencePlan& plan, const std::string& stage, const ParameterEntry& walk) {
    std::string reason = "not_planned";
    for (const auto& planned : plan.stages)
        if (planned.name == stage && !planned.skipped.empty() &&
            (planned.scope.empty() || planned.scope == walk.block_name))
            reason = planned.skipped;
    std::string why = stage;
    why += ':';
    why += reason;
    return why;
}

// The project's own free parameters that no stage above took (an occupancy, the CW wavelength, sample
// displacement, size and strain terms): a closing stage frees them together with everything accepted, unless
// their own stage was skipped, which the report then names as the rule (ADR-0124). With nothing free in the
// project, the terms of the models `chosen` names are fitted there too.
void add_closing_stage(const Project& project, const std::vector<const BraggPdExperiment*>& experiments,
                       const std::vector<Entry>& entries, const FitSequenceOptions& options,
                       const std::set<std::string>& generated_backgrounds, const EntryRule& requested,
                       const EntryRule& fixed_as_anchor, const EntryRule& chosen, bool xray,
                       const std::set<std::string>& held_early, FitSequencePlan& plan) {
    std::set<std::string> planned_paths;
    for (const auto& stage : plan.stages) planned_paths.insert(stage.paths.begin(), stage.paths.end());
    FitSequenceStage closing{"closing", {}, {}, {}};
    for (const auto& entry : entries) {
        const auto& walk = entry.walk;
        if (!requested(walk) || (!walk.parameter->free && options.subset.empty() && !chosen(walk)) ||
            !in_scope(project, walk, experiments) || planned_paths.contains(walk.path) ||
            generated_backgrounds.contains(walk.path) || held_early.contains(walk.path))
            continue;
        const auto stage = stage_of(plan.family, xray, walk);
        const auto bank = std::find_if(experiments.begin(), experiments.end(), [&](const auto* experiment) {
            return walk.block_kind == "experiment" && experiment->name.value() == walk.block_name;
        });
        if (walk.category == "instrument" && walk.name == "setup_wavelength" &&
            (bank == experiments.end() ||
             !calibration_anchor(project, **bank, experiments, entries, fixed_as_anchor))) {
            // The wavelength scales the whole axis with the cell: it needs a fixed cell or another dataset as the anchor.
            plan.held.push_back({walk.path, "wavelength:no_anchor", walk.parameter->value.get()});
        } else if (!stage.empty()) {
            // Its own stage left it out: the stage's skip reason is the rule.
            std::string why = left_out_rule(plan, stage, walk);
            plan.held.push_back({walk.path, std::move(why), walk.parameter->value.get()});
        } else {
            closing.paths.push_back(walk.path);
        }
    }
    // Its size and strain terms come after the rest, one at a time as every optional term; the coefficients of one
    // directional model are one term.
    const auto optional = std::stable_partition(closing.paths.begin(), closing.paths.end(), [](const auto& path) { return !optional_term(path); });
    std::vector<std::string> terms(optional, closing.paths.end());
    closing.paths.erase(optional, closing.paths.end());
    if (!closing.paths.empty()) plan.stages.push_back(std::move(closing));
    std::stable_sort(terms.begin(), terms.end(), [](const auto& a, const auto& b) { return lorentzian(a) && !lorentzian(b); });
    std::vector<std::pair<std::string, std::vector<std::string>>> models;
    for (const auto& path : terms) {
        const auto model = path.find("_coefficient[") == std::string::npos ? path : path.substr(0, path.rfind('['));
        if (models.empty() || models.back().first != model) models.push_back({model, {}});
        models.back().second.push_back(path);
    }
    for (auto& model : models) plan.stages.push_back({"closing", {}, std::move(model.second), {}});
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

FitSequencePlan plan_selected(Project& project, const FitSequenceOptions& options,
                              const std::set<std::string>& generated_backgrounds) {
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
    const EntryRule chosen = [&](const ParameterEntry& walk) {
        return nothing_free && (walk.category == "surface_roughness" ||
                                (size_or_strain(walk) && calibrated.contains(walk.block_name)));
    };
    for (const auto* experiment : experiments) {
        const std::string name(experiment->name.value());
        if (calibrated.contains(name) &&
            std::none_of(entries.begin(), entries.end(), [&](const Entry& entry) {
                return size_or_strain(entry.walk) && entry.walk.block_name == name;
            }))
            plan.hints.push_back(file_width_hint(*experiment));
    }
    const EntryRule requested = [&](const ParameterEntry& walk) {
        if (!fittable(walk) || contains(options.fixed, walk.path) || from_file(walk)) return false;
        if (walk.category == "magnetic_form_factor" && !walk.parameter->free) return false;
        if (!options.subset.empty()) return contains(options.subset, walk.path);
        return !declared || walk.parameter->free || generated_backgrounds.contains(walk.path);
    };
    const EntryRule fixed_as_anchor = [&](const ParameterEntry& walk) {
        // A relation can move a non-fittable target when the sequence frees its source.
        if (walk.parameter->dependence == Dependence::Constrained) return false;
        return !fittable(walk) || contains(options.fixed, walk.path) || from_file(walk) ||
               (declared && !walk.parameter->free && !contains(options.subset, walk.path));
    };
    const bool any_tof = std::any_of(experiments.begin(), experiments.end(), [](const auto* exp) { return tof(*exp); });
    const bool magnetic = std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) {
        return (entry.walk.category == "atom_site_moment" || entry.walk.category == "iso_magneticmode") &&
               in_scope(project, entry.walk, experiments);
    });
    const auto add_stage = [&](FitSequenceStage stage) {
        if (stage.paths.empty() && stage.skipped.empty()) stage.skipped = "no_eligible_parameter";
        plan.stages.push_back(std::move(stage));
    };
    // A parameter a rule below holds before any stage: the closing stage does not pick it up again.
    std::set<std::string> held_early;
    // Per bank, the S/L path of a Finger-Cox-Jephcoat pair the asymmetry stage refines tied (ADR-0124): the release
    // stage frees it alone once the tie is accepted.
    std::map<std::string, std::string> fcj_tied;
    // The scale of a magnetic-only phase that no nuclear phase shares a pattern with is a difference pattern's: it
    // cannot be told from the moments and is held (ADR-0124).
    const auto difference_pattern = [&](const ParameterEntry& walk) {
        if (walk.category != "linked_structure" || walk.name != "scale") return false;
        const auto phase = std::find_if(project.structures.begin(), project.structures.end(),
                                        [&](const auto& item) { return item->name.value() == walk.row_label; });
        const auto bank = std::find_if(experiments.begin(), experiments.end(),
                                       [&](const auto* item) { return item->name.value() == walk.block_name; });
        if (phase == project.structures.end() || bank == experiments.end() || !magnetic_only(**phase)) return false;
        return std::none_of(project.structures.begin(), project.structures.end(), [&](const auto& other) {
            return other != *phase && detail::takes_structure(project, **bank, std::string(other->name.value())) && !magnetic_only(*other);
        });
    };
    for (const auto& stage : stage_order(plan.family, xray)) {
        if (stage == "calibration" && !any_tof) continue;
        if (stage == "magnetic" && !magnetic) continue;
        std::vector<const BraggPdExperiment*> scopes{nullptr};
        if (data_local(stage)) scopes = experiments;
        for (const auto* bank : scopes) {
            if (bank && stage == "calibration" && !tof(*bank)) continue;
            const std::string scope = bank && joint ? std::string(bank->name.value()) : std::string();
            if (stage == "asymmetry_release") {
                const auto tied = bank ? fcj_tied.find(std::string(bank->name.value())) : fcj_tied.end();
                if (tied == fcj_tied.end()) add_stage({stage, scope, {}, "no_tie"});
                else add_stage({stage, scope, {tied->second}, {}});
                continue;
            }
            FitSequenceStage planned{stage, scope, {}, {}};
            for (const auto& entry : entries) {
                const auto& walk = entry.walk;
                const bool bank_xray = bank ? xray_bank(*bank) : xray;
                if (stage_of(plan.family, bank_xray, walk) != stage || !in_scope(project, walk, experiments) ||
                    !requested(walk) || (bank && walk.block_name != bank->name.value()) ||
                    (joint && stage == "scale" && walk.category == "cell"))
                    continue;
                if (stage == "scale" && difference_pattern(walk)) {
                    plan.held.push_back({walk.path, "scale:difference_pattern", walk.parameter->value.get()});
                    held_early.insert(walk.path);
                    continue;
                }
                planned.paths.push_back(walk.path);
            }
            if (stage == "asymmetry" && bank) {
                const auto walks = parameter_entries(project);
                const FcjPair pair = fcj_pair(project, walks, std::string(bank->name.value()), planned.paths);
                if (pair.rule == FcjRule::HoldDl) {
                    std::erase(planned.paths, pair.dl->path);
                    plan.held.push_back({pair.dl->path, "asymmetry:user_apertures", pair.dl->parameter->value.get()});
                    held_early.insert(pair.dl->path);
                } else if (pair.rule == FcjRule::Tie) {
                    fcj_tied.emplace(std::string(bank->name.value()), pair.sl->path);
                }
            }
            const bool given_anchor = bank && (contains(options.anchors, std::string(bank->name.value()) + "." + stage) ||
                                               (!joint && contains(options.anchors, stage)));
            if (needs_anchor(stage) && !planned.paths.empty() && !given_anchor &&
                !(stage == "calibration" && bank &&
                  (calibration_anchor(project, *bank, experiments, entries, fixed_as_anchor) ||
                   linear_term_held(*bank, entries, fixed_as_anchor, requested)))) {
                planned.paths.clear();
                planned.skipped = "no_anchor";
            }
            if (stage == "calibration" && !planned.paths.empty()) {
                std::map<int, std::vector<std::string>> ordered;
                for (const auto& path : planned.paths) ordered[fit_sequence_rules::term_order(path)].push_back(path);
                for (auto& term : ordered) add_stage({stage, scope, std::move(term.second), {}});
                continue;
            }
            std::vector<FitSequenceStage> unanchored;
            if (plan.family == FitSequenceFamily::PowderJoint && stage == "scale") {
                unanchored = add_joint_cells(project, experiments, entries, requested, fixed_as_anchor, planned);
            }
            if (stage == "profile" || stage == "asymmetry") {
                // The optional terms one at a time, the Lorentzian ones first; a tied FCJ pair is one term.
                const auto tied = bank ? fcj_tied.find(std::string(bank->name.value())) : fcj_tied.end();
                const auto base = std::stable_partition(planned.paths.begin(), planned.paths.end(),
                    [](const auto& path) { return !optional_shape(path); });
                std::vector<std::string> terms(base, planned.paths.end());
                planned.paths.erase(base, planned.paths.end());
                if (!terms.empty()) {
                    if (!planned.paths.empty()) add_stage({stage, scope, std::move(planned.paths), {}});
                    std::stable_sort(terms.begin(), terms.end(), [](const auto& a, const auto& b) {
                        return std::pair(!lorentzian(a), fit_sequence_rules::term_order(a)) <
                               std::pair(!lorentzian(b), fit_sequence_rules::term_order(b));
                    });
                    const auto fcj = [&](const std::string& path) { return tied != fcj_tied.end() && term_of(path).starts_with("asym_fcj_"); };
                    std::vector<std::string> pair;
                    std::copy_if(terms.begin(), terms.end(), std::back_inserter(pair), fcj);
                    if (!pair.empty()) add_stage({stage, scope, std::move(pair), {}});
                    for (const auto& path : terms)
                        if (!fcj(path)) add_stage({stage, scope, {path}, {}});
                    continue;
                }
            }
            add_stage(std::move(planned));
            for (auto& missing : unanchored) add_stage(std::move(missing));
        }
    }
    add_closing_stage(project, experiments, entries, options, generated_backgrounds, requested, fixed_as_anchor, chosen, xray,
                      held_early, plan);
    return plan;
}

}  // namespace

FitSequencePlan plan_fit_sequence(Project& project, const FitSequenceOptions& given) {
    const FitSequenceOptions options = with_given_paths(project, given);
    Project selected(project);
    select_scope(selected, options);
    return plan_selected(selected, options, {});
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
// fitted one by one have the budget each.
constexpr int kIterationCeiling = 100;
constexpr int kExpectedIterations = 20;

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

// The end of a stage's reason when a fit of it used up the iterations, else empty.
std::string unfinished_reason(const std::string& reason) {
    const auto at = reason.find("not_converged:");
    return at == std::string::npos ? std::string() : reason.substr(at);
}

// Whether a stage's fits so far took more iterations than one should need, in any one dataset fitted alone.
bool many_iterations(const FitSequenceStageOutcome& outcome) {
    if (outcome.bank_iterations.empty()) return outcome.iterations > kExpectedIterations;
    return std::any_of(outcome.bank_iterations.begin(), outcome.bank_iterations.end(),
                       [](const auto& bank) { return bank.second > kExpectedIterations; });
}

void note_fit(const FitResultBase& result, const std::string& mode, const char* kind, FitSequenceStageOutcome& outcome,
              const std::string& only_bank = {}) {
    std::map<std::string, int> banks;
    if (mode == "independent" && !only_bank.empty()) banks[only_bank] = result.iterations;
    else if (mode == "independent")
        for (const auto& bank : result.banks) banks[bank.name] += bank.iterations;
    outcome.iterations += result.iterations;
    for (const auto& [bank, count] : banks) outcome.bank_iterations[bank] += count;
    outcome.many_iterations = many_iterations(outcome);
    outcome.fits.push_back({.kind = kind, .chi_square = result.reduced_chi_square, .rwp = result.rwp, .iterations = result.iterations,
                            .stopping_rule = result.stopping_rule, .held = outcome.retry_removed, .bank = only_bank,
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
    row.retry_n_free.reset();
    row.retry_max_abs_correlation.reset();
    const bool shown_before = !row.fits.empty() && std::any_of(row.fits.begin(), std::prev(row.fits.end()),
                                                               [](const auto& fit) { return fit.kind != "cell"; });
    // The comparison's own is always its last fit's; a stage's is its first fit's.
    if (row.name == "one_fit" || !shown_before) row.chi_square_trial = std::numeric_limits<double>::quiet_NaN();
    if (!shown_before) row.first_stopping_rule.clear();
    row.undone = row.undone && shown_before;
    if (row.fits.empty()) return;
    auto& last = row.fits.back();
    row.retry_removed = last.held;
    last.reason = "cancelled";
    last.chi_square = std::numeric_limits<double>::quiet_NaN();
    last.rwp.reset();
    last.stopping_rule.clear();
}

// Takes the fitted result out of a report whose project was put back; the stages keep their rows.
void clear_result(FitSequenceReport& report) {
    report.result.reset();
    report.parameters.clear();
    report.moments.clear();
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
    if (mode == "independent") {
        require_fittable_free(candidate);
        outcome.result = detail::fit_experiments_independently(
            candidate, callbacks.on_iteration, callbacks.on_start, should_cancel, {},
            start_only ? detail::IndependentProgress::StartOnly : detail::IndependentProgress::Pooled);
    } else {
        outcome.result = mode == "joint" ? candidate.fit_joint(callbacks.on_iteration, callbacks.on_start, should_cancel)
                                         : candidate.fit(callbacks.on_iteration, callbacks.on_start, should_cancel);
    }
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

// What a Fit of `project` would refine, as a user sees it: the free independent boxes in the fitted scope and the
// enabled relations, each with its definition.
std::pair<std::set<std::string>, std::set<std::string>> shown_selection(Project& project) {
    std::pair<std::set<std::string>, std::set<std::string>> shown;
    const auto experiments = fitted_experiments(project);
    for (const auto& entry : parameter_entries(project))
        if (entry.parameter && entry.parameter->free && entry.parameter->dependence == Dependence::Independent &&
            in_scope(project, entry, experiments))
            shown.first.insert(entry.path);
    for (const auto& constraint : project.constraints)
        if (constraint->enabled.get())
            shown.second.insert(std::string(constraint->id.value()) + " " + constraint->expression.value());
    return shown;
}

bool anchor_keeps_aliases(const Project& seed) {
    if (seed.aliases.empty()) return true;
    // The single-bank fit builds its parameter namespace from measured experiments only.
    Project measured(seed);
    std::vector<ItemVec<BraggPdExperiment>::Ptr> kept;
    for (const auto& bank : measured.experiments)
        if (!bank->calculation_only && (bank->data || bank->reflections)) kept.push_back(bank);
    measured.experiments.assign(std::move(kept));
    std::set<std::string> names;
    for (const auto& slot : named_slots(measured)) names.insert(slot.unique_name);
    return std::all_of(seed.aliases.begin(), seed.aliases.end(), [&](const auto& alias) {
        return names.contains(alias->parameter_unique_name.value());
    });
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
                                     "check_failed:negative:", "check_failed:undetermined:", "check_failed:not_lower:"}) {
        if (!failure.starts_with(prefix)) continue;
        std::istringstream paths(failure.substr(prefix.size()));
        for (std::string path; paths >> path;)
            if (std::find(free.begin(), free.end(), path) != free.end()) held.push_back(path);
    }
    return held;
}

// The width terms among `free` of the experiment whose calculation was refused for a width that is
// no number, of the kinds that make that width. Empty for any other refusal.
std::vector<std::string> refused_widths(const std::string& failure, const Project& project,
                                        const std::set<std::string>& free) {
    // How the engine says it: a time-of-flight width, then the constant wavelength ones.
    struct Refusal {
        std::string_view text;
        bool gauss, lorentz, sample;
    };
    static constexpr std::array kRefusals{
        Refusal{"which is not a finite positive width", true, true, true},
        Refusal{"so the reflection has no Gaussian width", true, false, false},
        Refusal{"the instrument's Lorentzian width from X and Y is", false, true, false},
        Refusal{"Lorentzian width from X, Y and the sample terms is", false, true, true},
        Refusal{"the width from _instrument_profile_table and the sample terms at", false, false,
                true}};
    const auto said = std::ranges::find_if(kRefusals, [&](const auto& refusal) {
        return failure.find(refusal.text) != std::string::npos;
    });
    std::vector<std::string> widths;
    if (said == kRefusals.end()) return widths;
    for (const auto& bank : project.experiments) {
        const std::string name(bank->name.value());
        if (failure.find("experiment '" + name + "': ") == std::string::npos) continue;
        for (const auto& path : free) {
            // A project's only block has no name in its paths.
            if (!path.starts_with("experiments[" + name + "].") &&
                !(project.experiments.size() == 1 && path.starts_with("experiment.")))
                continue;
            const auto term = term_of(path);
            if (term.starts_with("broad_gauss_") ? said->gauss
                : term.starts_with("broad_")     ? said->lorentz
                                                 : sample_width(term) && said->sample)
                widths.push_back(path);
        }
    }
    return widths;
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
    if (entry.category == "linked_structure" && entry.name == "scale" && value <= 0) return "scale:" + entry.path;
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

constexpr std::array kHoldReasons{"physical_check:", "negative:", "undetermined:", "not_lower:"};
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

// The fitted Lorentzian terms below zero, the ones of `first` before any other (ADR-0124). Empty when there is none.
std::string negative_lorentzian(Project& fitted, const std::set<std::string>& free, const std::vector<std::string>& first) {
    std::string mine, others;
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !free.contains(entry.path) || !lorentzian(entry.path) || !(entry.parameter->value.get() < 0)) continue;
        auto& list = contains(first, entry.path) ? mine : others;
        list += (list.empty() ? "" : " ") + entry.path;
    }
    if (mine.empty()) mine = std::move(others);
    return mine.empty() ? mine : "negative:" + mine;
}

// Whether `parameter` is a copy of a shared value whose fitted member, another one of the group, has an s.u.
bool follows_fitted(Project& project, Parameter& parameter) {
    if (!parametric_shared(project, parameter)) return false;
    const auto group = shared_group(project, parameter);
    return std::ranges::any_of(group, [&](const Parameter* member) {
        return member != &parameter && member->uncertainty.get().value_or(0.0) > 0;
    });
}

bool isotropic_displacement(const ParameterEntry& entry) {
    return entry.category == "atom_site" && entry.name == "adp_iso";
}

// The parameters of `asked` whose value is less than two of its s.u. (ADR-0124), the least determined first; one without an
// s.u. is not determined at all. Of two
// that only their correlation leaves undetermined the better one stays: with the other held its s.u. shrinks by
// sqrt(1 - r^2). Empty when the fit determined them all.
std::string undetermined(Project& fitted, const std::vector<fit_sequence_rules::Pair>& pairs, const std::set<std::string>& asked) {
    constexpr double kDetermined = 2.0;
    std::vector<std::pair<double, std::string>> weak;
    std::set<const Parameter*> judged;
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !asked.contains(entry.path)) continue;
        const std::optional<double> su = entry.parameter->uncertainty.get().number();
        // The members of a shared value have one value and one s.u.: the first that has it is judged for all. Sharing
        // that does not apply in this fit exempts nothing.
        if (parametric_shared(fitted, *entry.parameter)) {
            if (!su && follows_fitted(fitted, *entry.parameter)) continue;
            const auto group = shared_group(fitted, *entry.parameter);
            if (std::ranges::any_of(group, [&](const Parameter* member) { return judged.contains(member); })) continue;
            judged.insert(entry.parameter);
        }
        const double ratio = su && std::isfinite(*su) && *su > 0 ? std::abs(entry.parameter->value.get()) / *su : 0.0;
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

// Of the terms a fit left undetermined, the one that the data tell least: the smallest value in
// units of its s.u. One without an s.u. comes after those, as it often lacks it only because of
// them.
std::string least_determined(Project& fitted, const std::vector<std::string>& weak) {
    std::string least = weak.front();
    double smallest = std::numeric_limits<double>::infinity();
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !contains(weak, entry.path)) continue;
        const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
        if (su > 0 && std::abs(entry.parameter->value.get()) / su < smallest) {
            smallest = std::abs(entry.parameter->value.get()) / su;
            least = entry.path;
        }
    }
    return least;
}

// How many times its reduced chi-square one more parameter lowers a sum of squares when the data
// tell it (ADR-0124).
constexpr double kTold = 4.0;
// A held term is worth a fit of its own at the end when the fit of all of them says that it may
// gain this much, in units of the reduced chi-square. Lower than kTold, as the estimate holds only
// near the minimum.
constexpr double kWorthTrying = 1.0;
// Whether a fit gave the term a value to keep: one with an s.u., and no width coefficient below
// zero but Caglioti's V.
bool gave_value(Project& fitted, const std::string& path) {
    return std::ranges::any_of(parameter_entries(fitted), [&](const auto& entry) {
        if (entry.path != path || !entry.parameter) return false;
        const bool below = entry.parameter->value.get() < 0 && width_term(path) &&
                           term_of(path) != "broad_gauss_v";
        return !below && entry.parameter->uncertainty.get().number().value_or(0.0) > 0;
    });
}

// Those of `asked` whose value in a fit is at least two of their s.u.
std::set<std::string> determined(Project& fitted, const std::vector<std::string>& asked) {
    std::set<std::string> found;
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !contains(asked, entry.path)) continue;
        const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
        if (su > 0 && std::abs(entry.parameter->value.get()) >= 2.0 * su) found.insert(entry.path);
    }
    return found;
}

// Those of `asked` that a fit moved by at least two of their s.u. from where `kept` holds them.
std::set<std::string> moved(Project& kept, Project& fitted,
                            const std::vector<std::string>& asked) {
    std::map<std::string, double> before;
    for (const auto& entry : parameter_entries(kept))
        if (entry.parameter && contains(asked, entry.path))
            before[entry.path] = entry.parameter->value.get();
    std::set<std::string> out;
    for (const auto& entry : parameter_entries(fitted)) {
        const auto at = before.find(entry.path);
        if (!entry.parameter || at == before.end()) continue;
        const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
        if (su > 0 && std::abs(entry.parameter->value.get() - at->second) >= 2.0 * su)
            out.insert(entry.path);
    }
    return out;
}

// Those of `asked` that a fit without a covariance gave no s.u.: the fit could not tell them, and the rest may be fine
// without them. With `some`, only when others of them have one; a fit that gave none says nothing about which to hold.
std::string without_su(Project& fitted, const std::set<std::string>& population, const std::set<std::string>& asked, bool some) {
    std::set<std::string> missing;
    std::size_t varied = 0;
    for (const auto& entry : parameter_entries(fitted)) {
        if (!entry.parameter || !asked.contains(entry.path) || !population.contains(entry.path)) continue;
        ++varied;
        const std::optional<double> su = entry.parameter->uncertainty.get().number();
        if (!su || !std::isfinite(*su) || !(*su > 0)) missing.insert(entry.path);
    }
    if (missing.empty() || (some && missing.size() == varied)) return {};
    return undetermined(fitted, {}, missing);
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

// `every` judges every parameter in scope as moved (a finished fit, judged on its result alone: the owner,
// 2026-12-18); `widths_only` leaves the per-parameter checks to the caller and judges the widths over the fitted range,
// every failing bank and phase named (`first_only` off), where a stage stops at the first.
// `varied` names what the judged fit varied; without it, the candidate's own fit's list says so, and before any fit
// what is free.
std::vector<std::string> physical_failures(Project& accepted, Project& candidate, bool every, bool widths_only, bool first_only,
                                           const std::set<std::string>* varied = nullptr) {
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
        const auto& tensor = tensors.at(prefix);
        const auto get = [&](const char* key) {
            const auto it = tensor.find(key);
            return it == tensor.end() ? std::numeric_limits<double>::quiet_NaN() : it->second;
        };
        std::array<double, 3> along{get("adp_11"), get("adp_22"), get("adp_33")};
        const double t12 = get("adp_12"), t13 = get("adp_13"), t23 = get("adp_23");
        // Along an axis whose terms are all held at zero the atom has no displacement: the others are judged.
        const std::array<std::array<const char*, 3>, 3> axes{{{"adp_11", "adp_12", "adp_13"},
                                                              {"adp_22", "adp_12", "adp_23"},
                                                              {"adp_33", "adp_13", "adp_23"}}};
        for (std::size_t axis = 0; axis < 3; ++axis)
            if (std::ranges::all_of(axes[axis], [&](const char* term) { return held_at_zero[prefix].contains(term); })) along[axis] = 1.0;
        if (!fit_sequence_rules::positive_definite(along[0], along[1], along[2], t12, t13, t23))
            return {"adp_tensor:" + prefix};
    }

    std::vector<std::string> failures;
    // Crysta calculates no pattern with a width that is not positive, the very case a finished fit is judged for: the
    // reflections are then placed by the project with plain widths, and the fitted widths judged there.
    std::optional<Project> plain;
    bool plain_asked = false;
    for (const auto index : fit_context(candidate)) {
        if (first_only && !failures.empty()) break;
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
                    }
                    // A CW doublet's second line at its own wavelength, where it falls in the range.
                    if (widths[i].second && fitted(refln.position[chosen[i]] + widths[i].second_shift)) {
                        any = true;
                        judge(widths[i].second_gauss, widths[i].second_lorentz, widths[i].second_valid, structure_id, orbits[i]);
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
            if (rows.empty() || spacing.size() != source.x->size()) return;
            const auto position = [&](std::size_t row) { return refln.position[row]; };
            std::ranges::sort(rows, {}, position);
            std::vector<std::array<int, 3>> hkl;
            std::vector<double> d;
            for (std::size_t point = 0; point < spacing.size(); ++point) {
                const double x = (*source.x)[point];
                if (!fitted(x) || !std::isfinite(spacing[point]) || spacing[point] <= 0) continue;
                auto near = std::ranges::lower_bound(rows, x, {}, position);
                if (near == rows.end() || (near != rows.begin() && x - position(*std::prev(near)) < position(*near) - x)) --near;
                hkl.push_back({refln.index_h[*near], refln.index_k[*near], refln.index_l[*near]});
                d.push_back(spacing[point]);
            }
            try {
                const auto widths = reflection_widths(ordinary ? *ordinary : candidate, ordinary ? *ordinary->experiments[index] : bank,
                                                      structure_id, hkl, d);
                for (std::size_t i = 0; i < widths.size(); ++i) judge(widths[i].gauss, widths[i].lorentz, true, structure_id, std::nullopt);
            } catch (const std::exception&) {
                return;  // the reflections, judged already, say what crysta cannot evaluate
            }
        };
        for (const auto& [structure_id, rows] : rows_of) {
            phase_widths(structure_id, rows);
            if (widths_only) point_widths(structure_id, rows);
            if (first_only && !bank_failures.empty()) break;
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
// A pattern the model matches exactly starts at zero, where rounding alone is more than any share of it: per point.
constexpr double kSumRounding = 1e-9;
// Two fits that end at the same minimum differ by less than this share, which no shown digit of the chi-square has.
constexpr double kSameMinimum = 1e-5;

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
    const auto stayed = [&fit](const std::string& column) {
        const FitResultBase& ended = fit.result;
        const auto start = ended.start.find(column), end = ended.values.find(column);
        if (start == ended.start.end() || end == ended.values.end()) return false;
        if (end->second == start->second) return true;
        const auto su = ended.uncertainty.find(column);
        return su != ended.uncertainty.end() && std::isfinite(su->second) &&
               std::abs(end->second - start->second) <= 0.1 * su->second;
    };
    std::vector<std::pair<std::set<std::string>, bool>> limits;  // the parameters, and whether all stayed
    for (const auto& columns : fit.result.limit_columns) {
        auto& limit = limits.emplace_back(std::set<std::string>(), std::ranges::all_of(columns, stayed));
        for (const auto& column : columns) {
            limit.first.insert(path(column));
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
        for (const auto& [limit, from_start] : limits)
            if (limit.contains(a) && limit.contains(b)) {
                pair.one_limit = true;
                pair.from_limit = pair.from_limit || from_start;
            }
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

// The solution x of a x = b for a symmetric positive definite matrix, row by row in `a`; empty
// when it is not one or is too close to singular to say anything.
std::vector<double> solved(std::vector<double> a, std::vector<double> b) {
    const std::size_t n = b.size();
    for (std::size_t j = 0; j < n; ++j) {
        const double whole = a[j * n + j];
        for (std::size_t k = 0; k < j; ++k) a[j * n + j] -= a[j * n + k] * a[j * n + k];
        if (!(a[j * n + j] > 1e-10 * whole)) return {};
        a[j * n + j] = std::sqrt(a[j * n + j]);
        for (std::size_t i = j + 1; i < n; ++i) {
            for (std::size_t k = 0; k < j; ++k) a[i * n + j] -= a[i * n + k] * a[j * n + k];
            a[i * n + j] /= a[j * n + j];
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t k = 0; k < i; ++k) b[i] -= a[i * n + k] * b[k];
        b[i] /= a[i * n + i];
    }
    for (std::size_t i = n; i-- > 0;) {
        for (std::size_t k = i + 1; k < n; ++k) b[i] -= a[k * n + i] * b[k];
        b[i] /= a[i * n + i];
    }
    return b;
}

// What each of several terms would gain alone, told by the one fit that freed them all. Near its
// minimum the sum of squares is d'Pd, in units of the reduced chi-square: d is how far the terms
// are from where they were held, and P is the inverse of their block of the covariance, in which
// the other free parameters have already followed.
struct ExpectedGains {
    std::vector<std::string> terms;
    std::vector<double> precision;  // P, in units of the terms' s.u.
    std::vector<double> slope;      // P d

    // What `terms` at these places gain together while the others stay held.
    double of(const std::vector<std::size_t>& at) const {
        std::vector<double> block, side;
        for (const auto i : at) {
            side.push_back(slope[i]);
            for (const auto j : at) block.push_back(precision[i * terms.size() + j]);
        }
        const auto step = solved(std::move(block), side);
        if (step.empty()) return at.empty() ? 0.0 : std::numeric_limits<double>::infinity();
        double gain = 0;
        for (std::size_t i = 0; i < side.size(); ++i) gain += side[i] * step[i];
        return gain;
    }

    // What `path` adds to those of `kept`; no limit for a term the fit did not vary itself.
    double more(const std::string& path, const std::vector<std::string>& kept) const {
        std::vector<std::size_t> at;
        for (const auto& each : kept)
            if (const auto found = std::ranges::find(terms, each); found != terms.end())
                at.push_back(static_cast<std::size_t>(found - terms.begin()));
        const auto found = std::ranges::find(terms, path);
        if (found == terms.end()) return std::numeric_limits<double>::infinity();
        const double before = of(at);
        at.push_back(static_cast<std::size_t>(found - terms.begin()));
        const double gain = of(at) - before;
        return std::isfinite(gain) ? gain : std::numeric_limits<double>::infinity();
    }
};

// `asked` as `fitted` freed them from where `held` has them; none without a usable covariance.
std::optional<ExpectedGains> expected_gains(Project& held, Project& fitted,
                                            const std::vector<std::string>& asked,
                                            const Covariance& covariance) {
    if (!covariance.available) return std::nullopt;
    std::map<std::string, double> before;
    for (const auto& entry : parameter_entries(held))
        if (entry.parameter && contains(asked, entry.path))
            before[entry.path] = entry.parameter->value.get();
    ExpectedGains gains;
    std::vector<double> moved_by;
    for (const auto& entry : parameter_entries(fitted)) {
        const auto at = before.find(entry.path);
        if (!entry.parameter || at == before.end() || !covariance.population.contains(entry.path))
            continue;
        const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
        const double by = (entry.parameter->value.get() - at->second) / su;
        if (!(su > 0) || !std::isfinite(by)) return std::nullopt;
        gains.terms.push_back(entry.path);
        moved_by.push_back(by);
    }
    const std::size_t n = gains.terms.size();
    std::vector<double> correlation(n * n, 0.0);
    for (std::size_t i = 0; i < n; ++i) correlation[i * n + i] = 1.0;
    std::map<std::string, std::size_t> place;
    for (std::size_t i = 0; i < n; ++i) place[gains.terms[i]] = i;
    for (const auto& pair : covariance.pairs) {
        const auto i = place.find(pair.first), j = place.find(pair.second);
        if (i == place.end() || j == place.end()) continue;
        correlation[i->second * n + j->second] = correlation[j->second * n + i->second] =
            pair.correlation;
    }
    gains.precision.resize(n * n);
    for (std::size_t j = 0; j < n; ++j) {
        std::vector<double> unit(n, 0.0);
        unit[j] = 1.0;
        const auto column = solved(correlation, unit);
        if (column.empty()) return std::nullopt;
        for (std::size_t i = 0; i < n; ++i) gains.precision[i * n + j] = column[i];
    }
    gains.slope = solved(correlation, moved_by);
    return gains;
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
std::vector<std::string> tie_fcj_apertures(Project& trial, const std::vector<std::string>& group,
                                           std::vector<std::string>* dependents = nullptr) {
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
        const auto alias = [&](const std::string& id, const ParameterEntry& entry) {
            const auto row = std::find_if(trial.aliases.begin(), trial.aliases.end(), [&](const auto& item) { return item->id.value() == id; });
            if (row == trial.aliases.end()) aliases.push_back({id, entry.path});
            else if ((*row)->parameter_unique_name.value() != edi_name_of(entry)) throw std::invalid_argument("an FCJ alias name is taken");
        };
        alias(owner, *sl);
        alias(dependent, *dl);
        const auto rule = std::find_if(trial.constraints.begin(), trial.constraints.end(), [&](const auto& item) { return item->id.value() == dependent; });
        if (rule != trial.constraints.end() && (*rule)->expression.value() != expression)
            throw std::invalid_argument("an FCJ constraint name is taken");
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

// The release stage: the FCJ tie of each S/L in the group is disabled, D/L staying at the tied value and held, so S/L
// is refined alone. False when no tie is there to release.
bool release_fcj_tie(Project& trial, const std::vector<std::string>& group) {
    bool released = false;
    for (const auto& entry : parameter_entries(trial)) {
        if (entry.name != "asym_fcj_sl" || !contains(group, entry.path)) continue;
        for (auto& rule : trial.constraints)
            if (rule->id.value() == fcj_dependent(entry.block_name) && rule->enabled.get()) {
                rule->enabled = false;
                released = true;
            }
    }
    if (released) complete_relations(trial);
    return released;
}

// The scale of a magnetic-only phase tied to the nuclear phase on the same pattern, scale_mag = scale_nuc *
// (V_nuc / V_mag)^2 with the cell volumes at the start (ADR-0124): crysta multiplies the scale by |F|^2 with no
// cell-volume term, and a structure factor summed over a cell k times larger carries k^2 of the intensity per cell. A
// user relation on either scale, or several nuclear phases on the pattern, leave the scale as it is. A nuclear scale
// held fixed is still the one the magnetic scale follows.
std::vector<std::string> tie_magnetic_scales(Project& trial, const FitSequenceOptions& options,
                                             const std::vector<std::string>& group,
                                             std::vector<std::string>* dependents = nullptr) {
    using namespace assistant::detail;
    const auto entries = parameter_entries(trial);
    std::vector<NativeAliasInput> aliases;
    std::vector<NativeConstraintInput> constraints;
    std::vector<std::string> added;
    const auto aliased = [&](const ParameterEntry& entry) {
        const auto name = edi_name_of(entry);
        return std::any_of(trial.aliases.begin(), trial.aliases.end(),
                           [&](const auto& row) { return row->parameter_unique_name.value() == name; });
    };
    for (const auto* experiment : fitted_experiments(trial)) {
        std::vector<const Structure*> nuclear, magnetic;
        for (const auto& structure : trial.structures) {
            if (!detail::takes_structure(trial, *experiment, std::string(structure->name.value()))) continue;
            (magnetic_only(*structure) ? magnetic : nuclear).push_back(structure.get());
        }
        if (magnetic.empty() || nuclear.size() != 1) continue;
        const auto scale_of = [&](const Structure& structure) -> const ParameterEntry* {
            for (const auto& entry : entries)
                if (entry.parameter && entry.block_name == experiment->name.value() && entry.category == "linked_structure" &&
                    entry.name == "scale" && entry.row_label == structure.name.value())
                    return &entry;
            return nullptr;
        };
        const auto* nuc = scale_of(*nuclear.front());
        if (!nuc || nuc->parameter->dependence != Dependence::Independent || aliased(*nuc))
            continue;
        const double v_nuc = detail::cell_volume(*nuclear.front());
        for (const auto* phase : magnetic) {
            const auto* mag = scale_of(*phase);
            if (!mag || !contains(group, mag->path) || contains(options.fixed, mag->path) ||
                mag->parameter->dependence != Dependence::Independent || aliased(*mag))
                continue;
            const double v_mag = detail::cell_volume(*phase);
            if (!(v_nuc > 0) || !(v_mag > 0) || !std::isfinite(v_nuc / v_mag)) continue;
            const std::string block(experiment->name.value());
            const std::string owner = "scale_" + block + "_" + std::string(nuclear.front()->name.value());
            const std::string dependent = "scale_" + block + "_" + std::string(phase->name.value());
            if (std::none_of(aliases.begin(), aliases.end(), [&](const auto& row) { return row.id == owner; }))
                aliases.push_back({owner, nuc->path});
            aliases.push_back({dependent, mag->path});
            std::string expression = dependent;
            expression.append(" = ").append(owner).append(" * ").append(detail::relation_number((v_nuc / v_mag) * (v_nuc / v_mag)));
            constraints.push_back({dependent, expression, true});
            added.push_back(expression);
            if (dependents) dependents->push_back(mag->path);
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
std::set<std::string> estimate_missing_backgrounds(Project& project) {
    std::set<std::string> added;
    for (const auto index : fit_context(project)) {
        auto& experiment = *project.experiments[index];
        if (!experiment.data || experiment.calculation_only) continue;
        const bool line_segment = experiment.background_type == "line-segment";
        if (line_segment ? experiment.background.size() >= 2 : !experiment.background_terms.empty()) continue;
        try {
            const auto options = background_estimate_options(experiment);
            const auto estimate = estimate_background(experiment, options);
            if (estimate.points.empty() && estimate.terms.empty()) continue;
            apply_background_estimate(experiment, estimate, options);
        } catch (const std::exception&) {
            continue;  // an estimate the engine refuses leaves the background as it was
        }
        for (auto& entry : parameter_entries(project))
            if (entry.parameter && entry.category == "background" &&
                (entry.block_name == experiment.name.value() || project.experiments.size() == 1))
                added.insert(entry.path);
    }
    return added;
}

// Validate the full fit image before exchanging any live state. The same prepared exchange can undo a refused
// computed publication. Parameter and block handles stay attached where the fit keeps their rows.
struct SequenceAdoption {
    Project image;
    Project& live;
    std::vector<std::pair<Parameter*, Parameter*>> parameters;
    std::vector<std::size_t> backgrounds, extracted;
    std::vector<std::size_t> mode_families;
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
        if (!copy_parameter_states(image, source))
            throw std::logic_error("The accepted fit does not map onto the project");
        image.fit_result = source.fit_result;
        image.link()->fit_record = source.link()->fit_record;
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
        std::swap(live.link()->fit_record, image.link()->fit_record);
    }
};

}  // namespace

namespace {

// A part of the sequence as a coroutine. It waits before every fit, so one caller can show what the fit starts from
// and have Fit pressed, and another lets it go on at once. A part another one awaits runs inside it.
template <class T>
class Part {
public:
    struct promise_type;
    using Handle = std::coroutine_handle<promise_type>;
    struct Return {
        bool await_ready() const noexcept { return false; }
        std::coroutine_handle<> await_suspend(Handle ended) const noexcept {
            return ended.promise().caller ? ended.promise().caller : std::coroutine_handle<>(std::noop_coroutine());
        }
        void await_resume() const noexcept {}
    };
    struct promise_type {
        std::optional<T> value;
        std::exception_ptr error;
        std::coroutine_handle<> caller;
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

    void begin() { handle_.resume(); }
    bool done() const { return handle_.done(); }
    T take() {
        if (handle_.promise().error) std::rethrow_exception(handle_.promise().error);
        auto& value = handle_.promise().value;
        if (!value) throw std::logic_error("a part of the fit sequence was read before it ended");
        return std::move(*value);
    }

    bool await_ready() const noexcept { return false; }
    std::coroutine_handle<> await_suspend(std::coroutine_handle<> caller) noexcept {
        handle_.promise().caller = caller;
        return handle_;
    }
    T await_resume() { return take(); }

private:
    Handle handle_;
};

}  // namespace

// The sequence between fits: what one run_fit_sequence call used to keep as locals. Each step is a member so a
// caller can run the planned stages one at a time, or one fit at a time; the closing reintroduction and plateau fits
// run in close().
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

struct FitSequenceRun::State {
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
    // Each try of a stage has a number: a dataset's own cell fit belongs to the try that goes on from it.
    std::size_t tries = 0, seeded_try = 0;
    std::set<std::string> refit_left;    // kept parameters the closing refit does not free
    std::set<std::string> closing_kept;  // what was kept when the closing fit under way began
    // What the stage under way adds, for its shown name: settled at its first click and the same for every later one. Of
    // each click of a closing fit, what it frees when that is not everything its name says.
    void note_added(const Project& candidate) {
        if (!under_way || !under_way->added.empty()) return;
        Project pressed(candidate);
        const auto& name = under_way->name;
        std::set<std::string> tied;
        for (const auto& entry : parameter_entries(pressed))
            if (entry.parameter && entry.parameter->dependence != Dependence::Independent) tied.insert(entry.path);
        if (name != "plateau" && name != "one_fit" && name != "first_fit" && name != "refit") {
            for (const auto& path : under_way->tried)
                if (!tied.contains(path)) under_way->added.push_back(path);
            return;
        }
        const auto free = independent_free(pressed);
        if (under_way->subsets.empty()) {
            closing_kept = accepted_free;
            if (name == "refit") closing_kept.insert(refit_left.begin(), refit_left.end());
        }
        bool all = true;
        const auto covers = [&](const auto& paths) {
            return std::all_of(paths.begin(), paths.end(), [&](const auto& path) { return free.contains(path) || tied.contains(path); });
        };
        if (name == "one_fit" || name == "first_fit") {
            for (const auto& stage : plan.stages)
                if (stage.skipped.empty()) all = all && covers(stage.paths);
        } else {
            all = covers(closing_kept);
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
            note_sequence_rules(state.added_rules, *state.origin, candidate);
            auto& next_press = state.waiting.emplace(Waiting{&candidate, std::move(name), std::move(kind), std::move(mode), at, {}});
            state.note_added(candidate);
            // Each press shows the counts of the fit it starts: a one-bank seed's counts never reach the full press.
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
    Press press_cell(const Project& seed, const std::string& name) { return {*this, seed, name, "cell", "single"}; }
    Part<bool> run_planned(std::size_t index);
    Part<bool> run_closing();
    // Begins the stage after the last one, or the closing fits, up to its first fit.
    void begin_next();
    // Runs the fit the sequence waits before and goes on to the stage's next fit or its end.
    void go_on();
    void settle_part();
    bool started = false;  // the sequence's starting record has been reported

    const FitSequenceOptions options;
    FitSequenceReport report;
    std::unique_ptr<Project> accepted;
    std::unique_ptr<Project> origin;  // the start every stage began from, for the one-fit comparison
    FitSequencePlan plan;
    std::vector<std::string> bank_names;
    bool joint = false;     // several datasets: per-dataset stages and bank checks
    std::string mode;       // the fit entry every stage uses: single, joint or independent
    std::map<std::string, std::string> hold_rule;  // a parameter a stage held out of range or for a correlation -> why
    // A term whose own stage was undone or rejected, with why; the report lists it as held when nothing freed it later.
    std::map<std::string, std::string> left_by_stage;
    std::map<std::string, double> starts;
    std::map<std::string, double> before_stage;  // a released parameter -> its value before the stage that released it
    std::set<std::string> at_kept_value;         // an earlier-kept term a second try holds at its kept value instead
    std::map<std::string, double> held_at;       // what a fit held by a check -> the value every later fit holds it at
    std::map<std::string, std::string> refused_by_check;  // what any fit held for a physical check -> that check
    // The end's trial of terms held as undetermined, and how far it lowered the sum of squares, in
    // units of its reduced chi-square: not a number when the fit gave no result.
    bool telling = false;
    // Of the held terms one fit frees together, those it moves.
    // How far the first fit of all held terms lowered it, when that fit ended and did not rise.
    std::optional<double> together_drop;
    // Those of the same fit whose value is at least two of their s.u.
    std::set<std::string> well_together;
    static bool away_from_zero(const std::map<std::string, double>& places,
                               const std::string& path) {
        const auto place = places.find(path);
        return place != places.end() && place->second != 0.0;
    }
    std::set<std::string> moved_together;
    std::optional<ExpectedGains> together_gains;
    // The parameters the F-test kept at the end: no later fit judges them by their s.u. again.
    // `last_refit` is the refit that follows the trials; it holds nothing.
    std::set<std::string> told;
    bool last_refit = false;
    // Everything the project selects is fitted at once before any stage, each term from the
    // project's own value. `first_kept`: that fit is the result, so no stage runs.
    bool first_fit = false, first_asked = false, first_kept = false;
    // The displacement the refit at the end holds at zero.
    std::string at_zero;
    double drop = std::numeric_limits<double>::quiet_NaN();
    bool may_rise = false;  // the fit only puts held terms back, so its objective may end above the accepted one
    std::set<std::string> accepted_free;
    // The stage's tried list before any tie, and the directions its attempts so far freed as their own
    // parameters: a retry may make the other member of a mixed site the independent one.
    std::vector<std::string> stage_tried_initial, stage_independents;
    std::optional<FitResultBase> accepted_result;
    detail::FitRecordLater::Write write_record;  // the accepted fit's results files
    std::set<std::string> accepted_population;
    double accepted_wss = std::numeric_limits<double>::infinity();
    // The project before any relation of the sequence, as the first fit's starting record gives it, and its weighted
    // sum of squares: what the first accepted stage and the reported start are measured from.
    std::optional<FitResultBase> start_record;
    double start_wss = std::numeric_limits<double>::quiet_NaN();
    // Independent mode: each dataset where its own fits left it. A fit covers only the datasets it has something to
    // vary in, so two fits are compared over the datasets of the later one.
    std::map<std::string, BankMetric> bank_state;
    // The lowest sums the sequence has kept, its start included: of all datasets, and of each.
    double lowest_wss = std::numeric_limits<double>::infinity();
    std::map<std::string, double> lowest_bank;
    void take_banks(const std::vector<BankMetric>& banks) {
        for (const auto& bank : banks) {
            bank_state.insert_or_assign(bank.name, bank);
            const auto lowest = lowest_bank.emplace(bank.name, bank.chi_square).first;
            lowest->second = std::min(lowest->second, bank.chi_square);
        }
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
        std::set<std::string> varied;    // every direction the fit had free, kept or new
        std::vector<std::string> first;  // the new ones among them, named first
        bool may_rise = false;           // it only puts held terms back
        bool must_lower = false;         // an optional term, kept only when it lowers the objective
        bool unties = false;             // the release of a tie, a trial against the tied result
        bool from_start = false;         // the comparison: it starts at the project's start, not at the checkpoint
        // The terms this stage has held as undetermined that had a value before.
        std::vector<std::string> let_go = {};
    };
    // The one acceptance test of the sequence (ADR-0124): every stage, retry, closing fit and the one fit pass it, and
    // `adopt` takes nothing that did not. Empty when the fit may replace the checkpoint, else why not. A reason that
    // names parameters is what the caller holds for its refit.
    std::string admission(const Trial& judged, Covariance& covariance);
    double drop_of(const Trial& judged, const BankChange& change, double lowered) const;
    // The reduced chi-square of the data that `path` is fitted to.
    double reduced_for(const Trial& judged, const BankChange& change,
                       const std::string& path) const;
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
    std::map<std::string, std::string> released_in;
    std::set<std::string> zero_start_refused;  // a higher-order rise or decay not valid at zero: it keeps the project's value
    bool any_accepted = false;
    std::map<std::size_t, std::vector<std::string>> dropped_in;  // stage index -> members undone for a correlation or held out of range
    // Those of `at_kept_value` a second try after a refusal holds, at the kept value where zero is
    // neutral too.
    std::set<std::string> never_zeroed;
    // Widths held for the last kept fit alone, after a refusal, and free in the next.
    std::vector<std::string> widths_waiting;
    std::map<std::string, std::string> path_of;
    std::map<std::string, std::string> owner_of;  // independent mode: path -> the experiment whose fit varies it

    std::function<FitSequenceReport(const std::string&, const std::string&)> restore;
    std::function<Part<FitSequenceReport>(std::string, std::string)> finish;
    std::function<void(const FitSequenceStageOutcome&)> record;
    std::function<void(std::unique_ptr<Project>, StageFit, Covariance, const std::vector<std::string>&,
                       const std::string&)>
        adopt;
    std::function<Part<FitSequenceReport>(std::string, FitSequenceStageOutcome&)> fell_back;
    std::function<void(Project&)> report_counts;  // tells the caller what the next fit frees and holds
    // A shown fit's counts, taken when its press is prepared and sent once the caller runs it.
    std::optional<FitSequenceCounts> shown_counts;
    std::function<void(const FitResultBase&)> count_iterations;
    std::function<bool()> cancelled;
    std::function<void(const FitResultBase&)> begin_from;
    std::function<void(const Project&)> sample_start;
    // `project` as a stage's fit starts: its free set, and its relations added or released. The reason when refused.
    std::function<std::string(const FitSequenceStage&, const std::vector<std::string>&, Project&,
                              std::vector<std::string>& ties, std::vector<std::string>& tied)>
        prepare;
    // Whether the model is valid with this term at zero. A higher-order rise or decay coefficient is not when its base
    // alone is not positive (there is no peak), or when a fit from zero was refused or ended worse (ADR-0124, 2026-12-24).
    bool zero_valid(Project& project, const std::string& path) const {
        if (!higher_order_rise_or_decay(term_of(path))) return true;
        if (zero_start_refused.contains(path)) return false;
        const auto values = values_of(project);
        const auto base = values.find(base_term_path(path));
        return base != values.end() && std::isfinite(base->second) && base->second > 0;
    }
    // Whether a stage starts this term at zero when it first releases it.
    bool zero_start(Project& project, const std::string& path) const { return starts_at_zero(path) && zero_valid(project, path); }
    // The value a check holds a parameter at: zero where that is neutral, else what it was before its stage, or, in a
    // second try, what the kept result has. One that did not lower the objective stays at the project's own value, also
    // when its stage started it at zero: the kept result has that value, and zero could take away what it gives.
    double held_value(const std::string& path, std::string_view rule) const {
        const bool to_zero = rule != "not_lower" && !never_zeroed.contains(path);
        if (neutral_at_zero(path) && to_zero && zero_valid(*accepted, path)) return 0.0;
        if (!at_kept_value.contains(path))
            if (const auto found = before_stage.find(path); found != before_stage.end()) return found->second;
        const auto now = values_of(*accepted);
        const auto at = now.find(path);
        return at != now.end() ? at->second : std::numeric_limits<double>::quiet_NaN();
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
        const auto follows = [&](const std::string& path) {
            const auto copy = parameters.find(path);
            if (copy == parameters.end() || !parametric_shared(*accepted, *copy->second)) return false;
            return std::ranges::any_of(shared_group(*accepted, *copy->second), [&](const Parameter* member) {
                const auto found = paths.find(member);
                return member != copy->second && found != paths.end() && accepted_free.contains(found->second);
            });
        };
        // What the plan left out is listed already.
        std::erase_if(report.held, [&](const FitSequenceHeld& row) { return follows(row.path); });
        std::set<std::string> listed;
        for (const auto& row : report.held) listed.insert(row.path);
        auto rules = hold_rule;
        rules.insert(left_by_stage.begin(), left_by_stage.end());
        for (const auto& [path, rule] : rules)
            if (!accepted_free.contains(path) && !listed.contains(path) && !follows(path)) {
                const auto value = values.find(path);
                report.held.push_back({path, rule, value == values.end() ? std::numeric_limits<double>::quiet_NaN() : value->second});
            }
    }
    // Notes the terms an undone or rejected stage tried, under the rule that ended it.
    void leave(const std::vector<std::string>& tried, std::string why) {
        if (why.starts_with("reduced_set_failed:")) why.erase(0, std::string_view("reduced_set_failed:").size());
        why = why.substr(0, why.find_first_of(":;"));
        if (why.empty() || why == "cancelled") return;
        for (const auto& path : tried) left_by_stage.emplace(path, why);
    }
    // Holds what `failure` names. A physical check keeps the accepted value (ADR-0124), the others put it back.
    void hold_for(const std::string& failure, const std::vector<std::string>& held) {
        const auto rule = hold_rule_of(failure);
        for (const auto& path : held) {
            hold_rule[path] = rule;
            if (rule == "negative" || rule.starts_with("physical_check:")) refused_by_check[path] = rule;
            if (!rule.starts_with("physical_check:") || lorentzian(path)) held_at[path] = held_value(path, rule);
        }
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
    std::function<Part<std::string>(const FitSequenceStage&, const std::vector<std::string>&, StageFit&, Covariance&,
                                    std::unique_ptr<Project>&, FitSequenceStageOutcome&, std::vector<std::string>&,
                                    const char* kind)>
        attempt, solve;  // one fit of a stage and its checks; attempt also records why it was not kept
    std::function<void(const std::vector<std::string>&, const std::vector<std::string>&, FitSequenceStageOutcome&)>
        tried_independents;
    std::function<double()> prior_chi_square;
    std::function<bool(const Covariance&)> strong_pair;
    std::function<Part<FitSequenceStageOutcome>(std::string, std::vector<std::string>)> final_attempt;
    std::function<Part<bool>()> tell_held;
    std::function<Part<bool>()> judge_displacements;
    // What a stage has held as undetermined so far and had a value in the kept result.
    std::function<std::vector<std::string>(const FitSequenceStageOutcome&)> let_go;
    bool keeping_tie = false;  // the held refit after a refused FCJ release: the tie stays
    std::map<std::string, std::string> comparison_refused;  // what a check refused in a one fit that was not kept
    bool relation_kept = false;  // a stage added its relation and had nothing left to fit
    bool one_fit_ran = false;  // the one fit of everything got as far as its Fit
    std::unique_ptr<Project> one_fit_shown;  // the project as the last one fit left it on screen
    std::set<std::string> added_rules;       // the constraints any fit of the sequence added, kept or not
    // One stage to its end. `last`: an optional term's trial after the plateau, kept whole or not at all.
    std::function<Part<std::optional<FitSequenceReport>>(FitSequenceStage, bool last, FitSequenceStageOutcome&)> step;
    std::function<Part<FitSequenceReport>()> close;
    std::function<Part<bool>()> one_fit;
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
    // What the F-test allows for the terms of `scope` held as undetermined at another value than
    // the project's.
    const auto held_worth = [&](const std::string& scope, double end, std::size_t points) {
        const auto here = [&](const std::string& path) {
            const auto owner = owner_of.find(path);
            return scope.empty() || owner == owner_of.end() || owner->second == scope;
        };
        const auto held = std::ranges::count_if(report.held, [&](const auto& row) {
            const auto start = starts.find(row.path);
            return row.rule == "undetermined" && start != starts.end() && start->second != 0.0 &&
                   row.value != start->second && here(row.path);
        });
        const double dof = static_cast<double>(points) -
                           static_cast<double>(std::ranges::count_if(accepted_free, here));
        return dof > 0 ? kTold * static_cast<double>(held) * end / dof : 0.0;
    };
    const auto compare = [&](const std::string& scope, double start, double end, std::size_t n_start, std::size_t n_end) {
        if (n_start != n_end) return;  // other points: the two sums are not of one kind
        double limit = start * (1.0 + share) + kSumRounding * static_cast<double>(n_start);
        if (less_held) limit = std::max(limit, start + held_worth(scope, end, n_end));
        if (!(end > limit) || end / limit <= most) return;
        most = end / limit;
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

double FitSequenceRun::State::drop_of(const Trial& judged, const BankChange& change,
                                      double lowered) const {
    const auto& first = judged.first;
    if (mode == "independent" && first.size() == 1)
        if (const auto owner = owner_of.find(first.front()); owner != owner_of.end()) {
            const auto of = [&](const std::vector<BankMetric>& banks) {
                return std::ranges::find(banks, owner->second, &BankMetric::name);
            };
            const auto before = of(change.before), after = of(change.after);
            if (before != change.before.end() && after != change.after.end())
                return (before->chi_square - after->chi_square) /
                       reduced_for(judged, change, first.front());
        }
    return lowered / judged.fitted.result.reduced_chi_square;
}

std::string FitSequenceRun::State::admission(const Trial& judged, Covariance& covariance) {
    admitted = nullptr;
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
    if (telling) drop = drop_of(judged, change, baseline - wss);
    if (telling && judged.first.size() > 1 && !together_drop) {
        together_drop =
            unfinished.empty() && wss <= baseline ? drop : std::numeric_limits<double>::infinity();
        well_together = determined(judged.candidate, judged.first);
        moved_together =
            moved(judged.from, judged.candidate, {judged.first.begin(), judged.first.end()});
        if (std::isfinite(*together_drop))
            together_gains = expected_gains(judged.from, judged.candidate, judged.first,
                                            covariance_of(judged.fitted, path_of, owner_of));
    }
    // A fit of Pawley intensities can end a little above its start. It has risen only when it ends
    // more than 2 % above the lowest sum kept so far, so that small rises do not add up.
    const double rounding = 1e-12 * std::max(1.0, baseline);
    double limit = baseline + rounding;
    // A refit with a term held as undetermined rises by what that term was worth. It has not risen
    // either while that is no more than the F-test allows for one parameter: the fit is as good
    // without the term.
    const bool intensities = result.intensity_columns > 0 && !last_refit;
    if (intensities || !judged.let_go.empty()) {
        double lowest = lowest_wss;
        if (mode == "independent") {
            lowest = 0;
            for (const auto& bank : change.before) {
                const auto at = lowest_bank.find(bank.name);
                lowest += at == lowest_bank.end() ? bank.chi_square : at->second;
            }
        }
        if (intensities) limit = std::max(limit, lowest * (1.0 + kBankAllowance) + rounding);
        double worth = 0;
        for (const auto& path : judged.let_go) worth += kTold * reduced_for(judged, change, path);
        limit = std::max(limit, lowest + worth + rounding);
    }
    // Whether a displacement may be zero is asked against the result that has it below zero.
    if (!at_zero.empty())
        limit = baseline + kTold * reduced_for(judged, change, at_zero) + rounding;
    const bool rose = !judged.may_rise && wss > limit;
    // The comparison's refits may still bring it down, so what the other checks name comes first there.
    // A stage fit that ended above where it began is worse whether or not it finished: it is undone, not handed back.
    if (rose && !judged.from_start) return "objective_rose";
    if (!unfinished.empty()) return "not_converged:" + unfinished;
    const bool lower = wss < baseline - 1e-9 * std::max(1.0, baseline);
    // A freed parameter never raises the objective, so an unchanged one keeps the simpler tie.
    if (judged.unties && !lower) return "not_lower";
    if (const auto check = negative_lorentzian(judged.candidate, judged.varied, judged.first); !check.empty()) return "check_failed:" + check;
    if (const auto check = physical_check(judged.from, judged.candidate); !check.empty())
        return check.starts_with("check_unavailable:") ? check : "check_failed:" + check;
    covariance = covariance_of(judged.fitted, path_of, owner_of);
    // Every direction the fit varied has to be determined by it, the kept ones as much as the new ones.
    auto varied = judged.varied;
    if (mode == "independent")
        std::erase_if(varied, [&](const std::string& path) {
            const auto owner = owner_of.find(path);
            return owner != owner_of.end() && std::ranges::none_of(result.banks, [&](const auto& bank) { return bank.name == owner->second; });
        });
    if (!covariance.available) {
        auto unknown = without_su(judged.candidate, covariance.population, varied, true);
        // A fit that gave none at all says nothing about the kept ones: what it added is what it could not tell.
        if (unknown.empty() && !judged.first.empty())
            unknown = without_su(judged.candidate, covariance.population, {judged.first.begin(), judged.first.end()}, false);
        return unknown.empty() ? "missing_covariance" : "check_failed:" + unknown;
    }
    if (!covariance.unknown_in_limit.empty()) return "check_unavailable:limit_parameter:" + covariance.unknown_in_limit;
    // One term alone that lowers the fit this much is told by the data, wherever zero lies.
    if (telling && judged.first.size() == 1 && drop > kTold &&
        gave_value(judged.candidate, judged.first.front()))
        varied.erase(judged.first.front());
    if (telling || last_refit || first_fit)
        for (const auto& path : told) varied.erase(path);
    // What was determined before a displacement went to zero is not held for that.
    if (const auto weak = undetermined(judged.candidate, covariance.pairs, varied);
        !weak.empty() && at_zero.empty())
        return "check_failed:" + weak;
    // The comparison has no drop of its own for a strong pair, as a stage has.
    if (judged.from_start && strong_pair(covariance)) return "correlation";
    if (joint)
        if (const auto check = component_check(change.names, change.before, change.after); !check.empty()) return check;
    if (judged.from_start && any_accepted && !lower) return "not_lower";
    if (rose) return "objective_rose";
    if (judged.must_lower && !lower) {
        std::string names;
        for (const auto& path : judged.first) names += (names.empty() ? "" : " ") + path;
        return "check_failed:not_lower:" + names;
    }
    admitted = &judged.candidate;
    admitted_banks = change.after;
    return {};
}

// A fit's starting record with the sequence's own start in it, on that fit's parameter count: the
// relations just added may have moved a value, which is not where the project started.
IterationRecord FitSequenceRun::State::from_start(IterationRecord pre_fit) const {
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
// the pooled probe before a cell seed, else the stage's fit): the same record as the first row's
// chi_square_before. A one-bank seed fit reports neither its start nor its iterations, whose
// chi-square is not the whole scope's. Taken after each press: the callbacks are the ones of the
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

FitSequenceRun::State::State(Project& project, const FitSequenceOptions& given)
    : options(with_given_paths(project, given)) {
    // Every fit runs on a copy; the project is written once, at the end, so restoring it is not writing it.
    restore = [this](const std::string& status, const std::string& reason) {
        report.status = status;
        report.reason = reason;
        report.project_restored = true;
        report.relations_added.clear();
        // Why nothing was kept, and the last trial's agreement, whenever a stage ran; a Stop reports neither.
        if (status != "cancelled" && !report.stages.empty()) {
            list_held();
            if (!any_accepted) report.trial = last_trial;
        }
        return report;
    };
    accepted = std::make_unique<Project>(project);
    try {
        select_scope(*accepted, options);
        // A linked file that is not there leaves its experiment without data: refused before any stage is shown.
        if (const auto missing = fit_sequence_missing_data(*accepted, options); !missing.empty())
            throw std::invalid_argument(missing);
        const auto generated = estimate_missing_backgrounds(*accepted);
        plan = plan_selected(*accepted, options, generated);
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

    finish = [this](std::string given_status, std::string given_reason) -> Part<FitSequenceReport> {
        // The sequence never ends worse than one fit of everything it set out to fit, from the same start.
        // After a fit that used up its iterations there is no other: the last accepted stage stands.
        bool lower = false;
        const bool stages_kept = any_accepted;
        const auto stop_at = [&](const std::string& reason) {
            if (const auto rule = unfinished_reason(reason); !rule.empty()) {
                given_status = "handed_back";
                given_reason = rule;
            }
        };
        if (!first_kept && !given_reason.starts_with("not_converged:") &&
            (any_accepted ? given_status == "completed" || given_status == "handed_back"
                          : given_status == "handed_back")) {
            lower = co_await one_fit();
            if (!lower && report.one_fit) stop_at(report.one_fit->reason);
        }
        // The undone fit is followed by a fit of the boxes that were kept, as a user would end; shown or not, so both
        // keep the same result.
        if (!first_kept && one_fit_ran && !lower && any_accepted &&
            !given_reason.starts_with("not_converged:") && !cancelled()) {
            // What a check refused in the one fit is not freed again by the refit: it stays where the kept result has it.
            const auto rules = hold_rule;
            const auto places = held_at;
            std::vector<std::string> taken;
            for (const auto& [path, rule] : comparison_refused)
                if (accepted_free.erase(path)) {
                    taken.push_back(path);
                    hold_rule[path] = rule;
                    if (!rule.starts_with("physical_check:") || lorentzian(path)) held_at[path] = held_value(path, rule);
                }
            refit_left = {taken.begin(), taken.end()};
            FitSequenceStageOutcome refit;
            refit.name = "refit";
            refit.status = "skipped";
            // A recovery needs a visible change: other independent boxes or relations than the one fit had, as the
            // project shows them. Without one the refit would repeat the last kept fit, so the run ends on the Undo with the kept
            // result, and says nothing else could be tried (decision record 2026-12-21 02:50). The skipped refit keeps
            // its row, so a report always says how the run ended.
            // The change left to show is judged after the Undo, the same one the desktop clicks.
            Project recovery(*accepted);
            set_free(recovery, accepted_free);
            Project kept(*accepted);
            const auto undo = sequence_undo(*one_fit_shown, kept, added_rules, true,
                                            [](const ParameterEntry&) { return SequenceFields{true, true}; });
            if (undo) {
                Edit::restore_relations(*one_fit_shown, *undo)();
                apply_relations(*one_fit_shown);
            }
            if (shown_selection(recovery) != shown_selection(*one_fit_shown)) refit = co_await final_attempt("refit", std::vector<std::string>());
            else {
                FitSequenceStageOutcome same = refit;
                same.reason = "same_selection";
                report.stages.push_back(std::move(same));
            }
            if (refit.status != "accepted") {
                accepted_free.insert(taken.begin(), taken.end());
                hold_rule = rules;
                held_at = places;
            }
            stop_at(refit.reason);
        }
        if (any_accepted && (lower || given_status == "completed") && !cancelled()) {
            co_await tell_held();
            co_await judge_displacements();
        }
        // A Stop during the one fit or the refit after it keeps the project as it was, as a Stop in any stage does.
        if (cancelled()) co_return restore("cancelled", "cancelled");
        const std::string status = lower ? "completed" : given_status;
        // With no stage kept, a fit of Pawley intensities may be kept a little above the start.
        const bool higher = lower && !stages_kept && accepted_wss > start_wss_of(*accepted_result);
        const std::string reason = higher  ? "one_fit_kept"
                                   : lower ? "one_fit_lower"
                                           : given_reason;
        if (!any_accepted && status != "completed") co_return restore(status, reason);
        // The widths a refused stage held, when no later fit was kept with them free: the result
        // has them held.
        for (const auto& path : widths_waiting)
            if (accepted_free.erase(path)) hold_rule.emplace(path, "engine_refusal");
        if (status == "completed" || status == "handed_back") list_held();
        // Terms the rules hold may cost a little and the result stands, with a note. A larger loss gives the project back.
        // Datasets fitted together are judged by their sum, and one that paid for the others is noted.
        if (any_accepted) {
            const bool each = mode == "independent";
            report.rise = rise_above_start(kBankAllowance, each, true);
            if (report.rise) {
                std::string stage;
                for (const auto* outcome : report.in_order())
                    if (outcome->status == "accepted" || outcome->status == "reduced") stage = outcome->name;
                StageFit given_up;
                given_up.result = *accepted_result;
                given_up.wss = accepted_wss;
                last_trial.reset();
                note_trial(stage, given_up, *accepted);
                report.trial = last_trial;
                for (auto& row : report.held)
                    if (const auto start = starts.find(row.path); start != starts.end()) row.value = start->second;
                co_return restore("handed_back", status == "handed_back" ? reason : "objective_rose");
            }
            report.rise = rise_above_start(kSameMinimum, each);
            if (!report.rise && !each) report.rise = rise_above_start(kBankAllowance, true);
        }
        // The record is the last accepted fit's; its iterations are the whole run's, and so is its time, set at the end.
        if (accepted_result) {
            accepted_result->iterations = iterations;
            accepted_result->multistart_probe_iterations = probe_iterations;
            accepted->fit_result.iterations = iterations;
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
                                     .unit = unit_of(*entry.parameter),
                                     .scope = entry.block_name};
            // The machine record's key for the same value (param.<label>); the short form when the engine gave none.
            const auto engine_label = accepted_result ? accepted_result->engine_labels.find(entry.path)
                                                      : std::map<std::string, std::string>::const_iterator{};
            row.label = accepted_result && engine_label != accepted_result->engine_labels.end() ? engine_label->second
                                                                                                 : label_of(row.name);
            if (const auto start = starts.find(entry.path); start != starts.end()) row.start = start->second;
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
                                     .stage = "magnetic",
                                     .value = entry.parameter->value,
                                     .su = std::nullopt,
                                     .su_reason = "set_by_modes",
                                     .unit = unit_of(*entry.parameter),
                                     .scope = entry.block_name};
            row.label = entry.row_label + "." + entry.name;
            report.moments.push_back(std::move(row));
        }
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
        std::string refused;
        try {
            adopt_fit_sequence(*live, *accepted);
        } catch (const std::exception& error) {
            clear_result(report);
            refused = std::string("internal_error: ") + error.what();
        }
        if (!refused.empty()) co_return restore("refused", refused);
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
                write_record(*report.result);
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
    };
    adopt = [this](std::unique_ptr<Project> candidate, StageFit fit, Covariance covariance,
                           const std::vector<std::string>& released, const std::string& stage) {
        if (candidate.get() != std::exchange(admitted, nullptr)) throw std::logic_error("A fit that was not admitted cannot be kept");
        const auto before = values_of(*accepted);
        widths_waiting.clear();
        for (const auto& path : released) {
            released_in.emplace(path, stage);
            if (const auto found = before.find(path); found != before.end()) before_stage.emplace(path, found->second);
            held_at.erase(path);
        }
        accepted_free.insert(released.begin(), released.end());
        accepted_population = std::move(covariance.population);
        accepted_wss = fit.wss;
        lowest_wss = std::min(lowest_wss, accepted_wss);
        take_banks(admitted_banks);
        accepted_result = std::move(fit.result);
        write_record = std::move(fit.write_record);
        accepted = std::move(candidate);
        any_accepted = true;
        trial_kept = true;
    };
    fell_back = [this](std::string reason, FitSequenceStageOutcome& outcome) -> Part<FitSequenceReport> {
        // A closing trial that cannot go on is refused as the plateau is; it is the run that hands back.
        outcome.status = outcome.name == "reintroduction" ? "rejected" : "handed_back";
        outcome.reason = reason;
        record(outcome);
        co_return co_await finish("handed_back", outcome.reason);
    };
    report_counts = [this](Project& prepared) {
        if (!callbacks->on_counts && !options.shown) return;
        // A shown press counts on a copy, so the fit it waits for starts from the candidate as it was.
        std::optional<Project> copy;
        if (options.shown) copy.emplace(prepared);
        Project& candidate = copy ? *copy : prepared;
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
        begin_from(fit_once(untouched, {{}, [] { return true; }, {}, {}, {}}, mode, kIterationCeiling).result);
    };
    prepare = [this](const FitSequenceStage& stage, const std::vector<std::string>& group, Project& candidate,
                     std::vector<std::string>& ties, std::vector<std::string>& tied) -> std::string {
        auto free = accepted_free;
        free.insert(group.begin(), group.end());
        set_free(candidate, free);
        put_back(candidate, held_at, free);
        if (stage.name != "reintroduction") {
            std::map<std::string, double> zero;
            for (const auto& path : group)
                if (!released_in.contains(path) && zero_start(candidate, path)) zero[path] = 0.0;
            if (!zero.empty()) put_back(candidate, zero, accepted_free);
        }
        const char* refused = "";
        try {
            if (stage.name == "adp" && !options.keep_distinct_adp) {
                refused = "mixed_site_relation_refused";
                ties = tie_mixed_sites(candidate, options, group, &tied);
            } else if (stage.name == "asymmetry" || stage.name == "reintroduction") {
                refused = "fcj_relation_refused";
                ties = tie_fcj_apertures(candidate, group, &tied);
            } else if (stage.name == "scale") {
                refused = "magnetic_scale_relation_refused";
                ties = tie_magnetic_scales(candidate, options, group, &tied);
            } else if (stage.name == "asymmetry_release" && !keeping_tie && !release_fcj_tie(candidate, group)) {
                return "no_tie";
            }
        } catch (const std::exception&) {
            if (!*refused) throw;
            return refused;
        }
        return {};
    };
    attempt = [this](const FitSequenceStage& stage, const std::vector<std::string>& group,
                     StageFit& fitted, Covariance& covariance, std::unique_ptr<Project>& candidate,
                     FitSequenceStageOutcome& outcome, std::vector<std::string>& ties, const char* kind) -> Part<std::string> {
        const auto before = outcome.fits.size();
        const auto failure = co_await solve(stage, group, fitted, covariance, candidate, outcome, ties, kind);
        if (outcome.fits.size() > before) outcome.fits.back().reason = failure;
        co_return failure;
    };
    solve = [this](const FitSequenceStage& stage, const std::vector<std::string>& group,
                             StageFit& fitted, Covariance& covariance, std::unique_ptr<Project>& candidate,
                             FitSequenceStageOutcome& outcome, std::vector<std::string>& ties, const char* kind) -> Part<std::string> {
        if (cancelled()) co_return "cancelled";
        candidate = std::make_unique<Project>(*accepted);
        ties.clear();
        std::vector<std::string> tied;
        ++tries;
        if (const auto refused = prepare(stage, group, *candidate, ties, tied); !refused.empty()) co_return refused;
        // A tied peer follows its owner: the fit does not try it as a parameter of its own.
        if (stage.name == "adp" ? !options.keep_distinct_adp
                                : stage.name == "asymmetry" || stage.name == "scale" || !tied.empty())
            tried_independents(group, tied, outcome);
        // Everything left follows a parameter that is held: the relation is all there is to add.
        if (!ties.empty()) {
            const auto walks = parameter_entries(*candidate);
            const auto fitted_here = fitted_experiments(*candidate);
            if (std::none_of(walks.begin(), walks.end(), [&](const auto& entry) {
                    return entry.parameter && entry.parameter->free.get() && in_scope(*candidate, entry, fitted_here);
                }))
                co_return "relation_only";
        }
        if (!options.shown) report_counts(*candidate);  // a shown press counts when it is pressed
        outcome.cell_anchors.clear();
        // The sequence's starting record, taken once Fit is pressed and before any fit moves a value.
        bool sampled = accepted_result.has_value();
        const auto sample = [&] {
            if (std::exchange(sampled, true)) return;
            // Before the sequence moved any value, by a relation or by starting a term at zero,
            // and in independent mode over every dataset it will fit.
            if (!start_record &&
                (!ties.empty() || !report.relations_added.empty() || mode == "independent" ||
                 values_of(*candidate) != values_of(*origin))) {
                Project untied(*origin);
                auto free = accepted_free;
                free.insert(group.begin(), group.end());
                set_free(untied, free);
                sample_start(untied);
                if (cancelled()) return;
            }
            if (!stage.cell_anchors.empty()) {
                Project baseline(*candidate);
                // Ask the native provider for its exact starting mask and WSS without taking a descent step.
                const auto probe = fit_once(baseline, {{}, {}, {}, pooled().on_start, {}}, mode, kIterationCeiling, {}, true).result;
                begin_from(probe);
                outcome.chi_square_before = from_start(probe.pre_fit).reduced_chi_square;
            }
        };
        // A Fit pressed whose fit has no row yet: a fit the engine throws on still gets one.
        bool clicked = false;
        std::string clicked_kind, clicked_bank;
        try {
            for (const auto& anchor : stage.cell_anchors) {
                if (std::none_of(anchor.paths.begin(), anchor.paths.end(), [&](const auto& path) {
                        return contains(group, path);
                    })) continue;
                Project seed(*candidate);
                FitSequenceOptions anchor_scope_options;
                anchor_scope_options.experiments = {anchor.bank};
                select_scope(seed, anchor_scope_options);
                // The joint step can keep relations whose targets the one-bank seed cannot see: the seed is
                // skipped, the report says so, and the joint fit starts from the project's values (ADR-0124).
                if (!anchor_keeps_aliases(seed)) {
                    FitSequenceCellAnchor skipped = anchor;
                    skipped.skipped = "relation_outside_bank";
                    outcome.cell_anchors.push_back(std::move(skipped));
                    continue;
                }
                const auto anchor_scope = fitted_experiments(seed);
                for (auto& entry : parameter_entries(seed))
                    if (entry.parameter && (!in_scope(seed, entry, anchor_scope) ||
                        (entry.category == "cell" && !contains(anchor.paths, entry.path)) ||
                        (entry.category == "instrument" && entry.name.starts_with("calib_d_to_tof_"))))
                        entry.parameter->free = false;
                if (iterations_left(*accepted, outcome, mode == "independent" ? anchor.bank : std::string()) < 1)
                    co_return "not_converged:max_iterations";
                co_await press_cell(seed, stage.name);
                std::tie(clicked, clicked_kind, clicked_bank) = std::tuple{true, std::string("cell"), anchor.bank};
                sample();
                // Pressed, then stopped before the solver started: the press keeps its row.
                if (cancelled()) {
                    outcome.fits.push_back({.kind = "cell", .reason = "cancelled", .held = outcome.retry_removed, .bank = anchor.bank});
                    co_return "cancelled";
                }
                FitSequenceCallbacks seeding = *callbacks;
                seeding.on_start = {};
                seeding.on_iteration = {};
                const auto seeded = fit_once(seed, seeding, "single",
                                             iterations_left(*accepted, outcome, mode == "independent" ? anchor.bank : std::string()));
                count_iterations(seeded.result);
                clicked = false;
                note_fit(seeded.result, mode, "cell", outcome, anchor.bank);
                note_trial(stage.name, seeded, seed);
                if (seeded.result.status == FitStatus::CANCELLED || cancelled()) {
                    outcome.fits.back().reason = "cancelled";
                    co_return "cancelled";
                }
                if (seeded.result.status == FitStatus::ERROR)
                    co_return "engine_refusal: the anchored cell fit failed";
                if (const auto rule = unfinished_rule(seeded.result); !rule.empty()) co_return "not_converged:" + rule;
                for (auto& entry : parameter_entries(*candidate))
                    if (contains(anchor.paths, entry.path) && contains(group, entry.path)) {
                        auto value = seeded.result.values.find(entry.path);
                        if (value == seeded.result.values.end()) value = seeded.result.values.find(edi_name_of(entry));
                        if (value == seeded.result.values.end() || !std::isfinite(value->second))
                            co_return "check_unavailable:cell_anchor:" + anchor.bank;
                        entry.parameter->value = value->second;
                    }
                outcome.cell_anchors.push_back(anchor);
                // What this fit gave, on the project the stage's own fit goes on from.
                auto shown = std::make_shared<Project>(*candidate);
                std::map<std::string, Uncertainty> su;
                for (const auto& entry : parameter_entries(seed))
                    if (entry.parameter && contains(anchor.paths, entry.path)) su[entry.path] = entry.parameter->uncertainty.get();
                for (auto& entry : parameter_entries(*shown)) {
                    const auto found = su.find(entry.path);
                    if (!entry.parameter || found == su.end()) continue;
                    entry.parameter->uncertainty = found->second;
                }
                complete_relations(*shown);
                trial = std::move(shown);
                seeded_try = tries;
            }
            if (iterations_left(*accepted, outcome) < 1) co_return "not_converged:max_iterations";
            co_await press(*candidate, stage.name, kind);
            std::tie(clicked, clicked_kind, clicked_bank) = std::tuple{true, std::string(kind), std::string()};
            sample();
            if (cancelled()) {
                outcome.fits.push_back({.kind = kind, .reason = "cancelled", .held = outcome.retry_removed});
                co_return "cancelled";
            }
            fitted = fit_once(*candidate, pooled(), mode, iterations_left(*accepted, outcome),
                              mode == "independent" ? bank_limits(*accepted, outcome, bank_names) : std::map<std::string, int>());
            count_iterations(fitted.result);
            if (std::isfinite(fitted.wss)) trial = std::make_shared<const Project>(*candidate);
            note_trial(stage.name, fitted, *candidate);
            begin_from(fitted.result);
            if (!accepted_result && stage.cell_anchors.empty())
                outcome.chi_square_before = from_start(fitted.result.pre_fit).reduced_chi_square;
            if (mode == "independent") note_before(fitted, outcome);
        } catch (const std::exception& error) {
            // The click happened: the attempt keeps its row, with no iterations.
            if (clicked) outcome.fits.push_back({.kind = clicked_kind, .held = outcome.retry_removed, .bank = clicked_bank});
            co_return std::string("engine_refusal: ") + error.what();
        }
        const auto& result = fitted.result;
        outcome.chi_square_after = result.reduced_chi_square;
        outcome.rwp = result.rwp;
        outcome.stopping_rule = result.stopping_rule;
        note_fit(result, mode, kind, outcome);
        outcome.residual_windows.clear();
        for (const auto index : fit_context(*candidate)) {
            const auto& bank = *candidate->experiments[index];
            if (!bank.data || bank.calculation_only) continue;
            outcome.residual_windows.push_back(pattern_misfit_json(capture_pattern(*candidate, index),
                std::string(bank.name.value()), 8, 3, "stage_fit"));
        }
        // A fit Stop ended while it ran keeps its row as a stopped one.
        if (result.status == FitStatus::CANCELLED || cancelled()) {
            outcome.fits.back().reason = "cancelled";
            co_return "cancelled";
        }
        auto varied = accepted_free;
        varied.insert(group.begin(), group.end());
        const bool optional = stage.name != "asymmetry_release" && !group.empty() && std::all_of(group.begin(), group.end(), optional_term);
        const auto refused =
            admission({.fitted = fitted,
                       .candidate = *candidate,
                       .from = *accepted,
                       .varied = std::move(varied),
                       .first = group,
                       .may_rise = may_rise,
                       .must_lower = optional,
                       .unties = stage.name == "asymmetry_release" && !keeping_tie,
                       .let_go = let_go(outcome)},
                      covariance);
        // This fit's strongest pair, whatever retry it is: a correlation drop keeps the pair that caused it.
        if (covariance.available) {
            outcome.pair_first.clear();
            outcome.pair_second.clear();
            outcome.pair_correlation = std::numeric_limits<double>::quiet_NaN();
        }
        for (const auto& pair : covariance.pairs)
            if (!std::isfinite(outcome.pair_correlation) || std::abs(pair.correlation) > std::abs(outcome.pair_correlation)) {
                outcome.pair_first = pair.first;
                outcome.pair_second = pair.second;
                outcome.pair_correlation = pair.correlation;
            }
        co_return refused;
    };
    let_go = [this](const FitSequenceStageOutcome& outcome) {
        std::vector<std::string> paths;
        if (telling || last_refit || outcome.retry_removed.empty()) return paths;
        const auto values = values_of(*accepted);
        for (const auto& path : outcome.retry_removed) {
            const auto rule = hold_rule.find(path);
            const auto value = values.find(path);
            const auto place = held_at.find(path);
            // Held where the kept result has it, a term costs nothing.
            if (rule != hold_rule.end() && rule->second == "undetermined" &&
                place != held_at.end() && value != values.end() && value->second != 0.0 &&
                value->second != place->second && !contains(paths, path))
                paths.push_back(path);
        }
        return paths;
    };
    prior_chi_square = [this] {
        return accepted_result ? accepted_result->reduced_chi_square : std::numeric_limits<double>::quiet_NaN();
    };
    strong_pair = [this](const Covariance& covariance) {
        return std::any_of(covariance.pairs.begin(), covariance.pairs.end(), [this](const Pair& pair) {
            const bool first = accepted_population.contains(pair.first);
            const bool second = accepted_population.contains(pair.second);
            if (pair.one_limit && first == second && (first || pair.from_limit)) return false;
            return std::abs(pair.correlation) > 0.99;
        });
    };

    step = [this](FitSequenceStage stage, bool last, FitSequenceStageOutcome& outcome) -> Part<std::optional<FitSequenceReport>> {
        const FinalAction waiting_on([this, before = std::exchange(under_way, &outcome)] { under_way = before; });
        outcome.name = stage.name;
        outcome.scope = stage.scope;
        outcome.tried = stage.paths;
        stage_tried_initial = outcome.tried;
        stage_independents.clear();
        outcome.chi_square_before = prior_chi_square();
        // A hand-back keeps the last accepted checkpoint as it was: what this stage's retries took out of the kept
        // population goes back, with the values it was held at, while its row keeps the attempts. A hold on anything
        // else stays listed, as it says why the run handed back.
        const auto kept_free = accepted_free;
        const auto kept_places = held_at;
        const auto kept_drops = dropped_in;
        const auto hand_back = [this, &outcome, kept_free, kept_places, kept_drops](std::string why) {
            for (const auto& path : kept_free) hold_rule.erase(path);
            accepted_free = kept_free;
            held_at = kept_places;
            dropped_in = kept_drops;
            return fell_back(std::move(why), outcome);
        };
        if (!stage.skipped.empty()) {
            outcome.status = "skipped";
            outcome.reason = stage.skipped;
            record(outcome);
            co_return std::optional<FitSequenceReport>();
        }
        StageFit fitted;
        Covariance covariance;
        std::unique_ptr<Project> candidate;
        auto group = stage.paths;
        std::vector<std::string> ties;
        std::vector<std::string> held_from_accepted;
        // Kept width terms held for this stage alone, after the engine refused its fit.
        std::vector<std::string> widths;
        // A fit that fails gets one more try with the other value of each term whose value was a choice (ADR-0124): a
        // higher-order rise or decay the engine refuses at zero, or whose fit from zero ends worse, starts from the
        // project's value; an earlier-kept term this stage holds, when the fit with it put back before its stage ends
        // worse, is held at its kept value. The second try is judged by the same checks as the first.
        const auto second_try = [&](const std::string& why) {
            bool again = false;
            if (why.starts_with("engine_refusal") || why == "objective_rose")
                for (const auto& path : group) {
                    // Only a rise or decay that this stage started at zero has another start to try.
                    if (stage.name == "reintroduction" || released_in.contains(path) || !higher_order_rise_or_decay(term_of(path)) ||
                        !zero_start(*accepted, path))
                        continue;
                    const auto values = values_of(*accepted);
                    const auto own = values.find(path);
                    if (own != values.end() && own->second != 0.0 && zero_start_refused.insert(path).second) again = true;
                }
            // After a refusal, one experiment that ends worse counts as well.
            if (why == "objective_rose" ||
                (!widths.empty() && why.starts_with("check_failed:component_degraded:")))
                for (const auto& path : held_from_accepted) {
                    const auto place = held_at.find(path);
                    if (place == held_at.end() || at_kept_value.contains(path) || !before_stage.contains(path)) continue;
                    at_kept_value.insert(path);
                    if (!widths.empty()) never_zeroed.insert(path);
                    const double kept = held_value(path, hold_rule[path]);
                    if (kept == place->second) {
                        at_kept_value.erase(path);
                        never_zeroed.erase(path);
                        continue;
                    }
                    place->second = kept;
                    again = true;
                }
            return again;
        };
        auto failure = co_await attempt(stage, group, fitted, covariance, candidate, outcome, ties, "first");
        if (second_try(failure)) failure = co_await attempt(stage, group, fitted, covariance, candidate, outcome, ties, "retry");
        // A Stop keeps the project as it was; a Fit pressed before it keeps its row in the report, the stage marked
        // as stopped, though nothing of it is shown.
        const auto stopped = [&](const std::string& why) {
            if (!outcome.fits.empty() && outcome.fits.back().reason == "cancelled") {
                leave_last_fit_out(outcome);
                report.stages.push_back(outcome);
            }
            return std::optional<FitSequenceReport>(restore("cancelled", why));
        };
        if (failure == "cancelled") co_return stopped(failure);
        // A scale that only follows one the user holds: its relation is added and there is nothing to fit.
        if (failure == "relation_only") {
            report.relations_added.insert(report.relations_added.end(), ties.begin(), ties.end());
            accepted = std::move(candidate);
            relation_kept = true;
            outcome.status = "skipped";
            outcome.reason = "no_eligible_parameter";
            record(outcome);
            co_return std::optional<FitSequenceReport>();
        }
        // A fit that met no stop rule ends the sequence at the last accepted stage.
        const auto unfinished = [](const std::string& why) { return why.starts_with("not_converged:"); };
        // An optional shape term that cannot be kept never ends the sequence: its stage is undone.
        const bool optional = stage.name != "asymmetry_release" && std::all_of(stage.paths.begin(), stage.paths.end(), optional_term);
        // The release of the FCJ tie is kept only when it passes the acceptance test; else the tied result stays with
        // its relation enabled. Without a tie to release there is nothing to fit.
        if (stage.name == "asymmetry_release" && !failure.empty() && !unfinished(failure)) {
            outcome.status = failure == "no_tie" ? "skipped" : "rejected";
            outcome.reason = failure;
            // A check that names another direction (a width the release took below zero) holds it, and the kept boxes
            // are fitted again with the tie in place, as any stage a check refuses is.
            auto named = parameters_checked(failure, std::vector<std::string>(accepted_free.begin(), accepted_free.end()));
            std::erase_if(named, [&](const std::string& path) { return contains(stage.paths, path); });
            if (!named.empty() && named.size() < accepted_free.size()) {
                outcome.undone = true;
                outcome.chi_square_trial = outcome.chi_square_after;
                outcome.first_stopping_rule = outcome.stopping_rule;
                const auto rules = hold_rule;
                const auto places = held_at;
                std::vector<std::string> taken;
                std::string refit = failure;
                // Each refit that names another of the kept directions holds it too, down to what is left.
                while (!named.empty() && named.size() < accepted_free.size()) {
                    outcome.retry_removed.insert(outcome.retry_removed.end(), named.begin(), named.end());
                    hold_for(refit, named);
                    for (const auto& path : named) accepted_free.erase(path);
                    taken.insert(taken.end(), named.begin(), named.end());
                    keeping_tie = may_rise = true;
                    refit = co_await attempt(stage, {}, fitted, covariance, candidate, outcome, ties, "retry");
                    keeping_tie = may_rise = false;
                    if (refit.empty() && strong_pair(covariance)) outcome.fits.back().reason = refit = "correlation_after_retry";
                    if (refit.empty() || refit == "cancelled" || unfinished(refit)) break;
                    named = parameters_checked(refit, std::vector<std::string>(accepted_free.begin(), accepted_free.end()));
                }
                // A physical rejection of everything left is remembered: no later fit frees those again.
                if (!named.empty() && named.size() >= accepted_free.size())
                    if (const auto rule = hold_rule_of(refit); rule == "negative" || rule.starts_with("physical_check:"))
                        for (const auto& path : named) refused_by_check[path] = rule;
                if (refit == "cancelled") co_return stopped(refit);
                if (unfinished(refit)) co_return std::optional<FitSequenceReport>(co_await hand_back(refit));
                if (refit.empty()) {
                    outcome.status = "reduced";
                    adopt(std::move(candidate), std::move(fitted), std::move(covariance), {}, stage.name);
                } else {
                    accepted_free.insert(taken.begin(), taken.end());
                    hold_rule = rules;
                    held_at = places;
                    outcome.reason += "; reduced_set_failed:" + refit;
                }
            }
            record(outcome);
            co_return std::optional<FitSequenceReport>();
        }
        if (unfinished(failure)) co_return std::optional<FitSequenceReport>(co_await hand_back(failure));
        // A stage that takes an ADP or an occupancy out of range (a poorly fixed Biso pushed below zero by the
        // coordinates, an anisotropic tensor that is no longer positive definite), or a peak width below zero, is
        // fitted once more with that parameter, the site's free tensor terms or the width's moved terms held at the
        // accepted value, as a correlation retry is; the reintroduction fit at the end frees them.
        // Each retry may meet another such parameter (a held width term, then a Biso); it is held too, so the
        // retries end once a fit passes or names nothing new to hold.
        const auto out_of_range = [&](const std::string& why) {
            auto free = group;  // in this fit: the stage's group or a parameter an earlier stage freed
            for (const auto& path : accepted_free)
                if (!contains(free, path)) free.push_back(path);
            return parameters_checked(why, free);
        };
        // A refit that still fails, or a fit the engine refuses, undoes the stage: the accepted state stays and the
        // later stages still run.
        // What an earlier stage kept is kept again, as it was.
        const auto give_back = [&] {
            for (const auto& path : held_from_accepted) {
                accepted_free.insert(path);
                hold_rule.erase(path);
                held_at.erase(path);
                at_kept_value.erase(path);
                never_zeroed.erase(path);
                std::erase(outcome.retry_removed, path);
                if (const auto dropped = dropped_in.find(report.stages.size()); dropped != dropped_in.end()) std::erase(dropped->second, path);
            }
            held_from_accepted.clear();
        };
        const auto undo = [&](const std::string& why) -> std::optional<FitSequenceReport> {
            give_back();
            for (const auto& path : stage.paths) held_at.erase(path);
            dropped_in.erase(report.stages.size());
            outcome.status = last ? "rejected" : "undone";
            outcome.reason += (outcome.reason.empty() ? "" : "; ") + why;
            outcome.accepted.clear();
            if (!last) leave(outcome.tried, why);
            if (last) {
                held_at = kept_places;
                dropped_in = kept_drops;
            }
            record(outcome);
            return std::nullopt;
        };
        // The other member of a tied FCJ pair a retry holds is held with it, under the same rule.
        const auto hold_partners = [&] {
            if (stage.name != "asymmetry" || outcome.retry_removed.empty()) return;
            const std::string rule = hold_rule[outcome.retry_removed.back()];
            for (const auto& path : hold_fcj_partners(*accepted, stage.paths, group)) {
                outcome.retry_removed.push_back(path);
                hold_rule[path] = rule;
                if (held_at.contains(outcome.retry_removed.front())) held_at[path] = held_value(path, rule);
                dropped_in[report.stages.size()].push_back(path);
            }
        };
        // The calculation after a fit covers the excluded regions too, which the fit itself never
        // sees, so a width that an earlier stage freed can have run to no number there. The fit is
        // refused then, naming the experiment: its kept width terms are held at the accepted
        // values and the stage is fitted once more. The next fit has them free again. A stage of
        // optional terms is undone instead. Whatever that retry fails for undoes the stage, with
        // both reasons: the refusal alone would have.
        if (failure.starts_with("engine_refusal") && !optional && !last) {
            if (std::ranges::none_of(group, width_term))
                widths = refused_widths(failure, *accepted, accepted_free);
            if (!widths.empty()) {
                outcome.undone = true;
                outcome.reason = failure;
                outcome.retry_removed.insert(outcome.retry_removed.end(), widths.begin(),
                                             widths.end());
                for (const auto& path : widths) {
                    accepted_free.erase(path);
                    held_from_accepted.push_back(path);
                }
                failure = co_await attempt(stage, group, fitted, covariance, candidate, outcome,
                                           ties, "retry");
                if (failure == "cancelled") co_return stopped(failure);
                if (!failure.empty() && out_of_range(failure).empty()) co_return undo(failure);
            }
        }
        for (auto held = out_of_range(failure); !held.empty(); held = out_of_range(failure)) {
            // With its own term alone held, a last trial is the kept result again: there is no refit to make.
            if (last && held_from_accepted.empty() && std::ranges::all_of(group, [&](const auto& path) { return contains(held, path); }) &&
                std::ranges::none_of(held, [&](const auto& path) { return accepted_free.contains(path); })) {
                if (const auto rule = hold_rule_of(failure); rule == "negative" || rule.starts_with("physical_check:"))
                    for (const auto& path : held) refused_by_check[path] = rule;
                co_return undo(failure);
            }
            if (!outcome.undone) {
                outcome.undone = true;
                outcome.chi_square_trial = outcome.chi_square_after;
                outcome.first_stopping_rule = outcome.stopping_rule;
            }
            // The stage records why it held them, as a correlation retry records its pair.
            outcome.reason += (outcome.reason.empty() ? "" : "; ") + hold_reason(failure);
            outcome.retry_removed.insert(outcome.retry_removed.end(), held.begin(), held.end());
            hold_for(failure, held);
            auto& dropped = dropped_in[report.stages.size()];
            dropped.insert(dropped.end(), held.begin(), held.end());
            std::erase_if(group, [&](const std::string& path) { return contains(held, path); });
            for (const auto& path : held)
                if (accepted_free.erase(path)) held_from_accepted.push_back(path);
            hold_partners();
            // With all of the stage held, the next fit is the held refit of what the earlier stages kept, as a user
            // would Undo, untick and Fit (the owner, 2026-12-20). What it held is tried again once every stage has run.
            // An optional term's stage with nothing kept before it is undone alone, and the later stages still run.
            // What the check named among the earlier stages' directions stays held in that refit.
            if (group.empty() && (any_accepted || optional)) {
                const auto keep = held_at;
                const auto later = dropped_in;
                const auto undone = [&](const std::string& why) {
                    auto result = undo(why);
                    if (last) return result;  // the kept result stays, with its own holds
                    held_at = keep;
                    dropped_in = later;
                    return result;
                };
                if (accepted_free.empty()) co_return undone("no_remaining_subset");
                // A last trial that lost its term and kept directions too is fitted as well, and has to be no worse.
                may_rise = !last;
                failure = co_await attempt(stage, group, fitted, covariance, candidate, outcome, ties, "retry");
                may_rise = false;
                if (failure == "cancelled") co_return stopped(failure);
                if (unfinished(failure) && !widths.empty()) co_return undo(failure);
                if (unfinished(failure)) co_return std::optional<FitSequenceReport>(co_await hand_back(failure));
                // A refit that names another direction holds it and refits again, as any retry does.
                if (!failure.empty() && !out_of_range(failure).empty()) continue;
                if (!failure.empty()) co_return undone("reduced_set_failed:" + failure);
                break;
            }
            if (group.empty() && !widths.empty()) co_return undo("no_remaining_subset");
            if (group.empty()) co_return std::optional<FitSequenceReport>(co_await hand_back("no_remaining_subset"));
            failure = co_await attempt(stage, group, fitted, covariance, candidate, outcome, ties, "retry");
            if (second_try(failure)) failure = co_await attempt(stage, group, fitted, covariance, candidate, outcome, ties, "retry");
            if (failure == "cancelled") co_return stopped(failure);
            if (unfinished(failure) && !widths.empty()) co_return undo(failure);
            if (unfinished(failure)) co_return std::optional<FitSequenceReport>(co_await hand_back(failure));
            if (!failure.empty() && out_of_range(failure).empty()) co_return undo("reduced_set_failed:" + failure);
        }
        // FCJ's S/L and D/L from 0, before the magnetic peaks are fitted, give no covariance or a worse fit: the
        // asymmetry stage is undone, with its reason recorded, and the later stages run, the magnetic one included.
        if (stage.name == "asymmetry" && (failure == "missing_covariance" || failure == "objective_rose" ||
                                          failure == "fcj_relation_refused")) {
            outcome.status = "rejected";
            outcome.reason = failure;
            leave(outcome.tried, failure);
            record(outcome);
            co_return std::optional<FitSequenceReport>();
        }
        if (optional && !failure.empty())
            for (const auto& path : group)
                hold_rule.emplace(path, failure.starts_with("check_failed:") ? hold_rule_of(failure) : failure.substr(0, failure.find(':')));
        // A stage whose fit ended above where it began is undone, and the later stages run.
        if (failure.starts_with("engine_refusal") || failure == "objective_rose" ||
            (optional && !failure.empty()))
            co_return undo(failure);
        if (!failure.empty()) co_return std::optional<FitSequenceReport>(co_await hand_back(failure));
        std::string unresolved;
        try {
            auto drops = fit_sequence_rules::correlation_drops(
                {accepted_population.begin(), accepted_population.end()}, group, covariance.pairs, options.fixed);
            if (!drops.empty()) {
                outcome.fits.back().reason = "correlated";
                outcome.undone = true;
                outcome.chi_square_trial = outcome.chi_square_after;
                outcome.first_stopping_rule = outcome.stopping_rule;
                outcome.retry_removed.insert(outcome.retry_removed.end(), drops.begin(), drops.end());
                for (const auto& path : drops) hold_rule[path] = "correlated";
                auto& dropped = dropped_in[report.stages.size()];
                dropped.insert(dropped.end(), drops.begin(), drops.end());
                std::erase_if(group, [&](const std::string& path) { return contains(drops, path); });
                hold_partners();
                // With nothing left to refine, the asymmetry is left out and the later stages go on; a release that
                // is correlated leaves the tied result, as one that is not lower does.
                if (group.empty() && optional) co_return undo("no_remaining_subset");
                if (group.empty() && stage.name == "asymmetry_release") {
                    dropped_in.erase(report.stages.size());
                    for (const auto& path : drops) hold_rule.erase(path);
                    outcome.status = "rejected";
                    outcome.reason = "correlated";
                    record(outcome);
                    co_return std::optional<FitSequenceReport>();
                }
                if (group.empty() && !widths.empty()) co_return undo("no_remaining_subset");
                if (group.empty()) co_return std::optional<FitSequenceReport>(co_await hand_back("no_remaining_subset"));
                // The pair that caused the drop stays the stage's pair; the retry's own is weaker by construction.
                const auto dropped_pair = std::tuple{outcome.pair_first, outcome.pair_second, outcome.pair_correlation};
                failure = co_await attempt(stage, group, fitted, covariance, candidate, outcome, ties, "retry");
                std::tie(outcome.pair_first, outcome.pair_second, outcome.pair_correlation) = dropped_pair;
                if (failure == "cancelled") co_return stopped(failure);
                if (failure.empty()) {
                    outcome.retry_n_free = covariance.population.size();
                    for (const auto& pair : covariance.pairs)
                        outcome.retry_max_abs_correlation = std::max(
                            outcome.retry_max_abs_correlation.value_or(0.0), std::abs(pair.correlation));
                    if (strong_pair(covariance)) outcome.fits.back().reason = failure = "correlation_after_retry";
                }
                // A retry that a check refuses on directions it names holds them and fits again, as the first fit does.
                while (!failure.empty() && failure != "cancelled" && !unfinished(failure)) {
                    const auto held = out_of_range(failure);
                    auto free = group;
                    for (const auto& path : accepted_free)
                        if (!contains(free, path)) free.push_back(path);
                    // A physical rejection of everything left is remembered: no later fit frees those again.
                    if (!held.empty() && held.size() >= free.size())
                        if (const auto rule = hold_rule_of(failure); rule == "negative" || rule.starts_with("physical_check:"))
                            for (const auto& path : held) refused_by_check[path] = rule;
                    if (held.empty() || held.size() >= free.size()) break;
                    outcome.reason += (outcome.reason.empty() ? "" : "; ") + hold_reason(failure);
                    outcome.retry_removed.insert(outcome.retry_removed.end(), held.begin(), held.end());
                    hold_for(failure, held);
                    dropped_in[report.stages.size()].insert(dropped_in[report.stages.size()].end(), held.begin(), held.end());
                    std::erase_if(group, [&](const std::string& path) { return contains(held, path); });
                    for (const auto& path : held)
                        if (accepted_free.erase(path)) held_from_accepted.push_back(path);
                    // With all of the group held, the earlier stages' directions are fitted with it held, as the
                    // all-held branch does.
                    may_rise = group.empty();
                    failure = co_await attempt(stage, group, fitted, covariance, candidate, outcome, ties, "retry");
                    may_rise = false;
                    if (failure.empty() && strong_pair(covariance)) outcome.fits.back().reason = failure = "correlation_after_retry";
                }
                if (failure == "cancelled") co_return stopped(failure);
                if (!failure.empty() &&
                    (optional || !widths.empty() || failure == "objective_rose"))
                    co_return undo(failure);
                if (!failure.empty())
                    co_return std::optional<FitSequenceReport>(co_await hand_back(unfinished(failure) ? failure : "reduced_set_failed:" + failure));
            }
        } catch (const std::domain_error& error) {
            unresolved = error.what();
        }
        if (!unresolved.empty() && (optional || !widths.empty())) co_return undo(unresolved);
        if (!unresolved.empty()) co_return std::optional<FitSequenceReport>(co_await hand_back(unresolved));
        outcome.status = outcome.undone && !last ? "reduced" : "accepted";
        std::erase_if(group, [&](const std::string& path) { return !covariance.population.contains(path); });
        outcome.accepted = group;
        report.relations_added.insert(report.relations_added.end(), ties.begin(), ties.end());
        adopt(std::move(candidate), std::move(fitted), std::move(covariance), group, stage.name);
        accepted_free.insert(widths.begin(), widths.end());
        accepted_population.insert(widths.begin(), widths.end());
        widths_waiting = widths;
        record(outcome);
        co_return std::optional<FitSequenceReport>();
    };
    final_attempt = [this](std::string name, std::vector<std::string> group) -> Part<FitSequenceStageOutcome> {
        FitSequenceStageOutcome outcome;
        const FinalAction waiting_on([this, before = std::exchange(under_way, &outcome)] { under_way = before; });
        outcome.name = name;
        outcome.tried = group;
        stage_tried_initial = outcome.tried;
        stage_independents.clear();
        outcome.chi_square_before = prior_chi_square();
        if (telling) drop = std::numeric_limits<double>::quiet_NaN();
        StageFit fitted;
        Covariance covariance;
        std::unique_ptr<Project> candidate;
        std::vector<std::string> ties;
        auto members = group;
        const FitSequenceStage closing{name, {}, members, {}};
        auto failure = co_await attempt(closing, members, fitted, covariance, candidate, outcome, ties, "first");
        // A reintroduced parameter that fails its check again (a tensor still not positive definite), or a kept one that
        // fails one now, is held and the rest are fitted at once without it, down to what was kept before.
        std::vector<std::string> held_from_accepted;
        const auto fitted_now = [&] {
            auto free = members;
            for (const auto& path : accepted_free)
                if (!contains(free, path)) free.push_back(path);
            return free;
        };
        // The check that held a member again stays in the reason, as a stage keeps a physical hold's, so the row
        // names why the trial was undone even when the retry succeeds.
        std::string held_for;
        const auto rules = hold_rule;
        const auto places = held_at;
        for (auto held = parameters_checked(failure, fitted_now());
             !held.empty() && held.size() < fitted_now().size(); held = parameters_checked(failure, fitted_now())) {
            if (last_refit) break;
            // A held term tried alone that would only be held again: the kept result stays. One
            // that takes the place of a kept term is fitted with that one held.
            if (telling &&
                std::ranges::any_of(held, [&](const auto& path) { return contains(group, path); }))
                break;
            if (!outcome.undone) {
                outcome.undone = true;
                outcome.chi_square_trial = outcome.chi_square_after;
                outcome.first_stopping_rule = outcome.stopping_rule;
            }
            held_for += (held_for.empty() ? "" : "; ") + hold_reason(failure);
            hold_for(failure, held);
            outcome.retry_removed.insert(outcome.retry_removed.end(), held.begin(), held.end());
            for (const auto& path : held)
                if (accepted_free.erase(path)) held_from_accepted.push_back(path);
            std::erase_if(members, [&](const std::string& path) { return contains(held, path); });
            if (!group.empty()) {
                const auto partners = hold_fcj_partners(*accepted, group, members);
                outcome.retry_removed.insert(outcome.retry_removed.end(), partners.begin(), partners.end());
            }
            const FitSequenceStage fewer{name, {}, members, {}};
            may_rise = members.empty() || !held_from_accepted.empty();
            failure = co_await attempt(fewer, members, fitted, covariance, candidate, outcome, ties, "retry");
            may_rise = false;
        }
        // A physical rejection of everything that was left is remembered too: no later fit frees those again.
        if (!failure.empty())
            if (const auto rule = hold_rule_of(failure); rule == "negative" || rule.starts_with("physical_check:"))
                for (const auto& path : parameters_checked(failure, fitted_now())) refused_by_check[path] = rule;
        if (failure.empty() && strong_pair(covariance)) outcome.fits.back().reason = failure = "correlation_after_retry";
        // A term held away from zero that its own fit determines is not undetermined, however
        // little it gains: it was held near its best value. A fit that did not lower the sum is
        // still undone.
        const bool well = drop > 0 && std::ranges::all_of(members, [&](const auto& path) {
                              return away_from_zero(places, path);
                          });
        if (failure.empty() && telling && !(drop > kTold) &&
            !(well && outcome.retry_removed.empty()))
            outcome.fits.back().reason = failure = "not_lower";
        if (failure.empty() && name == "plateau" && !outcome.undone && covariance.population != accepted_population)
            outcome.fits.back().reason = failure = "fitted_population_changed";
        outcome.reason = held_for.empty() || failure.empty() ? held_for + failure : held_for + "; " + failure;
        outcome.status = failure.empty() ? "accepted" : failure == "cancelled" ? "cancelled" : "rejected";
        if (failure.empty()) {
            auto released = members;
            std::erase_if(released, [&](const std::string& path) { return !covariance.population.contains(path); });
            outcome.accepted = released;
            report.relations_added.insert(report.relations_added.end(), ties.begin(), ties.end());
            adopt(std::move(candidate), std::move(fitted), std::move(covariance), released, name);
        } else {
            accepted_free.insert(held_from_accepted.begin(), held_from_accepted.end());
            hold_rule = rules;
            held_at = places;
        }
        if (failure == "cancelled") leave_last_fit_out(outcome);
        if (telling) outcome.gain = drop;
        record(outcome);
        co_return outcome;
    };
    // A term is undetermined when the fit is as good without it. Its value alone, closer than two
    // of its s.u. to zero, does not say so: the value it is held at may be further away, or zero
    // may not be where its s.u. leads. So each term still held as undetermined is freed once more,
    // alone, from the final result, and stays free where that lowers the fit by more than the test
    // allows.
    tell_held = [this]() -> Part<bool> {
        std::vector<std::string> weak;
        for (const auto& [path, rule] : hold_rule)
            if (rule == "undetermined" && !accepted_free.contains(path)) weak.push_back(path);
        telling = true;
        // Freed all together they lower the fit at least as far as any one of them does. A fit
        // that was refused, did not end or rose says nothing of that.
        bool undone = false;
        std::vector<std::string> kept;
        double left = std::numeric_limits<double>::infinity();
        if (weak.size() > 2) {
            together_drop.reset();
            moved_together.clear();
            well_together.clear();
            together_gains.reset();
            const auto together = co_await final_attempt("reintroduction", weak);
            undone = together.status != "accepted" && !together.fits.empty();
            if (!undone && together.status == "accepted") weak.clear();
            left = together_drop.value_or(left);
            // Those that this fit determined, and that are held away from zero, are fitted again
            // without the others.
            std::vector<std::string> well;
            for (const auto& path : weak)
                if (well_together.contains(path) && away_from_zero(held_at, path))
                    well.push_back(path);
            if (undone && !well.empty() && well.size() < weak.size() && !cancelled()) {
                const auto some = co_await final_attempt("reintroduction", well);
                if (!some.fits.empty()) undone = some.status != "accepted";
                if (some.status == "accepted") {
                    left -= std::max(drop, 0.0);
                    kept = some.accepted;
                    std::erase_if(weak, [&](const auto& path) { return contains(kept, path); });
                }
            }
            // Those that this fit moved come first.
            std::ranges::stable_partition(
                weak, [&](const auto& path) { return moved_together.contains(path); });
        }
        std::string why;
        while (!weak.empty()) {
            if (left <= kTold || cancelled()) break;
            // The one that may gain most comes next; when that is too little, no other is worth
            // it.
            auto best = weak.begin();
            if (together_gains) {
                double most = -1.0;
                for (auto at = weak.begin(); at != weak.end(); ++at)
                    if (const double gain = together_gains->more(*at, kept); gain > most) {
                        most = gain;
                        best = at;
                    }
                if (most < kWorthTrying) break;
            }
            const auto path = *best;
            weak.erase(best);
            const auto alone = co_await final_attempt("reintroduction", {path});
            if (!alone.fits.empty()) undone = alone.status != "accepted";
            if (alone.status == "accepted") {
                left -= drop;
                if (drop > kTold) told.insert(path);
                kept.push_back(path);
                // A kept term was held in its place: the fit of all says nothing of that.
                if (!alone.retry_removed.empty()) together_gains.reset();
            }
            why = alone.reason;
            if (!unfinished_reason(why).empty()) break;
        }
        telling = false;
        together_gains.reset();
        // The last fit was undone: the kept parameters are fitted once more, as after a one fit.
        if (undone && unfinished_reason(why).empty() && !cancelled()) {
            // With free Pawley intensities a fit repeated from its own end rises a little, so it
            // could only be undone too: nothing else is left to try. After a first fit that was
            // kept there are no stages to end: the last kept fit was already one of everything.
            if (accepted_result && (first_kept || accepted_result->intensity_columns > 0)) {
                FitSequenceStageOutcome same;
                same.name = "refit";
                same.status = "skipped";
                same.reason = "same_selection";
                same.chi_square_before = prior_chi_square();
                report.stages.push_back(std::move(same));
            } else {
                refit_left.clear();
                last_refit = true;
                co_await final_attempt("refit", std::vector<std::string>());
                last_refit = false;
            }
        }
        co_return true;
    };
    // A displacement may end below zero in the stages. The last fit judges it: within two of its
    // s.u. of zero it is fitted once more at zero, and stays there while the F-test allows it. Any
    // other keeps its value, and the report warns of it.
    judge_displacements = [this]() -> Part<bool> {
        std::set<std::string> asked;
        while (!cancelled()) {
            std::string weakest;
            double least = 2.0;
            for (const auto& entry : parameter_entries(*accepted)) {
                if (!entry.parameter || !isotropic_displacement(entry) ||
                    !accepted_free.contains(entry.path) || asked.contains(entry.path))
                    continue;
                const double value = entry.parameter->value.get();
                const double su = entry.parameter->uncertainty.get().number().value_or(0.0);
                if (value < 0 && su > 0 && -value / su < least) {
                    least = -value / su;
                    weakest = entry.path;
                }
            }
            if (weakest.empty()) break;
            asked.insert(weakest);
            const auto rules = hold_rule;
            const auto places = held_at;
            accepted_free.erase(weakest);
            hold_rule[weakest] = "undetermined";
            held_at[weakest] = 0.0;
            at_zero = weakest;
            refit_left.clear();
            last_refit = true;
            const auto refit = co_await final_attempt("refit", std::vector<std::string>());
            last_refit = false;
            at_zero.clear();
            if (refit.status != "accepted") {
                accepted_free.insert(weakest);
                hold_rule = rules;
                held_at = places;
            }
            if (!unfinished_reason(refit.reason).empty()) break;
        }
        co_return true;
    };
    one_fit = [this]() -> Part<bool> {
        FitSequenceStageOutcome outcome;
        const FinalAction waiting_on([this, before = std::exchange(under_way, &outcome)] { under_way = before; });
        outcome.name = first_fit ? "first_fit" : "one_fit";
        std::set<std::string> free;
        for (const auto& stage : plan.stages)
            if (stage.skipped.empty()) free.insert(stage.paths.begin(), stage.paths.end());
        // What a stage held, and the reintroduction could not free, would only be held again; what any fit held for a
        // physical check is not released a second time, also when a later fit kept it.
        if (any_accepted)
            for (const auto& [path, rule] : hold_rule)
                if (rule != "correlated" && !accepted_free.contains(path)) free.erase(path);
        for (const auto& [path, rule] : refused_by_check) free.erase(path);
        // An optional term joins only once its own stage kept it (ADR-0124): a pooled fit cannot
        // show that it helps. One the user selected is their choice, and the first fit takes it
        // from where the project has it.
        if (!first_fit)
            std::erase_if(free, [&](const std::string& path) {
                return optional_term(path) && !accepted_free.contains(path);
            });
        outcome.tried.assign(free.begin(), free.end());
        stage_tried_initial = outcome.tried;
        stage_independents.clear();
        outcome.chi_square_before = prior_chi_square();  // where the stages ended
        std::string failure = free.empty() ? "nothing_to_fit" : cancelled() ? "cancelled" : "";
        std::unique_ptr<Project> candidate;
        StageFit fitted;
        Covariance covariance;
        std::vector<std::string> ties;
        std::map<std::string, std::string> held_here;  // what a retry of this fit held, and why
        auto places = held_at;
        for (const auto& [path, rule] : refused_by_check)
            if (lorentzian(path)) places[path] = 0.0;
        for (const auto& path : free) places.erase(path);
        std::string held_for;
        // The first fit before the last hold, to go back to when the hold costs more than the
        // F-test allows.
        struct Before {
            std::unique_ptr<Project> candidate;
            std::set<std::string> free;
            std::map<std::string, double> places;
            std::vector<std::string> held;
            std::string held_for;
            StageFit fitted;
        };
        std::optional<Before> before;
        bool goes_back = false;  // the next fit starts from the one before the last
        bool taken = false;      // that one is the result: judged again and not repeated
        bool earlier_kept = false;
        // What the holds of the first fit have cost so far, and how many of them count. A value
        // that failed its physical check does not: a stage would hold it at the same place. Which
        // terms of a tensor or an extinction fail depends on the way.
        double last_sum = std::numeric_limits<double>::quiet_NaN(), cost = 0;
        std::size_t counted = 0;
        bool counts = false;
        // A term it kept fitted because holding it costs too much is reported as a last trial is,
        // with what the hold cost. Both fits have been made already.
        std::vector<FitSequenceStageOutcome> kept_free;
        const auto by_the_way = [](const std::string& rule) {
            return rule == "undetermined" || rule == "physical_check:adp_tensor" ||
                   rule == "physical_check:extinction";
        };
        const auto too_much = [&](double rise, std::size_t held) {
            return rise > kTold * static_cast<double>(held) * fitted.result.reduced_chi_square;
        };
        // A fit that fails only a physical check on parameters it names runs again from the same
        // start without them; the first fit goes on from where it ended.
        for (const char* kind = "first"; failure.empty(); kind = "retry") {
            auto last = std::move(candidate);
            const Project* from = before ? before->candidate.get() : last.get();
            const bool goes_on = first_fit && from && std::isfinite(fitted.wss);
            candidate = std::make_unique<Project>(goes_on ? *from : *origin);
            covariance = {};
            if (!goes_on) ties.clear();
            std::unique_ptr<Project> untied;
            set_free(*candidate, free);
            put_back(*candidate, places, free);
            // One that goes on has the relations of the fit before it: they are not added again,
            // and what they set is not free.
            if (goes_on)
                for (auto& entry : parameter_entries(*candidate))
                    if (entry.parameter && free.contains(entry.path) &&
                        entry.parameter->dependence != Dependence::Independent)
                        entry.parameter->free = false;
            // From the project's start an optional term starts where its own stage started it.
            std::map<std::string, double> zero;
            for (const auto& path : free)
                if (!first_fit && zero_start(*candidate, path)) zero[path] = 0.0;
            if (!zero.empty()) put_back(*candidate, zero, {});
            // Every stage of that name: an asymmetry or scale stage is planned per dataset of a joint fit.
            const auto paths_of = [this, &free](const char* name) {
                std::vector<std::string> paths;
                for (const auto& stage : plan.stages)
                    if (stage.name == name && stage.skipped.empty())
                        std::copy_if(stage.paths.begin(), stage.paths.end(), std::back_inserter(paths), [&](const auto& path) { return free.contains(path); });
                return paths;
            };
            // No stage's fit may have got as far as its starting record: taken from the project as
            // it was given.
            if (!start_record) {
                untied = std::make_unique<Project>(*origin);
                set_free(*untied, free);
            }
            // Atoms sharing a site share one displacement here too, as in the stages' own fit.
            const auto adp = paths_of("adp");
            if (!goes_on && !adp.empty() && !options.keep_distinct_adp) {
                try {
                    std::vector<std::string> tied;
                    ties = tie_mixed_sites(*candidate, options, adp, &tied);
                    tried_independents(stage_tried_initial, tied, outcome);
                } catch (const std::exception&) {
                    failure = "mixed_site_relation_refused";
                }
            }
            const auto asymmetry = paths_of("asymmetry");
            if (!goes_on && failure.empty() && !asymmetry.empty()) {
                try {
                    std::vector<std::string> tied;
                    const auto fcj = tie_fcj_apertures(*candidate, asymmetry, &tied);
                    ties.insert(ties.end(), fcj.begin(), fcj.end());
                    tried_independents(stage_tried_initial, tied, outcome);
                } catch (const std::exception&) {
                    failure = "fcj_relation_refused";
                }
            }
            const auto scale = paths_of("scale");
            if (!goes_on && failure.empty() && !scale.empty()) {
                try {
                    std::vector<std::string> tied;
                    const auto scales = tie_magnetic_scales(*candidate, options, scale, &tied);
                    ties.insert(ties.end(), scales.begin(), scales.end());
                    tried_independents(stage_tried_initial, tied, outcome);
                } catch (const std::exception&) {
                    failure = "magnetic_scale_relation_refused";
                }
            }
            if (failure.empty() && iterations_left(*origin, outcome) < 1) failure = "not_converged:max_iterations";
            bool fitted_here = false;
            // A copy has no calculated pattern, which the checks read: the fit itself is judged.
            if (taken) candidate = std::move(last);
            if (failure.empty() && !taken) {
                ++tries;
                if (goes_on && !goes_back) seeded_try = tries;
                // The one fit is a comparison, not a stage: its iterations are not part of the
                // sequence's trace. The first fit reports as a stage does.
                co_await press(*candidate, outcome.name, kind);
                if (goes_on) seeded_try = 0;
                one_fit_ran = true;
                one_fit_shown = std::make_unique<Project>(*candidate);
                FitSequenceCallbacks reports = first_fit ? pooled() : *callbacks;
                if (!first_fit) {
                    reports.on_start = {};
                    reports.on_iteration = {};
                }
                try {
                    if (untied) sample_start(*untied);
                    if (!cancelled()) {
                        if (!options.shown) report_counts(*candidate);
                        fitted = fit_once(
                            *candidate, reports, mode, iterations_left(*origin, outcome),
                            mode == "independent" ? bank_limits(*origin, outcome, bank_names)
                                                  : std::map<std::string, int>());
                        count_iterations(fitted.result);  // every comparison press, kept or not
                        if (first_fit)
                            outcome.chi_square_before =
                                from_start(fitted.result.pre_fit).reduced_chi_square;
                        if (std::isfinite(fitted.wss)) {
                            trial = std::make_shared<const Project>(*candidate);
                            one_fit_shown = std::make_unique<Project>(*candidate);
                        }
                        note_trial(outcome.name, fitted, *candidate);
                    }
                } catch (const std::exception& error) {
                    failure = std::string("engine_refusal: ") + error.what();
                    outcome.fits.push_back({.kind = kind, .reason = failure, .held = outcome.retry_removed});
                }
            }
            if (failure.empty()) {
                const auto& result = fitted.result;
                outcome.chi_square_after = result.reduced_chi_square;
                outcome.rwp = result.rwp;
                if (!taken) note_fit(result, mode, kind, outcome);
                fitted_here = true;
                // The one fit's objective, against the stages' own. The first fit has none to be
                // against.
                if (!first_fit) outcome.chi_square_trial = fitted.wss;
                outcome.stopping_rule = result.stopping_rule;
                note_before(fitted, outcome);
                if (result.status == FitStatus::CANCELLED || cancelled()) failure = "cancelled";
                else failure = admission({.fitted = fitted, .candidate = *candidate, .from = *origin, .varied = free, .first = {},
                                          .from_start = true}, covariance);
                // The plain fit's strongest pair is reported, the one that refused it included.
                for (const auto& pair : covariance.pairs)
                    if (!std::isfinite(outcome.pair_correlation) || std::abs(pair.correlation) > std::abs(outcome.pair_correlation)) {
                        outcome.pair_first = pair.first;
                        outcome.pair_second = pair.second;
                        outcome.pair_correlation = pair.correlation;
                    }
            }
            if (fitted_here && !taken) outcome.fits.back().reason = failure;
            earlier_kept = std::exchange(taken, false);
            // The hold costs more than the F-test allows: of several terms only the least
            // determined is held, and one held alone is determined after all and stays free.
            if (auto was = std::exchange(before, std::nullopt);
                was && fitted_here && !cancelled() &&
                too_much(fitted.wss - was->fitted.wss, was->held.size())) {
                const bool several = was->held.size() > 1;
                for (const auto& path : was->held) {
                    held_here.erase(path);
                    std::erase(outcome.retry_removed, path);
                }
                const auto least = least_determined(*was->candidate, was->held);
                candidate = std::move(was->candidate);
                free = std::move(was->free);
                places = std::move(was->places);
                held_for = was->held_for;
                if (several) {
                    free.erase(least);
                    held_here[least] = "undetermined";
                    places[least] = held_value(least, "undetermined");
                    outcome.retry_removed.push_back(least);
                    held_for += (held_for.empty() ? "" : "; ") + ("undetermined:" + least);
                } else {
                    told.insert(least);
                    FitSequenceStageOutcome row;
                    row.name = "reintroduction";
                    row.status = "accepted";
                    row.tried = row.accepted = {least};
                    row.chi_square_before = fitted.result.reduced_chi_square;
                    row.chi_square_after = was->fitted.result.reduced_chi_square;
                    row.rwp = was->fitted.result.rwp;
                    row.gain = (fitted.wss - was->fitted.wss) / row.chi_square_after;
                    kept_free.push_back(std::move(row));
                    fitted = was->fitted;
                    taken = true;
                }
                outcome.fits.back().reason = "objective_rose";
                failure.clear();
                goes_back = true;
                last_sum = was->fitted.wss;
                counted -= was->held.size() - (several ? 1 : 0);
                counts = several;
                continue;
            }
            if (fitted_here) {
                if (counts) cost += fitted.wss - last_sum;
                last_sum = fitted.wss;
            }
            // What was held is missed: the stages find a better way to the same terms.
            if (first_fit && failure != "cancelled" && too_much(cost, counted)) {
                failure = outcome.fits.back().reason = "objective_rose";
                break;
            }
            auto held = parameters_checked(failure, free);
            // A physical rejection of everything left is still remembered: no later fit frees those again.
            if (!held.empty() && held.size() >= free.size())
                if (const auto rule = hold_rule_of(failure); rule == "negative" || rule.starts_with("physical_check:"))
                    for (const auto& path : held) held_here[path] = rule;
            if (held.empty() || held.size() >= free.size() || cancelled()) break;
            const auto held_before = held_for;
            held_for += (held_for.empty() ? "" : "; ") + hold_reason(failure);
            const auto rule = hold_rule_of(failure);
            if (first_fit && std::isfinite(fitted.wss)) {
                goes_back = false;
                counts = by_the_way(rule);
                if (counts) counted += held.size();
                if (rule == "undetermined")
                    before = Before{std::move(candidate), free, places, held, held_before, fitted};
            }
            std::vector<std::string> left;
            std::copy_if(free.begin(), free.end(), std::back_inserter(left), [&](const auto& path) { return !contains(held, path); });
            const auto partners = hold_fcj_partners(*origin, outcome.tried, left);
            held.insert(held.end(), partners.begin(), partners.end());
            for (const auto& path : held) {
                held_here[path] = rule;
                if (!rule.starts_with("physical_check:") || lorentzian(path)) places[path] = held_value(path, rule);
                else if (first_fit)
                    places[path] = values_of(*origin).at(path);
            }
            outcome.retry_removed.insert(outcome.retry_removed.end(), held.begin(), held.end());
            free = {left.begin(), left.end()};
            failure = free.empty() ? "no_remaining_subset" : "";
        }
        outcome.reason = held_for.empty() || failure.empty() ? held_for + failure : held_for + "; " + failure;
        outcome.status = failure.empty() ? "accepted" : failure == "cancelled" ? "cancelled" : "rejected";
        if (failure.empty()) {
            auto released = outcome.tried;
            std::erase_if(released, [&](const std::string& path) { return !covariance.population.contains(path); });
            outcome.accepted = released;
            // The one fit replaces the stages' result: none of their releases or relations carry over.
            hold_rule.insert(held_here.begin(), held_here.end());
            hold_rule.insert(refused_by_check.begin(), refused_by_check.end());
            held_at = places;
            accepted_free.clear();
            released_in.clear();
            report.relations_added = ties;
            adopt(std::move(candidate), std::move(fitted), std::move(covariance), released,
                  outcome.name);
            // The fit shown last was the one with the hold: going back to this result is a step of
            // its own.
            if (earlier_kept) trial_kept = false;
        }
        else
            for (const auto& [path, rule] : held_here)
                if (rule == "negative" || rule.starts_with("physical_check:")) {
                    refused_by_check.emplace(path, rule);
                    comparison_refused.emplace(path, rule);
                }
        if (failure == "cancelled") leave_last_fit_out(outcome);
        if (first_fit && failure == "cancelled") {
            // As a stopped stage: its fit stays in the report, and the listener hears of none.
            if (!outcome.fits.empty()) report.stages.push_back(outcome);
        } else if (first_fit) {
            record(outcome);
            for (auto& row : kept_free)
                if (free.contains(row.tried.front())) report.stages.push_back(std::move(row));
        } else {
            report.one_fit = outcome;
            ended.push_back(outcome);
        }
        const bool passed = failure.empty();
        co_return passed;
    };
    close = [this]() -> Part<FitSequenceReport> {
        // The relation may be all that was asked for: it is kept, with no fit.
        if (!any_accepted && relation_kept) co_return co_await finish("completed", "relation_only");
        if (!any_accepted) {
            // Stages ran and none was kept: the project is handed back as it was, with why. Refused is for a run
            // that had nothing to fit.
            // A run whose every fit the engine refused, such as for a constraint that ties another experiment, is
            // refused with the engine's reason.
            const auto engine = std::find_if(report.stages.begin(), report.stages.end(), [](const auto& stage) {
                return stage.reason.starts_with("engine_refusal: ");
            });
            if (engine != report.stages.end() && std::all_of(report.stages.begin(), report.stages.end(), [](const auto& stage) {
                    return stage.status == "skipped" || stage.reason.starts_with("engine_refusal: ");
                }))
                co_return restore("refused", engine->reason);
            std::string why;
            for (const auto& stage : report.stages)
                if (stage.name != "first_fit" &&
                    (stage.status == "undone" || stage.status == "rejected"))
                    why = stage.reason.substr(0, stage.reason.find_first_of(":;"));
            if (why.empty()) co_return restore("refused", "no_eligible_parameter");
            static const std::set<std::string> named{"missing_covariance", "engine_refusal", "objective_rose",
                                                     "non_finite_objective", "correlated_accepted_parameters"};
            if (!named.contains(why)) why = "no_remaining_subset";
            // Stages that only rose say nothing of a fit of everything: it is tried before the
            // project is given back.
            const bool rose = std::ranges::any_of(report.stages, [](const auto& stage) {
                return stage.status == "undone" &&
                       stage.reason.find("objective_rose") != std::string::npos;
            });
            if (rose) co_return co_await finish("handed_back", why);
            co_return restore("handed_back", why);
        }
        // What the closing fits free again. The planned terms a kept stage held go back together before the plateau.
        // An optional term a stage held as undetermined is tried once more alone after it, with the whole model
        // fitted: a term the earlier stages could not tell may be needed once the later ones are in (ADR-0124). One a
        // check refused stays held.
        std::vector<std::string> again, optional_again;
        for (std::size_t index = 0; index < report.stages.size(); ++index) {
            auto& row = report.stages[index];
            if (row.name == "first_fit")
                continue;  // what it held was free again before the stages
            if (const auto drops = dropped_in.find(index); drops != dropped_in.end())
                for (const auto& path : drops->second)
                    if (!optional_term(path) && !contains(again, path)) {
                        again.push_back(path);
                        row.pending.push_back(path);
                    }
            for (const auto& path : row.retry_removed) {
                const auto rule = hold_rule.find(path);
                if (!optional_term(path) || rule == hold_rule.end() ||
                    accepted_free.contains(path) || contains(optional_again, path))
                    continue;
                // A Lorentzian term an early stage took below zero can be positive once the whole
                // model is fitted.
                const auto refused = refused_by_check.find(path);
                const bool negative =
                    rule->second == "negative" && lorentzian(path) &&
                    (refused == refused_by_check.end() || refused->second == "negative");
                if (!negative &&
                    (rule->second != "undetermined" || refused != refused_by_check.end()))
                    continue;
                optional_again.push_back(path);
                row.pending.push_back(path);
            }
        }
        if (!again.empty()) {
            const auto freed = co_await final_attempt("reintroduction", again);
            if (freed.reason == "cancelled") co_return restore("cancelled", "cancelled");
            if (const auto rule = unfinished_reason(freed.reason); !rule.empty()) co_return co_await finish("handed_back", rule);
        }
        const auto plateau = co_await final_attempt("plateau", std::vector<std::string>());
        if (plateau.reason == "cancelled") co_return restore("cancelled", "cancelled");
        if (const auto rule = unfinished_reason(plateau.reason); !rule.empty()) co_return co_await finish("handed_back", rule);
        // From the plateau's result, so a term that only drifts once everything is free again is refused by its own
        // trial instead of unsettling the plateau.
        for (const auto& path : optional_again) {
            FitSequenceStageOutcome trial_row;
            if (auto ended_run = co_await step({"reintroduction", {}, {path}, {}}, true, trial_row)) co_return std::move(*ended_run);
            if (accepted_free.contains(path)) refused_by_check.erase(path);
        }
        const bool reached = plateau.status == "accepted" &&
                             fit_sequence_rules::plateau(plateau.chi_square_before, plateau.chi_square_after);
        co_return co_await finish("completed", reached ? "plateau" : "pass_limit");
    };
}

Part<bool> FitSequenceRun::State::run_planned(std::size_t index) {
    // A stopped stage has written the run's final report and, for a hand-back, the project.
    stage_outcome = {};
    // When the plan follows a selection, one fit of all of it comes first, as the Fit button does
    // it. When it converges and passes every check it is the result; otherwise the project is as
    // before it and the stages follow.
    const bool planned = std::ranges::any_of(plan.stages, [](const auto& stage) {
        return stage.skipped.empty() && !stage.paths.empty();
    });
    if (!std::exchange(first_asked, true) && planned && plan.from_selection) {
        const auto refused = refused_by_check;
        const auto compared = comparison_refused;
        first_fit = true;
        first_kept = co_await one_fit();
        first_fit = false;
        if (first_kept) {
            next = plan.stages.size();
            co_return false;
        }
        if (cancelled()) {
            restore("cancelled", "cancelled");
            co_return true;
        }
        refused_by_check = refused;
        comparison_refused = compared;
        told.clear();
        one_fit_ran = false;
        one_fit_shown.reset();
    }
    const auto stopped = co_await step(plan.stages[index], false, stage_outcome);
    co_return stopped.has_value();
}

Part<bool> FitSequenceRun::State::run_closing() {
    if (first_kept)
        co_await finish("completed", "first_fit");
    else
        co_await close();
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
    if (next < plan.stages.size()) part.emplace(run_planned(next++));
    else {
        closing_begun = true;
        part.emplace(run_closing());
    }
    part->begin();
    settle_part();
}

void FitSequenceRun::State::go_on() {
    if (!waiting) return;
    // The caller's counters show the fit that runs now.
    if (const auto counts = std::exchange(shown_counts, std::nullopt); counts && callbacks->on_counts) callbacks->on_counts(*counts);
    trial.reset();
    trial_kept = false;
    const auto resume = waiting->resume;
    waiting.reset();
    resume.resume();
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
    if (now.one_fit && !out.one_fit) row = &*now.one_fit;
    else {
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
        // The comparison has its own place in the report, as when it ends.
        if (stopped.name == "one_fit") out.one_fit = std::move(stopped);
        else out.stages.push_back(std::move(stopped));
    }
    return out;
}
const Project& FitSequenceRun::accepted() const { return *state_->accepted; }
const std::set<std::string>& FitSequenceRun::accepted_free() const { return state_->accepted_free; }

void FitSequenceRun::begin() {
    // The preparation of the first shown fit is the run's time too.
    auto& state = *state_;
    state.entered = std::chrono::steady_clock::now();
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
    if (const auto* stage = state_->under_way) {
        inputs.added = stage->added.empty() ? stage->tried : stage->added;
        if (!stage->subsets.empty()) inputs.subset = stage->subsets.back();
        inputs.held = stage->retry_removed;
    }
    const auto rows = state_->report.in_order();
    inputs.number = 1 + static_cast<int>(std::count_if(rows.begin(), rows.end(), [](const auto* row) { return row->status != "skipped"; }));
    return inputs;
}

std::string FitSequenceRun::next_name() const { return state_->waiting ? state_->waiting->name : std::string(); }

std::shared_ptr<const Project> FitSequenceRun::trial() const { return state_->trial; }

bool FitSequenceRun::intermediate() const {
    return state_->trial && !state_->trial_kept && state_->waiting &&
           state_->seeded_try != 0 && state_->seeded_try == state_->tries;
}

bool FitSequenceRun::rejected() const { return !state_->trial_kept && !intermediate(); }

std::vector<FitSequenceStageOutcome> FitSequenceRun::run_fit(Project& project, const FitSequenceCallbacks& callbacks) {
    auto& state = *state_;
    if (state.finished) throw std::logic_error("The fit sequence has finished");
    state.live = &project;
    state.callbacks = &callbacks;
    const FinalAction between([&state] { state.callbacks = &state.none; });
    state.before_fit = state.report;
    state.entered = std::chrono::steady_clock::now();
    while (!state.finished && !state.waiting) state.begin_next();
    if (state.waiting) state.go_on();
    while (!state.finished && !state.waiting) state.begin_next();
    state.spent += std::chrono::steady_clock::now() - state.entered;
    return std::exchange(state.ended, {});
}

FitSequenceStageOutcome FitSequenceRun::run_stage(Project& project, std::size_t index,
                                                  const FitSequenceCallbacks& callbacks) {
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

bool single_crystal(const FitSequenceReport& report) {
    return report.family == FitSequenceFamily::SingleCrystalCw || report.family == FitSequenceFamily::SingleCrystalTof;
}

std::pair<const char*, const char*> suggested_action(const FitSequenceReport& report) {
    const auto& reason = report.reason;
    if (reason.find("correlat") != std::string::npos || reason.find("covariance") != std::string::npos)
        return {"reduce_free_parameters", "Hold one of the coupled parameters or supply an independent anchor."};
    if (report.project_restored && report.rise)
        return {"inspect_model", "The result fits worse than the project did at the start; the project is unchanged."};
    if (reason.starts_with("check_failed:") || reason.starts_with("check_unavailable:") ||
        reason.starts_with("mixed_site_"))
        return {"inspect_model", "Check the reported model property or dataset before trying another fit."};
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
        entry.parameter->value = value + step * std::max(std::abs(value), 1.0) * 1e-4;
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
                            .look_at = {"absorption or surface roughness", "background",
                                        "occupancy or atom type", "preferred orientation"}};
        for (const auto& other : entries) {
            if (!other.parameter || !isotropic_displacement(other) || !follow.contains(other.path))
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
            "Look at absorption or surface roughness, the background, the occupancy or atom type, "
            "and preferred orientation.";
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

std::vector<const FitSequenceStageOutcome*> FitSequenceReport::in_order() const {
    std::vector<const FitSequenceStageOutcome*> rows;
    // The stages are in the order they ran. The refit and the last trials of the held parameters
    // come after the one fit. A row with a gain and no fit belongs to the first fit.
    const auto after = std::ranges::find_if(stages, [](const auto& stage) {
        return stage.name == "refit" ||
               (stage.gain && !(stage.fits.empty() && stage.status == "accepted"));
    });
    for (auto at = stages.begin(); at != after; ++at) rows.push_back(&*at);
    if (one_fit) rows.push_back(&*one_fit);
    for (auto at = after; at != stages.end(); ++at) rows.push_back(&*at);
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
    return last.name == "refit" && last.status == "skipped" && last.reason == "same_selection";
}

std::string fit_sequence_report_json(const FitSequenceReport& report) {
    json::Array banks, parameters, stages, terminal, relations;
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
    for (const auto& row : report.held)
        held.emplace_back(json::Object{{"path", row.path}, {"rule", row.rule}, {"value", number_or_null(row.value)}});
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
    json::Value one_fit_row = nullptr;
    if (const auto& one = report.one_fit)
        one_fit_row = json::Object{{"tried", strings(one->tried)}, {"accepted", strings(one->accepted)},
                                   {"status", one->status}, {"reason", one->reason},
                                   {"chi_square_sequence", number_or_null(one->chi_square_before)},
                                   {"chi_square", number_or_null(one->chi_square_after)},
                                   {"rwp", optional_number(one->rwp)}, {"iterations", one->iterations},
                                   {"many_iterations", one->many_iterations},
                                   {"weighted_sum_of_squares", number_or_null(one->chi_square_trial)},
                                   {"stopping_rule", one->stopping_rule}, {"retry_removed", strings(one->retry_removed)},
                                   {"pair", one->pair_first.empty() ? json::Value(nullptr)
                                                                    : json::Value(json::Object{{"first", one->pair_first},
                                                                                               {"second", one->pair_second},
                                                                                               {"r", number_or_null(one->pair_correlation)}})}};
    for (const auto& row : report.moments)
        moments.emplace_back(json::Object{{"path", row.path}, {"name", row.name}, {"label", row.label},
                                          {"unit", row.unit}, {"scope", row.scope}, {"stage", row.stage},
                                          {"value", number_or_null(row.value)}, {"set_by", "magnetic_modes"}});
    for (const auto& stage : report.stages) {
        json::Array windows, anchors;
        for (const auto& window : stage.residual_windows) windows.push_back(json::parse(window));
        for (const auto& anchor : stage.cell_anchors)
            anchors.emplace_back(json::Object{{"bank", anchor.bank}, {"paths", strings(anchor.paths)},
                                              {"skipped", anchor.skipped}});
        auto& rows = stage.name == "reintroduction" || stage.name == "plateau" || stage.name == "refit" ? terminal : stages;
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
            {"undone", stage.undone}, {"reason", stage.reason}, {"stopping_rule", stage.stopping_rule},
            {"first_stopping_rule", stage.first_stopping_rule}, {"chi_square_trial", number_or_null(stage.chi_square_trial)},
            {"retry_removed", strings(stage.retry_removed)}, {"pending", strings(stage.pending)},
            {"residual_windows", std::move(windows)},
            {"cell_anchors", std::move(anchors)}};
        if (const auto retry_n_free = stage.retry_n_free; retry_n_free.has_value()) {
            row.emplace_back("retry_n_free", static_cast<double>(*retry_n_free));
            row.emplace_back("retry_max_abs_correlation", optional_number(stage.retry_max_abs_correlation));
        }
        if (stage.gain) row.emplace_back("gain", number_or_null(*stage.gain));
        rows.emplace_back(std::move(row));
    }
    json::Array fits;
    std::size_t instance = 0;  // which run of a stage, when two of one name and scope follow each other
    for (const auto* stage : report.in_order()) {
        for (const auto& fit : stage->fits)
            fits.emplace_back(json::Object{{"stage", stage->name}, {"scope", fit.bank.empty() ? stage->scope : fit.bank},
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
        {"warnings", std::move(warnings)},
        {"stages", std::move(stages)},
        {"terminal_trials", std::move(terminal)},
        {"one_fit", std::move(one_fit_row)},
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
        out << "The one fit of everything was not kept and nothing else could be tried: the last kept result stands.\n";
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
    out << "\nParameter | Start | Value | Unit | Stage\n";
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

void write_undone_trial(std::ostream& out, const FitSequenceStageOutcome& stage) {
    // The cause comes first and only from the retry record: the check the reason names, the strongest pair
    // when the retry removed one of its members. A reader took the trial's stopping rule for the cause.
    std::vector<std::string> causes;
    if (std::any_of(kHoldReasons.begin(), kHoldReasons.end(), [&](const char* kind) { return stage.reason.find(kind) != std::string::npos; })) causes.push_back("the check its reason names");
    if (contains(stage.retry_removed, stage.pair_first) || contains(stage.retry_removed, stage.pair_second))
        causes.push_back("the strongest pair above");
    out << "  Undid trial " << report_number(stage.chi_square_trial);
    if (!causes.empty()) out << " for " << causes.front() << (causes.size() > 1 ? " and " + causes.back() : "");
    out << " (trial stopped by " << stage.first_stopping_rule << "), retry held ";
    write_list(out, stage.retry_removed);
    out << "\n";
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

// One row per stage, terminal trial and the closing one fit, so the text carries what the JSON carries.
void write_stage_row(std::ostream& out, const FitSequenceStageOutcome& stage) {
    out << stage.name;
    if (!stage.scope.empty()) out << " (" << stage.scope << ")";
    out << " | " << stage.status << " | " << report_number(stage.chi_square_before) << " → "
        << report_number(stage.chi_square_after) << " | " << report_percent(stage.rwp) << " | " << stage.iterations
        << (stage.many_iterations ? " (anomaly)" : "") << " | " << stage.reason;
    if (!stage.stopping_rule.empty()) out << " " << stage.stopping_rule;
    out << "\n";
    if (stage.many_iterations)
        out << "  Anomaly: this stage took " << stage.iterations << " iterations, more than the " << kExpectedIterations << " expected\n";
    for (const auto& [bank, count] : stage.bank_iterations)
        if (count > kExpectedIterations) out << "    " << bank << " " << count << "\n";
    if (!stage.tried.empty()) {
        out << "  Tried "; write_list(out, stage.tried); out << "\n";
    }
    for (const auto& anchor : stage.cell_anchors) {
        out << (anchor.skipped.empty() ? "  Cell seeded on " : "  Cell seed skipped (" + anchor.skipped + ") on ")
            << anchor.bank << " for ";
        write_list(out, anchor.paths);
        out << "\n";
    }
    if (!stage.accepted.empty()) {
        out << "  Accepted "; write_list(out, stage.accepted); out << "\n";
    }
    if (stage.gain) {
        out << "  Held parameters freed again: the sum of squares ";
        if (std::isfinite(*stage.gain))
            out << "fell by " << report_number(*stage.gain) << " times the reduced chi-square";
        else
            out << "is unknown";
        out << "; one parameter is kept free above " << report_number(kTold) << "\n";
    }
    if (!stage.pair_first.empty())
        out << "  Strongest pair " << stage.pair_first << " / " << stage.pair_second
            << " (" << report_number(stage.pair_correlation) << ")\n";
    if (stage.undone) write_undone_trial(out, stage);
    for (const auto& window : stage.residual_windows) write_residual_window(out, window);
}

}  // namespace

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
        for (const auto& row : report.held) out << row.path << " | " << row.rule << " | " << report_number(row.value) << "\n";
    }
    if (!report.moments.empty()) {
        out << "\nMoment set by the magnetic modes | Value | Unit\n";
        for (const auto& row : report.moments) out << row.name << " | " << report_number(row.value) << " | " << row.unit << "\n";
    }
    out << "\nStage | Status | Chi-square before → after | Rwp | Iterations | Note\n";
    for (const auto* stage : report.in_order()) write_stage_row(out, *stage);
    return out.str();
}

}  // namespace edi
