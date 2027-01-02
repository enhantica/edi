// SPDX-License-Identifier: BSD-3-Clause
#include "fit_policy.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <deque>
#include <limits>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "crysta/expression.hpp"
#include "crysta/model.hpp"
#include "crysta/tokens.hpp"
#include "edi/background_estimate.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/model.hpp"
#include "edi/categories.hpp"
#include "edi/data_load.hpp"
#include "edi/fit_reading.hpp"
#include "edi/fittability.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/presentation.hpp"
#include "edi/selectors.hpp"
#include "edi/sharing.hpp"
#include "edi/symmetry.hpp"
#include "joined_text.hpp"

// Lifted verbatim out of adapter.cpp; see the header for what this file is.

namespace edi {

namespace detail {

// The structures taking part in a fit are those its enabled links name, resolved by crysta on the very
// project the fit builds (crysta::fit_participants), so this check and the provider see the same set.
void require_populated_participants(const crysta::Project& project, const char* surface) {
    for (const crysta::Structure* structure : crysta::fit_participants(project)) {
        // A Le Bail or Pawley structure needs no atoms (edi ADR-0114).
        if (structure->atom_sites.empty() && !crysta::extracts_intensities(crysta::calc_method_of(*structure))) {
            throw std::invalid_argument(std::string(surface) + ": structure has no atom sites ('" +
                                        detail::printable_id(structure->name.value()) + "')");
        }
    }
}

// --- V3: identity rejection --------------------------------------------------------------------
void validate_fit_request(const std::vector<double>& grid, const std::vector<double>& observed,
                             const std::vector<double>& sigma, const Project& /*project*/) {
    if (grid.empty() || observed.empty() || sigma.empty()) {
        throw std::invalid_argument("edi fit: empty measured data (grid/observed/sigma)");
    }
    if (grid.size() != observed.size() || grid.size() != sigma.size()) {
        throw std::invalid_argument(
            "edi fit: measured data columns (grid, observed, sigma) must have equal length");
    }
}

void require_shared_names(const Project& project) {
    if (project.sequential_fit.declared() || project.sequential_fit.shared.empty()) return;
    const bool undeclared = project.fitting_mode.empty() && project.experiments.size() > 1;
    if (project.fitting_mode != "joint" && !undeclared) return;
    for (const auto& experiment : project.experiments) {
        if (experiment->name.value().find('.') == std::string::npos) continue;
        throw std::invalid_argument("the experiment name '" + experiment->name.value() +
                                    "' has a dot, which shared parameters do not support; rename the experiment");
    }
}

void validate_joint_request(const Project& project,
                            const ItemVec<BraggPdExperiment>& experiments,
                            const std::vector<PdDataBase>& patterns) {
    if (experiments.empty()) {
        throw std::invalid_argument("edi fit_joint: project has no experiments (load a project "
                                    "directory, or use fit() for a single bank)");
    }
    if (patterns.size() != experiments.size()) {
        throw std::invalid_argument(
            "edi fit_joint: expected one measured pattern per experiment (" +
            std::to_string(experiments.size()) + " banks, got " + std::to_string(patterns.size()) +
            " patterns)");
    }
    // Bank identity: the name is the engine's joint label prefix AND edi's own result key, so an
    // empty, duplicated, delimiter-carrying, or site-colliding name would make a refined parameter's
    // identity ambiguous. Rejected up front, which is what keeps the result mapping total.
    std::map<std::string, std::size_t> seen;
    for (std::size_t bank = 0; bank < experiments.size(); ++bank) {
        const std::string& name = experiments[bank]->name;
        if (name.empty()) {
            throw std::invalid_argument("edi fit_joint: experiment " + std::to_string(bank) +
                                        " has an empty name (a bank name identifies its refined "
                                        "parameters)");
        }
        if (name.find_first_of(".[]") != std::string::npos) {
            throw std::invalid_argument("edi fit_joint: experiment name '" +
                                        detail::printable_id(name) +
                                        "' contains a reserved delimiter ('.', '[' or ']')");
        }
        if (only_zero_counts(patterns[bank].intensity_meas.get())) {
            throw std::invalid_argument("edi fit_joint: every count of '" + name +
                                        "' is zero, so there is nothing to fit in it");
        }
        if (const auto [it, inserted] = seen.emplace(name, bank); !inserted) {
            throw std::invalid_argument("edi fit_joint: duplicate experiment name '" +
                                        detail::printable_id(name) + "' (banks " +
                                        std::to_string(it->second) + " and " +
                                        std::to_string(bank) + ")");
        }
        for (const auto& structure : project.structures) {
            for (const auto& atom_item : structure->atom_sites) {
                if (atom_item->id == name) {
                    throw std::invalid_argument("edi fit_joint: experiment name '" +
                                                detail::printable_id(name) +
                                                "' collides with an atom site label");
                }
            }
            // With several structures, labels start with the structure's name as well.
            if (project.structures.size() > 1 && structure->name.value() == name) {
                throw std::invalid_argument("edi fit_joint: experiment name '" + detail::printable_id(name) +
                                            "' collides with a structure name");
            }
        }
        const PdDataBase& pattern = patterns[bank];
        const std::vector<double>& axis_values = pattern.axis();  // fails closed on none-or-both
        if (axis_values.empty() || pattern.intensity_meas.empty() ||
            pattern.intensity_meas_su.empty()) {
            throw std::invalid_argument("edi fit_joint: empty measured data for bank '" + name +
                                        "' (axis/intensity_meas/intensity_meas_su)");
        }
        if (axis_values.size() != pattern.intensity_meas.size() ||
            axis_values.size() != pattern.intensity_meas_su.size()) {
            throw std::invalid_argument(
                "edi fit_joint: measured data columns (axis, intensity_meas, "
                "intensity_meas_su) must have equal length for bank '" + name + "'");
        }
    }
}

double reduced_chi_square_dof(std::size_t n_data, std::size_t n_free) {
    return static_cast<double>(n_data > n_free ? n_data - n_free : std::size_t{1});
}

int bounded_max_iterations(int declared) { return declared > 0 ? declared : 50; }

void write_back(const std::vector<RefinedValue>& refined) {
    for (const RefinedValue& item : refined) {
        check_moment_component(item.resolved.target->spec, item.value);
    }
    for (const RefinedValue& item : refined) {
        // Capture the pre-fit snapshot (upstream `_capture_fit_parameter_state`) before the
        // refined write — the edi model is untouched while the engine fits its throwaway crysta
        // project, so the target still holds its fit-start state here. Single-level: a new fit
        // overwrites the previous snapshot, as upstream's fit-undo does.
        item.resolved.target->start_value = item.resolved.target->value;
        // Review-1 F2: carry the optional through — an absent pre-fit uncertainty must undo
        // back to absent, not to a measured-looking 0.0. The writer already emits '.' for a
        // disengaged optional and the reader maps '.' back, so absence round-trips as-is.
        item.resolved.target->start_uncertainty = item.resolved.target->uncertainty;
        item.resolved.target->value = item.value;
        // An undefined s.u. (crysta's NaN for a singular covariance) is unknown.
        item.resolved.target->uncertainty = Uncertainty::known(item.uncertainty);
    }
}

void clear_undefined_uncertainty(Parameter& parameter) {
    if (parameter.uncertainty.get().is_unknown()) parameter.uncertainty = Uncertainty::none();
}

void clear_undefined_uncertainties(Project& project) {
    for (const NamedSlot& slot : named_slots(project)) clear_undefined_uncertainty(*slot.parameter);
    for (const auto& experiment : project.experiments) {
        for (const auto& row : experiment->extracted_intensities) clear_undefined_uncertainty(row->f_squared);
    }
}

void clear_fit_record(Project& project) {
    project.fit_result = FitResultRecord{};
    for (const auto& experiment : project.experiments) clear_fit_share(*experiment);
}

std::set<const Parameter*> fitted_parameters(Project& project) {
    std::set<const Parameter*> fitted;
    if (project.fit_result.members.empty()) return fitted;
    std::set<std::string> names;
    for (const auto& row : project.fit_result.members) names.insert(row->unique_name.value());
    for (const NamedSlot& slot : named_slots(project))
        if (names.contains(slot.unique_name)) fitted.insert(slot.parameter);
    return fitted;
}

void clear_fit_start(Parameter& parameter, bool fitted) {
    const bool uncertain = !parameter.start_uncertainty.get().is_none();
    if (!uncertain && !(fitted && parameter.start_value.get())) return;
    parameter.start_value = std::nullopt;
    parameter.start_uncertainty = Uncertainty::none();
}

void clear_fit_starts(Project& project, const std::set<const Parameter*>& fitted) {
    for (const NamedSlot& slot : named_slots(project)) clear_fit_start(*slot.parameter, fitted.contains(slot.parameter));
    // An intensity's start is always a fit's.
    for (const auto& experiment : project.experiments) {
        for (const auto& row : experiment->extracted_intensities) clear_fit_start(row->f_squared, true);
    }
}

}  // namespace detail

int default_max_iterations() { return detail::bounded_max_iterations(0); }

// The one-call forms. These are pure sourcing wrappers: they pull each bank's pattern from the
// model's own embedded data and delegate to the provider-building overloads (adapter.cpp), so there
// is exactly one fit path and a one-call refinement is result-identical to the explicit-pattern one
// by construction.
//
// The missing-data guard is the residual case for a hand-assembled experiment; a loaded fit-ready
// project cannot reach it, because the one loader already proved every bank carries measured data.
// A calculation-only bank (a `_data_range`-generated grid) refuses here too: the project's own
// contents selected calculate, so a fit on it is a caller error, never a data accident.
namespace {

bool has_measured_data(const ExperimentBase& experiment) {
    return (experiment.data.has_value() || experiment.reflections.has_value()) && !experiment.calculation_only;
}

// Experiments with measured data beside experiments without (a simulation made with Create experiment).
bool mixed_experiments(const Project& project) {
    return std::any_of(project.experiments.begin(), project.experiments.end(),
                       [](const auto& e) { return has_measured_data(*e); }) &&
           std::any_of(project.experiments.begin(), project.experiments.end(),
                       [](const auto& e) { return !has_measured_data(*e); });
}

// A parameter's place in the model, the same in a project and in a copy holding fewer experiments: its identity
// path is not, since one experiment is `experiment.*` and several are `experiments[name].*`.
// Size and strain coefficients of one structure share their row and item, so their basis label tells them apart.
using ParameterKey = std::tuple<std::string, std::string, std::string, std::string, std::string, std::string>;
ParameterKey key_of(const ParameterEntry& entry) {
    return {entry.block_kind, entry.block_name, entry.category, entry.row_label, entry.coefficient_label, entry.name};
}

// The entries by their place. Two with one place would take each other's fitted values, so they are refused.
std::map<ParameterKey, const ParameterEntry*> by_place(const std::vector<ParameterEntry>& entries) {
    std::map<ParameterKey, const ParameterEntry*> places;
    for (const ParameterEntry& entry : entries) {
        const auto [found, added] = places.emplace(key_of(entry), &entry);
        if (!added) {
            throw std::invalid_argument("edi fit: the parameters '" + found->second->path + "' and '" + entry.path +
                                        "' are both named '" + edi_name_of(entry) +
                                        "', so their fitted values could not be told apart; nothing was fitted");
        }
    }
    return places;
}

// One path in the project's own form.
std::string translated(const std::string& path, const std::map<std::string, std::string>& paths) {
    const auto found = paths.find(path);
    return found != paths.end() ? found->second : path;
}

std::map<std::string, double> translated(const std::map<std::string, double>& values,
                                         const std::map<std::string, std::string>& paths) {
    std::map<std::string, double> out;
    for (const auto& [path, value] : values) out.emplace(translated(path, paths), value);
    return out;
}

// The same for a list of paths, such as the undetermined columns.
std::vector<std::string> translated(const std::vector<std::string>& listed, const std::map<std::string, std::string>& paths) {
    std::vector<std::string> out;
    out.reserve(listed.size());
    for (const std::string& path : listed) out.push_back(translated(path, paths));
    return out;
}

// Every path a fit of a copy with fewer experiments reports, in the project's own form: whoever compares a result with
// the project then meets one form only.
void name_as_in_project(FitResultBase& result, const std::map<std::string, std::string>& paths) {
    for (auto* values : {&result.values, &result.uncertainty, &result.start, &result.background_positions}) {
        *values = translated(*values, paths);
    }
    std::map<std::string, std::string> labels;
    for (const auto& [path, label] : result.engine_labels) labels.emplace(translated(path, paths), label);
    result.engine_labels = std::move(labels);
    result.undetermined_columns = translated(result.undetermined_columns, paths);
    result.zero_jacobian_columns = translated(result.zero_jacobian_columns, paths);
    for (auto& columns : result.limit_columns) columns = translated(columns, paths);
    for (SeriesPointResult& point : result.series_points) {
        point.values = translated(point.values, paths);
        point.uncertainty = translated(point.uncertainty, paths);
        point.undetermined_columns = translated(point.undetermined_columns, paths);
        point.zero_jacobian_columns = translated(point.zero_jacobian_columns, paths);
    }
}

// A fit of a mixed project leaves the simulations out. It runs on a copy holding only the measured
// experiments; every parameter it wrote (value, uncertainty, fit start) is copied back by its place in the model,
// the paths it reports are translated to the project's own, its fit records are copied by experiment name, and the
// project's calculated patterns are then refreshed at the fitted values, as every fit completes. A relation naming a
// simulation's parameter refuses the fit, since the fit cannot see it. Any other project fits itself.
template <typename Fit>
FitResultBase fit_measured_experiments(Project& project, const IterationCallback& on_iteration, Fit fit) {
    Project measured = project;
    std::vector<ItemVec<BraggPdExperiment>::Ptr> kept;
    for (const auto& experiment : measured.experiments) {
        if (has_measured_data(*experiment)) {
            kept.push_back(experiment);
        }
    }
    measured.experiments.assign(std::move(kept));
    std::set<std::string> visible;
    for (const NamedSlot& slot : named_slots(measured)) {
        visible.insert(slot.unique_name);
        visible.insert(slot.id);  // the other spelling an alias may have
    }
    for (const auto& alias : project.aliases) {
        if (!visible.contains(alias->parameter_unique_name.value())) {
            throw std::invalid_argument("edi fit: the alias '" + alias->id.value() + "' names '" +
                                        alias->parameter_unique_name.value() +
                                        "', a parameter of an experiment without measured data, which a fit leaves out");
        }
    }
    const std::vector<ParameterEntry> targets = parameter_entries(project);
    const std::map<ParameterKey, const ParameterEntry*> by_key = by_place(targets);
    const std::vector<ParameterEntry> sources = parameter_entries(measured);
    std::map<std::string, std::string> paths;  // the copy's path -> the project's
    for (const ParameterEntry& entry : sources) {
        if (const auto found = by_key.find(key_of(entry)); found != by_key.end()) {
            paths.emplace(entry.path, found->second->path);
        }
    }
    IterationCallback forward;
    if (on_iteration) {
        forward = [&on_iteration, &paths](const IterationRecord& record) {
            IterationRecord own = record;
            own.values = translated(record.values, paths);
            on_iteration(own);
        };
    }
    FitResultBase result = fit(measured, forward);
    for (const ParameterEntry& entry : sources) {
        const auto found = by_key.find(key_of(entry));
        if (found == by_key.end() || found->second->parameter == nullptr || entry.parameter == nullptr) {
            continue;
        }
        Parameter& target = *found->second->parameter;
        const Parameter& source = *entry.parameter;
        if (target.value.get() != source.value.get()) {
            target.value = source.value.get();
            target.epoch = detail::Epoch();
        }
        target.uncertainty = source.uncertainty.get();
        target.start_value = source.start_value.get();
        target.start_uncertainty = source.start_uncertainty.get();
    }
    name_as_in_project(result, paths);
    project.fit_result = measured.fit_result;
    for (const auto& target : project.experiments) {
        for (const auto& source : measured.experiments) {
            if (source->name.value() == target->name.value()) {
                copy_fit_share(*target, *source);
                copy_extracted_intensities(*target, *source);  // the rows a Le Bail or Pawley fit left
                target->extracted_intensities_before_fit = source->extracted_intensities_before_fit;  // for Undo
                record_fitted_background(*target);  // the fitted values are its background now (ADR-0040)
            }
        }
    }
    project.refresh_calculated_pattern();
    return result;
}

}  // namespace

std::optional<std::size_t> single_fit_index(const Project& project) {
    if (project.experiments.size() < 2 || project.sequential_fit.declared() ||
        effective_fitting_mode(project) != "single") {
        return std::nullopt;
    }
    std::optional<std::size_t> first;
    std::optional<std::size_t> named;
    for (std::size_t index = 0; index < project.experiments.size(); ++index) {
        const ExperimentBase& experiment = *project.experiments[index];
        if (experiment.name.value() == project.single_fit_experiment) named = index;
        if (!first && has_measured_data(experiment)) first = index;
    }
    // A named experiment stays the one meant when it has no data: its fit is refused, never moved to another. With
    // no measured data anywhere there is no fit to scope.
    return first && named ? named : first;
}

namespace {
// The structure a link names: its id, or the lone structure for a link with no id.
std::string linked_name(const Project& project, const LinkedStructure& link) {
    const std::string& id = link.structure_id.value();
    return id.empty() && project.structures.size() == 1 ? project.structures.front()->name.value() : id;
}

}  // namespace

bool detail::takes_structure(const Project& project, const ExperimentBase& experiment, const std::string& name) {
    const auto& links = experiment.linked_structures;
    return std::any_of(links.begin(), links.end(), [&](const auto& link) {
        return link->enabled.get() && linked_name(project, *link) == name;
    });
}

namespace {
// A copy of the project holding one experiment and the structures it links: what a fit of it alone works on. A
// structure only a disabled link names stays, as a link may not name a missing one, with nothing free in it.
Project experiment_alone(const Project& project, std::size_t index) {
    Project copy(project);
    std::vector<ItemVec<BraggPdExperiment>::Ptr> experiment{copy.experiments[index]};
    std::vector<ItemVec<Structure>::Ptr> structures;
    for (const auto& structure : copy.structures) {
        const auto& links = copy.experiments[index]->linked_structures;
        if (std::any_of(links.begin(), links.end(),
                        [&](const auto& link) { return linked_name(project, *link) == structure->name.value(); })) {
            structures.push_back(structure);
        }
    }
    copy.experiments.assign(std::move(experiment));
    copy.structures.assign(std::move(structures));
    copy.fitting_mode = "single";
    for (const ParameterEntry& entry : parameter_entries(copy)) {
        if (entry.block_kind != "experiment" && entry.parameter != nullptr && entry.parameter->free.get() &&
            !detail::takes_structure(copy, copy.experiment(), entry.block_name)) {
            entry.parameter->free = false;
        }
    }
    return copy;
}
}  // namespace

bool fit_has_free(Project& project) {
    const auto shown = single_fit_index(project);
    if (!shown) return project.anything_to_fit();
    const ExperimentBase& experiment = *project.experiments[*shown];
    const std::vector<Parameter*> free = project.free_parameters();
    for (const ParameterEntry& entry : parameter_entries(project)) {
        if (std::find(free.begin(), free.end(), entry.parameter) == free.end()) continue;
        if (entry.parameter->spec == &spec::extracted_intensity_f_squared) continue;  // as anything_to_fit
        if (entry.block_kind == "experiment" ? entry.block_name == experiment.name.value()
                                             : detail::takes_structure(project, experiment, entry.block_name)) {
            return true;
        }
    }
    return false;
}

std::vector<std::size_t> fit_context(const Project& project) {
    const bool scan = fits_a_scan(project);
    const bool mixed = !scan && mixed_experiments(project);
    std::vector<std::size_t> fitted;
    for (std::size_t index = 0; index < project.experiments.size(); ++index) {
        if (!mixed || has_measured_data(*project.experiments[index])) {
            fitted.push_back(index);
        }
    }
    return fitted;
}

namespace {
// The name a refusal or a note gives a parameter: its unique name, or for one no fit names, its path.
// In the walks' order, so a load's notes come in the file's order.
std::vector<std::pair<Parameter*, std::string>> parameter_names(Project& project) {
    std::vector<std::pair<Parameter*, std::string>> names;
    std::set<const Parameter*> seen;
    for (const NamedSlot& slot : named_slots(project)) {
        if (seen.insert(slot.parameter).second) {
            names.emplace_back(slot.parameter, slot.unique_name);
        }
    }
    for (const ParameterEntry& entry : parameter_entries(project)) {
        if (seen.insert(entry.parameter).second) {
            names.emplace_back(entry.parameter, entry.path);
        }
    }
    return names;
}
}  // namespace

namespace detail {

namespace {
// A reduced chi-square in a message, to four significant digits.
std::string four_digits(double value) {
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general, 4);
    return std::string(buffer, result.ptr);
}
thread_local bool without_fit_record = false;
}  // namespace

WithoutFitRecord::WithoutFitRecord() : before_(std::exchange(without_fit_record, true)) {}
WithoutFitRecord::~WithoutFitRecord() { without_fit_record = before_; }
bool WithoutFitRecord::active() { return without_fit_record; }

namespace {
thread_local const std::map<std::string, int>* bank_iteration_limits = nullptr;
}  // namespace
BankIterationLimits::BankIterationLimits(std::map<std::string, int> limits)
    : limits_(std::move(limits)), before_(std::exchange(bank_iteration_limits, &limits_)) {}
BankIterationLimits::~BankIterationLimits() { bank_iteration_limits = before_; }
const std::map<std::string, int>* BankIterationLimits::active() { return bank_iteration_limits; }

namespace {
thread_local FitRecordLater* fit_record_later = nullptr;
}  // namespace

FitRecordLater::FitRecordLater() : before_(std::exchange(fit_record_later, this)) {}
FitRecordLater::~FitRecordLater() { fit_record_later = before_; }
bool FitRecordLater::active() { return fit_record_later != nullptr; }
bool FitRecordLater::pending() { return active() && fit_record_later->write_; }
std::string FitRecordLater::write_copy(const FitResultBase& outcome, const Project& saved) {
    return pending() ? fit_record_later->write_(outcome, &saved) : std::string();
}
void FitRecordLater::keep(Write write) {
    if (fit_record_later != nullptr) fit_record_later->write_ = std::move(write);
}

namespace {
// Takes one experiment's outcome into the pooled one, whole and with its name: a negative surface roughness factor
// outranks every other failure, and a failure a success, as crysta pools them. Among equals the first one stands.
void pool_outcome(std::optional<FitOutcome>& pooled, const FitOutcome& outcome, const std::string& where) {
    if (pooled && outcome_rank(outcome.status) <= outcome_rank(pooled->status)) return;
    pooled = outcome;
    pooled->where = outcome.status == FitStatus::DONE ? std::string() : where;
}
}  // namespace

namespace {

// One experiment's fit figures. A residual of zero is a measurement like any other; an absent one is not.
struct FitFigures {
    std::optional<double> residual;  // the weighted sum of squares
    double dof = 0.0;                // its degrees of freedom
    double weight = 0.0;             // sum of w yobs^2 over the same points, the Rwp denominator
};

double rwp_of(double residual, double weight) { return weight > 0.0 ? std::sqrt(residual / weight) : 0.0; }

FitFigures figures_of(const IterationRecord& record) {
    return {record.objective_value, record.degrees_of_freedom, record.observation_weight};
}

// Of a finished fit, whose last state the engine may settle after its last iteration.
FitFigures figures_of(const FitResultBase& result, const FitResultRecord& record) {
    return {record.objective_value, static_cast<double>(std::max(0, record.degrees_of_freedom)),
            result.observation_weight};
}

// Several experiments' figures as one: the residuals, the degrees of freedom and the observation weights add up over
// every one of them, and one without a residual leaves the whole without.
struct PooledFigures {
    double chi_square = 0.0;
    double dof = 0.0;
    double weight = 0.0;
    bool complete = true;

