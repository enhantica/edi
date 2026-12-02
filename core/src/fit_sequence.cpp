// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_sequence.hpp"

#include <algorithm>
#include <cmath>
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
#include "edi/fittability.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/su_text.hpp"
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
        {"asym_beba_a0", 0}, {"asym_beba_b0", 1}, {"asym_beba_a1", 2}, {"asym_beba_b1", 3},
        {"adp_11", 0}, {"adp_22", 0}, {"adp_33", 0}, {"adp_12", 1}, {"adp_13", 1}, {"adp_23", 1},
        {"coefficient_11", 0}, {"coefficient_22", 0}, {"coefficient_33", 0},
        {"coefficient_12", 1}, {"coefficient_13", 1}, {"coefficient_23", 1}};
    if (const auto found = named.find(name); found != named.end()) return found->second;
    // A trailing index (sigma_0, gamma_1, eta_0, fcj_1, alpha_0) is the order.
    if (!name.empty() && std::isdigit(static_cast<unsigned char>(name.back()))) return name.back() - '0';
    return 0;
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
    // The magnetic stage comes last, after the nuclear structure: moment components, and form-factor coefficients
    // only where the project frees them (ADR-0118).
    if (category == "atom_site_moment" || category == "magnetic_form_factor") return "magnetic";
    if (single) return category == "extinction" ? "extinction" : std::string();
    if (category == "cell") return "scale";
    if (category == "background") return "background";
    if (item == "instrument.calib_twotheta_offset" || item == "instrument.calib_d_to_tof_offset") return "scale";
    if (category == "instrument" && name.starts_with("calib_d_to_tof_")) return "calibration";
    if (category == "peak") {
        if (name.starts_with("asym_") && name != "asym_beba_limit") return "asymmetry";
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
            return {"scale", "background", "calibration", "profile", "asymmetry", "adp", "coordinates", "magnetic"};
        case FitSequenceFamily::PowderJoint:
            return {"scale", "background", "calibration", "profile", "asymmetry", "wavelength_ratio", "absorption",
                    "adp", "coordinates", "magnetic"};
        case FitSequenceFamily::PowderCw:
            if (xray) return {"scale", "background", "profile", "asymmetry", "wavelength_ratio", "absorption", "adp",
                              "coordinates", "magnetic"};
            return {"scale", "background", "profile", "asymmetry", "adp", "coordinates", "magnetic"};
    }
    return {};
}

// Stages whose parameters belong to one experiment each; a joint fit runs them per experiment, in project order.
bool data_local(const std::string& stage) {
    return stage == "background" || stage == "calibration" || stage == "profile" || stage == "asymmetry" ||
           stage == "wavelength_ratio" || stage == "absorption";
}

// Groups released only on a user's anchor (ADR-0118: an unanchored release is not identifiable).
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
    if (project.sequential_fit.declared() || (fit_kind(project) != "single" && fit_kind(project) != "joint"))
        throw std::invalid_argument("unsupported_fit_kind: the standard sequence fits a single or joint project");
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
    for (const auto& anchor : options.anchors)
        if (anchor != "calibration" && anchor != "wavelength_ratio" && anchor != "absorption")
            throw std::invalid_argument("invalid_given: unknown anchor " + anchor);
    return options;
}

