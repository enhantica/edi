// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_FIT_VIEW_MODEL_HPP
#define EDI_APP_FIT_VIEW_MODEL_HPP

#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#if EDI_UI_INSTRUMENTATION
#include <QJsonObject>
#endif
#include <QObject>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
#include <cstdint>
#include <deque>
#include <exception>
#include <chrono>
#include <memory>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "edi/background_estimate.hpp"
#include "edi/fit_job.hpp"
#include "edi/fit_notes.hpp"
#include "edi/fit_reading.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/history.hpp"
#include "edi/model.hpp"
#include "edi/scan.hpp"
#include "edi/worker.hpp"
#include "row_table_model.hpp"
#include "time_left.hpp"

namespace edi_app {

class ParameterItem;
class ProjectViewModel;

// How a recorded fit ended, as the outcome key the app draws (FitOutcomes.qml): "success", "maxIterations",
// "noStep", "notPhysical", "stopped", "superseded", "bestState" or "failed"; empty when the project holds no result.
QString recorded_outcome(const edi::FitReading& fit);
// Whether an outcome is a fit's result: converged or ended at a limit. Not fitted, stopped, skipped, superseded, failed,
// refused or not applied is none.
bool dataset_fitted(const QString& outcome);

// The last fit's results, as diffraction-lib's "Least-squares fit results" table: roles
// `icon` (a font icon), `metric`, `value` and `outcome` (the outcome key on the Overall status row, else
// empty), from the fit's final result.
// What a scan's results say about the run as a whole: the files, those fitted, converged and not, the χ² range,
// the run's outcome (its own Failed or Stopped, else the worst file's) and its time (negative: not known).
struct ScanSummary {
    // A parametric fit (ADR-0116): one fit of every pattern, shown with its one outcome, its iterations, its data
    // points and its joint χ², never as files converged or failed.
    bool parametric = false;
    bool cut_row = false;  // the last row of the results is incomplete, so its file has no result
    bool reason_lost = false;  // the notes do not say why a file was refused
    QString iterations;
    std::optional<int> data_points;
    std::optional<int> free_parameters;
    QString joint_chi;
    int files = 0;
    int fitted = 0;
    int ok = 0;
    int failed = 0;
    int skipped = 0;             // files with no intensity above zero or whose fit could not start
    long long negative_points = 0;  // rows skipped for an intensity at or below zero without an uncertainty, over every file
    // Every completed file: a fitted one has a results row, a skipped one none (crysta writes no row for it).
    int processed() const { return fitted + skipped; }
    int changed = 0;  // files whose data changed since their fit, in none of the counts above: the next fit fits them
    int held() const { return processed() + changed; }  // what there are results of
    double chi_min = 0.0;
    double chi_max = 0.0;
    // The profile factors' ranges over the fitted files (each bank's, for a series of several), from this session's
    // runs; none for rows read back from an earlier one.
    bool factors = false;
    double rp_min = 0.0, rp_max = 0.0, rwp_min = 0.0, rwp_max = 0.0;
    double seconds = -1.0;
    QString outcome;
    int patterns_saved = 0;  // CSV files the last fit wrote in analysis/patterns
};

// One column of the agreement factors: `factor` (its name in Qt rich text, with the subscript), `structure` (the
// structure's name, empty for a profile factor), `place` (the structure's colour place, -1 for none) and `reason` (why
// the factor is "—" for its structure: a Le Bail or Pawley structure's intensities are extracted, edi ADR-0114; empty
// otherwise). QML reads a list of them as an array (edi ADR-0030).
struct AgreementColumn {
    Q_GADGET
    QML_VALUE_TYPE(agreementColumn)
    Q_PROPERTY(QString factor MEMBER factor CONSTANT)
    Q_PROPERTY(QString structure MEMBER structure CONSTANT)
    Q_PROPERTY(int place MEMBER place CONSTANT)
    Q_PROPERTY(QString reason MEMBER reason CONSTANT)

   public:
    QString factor;
    QString structure;
    int place = -1;
    QString reason;
    bool operator==(const AgreementColumn&) const = default;
};

// The agreement factors of the fit the project records (edi ADR-0045): one row per dataset, after an "All datasets"
// row when there are several, and one column per factor: Rp, Rwp, Rexp, cRp, cRwp, then R_Bragg and R_F for each
// linked structure. Roles `label`, `place` (the experiment's colour place, -1 for the global row) and `values` (the
// columns' texts, in per cent; empty where a factor is not defined for the row).
class FitAgreementModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the fit results")
    Q_PROPERTY(QList<edi_app::AgreementColumn> columns READ columns NOTIFY columnsChanged)

   public:
    explicit FitAgreementModel(QObject* parent);
    void setRecord(const edi::Project& project);
    void clear();
    QList<AgreementColumn> columns() const { return columns_; }
    struct Shown {
        QList<Row> rows;
        QList<AgreementColumn> columns;
    };
    Shown shown() const { return {tableRows(), columns_}; }
    void show(const Shown& shown);

   signals:
    void columnsChanged();

   private:
    QList<AgreementColumn> columns_;
};

// A note below the tables: its title ("Not physical"), what follows, and whether it is red (`serious`) or amber.
struct FitNoteRow {
    Q_GADGET
    QML_VALUE_TYPE(fitNoteRow)
    Q_PROPERTY(QString title MEMBER title CONSTANT)
    Q_PROPERTY(QString text MEMBER text CONSTANT)
    Q_PROPERTY(bool serious MEMBER serious CONSTANT)
    // Both for a label with styled text, whose colour the page gives: a character such as "<" stays itself.
    Q_PROPERTY(QString styledTitle READ styled_title CONSTANT)
    Q_PROPERTY(QString styledText READ styled_text CONSTANT)

   public:
    QString title;
    QString text;
    bool serious = false;
    QString styled_title() const { return title.toHtmlEscaped(); }
    QString styled_text() const { return text.toHtmlEscaped(); }
    bool operator==(const FitNoteRow&) const = default;
};

// A step of Auto fit: its number, its mark (`kept`, `taken_back` or `held`), what it did, χ² after it and why.
struct FitStepRow {
    Q_GADGET
    QML_VALUE_TYPE(fitStepRow)
    Q_PROPERTY(int number MEMBER number CONSTANT)
    Q_PROPERTY(QString mark MEMBER mark CONSTANT)
    Q_PROPERTY(QString text MEMBER text CONSTANT)
    Q_PROPERTY(QString chiSquare MEMBER chi_square CONSTANT)
    Q_PROPERTY(QString reason MEMBER reason CONSTANT)

   public:
    int number = 0;
    QString mark;
    QString text;
    QString chi_square;
    QString reason;
    bool operator==(const FitStepRow&) const = default;
};

class FitResultListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the fit")
    // The second table of the fit results: the agreement factors (empty for a scan's summary).
    Q_PROPERTY(edi_app::FitAgreementModel* agreement READ agreement CONSTANT)
    // The notes below the tables, at most a few lines, and "and N more" for the rest (edi::fit_notes).
    Q_PROPERTY(QList<edi_app::FitNoteRow> notes READ notes NOTIFY notesChanged)
    Q_PROPERTY(QString moreNotes READ moreNotes NOTIFY moreNotesChanged)
    // What Auto fit did, step by step; empty after another fit.
    Q_PROPERTY(QList<edi_app::FitStepRow> steps READ steps NOTIFY stepsChanged)

   public:
    explicit FitResultListModel(QObject* parent);
    FitAgreementModel* agreement() const { return agreement_; }
    // The rows of the result the project records (`_fit_result`): after a fit and after a project that holds
    // one is opened alike. A staged fit that handed back passes its own outcome key and words for the Overall status
    // row: the result recorded is the last stage it kept, which may have ended well.
    // The report of the Auto fit that made the result comes with it; while the project records that same result, as
    // after a save or Undo and Redo, its notes and steps stay.
    void setRecord(const edi::Project& project, const QString& sequence_outcome = QString(),
                   const QString& sequence_status = QString(),
                   std::shared_ptr<const edi::FitSequenceReport> sequence = nullptr,
                   const edi::JudgedWidths* widths = nullptr);
    QList<FitNoteRow> notes() const { return notes_; }
    QString moreNotes() const { return more_notes_; }
    QList<FitStepRow> steps() const { return steps_; }
    // A scan's summary instead (edi ADR-0017 §19): its outcome, the files fitted, the ok and fail counts and the χ²
    // range, from `analysis/results.csv`.
    // `goes_on`: the next fit continues the scan, which a cut last row is said for.
    void setScan(const ScanSummary& summary, bool goes_on = false);
    void sayCutRow(bool goes_on);
    void clear();
    // All the window shows, kept over a run that takes nothing over.
    struct Shown {
        QList<Row> rows;
        FitAgreementModel::Shown agreement;
        QList<FitNoteRow> notes;
        QString more_notes;
        QList<FitStepRow> steps;
    };
    Shown shown() const { return {tableRows(), agreement_->shown(), notes_, more_notes_, steps_}; }
    void show(const Shown& shown);

   signals:
    void notesChanged();
    void moreNotesChanged();
    void stepsChanged();

   private:
    void setWords(QList<FitNoteRow> notes, QString more, QList<FitStepRow> steps);

    FitAgreementModel* agreement_;
    QList<FitNoteRow> notes_;
    QString more_notes_;
    QList<FitStepRow> steps_;
    // The last Auto fit's report and the result it was of.
    std::shared_ptr<const edi::FitSequenceReport> sequence_;
    edi::FitReading sequence_fit_;
};