    void add(const FitFigures& own) {
        complete = complete && own.residual.has_value();
        chi_square += own.residual.value_or(0.0);
        dof += own.dof;
        weight += own.weight;
    }
    std::optional<double> objective() const { return complete ? std::optional<double>(chi_square) : std::nullopt; }
    double reduced() const {
        if (!complete) return std::numeric_limits<double>::quiet_NaN();
        return dof > 0.0 ? chi_square / dof : 0.0;
    }
    double rwp() const { return complete ? rwp_of(chi_square, weight) : std::numeric_limits<double>::quiet_NaN(); }
};

// A record of one experiment's fit, its figures replaced by the pooled ones.
IterationRecord pooled_record(IterationRecord record, const std::vector<FitFigures>& every) {
    PooledFigures pooled;
    for (const FitFigures& own : every) pooled.add(own);
    record.rwp = pooled.rwp();
    record.reduced_chi_square = pooled.reduced();
    record.objective_value = pooled.objective();
    record.degrees_of_freedom = pooled.dof;
    record.observation_weight = pooled.weight;
    return record;
}

// The experiment that links each structure of the fit. A structure two of them link is refused, and so is an
// experiment that links none.
std::map<std::string, std::string> structure_owners(const Project& project, const std::string& surface,
                                                    const std::optional<std::size_t>& only) {
    const auto takes_part = [&only](std::size_t e) { return !only || *only == e; };
    std::map<std::string, std::string> owner;  // structure name -> the experiment linking it
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        if (!takes_part(e)) continue;
        const auto& experiment = project.experiments[e];
        bool any = false;
        for (const auto& link : experiment->linked_structures) {
            if (!link->enabled.get()) {
                continue;
            }
            any = true;
            const std::string structure = linked_name(project, *link);
            const auto [at, added] = owner.try_emplace(structure, experiment->name.value());
            if (!added) {
                throw std::invalid_argument("edi fit_independent: structure '" + structure +
                                            "' is linked by experiments '" + at->second + "' and '" +
                                            experiment->name.value() +
                                            "'; each experiment fits alone, so a shared structure fits in joint mode");
            }
        }
        if (!any) {
            throw std::invalid_argument(surface + ": experiment '" + experiment->name.value() +
                                        "' links no structure; link one before fitting");
        }
    }
    return owner;
}

constexpr std::size_t every_fit = static_cast<std::size_t>(-1);  // a constraint that goes to every fit

struct RelationOwners {
    std::map<std::string, std::optional<std::size_t>> alias_owner;  // alias id -> its experiment, if any
    std::map<std::string, std::size_t> constraint_owner;            // constraint id -> its experiment, or every_fit
    std::map<std::string, std::string> alias_target;                // alias id -> its parameter's unique name
};

// Each experiment's own relations: an alias belongs to the experiment whose structures or data its parameter is in,
// an enabled constraint to the experiment of the aliases the constraint parser finds in it. One naming aliases of
// two experiments ties their fits, so it is refused before any fit. A disabled constraint adds no relation and is
// left out; one that does not parse, or names no known alias, goes to every fit, whose own checks report it.
RelationOwners relation_owners(const Project& project, const std::string& surface,
                               const std::optional<std::size_t>& only,
                               const std::map<std::string, std::string>& owner) {
    const auto takes_part = [&only](std::size_t e) { return !only || *only == e; };
    RelationOwners out;
    std::map<std::string, std::optional<std::size_t>>& alias_owner = out.alias_owner;
    std::map<std::string, std::size_t>& constraint_owner = out.constraint_owner;
    std::map<std::string, std::size_t> datablock;
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        datablock[project.experiments[e]->name.value()] = e;
        for (const auto& link : project.experiments[e]->linked_structures) {
            const std::string structure = linked_name(project, *link);
            if (link->enabled.get() && (takes_part(e) || !owner.contains(structure))) {
                datablock[structure] = e;
            }
        }
    }
    std::map<std::string, std::string>& alias_target = out.alias_target;
    // An alias may name its parameter by its slot id, which does not begin with the datablock.
    const ActiveView view(project);
    std::map<const Parameter*, std::string> unique;
    if (!project.aliases.empty())
        for (const NamedSlot& slot : named_slots(const_cast<Project&>(project))) unique.emplace(slot.parameter, slot.unique_name);  // only read
    for (const auto& alias : project.aliases) {
        std::string name = alias->parameter_unique_name.value();
        if (const auto found = unique.find(view.resolve(name)); found != unique.end()) name = found->second;
        const auto found = datablock.find(name.substr(0, name.find('.')));
        alias_owner[alias->id.value()] = found == datablock.end() ? std::nullopt : std::optional(found->second);
        alias_target[alias->id.value()] = name;
    }
    for (const auto& constraint : project.constraints) {
        if (!constraint->enabled.get()) {
            continue;
        }
        const std::string& expression = constraint->expression.value();
        std::vector<std::string> names;
        try {
            const crysta::ConstraintStatement statement = crysta::parse_constraint(expression);
            names.push_back(statement.lhs);
            names.insert(names.end(), statement.rhs.references().begin(), statement.rhs.references().end());
        } catch (const crysta::ExpressionError&) {
            constraint_owner[constraint->id.value()] = every_fit;
            continue;
        }
        std::set<std::size_t> owners;
        bool outside = false;  // names a parameter no experiment's fit holds
        for (const std::string& name : names) {
            const auto found = alias_owner.find(name);
            if (found == alias_owner.end()) {
                continue;
            }
            if (!found->second) {
                outside = true;
                if (only) continue;
                throw std::invalid_argument(detail::joined({surface, ": alias '", name, "' names '",
                    alias_target.at(name), "', a parameter of no experiment's structures or data"}));
            }
            owners.insert(*found->second);
        }
        if (owners.size() > 1 && (!only || owners.contains(*only))) {
            throw std::invalid_argument(detail::joined({surface, ": constraint '", constraint->id.value(), "' (",
                expression, ") ties parameters of experiments '", project.experiments[*owners.begin()]->name.value(),
                "' and '", project.experiments[*std::next(owners.begin())]->name.value(),
                "'; each experiment fits alone, so it fits in joint mode"}));
        }
        if (outside && owners.empty()) continue;  // another part of the project's alone
        constraint_owner[constraint->id.value()] = owners.empty() ? every_fit : *owners.begin();
    }
    return out;
}

