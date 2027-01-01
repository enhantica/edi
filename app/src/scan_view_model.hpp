// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_SCAN_VIEW_MODEL_HPP
#define EDI_APP_SCAN_VIEW_MODEL_HPP

#include <QFont>
#if EDI_UI_INSTRUMENTATION
#include <QJsonObject>
#endif
#include <QObject>
#include <QTimer>
#include <deque>
#include <map>
#include <set>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <algorithm>
#include <limits>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "edi/presentation.hpp"
#include "edi/model.hpp"
#include "edi/scan.hpp"
#include "edi/scan_views.hpp"

namespace edi_app {

// Every scan file opened for the Stacked and Map views (their patterns and scan values), and separately for a list's
// or the template's extract values, counted for the desk check of edi ADR-0102 rule 6 (the demo driver's
// count-scan-reads); never read by the app itself.
std::atomic<long long>& scanFileReads();
std::atomic<long long>& listFileReads();

class ScanSession;

// The stacked patterns and the 2D map (edi ADR-0041) of a scan, or of a joint fit's experiments: every dataset's
// measured points, a scan's read in the background once a view is shown, a joint fit's taken from its experiments,
// each with its row on the vertical axis (a scan's first extracted value, else its place). The views reduce the points
// for what they show (edi::scan_trace, edi::scan_pixel_values) each time they draw.
class ScanViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")
    // A view shows the scan: its datasets are read, once.
    Q_PROPERTY(bool wanted READ wanted WRITE setWanted NOTIFY wantedChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // How many datasets are processed so far (read or refused); `failed` of them could not be read, and draw nothing.
    Q_PROPERTY(int loaded READ loaded NOTIFY loadedChanged)
    // Some row has points to draw, also while an edit has them read again: the views stay up with the rows they have.
    Q_PROPERTY(bool hasPatterns READ hasPatterns NOTIFY hasPatternsChanged)
    // The patterns asked for and not read yet: the views read only what they show (the owner, 2026-11-21).
    Q_PROPERTY(int pending READ pending NOTIFY pendingChanged)
    Q_PROPERTY(int failed READ failed NOTIFY failedChanged)
    // Bumped whenever the columns or the rows change, for the views to draw again.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    // The x axis: the pattern's own (2θ or TOF), or d-spacing when asked for and a current d column gives it (as the
    // pattern chart: without one the views stay on their own axis). xMin and xMax are on the axis shown, over every
    // dataset read.
    Q_PROPERTY(bool dSpacing READ dSpacing WRITE setDSpacing NOTIFY dSpacingChanged)
    // The x axis by token, as PatternChartController's: "native", "d_spacing", "q" or "sin_theta_over_lambda". Q and
    // sinθ/λ are placed on d, then converted (edi::d_on_axis); dShown is true on all three.
    Q_PROPERTY(QString xAxis READ xAxis WRITE setXAxis NOTIFY xAxisChanged)
    Q_PROPERTY(bool dShown READ dShown NOTIFY dShownChanged)
    // Whether d can be shown: a scan's template, or every experiment of a joint fit, has a current d column.
    Q_PROPERTY(bool dAvailable READ dAvailable NOTIFY dAvailableChanged)
    // Rows by file index although the scan extracts a value (the Map's y choice).
    Q_PROPERTY(bool rowsByIndex READ rowsByIndex WRITE setRowsByIndex NOTIFY rowsByIndexChanged)
    // Only the included range (the pattern charts' eraser button, one app setting): xMin and xMax run from the first
    // to the last point outside every excluded region.
    Q_PROPERTY(bool includedOnly READ includedOnly WRITE setIncludedOnly NOTIFY includedOnlyChanged)
    // Some dataset has a background to subtract (Pattern::background): the subtract button is offered.
    Q_PROPERTY(bool backgroundAvailable READ backgroundAvailable NOTIFY backgroundAvailableChanged)
    Q_PROPERTY(QString xTitle READ xTitle NOTIFY xTitleChanged)
    // Whether the pattern's own axis is time-of-flight (else 2θ), and the title of the extracted value the rows can
    // be placed by (empty without an extract rule).
    Q_PROPERTY(bool timeOfFlight READ timeOfFlight NOTIFY timeOfFlightChanged)
    Q_PROPERTY(QString valueTitle READ valueTitle NOTIFY valueTitleChanged)
    Q_PROPERTY(QString rowTitle READ rowTitle NOTIFY rowTitleChanged)
    // The other order the rows can take, by name (the owner, 2026-10-22): "file" for a scan's datasets, which share a
    // datablock and differ by file, "datablock" for a joint fit's experiments.
    Q_PROPERTY(QString orderName READ orderName NOTIFY orderNameChanged)
    // Each dataset's label for its row, by the order shown: its scan value with its unit, its file's name, or its
    // datablock's name.
    Q_PROPERTY(QStringList rowTexts READ rowTexts NOTIFY rowTextsChanged)
    // Bumped when rowTexts changes: what a label reads rowText by, so it is evaluated only then.
    Q_PROPERTY(int rowTextsRevision READ rowTextsRevision NOTIFY rowTextsRevisionChanged)
    // Whether the rows sit at their scan values (else in order, by file or datablock, one equal band each).
    Q_PROPERTY(bool rowsByValue READ rowsByValue NOTIFY rowsByValueChanged)
    Q_PROPERTY(double xMin READ xMin NOTIFY xMinChanged)
    Q_PROPERTY(double xMax READ xMax NOTIFY xMaxChanged)
    Q_PROPERTY(double rowMin READ rowMin NOTIFY rowMinChanged)
    Q_PROPERTY(double rowMax READ rowMax NOTIFY rowMaxChanged)
    // The lowest and the highest row itself (not its extent): the range of scan values the rows stand for.
    Q_PROPERTY(double rowLowest READ rowLowest NOTIFY rowLowestChanged)
    Q_PROPERTY(double rowHighest READ rowHighest NOTIFY rowHighestChanged)
    // A joint fit's experiments rather than a scan's datasets: rows by place, each labelled with its experiment's name.
    Q_PROPERTY(bool joint READ joint NOTIFY jointChanged)
    // Whether every dataset has the same native axis (2θ or TOF): a joint fit of a 2θ and a TOF experiment does not,
    // and is shown on d only, once a calculation has given it.
    Q_PROPERTY(bool nativeShared READ nativeShared NOTIFY nativeSharedChanged)
    Q_PROPERTY(QStringList rowLabels READ rowLabels NOTIFY rowLabelsChanged)
    // The first refusal of a read, if any (the other datasets are still read).
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    // Why the rows are placed by file index although the scan has an extract rule: the first dataset without a number
    // to place it by. Empty otherwise.
    Q_PROPERTY(QString rowNote READ rowNote NOTIFY rowNoteChanged)
    // A series of joint fits (edi ADR-0089 point 5): each row a point, drawn on d from the experiment `rowsExperiment`
    // (a place in `seriesExperiments`) or, at -1, from every experiment together, each divided by its fitted scale.
    Q_PROPERTY(bool series READ series NOTIFY seriesChanged)
    Q_PROPERTY(QStringList seriesExperiments READ seriesExperiments NOTIFY seriesExperimentsChanged)
    Q_PROPERTY(int rowsExperiment READ rowsExperiment WRITE setRowsExperiment NOTIFY rowsExperimentChanged)
    // The Rows switch (the owner, 2026-11-16): rows by the series variable (one bank across the series, the bank
    // `rowsExperiment`) or by bank (every bank at the point `bankPoint`, each its own row on d).
    Q_PROPERTY(bool rowsByBank READ rowsByBank WRITE setRowsByBank NOTIFY rowsByBankChanged)

   public:
    explicit ScanViewModel(QObject* parent);
    ~ScanViewModel() override;

    // The scan's datasets after a load or a refresh, the project they belong to and the first extract rule's title;
    // what was read is dropped and read again when a view next shows.
    void setScan(const ScanSession* session, const edi::Project* project, const QString& extracted_title);
    // A joint fit's experiments, read from the project as it is now; null (or a project that is not a joint fit of
    // several experiments) shows nothing. A scan set later replaces them.
    void setJoint(const edi::Project* project);
    // After a calculation: the d axis takes the project's current conversion, a scan's excluded regions the template's.
    void setConversion(const edi::Project* project);
    // After an edit, before any calculation of it: the excluded regions alone, when they changed.
    void followRegions(const edi::Project* project);

#if EDI_UI_INSTRUMENTATION
    // Actual model listing, captured from the files the view model adopted, plus the independent session encoding.
    const QJsonObject& traceSource() const { return trace_source_; }
    static QJsonObject traceSource(const edi::ScanDatasets& datasets);
#endif
    // Whether a dataset's points have come, or its file was found unreadable. Its generation does not tell: a new axis
    // gives those not read yet one too.
    bool datasetRead(std::size_t dataset) const {
        return dataset < state_.size() && state_[dataset] == State::Read;
    }

    bool wanted() const { return wanted_; }
    void setWanted(bool wanted);
    int count() const { return static_cast<int>(patterns_.size()); }
    int loaded() const { return loaded_; }
    bool hasPatterns() const;
    int pending() const { return pending_; }
    // The datasets a view shows, `who` naming the view: only those are read (Stacked's drawn curves, Map's pixel rows),
    // the views' requests together, in their order. Before any request, an even sample of the scan is read so that a
    // view has rows to show and ask from. An empty list withdraws the view's request.
    void request(const void* who, std::vector<std::size_t> datasets);
    // A view showing the scan, or no longer showing it. While none shows it nothing more is read (a batch under way
    // finishes): not the rows asked for, not the scan values, not the first rows; showing one again resumes.
    void setShown(const void* who, bool shown);
    // The demand's size and how much of it is still unread, for the desk check's log.
    int demandSize() const;
    int unreadDemanded() const;
    int failed() const { return failed_; }
    int revision() const { return revision_; }
    QString xTitle() const { return x_title_; }
    bool timeOfFlight() const { return mode_ != edi::BeamModeEnum::CONSTANT_WAVELENGTH; }
    bool joint() const { return joint_; }
    bool series() const { return series_; }
    QStringList seriesExperiments() const { return series_experiments_; }
    int rowsExperiment() const { return rows_experiment_; }
    void setRowsExperiment(int experiment);
    bool rowsByBank() const { return rows_by_bank_; }
    void setRowsByBank(bool on);
    // The point and the bank the series' charts show: by bank the rows are the point's banks, by the variable the
    // rows are the bank's points.
    void setSeriesFocus(int point, int bank);
    bool nativeShared() const { return native_shared_; }
    QStringList rowLabels() const { return row_labels_; }
    QString valueTitle() const { return has_values_ ? extracted_title_ : QString(); }
    QString rowTitle() const { return row_title_; }
    QString orderName() const { return joint_ ? tr("datablock") : tr("file"); }
    QStringList rowTexts() const { return row_texts_; }
    int rowTextsRevision() const { return row_texts_revision_; }
    bool rowsByValue() const { return rows_by_value_; }
    double xMin() const { return axis_min_; }
    double xMax() const { return axis_max_; }
    bool dSpacing() const { return axis_ == edi::PatternAxis::DSpacing; }
    void setDSpacing(bool on);
    QString xAxis() const;
    void setXAxis(const QString& token);
    bool dShown() const { return d_shown_; }
    bool dAvailable() const { return d_available_; }
    bool rowsByIndex() const { return rows_by_index_; }
    bool includedOnly() const { return included_only_; }
    bool backgroundAvailable() const { return background_available_; }
    void setIncludedOnly(bool on);
    void setRowsByIndex(bool on);
    double rowMin() const { return row_min_; }
    double rowMax() const { return row_max_; }
    double rowLowest() const { return row_lowest_; }
    double rowHighest() const { return row_highest_; }
    QString error() const { return error_; }
    QString rowNote() const { return row_note_; }

    // A dataset's label for its row (rowTexts' entry), empty when there is none.
    Q_INVOKABLE QString rowText(int dataset) const {
        return dataset >= 0 && dataset < row_texts_.size() ? row_texts_.at(dataset) : QString();
    }
    // The widest label text of the rows `shown` marks (true by dataset), in `font`; in pixels.
    Q_INVOKABLE double widestRowText(const QList<int>& shown, const QFont& font) const;
    // The dataset whose row holds `row` on the vertical axis, or -1.
    Q_INVOKABLE int datasetAt(double row) const;
    // A dataset's row on the vertical axis, NaN when it has none yet.
    Q_INVOKABLE double rowOf(int dataset) const;
    // The lower and upper edge of a dataset's row extent (halfway to its neighbours), NaN when it has none yet.
    Q_INVOKABLE double rowLowEdge(int dataset) const;
    Q_INVOKABLE double rowHighEdge(int dataset) const;

    // Per dataset, in scan order: its measured points (empty until read) with x on the axis shown (NaN where that axis
    // has no value), its excluded ranges on the axis shown, its row and its row's extent.
    struct Pattern {
        std::vector<double> x, intensity, shown;
        std::vector<std::pair<double, double>> excluded, excluded_shown;  // native, and on the axis shown
        std::vector<std::pair<double, double>> unmeasured;                // of those, a scan's file's own points not measured
        // One per point: 1 where it was not measured, and where no fit takes it (that, or an excluded region). The views
        // judge a point by `out`, never by where it falls on the axis shown: the ranges are what they shade.
        std::vector<char> dead, out;
        // One per point: 1 where an excluded range parts a fitted point from the fitted point before it (edi::line_breaks),
        // so with only the included range no line joins them.
        std::vector<char> breaks;
        // The first and last fitted point on the axis shown.
        double kept_low = std::numeric_limits<double>::infinity();
        double kept_high = -std::numeric_limits<double>::infinity();
        std::vector<double> d;                                            // a joint fit's experiment's own d column
        // The project's background at each point (edi::has_background, the calculated background column): a scan's
        // template's, linear between its rows, NaN beyond them; a joint fit's experiment's own. Empty: none is set.
        std::vector<double> background;
        // A series row's one bank (one experiment's file of a point), or -1 with several merged, and the scale its
        // intensity was divided by.
        int bank = -1;
        double scale = 1.0;
        // The bytes a series row took before its narrowest excluded ranges were left out (boundSeries); 0 with all there.
        std::size_t whole = 0;
        // Changes whenever the points or their place on the axis shown change: a view's cached reduction of the
        // pattern holds while it is the same.
        std::uint64_t generation = 0;
        std::uint64_t range_generation = 0;
        bool range_included = false;
        double range_low = std::numeric_limits<double>::infinity();
        double range_high = -std::numeric_limits<double>::infinity();
    };
    const std::vector<Pattern>& patterns() const { return patterns_; }
    // What the rows of a series hold together, and the most they may (edi ADR-0089 point 5).
    std::size_t seriesBytes() const;
    void setSeriesBudget(std::size_t bytes) { series_budget_ = bytes; }
    const std::vector<double>& rows() const { return rows_; }
    const std::vector<edi::ScanRowSpan>& spans() const { return spans_; }

   signals:
    void wantedChanged();
    void countChanged();
    void loadedChanged();
    void hasPatternsChanged();
    void pendingChanged();
    void failedChanged();
    void revisionChanged();
    void xTitleChanged();
    void timeOfFlightChanged();
    void valueTitleChanged();
    void dSpacingChanged();
    void xAxisChanged();
    void dShownChanged();
    void dAvailableChanged();
    void rowsByIndexChanged();
    void includedOnlyChanged();
    void rowTitleChanged();
    void orderNameChanged();
    void rowTextsChanged();
    void rowTextsRevisionChanged();
    void rowsByValueChanged();
    void xMinChanged();
    void xMaxChanged();
    void rowMinChanged();
    void rowMaxChanged();
    void rowLowestChanged();
    void rowHighestChanged();
    void errorChanged();
    void rowNoteChanged();
    void jointChanged();
    void seriesChanged();
    void seriesExperimentsChanged();
    void rowsExperimentChanged();
    void rowsByBankChanged();
    void nativeSharedChanged();
    void rowLabelsChanged();
    void backgroundAvailableChanged();

   private:
    void start();
    void stop();
    // One dataset's read: its points, its scan value; an unreadable pattern's refusal, or why a readable one has no
    // scan value.
    struct Read {
        std::vector<double> x, intensity;
        std::vector<std::pair<double, double>> unmeasured;  // the file's own points that were not measured
        std::vector<char> dead;                             // the same, one per point
        std::vector<char> out, breaks;                      // a series row's marks, by its banks' own regions
        std::vector<std::pair<double, double>> excluded;    // and its excluded ranges on d
        double value = std::numeric_limits<double>::quiet_NaN();
        QString value_text;  // the value as the file writes it
        QString error, value_problem;
        bool value_tried = false;  // its extract rules were run (a pattern that failed first never gets that far)
        int bank = -1;  // a series row of one bank, and its scale
        double scale = 1.0;
    };
    // One file's points into `read`; throws where the pattern cannot be read or has no x range.
    static void readPattern(const std::string& directory, const std::string& digest, const std::string& file,
                            edi::BeamModeEnum mode,
                            const edi::InstrumentPreset& known, Read& read);
    // One file's scan value into `read`, or why it has none.
    static void readValue(const edi::Project& source, const std::string& directory, const std::string& file, Read& read);
    void readNext();
    // A scan's row leaves out the template's regions and its own file's unmeasured points.
    void exclude(Pattern& pattern) const;
    // A batch's units in the order read, each with whether only its scan value is read (a dataset no view shows,
    // whose value still places the rows).
    struct Unit {
        std::size_t index = 0;
        bool value_only = false;
        bool with_value = false;  // its scan value is read too: the rows are placed by value and it has none yet
    };
    // The next batch: up to kBatch patterns the views ask for or, with none left, as many files' scan values.
    std::vector<Unit> nextUnits();
    void deliver(const std::vector<Unit>& units, std::vector<Read>& done);
    // What is read next: the views' requests, or before any the even sample; then, for an extract rule, the other
    // datasets' values alone.
    void planReads();
    // Of the datasets a view asks for: one whose file could not be read is read again when the view did not ask for it
    // before. And any shown row without its narrowest excluded ranges, once its share of the budget holds them all.
    void readAgain(const std::vector<std::size_t>& datasets, const std::vector<std::size_t>& before);
    std::map<std::size_t, QString> failures_;  // why a pattern could not be read
    void publishFailures();
    // Keeps a series' rows within their budget: those no view asks for go first, the longest held before the others.
    // When the rows shown alone exceed it, each keeps its widest excluded ranges only, and every break of its line.
    void boundSeries();
    std::size_t series_budget_ = std::size_t{64} << 20;
    bool takeKnownValue(std::size_t unit, bool setState = true);
    void resetReads();
    enum class State : std::uint8_t { Unread, Reading, Read, ValueOnly };
    std::vector<State> state_;
    std::map<const void*, std::vector<std::size_t>> requests_;
    std::set<const void*> shown_;  // the views that show the scan now: nothing is read while there are none  // a view has asked since the reads were last reset: no request then means all are hidden
    std::deque<std::size_t> queue_;  // patterns to read, in order
    bool reading_ = false;           // a batch is out
    int pending_ = 0;
    int reading_patterns_ = 0;  // patterns in the batch out
    int values_known_ = 0;  // datasets whose scan value was looked for (read whole or for the value alone)
    std::vector<bool> value_seen_;
    std::deque<std::size_t> value_queue_;  // the files whose scan value the rows' placement still needs
    std::vector<bool> value_reading_;  // a value-only read under way: a coordinate is tracked apart from its pattern
    QTimer plan_;           // requests made while a view draws are planned after it
    // Whether what was read is of these datasets, under the same extract rules and title.
    bool holdsListing(const ScanSession* session, const edi::Project* project, const QString& extracted_title) const;
    // Whether the scan is a series of joint fits, and its experiments' names.
    void nameSeriesExperiments(const edi::ScanDatasets& datasets, bool series);
    // The scan's files and what they are read with, from its session and a copy of its project.
    void takeListing(const ScanSession* session, const edi::Project* project);
    // Dataset `i`'s label for its row; `decimals` and `unit` are those of the scan values.
    QString rowLabel(std::size_t i, bool by_value, int decimals, const QString& unit) const;
    // The rows' labels, with rowTextsRevision counted up before a changed list is told.
    void publishRowTexts(const QStringList& texts);
    void placeRows();
    void placeAxis();
    // One dataset's x and excluded ranges on the axis shown.
    void placePattern(Pattern& pattern);
    // A series' banks after a calculation: each bank's background on d, from its experiment as the project holds it (a
    // scan's datasets share the template's the same way), which a row of that bank takes, and its excluded regions, which
    // the rows are read again for when they change (rereadEditedSeries, which says whether they did).
    bool rereadEditedSeries(const edi::Project* project);
    void readSeriesBanks(const edi::Project* project);
    void applySeriesBank(Pattern& pattern) const;
    std::vector<std::vector<double>> bank_d_, bank_background_;
    std::vector<std::vector<std::pair<double, double>>> bank_excluded_;
    // The axis shown's range over every dataset read.
    void placeRange();
    bool readConversion(const edi::Project* project);
    void clear();
    // One property's value and its own signal: only what changed notifies (the app's per-property rule).
    template <typename T>
    void publish(T& member, const T& value, void (ScanViewModel::*changed)()) {
        if (!(member == value)) {
            member = value;
            emit(this->*changed)();
        }
    }

    bool wanted_ = false;
    bool started_ = false;
    std::shared_ptr<const edi::Project> source_;  // what the files' extract rules are read with
    std::string directory_;
    std::string series_digest_;  // proves the file for a point of its other name (ScanDatasets::series_digest)
    std::vector<std::string> files_;
#if EDI_UI_INSTRUMENTATION
    QJsonObject trace_source_;
#endif
    edi::BeamModeEnum mode_ = edi::BeamModeEnum::CONSTANT_WAVELENGTH;
    edi::InstrumentPreset known_;  // what turns an HDF5 series' axis into the experiment's x (ADR-0130)
    // The project's series file read in blocks and its registration, which this view's reads keep to.
    std::pair<std::string, std::uint64_t> serving_;
    std::vector<Pattern> patterns_;
    std::vector<double> values_;  // each dataset's first extracted value, NaN when it has none
    std::vector<QString> value_texts_;  // the same as the file writes it
    QStringList row_texts_;
    int row_texts_revision_ = 0;
    std::vector<double> rows_;
    std::vector<edi::ScanRowSpan> spans_;
    int loaded_ = 0;
    bool had_patterns_ = false;  // hasPatterns() as last announced
    int failed_ = 0;
    int revision_ = 0;
    // The batches delivered since the views were last told (publishDelivery), told at most every 50 ms.
    QTimer delivery_;
    void publishDelivery();
    std::uint64_t pattern_generation_ = 0;  // the last Pattern::generation given
    bool has_values_ = false;  // the scan has an extract rule
    QString x_title_, row_title_, extracted_title_, error_, row_note_;
    QString value_problem_;  // the first dataset with no value to place its row by
    double row_min_ = 0.0, row_max_ = 1.0, row_lowest_ = 0.0, row_highest_ = 0.0;
    double axis_min_ = 0.0, axis_max_ = 1.0;
    edi::PatternAxis axis_ = edi::PatternAxis::Native;
    bool d_shown_ = false, d_available_ = false, rows_by_index_ = false, joint_ = false;
    bool native_shared_ = true, included_only_ = false, rows_by_value_ = false;
    bool series_ = false;
    int rows_experiment_ = -1;
    bool rows_by_bank_ = false;
    int bank_point_ = 0;
    std::optional<std::pair<int, int>> focus_;  // the point and bank last chosen (setSeriesFocus)
    bool listing_values_ = false;  // whether the listing extracts a value, which rows by bank do not use
    // How many rows the reads fill: the points, or a point's banks.
    std::size_t units() const { return rows_by_bank_ && series_ ? static_cast<std::size_t>(series_experiments_.size()) : files_.size(); }
    QStringList series_experiments_;
    std::shared_ptr<const edi::ScanDatasets> datasets_;  // a series' points and their files
    // The extract rules were edited since this scan was opened: the results rows hold values of the earlier rules, so
    // only reads under the current rules are taken until the scan is opened again.
    bool rules_edited_ = false;
    const ScanSession* listing_ = nullptr;  // the scan's session, whose extracted values the rows' placement takes first
    const ScanSession* session_ = nullptr;              // a series' session, whose index each batch of rows reads
    edi::SeriesBankRule rule_;                          // a series' rule for its per-experiment rows
    void restartReads();
    QStringList row_labels_;
    std::vector<double> template_x_, template_d_;  // the template's own axis and its current d column, where finite
    std::vector<double> template_bx_, template_bkg_;  // the template's axis and its calculated background, where finite
    bool background_available_ = false;
    void publishBackground();
    std::vector<std::pair<double, double>> template_excluded_;  // a scan's excluded regions, the template's
    std::uint64_t generation_ = 0;  // bumped by every listing; a read delivers only to its own
    std::shared_ptr<std::atomic<bool>> stop_;
};

}  // namespace edi_app

#endif  // EDI_APP_SCAN_VIEW_MODEL_HPP
