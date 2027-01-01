// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_REPORT_VIEW_MODEL_HPP
#define EDI_APP_REPORT_VIEW_MODEL_HPP

#include <QAbstractListModel>
#include <QByteArray>
#include <QDir>
#include <QHash>
#include <QImage>
#include <QList>
#include <QJSValue>
#include <QObject>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>
#include <utility>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <QtQml/qqmlregistration.h>

#include "edi/report_html.hpp"
#include "edi/report_model.hpp"

namespace edi {
struct ReportFile;
}

namespace edi_app {

class ProjectViewModel;

// One report Save report wrote, for QML: its file name, its format, when it was saved (in local time) and its state,
// "current", "out of date" (the report the project would make now differs from the one written) or "missing".
struct SavedReport {
    Q_GADGET
    QML_VALUE_TYPE(savedReport)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QString format MEMBER format CONSTANT)
    Q_PROPERTY(QString saved MEMBER saved CONSTANT)
    Q_PROPERTY(QString state MEMBER state CONSTANT)

   public:
    QString name;
    QString format;
    QString saved;
    QString state;
    bool operator==(const SavedReport&) const = default;
};

// The report's title block and summary, for QML, under the report model's own names.
struct ReportHeader {
    Q_GADGET
    QML_VALUE_TYPE(reportHeader)
    Q_PROPERTY(QString title MEMBER title CONSTANT)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QString authors MEMBER authors CONSTANT)
    Q_PROPERTY(QString description MEMBER description CONSTANT)
    Q_PROPERTY(QStringList structure_ids MEMBER structure_ids CONSTANT)
    Q_PROPERTY(QStringList experiment_ids MEMBER experiment_ids CONSTANT)
    Q_PROPERTY(QStringList sections MEMBER sections CONSTANT)
    Q_PROPERTY(QString generated MEMBER generated CONSTANT)

   public:
    QString title;
    QString name;
    QString authors;
    QString description;
    QStringList structure_ids;
    QStringList experiment_ids;
    QStringList sections;
    QString generated;
};

// The Report page (edi ADR-0036): the report model built from the project and the page's Contents and Export, given to
// QML as the model's JSON values, rebuilt once per coalesced change. Its options are the project's report settings
// (ADR-0036 §7), which the Contents boxes, the Embed checkbox and the Analysis page's correlation level and x axis
// edit; the page reads the model only, never the project.
// A report table's rows, one `cells` string per row (cells joined by U+001F, as ReportTable splits them), for the
// preview's lists. A long table's are the report's own and stay in C++, so thousands of points are never converted to QML
// values. New rows are one change of the rows that differ (ADR-0102 rule 2), so a row keeps its delegate while it exists.
class ReportRowsModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT

   public:
    explicit ReportRowsModel(QObject* parent = nullptr) : QAbstractListModel(parent) {}
    Q_INVOKABLE void setRows(const QStringList& rows);
    int rowCount(const QModelIndex& parent = QModelIndex()) const override { return parent.isValid() ? 0 : static_cast<int>(rows_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole + 1, "cells"}}; }

   private:
    QStringList rows_;
};

class ReportViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")
    // The report model as its JSON values (report_to_json), without the charts' data: the pattern presentations and
    // the structure scenes and drawings, which the chart controllers read from reportModel().
    Q_PROPERTY(QVariantMap model READ model NOTIFY modelChanged)
    // Whether `model` is a whole report: a first one is shown as its sections are made (edi ADR-0036).
    Q_PROPERTY(bool complete READ complete NOTIFY completeChanged)
    // The title block and the summary alone (edi::report_header), read from the project at once: what the page shows
    // while its first model is built.
    Q_PROPERTY(edi_app::ReportHeader header READ header NOTIFY headerChanged)
    // A cheap reader of the same model: reading `model` converts the whole report to a JS object each time, which a
    // reader that only needs to know a model was built should not pay for.
    Q_PROPERTY(int modelRevision READ modelRevision NOTIFY modelRevisionChanged)
    // The Contents keys left out (the model's `contents`), each with everything under it: the project's
    // `_report.excluded`, or the data when it states none.
    Q_PROPERTY(QStringList hidden READ hidden WRITE setHidden NOTIFY hiddenChanged)
    // Export: whether a saved report embeds its libraries, the project's `_report.html_offline` (online by default; the
    // owner, 2026-10-12).
    Q_PROPERTY(bool embedLibraries READ embedLibraries WRITE setEmbedLibraries NOTIFY embedLibrariesChanged)
    // Export: whether Save report writes the HTML (by default), the PDF and the CIF report, the project's
    // `_report.html`, `pdf` and `cif` (ADR-0036 §7).
    Q_PROPERTY(bool writesHtml READ writesHtml WRITE setWritesHtml NOTIFY writesHtmlChanged)
    Q_PROPERTY(bool writesPdf READ writesPdf WRITE setWritesPdf NOTIFY writesPdfChanged)
    Q_PROPERTY(bool writesCif READ writesCif WRITE setWritesCif NOTIFY writesCifChanged)
    // The reports Save report wrote, one per `_report_file` row.
    Q_PROPERTY(QList<edi_app::SavedReport> savedReports READ savedReports NOTIFY savedReportsChanged)
    // The figures the last save was given, by name (structure-0, pattern-1, evolution-2, ...): what its PDF shows.
    Q_PROPERTY(QStringList lastSavedFigures MEMBER last_saved_figures_ NOTIFY lastSavedFiguresChanged)
    // The name Save report gives its files, without the format's extension: the project's short name, else "report".
    Q_PROPERTY(QString fileStem READ fileStem NOTIFY fileStemChanged)
    // The Report page is shown. Only then does a change rebuild the model at once; otherwise the next read of the
    // model rebuilds it, so a reader never sees a stale one and a hidden page costs nothing per change.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    // The app's palette (a token of edi::colour_scheme_from_name), whose light colours the report's charts take.
    Q_PROPERTY(QString colourScheme READ colourScheme WRITE setColourScheme NOTIFY colourSchemeChanged)
    // The project's calculation or fit is in flight or owed, so the model is not yet its outcome; a save waits for it.
    Q_PROPERTY(bool calculating READ calculating NOTIFY calculatingChanged)

   public:
    ReportViewModel(ProjectViewModel& project, QObject* parent);

    bool complete() const { return !report_.sections.empty() && holds_whole_; }
    QVariantMap model() const {
        ensureBuilt();
        return model_;
    }
    ReportHeader header() const;
    QJsonObject traceViewState() const {
        return {{"view", "V12/report"}, {"shown", active_}, {"dirty", !current()},
                {"generation", static_cast<qint64>(adopted_generation_)}, {"index_end", adopted_index_end_}};
    }
#if EDI_UI_INSTRUMENTATION
    const QVariantMap& traceAcceptedModel() const { return model_; }
    qint64 traceAcceptedProjectRevision() const { return trace_project_revision_; }
    qint64 traceCompletedRefreshes() const { return trace_completed_refreshes_; }
    QJsonObject traceCurrentWork() const;