// One experiment's fit in the independent mode.
struct One {
    One(const Project& project, std::size_t index) : index(index), copy(experiment_alone(project, index)) {}
    std::size_t index;  // its place in the project
    Project copy;
    std::optional<BackgroundState> estimated;  // the project's only once the fits are
    std::map<std::string, std::string> paths;  // the copy's path -> the project's
    FitResultBase result;
    bool varies = false;  // a parameter of its own is free
    bool fitted = false;  // an experiment with nothing free is left as it is, but for Le Bail or Pawley intensities
    std::optional<PresentAgreement> held;  // and still counts in the figures of the whole
};

FitFigures held_figures(const PresentAgreement& held) {
    return FitFigures{held.chi_square, static_cast<double>(held.n_points), held.observation_weight};
}

BankMetric held_bank(const One& one, const PresentAgreement& held) {
    return BankMetric{one.copy.experiment().name.value(), held.n_points,
                      rwp_of(held.chi_square.value_or(0.0), held.observation_weight), held.chi_square.value_or(0.0)};
}

void take_present_share(const Project& project, ExperimentBase& experiment, const std::optional<PresentAgreement>& held) {
    clear_fit_share(experiment);
    if (!held || held->n_points == 0) return;
    experiment.fit_n_data_points = static_cast<int>(held->n_points);  // the engine gives its figures with the whole's
    know_fitted_points(project, experiment);
}

