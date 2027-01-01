// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_FIT_SEQUENCE_HPP
#define EDI_FIT_SEQUENCE_HPP

// Auto fit (edi ADR-0124): the parameters are fitted in groups, first those of the profile, then those of the structure,
// then all of them at once. A group that fails is undone and fitted in two halves. A term stays held only while the fit is
// as good without it. The assistant's run_fit_sequence tool and Python's Project.fit_sequence() both call run_fit_sequence.

#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "edi/calculation.hpp"
#include "edi/model.hpp"

namespace edi {

/// What the user stated about the fit. Paths are identity paths (parameter_walk.hpp).
struct FitSequenceOptions {
    std::vector<std::string> experiments;  ///< the experiments to fit; empty: every experiment the fit uses
    std::vector<std::string> fixed;        ///< parameters held at their values
    std::vector<std::string> subset;       ///< when not empty, only these may be freed
    std::vector<std::string> anchors;      ///< experiment.stage, or a bare stage for one selected experiment
    bool keep_distinct_adp = false;        ///< no shared displacement on a mixed site
    bool shown = false;  ///< each fit is clicked on screen: a last fit that is undone is followed by one of what was kept
};

/// The options from the scope and givens objects the assistant tool and Python both take, as JSON text:
/// scope {"experiments": [...]}, givens {"fixed": [...], "subset": [...], "anchors": [...], "keep_distinct_adp": bool}.
/// Empty text is an empty object. Throws std::invalid_argument naming an unknown member or a wrong type.
FitSequenceOptions fit_sequence_options(const std::string& scope, const std::string& givens);

enum class FitSequenceFamily { PowderCw, PowderTof, PowderJoint, SingleCrystalCw, SingleCrystalTof };
const char* family_token(FitSequenceFamily family);

/// One group of the workflow: its name, and the parameters it frees, all datasets together.
struct FitSequenceStage {
    std::string name;
    std::string scope;
    std::vector<std::string> paths;
    std::string skipped;  ///< why the stage frees nothing, empty otherwise
    /// The two halves it is fitted in when it fails as a whole; empty when it has only one.
    std::vector<std::vector<std::string>> parts{};
    std::vector<std::string> with{};       ///< what is fitted beside it from the other part of the workflow
    std::vector<std::string> meanwhile{};  ///< what stays as it is while it is fitted
};

/// A parameter the project frees that the sequence leaves at its value, and the rule that holds it.
struct FitSequenceHeld {
    std::string path;
    std::string rule;  ///< `<stage>:<skip reason>`, such as calibration:no_anchor
    double value = std::numeric_limits<double>::quiet_NaN();  ///< the value it was held at
    // Of one held at the end because its fitted value cannot be: that value and its s.u., the reduced chi-square with it
    // fitted and with it held, and what to look at. Those held by one fit have the same two chi-squares.
    std::optional<double> fitted{};
    std::optional<double> fitted_su{};
    std::optional<double> chi_square_fitted{};
    std::optional<double> chi_square_held{};
    std::vector<std::string> look_at{};
};

struct FitSequencePlan {
    FitSequenceFamily family = FitSequenceFamily::PowderCw;
    std::vector<FitSequenceStage> stages;
    std::vector<FitSequenceHeld> held;
    std::vector<std::string> hints;  ///< what the user can choose to describe the data better, one sentence or two each
    /// The stages follow a selection: a free parameter that can be fitted, or a given subset. False when the plan chose
    /// everything itself.
    bool from_selection = false;
};

/// Plans the stages for the project and options; throws std::invalid_argument for a scope or given that does not
/// resolve, or an experiment type outside the supported families.
FitSequencePlan plan_fit_sequence(Project& project, const FitSequenceOptions& options);

/// One fit of a stage, in the order they ran.
struct FitSequenceFit {
    std::string kind;  ///< `first`, `retry`, or `scales` for a fit of these alone that gave none
    std::string reason{};  ///< why it was not kept; empty for the one that was
    double chi_square = std::numeric_limits<double>::quiet_NaN();  ///< reduced chi-square
    std::optional<double> rwp{};
    int iterations = 0;
    std::string stopping_rule{};
    std::vector<std::string> held{};  ///< what the stage had held by then
    std::map<std::string, int> bank_iterations{};  ///< each dataset's own, when they are fitted one by one
};

/// One stage as it ran.
struct FitSequenceStageOutcome {
    std::string name;
    std::string scope;
    std::vector<std::string> tried;     ///< the group the stage added
    std::vector<std::string> accepted;  ///< what stayed of it
    std::string status;                 ///< accepted, reduced, undone, skipped
    double chi_square_before = std::numeric_limits<double>::quiet_NaN();  ///< reduced chi-square
    double chi_square_after = std::numeric_limits<double>::quiet_NaN();
    /// The iterations of all the stage's fits together, and whether that is more than a stage should need (ADR-0124);
    /// for datasets fitted one by one that is asked of each, whose own counts are in `bank_iterations`.
    int iterations = 0;
    bool many_iterations = false;
    std::map<std::string, int> bank_iterations;
    std::vector<FitSequenceFit> fits;
    std::optional<double> rwp;  ///< the weighted profile R factor of the fit `chi_square_after` is of, a fraction
    std::string pair_first, pair_second;  ///< the strongest assessed pair, when available
    double pair_correlation = std::numeric_limits<double>::quiet_NaN();
    bool undone = false;  ///< in an older report: the stage's first fit was undone
    std::string reason;   ///< a skip or hand-back reason
    std::string stopping_rule;
    double chi_square_trial = std::numeric_limits<double>::quiet_NaN();  ///< in an older report: of that fit
    std::vector<std::string> retry_removed;  ///< what it holds
    std::vector<std::string> residual_windows;  ///< one structured powder residual summary per bank
    /// Only for a fit at the end that frees held parameters again: how far it lowered the sum of
    /// squares, in units of its reduced chi-square (F for one parameter); not a number when it has none.
    /// Also for a parameter the first fit kept fitted because holding it raised the sum this much: a row without fits.
    std::optional<double> gain{};
    int part = 0;               ///< 1 or 2 for a half of a group that failed whole
    std::string intensities{};  ///< of a fit of the profile: `free`, or those of the `structure`
    /// Where a term or an effect is judged: the number compared with the limit, the observations it is counted with, and
    /// its largest correlation with a scale or a displacement.
    std::optional<double> f_value{};
    std::optional<int> f_count{};
    std::optional<double> correlation{};
    /// For showing the stage; the reports do not write them. `added`: the group it adds without what a relation sets, as
    /// at its first fit. `subsets`: for each fit of everything, what it frees when that is not everything its name
    /// says; empty otherwise.
    std::vector<std::string> added{};
    std::vector<std::vector<std::string>> subsets{};
    /// Why a correction that was tried is off again although chi-square fell: uncertain, small or below_zero.
    std::string effect_off{};
    /// A note to the step before it, which kept these weak terms because the fit is worse without them. It stays one when
    /// that step is undone, and in a saved report.
    bool kept_weak = false;
    /// Whether it counts as a step of the fit, the one rule for every step number: all but such a note and what was skipped.
    bool is_step() const { return status != "skipped" && !kept_weak; }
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

/// The agreement of a fit the sequence did not keep: what a hand-back with nothing kept can still report.
struct FitSequenceTrialAgreement {
    std::string stage;  ///< whose fit it was
    std::vector<std::string> scope;  ///< the datasets that fit covered
    double reduced_chi_square = std::numeric_limits<double>::quiet_NaN();
    std::optional<double> rp, rwp, rexp;  ///< fractions, as the fit record keeps them
    std::vector<FitSequenceBank> banks;  ///< each dataset's own, when the fit covered more than one
};

/// The kept result's weighted sum of squares where it ended above the one the sequence started from.
struct FitSequenceRise {
    std::string scope;  ///< the dataset, empty for all of them together
    double start = std::numeric_limits<double>::quiet_NaN();
    double end = std::numeric_limits<double>::quiet_NaN();
    std::vector<FitSequenceHeld> held;  ///< the terms a rule held at another value than the project's, with that value
};
struct FitSequenceReport {
    std::string status = "refused";  ///< completed, not_physical, handed_back, cancelled, refused
    std::string reason;              ///< the stop or hand-back reason
    bool project_restored = false;   ///< the project is as it was before the sequence
    FitSequenceFamily family = FitSequenceFamily::PowderCw;
    std::string mode;  ///< how the datasets were fitted: single, joint or independent
    std::size_t n_points = 0;
    std::size_t n_free = 0;
    double reduced_chi_square = std::numeric_limits<double>::quiet_NaN();
    /// The weighted sum of squares the sequence started from over the final N − P (ADR-0124): the start and the end
    /// compared on one parameter count.
    double reduced_chi_square_start = std::numeric_limits<double>::quiet_NaN();
    bool start_as_opened = false;  ///< the start is the project's before a magnetic scale was tied
    std::optional<double> rp, rwp, rexp;  ///< fractions, as the fit record keeps them
    double weighted_sum_of_squares = std::numeric_limits<double>::quiet_NaN();
    std::vector<std::string> experiments;
    std::vector<FitSequenceBank> banks;
    std::vector<FitSequenceRelation> relations;
    std::vector<FitSequenceParameter> parameters;
    /// The moment components the fitted magnetic modes set: not fitted themselves, so not in `parameters`.
    std::vector<FitSequenceParameter> moments;
    std::vector<FitSequenceHeld> held;  ///< the project's free parameters a rule kept out of every stage
    std::vector<std::string> undetermined;  ///< the fitted moments and modes the data do not tell, by path
    std::vector<std::string> hints;     ///< what the user can choose to describe the data better
    std::string background_note;        ///< that of the hints on a background the run estimated, or empty
    std::vector<std::string> scale_warnings;  ///< those of the hints a refusal says too
    /// With a selection of the user's the first row is `first_fit`: all of it at once, before any stage.
    std::vector<FitSequenceStageOutcome> stages;
    /// The groups in the order they ran.
    std::vector<const FitSequenceStageOutcome*> in_order() const;
    /// Whether it is of a single crystal, whose factors are R(F²) and wR(F²).
    bool single_crystal() const { return family == FitSequenceFamily::SingleCrystalCw || family == FitSequenceFamily::SingleCrystalTof; }
    /// The step at which a fit that kept the steps before it was handed back: the first of those at its end refused for the
    /// report's reason. Null for none, and when the project was given back whole.
    const FitSequenceStageOutcome* handed_back_at() const;
    std::vector<std::string> relations_added;
    std::optional<FitResultBase> result;  ///< the last accepted fit's own result, when one was accepted
    /// A hand-back that kept nothing: the last fit's agreement, or that of the result given up, as a trial. The project
    /// stays as it was.
    std::optional<FitSequenceTrialAgreement> trial;
    /// Set when the end is higher than the start: with the project given back, why; else a note on the kept result.
    std::optional<FitSequenceRise> rise;
    /// The displacements the kept result has below zero. A run that would be `completed` is `not_physical` with one, and with
    /// any other value or peak width that stays outside its limits.
    std::vector<FitValueWarning> warnings;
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
    /// After a step that is kept: the project as it stands then, with the pattern its fit left. Nothing is calculated for
    /// it, and a step whose pattern is not current is not told.
    std::function<void(const Project&)> on_kept;
    PreambleCallback on_start;  ///< once per run: the starting record of its first fit over the whole scope
    /// Before each fit over the whole scope: how many parameters it frees and holds.
    std::function<void(const FitSequenceCounts&)> on_counts;
};

/// Whether the sequence can fit the project's fitting mode: a single or joint fit, with no scan declared. Checked
/// before any stage; anything else is refused as unsupported_fit_kind.
bool fit_sequence_supports(const Project& project);
/// Why the sequence cannot start for want of data: an experiment `options` selects holds no measured data, whether its
/// linked file is missing or not fetched yet. Empty when every one holds its data.
std::string fit_sequence_missing_data(const Project& project, const FitSequenceOptions& options);

/// What one fit of the sequence starts from: the values, the relations and the parameters it varies.
struct FitSequenceInputs {
    std::string name;                  ///< its group, or `first_fit`, `everything` or `weak_terms`
    std::string kind;                  ///< `first`, `retry`, or `scales`: a fit of these alone, to begin the next from
    std::string mode;                  ///< `single`, `joint` or `independent`
    std::vector<std::string> experiments;  ///< those it fits
    std::set<std::string> free;        ///< paths, those earlier stages keep free included, a tied one left out
    std::shared_ptr<Project> project;  ///< the copy it fits, as the fit finds it
    std::vector<std::string> added{}, subset{};  ///< as its outcome has them, the subset this fit's own
    std::vector<std::string> held{};             ///< what the stage's earlier fits left held
    int number = 0;                    ///< its stage's place among those that ran
    int part = 0;                      ///< its stage's, as its outcome has it
    std::vector<std::string> notes{};  ///< what this fit decides before it starts, a sentence each
};

/// The sequence one stage, or one fit, at a time, so a caller can show each before the next starts. Every fit runs on
/// a copy; `project` is written only when the run finishes, exactly as run_fit_sequence writes it.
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
    /// Runs what is left (the fit of everything and the questions at the end, after every planned stage) and returns the
    /// final report; once finished, returns it again without fitting.
    const FitSequenceReport& finish(Project& project, const FitSequenceCallbacks& callbacks = {});
    /// The report so far: the stages run up to now, and the final figures once finished.
    const FitSequenceReport& report() const;
    /// The report of a run the caller stopped: with the stage whose fit had run, marked stopped at that fit.
    FitSequenceReport stopped_report() const;
    /// The last accepted state, the copy the fits run on; finishing hands it to `project`, after which it is stale.
    const Project& accepted() const;
    /// What the solver of the last fit really began from: every value no relation sets, by path, and those
    /// it varied. Empty when it did not start.
    const std::pair<std::map<std::string, double>, std::set<std::string>>& began() const;
    /// The paths the stages accepted so far keep free.
    const std::set<std::string>& accepted_free() const;
    /// Goes on to the next fit without running it, past the stages that fit nothing. Done when the run has finished.
    void begin();
    /// What the fit the run waits before starts from; none before begin() and once the run has finished.
    std::optional<FitSequenceInputs> next_inputs() const;
    /// Runs that one fit and goes on to the next, across the groups to the end. Returns the outcomes of
    /// what ended with it; none when the same stage has another fit to run.
    std::vector<FitSequenceStageOutcome> run_fit(Project& project, const FitSequenceCallbacks& callbacks = {});
    /// The group it waits in, when that has made a fit already: its row, for a caller that gives the run up here.
    std::optional<FitSequenceStageOutcome> open_row() const;
    /// Whose fit the run waits before; empty when none.
    std::string next_name() const;
    /// The last fit's result, kept or not; null when it gave none.
    std::shared_ptr<const Project> trial() const;
    /// Whether the last fit was not kept, so the accepted state is still the one before it.
    bool rejected() const;
    /// The project is given back after a fit of it was kept, or on a stop. False when no fit was kept: its last trial is
    /// shown and put back like any other.
    bool gave_back_kept() const;
    /// Whether the next fit goes on from that result, with something held.
    bool intermediate() const;
    /// Where an Undo of the last fit goes when that is not the accepted state: to the fit before it, when the next one goes
    /// on from that as the last one cost too much, or to the click of a fit of the scales. Null otherwise.
    std::shared_ptr<const Project> returns() const;

private:
    struct State;
    bool begin_checked(Project& project);
    std::unique_ptr<State> state_;
    std::unique_ptr<State> listed_;  // what the list was made from, when the run began again: its plan stays valid
};

/// Runs the sequence on `project`. A completed sequence or a hand-back leaves the last accepted state on it; a
/// cancellation, a refusal before the first fit or an error leaves it as it was.
FitSequenceReport run_fit_sequence(Project& project, const FitSequenceOptions& options,
                                   const FitSequenceCallbacks& callbacks = {});

/// Writes onto `live` what a fit or a sequence left on `fitted`, the copy it ran on: the relations, the background's
/// rows, type and estimate, every parameter's value, s.u. and free flag, and the fit record. Throws std::logic_error when the two projects do not map.
/// With `publish_patterns` the fitted pattern goes with them; a fitted model without one is refused, or, with
/// `pattern_required` off, taken as it is. `start` is the project before the first fit, for a sequence whose fits were
/// shown on `live`: Undo in the saved project returns to its values. Without it they are those `live` holds.
void adopt_fit_sequence(Project& live, Project& fitted, bool publish_patterns = false, bool pattern_required = true,
                        const Project* start = nullptr);

/// Makes an ended run's report the one of a run stopped before its result was adopted: the rows of its fits stay, the
/// result does not.
void cancel_fit_sequence_report(FitSequenceReport& report);

/// The report as canonical JSON, and as the plain-text table the panel and Python show.
/// Whether the last trial was not kept: the run ended on its Undo with the result before it.
bool fit_sequence_nothing_else(const FitSequenceReport& report);
/// The widths of a finished plain fit, judged on its result over each fitted range as the sequence judges a stage
/// (the owner, 2026-12-18): empty when every Gaussian width squared and Lorentzian width is positive wherever the
/// data is fitted, else one entry per failing experiment, phase and width family: `width_gauss:<paths> bank:<experiment>
/// phase:<id>` or `width_lorentz:<paths> bank:<experiment> phase:<id>` naming the width terms that width reads (the
/// experiment's instrument terms and that phase's own), the negative ones alone when there are any, the experiment and
/// the phase; the paths are empty when no term moved (a cell moved the width); `width:bank:<experiment> phase:<id>` for a
/// width crysta cannot evaluate or that neither family explains; or `check_unavailable:width:<experiment>` when the
/// experiment's reflections or data leave nothing to judge. The experiment and the phase ride on every finding, so a
/// reader loses neither when no path maps to a parameter it shows.
/// Which terms were fitted is the held fit's own list (`marked_by_fit`), never the Free boxes, which are the next fit's.
/// The second form takes the names from the caller, as a refused fit's were admitted.
std::vector<std::string> fit_width_check(Project& fitted);
std::vector<std::string> fit_width_check(Project& fitted, const std::set<std::string>& varied);
/// What `fit_width_check` found on a fitted project, for whom it was asked and the state of the project it holds for.
struct JudgedWidths {
    std::set<std::string> varied;
    std::vector<std::string> found;
    WorkStamps stamps;  ///< of the project that took the fit
};
/// The widths of a fitted copy judged by the fit's own list, on the thread that fitted it: its stamps are the caller's to
/// set. None where its pattern is not calculated, the check fails or `stopped`, asked within the check, says so.
/// `checking` is told when the widths begin to be evaluated.
std::shared_ptr<JudgedWidths> judge_fitted_widths(Project& fitted, const CancelCallback& stopped = {},
                                                  const std::function<void()>& checking = {}) noexcept;
/// `fit_width_check`, answered by `known` where that was found for the same parameters and nothing the check reads has
/// changed since, else judged now.
std::vector<std::string> fit_width_check(Project& fitted, const std::set<std::string>& varied, const JudgedWidths* known);
/// The unique names of the parameters the held fit varied, from the list it wrote, a shared group whole. Empty without
/// a held fit.
std::set<std::string> varied_by_fit(Project& fitted);
/// Of them, those that still have the value the fit gave them: what its marks are for. An edit or a conversion of the
/// value ends the marks and not the list.
std::set<std::string> marked_by_fit(Project& fitted);
/// The terms whose uncertainties may carry marks now: those the fit behind the shown values varied, and the free ones
/// where the project's result has no list.
std::set<std::string> marked_now(Project& shown);
/// The uncertainty the report and the app's table show for a parameter: its own; for a fixed value without one, as a file
/// saves it, that of the fit's list, or of its shared group's row there, while the value is still the fitted one. A free
/// value without one has none, also with the fitted number typed back. `marked` gives `marked_now`, asked only where the
/// list decides.
crysta::Uncertainty table_uncertainty(const Project& shown, const Parameter& parameter, const std::string& unique_name,
                                      const std::function<const std::set<std::string>&()>& marked);
/// Whether the shown result names what its fit varied; false without a fit, for an older file's result and for a scan's
/// dataset, whose results do not say it.
bool names_fitted(const Project& fitted);
/// Whether the shown result is an older file's, which does not say what its fit varied, and the project has peak widths:
/// whether they are the fit's cannot be told before a new one.
bool widths_unjudged(const Project& fitted);
/// The unique names that are free now: what a fit starting now varies.
std::set<std::string> free_parameters(Project& project);
/// The values of a finished fit that are not physical, each as `<kind>:<path>`: `scale` zero or negative, `adp_iso`
/// negative, `occupancy` outside 0 to 1, an isotropic `extinction` negative, or `non_finite`; every one in scope,
/// in the parameters' order, so the app marks each value red and says why (the owner, 2026-12-18).
std::vector<std::string> fit_value_failures(Project& fitted);
/// The isotropic displacements among `varied` (paths or unique names) that are below zero, one entry per parameter.
/// `clearly`: only those further from zero than two of their uncertainties. One that a relation sets from a varied
/// parameter is judged by its own value and uncertainty: named unless it is within two of its uncertainties, and not
/// again when the parameter it follows is named.
std::vector<FitValueWarning> negative_displacements(Project& fitted, const std::set<std::string>& varied,
                                                    bool clearly);
std::string fit_sequence_report_json(const FitSequenceReport& report);
/// Whether `path` is the 2θ or the time offset of an instrument. Auto fit never holds one for being small.
bool zero_offset_path(std::string_view path);
/// The reason of a sequence that was refused and what it says of the magnetic scales, in one line.
std::string fit_sequence_refusal(const FitSequenceReport& report);
std::string fit_sequence_report_text(const FitSequenceReport& report);

namespace fit_sequence_rules {

struct Pair {
    std::string first, second;
    double correlation = 0.0;
    /// One limit of the model the fit ended at depends on both: holding it correlates them, whatever the data say.
    bool one_limit = false;
};

/// The directions a stage tried, in the order of `initial`: those any of its attempts freed as a parameter of its
/// own (`independents`, accumulated over the attempts). A mixed-site peer that follows its owner is left out until
/// a retry makes it the independent one; a direction a retry dropped stays, since an attempt tried it.
std::vector<std::string> tried_directions(const std::vector<std::string>& initial,
                                          const std::vector<std::string>& independents);

/// Sylvester's criterion on a symmetric 3x3 tensor.
bool positive_definite(double t11, double t22, double t33, double t12, double t13, double t23);

}  // namespace fit_sequence_rules

}  // namespace edi

#endif  // EDI_FIT_SEQUENCE_HPP
