// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_sequence.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "edi/selectors.hpp"
#include "edi/background_estimate.hpp"
#include "edi/calculation.hpp"
#include "edi/fittability.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/presentation.hpp"
#include "edi/project_import.hpp"
#include "edi/su_text.hpp"
#include "edi/symmetry.hpp"
#include "assistant_relation_edits.hpp"
#include "canonical_encoding.hpp"
#include "json.hpp"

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
        if (!first_new && !second_new) throw std::domain_error("correlated_accepted_parameters");
        std::string drop;
        if (first_new && second_new) drop = keeps_first(pair.first, pair.second) ? pair.second : pair.first;
        else drop = first_new ? pair.first : pair.second;
        if (anchored.count(drop) && !(first_new && second_new)) throw std::domain_error("correlated_anchor");
        dropped.push_back(drop);
        fresh.erase(drop);
    }
    (void)old;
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

bool contains(const std::vector<std::string>& list, const std::string& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

// The stage a parameter belongs to in its family, or empty when the standard sequence never frees it (occupancy,
// texture, wavelength, sample displacement and the like need an explicit request).
std::string stage_of(FitSequenceFamily family, bool xray, const ParameterEntry& entry) {
    const auto item = item_of(entry);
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
    if (category == "cell") return "scale";
    if (category == "background") return "background";
    if (item == "instrument.calib_twotheta_offset" || item == "instrument.calib_d_to_tof_offset") return "scale";
    if (category == "instrument" && name.starts_with("calib_d_to_tof_")) return "calibration";
    if (category == "peak_profile" || category == "instrument_profile") {
        if (name.starts_with("asym_") && name != "asym_bb_limit") return "asymmetry";
        if (name.starts_with("rise_") || name.starts_with("decay_")) return "asymmetry";
        if (name.starts_with("broad_") || name.starts_with("mixing_")) return "profile";
        return {};
    }
    if (xray && item == "instrument.setup_wavelength_2_to_1_ratio") return "wavelength_ratio";
    if (xray && category == "absorption") return "absorption";
    return {};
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
    if (!options.experiments.empty())
        for (auto& experiment : project.experiments)
            if (!contains(options.experiments, experiment->name.value())) experiment->calculation_only = true;
}

bool links(const Project& project, const BraggPdExperiment& experiment, const std::string& structure) {
    return std::any_of(experiment.linked_structures.begin(), experiment.linked_structures.end(),
                       [&](const auto& link) {
                           const auto& name = link->structure_id.value();
                           return link->enabled.get() && (name == structure ||
                               (name.empty() && project.structures.size() == 1 &&
                                project.structures.front()->name.value() == structure));
                       });
}

bool in_scope(const Project& project, const ParameterEntry& entry, const std::vector<const BraggPdExperiment*>& experiments) {
    return std::any_of(experiments.begin(), experiments.end(), [&](const auto* experiment) {
        return entry.block_kind == "experiment" ? experiment->name.value() == entry.block_name
                                                : links(project, *experiment, entry.block_name);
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

// Whether a fit may vary the parameter at all, by crysta's marks.
bool fittable(const ParameterEntry& entry) {
    return entry.refinable && entry.parameter && entry.parameter->fit_blocker == FitBlocker::None &&
           entry.parameter->dependence == Dependence::Independent && !entry.parameter->fit_idle &&
           !entry.parameter->fit_method_idle;
}

}  // namespace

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

FitSequencePlan plan_selected(Project& project, const FitSequenceOptions& options,
                              const std::set<std::string>& generated_backgrounds) {
    refresh_fittability(project);
    bool xray = false;
    FitSequencePlan plan;
    plan.family = family_of(project, xray);
    const auto experiments = fitted_experiments(project);
    const auto entries = entries_of(project);
    std::set<std::string> known;
    for (const auto& entry : entries) known.insert(entry.walk.path);
    for (const auto* list : {&options.fixed, &options.subset})
        for (const auto& path : *list)
            if (!known.contains(path)) throw std::invalid_argument("invalid_given: no parameter has the path " + path);
    const bool joint = experiments.size() > 1;
    for (const auto& anchor : options.anchors) {
        const auto separator = anchor.rfind('.');
        if (separator == std::string::npos && !joint && needs_anchor(anchor)) continue;
        if (separator == std::string::npos || !needs_anchor(anchor.substr(separator + 1)) ||
            std::none_of(experiments.begin(), experiments.end(), [&](const auto* experiment) {
                return experiment->name.value() == anchor.substr(0, separator);
            }))
            throw std::invalid_argument("invalid_given: an anchor must name its fitted experiment and stage: " + anchor);
    }
    const bool declared = std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) {
        return fittable(entry.walk) && entry.walk.parameter->free && in_scope(project, entry.walk, experiments) &&
               !generated_backgrounds.contains(entry.walk.path);
    });
    const auto requested = [&](const ParameterEntry& walk) {
        if (!fittable(walk) || contains(options.fixed, walk.path)) return false;
        if (walk.category == "magnetic_form_factor" && !walk.parameter->free) return false;
        if (!options.subset.empty()) return contains(options.subset, walk.path);
        return !declared || walk.parameter->free || generated_backgrounds.contains(walk.path);
    };
    const auto fixed_as_anchor = [&](const ParameterEntry& walk) {
        // A relation can move a non-fittable target when the sequence frees its source.
        if (walk.parameter->dependence == Dependence::Constrained) return false;
        return !fittable(walk) || contains(options.fixed, walk.path) ||
               (declared && !walk.parameter->free && !contains(options.subset, walk.path));
    };
    const auto tof = [](const BraggPdExperiment& experiment) {
        return experiment.experiment_type.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    };
    const auto xray_bank = [](const BraggPdExperiment& experiment) {
        return experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    };
    const auto anchored_axis = [&](const BraggPdExperiment& bank, bool hold_calibration) {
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
    };
    // A linear term the project holds fixes the d axis, so the quadratic and reciprocal terms are identifiable
    // against it without another anchor (the linear term itself still needs one when it is free).
    const auto linear_term_held = [&](const BraggPdExperiment& bank) {
        return std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) {
            return entry.walk.block_name == bank.name.value() && entry.walk.category == "instrument" &&
                   entry.walk.name == "calib_d_to_tof_linear" && std::isfinite(entry.walk.parameter->value.get()) &&
                   entry.walk.parameter->value.get() > 0 && fixed_as_anchor(entry.walk) && !requested(entry.walk);
        });
    };
    const auto calibration_anchor = [&](const BraggPdExperiment& bank) {
        for (const auto& phase : project.structures) {
            const std::string structure(phase->name.value());
            if (!links(project, bank, structure)) continue;
            bool present = false, fixed_cell = true;
            for (const auto& entry : entries) {
                if (entry.walk.block_kind != "structure" || entry.walk.block_name != structure ||
                    entry.walk.category != "cell") continue;
                present = true;
                fixed_cell = fixed_cell && std::isfinite(entry.walk.parameter->value.get()) && fixed_as_anchor(entry.walk);
            }
            if (present && fixed_cell) return true;
            for (const auto* other : experiments)
                if (other != &bank && links(project, *other, structure) && anchored_axis(*other, false)) return true;
        }
        return false;
    };
    const bool any_tof = std::any_of(experiments.begin(), experiments.end(), [&](const auto* exp) { return tof(*exp); });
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
    const auto user_related = [&](const ParameterEntry& walk) {
        const auto name = edi_name_of(walk);
        return walk.parameter->dependence != Dependence::Independent ||
               std::any_of(project.aliases.begin(), project.aliases.end(),
                           [&](const auto& alias) { return alias->parameter_unique_name.value() == name; });
    };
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
            return other != *phase && links(project, **bank, std::string(other->name.value())) && !magnetic_only(*other);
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
                const ParameterEntry* sl = nullptr;
                const ParameterEntry* dl = nullptr;
                for (const auto& entry : entries) {
                    if (entry.walk.block_name != bank->name.value() || !contains(planned.paths, entry.walk.path)) continue;
                    if (entry.walk.name == "asym_fcj_sl") sl = &entry.walk;
                    if (entry.walk.name == "asym_fcj_dl") dl = &entry.walk;
                }
                if (sl && dl && !user_related(*sl) && !user_related(*dl)) {
                    const double s = sl->parameter->value.get(), d = dl->parameter->value.get();
                    if (s != d && s != 0 && d != 0) {
                        // Two apertures the user set apart are the user's: D/L is held and S/L refined alone.
                        std::erase(planned.paths, dl->path);
                        plan.held.push_back({dl->path, "asymmetry:user_apertures", d});
                        held_early.insert(dl->path);
                    } else {
                        fcj_tied.emplace(std::string(bank->name.value()), sl->path);
                    }
                }
            }
            const bool given_anchor = bank && (contains(options.anchors, std::string(bank->name.value()) + "." + stage) ||
                                               (!joint && contains(options.anchors, stage)));
            if (needs_anchor(stage) && !planned.paths.empty() && !given_anchor &&
                !(stage == "calibration" && bank && (calibration_anchor(*bank) || linear_term_held(*bank)))) {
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
                for (const auto& structure : project.structures) {
                    std::vector<std::string> cell;
                    for (const auto& entry : entries)
                        if (entry.walk.category == "cell" && entry.walk.block_name == structure->name.value() &&
                            in_scope(project, entry.walk, experiments) && requested(entry.walk))
                            cell.push_back(entry.walk.path);
                    if (cell.empty()) continue;
                    const auto anchor = std::find_if(experiments.begin(), experiments.end(), [&](const auto* linked) {
                        return links(project, *linked, structure->name.value()) && anchored_axis(*linked, true);
                    });
                    if (anchor == experiments.end()) unanchored.push_back({"cell", {}, {}, "no_anchor"});
                    else {
                        planned.paths.insert(planned.paths.end(), cell.begin(), cell.end());
                        planned.cell_anchors.push_back({std::string((*anchor)->name.value()), std::move(cell)});
                    }
                }
            }
            add_stage(std::move(planned));
            for (auto& missing : unanchored) add_stage(std::move(missing));
        }
    }
    // The project's own free parameters that no stage above took (an occupancy, the CW wavelength, sample
    // displacement, size and strain terms): a closing stage frees them together with everything accepted, unless
    // their own stage was skipped, which the report then names as the rule (ADR-0124).
    std::set<std::string> planned_paths;
    for (const auto& stage : plan.stages) planned_paths.insert(stage.paths.begin(), stage.paths.end());
    FitSequenceStage closing{"closing", {}, {}, {}};
    for (const auto& entry : entries) {
        const auto& walk = entry.walk;
        if (!requested(walk) || (!walk.parameter->free && options.subset.empty()) ||
            !in_scope(project, walk, experiments) || planned_paths.contains(walk.path) ||
            generated_backgrounds.contains(walk.path) || held_early.contains(walk.path))
            continue;
        const auto stage = stage_of(plan.family, xray, walk);
        const auto bank = std::find_if(experiments.begin(), experiments.end(), [&](const auto* experiment) {
            return walk.block_kind == "experiment" && experiment->name.value() == walk.block_name;
        });
        if (walk.category == "instrument" && walk.name == "setup_wavelength" &&
            (bank == experiments.end() || !calibration_anchor(**bank))) {
            // The wavelength scales the whole axis with the cell: it needs a fixed cell or another dataset as the anchor.
            plan.held.push_back({walk.path, "wavelength:no_anchor", walk.parameter->value.get()});
        } else if (!stage.empty()) {
            // Its own stage left it out: the stage's skip reason is the rule.
            std::string reason = "not_planned";
            for (const auto& planned : plan.stages)
                if (planned.name == stage && !planned.skipped.empty() &&
                    (planned.scope.empty() || planned.scope == walk.block_name))
                    reason = planned.skipped;
            std::string why = stage;
            why += ':';
            why += reason;
            plan.held.push_back({walk.path, std::move(why), walk.parameter->value.get()});
        } else {
            closing.paths.push_back(walk.path);
        }
    }
    if (!closing.paths.empty()) plan.stages.push_back(std::move(closing));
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