std::size_t loaded_points(const One& one) {
    const BraggPdExperiment& experiment = one.copy.experiment();
    return experiment.reflections ? experiment.reflections->size() : experiment.data ? experiment.data->axis().size() : 0;
}

// A copy of the project for each experiment of the fit, with its own relations alone.
void build_copies(std::deque<One>& fits, const Project& project, const std::optional<std::size_t>& only,
                  const RelationOwners& relations) {
    const auto takes_part = [&only](std::size_t e) { return !only || *only == e; };
    for (std::size_t e = 0; e < project.experiments.size(); ++e) {
        if (!takes_part(e)) continue;
        One& one = fits.emplace_back(project, e);
        Project& copy = one.copy;
        if (const auto* limits = BankIterationLimits::active()) {
            if (const auto found = limits->find(copy.experiments[0]->name.value()); found != limits->end()) {
                copy.minimizer_max_iterations = std::max(1, found->second);
            }
        }
        std::vector<ItemVec<ParameterAlias>::Ptr> own_aliases;
        for (const auto& alias : copy.aliases) {
            if (relations.alias_owner.at(alias->id.value()) == e) {
                // A slot id depends on how many structures the project has, and the copy may have fewer.
                alias->parameter_unique_name = relations.alias_target.at(alias->id.value());
                own_aliases.push_back(alias);
            }
        }
        copy.aliases.assign(std::move(own_aliases));
        std::vector<ItemVec<ParameterConstraint>::Ptr> own_constraints;
        for (const auto& constraint : copy.constraints) {
            const auto found = relations.constraint_owner.find(constraint->id.value());
            if (found != relations.constraint_owner.end() && (found->second == e || found->second == every_fit)) {
                own_constraints.push_back(constraint);
            }
        }
        copy.constraints.assign(std::move(own_constraints));
    }
}

