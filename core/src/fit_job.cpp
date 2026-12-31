// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_job.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <limits>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>
#include <vector>

#include "edi/calculation.hpp"
#include "edi/categories.hpp"
#include "edi/edit.hpp"
#include "edi/fittability.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/scan.hpp"
#include "edi/selectors.hpp"
#include "edi/threading.hpp"
#include "canonical_encoding.hpp"
#include "fit_policy.hpp"
#include "sequence_undo.hpp"

namespace edi {
namespace {
const char* const kChannel = "fit";
const char* const kPreviewChannel = "fit-preview";
std::atomic<WorkerFileObserver> worker_file_observer{nullptr};

// Every input of a fit that the calculation stamps (WorkStamps) do not carry, when the fit was snapshotted.
// The stamps cover what a calculation reads; a fit also reads its free set, the fitting mode, the minimizer
// settings and the banks' joint weights, and its adoption writes each parameter's uncertainty and fit start
// (Undo's capture). So: every parameter's write identities — value, uncertainty, free flag and fit start, an
// equal-value write included, which an admitted-write epoch does not see when it goes round the door — and
// those settings' values. Any difference at the end supersedes the fit.
struct FitInputs {
    std::vector<std::uint64_t> identities;
    std::string settings;
};

FitInputs inputs_of(Project& project) {
    FitInputs inputs;
    for (const Parameter* parameter : project.parameters()) {
        inputs.identities.push_back(parameter->value.written());
        inputs.identities.push_back(parameter->uncertainty.written());
        inputs.identities.push_back(parameter->free.written());
        inputs.identities.push_back(parameter->start_value.written());
        inputs.identities.push_back(parameter->start_uncertainty.written());
    }
    std::ostringstream settings;
    settings.imbue(std::locale::classic());
    settings << std::setprecision(17) << project.fitting_mode << '\x1f' << current_descent_id(project.descent) << '\x1f'
             << project.minimizer_max_iterations << '\x1f' << project.minimizer_chi_square_tolerance << '\x1f'
             << project.minimizer_stop_rules << '\x1f' << project.minimizer_shift_tolerance << '\x1f'
             << project.minimizer_moments_near_zero << '\x1f'
             << (project.minimizer_type.has_value() ? "T" + *project.minimizer_type : std::string("-"));
    for (const auto& experiment : project.experiments) {
        settings << '\x1f' << experiment->dataset_weight;
    }
    inputs.settings = settings.str();
    return inputs;
}

bool operator!=(const FitInputs& a, const FitInputs& b) {
    return a.identities != b.identities || a.settings != b.settings;
}

// What the worker hands back: the fitted copy and what its fit returned, or why there is none.
// The write identities a parameter's value and uncertainty had when the sequence last wrote them (or began): while they
// hold, the field is the sequence's to write; any later write, of an equal value too, makes it someone else's.
struct SequenceWrites {
    std::uint64_t value = 0, uncertainty = 0;
};
std::map<std::string, SequenceWrites> sequence_writes(Project& live);
void write_sequence_values(Project& live, Project& from, std::map<std::string, SequenceWrites>& own,
                           const std::set<std::string>& leaving = {});
// Gives the start of a sequence that is not adopted back: values and uncertainties, the "not set" marks that setting a
// value took away, and the list of fitted names.
void restore_sequence_start(Project& live, Project& start, std::map<std::string, SequenceWrites>& own,
                            const std::set<std::string>& leaving);

// Takes back the estimated backgrounds shown on the live project where nobody has edited them since; `bare` is the
// project without them.
void remove_backgrounds(Project& live, const Project& bare, const std::map<std::string, SequenceWrites>& own);

struct Outcome {
    WorkStamps stamps;
    FitInputs inputs;
    std::shared_ptr<Project> fitted;
    std::optional<FitResultBase> result;
    std::string refusal;
    bool scan = false;
    std::vector<std::uint64_t> used_starts;  // a scan's, by each edit's own number, however it ended
    std::shared_ptr<FitSequenceReport> sequence;  // a standard fitting sequence's report
    std::shared_ptr<const Project> start;  // where a sequence whose stages were shown on the live project began
    std::map<std::string, SequenceWrites> own;  // and which values on it are still the sequence's
    std::set<std::string> rules;                // the constraints the sequence added, which leave with it
    std::shared_ptr<const Project> bare;  // the project before the sequence showed the backgrounds it estimated
    std::shared_ptr<JudgedWidths> widths;  // its peak widths, judged on the worker
    detail::FitRecordLater::Write write_record;  // its results files, written only once the project takes the fit
};


// Worker thread: the project's own fit entry for its mode, as the CLI's fit takes it (edi.Analysis.fit).
FitResultBase fit_by_mode(Project& project, const IterationCallback& on_iteration, const PreambleCallback& on_start,
                          const CancelCallback& should_cancel, const ScanStartCallback& on_scan_start,
                          const FileCompleteCallback& on_file_complete, const FileFittedCallback& on_file_fitted,
                          const ParametricIterateCallback& on_iterate, const CoresBudget& budget) {
    const std::string mode = fit_kind(project);
    const ScopedCores cores(budget);
    if (mode == "single") {
        return project.fit(on_iteration, on_start, should_cancel);
    }
    if (mode == "joint") {
        return project.fit_joint(on_iteration, on_start, should_cancel);
    }
    if (mode == "sequential") {
        return project.fit_sequential({}, {}, on_scan_start, on_file_complete, should_cancel, on_file_fitted);
    }
    if (mode == "independent" && !project.sequential_fit.declared()) {  // each experiment alone (ADR-0081)
        return project.fit_independent(on_iteration, on_start, {}, {}, should_cancel, {});
    }
    if (mode == "independent") {
        return project.fit_independent({}, {}, on_scan_start, on_file_complete, should_cancel, on_file_fitted);
    }
    if (mode == "parametric") {
        return project.fit_parametric(on_iteration, {}, on_scan_start, on_file_complete, should_cancel, on_file_fitted,
                                      on_iterate);
    }
    throw std::invalid_argument("Start fitting runs the single, joint, sequential and independent fitting modes; this "
                                "project's is '" + mode + "'");
}

// Worker thread: `values` (identity path -> value) written onto the preview copy, its symmetry completed
// and its pattern calculated. Empty when a value names no parameter or the calculation refuses.
FitFrame frame_of(Project& preview, const std::map<std::string, double>& values) {
    if (values.empty()) {
        return {};
    }
    std::map<std::string, Parameter*> by_path;
    for (const ParameterEntry& entry : parameter_entries(preview)) {
        by_path.emplace(entry.path, entry.parameter);
    }
    for (const auto& [path, value] : values) {
        const auto found = by_path.find(path);
        if (found == by_path.end() || found->second == nullptr) {
            return {};
        }
        found->second->value = value;
    }
    FitFrame frame;
    try {
        apply_relations(preview);
        preview.calculate();
        frame.reserve(preview.experiments.size());
        for (std::size_t index = 0; index < preview.experiments.size(); ++index) {
            frame.push_back(capture_pattern(preview, index));
        }
    } catch (const std::exception&) {
        return {};
    }
    return frame;
}

// The point starts a scan's fit took with its copy and no longer holds.
std::vector<std::uint64_t> starts_used(const Project& fitted, const std::vector<std::uint64_t>& starts_before) {
    std::vector<std::uint64_t> used;
    std::set<std::uint64_t> left;
    for (const auto& row : fitted.sequential_fit.starts) left.insert(row->serial);
    for (const std::uint64_t start : starts_before) {
        if (!left.contains(start)) used.push_back(start);
    }
    return used;
}

// A joint fit's progress that is not sent on: the same count again, or an unfinished one within 100 ms of the last.
bool repeats_progress(const std::optional<FitWorkProgress>& last_progress, const FitWorkProgress& progress,
                      std::chrono::steady_clock::time_point now,
                      std::chrono::steady_clock::time_point last_delivery) {
    if (last_progress && progress.stage == last_progress->stage && progress.total == last_progress->total &&
        progress.done >= last_progress->done) {
        const bool finished = progress.total != 0 && progress.done == progress.total;
        if (progress.done == last_progress->done ||
            (!finished && now - last_delivery < std::chrono::milliseconds(100))) {
            return true;
        }
    }
    return false;
}
}  // namespace

// Shared with the job and the deliveries on their way, so a delivery that arrives after the FitJob is
// gone finds `open` false and does nothing.
// ", fit " and 32 hexadecimal digits, no two alike: a saved result keeps it, so a reader can tell whose it is.
static std::string new_result_id() {
    std::random_device random;
    std::string id = ", fit ";
    for (int digit = 0; digit < 32; ++digit) id += "0123456789abcdef"[random() % 16];
    return id;
}

struct FitJob::State {
    State(Project& project, work::Worker& runner, Hooks callbacks, Seams injected, CancelCallback checkpoint)
        : live(project), worker(runner), hooks(std::move(callbacks)), seams(std::move(injected)), checkpoint(std::move(checkpoint)) {}