namespace {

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
    const bool declared = std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) {
        return fittable(entry.walk) && entry.walk.parameter->free && in_scope(project, entry.walk, experiments) &&
               !generated_backgrounds.contains(entry.walk.path);
    });
    const auto requested = [&](const ParameterEntry& walk) {
        if (!fittable(walk) || contains(options.fixed, walk.path)) return false;
        if ((walk.category == "atom_site_moment" || walk.category == "magnetic_form_factor") &&
            !walk.parameter->free) return false;
        if (!options.subset.empty()) return contains(options.subset, walk.path);
        return !declared || walk.parameter->free || generated_backgrounds.contains(walk.path);
    };
    const auto tof = [](const BraggPdExperiment& experiment) {
        return experiment.experiment_type.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    };
    const auto xray_bank = [](const BraggPdExperiment& experiment) {
        return experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    };
    const auto anchored_axis = [&](const BraggPdExperiment& bank, bool hold_calibration) {
        if (!tof(bank)) return bank.instrument.setup_wavelength && bank.instrument.setup_wavelength->value.get() > 0;
        const auto coefficient = [&](const Entry& entry) {
            return entry.walk.block_name == bank.name.value() && entry.walk.category == "instrument" &&
                   entry.walk.name.starts_with("calib_d_to_tof_");
        };
        return std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) {
                   return coefficient(entry) && entry.walk.name == "calib_d_to_tof_linear" &&
                          entry.walk.parameter->value.get() > 0;
               }) &&
               (hold_calibration || std::none_of(entries.begin(), entries.end(), [&](const Entry& entry) {
                   return coefficient(entry) && requested(entry.walk);
               }));
    };
    const auto calibration_anchor = [&](const BraggPdExperiment& bank) {
        for (const auto& link : bank.linked_structures) {
            const std::string structure(link->structure_id.value());
            const bool fixed_cell = std::none_of(entries.begin(), entries.end(), [&](const Entry& entry) {
                return entry.walk.block_name == structure && entry.walk.category == "cell" && requested(entry.walk);
            });
            if (fixed_cell) return true;
            for (const auto* other : experiments)
                if (other != &bank && links(project, *other, structure) && anchored_axis(*other, false)) return true;
        }
        return false;
    };
    const bool any_tof = std::any_of(experiments.begin(), experiments.end(), [&](const auto* exp) { return tof(*exp); });
    const bool magnetic = std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) {
        return entry.walk.category == "atom_site_moment" && in_scope(project, entry.walk, experiments);
    });
    const auto add_stage = [&](FitSequenceStage stage) {
        if (stage.paths.empty() && stage.skipped.empty()) stage.skipped = "no_eligible_parameter";
        plan.stages.push_back(std::move(stage));
    };
    for (const auto& stage : stage_order(plan.family, xray)) {
        if (stage == "calibration" && !any_tof) continue;
        if (stage == "magnetic" && !magnetic) continue;
        std::vector<const BraggPdExperiment*> scopes{nullptr};
        if (data_local(stage)) scopes = experiments;
        for (const auto* bank : scopes) {
            if (bank && stage == "calibration" && !tof(*bank)) continue;
            const std::string scope = bank && joint ? std::string(bank->name.value()) : std::string();
            FitSequenceStage planned{stage, scope, {}, {}};
            for (const auto& entry : entries) {
                const auto& walk = entry.walk;
                const bool bank_xray = bank ? xray_bank(*bank) : xray;
                if (stage_of(plan.family, bank_xray, walk) != stage || !in_scope(project, walk, experiments) ||
                    !requested(walk) || (bank && walk.block_name != bank->name.value()) ||
                    (joint && stage == "scale" && walk.category == "cell"))
                    continue;
                planned.paths.push_back(walk.path);
            }
            if (needs_anchor(stage) && !planned.paths.empty() && !contains(options.anchors, stage) &&
                !(stage == "calibration" && bank && calibration_anchor(*bank))) {
                planned.paths.clear();
                planned.skipped = "no_anchor";
            }
            if (stage == "calibration" && !planned.paths.empty()) {
                std::map<int, std::vector<std::string>> ordered;
                for (const auto& path : planned.paths) ordered[fit_sequence_rules::term_order(path)].push_back(path);
                for (auto& term : ordered) add_stage({stage, scope, std::move(term.second), {}});
            } else {
                add_stage(std::move(planned));
            }
        }
        if (joint && stage == "scale") {
            for (const auto& structure : project.structures) {
                std::vector<std::string> cell;
                for (const auto& entry : entries)
                    if (entry.walk.category == "cell" && entry.walk.block_name == structure->name.value() &&
                        in_scope(project, entry.walk, experiments) && requested(entry.walk) &&
                        stage_of(plan.family, xray, entry.walk) == "scale")
                        cell.push_back(entry.walk.path);
                if (cell.empty()) continue;
                const auto anchor = std::find_if(experiments.begin(), experiments.end(), [&](const auto* bank) {
                    return links(project, *bank, structure->name.value()) && anchored_axis(*bank, true);
                });
                if (anchor == experiments.end()) add_stage({"cell", {}, {}, "no_anchor"});
                else add_stage({"cell", std::string((*anchor)->name.value()), std::move(cell), {}});
            }
        }
    }
    return plan;
}

}  // namespace

FitSequencePlan plan_fit_sequence(Project& project, const FitSequenceOptions& options) {
    Project selected(project);
    select_scope(selected, options);
    return plan_selected(selected, options, {});
}