// Which experiments the fit varies, each with its background estimated when one is due.
void decide_fitted(std::deque<One>& fits, const std::string& surface, const std::optional<std::size_t>& only) {
    // ADR-0040: an auto background is estimated first, for the fitted experiments alone; one left as it is keeps its
    // points, and its estimate stays due. A fit refused or stopped leaves the project's own rows.
    const auto estimate = [](One& one) {
        if (refresh_background_estimates(one.copy)) one.estimated = capture_background(one.copy.experiment());
    };
    // An experiment takes part when a parameter of its own is free, idle flags left out, and beside such a one also
    // when only its Le Bail or Pawley intensities follow the data (edi ADR-0114 §5). One the rule cannot read takes
    // part, so its own fit says why.
    for (One& one : fits) {
        if (only) estimate(one);
        try {
            one.varies = one.copy.anything_to_fit();
        } catch (const std::exception&) {
            one.varies = true;
        }
        one.fitted = one.varies || (!only && fits_intensities(one.copy));
        if (!only && one.fitted) {
            try {
                estimate(one);
            } catch (const std::invalid_argument& error) {
                throw std::invalid_argument(surface + ", experiment '" + one.copy.experiment().name.value() +
                                            "': " + error.what());
            }
        }
    }
}

// How each measured experiment with nothing free agrees with its model as it stands.
void hold_unfitted(std::deque<One>& fits, const std::string& surface) {
    for (One& one : fits) {
        const BraggPdExperiment& experiment = one.copy.experiment();
        if (one.fitted || experiment.calculation_only || !has_measured_data(experiment)) continue;
        try {
            one.held = present_agreement(one.copy);
        } catch (const std::invalid_argument& error) {
            throw std::invalid_argument(surface + ", experiment '" + experiment.name.value() + "': " + error.what());
        }
    }
}

// The start of every experiment that counts, added up in `start`, with each one's figures and bank.
void read_starts(const std::deque<One>& fits, const std::string& surface, FitPreamble& start,
                 std::vector<FitFigures>& figures, std::vector<BankMetric>& start_banks) {
    for (const One& one : fits) {
        const std::string name = one.copy.experiment().name.value();
        if (one.held) {
            start.banks.push_back(name);
            start.n_points_loaded += loaded_points(one);
            start.n_points_unmeasured += unmeasured_points(one.copy.experiment());
            start.n_points_fitted += one.held->n_points;
            figures.push_back(held_figures(*one.held));
            if (one.held->chi_square) start_banks.push_back(held_bank(one, *one.held));
        }
        if (!one.fitted) continue;
        // The engine's own starting record, before any descent step.
        Project at_start(one.copy);
        const WithoutFitRecord unrecorded;
        const auto read = [&](const FitPreamble& own) {
            start.banks.push_back(name);
            start.n_points_loaded += own.n_points_loaded;
            start.n_points_unmeasured += own.n_points_unmeasured;
            start.n_points_fitted += own.n_points_fitted;
            start.n_free += own.n_free;
            start.zero_starts.insert(start.zero_starts.end(), own.zero_starts.begin(), own.zero_starts.end());
            figures.push_back(figures_of(own.pre_fit));
            if (own.pre_fit.objective_value)
                start_banks.push_back({name, own.n_points_fitted, own.pre_fit.rwp, *own.pre_fit.objective_value});
        };
        try {
            at_start.fit({}, read, [] { return true; });
        } catch (const std::invalid_argument& error) {
            throw std::invalid_argument(detail::joined({surface, ", experiment '", name, "': ", error.what()}));
        }
    }
}

// Every parameter one experiment's fit may have changed, back to its place in the project.
void write_parameters_back(One& one, const std::map<ParameterKey, const ParameterEntry*>& by_key) {
    for (const ParameterEntry& entry : parameter_entries(one.copy)) {
        if (entry.block_kind != "experiment" &&
            !takes_structure(one.copy, one.copy.experiment(), entry.block_name)) {
            continue;
        }
        const auto found = by_key.find(key_of(entry));
        if (found == by_key.end() || found->second->parameter == nullptr || entry.parameter == nullptr) {
            continue;
        }
        Parameter& target = *found->second->parameter;
        const Parameter& source = *entry.parameter;
        if (target.value.get() != source.value.get()) {
            target.value = source.value.get();
            target.epoch = detail::Epoch();
        }
        target.uncertainty = source.uncertainty.get();
        target.start_value = source.start_value.get();
        target.start_uncertainty = source.start_uncertainty.get();
    }
}

}  // namespace

BankMetric PhaseCurves::agreement() const {
    double sum = 0, weight = 0;
    for (std::size_t i = 0; i < residual.size(); ++i) sum += residual[i] * residual[i], weight += observed[i] * observed[i];
    return {bank, residual.size(), rwp_of(sum, weight), sum};
}

std::optional<PhaseCurves> stored_phase_curves(const BraggPdExperiment& experiment) {
    if (!experiment.data) return std::nullopt;
    const PdDataBase& data = *experiment.data;
    const auto& residual = data.residual.values();
    const auto& order = data.component_order.values();
    const auto& net = data.component_intensities_net.values();
    const std::vector<double>&observed = data.intensity_meas.get(), &su = data.intensity_meas_su.get();
    if (residual.empty() || observed.size() != residual.size() || su.size() != residual.size() || net.size() != residual.size() * order.size()) return std::nullopt;
    PhaseCurves curves{.bank = experiment.name.value(), .rows = {}, .residual = {}, .observed = {}, .phases = {}};
    for (std::size_t row = 0; row < residual.size(); ++row) {
        if (!std::isfinite(residual[row]) || !(su[row] > 0)) continue;  // left out of the fit
        curves.rows.push_back(row);
        curves.residual.push_back(residual[row] / su[row]);
        curves.observed.push_back(observed[row] / su[row]);
    }
    for (std::size_t phase = 0; phase < order.size(); ++phase) {
        auto& curve = curves.phases[order[phase]];
        curve.reserve(curves.rows.size());
        for (const auto row : curves.rows) curve.push_back(net[row * order.size() + phase] / su[row]);
    }
    return curves;
}