// Start fitting (edi ADR-0020 §9): the fit of the open project runs on its worker (edi::FitJob); its
// progress, its end and its result reach the GUI here, on the GUI thread, in order.
class FitViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")
    // A fit is running: Start fitting is Stop fitting.
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    // A scan project with some datasets fitted and some not: Start fitting reads Continue fitting, and fits from
    // the first unfitted one. `canReset`: Reset fits can clear the scan's fit results (one Undo step).
    Q_PROPERTY(bool continuable READ continuable NOTIFY continuableChanged)
    // What the fit button does and is named for: "stop", "refit", "continue" or "fit".
    Q_PROPERTY(QString action READ action NOTIFY actionChanged)
    Q_PROPERTY(bool canReset READ canReset NOTIFY canResetChanged)
    // The fitting mode is a scan's, sequential or independent: the Evolution tab and Follow are shown only then.
    Q_PROPERTY(bool scanMode READ scanMode NOTIFY scanModeChanged)
    // A scan is running: Follow is enabled. `following`: the pattern tab shows the file being fitted.
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    // A scan fitted in the parametric mode (ADR-0116): one fit of every pattern, shown as a joint fit is, by its
    // iterations and χ², not by files.
    Q_PROPERTY(bool parametric READ parametric NOTIFY parametricChanged)
    Q_PROPERTY(bool following READ following WRITE setFollowing NOTIFY followingChanged)
    // How often a followed scan redraws the pattern (edi ADR-0029), saved per machine: 0 every pattern with the fit
    // waiting for each to be drawn, 1 about once a second, 2 adaptive (the default: the newest finished file whenever
    // the screen is free, every half second at most), 3 only at the end, 4 every pattern with the display catching up
    // (the fit never waits; the patterns are drawn in order at the display's pace).
    Q_PROPERTY(int patternUpdates READ patternUpdates WRITE setPatternUpdates NOTIFY patternUpdatesChanged)
    // The patterns a scan has drawn since it started, and the file drawn last.
    Q_PROPERTY(int scanPatternUpdates READ scanPatternUpdates NOTIFY scanPatternUpdatesChanged)
    Q_PROPERTY(QString scanShownFile READ scanShownFile NOTIFY scanShownFileChanged)
    // Every pattern, display catches up: the patterns the scan has sent to be drawn, and whether some still wait
    // behind the one being drawn (the status bar's "Showing N of M").
    Q_PROPERTY(int scanReceived READ scanReceived NOTIFY scanReceivedChanged)
    Q_PROPERTY(bool scanBehind READ scanBehind NOTIFY scanBehindChanged)
    // Some experiment holds measured data. Without any, nothing can be fitted: Start fitting and every "free" toggle
    // are disabled, while values stay editable and the calculated pattern follows them (edi ADR-0046).
    Q_PROPERTY(bool measured READ measured NOTIFY measuredChanged)
    // The project's fitting mode is one Start fitting runs (single, joint); otherwise `unavailableReason`.
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(QString unavailableReason READ unavailableReason NOTIFY unavailableReasonChanged)
    // Measured data and nothing free: Fit opens a popup saying so instead of fitting (the owner, 2026-12-14).
    Q_PROPERTY(bool nothingSelected READ nothingSelected NOTIFY nothingSelectedChanged)
    // While the assistant works a turn the user's Fit waits; the assistant's own visible Fit click is admitted.
    Q_PROPERTY(bool userFitLocked READ userFitLocked NOTIFY userFitLockedChanged)
    // The popup also offers the standard fit sequence, when the sequence can fit the project's fitting mode.
    Q_PROPERTY(bool autoFitOffered READ autoFitOffered NOTIFY autoFitOfferedChanged)
    // The model holds a fit's start state (`_fit_parameter`): the app bar's Undo restores it.
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY canUndoChanged)
    // The status bar's fit area: empty before the first fit and after an undo. `elapsed` is the running
    // solver's reported time, then the result's time; `status` is the outcome's word, "Running" while a fit runs; `outcome`
    // is its key (recorded_outcome), empty while a fit runs.
    Q_PROPERTY(QString iterations READ iterations NOTIFY iterationsChanged)
    Q_PROPERTY(QString elapsed READ elapsed NOTIFY elapsedChanged)
    Q_PROPERTY(QString workStage READ workStage NOTIFY workStageChanged)
    Q_PROPERTY(int workDone READ workDone NOTIFY workDoneChanged)
    Q_PROPERTY(int workTotal READ workTotal NOTIFY workTotalChanged)
    // What the status bar says of a running fit: Preparing, Fitting with its iteration, Finishing, each once and in
    // order. A stage inside one of them is named, with its count, only while it has run for over two seconds
    // (longStage).
    Q_PROPERTY(QString stepText READ stepText NOTIFY stepTextChanged)
    // The staged fit the assistant shows, empty when none is: `stepText` then starts with it, between its fits too.
    Q_PROPERTY(QString stagedText READ stagedText NOTIFY stagedTextChanged)
    Q_PROPERTY(QString shownStageName READ shownStageName NOTIFY stagedNameChanged)
    Q_PROPERTY(bool longStage READ longStage NOTIFY longStageChanged)
    Q_PROPERTY(QString goodnessOfFit READ goodnessOfFit NOTIFY goodnessOfFitChanged)
    Q_PROPERTY(QString resultKey READ resultKey NOTIFY resultKeyChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    // What `status` adds for a fit of a dataset the project does not hold: " (T005.xye, not checked ...)", else empty.
    Q_PROPERTY(QString recordNote READ recordNote NOTIFY recordNoteChanged)
    Q_PROPERTY(QString outcome READ outcome NOTIFY outcomeChanged)
    Q_PROPERTY(edi_app::FitResultListModel* results READ results CONSTANT)
    // A running scan (S3): the share of its files processed (fitted or skipped), the bar's text (count, percent, the
    // file just fitted) and the time left at its recent pace.
    Q_PROPERTY(double scanProgress READ scanProgress NOTIFY scanProgressChanged)
    Q_PROPERTY(int scanProcessed READ scanProcessed NOTIFY scanProcessedChanged)
    Q_PROPERTY(int scanFitted READ scanFitted NOTIFY scanFittedChanged)
    Q_PROPERTY(int scanTotal READ scanTotal NOTIFY scanTotalChanged)
    // A Joint fit of a scan, before its first iteration: the patterns its first round has fitted (decision 2026-11-29).
    Q_PROPERTY(int roundDone READ roundDone NOTIFY roundDoneChanged)
    Q_PROPERTY(QString scanText READ scanText NOTIFY scanTextChanged)
    Q_PROPERTY(QString eta READ eta NOTIFY etaChanged)
    // The template changed after the scan results were written: they stay shown, marked outdated, until the next run
    // replaces them; the fit button then refits every file from the template (Refit; edi ADR-0017 §19).
    Q_PROPERTY(bool outOfDate READ outOfDate NOTIFY outOfDateChanged)
    // The fitted values somebody changed since the fit whose result is shown, named for a reader; empty when none is
    // (edi ADR-0152). The result stays and is marked with them until the next fit, or until Undo brings them back.
    Q_PROPERTY(QStringList changedSinceFit READ changedSinceFit NOTIFY changedSinceFitChanged)
    // Either of the two: the status bar and the results window say Outdated.
    Q_PROPERTY(bool outdated READ outdated NOTIFY outdatedChanged)
    // The status bar shows a fit's result, not outdated: its numbers are those of the values on the screen.
    Q_PROPERTY(bool current READ current NOTIFY currentChanged)
    // A scan's summary (scan projects): `scanFiles` reads "fitted/files", then the ok and fail counts.
    Q_PROPERTY(bool scanSummary READ scanSummary NOTIFY scanSummaryChanged)
    Q_PROPERTY(bool reasonLost READ reasonLost NOTIFY reasonLostChanged)
    // The scan's results did not read whole: what is shown is what was last accepted, until a full read succeeds.
    Q_PROPERTY(bool scanRefused READ scanRefused NOTIFY scanRefusedChanged)
    Q_PROPERTY(QString scanFiles READ scanFiles NOTIFY scanFilesChanged)
    Q_PROPERTY(int scanOk READ scanOk NOTIFY scanOkChanged)
    Q_PROPERTY(int scanFailed READ scanFailed NOTIFY scanFailedChanged)

   public:
    FitViewModel(edi::Project& project, edi::work::Worker& worker, ProjectViewModel& owner, QObject* parent);
    ~FitViewModel() override;

    bool running() const { return running_; }
    // Internal native adapter: actual worker admission is independent of UI publication.
    bool nativeRunning() const noexcept { return job_ && job_->running(); }
    bool nativeActive() const noexcept {
        return nativeRunning() || (waiting_for_data_ && native_completion_) || (scan_ending_ && scan_ending_->completion);
    }
    void startNative(std::function<void(const edi::FitReport&, bool)> completion, std::uint64_t attempt = 0,
                     quint64 owner = 0);
    // The assistant's standard fitting sequence (edi ADR-0124): the same native start, adopted once as one fit.
    void startNativeSequence(edi::FitSequenceOptions options, std::function<void(const edi::FitReport&, bool)> completion,
                             std::uint64_t attempt = 0, quint64 owner = 0);
    // With Show actions the assistant runs the sequence one fit at a time, as a user would: it plans here, ticks the
    // next fit's boxes and presses Fit, which runs that fit alone. `fit_ended` is told the outcomes of the stages that
    // ended with it, none when the stage has another fit to run; the last step, finishStagedSequence, adopts the sequence as startNativeSequence does. Null when a fit is running.
    const edi::FitSequencePlan* beginStagedSequence(edi::FitSequenceOptions options, std::uint64_t attempt,
                                                    std::function<void(const std::vector<edi::FitSequenceStageOutcome>&)> fit_ended);
    bool stagedSequenceOpen() const noexcept { return job_ && job_->sequence_begun(); }
    // Why the begun sequence was refused before any stage, with what it has to say of that, or empty.
    QString stagedRefusal() const {
        const auto* report = job_ ? job_->sequence_report() : nullptr;
        if (!report || report->status != "refused") return {};
        return QString::fromStdString(edi::fit_sequence_refusal(*report));
    }
    // Nothing of it is left to run, its closing fits included; and it ended stopped, which adopts nothing.
    bool stagedSequenceFinished() const noexcept { return job_ && job_->sequence_finished(); }
    bool stagedSequenceCancelled() const noexcept { return job_ && job_->sequence_cancelled(); }
    bool stagedSequenceRestored() const noexcept { return job_ && job_->sequence_adopts_nothing(); }
    // What its next fit starts from: the boxes, relations and values to show before the press.
    std::optional<edi::FitSequenceInputs> stagedInputs() const { return job_ ? job_->sequence_inputs() : std::nullopt; }
    std::optional<edi::FitSequenceStageOutcome> stagedOpenRow() const { return job_ ? job_->sequence_open_row() : std::nullopt; }
    // The report of a sequence given up between two of its fits, with every fit that ended; null when none did.
    std::shared_ptr<edi::FitSequenceReport> stagedLeftReport() const { return job_ ? job_->sequence_left_report() : nullptr; }
    const edi::Project* stagedAccepted() const { return job_ ? job_->sequence_accepted() : nullptr; }
    const std::set<std::string>* stagedFree() const { return job_ ? job_->sequence_free() : nullptr; }
    // Asked before a staged fit's result, or the sequence's, is taken: while true it is kept and asked for again.
    void holdStagedResults(std::function<bool()> waits) { staged_waits_ = std::move(waits); }
    bool offerStagedUndo();
    // Whether the last fit's result was rejected; a second try also goes back from one that was kept.
    bool stagedRejected() const;
    bool showStagedBackground();
    // The values to set before the next fit (FitJob::sequence_values).
    std::vector<std::pair<std::string, double>> stagedValues() const;
    // Starts the next fit without a press, for a caller that shows nothing.
    bool startStagedFit(std::uint64_t attempt);
    // Closes the open staged sequence; nothing it fitted is adopted. A stage still running is stopped, and the
    // sequence closes when it ends, so the next Fit is never one of its stages. With `leave` what is shown stays on the
    // project. False with no sequence open.
    bool abandonStagedSequence(bool leave = false);
    // `flags` and `relations` are what the caller wrote on the live project to show the stages (FitJob::rebase_sequence).
    void finishStagedSequence(std::function<void(const edi::FitReport&, bool)> completion, std::uint64_t attempt,
                              std::vector<std::pair<std::string, bool>> flags, bool relations);
    // The project as the last adopted sequence found it, once: its Undo restores that whole state.
    bool continuable() const { return continuable_; }
    QString action() const { return action_; }
    bool canReset() const { return can_reset_; }
    bool scanMode() const { return scan_mode_; }
    bool scanning() const { return scanning_; }
    bool parametric() const { return parametric_; }
    ScanSummary jointView(const ScanSummary& summary) const;
    // The completed files (fitted or skipped) of all the scan's files.
    double scanProgress() const {
        return scan_.files > 0 ? static_cast<double>(scan_.processed()) / scan_.files : 0.0;
    }
    QString scanText() const { return scan_text_; }
    QString eta() const { return eta_; }
    bool outOfDate() const { return out_of_date_; }
    QStringList changedSinceFit() const { return changed_since_fit_; }
    // Of the result shown: a scan's is of its template, a dataset's own fit of its own values and points.
    bool outdated() const { return (scan_last_ && out_of_date_) || !changed_since_fit_.isEmpty(); }
    bool current() const { return !outdated() && dataset_fitted(outcome_); }
    // The files the scan has processed (fitted or skipped), and those it has fitted, of all its files.
    int scanProcessed() const { return scan_.processed(); }
#if EDI_UI_INSTRUMENTATION
    const QJsonObject& traceScanCompletion() const { return trace_scan_completion_; }
#endif
    int scanFitted() const { return scan_.fitted; }
    bool reasonLost() const { return scan_.reason_lost; }
    int scanTotal() const { return scan_.files; }
    int roundDone() const { return round_done_; }
    // The unique names the last submitted fit was varying, taken as it was admitted; none for a staged fit, whose
    // stages choose their own and say what refused them.
    const std::optional<std::set<std::string>>& attempted() const { return attempted_; }
    // What the last adopted fit warned of: values without a physical meaning that it kept.
    const std::vector<edi::FitValueWarning>& valueWarnings() const { return value_warnings_; }
    // While an adopted fit is presented: what its end said of the peak widths; else null.
    const edi::JudgedWidths* judgedWidths() const { return judged_widths_.get(); }
    // Follow is on only while a scan runs: off before one, after one and in the single and joint modes.
    bool following() const { return scanning_ && following_; }
    void setFollowing(bool following);
    int patternUpdates() const { return pattern_updates_; }
    void setPatternUpdates(int mode);
    int scanPatternUpdates() const { return scan_pattern_updates_; }
    QString scanShownFile() const { return QString::fromStdString(followed_file_); }
    int scanReceived() const { return scan_received_; }
    bool scanBehind() const { return behind_; }
    // Every pattern, display catches up: files are still waiting to be shown or being shown, the scan running or not.
    // Until they are, the owner keeps the followed file's pattern and shows the scan's last dataset only after them.
    bool catchingUp() const { return pattern_updates_ == kCatchUpMode && (!catch_up_.empty() || handed_token_ != 0); }
    static constexpr int kCatchUpMode = 4;
    // The owner has shown the dataset it was asked for: a newer finished file may be followed now (edi ADR-0029).
    void followShown();
    // A pattern chart of the current experiment, or a Stacked view or Map, was shown or hidden
    // (ProjectViewModel::patternShown, scanViewShown).
    void patternShownChanged();
    // The followed file's points are in the frame being started: its name and count change now, in that frame; the
    // next file waits for followRendered. `token` as below.
    void followPresented(std::uint64_t token, const std::string& file);
    // The followed file handed to the owner was drawn on screen (`drawn`), or will not be (its read or application
    // failed, or the window drew nothing in time): it is counted now unless followPresented counted it, and the next
    // pattern asked for. `token` is the one handed over with the file (handOver); a receipt with any other is ignored.
    void followRendered(std::uint64_t token, const std::string& file, bool drawn);
    bool measured() const { return measured_; }
    bool available() const { return available_; }
    // Whether the assistant's staged fit can start: what a fit needs except a free parameter, which its stages free.
    bool stagedReady() const { return staged_ready_; }
    // A stage's reduced chi-square as the status bar and the chat say it, a trial that was not kept named as one.
    static QString stagedChange(const edi::FitSequenceStageOutcome& outcome);
    // The staged fit's closing tables as Markdown, for the chat: its stages, then the fitted values, named as the
    // Analysis table names them.
    // "Stage 1: Scale, cell, 2θ offset": a stage's number in its fit, what it adds and its part, wherever it is shown.
    static QString stagedName(int number, const std::string& stage, int part, const std::vector<std::string>& added, const QList<ParameterItem*>& items);
    static QString stagedClick(const QString& name, const std::string& kind, const std::vector<std::string>& held,
                               const std::vector<std::string>& subset, const QList<ParameterItem*>& items);
    struct StagedClick {
        QString name, change, ended;
        std::optional<double> rwp;
        int iterations = 0;
        bool last = false;
    };
    static QList<StagedClick> stagedClicks(int number, const edi::FitSequenceStageOutcome& outcome, const QList<ParameterItem*>& items);
    static QString stagedTables(const edi::FitSequenceReport& report, const QList<ParameterItem*>& items);
    QString shownStageName() const { return staged_text_.isEmpty() ? QString() : staged_name_; }
    // The same tables from what an older conversation saved, plain text or tables; empty for any other text.
    static QString savedTables(const QString& saved, const QList<ParameterItem*>& items);
    static QString savedMarkdown(const QString& saved);
    QList<ParameterItem*> parameterItems() const;
    // Tells one fit's result from another's, so a chat's fit report links to the Report page only while that shows it.
    static QString resultKeyOf(const edi::FitResultRecord& result);
    QString resultKey() const { return result_key_; }
    // Names the staged sequence's next fit in the status bar: its stage, and which patterns it fits and how.
    void announceStagedFit(const edi::FitSequenceInputs& inputs);
    QString stagedText() const { return staged_text_; }
    // The values still the shown sequence's before an edit that shows it, and that they are its own after it.
    std::vector<std::pair<std::string, bool>> stagedOwned() const;
    void stagedWrote(const std::vector<std::pair<std::string, bool>>& owned);
    bool nothingSelected() const { return nothing_selected_; }
    bool userFitLocked() const noexcept { return assistant_busy_ && !assistant_fit_allowed_; }
    // The assistant's visible run_fit is about to press Fit itself.
    void setAssistantFitAllowed(bool allowed) noexcept {
        const bool was = userFitLocked();
        assistant_fit_allowed_ = allowed;
        if (was != userFitLocked()) try { emit userFitLockedChanged(); } catch (...) {}
    }
    bool autoFitOffered() const { return auto_fit_offered_; }
    QString unavailableReason() const { return unavailable_reason_; }
    bool canUndo() const { return can_undo_; }
    QString iterations() const { return iterations_; }
    QString elapsed() const { return elapsed_; }
    QString workStage() const;
    int workDone() const { return work_progress_ ? static_cast<int>(work_progress_->done) : 0; }
    int workTotal() const { return work_progress_ ? static_cast<int>(work_progress_->total) : 0; }
    QString stepText() const { return step_text_; }
    bool longStage() const { return work_progress_.has_value(); }
    QString goodnessOfFit() const { return goodness_of_fit_; }
    QString status() const { return status_; }
    QString recordNote() const { return shown_note_; }
    QString outcome() const { return outcome_; }
    FitResultListModel* results() const { return results_; }
    // The last run was the scan's (a single fit on a dataset since then shows its own summary). A scan whose
    // processed files were all skipped has a summary too: processed, not fitted, says a scan ran.
    bool scanSummary() const { return scan_.held() > 0 && scan_last_; }
    QString scanFiles() const { return QStringLiteral("%1/%2").arg(scan_.fitted).arg(scan_.files); }
    int scanOk() const { return scan_.ok; }
    int scanFailed() const { return scan_.failed; }
    const ScanSummary& scanCounts() const { return scan_; }
    // A scan project's results: the status bar's summary and the results window show the run as a whole, unless
    // `scan_last` is false (a single fit on a dataset came after the run, and its own record is shown).
    void showScan(const ScanSummary& summary, bool scan_last);
    // The scan's results were refused (`error`): the counts last accepted stay, the run's own outcome (Failed,
    // Stopped, else Refused) and time are shown, and no summary is built from the refused read.
    void showScanRefused(const QString& error, const QString& run_outcome, double seconds);
    bool scanRefused() const { return scan_refused_; }
    // The scan results came from another template than the one held now (the owner compares their provenance).
    void setOutOfDate(bool out_of_date);
    void setChangedSinceFit(const QStringList& names);
    void startAgreed();
    // Why a fit of the scan cannot start on the results now on disk, which are not those read; they are read again.
    QString changedResults();

    // A scan that would save many patterns (Save patterns on, edi ADR-0145) asks first: patternOutputAsked, answered by
    // startAnswered, which fits with or without saving them.
    Q_INVOKABLE void start();
    // Whether the next scan fit starts over earlier results, which no Undo brings back (edi ADR-0149).
    Q_INVOKABLE bool replacesResults() const;
    // Whether the next fit may start: asked first when it starts over results, `proceed` once agreed.
    bool mayReplaceResults(std::function<void()> proceed, std::function<void()> declined = {});
    Q_INVOKABLE void startAnswered(bool savePatterns);
    // Why the assistant's fit does not start where the Fit button asks about the pattern files; empty when it may.
    QString patternRefusal(bool downloaded = false);
    // The standard fit sequence for the project (edi ADR-0124), with the usual fit progress: it frees its own stages.
    Q_INVOKABLE void startAuto();
    /// A fit asked for while its collection data downloads: Stop ends the wait, and an edit meanwhile makes it start
    /// nothing (it asks to be started again).
    Q_PROPERTY(bool waitingForData READ waitingForData NOTIFY waitingForDataChanged)
    bool waitingForData() const { return waiting_for_data_; }
    Q_INVOKABLE void cancel();
    // Clears every dataset's fit result in a scan project (one Undo step), so the next Start fits them all.
    Q_INVOKABLE void reset();
    // Whether the fit's start state was restored (refused while a fit runs or when there is none).
    Q_INVOKABLE bool undo();
    // After every publication of the project: what the mode and the start state allow now.
    void sync();
    // The project's single fit takes the experiment shown, where it has several.
    void noteShownExperiment();
    // The project closes: the fit stops and delivers nothing more. Before the worker goes.
    void close();

    // An assistant trial (edi ADR-0055): an edit the assistant applied after an accepted fit opens a candidate owned by
    // that assistant session (`owner`); an accepted fit or an Undo closes it, and a manual edit drops it, so a
    // rollback never overwrites a change the trial did not make. restoreAccepted puts the whole accepted project
    // back over the owner's open candidate as one Undo step and answers whether it did; restoreAcceptedOnStop does it
    // now, or when a running fit ends.
    // The history keeps the trial's steps apart from its first edit until one of those ends (edi ADR-0149).
    void markCandidate(quint64 owner) noexcept;
    void dropCandidate() noexcept;
    // An assistant fit about to start is its trial's, as the assistant's edits are: the trial opens before the fit's
    // start state is taken, so a Stop or a rejection goes back to the accepted fit even when the fit is the first
    // thing the assistant did. Whether this start opened it.
    bool admitAssistantFit(quint64 owner);
    // Whether the fit being adopted is the assistant's: started through startNative, whatever has finished since.
    bool adoptingAssistantFit() const noexcept {
        return submitted_attempt_ != 0 && submitted_attempt_ == native_attempt_;
    }
    // A file the open trial is about to write outside the project model (a saved report and its reports/report.edi),
    // noted once with what it held, so that rolling the trial back puts the folder back as the accepted state left it.
    void noteTrialFile(const QString& path);
    // What the trial wrote there: the bytes, and the report's row once the project has it. A rollback takes back only
    // a report that is still both.
    void noteTrialReport(const QString& path, const QByteArray& bytes, const edi::ReportFile* row = nullptr);
    bool restoreAccepted(quint64 owner);
    // The same as a step of the project's own Undo, so the Undo button does it. False with nothing to go back to, or
    // while the fit is still being published. withdrawTrialUndo takes an offered step away again.
    bool trialToUndo(quint64 owner) const noexcept;
    bool offerTrialUndo(quint64 owner);
    void withdrawTrialUndo() noexcept;
    // A Save ends the trial: what was saved is the new accepted baseline, and nothing before it is rolled back.
    void saved();
    // A save moved the files the project links: the states an assistant's Undo of a fit returns to follow.
    void followLinks(const std::function<void(std::shared_ptr<const edi::Project>&)>& follow);
    void restoreAcceptedOnStop(quint64 owner);
    // Whether an assistant trial is open: there is an accepted fit to go back to, and a candidate, an assistant fit,
    // its pending acceptance or a stopped rollback is outstanding. The project refuses every other edit and every
    // save meanwhile (ProjectViewModel::criticalEditRefusal, saveRefusal).
    bool trialOpen() const noexcept {
        return presenting_ || static_cast<bool>(native_completion_) || (scan_ending_ && scan_ending_->completion) ||
               (accepted_fit_ && ((candidate_ && assistant_busy_) || stop_rollback_ || pending_accept_));
    }
    // Whether the assistant is working a turn: the lock holds a candidate only then. Between turns the user may act,
    // and a manual edit ends the trial for good (dropCandidate), a Save makes the saved state the baseline (saved).
    void setAssistantBusy(bool busy) noexcept {
        const bool was = userFitLocked();
        assistant_busy_ = busy;
        if (!busy) assistant_fit_allowed_ = false;
        if (was != userFitLocked()) try { emit userFitLockedChanged(); } catch (...) {}
        // A turn that ended without changing the project leaves no trial: what it wrote stays as written.
        if (!busy && !candidate_) trial_files_.clear();
    }
    // Whether this fit view is putting a state back (a rollback or a fit Undo), which the trial lock admits.
    bool restoring() const noexcept { return restoring_; }
    // Whether this fit view is writing its own fit (its start state, its adopted result), which the lock admits too.
    bool fitWriting() const noexcept { return fit_writing_ > 0; }
    // A fit's terminal continuation is running: its results, the assistant's completion and any rollback are still
    // being published although `running` is already false (edi ADR-0069: no save starts until it is done).
    bool finishing() const noexcept { return finishing_ > 0; }

   signals:
    void runningChanged();
    void continuableChanged();
    void actionChanged();
    void canResetChanged();
    void scanModeChanged();
    void parametricChanged();
    void scanningChanged();
    void followingChanged();
    void patternUpdatesChanged();
    void scanPatternUpdatesChanged();
    void scanShownFileChanged();
    void scanReceivedChanged();
    void scanBehindChanged();
    void measuredChanged();
    void availableChanged();
    void unavailableReasonChanged();
    void nothingSelectedChanged();
    void userFitLockedChanged();
    void autoFitOfferedChanged();
    void canUndoChanged();
    void iterationsChanged();
    void elapsedChanged();
    void workStageChanged();
    void longStageChanged();
    void workDoneChanged();
    void workTotalChanged();
    void stepTextChanged();
    void stagedTextChanged();
    void stagedNameChanged();
    void goodnessOfFitChanged();
    void resultKeyChanged();
    void statusChanged();
    void recordNoteChanged();
    void outcomeChanged();
    void scanSummaryChanged();
    void reasonLostChanged();
    void scanFilesChanged();
    void scanOkChanged();
    void scanFailedChanged();
    void scanProgressChanged();
    void scanProcessedChanged();
    void scanRefusedChanged();
    void scanFittedChanged();
    void scanTotalChanged();
    void roundDoneChanged();
    void scanTextChanged();
    void etaChanged();
    void outOfDateChanged();
    void changedSinceFitChanged();
    void outdatedChanged();
    void currentChanged();
    // A scan ended with its rows on disk (finished or stopped).
    void scanFinished();
    // A fit ended with a result the project now holds (finished, cancelled or stopped early).
    void finished();
    // Only a manual fit requests automatic results presentation; explicit opening is separate.
    void automaticResultsRequested();
    // A fit was refused or failed; the project is unchanged.
    void refused(const QString& message);
    // The fit ran, and the results it wrote could not be read back (the index refused them).
    void resultsUnreadable(const QString& message);
    // The fit would write this many pattern files, of this size in words.
    void patternOutputAsked(int files, const QString& size);
    void waitingForDataChanged();

   private:
    void startUserFit(bool save_patterns);
    // The pattern files of the next fit, when they are so many that the user is asked first. `downloaded`: after a
    // linked scan's download, when a count still unknown is asked about as -1.
    struct PatternQuestion {
        int files = 0;
        QString size;
    };
    std::optional<PatternQuestion> patternQuestion(bool downloaded);
    // Asks it (patternOutputAsked) and says whether it did.
    bool start_waits_ = false;  // Start was asked while a change still waits for its calculation
    bool askPatternOutput(bool downloaded = false);
    bool ask_after_download_ = false;  // the listing needed the linked data: ask once it is downloaded
    bool save_patterns_ = true;  // false: this fit saves no patterns, whatever the setting says
    int patterns_saved_ = 0;
    void started(const edi::FitPreamble& preamble);
    void iterated(const edi::IterationRecord& record);
    void frame(const edi::FitFrame& frame);
    void showFrame();
    // Keeps an adopted fit's step; the refused report that replaces `given` when the step cannot be kept.
    std::optional<edi::FitReport> keepFitStep(const edi::FitReport& given);
    // The number of pattern files a scan saved, and why some are missing.
    void showSavedPatterns(const edi::FitResultBase& result);
    // Ends a scan's run: at once, or when its final dataset is shown. Takes `completion` over; answers what failed.
    std::exception_ptr finishScan(const edi::FitReport& report, bool automatic_results, std::uint64_t attempt,
                                  std::function<void(const edi::FitReport&, bool)>& completion);
    void ended(const edi::FitReport& given);
    // The ending of a fit that wrote nothing, `waited` seconds after it was asked for.
    void presentUnadopted(const edi::FitReport& report, bool automatic_results, double waited);
    // Keeps what the Undo of an adopted fit restores, and the project to accept unless the fit was stopped.
    void keepUndoTarget(edi::FitStatus status, std::uint64_t attempt);
    // An adopted fit's steps, χ², status and time in the status bar, and its record in the results.
    void showOutcome(const edi::FitReport& report, const edi::FitResultBase& result, double waited);
    // The ending of a fit whose result the project now holds.
    void presentAdopted(const edi::FitReport& report, bool automatic_results, std::uint64_t attempt, double waited);
    void presentEnded(const edi::FitReport& report, bool automatic_results, std::uint64_t attempt);
    void startNativeFit(std::optional<edi::FitSequenceOptions> sequence,
                        std::function<void(const edi::FitReport&, bool)> completion, std::uint64_t attempt,
                        quint64 owner = 0);
    // The experiment shown is the one to fit again, after a fit that waited for its data.
    void releaseFitTarget();
    // Why a fit asked for at `revision` cannot start once its data is there; empty when it can.
    QString refusalAfterWait(std::uint64_t attempt, quint64 revision, bool staged) const;
    // Starts the fit that waited; true when it did not start, with the reason in `refusal`, false when nothing is left
    // to report.
    bool startAfterWait(std::uint64_t attempt, std::optional<edi::FitSequenceOptions> sequence, QString& refusal);
    void startWithData(std::uint64_t attempt, std::optional<edi::FitSequenceOptions> sequence = std::nullopt);
    void startPrepared(std::uint64_t attempt, std::optional<edi::FitSequenceOptions> sequence);
    // Whether this attempt may start now; an edit still under way is refused with its reason.
    bool mayStart(std::uint64_t attempt, bool sequence);
    void dropWaitingPatterns();
    // Readies the scan's results for a run; false when that was refused, with its reason.
    bool prepareScanRun();
    // The scan part of showRunStarted; false once the project is replaced.
    bool showScanStarted();
    // The run the job has just taken, in the status bar and the results; it ends early once the project is replaced.
    void showRunStarted(bool scan, bool adopting);
    struct ShownResult {
        QString iterations, goodness, status, outcome, elapsed;
        bool scan = false;
        FitResultListModel::Shown results;
    };
    ShownResult shownResult() const;
    void showResult(const ShownResult& shown);
    void rememberShown();
    void startImpl(std::uint64_t attempt, std::optional<edi::FitSequenceOptions> sequence);
    void refuse(const QString& why);
    void finishDataWait(edi::FitStatus status, const QString& reason);
    /// Whether a calculation on its way can estimate a background.
    bool backgroundOnItsWay() const;
    /// Calls `then` once no calculation is on its way: at once, or from the event loop.
    void onceCalculated(std::uint64_t waiting, std::function<void()> then);
    std::uint64_t nextWait();
    friend class ProjectViewModel;
    std::optional<QByteArray> replace_agreed_;  // the results the user agreed a fit replaces
    // Fixed correlation only: never a history of attempts or a scientific snapshot.
    std::uint64_t beginAttempt() noexcept;
    // The project as an adopted sequence found it, until the project's Undo history takes it.
    void invalidateFitUndo() noexcept { undo_attempt_ = history_attempt_ = 0; }
    std::uint64_t attempt_serial_ = 0, latest_attempt_ = 0, submitted_attempt_ = 0;
    std::uint64_t undo_attempt_ = 0, history_attempt_ = 0, finished_attempt_ = 0, native_attempt_ = 0;
    // The assistant's prepared fit: its owner, whether it was admitted to the trial, opened it, and a worker took it.
    quint64 native_owner_ = 0;
    bool native_trial_admitted_ = false, native_opened_trial_ = false, native_admitted_ = false;
    bool native_scan_ = false, native_scan_changed_ = false, native_took_files_ = false;
    // What the assistant's Undo of a rejected fit restores (Edit::undo_fit_to, edi ADR-0055). accepted_fit_ is the
    // project as the latest adopted single or joint fit left it. A starting fit records its attempt, the project as it
    // starts and the accepted state before it; its adoption makes that record the one its Undo restores.
    struct UndoTarget {
        std::uint64_t attempt = 0;
        std::shared_ptr<const edi::Project> before, accepted;
        bool owned = false;  // no manual edit since the accepted fit: Undo may put the whole accepted project back
        edi::History::Id step = 0;  // the newest undo step when that accepted fit was taken
    };
    std::shared_ptr<const edi::Project> accepted_fit_;
    UndoTarget starting_, undo_target_;
    std::optional<std::set<std::string>> attempted_;
    std::function<void(const std::vector<edi::FitSequenceStageOutcome>&)> staged_fit_ended_;
    std::function<bool()> staged_waits_;
    bool staged_finishing_ = false;  // the next start of an open staged sequence finishes it
    bool staged_rows_ = false;       // the open staged sequence added background rows to the project
    bool staged_quiet_ = false;      // the assistant starts a stage without a press: its trial's own start
    std::vector<std::pair<std::string, bool>> staged_flags_;  // what the caller wrote to show it
    bool staged_relations_ = false;
    void showSequenceStart();
    QString result_key_;
    QString staged_name_;               // the stage under way, without its note
    int staged_number_ = 0;             // the shown sequence's stages that ended
    QString staged_text_, staged_end_;  // the shown fit's name, and what its result is to the sequence
    void setStagedText(const QString& text, const QString& end = {});
    bool staged_abandoning_ = false;  // the running stage was stopped; the sequence closes when it ends
    void stagedFitEnded(const std::vector<edi::FitSequenceStageOutcome>& outcomes);
    // A background the last adopted fit estimated again: as it was before, and what the fit left, so its Undo puts the
    // earlier one back unless it was changed since.
    struct ReplacedBackground {
        std::string experiment;
        edi::BackgroundState before;
        std::uint64_t fitted = 0;
    };
    std::vector<ReplacedBackground> replaced_backgrounds_;
    // Whether the assistant changed the project since the accepted fit (markCandidate), and which session did.
    bool candidate_ = false, stop_rollback_ = false, manual_since_accepted_ = false, restoring_ = false;
    int fit_writing_ = 0;
    int finishing_ = 0;
    bool record_writing_ = false;  // a fit's results files are being written after it was shown
    bool assistant_busy_ = false;
    bool assistant_fit_allowed_ = false;
    quint64 candidate_owner_ = 0, stop_owner_ = 0;
    // The project's Undo depth when the accepted fit was taken: a whole-project restore drops the trial's own Undo
    // entries above it, so a later ordinary Undo cannot bring back a fragment of the trial.
    edi::History::Id accepted_step_ = 0;
    // The files the open trial wrote (noteTrialFile): each path with its bytes before the trial, or none when the
    // trial created it. Rolling back restores or removes them; any other end of the trial keeps them as they are.
    struct TrialFile {
        std::optional<QByteArray> before;
        QByteArray written;  // the digest of what the trial wrote last
        std::optional<edi::ReportFile> row;
    };
    std::map<QString, TrialFile> trial_files_;
    // Puts into `back` each report row that stays, and names the files that go back with theirs.
    std::vector<QString> keepReports(edi::Project& back) const;
    void restoreTrialFiles(const std::vector<QString>& back);
    // The trial as it stands, for a user's edit that is refused after it had taken the trial over.
    struct TrialState {
        bool candidate = false, stop_rollback = false, manual = false;
        quint64 owner = 0;
        std::map<QString, TrialFile> files;
    };
    TrialState trialState() const {
        return {candidate_, stop_rollback_, manual_since_accepted_, candidate_owner_, trial_files_};
    }
    void setTrialState(TrialState state);
    // Whether the assistant's Undo of the latest fit takes back the whole trial.
    bool undoesTrial() const noexcept;
    // Whether the assistant's next edit starts a trial: none is open and no step of one stands among the others.
    bool opensTrial() const noexcept;
    // Whether the user waits for the assistant to end a trial.
    bool trialLocks() const noexcept {
        return static_cast<bool>(native_completion_) ||
               (accepted_fit_ && ((candidate_ && assistant_busy_) || stop_rollback_));
    }
    // An adopted fit is accepted only once its presentation completes.
    bool pending_accept_ = false;
    // While an adopted fit is presented: its peak widths, judged as it ended.
    std::shared_ptr<const edi::JudgedWidths> judged_widths_;
    void dropTrialHistory() noexcept;
    bool presenting_ = false, submitted_single_joint_ = false;
    friend class AssistantViewModel;
    friend class TrialLockTests;
    // `owner` is the assistant's: its fit is admitted to its trial as it starts (startWithData).
    std::uint64_t prepareNativeCompletion(std::function<void(const edi::FitReport&, bool)> completion,
                                          std::uint64_t attempt, quint64 owner = 0);
    // Whether the assistant's fit `attempt` got far enough to take an open trial over: it opened the trial, or a worker
    // took it and, for a scan, changed a result file (the run's first difference takes the trial over).
    bool nativeFitSettles(std::uint64_t attempt) const noexcept {
        return attempt != 0 && attempt == native_attempt_ &&
               (native_opened_trial_ || (native_admitted_ && (!native_scan_ || native_scan_changed_)));
    }
    // Whether the assistant's fit `attempt` got as far as the scan's result files: they were compared with the disk just
    // before, and what changed in them since is the app's own.
    bool nativeFitTookFiles(std::uint64_t attempt) const noexcept {
        return attempt != 0 && attempt == native_attempt_ && (native_took_files_ || native_admitted_);
    }
    // The scan run changed its first result file (ProjectViewModel::runChangedFiles).
    void noteRunChangedFiles() noexcept {
        if (native_admitted_ && native_scan_) native_scan_changed_ = true;
    }
    void discardNativePreparation(std::uint64_t token) noexcept;
    std::uint64_t native_completion_serial_ = 0;
    std::function<void(const edi::FitReport&, bool)> native_completion_;
    void scanStarted(const edi::ScanPreamble& preamble);
    void fileCompleted(const edi::ScanFileRecord& record);
    // Every file fitted since the last delivery: each one's row and point taken, then the counts, the progress and the
    // followed file shown once, for the last.
    void filesCompleted(const std::vector<edi::ScanFileRecord>& records);
    // One file's row taken into `counts`; false when the index refused it (nothing more is published then).
    bool takeFile(const edi::ScanFileRecord& record, ScanSummary& counts, QString& refusal);
    void refuseScanIndex(const QString& refusal);
    void showFileTaken(const edi::ScanFileRecord& record, const ScanSummary& counts);
    // A followed file's pattern, as its fit left it.
    void scanFrame(const std::string& file, const edi::FitFrame& frame);
    // Follow asks for the next finished file's pattern once the one before is shown and kFollowIntervalMs has
    // passed.
    void followLatest();
    // Every pattern, display catches up: the oldest waiting pattern goes to the view once the one before is drawn.
    void drainFollowed();
    // `behind` and, once a scan that has ended is caught up, the owner's final view.
    void syncBehind();
    // The counts from the files on disk once the driver returned, before the running presentation ends.
    void settleScanCounts();
    struct ScanEnding {
        edi::FitStatus status = edi::FitStatus::ERROR;
        QString refusal;
        double seconds = 0.0;
        bool automatic_results = false;
        int projection_dataset = -1;
        std::uint64_t attempt = 0;
        std::uint64_t preview_generation = 0;
        std::function<void(bool)> completion;
    };
#if EDI_UI_INSTRUMENTATION
    QJsonObject trace_scan_completion_;
#endif
    bool finishScanProjection(std::uint64_t request, int index, bool published, const QString& refusal = {}) noexcept;
    void scanEnded(const ScanEnding& ending, const QString& projection_refusal = {});
    void setScanning(bool scanning);
    void setScanRefused(bool refused);
    void setContinuable(bool continuable);
    void syncAction();
    bool offersContinue() const;
    void syncCutRow();
    // Continue fitting and Reset fits from the scan's fitted count and the mode.
    void syncScanState();
    void setScanCounts(const ScanSummary& counts, const QString& file);
    void setRunning(bool running);
    void setProgress(const QString& iterations, const QString& goodness, const QString& status,
                     const QString& outcome = QString());
    void setElapsed(const QString& elapsed);
    void setWorkProgress(std::optional<edi::FitWorkProgress> progress);
    // The status bar's fit items and the results table from the result the project records (a project
    // opened with one).
    void showRecord();
    void showRestoredRecord();
    // After a stopped fit that took nothing over: the result shown before it was pressed, and nothing without one.
    void showBeforeRun();
    // The project as the user's Undo or Redo of a fit left it is the accepted one; acceptProject takes it as one even
    // when no fit was accepted before.
    void followHistory();
    void acceptProject();

    edi::Project& project_;
    std::optional<std::string> fit_target_;  // the experiment a fit that waited for a download was asked for
    std::uint64_t collection_wait_ = 0;  // the newest fit waiting for collection data
    QMetaObject::Connection settling_;   // its listener for the calculation on its way
    bool waiting_for_data_ = false;
    void setWaitingForData(bool waiting);
    ProjectViewModel& owner_;
    // The fit's frames are calculated here, off the fit's thread (FitJob::preview_on); it outlives the job, which
    // cancels a frame on its way when it goes.
    std::unique_ptr<edi::work::Worker> preview_worker_;
    std::unique_ptr<edi::FitJob> job_;
    FitResultListModel* results_;
    ScanSummary scan_;
    std::optional<ScanEnding> scan_ending_;
    // Frames wait here for the next frame tick, at most one at a time (the job calculates the next only
    // once this one is shown).
    std::optional<edi::FitFrame> pending_frame_;
    QTimer frame_timer_;
    // A followed scan: the newest finished file, the one last shown, when, the wait for the interval, and whether
    // the job is to send the next file's pattern.
    std::string latest_file_, followed_file_;
    QElapsedTimer follow_clock_;
    QTimer follow_timer_;
    bool frame_requested_ = false;
    int pattern_updates_ = 2;       // Adaptive
    // The pattern last handed to the view has been drawn (or will not be): only then is the next one asked for,
    // however often followLatest runs in between. `handed_file_` is that file until its receipt arrives.
    bool frame_shown_ = true;
    std::string handed_file_;
    std::uint64_t handed_token_ = 0;  // the receipt token of handed_file_, 0 when none is awaited
    std::uint64_t last_token_ = 0;
    std::uint64_t handOver(const std::string& file);
    void dropHandedFile();
    // The newest finished file is shown now, in place of one handed over before.
    void showNewest();
    bool chart_shown_ = false;  // a pattern chart was shown at the last patternShownChanged
    int scan_pattern_updates_ = 0;  // patterns drawn since the scan started
    // Every pattern, display catches up: the files fitted and their patterns, oldest first, not yet handed to the
    // view, and the patterns received since the scan started.
    std::deque<std::pair<std::string, edi::FitFrame>> catch_up_;
    int scan_received_ = 0;
    bool behind_ = false;
    // The scan ended with patterns still to draw: the owner's final view waits for them (ProjectViewModel::scanEnded).
    bool caught_up_pending_ = false;
    // A followed file is drawn: the shown file and the count move on.
    void patternDrawn(const std::string& file);
    // The token whose file's name and count already moved with its frame (followPresented); 0 if none.
    std::uint64_t presented_token_ = 0;
    // Every pattern, fit waits: the job waits while a view that shows each file is on screen.
    bool waitsForView(int mode) const;
    // The view can take the next followed file.
    bool viewReady() const;
    // The running fit's clock, shown once a second.
    QElapsedTimer clock_;
    bool clock_from_start_ = false;  // clock_ runs from the user's Start, a data download included
    QElapsedTimer run_clock_;        // from the fit's admission: the scan time a scan stores, as before
    int fit_iteration_ = 0;     // the running fit's last iteration, of a run of several fits
    int past_iterations_ = 0;   // and all those of the run's fits before it
    std::chrono::steady_clock::time_point scan_began_;  // the files' end times are told on this clock
    double sinceScanBegan(std::chrono::steady_clock::time_point at) const;
    QTimer clock_timer_;
    std::optional<edi::FitWorkProgress> work_progress_;  // a long stage's
    // The fit's step as the status bar names it, and the stage inside it that has run for two seconds.
    enum class FitStep { Preparing, Fitting, Finishing };
    void startFitStep(FitStep step);
    void syncScanText();
    QString longStageText() const;
    void syncStepText();
    FitStep fit_step_ = FitStep::Preparing;
    QTimer stage_timer_;
    QString step_text_;
    // The running scan's time left, told once a second.
    void showTimeLeft();
    void clearTimeLeft();
    TimeLeft time_left_;
    bool running_ = false, available_ = false, can_undo_ = false, following_ = true, measured_ = false;
    bool staged_ready_ = false, nothing_selected_ = false, auto_fit_offered_ = false;
    bool can_reset_ = false;
    bool scan_mode_ = false;
    bool scanning_ = false, continuable_ = false, out_of_date_ = false, scan_last_ = true;
    QString action_ = QStringLiteral("fit");
    QStringList changed_since_fit_;
    bool parametric_ = false;
    int round_done_ = 0;
    bool scan_index_refused_ = false;  // this run's index refused and the refusal was shown
    bool scan_refused_ = false;        // the results shown are the last accepted, the read after them refused
    QString scan_counts_text_;  // the files done and the last one, in scan_text_
    QString scan_text_, eta_;
    double chi_before_ = 0.0;
    std::vector<edi::FitValueWarning> value_warnings_;  // of the last fit adopted, for Messages
    QString unavailable_reason_, iterations_, elapsed_, goodness_of_fit_, status_, outcome_;
    std::optional<ShownResult> before_run_;  // what the status bar and the results window said before a run
    QString record_note_;
    QString shown_note_;  // record_note_ while `status` ends with it
};

}  // namespace edi_app

#endif  // EDI_APP_FIT_VIEW_MODEL_HPP
