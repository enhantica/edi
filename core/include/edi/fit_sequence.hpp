// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_FIT_SEQUENCE_HPP
#define EDI_FIT_SEQUENCE_HPP

// The standard fitting sequence (edi ADR-0124): fixed stages per experiment family, each adding one group of
// parameters to the accepted free set; a strong correlation undoes the stage and refits a smaller set once; physical
// and per-dataset checks; a hand-back when the sequence cannot go on; a plateau stop. The assistant's run_fit_sequence
// tool and Python's Project.fit_sequence() both call run_fit_sequence.

#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "edi/model.hpp"

namespace edi {

/// What the user stated about the fit. Paths are identity paths (parameter_walk.hpp).
struct FitSequenceOptions {
    std::vector<std::string> experiments;  ///< the experiments to fit; empty: every experiment the fit uses
    std::vector<std::string> fixed;        ///< parameters held at their values
    std::vector<std::string> subset;       ///< when not empty, only these may be freed
    std::vector<std::string> anchors;      ///< experiment.stage, or a bare stage for one selected experiment
    bool keep_distinct_adp = false;        ///< no shared displacement on a mixed site
};

/// The options from the scope and givens objects the assistant tool and Python both take, as JSON text:
/// scope {"experiments": [...]}, givens {"fixed": [...], "subset": [...], "anchors": [...], "keep_distinct_adp": bool}.
/// Empty text is an empty object. Throws std::invalid_argument naming an unknown member or a wrong type.
FitSequenceOptions fit_sequence_options(const std::string& scope, const std::string& givens);

enum class FitSequenceFamily { PowderCw, PowderTof, PowderJoint, SingleCrystalCw, SingleCrystalTof };
const char* family_token(FitSequenceFamily family);

struct FitSequenceCellAnchor {
    std::string bank;
    std::vector<std::string> paths;
    std::string skipped{};  ///< why the seed did not run (relation_outside_bank): the joint fit started from the project
};

/// One planned stage: its name, the experiment it belongs to (empty: shared), and the parameters it frees.
struct FitSequenceStage {
    std::string name;
    std::string scope;
    std::vector<std::string> paths;
    std::string skipped;  ///< why the stage frees nothing, empty otherwise
    std::vector<FitSequenceCellAnchor> cell_anchors{};
};

/// A parameter the project frees that the sequence leaves at its value, and the rule that holds it.
struct FitSequenceHeld {
    std::string path;
    std::string rule;  ///< `<stage>:<skip reason>`, such as calibration:no_anchor
    double value = std::numeric_limits<double>::quiet_NaN();  ///< the value it was held at
};

struct FitSequencePlan {
    FitSequenceFamily family = FitSequenceFamily::PowderCw;
    std::vector<FitSequenceStage> stages;
    std::vector<FitSequenceHeld> held;
};

/// Plans the stages for the project and options; throws std::invalid_argument for a scope or given that does not
/// resolve, or an experiment type outside the supported families.
FitSequencePlan plan_fit_sequence(Project& project, const FitSequenceOptions& options);

/// One stage as it ran.
struct FitSequenceStageOutcome {
    std::string name;
    std::string scope;
    std::vector<std::string> tried;     ///< the group the stage added
    std::vector<std::string> accepted;  ///< what stayed of it
    std::string status;                 ///< accepted, reduced, undone, skipped, handed_back
    double chi_square_before = std::numeric_limits<double>::quiet_NaN();  ///< reduced chi-square
    double chi_square_after = std::numeric_limits<double>::quiet_NaN();
    std::string pair_first, pair_second;  ///< the strongest assessed pair, when available
    double pair_correlation = std::numeric_limits<double>::quiet_NaN();
    bool undone = false;  ///< the stage's first fit was undone for a correlation
    std::string reason;   ///< a skip or hand-back reason
    std::string stopping_rule;
    std::string first_stopping_rule;
    double chi_square_trial = std::numeric_limits<double>::quiet_NaN();
    std::vector<std::string> retry_removed;
    std::optional<std::size_t> retry_n_free;
    std::optional<double> retry_max_abs_correlation;  ///< absent when fewer than two parameters were fitted
    std::vector<std::string> residual_windows;  ///< one structured powder residual summary per bank
    std::vector<FitSequenceCellAnchor> cell_anchors;
};

struct FitSequenceParameter {
    std::string path;
    std::string name;  ///< the .edi name
    std::string stage;
    double start = 0.0;
    double value = 0.0;
    std::optional<double> su;
    std::string su_reason;  ///< not_estimated when su is absent
    std::string label{};    ///< the machine report's label (cell_length_a, H1.fract_x, senju_1.scale)
    std::string unit{};     ///< the machine report's unit, empty for a pure number
    std::string scope{};    ///< experiment or structure block
};

struct FitSequenceRelation {
    std::string id, expression;
    bool enabled = false;
};

struct FitSequenceBank {
    std::string name;
    std::size_t n_points = 0;
    double rwp = std::numeric_limits<double>::quiet_NaN();
    double chi_square = std::numeric_limits<double>::quiet_NaN();
    std::optional<double> rp, rexp;  ///< fractions from the experiment's fit record
};

struct FitSequenceReport {
    std::string status = "refused";  ///< completed, handed_back, cancelled, refused
    std::string reason;              ///< the stop or hand-back reason
    bool project_restored = false;   ///< the project is as it was before the sequence
    FitSequenceFamily family = FitSequenceFamily::PowderCw;
    std::size_t n_points = 0;
    std::size_t n_free = 0;
    double reduced_chi_square = std::numeric_limits<double>::quiet_NaN();
    std::optional<double> rp, rwp, rexp;  ///< fractions, as the fit record keeps them
    double weighted_sum_of_squares = std::numeric_limits<double>::quiet_NaN();
    std::vector<std::string> experiments;
    std::vector<FitSequenceBank> banks;
    std::vector<FitSequenceRelation> relations;
    std::vector<FitSequenceParameter> parameters;
    /// The moment components the fitted magnetic modes set: not fitted themselves, so not in `parameters`.
    std::vector<FitSequenceParameter> moments;
    std::vector<FitSequenceHeld> held;  ///< the project's free parameters a rule kept out of every stage
    std::vector<FitSequenceStageOutcome> stages;
    /// One fit of everything the stages set out to fit, from the same start: kept when it ends lower.
    std::optional<FitSequenceStageOutcome> one_fit;
    std::vector<std::string> relations_added;
    std::optional<FitResultBase> result;  ///< the last accepted fit's own result, when one was accepted
};

/// The parameters of one stage fit, counted on the copy it runs on, so with the rows and relations the sequence added:
/// the ones it varies and the ones it could vary but holds.
struct FitSequenceCounts {
    int free = 0;
    int fixed = 0;
};

struct FitSequenceCallbacks {
    IterationCallback on_iteration;
    CancelCallback should_cancel;
    std::function<void(const FitSequenceStageOutcome&)> on_stage;
    PreambleCallback on_start;  ///< once per run: the starting record of its first fit over the whole scope
    /// Before each fit over the whole scope: how many parameters it frees and holds.
    std::function<void(const FitSequenceCounts&)> on_counts;
};

/// Whether the sequence can fit the project's fitting mode: a single or joint fit, with no scan declared. Checked
/// before any stage; anything else is refused as unsupported_fit_kind.
bool fit_sequence_supports(const Project& project);

/// The sequence one stage at a time, so a caller can show each stage before the next starts. Every fit runs on a
/// copy; `project` is written only when the run finishes, exactly as run_fit_sequence writes it.
class FitSequenceRun {
public:
    /// Plans on a copy of `project`. A scope or given that does not resolve finishes the run as refused.
    FitSequenceRun(Project& project, const FitSequenceOptions& options);
    ~FitSequenceRun();
    FitSequenceRun(FitSequenceRun&&) noexcept;
    FitSequenceRun& operator=(FitSequenceRun&&) noexcept;

