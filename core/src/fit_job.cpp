// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_job.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <map>
#include <mutex>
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
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/scan.hpp"
#include "edi/selectors.hpp"
#include "edi/threading.hpp"
#include "canonical_encoding.hpp"
#include "fit_policy.hpp"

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
struct Outcome {
    WorkStamps stamps;
    FitInputs inputs;
    std::shared_ptr<Project> fitted;
    std::optional<FitResultBase> result;
    std::string refusal;
    bool scan = false;
    std::vector<std::uint64_t> used_starts;  // a scan's, by each edit's own number, however it ended
    std::shared_ptr<FitSequenceReport> sequence;  // a standard fitting sequence's report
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
}  // namespace

// Shared with the job and the deliveries on their way, so a delivery that arrives after the FitJob is
// gone finds `open` false and does nothing.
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
    // A sequence run one stage at a time (begin_sequence): its snapshot, the run on it and what finishing compares.
    struct Steps {
        std::shared_ptr<WorkSnapshot> snapshot;
        // The project as the sequence began, never written: a stage that hands back writes the accepted state into
        // `snapshot`, so the live project is compared with this one.
        std::shared_ptr<const Project> start;
        std::shared_ptr<FitInputs> inputs;
        std::shared_ptr<FitSequenceRun> run;
        // The accepted state after the last stage with its pattern calculated, for show_sequence_stage; and whether
        // a shown stage has written the live project since the sequence began.
        std::shared_ptr<Project> calculated;
        bool shown = false;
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
            // The scan's results are the rows on disk; the template is left as it was.
            report.status = report.result->status;
        } else if (!unchanged_since(self->live, outcome.stamps) ||
                   inputs_of(self->live) != outcome.inputs ||
                   !copy_parameter_states(self->live, *outcome.fitted)) {
            report.status = FitStatus::SUPERSEDED;
        } else {
            // The fitted copy's pattern is the fit's own last calculation, at the values just written: it
            // is published under the stamps the live project has now. The fit's result record goes with it.
            copy_fit_result(self->live, *outcome.fitted);
            publish(self->live, stage_computed(*outcome.fitted, work_stamps(self->live)));
            report.status = report.result->status;
        }
        self->completed = std::move(report);
        if (self->hooks.finished) {
            self->hooks.finished(*self->completed);
        }
    }
    // Owner thread: a Stop that reached the owner before a sequence's delivery wins, even when the sequence had
    // ended and its last pattern was being calculated: nothing it fitted is adopted.
    static void finish_sequence_unless_stopped(const std::shared_ptr<State>& self, const work::CancelToken& token,
                                               Outcome& outcome) {
        if (token.cancelled() && outcome.sequence && !outcome.sequence->project_restored) {
            auto stopped = std::make_shared<FitSequenceReport>(*outcome.sequence);
            stopped->status = "cancelled";
            stopped->reason = "cancelled";
            stopped->project_restored = true;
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
                                 ? "the standard fit could not finish; the project is unchanged"
                                 : sequence.reason.empty() ? sequence.status : sequence.reason;
        } else if (!unchanged_since(self->live, outcome.stamps) || inputs_of(self->live) != outcome.inputs) {
            report.status = FitStatus::SUPERSEDED;
        } else {
            try {
                auto result = sequence.result;
                adopt_fit_sequence(self->live, *outcome.fitted, true);
                report.result = std::move(result);
                report.status = FitStatus::DONE;
            } catch (const std::exception&) {
                report.status = FitStatus::SUPERSEDED;
            }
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
    State::drop_preview(state_);
    if (state_->ticket != 0) {
        state_->worker.cancel(state_->ticket);
    }
}

bool FitJob::start(const Project* scan_template) {
    if (state_->ticket != 0) {
        return false;
    }
    auto snapshot =
        std::make_shared<WorkSnapshot>(snapshot_for_work(scan_template != nullptr ? *scan_template : state_->live));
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
            const PreambleCallback on_start = [&self, &emit](const FitPreamble& preamble) {
                // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                emit([self, preamble] {
                    if (self->open && self->hooks.started) {
                        self->hooks.started(preamble);
                    }
                });
            };
            const IterationCallback on_iteration = [&self, &emit, &preview, fit, offload,
                                                    framed = self->hooks.frame && !outcome->scan](
                                                       const IterationRecord& record) {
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
            const ScanStartCallback on_scan_start = [&self, &emit](const ScanPreamble& preamble) {
                // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                emit([self, told = preamble, now = std::chrono::steady_clock::now()]() mutable {
                    if (self->open && self->hooks.scan_started) {
                        told.started_at = now;
                        self->hooks.scan_started(told);
                    }
                });
            };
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
                        if (last_progress && progress.stage == last_progress->stage &&
                            progress.total == last_progress->total &&
                            progress.done >= last_progress->done) {
                            const bool finished =
                                progress.total != 0 && progress.done == progress.total;
                            if (progress.done == last_progress->done ||
                                (!finished &&
                                 now - last_delivery < std::chrono::milliseconds(100))) {
                                return;
                            }
                        }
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
            } catch (const std::exception& refusal) {
                outcome->refusal = refusal.what();
            } catch (...) {
                outcome->refusal = "the fit failed";
            }
            self->end_work();
            if (fit_work) self->solver_clock.finish(std::chrono::steady_clock::now());
            if (outcome->scan) {
                std::set<std::uint64_t> left;
                for (const auto& row : snapshot->project.sequential_fit.starts) left.insert(row->serial);
                for (const std::uint64_t start : starts_before) {
                    if (!left.contains(start)) outcome->used_starts.push_back(start);
                }
            }
            auto deliver = [self, outcome] { State::finish(self, *outcome); };
            if (!record_later.pending()) return deliver;
            // The fit is shown first; its record (crysta's results files) is written after, still on this worker, so
            // the next job waits for it and two records never cross.
            emit([self] {
                if (self->open && self->hooks.record_writing) self->hooks.record_writing();
            });
            emit(deliver);
            // Written or refused, the hold ends: a record that cannot be written is reported by the writer.
            const auto written = [self, &emit] {
                emit([self] {
                    if (self->open && self->hooks.record_written) self->hooks.record_written();
                });
            };
            try {
                record_later.write();
            } catch (...) {
                written();
                throw;
            }
            written();
            return {};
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

}  // namespace