    Project& live;
    work::Worker& worker;
    Hooks hooks;
    Seams seams;
    CancelCallback checkpoint;
    std::optional<FitReport> completed;
    FitSolverClock solver_clock;
    bool open = true;
    work::Ticket ticket = 0;  // the running fit's job, or 0
    // The job a Stop was asked for. The worker forgets a job when its work ends, before its delivery runs here.
    work::Ticket stopped = 0;
    work::Delivery parked;  // a sequence's result kept back while hooks.sequence_waits says so
    // A Stop wins up to the delivery, also while the fit's result was being calculated.
    bool stopped_here(const work::CancelToken& token) const {
        return token.cancelled() || (ticket != 0 && stopped == ticket);
    }
    // Owner thread: a sequence's result, handed over now or kept until deliver_held.
    static void deliver(const std::shared_ptr<State>& self, const work::CancelToken& token, const work::Delivery& result) {
        if (!self->open) return;
        if (!self->stopped_here(token) && self->hooks.sequence_waits && self->hooks.sequence_waits()) {
            self->parked = [self, token, result] { deliver(self, token, result); };
            return;
        }
        result();
    }
    // A sequence run one stage at a time (begin_sequence): its snapshot, the run on it and what finishing compares.
    struct Steps {
        std::shared_ptr<WorkSnapshot> snapshot;
        // The project as the sequence began, never written: a stage that hands back writes the accepted state into
        // `snapshot`, so the live project is compared with this one.
        std::shared_ptr<const Project> start;
        std::shared_ptr<const Project> bare;  // `start` without the estimated backgrounds shown since; null with none
        std::shared_ptr<FitInputs> inputs;
        std::shared_ptr<FitSequenceRun> run;
        // The accepted state after the last stage with its pattern calculated, for show_sequence_stage; and whether
        // a shown stage has written the live project since the sequence began.
        std::shared_ptr<Project> calculated;
        bool shown = false;
        bool rejected = false;  // the last fit was not kept
        bool goes_back = false;  // the next fit starts from before the last one, and no Undo has been offered for that yet
        bool intermediate = false;  // the next fit goes on from its result
        // Writes the results files of the fit the run ended on; filled by the worker.
        std::shared_ptr<detail::FitRecordLater::Write> record = std::make_shared<detail::FitRecordLater::Write>();
        bool pattern = true;    // whether that result has a calculated pattern to show
        std::string failure;   // the closing fits failed unexpectedly: nothing is adopted
        bool stopped = false;  // a Stop reached a stage, after its fit had ended included: nothing more runs
        std::map<std::string, SequenceWrites> own;  // per parameter of the live project
        std::set<std::string> rules;                // the constraints it has added so far, accepted or not
        void note_rules(const Project& project) {
            note_sequence_rules(rules, *start, project);
        }
    };
    std::optional<Steps> steps;
    // Set by the owner when it has shown a frame, cleared by the worker when it emits one.
    std::atomic<bool> frame_wanted{true};
    // A scan draws each file it fits (Follow).
    std::atomic<bool> following{true};
    // A followed scan waits after each file until its pattern is shown (`wait_for_patterns`); the worker sleeps
    // on `shown`, which `frame_shown` signals.
    std::atomic<bool> wait_patterns{false};
    // A followed scan sends every file's pattern and never waits (`send_every_pattern`).
    std::atomic<bool> every_pattern{false};
    std::mutex shown_mutex;
    std::condition_variable shown;
    // The files fitted and not yet taken by the owner, and whether a delivery to take them is on its way: at most one
    // is, however fast the files are fitted.
    std::mutex records_mutex;
    std::vector<ScanFileRecord> records;
    bool records_posted = false;
    // The solver's unit of work, noted by the worker and read by the owner.
    std::mutex work_mutex;
    FitWorkUnit work;
    // Owner thread, when frames are calculated on a worker of their own (`preview_on`): the running fit's preview
    // copy, the newest values not yet calculated, and the preview job on its way (0 when none). Each fit takes a new
    // number, so a frame of an earlier fit is never shown.
    work::Worker* preview_worker = nullptr;
    std::shared_ptr<Project> preview_copy;
    std::optional<std::map<std::string, double>> preview_values;
    work::Ticket preview_ticket = 0;
    std::uint64_t fit_number = 0;

    // Owner thread: the newest values go to the preview worker once the last frame is shown and none is on its way.
    static void request_preview(const std::shared_ptr<State>& self) {
        if (!self->open || self->ticket == 0 || self->preview_worker == nullptr || self->preview_ticket != 0 ||
            !self->preview_copy || !self->preview_values || !self->frame_wanted.load(std::memory_order_acquire)) {
            return;
        }
        auto values = std::move(*self->preview_values);
        self->preview_values.reset();
        const std::uint64_t fit = self->fit_number;
        self->preview_ticket = self->preview_worker->submit(
            kPreviewChannel, [self, copy = self->preview_copy, values = std::move(values), fit](
                                 const work::CancelToken& token, const work::Emit&) -> work::Delivery {
                FitFrame frame = token.cancelled() ? FitFrame{} : frame_of(*copy, values);
                return [self, fit, frame = std::move(frame)] {
                    if (self->fit_number != fit) return;  // dropped with its fit
                    self->preview_ticket = 0;
                    if (self->open && self->ticket != 0 && !frame.empty() && self->hooks.frame) {
                        self->frame_wanted.store(false, std::memory_order_release);
                        self->hooks.frame(frame);
                    }
                    request_preview(self);
                };
            });
    }
    // Owner thread: what waits for the preview worker goes, and a frame on its way is never shown.
    static void drop_preview(const std::shared_ptr<State>& self) {
        if (self->preview_ticket != 0 && self->preview_worker != nullptr) {
            self->preview_worker->cancel(self->preview_ticket);
        }
        self->preview_ticket = 0;
        self->preview_values.reset();
        self->preview_copy.reset();
        ++self->fit_number;
    }

    void note_work(const FitWorkProgress& progress) {
        const std::scoped_lock lock(work_mutex);
        work.note(progress, std::chrono::steady_clock::now());
    }
    void end_work() {
        const std::scoped_lock lock(work_mutex);
        work.end();
    }
    // Worker thread: the owner's `finishing`, once a fit.
    static void send_finishing(const std::shared_ptr<State>& self, const work::Emit& emit, bool& sent) {
        if (std::exchange(sent, true)) return;
        emit([self] {
            if (self->open && self->hooks.finishing) self->hooks.finishing();
        });
    }

    // Worker thread: the fit's start, for the owner's `started`. The callback keeps references to its arguments.
    static PreambleCallback start_sender(const std::shared_ptr<State>& self, const work::Emit& emit) {
        return [&self, &emit](const FitPreamble& preamble) {
            // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
            emit([self, preamble] {
                if (self->open && self->hooks.started) {
                    self->hooks.started(preamble);
                }
            });
        };
    }

    // Worker thread: a scan's start, for the owner's `scan_started`. The callback keeps references to its arguments.
    static ScanStartCallback scan_start_sender(const std::shared_ptr<State>& self, const work::Emit& emit) {
        return [&self, &emit](const ScanPreamble& preamble) {
            // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
            emit([self, told = preamble, now = std::chrono::steady_clock::now()]() mutable {
                if (self->open && self->hooks.scan_started) {
                    told.started_at = now;
                    self->hooks.scan_started(told);
                }
            });
        };
    }

    // Worker thread: an accepted iteration, for the owner's `iterated`, and the frame that follows it. The callback keeps
    // references to `self`, `emit` and `preview`.
    static IterationCallback iteration_sender(const std::shared_ptr<State>& self, const work::Emit& emit,
                                              const std::shared_ptr<Project>& preview, std::uint64_t fit,
                                              bool offload, bool framed) {
        return [&self, &emit, &preview, fit, offload, framed](const IterationRecord& record) {
            // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
            emit([self, record] {
                if (self->open && self->hooks.iterated) {
                    self->hooks.iterated(record);
                }
            });
            if (offload && framed && !record.values.empty()) {
                // NOLINTNEXTLINE(bugprone-exception-escape): as above
                emit([self, values = record.values, fit] {
                    if (self->fit_number != fit) return;
                    self->preview_values = values;  // the newest replaces any still waiting
                    State::request_preview(self);
                });
                return;
            }
            if (preview && self->frame_wanted.load(std::memory_order_acquire)) {
                FitFrame frame = frame_of(*preview, record.values);
                if (!frame.empty()) {
                    self->frame_wanted.store(false, std::memory_order_release);
                    emit([self, frame = std::move(frame)] {
                        if (self->open && self->hooks.frame) {
                            self->hooks.frame(frame);
                        }
                    });
                }
            }
        };
    }

    // Owner thread: the live project takes the fitted copy whole (its values, backgrounds, record and pattern) if nothing
    // the fit depends on was written since the snapshot, and the fit's results files are then written. False leaves the
    // project and the files of the fit before as they are.
    static bool adopt(const std::shared_ptr<State>& self, Outcome& outcome) {
        if (!unchanged_since(self->live, outcome.stamps) || inputs_of(self->live) != outcome.inputs) return false;
        // A standard fit's result carries an id a save keeps, which its card's Report link names.
        if (outcome.sequence && outcome.sequence->result) outcome.fitted->fit_result.message += new_result_id();
        const std::optional<FitResultBase>& result = outcome.sequence ? outcome.sequence->result : outcome.result;
        const bool writes = outcome.write_record && result;
        // Its own files are read once they are written; a fit that writes none leaves those of the fit before.
        outcome.fitted->fit_result.tables = writes ? std::make_shared<FitTables>() : self->live.fit_result.tables;
        try {
            // A single or joint fit may leave an experiment that cannot be calculated yet, such as one without its data.
            adopt_fit_sequence(self->live, *outcome.fitted, true, outcome.sequence != nullptr, outcome.start.get());
        } catch (const std::exception&) {
            return false;
        }
        if (outcome.widths) outcome.widths->stamps = work_stamps(self->live);
        if (writes) {
            write_record(self,
                         [write = std::move(outcome.write_record), ended = *result] { return write(ended, nullptr); });
        }
        return true;
    }

