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
    ResolvedParameter resolved;
    double value;
    double uncertainty;
    std::string label;  // crysta's label for the value, the key the machine record uses
};

// Write the refined value/esd back onto the edi model Parameters (every label already resolved).
void write_back(const std::vector<RefinedValue>& refined);

// While one lives, a fit on this thread leaves the project's results files alone: the fit of one experiment for the
// independent mode is not the project's fit.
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

// While one lives, a fit on this thread keeps the writing of the project's results files here instead of doing it: the
// app shows the fit first and writes its record after, on the same worker. What is kept and not written by then is
// written when it ends, or dropped when it was made for fits that may not be kept.
class FitRecordLater {
   public:
    enum class AtEnd { Write, Drop };
    explicit FitRecordLater(AtEnd at_end = AtEnd::Write);
    ~FitRecordLater();
    FitRecordLater(const FitRecordLater&) = delete;
    FitRecordLater& operator=(const FitRecordLater&) = delete;
    static bool active();
    // Into the innermost live one; the latest kept replaces an earlier one.
    static void keep(std::function<void()> write);
    bool pending() const { return static_cast<bool>(write_); }
    void write();
    // Hands over what is kept, for the caller to write or drop.
    std::function<void()> take() { return std::exchange(write_, {}); }

   private:
    FitRecordLater* before_;
    AtEnd at_end_;
    std::function<void()> write_;
};

// edi ADR-0081: the independent mode without a scan fits each experiment alone against the structures it links,
// all from the project's current values, and writes every result back only when every fit has succeeded.
// `Start` takes no step: the result holds the start of every experiment that has something to fit, pooled. `Scope`
// calculates nothing: its banks name those experiments.
enum class IndependentRun { Fit, Start, Scope };
FitResultBase fit_experiments_independently(Project& project, const IterationCallback& on_iteration,
                                            const PreambleCallback& on_start, const CancelCallback& should_cancel,
                                            IndependentRun run = IndependentRun::Fit);

}  // namespace edi::detail

#endif  // EDI_FIT_POLICY_HPP