bool FitJob::start_sequence(FitSequenceOptions options, std::function<void(const FitSequenceStageOutcome&)> stage) {
    if (state_->ticket != 0 || state_->steps || fits_a_scan(state_->live)) {
        return false;
    }
    auto snapshot = std::make_shared<WorkSnapshot>(snapshot_for_work(state_->live));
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
            bool finishing = false;
            const FitWorkScope fit_work([&self](const FitWorkProgress& progress) { self->note_work(progress); },
                                        [&self] { self->end_work(); });
            try {
                const ScopedCores cores(budget);
                outcome->sequence = std::make_shared<FitSequenceReport>(
                    run_fit_sequence(snapshot->project, options, callbacks));
                self->end_work();
                State::send_finishing(self, emit, finishing);
                // The adopted pattern is the fitted values' own calculation, as a single fit publishes its last one.
                if (!outcome->sequence->project_restored && !token.cancelled()) snapshot->project.calculate();
                outcome->fitted = std::shared_ptr<Project>(snapshot, &snapshot->project);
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
    if (state_->ticket != 0 || state_->steps || fits_a_scan(state_->live)) {
        return nullptr;
    }
    State::Steps steps;
    steps.snapshot = std::make_shared<WorkSnapshot>(snapshot_for_work(state_->live));
    steps.start = std::make_shared<const Project>(steps.snapshot->project);
    steps.inputs = std::make_shared<FitInputs>(inputs_of(state_->live));
    steps.run = std::make_shared<FitSequenceRun>(steps.snapshot->project, options);
    state_->steps = std::move(steps);
    return &state_->steps->run->plan();
}

bool FitJob::start_sequence_stage(std::function<void(const FitSequenceStageOutcome&)> stage) {
    if (state_->ticket != 0 || !state_->steps || state_->steps->run->finished() ||
        state_->steps->run->next_stage() >= state_->steps->run->plan().stages.size()) {
        return false;
    }
    const auto steps = *state_->steps;
    const CoresBudget budget = cores_budget_for_mode(fit_kind(steps.snapshot->project));
    const std::shared_ptr<State> self = state_;
    state_->ticket = state_->worker.submit(
        kChannel, [self, steps, budget, stage = std::move(stage)](const work::CancelToken& token,
                                                                  const work::Emit& emit) -> work::Delivery {
            auto outcome = std::make_shared<std::optional<FitSequenceStageOutcome>>();
            std::shared_ptr<Project> calculated;
            {
                const FitWorkScope fit_work([&self](const FitWorkProgress& progress) { self->note_work(progress); },
                                            [&self] { self->end_work(); });
                const auto callbacks = sequence_callbacks(self, token, emit, {});
                try {
                    const ScopedCores cores(budget);
                    *outcome = steps.run->run_stage(steps.snapshot->project, steps.run->next_stage(), callbacks);
                    // The accepted state as the stage left it, its pattern calculated here so the owner can show it.
                    if (!token.cancelled()) {
                        calculated = std::make_shared<Project>(steps.run->accepted());
                        calculated->calculate();
                    }
                } catch (const std::exception& error) {
                    calculated.reset();
                    if (!*outcome) {
                        FitSequenceStageOutcome failed;
                        failed.status = "error";
                        failed.reason = std::string("internal_error: ") + error.what();
                        *outcome = std::move(failed);
                    }
                }
                self->end_work();
            }
            return [self, outcome, stage, run = steps.run, calculated] {
                if (!self->open) return;
                self->ticket = 0;
                if (self->steps && self->steps->run == run) self->steps->calculated = calculated;
                if (stage && *outcome) stage(**outcome);
            };
        });
    return true;
}

bool FitJob::finish_sequence(std::function<void(const FitSequenceStageOutcome&)> stage) {
    if (state_->ticket != 0 || !state_->steps) {
        return false;
    }
    const auto steps = *std::exchange(state_->steps, std::nullopt);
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
            const auto callbacks = sequence_callbacks(self, token, emit, stage);
            bool finishing = false;
            const FitWorkScope fit_work([&self](const FitWorkProgress& progress) { self->note_work(progress); },
                                        [&self] { self->end_work(); });
            try {
                const ScopedCores cores(budget);
                outcome->sequence = std::make_shared<FitSequenceReport>(steps.run->finish(snapshot->project, callbacks));
                self->end_work();
                State::send_finishing(self, emit, finishing);
                // The adopted pattern is the fitted values' own calculation, as a single fit publishes its last one.
                if (!outcome->sequence->project_restored && !token.cancelled()) snapshot->project.calculate();
                outcome->fitted = std::shared_ptr<Project>(snapshot, &snapshot->project);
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

// The values and uncertainties of `from` onto `to`, parameter by parameter: what a shown stage puts on the live
// project, and what an abandoned one takes back. False, with nothing written, when the two walks differ.
bool copy_values(Project& to, Project& from) {
    const std::vector<ParameterEntry> targets = parameter_entries(to);
    const std::vector<ParameterEntry> sources = parameter_entries(from);
    if (targets.size() != sources.size()) return false;
    for (std::size_t i = 0; i < targets.size(); ++i)
        if (targets[i].path != sources[i].path || targets[i].parameter == nullptr || sources[i].parameter == nullptr)
            return false;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        Parameter& target = *targets[i].parameter;
        const Parameter& source = *sources[i].parameter;
        if (target.value.get() != source.value.get()) {
            target.value = source.value.get();
            target.epoch = detail::Epoch();
        }
        if (target.uncertainty.get() != source.uncertainty.get()) target.uncertainty = source.uncertainty.get();
    }
    return true;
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
        if (x.value.get() != y.value.get() || x.uncertainty.get() != y.uncertainty.get() || x.free.get() != y.free.get() ||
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
    // The project the sequence began from, with the caller's own writes made the way it made them.
    Project expected = *state_->steps->start;
    try {
        if (!flags.empty()) Edit::set_free(expected, flags)();
        if (relations) {
            const Project& accepted = state_->steps->run->accepted();
            for (const auto& alias : accepted.aliases)
                if (std::none_of(expected.aliases.begin(), expected.aliases.end(),
                                 [&](const auto& row) { return row->id.value() == alias->id.value(); }))
                    Edit::append_alias(expected, *alias)();
            for (const auto& rule : accepted.constraints) {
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
            if (!copy_values(expected, accepted)) return false;
        }
    } catch (const std::exception&) {
        return false;
    }
    if (!same_fit_values(expected, state_->live)) return false;
    *state_->steps->inputs = inputs_of(state_->live);
    state_->steps->snapshot->stamps = work_stamps(state_->live);
    return true;
}

bool FitJob::abandon_sequence() {
    if (state_->ticket != 0 || !state_->steps) return false;
    if (state_->steps->shown) {
        // The shown values go back to the start's; the caller calculates the pattern again.
        Project start(*state_->steps->start);
        copy_values(state_->live, start);
    }
    state_->steps.reset();
    return true;
}

bool FitJob::show_sequence_stage() {
    if (state_->ticket != 0 || !state_->steps || !state_->steps->calculated) return false;
    Project& live = state_->live;
    const auto calculated = std::exchange(state_->steps->calculated, nullptr);
    if (!copy_values(live, *calculated)) return false;
    publish(live, stage_computed(*calculated, work_stamps(live)));
    state_->steps->shown = true;
    state_->steps->snapshot->stamps = work_stamps(live);
    return true;
}

bool FitJob::sequence_shown() const noexcept { return state_->steps && state_->steps->shown; }

const Project* FitJob::sequence_accepted() const {
    if (!state_->steps || state_->ticket != 0) return nullptr;
    return &state_->steps->run->accepted();
}

const std::set<std::string>* FitJob::sequence_free() const {
    if (!state_->steps || state_->ticket != 0) return nullptr;
    return &state_->steps->run->accepted_free();
}

bool FitJob::sequence_begun() const noexcept { return state_->steps.has_value(); }

bool FitJob::sequence_stopped() const noexcept {
    // Finished, stopped, or with every stage already run (the run skips what it finds nothing to fit in).
    return state_->steps &&
           (state_->steps->run->finished() || state_->steps->run->next_stage() >= state_->steps->run->plan().stages.size());
}

void FitJob::cancel() {
    State::drop_preview(state_);
    if (state_->ticket != 0) {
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
