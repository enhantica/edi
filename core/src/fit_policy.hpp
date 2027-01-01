// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_FIT_POLICY_HPP
#define EDI_FIT_POLICY_HPP

// edi-side refinement policy (lifted verbatim out of adapter.cpp): what a refinement request is
// REFUSED for before any engine contact (ADR-0003 pt 5 — a structured error, never a partial or
// silent result), the site-identity rule, the bounds a fit runs under, and how a resolved result
// is written back onto the model. Everything here operates on edi value types, except
// require_populated_participants: which structures take part in a fit is the engine's answer, so
// that one rule reads the crysta project the fit builds. core/src-private (never installed): these
// are the adapter's own rules, not product surface. The one-call `Project::fit*` sourcing overloads
// are defined in fit_policy.cpp too; they read the model's embedded data and delegate.

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "crysta/model.hpp"
#include "edi/model.hpp"
#include "parameter_paths.hpp"

namespace edi::detail {

// Project::fit(grid, observed, sigma, ...) boundary checks: empty or ragged measured data. The atom-site
// rule is require_populated_participants, on the project the fit builds.
void validate_fit_request(const std::vector<double>& grid, const std::vector<double>& observed,
                             const std::vector<double>& sigma, const Project& project);

// The atom-site rule on exactly a fit's participants: every structure an enabled link of the fitted
// banks names, resolved by crysta on the project the fit builds. Refused by name otherwise.
void require_populated_participants(const crysta::Project& project, const char* surface);

// Refuses a project whose shared parameters a joint fit could tie wrongly: their copies are found by
// "<experiment>.<path>", so an experiment name with a dot could leave one out. fit_joint serves an undeclared mode too, so
// the rows count there with several experiments; in every other mode they are kept and do nothing. Asked before a
// calculation or a joint fit changes anything.
void require_shared_names(const Project& project);

// Project::fit_joint(patterns, ...) boundary checks: no experiments, a pattern/bank count
// mismatch, an unusable bank identity (empty / delimiter / duplicate / site-colliding
// name), empty or ragged per-bank data. `PdDataBase::axis()` fails closed on none-or-both.
void validate_joint_request(const Project& project,
                            const ItemVec<BraggPdExperiment>& experiments,
                            const std::vector<PdDataBase>& patterns);

// dof for the per-iteration reduced chi-square — the same denominator crysta's own record uses;
// never below 1.
double reduced_chi_square_dof(std::size_t n_data, std::size_t n_free);

// The project's declared `_minimizer.max_iterations` bounds the fit; absent (0) keeps the
// historical 50-iteration cap.
int bounded_max_iterations(int declared);

// One translated result entry: the resolved edi parameter + the refined value and its e.s.d.
struct RefinedValue {
    ResolvedParameter resolved{};
    double value = 0.0;
    double uncertainty = 0.0;
    std::string label;  // crysta's label for the value, the key the machine record uses
};

// Write the refined value/esd back onto the edi model Parameters (every label already resolved).
void write_back(const std::vector<RefinedValue>& refined);

// Removes the unknown uncertainty a fit left: it says only that the last fit gave none.
void clear_undefined_uncertainty(Parameter& parameter);
void clear_undefined_uncertainties(Project& project);
// The parameters the project's recorded fit varied, by its own list. Read before the record is cleared.
std::set<const Parameter*> fitted_parameters(Project& project);
// Removes the start the last fit left: that of a parameter it varied (`fitted`) and every start with an uncertainty. A
// start value alone is a user's and stays.
void clear_fit_start(Parameter& parameter, bool fitted);
void clear_fit_starts(Project& project, const std::set<const Parameter*>& fitted);
// Removes the fit result alone: the values, their uncertainties and their starts stay.
void clear_fit_record(Project& project);

// Whether the experiment's pattern takes the structure: an enabled link names it, or leaves the lone one unnamed.
bool takes_structure(const Project& project, const ExperimentBase& experiment, const std::string& name);

// While one lives, a fit on this thread leaves the project's results files alone: the fit of one experiment for the
// independent mode is not the project's fit. Such a fit may also have Le Bail or Pawley intensities alone to follow, as
// another experiment of the run has the free parameters.
class WithoutFitRecord {
   public:
    WithoutFitRecord();
    ~WithoutFitRecord();
    WithoutFitRecord(const WithoutFitRecord&) = delete;
    WithoutFitRecord& operator=(const WithoutFitRecord&) = delete;
    static bool active();

