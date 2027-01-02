// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_SCAN_SESSION_HPP
#define EDI_APP_SCAN_SESSION_HPP

#include <QLockFile>
#include <QObject>
#include <QString>
#include <QStringList>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "edi/model.hpp"
#include "edi/scan.hpp"

namespace edi_app {

// A scan project's results, kept small whatever the scan's length (edi ADR-0026): the datasets (the file list), the
// checked index of `analysis/results.csv` with one small entry per dataset (rows are read at their offsets, never
// kept), the provenance of the last run (`analysis/scan-run.json`: which template produced the results, its time and
// outcome) and the extracted values of unfitted datasets, read in the background when a view shows them.
class ScanSession : public QObject {
    Q_OBJECT

   public:
    // The last run's provenance, as the app wrote it at the run's end; empty when no run of the app wrote one.
    struct Run {
        std::string identity;  // the template the latest rows came from (templateIdentity)
        double seconds = -1.0;     // the scan's total fitting time over its runs; negative: not known
        QString outcome;           // the run's outcome key (FitOutcomes)
        bool last_single = false;  // a single fit on a dataset came after the run
        bool mixed = false;        // the rows came from more than one template (a Continue after an edit)
        bool invalid = false;      // a provenance file was there but did not read as one (`error` says why)
        QString error{};
        std::string single_file{};  // the dataset the last single fit measured
        bool first = false;  // a single fit came before any run: the record is the single fit's own, not a run's
    };
    explicit ScanSession(QObject* parent);
    ~ScanSession() override;

    // Lists the datasets and indexes the results; the refusal, if any (the index then holds no row).
    /// `same_results`: a session of the project `project` was copied from, when the copy's result files hold the bytes
    /// that session read; its index is taken instead of reading them again, where everything else it is made from is
    /// the same too.
    QString load(const edi::Project& project, const ScanSession* same_results = nullptr);
    // What `listing` loaded of the same project in another place, taken whole: the datasets, the index and the run.
    // Nothing is read, so a save takes the listing it read of its staged folder before it was published.
    void take(ScanSession& listing);
    /// Rebase an already loaded native staging snapshot before its tree moves.
    /// Only a data-directory path under from follows to; external paths remain.
    /// Retains snapshot as the immutable source. No read, calculation or row change.
    void relocate(std::shared_ptr<const edi::Project> snapshot, const QString& from, const QString& to);
    // Compares, in the background, the files that have a row with the data their fit read, and tells when a mark moves
    // (dataChecked). Only a file this machine does not remember with its size and time is read (edi::ScanFileMemory).
    // A check under way for an earlier index or listing delivers nothing; a run, a save that copies files and closing stop it.
    void checkData();
    void stopDataCheck();
    // The run keeps only the rows of `kept`: of the others, the files changed since.
    void keepRows(const std::vector<std::string>& kept);
    // Indexes the results again (after a run or an undo); the refusal, if any.
    QString reindex(const edi::Project& project, bool writing = false);
    // Whether analysis/results.csv is no longer the file the index was read from, or last extended to: its size or
    // modification time moved since (a fit elsewhere, an archive restored, an Undo's restore). Everything the app shows
    // of the scan, and every Save, then waits for a reindex, so no summary of another generation is kept.
    bool changedOnDisk(const edi::Project& project) const { return !changedFile(project).isEmpty(); }
    // The first results file (analysis/<name>) changed on disk since edi last read or wrote it, empty when none did
    // (edi is the only writer while it has the project open).
    QString changedFile(const edi::Project& project) const;
    // edi wrote the whole set (a save): what is on disk now is the set it knows.
    void adoptWrittenSet(const edi::Project& project);
    const edi::ScanDatasets& datasets() const { return datasets_; }
    // The same listing, shared and read-only, for work off the GUI thread: a capture of it copies no file names.
    std::shared_ptr<const edi::ScanDatasets> sharedDatasets() const {
        if (!shared_datasets_ || shared_revision_ != datasets_revision_) {
            shared_datasets_ = std::make_shared<const edi::ScanDatasets>(datasets_);
            shared_revision_ = datasets_revision_;
        }
        return shared_datasets_;
    }
    const edi::ScanResultIndex& index() const { return *index_; }
    // The index as one unchanging copy, shared with readers on other threads: the session's next change to the index
    // makes its own copy first (writableIndex), so a reader never sees it change and the index is not copied per read.
    std::shared_ptr<const edi::ScanResultIndex> indexSnapshot() const { return index_; }
    int place(const std::string& file) const;
    const edi::ScanPlaces& places() const { return places_; }
    // A series' rule for its per-experiment rows, made from `project` the first time it is asked for in a load.
    const edi::SeriesBankRule& bankRule(const edi::Project& project) const;
    // What a reader of dataset `place`'s per-experiment rows checks them against (edi::series_point_check).
    edi::SeriesPointCheck pointCheck(const edi::Project& project, int place) const;
    // A row a run just appended (the event's own cells): checked against the header, indexed at the file's end.
    // The dataset's place, or -1 with the refusal in `error`; a refusal leaves the index refused (`index().error`),
    // never holding part of what was read.
    int addRow(const edi::Project& project, const std::vector<std::string>& cells, const std::string& termination,
               QString& error);
    // This app's run writes the results from `beginRun` to `endRun`, so the files may be ahead of the index until its next
    // event. `passDecided`: the run told whether it fits every dataset anew, which it does before it changes a file.
    void beginRun() {
        stopDataCheck();
        own_run_.emplace();
    }
    void passDecided(bool new_pass) {
        if (own_run_) own_run_->new_pass = new_pass;
    }
    void endRun() { own_run_.reset(); }
    // Thrown by `rowNow` where the files have changed and the run has yet to tell its pass: to be asked again then.
    struct PassNotTold : std::runtime_error {
        using std::runtime_error::runtime_error;
    };
    // `row` of the files as they are now: where the run has replaced the rows since the index was read, the index is read
    // again. What the run does not explain is refused as `row` refuses it, and the index stays.
    std::vector<std::string> rowNow(const edi::Project& project, int dataset);
    // The Rp and Rwp the run sent with a row it appended: kept in the row, with the banks of a series that the row's
    // own cells lack, so they go when the row does (an Undo, new results, another project).
    void keepAgreement(int dataset, const std::vector<edi::ScanFileRecord::Factors>& sent);
    // The cells of a dataset's row, read at its offset and checked to name that dataset; empty without a row, and for a
    // fit that produced no values (edi::scan_row_fitted: a refusal's row holds the worker's, not a result).
    std::vector<std::string> row(const edi::Project& project, int dataset) const;
    // How the run ended on a dataset: success, maxIterations, noStep, notPhysical, notConverged (no reason recorded), or ""
    // without a row; outdated where its file holds other data now.
    QString outcome(int dataset) const;