    // Owner thread: the results files are written on the worker, so the next job waits for them and two records never
    // cross. One the worker never reaches, as it is closed first, is written when its job is dropped.
    static void write_record(const std::shared_ptr<State>& self, std::function<std::string()> write) {
        struct Files {
            explicit Files(std::function<std::string()> writing) : write(std::move(writing)) {}
            ~Files() { run(); }
            Files(const Files&) = delete;
            Files& operator=(const Files&) = delete;
            void run() noexcept {
                try {
                    if (const auto pending = std::exchange(write, {})) problem = pending();
                    if (read) tables = read();
                } catch (...) {  // NOLINT(bugprone-empty-catch): files that cannot be written never undo the fit
                }
            }
            std::function<std::string()> write;
            std::function<FitTables()> read;
            FitTables tables;
            std::string problem;
        };
        const auto files = std::make_shared<Files>(std::move(write));
        const std::shared_ptr<FitTables> held = self->live.fit_result.tables;
        files->read = [root = fit_tables_root(self->live)] { return read_fit_tables(root); };
        if (self->hooks.record_writing) self->hooks.record_writing();
        const auto written = [self, files, held] {
            if (held) *held = files->tables;
            if (self->open && self->hooks.record_problem && !files->problem.empty())
                self->hooks.record_problem(files->problem);
            if (self->open && self->hooks.record_written) self->hooks.record_written();
        };
        try {
            self->worker.submit(kChannel, [files, written](const work::CancelToken&, const work::Emit&) -> work::Delivery {
                files->run();
                return written;
            });
        } catch (const std::exception&) {
            files->run();
            written();
        }
    }