namespace {

struct FitOutcome {
    FitResultBase result;
    double wss = std::numeric_limits<double>::quiet_NaN();
    std::size_t free_count = 0;
};

FitOutcome fit_once(Project& candidate, const FitSequenceCallbacks& callbacks, bool joint) {
    FitOutcome outcome;
    // The project's own fitting mode picks the entry: a single-crystal project with several datasets fits jointly too.
    candidate.fitting_mode = joint ? "joint" : "single";
    outcome.result = joint
                         ? candidate.fit_joint(callbacks.on_iteration, {}, callbacks.should_cancel)
                         : candidate.fit(callbacks.on_iteration, {}, callbacks.should_cancel);
    const auto& result = outcome.result;
    outcome.free_count = result.n_free ? result.n_free : result.values.size();
    const auto n = static_cast<double>(result.n_points_fitted);
    const auto dof = n - static_cast<double>(outcome.free_count);
    if (dof > 0.0) outcome.wss = result.reduced_chi_square * dof;
    return outcome;
}

void set_free(Project& project, const std::set<std::string>& free) {
    const auto experiments = fitted_experiments(project);
    for (auto& entry : parameter_entries(project))
        if (entry.parameter && in_scope(project, entry, experiments)) entry.parameter->free = free.contains(entry.path);
}

std::map<std::string, double> values_of(Project& project) {
    std::map<std::string, double> out;
    for (auto& entry : parameter_entries(project))
        if (entry.parameter) out[entry.path] = entry.parameter->value;
    return out;
}

// The physical checks on every value the candidate changed (ADR-0118). Empty when all hold, else the failed check.
std::string physical_check(Project& accepted, Project& candidate) {
    const auto before = values_of(accepted);
    std::map<std::string, double> changed;
    std::map<std::string, std::map<std::string, double>> tensors;  // site path prefix -> component -> value
    for (auto& entry : parameter_entries(candidate)) {
        if (!entry.parameter) continue;
        const double value = entry.parameter->value;
        if (!std::isfinite(value)) return "non_finite:" + entry.path;
        const auto old = before.find(entry.path);
        const bool moved = old == before.end() || old->second != value;
        if (entry.category == "atom_site_aniso") {
            const auto prefix = entry.path.substr(0, entry.path.find_last_of('.'));
            tensors[prefix][entry.name] = value;
            if (moved) tensors[prefix]["changed"] = 1.0;
        }
        if (!moved) continue;
        const auto& name = entry.name;
        if ((entry.category == "linked_structure" && name == "scale") && !(value > 0.0)) return "scale:" + entry.path;
        if (entry.category == "atom_site" && name == "adp_iso" && value < 0.0) return "adp_iso:" + entry.path;
        if (entry.category == "atom_site" && name == "occupancy" && (value < 0.0 || value > 1.0))
            return "occupancy:" + entry.path;
        if (entry.category == "cell" && name.starts_with("length_") && !(value > 0.0)) return "cell:" + entry.path;
        if (entry.category == "extinction" && value < 0.0 && name.find('_') == std::string::npos)
            return "extinction:" + entry.path;
    }
    for (const auto& [prefix, t] : tensors) {
        if (!t.count("changed")) continue;
        const auto get = [&](const char* key) { const auto it = t.find(key); return it == t.end() ? 0.0 : it->second; };
        if (!fit_sequence_rules::positive_definite(get("adp_11"), get("adp_22"), get("adp_33"), get("adp_12"),
                                                   get("adp_13"), get("adp_23")))
            return "adp_tensor:" + prefix;
    }
    // Peak widths over each pattern's measured range, from the family's closed form.
    for (const auto& experiment : candidate.experiments) {
        if (!experiment->data) continue;
        std::map<std::string, double> peak;
        for (auto& entry : parameter_entries(candidate))
            if (entry.parameter && entry.category == "peak" &&
                (entry.block_name == experiment->name.value() || candidate.experiments.size() == 1))
                peak[entry.name] = entry.parameter->value;
        const auto& axis = experiment->data->axis();
        if (axis.empty()) continue;
        const bool tof = experiment->experiment_type.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
        const bool caglioti = peak.count("broad_gauss_u") && peak.count("broad_gauss_v") && peak.count("broad_gauss_w");
        const bool sigma = peak.count("broad_gauss_sigma_0");
        const auto term = [&](const char* key) { const auto it = peak.find(key); return it == peak.end() ? 0.0 : it->second; };
        double offset = 0.0, linear = 0.0;
        if (tof)
            for (auto& entry : parameter_entries(candidate))
                if (entry.parameter && entry.category == "instrument" &&
                    (entry.block_name == experiment->name.value() || candidate.experiments.size() == 1)) {
                    if (entry.name == "calib_d_to_tof_offset") offset = entry.parameter->value;
                    if (entry.name == "calib_d_to_tof_linear") linear = entry.parameter->value;
                }
        // The width at each measured point from the physics reference's closed forms: the Gaussian variance may not be
        // negative, and the peak's combined (Thompson-Cox-Hastings) width must stay positive. A Lorentzian term below
        // zero is allowed while the combined width holds.
        for (const double x : axis) {
            double gauss2 = 0.0, lorentz = 0.0;
            if (!tof && caglioti) {
                const double theta = x * std::numbers::pi / 360.0;
                const double t = std::tan(theta);
                gauss2 = term("broad_gauss_u") * t * t + term("broad_gauss_v") * t + term("broad_gauss_w");
                lorentz = term("broad_lorentz_x") * t + term("broad_lorentz_y") / std::cos(theta);
            } else if (tof && sigma) {
                if (!(linear > 0.0)) break;
                const double d = (x - offset) / linear;
                gauss2 = term("broad_gauss_sigma_0") + (term("broad_gauss_sigma_1") + term("broad_gauss_strain")) * d * d +
                         (term("broad_gauss_sigma_2") + term("broad_gauss_size")) * d * d * d * d;
                lorentz = term("broad_lorentz_gamma_0") + (term("broad_lorentz_gamma_1") + term("broad_lorentz_strain")) * d +
                          (term("broad_lorentz_gamma_2") + term("broad_lorentz_size")) * d * d;
            } else {
                break;
            }
            if (gauss2 < 0.0) return "width:" + experiment->name.value();
            const double hg = std::sqrt((tof ? 8.0 * std::numbers::ln2 : 1.0) * gauss2), hl = lorentz;
            const double h5 = std::pow(hg, 5) + 2.69269 * std::pow(hg, 4) * hl + 2.42843 * std::pow(hg, 3) * hl * hl +
                              4.47163 * hg * hg * std::pow(hl, 3) + 0.07842 * hg * std::pow(hl, 4) + std::pow(hl, 5);
            if (!(h5 > 0.0)) return "width:" + experiment->name.value();
        }
    }
    return {};
}

// ADR-0118 limits how much a joint stage may raise an individual dataset's weighted sum of squares.
constexpr double kBankAllowance = 0.02;

std::string component_check(const FitResultBase& accepted, const FitResultBase& candidate) {
    std::map<std::string, double> before;
    for (const auto& bank : accepted.banks) before[bank.name] = bank.chi_square;
    for (const auto& bank : candidate.banks) {
        const auto old = before.find(bank.name);
        if (old == before.end()) continue;
        if (bank.chi_square > old->second * (1.0 + kBankAllowance)) return "component_degraded:" + bank.name;
    }
    return {};
}

std::vector<Pair> pairs_of(const FitResultBase& result, const std::map<std::string, std::string>& path_of) {
    std::vector<Pair> pairs;
    for (const auto& row : result.correlations) {
        const auto a = path_of.find(std::string(std::string_view(row.parameter_unique_name_i)));
        const auto b = path_of.find(std::string(std::string_view(row.parameter_unique_name_j)));
        if (a == path_of.end() || b == path_of.end()) continue;
        pairs.push_back({a->second, b->second, row.correlation});
    }
    return pairs;
}

// A mixed site: atoms of one structure on the same coordinates with isotropic displacements; ties the later atom's
// Biso to the first's through an alias pair and a constraint, unless a constraint already sets one of them.
std::vector<std::string> tie_mixed_sites(Project& project) {
    std::vector<std::string> added;
    for (auto& structure : project.structures) {
        const auto& sites = structure->atom_sites;
        for (std::size_t i = 0; i < sites.size(); ++i)
            for (std::size_t j = i + 1; j < sites.size(); ++j) {
                const auto& a = *sites[i];
                const auto& b = *sites[j];
                const auto same = [](double x, double y) { return std::fabs(x - y) < 1e-6; };
                if (!same(a.fract_x.value, b.fract_x.value) || !same(a.fract_y.value, b.fract_y.value) ||
                    !same(a.fract_z.value, b.fract_z.value))
                    continue;
                if (a.adp_iso.dependence != Dependence::Independent || b.adp_iso.dependence != Dependence::Independent)
                    continue;  // a relation already sets one of them
                const std::string s(structure->name.value());
                const std::string first(a.id.value()), second(b.id.value());
                const auto alias = [&](const std::string& atom) {
                    std::string id = "biso_";
                    id += s;
                    id += '_';
                    id += atom;
                    return id;
                };
                for (const auto& atom : {first, second}) {
                    const bool exists = std::any_of(project.aliases.begin(), project.aliases.end(), [&](const auto& row) {
                        return row->id.value() == alias(atom);
                    });
                    if (exists) continue;
                    ParameterAlias row;
                    row.id = alias(atom);
                    std::string unique_name = s;
                    unique_name += ".atom_site.";
                    unique_name += atom;
                    unique_name += ".adp_iso";
                    row.parameter_unique_name = unique_name;
                    project.aliases.push_back(row);
                }
                ParameterConstraint constraint;
                constraint.id = alias(second);
                std::string expression = alias(second);
                expression += " = ";
                expression += alias(first);
                constraint.expression = expression;
                project.constraints.push_back(constraint);
                added.push_back(expression);
            }
    }
    if (!added.empty()) refresh_relations(project);
    return added;
}

// Writes the accepted state onto the caller's project in place, keeping its identity-bearing rows: the relations, then
// every parameter's value, s.u. and fit start, the free flags and the fit record.
// The background a sequence estimated goes with its values: the points or terms the project did not have.
void publish_backgrounds(Project& to, const Project& from) {
    for (std::size_t i = 0; i < to.experiments.size() && i < from.experiments.size(); ++i) {
        auto& target = *to.experiments[i];
        const auto& source = *from.experiments[i];
        if (target.background.size() != source.background.size()) target.background = source.background;
        if (target.background_terms.size() != source.background_terms.size())
            target.background_terms = source.background_terms;
    }
}

// Before the first fit, a powder experiment whose project holds no background of its own (a line-segment background
// with fewer than two points, or no polynomial terms) gets the engine's estimate, freed for the background stage and
// held until then (ADR-0118). A background the project holds is the user's and stays as it is.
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

void publish(Project& to, Project& from, const std::set<std::string>& free) {
    publish_backgrounds(to, from);
    to.aliases = from.aliases;
    to.constraints = from.constraints;
    refresh_relations(to);
    if (!copy_parameter_states(to, from)) throw std::logic_error("The accepted fit does not map onto the project");
    for (auto& entry : parameter_entries(to))
        if (entry.parameter) entry.parameter->free = free.contains(entry.path);
    to.fit_result = from.fit_result;
}

}  // namespace