#endif
    int modelRevision() const {
        ensureBuilt();
        return model_revision_;
    }
    const edi::ReportModel& reportModel() const {
        ensureBuilt();
        return report_;
    }
    bool active() const { return active_; }
    void setActive(bool active);
    // Whether an edit or new scan results came since the report last marked itself stale; showing a dataset is neither.
    bool behind() const { return input() != marked_input_; }
    QString colourScheme() const { return colour_scheme_; }
    void setColourScheme(const QString& scheme);
    bool calculating() const;
    // The model's pattern of an experiment and its structure of a structure id; null when it has none.
    const edi::ReportPattern* pattern(const QString& experiment) const;
    const edi::ReportStructure* structure(const QString& id) const;
    // An experiment's reliability text in the model (edi::reliability_text); empty with none.
    Q_INVOKABLE QString reliability(const QString& experiment) const;
    // A long table's rows, by the key the model gives it (`rows_key`), as a list model, and an evenly spread sample of
    // at most 200 of them, each row's cells joined by U+001F, which the table splits to measure its columns on.
    Q_INVOKABLE QObject* rowsModel(const QString& key);
    Q_INVOKABLE QStringList sampleRows(const QString& key) const;
    // The report's figures that miss what the project holds, one line each: an experiment with a linked structure
    // whose pattern has no calculated curve, or a structure with atom sites whose view has no atoms. Empty when whole.
    Q_INVOKABLE QStringList figureGaps() const { return figure_gaps_; }
    QStringList hidden() const;
    void setHidden(const QStringList& keys);
    bool embedLibraries() const;
    void setEmbedLibraries(bool on);
    bool writesHtml() const { return writes("html"); }
    void setWritesHtml(bool on) { setWrites("html", on); }
    bool writesPdf() const { return writes("pdf"); }
    void setWritesPdf(bool on) { setWrites("pdf", on); }
    bool writesCif() const { return writes("cif"); }
    void setWritesCif(bool on) { setWrites("cif", on); }
    QList<SavedReport> savedReports() const;
    QString fileStem() const;

    // The page shows this part now and it is not made yet: the report being made makes it next. A part is named by its
    // section ("structures" or "experiments") and its id, as its place in the list can be another's in the next report.
    // `category` is the one read in it, empty above the first. Empty for none. What the report being made does not have
    // answers with partRemoved, whenever it is asked for.
    Q_INVOKABLE void showsPart(const QString& section, const QString& id, const QString& category = {});
    // Whether two parts of the model hold the same: a built model repeats a part as a new object.
    Q_INVOKABLE bool samePart(const QJSValue& part, const QJSValue& other) const {
        return part.toVariant() == other.toVariant();
    }
    // Whether the page shows this part as the report being made has it; always, when none is being made.
    Q_INVOKABLE bool partMade(const QString& section, const QString& id) const {
        return running_generation_ == 0 || made_parts_.contains({section.toStdString(), id.toStdString()});
    }
    // A Contents box: includes or leaves out the item of `key`.
    Q_INVOKABLE void setIncluded(const QString& key, bool included);
    // Save report (ADR-0036 §7): each ticked format written into the project's `reports/` as `<short name>.html` or
    // `.pdf` (the browser also downloads it), then its `_report_file` row, through crysta's writer of
    // `reports/report.edi` alone. The HTML carries the chart libraries when embedLibraries is set; the PDF's figures
    // are the images setFigure gave since the last save, and its text is in `fontFamily`. Unticked formats' files and
    // rows are left as they are. A format that cannot be written leaves its old file and stops the formats after it;
    // the files written before it keep their rows. Answers with saved, or saveFailed for each failure.
    Q_INVOKABLE void saveReport(const QString& fontFamily);
    // Brings the model up to date now, before a save takes the preview's figures: the figures, the text and the written
    // digests then come from one build. saveReport refuses figures taken from another build.
    Q_INVOKABLE void prepareSave();
    // One of the preview's figures for the next save's PDF, by its name in the static text (structure-0, pattern-1,
    // ...); a null image is left out.
    Q_INVOKABLE void setFigure(const QString& name, const QImage& image);
    // A save whose figures of these names (as setFigure's) could not be drawn: it writes nothing, and saveFailed names
    // them by their structure, experiment or parameter.
    Q_INVOKABLE void refuseMissingFigures(const QStringList& names);
    // Builds the model again from the project; the project calls it once per coalesced change, and when the Analysis
    // page's correlation level changes.
    void refresh();
    // Whether a save is taking the preview's figures, from prepareSave until it has written or refused. A refresh that
    // no edit asked for waits for its end then, and is made there: it would only make the same report again.
    bool holdRefresh();

   signals:
#if EDI_UI_INSTRUMENTATION
    void traceIndexInvalidated(qint64 index_end, qint64 project_revision);
