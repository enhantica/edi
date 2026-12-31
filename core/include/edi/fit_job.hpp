// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_FIT_JOB_HPP
#define EDI_FIT_JOB_HPP

#include <chrono>
#include <cstdint>
#include <functional>
#include <utility>
#include <memory>
#include <mutex>
#include <optional>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "edi/fit_sequence.hpp"
#include "edi/model.hpp"
#include "edi/presentation.hpp"
#include "edi/worker.hpp"

// ADR-0020 §9: a fit on the worker. The fit runs on a snapshot of the project by its fitting mode —
// Project::fit for `single`, Project::fit_joint for `joint`, Project::fit_sequential and fit_independent for the
// scan modes, the entries the CLI's fit takes — and its
// preamble, every accepted iteration and its end arrive on the owner thread as the worker's ordered,
// never-dropped deliveries (work::Emit), the end last. The live project is written once, on the owner
// thread, when the fit ends: the fitted values, uncertainties and fit start, with the pattern the fit's
// own last calculation left, all or nothing. A scan writes its results to `analysis/results.csv` as crysta's
// driver fits each file, and nothing to the live project: the template stays as it was (edi ADR-0017 §19).
// Qt-free; every member runs on the owner thread.

namespace edi {

/// The solver's current work stage, separate from accepted iterations.
enum class FitWorkStage : std::uint8_t {
    Background,
    AutoProbes,
    Jacobian,
    Step,
    Polish,
    Statistics
};

struct FitWorkProgress {
    FitWorkStage stage = FitWorkStage::Step;
    std::size_t done = 0;
    std::size_t total = 0;  ///< Zero means the stage has no count.
};
using FitWorkCallback = std::function<void(const FitWorkProgress&)>;

/// The unit of work the solver is in, from its start to its end: one Jacobian, the step after it, the statistics.
/// Two of one stage in a row are two units, each with its own time.
class FitWorkUnit {
   public:
    using TimePoint = std::chrono::steady_clock::time_point;
    void note(const FitWorkProgress& progress, TimePoint now) {
        // An uncounted linear solve does not tell its end, so it is not named.
        if (progress.total == 0 && (progress.stage == FitWorkStage::Background || progress.stage == FitWorkStage::Polish)) {
            progress_.reset();
            return;
        }
        const bool same = progress_ && progress.stage == progress_->stage && progress.total == progress_->total &&
                          progress.done > progress_->done;
        if (!same) since_ = now;
        progress_ = progress;
        if (progress.total != 0 && progress.done >= progress.total) progress_.reset();  // a counted unit's end
    }
    void end() { progress_.reset(); }
    /// The unit, once it has run for `at_least`.
    std::optional<FitWorkProgress> running_for(std::chrono::milliseconds at_least, TimePoint now) const {
        return progress_ && now - since_ >= at_least ? progress_ : std::nullopt;
    }

   private:
    std::optional<FitWorkProgress> progress_;
    TimePoint since_;
};

/// A thread-safe sample of the joint solver clock (ADR-0045), in milliseconds.
class FitSolverClock {
   public:
    using TimePoint = std::chrono::steady_clock::time_point;
    void reset();
    void start(TimePoint at);
    void finish(TimePoint at);
    std::optional<double> elapsed_ms() const;

   private:
    mutable std::mutex mutex_;
    std::optional<TimePoint> start_;
    std::optional<TimePoint> end_;
};

/// While alive, forwards fit work on the calling thread. The clock, which a joint fit runs, must outlive the scope.
class FitWorkScope {
   public:
    /// `ended` is called when a fit's solver is done.
    explicit FitWorkScope(FitWorkCallback callback, std::function<void()> ended = {});
    FitWorkScope(FitWorkCallback callback, std::function<void()> ended, FitSolverClock& clock);
    ~FitWorkScope();
    FitWorkScope(const FitWorkScope&) = delete;
    FitWorkScope& operator=(const FitWorkScope&) = delete;
    FitWorkScope(FitWorkScope&&) = delete;
    FitWorkScope& operator=(FitWorkScope&&) = delete;