    // The run provenance file.
    const Run& run() const { return run_; }
    bool outOfDate(const std::function<std::string()>& templateIdentity) const;
    QString writeRun(const edi::Project& project, const Run& run);
    void rememberRun(Run run) { run_ = std::move(run); }
    // Called at open, while the model still represents the saved template.
    void migrateRunIdentity(const edi::Project& project, std::string current);
    // Results without a provenance file are taken as the template's they were opened with (kept in memory; a
    // save writes it).
    void assumeIdentity(std::string identity) { run_.identity = std::move(identity); }
    // A digest of what the template saves as (its structures, experiments and analysis): equal digests, equal
    // templates.
    static std::string templateIdentity(const edi::Project& project);

    // The size and digest of each of the seven result files, or that it is absent: a run that leaves them all the same
    // changed nothing. The refusal, if any.
    QString noteFiles(const edi::Project& project, QByteArray& note) const;
    // A fresh run's start or Reset fits: removes the result files, all or none; the in-memory provenance goes with
    // them. What clearFiles took away, put back when the run it was cleared for does not start. `aside` keeps a copy in the
    // project until then, so that no refusal, nor the app's end, loses it.
    struct Cleared {
        std::vector<std::pair<std::string, std::string>> files;
        std::vector<std::string> lost;  // results the archive holds that were gone before (edi::lost_scan_results)
        Run run;
        std::string aside;
        std::shared_ptr<QLockFile> held;  // while this app has them set aside
        bool found = false;               // left by an app that ended: there may be new results by now
    };
    // What an app that ended left set aside for a run that wrote nothing, to be put back. `kept`: where such results
    // stay, as there are others now and whose is not known. `earlier`: results an earlier version set aside and never
    // let go, kept because the project may hold no others. `why` when results are set aside and cannot be taken:
    // another app still has them, or they or their folder cannot be read. `foreign`: what stands where set-aside
    // results are kept but is no folder of the project's own (a link, a file); it is neither read nor changed.
    struct SetAside {
        std::optional<Cleared> results;
        QString why;
        QStringList foreign, earlier, kept;
    };
    SetAside setAside(const edi::Project& project) const;
    // Where results are set aside, from the project's folder; and that place, when it is a real folder, removed from a
    // copy of the project at `folder`.
    static QString setAsidePlace() { return QStringLiteral("analysis/.edi-set-aside"); }
    static void leaveSetAsideOut(const std::string& folder);
    // Refused with files in `taken`: whether they are gone is not known, so `taken` is to be put back.
    QString clearFiles(const edi::Project& project, Cleared& taken, bool keep = true);
    // The same without a copy; `cleared`: there was a result file.
    QString clearFiles(const edi::Project& project, bool& cleared) {
        Cleared taken;
        const QString refusal = clearFiles(project, taken, false);
        cleared = refusal.isEmpty() && !taken.files.empty();
        return refusal;
    }
    // Whether the results table holds a row, also of a point that misses a file now, or cannot be read. A note alone is
    // no result.
    static bool holdsNewResults(const edi::Project& project) { return readNewResults(project).value_or(true); }
    // The same, and none for a table that cannot be read.
    static std::optional<bool> readNewResults(const edi::Project& project);
    // The refusal, if any: `taken` is then still whole, to be put back again.
    // `kept` names the folder where they stay instead, as the scan holds others by now.
    QString putBack(const edi::Project& project, const Cleared& taken, QString* kept = nullptr);
    // The run has a dataset: what it replaces is let go.
    static void dropCleared(const Cleared& taken);
    // What was taken away stays in its folder, and each opening tells. Beside results that can be read the folder gets
    // a name that is never put back, as `replaced` does for the older of two. Returns the folder.
    static QString keepCleared(const edi::Project& project, const Cleared& taken, bool replaced = false);
    // Whether the project's folder holds fit results of the scan, even those of a run that finished no dataset.
    bool holdsResults(const edi::Project& project) const;
    // The provenance file's bytes (absent: none) in `bytes`; false when it is there but cannot be read.
    bool runFile(const edi::Project& project, std::optional<std::string>& bytes) const;
    // The provenance file replaced in one write set, the earlier one kept in `kept` until the swap is dropped or put
    // back.
    QString putRunFile(const edi::Project& project, const std::optional<std::string>& bytes);
    QString swapRunFile(const edi::Project& project, const std::optional<std::string>& bytes, std::string& kept);
    static void dropRunFile(const std::string& kept);
    QString restoreRunFile(const edi::Project& project, const std::string& kept);
    // How a write of the provenance file ended, as the project's folder holds it: the wanted text, the earlier one, or
    // neither yet.
    enum class Written { Published, Refused, Unsettled };
    // The provenance file replaced by `want` (none: removed), in one write; not written when it is so already.
    // `earlier` is what it held, `why` the reason unless it is published. The run held in memory stays.
    Written replaceRunFile(const edi::Project& project, const std::optional<std::string>& want,
                           std::optional<std::string>& earlier, QString& why);
    // What an unsettled write came to, once the folder can be settled.
    Written settleRunFile(const edi::Project& project, const std::optional<std::string>& want, QString& why);
    static std::string encodeRun(const Run& run);