#endif
    void modelChanged();
    void partsMadeChanged();  // a report begins to be made, or a part of it is on view
    // What the page asked for is not in the report being made: the category, whose part is there still, or the whole
    // part, `category` then empty. It names what it answers, as the page may read something else by now.
    void partRemoved(const QString& section, const QString& id, const QString& category);
    void modelRevisionChanged();     // with modelChanged
    void headerChanged();            // with modelChanged
    void completeChanged();          // with modelChanged
    void hiddenChanged();
    void embedLibrariesChanged();
    void writesHtmlChanged();
    void writesPdfChanged();
    void writesCifChanged();
    void savedReportsChanged();
    void lastSavedFiguresChanged();  // with savedReportsChanged
    void fileStemChanged();
    void activeChanged();
    void colourSchemeChanged();
    void calculatingChanged();
    void saved(const QString& location);
    void saveFailed(const QString& message);

   private:
    // A structure or an experiment of a report: its section and its id.
    using Part = std::pair<std::string, std::string>;
    // What the page reads: a part and the category in it.
    struct Place {
        Part part;
        std::string category;
    };
    // The place in view, written by the page and read by the build's thread.
    struct InView {
        Place get() const {
            const std::lock_guard<std::mutex> lock(mutex);
            return place;
        }
        void set(Place next) {
            const std::lock_guard<std::mutex> lock(mutex);
            place = std::move(next);
        }

       private:
        mutable std::mutex mutex;
        Place place;
    };
    // Where `report` has the part, counted as edi::ReportInView does; none when it is not in it.
    static std::optional<std::size_t> placeOf(const edi::ReportModel& report, const Part& part);
    static Part partAt(const edi::ReportModel& report, std::size_t place);
    // What a build reads, taken on the GUI thread: a copy of the report's input and the app's choices.
    struct Inputs {
        std::shared_ptr<const edi::Project> input;
        edi::ReportOverrides choices;
        bool vesta = false;
        std::vector<std::size_t> colour_positions;
        std::vector<edi::StructureMark> structure_marks;
        std::vector<std::string> formats;  // the formats of the saved reports on disk, whose digests are judged
        bool embed = false;
        std::shared_ptr<const edi::ReportLibraries> libraries;
        std::shared_ptr<const InView> in_view;  // see showsPart
        std::function<bool()> wanted;           // whether no newer request replaced this one
        bool renews = false;  // a whole report is on view, which stays but for the parts in view
        std::string generated;  // the time the report states (report_time_); empty: when it is made
    };
    // What a build makes, on any thread: the model, its JSON and QML text, and the saved reports' digests.
    struct Built {
        edi::ReportModel report;
        std::string json;
        QVariantMap model;
        edi::ReportOptions options;
        std::optional<edi::ReportModel> judged;
        std::optional<std::string> cif_digest;
        QHash<QString, QString> digests;  // by format
        QHash<QString, QStringList> rows;  // long tables' rows, moved out of `model`, by key
        QStringList figure_gaps;           // see figureGaps()
        bool whole = false;                // for showPart: nothing of the report is missing
        std::optional<std::size_t> renewed = {};  // for showRenewed: where `report` has the part made for the view
        Place asked = {};                  // for showRenewed: the place the page had asked for
    };
    Inputs prepare() const;
    // The part in view, one for each report being made: what the page asked of an earlier one does not steer the next.
    std::shared_ptr<InView> in_view_ = std::make_shared<InView>();
    // Fills the model for QML and its long tables' rows from the report.
    static void present(Built& built);
    // Gets the report made so far, on the build's thread; answers false when the build is no longer wanted.
    using Deliver = std::function<bool(Built&&)>;
    static Built make(const Inputs& inputs, const Deliver& deliver = {});
    void show(Built&& built) const;
    // Shows a report not whole yet, in place of none: a save, and every page that has one, takes whole ones only.
    void showPart(Built&& built);
    // Shows one part of a report being made in place of that part of the whole one on view.
    void showRenewed(Built&& built);
    // Takes a build's results; whether the model changed.
    bool adopt(Built&& built) const;
    // Builds the model from the project now, on the GUI thread (a save, or a read while the page is hidden); whether
    // it changed.
    bool build() const;
    // Builds the model on a worker and announces it when it lands, unless a newer request replaced it (ADR-0102 rule 3).
    void requestBuild();
    void startBuild(std::uint64_t generation);
    // A read while a change is pending builds the model first. A model the read changed is announced afterwards, so
    // the readers that read it before (the chart controllers) read it again.
    void ensureBuilt() const;
    // Announces a rebuilt model, and the file stem when the model's name changed it.
    void publishModel();
    // Whether Save report writes `format`, and the edit that sets it.
    bool writes(const char* format) const;
    void setWrites(const char* format, bool on);
    // The vendored chart libraries, read once; null when one cannot be read.
    const edi::ReportLibraries* libraries() const;
    // The project's `reports/` folder.
    QString reportsDirectory() const;
    // What the report is built from: a scan's stored template, else the project.
    const edi::Project& reportInput() const;
    // The model the saved reports' rows are judged by (edi::report_file_options): report_ when the page shows the
    // default scheme and the first experiment's correlations, else one built with those, on its first use after a
    // change.
    const edi::ReportModel& judged() const;
    // The digest of the CIF report the project makes now, on its first use after a change; empty when crysta cannot
    // make one.
    const std::string& cifDigest() const;

    // The images setFigure gave since the last save, handed over to this one; their names become lastSavedFigures.
    QHash<QString, QImage> takeFigures();
    // Writes `bytes` as the file `name` of the reports folder; whether it was written. Empty bytes are not.
    bool storeReportFile(const edi::Project& project, const QDir& reports, const QString& name,
                         const QByteArray& bytes);
    // Takes a format, its bytes and their digest; whether the file was written.
    using FormatWriter = std::function<bool(const char*, const QByteArray&, const std::string&)>;
    // Makes each ticked format and gives it to `write`, up to the first failure; whether all were written.
    bool writeTickedFormats(const QHash<QString, QImage>& images, const QString& fontFamily, const FormatWriter& write);
    // Records the written files' rows in reports/report.edi; whether that worked.
    bool recordWrittenFiles(const std::vector<edi::ReportFile>& rows, const QDir& reports);

    ProjectViewModel& project_;
    // What the hidden, embedLibraries, writes and fileStem properties last announced.
    QStringList published_hidden_;
    bool published_embed_ = false;
    bool published_writes_html_ = true, published_writes_pdf_ = false, published_writes_cif_ = false;
    QString published_file_stem_;
    mutable std::optional<edi::ReportLibraries> libraries_;
    bool active_ = false;
    QString colour_scheme_ = QStringLiteral("main");
    // The model, rebuilt on a read when a change arrived while the page was hidden (`dirty_`).
    mutable bool dirty_ = true;
    // The project revision and the scan results' end the report last marked itself stale for.
    std::pair<qint64, qint64> marked_input_{-1, -1};
    std::pair<qint64, qint64> input() const;
    mutable edi::ReportModel report_;
    mutable std::string json_;  // the last whole report's JSON: a rebuild that writes the same announces nothing
    mutable std::size_t shown_sections_ = 0;  // how many sections of a report not whole yet are shown
    mutable bool shown_whole_ = false;        // the running build's whole report is on view, its saved reports not judged yet
    mutable bool holds_whole_ = false;        // the report on view is a whole one, whatever build it is from
    mutable bool renewed_ = false;            // parts of a later report than json_'s are on view (showRenewed)
    std::set<Part> made_parts_;               // see partMade
    std::set<Part> build_parts_;              // what the report being made has
    mutable QVariantMap model_;
    mutable int model_revision_ = 0;
    // The options report_ was built with, and judged()'s model when its choices are not the default ones.
    mutable edi::ReportOptions options_;
    mutable std::optional<edi::ReportModel> judged_;
    mutable std::optional<std::string> cif_digest_;
    mutable QHash<QString, QString> digests_;  // the saved reports' digests by format, from the last build
    mutable QStringList figure_gaps_;             // the last build's figureGaps()
    mutable QHash<QString, QStringList> rows_;    // long tables' rows by key, from the last build
    QHash<QString, ReportRowsModel*> rows_models_;
    // One request state for the model (ADR-0102 rules 1 and 3, ADR-0020): `build_generation_` is the newest wanted
    // build, `adopted_generation_` the one the model holds. One request can run and one newer request can wait for
    // its turn. The queued generation is issued when the request replaces its predecessor and kept when it starts.
    // The project is copied only when starting the build. Hiding withdraws outstanding work, and the page catches up
    // when shown. `wanted_` lets a worker skip a request that no longer needs to run.
    mutable std::uint64_t build_generation_ = 0;
    mutable std::uint64_t adopted_generation_ = 0;
    qint64 adopted_index_end_ = 0;
