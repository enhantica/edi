// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_job.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <map>
#include <mutex>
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
        inputs.identities.push_back(parameter->fitted.written());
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
    std::function<void()> write_record;           // its results files, written only once the project takes the fit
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
        try {
            // A single or joint fit may leave an experiment that cannot be calculated yet, such as one without its data.
            adopt_fit_sequence(self->live, *outcome.fitted, true, outcome.sequence != nullptr);
        } catch (const std::exception&) {
            return false;
        }
        if (outcome.write_record) write_record(self, std::move(outcome.write_record));
        return true;
    }

    // Owner thread: the results files are written on the worker, so the next job waits for them and two records never
    // cross. One the worker never reaches, as it is closed first, is written when its job is dropped.
    static void write_record(const std::shared_ptr<State>& self, std::function<void()> write) {
        struct Files {
            explicit Files(std::function<void()> writing) : write(std::move(writing)) {}
            ~Files() { run(); }
            Files(const Files&) = delete;
            Files& operator=(const Files&) = delete;
            void run() noexcept {
                try {
                    if (const auto pending = std::exchange(write, {})) pending();
                } catch (...) {  // NOLINT(bugprone-empty-catch): files that cannot be written never undo the fit
                }
            }
            std::function<void()> write;
        };
        const auto files = std::make_shared<Files>(std::move(write));
        if (self->hooks.record_writing) self->hooks.record_writing();
        const auto written = [self] {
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
        } else {
            report.status = adopt(self, outcome) ? report.result->status : FitStatus::SUPERSEDED;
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
            // An unexpected error is not the user's to read: the dialog says what happened, the report keeps it.
            report.refusal = sequence.reason.starts_with("internal_error:")
                                 ? "the standard fit could not finish; the project is unchanged"
                                 : sequence.reason.empty() ? sequence.status : sequence.reason;
        } else if (adopt(self, outcome)) {
            report.result = sequence.result;
            report.status = FitStatus::DONE;
        } else {
            report.status = FitStatus::SUPERSEDED;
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
                outcome->write_record = record_later.take();
            } catch (const std::exception& refusal) {
                outcome->refusal = refusal.what();
            } catch (...) {
                outcome->refusal = "the fit failed";
            }
            self->end_work();
            if (fit_work) self->solver_clock.finish(std::chrono::steady_clock::now());
            if (outcome->scan) outcome->used_starts = starts_used(snapshot->project, starts_before);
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
                if (!outcome->sequence->project_restored) snapshot->project.calculate(DueEstimates::Defer);
                outcome->fitted = std::shared_ptr<Project>(snapshot, &snapshot->project);
                outcome->write_record = record_later.take();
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