    // The extracted values of a dataset: its row's, or those read in the background; nullptr while unknown or
    // when the read failed (`metadataError` says why).
    const std::vector<std::string>* extracted(int dataset) const;
    // Only what this session's own reads extracted, under the rules it was listed with (source()), never a results row.
    const std::vector<std::string>* listExtracted(int dataset) const;
    const edi::Project* source() const { return source_.get(); }
    QString metadataError(int dataset) const;
    // A dataset a view shows: its extracted values are read in the background if it has none yet, with the others
    // asked for in the same turn, one read per file; `metadataLoaded` reports them. Only what is shown is read: a
    // list's rows only while a list shows them (setListShown), a pause that resumes when one shows again; the
    // template's values (`forTemplate`) whatever is shown, as a fit starts from them.
    void want(int dataset, bool forTemplate = false);
    void setListShown(bool shown);
    // Whether a list's row is in the current demand (a shown list watches it): asked again at each batch, so a row
    // scrolled away or left on a hidden list is dropped, not read (edi ADR-0102 rule 6).
    void setRowDemanded(std::function<bool(int)> demanded) { row_demanded_ = std::move(demanded); }
    void stopMetadata();

   signals:
    void metadataLoaded(int first, int last);
    void dataChecked();  // which rows have other data now moved (checkData)

