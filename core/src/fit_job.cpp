// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_job.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <map>
#include <mutex>
#include <thread>
#include <set>
#include <stdexcept>
#include <tuple>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>
#include <vector>

#include "edi/calculation.hpp"
#include "edi/categories.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/scan.hpp"
#include "edi/selectors.hpp"
#include "edi/threading.hpp"

namespace edi {
namespace {
const char* const kChannel = "fit";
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
    std::map<std::thread::id, FitWorkUnit> work;  // a scan's parallel fits each have their own

    void note_work(const FitWorkProgress& progress) {
        const std::scoped_lock lock(work_mutex);
        work[std::this_thread::get_id()].note(progress, std::chrono::steady_clock::now());
    }
    void end_work() {
        const std::scoped_lock lock(work_mutex);
        work.clear();
    }
    // The calling thread's.
    void end_own_work() {
        const std::scoped_lock lock(work_mutex);
        work.erase(std::this_thread::get_id());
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
    // Owner thread: a sequence's last accepted state goes onto the live project as one fit, under the same rule as a
    // single fit: nothing it depends on was written since the snapshot.
    static void finish_sequence(const std::shared_ptr<State>& self, Outcome& outcome, FitReport& report) {
        report.sequence = outcome.sequence;
        const auto& sequence = *outcome.sequence;
        if (sequence.project_restored || !outcome.fitted) {
            report.status = sequence.status == "cancelled" ? FitStatus::CANCELLED : FitStatus::ERROR;
            report.refusal = sequence.reason.empty() ? sequence.status : sequence.reason;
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
    const std::shared_ptr<State> self = state_;
    state_->ticket = state_->worker.submit(
        kChannel, [self, snapshot, inputs, budget, starts_before = std::move(starts_before)](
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
            }
            const PreambleCallback on_start = [&self, &emit](const FitPreamble& preamble) {
                // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                emit([self, preamble] {
                    if (self->open && self->hooks.started) {
                        self->hooks.started(preamble);
                    }
                });
            };
            const IterationCallback on_iteration = [&self, &emit, &preview](const IterationRecord& record) {
                // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
                emit([self, record] {
                    if (self->open && self->hooks.iterated) {
                        self->hooks.iterated(record);
                    }
                });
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
                if (kind == "parametric") self->end_work();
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
            const std::function<void()> unit_ended = [&self] { self->end_own_work(); };
            {
                const FitWorkCallback unit = [&self, &emit, &finishing, whole,
                                              scan = outcome->scan](const FitWorkProgress& progress) {
                    // A file's fit on its own thread does not tell the end of its statistics.
                    if (scan && progress.stage == FitWorkStage::Statistics) self->end_own_work();
                    else self->note_work(progress);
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
            return [self, outcome] { State::finish(self, *outcome); };
        });
    return true;
}

bool FitJob::start_sequence(FitSequenceOptions options, std::function<void(const FitSequenceStageOutcome&)> stage) {
    if (state_->ticket != 0 || fits_a_scan(state_->live)) {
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
                if (!outcome->sequence->project_restored) snapshot->project.calculate();
                outcome->fitted = std::shared_ptr<Project>(snapshot, &snapshot->project);
            } catch (const std::exception& error) {
                outcome->sequence = std::make_shared<FitSequenceReport>();
                outcome->sequence->reason = std::string("internal_error: ") + error.what();
                outcome->sequence->project_restored = true;
            }
            self->end_work();
            return [self, outcome] { State::finish(self, *outcome); };
        });
    return true;
}

void FitJob::cancel() {
    if (state_->ticket != 0) {
        state_->worker.cancel(state_->ticket);
    }
}

void FitJob::frame_shown() {
    {
        const std::scoped_lock lock(state_->shown_mutex);
        state_->frame_wanted.store(true, std::memory_order_release);
    }
    state_->shown.notify_all();
}

void FitJob::follow(bool on) { state_->following.store(on, std::memory_order_release); }

void FitJob::wait_for_patterns(bool on) { state_->wait_patterns.store(on, std::memory_order_release); }

void FitJob::send_every_pattern(bool on) { state_->every_pattern.store(on, std::memory_order_release); }

bool FitJob::running() const noexcept { return state_->ticket != 0; }

work::Ticket FitJob::ticket() const noexcept { return state_->ticket; }

std::optional<FitWorkProgress> FitJob::long_work(std::chrono::milliseconds at_least) const {
    const std::scoped_lock lock(state_->work_mutex);
    const auto now = std::chrono::steady_clock::now();
    const FitWorkUnit* longest = nullptr;
    for (const auto& [thread, unit] : state_->work) {
        if (unit.running_for(at_least, now) && (longest == nullptr || unit.since() < longest->since())) longest = &unit;
    }
    return longest != nullptr ? longest->running_for(at_least, now) : std::nullopt;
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