   private:
    bool before_;
};

// While one lives, an independent fit on this thread gives each named experiment its own iteration limit: what that
// experiment has left of its budget, not the smallest of all of them.
class BankIterationLimits {
   public:
    explicit BankIterationLimits(std::map<std::string, int> limits);
    ~BankIterationLimits();
    BankIterationLimits(const BankIterationLimits&) = delete;
    BankIterationLimits& operator=(const BankIterationLimits&) = delete;
    static const std::map<std::string, int>* active();

   private:
    std::map<std::string, int> limits_;
    const std::map<std::string, int>* before_;
};

// While one lives, a fit on this thread keeps the writing of the project's results files here instead of doing it, so
// the files are written only once the project has taken the fit. What nobody takes is dropped.
class FitRecordLater {
   public:
    FitRecordLater();
    ~FitRecordLater();
    FitRecordLater(const FitRecordLater&) = delete;
    FitRecordLater& operator=(const FitRecordLater&) = delete;
    static bool active();
    // Whether the innermost live one holds a fit that has just ended, its files not written yet.
    static bool pending();
    // Into the innermost live one; the latest kept replaces an earlier one.
    // The writer takes the outcome the caller reports: a save can have changed how the fit ended.
    // A command that saved the project first gives it as `saved`: the files then describe the values it saved.
    // Returns why the results table was not replaced, or nothing.
    using Write = std::function<std::string(const FitResultBase&, const Project* saved)>;
    static void keep(Write write);
    // Writes what the innermost live one keeps into the folder of `saved`, a copy of the project, and keeps it.
    static std::string write_copy(const FitResultBase& outcome, const Project& saved);
    Write take() { return std::exchange(write_, {}); }

   private:
    FitRecordLater* before_;
    Write write_;
};

// Writes the results files of an independent fit, one record of the whole run, or keeps the writing for later.
// Returns why the results table was not replaced, or nothing.
std::string write_independent_record(const Project& project, const FitResultBase& outcome);

// How an experiment agrees with its model as it stands, over the points a fit of it would use: calculated, never
// fitted, with its own background points even when an estimate is due. `chi_square` is absent when there is none.
struct PresentAgreement {
    std::optional<double> chi_square;
    double observation_weight = 0.0;  // sum of w yobs^2, the Rwp denominator
    std::size_t n_points = 0;
};
PresentAgreement present_agreement(const Project& alone);
// The agreement records of a fit that has just ended, as refresh_agreement_records makes them, but with all digits.
void agreement_records_of_the_fit(Project& project);
// One powder pattern at the project's values: at each fitted point, over its uncertainty, the measured minus the
// calculated intensity, the measured one, and the curve of each phase.
struct PhaseCurves {
    std::string bank;
    std::vector<std::size_t> rows;  // the fitted points, by their place in the data
    std::vector<double> residual, observed;
    std::map<std::string, std::vector<double>, std::less<>> phases;
    BankMetric agreement() const;
};
// Those of one experiment as its last calculation left them, whether or not that is still current; nothing without one.
std::optional<PhaseCurves> stored_phase_curves(const BraggPdExperiment& experiment);
// Those of the named experiment, calculated, or nothing where that cannot be. With `only`, that phase alone is
// calculated: its curve is the same, and the residual then leaves the other phases out.
std::optional<PhaseCurves> phase_curves(const Project& project, const std::string& name, const std::string& only = {});

// edi ADR-0081: the independent mode without a scan fits each experiment alone against the structures it links,
// all from the project's current values, and writes every result back only when every fit has succeeded. `only` fits
// that one experiment, as the single mode does in a project of several.
//
// What `on_start` and `on_iteration` report: each experiment's own fit in turn; or, for a staged fit, whose objective is
// the pooled result (ADR-0124), one start, every iteration and the result pooled over every measured experiment: one not
// fitted yet stands at its start, a finished one at its end, one with nothing free where it is. StartOnly reports the
// pooled start and fits nothing: the cancelled result carries it. Scope calculates nothing: its banks name the
// experiments that have something to fit.
enum class IndependentProgress { PerExperiment, Pooled, StartOnly, Scope };
FitResultBase fit_experiments_independently(Project& project, const IterationCallback& on_iteration,
                                            const PreambleCallback& on_start, const CancelCallback& should_cancel,
                                            std::optional<std::size_t> only = {},
                                            IndependentProgress progress = IndependentProgress::PerExperiment);

}  // namespace edi::detail

#endif  // EDI_FIT_POLICY_HPP