#if EDI_UI_INSTRUMENTATION
    mutable qint64 trace_project_revision_ = 0;
    qint64 trace_completed_refreshes_ = 0;
    std::uint64_t trace_work_generation_ = 0;
    std::uint64_t trace_parts_generation_ = 0;  // the newest build of which a part was shown
#endif
    std::uint64_t running_generation_ = 0;
    // The time the page's next report states, from when its header is read or its build begins until that build ends, so
    // the title block shown first stays as it is.
    mutable std::string report_time_;
    mutable std::uint64_t queued_generation_ = 0;
    mutable bool running_withdrawn_ = false;
    std::shared_ptr<std::atomic<std::uint64_t>> wanted_ = std::make_shared<std::atomic<std::uint64_t>>(0);
    // The model is the newest wanted one.
    bool current() const { return !dirty_ && adopted_generation_ == build_generation_; }
    // Withdraws the latest request (hidden page or a synchronous save).
    void withdrawBuilds() const;
    void endFigures();
    std::uint64_t figures_generation_ = 0;  // the build prepareSave brought the model to
    bool taking_figures_ = false;
    bool refresh_held_ = false;  // asked for while the figures were taken (holdRefresh)
    QHash<QString, QImage> figures_;  // setFigure's images, which the next save takes
    QStringList last_saved_figures_;
};

}  // namespace edi_app

#endif  // EDI_APP_REPORT_VIEW_MODEL_HPP