struct FitOutcome {
    FitResultBase result;
    double wss = std::numeric_limits<double>::quiet_NaN();
    std::size_t parameter_count = 0;
};

FitOutcome fit_once(Project& candidate, const FitSequenceCallbacks& callbacks, const std::string& mode) {
    FitOutcome outcome;
    // The mode picks the entry: several datasets fit jointly, or each alone with its own structures when the project
    // says independent (ADR-0081); the pooled result is the sequence's objective either way.
    candidate.fitting_mode = mode;
    // Native fit eligibility inspects all free flags, including those outside the selected experiments.
    const auto experiments = fitted_experiments(candidate);
    std::set<std::string> held_outside_scope;
    for (auto& entry : parameter_entries(candidate)) {
        if (!entry.parameter->free || in_scope(candidate, entry, experiments)) continue;
        held_outside_scope.insert(entry.path);
        entry.parameter->free = false;
    }
    outcome.result = mode == "joint" ? candidate.fit_joint(callbacks.on_iteration, callbacks.on_start, callbacks.should_cancel)
                     : mode == "independent"
                         ? candidate.fit_independent(callbacks.on_iteration, callbacks.on_start, {}, {}, callbacks.should_cancel, {})
                         : candidate.fit(callbacks.on_iteration, callbacks.on_start, callbacks.should_cancel);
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
// The parameter a failed physical check names when holding it can save the stage: an ADP below zero or an occupancy
// outside [0, 1]; empty for any other failure.
// The parameters a stage took out of range, which its retry holds: an ADP or an occupancy, or the width terms of a
// Gaussian or Lorentzian width that went negative (space-separated).
std::vector<std::string> out_of_range_parameters(const std::string& failure) {
    for (const std::string prefix : {"check_failed:adp_iso:", "check_failed:occupancy:"})
        if (failure.starts_with(prefix)) return {failure.substr(prefix.size())};
    std::vector<std::string> held;
    for (const std::string prefix : {"check_failed:width_gauss:", "check_failed:width_lorentz:"}) {
        if (!failure.starts_with(prefix)) continue;
        std::istringstream paths(failure.substr(prefix.size()));
        for (std::string path; paths >> path;) held.push_back(path);
    }
    return held;
}

std::string physical_check(Project& accepted, Project& candidate) {
    const auto before = values_of(accepted);
    const auto experiments = fitted_experiments(candidate);
    const auto entries = parameter_entries(candidate);
    std::set<std::string> changed_cells, changed_profiles, changed_tensors, changed_extinction;
    // The width terms that moved, by bank and kind, the negative ones first: what a negative width holds.
    std::map<std::string, std::map<std::string, std::vector<std::string>>> moved_widths;
    std::map<std::string, std::map<std::string, double>> tensors;
    for (const auto& entry : entries) {
        if (!entry.parameter || !in_scope(candidate, entry, experiments)) continue;
        const double value = entry.parameter->value;
        const auto old = before.find(entry.path);
        const bool moved = old == before.end() ||
                           (old->second != value && !(std::isnan(old->second) && std::isnan(value)));
        if (entry.category == "atom_site_aniso") {
            const auto prefix = entry.path.substr(0, entry.path.find_last_of('.'));
            tensors[prefix][entry.name] = value;
            if (moved) changed_tensors.insert(prefix);
        }
        if (!moved) continue;
        if (!std::isfinite(value)) return "non_finite:" + entry.path;
        if (entry.category == "cell") changed_cells.insert(entry.block_name);
        // Anything a width reads: the profile, every size and strain term (shape, coefficients, the isotropic terms)
        // and the beam. A cell move reaches the widths through d and the direction, below.
        if (entry.category == "peak_profile" || entry.category == "instrument_profile" || entry.category.starts_with(edi::microstructure::kCategory) ||
            (entry.category == "instrument" &&
            (entry.name.starts_with("calib_") || entry.name.starts_with("setup_wavelength"))))
            changed_profiles.insert(entry.block_name);
        for (const std::string kind : {"broad_gauss", "broad_lorentz"}) {
            if (!entry.name.starts_with(kind)) continue;
            auto& terms = moved_widths[entry.block_name][kind];
            terms.insert(value < 0 ? terms.begin() : terms.end(), entry.path);
        }
        if (entry.category == "linked_structure" && entry.name == "scale" && value <= 0) return "scale:" + entry.path;
        if (entry.category == "atom_site" && entry.name == "adp_iso" && value < 0) return "adp_iso:" + entry.path;
        if (entry.category == "atom_site" && entry.name == "occupancy" && (value < 0 || value > 1))
            return "occupancy:" + entry.path;
        if (entry.category == "extinction") {
            const auto bank = std::find_if(experiments.begin(), experiments.end(), [&](const auto* experiment) {
                return experiment->name.value() == entry.block_name;
            });
            if (bank != experiments.end() && (*bank)->extinction.type == "larson-anisotropic") {
                if (entry.name.starts_with("coefficient_")) changed_extinction.insert(entry.block_name);
            } else if (value < 0) {
                return "extinction:" + entry.path;
            }
        }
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
        if (!changed_extinction.contains(name)) continue;
        const auto& model = bank->extinction;
        const auto coefficient = [](const OptionalParameter& term) { return term ? term->value.get() : 0.0; };
        // The polynomial uses x12*h*k, so its symmetric matrix has x12/2 in both off-diagonal entries.
        if (!nonnegative_quadratic(coefficient(model.coefficient_11), coefficient(model.coefficient_22),
                                   coefficient(model.coefficient_33), coefficient(model.coefficient_12) / 2,
                                   coefficient(model.coefficient_13) / 2, coefficient(model.coefficient_23) / 2))
            return "extinction:" + name;
    }
    for (const auto& structure : candidate.structures) {
        if (!changed_cells.contains(structure->name.value())) continue;
        const auto& cell = structure->cell;
        const double a = cell.length_a.value, b = cell.length_b.value, c = cell.length_c.value;
        const double deg = std::numbers::pi / 180.0;
        const double alpha = cell.angle_alpha.value, beta = cell.angle_beta.value, gamma = cell.angle_gamma.value;
        if (!(a > 0 && b > 0 && c > 0 && alpha > 0 && alpha < 180 && beta > 0 && beta < 180 &&
              gamma > 0 && gamma < 180 &&
              fit_sequence_rules::positive_definite(1, 1, 1, std::cos(gamma * deg),
                                                     std::cos(beta * deg), std::cos(alpha * deg))))
            return "cell:" + structure->name.value();
    }
    for (const auto& prefix : changed_tensors) {
        const auto& tensor = tensors.at(prefix);
        const auto get = [&](const char* key) {
            const auto it = tensor.find(key);
            return it == tensor.end() ? std::numeric_limits<double>::quiet_NaN() : it->second;
        };
        if (!fit_sequence_rules::positive_definite(get("adp_11"), get("adp_22"), get("adp_33"), get("adp_12"),
                                                   get("adp_13"), get("adp_23")))
            return "adp_tensor:" + prefix;
    }

    for (const auto index : fit_context(candidate)) {
        const auto& bank = *candidate.experiments[index];
        const std::string name(bank.name.value());
        if (!bank.data || bank.calculation_only || !changed_profiles.contains(name)) continue;
        std::string unavailable = "check_unavailable:width:" + name;
        const auto source = capture_pattern(candidate, index);
        const auto& refln = bank.refln;
        if (!source.current || !source.x || source.x->empty() || refln.position.empty() ||
            refln.position.size() != refln.d_spacing.size()) return unavailable;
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
        for (std::size_t row = 0; row < refln.position.size(); ++row) {
            const double x = refln.position[row];
            if (!std::isfinite(x)) return unavailable;
            if (row >= refln.structure_id.size() || row >= refln.index_h.size() || row >= refln.index_k.size() ||
                row >= refln.index_l.size()) return unavailable;
            const double d = refln.d_spacing[row];
            if (!std::isfinite(d) || d <= 0) return unavailable;
            rows_of[refln.structure_id[row]].push_back(row);
        }
        const auto fitted = [&](double x) { return x >= low && x <= high && included(x); };
        // The moved terms of that width, the negative ones if any; none moved (a cell moved it) holds nothing.
        const auto width_failure = [&](const std::string& kind) -> std::string {
            const auto found = moved_widths.find(name);
            if (found == moved_widths.end() || !found->second.contains(kind)) return "width:" + name;
            const auto negative = [&](const std::string& item) {
                for (const auto& entry : entries)
                    if (entry.path == item && entry.parameter) return entry.parameter->value < 0;
                return false;
            };
            const auto& terms = found->second.at(kind);
            const bool some_negative = negative(terms.front());
            std::string paths;
            for (const auto& path : terms) {
                if (some_negative && !negative(path)) break;
                paths += (paths.empty() ? "" : " ") + path;
            }
            return (kind == "broad_gauss" ? "width_gauss:" : "width_lorentz:") + paths;
        };
        bool any = false;
        for (const auto& [structure_id, rows] : rows_of) {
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
                    if (!inside) continue;
                    return "width:" + name;  // crysta cannot evaluate a width there (a tensor not positive definite)
                }
                if (widths.size() != chosen.size()) {
                    if (!inside) continue;
                    return unavailable;
                }
                for (std::size_t i = 0; i < chosen.size(); ++i) {
                    if (inside) {
                        any = true;
                        // A Gaussian width (U tan^2 + V tan + W, or sigma^2) not positive, or a Lorentzian one
                        // (X tan + Y / cos, or gamma) below 0, anywhere in the fitted range: one term may be negative
                        // (V usually is), the width may not. Lorentzian 0 is a pure Gaussian.
                        const char* kind = widths[i].gauss <= 0 ? "broad_gauss" : widths[i].lorentz < 0 ? "broad_lorentz" : nullptr;
                        if (kind) return width_failure(kind);
                        if (!widths[i].valid) return "width:" + name;
                    }
                    if (widths[i].second && fitted(refln.position[chosen[i]] + widths[i].second_shift)) {
                        any = true;
                        if (!widths[i].second_valid) return "width:" + name;
                    }
                }
            }
        }
        if (!any) return unavailable;
    }
    return {};
}