    // Experiments fitted on copies of their own, one of several alone or each alone: a stopped fit of them writes nothing
    // back (ADR-0081).
    static bool fits_apart(const Project& project) {
        return single_fit_index(project).has_value() || fit_kind(project) == "independent";
    }
    // Owner thread: the fit has ended. The live project takes its result only if nothing it depends on
    // was written since the snapshot; then the fitted parameters and the fitted pattern, together.
    static void finish(const std::shared_ptr<State>& self, Outcome& outcome) {
        if (!self->open) {
            return;
        }
        drop_preview(self);
        self->ticket = 0;
        FitReport report;
        report.result = std::move(outcome.result);
        report.refusal = std::move(outcome.refusal);
        report.used_starts = std::move(outcome.used_starts);
        report.scan = outcome.scan;
        if (outcome.sequence) {
            finish_sequence(self, outcome, report);
            return;
        }
        if (!report.result.has_value()) {
            report.status = FitStatus::ERROR;
            if (report.refusal.empty()) {
                report.refusal = "the fit failed";
            }
        } else if (report.result->status == FitStatus::ERROR) {
            report.status = FitStatus::ERROR;
            report.refusal = "the fit failed: crysta reported an error";
        } else if (outcome.scan) {
            // The scan's results are the rows on disk; the template is left as it was. It ended as the fit that
            // judges it did, not as its last dataset.
            report.status = report.result->whole().status;
        } else if (report.result->status == FitStatus::CANCELLED && outcome.fitted && fits_apart(*outcome.fitted)) {
            const bool current = unchanged_since(self->live, outcome.stamps) && !(inputs_of(self->live) != outcome.inputs);
            report.status = current ? FitStatus::CANCELLED : FitStatus::SUPERSEDED;
            report.unwritten = true;
        } else {
            report.status = adopt(self, outcome) ? report.result->status : FitStatus::SUPERSEDED;
            if (report.status != FitStatus::SUPERSEDED) report.widths = outcome.widths;
        }
        self->completed = std::move(report);
        if (self->hooks.finished) {
            self->hooks.finished(*self->completed);
        }
    }
    // Set by the owner while no fit runs, called on the worker (set_width_check_seam).
    std::function<void(const work::CancelToken&)> hold_width_check;
    std::function<void()> checking_widths;
    // Worker thread: the fitted copy's widths, unless a Stop ends their judging.
    static void judge_widths(const std::shared_ptr<State>& self, const work::CancelToken& token, Outcome& outcome,
                             Project& fitted) {
        if (self->hold_width_check) self->hold_width_check(token);
        outcome.widths = judge_fitted_widths(fitted, [&token] { return token.cancelled(); }, self->checking_widths);
    }
    // Owner thread: a Stop pressed after the last iteration of a single or joint fit and before its result is taken over.
    // The fit ends as one stopped between iterations does: with the values it reached, as a stopped fit's partial result
    // (ADR-0020), and the results files of the fit before.
    static void finish_unless_stopped(const std::shared_ptr<State>& self, const work::CancelToken& token, Outcome& outcome) {
        if (!self->open) return;
        if (self->stopped_here(token) && outcome.result && outcome.fitted && outcome.result->status != FitStatus::ERROR &&
            outcome.result->status != FitStatus::CANCELLED) {
            FitResultBase& result = *outcome.result;
            result.status = FitStatus::CANCELLED;
            result.converged = false;
            result.stopping_rule = "cancelled";
            result.stopping_value = std::numeric_limits<double>::quiet_NaN();
            result.warnings.clear();
            outcome.write_record = {};
            FitOutcome ended = result;
            if (outcome.fitted->experiments.size() == 1) ended.where = outcome.fitted->fitted_dataset;
            record_outcome(outcome.fitted->fit_result, ended);
        }
        finish(self, outcome);
    }
    // Owner thread: a Stop that reached the owner before a sequence's delivery wins, even when the sequence had
    // ended and its last pattern was being calculated: nothing it fitted is adopted.
    static void finish_sequence_unless_stopped(const std::shared_ptr<State>& self, const work::CancelToken& token,
                                               Outcome& outcome) {
        if (self->stopped_here(token) && outcome.sequence && !outcome.sequence->project_restored) {
            auto stopped = std::make_shared<FitSequenceReport>(*outcome.sequence);
            cancel_fit_sequence_report(*stopped);
            outcome.sequence = std::move(stopped);
            outcome.fitted.reset();
        }
        finish(self, outcome);
    }
    // Owner thread: a sequence's last accepted state goes onto the live project as one fit, under the same rule as a
    // single fit: nothing it depends on was written since the snapshot.
    static void finish_sequence(const std::shared_ptr<State>& self, Outcome& outcome, FitReport& report) {
        report.sequence = outcome.sequence;
        const auto& sequence = *outcome.sequence;
        if (sequence.project_restored || !outcome.fitted) {
            report.status = sequence.status == "cancelled" ? FitStatus::CANCELLED : FitStatus::ERROR;
            // An unexpected error is not the user's to read: the dialog says what happened, the report keeps it.
            report.refusal = sequence.reason.starts_with("internal_error:")
                                 ? "Auto fit could not finish; the project is unchanged"
                                 : sequence.reason.empty() ? sequence.status : sequence.reason;
            // With nothing to fit, why a magnetic scale could not follow its nuclear phase is the reason.
            if (std::ranges::any_of(sequence.held, [](const auto& row) { return row.rule.find(":magnetic_scale_relation_") != std::string::npos || row.rule.ends_with(":no_parent_phase"); }) && sequence.status == "refused")
                report.refusal = fit_sequence_refusal(sequence);
        } else if (adopt(self, outcome)) {
            report.result = sequence.result;
            report.status = FitStatus::DONE;
            report.widths = outcome.widths;
        } else {
            report.status = FitStatus::SUPERSEDED;
        }
        // The shown stages wrote their values on the live project: with nothing adopted the start's go back, all but
        // the ones someone has edited since.
        if (outcome.start && report.status != FitStatus::DONE) {
            Project start(*outcome.start);
            restore_sequence_start(self->live, start, outcome.own, outcome.rules);
            report.shown_start_restored = true;
            if (outcome.bare) remove_backgrounds(self->live, *outcome.bare, outcome.own);
        }
        if (report.status == FitStatus::SUPERSEDED) {
            auto superseded = std::make_shared<FitSequenceReport>();
            superseded->status = "superseded";
            superseded->reason = "project_changed_or_publication_failed";
            superseded->project_restored = true;
            superseded->family = sequence.family;
            report.sequence = std::move(superseded);
        }
        self->completed = std::move(report);
        if (self->hooks.finished) {
            self->hooks.finished(*self->completed);
        }
    }
};


FitJob::FitJob(Project& live, work::Worker& worker, Hooks hooks, Seams seams, CancelCallback checkpoint)
    : state_(std::make_shared<State>(live, worker, std::move(hooks), std::move(seams), std::move(checkpoint))) {}

FitJob::~FitJob() {
    state_->open = false;
    state_->parked = {};
    State::drop_preview(state_);
    if (state_->ticket != 0) {
        state_->worker.cancel(state_->ticket);
    }
}

bool FitJob::start(const Project* scan_template, bool save_patterns) {
    if (state_->ticket != 0) {
        return false;
    }
    auto snapshot =
        std::make_shared<WorkSnapshot>(snapshot_for_work(scan_template != nullptr ? *scan_template : state_->live));
    if (!save_patterns) snapshot->project.sequential_fit.save_patterns = false;
    // The point starts the fit takes with its copy, to tell afterwards which it used.
    std::vector<std::uint64_t> starts_before;
    for (const auto& row : snapshot->project.sequential_fit.starts) starts_before.push_back(row->serial);
    auto inputs = std::make_shared<FitInputs>(inputs_of(state_->live));
    // The cores are the preference's and the mode's when the fit is asked for (edi ADR-0116 decision 11).
    const CoresBudget budget = cores_budget_for_mode(fit_kind(snapshot->project));
    state_->solver_clock.reset();
    state_->frame_wanted.store(true, std::memory_order_release);
    State::drop_preview(state_);
    const std::uint64_t fit = state_->fit_number;
#if EDI_WORKER_OWNER_THREAD
    const bool offload = false;  // one thread: the frame is calculated between iterations, as it always was
#else
    const bool offload = state_->preview_worker != nullptr;
#endif
    const std::shared_ptr<State> self = state_;
    state_->ticket = state_->worker.submit(
        kChannel, [self, snapshot, inputs, budget, starts_before = std::move(starts_before), fit, offload](
                      const work::CancelToken& token, const work::Emit& emit) -> work::Delivery {
            auto outcome = std::make_shared<Outcome>();
            outcome->stamps = snapshot->stamps;
            outcome->inputs = *inputs;
            outcome->scan = fits_a_scan(snapshot->project);
            // A single or joint fit's frames are drawn on a second copy, so the fit's own copy is touched by the
            // fit alone. A scan's frame is the pattern crysta's fit left for the file (edi ADR-0029).
            std::shared_ptr<Project> preview;
            if (self->hooks.frame && !outcome->scan) {
                preview = std::make_shared<Project>(snapshot->project);
                if (offload) {
                    // The copy goes to the owner, which hands it to the preview worker; this thread no longer reads it.
                    emit([self, preview, fit] {
                        if (self->fit_number == fit) self->preview_copy = preview;
                    });
                    preview.reset();
                }
            }
            const PreambleCallback on_start = State::start_sender(self, emit);
            const IterationCallback on_iteration =
                State::iteration_sender(self, emit, preview, fit, offload, self->hooks.frame && !outcome->scan);
            const ScanStartCallback on_scan_start = State::scan_start_sender(self, emit);
            // A followed file's pattern waits here for its completion event, and goes right after it.
            std::optional<std::pair<std::string, FitFrame>> file_frame;
            FileFittedCallback on_file_fitted;
            if (self->hooks.file_frame && outcome->scan) {
                on_file_fitted = [&self, &file_frame, &token](const std::string& file,
                                                              const std::function<FitFrame()>& pattern) {
                    if (!self->following.load(std::memory_order_acquire)) {
                        return;
                    }
                    if (self->every_pattern.load(std::memory_order_acquire)) {
                        try {
                            file_frame.emplace(file, pattern());
                        } catch (const std::exception&) {
                            file_frame.reset();
                        }
                        return;
                    }
#if !EDI_WORKER_OWNER_THREAD
                    if (self->wait_patterns.load(std::memory_order_acquire)) {
                        // Every pattern: this file was fitted while the last one was drawn; its pattern waits here
                        // until the last one is shown, or a second (edi ADR-0029).
                        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                        std::unique_lock lock(self->shown_mutex);
                        while (!self->frame_wanted.load(std::memory_order_acquire) && !token.cancelled() &&
                               std::chrono::steady_clock::now() < deadline) {
                            self->shown.wait_for(lock, std::chrono::milliseconds(20));
                        }
                    }
#endif
                    if (!self->frame_wanted.load(std::memory_order_acquire)) {
                        return;
                    }
                    try {
                        file_frame.emplace(file, pattern());
                    } catch (const std::exception&) {
                        file_frame.reset();
                    }
                };
            }
            const std::string kind = fit_kind(snapshot->project);
            bool finishing = false;
            const FileCompleteCallback on_file_complete = [&](const ScanFileRecord& record) {
                // A Joint fit of a scan writes its rows once its iterations are done.
                self->end_work();
                if (kind == "parametric") State::send_finishing(self, emit, finishing);
                if (const auto observe = worker_file_observer.load(std::memory_order_acquire)) {
                    observe(record.file_name);
                }
                bool post = false;
                {
                    const std::lock_guard lock(self->records_mutex);
                    self->records.push_back(record);
                    self->records.back().completed_at = std::chrono::steady_clock::now();
                    post = !std::exchange(self->records_posted, true);
                }
                // One delivery takes every record queued by the time it runs; a frame sent after a record is
                // delivered after it, as the delivery that holds the record was queued first.
                // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                if (post) emit([self] {
                    std::vector<ScanFileRecord> taken;
                    {
                        const std::lock_guard lock(self->records_mutex);
                        taken.swap(self->records);
                        self->records_posted = false;
                    }
                    if (!self->open) return;
                    if (self->hooks.files_completed) {
                        self->hooks.files_completed(taken);
                        return;
                    }
                    for (const ScanFileRecord& taken_record : taken) {
                        if (!self->open || !self->hooks.file_completed) return;
                        self->hooks.file_completed(taken_record);
                    }
                });
                if (file_frame && file_frame->first == record.file_name) {
                    self->frame_wanted.store(false, std::memory_order_release);
                    emit([self, file = std::move(file_frame->first), frame = std::move(file_frame->second)] {
                        if (self->open && self->hooks.file_frame) {
                            self->hooks.file_frame(file, frame);
                        }
                    });
                }
                file_frame.reset();
            };
            int polls = 0;
            const CancelCallback should_cancel = [&self, &token, &polls] {
                ++polls;
                if (self->seams.polled) {
                    self->seams.polled(polls);
                }
                return token.cancelled() || (self->checkpoint && self->checkpoint());
            };
            // A parametric fit's iterates reach the owner at most every 250 ms; the one held back is sent at the end, so
            // the last is always shown (ADR-0116).
            std::optional<ParametricIterate> held_iterate;
            auto sent_at = std::chrono::steady_clock::time_point{};
            const auto send_iterate = [&self, &emit](ParametricIterate iterate) {
                // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                emit([self, iterate = std::move(iterate)] {
                    if (self->open && self->hooks.parametric_iterate) {
                        self->hooks.parametric_iterate(iterate);
                    }
                });
            };
            ParametricIterateCallback on_iterate;
            if (self->hooks.parametric_iterate) {
                on_iterate = [&held_iterate, &sent_at, &send_iterate](const ParametricIterate& iterate) {
                    const auto now = std::chrono::steady_clock::now();
                    if (now - sent_at >= std::chrono::milliseconds(250)) {
                        sent_at = now;
                        held_iterate.reset();
                        send_iterate(iterate);
                    } else {
                        held_iterate = iterate;
                    }
                };
            }
            std::optional<JointRoundScope> round;
            if (self->hooks.joint_round) {
                round.emplace([&self, &emit](std::size_t done, std::size_t total) {
                    self->end_work();
                    emit([self, done, total] {
                        if (self->open && self->hooks.joint_round) {
                            self->hooks.joint_round(done, total);
                        }
                    });
                });
            }
            std::optional<FitWorkProgress> last_progress;
            std::chrono::steady_clock::time_point last_delivery;
            std::optional<FitWorkScope> fit_work;
            const bool whole = kind == "single" || kind == "joint";  // one descent: its statistics end it
            const std::function<void()> unit_ended = [&self] { self->end_work(); };
            // A scan fitted in parallel shows its file count alone: no one worker's stage tells where the fit is.
            if (!outcome->scan || (kind != "parametric" && kind != "independent")) {
                const FitWorkCallback unit = [&self, &emit, &finishing, whole](const FitWorkProgress& progress) {
                    self->note_work(progress);
                    if (whole && progress.stage == FitWorkStage::Statistics)
                        State::send_finishing(self, emit, finishing);
                };
                if (kind != "joint") fit_work.emplace(unit, unit_ended);
                else fit_work.emplace(
                    [&, unit](const FitWorkProgress& progress) {
                        unit(progress);
                        if (!self->hooks.work_progress) return;
                        const auto now = std::chrono::steady_clock::now();
                        if (repeats_progress(last_progress, progress, now, last_delivery)) return;
                        last_progress = progress;
                        last_delivery = now;
                        emit([self, progress] {
                            if (self->open && self->hooks.work_progress)
                                self->hooks.work_progress(progress);
                        });
                    },
                    unit_ended, self->solver_clock);
            }
            detail::FitRecordLater record_later;
            try {
                outcome->result = fit_by_mode(snapshot->project, on_iteration, on_start, should_cancel, on_scan_start,
                                              on_file_complete, on_file_fitted, on_iterate, budget);
                self->end_work();
                State::send_finishing(self, emit, finishing);
                if (held_iterate && !token.cancelled()) {  // a cancelled fit's views return to the published results
                    send_iterate(std::move(*held_iterate));
                }
                outcome->fitted = std::shared_ptr<Project>(snapshot, &snapshot->project);
                if (whole && !outcome->scan) State::judge_widths(self, token, *outcome, snapshot->project);
                outcome->write_record = record_later.take();
            } catch (const std::exception& refusal) {
                outcome->refusal = refusal.what();
            } catch (...) {
                outcome->refusal = "the fit failed";
            }
            self->end_work();
            if (fit_work) self->solver_clock.finish(std::chrono::steady_clock::now());
            if (outcome->scan) outcome->used_starts = starts_used(snapshot->project, starts_before);
            if (whole && !outcome->scan) return [self, outcome, token] { State::finish_unless_stopped(self, token, *outcome); };
            return [self, outcome] { State::finish(self, *outcome); };
        });
    return true;
}