   private:
    struct Held;
    std::unique_ptr<Held> held_;
};

/// A specific typed native refusal; None includes unknown failures.
enum class FitFailureReason : std::uint8_t { None, UnanchoredCwDilation };

// What a fit of a sequence is to it: kept, not kept, or the start of its next fit.
enum class FitTrial : std::uint8_t { None, Kept, Rejected, Intermediate };

// How a fit ended, on the owner thread.
struct FitReport {
    // DONE, MAX_ITER, NO_STEP, NOT_PHYSICAL or CANCELLED: the live project holds the fit's result, a cancelled fit's
    // partial one as crysta returns it, unless `unwritten`. ERROR: the fit was refused or failed, and `refusal` says why.
    // SUPERSEDED: an input was written on the live project while the fit ran. Neither of these two
    // writes anything.
    FitStatus status = FitStatus::ERROR;
    std::string refusal;
    // What the fit returned; absent when it was refused.
    std::optional<FitResultBase> result;
    // A scan: the point starts it used (point, parameter, value), however it ended; the app removes exactly those,
    // so an edit made while it ran is kept.
    std::vector<std::uint64_t> used_starts;  // the pending edits the fit used, by their own numbers
    FitFailureReason reason = FitFailureReason::None;
    // A standard fitting sequence (start_sequence): its report, however it ended. A completed sequence or a hand-back
    // is adopted as one fit (status DONE); a cancelled or refused one writes nothing (status ERROR).
    std::shared_ptr<const FitSequenceReport> sequence;
    // A stopped or failed sequence had shown stages, and the start's values are back; the pattern is the caller's to
    // calculate again.
    bool shown_start_restored = false;
    // A scan's fit result belongs to its saved rows.
    bool scan = false;
    // The peak widths of an adopted fit, judged before it was handed over; none where they were not.
    std::shared_ptr<const JudgedWidths> widths;
    // A stopped fit of experiments fitted apart from the others: the live project is as it was before it (ADR-0081).
    bool unwritten = false;
    bool adopted() const noexcept {
        return !unwritten && (status == FitStatus::DONE || status == FitStatus::MAX_ITER || status == FitStatus::NO_STEP ||
                              status == FitStatus::NOT_PHYSICAL || status == FitStatus::CANCELLED);
    }
};

// One pattern frame of a running fit: each experiment's pattern at one iteration's parameters, in the
// project's experiment order (capture_pattern of a copy the job calculates; `current` is true).
using FitFrame = std::vector<PatternSource>;

struct RelationsUndo;

class FitJob {
   public:
    struct Hooks {
        // Once, before the first iteration: the fit's facts and the pre-fit record.
        std::function<void(const FitPreamble&)> started;
        // Once per accepted iteration, in order.
        std::function<void(const IterationRecord&)> iterated;
        // A frame, between iterations. The job calculates the next one only after `frame_shown`, so a slow
        // owner sees fewer frames and the fit is never queued behind them. Empty: no frames are calculated. A sequence
        // sends one after each step it keeps, the pattern that step's fit left, without waiting for `frame_shown`.
        std::function<void(const FitFrame&)> frame;
        // Once, last: nothing of this fit is delivered afterwards. The report stays owned by
        // this job until its next completed fit or destruction.
        std::function<void(const FitReport&)> finished;
        // The scan hooks follow `finished` so callers that list the first four in order keep their meaning.
        // A scan: once, before its first file, the number of files and the rows results.csv already holds.
        std::function<void(const ScanPreamble&)> scan_started;
        // A Joint fit of a scan: its first round's patterns done and their total, before its first iteration.
        std::function<void(std::size_t done, std::size_t total)> joint_round;
        // A scan: once per file it fitted, after the file's results.csv row is on disk, in order.
        std::function<void(const ScanFileRecord&)> file_completed;
        // The same records, every file fitted since the owner last took them, in order: set, it replaces
        // `file_completed`. Files fitted faster than the owner takes them wait in one delivery, never one each.
        std::function<void(const std::vector<ScanFileRecord>&)> files_completed;
        // A scan while it is followed (`follow`): a file just fitted and its pattern as the fit left it, right after
        // its `file_completed`, in place of the frames a single fit draws. Nothing is calculated for it. The job
        // sends the next only after `frame_shown`, with the next file it fits (edi ADR-0029).
        std::function<void(const std::string& file, const FitFrame&)> file_frame;
        // A parametric fit: the latest accepted iteration's every point, at most every 250 ms and always the last
        // (ADR-0116). Empty: no iterate is built.
        std::function<void(const ParametricIterate&)> parametric_iterate;
        /// Work progress from a joint fit, paced before delivery on the owner thread.
        std::function<void(const FitWorkProgress&)> work_progress;
        // Once, when the last descent is done and the uncertainties, the results or a scan's rows remain.
        std::function<void()> finishing;
        // A fit's record (its results files) is written once the project has taken the fit: `record_writing` comes
        // before the fit's `finished`, `record_written` once the files are in place. A save between them would hold the fitted
        // model with an earlier fit's files.
        std::function<void()> record_writing;
        std::function<void()> record_written;
        // Before `record_written`, why the results table was not replaced: the fit stands.
        std::function<void(const std::string&)> record_problem;
        // A standard fitting sequence: how many parameters its next fit frees and holds, before that fit.
        std::function<void(const FitSequenceCounts&)> sequence_counted;
        // Whether the result of a begun sequence's fit, or of the sequence, has to wait before it is handed over: the
        // user has a dialog open. The job keeps it, still running, until deliver_held. One that was stopped never waits.
        std::function<bool()> sequence_waits;
    };
    // Test instrumentation: production constructs a FitJob without it.
    struct Seams {
        // Worker thread: each time crysta asks whether to stop (between iterations), numbered from 1,
        // before the job's token is read. A test cancels at a chosen iteration from here.
        std::function<void(int)> polled;
    };