// ADR-0124 limits how much a joint stage may raise an individual dataset's weighted sum of squares.
constexpr double kBankAllowance = 0.02;
// How many times a stage fit that stops at the project's iteration limit is continued from its end (ADR-0124).
constexpr int kStageContinuations = 5;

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
        if (after->chi_square > before->chi_square * (1.0 + kBankAllowance))
            return "check_failed:component_degraded:" + name;
    }
    return {};
}

struct Covariance {
    std::set<std::string> population;
    std::vector<Pair> pairs;
    bool available = false;
};

// `owner_of` names the experiment each path's fit belongs to in independent mode: a pair across two experiments
// has no correlation row, by construction, so only the pairs within one experiment are expected.
Covariance covariance_of(const FitOutcome& fit, const std::map<std::string, std::string>& path_of,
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
    std::set<std::pair<std::string, std::string>> seen;
    for (const auto& row : fit.result.correlations) {
        const auto& a = path(row.parameter_unique_name_i.value());
        const auto& b = path(row.parameter_unique_name_j.value());
        const double r = row.correlation.get();
        if (a == b || !covariance.population.contains(a) || !covariance.population.contains(b) ||
            !std::isfinite(r) || std::abs(r) > 1 || !seen.emplace(std::min(a, b), std::max(a, b)).second)
            continue;
        covariance.pairs.push_back({std::min(a, b), std::max(a, b), r});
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
// depends on them only through H + S and |H - S|, so freeing both leaves the covariance singular. Apertures a user
// relation touches, or set apart from each other, are left alone.
std::vector<std::string> tie_fcj_apertures(Project& trial, const std::vector<std::string>& group,
                                           std::vector<std::string>* dependents = nullptr) {
    using namespace assistant::detail;
    const auto entries = parameter_entries(trial);
    std::vector<NativeAliasInput> aliases;
    std::vector<NativeConstraintInput> constraints;
    std::vector<std::string> added;
    for (const auto& experiment : trial.experiments) {
        const ParameterEntry* sl = nullptr;
        const ParameterEntry* dl = nullptr;
        for (const auto& entry : entries) {
            if (entry.block_name != experiment->name.value() || !entry.parameter) continue;
            if (entry.name == "asym_fcj_sl") sl = &entry;
            if (entry.name == "asym_fcj_dl") dl = &entry;
        }
        if (!sl || !dl || !contains(group, sl->path) || !contains(group, dl->path) ||
            sl->parameter->dependence != Dependence::Independent || dl->parameter->dependence != Dependence::Independent)
            continue;
        const double s = sl->parameter->value.get(), d = dl->parameter->value.get();
        if (s != d && s != 0 && d != 0) continue;
        const std::string block(experiment->name.value());
        const std::string owner = "fcj_sl_" + block, dependent = "fcj_dl_" + block;
        const auto named = [&](const std::string& id) {
            return std::any_of(trial.aliases.begin(), trial.aliases.end(), [&](const auto& row) { return row->id.value() == id; });
        };
        if (named(owner) || named(dependent)) throw std::invalid_argument("an FCJ alias name is taken");
        // One common start: the value they share, or the one that is not 0; never D/L at 0.
        const double start = s != 0 ? s : d;
        sl->parameter->value = start;
        dl->parameter->value = start;
        aliases.push_back({owner, sl->path});
        aliases.push_back({dependent, dl->path});
        std::string expression = dependent;
        expression.append(" = ").append(owner);
        constraints.push_back({dependent, expression, true});
        added.push_back(expression);
        if (dependents) dependents->push_back(dl->path);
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

// The release stage: the FCJ tie of each S/L in the group is disabled, D/L staying at the tied value and held, so S/L
// is refined alone. False when no tie is there to release.
bool release_fcj_tie(Project& trial, const std::vector<std::string>& group) {
    bool released = false;
    for (const auto& entry : parameter_entries(trial)) {
        if (entry.name != "asym_fcj_sl" || !contains(group, entry.path)) continue;
        for (auto& rule : trial.constraints)
            if (rule->id.value() == "fcj_dl_" + entry.block_name && rule->enabled.get()) {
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
// user relation on either scale, or several nuclear phases on the pattern, leave the scale as it is.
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
            if (!links(trial, *experiment, std::string(structure->name.value()))) continue;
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
        if (!nuc || contains(options.fixed, nuc->path) || nuc->parameter->dependence != Dependence::Independent || aliased(*nuc))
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

void publish_backgrounds(Project& to, const Project& from) {
    for (std::size_t i = 0; i < to.experiments.size(); ++i) {
        auto& target = *to.experiments[i];
        const auto& source = *from.experiments[i];
        if (target.name.value() != source.name.value()) throw std::logic_error("The fitted experiments do not match");
        if (target.background.size() != source.background.size()) target.background = source.background;
        if (target.background_terms.size() != source.background_terms.size())
            target.background_terms = source.background_terms;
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
    std::vector<std::size_t> background_points, background_terms, extracted;
    bool relations;

    SequenceAdoption(Project& target, Project& source)
        : image(target), live(target),
          relations(detail::relation_inputs(target.aliases, target.constraints) !=
                    detail::relation_inputs(source.aliases, source.constraints)) {
        if (image.experiments.size() != source.experiments.size())
            throw std::logic_error("The fitted experiments do not match");
        publish_backgrounds(image, source);
        if (relations) {
            image.aliases = source.aliases;
            image.constraints = source.constraints;
            refresh_relations(image);
        }
        if (!copy_parameter_states(image, source))
            throw std::logic_error("The accepted fit does not map onto the project");
        image.fit_result = source.fit_result;
        std::map<std::string, Parameter*> live_paths;
        for (const auto& entry : parameter_entries(target)) live_paths.emplace(entry.path, entry.parameter);
        const auto source_entries = parameter_entries(source);
        const auto image_entries = parameter_entries(image);
        for (std::size_t i = 0; i < image.experiments.size(); ++i) {
            if (source.experiments[i]->calculation_only) clear_fit_share(*image.experiments[i]);
            else copy_fit_share(*image.experiments[i], *source.experiments[i]);
            if (live.experiments[i]->background.size() != image.experiments[i]->background.size())
                background_points.push_back(i);
            if (live.experiments[i]->background_terms.size() != image.experiments[i]->background_terms.size())
                background_terms.push_back(i);
            if (!live.experiments[i]->extracted_intensities.empty() || !image.experiments[i]->extracted_intensities.empty())
                extracted.push_back(i);
        }
        // One Undo returns the rows to what they were before the sequence (ADR-0114 §1), whichever stage's fit the
        // published result came from: a Le Bail or Pawley sequence that replaced the rows keeps the live ones whole,
        // a row it only moved starts from its live value, and a start left by a fit before the sequence is not
        // replayed.
        for (const auto i : extracted) {
            const auto& before = live.experiments[i]->extracted_intensities;
            auto& after = image.experiments[i]->extracted_intensities;
            bool same = before.size() == after.size();
            for (std::size_t row = 0; same && row < before.size(); ++row)
                same = before[row]->structure_id.value() == after[row]->structure_id.value() &&
                       before[row]->index_h.get() == after[row]->index_h.get() &&
                       before[row]->index_k.get() == after[row]->index_k.get() &&
                       before[row]->index_l.get() == after[row]->index_l.get();
            auto& snapshot = image.experiments[i]->extracted_intensities_before_fit;
            snapshot.reset();
            if (same) {
                for (std::size_t row = 0; row < before.size(); ++row) {
                    Parameter& fitted = after[row]->f_squared;
                    const Parameter& was = before[row]->f_squared;
                    if (fitted.value.get() != was.value.get() || fitted.uncertainty.get() != was.uncertainty.get()) {
                        fitted.start_value = was.value.get();
                        fitted.start_uncertainty = was.uncertainty.get();
                    } else {
                        fitted.start_value.reset();
                        fitted.start_uncertainty.reset();
                    }
                }
                continue;
            }
            std::vector<ExtractedIntensity> rows;
            rows.reserve(before.size());
            for (const auto& row : before) {
                rows.push_back(*row);
                rows.back().f_squared.start_value.reset();
                rows.back().f_squared.start_uncertainty.reset();
            }
            snapshot = std::move(rows);
        }
        for (std::size_t i = 0; i < image_entries.size(); ++i) {
            const auto& entry = image_entries[i];
            entry.parameter->free = source_entries[i].parameter->free.get();
            if (entry.category == "background" &&
                std::any_of(background_points.begin(), background_points.end(), [&](std::size_t index) {
                    return image.experiments[index]->name.value() == entry.block_name;
                })) continue;
            if (entry.category == "background" &&
                std::any_of(background_terms.begin(), background_terms.end(), [&](std::size_t index) {
                    return image.experiments[index]->name.value() == entry.block_name;
                })) continue;
            const auto found = live_paths.find(entry.path);
            if (found == live_paths.end() || !found->second)
                throw std::logic_error("The fit image has a parameter outside its prepared rows");
            parameters.emplace_back(found->second, entry.parameter);
            // The start one Undo returns to is the live value, whichever stage's fit the published result came
            // from; a parameter the sequence left as it was carries no start.
            Parameter& fitted = *entry.parameter;
            const Parameter& was = *found->second;
            if (fitted.value.get() != was.value.get() || fitted.uncertainty.get() != was.uncertainty.get()) {
                fitted.start_value = was.value.get();
                fitted.start_uncertainty = was.uncertainty.get();
            } else {
                fitted.start_value.reset();
                fitted.start_uncertainty.reset();
            }
        }
        // An auto-mode background the fit refined is the background now (ADR-0040), as after a single fit: the record
        // is taken on the adopted points and flags, or the next calculation reads them as edited by hand.
        for (const auto& experiment : image.experiments) record_fitted_background(*experiment);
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
        for (const auto i : background_points) std::swap(live.experiments[i]->background, image.experiments[i]->background);
        for (const auto i : background_terms) std::swap(live.experiments[i]->background_terms, image.experiments[i]->background_terms);
        for (const auto i : extracted) {
            std::swap(live.experiments[i]->extracted_intensities, image.experiments[i]->extracted_intensities);
            std::swap(live.experiments[i]->extracted_intensities_before_fit,
                      image.experiments[i]->extracted_intensities_before_fit);
        }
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

// The sequence between stages: what one run_fit_sequence call used to keep as locals. Each step is a member so a
// caller can run the planned stages one at a time; the closing reintroduction and plateau fits run in close().
struct FitSequenceRun::State {
    State(Project& project, const FitSequenceOptions& given);
    State(const State&) = delete;
    State& operator=(const State&) = delete;

    Project* live = nullptr;                          // the caller's project, written when the run finishes
    const FitSequenceCallbacks* callbacks = nullptr;  // the callbacks of the current call
    std::size_t next = 0;
    bool finished = false;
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
    std::map<std::string, double> starts;
    std::set<std::string> accepted_free;
    // The stage's tried list before any tie, and the directions its attempts so far freed as their own
    // parameters: a retry may make the other member of a mixed site the independent one.
    std::vector<std::string> stage_tried_initial, stage_independents;
    std::optional<FitResultBase> accepted_result;
    std::set<std::string> accepted_population;
    double accepted_wss = std::numeric_limits<double>::infinity();
    double start_wss = std::numeric_limits<double>::quiet_NaN();  // the objective the sequence started from
    std::map<std::string, std::string> released_in;
    bool any_accepted = false;
    std::map<std::size_t, std::vector<std::string>> dropped_in;  // stage index -> members undone for a correlation or held out of range
    std::map<std::string, std::string> path_of;
    std::map<std::string, std::string> owner_of;  // independent mode: path -> the experiment whose fit varies it

    std::function<FitSequenceReport(const std::string&, const std::string&)> restore, finish;
    std::function<void(const FitSequenceStageOutcome&)> record;
    std::function<void(std::unique_ptr<Project>, FitOutcome, Covariance, const std::vector<std::string>&,
                       const std::string&)>
        adopt;
    std::function<FitSequenceReport(const std::string&, FitSequenceStageOutcome&)> fell_back;
    std::function<bool()> cancelled;
    std::function<std::string(const FitSequenceStage&, const std::vector<std::string>&, FitOutcome&, Covariance&,
                              std::unique_ptr<Project>&, FitSequenceStageOutcome&, std::vector<std::string>&)>
        attempt;
    std::function<void(const std::vector<std::string>&, const std::vector<std::string>&, FitSequenceStageOutcome&)>
        tried_independents;
    std::function<double()> prior_chi_square;
    std::function<bool(const Covariance&)> strong_pair;
    std::function<FitSequenceStageOutcome(const std::string&, const std::vector<std::string>&)> final_attempt;
    std::function<std::optional<FitSequenceReport>(std::size_t, FitSequenceStageOutcome&)> step;
    std::function<FitSequenceReport()> close;
    std::function<bool()> one_fit;
};

FitSequenceRun::State::State(Project& project, const FitSequenceOptions& given)
    : options(with_given_paths(project, given)) {
    // Every fit runs on a copy; the project is written once, at the end, so restoring it is not writing it.
    restore = [this](const std::string& status, const std::string& reason) {
        report.status = status;
        report.reason = reason;
        report.project_restored = true;
        report.relations_added.clear();
        return report;
    };
    accepted = std::make_unique<Project>(project);
    try {
        select_scope(*accepted, options);
        const auto generated = estimate_missing_backgrounds(*accepted);
        plan = plan_selected(*accepted, options, generated);
    } catch (const std::invalid_argument& error) {
        restore("refused", error.what());
        finished = true;
        return;
    }
    report.family = plan.family;
    report.held = plan.held;
    for (const auto* experiment : fitted_experiments(*accepted)) bank_names.emplace_back(experiment->name.value());
    joint = bank_names.size() > 1;
    mode = fit_kind(project) == "independent" ? "independent" : joint ? "joint" : "single";
    if (mode == "independent")
        for (const auto& entry : parameter_entries(*accepted)) {
            if (entry.block_kind == "experiment") owner_of[entry.path] = entry.block_name;
            else if (entry.block_kind == "structure")
                for (const auto* experiment : fitted_experiments(*accepted))
                    if (links(*accepted, *experiment, entry.block_name)) owner_of[entry.path] = experiment->name.value();
        }
    report.experiments = bank_names;
    starts = values_of(*accepted);  // the report's Start column: the values before the sequence
    origin = std::make_unique<Project>(*accepted);

    finish = [this](const std::string& given_status, const std::string& given_reason) {
        // The sequence never ends worse than one fit of everything it set out to fit, from the same start.
        const bool lower = (given_status == "completed" || given_status == "handed_back") && one_fit();
        const std::string status = lower ? "completed" : given_status;
        const std::string reason = lower ? "one_fit_lower" : given_reason;
        if (!any_accepted && status != "completed") return restore(status, reason);
        // A parameter a stage held out of range or for a correlation and the end did not free again is listed with
        // that rule, as a parameter a skipped stage left is.
        if (status == "completed") {
            const auto held_values = values_of(*accepted);
            for (const auto& [path, rule] : hold_rule)
                if (!accepted_free.contains(path)) {
                    const auto value = held_values.find(path);
                    report.held.push_back({path, rule, value == held_values.end() ? std::numeric_limits<double>::quiet_NaN() : value->second});
                }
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
            report.reduced_chi_square_start = dof > 0 && std::isfinite(start_wss) ? start_wss / dof
                                                                                   : std::numeric_limits<double>::quiet_NaN();
            report.rwp = r.rwp;
            for (const auto& bank : r.banks) {
                const auto experiment = std::find_if(
                    accepted->experiments.begin(), accepted->experiments.end(),
                    [&](const auto& item) { return item->name.value() == bank.name; });
                FitSequenceBank row{bank.name, bank.n_points, bank.rwp, bank.chi_square, {}, {}};
                if (experiment != accepted->experiments.end()) {
                    row.rp = (*experiment)->fit_prof_r_factor;
                    row.rexp = (*experiment)->fit_prof_wr_expected;
                }
                report.banks.push_back(std::move(row));
            }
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
            const std::optional<double>& su = entry.parameter->uncertainty;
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
        try {
            adopt_fit_sequence(*live, *accepted);
        } catch (const std::exception& error) {
            report.result.reset();
            report.parameters.clear();
            report.moments.clear();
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
            return restore("refused", std::string("internal_error: ") + error.what());
        }
        return report;
    };

    for (auto& entry : parameter_entries(*accepted)) path_of[edi_name_of(entry)] = entry.path;

    record = [this](const FitSequenceStageOutcome& outcome) {
        report.stages.push_back(outcome);
        if (callbacks->on_stage) callbacks->on_stage(outcome);
    };
    adopt = [this](std::unique_ptr<Project> candidate, FitOutcome fit, Covariance covariance,
                           const std::vector<std::string>& released, const std::string& stage) {
        for (const auto& path : released) released_in.emplace(path, stage);
        accepted_free.insert(released.begin(), released.end());
        accepted_population = std::move(covariance.population);
        accepted_wss = fit.wss;
        accepted_result = std::move(fit.result);
        accepted = std::move(candidate);
        any_accepted = true;
    };
    fell_back = [this](const std::string& reason, FitSequenceStageOutcome& outcome) {
        outcome.status = "handed_back";
        outcome.reason = reason;
        record(outcome);
        return finish("handed_back", outcome.reason);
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
    attempt = [this](const FitSequenceStage& stage, const std::vector<std::string>& group,
                             FitOutcome& fitted, Covariance& covariance, std::unique_ptr<Project>& candidate,
                             FitSequenceStageOutcome& outcome, std::vector<std::string>& ties) -> std::string {
        if (cancelled()) return "cancelled";
        auto free = accepted_free;
        free.insert(group.begin(), group.end());
        candidate = std::make_unique<Project>(*accepted);
        set_free(*candidate, free);
        if (stage.name == "adp" && !options.keep_distinct_adp) {
            try {
                // A tied peer follows its owner: the fit does not try it as a parameter of its own.
                std::vector<std::string> tied;
                ties = tie_mixed_sites(*candidate, options, group, &tied);
                tried_independents(group, tied, outcome);
            } catch (const std::exception&) {
                return "mixed_site_relation_refused";
            }
        }
        if (stage.name == "asymmetry") {
            try {
                std::vector<std::string> tied;
                ties = tie_fcj_apertures(*candidate, group, &tied);
                tried_independents(group, tied, outcome);
            } catch (const std::exception&) {
                return "fcj_relation_refused";
            }
        }
        if (stage.name == "asymmetry_release" && !release_fcj_tie(*candidate, group)) return "no_tie";
        if (stage.name == "scale") {
            try {
                std::vector<std::string> tied;
                ties = tie_magnetic_scales(*candidate, options, group, &tied);
                tried_independents(group, tied, outcome);
            } catch (const std::exception&) {
                return "magnetic_scale_relation_refused";
            }
        }
        std::optional<FitResultBase> pre_seed;
        outcome.cell_anchors.clear();
        // The sequence's start is reported once, from its first fit over the whole scope (the pooled probe before a
        // cell seed, else the stage's fit): the same record as the first stage's chi_square_before. A one-bank seed
        // fit reports neither its start nor its iterations, whose chi-square is not the whole scope's.
        FitSequenceCallbacks pooled = *callbacks;
        pooled.on_start = [this](const FitPreamble& preamble) {
            if (std::exchange(started, true)) return;
            if (callbacks->on_start) callbacks->on_start(preamble);
        };
        FitSequenceCallbacks seeding = *callbacks;
        seeding.on_start = {};
        seeding.on_iteration = {};
        try {
            if (!accepted_result && !stage.cell_anchors.empty()) {
                Project baseline(*candidate);
                // Ask the native provider for its exact starting mask and WSS without taking a descent step.
                pre_seed = fit_once(baseline, {{}, [] { return true; }, {}, pooled.on_start}, mode).result;
                if (cancelled()) return "cancelled";
            }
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
                const auto seeded = fit_once(seed, seeding, "single");
                if (seeded.result.status == FitStatus::CANCELLED || cancelled()) return "cancelled";
                if (seeded.result.status == FitStatus::ERROR)
                    return "engine_refusal: the anchored cell fit failed";
                for (auto& entry : parameter_entries(*candidate))
                    if (contains(anchor.paths, entry.path) && contains(group, entry.path)) {
                        auto value = seeded.result.values.find(entry.path);
                        if (value == seeded.result.values.end()) value = seeded.result.values.find(edi_name_of(entry));
                        if (value == seeded.result.values.end() || !std::isfinite(value->second))
                            return "check_unavailable:cell_anchor:" + anchor.bank;
                        entry.parameter->value = value->second;
                    }
                outcome.cell_anchors.push_back(anchor);
            }
            fitted = fit_once(*candidate, pooled, mode);
            // The project's iteration limit bounds one fit. A stage fit that reaches it while still lowering the
            // objective goes on from where it stopped, as a person pressing Fit again would, a bounded number of
            // times; the stage's start stays the first pass's record.
            if (!pre_seed && fitted.result.status == FitStatus::MAX_ITER) pre_seed = fitted.result;
            for (int pass = 0; pass < kStageContinuations && fitted.result.status == FitStatus::MAX_ITER && !cancelled();
                 ++pass) {
                const double before = fitted.wss;
                const FitOutcome continued = fit_once(*candidate, pooled, mode);
                if (!(std::isfinite(continued.wss) && continued.wss < before)) break;
                fitted = continued;
            }
        } catch (const std::exception& error) {
            return std::string("engine_refusal: ") + error.what();
        }
        const auto& result = fitted.result;
        const auto& starting = pre_seed ? *pre_seed : result;
        if (!accepted_result) outcome.chi_square_before = starting.pre_fit.reduced_chi_square;
        outcome.chi_square_after = result.reduced_chi_square;
        outcome.stopping_rule = result.stopping_rule;
        outcome.residual_windows.clear();
        for (const auto index : fit_context(*candidate)) {
            const auto& bank = *candidate->experiments[index];
            if (!bank.data || bank.calculation_only) continue;
            outcome.residual_windows.push_back(pattern_misfit_json(capture_pattern(*candidate, index),
                std::string(bank.name.value()), 8, 3, "stage_fit"));
        }
        if (result.status == FitStatus::CANCELLED || cancelled()) return "cancelled";
        if (result.status == FitStatus::ERROR) return "engine_refusal";
        if (!result.converged && result.stopping_rule != "no_accepted_step")
            return "not_converged:" + result.stopping_rule;
        if (!std::isfinite(fitted.wss)) return "non_finite_objective";
        const double baseline_wss = accepted_result ? accepted_wss : starting.pre_fit.objective_value.value_or(
            std::numeric_limits<double>::quiet_NaN());
        if (!std::isfinite(baseline_wss)) return "check_unavailable:objective";
        if (!accepted_result && !std::isfinite(start_wss)) start_wss = baseline_wss;
        if (fitted.wss > baseline_wss + 1e-12 * std::max(1.0, baseline_wss)) return "objective_rose";
        // The release of a tie is a trial against the tied result, kept only when it lowers the objective as the one
        // fit must (ADR-0124): a freed parameter never raises it, so an unchanged objective keeps the simpler tie.
        if (stage.name == "asymmetry_release" && !(fitted.wss < baseline_wss - 1e-9 * std::max(1.0, baseline_wss)))
            return "not_lower";
        if (const auto check = physical_check(*accepted, *candidate); !check.empty())
            return check.starts_with("check_unavailable:") ? check : "check_failed:" + check;
        if (joint) {
            const auto& baseline = accepted_result ? accepted_result->banks : starting.pre_fit_banks;
            if (const auto check = component_check(bank_names, baseline, result.banks); !check.empty()) return check;
        }
        covariance = covariance_of(fitted, path_of, owner_of);
        if (!covariance.available) return "missing_covariance";
        // This fit's strongest pair, whatever retry it is: a correlation drop keeps the pair that caused it.
        outcome.pair_first.clear();
        outcome.pair_second.clear();
        outcome.pair_correlation = std::numeric_limits<double>::quiet_NaN();
        for (const auto& pair : covariance.pairs)
            if (!std::isfinite(outcome.pair_correlation) || std::abs(pair.correlation) > std::abs(outcome.pair_correlation)) {
                outcome.pair_first = pair.first;
                outcome.pair_second = pair.second;
                outcome.pair_correlation = pair.correlation;
            }
        return {};
    };
    prior_chi_square = [this] {
        return accepted_result ? accepted_result->reduced_chi_square : std::numeric_limits<double>::quiet_NaN();
    };
    strong_pair = [](const Covariance& covariance) {
        return std::any_of(covariance.pairs.begin(), covariance.pairs.end(),
                           [](const Pair& pair) { return std::abs(pair.correlation) > 0.99; });
    };

    step = [this](std::size_t index, FitSequenceStageOutcome& outcome) -> std::optional<FitSequenceReport> {
        const auto& stage = plan.stages[index];
        outcome.name = stage.name;
        outcome.scope = stage.scope;
        outcome.tried = stage.paths;
        stage_tried_initial = outcome.tried;
        stage_independents.clear();
        outcome.chi_square_before = prior_chi_square();
        if (!stage.skipped.empty()) {
            outcome.status = "skipped";
            outcome.reason = stage.skipped;
            record(outcome);
            return std::nullopt;
        }
        FitOutcome fitted;
        Covariance covariance;
        std::unique_ptr<Project> candidate;
        auto group = stage.paths;
        std::vector<std::string> ties;
        auto failure = attempt(stage, group, fitted, covariance, candidate, outcome, ties);
        if (failure == "cancelled") return restore("cancelled", failure);
        // The release of the FCJ tie is kept only when it passes the acceptance test; else the tied result stays with
        // its relation enabled. Without a tie to release there is nothing to fit.
        if (stage.name == "asymmetry_release" && !failure.empty()) {
            outcome.status = failure == "no_tie" ? "skipped" : "rejected";
            outcome.reason = failure;
            record(outcome);
            return std::nullopt;
        }
        // A stage that takes an ADP or an occupancy out of range (a poorly fixed Biso pushed below zero by the
        // coordinates, an anisotropic tensor that is no longer positive definite), or a peak width below zero, is
        // fitted once more with that parameter, the site's free tensor terms or the width's moved terms held at the
        // accepted value, as a correlation retry is; the reintroduction fit at the end frees them.
        // Each retry may meet another such parameter (a held width term, then a Biso); it is held too, so the
        // retries end once a fit passes or names nothing new to hold.
        const auto out_of_range = [&](const std::string& why) {
            const std::string tensor = "check_failed:adp_tensor:";
            if (!why.starts_with(tensor)) return out_of_range_parameters(why);
            const auto prefix = why.substr(tensor.size()) + ".";
            std::vector<std::string> held;
            for (const auto& path : group)
                if (path.starts_with(prefix)) held.push_back(path);
            for (const auto& path : accepted_free)
                if (path.starts_with(prefix) && !contains(held, path)) held.push_back(path);
            return held;
        };
        // A refit that still fails, or a fit the engine refuses, undoes the stage: the accepted state stays and the
        // later stages still run.
        std::vector<std::string> held_from_accepted;
        const auto undo = [&](const std::string& why) -> std::optional<FitSequenceReport> {
            accepted_free.insert(held_from_accepted.begin(), held_from_accepted.end());
            dropped_in.erase(report.stages.size());
            outcome.status = "undone";
            outcome.reason += (outcome.reason.empty() ? "" : "; ") + why;
            outcome.accepted.clear();
            record(outcome);
            return std::nullopt;
        };
        for (auto held = out_of_range(failure); !held.empty(); held = out_of_range(failure)) {
            // Free in this fit: the stage's group or a parameter an earlier stage freed.
            if (std::any_of(held.begin(), held.end(),
                            [&](const auto& path) { return !contains(group, path) && !accepted_free.contains(path); }))
                return fell_back("reduced_set_failed:" + failure, outcome);
            if (!outcome.undone) {
                outcome.undone = true;
                outcome.chi_square_trial = outcome.chi_square_after;
                outcome.first_stopping_rule = outcome.stopping_rule;
            }
            // The stage records why it held them, as a correlation retry records its pair.
            outcome.reason += (outcome.reason.empty() ? "physical_check:" : "; physical_check:") +
                              failure.substr(failure.find(':') + 1);
            outcome.retry_removed.insert(outcome.retry_removed.end(), held.begin(), held.end());
            const std::string check = failure.substr(std::string("check_failed:").size());
            for (const auto& path : held) hold_rule[path] = "physical_check:" + check.substr(0, check.find(':'));
            auto& dropped = dropped_in[report.stages.size()];
            dropped.insert(dropped.end(), held.begin(), held.end());
            std::erase_if(group, [&](const std::string& path) { return contains(held, path); });
            for (const auto& path : held)
                if (accepted_free.erase(path)) held_from_accepted.push_back(path);
            if (group.empty()) return fell_back("no_remaining_subset", outcome);
            failure = attempt(stage, group, fitted, covariance, candidate, outcome, ties);
            if (failure == "cancelled") return restore("cancelled", failure);
            if (!failure.empty() && out_of_range(failure).empty()) return undo("reduced_set_failed:" + failure);
        }
        // FCJ's S/L and D/L from 0, before the magnetic peaks are fitted, give no covariance or a worse fit: the
        // asymmetry stage is undone, with its reason recorded, and the later stages run, the magnetic one included.
        if (stage.name == "asymmetry" && (failure == "missing_covariance" || failure == "objective_rose" ||
                                          failure == "fcj_relation_refused")) {
            outcome.status = "rejected";
            outcome.reason = failure;
            record(outcome);
            return std::nullopt;
        }
        if (failure.starts_with("engine_refusal")) return undo(failure);
        if (!failure.empty()) return fell_back(failure, outcome);
        try {
            auto drops = fit_sequence_rules::correlation_drops(
                {accepted_population.begin(), accepted_population.end()}, group, covariance.pairs, options.fixed);
            if (!drops.empty()) {
                outcome.undone = true;
                outcome.chi_square_trial = outcome.chi_square_after;
                outcome.first_stopping_rule = outcome.stopping_rule;
                outcome.retry_removed.insert(outcome.retry_removed.end(), drops.begin(), drops.end());
                for (const auto& path : drops) hold_rule[path] = "correlated";
                auto& dropped = dropped_in[report.stages.size()];
                dropped.insert(dropped.end(), drops.begin(), drops.end());
                std::erase_if(group, [&](const std::string& path) { return contains(drops, path); });
                if (group.empty()) return fell_back("no_remaining_subset", outcome);
                // The pair that caused the drop stays the stage's pair; the retry's own is weaker by construction.
                const auto dropped_pair = std::tuple{outcome.pair_first, outcome.pair_second, outcome.pair_correlation};
                failure = attempt(stage, group, fitted, covariance, candidate, outcome, ties);
                std::tie(outcome.pair_first, outcome.pair_second, outcome.pair_correlation) = dropped_pair;
                if (failure == "cancelled") return restore("cancelled", failure);
                if (failure.empty()) {
                    outcome.retry_n_free = covariance.population.size();
                    for (const auto& pair : covariance.pairs)
                        outcome.retry_max_abs_correlation = std::max(
                            outcome.retry_max_abs_correlation.value_or(0.0), std::abs(pair.correlation));
                    if (strong_pair(covariance)) failure = "correlation_after_retry";
                }
                if (!failure.empty()) return fell_back("reduced_set_failed:" + failure, outcome);
            }
        } catch (const std::domain_error& error) {
            return fell_back(error.what(), outcome);
        }
        outcome.status = outcome.undone ? "reduced" : "accepted";
        std::erase_if(group, [&](const std::string& path) { return !covariance.population.contains(path); });
        outcome.accepted = group;
        report.relations_added.insert(report.relations_added.end(), ties.begin(), ties.end());
        adopt(std::move(candidate), std::move(fitted), std::move(covariance), group, stage.name);
        record(outcome);
        return std::nullopt;
    };
    final_attempt = [this](const std::string& name, const std::vector<std::string>& group) {
        FitSequenceStageOutcome outcome;
        outcome.name = name;
        outcome.tried = group;
        stage_tried_initial = outcome.tried;
        stage_independents.clear();
        outcome.chi_square_before = prior_chi_square();
        FitOutcome fitted;
        Covariance covariance;
        std::unique_ptr<Project> candidate;
        std::vector<std::string> ties;
        auto members = group;
        auto failure = attempt({name, {}, members, {}}, members, fitted, covariance, candidate, outcome, ties);
        // A reintroduced parameter that fails its check again (a tensor still not positive definite) is held once
        // more, and the rest are fitted without it.
        const auto held_again = [&](const std::string& why) {
            const std::string tensor = "check_failed:adp_tensor:";
            std::vector<std::string> held;
            if (why.starts_with(tensor)) {
                const auto prefix = why.substr(tensor.size()) + ".";
                for (const auto& path : members)
                    if (path.starts_with(prefix)) held.push_back(path);
            } else {
                for (const auto& path : out_of_range_parameters(why))
                    if (contains(members, path)) held.push_back(path);
            }
            return held;
        };
        // The check that held a member again stays in the reason, as a stage keeps a physical hold's, so the row
        // names why the trial was undone even when the retry succeeds.
        std::string held_for;
        if (name == "reintroduction")
            for (auto held = held_again(failure); !held.empty() && held.size() < members.size(); held = held_again(failure)) {
                if (!outcome.undone) {
                    outcome.undone = true;
                    outcome.chi_square_trial = outcome.chi_square_after;
                    outcome.first_stopping_rule = outcome.stopping_rule;
                }
                held_for += (held_for.empty() ? "physical_check:" : "; physical_check:") +
                            failure.substr(failure.find(':') + 1);
                outcome.retry_removed.insert(outcome.retry_removed.end(), held.begin(), held.end());
                std::erase_if(members, [&](const std::string& path) { return contains(held, path); });
                failure = attempt({name, {}, members, {}}, members, fitted, covariance, candidate, outcome, ties);
            }
        if (failure.empty() && strong_pair(covariance)) failure = "correlation_after_retry";
        if (failure.empty() && name == "plateau" && covariance.population != accepted_population)
            failure = "fitted_population_changed";
        outcome.reason = held_for.empty() || failure.empty() ? held_for + failure : held_for + "; " + failure;
        outcome.status = failure.empty() ? "accepted" : "rejected";
        if (failure.empty()) {
            auto released = members;
            std::erase_if(released, [&](const std::string& path) { return !covariance.population.contains(path); });
            outcome.accepted = released;
            adopt(std::move(candidate), std::move(fitted), std::move(covariance), released, name);
        }
        record(outcome);
        return outcome;
    };
    one_fit = [this]() -> bool {
        FitSequenceStageOutcome outcome;
        outcome.name = "one_fit";
        std::set<std::string> free;
        for (const auto& stage : plan.stages)
            if (stage.skipped.empty()) free.insert(stage.paths.begin(), stage.paths.end());
        outcome.tried.assign(free.begin(), free.end());
        stage_tried_initial = outcome.tried;
        stage_independents.clear();
        outcome.chi_square_before = prior_chi_square();  // where the stages ended
        std::string failure = free.empty() ? "nothing_to_fit" : cancelled() ? "cancelled" : "";
        auto candidate = std::make_unique<Project>(*origin);
        FitOutcome fitted;
        Covariance covariance;
        std::vector<std::string> ties;
        if (failure.empty()) {
            set_free(*candidate, free);
            // Atoms sharing a site share one displacement here too, as in the stages' own fit.
            const auto adp = std::find_if(plan.stages.begin(), plan.stages.end(),
                                          [](const auto& stage) { return stage.name == "adp" && stage.skipped.empty(); });
            if (adp != plan.stages.end() && !options.keep_distinct_adp) {
                try {
                    std::vector<std::string> tied;
                    ties = tie_mixed_sites(*candidate, options, adp->paths, &tied);
                    tried_independents(stage_tried_initial, tied, outcome);
                } catch (const std::exception&) {
                    failure = "mixed_site_relation_refused";
                }
            }
            const auto asymmetry = std::find_if(plan.stages.begin(), plan.stages.end(), [](const auto& stage) {
                return stage.name == "asymmetry" && stage.skipped.empty();
            });
            if (failure.empty() && asymmetry != plan.stages.end()) {
                try {
                    std::vector<std::string> tied;
                    const auto fcj = tie_fcj_apertures(*candidate, asymmetry->paths, &tied);
                    ties.insert(ties.end(), fcj.begin(), fcj.end());
                    tried_independents(stage_tried_initial, tied, outcome);
                } catch (const std::exception&) {
                    failure = "fcj_relation_refused";
                }
            }
            const auto scale = std::find_if(plan.stages.begin(), plan.stages.end(), [](const auto& stage) {
                return stage.name == "scale" && stage.skipped.empty();
            });
            if (failure.empty() && scale != plan.stages.end()) {
                try {
                    std::vector<std::string> tied;
                    const auto scales = tie_magnetic_scales(*candidate, options, scale->paths, &tied);
                    ties.insert(ties.end(), scales.begin(), scales.end());
                    tried_independents(stage_tried_initial, tied, outcome);
                } catch (const std::exception&) {
                    failure = "magnetic_scale_relation_refused";
                }
            }
        }
        if (failure.empty()) {
            // A comparison, not a stage: its iterations are not part of the sequence's trace.
            FitSequenceCallbacks quiet = *callbacks;
            quiet.on_start = {};
            quiet.on_iteration = {};
            try {
                fitted = fit_once(*candidate, quiet, mode);
            } catch (const std::exception& error) {
                failure = std::string("engine_refusal: ") + error.what();
            }
        }
        if (failure.empty()) {
            const auto& result = fitted.result;
            outcome.chi_square_after = result.reduced_chi_square;
            outcome.chi_square_trial = fitted.wss;  // the one fit's objective, against the stages' own
            outcome.stopping_rule = result.stopping_rule;
            if (result.status == FitStatus::CANCELLED || cancelled()) failure = "cancelled";
            else if (result.status == FitStatus::ERROR) failure = "engine_refusal";
            else if (!result.converged && result.stopping_rule != "no_accepted_step")
                failure = "not_converged:" + result.stopping_rule;
            else if (!std::isfinite(fitted.wss)) failure = "non_finite_objective";
            else if (const auto check = physical_check(*origin, *candidate); !check.empty())
                failure = check.starts_with("check_unavailable:") ? check : "check_failed:" + check;
            else if (covariance = covariance_of(fitted, path_of, owner_of); !covariance.available) failure = "missing_covariance";
            else if (any_accepted && !(fitted.wss < accepted_wss - 1e-9 * std::max(1.0, accepted_wss)))
                failure = "not_lower";
            // The plain fit's strongest pair is reported; the stages' correlation rule shaped their own path.
            for (const auto& pair : covariance.pairs)
                if (!std::isfinite(outcome.pair_correlation) || std::abs(pair.correlation) > std::abs(outcome.pair_correlation)) {
                    outcome.pair_first = pair.first;
                    outcome.pair_second = pair.second;
                    outcome.pair_correlation = pair.correlation;
                }
        }
        outcome.reason = failure;
        outcome.status = failure.empty() ? "accepted" : "rejected";
        if (failure.empty()) {
            auto released = outcome.tried;
            std::erase_if(released, [&](const std::string& path) { return !covariance.population.contains(path); });
            outcome.accepted = released;
            // The one fit replaces the stages' result: none of their releases or relations carry over.
            accepted_free.clear();
            released_in.clear();
            report.relations_added = ties;
            adopt(std::move(candidate), std::move(fitted), std::move(covariance), released, "one_fit");
        }
        report.one_fit = outcome;
        return failure.empty();
    };
    close = [this]() -> FitSequenceReport {
        if (!any_accepted) return restore("refused", "no_eligible_parameter");
        if (!dropped_in.empty()) {
            std::vector<std::string> again;
            for (const auto& [index, drops] : dropped_in) again.insert(again.end(), drops.begin(), drops.end());
            if (final_attempt("reintroduction", again).reason == "cancelled") return restore("cancelled", "cancelled");
        }
        const auto plateau = final_attempt("plateau", {});
        if (plateau.reason == "cancelled") return restore("cancelled", "cancelled");
        const bool reached = plateau.status == "accepted" &&
                             fit_sequence_rules::plateau(plateau.chi_square_before, plateau.chi_square_after);
        return finish("completed", reached ? "plateau" : "pass_limit");
    };
}

FitSequenceRun::FitSequenceRun(Project& project, const FitSequenceOptions& options)
    : state_(std::make_unique<State>(project, options)) {}
FitSequenceRun::~FitSequenceRun() = default;
FitSequenceRun::FitSequenceRun(FitSequenceRun&&) noexcept = default;
FitSequenceRun& FitSequenceRun::operator=(FitSequenceRun&&) noexcept = default;

const FitSequencePlan& FitSequenceRun::plan() const { return state_->plan; }
std::size_t FitSequenceRun::next_stage() const { return state_->next; }
bool FitSequenceRun::finished() const { return state_->finished; }
const FitSequenceReport& FitSequenceRun::report() const { return state_->report; }
const Project& FitSequenceRun::accepted() const { return *state_->accepted; }
const std::set<std::string>& FitSequenceRun::accepted_free() const { return state_->accepted_free; }

FitSequenceStageOutcome FitSequenceRun::run_stage(Project& project, std::size_t index,
                                                  const FitSequenceCallbacks& callbacks) {
    auto& state = *state_;
    if (state.finished) throw std::logic_error("The fit sequence has finished");
    if (index != state.next || index >= state.plan.stages.size())
        throw std::logic_error("Fit sequence stages run in order, one at a time");
    state.live = &project;
    state.callbacks = &callbacks;
    FitSequenceStageOutcome outcome;
    ++state.next;
    // A stopped stage has written the run's final report and, for a hand-back, the project.
    if (state.step(index, outcome)) state.finished = true;
    return outcome;
}

const FitSequenceReport& FitSequenceRun::finish(Project& project, const FitSequenceCallbacks& callbacks) {
    auto& state = *state_;
    while (!state.finished && state.next < state.plan.stages.size()) run_stage(project, state.next, callbacks);
    if (state.finished) return state.report;
    state.live = &project;
    state.callbacks = &callbacks;
    state.finished = true;
    state.close();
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

void adopt_fit_sequence(Project& live, Project& fitted, bool publish_patterns) {
    SequenceAdoption prepared(live, fitted);
    if (!publish_patterns) {
        prepared.exchange();
        return;
    }
    auto calculated = stage_computed(fitted, {});
    if (!calculated.refusal.empty())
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
}

namespace {

bool single_crystal(const FitSequenceReport& report) {
    return report.family == FitSequenceFamily::SingleCrystalCw || report.family == FitSequenceFamily::SingleCrystalTof;
}

std::pair<const char*, const char*> suggested_action(const FitSequenceReport& report) {
    const auto& reason = report.reason;
    if (reason.find("correlat") != std::string::npos || reason.find("covariance") != std::string::npos)
        return {"reduce_free_parameters", "Hold one of the coupled parameters or supply an independent anchor."};
    if (reason.starts_with("check_failed:") || reason.starts_with("check_unavailable:") ||
        reason.starts_with("mixed_site_"))
        return {"inspect_model", "Check the reported model property or dataset before trying another fit."};
    return {"inspect_inputs", "Check the measured data, fitting mode, and parameters listed in the report."};
}

}  // namespace

std::string fit_sequence_report_json(const FitSequenceReport& report) {
    json::Array banks, parameters, stages, terminal, relations;
    for (const auto& bank : report.banks) {
        json::Object item{{"name", bank.name}, {"n_points", static_cast<double>(bank.n_points)},
                          {"rwp", number_or_null(bank.rwp)}, {"chi_square", number_or_null(bank.chi_square)}};
        if (single_crystal(report)) {
            item.emplace_back("rf_squared", optional_number(bank.rp));
            item.emplace_back("wrf_squared", number_or_null(bank.rwp));
        } else {
            item.emplace_back("rp", optional_number(bank.rp));
            item.emplace_back("rexp", optional_number(bank.rexp));
        }
        banks.emplace_back(std::move(item));
    }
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
    json::Array moments;
    json::Value one_fit_row = nullptr;
    if (const auto& one = report.one_fit)
        one_fit_row = json::Object{{"tried", strings(one->tried)}, {"accepted", strings(one->accepted)},
                                   {"status", one->status}, {"reason", one->reason},
                                   {"chi_square_sequence", number_or_null(one->chi_square_before)},
                                   {"chi_square", number_or_null(one->chi_square_after)},
                                   {"weighted_sum_of_squares", number_or_null(one->chi_square_trial)},
                                   {"stopping_rule", one->stopping_rule},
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
        auto& rows = stage.name == "reintroduction" || stage.name == "plateau" ? terminal : stages;
        json::Object row{
            {"name", stage.name}, {"scope", stage.scope}, {"tried", strings(stage.tried)},
            {"accepted", strings(stage.accepted)}, {"status", stage.status},
            {"chi_square_before", number_or_null(stage.chi_square_before)},
            {"chi_square_after", number_or_null(stage.chi_square_after)},
            {"pair", stage.pair_first.empty() ? json::Value(nullptr)
                                              : json::Value(json::Object{{"first", stage.pair_first},
                                                                         {"second", stage.pair_second},
                                                                         {"r", number_or_null(stage.pair_correlation)}})},
            {"undone", stage.undone}, {"reason", stage.reason}, {"stopping_rule", stage.stopping_rule},
            {"first_stopping_rule", stage.first_stopping_rule}, {"chi_square_trial", number_or_null(stage.chi_square_trial)},
            {"retry_removed", strings(stage.retry_removed)}, {"residual_windows", std::move(windows)},
            {"cell_anchors", std::move(anchors)}};
        if (const auto retry_n_free = stage.retry_n_free; retry_n_free.has_value()) {
            row.emplace_back("retry_n_free", static_cast<double>(*retry_n_free));
            row.emplace_back("retry_max_abs_correlation", optional_number(stage.retry_max_abs_correlation));
        }
        rows.emplace_back(std::move(row));
    }
    const double dof = static_cast<double>(report.n_points) - static_cast<double>(report.n_free);
    json::Object result{
        {"schema", "edi.fit-sequence-report/1"},
        {"status", report.status},
        {"reason", report.reason},
        {"project_restored", report.project_restored},
        {"family", family_token(report.family)},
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
        {"stages", std::move(stages)},
        {"terminal_trials", std::move(terminal)},
        {"one_fit", std::move(one_fit_row)}};
    if (single_crystal(report)) {
        result.emplace_back("rf_squared", optional_number(report.rp));
        result.emplace_back("wrf_squared", optional_number(report.rwp));
    }
    if (report.status == "handed_back") {
        const auto [kind, message] = suggested_action(report);
        result.emplace_back("suggested_action", json::Object{{"kind", kind}, {"message", message}});
    }
    return json::write(result);
}

std::string fit_sequence_report_text(const FitSequenceReport& report) {
    std::ostringstream out;
    const auto number = [](double value) { return std::isfinite(value) ? std::to_string(value) : std::string("—"); };
    const auto percent = [](const std::optional<double>& value) {
        if (!value || !std::isfinite(*value)) return std::string("—");
        std::ostringstream text;
        text.setf(std::ios::fixed);
        text.precision(2);
        text << *value * 100.0 << " %";
        return text.str();
    };
    const auto list = [&](const std::vector<std::string>& values) {
        for (std::size_t i = 0; i < values.size(); ++i) out << (i == 0 ? "" : ", ") << values[i];
    };
    out << "Fit: " << report.status;
    if (!report.reason.empty()) out << " (" << report.reason << ")";
    out << "\n";
    if (!report.experiments.empty()) {
        out << "Datasets ";
        list(report.experiments);
        out << "\n";
    }
    out << "Reduced chi-square: ";
    if (std::isfinite(report.reduced_chi_square)) {
        std::ostringstream text;
        text.precision(4);
        text << report.reduced_chi_square;
        out << text.str();
    } else {
        out << "—";
    }
    const double dof = static_cast<double>(report.n_points) - static_cast<double>(report.n_free);
    out << "  N " << report.n_points << "  P " << report.n_free << "  N − P " << dof << "\n";
    out << "Weighted sum of squares " << number(report.weighted_sum_of_squares) << "\n";
    if (std::isfinite(report.reduced_chi_square_start)) {
        std::ostringstream text;
        text.precision(4);
        text << report.reduced_chi_square_start;
        out << "Reduced chi-square at the start " << text.str() << " (the starting weighted sum of squares over the same N − P)\n";
    }
    if (single_crystal(report)) out << "R(F²) " << percent(report.rp) << "  wR(F²) " << percent(report.rwp) << "\n";
    else out << "Rp " << percent(report.rp) << "  Rwp " << percent(report.rwp) << "  Rexp " << percent(report.rexp) << "\n";
    for (const auto& bank : report.banks) {
        out << "  " << bank.name << "  ";
        if (single_crystal(report))
            out << "R(F²) " << percent(bank.rp) << "  wR(F²) " << percent(bank.rwp);
        else
            out << "Rp " << percent(bank.rp) << "  Rwp " << percent(bank.rwp) << "  Rexp " << percent(bank.rexp);
        out << "  WSS " << number(bank.chi_square) << "  N " << bank.n_points << "\n";
    }
    if (report.status == "handed_back") out << suggested_action(report).second << "\n";
    if (!report.relations.empty()) {
        out << "\nRelations\n";
        for (const auto& rule : report.relations)
            out << rule.id << " | " << rule.expression << (rule.enabled ? "" : " (disabled)") << "\n";
    }
    out << "\nParameter | Start | Value | Unit | Stage\n";
    for (const auto& row : report.parameters) {
        std::string value;
        try {
            value = row.su ? value_su_text(row.value, *row.su, kReportSuRule) : number(row.value);
        } catch (const std::invalid_argument&) {
            value = number(row.value);
        }
        if (!row.su) value += " (—)";
        out << row.name << " | " << row.start << " | " << value << " | " << row.unit << " | " << row.stage << "\n";
    }
    if (!report.held.empty()) {
        out << "\nHeld by a rule | Rule\n";
        for (const auto& row : report.held) out << row.path << " | " << row.rule << " | " << number(row.value) << "\n";
    }
    if (!report.moments.empty()) {
        out << "\nMoment set by the magnetic modes | Value | Unit\n";
        for (const auto& row : report.moments) out << row.name << " | " << number(row.value) << " | " << row.unit << "\n";
    }
    // One row per stage, terminal trial and the closing one fit, so the text carries what the JSON carries.
    const auto row = [&](const FitSequenceStageOutcome& stage) {
        out << stage.name;
        if (!stage.scope.empty()) out << " (" << stage.scope << ")";
        out << " | " << stage.status << " | " << number(stage.chi_square_before) << " → "
            << number(stage.chi_square_after) << " | " << stage.reason;
        if (!stage.stopping_rule.empty()) out << " " << stage.stopping_rule;
        out << "\n";
        if (!stage.tried.empty()) {
            out << "  Tried "; list(stage.tried); out << "\n";
        }
        for (const auto& anchor : stage.cell_anchors) {
            out << (anchor.skipped.empty() ? "  Cell seeded on " : "  Cell seed skipped (" + anchor.skipped + ") on ")
                << anchor.bank << " for ";
            list(anchor.paths);
            out << "\n";
        }
        if (!stage.accepted.empty()) {
            out << "  Accepted "; list(stage.accepted); out << "\n";
        }
        if (!stage.pair_first.empty())
            out << "  Strongest pair " << stage.pair_first << " / " << stage.pair_second
                << " (" << number(stage.pair_correlation) << ")\n";
        if (stage.undone) {
            // The cause comes first and only from the retry record: the check the reason names, the strongest pair
            // when the retry removed one of its members. A reader took the trial's stopping rule for the cause.
            std::vector<std::string> causes;
            if (stage.reason.find("physical_check:") != std::string::npos) causes.push_back("the check its reason names");
            if (contains(stage.retry_removed, stage.pair_first) || contains(stage.retry_removed, stage.pair_second))
                causes.push_back("the strongest pair above");
            out << "  Undid trial " << number(stage.chi_square_trial);
            if (!causes.empty()) out << " for " << causes.front() << (causes.size() > 1 ? " and " + causes.back() : "");
            out << " (trial stopped by " << stage.first_stopping_rule << "), retry held ";
            list(stage.retry_removed);
            out << "\n";
        }
        for (const auto& window : stage.residual_windows) {
            const auto summary = json::parse(window);
            const auto& background = summary.get("background");
            const auto& peaks = summary.get("worst_peaks");
            out << "  " << summary.at("dataset_id").string("dataset") << " residual RMS "
                << number(summary.get("weighted_rms").number("residual RMS"));
            if (!background.is_null()) out << "  quiet RMS " << number(background.get("weighted_rms").number("quiet RMS"));
            out << "\n";
            if (!peaks.is_null())
                for (const auto& peak : peaks.array("worst peaks"))
                    out << "    peak shift " << number(peak.get("centroid_shift").number("shift"))
                        << "  width " << number(peak.get("width_ratio").number("width"))
                        << "  intensity " << number(peak.get("intensity_ratio").number("intensity")) << "\n";
        }
    };
    out << "\nStage | Status | Chi-square before → after | Note\n";
    for (const auto& stage : report.stages) row(stage);
    if (report.one_fit) row(*report.one_fit);
    return out.str();
}

}  // namespace edi