FitSequenceReport run_fit_sequence(Project& project, const FitSequenceOptions& options,
                                   const FitSequenceCallbacks& callbacks) {
    FitSequenceReport report;
    // Every fit runs on a copy; the project is written once, at the end, so restoring it is not writing it.
    const auto restore = [&](const std::string& status, const std::string& reason) {
        report.status = status;
        report.reason = reason;
        report.project_restored = true;
        return report;
    };
    auto accepted = std::make_unique<Project>(project);
    FitSequencePlan plan;
    try {
        select_scope(*accepted, options);
        const auto generated = estimate_missing_backgrounds(*accepted);
        plan = plan_selected(*accepted, options, generated);
    } catch (const std::invalid_argument& error) {
        return restore("refused", error.what());
    }
    report.family = plan.family;
    const bool joint = fitted_experiments(*accepted).size() > 1;
    const auto starts = values_of(*accepted);  // the report's Start column: the values before the sequence
    std::set<std::string> accepted_free;
    std::optional<FitResultBase> accepted_result;
    double accepted_wss = std::numeric_limits<double>::infinity();
    std::map<std::string, std::string> released_in;
    bool any_accepted = false;
    std::map<std::size_t, std::vector<std::string>> dropped_in;  // stage index -> members undone for a correlation

    const auto finish = [&](const std::string& status, const std::string& reason) {
        if (!any_accepted && status != "completed") return restore(status, reason);
        try {
            adopt_fit_sequence(project, *accepted);
        } catch (const std::exception& error) {
            return restore("refused", std::string("internal_error: ") + error.what());
        }
        report.result = accepted_result;
        report.status = status;
        report.reason = reason;
        if (accepted_result) {
            const auto& r = *accepted_result;
            report.n_points = r.n_points_fitted;
            report.n_free = r.n_free ? r.n_free : r.values.size();
            report.reduced_chi_square = r.reduced_chi_square;
            report.rwp = r.rwp;
            report.banks = r.banks;
            report.rp = project.fit_result.prof_r_factor;
            report.rexp = project.fit_result.prof_wr_expected;
        }
        // The label the machine report gives a parameter: a structure's cell and site values by themselves, an
        // experiment's by its name only when the project has several (the structure's name likewise).
        const auto structures = project.structures.size(), experiments = project.experiments.size();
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
        refresh_fittability(project);
        for (auto& entry : parameter_entries(project)) {
            if (!entry.parameter || !accepted_free.count(entry.path) || !fittable(entry)) continue;
            // The engine's own record of the directions it varied, when it gives one.
            if (accepted_result && !accepted_result->values.empty() && !accepted_result->values.count(entry.path) &&
                !accepted_result->values.count(edi_name_of(entry)))
                continue;
            FitSequenceParameter row{entry.path,
                                     edi_name_of(entry),
                                     label_of(edi_name_of(entry)),
                                     unit_of(*entry.parameter),
                                     released_in[entry.path],
                                     0.0,
                                     entry.parameter->value,
                                     std::nullopt,
                                     {}};
            if (const auto start = starts.find(entry.path); start != starts.end()) row.start = start->second;
            const std::optional<double>& su = entry.parameter->uncertainty;
            if (su && std::isfinite(*su) && *su > 0.0) row.su = su;
            else row.su_reason = "not_estimated";
            report.parameters.push_back(std::move(row));
        }
        return report;
    };

    std::map<std::string, std::string> path_of;
    for (auto& entry : parameter_entries(*accepted)) path_of[edi_name_of(entry)] = entry.path;

    for (const auto& stage : plan.stages) {
        FitSequenceStageOutcome outcome;
        outcome.name = stage.name;
        outcome.scope = stage.scope;
        outcome.tried = stage.paths;
        outcome.status = "skipped";
        if (!stage.skipped.empty()) {
            outcome.reason = stage.skipped;
            report.stages.push_back(outcome);
            if (callbacks.on_stage) callbacks.on_stage(outcome);
            continue;
        }
        if (stage.name == "adp" && !options.keep_distinct_adp) {
            try {
                const auto ties = tie_mixed_sites(*accepted);
                report.relations_added.insert(report.relations_added.end(), ties.begin(), ties.end());
            } catch (const std::exception&) {
                return finish("handed_back", "mixed_site_relation_refused");
            }
        }
        outcome.chi_square_before = accepted_result ? accepted_result->reduced_chi_square
                                                    : std::numeric_limits<double>::quiet_NaN();
        const auto attempt = [&](const std::vector<std::string>& group, FitOutcome& fitted,
                                 std::unique_ptr<Project>& candidate, std::string& failure) {
            auto free = accepted_free;
            free.insert(group.begin(), group.end());
            candidate = std::make_unique<Project>(*accepted);
            set_free(*candidate, free);
            try {
                if (stage.name == "cell") {
                    Project seed(*candidate);
                    FitSequenceOptions anchor;
                    anchor.experiments = {stage.scope};
                    select_scope(seed, anchor);
                    // Fit this cell with the anchor's own scales/offsets before admitting the full joint trial.
                    const auto anchor_scope = fitted_experiments(seed);
                    for (auto& entry : parameter_entries(seed))
                        if (entry.parameter && !in_scope(seed, entry, anchor_scope)) entry.parameter->free = false;
                    const auto seeded = fit_once(seed, callbacks, false);
                    if (seeded.result.status == FitStatus::CANCELLED) { failure = "cancelled"; return false; }
                    if (seeded.result.status == FitStatus::ERROR)
                        throw std::runtime_error("the anchored cell fit failed");
                    for (auto& entry : parameter_entries(*candidate))
                        if (contains(group, entry.path)) {
                            const auto value = seeded.result.values.find(entry.path);
                            if (value != seeded.result.values.end()) entry.parameter->value = value->second;
                        }
                }
                fitted = fit_once(*candidate, callbacks, joint);
            } catch (const std::exception& error) {
                failure = std::string("engine_refusal: ") + error.what();
                return false;
            }
            if (callbacks.should_cancel && callbacks.should_cancel()) { failure = "cancelled"; return false; }
            const auto& r = fitted.result;
            // A fit that finds no step that lowers the objective leaves the values where they were: the group stays free
            // for the stages after it.
            if (!r.converged && r.stopping_rule != "no_accepted_step") { failure = "not_converged:" + r.stopping_rule; return false; }
            if (!std::isfinite(fitted.wss)) { failure = "non_finite_objective"; return false; }
            if (fitted.wss > accepted_wss + 1e-12 * std::max(1.0, accepted_wss) && std::isfinite(accepted_wss)) {
                failure = "objective_rose";
                return false;
            }
            if (const auto check = physical_check(*accepted, *candidate); !check.empty()) {
                failure = "check_failed:" + check;
                return false;
            }
            if (accepted_result && joint)
                if (const auto check = component_check(*accepted_result, r); !check.empty()) {
                    failure = "check_failed:" + check;
                    return false;
                }
            return true;
        };
        std::unique_ptr<Project> candidate;
        FitOutcome fitted;
        std::string failure;
        std::vector<std::string> group = stage.paths;
        bool ok = attempt(group, fitted, candidate, failure);
        if (failure == "cancelled") return restore("cancelled", "cancelled");
        if (ok) {
            const auto free_count = accepted_free.size() + group.size();
            if (fitted.result.correlations.empty() && free_count > 1) {
                outcome.status = "handed_back";
                outcome.reason = "missing_covariance";
                report.stages.push_back(outcome);
                return finish("handed_back", outcome.reason);
            }
            const auto pairs = pairs_of(fitted.result, path_of);
            for (const auto& pair : pairs)
                if (!(std::fabs(pair.correlation) <= std::fabs(outcome.pair_correlation))) {
                    outcome.pair_first = pair.first;
                    outcome.pair_second = pair.second;
                    outcome.pair_correlation = pair.correlation;
                }
            std::vector<std::string> drops;
            try {
                drops = fit_sequence_rules::correlation_drops(
                    std::vector<std::string>(accepted_free.begin(), accepted_free.end()), group, pairs, options.fixed);
            } catch (const std::domain_error& error) {
                outcome.status = "handed_back";
                outcome.reason = error.what();
                report.stages.push_back(outcome);
                return finish("handed_back", outcome.reason);
            }
            if (!drops.empty()) {
                outcome.undone = true;
                dropped_in[report.stages.size()] = drops;
                std::erase_if(group, [&](const std::string& path) { return contains(drops, path); });
                if (group.empty()) {
                    outcome.status = "handed_back";
                    outcome.reason = "no_remaining_subset";
                    report.stages.push_back(outcome);
                    return finish("handed_back", outcome.reason);
                }
                ok = attempt(group, fitted, candidate, failure);
                if (failure == "cancelled") return restore("cancelled", "cancelled");
                if (ok) {
                    try {
                        if (!fit_sequence_rules::correlation_drops(
                                 std::vector<std::string>(accepted_free.begin(), accepted_free.end()), group,
                                 pairs_of(fitted.result, path_of), options.fixed)
                                 .empty()) {
                            ok = false;
                            failure = "correlation_after_retry";
                        }
                    } catch (const std::domain_error& error) {
                        ok = false;
                        failure = error.what();
                    }
                }
                if (!ok) {
                    outcome.status = "handed_back";
                    outcome.reason = "reduced_set_failed:" + failure;
                    report.stages.push_back(outcome);
                    return finish("handed_back", outcome.reason);
                }
                outcome.status = "reduced";
            }
        }
        if (!ok) {
            outcome.status = "handed_back";
            outcome.reason = failure;
            report.stages.push_back(outcome);
            if (failure.starts_with("engine_refusal") && !any_accepted) return restore("refused", failure);
            return finish("handed_back", failure);
        }
        if (outcome.status == "skipped") outcome.status = "accepted";
        accepted = std::move(candidate);
        for (const auto& path : group) {
            accepted_free.insert(path);
            released_in.emplace(path, stage.name);
        }
        accepted_result = fitted.result;
        accepted_wss = fitted.wss;
        any_accepted = true;
        outcome.accepted = group;
        outcome.chi_square_after = fitted.result.reduced_chi_square;
        outcome.stopping_rule = fitted.result.stopping_rule;
        report.stages.push_back(outcome);
        if (callbacks.on_stage) callbacks.on_stage(outcome);
    }
    if (!any_accepted) return restore("refused", "no_eligible_parameter");
    // Members undone for a correlation get one fit with the whole model: an early correlation often comes from a model
    // still far from the data. They stay only when the stage rules pass for them now (ADR-0118).
    if (!dropped_in.empty()) {
        std::vector<std::string> again;
        for (const auto& [index, drops] : dropped_in) again.insert(again.end(), drops.begin(), drops.end());
        auto free = accepted_free;
        free.insert(again.begin(), again.end());
        auto candidate = std::make_unique<Project>(*accepted);
        set_free(*candidate, free);
        try {
            const auto fitted = fit_once(*candidate, callbacks, joint);
            if (callbacks.should_cancel && callbacks.should_cancel()) return restore("cancelled", "cancelled");
            bool ok = fitted.result.converged && std::isfinite(fitted.wss) &&
                      fitted.wss <= accepted_wss + 1e-12 * std::max(1.0, accepted_wss) &&
                      physical_check(*accepted, *candidate).empty() &&
                      !(joint && !component_check(*accepted_result, fitted.result).empty());
            if (ok)
                ok = fit_sequence_rules::correlation_drops(
                         std::vector<std::string>(accepted_free.begin(), accepted_free.end()), again,
                         pairs_of(fitted.result, path_of), options.fixed)
                         .empty();
            if (ok) {
                accepted = std::move(candidate);
                accepted_free = free;
                accepted_result = fitted.result;
                accepted_wss = fitted.wss;
                for (const auto& [index, drops] : dropped_in) {
                    auto& stage = report.stages[index];
                    stage.accepted.insert(stage.accepted.end(), drops.begin(), drops.end());
                    stage.reason = "released again with the whole model";
                    for (const auto& path : drops) released_in.emplace(path, stage.name);
                }
            }
        } catch (const std::exception&) {
            // A strong pair remains or the engine refused the wider fit: the reduced sets stand.
        }
    }
    // One more fit of the same free set tests the plateau (ADR-0118).
    {
        auto candidate = std::make_unique<Project>(*accepted);
        FitOutcome again;
        try {
            again = fit_once(*candidate, callbacks, joint);
        } catch (const std::exception&) {
            return finish("completed", "pass_limit");
        }
        if (callbacks.should_cancel && callbacks.should_cancel()) return restore("cancelled", "cancelled");
        const bool reached = fit_sequence_rules::plateau(accepted_result->reduced_chi_square, again.result.reduced_chi_square);
        if (again.result.converged && std::isfinite(again.wss) && again.wss <= accepted_wss + 1e-12 * std::max(1.0, accepted_wss) &&
            physical_check(*accepted, *candidate).empty()) {
            accepted = std::move(candidate);
            accepted_result = again.result;
            accepted_wss = again.wss;
        }
        return finish("completed", reached ? "plateau" : "pass_limit");
    }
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

void adopt_fit_sequence(Project& live, Project& fitted) {
    std::set<std::string> free;
    for (auto& entry : parameter_entries(fitted))
        if (entry.parameter && entry.parameter->free) free.insert(entry.path);
    publish(live, fitted, free);
}

std::string fit_sequence_report_json(const FitSequenceReport& report) {
    json::Array banks, parameters, stages;
    for (const auto& bank : report.banks)
        banks.emplace_back(json::Object{{"name", bank.name}, {"n_points", static_cast<double>(bank.n_points)},
                                        {"rwp", number_or_null(bank.rwp)}, {"chi_square", number_or_null(bank.chi_square)}});
    for (const auto& row : report.parameters) {
        json::Object item{{"path", row.path}, {"name", row.name}, {"label", row.label}, {"unit", row.unit}, {"stage", row.stage},
                          {"start", number_or_null(row.start)}, {"value", number_or_null(row.value)},
                          {"su", optional_number(row.su)}};
        if (!row.su) item.emplace_back("su_reason", row.su_reason);
        parameters.emplace_back(std::move(item));
    }
    for (const auto& stage : report.stages)
        stages.emplace_back(json::Object{
            {"name", stage.name}, {"scope", stage.scope}, {"tried", strings(stage.tried)},
            {"accepted", strings(stage.accepted)}, {"status", stage.status},
            {"chi_square_before", number_or_null(stage.chi_square_before)},
            {"chi_square_after", number_or_null(stage.chi_square_after)},
            {"pair", stage.pair_first.empty() ? json::Value(nullptr)
                                              : json::Value(json::Object{{"first", stage.pair_first},
                                                                         {"second", stage.pair_second},
                                                                         {"r", number_or_null(stage.pair_correlation)}})},
            {"undone", stage.undone}, {"reason", stage.reason}, {"stopping_rule", stage.stopping_rule}});
    const double dof = static_cast<double>(report.n_points) - static_cast<double>(report.n_free);
    return json::write(json::Object{
        {"schema", "edi.fit-sequence-report/1"},
        {"status", report.status},
        {"reason", report.reason},
        {"project_restored", report.project_restored},
        {"family", family_token(report.family)},
        {"n_points", static_cast<double>(report.n_points)},
        {"n_free", static_cast<double>(report.n_free)},
        {"degrees_of_freedom", report.n_points ? json::Value(dof) : json::Value(nullptr)},
        {"reduced_chi_square", number_or_null(report.reduced_chi_square)},
        {"rp", optional_number(report.rp)},
        {"rwp", optional_number(report.rwp)},
        {"rexp", optional_number(report.rexp)},
        {"banks", banks},
        {"relations_added", strings(report.relations_added)},
        {"parameters", parameters},
        {"stages", stages}});
}

std::string fit_sequence_report_text(const FitSequenceReport& report) {
    std::ostringstream out;
    const auto percent = [](const std::optional<double>& value) {
        if (!value || !std::isfinite(*value)) return std::string("—");
        std::ostringstream text;
        text.setf(std::ios::fixed);
        text.precision(2);
        text << *value * 100.0 << " %";
        return text.str();
    };
    out << "Fit: " << report.status;
    if (!report.reason.empty()) out << " (" << report.reason << ")";
    out << "\n";
    out << "Reduced chi-square: ";
    if (std::isfinite(report.reduced_chi_square)) {
        std::ostringstream text;
        text.precision(4);
        text << report.reduced_chi_square;
        out << text.str();
    } else {
        out << "—";
    }
    out << "  N " << report.n_points << "  P " << report.n_free << "\n";
    out << "Rp " << percent(report.rp) << "  Rwp " << percent(report.rwp) << "  Rexp " << percent(report.rexp) << "\n";
    for (const auto& bank : report.banks) out << "  " << bank.name << ": Rwp " << percent(bank.rwp) << "\n";
    out << "\nParameter | Start | Value | Stage\n";
    for (const auto& row : report.parameters) {
        std::string value;
        try {
            value = row.su ? value_su_text(row.value, *row.su, kReportSuRule) : std::to_string(row.value) + " (—)";
        } catch (const std::invalid_argument&) {
            value = std::to_string(row.value);
        }
        out << row.name << " | " << row.start << " | " << value << " | " << row.stage << "\n";
    }
    out << "\nStage | Status | Chi-square after | Note\n";
    for (const auto& stage : report.stages) {
        out << stage.name;
        if (!stage.scope.empty()) out << " (" << stage.scope << ")";
        out << " | " << stage.status << " | ";
        if (std::isfinite(stage.chi_square_after)) out << stage.chi_square_after;
        else out << "—";
        out << " | ";
        if (stage.undone) out << "undone for " << stage.pair_first << " / " << stage.pair_second << "; ";
        out << stage.reason << "\n";
    }
    return out.str();
}

}  // namespace edi