std::optional<PhaseCurves> phase_curves(const Project& project, const std::string& name, const std::string& only) {
    for (std::size_t at = 0; at < project.experiments.size(); ++at) {
        if (project.experiments[at]->name.value() != name) continue;
        try {
            One one(project, at);
            one.copy.constraints.assign({});  // the values are set; the caller moves none a constraint names
            one.copy.aliases.assign({});
            if (!only.empty())
                for (const auto& link : one.copy.experiment().linked_structures)
                    if (linked_name(project, *link) != only) link->enabled = false;
            one.copy.calculate(DueEstimates::Defer);
            return stored_phase_curves(one.copy.experiment());
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// edi ADR-0081: the independent mode without a scan. Each experiment fits alone, as a single fit of a copy holding it
// and the structures it links, every copy taken before the first fit so all start from the same values. Only when every
// fit has succeeded is each written back, as fit_measured_experiments writes its copy back, so a refused or cancelled
// run leaves the project as it was. A structure two experiments link cannot hold two results and is refused by name;
// joint mode fits such a project.
//
// With `only`, the single mode over several experiments: that experiment alone is fitted, the same way. A structure it
// shares with another experiment takes its result, and the relations of the other experiments are left out.
FitResultBase fit_experiments_independently(Project& project, const IterationCallback& on_iteration,
                                            const PreambleCallback& on_start, const CancelCallback& should_cancel,
                                            std::optional<std::size_t> only, IndependentProgress progress) {
    const std::string surface = only ? "edi fit" : "edi fit_independent";
    if (project.experiments.empty()) {
        throw std::invalid_argument(surface + ": the project has no experiment");
    }
    const std::map<std::string, std::string> owner = structure_owners(project, surface, only);
    const RelationOwners relations = relation_owners(project, surface, only, owner);
    std::map<ParameterKey, const ParameterEntry*> by_key;
    std::vector<ParameterEntry> targets;
    const auto read_targets = [&](Project& from) {
        targets = parameter_entries(from);
        by_key = by_place(targets);
    };
    read_targets(project);
    std::deque<One> fits;  // each copy built in place, never moved
    build_copies(fits, project, only, relations);
    decide_fitted(fits, surface, only);
    if (std::none_of(fits.begin(), fits.end(), [](const One& one) { return one.varies; })) {
        throw std::invalid_argument(surface + ": no free parameters (mark parameters refinable via their free flags)");
    }
    const bool pooled = progress != IndependentProgress::PerExperiment;
    const bool estimated = std::any_of(fits.begin(), fits.end(), [](const One& one) { return one.estimated.has_value(); });
    const auto take_estimates = [&fits](Project& to) {
        for (const One& one : fits)
            if (one.estimated) restore_background(*to.experiments[one.index], *one.estimated);
    };
    if (estimated) {  // the parameters are named as the project will hold them
        Project planned(project);
        take_estimates(planned);
        read_targets(planned);
    }
    if (progress == IndependentProgress::Scope) {
        FitResultBase scope;
        for (const One& one : fits)
            if (one.fitted) scope.banks.push_back({one.copy.experiment().name.value(), 0, 0, 0});
        return scope;
    }
    for (One& one : fits) {
        for (const ParameterEntry& entry : parameter_entries(one.copy)) {
            if (const auto found = by_key.find(key_of(entry)); found != by_key.end()) {
                one.paths.emplace(entry.path, found->second->path);
            }
        }
    }
    if (!only) {
        hold_unfitted(fits, surface);
    }
    std::vector<FitFigures> figures;  // pooled progress: each experiment's latest, its start at first
    FitPreamble start;
    std::vector<BankMetric> start_banks;
    if (progress == IndependentProgress::StartOnly || (pooled && (on_start || on_iteration))) {
        read_starts(fits, surface, start, figures, start_banks);
        start.pre_fit = pooled_record({}, figures);
        if (on_start) on_start(start);
    }
    const auto stopped_at_start = [&](FitResultBase result) {
        if (!figures.empty()) {
            result.pre_fit = start.pre_fit;
            result.pre_fit_banks = start_banks;
        }
        return result;
    };
    if (progress == IndependentProgress::StartOnly) {
        FitResultBase result;
        result.status = FitStatus::CANCELLED;
        return stopped_at_start(std::move(result));
    }
    std::size_t at = 0;  // the experiment's place in `figures`
    for (One& one : fits) {
        if (!one.fitted) {
            if (one.held) ++at;
            continue;
        }
        IterationCallback forward;
        if (on_iteration) {
            forward = [&on_iteration, &one, &figures, pooled, at](const IterationRecord& record) {
                IterationRecord own = record;
                if (pooled) {
                    figures.at(at) = figures_of(record);
                    own = pooled_record(std::move(own), figures);
                }
                own.values = translated(record.values, one.paths);
                on_iteration(own);
            };
        }
        const std::string name = one.copy.experiment().name.value();
        try {
            std::optional<WithoutFitRecord> unrecorded;
            if (!only) unrecorded.emplace();  // one fit's record is the run's
            one.result = one.copy.fit(forward, pooled ? PreambleCallback{} : on_start, should_cancel);
        } catch (const std::invalid_argument& error) {
            throw std::invalid_argument(detail::joined({surface, ", experiment '", name, "': ", error.what()}));
        }
        if (one.result.status == FitStatus::CANCELLED || one.result.status == FitStatus::SUPERSEDED) {
            return stopped_at_start(one.result);  // nothing is written back
        }
        if (at < figures.size()) figures[at] = figures_of(one.result, one.copy.fit_result);
        ++at;
    }
    if (estimated) {
        take_estimates(project);
        read_targets(project);
    }
    FitResultBase combined;
    combined.status = FitStatus::DONE;
    combined.rank_deficiency = 0;  // counted up below
    FitResultRecord record;
    PooledFigures ended;
    std::vector<FitFigures> started;
    bool first = true;
    int dof = 0;
    std::optional<FitOutcome> ending;
    std::vector<std::pair<std::string, std::string>> exit_reasons;  // each fitted experiment and how its fit ended
    std::string message;
    // Every experiment's rows, stored at the end: each append to a list of the record copies its whole table.
    std::vector<ItemVec<FittedParameter>::Ptr> members;
    std::vector<ItemVec<FitParameterCorrelation>::Ptr> correlations;
    for (One& one : fits) {
        // An experiment with nothing free has the share of its model as it stands, not that of a fit before.
        if (!one.fitted) {
            for (const auto& target : project.experiments)
                if (target->name.value() == one.copy.experiment().name.value()) take_present_share(project, *target, one.held);
        }
        if (one.held) {
            const FitFigures own = held_figures(*one.held);
            const int points = static_cast<int>(one.held->n_points);
            started.push_back(own);
            ended.add(own);
            if (own.residual) {
                combined.pre_fit_banks.push_back(held_bank(one, *one.held));
                combined.banks.push_back(held_bank(one, *one.held));
            }
            combined.n_points_loaded += loaded_points(one);
            combined.n_points_fitted += one.held->n_points;
            record.n_data_points += points;
            dof += points;
        }
        if (!one.fitted) {
            continue;
        }
        write_parameters_back(one, by_key);
        name_as_in_project(one.result, one.paths);
        const BraggPdExperiment& fitted = one.copy.experiment();
        for (const auto& target : project.experiments) {
            if (target->name.value() == fitted.name.value()) {
                copy_fit_share(*target, fitted);
                copy_extracted_intensities(*target, fitted);  // the rows a Le Bail or Pawley fit left
                target->extracted_intensities_before_fit = fitted.extracted_intensities_before_fit;  // for Undo
                record_fitted_background(*target);
            } else if (only) {
                clear_fit_share(*target);  // the recorded fit is this experiment's alone
            }
        }
        if (only) {
            FitResultBase alone = std::move(one.result);
            project.fit_result = one.copy.fit_result;
            // Which of several experiments was fitted, for the save and every later reader.
            if (project.experiments.size() > 1) {
                alone.where = fitted.name.value();
                for (const auto& target : project.experiments) {
                    const bool chosen = target->name.value() == fitted.name.value();
                    target->fit_exit_reason = chosen ? project.fit_result.exit_reason : std::string();
                }
            }
            project.refresh_calculated_pattern(DueEstimates::Defer);  // no other experiment's background changes
            return alone;
        }
        for (const std::string& moved : one.copy.fit_result.start_adjustments) {
            if (std::ranges::find(record.start_adjustments, moved) == record.start_adjustments.end())
                record.start_adjustments.push_back(moved);
        }
        const FitResultBase& result = one.result;
        for (const auto& [path, value] : result.values) {
            combined.values[path] = value;
        }
        for (const auto& [path, value] : result.uncertainty) {
            combined.uncertainty[path] = value;
        }
        for (const auto& [path, value] : result.start) {
            combined.start[path] = value;
        }
        combined.background_positions.insert(result.background_positions.begin(), result.background_positions.end());
        // The engine labels repeat across the experiments, so each carries its experiment's name.
        for (const auto& [label, value] : result.engine_values) {
            combined.engine_values[fitted.name.value() + "." + label] = value;
        }
        for (const auto& [label, value] : result.engine_uncertainty) {
            combined.engine_uncertainty[fitted.name.value() + "." + label] = value;
        }
        for (const auto& [path, label] : result.engine_labels) {
            combined.engine_labels[path] = fitted.name.value() + "." + label;
        }
        combined.intensity_columns += result.intensity_columns;
        // An unknown rank in one experiment leaves the pooled one unknown.
        combined.rank_deficiency = combined.rank_deficiency && result.rank_deficiency
                                       ? std::optional<std::size_t>(*combined.rank_deficiency + *result.rank_deficiency)
                                       : std::nullopt;
        for (const auto& [paths, labels] :
             {std::pair{&FitResultBase::undetermined_columns, &FitResultBase::engine_undetermined_columns},
              std::pair{&FitResultBase::zero_jacobian_columns, &FitResultBase::engine_zero_jacobian_columns}}) {
            for (const std::string& path : result.*paths) {
                (combined.*paths).push_back(path);
            }
            for (const std::string& label : result.*labels) {
                (combined.*labels).push_back(fitted.name.value() + "." + label);
            }
        }
        for (const auto& columns : result.limit_columns) {
            combined.limit_columns.push_back(columns);
        }
        const FitResultRecord& own = one.copy.fit_result;
        const int own_dof = std::max(0, own.degrees_of_freedom);
        exit_reasons.emplace_back(fitted.name.value(), own.exit_reason);
        const FitFigures own_figures = figures_of(result, own);
        const double own_chi = own_figures.residual.value_or(std::numeric_limits<double>::quiet_NaN());
        combined.banks.push_back({fitted.name.value(), result.n_points_fitted, result.rwp, own_chi, result.iterations,
                                  result.converged ? std::string() : result.stopping_rule});
        ended.add(own_figures);
        pool_outcome(ending, result, fitted.name.value());
        // Each experiment's iterations, numbered on from the previous experiment's, in project order.
        started.push_back(figures_of(result.pre_fit));
        if (result.pre_fit.objective_value) {
            combined.pre_fit_banks.push_back(
                {fitted.name.value(), result.n_points_fitted, result.pre_fit.rwp, *result.pre_fit.objective_value});
        }
        for (IterationRecord step : result.iterations_history) {
            step.iteration = static_cast<int>(combined.iterations_history.size()) + 1;
            step.elapsed_ms += combined.elapsed_ms;
            combined.iterations_history.push_back(std::move(step));
        }
        combined.iterations += result.iterations;
        combined.n_points_loaded += result.n_points_loaded;
        combined.n_points_fitted += result.n_points_fitted;
        combined.elapsed_ms += result.elapsed_ms;
        combined.unevaluable_trials += result.unevaluable_trials;
        combined.terminal_unevaluable_trials += result.terminal_unevaluable_trials;
        combined.descent = result.descent;
        // The gain-ratio damping finished every experiment, or the combined record does not claim it:
        // when the default descent continued with fast descent in one experiment and the ladder in
        // another, the flag says false, the same as for a ladder fit.
        combined.fast_descent = (first || combined.fast_descent) && result.fast_descent;
        dof += own_dof;
        record.n_data_points += own.n_data_points;
        record.n_parameters += own.n_parameters;
        record.n_free_parameters += own.n_free_parameters;
        record.fitting_time += own.fitting_time;
        record.covariance_available = (first || record.covariance_available) && own.covariance_available;
        first = false;
        for (const auto& row : own.members) members.push_back(std::make_shared<FittedParameter>(*row));
        record.rank_deficiency = combined.rank_deficiency;
        const auto add_missing = [](auto& to, const auto& from) {
            for (const auto& each : from)
                if (std::ranges::find(to, each) == to.end()) to.push_back(each);
        };
        add_missing(record.rank_undetermined, own.rank_undetermined);
        add_missing(record.rank_without_data, own.rank_without_data);
        for (const auto& row : own.correlations) {
            const auto copy = std::make_shared<FitParameterCorrelation>(*row);
            copy->id = std::to_string(correlations.size() + 1);
            correlations.push_back(copy);
        }
        // The result carries them too, as a single fit's does: a caller reading the covariance sees every pair
        // within one experiment, and none across two, which the independent fits never correlate.
        combined.correlations.insert(combined.correlations.end(), result.correlations.begin(),
                                     result.correlations.end());
        message += (message.empty() ? "" : "; ") + fitted.name.value() + ": " + own.exit_reason +
                   ", reduced chi-square " +
                   (own.reduced_chi_square ? four_digits(*own.reduced_chi_square) : std::string("undefined"));
        record.descent = own.descent;
    }
    record.members.assign(std::move(members));
    record.correlations.assign(std::move(correlations));
    if (ending) static_cast<FitOutcome&>(combined) = *ending;
    combined.mode = "independent";
    combined.pre_fit = pooled_record({}, started);
    combined.rwp = ended.rwp();
    combined.observation_weight = ended.weight;
    combined.reduced_chi_square = ended.reduced();
    record.result_kind = "deterministic";
    record_outcome(record, combined);
    record.message = message;
    record.scope = "independent";
    project.shown_dataset = project.shown_not_physical = false;
    record.iterations = combined.iterations;
    record.reduced_chi_square = dof > 0 && ended.complete ? std::optional<double>(ended.reduced()) : std::nullopt;
    record.objective_name = "chi_square";
    record.objective_value = ended.objective();
    record.degrees_of_freedom = dof;
    if (std::isfinite(combined.rwp)) {
        record.prof_wr_factor = combined.rwp;
        if (ended.weight > 0.0 && dof > 0) record.prof_wr_expected = std::sqrt(dof / ended.weight);
    }
    project.fit_result = std::move(record);
    for (const auto& experiment : project.experiments) {
        experiment->fit_exit_reason.clear();
        for (const auto& [name, reason] : exit_reasons) {
            if (name == experiment->name.value()) experiment->fit_exit_reason = reason;
        }
    }
    project.refresh_calculated_pattern(DueEstimates::Defer);  // the model the record describes
    // The figures of every experiment and of the whole, from the sums a save and the results table are made of. They keep
    // all digits, as a staged fit compares them; a file or a page rounds them.
    agreement_records_of_the_fit(project);
    if (project.fit_result.prof_wr_factor) combined.rwp = *project.fit_result.prof_wr_factor;
    if (project.fit_result.reduced_chi_square) combined.reduced_chi_square = *project.fit_result.reduced_chi_square;
    combined.results_problem = write_independent_record(project, combined);
    return combined;
}

}  // namespace detail


void require_fittable_free(Project& project) {
    refresh_fittability(project);
    for (const auto& [parameter, name] : parameter_names(project)) {
        if (parameter->free.get() && !parameter->fit_idle && !free_refusal(*parameter).empty()) {
            throw std::invalid_argument(name + " " + free_refusal(*parameter));
        }
    }
}

std::vector<std::string> clear_unfittable_free(Project& project) {
    refresh_fittability(project);
    std::vector<std::string> notes;
    for (const auto& [parameter, name] : parameter_names(project)) {
        if (parameter->free.get() && !parameter->fit_idle && !free_refusal(*parameter).empty()) {
            notes.push_back(name + " " + free_refusal(*parameter) + "; loaded fixed");
            // A shared group keeps one flag (ADR-0116): a copy no fit can vary fixes the group.
            for (Parameter* member : shared_group(project, *parameter)) member->free = false;
        }
    }
    return notes;
}

namespace {
// A plain fit keeps its status and says which displacements it left clearly below zero.
FitResultBase warned(Project& project, FitResultBase result) {
    if (result.status == FitStatus::CANCELLED || result.status == FitStatus::ERROR) return result;
    std::set<std::string> varied;
    for (const auto& [path, value] : result.values) varied.insert(path);
    result.warnings = negative_displacements(project, varied, true);
    return result;
}
}  // namespace

FitResultBase Project::fit(const IterationCallback& on_iteration,
                           const PreambleCallback& on_start, const CancelCallback& should_cancel) {
    // A sequential project reaching the single-bank one-call form would silently fit the
    // TEMPLATE's embedded data once and write no results.csv — a plausible-looking answer to a
    // different question. Refuse by name; the sequential mode has exactly one entry point.
    // Review-2 F2: every native entry serves EXACTLY its own declared mode. Refusing only the
    // scan family left `joint` succeeding here as a single-bank refine of one bank — a plausible
    // answer to a different question, which is the same defect the scan refusal exists to stop.
    // An UNDECLARED mode (empty) stays permitted: that is the historical default this entry has
    // always served, and it is not one of the four declared values.
    if (!fitting_mode.empty() && fitting_mode != "single") {
        throw std::invalid_argument(
            "edi fit: _fitting_mode.type is '" + fitting_mode +
            "' - this entry point serves exactly the 'single' mode; use analysis.fit(), which "
            "routes each declared mode to its own entry");
    }
    if (const auto shown = single_fit_index(*this)) {
        const ExperimentBase& chosen = *experiments[*shown];
        if (!has_measured_data(chosen)) {
            throw std::invalid_argument("edi fit: experiment '" + chosen.name.value() +
                                        "' has no measured data; load its data, or choose another experiment to fit");
        }
        return warned(*this, detail::fit_experiments_independently(*this, on_iteration, on_start, should_cancel, shown));
    }
    if (mixed_experiments(*this)) by_place(parameter_entries(*this));  // refused before anything is written
    refresh_background_estimates(*this);  // ADR-0040: auto background mode re-estimates first
    require_fittable_free(*this);  // ADR-0053: a free flag the fit cannot honour is refused by name
    if (mixed_experiments(*this)) {  // only beside a declared scan: any other such project is scoped above
        return fit_measured_experiments(*this, on_iteration, [&](Project& measured, const IterationCallback& forward) {
            return measured.fit(forward, on_start, should_cancel);
        });
    }
    if (experiment().linked_structures.empty()) {
        throw std::invalid_argument("edi fit: experiment '" + experiment().name +
                                    "' links no structure; link one before fitting");
    }
    if (experiment().reflections.has_value()) {  // a single crystal fits its own reflections
        // It is fitted over the structure it links alone, as one of several experiments is: the project's further
        // structures take no part.
        if (structures.size() > 1 && experiment().linked_structures.size() == 1) {
            return warned(*this, detail::fit_experiments_independently(*this, on_iteration, on_start, should_cancel, 0));
        }
        return warned(*this, fit({}, {}, {}, on_iteration, on_start, should_cancel));
    }
    const std::optional<PdDataBase>& measured = experiment().data;
    if (!measured.has_value() || experiment().calculation_only) {
        throw std::invalid_argument("edi fit: experiment() '" + experiment().name +
                                    "' carries no measured data (a calculation-only or "
                                    "hand-assembled experiment cannot fit; pass the pattern "
                                    "explicitly to refine with one)");
    }
    const PdDataBase& data = *measured;
    return warned(*this, fit(data.axis(), data.intensity_meas, data.intensity_meas_su, on_iteration, on_start,
                             should_cancel));
}

FitResultBase Project::fit() { return fit(IterationCallback{}); }

FitResultBase Project::fit_joint(const IterationCallback& on_iteration,
                                 const PreambleCallback& on_start,
                                 const CancelCallback& should_cancel) {
    detail::require_shared_names(*this);
    if (mixed_experiments(*this)) by_place(parameter_entries(*this));  // refused before anything is written
    refresh_background_estimates(*this);  // ADR-0040: auto background mode re-estimates first
    // Review-1 F4: the third native entry point gets the same refusal as fit(). A scan
    // project reaching fit_joint() would fit the template's banks once and write no
    // results.csv — the same wrong-answer-to-a-different-question, one function along.
    if ((!fitting_mode.empty() && fitting_mode != "joint") || sequential_fit.declared()) {
        throw std::invalid_argument(
            "edi fit_joint: _fitting_mode.type is '" + fitting_mode +
            "' - this entry point serves exactly the 'joint' mode; use analysis.fit(), which "
            "routes each declared mode to its own entry");
    }
    require_fittable_free(*this);  // ADR-0053
    if (experiments.empty()) {
        throw std::invalid_argument("edi fit_joint: project has no experiments");
    }
    if (mixed_experiments(*this)) {
        return fit_measured_experiments(*this, on_iteration, [&](Project& measured, const IterationCallback& forward) {
            return measured.fit_joint(forward, on_start, should_cancel);
        });
    }
    // Single crystals fit together over their one structure from their own reflections: no pattern crosses.
    const bool single_crystals = std::all_of(experiments.begin(), experiments.end(),
                                             [](const auto& bank) { return bank->reflections.has_value(); });
    std::vector<PdDataBase> patterns;
    patterns.reserve(experiments.size());
    for (const auto& bank_item : experiments) {
        const ExperimentBase& bank = *bank_item;
        if (bank.linked_structures.empty()) {
            throw std::invalid_argument("edi fit_joint: experiment '" + bank.name +
                                        "' links no structure; link one before fitting");
        }
        if (single_crystals) {
            continue;
        }
        if (bank.reflections.has_value()) {
            throw std::invalid_argument("edi fit_joint: experiment '" + bank.name +
                                        "' is a single crystal, which fits only with single crystals; fit the "
                                        "powder experiments in a project of their own");
        }
        if (!bank.data.has_value() || bank.calculation_only) {
            throw std::invalid_argument("edi fit_joint: experiment '" + bank.name +
                                        "' carries no measured data (a calculation-only or "
                                        "hand-assembled experiment cannot fit; pass the patterns "
                                        "explicitly to refine with them)");
        }
        patterns.push_back(*bank.data);
    }
    return warned(*this, fit_joint(patterns, on_iteration, on_start, should_cancel));
}

FitResultBase Project::fit_joint() { return fit_joint(IterationCallback{}); }

}  // namespace edi