    /// The optional nonthrowing checkpoint is called on the fit worker for cancellation.
    FitJob(Project& live, work::Worker& worker, Hooks hooks, Seams seams = {}, CancelCallback checkpoint = {});
    // Cancels a fit in progress; nothing of it is delivered afterwards.
    ~FitJob();
    FitJob(const FitJob&) = delete;
    FitJob& operator=(const FitJob&) = delete;

    // Fits the live project as it is now. False, and nothing starts, while a fit is running. A scan resumes
    // from the rows results.csv holds (crysta's driver); the caller clears them for a fresh run.
    // `scan_template`, for a scan: the template to fit from when the live project shows one of its datasets.
    // `save_patterns` false fits a scan without saving its patterns, whatever its setting says (ADR-0145).
    bool start(const Project* scan_template = nullptr, bool save_patterns = true);
    // Runs the standard fitting sequence (edi ADR-0124) on a snapshot of the live project and adopts its last accepted
    // state once, as a single fit. `stage` is called on the owner thread as each stage ends. False, and nothing starts,
    // while a fit is running or for a scan.
    bool start_sequence(FitSequenceOptions options, std::function<void(const FitSequenceStageOutcome&)> stage = {});
    // The same sequence one stage at a time, so the app can show each stage as a user would run it.
    // begin_sequence plans on a snapshot of the live project and returns the plan; null, and nothing is planned,
    // while a fit is running, a sequence is begun or for a scan. Throws std::invalid_argument as the planner does.
    const FitSequencePlan* begin_sequence(FitSequenceOptions options);
    // Runs the sequence's next fit on the worker, a retry or a closing fit included; `ended` is called on the owner
    // thread when it is over, with the outcomes of the stages that ended with it (none when the same stage has another
    // fit to run), and the job is then idle again. False while a fit is running, with no sequence begun, or once the
    // sequence has finished or was stopped.
    bool start_sequence_fit(std::function<void(const std::vector<FitSequenceStageOutcome>&)> ended);
    // Runs what is left of the begun sequence and adopts it as start_sequence does, ending with `finished`.
    bool finish_sequence(std::function<void(const FitSequenceStageOutcome&)> stage = {});
    // The caller showed the begun sequence on the live project between stages: `flags` are the free flags it set
    // (unique name, value), and `relations` says it added the accepted state's relations. Proves the live project
    // holds exactly the snapshot the fits read with those writes, value for value, then takes its current stamps so
    // finishing still adopts. False, and nothing changes, when anything else differs: a result is never adopted
    // over a project its fits did not read.
    bool rebase_sequence(const std::vector<std::pair<std::string, bool>>& flags, bool relations);
    // What the solver of the begun sequence's last fit really began from: every value no relation sets, by path, and
    // those it varied. Empty while a fit runs or when it did not start.
    std::pair<std::map<std::string, double>, std::set<std::string>> sequence_began() const;
    // Drops a begun sequence between stages. The values shown stages wrote go back to the start's, all but those
    // edited since; with `leave` they stay. False while a stage runs.
    bool abandon_sequence(bool leave = false);
    // Whether a sequence is begun and not yet finished.
    bool sequence_begun() const noexcept;
    // Whether nothing of it is left to run, its closing fits included; and whether it ended stopped, which adopts
    // nothing.
    bool sequence_finished() const noexcept;
    bool sequence_cancelled() const noexcept;
    // Whether the begun sequence gives the project back after it kept a fit, or was stopped or failed. Nothing of its
    // last trial is calculated, shown or applied then.
    bool sequence_given_back() const noexcept;
    // That, or it ended with no fit kept: its last trial is still shown and put back, and nothing is adopted.
    bool sequence_adopts_nothing() const noexcept;
    // The begun sequence's report so far; null as sequence_accepted is.
    const FitSequenceReport* sequence_report() const;
    // The begun sequence's accepted state between stages, the copy its fits run on; null with none begun, while a
    // stage runs, or once the project is given back.
    const Project* sequence_accepted() const;
    // The paths the open sequence's accepted stages keep free; null as sequence_accepted is.
    const std::set<std::string>* sequence_free() const;
    // What its next fit starts from; none while a fit runs and once no fit is left.
    std::optional<FitSequenceInputs> sequence_inputs() const;
    std::optional<FitSequenceStageOutcome> sequence_open_row() const;  // FitSequenceRun::open_row
    /// The report of a sequence given up between two of its fits, with every fit that ended; null when none did.
    std::shared_ptr<FitSequenceReport> sequence_left_report() const;
    // The Undo step that takes the live project back once a fit has ended and the next one starts from before it: to the
    // accepted values, or to the start's where everything selected is tried again. Given once for each fit, however often
    // it is asked for; a value the next fit holds is not in it (sequence_values). Only fields still the sequence's go back. A fit
    // that moved no number but released a relation gets that back. None when the project is there already.
    std::optional<RelationsUndo> sequence_back();
    // What the last fit's result is to the sequence; None with none begun and after a stop or a failure.
    FitTrial sequence_trial() const noexcept;
    // Puts the backgrounds the sequence estimated for experiments that hold none on the live project, fixed, so it has
    // the rows the fits have. They leave with a sequence that is not adopted. False when there are none to add.
    bool show_sequence_background();
    // The independent values the next fit starts from that differ from those on the live project, by path: mostly a term
    // the fit holds, at its value. Whoever shows the sequence sets them in a step of its own. A value the user changed is
    // not among them.
    std::vector<std::pair<std::string, double>> sequence_values() const;
    // The caller shows the begun sequence on the live project (ADR-0124): after a fit, its values and uncertainties
    // and its pattern, calculated on the worker as it ended, go on the live project as any fit's do, a rejected one's
    // included (sequence_back then takes them back), under the stamps it has then; the free flags and the relations stay the caller's to show. False
    // while a stage runs, with none begun, or with nothing new since the last call.
    // A value or uncertainty edited by anyone else since the sequence last wrote it stays: `pattern` is then false,
    // the stage's pattern is not published, and the caller calculates the project's own.
    bool show_sequence_stage(bool* pattern = nullptr);
    // The caller's own edits that show the sequence (a relation sets its dependent): the values (path, false) and
    // uncertainties (path, true) still the sequence's before such an edit, and that they are its own after it.
    std::vector<std::pair<std::string, bool>> sequence_owned() const;
    void sequence_wrote(const std::vector<std::pair<std::string, bool>>& owned);
    // Whether show_sequence_stage wrote the live project since the sequence began: abandon_sequence then puts the
    // start's values and uncertainties back, and the caller calculates its pattern again.
    bool sequence_shown() const noexcept;
    // Hands over the result kept back because sequence_waits said so, unless it still does.
    void deliver_held();
    // Asks a running fit to stop at crysta's next check; it still ends with `finished`.
    void cancel();
    // The owner has shown the last frame: the job may calculate the next.
    void frame_shown();
    // Calculates a single or joint fit's frames on `worker`, a worker of their own, so the fit's thread only sends
    // each iteration's values: the newest values wait while a frame is calculated, older ones are dropped, and a
    // cancel or the fit's end drops what waits. Null (the default), and the single-thread build, calculate each frame
    // on the fit's thread between iterations. Set it while no fit runs.
    void preview_on(work::Worker* worker);
    // Test instrumentation, on the worker of a single, joint or staged fit: `hold` is told the fit's token once the
    // fitting is over and before the widths are judged, `checking` each time that judging begins. None by default; set
    // it while no fit runs.
    void set_width_check_seam(std::function<void(const work::CancelToken&)> hold, std::function<void()> checking);
    // Whether a running scan draws each file it fits (Follow).
    void follow(bool on);
    // Whether a followed scan draws every file ("every pattern", edi ADR-0029): each file's pattern waits, once the
    // file is fitted, until the last one is shown, so a file is fitted while the one before it is drawn. It waits a
    // second at most, so a window that does not draw cannot stall the scan, and never in the single-thread build,
    // whose scan runs on the thread that would draw.
    void wait_for_patterns(bool on);
    // Whether a followed scan sends every file's pattern as it is fitted, never waiting for one to be shown ("every
    // pattern, display catches up", edi ADR-0029): the owner draws them in order at its own pace.
    void send_every_pattern(bool on);
    // From `start` until `finished` has run.
    bool running() const noexcept;
    // The running fit's job on the worker, or 0.
    work::Ticket ticket() const noexcept;
    /// The joint solver's elapsed time, absent until the solver starts.
    std::optional<double> solver_elapsed_ms() const;
    // The solver's current unit of work, once it has itself run for `at_least`.
    std::optional<FitWorkProgress> long_work(std::chrono::milliseconds at_least) const;

   private:
    struct State;
    std::shared_ptr<State> state_;
};

// A system test's view of each scan file as the worker finishes it, before the app hears of it
// (edi_app --test-observer). Null, and never called, outside those tests.
using WorkerFileObserver = void (*)(const std::string& file_name);
void set_worker_file_observer(WorkerFileObserver observer);
// Test instrumentation, the same way: told before each scan file's fit its name and the fitted parameters' start
// values, keyed by results.csv column (crysta's scan file start observer). None by default.
using ScanFileStartObserver = void (*)(const std::string& file,
                                       const std::vector<std::pair<std::string, double>>& starts);
void set_scan_file_start_observer(ScanFileStartObserver observer);

}  // namespace edi

#endif  // EDI_FIT_JOB_HPP