namespace {

// The worker's callbacks for a sequence's fits: iterations, cancellation and each stage's end, sent to the owner.
template <typename Self>
FitSequenceCallbacks sequence_callbacks(const Self& self, const work::CancelToken& token, const work::Emit& emit,
                                        const std::function<void(const FitSequenceStageOutcome&)>& stage) {
    FitSequenceCallbacks callbacks;
    callbacks.on_iteration = [self, &emit](const IterationRecord& record) {
        // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
        emit([self, record] {
            if (self->open && self->hooks.iterated) self->hooks.iterated(record);
        });
    };
    // The start over the whole scope, once per run: the status bar's before.
    callbacks.on_start = [self, &emit](const FitPreamble& preamble) {
        // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
        emit([self, preamble] {
            if (self->open && self->hooks.started) self->hooks.started(preamble);
        });
    };
    // What each shown fit frees and holds, sent while it runs.
    callbacks.on_counts = [self, &emit](const FitSequenceCounts& counts) {
        // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
        emit([self, counts] {
            if (self->open && self->hooks.sequence_counted) self->hooks.sequence_counted(counts);
        });
    };
    callbacks.should_cancel = [self, &token] { return token.cancelled() || (self->checkpoint && self->checkpoint()); };
    callbacks.on_stage = [self, &emit, stage](const FitSequenceStageOutcome& done) {
        self->end_work();  // what follows a stage's fit is not its last unit
        if (stage) {
            // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
            emit([self, stage, done] {
                if (self->open) stage(done);
            });
        }
    };
    return callbacks;
}

// The snapshot a sequence runs on. Its patterns are those of the live project's last calculation, so what is current there
// is current in it, and the run need not calculate it again.
std::shared_ptr<WorkSnapshot> sequence_snapshot(const Project& live) {
    auto snapshot = std::make_shared<WorkSnapshot>(snapshot_for_work(live));
    std::vector<bool> current;
    for (const auto& experiment : live.experiments) current.push_back(experiment->computed_current());
    if (std::ranges::find(current, true) != current.end()) mark_calculation_current(snapshot->project, current, {});
    return snapshot;
}

}  // namespace

bool FitJob::start_sequence(FitSequenceOptions options, std::function<void(const FitSequenceStageOutcome&)> stage) {
    if (state_->ticket != 0 || state_->steps || fits_a_scan(state_->live)) {
        return false;
    }
    auto snapshot = sequence_snapshot(state_->live);
    auto inputs = std::make_shared<FitInputs>(inputs_of(state_->live));
    const CoresBudget budget = cores_budget_for_mode(fit_kind(snapshot->project));
    state_->solver_clock.reset();
    const std::shared_ptr<State> self = state_;
    state_->ticket = state_->worker.submit(
        kChannel, [self, snapshot, inputs, budget, options = std::move(options), stage = std::move(stage)](
                      const work::CancelToken& token, const work::Emit& emit) -> work::Delivery {
            auto outcome = std::make_shared<Outcome>();
            outcome->stamps = snapshot->stamps;
            outcome->inputs = *inputs;
            FitSequenceCallbacks callbacks;
            callbacks.on_iteration = [&self, &emit](const IterationRecord& record) {
                // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                emit([self, record] {
                    if (self->open && self->hooks.iterated) self->hooks.iterated(record);
                });
            };
            // The sequence reports its start once, over the whole scope, so the status bar's before and current are
            // the whole sequence's.
            callbacks.on_start = [&self, &emit](const FitPreamble& preamble) {
                // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                emit([self, preamble] {
                    if (self->open && self->hooks.started) self->hooks.started(preamble);
                });
            };
            callbacks.on_counts = [&self, &emit](const FitSequenceCounts& counts) {
                // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                emit([self, counts] {
                    if (self->open && self->hooks.sequence_counted) self->hooks.sequence_counted(counts);
                });
            };
            callbacks.should_cancel = [&self, &token] { return token.cancelled() || (self->checkpoint && self->checkpoint()); };
            callbacks.on_stage = [&self, &emit, &stage](const FitSequenceStageOutcome& done) {
                self->end_work();  // what follows a stage's fit is not its last unit
                if (stage) {
                    // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                    emit([self, stage, done] {
                        if (self->open) stage(done);
                    });
                }
            };
            // The chart follows the kept steps, each with the pattern its own fit left (the owner, 2026-12-26). The owner
            // draws the newest one it has when it comes to it, so the run never waits for the chart.
            if (self->hooks.frame)
                callbacks.on_kept = [&self, &emit](const Project& kept) {
                    FitFrame frame;
                    frame.reserve(kept.experiments.size());
                    for (std::size_t index = 0; index < kept.experiments.size(); ++index) frame.push_back(capture_pattern(kept, index));
                    // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                    emit([self, frame = std::move(frame)] {
                        if (self->open && self->hooks.frame) self->hooks.frame(frame);
                    });
                };
            bool finishing = false;
            const FitWorkScope fit_work([&self](const FitWorkProgress& progress) { self->note_work(progress); },
                                        [&self] { self->end_work(); });
            detail::FitRecordLater record_later;
            try {
                const ScopedCores cores(budget);
                outcome->sequence = std::make_shared<FitSequenceReport>(
                    run_fit_sequence(snapshot->project, options, callbacks));
                self->end_work();
                State::send_finishing(self, emit, finishing);
                // The adopted pattern is the fitted values' own calculation, as a single fit publishes its last one; an
                // experiment outside the fit keeps its background.
                if (!outcome->sequence->project_restored && !token.cancelled()) {
                    snapshot->project.calculate(DueEstimates::Defer);
                    State::judge_widths(self, token, *outcome, snapshot->project);
                }
                outcome->fitted = std::shared_ptr<Project>(snapshot, &snapshot->project);
                outcome->write_record = record_later.take();
            } catch (const std::exception& error) {
                outcome->sequence = std::make_shared<FitSequenceReport>();
                outcome->sequence->reason = std::string("internal_error: ") + error.what();
                outcome->sequence->project_restored = true;
            }
            self->end_work();
            return [self, outcome, token] { State::finish_sequence_unless_stopped(self, token, *outcome); };
        });
    return true;
}

const FitSequencePlan* FitJob::begin_sequence(FitSequenceOptions options) {
    options.shown = true;
    if (state_->ticket != 0 || state_->steps || fits_a_scan(state_->live)) {
        return nullptr;
    }
    State::Steps steps;
    steps.snapshot = sequence_snapshot(state_->live);
    steps.start = std::make_shared<const Project>(steps.snapshot->project);
    steps.inputs = std::make_shared<FitInputs>(inputs_of(state_->live));
    steps.run = std::make_shared<FitSequenceRun>(steps.snapshot->project, options);
    steps.own = sequence_writes(state_->live);
    steps.run->begin();
    state_->steps = std::move(steps);
    return &state_->steps->run->plan();
}

bool FitJob::start_sequence_fit(std::function<void(const std::vector<FitSequenceStageOutcome>&)> ended) {
    if (state_->ticket != 0 || !state_->steps || state_->steps->stopped || state_->steps->run->finished()) return false;
    const auto steps = *state_->steps;
    const CoresBudget budget = cores_budget_for_mode(fit_kind(steps.snapshot->project));
    const std::shared_ptr<State> self = state_;
    state_->ticket = state_->worker.submit(
        kChannel, [self, steps, budget, ended = std::move(ended)](const work::CancelToken& token,
                                                                  const work::Emit& emit) -> work::Delivery {
            auto outcomes = std::make_shared<std::vector<FitSequenceStageOutcome>>();
            std::string failure;
            std::shared_ptr<Project> calculated;
            std::string name;
            bool rejected = false, intermediate = false, goes_back = false;
            bool pattern = true;
            {
                const FitWorkScope fit_work([&self](const FitWorkProgress& progress) { self->note_work(progress); },
                                            [&self] { self->end_work(); });
                auto callbacks = sequence_callbacks(self, token, emit, {});
                // A fit that ends the run keeps the record of the fit it ended on here.
                detail::FitRecordLater record_later;
                try {
                    const ScopedCores cores(budget);
                    name = steps.run->next_name();
                    *outcomes = steps.run->run_fit(steps.snapshot->project, callbacks);
                    if (auto kept = record_later.take()) *steps.record = std::move(kept);
                    // What the fit left, kept or not, its pattern calculated here so the owner can show it as any
                    // fit's. One that left nothing changes nothing on screen: going back is the caller's Undo.
                    // Neither does a run that gives the project back after it kept a fit.
                    const bool given_back = steps.run->gave_back_kept();
                    const auto trial = given_back ? nullptr : steps.run->trial();
                    rejected = !given_back && steps.run->rejected();
                    intermediate = !given_back && steps.run->intermediate();
                    // A second try of everything selected starts over, whatever came of the first.
                    goes_back = rejected || (!given_back && steps.run->next_name() == "first_fit" && !intermediate);
                    if (trial && (rejected || intermediate) && !token.cancelled()) {
                        calculated = std::make_shared<Project>(*trial);
                        // Values no pattern can be calculated from, a negative width for one, are shown without it.
                        try {
                            calculated->calculate();
                        } catch (const std::exception&) {
                            pattern = false;
                        }
                    }
                    if (trial && !rejected && !intermediate && !token.cancelled()) {
                        calculated = std::make_shared<Project>(steps.run->accepted());
                        calculated->calculate();
                    }
                } catch (const std::exception& error) {
                    calculated.reset();
                    failure = std::string("internal_error: ") + error.what();
                    FitSequenceStageOutcome failed;
                    failed.name = name;
                    failed.status = "error";
                    failed.reason = failure;
                    outcomes->push_back(std::move(failed));
                }
                self->end_work();
            }
            const work::Delivery result = [self, outcomes, ended, run = steps.run, calculated, rejected, intermediate, goes_back, pattern, name, token, failure] {
                // A stopped stage ends stopped: none of it is shown and the sequence does not go on.
                const bool stopped = self->stopped_here(token);
                self->ticket = 0;
                if (stopped) {
                    FitSequenceStageOutcome last;
                    last.name = name;
                    if (!outcomes->empty()) last = outcomes->back();
                    // As the report has it: with the fits of the group that ended before the stopped one.
                    if (auto rows = run->stopped_report().stages; !rows.empty() && rows.back().status == "cancelled") last = std::move(rows.back());
                    last.status = last.reason = "cancelled";
                    last.accepted.clear();
                    outcomes->assign(1, last);
                }
                if (self->steps && self->steps->run == run) {
                    self->steps->calculated = stopped ? nullptr : calculated;
                    self->steps->rejected = rejected && !stopped;
                    self->steps->intermediate = intermediate && !stopped;
                    self->steps->goes_back = goes_back && !stopped;
                    self->steps->pattern = pattern;
                    self->steps->stopped = self->steps->stopped || stopped;
                    self->steps->failure = failure;
                }
                if (ended) ended(*outcomes);
            };
            return [self, token, result] { State::deliver(self, token, result); };
        });
    return true;
}