   private:
    // Replaces the index with a refused one saying why: no row, no count.
    void refuseIndex(const std::string& why);
    int indexRow(const edi::Project& project, const std::vector<std::string>& cells, const std::string& termination,
                 QString& error);
    struct OwnRun {
        std::optional<bool> new_pass;
        std::unordered_map<std::size_t, std::uint64_t> told;  // the digest of each row its events brought
    };
    std::optional<OwnRun> own_run_;
    // Reads the files of `run`, the one under way.
    void followRun(const edi::Project& project, const OwnRun& run);

    edi::ScanDatasets datasets_;
    // Raised at every change of datasets_, so sharedDatasets() copies it once per listing.
    std::uint64_t datasets_revision_ = 0;
    mutable std::shared_ptr<const edi::ScanDatasets> shared_datasets_;
    mutable std::uint64_t shared_revision_ = ~std::uint64_t{0};
    edi::ScanPlaces places_;
    // Every change goes through writableIndex.
    edi::ScanResultIndex& writableIndex();
    std::shared_ptr<edi::ScanResultIndex> index_ = std::make_shared<edi::ScanResultIndex>();
    // The results file as indexed: its size and modification time, none when it was not there.
    // One results generation: each scan state file's size and modification time (absent: none), taken
    // under the publication lock the index was read under.
    std::vector<std::optional<std::pair<std::uintmax_t, std::filesystem::file_time_type>>> indexed_stamp_;
    std::vector<std::optional<std::pair<std::uintmax_t, std::filesystem::file_time_type>>> stampOf(
        const edi::Project& project) const;
    void noteIndexedStamp(const edi::Project& project);
    void noteRunStamp(const edi::Project& project);
    // The analysis folder the stamp belongs to: the open project's own, never a staged copy's.
    std::filesystem::path stamped_dir_;
    // A series' rule for its results_experiments.csv rows (edi::SeriesBankRule), made once per load when first asked.
    mutable edi::SeriesBankRule bank_rule_;
    Run run_;
    struct MigratedRunIdentity {
        std::string before;
        std::string after;
    };
    std::optional<MigratedRunIdentity> migrated_run_;
    std::vector<std::optional<std::vector<std::string>>> metadata_;
    std::unordered_map<int, QString> metadata_errors_;
    std::vector<bool> asked_;
    std::vector<bool> in_flight_;  // a row a batch is reading now: one operation per row, a want meanwhile waits for it
    std::vector<int> wanted_;           // a list's rows, read only while a list shows
    std::vector<int> template_wanted_;  // the template's, read whatever is shown
    bool list_shown_ = false;
    std::function<bool(int)> row_demanded_;
    std::deque<int> loaded_;  // the datasets holding read values, oldest first (the cache is bounded)
    bool reading_ = false;    // one background read at a time
    std::uint64_t metadata_generation_ = 0;  // bumped by every listing; a read delivers only to its own
    std::shared_ptr<const edi::Project> source_;  // what the files' extract rules are read with
    bool whole_index_ = false;  // the index is as one read of the finished files gave it, no row written since
    std::shared_ptr<std::atomic<bool>> metadata_stop_;
    struct DataCheck;
    std::shared_ptr<DataCheck> data_check_;  // the check of the files under way (checkData)
    void checkDataFrom(std::size_t place, const std::shared_ptr<DataCheck>& check);
    void readWanted();
    QString readRun(const edi::Project& project);
    void migrateRunBytes(std::optional<std::string>& bytes) const;
    static QString decodeRun(const std::optional<std::string>& bytes, Run& run);
};

}  // namespace edi_app

#endif  // EDI_APP_SCAN_SESSION_HPP