    const FitSequencePlan& plan() const;
    /// The index of the next planned stage; plan().stages.size() once every planned stage has run.
    std::size_t next_stage() const;
    /// Whether the run has stopped: refused, handed back, cancelled or finished.
    bool finished() const;
    /// Runs planned stage `index`, which must be next_stage(), and returns its outcome. A hand-back or cancellation
    /// finishes the run and writes `project` the way run_fit_sequence would. Throws std::logic_error when the run has
    /// finished or `index` is not next.
    FitSequenceStageOutcome run_stage(Project& project, std::size_t index, const FitSequenceCallbacks& callbacks = {});
    /// Runs what is left (the closing reintroduction and plateau fits, after every planned stage) and returns the
    /// final report; once finished, returns it again without fitting.
    const FitSequenceReport& finish(Project& project, const FitSequenceCallbacks& callbacks = {});
    /// The report so far: the stages run up to now, and the final figures once finished.
    const FitSequenceReport& report() const;
    /// The last accepted state, the copy the fits run on; finishing hands it to `project`, after which it is stale.
    const Project& accepted() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

/// Runs the sequence on `project`. A completed sequence or a hand-back leaves the last accepted state on it; a
/// cancellation, a refusal before the first fit or an error leaves it as it was.
FitSequenceReport run_fit_sequence(Project& project, const FitSequenceOptions& options,
                                   const FitSequenceCallbacks& callbacks = {});

/// Writes onto `live` what a fit or a sequence left on `fitted`, the copy it ran on: the relations, the background's
/// rows, type and estimate, every parameter's value, s.u. and free flag, and the fit record. Throws std::logic_error when the two projects do not map.
/// With `publish_patterns` the fitted pattern goes with them; a fitted model without one is refused, or, with
/// `pattern_required` off, taken as it is.
void adopt_fit_sequence(Project& live, Project& fitted, bool publish_patterns = false, bool pattern_required = true);

/// The report as canonical JSON, and as the plain-text table the panel and Python show.
/// The widths of a finished plain fit, judged on its result over each fitted range as the sequence judges a stage
/// (the owner, 2026-12-18): empty when every Gaussian width squared and Lorentzian width is positive wherever the
/// data is fitted, else one entry per failing experiment, phase and width family: `width_gauss:<paths> bank:<experiment>
/// phase:<id>` or `width_lorentz:<paths> bank:<experiment> phase:<id>` naming the width terms that width reads (the
/// experiment's instrument terms and that phase's own), the negative ones alone when there are any, the experiment and
/// the phase; the paths are empty when no term moved (a cell moved the width); `width:bank:<experiment> phase:<id>` for a
/// width crysta cannot evaluate or that neither family explains; or `check_unavailable:width:<experiment>` when the
/// experiment's reflections or data leave nothing to judge. The experiment and the phase ride on every finding, so a
/// reader loses neither when no path maps to a parameter it shows.
std::vector<std::string> fit_width_check(Project& fitted);
/// The values of a finished fit that are not physical, each as `<kind>:<path>`: `scale` zero or negative, `adp_iso`
/// negative, `occupancy` outside 0 to 1, an isotropic `extinction` negative, or `non_finite`; every one in scope,
/// in the parameters' order, so the app marks each value red and says why (the owner, 2026-12-18).
std::vector<std::string> fit_value_failures(Project& fitted);
std::string fit_sequence_report_json(const FitSequenceReport& report);
std::string fit_sequence_report_text(const FitSequenceReport& report);

namespace fit_sequence_rules {

struct Pair {
    std::string first, second;
    double correlation = 0.0;
};

/// The members of `added` to drop so that no pair above `limit` remains, by ADR-0124's priority. Empty when no pair
/// crosses the limit. Throws std::domain_error when a crossing pair holds no member of `added` (a hand-back).
std::vector<std::string> correlation_drops(const std::vector<std::string>& accepted,
                                           const std::vector<std::string>& added, std::vector<Pair> pairs,
                                           const std::vector<std::string>& anchors, double limit = 0.99);

/// The order of a term within its family: lower terms are kept first (X before Y, W before V before U).
int term_order(const std::string& path);

/// The directions a stage tried, in the order of `initial`: those any of its attempts freed as a parameter of its
/// own (`independents`, accumulated over the attempts). A mixed-site peer that follows its owner is left out until
/// a retry makes it the independent one; a direction a retry dropped stays, since an attempt tried it.
std::vector<std::string> tried_directions(const std::vector<std::string>& initial,
                                          const std::vector<std::string>& independents);

/// Whether a refit of the same free set has reached the plateau.
bool plateau(double previous, double current, double relative = 1e-3);

/// Sylvester's criterion on a symmetric 3x3 tensor.
bool positive_definite(double t11, double t22, double t33, double t12, double t13, double t23);

}  // namespace fit_sequence_rules

}  // namespace edi

#endif  // EDI_FIT_SEQUENCE_HPP