bool FitJob::finish_sequence(std::function<void(const FitSequenceStageOutcome&)> stage) {
    if (state_->ticket != 0 || !state_->steps) {
        return false;
    }
    const auto steps = std::move(*state_->steps);
    state_->steps.reset();
    const CoresBudget budget = cores_budget_for_mode(fit_kind(steps.snapshot->project));
    state_->solver_clock.reset();
    const std::shared_ptr<State> self = state_;
    state_->ticket = state_->worker.submit(
        kChannel, [self, steps, budget, stage = std::move(stage)](const work::CancelToken& token,
                                                                  const work::Emit& emit) -> work::Delivery {
            const auto& snapshot = steps.snapshot;
            auto outcome = std::make_shared<Outcome>();
            outcome->stamps = snapshot->stamps;
            outcome->inputs = *steps.inputs;
            if (steps.shown) {
                outcome->start = steps.start;
                outcome->own = steps.own;
                outcome->rules = steps.rules;
                outcome->bare = steps.bare;
            }
            auto callbacks = sequence_callbacks(self, token, emit, stage);
            bool finishing = false;
            const FitWorkScope fit_work([&self](const FitWorkProgress& progress) { self->note_work(progress); },
                                        [&self] { self->end_work(); });
            detail::FitRecordLater record_later;
            try {
                const ScopedCores cores(budget);
                if (steps.stopped || !steps.failure.empty()) {
                    outcome->sequence = std::make_shared<FitSequenceReport>(steps.stopped ? steps.run->stopped_report() : steps.run->report());
                    outcome->sequence->status = steps.stopped ? "cancelled" : "refused";
                    outcome->sequence->reason = steps.stopped ? "cancelled" : steps.failure;
                    outcome->sequence->project_restored = true;
                } else {
                    outcome->sequence = std::make_shared<FitSequenceReport>(steps.run->finish(snapshot->project, callbacks));
                }
                outcome->write_record = record_later.take();
                if (!outcome->write_record) outcome->write_record = std::exchange(*steps.record, {});
                self->end_work();
                State::send_finishing(self, emit, finishing);
                // The adopted pattern is the fitted values' own calculation, as a single fit publishes its last one; an
                // experiment outside the fit keeps its background.
                if (!outcome->sequence->project_restored && !token.cancelled()) {
                    snapshot->project.calculate(DueEstimates::Defer);
                    State::judge_widths(self, token, *outcome, snapshot->project);
                }
                outcome->fitted = std::shared_ptr<Project>(snapshot, &snapshot->project);
            } catch (const std::exception& error) {
                outcome->sequence = std::make_shared<FitSequenceReport>();
                outcome->sequence->reason = std::string("internal_error: ") + error.what();
                outcome->sequence->project_restored = true;
            }
            self->end_work();
            const work::Delivery result = [self, outcome, token] { State::finish_sequence_unless_stopped(self, token, *outcome); };
            return [self, token, result] { State::deliver(self, token, result); };
        });
    return true;
}

namespace {
// Which reflections a single crystal's fit uses and counts: no calculation input, so calculation_values leaves it out.
auto reflection_selection(const ExperimentBase& experiment) {
    std::vector<std::tuple<std::string, int, int, int>> excluded;
    for (const auto& row : experiment.excluded_reflections)
        excluded.emplace_back(row->id.value(), row->index_h.get(), row->index_k.get(), row->index_l.get());
    return std::tuple{experiment.reflns_merge, experiment.reflns_absences, experiment.reflns_threshold_sigma,
                      experiment.reflns_threshold_basis, std::move(excluded)};
}

// The measured observations a fit is weighed against, as bytes so a NaN sigma compares equal to itself. Neither
// calculation_values nor the selection holds them.
std::string measured_values(const ExperimentBase& experiment) {
    std::string out;
    const auto put = [&out](const std::vector<double>& column) {
        const std::size_t size = column.size();
        out.append(reinterpret_cast<const char*>(&size), sizeof size);
        out.append(reinterpret_cast<const char*>(column.data()), size * sizeof(double));
    };
    if (experiment.reflections) {
        out += 'R';
        put(experiment.reflections->intensity_meas.get());
        put(experiment.reflections->intensity_meas_su.get());
    }
    if (experiment.data) {
        const auto& data = *experiment.data;
        out += data.two_theta.get() ? 'T' : data.time_of_flight.get() ? 'F' : 'P';
        if (data.two_theta.get()) put(*data.two_theta.get());
        if (data.time_of_flight.get()) put(*data.time_of_flight.get());
        put(data.intensity_meas.get());
        put(data.intensity_meas_su.get());
    }
    return out;
}

std::map<std::string, SequenceWrites> sequence_writes(Project& live) {
    std::map<std::string, SequenceWrites> own;
    for (const auto& entry : parameter_entries(live))
        if (entry.parameter) own[entry.path] = {entry.parameter->value.written(), entry.parameter->uncertainty.written()};
    return own;
}

SequenceFields still_owned(const Parameter& live, const SequenceWrites& own) {
    const bool dependent = live.dependence != Dependence::Independent;
    return {dependent || live.value.written() == own.value, dependent || live.uncertainty.written() == own.uncertainty};
}

// The values and uncertainties of `from`, onto the live project, field by field: what
// a shown stage puts there, and what one that is not adopted takes back. Only a field still the sequence's is written,
// and it stays the sequence's; one written by anyone else since keeps what it holds, and what a relation calculates
// from such a value follows it, the relations `leaving` with the sequence aside. A row added or removed by someone else
// stays so; the rest go on.
void write_sequence_values(Project& live, Project& from, std::map<std::string, SequenceWrites>& own,
                           const std::set<std::string>& leaving) {
    const std::vector<ParameterEntry> targets = parameter_entries(live);
    const auto sources = parameters_by_path(from);
    // An automatic background the sequence writes is the background now, as after a fit or its Undo (ADR-0040), or the
    // next calculation reads it as edited by hand.
    const auto estimated = recorded_backgrounds(live);
    const auto record_backgrounds = [&estimated] {
        for (ExperimentBase* experiment : estimated) record_fitted_background(*experiment);
    };
    bool edited = false;
    for (const ParameterEntry& entry : targets) {
        const auto found = sources.find(entry.path);
        const auto held = own.find(entry.path);
        if (!entry.parameter || found == sources.end() || held == own.end()) continue;
        Parameter& target = *entry.parameter;
        const Parameter& source = *found->second;
        const SequenceFields fields = still_owned(target, held->second);
        edited = edited || !fields.value;
        if (fields.value) {
            if (target.value.get() != source.value.get() || target.given != source.given) {
                target.value = source.value.get();
                target.given = source.given;
                target.epoch = detail::Epoch();
            }
            held->second.value = target.value.written();
        }
        if (fields.uncertainty) {
            if (target.uncertainty.get() != source.uncertainty.get()) target.uncertainty = source.uncertainty.get();
            held->second.uncertainty = target.uncertainty.written();
        }
    }
    record_backgrounds();
    if (!edited) return;
    try {
        Project settled(live);
        std::vector<std::shared_ptr<ParameterConstraint>> staying;
        for (const auto& rule : live.constraints)
            if (!leaving.contains(std::string(rule->id.value()))) staying.push_back(std::make_shared<ParameterConstraint>(*rule));
        settled.constraints.assign(std::move(staying));
        refresh_relations(settled);
        complete_relations(settled);
        const std::vector<ParameterEntry> followed = parameter_entries(settled);
        for (std::size_t i = 0; i < targets.size() && i < followed.size(); ++i) {
            const Parameter& source = *followed[i].parameter;
            Parameter& target = *targets[i].parameter;
            if (source.dependence == Dependence::Independent || target.value.get() == source.value.get()) continue;
            target.value = source.value.get();
            target.given = source.given;
            target.epoch = detail::Epoch();
            if (const auto held = own.find(targets[i].path); held != own.end()) held->second.value = target.value.written();
        }
        record_backgrounds();
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the caller's calculation says what is wrong
    }
}

void restore_sequence_start(Project& live, Project& start, std::map<std::string, SequenceWrites>& own,
                            const std::set<std::string>& leaving) {
    write_sequence_values(live, start, own, leaving);
    const auto before = parameters_by_path(start);
    for (const auto& entry : parameter_entries(live)) {
        const auto was = before.find(entry.path);
        const auto held = own.find(entry.path);
        if (entry.parameter && was != before.end() && held != own.end() && still_owned(*entry.parameter, held->second).value)
            entry.parameter->placeholder = was->second->placeholder;
    }
    live.fit_result.shown_fitted_names = start.fit_result.shown_fitted_names;
}

// The list of the fit whose values the live project shows now: the marks of its uncertainties go by it.
void show_fitted_names(Project& live, const Project& shown) {
    std::vector<std::string> names;
    for (const auto& row : shown.fit_result.members) names.push_back(std::string(row->unique_name.value()));
    live.fit_result.shown_fitted_names = std::move(names);
}

bool lacks_background(const ExperimentBase& to, const ExperimentBase& from) {
    return to.background.size() != from.background.size() || to.background_terms.size() != from.background_terms.size();
}

void copy_background(ExperimentBase& to, const ExperimentBase& from) {
    to.background = from.background;
    to.background_terms = from.background_terms;
    to.background_origin = from.background_origin;
    to.background_x_min = from.background_x_min;
    to.background_x_max = from.background_x_max;
    to.background_estimate_inputs = from.background_estimate_inputs;
    to.background_estimate_points = from.background_estimate_points;
}

bool is_background_of(const ParameterEntry& entry, const Project& project, const ExperimentBase& experiment) {
    return entry.parameter && entry.category == "background" &&
           (entry.block_name == experiment.name.value() || project.experiments.size() == 1);
}

// The backgrounds `from` has and `to` lacks, held fixed. False when it lacks none.
bool add_backgrounds(Project& to, const Project& from) {
    if (to.experiments.size() != from.experiments.size()) return false;
    bool added = false;
    for (std::size_t i = 0; i < to.experiments.size(); ++i) {
        auto& target = *to.experiments[i];
        if (!lacks_background(target, *from.experiments[i])) continue;
        copy_background(target, *from.experiments[i]);
        for (const auto& entry : parameter_entries(to))
            if (is_background_of(entry, to, target)) entry.parameter->free = false;
        added = true;
    }
    if (added && !to.aliases.empty()) refresh_relations(to);
    return added;
}

void remove_backgrounds(Project& live, const Project& bare, const std::map<std::string, SequenceWrites>& own) {
    if (live.experiments.size() != bare.experiments.size()) return;
    bool removed = false;
    for (std::size_t i = 0; i < live.experiments.size(); ++i) {
        auto& target = *live.experiments[i];
        if (!lacks_background(target, *bare.experiments[i])) continue;
        const auto entries = parameter_entries(live);
        if (std::any_of(entries.begin(), entries.end(), [&](const auto& entry) {
                if (!is_background_of(entry, live, target)) return false;
                const auto held = own.find(entry.path);
                return held == own.end() || entry.parameter->value.written() != held->second.value;
            }))
            continue;
        copy_background(target, *bare.experiments[i]);
        removed = true;
    }
    if (removed && !live.aliases.empty()) refresh_relations(live);
}

// `from`'s values and uncertainties on a copy, all of them.
void copy_values(Project& to, Project& from) {
    auto all = sequence_writes(to);
    write_sequence_values(to, from, all);
}

// Two projects hold the same values for everything a fit reads or adopts over: each parameter's value, uncertainty,
// free flag and start, the fit settings, the relations, each experiment's calculation, measured observations and
// reflection selection, and each structure.
bool same_fit_values(Project& a, Project& b) {
    const auto left = a.parameters(), right = b.parameters();
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        const Parameter& x = *left[i];
        const Parameter& y = *right[i];
        if (x.value.get() != y.value.get() || x.uncertainty.get() != y.uncertainty.get() ||
            x.free.get() != y.free.get() ||
            x.start_value.get() != y.start_value.get() || x.start_uncertainty.get() != y.start_uncertainty.get())
            return false;
    }
    if (inputs_of(a).settings != inputs_of(b).settings ||
        detail::relation_values(a.aliases, a.constraints) != detail::relation_values(b.aliases, b.constraints) ||
        a.experiments.size() != b.experiments.size() || a.structures.size() != b.structures.size())
        return false;
    for (std::size_t i = 0; i < a.experiments.size(); ++i)
        if (detail::calculation_values(a.structures, *a.experiments[i]) != detail::calculation_values(b.structures, *b.experiments[i]) ||
            reflection_selection(*a.experiments[i]) != reflection_selection(*b.experiments[i]) ||
            measured_values(*a.experiments[i]) != measured_values(*b.experiments[i]))
            return false;
    for (std::size_t i = 0; i < a.structures.size(); ++i)
        if (detail::conversion_text(*a.structures[i]) != detail::conversion_text(*b.structures[i])) return false;
    return true;
}
}  // namespace

bool FitJob::rebase_sequence(const std::vector<std::pair<std::string, bool>>& flags, bool relations) {
    if (state_->ticket != 0 || !state_->steps) return false;
    // A stopped or failed sequence adopts nothing, so there is nothing to prove.
    if (sequence_adopts_nothing()) {
        *state_->steps->inputs = inputs_of(state_->live);
        state_->steps->snapshot->stamps = work_stamps(state_->live);
        return true;
    }
    // The project the sequence began from, with the caller's own writes made the way it made them.
    Project expected = *state_->steps->start;
    try {
        if (!flags.empty()) Edit::set_free(expected, flags)();
        if (relations) {
            const Project& accepted = state_->steps->run->accepted();
            // In the order the live project shows them: the stages may have added them in another than the fit kept.
            const auto shown_order = [](const auto& rows, const auto& live) {
                std::vector<std::decay_t<decltype(*rows.begin())>> out(rows.begin(), rows.end());
                const auto place = [&](const auto& row) {
                    return std::find_if(live.begin(), live.end(), [&](const auto& item) { return item->id.value() == row->id.value(); }) -
                           live.begin();
                };
                std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) { return place(a) < place(b); });
                return out;
            };
            for (const auto& alias : shown_order(accepted.aliases, state_->live.aliases))
                if (std::none_of(expected.aliases.begin(), expected.aliases.end(),
                                 [&](const auto& row) { return row->id.value() == alias->id.value(); }))
                    Edit::append_alias(expected, *alias)();
            for (const auto& rule : shown_order(accepted.constraints, state_->live.constraints)) {
                const auto row = std::find_if(expected.constraints.begin(), expected.constraints.end(),
                                              [&](const auto& item) { return item->id.value() == rule->id.value(); });
                if (row == expected.constraints.end()) Edit::constraint_append(expected, *rule)();
                else if ((*row)->enabled.get() != rule->enabled.get()) (*row)->enabled = rule->enabled.get();  // a tie released
            }
        }
        complete_relations(expected);
        // The shown stages wrote the accepted values on the live project: they are the sequence's own.
        if (state_->steps->shown) {
            Project accepted(state_->steps->run->accepted());
            copy_values(expected, accepted);
            // A relation shown or taken back since the last stage may have recalculated one of the sequence's own.
            write_sequence_values(state_->live, accepted, state_->steps->own);
            show_fitted_names(state_->live, accepted);
        }
    } catch (const std::exception&) {
        return false;
    }
    if (!same_fit_values(expected, state_->live)) return false;
    *state_->steps->inputs = inputs_of(state_->live);
    state_->steps->snapshot->stamps = work_stamps(state_->live);
    return true;
}

std::pair<std::map<std::string, double>, std::set<std::string>> FitJob::sequence_began() const {
    if (state_->ticket != 0 || !state_->steps) return {};
    return state_->steps->run->began();
}

bool FitJob::abandon_sequence(bool leave) {
    if (state_->ticket != 0 || !state_->steps) return false;
    if (state_->steps->shown && !leave) {
        // The shown values go back to the start's; the caller calculates the pattern again.
        Project start(*state_->steps->start);
        restore_sequence_start(state_->live, start, state_->steps->own, state_->steps->rules);
        if (state_->steps->bare) remove_backgrounds(state_->live, *state_->steps->bare, state_->steps->own);
    }
    state_->steps.reset();
    return true;
}

std::optional<RelationsUndo> FitJob::sequence_back() {
    if (!state_->steps || state_->ticket != 0 || sequence_given_back()) return std::nullopt;
    // One Undo for each fit that goes back, however often the steps before its click ask.
    if (!std::exchange(state_->steps->goes_back, false)) return std::nullopt;
    const auto& run = *state_->steps->run;
    const bool rejected = state_->steps->rejected;
    // The Undo takes back values and relations only: the boxes stay as the trial had them, so changing them is
    // always the visible re-selection before the next Fit.
    const auto owned = [&own = state_->steps->own](const ParameterEntry& entry) {
        const auto held = own.find(entry.path);
        return held == own.end() ? SequenceFields{} : still_owned(*entry.parameter, held->second);
    };
    // One that cost more than the fit before it goes back to that one. What the next fit holds instead is a step of its own.
    if (const auto before = run.returns()) {
        Project back(*before);
        return sequence_undo(state_->live, back, {}, rejected, owned);
    }
    Project kept(run.accepted());
    // The first fit of everything selected starts from the project's own start: back there at once, one Undo.
    if (run.next_name() != "first_fit") return sequence_undo(state_->live, kept, state_->steps->rules, rejected, owned);
    const auto inputs = run.next_inputs();
    if (!inputs) return std::nullopt;  // never so: a fit that has a name has its inputs
    // A value that fit holds is a step of its own too, the project's first value included.
    const auto shown = parameters_by_path(kept);
    for (const auto& [path, parameter] : parameters_by_path(*inputs->project)) {
        const auto before = shown.find(path);
        if (inputs->free.contains(path) || parameter->dependence != Dependence::Independent || before == shown.end() ||
            (parameter->value.get() == before->second->value.get() && parameter->given == before->second->given))
            continue;
        parameter->value = before->second->value.get();
        parameter->given = before->second->given;
        parameter->uncertainty = before->second->uncertainty.get();
    }
    return sequence_undo(state_->live, *inputs->project, {}, rejected, owned);
}

bool FitJob::show_sequence_background() {
    if (state_->ticket != 0 || !state_->steps || state_->steps->bare || state_->steps->run->finished()) return false;
    const Project& estimated = state_->steps->run->accepted();
    auto start = std::make_shared<Project>(*state_->steps->start);
    if (!add_backgrounds(*start, estimated) || !add_backgrounds(state_->live, estimated)) return false;
    state_->steps->bare = std::exchange(state_->steps->start, std::move(start));
    // The new rows are the sequence's own; every other field keeps whoever wrote it.
    for (const auto& entry : parameter_entries(state_->live))
        if (entry.parameter && entry.category == "background")
            for (std::size_t i = 0; i < state_->live.experiments.size(); ++i)
                if (const auto& shown = *state_->live.experiments[i];
                    is_background_of(entry, state_->live, shown) && lacks_background(shown, *state_->steps->bare->experiments[i]))
                    state_->steps->own[entry.path] = {entry.parameter->value.written(), entry.parameter->uncertainty.written()};
    state_->steps->shown = true;
    state_->steps->snapshot->stamps = work_stamps(state_->live);
    return true;
}

std::vector<std::pair<std::string, double>> FitJob::sequence_values() const {
    std::vector<std::pair<std::string, double>> values;
    if (state_->ticket != 0 || !state_->steps || sequence_given_back()) return values;
    const auto& run = *state_->steps->run;
    const auto inputs = run.next_inputs();
    // With no fit left, the way from the click of a last fit of the scales to what the sequence kept.
    if (!inputs && !(run.finished() && run.returns())) return values;
    Project kept(inputs ? *inputs->project : run.accepted());
    const auto wanted = parameters_by_path(kept);
    for (const auto& entry : parameter_entries(state_->live)) {
        const auto held = state_->steps->own.find(entry.path);
        const auto to = wanted.find(entry.path);
        if (entry.parameter && to != wanted.end() && held != state_->steps->own.end() &&
            entry.parameter->dependence == Dependence::Independent && still_owned(*entry.parameter, held->second).value &&
            entry.parameter->value.get() != to->second->value.get())
            values.emplace_back(entry.path, to->second->value.get());
    }
    return values;
}

bool FitJob::show_sequence_stage(bool* pattern) {
    if (state_->ticket != 0 || !state_->steps || !state_->steps->calculated) return false;
    Project& live = state_->live;
    const auto calculated = std::exchange(state_->steps->calculated, nullptr);
    state_->steps->note_rules(*calculated);
    write_sequence_values(live, *calculated, state_->steps->own);
    show_fitted_names(live, *calculated);
    // The stage's pattern belongs to the accepted state: with an edit on the project it is not the project's pattern.
    bool same = state_->steps->pattern && live.experiments.size() == calculated->experiments.size();
    for (std::size_t i = 0; same && i < live.experiments.size(); ++i)
        same = detail::calculation_values(live.structures, *live.experiments[i]) ==
               detail::calculation_values(calculated->structures, *calculated->experiments[i]);
    if (same) {
        const auto owned = sequence_owned();
        publish(live, stage_computed(*calculated, work_stamps(live)));
        sequence_wrote(owned);
    }
    if (pattern) *pattern = same;
    state_->steps->shown = true;
    state_->steps->snapshot->stamps = work_stamps(live);
    return true;
}

std::vector<std::pair<std::string, bool>> FitJob::sequence_owned() const {
    std::vector<std::pair<std::string, bool>> owned;
    if (!state_->steps) return owned;
    for (const auto& entry : parameter_entries(state_->live)) {
        const auto held = state_->steps->own.find(entry.path);
        if (!entry.parameter || held == state_->steps->own.end()) continue;
        if (entry.parameter->value.written() == held->second.value) owned.emplace_back(entry.path, false);
        if (entry.parameter->uncertainty.written() == held->second.uncertainty) owned.emplace_back(entry.path, true);
    }
    return owned;
}

void FitJob::sequence_wrote(const std::vector<std::pair<std::string, bool>>& owned) {
    if (!state_->steps) return;
    const auto now = sequence_writes(state_->live);
    for (const auto& [path, uncertainty] : owned) {
        const auto at = now.find(path);
        const auto held = state_->steps->own.find(path);
        if (at == now.end() || held == state_->steps->own.end()) continue;
        if (uncertainty) held->second.uncertainty = at->second.uncertainty;
        else held->second.value = at->second.value;
    }
}

std::optional<FitSequenceStageOutcome> FitJob::sequence_open_row() const {
    return state_->steps && state_->ticket == 0 && !state_->steps->stopped ? state_->steps->run->open_row() : std::nullopt;
}

std::shared_ptr<FitSequenceReport> FitJob::sequence_left_report() const {
    if (!state_->steps || state_->ticket != 0) return nullptr;
    const auto& run = *state_->steps->run;
    auto report = std::make_shared<FitSequenceReport>(state_->steps->stopped ? run.stopped_report() : run.report());
    if (auto open = sequence_open_row()) report->stages.push_back(std::move(*open));
    if (std::ranges::none_of(report->stages, [](const auto& row) { return !row.fits.empty(); })) return nullptr;
    cancel_fit_sequence_report(*report);
    return report;
}

std::optional<FitSequenceInputs> FitJob::sequence_inputs() const {
    if (!state_->steps || state_->ticket != 0) return std::nullopt;
    auto inputs = state_->steps->run->next_inputs();
    if (inputs) state_->steps->note_rules(*inputs->project);
    return inputs;
}

bool FitJob::sequence_shown() const noexcept { return state_->steps && state_->steps->shown; }

FitTrial FitJob::sequence_trial() const noexcept {
    if (!state_->steps || sequence_given_back()) return FitTrial::None;
    // It ended without a fit.
    if (!state_->steps->rejected && !state_->steps->intermediate && !state_->steps->run->trial()) return FitTrial::None;
    return state_->steps->intermediate ? FitTrial::Intermediate : state_->steps->rejected ? FitTrial::Rejected : FitTrial::Kept;
}

const FitSequenceReport* FitJob::sequence_report() const {
    if (!state_->steps || state_->ticket != 0) return nullptr;
    return &state_->steps->run->report();
}

const Project* FitJob::sequence_accepted() const {
    if (!state_->steps || state_->ticket != 0 || sequence_given_back()) return nullptr;
    return &state_->steps->run->accepted();
}

const std::set<std::string>* FitJob::sequence_free() const {
    if (!state_->steps || state_->ticket != 0 || sequence_given_back()) return nullptr;
    return &state_->steps->run->accepted_free();
}

bool FitJob::sequence_begun() const noexcept { return state_->steps.has_value(); }

bool FitJob::sequence_finished() const noexcept {
    return state_->steps && (state_->steps->stopped || !state_->steps->failure.empty() || state_->steps->run->finished());
}

bool FitJob::sequence_cancelled() const noexcept {
    return state_->steps && (state_->steps->stopped || state_->steps->run->report().status == "cancelled");
}

bool FitJob::sequence_given_back() const noexcept {
    if (!state_->steps) return false;
    // While a fit runs, the run and its report are the worker's.
    return state_->steps->stopped || !state_->steps->failure.empty() ||
           (state_->ticket == 0 && state_->steps->run->gave_back_kept());
}

bool FitJob::sequence_adopts_nothing() const noexcept {
    return sequence_given_back() ||
           (state_->steps && state_->ticket == 0 && state_->steps->run->report().project_restored);
}

void FitJob::deliver_held() {
    if (const auto result = std::exchange(state_->parked, {})) result();
}

void FitJob::cancel() {
    State::drop_preview(state_);
    if (state_->ticket != 0) {
        state_->stopped = state_->ticket;
        state_->worker.cancel(state_->ticket);
    }
}

void FitJob::preview_on(work::Worker* worker) { state_->preview_worker = worker; }

void FitJob::frame_shown() {
    {
        const std::scoped_lock lock(state_->shown_mutex);
        state_->frame_wanted.store(true, std::memory_order_release);
    }
    state_->shown.notify_all();
    State::request_preview(state_);
}

void FitJob::set_width_check_seam(std::function<void(const work::CancelToken&)> hold, std::function<void()> checking) {
    state_->hold_width_check = std::move(hold);
    state_->checking_widths = std::move(checking);
}

void FitJob::follow(bool on) { state_->following.store(on, std::memory_order_release); }

void FitJob::wait_for_patterns(bool on) { state_->wait_patterns.store(on, std::memory_order_release); }

void FitJob::send_every_pattern(bool on) { state_->every_pattern.store(on, std::memory_order_release); }

bool FitJob::running() const noexcept { return state_->ticket != 0; }

work::Ticket FitJob::ticket() const noexcept { return state_->ticket; }

std::optional<FitWorkProgress> FitJob::long_work(std::chrono::milliseconds at_least) const {
    const std::scoped_lock lock(state_->work_mutex);
    return state_->work.running_for(at_least, std::chrono::steady_clock::now());
}

std::optional<double> FitJob::solver_elapsed_ms() const {
    return state_->solver_clock.elapsed_ms();
}

void FitSolverClock::reset() {
    const std::scoped_lock lock(mutex_);
    start_.reset();
    end_.reset();
}

void FitSolverClock::start(TimePoint at) {
    const std::scoped_lock lock(mutex_);
    start_ = at;
    end_.reset();
}

void FitSolverClock::finish(TimePoint at) {
    const std::scoped_lock lock(mutex_);
    if (start_ && !end_) end_ = at;
}

std::optional<double> FitSolverClock::elapsed_ms() const {
    const std::scoped_lock lock(mutex_);
    if (!start_) return std::nullopt;
    const auto at = end_ ? *end_ : std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(at - *start_).count();
}

void set_worker_file_observer(WorkerFileObserver observer) {
    worker_file_observer.store(observer, std::memory_order_release);
}

}  // namespace edi
