// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_PROJECT_VIEW_MODEL_HPP
#define EDI_APP_PROJECT_VIEW_MODEL_HPP

#include <QDir>
#include <QElapsedTimer>
#include <QHash>
#include <QVariantMap>
#include <QJsonObject>
#include <QJsonArray>
#include <QList>
#include <QStringList>
#include <QObject>
#include <array>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>
#include <QSet>
#include <QString>
#include <QUrl>
#include <QtQml/qqmllist.h>
#include <QtQml/qqmlregistration.h>
#include "collection_origin.hpp"
#include "scan_files.hpp"
#include "data_load_values.hpp"
#include "instrument_load_values.hpp"
#include "web_data_cache.hpp"
#include "magnetic_values.hpp"
#include "edi/io.hpp"
#include "edi/linked_data.hpp"
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "edi/calculation.hpp"
#include "edi/magnetic_cell.hpp"
#include "analysis_view_model.hpp"
#include "block_text.hpp"
#include "category_list_model.hpp"
#include "edi/edit.hpp"
#include "edi/history.hpp"
#include "edi/data_load.hpp"
#include "edi/live_preview.hpp"
#include "edi/background_estimate.hpp"
#include "edi/model.hpp"
#include "edi/nexus.hpp"
#include "edi/assistant_files.hpp"
#include "edi/scan.hpp"
#include "edi/sharing.hpp"
#include "edi/worker.hpp"
#include "correlation_view_model.hpp"
#include "evolution_view_model.hpp"
#include "example_list_model.hpp"
#include "scan_view_model.hpp"
#include "scan_session.hpp"
#include "experiment_view_model.hpp"
#include "fit_view_model.hpp"
#include "parameter_registry.hpp"
#include "parameter_table_model.hpp"
#include "project_editor.hpp"
#include "pattern_export_view_model.hpp"
#include "report_view_model.hpp"
#include "row_table_model.hpp"
#include "structure_view_model.hpp"
#include "structure_view_options.hpp"
#include "web_files.hpp"

class QNetworkAccessManager;

namespace edi_app {

// What a save would write and whether it asks first (ProjectViewModel::saveDataPlan). value() and the map
// conversion read it by field name, as a record of the decision.
struct SaveDataPlan {
    Q_GADGET
    QML_VALUE_TYPE(saveDataPlan)
    Q_PROPERTY(bool linked MEMBER linked CONSTANT)
    Q_PROPERTY(int linkedFiles MEMBER linkedFiles CONSTANT)
    Q_PROPERTY(qint64 linkedBytes MEMBER linkedBytes CONSTANT)
    Q_PROPERTY(int files MEMBER files CONSTANT)
    Q_PROPERTY(qint64 bytes MEMBER bytes CONSTANT)
    Q_PROPERTY(QString mode MEMBER mode CONSTANT)
    Q_PROPERTY(bool large MEMBER large CONSTANT)
    Q_PROPERTY(bool ask MEMBER ask CONSTANT)

   public:
    bool linked = false;
    int linkedFiles = 0;
    qint64 linkedBytes = 0;
    int files = 0;
    qint64 bytes = 0;
    QString mode;
    bool large = false;
    bool ask = false;
    QVariant value(const QString& key) const;
    operator QVariantMap() const;
};

// The Crystal parent and propagation vectors for magnetic symmetry analysis.
struct MagneticAnalysisInput {
    Q_GADGET
    QML_VALUE_TYPE(magneticAnalysisInput)
    Q_PROPERTY(int parent MEMBER parent CONSTANT)
    Q_PROPERTY(QStringList members MEMBER members CONSTANT)
    Q_PROPERTY(bool ambiguousParent MEMBER ambiguousParent CONSTANT)
    Q_PROPERTY(int child MEMBER child CONSTANT)
    Q_PROPERTY(QList<int> parentChoices MEMBER parentChoices CONSTANT)

   public:
    int parent = -1;
    QStringList members{};
    bool ambiguousParent = false;
    int child = -1;
    QList<int> parentChoices{};
};

class OptionListModel;
class RangeFetcher;
class ScanDownloader;

struct ImmutableAssistantResult;

// A value and its standard uncertainty as the project's rule writes them, for QML: the value's text, the s.u.'s text
// in the value's last digits, and the bracket; all empty when there is no s.u. to write.
struct UncertaintyText {
    Q_GADGET
    QML_VALUE_TYPE(uncertaintyText)
    Q_PROPERTY(QString value MEMBER value CONSTANT)
    Q_PROPERTY(QString su MEMBER su CONSTANT)
    Q_PROPERTY(QString bracket MEMBER bracket CONSTANT)

   public:
    QString value;
    QString su;
    QString bracket;
    bool operator==(const UncertaintyText&) const = default;
};

class ParameterRegistry;
class ParameterItem;

// The project's structures: roles `name`, `label` (`name · file`, the file the structure is saved as),
// `structure` (StructureViewModel), `colorIndex`.
class StructureListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")

   public:
    explicit StructureListModel(QObject* parent);
    void setStructures(const QList<StructureViewModel*>& structures);
};

// The project's experiments: roles `name`, `label` (`name · file`), `experiment` (ExperimentViewModel),
// `fitOutcome`, the outcome key of the project's last fit (recorded_outcome) on each experiment it fitted, else
// empty: the first experiment after a single fit, every bank of a joint fit; `file`, the file its data is in; and
// `extracted`, its scan values with their units. In a scan project the rows are the scan's datasets instead
// (setDatasets): each the template experiment over one data file, with that file's results.csv outcome.
class ExperimentListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")
    // A scan's extract columns, one per rule with its unit, in the order of each row's `extracted` values.
    Q_PROPERTY(QStringList columns READ columns NOTIFY columnsChanged)

   public:
    explicit ExperimentListModel(QObject* parent);
    void setExperiments(const QList<ExperimentViewModel*>& experiments, const edi::Project& project,
                        const QList<int>& blocks = {}, const edi::ExperimentGroup* group = nullptr);
    struct Dataset {
        QString file;
        QString outcome;
        QStringList extracted;
        bool is_template = false;
        QString reliability;  // its fit's χ², as the selector's line shows it; empty before it is fitted
        QString name;         // the row's name in place of the experiment's (a series' one row)
    };
    // A scan's `count` datasets. The rows hold only their keys: a row's values are built from `row` when it is read,
    // so a scan of many files keeps no text per file (the session holds its facts).
    void setDatasets(ExperimentViewModel* experiment, int count, std::function<Dataset(int)> row);
    // A dataset's facts changed; its row is read again.
    void datasetChanged(int index) { announceRows(index, index); }
    // Every dataset's facts may have changed.
    void datasetsChanged() { announceRows(0, count() - 1); }
    // Whether the rows are `count` datasets of `experiment` already, so a change needs only announcing.
    bool showsDatasets(ExperimentViewModel* experiment, int count) const {
        return dataset_row_ && dataset_experiment_ == experiment && this->count() == count;
    }
    QStringList columns() const { return columns_; }
    void setColumns(const QStringList& columns);

   signals:
    void columnsChanged();

   protected:
    QList<QVariant> rowValues(int row) const override;

   private:
    QStringList columns_;
    void showDatasetsOf(ExperimentViewModel* experiment);
    std::function<Dataset(int)> dataset_row_;  // set while the rows are a scan's datasets
    QPointer<ExperimentViewModel> dataset_experiment_;
};

// edi ADR-0134: the project's experiments, each a group of datasets: roles `name`, `experiment` (the first dataset's
// ExperimentViewModel), `fitOutcome`, `datasetCount`, `typeTags` (the experiment type's chips, each a map of label, icon,
// light, dark and outlined), `colorIndex` (its first dataset's), `fittingMode` (single, joint or sequential: how its datasets are fitted), `firstDataset`
// (the index of its first dataset among the project's experiment blocks, or a scan's datasets) `datasetsTag`, the
// Datasets cell's ×N chip, `pendingData`, where data not downloaded yet comes from, and `agreement`, the last fit's Rwp and
// χ² of an experiment of one dataset.
class ExperimentGroupListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")

   public:
    explicit ExperimentGroupListModel(QObject* parent);
    // A row's chips, for QML that measures the Type and Datasets columns: `typeTags`, or `datasetsTag` as one chip.
    Q_INVOKABLE QList<edi_app::TagChip> tagsAt(int row, const QString& role) const;
    struct Group {
        QString name;
        ExperimentViewModel* experiment = nullptr;
        QString fit_outcome;
        int dataset_count = 0;
        QVariantList type_tags;
        int color_index = 0;
        QString fitting_mode;
        int first_dataset = 0;
        // How many of its datasets the last fit fitted (see dataset_fitted).
        int fitted_count = 0;
        int bank_count = 0;  // the single dataset's bank count, when it has several
        bool banked = false;  // a dataset of it is a bank group, even one left with a single bank
        QString pending_data{};  // where data not downloaded yet comes from; empty when it is here
        QString agreement{};     // edi::reliability_text; empty without a fit, or with several datasets
    };
    void setGroups(const QList<Group>& groups);
};

// The banks of the shown dataset, or of a series: roles `name`, `experiment` (the bank's ExperimentViewModel), `block`
// (its index among the project's experiment blocks), `angle`, its detector's 2θ as shown, and `file`, where its data
// is. Empty with fewer than two banks.
class BankListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")

   public:
    struct Bank {
        QString name;
        ExperimentViewModel* experiment = nullptr;
        int block = 0;
        QString angle;
        QString file;
    };
    explicit BankListModel(QObject* parent);
    void setBanks(const QList<Bank>& banks);
};

// The open project. It owns the core Project and is the editor every write goes through: the core
// call, then the differences published (I3), the block lists re-derived after a structural
// change, and one queued recalculation per event-loop turn (D8).
class ProjectViewModel : public QObject, public ProjectEditor {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Opened through Session")
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY nameChanged)
    // The largest magnetic cell crysta builds, in parent cells; the k-vector popup names it.
    Q_PROPERTY(int magneticCellLimit READ magneticCellLimit CONSTANT)
    Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY titleChanged)
    Q_PROPERTY(QString description READ description WRITE setDescription NOTIFY descriptionChanged)
    // The project's authors, one text separated by "; " (project.edi `_metadata.authors`).
    Q_PROPERTY(QString authors READ authors WRITE setAuthors NOTIFY authorsChanged)
    // How values with a standard uncertainty are written and shown: "iucr_19" or "iucr_99".
    Q_PROPERTY(QString suRule READ suRule WRITE setSuRule NOTIFY suRuleChanged)
    // edi ADR-0069: whether a save copies a linked scan's files into the project ("all"), keeps them linked
    // ("linked") or asks ("ask"). Kept by the app for the project's folder; until chosen, all up to 20 files and
    // 50 MB, linked above.
    Q_PROPERTY(QString includeDataOnSave READ includeDataOnSave WRITE setIncludeDataOnSave NOTIFY includeDataOnSaveChanged)
    // The Analysis pattern chart's x axis, the project's `_pattern_chart.x_axis`, by PatternChartController's token:
    // the experiment's own, d-spacing, Q or sinθ/λ. The report's charts and the scan views follow it. The native axis
    // and d-spacing are saved, as an undoable edit; Q and sinθ/λ are kept for the session until the project file can
    // name them.
    Q_PROPERTY(QString patternXAxis READ patternXAxis WRITE setPatternXAxis NOTIFY patternXAxisChanged)
    // Whether that axis is d-spacing; setting it chooses d-spacing or the native axis.
    Q_PROPERTY(bool patternDSpacing READ patternDSpacing WRITE setPatternDSpacing NOTIFY patternDSpacingChanged)
    // The Evolution chart's view settings, the project's `_evolution_chart` (edi ADR-0017 §19): the error bars drawn
    // (absent: yes), and the y range fitted to the values with their error bars (absent: the values only).
    Q_PROPERTY(bool evolutionErrorBars READ evolutionErrorBars WRITE setEvolutionErrorBars NOTIFY evolutionErrorBarsChanged)
    Q_PROPERTY(bool evolutionRangeWithSu READ evolutionRangeWithSu WRITE setEvolutionRangeWithSu NOTIFY evolutionRangeWithSuChanged)
    Q_PROPERTY(QString path READ path NOTIFY pathChanged)
    // True after any edit since the project was opened or last saved (edi ADR-0017 §13).
    Q_PROPERTY(bool modified READ modified NOTIFY modifiedChanged)
    // A row typed into a table waits or is red: it would be lost with the project, and Save applies it when it can.
    Q_PROPERTY(bool rowsWaiting READ rowsWaiting NOTIFY rowsWaitingChanged)
    Q_PROPERTY(bool saving READ saving NOTIFY savingChanged)
    Q_PROPERTY(QString lastModified READ lastModified NOTIFY lastModifiedChanged)
    Q_PROPERTY(edi_app::StructureListModel* structures READ structures CONSTANT)
    Q_PROPERTY(edi_app::ExperimentListModel* experiments READ experiments CONSTANT)
    // edi ADR-0134: the experiments as the Experiments table lists them, and the current one's datasets (a scan's
    // files, else its experiment blocks; rows as `experiments`', `block` the index among those).
    Q_PROPERTY(edi_app::BankListModel* banks READ banks CONSTANT)
    Q_PROPERTY(edi_app::ExperimentGroupListModel* experimentGroups READ experimentGroups CONSTANT)
    Q_PROPERTY(edi_app::ExperimentListModel* datasets READ datasets CONSTANT)
    Q_PROPERTY(int currentExperimentGroup READ currentExperimentGroup WRITE selectExperimentGroup NOTIFY currentExperimentGroupChanged)
    Q_PROPERTY(int currentDatasetIndex READ currentDatasetIndex NOTIFY currentDatasetIndexChanged)
    Q_PROPERTY(edi_app::ParameterTableModel* parameters READ parameters CONSTANT)
    Q_PROPERTY(edi_app::AnalysisViewModel* analysis READ analysis CONSTANT)
    Q_PROPERTY(int parameterSet READ parameterSet NOTIFY parameterSetChanged)
    // Start fitting, its progress and its result.
    Q_PROPERTY(edi_app::FitViewModel* fit READ fit CONSTANT)
    Q_PROPERTY(edi_app::BlockText* metadataText READ metadataText CONSTANT)
    // `project.edi`'s categories with no designed group, each with a group made from the dictionary on the Project
    // page's Extras (CategoryListModel).
    Q_PROPERTY(edi_app::CategoryListModel* categories READ categories CONSTANT)
    // The categories of the report's own file, reports/report.edi, for the Report page's groups.
    Q_PROPERTY(edi_app::CategoryListModel* reportCategories READ reportCategories CONSTANT)
    // The report's own file as a save writes it, reports/report.edi (the Report page's Text; ADR-0036 §7).
    Q_PROPERTY(edi_app::BlockText* reportText READ reportText CONSTANT)
    Q_PROPERTY(edi_app::BlockText* projectText READ projectText CONSTANT)
    Q_PROPERTY(edi_app::ReportViewModel* report READ report CONSTANT)
    Q_PROPERTY(edi_app::PatternExport* patternExport READ patternExport CONSTANT)
    Q_PROPERTY(int currentStructureIndex READ currentStructureIndex WRITE setCurrentStructureIndex NOTIFY currentStructureIndexChanged)
    Q_PROPERTY(int currentExperimentIndex READ currentExperimentIndex WRITE setCurrentExperimentIndex NOTIFY currentExperimentIndexChanged)
    // The k search of the current experiment (KSearchState). The marks belong to it, not to the chart that draws
    // them: the chart and the Experiment page's k search group read and change this one state.
    Q_PROPERTY(edi_app::KSearchState kSearch READ kSearch NOTIFY kSearchChanged)
    Q_PROPERTY(edi_app::StructureViewModel* currentStructure READ currentStructure NOTIFY currentStructureChanged)
    Q_PROPERTY(edi_app::ExperimentViewModel* currentExperiment READ currentExperiment NOTIFY currentExperimentChanged)
    // The most rows of Bragg ticks a pattern of the project's has: one per linked structure, two for a magnetic one.
    Q_PROPERTY(bool canLoadStructure READ canLoadStructure NOTIFY canLoadStructureChanged)
    // Create experiment adds an experiment without data, beside experiments with data too: a fit skips it, a
    // calculation covers it. A scan project keeps its one template experiment.
    Q_PROPERTY(bool canCreateExperiment READ canCreateExperiment NOTIFY canCreateExperimentChanged)
    // What Create experiment's dialog has collected (edi ADR-0149): the experiment its files are chosen for, which is not in
    // the project; each file, as a path or a web address, or the folder of several; and why a file or Create was refused.
    Q_PROPERTY(edi_app::ExperimentViewModel* newExperimentTarget READ newExperimentTarget NOTIFY newExperimentTargetChanged)
    Q_PROPERTY(QString newExperimentInstrumentFile READ newExperimentInstrumentFile NOTIFY newExperimentInstrumentFileChanged)
    Q_PROPERTY(QString newExperimentInstrumentRefusal READ newExperimentInstrumentRefusal NOTIFY newExperimentInstrumentRefusalChanged)
    Q_PROPERTY(QString newExperimentDataFile READ newExperimentDataFile NOTIFY newExperimentDataFileChanged)
    Q_PROPERTY(int newExperimentDataCount READ newExperimentDataCount NOTIFY newExperimentDataCountChanged)
    Q_PROPERTY(QString newExperimentDataRefusal READ newExperimentDataRefusal NOTIFY newExperimentDataRefusalChanged)
    Q_PROPERTY(QString newExperimentRefusal READ newExperimentRefusal NOTIFY newExperimentRefusalChanged)
    // Its files were accepted, and were read for its type; and no file named here was refused, so Create can be pressed.
    Q_PROPERTY(bool newExperimentHoldsFiles READ newExperimentHoldsFiles NOTIFY newExperimentHoldsFilesChanged)
    Q_PROPERTY(bool newExperimentReady READ newExperimentReady NOTIFY newExperimentReadyChanged)
    // Create was pressed, and the experiment is being made.
    Q_PROPERTY(bool newExperimentWaiting READ newExperimentWaiting NOTIFY newExperimentWaitingChanged)
    // The type a new experiment takes when measured data is loaded for one (no experiment selected): chosen on
    // the Experiment page's selectors before the import, as the data fixes the type afterwards (ADR-0068).
    Q_PROPERTY(edi_app::OptionListModel* newExperimentSampleFormOptions READ newExperimentSampleFormOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* newExperimentBeamModeOptions READ newExperimentBeamModeOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* newExperimentRadiationProbeOptions READ newExperimentRadiationProbeOptions CONSTANT)
    // The one dimensionality and polarisation a new experiment admits (ADR-0054), shown as the table shows them.
    Q_PROPERTY(edi_app::OptionListModel* newExperimentDimensionalityOptions READ newExperimentDimensionalityOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* newExperimentPolarisationOptions READ newExperimentPolarisationOptions CONSTANT)
    Q_PROPERTY(QString newExperimentDimensionalityToken READ newExperimentDimensionalityToken CONSTANT)
    Q_PROPERTY(QString newExperimentPolarisationToken READ newExperimentPolarisationToken CONSTANT)
    Q_PROPERTY(QString newExperimentSampleFormToken READ newExperimentSampleFormToken NOTIFY newExperimentSampleFormTokenChanged)
    Q_PROPERTY(QString newExperimentBeamModeToken READ newExperimentBeamModeToken NOTIFY newExperimentBeamModeTokenChanged)
    Q_PROPERTY(QString newExperimentRadiationProbeToken READ newExperimentRadiationProbeToken NOTIFY newExperimentRadiationProbeTokenChanged)
    Q_PROPERTY(edi_app::OptionListModel* newExperimentScatteringTypeOptions READ newExperimentScatteringTypeOptions CONSTANT)
    // Create structure's choices (the owner, 2026-12-07): structure and calculation before the structure exists.
    Q_PROPERTY(edi_app::OptionListModel* newStructureKindOptions READ newStructureKindOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* newStructureCalcMethodOptions READ newStructureCalcMethodOptions CONSTANT)
    Q_PROPERTY(QList<edi_app::DataLoadEssential> newExperimentValues READ newExperimentValues NOTIFY newExperimentValuesChanged)
    Q_PROPERTY(QString newExperimentScatteringTypeToken READ newExperimentScatteringTypeToken NOTIFY newExperimentScatteringTypeTokenChanged)
    // A scan project (sequential or independent mode over a declared scan): its experiment list is the scan's
    // datasets, and the current experiment index the shown dataset. `scanColumns`: one heading per extract
    // rule, with its unit ("temperature (K)").
    Q_PROPERTY(bool scan READ scan NOTIFY scanChanged)
    // A series of joint fits (ADR-0088): a scan whose points each hold one file per experiment, its banks. The
    // Experiments group shows it as one ordinary row; the charts choose a run (the series
    // variable, currentExperimentIndex as for a scan) and a bank (currentBank, the experiment the side bar shows).
    Q_PROPERTY(bool series READ series NOTIFY seriesModeChanged)
    Q_PROPERTY(int currentBank READ currentBank WRITE setCurrentBank NOTIFY currentBankChanged)
    Q_PROPERTY(QStringList bankLabels READ bankLabels NOTIFY bankLabelsChanged)
    // The series' name (its experiment set, else its experiment), what its points record ("Temperature (K)",
    // or "Run" when nothing is recorded) and how many points it lists (incomplete ones last).
    Q_PROPERTY(QString seriesName READ seriesName NOTIFY seriesNameChanged)
    Q_PROPERTY(QString seriesVariable READ seriesVariable NOTIFY seriesVariableChanged)
    Q_PROPERTY(int seriesPointCount READ seriesPointCount NOTIFY seriesPointCountChanged)
    // Counted up whenever a run's facts change, so a binding reading pointName or pointProblem reads them again.
    Q_PROPERTY(int seriesRevision READ seriesRevision NOTIFY seriesChanged)
    Q_PROPERTY(QString missingDataFolder READ missingDataFolder NOTIFY missingDataFolderChanged)
    Q_PROPERTY(QString missingDataFile READ missingDataFile NOTIFY missingDataFileChanged)
    // A Load data whose files are being read off the GUI thread, and what the status bar says of it once it has worked a
    // second: "Reading <file>, <size> MB", then "Preparing <file>"; empty otherwise.
    Q_PROPERTY(bool loadingData READ loadingData NOTIFY loadingDataChanged)
    Q_PROPERTY(QString readingData READ readingData NOTIFY readingDataChanged)
    Q_PROPERTY(bool copyingForSave READ copyingForSave NOTIFY readingDataChanged)
    // The load options popup (edi ADR-0126): after a load's reads and before its data is applied, what the popup shows;
    // empty while no load asks. `askDataLoadOptions` is the Settings switch: off, a load that asks no essential value
    // applies the defaults silently.
    Q_PROPERTY(edi_app::DataLoadQuestion dataLoadQuestion READ dataLoadQuestion NOTIFY dataLoadQuestionChanged)
    Q_PROPERTY(bool askDataLoadOptions READ askDataLoadOptions WRITE setAskDataLoadOptions NOTIFY askDataLoadOptionsChanged)
    Q_PROPERTY(QString pendingCollectionData READ pendingCollectionData NOTIFY pendingCollectionDataChanged)
    // A linked scan read on demand (the owner, 2026-12-09): how many of its datasets are local, of how many; 0 and 0
    // without one. Told as files land, in batches.
    Q_PROPERTY(int downloadLocal READ downloadLocal NOTIFY downloadLocalChanged)
    Q_PROPERTY(int downloadTotal READ downloadTotal NOTIFY downloadTotalChanged)
    Q_PROPERTY(QStringList scanColumns READ scanColumns NOTIFY scanColumnsChanged)
    // The template dataset's place among the datasets (`_sequential_fit.template_file`), or -1.
    Q_PROPERTY(int templateIndex READ templateIndex NOTIFY templateIndexChanged)
    // The Evolution tab: a fitted parameter across the scan's datasets (scan projects).
    Q_PROPERTY(edi_app::EvolutionViewModel* evolution READ evolution CONSTANT)
    // A scan's stacked patterns and 2D map (edi ADR-0041).
    Q_PROPERTY(edi_app::ScanViewModel* scanViews READ scanViews CONSTANT)
    // A project of several single crystals and nothing else: its experiments, in order, for the Stacked chart; empty
    // otherwise.
    Q_PROPERTY(QQmlListProperty<edi_app::ExperimentViewModel> singleCrystalExperiments READ
                   singleCrystalExperimentList NOTIFY experimentModelsChanged)
    // The Correlations tab: the last fit's parameter correlations for the shown experiment.
    Q_PROPERTY(edi_app::CorrelationViewModel* correlations READ correlations CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    // The app bar's Undo and Redo (edi ADR-0149): the newest step either way, named by what it changed.
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY canUndoChanged)
    Q_PROPERTY(QString unappliedFit READ unappliedFit NOTIFY unappliedFitChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY canRedoChanged)
    Q_PROPERTY(QString undoLabel READ undoLabel NOTIFY undoLabelChanged)
    Q_PROPERTY(QString redoLabel READ redoLabel NOTIFY redoLabelChanged)
    // Why Undo and Redo wait although there is a step, or empty: a fit, a save or a dataset being read.
    Q_PROPERTY(QString undoBlocked READ undoBlocked NOTIFY undoBlockedChanged)
    // The assistant has its pointer pressed on Undo, for the one step it prepared: the button takes that click while
    // Undo and Redo are off for the user.
    Q_PROPERTY(bool undoPrepared READ undoPrepared NOTIFY undoPreparedChanged)
    // A calculation is in flight or owed (edi ADR-0020): the pattern, the texts and the report show the last
    // published one until `recalculated`.
    Q_PROPERTY(bool calculating READ calculating NOTIFY calculatingChanged)
    // A parameter's slider is held (the owner, 2026-10-25): the pattern charts hold their y range, widening it only
    // when the calculated curve leaves it, and fit it once again when the slider is let go. A typed value or a
    // spin-box step fits it at once.
    Q_PROPERTY(bool adjusting READ adjusting WRITE setAdjusting NOTIFY adjustingChanged)
    // ADR-0017 §16: the structure view's options, one object for the open project, shared by the toolbar, the
    // Appearance group and every structure's view; a new project starts at the defaults.
    Q_PROPERTY(edi_app::StructureViewOptions* structureViewOptions READ structureViewOptions CONSTANT)
    // ADR-0038: the palette the project's experiments and structures take their colours from (a token of
    // edi::colour_scheme_from_name, the app's Preferences), and each block's position in it (edi::colour_positions):
    // kept while the block exists, a new block taking the next free one, a loaded project's experiments first. The
    // count is one past the last position in use, at least 1.
    Q_PROPERTY(QString colourScheme READ colourScheme WRITE setColourScheme NOTIFY colourSchemeChanged)
    Q_PROPERTY(QList<int> experimentColourPositions READ experimentColourPositions NOTIFY
                   experimentColourPositionsChanged)
    Q_PROPERTY(QList<int> structureColourPositions READ structureColourPositions NOTIFY
                   structureColourPositionsChanged)
    // ADR-0084 §7: each structure's icon, the magnet for a magnetic one and the gem for the others.
    Q_PROPERTY(QStringList structureIcons READ structureIcons NOTIFY structureMarksChanged)
    Q_PROPERTY(int colourPositionCount READ colourPositionCount NOTIFY colourPositionCountChanged)
    // ADR-0031, ADR-0041: the scan views' settings a project keeps (the owner, 2026-10-26), in the app's settings keyed
    // by its folder as its selection is, so it reopens with them: the Stacked spacing (a name of
    // edi::stacked_spacing_names, Wide when none is kept) and the Map's direction (a name of
    // edi::scan_map_direction_names, Auto when none is kept; the choice, never the direction it resolves to). A project
    // not saved yet keeps them from its first save.
    Q_PROPERTY(QString stackedSpacing READ stackedSpacing WRITE setStackedSpacing NOTIFY stackedSpacingChanged)
    Q_PROPERTY(QString mapDirection READ mapDirection WRITE setMapDirection NOTIFY mapDirectionChanged)

   public:
    // `colourScheme` is the palette the blocks first take their positions in: the one selected when the project opens,
    // so an opened project's positions are those of that palette (ADR-0038).
    ProjectViewModel(edi::Project project, QObject* parent, const QString& colourScheme = QStringLiteral("main"));
    ~ProjectViewModel() override;

    QString name() const;
    static int magneticCellLimit();
    void setName(const QString& name);
    QString title() const;
    void setTitle(const QString& title);
    QString description() const;
    void setDescription(const QString& description);
    QString authors() const;
    void setAuthors(const QString& authors);
    QString suRule() const;
    void setSuRule(const QString& rule);
    // The report's settings (ADR-0036 §7), each an undoable edit: in `reports/report.edi` the groups the report
    // leaves out (their keys separated by spaces) and whether a saved report embeds its libraries; in
    // `analysis/analysis.edi` the correlation threshold the Analysis page's level sets and the x axis.
    void setReportExcluded(const QString& keys);
    void setReportHtmlOffline(bool embedded);
    // Whether Save report writes `format` ("html", "pdf" or "cif"): `reports/report.edi`'s `_report.<format>`.
    void setReportFormat(const QString& format, bool on);
    // Save report's record (ADR-0036 §7): the rows of the reports it wrote, each replacing the row of the same name,
    // then `reports/report.edi` written alone. Not an edit: no model value changes and nothing is marked modified.
    // Throws when the file cannot be written, the open project's rows then as they were.
    void recordReportFiles(const std::vector<edi::ReportFile>& rows);
    void setReportCorrelationThreshold(double threshold);
    bool patternDSpacing() const;
    QString patternXAxis() const;
    void setPatternXAxis(const QString& token);
    void setPatternDSpacing(bool on);
    bool evolutionErrorBars() const;
    void setEvolutionErrorBars(bool on);
    bool evolutionRangeWithSu() const;
    void setEvolutionRangeWithSu(bool on);
    // A value and its standard uncertainty as the project's rule writes them; empty texts for a non-finite value or a
    // zero or non-finite s.u.
    Q_INVOKABLE edi_app::UncertaintyText suText(double value, double su) const;
    QString path() const { return QString::fromStdString(project_->path); }
    // Unsaved edits, a held drag's included: the guards against losing them read this while only the announcement waits.
    bool modified() const { return modified_ || modified_held_; }
    // While a scan runs: marks the project modified when the run has already changed a result file.
    void checkRunFiles();
    // A save is running: the project takes no change until it is done (edi ADR-0069).
    bool saving() const { return operation_holds_ != 0; }
    // Work in `folder` from now on: the folder an archive was unpacked into, whose archive is the project's location
    // (edi ADR-0052). Not a save and not an edit.
    void workIn(const QString& folder);
    // Why the project cannot be saved now (a fit is running), or empty.
    QString saveRefusal() const;
    // Whether a fit, a shown one between its presses included, has the project in a state that may not stay: no copy
    // is taken of it.
    bool fitHoldsProject() const;
    // Why the project cannot be kept aside now: what a shown fit or the assistant's trial has on it would stay.
    QString setAsideRefusal() const;
    // What a scan project reads of a staged save's folder, read before the save is published: the folder's listing
    // (its datasets, index and run) and the shown dataset's values over the staged copy.
    struct StagedScan {
        std::shared_ptr<ScanSession> listing;
        QString refusal;  // why the listing refused, if it did: the scan shows it, the save goes ahead
        std::optional<edi::Edit::ScanValues> shown;
        edi::Edit::ScanIntensities shownIntensities;  // the shown dataset's extracted intensities over the staged copy
        bool wroteRun = false;  // stageScan generated the run record in this staged tree
        bool includedData = false;  // the staged save included linked data
        QString included;           // the linked scan folder whose files it copied in, if it did
        QStringList warnings;       // what the engine warned of on the rounded values and not before the save
        QString unsaved;            // the correlations the save left out (edi::UnsavedCorrelations), said by each save
    };
    // A processed scan's results written into the staged project's directory, and what the project will read there read
    // into `scan`, before the save is published. Why not, or empty.
    /// `carriedResults`: the staged result files hold the project's bytes, proven by carriedBytesDiffer.
    QString stageScan(const edi::Project& staged, StagedScan& scan, bool carriedResults);
    // The project takes a published staged save: `staged` is the staged copy, which already wrote `directory`. It works
    // there and holds the staged values and results, and a scan the listing `scan` read. Reads and writes no file.
    void takeStaged(const QString& directory, const edi::Project& staged, StagedScan scan);
    // Once the values a project opened with are calculated, lists what the engine warned of there. After a later
    // calculation, what that leaves out or cannot estimate, once each; what the engine warns of waits for the fit's end.
    void tellCalculationWarnings();
    // Lists what the engine warned of during the fit, scan or first calculation that ended.
    void tellEngineWarnings();
    // After a save adopted the template: a dataset read in flight took its values before, so it is dropped and the
    // selected dataset read again over the adopted template; `shown` when the shown one was not built again already.
    void viewAfterSave(bool shown);
    // The model a save writes: a scan's template while a dataset is shown, else the project.
    const edi::Project& savedModel() const { return scan_template_ ? *scan_template_ : *project_; }
    // The model a recovery copy writes: the one a save writes, with a drag not yet released taken in as a save takes it.
    edi::Project recoveryModel() {
        return scan_template_ && template_promotion_held_ ? promotedTemplate() : edi::Project(savedModel());
    }
    // The project holds changes its place does not (the web app's kept unsaved state, reopened).
    void markUnsaved() { setModified(true); }
    // A recovery copy opens with no history: the step reopening its fit would rebuild is not this session's.
    void forgetHistory() {
        history_.clear();
        syncUndo();
    }
    // How many edits the project has had: a save that finishes later knows whether the project changed meanwhile.
    quint64 revision() const { return revision_; }
    QString lastModified() const;
    StructureListModel* structures() const { return structure_list_; }
    ExperimentListModel* experiments() const { return experiment_list_; }
    ExperimentGroupListModel* experimentGroups() const { return group_list_; }
    ExperimentListModel* datasets() const { return dataset_list_; }
    BankListModel* banks() const { return bank_list_; }
    // The experiment blocks "Load instrument file…" on an experiment's row fills: every bank of the experiment, or
    // its one selected dataset's block when it has none.
    Q_INVOKABLE QList<int> instrumentBlocks(int group) const;
    // Reads an instrument file for `blocks` and proposes which of its banks each takes, by detector angle (edi
    // ADR-0135). `error` when it cannot be read; else `direct` when there is nothing to choose, `sources` (its banks),
    // `banks` (one per block) and `notes`. Nothing changes until loadInstrumentBanks, which loads the named bank into each block as one undo step.
    Q_INVOKABLE edi_app::InstrumentLoadPlan planInstrumentLoad(const QString& path, const QList<int>& blocks);
    Q_INVOKABLE bool loadInstrumentBanks(const QString& path, const QList<int>& blocks, const QStringList& banks);
    int currentExperimentGroup() const { return current_group_; }
    int currentDatasetIndex() const;
    // Make the experiment at `group` current: its dataset shown last, else its first.
    Q_INVOKABLE void selectExperimentGroup(int group);
    ParameterTableModel* parameters() const { return parameters_; }
    // The finished fit's values that are not physical, in plain words, one line each (edi ADR-0152).
    QStringList fitMessages() const { return fit_messages_ + refusal_messages_; }
    AnalysisViewModel* analysis() const { return analysis_; }
    // Save and a fit leave every row typed into a table, as a click elsewhere does. False when one waits for the answer
    // to its question; one that cannot be applied stays out, and `rowsLeftOut` says so.
    bool leaveEntries();
    // Why a fit, a save or an export does not go on while a table asks something; empty when none does.
    QString questionRefusal() const;
    void cancelQuestions();
    bool rowsWaiting() const;
    void forgetFreedMarks();
    FitViewModel* fit() const { return fit_; }
    BlockText* metadataText() const { return metadata_text_; }
    CategoryListModel* categories() const { return categories_; }
    CategoryListModel* reportCategories() const { return report_categories_; }
    BlockText* reportText() const { return report_text_; }
    BlockText* projectText() const { return project_text_; }
    ReportViewModel* report() const { return report_; }
    PatternExport* patternExport() const { return pattern_export_; }
    int currentStructureIndex() const { return current_structure_; }
    void setCurrentStructureIndex(int index);
    int currentExperimentIndex() const { return scan_ ? current_dataset_ : current_experiment_; }
    void setCurrentExperimentIndex(int index);
    StructureViewModel* currentStructure() const { return structure_models_.value(current_structure_); }
    ExperimentViewModel* currentExperiment() const { return experiment_models_.value(current_experiment_); }
    // A project holds any number of structures (phases); loading one is always possible.
    bool canLoadStructure() const { return true; }
    bool canCreateExperiment() const;
    bool scan() const { return scan_; }
    bool series() const;
    int currentBank() const;
    void setCurrentBank(int bank);
    // Chooses the structure or the experiment (a series' bank, at the point shown) whose text this is.
    void showBlockOf(const BlockText* text);
    QStringList bankLabels() const;
    Q_INVOKABLE int bankBlock(int bank) const;
    QString seriesName() const;
    QString seriesVariable() const;
    int seriesPointCount() const;
    int seriesRevision() const { return series_revision_; }
    // A run's name for the Run selector, which adds its number: what it records, or its key.
    Q_INVOKABLE QString pointName(int point) const;
    // Why an incomplete point is not fitted; empty for a complete one.
    Q_INVOKABLE QString pointProblem(int point) const;
    QStringList scanColumns() const { return scan_columns_; }
    EvolutionViewModel* evolution() const { return evolution_; }
    ScanViewModel* scanViews() const { return scan_views_; }
    QList<ExperimentViewModel*> singleCrystalExperiments() const;
    QQmlListProperty<ExperimentViewModel> singleCrystalExperimentList();
    CorrelationViewModel* correlations() const { return correlations_; }
    int templateIndex() const;
    QString lastError() const { return last_error_; }
    // The last refusal was reported in the error popup and the Messages center: a cell that committed it keeps its
    // value in the normal colour, not marked as an error (the owner, 2026-11-19).
    Q_INVOKABLE void forgetLastError() { setLastError({}); }
    bool calculating() const { return calculating_; }
    bool adjusting() const { return adjusting_; }
    void setAdjusting(bool adjusting);
    StructureViewOptions* structureViewOptions() const { return structure_view_options_; }
    QString colourScheme() const { return colour_scheme_; }
    void setColourScheme(const QString& scheme);
    QList<int> experimentColourPositions() const { return experiment_colour_positions_; }
    QList<int> structureColourPositions() const { return structure_colour_positions_; }
    int colourPositionCount() const;
    // The experiments' positions, then the structures'.
    std::vector<std::size_t> colourPositions() const;
    const std::vector<edi::StructureMark>& structureMarks() const { return structure_marks_; }
    QStringList structureIcons() const;
    // A parameter's number in the Analysis table, from 1, by its unique name, as a correlation names it
    // (`tb2ti2o7.atom_site.O1.fract_x`); 0 when the table does not list it. The correlation chart labels its ticks by
    // these when the names are hidden (the owner, 2026-10-27).
    Q_INVOKABLE int parameterNumber(const QString& uniqueName) const;
    // The parameter of that unique name, as the Analysis table shows it; null when no current parameter has it.
    // A calculated table naming parameters (the correlations) names them by it (owner record 1d005d242).
    Q_INVOKABLE edi_app::ParameterItem* parameterNamed(const QString& uniqueName) const;
    // Each name's parameter, null for none, in one pass over the project: for a list of many.
    Q_INVOKABLE QList<edi_app::ParameterItem*> parametersNamed(const QStringList& uniqueNames) const;
    // Counts the times parameters were replaced, added or removed, also by others of the same names: what holds the
    // answers of the two functions above asks again.
    int parameterSet() const { return parameter_set_; }
    // Tests only: how often the two functions above went through the project.
    mutable int name_lookups_for_test = 0;
    QString stackedSpacing() const { return stacked_spacing_; }
    void setStackedSpacing(const QString& spacing);
    QString mapDirection() const { return map_direction_; }
    void setMapDirection(const QString& direction);
    const QList<StructureViewModel*>& structureModels() const { return structure_models_; }
    const QList<ExperimentViewModel*>& experimentModels() const { return experiment_models_; }
    /// Closed or replaced: nothing is delivered to it any more.
    bool retired() const noexcept { return retired_; }
    const edi::Project& project() const { return *project_; }
    const edi::Project* currentProject() const override { return project_.get(); }
    QString apply_mode_edit(const edi::Edit& change, const QStringList& families = {}) override;
    void announce_mode_reference_change(const QStringList& families) override;
    void announce_replaced_parent(const QString& text) override { emit information(text); }
    /// Native assistant access to the same model and worker used by manual controls.
    edi::Project* assistantProject() { return project_.get(); }
    // Optional native file spelling on exact current canonical inspection rows.
    QJsonArray assistantParameterText(const QJsonArray& rows) const;
    edi::work::Worker& assistantWorker() { return *worker_; }
    // The demo's seam: the project's created and last-modified times, which a loaded example takes
    // from the clock, set to a fixed value so its saved Text is reproducible.
    void pinTimestamps(const QString& timestamp);
    // The files a save of the project writes (path relative to the project, text), from one save
    // per change; a writer refusal is thrown as its message.
    struct SavedFiles {
        std::vector<std::pair<std::string, std::string>> files;
        std::string refusal;
    };
    const std::vector<std::pair<std::string, std::string>>& savedFiles() const;
    // A publication that only shows a scan dataset or a series point (edi ADR-0089 point 7): the texts a save writes
    // and the fields' save spelling are made from a copy off the GUI thread and taken when they arrive, if nothing
    // changed meanwhile. `view_calculation_` carries the mark from the edit's publication to its calculation's.
    void refreshTextsLater();
    // ScanSession::templateIdentity of `project`, kept while the project is unchanged (its work stamps): a scan's start
    // and end ask for the same template, which a scan does not change (edi ADR-0089 point 7).
    std::string templateIdentityOf(const edi::Project& project) const;
    struct IdentityMemo {
        const edi::Project* project = nullptr;
        edi::WorkStamps stamps;
        std::string identity;
    };
    // One per project the identity is asked of, the model's and the scan template's: the model's, made in the
    // background (makeTextsLater), never evicts the template's, which a run's end asks for (syncOutOfDate).
    mutable std::array<std::optional<IdentityMemo>, 2> identity_memos_;
    std::optional<IdentityMemo>& identityMemoFor(const edi::Project* project) const;
    // The scan template made as a copy of the model, which has the model's identity while the model's is current.
    void copyModelToTemplate();
    // A shared copy of the scan's template, made again only when the template changes: the workers that calculate or
    // read a shown point take it instead of a copy made per point on the GUI thread.
    std::shared_ptr<const edi::Project> templateSnapshot() const;
    // A shared copy of the model, made again only after a publication that changed it: the workers that read the whole
    // model (the report, the texts) share it instead of each copying the model on the GUI thread.
    std::shared_ptr<const edi::Project> modelSnapshot() const;
    // What the report is built from, shared: a scan's template, else the model.
    // Made again at most once per publication, as modelSnapshot: a scan's results reach the template outside its edit
    // stamps, so templateSnapshot (made again only when its inputs change) can lack the newest results.
    std::shared_ptr<const edi::Project> reportSnapshot() const;
    // Both copies are made again after any change the texts or the report are told of (invalidateTexts,
    // ReportViewModel::refresh): a settings edit, a template fit or its undo, a save, as well as a publication.
    void invalidateSnapshots() { ++snapshot_epoch_; }
    mutable std::shared_ptr<const edi::Project> template_snapshot_;
    mutable std::shared_ptr<const edi::Project> model_snapshot_;
    mutable std::uint64_t model_snapshot_revision_ = 0;
    mutable std::shared_ptr<const edi::Project> report_template_snapshot_;
    mutable std::uint64_t report_template_revision_ = 0;
    mutable edi::WorkStamps model_snapshot_stamps_;
    int parameter_set_ = 0;
    std::uint64_t model_revision_ = 1;  // counts publications (publish)
    std::uint64_t snapshot_epoch_ = 1;  // counts invalidations (invalidateSnapshots)
    mutable std::uint64_t model_snapshot_epoch_ = 0, report_template_epoch_ = 0;
    mutable edi::WorkStamps template_snapshot_stamps_;
    void refreshSpellingLater();
    // While a fit runs every followed point publishes: the texts and the spelling, each made from a copy of the
    // whole project, are made at most once a second then, the last after the latest point (edi ADR-0089 point 7).
    QTimer texts_coalesce_, spelling_coalesce_;
    void makeTextsLater();
    void makeSpellingLater();
    bool view_calculation_ = false;
    std::uint64_t texts_request_ = 0;
    std::uint64_t spelling_request_ = 0;
    // A fit's publication: its values change, not which categories a file holds, so the generated groups are found
    // again off the GUI thread, as the spelling is.
    bool fit_publication_ = false;
    std::uint64_t discovered_request_ = 0;
    void makeDiscoveredLater();
    std::string savedFile(const std::string& relative) const;
    // The same file as a save writes it without calculating: what finds the generated groups.
    std::string discoveredFile(const std::string& relative) const;
    SavedFile savedFileFunction() const;

    // A Stacked view or Map says whether it is on screen: with every pattern waited for, a followed scan shows each
    // file on it as the current dataset (edi ADR-0029, 8).
    Q_INVOKABLE void setScanViewShown(QObject* view, bool shown);
    // A view listing the experiments (the Experiments table, a page's block selector) shown or not: a scan's rows get
    // their extract values read only while one is shown (edi ADR-0102 rule 6).
    Q_INVOKABLE void setExperimentListShown(QObject* view, bool shown);
    // A row a list's delegate shows, or no longer shows: its scan values are read while a shown list watches it.
    Q_INVOKABLE void watchExperimentRow(QObject* view, int row, bool on);
    // D12: add blocks from `.edi` files; on a refusal nothing changes and `refused` names the reason.
    Q_INVOKABLE bool loadStructure(const QUrl& file);
    /// loadStructure for each file of a web folder, the others loaded whichever is refused; one the project holds already
    /// with the same content counts as loaded. Returned: why each refused one was not,
    /// beginning with its name, for the window that asked to show.
    Q_INVOKABLE QStringList loadStructures(const QList<QUrl>& files);
    Q_INVOKABLE bool loadExperiments(const QList<QUrl>& files);
    /// A full experiment from the web with the structures it links (ADR-0068): each structure file whose name the
    /// project does not hold yet is added, then the experiment, as one undoable change; `label` names the entry in a
    /// refusal, which never names a temporary file.
    Q_INVOKABLE bool loadExperimentWithStructures(const QUrl& file, const QList<QUrl>& structures, const QString& label);
    /// Downloaded files read on a worker before they are loaded, so the window that downloaded them shows the reading and
    /// can cancel it, the project unchanged. `kind` "structure" reads each of `files` as a structure; "experiment" reads
    /// each of `structures`, then `files` as one batch of experiments against a copy of the project holding them. The
    /// answer comes as downloadsRead with the returned request (0: nothing to wait for), and the loaders above then take
    /// what was read instead of reading the files again. A file that could not be read is left to its loader, which reads
    /// it again and says why.
    Q_INVOKABLE int readDownloads(const QString& kind, const QList<QUrl>& files, const QList<QUrl>& structures);
    /// Drops what readDownloads read or is reading: its answer does not come.
    Q_INVOKABLE void forgetReadDownloads();
    // A structure's removal takes every experiment's link to it (and texture row for it) with it, in one undoable
    // step, with a message naming the experiments.
    Q_INVOKABLE void removeStructure(int index);
    // Create structure: a new structure named structure1, structure2, … holding easydiffractionbeta's default phase
    // (P b n m, a = 10, b = 6, c = 5 Å, one O site at the origin), selected and linked to no experiment. One
    // undoable step.
    // Whether an edit or a fit would be taken now, without the refusal a too-early press shows (a tutorial's Next
    // waits for this rather than meeting "still being published").
    Q_INVOKABLE bool readyForEdit() const { return editReadinessRefusal(false).isEmpty(); }
    // A refusal that waiting does not clear: a replaced owner, a failed publication (Undo or reopen) or a dataset
    // that could not be shown (choose it again).
    bool editRefusalPersistent() const;
    QString editRefusal() const { return editReadinessRefusal(false); }
    Q_INVOKABLE bool createStructure();
    // Duplicate structure: a copy of the current structure (edi::structure_copy) named `<name>_copy`, selected and
    // linked to no experiment. One undoable step.
    Q_INVOKABLE bool duplicateStructure();
    // The magnetic popup (edi ADR-0078 "The magnetic popup"). The presets of structure `index`, k = 0 first; its sites
    // with whether each is ticked by default.
    Q_INVOKABLE QList<edi_app::MagneticPreset> magneticPresets(int index) const;
    Q_INVOKABLE QList<edi_app::MagneticSite> magneticSites(int index) const;
    // The arms of k's star for structure `index`, k first, one per ±k; empty when k does not read.
    Q_INVOKABLE QStringList magneticArms(int index, const QString& k) const;
    Q_INVOKABLE QStringList magneticStoredMembers(int index) const;
    Q_INVOKABLE edi_app::MagneticAnalysisInput magneticAnalysisInput(int index) const;
    Q_INVOKABLE edi_app::MagneticAnalysisInput confirmedMagneticAnalysisInput(int child, int parent) const;
    // Whether a magnetic group or k-vector search is running on its worker (the fast replay waits for it).
    bool magneticSearchRunning() const;
    // Finds the magnetic groups the propagation vectors `members` allow for structure `index` (one k, or several arms
    // of one star) off the GUI thread; magneticGroupsFound or
    // magneticGroupsRefused answers. A newer search supersedes an older one. Returns the request's identity;
    // magneticGroupsFound carries it as the graph's `graphId` and magneticGroupsRefused as its second argument, so each
    // popup settles on its own request. From Find k, `snapshot` and `row` name the ranked row the analysis was opened
    // for: the graph is then searched for that row's k (the `k` text is not read) and carries both, and Add accepts it
    // only while that snapshot is current.
    Q_INVOKABLE int findMagneticGroups(int index, const QStringList& members, const QStringList& sites, bool withZeroMomentGroups,
                                       qint64 snapshot = 0, int row = -1, bool withIrreps = true);
    // Finds the irreps of graph `graph` off the GUI thread, which only symmetry modes need; magneticIrrepsFound answers
    // with the same graph, its refusal in `isotropyRefusal`. A newer group search drops the answer. False when the
    // graph is no longer the one held.
    Q_INVOKABLE bool findMagneticIrreps(int graph);
    // The allowed moment components of found group `node`, per magnetic site.
    Q_INVOKABLE QString magneticGroupMoments(int node);
    // Adds found groups `nodes` as structures, one undoable step; false and `refused` on a refusal, nothing changed.
    // `select`: the first new structure becomes the current one (the popup opened from the Structure page).
    // Adds nodes of graph `graph`, the result object the popup shows: everything published, the parent, the Find k
    // snapshot if any and the nodes' meaning, comes from that graph, which must still be the one held and, from Find k,
    // still current; otherwise it refuses and nothing changes.
    Q_INVOKABLE bool addMagneticCandidates(int graph, const QList<int>& nodes, bool startMoments, bool select = true);
    // The same, recording the order parameter: `chosenOrderOnly` restricts each class with a primary to its own
    // alternative `primaryChoices[i]`, one per node (start: chosen order only); a class with several alternatives records
    // its chosen one either way. A choice that is not one of its class's alternatives refuses.
    // Both choices are read with `symmetryModes` only; without it the structures are atom-based (ADR-0078).
    Q_INVOKABLE bool addMagneticCandidates(int graph, const QList<int>& nodes, bool startMoments, bool chosenOrderOnly,
                                           const QList<int>& primaryChoices, bool select, bool symmetryModes = false);
    Q_INVOKABLE int startMagneticAdd(int graph, const QList<int>& nodes, bool startMoments, bool chosenOrderOnly,
                                     const QList<int>& primaryChoices, bool select, bool symmetryModes = false);
    Q_INVOKABLE void cancelMagneticAdd(int request);
    Q_INVOKABLE QString magneticAddProgress(int request) const;
    edi_app::KSearchState kSearch() const;
    // Turns marking on for the current experiment (its parent, its candidate peaks, the pre-marks) or off.
    Q_INVOKABLE void setKSearchActive(bool on);
    // Marks or unmarks the candidate peak nearest `x` within its half width; drops candidate `index`; drops them all.
    // `tolerance`: how near a mark, on the axis, a click drops it (a few pixels on the chart).
    Q_INVOKABLE void toggleKMarkAt(double x, double tolerance = 0.0);
    // The one place a mark's identity is decided: the marked peak whose line is within `reach` of x on the chart's
    // axis, the nearest, else -1. A click's removal, the chart's hover, a new mark's check against the kept ones and a
    // re-measure all ask it, so they cannot disagree.
    Q_INVOKABLE int kMarkAt(double x, double reach) const;
    // The marks' roles under row `rank` of snapshot `id`'s search, the row the k dialog shows selected (owner,
    // 2026-11-27): until a row is selected the marks show why they were marked.
    Q_INVOKABLE void showKRoles(qint64 id, int rank);
    Q_INVOKABLE void removeKMark(int index);
    Q_INVOKABLE void clearKMarks();
    // Find k's snapshot, taken when the user presses Find k: one immutable object the project keeps, holding the
    // parent by row, name and content key, the experiment by row, name and inputs, whether its calculation was
    // current, and the marks with their generation. Every later step receives its identity, never a copy: the handle's
    // parent, experiment and marks for display, its id for every call. An id of 0 and `refused` when nothing is marked.
    Q_INVOKABLE edi_app::KSearchSnapshotHandle kSnapshot();
    // Whether snapshot `id` exists and still describes the project and the current marks (a Clear and the same marks
    // again is another generation).
    Q_INVOKABLE bool kSnapshotCurrent(qint64 id) const;
    // Find k from data: each experiment linking structure `index`; eligible while a kept fit's inputs still match
    // (recordFitAdoption).
    Q_INVOKABLE QList<edi_app::MagneticDataChoice> magneticDataChoices(int index) const;
    // Find k on the pattern chart (owner, 2026-11-27): the Crystal structure experiment `experiment` links and enables,
    // the parent of its k search, or -1.
    Q_INVOKABLE int magneticParentOf(int experiment) const;
    // Find k on Experiment → Pattern: the candidate peaks for structure `index` in experiment `experiment`, the ones at
    // forbidden reflections first; the search that follows (findPropagationVectors) takes indices into this list.
    // Empty and `refused` on a refusal.
    Q_INVOKABLE QList<edi_app::MagneticPeak> magneticMarkCandidates(int index, int experiment);
    // After Add from the chart: the first new structure's name, and its magnetic curve's largest value within
    // `halfWidths` of each of `xs` in experiment `experiment`, with the curve's largest value anywhere
    // ({structure, values, max}); empty while the experiment's calculation does not hold that structure yet. The
    // last magnetic Add's A7 note: each candidate without magnetic intensity at the reflections of the experiments
    // linking its parent, or empty.
    Q_INVOKABLE QString lastMagneticNote() const { return last_magnetic_note_; }
    // The last Add's structures by name, in the order of its groups (the after-Add dialog).
    Q_INVOKABLE QStringList lastMagneticAdded() const { return last_magnetic_added_list_; }
    // For each structure the last Add created: true when chosen order only was asked but its group has no order
    // parameter, so it holds full order.
    Q_INVOKABLE QList<bool> lastMagneticAddedFullOrder() const { return last_magnetic_added_full_order_; }
    // The structure model at `index`, or null.
    Q_INVOKABLE edi_app::StructureViewModel* structureAt(int index) const { return structure_models_.value(index); }
    // The peaks experiment `experiment`'s kept fit leaves unexplained; empty and `refused` on a refusal.
    Q_INVOKABLE QList<edi_app::MagneticPeak> magneticPeaks(int index, int experiment);
    // Ranks propagation vectors for the ticked peaks off the GUI thread; propagationVectorsFound or
    // propagationVectorsRefused answers.
    // The search runs on snapshot `id`'s own peaks; propagationVectorsFound or propagationVectorsRefused answers with
    // the same id, a stale snapshot's search with a refusal.
    // `multi`: the sets of arms of each candidate star join the ranking (edi::magnetic_k_search).
    Q_INVOKABLE void findPropagationVectors(qint64 id, bool multi = false);
    Q_INVOKABLE void cancelPropagationSearch(qint64 id);
    Q_INVOKABLE QString propagationSearchProgress(qint64 id) const;
    // Called when a fit is kept: the inputs of every experiment it calculated.
    void recordFitAdoption(std::shared_ptr<const edi::Project> kept);
    // The parameter table's "free" header: free or fix every one of `parameters` (the rows the filters show) that can
    // be fitted, as one edit with one Undo step (the owner, 2026-10-11).
    Q_INVOKABLE bool setParametersFree(const QList<ParameterItem*>& parameters, bool free);
    // ADR-0116: share or unshare the given rows (the Shared header menu), one undo step; dependents are left out.
    Q_INVOKABLE bool setParametersShared(const QList<ParameterItem*>& parameters, bool shared);
    struct EditOutcome {
        bool applied = false;
        bool published = false;
        QString message;
    };
    // Native batches and the existing manual relation/free editor share the same
    // preowned Undo and actual applied/publication boundary. No QML entry point.
    EditOutcome applyRecordedEdit(const edi::Edit& change, bool structural);
    // The whole project put back to `accepted` (an assistant trial's rollback, edi ADR-0055): one structural edit
    // and one Undo step, as a Text tab apply is, so a later Undo cannot split it. Empty, or why it was refused.
    QString restoreProject(const edi::Project& accepted);
    // `earlier`, about to be put back whole, where the project is saved now: no Undo moves it or undoes what a save wrote.
    void keepSavedPlace(edi::Project& earlier) const;
    EditOutcome changeBackgroundPoint(edi::ExperimentBase&, const edi::BackgroundPointInput&, bool native_bounded = false);
    BackgroundOutcome edit_background_point(edi::ExperimentBase&, const edi::BackgroundPointInput&) override;
    QString rename_background_point(edi::ExperimentBase&, edi::LineSegment&, const std::string&) override;
    // Same-owner empty completion, sharing the normal structural editor/Undo.
    EditOutcome populateEmptyProject(const std::shared_ptr<edi::EmptyProjectPopulation>& prepared);
    // Name points by position: the current experiment's line-segment points take ids from their positions
    // (edi::position_point_ids), every reference following, as one edit with one Undo step (the owner, 2026-10-11).
    Q_INVOKABLE bool namePointsByPosition();
    // Id from order: the current experiment's polynomial or Chebyshev terms take their orders as ids
    // (edi::order_term_ids), every reference following, as one edit with one Undo step.
    Q_INVOKABLE bool nameTermsByOrder();
    // Estimate: the current experiment's line-segment points replaced by crysta's estimate with the experiment's
    // `_background_estimate` settings (edi::estimate_background, ADR-0040), numbered and fixed, as one edit with
    // one Undo step. The summary and any warning go to the messages.
    Q_INVOKABLE bool estimateBackground();
    /// The same ordinary estimator with actual application/publication and preowned Undo.
    EditOutcome estimateBackgroundOutcome(EditOutcome* receipt = nullptr);
    Q_INVOKABLE void removeExperiment(int index);
    // An edit that loses what no Undo brings back asks first (edi ADR-0149): oneWayAsked, answered here. The answer is
    // for that edit on what it was asked about: when that has changed since, the question comes again.
    Q_INVOKABLE void answerOneWay(int question, bool yes);
    // Asked before a chooser opens for data that would replace the experiment's, or the scan: `proceed` once agreed.
    Q_INVOKABLE void askReplacing(edi_app::ExperimentViewModel* experiment, const QJSValue& proceed);
    // The chooser the answer was for closed without a load: another load asks again.
    Q_INVOKABLE void forgetReplacing() { replacing_agreed_.reset(); }
    /// Asked by every route that ends in a change of the project before its first work (reading a file, opening a
    /// chooser or a question), and again when an open question is answered: false during a shown fit, which is said.
    Q_INVOKABLE bool takesChanges() { return !heldForShownFit(); }
    // edi ADR-0134: an experiment of the Experiments table removed with all its datasets, as one undoable step.
    Q_INVOKABLE void removeExperimentGroup(int group);
    // Whether replacing or removing it takes measured data out, which no Undo brings back (edi ADR-0149).
    Q_INVOKABLE bool holdsMeasuredData(const edi_app::ExperimentViewModel* experiment) const;
    Q_INVOKABLE bool groupHoldsMeasuredData(int group) const;
    Q_INVOKABLE bool datasetHoldsMeasuredData(int row) const;
    Q_INVOKABLE void removeDataset(int row);
    // A new experiment without data (edi::simulation_experiment), selected, of the pending new-experiment type
    // (setNewExperimentType; powder, constant wavelength, neutron, Bragg until chosen), linked to every structure. One
    // undoable step, as a load of experiments is.
    // `values`: the essential values the user typed (newExperimentValues). One left out keeps its start value, which a
    // later load of data asks for.
    Q_INVOKABLE bool createExperiment(const QList<edi_app::DataLoadAnswer>& values = {});
    // Why Create experiment cannot take `values`, by item, checked as essentialDraftRefusals checks a load's answers.
    Q_INVOKABLE QList<edi_app::DataLoadRefusal> newExperimentRefusals(const QList<edi_app::DataLoadAnswer>& values) const;
    // The wavelength or the d-to-TOF conversion a new experiment of the chosen type starts with (edi ADR-0126).
    QList<DataLoadEssential> newExperimentValues() const;
    // Those of newExperimentValues the chosen instrument file states: it replaces what the user typed for them.
    Q_INVOKABLE QStringList newExperimentStatedItems() const;
    // Create experiment's dialog only collects (edi ADR-0149): its files are read for an experiment outside the project,
    // by the same routes as any load, and createNewExperiment makes everything one undoable step. `values`: every field;
    // `typed`: those the user typed, all that is written without data, so that a later load asks for the others.
    // False when it is refused in this call, with the reason in newExperimentRefusal; newExperimentClosed ends it.
    Q_INVOKABLE void openNewExperiment();
    Q_INVOKABLE bool createNewExperiment(const QList<edi_app::DataLoadAnswer>& values, const QList<edi_app::DataLoadAnswer>& typed);
    // False once its step is in the project and only its calculation is awaited.
    Q_INVOKABLE bool cancelNewExperiment();
    // The project is closed, replaced or set aside: its choices are for no other one.
    void forgetNewExperiment();
    // The blocks an instrument file chosen in the dialog fills, for planInstrumentLoad: the chosen data's patterns, or
    // the one experiment.
    Q_INVOKABLE QList<int> newExperimentBlocks() const;
    ExperimentViewModel* newExperimentTarget() const { return new_ ? new_->model : nullptr; }
    QString newExperimentInstrumentFile() const { return new_ ? new_->refused_instrument.value_or(new_->instrument_path) : QString(); }
    QString newExperimentInstrumentRefusal() const { return new_ ? new_->instrument_refusal : QString(); }
    QString newExperimentDataFile() const {
        return !new_ ? QString() : new_->refused_data ? shownFile(*new_->refused_data) : new_->data ? shownFile(new_->data->chosen) : QString();
    }
    int newExperimentDataCount() const {
        return !new_ ? 0 : static_cast<int>(new_->refused_data ? new_->refused_data->files.size() : new_->data ? new_->data->chosen.files.size() : 0);
    }
    bool newExperimentHoldsFiles() const { return new_ && (new_->instrument || new_->data); }
    bool newExperimentReady() const { return !new_ || (!new_->refused_instrument && !new_->refused_data); }
    QString newExperimentDataRefusal() const { return new_ ? new_->data_refusal : QString(); }
    QString newExperimentRefusal() const { return new_ ? new_->refusal : QString(); }
    bool newExperimentWaiting() const { return new_ && (new_->creating || new_->waits); }
    // Duplicate experiment: a copy of the current experiment with its data (edi::experiment_copy) named
    // `<name>_copy`, selected. Refused in a scan project, as Create experiment is. One undoable step.
    Q_INVOKABLE bool duplicateExperiment();
    // Load data…: the plain-data file's rows (crysta's reader) become the measured data of experiment `index`, one
    // made with Create experiment; its type then locks and its range shows the data's. An experiment still named
    // experiment1, experiment2, … takes the file's name. One undoable step, and
    // one message saying what the reader skipped or changed.
    //
    // Every Load data route reads its files off the GUI thread (edi ADR-0110): it returns false when it refused in the
    // call, and true when the data is in or a load started. startedDataLoad, read right after the call, names the load
    // it started (0 when it started none), and dataLoadSettled carries that number when the load ends. The assistant's
    // pre-armed input is loaded in the call that consumes it.
    Q_INVOKABLE bool loadData(int index, const QUrl& file);
    Q_INVOKABLE int startedDataLoad() const { return started_load_; }
    // Stops the running load: its result is dropped, nothing changes, and it settles as not loaded. While a save copies a
    // scan's files it stops that save instead, which then writes nothing.
    Q_INVOKABLE void cancelDataLoad();
    bool loadingData() const { return pending_load_.has_value(); }
    QString readingData() const { return load_text_; }
    bool copyingForSave() const { return save_copy_.has_value() && !load_text_.isEmpty(); }
    // Apply the popup's answers and selected steps in one undo step (ADR-0126).
    // `copy` false links a file from a data collection or a web address instead of copying it (ADR-0130).
    Q_INVOKABLE bool applyDataLoad(const QList<edi_app::DataLoadAnswer>& essentials, bool excludedRegions,
                                   bool background, bool scale, bool copy = true);
    Q_INVOKABLE edi_app::DataLoadAnswer dataLoadAnswer(const QString& item, double value) const {
        return {item, value};
    }
    // The question answered with its own defaults (every step on, the essential values as prefilled), as a walkthrough
    // or demo that needs the data does; false when no load is asking.
    Q_INVOKABLE bool applyDataLoadDefaults(bool background = true);
    // Why `value` is refused for the essential `item` of the load that is asking (the Main tab's rule, a wavelength the
    // calculation cannot hold included); empty when it is admitted.
    Q_INVOKABLE QString essentialValueRefusal(const QString& item, double value);
    // The refusals of the popup's whole draft (a list of {item, value}, an empty field left out), by item: each answer
    // alone and the answers together (the X-ray pair), as the apply will check them; an item absent is admitted.
    // A pattern whose answers are those of the last call keeps its result.
    Q_INVOKABLE QList<edi_app::DataLoadRefusal> essentialDraftRefusals(const QList<edi_app::DataLoadAnswer>& draft);
    // How many patterns these calls checked, and how many times they copied the project.
    struct DraftChecks {
        std::size_t patterns = 0;
        std::size_t project_copies = 0;
    };
    DraftChecks draftChecks() const { return draft_checks_; }
    DataLoadQuestion dataLoadQuestion() const { return data_load_question_; }
    bool askDataLoadOptions() const { return ask_data_load_options_; }
    void setAskDataLoadOptions(bool ask);
    // Load data for the experiment a chooser was opened for, wherever its row is now: refused when that experiment
    // is no longer in the project (removed, or replaced by an Undo or a type change since).
    // `origin`: the data collection entry or web address the file was downloaded from, so it may be linked (ADR-0130).
    Q_INVOKABLE bool loadDataInto(edi_app::ExperimentViewModel* experiment, const QUrl& file,
                                  const edi_app::CollectionOrigin& origin = {});
    // The experiment the data load started next, in the same call, adds datasets to (the Datasets group's Load data,
    // ADR-0134), or null: the load replaces the chosen dataset's data. Until then the intent is the request's own.
    Q_INVOKABLE void setDataJoin(edi_app::ExperimentViewModel* experiment) { data_join_ = experiment; }
    /// Several measured data files at once (owner, 2026-11-04), as one undoable change. `asScan` false: one new
    /// experiment per file, each a copy of `experiment`'s setup named after its file. `asScan` true: `experiment` becomes
    /// a scan's template and the files its datasets, copied into `scans/<name>` in the saved project's folder (a scan's
    /// data folder lies inside the project); the project must be saved and hold that one experiment.
    Q_INVOKABLE bool loadDatasets(edi_app::ExperimentViewModel* experiment, const QList<QUrl>& files, bool asScan,
                                  bool copy = true, const QList<edi_app::CollectionOrigin>& origins = {});
    /// A series of joint fits from `files` (edi ADR-0088 point 1): the names grouped into one file pattern per
    /// experiment, `experiment` the template and a copy of it for each further group, the experiments an experiment set,
    /// the folder linked and each experiment holding its first point's data. One undoable change; a project of more than
    /// one experiment, files from several folders or names that do not group refuse with why. It runs on a worker and
    /// is numbered like the Load data routes: startedDataLoad names it, dataLoadSettled carries it when it ends.
    Q_INVOKABLE bool loadSeriesOfJointFits(edi_app::ExperimentViewModel* experiment, const QList<QUrl>& files, bool copy = false);
    // The files grouped by name on a worker, as loadSeriesOfJointFits will group them, for the dialog to show before it
    // loads (edi ADR-0088 point 1); the answer comes as seriesGroupsPreviewed with the returned request number.
    Q_INVOKABLE int previewSeriesGroups(const QList<QUrl>& files);
    /// How many patterns a NeXus or HDF5 file holds, read on a worker from its layout, never its data: the answer comes
    /// as filePatternsCounted with the returned request number. 0 for a file of any other type, which holds no series.
    /// 0 when there is nothing to count, -1 when the project takes no changes now (takesChanges).
    Q_INVOKABLE int countFilePatterns(const QUrl& file);
    /// Ends countFilePatterns' request: a count not begun yet is not read, and its answer does not come.
    Q_INVOKABLE void cancelFilePatterns(int request);
    /// Whether several files can be loaded together, one pattern each: the answer comes from a worker as filesChecked
    /// with the returned request number, a file holding a series refused by name. GSAS and Bruker data files among them,
    /// which a project copies and never links (ADR-0136, ADR-0141), are told by what they hold, as filesHoldGsas. 0 when there is no file.
    /// `inWindow` has the refusal come as filesRefused, for the window that asked to show.
    /// 0 when there is nothing to check, -1 when the project takes no changes now (takesChanges).
    Q_INVOKABLE int checkFilesTogether(const QList<QUrl>& files, bool inWindow = false, bool forNew = false);
    /// The first pattern of a file holding a series, in place of `experiment`'s data, or of the scan in a scan project;
    /// `copy` false links the file. The load's popup does not ask copy or link again.
    Q_INVOKABLE bool loadFirstPattern(edi_app::ExperimentViewModel* experiment, const QUrl& file, bool copy);
    /// loadDataInto with copy or link already chosen, as From web address does. A refusal after this returned comes as
    /// storedLoadRefused, for the window that asked to show.
    Q_INVOKABLE bool loadDataStored(edi_app::ExperimentViewModel* experiment, const QUrl& file,
                                    const edi_app::CollectionOrigin& origin, bool copy);
    /// Between the two calls a refusal is held instead of announced, for the window that starts a load to show one made
    /// at once. releaseRefusals returns what was held when nothing started; when the load did, it announces it.
    Q_INVOKABLE void holdRefusals() { held_refusals_.emplace(); }
    Q_INVOKABLE QString releaseRefusals(bool started);
    /// Has the load just started refuse as storedLoadRefused too, and returns its number (startedDataLoad).
    Q_INVOKABLE int refuseStartedLoadInWindow() { return stored_load_ = started_load_; }
    /// Where a downloaded `file` came from, kept while the series question asks how to load it: loadDatasets and
    /// loadFirstPattern of that file then link it to its address or entry instead of its temporary copy.
    Q_INVOKABLE void noteDownloaded(const QUrl& file, const edi_app::CollectionOrigin& origin);
    /// The files' total size in bytes, for the Copy data into the project default (20 files, 50 MB).
    Q_INVOKABLE qint64 filesBytes(const QList<QUrl>& files) const;
    /// Whether some of `files` can only be copied, as they were picked in the browser: copy or link is not asked.
    Q_INVOKABLE bool filesMustCopy(const QList<QUrl>& files) const;
    /// What Copy data into the project starts as for `files`: ticked up to 20 files and 50 MB (ADR-0069).
    Q_INVOKABLE bool copiesByDefault(const QList<QUrl>& files) const;
    // Asked while `refused` is announced: the file the load making that refusal failed on, for the error popup to
    // attach when the user sends the problem (edi ADR-0062), or empty (a refusal after the file was read, such as a
    // name clash, or one no load makes). `message` is not read.
    Q_INVOKABLE QString takeRefusedFile(const QString& message);
    /// `reason`, or nothing when it is the refusal of an edit during a shown fit: the project has shown that one
    /// itself, so no control shows it again.
    Q_INVOKABLE static QString notYetShown(const QString& reason);
    // Notes whether the aliases and constraints hold for the project as opened, so a later edit announces a problem
    // only when it changes.
    void noteOpenedRelations();
    // Says once which fitted backgrounds opening the project estimated again. Called when Messages listens.
    void noteOpenedBackgrounds();
    /// Lists a local folder's data files off the GUI thread; datasetFolderListed answers, or `refused` when it has none.
    /// `joining`, whether they are added to the experiment as its datasets, comes back with the answer.
    Q_INVOKABLE void listDatasetFolder(edi_app::ExperimentViewModel* experiment, const QUrl& folder, bool joining = false);
    // Says in Messages which files of a folder were left out, `files` being those read for `target`; for Create
    // experiment's only once the experiment is made with them.
    void noteLeftOut(const QObject* target, const QList<QUrl>& files, const QString& text);
    Q_PROPERTY(bool listingDatasetFolder READ listingDatasetFolder NOTIFY listingDatasetFolderChanged)
    bool listingDatasetFolder() const { return listing_dataset_folder_; }
    QString includeDataOnSave() const;
    struct LinkedInventory {
        bool linked = false;
        int files = 0;
        qint64 bytes = 0;
        // Of those, a scan's: the files an inclusion copies as they are. Linked experiments are written into their
        // own documents instead, from the data the project holds.
        int scanFiles = 0;
        qint64 scanBytes = 0;
        // A linked input whose data is not here (not downloaded, or not found): the default save keeps the links.
        bool missing = false;
    };
    // Without `sizes`, a scan of more files than are copied by default has its files counted only, and `bytes` is -1.
    LinkedInventory linkedInventory(bool sizes = true) const;
    // Whether the project reads data from outside its folder, and the copy-or-link choice Save as presets (edi
    // ADR-0088 point 5): Data on save's, or by size when it asks (copied up to 20 files and 50 MB).
    Q_INVOKABLE bool hasLinkedData() const { return linkedInventory(false).linked; }
    Q_INVOKABLE QString presetSaveData() const;
    // A series of joint fits' data state (edi ADR-0088 points 1 and 4): its incomplete points, never fitted, and the
    // points whose files changed since they were fitted; empty when there is nothing to say.
    Q_INVOKABLE QString seriesDataNote() const;
    /// Why a save cannot include the linked data now (an experiment's data not downloaded or not found), else empty.
    QString linkedDataUnavailable() const;
    /// The inputs a save reads from disk as found now, to tell whether they changed: the linked files and, for a save
    /// writing the whole project, every file it carries over; each by its physical place, size and SHA-256. A scan's
    /// files are not read: the one HDF5 file of a series counts by its place, size and modification time.
    // `frames`, when given, takes as the save starts each carried scan frame's SHA-256, by its place.
    QString linkedInputsKey(bool wholeTree = false, QJsonObject* frames = nullptr) const;
    // For a save that may copy a linked scan in: each frame's state (file_state), by its place, as the save starts. No
    // frame is read.
    void noteLinkedFrames(QJsonObject& frames) const;
    // A save copying a scan's files: shown in the status bar as a data load is, with its Stop (cancelDataLoad). False
    // once stopped. endSaveCopy ends it.
    bool showSaveCopy(qint64 done, qint64 total);
    void endSaveCopy();
    /// Names a file of `folder`, the project's own, that was added or changed since the receipt (`linkedInputsKey`) was
    /// made, as a refusal of the save; empty when there is none. A file that is gone is none: the save writes it again.
    /// `frames`: the scan frames as that receipt noted them, or as its copy left them, each compared by its state, unread.
    QString changedSincePlanned(const QString& receipt, const QString& folder, const QJsonObject& frames) const;
    /// Why the bytes a save copied are not the ones its receipt (`linkedInputsKey`) planned, else empty: each carried
    /// file under `stagedFolder` (the regenerated ones excepted) against the hash recorded for it.
    // `copiedTree`: the stage is a plain copy of the project's folder (no writer ran), so nothing in it is exempt.
    QString carriedBytesDiffer(const QString& receipt, const QString& stagedFolder,
                               const QStringList& written = {}, bool copiedTree = false) const;
    /// Why a series' HDF5 file is not the one the receipt planned (moved, resized or changed since), else empty; with
    /// `copiedOnly`, only a file inside the project, which every save copies.
    QString seriesFileChanged(const QString& receipt, bool copiedOnly) const;
    /// Gives each scan frame of `frames` (linkedInputsKey) in the stage `stage` a copy of its own, which must have the
    /// SHA-256 the frame had as the save started; else why not (the frame changed, or could not be copied). With
    /// `replacesProject`, the stage takes the project's place: a frame that only the two of them hold is checked, not copied.
    QString freezeCarriedFrames(const QJsonObject& frames, const QString& stage, bool replacesProject = false,
                                QJsonObject* settled = nullptr) const;
    void setIncludeDataOnSave(const QString& mode);
    /// What a save of the project writes (edi ADR-0069): `linked` (a scan or an experiment reads files outside the
    /// project), their `linkedFiles` and `linkedBytes` (-1 when many stay linked), the save's `files` and `bytes` (its generated texts, every file
    /// carried over as it is when `wholeTree`, a save writing the whole project, and the linked ones unless the mode
    /// keeps them linked), the `mode`, `large` (over 100 MB) and `ask`: whether the user chooses first.
    // `countCarried`: the save writes every carried file even into the project's own folder (it is staged whole).
    // `followLinks`: the writer stores what each link to a file reaches (a .zip, a browser place, a download), so it
    // counts those bytes too.
    // Whether the project links its data from `place`, or from inside it, whichever name or link leads there.
    bool readsDataAt(const QString& place) const;
    Q_INVOKABLE edi_app::SaveDataPlan saveDataPlan(bool wholeTree = false, bool countCarried = false, bool followLinks = false) const;
    /// For a writer that stores what links reach (a .zip, a browser place, a download): each link in the checked stage
    /// replaced by the bytes it reaches, those bytes checked against the receipt as they are written; a link to a
    /// folder or to nothing refused. Empty when the stage then holds only checked bytes of its own, else why not.
    QString freezeLinks(const QString& receipt, const QString& stagedFolder) const;
    /// `source` copied to `stage` as it is, its links reading as the save's receipt describes them (a relative link
    /// leaving the folder anchored to the absolute place it reaches). Empty, else why it could not be copied.
    QString copyFolderAs(const QString& source, const QString& stage) const;
    /// For a save that includes the data: `written` was just saved into `directory`; the linked scan's files are copied
    /// into its scans/<name>, linked experiment files are written into their experiments, and it is written again in
    /// place. The open project is not touched. Empty, or the refusal (then nothing copied stays and `written` still
    /// links its data). `linked` is the scan folder copied, `changed` whether anything was included.
    QString includeDataInto(edi::Project& written, const QString& directory, QString* linked = nullptr,
                            bool* changed = nullptr, const QJsonObject* frames = nullptr,
                            const std::function<bool(qint64, qint64)>& goesOn = {}) const;
    /// After a save that included the data: the open project reads what `written` declares.
    void pointAtIncluded(const edi::Project& written);
    /// And so do the earlier states the app holds, which named what `linkedState` links (`linkedScan` the scan folder, if
    /// it was copied). Saving makes no Undo step.
    void adoptIncludedData(edi::Project& linkedState, const QString& linkedScan);
    /// Makes a scan's dataset its template (the owner, 2026-11-04): the template mark moves to its row, one undoable
    /// change. A shown dataset becomes the template as shown; otherwise the template experiment takes that file's data.
    /// A dataset still being read, or not shown, gives the template its file's data.
    Q_INVOKABLE bool useAsTemplate(int dataset);
    /// The scan's data folder when it cannot be found (ADR-0069), else empty: the Experiment page marks the experiment
    /// "data not found" and offers Locate folder…; the project still opens.
    QString missingDataFolder() const;
    /// Points the scan at `folder` instead, relative to the project when it can be (one undoable change).
    Q_INVOKABLE bool locateDataFolder(const QUrl& folder, const QString& missing = {});
    /// The same change from a typed path, absolute or relative to the project; a refusal is `lastError` alone, shown at
    /// the field.
    Q_INVOKABLE bool setDataFolder(const QString& folder);
    /// The scan's other declarations, one undoable change each: its file pattern, refused when it does not select the
    /// template, and the order it fits its files in.
    Q_INVOKABLE bool setScanFilePattern(const QString& pattern);
    /// A series of joint fits' pattern for one experiment's files, the same way; refused when the series then has no
    /// point, or a file two patterns select.
    Q_INVOKABLE bool setScanBankPattern(const QString& experiment, const QString& pattern);
    Q_INVOKABLE bool setScanReverse(bool reverse);
    /// The selected experiment's linked data file when it was not found, else empty: the Experiment
    /// page marks it "data not found" and offers Locate file….
    QString missingDataFile() const;
    /// Why `experiment` has no measured data to calculate over, as its chart says it. Empty when it holds data, and when
    /// its data is downloaded later, which is no fault.
    QString missingDataReason(const edi::ExperimentBase& experiment) const;
    /// Reads a missing linked measurement from `file` and updates its name and location (one undoable change).
    Q_INVOKABLE bool locateDataFile(edi_app::ExperimentViewModel* experiment, const QUrl& file);
    /// The selected experiment's collection entry when its data is not here yet, else empty: the Experiment page says
    /// it is downloaded when a fit starts and offers Download.
    QString pendingCollectionData() const;
    int downloadLocal() const;
    int downloadTotal() const;
    /// Whether an experiment's data comes from a data collection and is not here yet (edi ADR-0069).
    bool needsCollectionData() const;
    /// Whether files of the linked scan are still to come, or one that came is still to be read into the project.
    bool scanFilesAwaited() const;
    // Whether any experiment links its data to a collection entry or a web address: a fit then prepares it first,
    // every time (ADR-0130).
    bool hasOnlineLinks() const;
    /// Fetches that data, from the app's cache or else the collection, checks each file's digest and fills the
    /// experiments; `done` gets empty or why not. Each call is an operation of its own: a later one, or the project's
    /// retirement, keeps an earlier one from filling or answering.
    void fetchCollectionData(std::function<void(const QString&)> done);
    /// The Experiment page's Download for data not here yet.
    Q_INVOKABLE void downloadCollectionData();
    // A linked scan read on demand, once its fetchers are set: its file list and its template file, so the views
    // and Fit work at once (the owner, 2026-12-09). An HDF5 series whose file is in the cache is read from there.
    // Nothing for any other project, or for a scan's files in the browser.
    void prepareLinkedScan();
    /// Reads collection entry `id`'s file `member` (or a web address, with `member` empty), never more than `limit`
    /// bytes.
    using CollectionFetcher = std::function<void(const QString& id, const QString& member, std::uint64_t limit,
                                                 std::function<void(const QByteArray&, const QString&)> done)>;
    void setCollectionFetcher(CollectionFetcher fetcher) { collection_fetcher_ = std::move(fetcher); }
    /// The web address of entry `id`'s file `member`, for its reads in blocks; `done` gets it, empty for a source
    /// without ranges, or an error.
    using CollectionAddresser = std::function<void(const QString& id, const QString& member,
                                                   std::function<void(const QString&, const QString&)> done)>;
    void setCollectionAddresser(CollectionAddresser addresser) { collection_addresser_ = std::move(addresser); }
    /// The files of a linked scan's collection entry (ADR-0130), downloaded through the collections the app reads.
    using ScanFilesFetcher = std::function<void(
        const QString& id, std::function<void(std::shared_ptr<const ScanFiles>, const QString&)> done)>;
    void setScanFilesFetcher(ScanFilesFetcher fetcher) { scan_files_fetcher_ = std::move(fetcher); }
    /// A linked scan read on demand (the owner, 2026-12-09): its entry's file list with nothing downloaded (a folder
    /// at a web address may come with its files), then each file by its name when it is needed.
    void setScanListFetcher(ScanFilesFetcher fetcher) { scan_list_fetcher_ = std::move(fetcher); }
    // `sha256`: the digest the scan's own checked list records for the file.
    using ScanMemberFetcher = std::function<void(const QString& id, const QString& name, const QString& sha256,
                                                 std::function<void(const QByteArray&, const QString&, bool)> done)>;
    void setScanMemberFetcher(ScanMemberFetcher fetcher) { scan_member_fetcher_ = std::move(fetcher); }
    /// Measured data into a new experiment, made only once the file has been read: the type is the pending one
    /// above unless a token is given; an impossible type or an unreadable file leaves the project untouched. One
    /// Undo entry.
    Q_INVOKABLE bool loadDataIntoNewExperiment(const QUrl& file, const QString& sampleForm = QString(),
                                               const QString& beamMode = QString(), const QString& radiationProbe = QString(),
                                               const edi_app::CollectionOrigin& origin = {});
    /// One axis of the pending new-experiment type (sampleForm, beamMode, radiationProbe); a single crystal is
    /// neutron and constant wavelength, as setExperimentType keeps it.
    Q_INVOKABLE bool setNewExperimentType(const QString& axis, const QString& token);
    OptionListModel* newExperimentSampleFormOptions() { ensureNewExperimentOptions(); return new_experiment_sample_form_options_; }
    OptionListModel* newExperimentBeamModeOptions() { ensureNewExperimentOptions(); return new_experiment_beam_mode_options_; }
    OptionListModel* newExperimentRadiationProbeOptions() { ensureNewExperimentOptions(); return new_experiment_radiation_probe_options_; }
    OptionListModel* newExperimentDimensionalityOptions() { ensureNewExperimentOptions(); return new_experiment_dimensionality_options_; }
    OptionListModel* newExperimentPolarisationOptions() { ensureNewExperimentOptions(); return new_experiment_polarisation_options_; }
    QString newExperimentDimensionalityToken() const;
    QString newExperimentPolarisationToken() const;
    OptionListModel* newExperimentScatteringTypeOptions() { ensureNewExperimentOptions(); return new_experiment_scattering_type_options_; }
    OptionListModel* newStructureKindOptions() { ensureNewStructureOptions(); return new_structure_kind_options_; }
    OptionListModel* newStructureCalcMethodOptions() { ensureNewStructureOptions(); return new_structure_calc_method_options_; }
    void ensureNewStructureOptions();
    QString newExperimentScatteringTypeToken() const;
    QString newExperimentSampleFormToken() const;
    QString newExperimentBeamModeToken() const;
    QString newExperimentRadiationProbeToken() const;
    // One type axis ("sampleForm", "beamMode", "radiationProbe", "scatteringType") of an experiment without
    // data set to `token`: the experiment is made anew with that type, keeping its name, its link and,
    // within one beam mode, its range.
    Q_INVOKABLE bool setExperimentType(int index, const QString& axis, const QString& token);
    // ADR-0087's switches for the experiment at `index` and the experiments it is tied to (its set, else the
    // project's): "Phase ratios shared" and "Same for all experiments" for a parameter named without its datablock.
    // Each turn is one undoable step; a refusal writes nothing and is reported.
    Q_INVOKABLE bool phaseRatiosShared(int index) const;
    Q_INVOKABLE bool setPhaseRatiosShared(int index, bool on);
    Q_INVOKABLE bool sameForAllExperiments(int index, const QString& path) const;
    Q_INVOKABLE bool setSameForAllExperiments(int index, const QString& path, bool on);
    // The same switch for a Parameters table row: whether it applies (an experiment's parameter in a project of
    // several experiments), whether it is on, and turning it.
    Q_INVOKABLE bool sameForAllApplies(edi_app::ParameterItem* parameter) const;
    Q_INVOKABLE bool sameForAll(edi_app::ParameterItem* parameter) const;
    Q_INVOKABLE bool setSameForAll(edi_app::ParameterItem* parameter, bool on);
    // The place of the structure of this name in the project, or -1: its colour (edi ADR-0017 §8).
    Q_INVOKABLE int structureIndex(const QString& name) const;

    QString apply(const edi::Edit& change, bool structural) override;
    QString apply_undoable(const edi::Edit& change) override { return apply_undoable(change, {}); }
    QString apply_undoable(const edi::Edit& change, const std::function<void(edi::Project&)>& to_template) override;
    QString assign_parameter_value(edi::Parameter& parameter, double value, const std::string& text = {}) override;
    QString assign_parameter_free(edi::Parameter& parameter, bool free) override;
    bool parameter_shared(const edi::Parameter& parameter) const override;
    const edi::Parameter* parameter_shared_leader(const edi::Parameter& parameter) const override;
    QString parameter_share_refusal(const edi::Parameter& parameter) const override;
    int parameter_share_count(const edi::Parameter& parameter) const override;
    QString assign_parameter_shared(edi::Parameter& parameter, bool shared) override;
    QString apply_relation_edit(const edi::Edit& change) override;
    QString apply_relation_control(const edi::Edit& change, const ProjectEditor::RelationAction& action) override;
    RelationOutcome append_constraint(edi::Project&, edi::ParameterConstraint&&, const ProjectEditor::RelationAction&) override;
    const ProjectEditor::RelationAction* prepared_append() const override {
        const auto& input = widget_relation_input_;
        return input && !input->consumed && input->expected.kind == ProjectEditor::RelationAction::Kind::ConstraintAppend
                   ? &input->expected : nullptr;
    }
    bool control_prepared() const override {
        return (widget_relation_input_ && !widget_relation_input_->consumed) || (widget_creation_input_ && !widget_creation_input_->consumed);
    }
    void rows_waiting_changed() override;
    QString last_refusal() const override { return last_error_; }
    QString rename_structure(edi::Structure& structure, const std::string& name) override;
    QString apply_calc_method(edi::Structure& structure, const std::string& token) override;
    QString rename_experiment(edi::Project& project, edi::ExperimentBase& experiment, const std::string& name) override;
    bool canUndo() const { return can_undo_; }
    Q_INVOKABLE void undo();
    bool canRedo() const { return can_redo_; }
    QString undoLabel() const { return undo_label_; }
    QString redoLabel() const { return redo_label_; }
    QString undoBlocked() const { return undo_blocked_; }
    bool undoPrepared() const { return fit_undo_input_ != nullptr; }
    Q_INVOKABLE void redo();
    bool fitUndoAvailable() const;
    // A Text tab's apply (edi ADR-0017 §7): the project file `file` replaced by `text`, read as opening the project
    // reads it, on a copy (edi::project_with_file_text); the read project replaces this one in one Undo step. The
    // refusal, with nothing changed, or empty.
    // `shown` is the text as the tab shows it, when the tab gave `text` with the outputs put back: a refusal names a
    // line of `shown`. The refusal stays in Messages while the edit stands (`textRefusals`), until the file's text is
    // applied or the edit dropped (`dropTextRefusal`).
    Q_INVOKABLE QString applyText(const QString& file, const QString& text, const QString& shown = QString());
    Q_INVOKABLE void dropTextRefusal(const QString& file);
    QMap<QString, QString> textRefusals() const { return text_refusals_; }
    // Whether the last applyText waits for the user's answer about measured data; `settled` is then called with its
    // outcome: empty once applied, else why not.
    Q_INVOKABLE bool textApplyAsked() const { return text_asked_; }
    Q_INVOKABLE void whenTextSettled(const QJSValue& settled) { if (text_settled_) *text_settled_ = settled; }

    // , the fit's three owner-thread steps (FitViewModel): the project took a fit's result — every view
    // publishes it, the pattern included, in one step; a frame of a running fit is drawn; the patterns go back
    // to what the project holds (a fit that wrote nothing).
    // `recorded`: the history has the fit as a step.
    void publishFit(bool recorded);
    // A fit about to start, and one whose result the project took: one step, before anything shows it. The refusal of
    // a fit that cannot be kept: the project is then as the fit found it.
    void noteFitStart();
    QString adoptFit(bool staged, bool accepted);
    // Why the last fit is not applied, or empty. It is tried again, or let go.
    QString unappliedFit() const { return unapplied_ ? unapplied_->why : QString(); }
    QString unappliedRefusal() const;
    Q_INVOKABLE void applyUnappliedFit();
    Q_INVOKABLE void discardUnappliedFit();
    // A fit's or a shown dataset's patterns; a dataset's may bring the first experiment's d-spacing capture.
    // Each experiment's pattern of `frame`, and on d its `d_frames` entry where it has one.
    void showFitFrame(const edi::FitFrame& frame, std::vector<edi::PatternSource> d_frames = {},
                      const QJsonObject& work = {});
    void restorePatterns();
    // A scan run's owner-thread steps (FitViewModel): before a fresh run, the previous results set aside, which
    // Undo restores; each file it fits; the file it shows while followed; its end, after which the shown dataset is
    // viewed again from the rows on disk. The shown dataset stays in the model while the scan runs from the template.
    QString prepareScan(bool fresh, bool refit = false);
    // Reset fits (FitViewModel::reset): every dataset's fit result cleared, one Undo step; the refusal, if any.
    QString resetScan();
    // Why an edit or a single or joint fit waits: a chosen dataset is still being read, so the model still shows the
    // one before; empty otherwise.
    QString pendingRefusal() const;
    // The template a scan runs from: the stored one while a dataset is shown, else none (the model is the template).
    const edi::Project* scanTemplate() const { return scan_template_ ? &*scan_template_ : nullptr; }
    // The place of the file's dataset in the scan, or -1 when its row could not be indexed.
    int scanFileFitted(const edi::ScanFileRecord& record, QString& refusal);
    // Around the rows of one delivery of fitted files: a series' views are told once, at the end.
    void beginScanResults() { ++scan_results_batch_; }
    void endScanResults();
    // A followed file handed over with its receipt token: FitViewModel accepts the receipt only for the token it
    // handed over last.
    void followScanFile(const std::string& file, std::uint64_t token);
    // A followed file with its pattern as the fit left it: shown like followScanFile, its pattern not calculated
    // again (edi ADR-0029).
    void followScanFrame(const std::string& file, const edi::FitFrame& frame, std::uint64_t token);
    // A parametric fit's latest iterate (ADR-0116), drawn as one snapshot; the selection stays where it is.
    void showParametricIterate(const edi::ParametricIterate& iterate);
    // Every pattern with no pattern chart shown (the Stacked or the Map view): the file is presented by becoming the
    // current dataset, counted once a frame is synchronised with it.
    void followScanSelection(const std::string& file, std::uint64_t token);
    // A Stacked view or Map is on screen (setScanViewShown).
    bool scanViewShown() const { return !scan_views_shown_.empty(); }
    // No dataset read is in flight or waits to be applied.
    bool viewSettled() const { return !view_reading_ && view_applied_ == view_request_; }
#if EDI_UI_INSTRUMENTATION
    // The UI trace (ui_probe.hpp): the scan dataset whose data the project holds now, and the count of applied views.
    int traceAppliedDataset() const { return trace_applied_dataset_; }
    std::uint64_t traceViewApplied() const { return view_applied_; }
#endif
    // Drops a followed file's pending receipt without counting it (Follow off, a new scan).
    void releaseFollow() { followRendered(false); }
    // A followed scan's newest finished file becomes the current dataset at once (the evolution's line, the list,
    // the selectors), with no read; its pattern follows when the view is ready (edi ADR-0029).
    void markScanFile(const std::string& file);
    // No dataset read is in flight: the last one asked for has been shown (or refused).
    // A followed scan asks for its next pattern once the last view asked for is applied and a pattern chart of the
    // current experiment is shown: a file put on a chart no one sees would be drawn first when it is shown again,
    // older than the files finished meanwhile (edi ADR-0029).
    bool followReady() const { return !view_reading_ && view_applied_ == view_request_ && patternShown(); }
    bool patternShown() const;
    // The run's driver returned: the rows and notes on disk are indexed again, the files skipped after the last
    // row included (a skipped file sends no event). Comes before scanEnded.
    void settleScan();
    // Whether the scan's results hold any processed file (a row, or a skipped file).
    bool scanProcessed() const;
    // Keep the run's solver outcome and time, and report whether completion can be presented.
    bool scanEnded(edi::FitStatus status, double seconds, const QString& projection_refusal);
    // The template file's saved correlation rows, made when its fit's result arrived during a run, are made at the run's
    // end (settleTemplateRows): `template_rows_owed_` names the file then.
    std::string template_rows_owed_;
    void settleTemplateRows();
    // Every pattern, display catches up: the patterns of a scan that ended are all drawn, and the shown dataset is
    // shown as its row gives it (scanEnded waits for this).
    void scanCaughtUp();
    // Why the scan modes cannot run here (no single template experiment, no datasets), or empty.
    QString scanRefusal() const;
    QString apply_setting(const edi::Edit& change) override;
    QString apply_extract_rules(const edi::Edit& change) override;
    void apply_follow_up(const std::function<void()>& edit) override;
    // Whether the edit being made is one the app makes of itself after another.
    bool followUpEdit() const { return follow_up_; }
    QString apply_unread(const edi::Edit& change) override;
    QString value_refusal(const edi::Parameter& parameter) const override;
    QString free_refusal() const override;
    QString apply_background_edit(const edi::ExperimentBase& experiment, const edi::Edit& change,
                                  bool structural) override;
    // A report setting's edit (ADR-0036 §7): the settings as they were kept for Undo.
    // `during_fit`: a setting only a chart reads (the Evolution chart's error bars and range), which may change while
    // a fit runs; every other setting waits for the fit to end.
    QString apply_report_setting(const edi::Edit& change, bool during_fit = false);
    // Writes report settings through the preview's settings door and publishes what they change.
    QString write_report_settings(const edi::Edit& change, bool restoring = false, bool during_fit = false);
    // The scan's results (null outside a scan project).
    const ScanSession* scanSession() const { return scan_session_; }
    /// The shown dataset's place in a scan, and the shown experiment's in the project.
    int currentDataset() const { return current_dataset_; }
    // The scan dataset whose pattern the model holds, once the newest read has arrived (a failed read leaves the one
    // before); -1 while one is read.
    int shownDataset() const { return viewSettled() ? projected_dataset_ : -1; }
    std::size_t shownExperimentPlace() const { return static_cast<std::size_t>(std::max(0, current_experiment_)); }
    /// The project a scan's fits start from: the template, also while another dataset is shown.
    const edi::Project& scanTemplateOrModel() const { return scan_template_ ? *scan_template_ : *project_; }

   signals:
    // A row typed into a table could not be applied: Save or the fit goes on without it.
    void rowsLeftOut();
    void rowsWaitingChanged();
    void parameterSetChanged();
    void nameChanged();
    void projectEdited();
    void titleChanged();
    void descriptionChanged();
    void authorsChanged();
    void suRuleChanged();
    void includeDataOnSaveChanged();
    void patternDSpacingChanged();
    void patternXAxisChanged();
    void evolutionErrorBarsChanged();
    void evolutionRangeWithSuChanged();
    void lastModifiedChanged();
    void currentStructureIndexChanged();
    void currentStructureChanged();
    void currentExperimentIndexChanged();
    void currentExperimentGroupChanged();
    void currentDatasetIndexChanged();
    void currentExperimentChanged();
    void canLoadStructureChanged();
    void canCreateExperimentChanged();
    void newExperimentTargetChanged();
    void newExperimentInstrumentFileChanged();
    void newExperimentInstrumentRefusalChanged();
    void newExperimentDataFileChanged();
    void newExperimentDataCountChanged();
    void newExperimentDataRefusalChanged();
    void newExperimentRefusalChanged();
    void newExperimentHoldsFilesChanged();
    void newExperimentReadyChanged();
    void newExperimentWaitingChanged();
    void newExperimentFilled(bool instrument);  // a file changed newExperimentValues: an instrument file, or data
    void newExperimentBanksAsked();             // the instrument file chosen has to be matched to the data's banks
    void newExperimentClosed(bool created);
    void newExperimentSampleFormTokenChanged();
    void newExperimentBeamModeTokenChanged();
    void newExperimentRadiationProbeTokenChanged();
    void newExperimentScatteringTypeTokenChanged();
    void newExperimentValuesChanged();
    void experimentModelsChanged();
    /// The project closed or was replaced (retired): nothing is loaded into it any more.
    void closed();
    void lastErrorChanged();
    void canUndoChanged();
    void canRedoChanged();
    void undoLabelChanged();
    void redoLabelChanged();
    void undoBlockedChanged();
    void undoPreparedChanged();
    // Each edit, as it is made: what keeps unsaved work follows it (the web app, edi ADR-0052 §9).
    void edited();
    void refused(const QString& message);
    // In place of `refused` where the assistant's answer holds the refusal: no window opens, Messages lists it.
    void assistantRefused(const QString& message);
    // A change of the assistant's went back after its answer, as the pattern could not be calculated with it. `values`:
    // the parameters that went back, each with the value it went back to and the one tried, or the step by its Undo name.
    void assistantChangeTakenBack(const QString& values, const QString& reason);
    // In place of `refused` for a load of loadDataStored or refuseStartedLoadInWindow, before its dataLoadSettled.
    void storedLoadRefused(int load, const QString& message);
    void magneticGroupsFound(const edi_app::MagneticGraph& graph);
    void magneticIrrepsFound(const edi_app::MagneticGraph& graph);
    void magneticCandidatesAdded(int request, int count);
    void magneticCandidatesRefused(int request, const QString& message);
    void magneticGroupsRefused(const QString& message, int request);
    void propagationVectorsFound(const QList<edi_app::KVectorRow>& rows, qint64 snapshot);
    void kSearchChanged();
    void propagationVectorsRefused(const QString& message, qint64 snapshot);
    // A grouping previewSeriesGroups worked out: what it found, and whether the files make a series.
    void seriesGroupsPreviewed(int request, const QString& text, bool valid);
    // listDatasetFolder's answer: the folder's data files in name order, at least one, and how many it could not read;
    // Messages names those.
    void datasetFolderListed(edi_app::ExperimentViewModel* experiment, const QList<QUrl>& files, bool joining, int leftOut);
    // countFilePatterns' answer: the patterns, 1 for a file that is no series or cannot be read (its load says why).
    void filePatternsCounted(int request, int patterns);
    // readDownloads' answer: what could be read is held for the loaders.
    void downloadsRead(int request);
    // In place of `refused` for a checkFilesTogether asked by a window, before its filesChecked.
    void filesRefused(int request, const QString& reason);
    // One of the files of a checkFilesTogether is a GSAS or Bruker data file; before its filesChecked.
    void filesHoldGsas(int request);
    // checkFilesTogether's answer; not accepted, the refusal has been announced.
    void filesChecked(int request, bool accepted);
    // A message for the status bar's Messages (Session lists it): a load's account.
    void message(const QString& text);
    // A message told before is no longer true: it leaves the list.
    void messageEnded(const QString& text);
    // An information entry for the Messages: a removed structure's links, or why an estimate with the calculated peaks
    // set to auto subtracted or ignored them (the owner, 2026-10-20).
    void information(const QString& text);
    // The file warnings of a Text-tab state the project took, an accepted apply of `edited` or its undo, each with its
    // file relative to the project. Another file's warnings do not block an apply; Messages lists them until an apply
    // no longer reports them, and the edited file's earlier warnings give way to these.
    void fileWarnings(const QString& edited, const QStringList& files, const QStringList& texts);
    void pathChanged();
    void modifiedChanged();
    // See answerOneWay.
    void oneWayAsked(int question, const QString& name, const QString& title, const QString& consequence);
    void unappliedFitChanged();
    void savingChanged();
    // A calculation was published; each experiment's pattern holds its outcome (Session's message list).
    void recalculated();
    // A finished fit was judged (edi ADR-0152): `fitMessages` names each value that is not physical.
    void fitChecked();
    // A Text tab's edit was refused, or its refusal left (`textRefusals`).
    void textRefusalsChanged();
    void calculatingChanged();
    void adjustingChanged();
    // A calculation began, and ended, on the worker (edi::LivePreview's `calculating` and `calculated` hooks):
    // every one it runs, a superseded one included, in order, each before its publication or rejection. What
    // counts the calculations an input costs (the owner's one-calculation rule).
    void calculationStarted();
    void templateIndexChanged();
    void scanChanged();
    void seriesModeChanged();
    void seriesChanged();
    void bankLabelsChanged();
    void seriesNameChanged();
    void seriesVariableChanged();
    void seriesPointCountChanged();
    void currentBankChanged();
    void listingDatasetFolderChanged();
    void missingDataFolderChanged();
    void scanColumnsChanged();
    void missingDataFileChanged();
    void loadingDataChanged();
    void readingDataChanged();
    // Exactly once for every load a route started, with its number: applied (true), or refused, cancelled, replaced
    // by a newer load or its experiment removed (false). A view-model destroyed first settles nothing: a waiter watches
    // its `destroyed` too.
    void dataLoadSettled(int load, bool loaded);
    void dataLoadQuestionChanged();
    void askDataLoadOptionsChanged();
    void pendingCollectionDataChanged();
    void downloadLocalChanged();
    void downloadTotalChanged();
    void colourSchemeChanged();
    void experimentColourPositionsChanged();
    void structureColourPositionsChanged();
    void colourPositionCountChanged();
    void structureMarksChanged();
    // Any of the three changed: what the report and the experiments follow.
    void colourPositionsChanged();
    void stackedSpacingChanged();
    void mapDirectionChanged();
    void calculationFinished();

   private:
    // The popup's last found graph, and the search it answers (a newer search drops an older result).
    std::optional<edi::MagneticCandidateGraph> magnetic_graph_;
    int magnetic_graph_structure_ = -1;
    unsigned magnetic_search_ = 0;
    struct MagneticGraphJob;
    std::shared_ptr<MagneticGraphJob> magnetic_graph_job_;  // the last group or irrep search
    void leaveMagneticGraph();  // before a new search, which the one before must not hold back
    // Emscripten's libc++ has no std::stop_source. A job's worker holds the job, so its token can point at the flag.
    class StopSource {
       public:
        struct Token {
            const std::atomic<bool>* requested;
            bool stop_requested() const noexcept { return requested->load(); }
        };
        void request_stop() noexcept { requested_.store(true); }
        bool stop_requested() const noexcept { return requested_.load(); }
        Token get_token() const noexcept { return {&requested_}; }

       private:
        std::atomic<bool> requested_{false};
    };
    struct MagneticAddJob {
        int request = 0;
        std::size_t total = 0;
        std::atomic<std::size_t> completed{0};
        std::atomic<bool> validating{false};
        StopSource stop;
    };
    int magnetic_add_request_ = 0;
    std::shared_ptr<MagneticAddJob> magnetic_add_job_;
    void validateMagneticAdd(int graph) const;
    bool publishMagneticAdd(qint64 snapshot, const std::shared_ptr<const edi::PreparedMagneticCandidates>& prepared,
                            const std::vector<std::string>& withoutIntensity, bool select, const edi::Edit& change);
    // Find k: the inputs hash of each experiment at its last kept fit, by name, and the last search's snapshot.
    // Hashed from the kept fit's snapshot when Find k first reads them: building the engine for it took about a second
    // of the GUI thread at every fit's end.
    mutable std::map<std::string, std::uint64_t> fit_stamps_;
    mutable std::shared_ptr<const edi::Project> fit_stamps_source_;
    const std::map<std::string, std::uint64_t>& fitStamps() const;
    std::string last_magnetic_added_;  // the first structure the last magnetic Add made
    QString last_magnetic_note_;       // A7: the candidates of the last Add without magnetic intensity
    QStringList last_magnetic_added_list_;
    QList<bool> last_magnetic_added_full_order_;
    // Find k's inputs, fixed when the peaks are extracted: the parent by row, name and content, the experiment by
    // row, name and inputs hash, and the peaks. A search, its result and the chooser all read this one snapshot; a
    // new extraction retires every search still running on an older one.
    struct KSnapshot {
        int parent = -1;
        std::string parent_name;
        std::string parent_key;
        int experiment = -1;
        std::string experiment_name;
        std::uint64_t stamp = 0;
        std::vector<edi::MagneticPeak> peaks;
    };
    std::shared_ptr<const KSnapshot> k_snapshot_;  // the last extraction (the Structure page's data route)
    unsigned k_search_ = 0;
    struct KSearchJob {
        qint64 snapshot = 0;
        StopSource stop;
        std::mutex mutex;
        edi::MagneticKProgress progress;
    };
    std::shared_ptr<KSearchJob> k_search_job_;
    void stopPropagationSearch() noexcept;
    void takeKSnapshot(int index, int experiment, std::vector<edi::MagneticPeak> peaks);
    // The current experiment's k search: its parent, candidate peaks, marks and the roles the last current search
    // gave them. Any edit retires the marks. The one owner of marking state: whether marking is on, its experiment
    // and admitted parent, the candidates and marks. Every path that acts on it, a tap, a snapshot, a search or a
    // role update, first asks
    // kMarkingCurrent() whether that parent is still the experiment's one enabled crystal, by index and by name; Add's
    // own edit keeps the marks shown, and the next action finds the parent gone and ends marking.
    struct KMarks {
        bool active = false;
        int experiment = -1;
        int parent = -1;
        std::string parent_name;
        // The bank the candidates were measured on, by identity, and its scientific inputs then: a mark kept for
        // display is measured again before a search when either changed.
        std::weak_ptr<const edi::BraggPdExperiment> bank;
        std::uint64_t inputs = 0;
        std::vector<edi::MagneticPeak> candidates;
        std::vector<int> marks;
        QStringList roles;  // per mark, after a search on exactly these marks
        QString note;
    };
    KMarks k_marks_;
    bool kMarkingCurrent() const;
    // Each marking session's id, which a pending tap must still match.
    quint64 k_session_ = 0;
    // The kept marks measured again on the bank and inputs they are now shown with, when those changed.
    void kRemeasure();
    // Whether a mark may stand at `x` on that bank: inside the measured range and outside every excluded region. A
    // tap, a remap and a snapshot all ask it.
    bool kMeasurable(int experiment, double x) const;
    std::uint64_t kInputs(int experiment) const;
    quint64 k_generation_ = 1;  // every change of the marks
    struct KSearchSnapshot {
        qint64 id = 0;
        quint64 generation = 0;
        int parent = -1;
        std::string parent_name;
        std::string parent_key;
        int experiment = -1;
        std::string experiment_name;
        std::uint64_t inputs = 0;
        bool calculated = false;
        std::vector<edi::MagneticPeak> marks;
    };
    std::map<qint64, std::shared_ptr<const KSearchSnapshot>> k_snapshots_;
    // The rows each snapshot's search ranked, by their k, kept with the snapshot.
    std::map<qint64, std::vector<QStringList>> k_rows_;
    std::map<qint64, std::vector<QStringList>> k_row_roles_;  // each ranked row's roles for the snapshot's marks
    qint64 k_next_snapshot_ = 0;
    int magnetic_graph_id_ = 0;  // the request the held graph answered
    qint64 magnetic_graph_snapshot_ = 0;  // the Find k snapshot and ranked row it was searched for, if any
    int magnetic_graph_row_ = -1;
    void changeKMarks();
    bool adding_k_ = false;  // an Add from Find k is publishing: its own edit does not retire the marks
    void setKNote(const QString& note);
    void retireKMarks();
    // The information entry for an estimate with the calculated peaks set to auto (none for another setting).
    void postAutoModelReason(const std::string& experiment, const std::string& reason);
    void publish(bool structural);
    // Each of these signals only what changed since it was last published (the owner's per-property
    // rule).
    void publishMetadata();
    void publishCurrent();
    // ADR-0031 §1: the structure id, the experiment id and a scan's dataset file last selected in this project, in
    // the app's settings keyed by the project's folder; stored only once restored.
    QStringList storedSelection() const;
    std::uint64_t noteSelection() const;
    void storeSelection() const;
    QString selectionKey() const;
    bool selection_restored_ = false;
    QTimer selection_store_timer_;
    void syncBlocks();
    void completeSymmetry();
    void syncParameterTable(bool refresh_report = true);
    void invalidateTexts();
    // A calculation the worker finished was published into the project (edi::LivePreview's hook).
    void published(const edi::PreviewResult& result);
    // A wavelength the calculation would refuse to list reflections for is refused before it is written: the
    // refusal, or empty. The second wavelength's 0 stays allowed.
    QString wavelengthRefusal(const edi::Parameter& parameter, double value) const;
    void publishCalculating();
    void setLastError(const QString& error) final;
    /// The project's structure of this name, or null.
    const edi::Structure* heldStructure(const std::string& name) const;
    /// Whether the project holds the structure `file` describes, under its name and with the same content.
    bool holdsStructureOf(const QUrl& file) const;
    // What readDownloads read, by file, until a loader takes it.
    // Each with its outcome: what was read, or the refusal and the file it names, given again without reading again.
    struct ReadStructure {
        std::optional<edi::Structure> structure;
        std::vector<std::string> notes;
        std::string refusal, failed_file;
    };
    struct ReadExperiments {
        std::vector<edi::BraggPdExperiment> experiments;
        std::vector<edi::ExperimentDataset> members;
        std::vector<std::string> notes;
        bool refused = false;
        std::string refusal, failed_file;
    };
    struct ReadDownloads {
        std::map<std::string, ReadStructure> structures;
        std::map<std::vector<std::string>, ReadExperiments> experiments;
        // What each .edi file holds, for the wording of a refusal (wrong_place) without opening it again.
        std::map<std::string, edi::EdiTextKind> kinds;
    };
    /// What the downloaded .edi file at `file` holds, when readDownloads found it.
    std::optional<edi::EdiTextKind> readKind(const QString& file) const;
    ReadDownloads read_downloads_;
    int read_downloads_request_ = 0;
    // Whether the read under way is still wanted: the worker asks before each file.
    std::shared_ptr<std::atomic<bool>> read_wanted_ = std::make_shared<std::atomic<bool>>(false);
    // The counts countFilePatterns has under way, each with whether it is still wanted.
    std::map<int, std::shared_ptr<std::atomic<bool>>> counting_;
    /// The structure in `path`, as readDownloads read it when it did, else read now.
    edi::Structure readStructure(const std::string& path, const edi::WarningSink& show);
    /// The experiments of `paths`, as readDownloads read them when it did, else read now against `project`.
    std::vector<edi::BraggPdExperiment> readExperiments(const edi::Project& project, const std::vector<std::string>& paths,
                                                        const edi::WarningSink& show, std::vector<edi::ExperimentDataset>* members);
    friend class Session;
    friend class FitViewModel;
    friend class ReportViewModel;
    friend class AssistantViewModel;
    friend class TrialLockTests;
    friend class LoadAttemptTests;
    // One-shot ordinary Save entry origin and stack-local emitted origin.
    // Manual edits/Save carry zero, including nested and early-error callbacks.
    std::uint64_t assistant_save_origin_=0, project_edit_origin_=0;
    void notifyProjectEdited(std::uint64_t origin=0);
    struct WidgetParameterInput {
        enum class Field { Value, Free, FreeGroup } field = Field::Value;
        const edi::Parameter* parameter = nullptr;
        std::vector<const edi::Parameter*> members; // Original exact free-header set; no QObject ownership.
        double value = 0;
        // Every value a shown Auto fit sets in this step, this one's among them: one edit. With a fit to follow, that fit
        // judges it.
        std::vector<std::pair<const edi::Parameter*, double>> together;
        bool next_fit = false;
        bool free = false, consumed = false;
        EditOutcome outcome;
    };
    struct FitUndoInput {
        std::uint64_t attempt = 0;
        edi::History::Id step = 0;  // the one it takes back
        bool consumed = false, started = false;
        EditOutcome outcome;
    };
    std::shared_ptr<FitUndoInput> fit_undo_input_;
    // The red marks of the shown fit result and their Messages lines (edi ADR-0152). syncFitMarks alone sets, keeps or
    // clears them: they describe one held result and the data it is shown with.
    enum class FitMarks {
        Changed,     // any publication: judged again only when another result, or none, is shown, or with other values
        Adopted,     // a save took its rounded values
        Renewed,     // a result was opened, restored, left or removed
        Calculated,  // the calculation the judgement waited for is here
        Ended,       // a fit ended with this result
        Refused,     // a fit ended without one: its widths are named when they are why
    };
    struct FitMarksOf {
        bool held = false;
        int dataset = -1;  // a scan's shown point
        double seconds = 0.0, reduced_chi_square = 0.0;
        int iterations = 0;
        std::uint64_t members = 0;  // of what its fit varied and gave
        std::uint64_t values = 0;  // of every parameter's value and each structure's and experiment's name
        std::vector<std::uint64_t> data = {};  // the write identity each experiment's data already has
        bool operator==(const FitMarksOf&) const = default;
    };
    struct FitJudgement;
    void syncFitMarks(FitMarks why);
    FitMarksOf shownFit() const;
    void markFitShown(FitMarksOf& shown) const;
    FitJudgement judgeFit(const std::set<std::string>& varied, bool refused);
    void clearRefusal();
    void showFitWarnings();
    std::map<QString, ParameterRegistry::FitWarning> fit_warnings_;
    std::map<QString, ParameterRegistry::FitWarning> refusal_warnings_;  // the same terms as `refusal_messages_`
    QStringList fit_messages_;
    QStringList refusal_messages_;  // the widths that are why the last fit was refused
    FitMarksOf refusal_of_;         // what it was refused at
    FitMarksOf fit_marks_of_;
    bool fit_marks_due_ = false;      // waiting for the calculation that places the reflections
    QMap<QString, QString> text_refusals_;
    void keepTextRefusal(const QString& file, const QString& refusal);
    QString applyTextRefusal(const QString& file, const QString& text, const QString& shown);
    bool fit_undo_invoking_ = false;
    std::shared_ptr<FitUndoInput> prepareFitUndo();
    void finishFitUndo(const std::shared_ptr<FitUndoInput>&) noexcept;
    struct WidgetEditProof {
        edi::WorkStamps before;
        std::optional<edi::WorkStamps> after;
    };
    void captureWidgetEditProof(WidgetEditProof&,const edi::Edit::AppliedResult&) noexcept;
    struct WidgetRelationInput {
        WidgetEditProof proof;
        edi::Edit::AppliedResult applied_result;
        ProjectEditor::RelationAction expected;
        bool consumed = false;
        EditOutcome outcome;
    };
    struct WidgetCreationInput {
        WidgetEditProof proof;
        CreationAction expected;
        // Opted in only by individual assistant actions; manual/compound readers unchanged.
        bool bounded_result = false, result_identity_refused = false;
        edi::Edit::AppliedResult applied_result;
        bool consumed = false;
        EditOutcome outcome;
    };
    std::shared_ptr<WidgetCreationInput> widget_creation_input_;
    std::shared_ptr<WidgetCreationInput> prepareWidgetCreation(const CreationAction&);
    void finishWidgetCreation(const std::shared_ptr<WidgetCreationInput>&) noexcept;
    // Why a linked-structure control cannot be used now, empty when it can.
    QString phaseControlRefusal(const CreationAction& actual, const edi::ExperimentBase& experiment,
                                const edi::LinkedStructure* link, const std::shared_ptr<WidgetCreationInput>& input);
    // apply_creation_control for a control of an experiment.
    QString applyExperimentControl(const edi::Edit& change, bool structural, const CreationAction& actual,
                                   const std::shared_ptr<WidgetCreationInput>& input);
    QString apply_creation_control(const edi::Edit&, bool structural, const CreationAction&) override;
    void noteUnscaled(const edi::ExperimentBase& experiment, const edi::CommonScaleOutcome& scaled);
    void noteUnscaled(const QString& name, const edi::CommonScaleOutcome& scaled);
    using LoadNotes = std::vector<std::pair<std::string, edi::DataLoadOutcome>>;
    // Why applyText does not take `applied_text`, read as `read` and shown as `shown`: an item the file does not hold, or
    // one given twice. `read_refusal` words what the reader throws.
    std::optional<QString> unappliedItemsRefusal(const edi::Project& read, const QString& file, const std::string& applied_text,
                                                 const std::string& shown, const edi::ModeFamilyTextResult& mode_families,
                                                 const std::function<QString(const char*)>& read_refusal) const;
    // Whether applyText may change the measured data of these experiments; if not, the user is asked.
    bool agreedToChangeData(const QString& file, const QString& given, const QString& shown_text,
                            const std::vector<std::string>& changed_data);
    // After applyText's edit of `file`: its outcome waits for the calculation the edit asked for, if any.
    void tellTextOnceCalculated(const QString& file);
    // The warnings a read of `file`'s text gives for the project as it is, as fileWarnings.
    void reportFileWarnings(const QString& file);
    struct WidgetFileInput {
        std::function<bool()> source_current;
        QUrl reader_path; // Internal immutable-byte stage for the original path-only SDK measurement reader.
        enum class Kind { Structure, Measurement };
        Kind kind = Kind::Structure;
        const edi::ExperimentBase* experiment = nullptr;
        bool bounded_result = false, result_identity_refused = false, source_changed = false;
        QString missing;  // the essential value (its item) the data load lacked, when that is what refused it
        edi::Edit::AppliedResult applied_result;
        std::size_t points = 0, skipped = 0, nonpositive = 0, duplicates = 0, reordered = 0, derived = 0;
        QUrl path;
        std::shared_ptr<const edi::assistant::SelectedFile> source;
        bool consumed = false;
        EditOutcome outcome;
        // The load popup's boxes for these data, off when the user names the points or regions (edi ADR-0126).
        bool background = true, excluded_regions = true;
    };
    std::shared_ptr<WidgetFileInput> widget_file_input_;
    std::shared_ptr<WidgetFileInput> prepareWidgetStructureFile(const QUrl&, std::shared_ptr<const edi::assistant::SelectedFile>);
    std::shared_ptr<WidgetFileInput> prepareWidgetMeasurementFile(const QUrl&, std::shared_ptr<const edi::assistant::SelectedFile>, ExperimentViewModel*);
    void finishWidgetFile(const std::shared_ptr<WidgetFileInput>&) noexcept;
    struct WidgetBackgroundInput {
        const edi::ExperimentBase* experiment = nullptr;
        edi::BackgroundPointInput expected;
        const edi::LineSegment* row = nullptr;
        const edi::LineSegment* result_row = nullptr;
        std::vector<const edi::LineSegment*> members;
        bool names = false, rename = false, consumed = false;
        EditOutcome outcome;
    };
    std::shared_ptr<WidgetBackgroundInput> widget_background_input_;
    std::shared_ptr<WidgetBackgroundInput> prepareWidgetBackground(edi::ExperimentBase&, const edi::BackgroundPointInput&);
    std::shared_ptr<WidgetBackgroundInput> prepareWidgetBackgroundRename(edi::ExperimentBase&, edi::LineSegment&, const std::string&);
    std::shared_ptr<WidgetBackgroundInput> prepareWidgetBackgroundNames(edi::ExperimentBase&);
    void finishWidgetBackground(const std::shared_ptr<WidgetBackgroundInput>&) noexcept;
    edi::Edit::AppliedResult* relation_result_ = nullptr; // Scoped manual complete-row pin only.
    std::shared_ptr<WidgetRelationInput> widget_relation_input_;
    std::shared_ptr<WidgetRelationInput> prepareWidgetRelations(const ProjectEditor::RelationAction& action);
    void finishWidgetRelations(const std::shared_ptr<WidgetRelationInput>& input) noexcept;
    std::shared_ptr<WidgetParameterInput> widget_input_;
    bool widget_input_executing_ = false;
    std::shared_ptr<WidgetParameterInput> prepareWidgetValue(const edi::Parameter& parameter, double value);
    std::shared_ptr<WidgetParameterInput> prepareWidgetFree(const edi::Parameter& parameter, bool free);
    std::shared_ptr<WidgetParameterInput> prepareWidgetFreeGroup(std::vector<const edi::Parameter*>, bool free);
    void finishWidgetInput(const std::shared_ptr<WidgetParameterInput>& input) noexcept;
    void retire() noexcept;
    bool retired_ = false;
    bool group_fit_refresh_pending_ = false;
    int scan_results_batch_ = 0;
    bool series_owed_ = false;
    unsigned publication_depth_ = 0;
    // Private stack lifetime, not a callback/API or model authority grant. Session
    // may eagerly drain only an idle old owner; active stacks unwind normally.
    struct PublicationScope {
        ProjectViewModel& owner;
        // A user action starts at the outermost scope: the undo steps it adds are counted from here.
        explicit PublicationScope(ProjectViewModel& value) noexcept : owner(value) {
            if (owner.publication_depth_++ == 0) owner.action_from_ = owner.history_.revision();
        }
        ~PublicationScope() {
            if (--owner.publication_depth_ == 0 && owner.retired_) owner.deleteLater();
        }
        PublicationScope(const PublicationScope&) = delete;
        PublicationScope& operator=(const PublicationScope&) = delete;
    };
    // edi ADR-0069: a save operation holds its project from its plan until its publication and notifications are
    // done. Meanwhile edits, Undo, the assistant's changes, a fit start, another save and a replacement refuse; the
    // project is kept alive as long as any copy of the operation can continue.
    unsigned operation_holds_ = 0;
    struct OperationHold {
        QPointer<ProjectViewModel> owner;
        explicit OperationHold(ProjectViewModel& value) : owner(&value) {
            ++value.publication_depth_;
            if (value.operation_holds_++ == 0) emit value.savingChanged();
        }
        ~OperationHold() {
            if (owner.isNull()) return;
            ProjectViewModel& value = *owner;
            if (--value.operation_holds_ == 0) emit value.savingChanged();
            if (--value.publication_depth_ == 0 && value.retired_) value.deleteLater();
        }
        OperationHold(const OperationHold&) = delete;
        OperationHold& operator=(const OperationHold&) = delete;
    };
    QString operationRefusal() const;
    // Keep the exact old sealed files alive until normal QObject deferred deletion.
    std::shared_ptr<ImmutableAssistantResult> retired_result_;
    // `trial`: the assistant's own trial asks (its fit start). While an assistant trial is open nothing else may edit
    // the project (edi ADR-0055).
    // `ownSave`: the save operation holding the project asks for its own write, which its hold admits.
    QString criticalEditRefusal(bool restoring = false, bool trial = false, bool ownSave = false,
                                bool saving = false) const;
    QString saveRefusal(bool admitted) const;
    // saveRefusal, after reading the scan's results again when they changed on disk (that refuses this save).
    QString prepareSave(bool admitted = false);
    void recordReportFiles(const std::vector<edi::ReportFile>& rows, bool admitted);
    // The trial lock's own plain message while an assistant trial is open, else empty (edi ADR-0055).
    QString trialLockRefusal() const;
    // Why the next Undo, of a saved fit, is refused; empty when it is not.
    QString savedFitRefusal() const;
    // The assistant edit in progress (its own-edit identity), which the trial lock admits.
    std::uint64_t assistant_edit_ = 0;
    // Takes a refusal of that edit into the answer of the assistant's running call; false when no answer will hold it.
    std::function<bool(const QString&)> assistant_takes_;
    // Whether the assistant's answer holds this refusal, so no window has to say it. Never for a change taken back
    // after its answer: that window is the only sign of it.
    bool takenByAssistant(const QString& message) const {
        return !reversing_ && assistant_takes_ && assistant_takes_(message);
    }
    // A shown standard fit is open: its ticks and relations are on the project until it adopts or takes them back,
    // so nothing is saved in between.
    bool staged_fit_hold_ = false;
    // The Undo steps the shown fit's own widget inputs add while it holds the project, noted where they write: the
    // step and the relations and flags right before and after it. Its cleanup takes back only these, so a box the user
    // ticked in between stays theirs, Undo step included.
    // `written` holds, per parameter the step changed, the write identities of its value, uncertainty and free flag
    // right after it: a later write by anyone, of an equal value too, changes them.
    struct StagedWrite {
        // The step the write made. For a stage's values, which no step holds, the newest step when they were written:
        // a step of the user's with a larger id came after them. Ids only grow.
        edi::History::Id step = 0;
        edi::RelationsUndo before, after;
        std::map<std::string, std::array<std::uint64_t, 3>> written;
        // A stage's fitted values put on the project, which the fit takes back itself.
        bool stage = false;
        // The fields the fit had written before, 0 the value and 1 its uncertainty: it takes them back itself, whatever
        // this write set.
        std::set<std::pair<std::string, int>> fits{};
        // It set values for the next fit.
        bool next_fit = false;
    };
    std::vector<StagedWrite> staged_writes_;
    // The project as the shown fit found it.
    std::shared_ptr<const edi::Project> staged_start_;
    edi::History::Id staged_first_ = 0;  // every step made since has this id or a larger one
    // A shown fit opens and ends: its hold on the project, and the history it leaves as it was (edi::History).
    // `edited` is told once an edit of the user's is in the project: that ends the fit, and only starts to here.
    void openShownFit(std::function<void()> edited);
    // `cleanup` is the step that took its writes back, 0 for none. Unless `restored`, what it left on the project
    // becomes a step.
    void endShownFit(bool restored, edi::History::Id cleanup = 0);
    // Why the user's Undo and Redo wait while a shown fit plays; empty otherwise.
    QString shownFitRefusal() const;
    // While a shown fit plays the user changes only what the project holds, in place (edi ADR-0149). Every way into the
    // project asks this one: it says why any other edit waits, and has then shown it. Empty when the edit can go on.
    QString holdForShownFit(const edi::Edit& change);
    // The same for an action that adds, removes or replaces something, asked before it does any work of its own.
    bool heldForShownFit();
    // Whether an act of the shown fit can reach the project now: not in the middle of a change of it.
    bool takesShownAct() const;
    static QString shownStageRefusal();
    // Why a value cannot change while a fit calculates; during a shown fit the user is told here.
    QString runningFitRefusal();
    // Why the project does not take this edit now: a shown fit first, then what editReadinessRefusal says.
    QString userEditRefusal(const edi::Edit& change);
    // Whether an edit made now is the user's, while a shown fit plays.
    bool userEditsShownFit() const;
    // An edit is in the project: the user's ends the shown fit.
    void endShownFitForEdit();
    std::function<void()> shown_fit_edited_;
    static QString shownFitEditRefusal();
    // Whether a step was made by the shown fit and not by the user.
    bool shownFitStep(const edi::History::Step& step, edi::History::Id cleanup) const;
    // The step a shown fit offered to take back a result it did not keep, until the Undo button is clicked for it.
    std::optional<edi::History::Id> staged_undo_;
    // Whether that step is the newest, so a click on Undo takes back that and nothing else.
    bool stagedUndoReady() const {
        const StepExtra* extra = extraOf(history_.next_undo());
        return staged_undo_ && *staged_undo_ == newestStep() && extra != nullptr && extra->staged_back;
    }
    // An edit that shows the staged fit, as it found the project.
    struct ShownEdit {
        std::vector<std::pair<std::string, bool>> owned;  // FitViewModel::stagedOwned
        edi::RelationsUndo before;
        edi::History::Id newest = 0;
    };
    void noteShownEdit(ShownEdit edit);
    // Each parameter's value, uncertainty and free flag write identities, by unique name.
    std::map<std::string, std::array<std::uint64_t, 3>> writeIds() const;
    // A user's step made while the shown fit held the project, changed so that it no longer brings back what the
    // playback wrote: `rebase` gets the relations and parameter states of both its sides, to change.
    using StepRebase = std::function<void(edi::RelationsUndo& before, edi::RelationsUndo& after)>;
    void rebaseStep(edi::History::Id id, const StepRebase& rebase);
    struct AssistantEditScope {
        QPointer<ProjectViewModel> project;
        std::uint64_t id;
        AssistantEditScope(ProjectViewModel* value, std::uint64_t serial, std::function<bool(const QString&)> takes = {})
            : project(value), id(serial) {
            if (!project) return;
            project->assistant_edit_ = id;
            project->assistant_takes_ = std::move(takes);
        }
        ~AssistantEditScope() {
            if (!project || project->assistant_edit_ != id) return;
            project->assistant_edit_ = 0;
            project->assistant_takes_ = nullptr;
        }
        AssistantEditScope(const AssistantEditScope&) = delete;
        AssistantEditScope& operator=(const AssistantEditScope&) = delete;
    };
    bool edit_notification_ = false;
    bool follow_up_ = false;
    bool recorded_edit_ = false;     // inside applyRecordedEdit
    QString applyUndo(const edi::Edit& change, bool structural);
    void holdPublicationFailure(const QString& warning) noexcept;
    void setModified(bool modified, bool recorded = false);

    std::vector<std::string> replaced_on_opening_;  // before project_, whose opening fills it
    std::unique_ptr<edi::Project> project_;
    ParameterRegistry* registry_;
    QList<StructureViewModel*> structure_models_;
    QList<ExperimentViewModel*> experiment_models_;
    StructureListModel* structure_list_;
    ExperimentListModel* experiment_list_;
    // edi ADR-0134: the experiments and the current one's datasets (syncExperimentGroups).
    ExperimentGroupListModel* group_list_;
    ExperimentListModel* dataset_list_;
    BankListModel* bank_list_;
    // The file a plan read, so its load applies that read.
    std::shared_ptr<const edi::InstrumentFile> planned_instrument_;
    QString planned_instrument_path_;
    void syncBanks();
    int current_group_ = -1;
    std::vector<edi::ExperimentGroup> groups_;
    QHash<QString, int> group_dataset_;  // the dataset last shown in each experiment, by its name
    const edi::ExperimentGroup* selectedExperimentGroup() const;
    const edi::DatasetGroup* selectedDataset() const;
    void removeExperimentBlocks(const std::vector<std::size_t>& blocks);
    void syncExperimentGroups();
    void syncDatasetRows();
    ExperimentListModel::Dataset seriesRow(int index) const;
    ParameterTableModel* parameters_;
    AnalysisViewModel* analysis_;
    FitViewModel* fit_ = nullptr;
    // What the Undo of a step needs beyond the project itself (edi ADR-0149).
    struct StepExtra final : edi::History::Extra {
        bool fit = false;            // a fit, which the assistant's Undo takes back through FitViewModel
        bool staged = false;         // a staged fit, with its own flags and relations
        int shown_dataset = -1;      // a fit only the shown model took: it can go back while that dataset is shown
        // The scan's run record on both sides of a fit of one of its datasets. A save may write the record too, so
        // Undo and Redo note what they replace.
        struct RunRecord {
            struct State {
                std::optional<std::string> text;
                ScanSession::Run run;
            };
            State before, after;
            bool known = false;  // false: it could not be read, so it is left alone
        };
        std::optional<RunRecord> run;
        std::string fitted_dataset;  // the scan's dataset a fit made here is of, by file name
        std::uint64_t last_start = 0;  // the number no start typed before that fit has passed
        QString file;                // the Text tab's file, when the step was its apply
        bool constraint_fails = false;  // an opened project's fit, not undone while a constraint does not hold
        bool fitted_values = false;  // a fit an edit with no way back left only the values of
        bool shown_only = false;     // the shown model took it, not the scan's template
        int shown_experiment = -1;   // the experiment shown before others were added
        std::optional<edi::ProjectMetadata> metadata;  // the project's own record as that file's text left it
        bool setting = false;        // it leaves a shown dataset out of the template
        bool report = false;         // a setting no calculation reads
        bool loaded = false;         // measured data was loaded
        bool created = false;        // Create experiment, with the files loaded in its dialog
        bool staged_back = false;    // what a shown staged fit left and did not keep (FitViewModel::offerStagedUndo)
        QString removed_names;       // what Messages said the step took along, said again by its Redo
        quint64 trial_restore = 0;   // the owner whose accepted project its Undo brings back (FitViewModel::offerTrialUndo)
    };
    // What Undo or Redo names the step by.
    static QString stepLabel(const edi::History::Step* step);
    static const StepExtra* extraOf(const edi::History::Step* step) {
        return step == nullptr ? nullptr : static_cast<const StepExtra*>(step->extra.get());
    }
    // One undo step around an edit (edi ADR-0149). It copies what the edit may change, adds the step as soon as the edit
    // has written, and adds none when the edit is refused. What else is written while it lives joins the step.
    class StepRecorder {
       public:
        StepRecorder(ProjectViewModel& owner, const edi::Footprint& changes, std::shared_ptr<StepExtra> extra = nullptr);
        ~StepRecorder();
        StepRecorder(const StepRecorder&) = delete;
        StepRecorder& operator=(const StepRecorder&) = delete;
        void written() noexcept;
        // An edit made inside the step may change more than the step named.
        void widen(const edi::Footprint& changes);
        // What Messages said the edit took along: the step's Redo says it again.
        void keepRemovedNames(const QString& told);
        // Later edits are no longer this step's until it ends: a drag's, which its release adds at once.
        void detach() noexcept;
        // The step leads from an earlier state than the one it found.
        void startFrom(edi::Capture before) {
            before_ = std::move(before);
            shown_before_.reset();
        }
        // The data the edit replaces are still in their files, so it can be undone.
        void keepsData() noexcept { keeps_data_ = true; }
        edi::History::Id step() const noexcept { return step_; }

       private:
        QPointer<ProjectViewModel> owner_;
        edi::Footprint changes_;
        edi::Capture before_;
        std::optional<edi::Capture> shown_before_;  // the shown model's, beside a scan's template
        std::string folder_;
        bool keeps_data_ = false;
        std::shared_ptr<StepExtra> extra_;
        StepRecorder* outer_ = nullptr;
        edi::History::Id step_ = 0;
        edi::History::Revision from_ = 0;
        bool joined_ = false;  // inside another step, which records it
        bool opened_trial_ = false;  // its step is an assistant trial's first
        std::vector<edi::Slot> cause_;  // the parts of the change a follow-up joins, as that change left them
        bool follows_ = false;
        bool one_way_ = false;  // no step: the edit has no way back
        bool no_way_back_said_ = false;  // the user was told an edit adding data cannot be undone
        edi::History::Revision start_ = 0;  // the revision it was written on
        std::optional<edi::History::Revision> one_way_to_;
    };
    // An edit with no way back, kept until its calculation is accepted: a refusal takes it back with the steps and the
    // redo steps there were.
    struct OneWayEdit {
        edi::History earlier;
        edi::History::Step step;
        edi::History::Revision from = 0;
        edi::History::Revision to = 0;
    };
    std::vector<OneWayEdit> one_ways_;  // the newest last, until no calculation decides them
    // Whether the edits above hold as much replaced data as the history may, and whether the newest edit is one.
    bool unsettledDataFull() const;
    QString pendingFullRefusal() const;
    bool oneWayUndecided() const;
    bool blocksHoldMeasuredData(const std::vector<std::size_t>& blocks) const;
    void commitOneWay(edi::History::Step step, edi::History::Revision from);
    // The project a step holds: a scan's template, whichever dataset is shown.
    edi::Capture captureRecorded(const edi::Footprint& footprint);
    edi::Project promotedTemplate();
    // The changes with the data one side needs read again from their files; `refusal` says why one could not be.
    static std::vector<edi::Slot> readAgain(std::vector<edi::Slot> changes, edi::Side side, QString& refusal);
    // Whether Undo and Redo of the step put the template back as well as the shown model.
    bool goesToTemplate(const StepExtra* extra) const {
        return scan_template_.has_value() &&
               (extra == nullptr || (!extra->setting && !extra->shown_only && !extra->report));
    }
    // What Undo and Redo share. Where one says false, this model may be gone: the caller returns at once and touches
    // no member.
    // The step's changes with the data one side needs read again from its files; none when a file cannot be read, which
    // `refusal_text` (with %1 for the reason) then tells the user.
    std::optional<std::vector<edi::Slot>> stepChangesReadAgain(const edi::History::Step& step, edi::Side side,
                                                               const QString& refusal_text);
    // Applies the edit that puts a step back; `done` says whether it applied. False once this model is gone.
    bool putStepBack(const edi::Edit& edit, const StepExtra* extra, bool& done, EditOutcome* staged_back = nullptr);
    // Shows the fit the project holds now, after a folder was linked or a step put back; of a scan its finished rows,
    // unless `rows` says that the caller shows them. False once this model is gone or retired.
    bool showFitRecordPutBack(bool rows);
    // Takes the newest step back, all but its run record and its place in the history; `edited` is the Text tab's file,
    // when that is what goes back. False when Undo ends there: a file could not be read, or as above.
    bool undoStep(edi::History::Id going, const std::shared_ptr<edi::History::Extra>& step_extra, bool& undone, QString& edited, EditOutcome* staged_back);
    // The assistant's Undo of a fit, or of its whole trial, through the fit. False once this model is gone or retired.
    bool undoFitStep(edi::History::Id going, const StepExtra* extra, bool whole_trial, bool& undone);
    // The project as the running fit found it, and the shown model where a scan has no template for the fit to change.
    std::optional<edi::Capture> fit_start_, fit_shown_start_;
    bool template_refitted_ = false;  // the adopted fit gave the scan its template
    // A fit whose run record could not be written: the project is as the fit found it, and the step waits here.
    struct UnappliedFit {
        edi::History::Step step;
        QString why;
        bool accepted = false;  // it ended by itself, not by Stop
    };
    std::optional<UnappliedFit> unapplied_;
    bool applying_unapplied_ = false;
    // Until a run record's write can be settled, the project is held.
    QString record_unsettled_;
    std::function<void(bool published, const QString& why)> record_settled_;
    std::optional<std::string> record_wanted_;
    void announce(const QString& refusal);
    void holdForRecord(const std::optional<std::string>& wanted, const QString& why,
                       std::function<void(bool, const QString&)> settled);
    void settleRecord();
    // The run record as `side` of the step has it, before the project follows; false when it is not.
    bool putRunRecord(StepExtra& extra, const std::vector<edi::Slot>& changes, edi::Side side,
                      const std::string& folder);
    void showRunRecord(const StepExtra& extra, edi::Side side);
    // Writes the run record; `settled` runs once a write that had to be settled later came to `wanted`.
    bool writeRunRecord(const std::optional<std::string>& wanted, std::optional<std::string>& earlier,
                        std::function<void()> settled);
    // The assistant's trial (edi ADR-0055): its steps stay apart in the history. What the project's template and the
    // scan's run record were as it opened goes back with it.
    struct TrialOpening {
        std::shared_ptr<const edi::Project> scan_template;
        std::optional<StepExtra::RunRecord::State> run;
    };
    std::optional<TrialOpening> trial_opening_;
    // A trial a user's edit took over, until that edit stands: refused, it leaves the trial as it was.
    struct LeftTrial {
        edi::History history;
        FitViewModel::TrialState state;
    };
    std::shared_ptr<LeftTrial> trial_left_;
    void openTrial();
    void leaveTrial();
    void returnToTrial(const std::shared_ptr<LeftTrial>& left);
    bool putTrialRecord(std::function<void()> again);
    void showTrialRecord();
    // The modified mark as the history has it.
    void markFromHistory();
    static void keepDescriptions(edi::Project& project, const edi::Project& from);
    void recordOpenedFit();
    // A load's data kept in a step as the places it can be read again from (edi ADR-0149), by the digest of its
    // columns. A place is noted only when it gives the experiment's data as it is now.
    // False, with `changes` as they were, when data the edit added has no place it can be read again from.
    bool sealData(std::vector<edi::Slot>& changes) const;
    void noteDataPlace(const edi::ExperimentBase& experiment, edi::DataPlace place);
    // How a load's file is read again: the experiments it gives, before their axis is converted.
    using Reread = std::function<std::vector<edi::BraggPdExperiment>(const std::string& path)>;
    static Reread fileReread(const edi::BraggPdExperiment& base, bool take_file_name, const edi::DatasetBanks& banks);
    // The place of `path` for the data `loaded` holds; checkedPlace reads it once and gives it only if it gives that
    // data.
    static edi::DataPlace placeOf(const edi::BraggPdExperiment& loaded, const std::string& path, Reread reread);
    static std::optional<edi::DataPlace> checkedPlace(const edi::BraggPdExperiment& loaded, const std::string& path,
                                                      Reread reread);
    void noteDataPlace(const edi::BraggPdExperiment& loaded, const std::string& path, Reread reread);
    // The experiments read from experiment files, before they are added.
    void noteExperimentFilePlaces(const std::vector<edi::BraggPdExperiment>& loaded,
                                  const std::vector<std::string>& paths);
    Reread experimentFileReread() const;
    // The project's own experiment files, after an open or a save.
    void noteProjectPlaces();
    // The template's data of a scan, in the scan's file it was read from.
    void noteScanPlace(const edi::Project& project, const std::string& file);
    static std::string scanFilePath(const edi::Project& project, const std::string& file);
    // A save that copied the scan's files gives the data the steps name a place in the copies too.
    void followScanPlaces();
    std::map<std::string, std::shared_ptr<edi::DataSource>> data_sources_;  // by columns digest
    edi::History::Id newestStep() const noexcept {
        const edi::History::Step* step = history_.next_undo();
        return step == nullptr ? 0 : step->id;
    }
    // Whether the project is one step past `from`.
    bool oneStepFrom(edi::History::Revision from) const noexcept {
        const edi::History::Step* step = history_.next_undo();
        return step != nullptr && step->from == from && step->to == history_.revision();
    }
    // Each experiment view's Load data… state: every experiment but a scan's.
    void syncLoadState();
    // Applies an experiment's replacement by Load data; `mode`, if any, is the project's fitting mode from then on. The
    // refusal, if any.
    QString replaceData(int index, edi::BraggPdExperiment replacement, std::optional<std::string> mode);
    // Keeps a replaced experiment alive until its view model is gone: the old model and its pattern hold it by
    // reference, and they are rebuilt only when the edit publishes (the owner's crash of 2026-11-19).
    void keepUntilModelGone(const edi::ExperimentBase* experiment, const std::shared_ptr<const edi::ExperimentBase>& held);

    // Declares the scan's data folder, one undoable change; the refusal (also `lastError`), or empty. `located`: the
    // same scan at its new place, so one without the declared template file is refused.
    QString declareDataFolder(const QString& folder, bool located = false);
    // One undoable change of the scan's declaration to `next`'s, refused when its files are not a scan's or, with
    // `holds_template`, when its template file is not among them.
    QString declareScan(edi::Project next, bool holds_template);
    // A scan run or Reset fits replaced result files, which no Undo brings back (edi ADR-0149).
    void commitRun(std::vector<edi::Slot> changes);
    // The results read again from disk (after a run, an undo or a load), with every view of them.
    void reloadScanResults();
    // The indexed results in the lists, Evolution, the fit summary and the outdated state.
    void showScanResults();
    std::optional<QString> unwritten_outcome_;  // how the last run ended when it took no dataset: shown, never recorded
    // After the template changed (a single fit's designation, its Undo): texts, tags and outdated state.
    void publishTemplate(bool recorded = false);
    // The run as a whole, from the indexed rows: `run_outcome` is the run's own end when it failed or was stopped.
    ScanSummary scanSummary(const QString& run_outcome, double seconds) const;
    // The template designation a single fit on a dataset changes, as the fit found it.
    struct TemplateState {
        std::string template_file;
        std::optional<edi::Project> stash;
        std::optional<std::string> run_file;  // the scan's provenance file as it was (which fit came last)
        bool run_file_known = false;          // false: it could not be read, so its Undo leaves it alone
        // The fitted dataset's file, and the scan's results and file-named correlation rows as they were (ADR-0034:
        // the results are shared, so this holds pointers).
        std::string pairs_file;
        std::map<std::string, std::shared_ptr<const edi::ScanFileResult>> results;
        std::vector<edi::FitParameterCorrelation> rows;
        ScanSession::Run run{};
    };
    std::optional<TemplateState> fit_template_before_;
#ifdef Q_OS_WASM
    edi::History history_{edi::History::Limits{20, 50'000'000}};  // a browser tab has less memory (edi ADR-0149)
#else
    edi::History history_;
#endif
    QPointer<ExperimentViewModel> data_join_;
    /// The first free name of the form experiment1, experiment2, …
    std::string freeExperimentName() const;
    void ensureNewExperimentOptions();
    OptionListModel* new_experiment_sample_form_options_ = nullptr;
    OptionListModel* new_experiment_beam_mode_options_ = nullptr;
    OptionListModel* new_experiment_radiation_probe_options_ = nullptr;
    OptionListModel* new_experiment_dimensionality_options_ = nullptr;
    OptionListModel* new_experiment_polarisation_options_ = nullptr;
    OptionListModel* new_experiment_scattering_type_options_ = nullptr;
    OptionListModel* new_structure_kind_options_ = nullptr;
    OptionListModel* new_structure_calc_method_options_ = nullptr;
    edi::ExperimentTypeTokens new_experiment_type_;
    // A new experiment of the chosen type, not in the project, linked to every structure.
    edi::BraggPdExperiment newExperiment() const;
    struct HeldCopy;
    // The first step made after `before`, 0 when there is none.
    edi::History::Id stepAfter(edi::History::Id before) const;
    // What a load was asked for: the files chosen, and where the first came from when it was downloaded.
    struct ChosenFiles {
        QStringList files{};
        CollectionOrigin origin{};
    };
    bool can_undo_ = false;
    bool can_redo_ = false;
    QString undo_label_;
    QString redo_label_;
    void syncUndo();
    void syncUndoBlocked();
    QString undo_blocked_;
    // A change the user just made whose calculation has not come back yet. When that calculation is refused and the
    // one before it was not, the change is undone and the reason shown in the message window; a project that cannot
    // be calculated when it opens keeps the text over its chart (the owner, 2026-12-10).
    struct EditCalculation {
        edi::History::Revision from = 0;  // the project's revision before the action that made the change
        std::uint64_t generation = 0;  // the calculation the change asked for
        bool load = false;             // the change loaded data
        // The folder a copying load made: removed when the refusal takes the load back, the project's otherwise.
        std::shared_ptr<HeldCopy> copy;
        // The loads whose edit this is: each ends with this calculation, loaded unless the refusal takes it back.
        std::vector<int> loads;
        // Who waits to hear how the change ended: nothing when it stands, else why it went back.
        std::vector<std::function<void(const QString& refusal)>> told;
        int missing = 0;    // what the project lacked before it (missing_parts)
        DisplacementTypes types;  // the displacement types before it (displacement_types)
        bool redo = false;  // a Redo: refused, its step goes back to the redo steps
        // The action before it, when its calculation was still due: decided once this one is taken back.
        std::shared_ptr<EditCalculation> earlier;
        QString reason;  // why the calculation refused
        std::shared_ptr<LeftTrial> trial;  // the assistant's trial it took over
    };
    // The edit written waits for its calculation: `next` with what the actions before it still wait for.
    void awaitCalculation(EditCalculation next);
    void awaitWithEarlier();
    // The newest edit stands once no calculation decides it: what a refusal would have needed goes.
    void settleHistory();
    // Whether a change waits for its calculation, or is about to be taken back; `then` runs once none does.
    bool editUndecided() const noexcept { return edit_calculation_ || refused_edit_ || reversing_; }
    void whenEditsDecided(std::function<void()> then);
    void tellDecided();
    // The parameters whose values differ from `tried`, as assistantChangeTakenBack says them.
    QString valuesTakenBack(const std::map<std::string, double>& tried) const;
    std::vector<std::function<void()>> decided_;
    // The scan's result files are not those edi read: they are read again, and what was asked is refused with this.
    QString refuseChangedResults(const QString& refusal);
    std::optional<EditCalculation> edit_calculation_;
    // Ends a change that Undo took back while its calculation was still due.
    void endDueCalculation(const EditCalculation& due);
    // A change whose calculation refused, until its queued reversal runs or the user's Undo takes it back first.
    std::optional<EditCalculation> refused_edit_;
    std::uint64_t refused_serial_ = 0;
    edi::History::Revision action_from_ = 0;
    bool calculation_refused_ = false;  // for more than what the project still lacks
    std::string calculation_refusal_;   // of the last calculation, empty when it ended well
    bool calculated_once_ = false;      // a calculation of the project has ended, well or refused
    // The project before its first edit, held while its first calculation has not ended: an edit is undone only when
    // the project could be calculated without it.
    std::unique_ptr<const edi::Project> uncalculated_;
    bool refusedAsOpened() const;
    void undoRefusedEdit(EditCalculation edit, const QString& reason);
    void queueReversal(int delay);
    void reverseRefusedEdit();
    bool reversing_ = false;  // a refused edit is being taken back, which an assistant's trial admits
    // Ends what waited for a calculation: with no refusal the change and those before it, else the one taken back.
    void settleEdits(const EditCalculation& newest, const QString& refusal);
    bool awaitsLoad(int load) const;
    BlockText* metadata_text_;
    CategoryListModel* categories_ = nullptr;
    CategoryListModel* report_categories_ = nullptr;
    void syncCategories();
    // Every block's category list against its saved text as it is now.
    void refreshCategories();
    // The Structure view's options are the shown structure's: set from it when it is shown, saved to it on a change.
    void showStructureView();
    void keepStructureView();
    bool showing_view_ = false;
    BlockText* report_text_ = nullptr;
    BlockText* project_text_;
    ReportViewModel* report_;
    PatternExport* pattern_export_;
    StructureViewOptions* structure_view_options_;
    int current_structure_ = -1;
    int current_experiment_ = -1;
    int series_revision_ = 0;
    void syncSeries();
    // A scan project (edi ADR-0017 §19, ADR-0026): its results (the session), the dataset shown, and the template.
    // While a dataset is shown the model holds that dataset's projection (its data, the template's parameters with
    // its results row over them) and `scan_template_` holds the template, which is what a save writes and what a
    // scan runs from. An admitted edit of the experiment or the structures goes to the template, seeded from the
    // shown values; an edit of a project-wide setting goes to both; a refused edit to neither.
    bool scan_ = false;
    QString scan_refusal_;
    EvolutionViewModel* evolution_ = nullptr;
    ScanViewModel* scan_views_ = nullptr;
    CorrelationViewModel* correlations_ = nullptr;
    // ADR-0034: each file's results as the run reports them go into the fit record (the model's, and the template's
    // while a dataset is shown), where the Correlations tab, Undo and a save find them; nothing keeps a second copy.
    void adoptScanFileResult(const std::string& file, const std::shared_ptr<const edi::ScanFileResult>& result);
    // The Correlations tab follows the last fit and the shown experiment.
    void syncCorrelations();
    // Each experiment's pattern colour: its place and count (a scan's template: the shown dataset's) and the positions
    // its chart's style table takes.
    void syncPatternColours();
    // Every block's position in the palette, after the blocks or the palette changed.
    void syncColourPositions();
    void syncStructureMarks();
    QString colour_scheme_ = QStringLiteral("main");
    QHash<const QObject*, std::size_t> colour_positions_;  // by the block's view-model
    QList<int> experiment_colour_positions_, structure_colour_positions_;
    std::vector<edi::StructureMark> structure_marks_;
    QList<StructureViewModel*> marked_structures_;  // the blocks structure_marks_ was made for, in its order
    // The scan views' kept settings: read when the project opens, written when changed and at every save.
    void restoreViewSettings();
    void storeViewSettings() const;
    QString stacked_spacing_ = QStringLiteral("wide");
    QString map_direction_ = QStringLiteral("auto");
    QStringList scan_columns_;
    std::string scan_declaration_;  // what the session was listed from (scanDeclaration)
    std::string scan_series_file_;  // and the HDF5 file its rows are in (seriesFile)
    ScanSession* scan_session_ = nullptr;
    int current_dataset_ = -1;
    std::optional<edi::Project> scan_template_;
    // The files the template's measured data and saved reflections were read with (templateFiles).
    std::string template_files_;
    std::function<void(edi::Project&)> template_change_;  // what the edit being applied changes in the template itself
    std::function<void(edi::Project&)> template_step_;    // the step Undo or Redo is putting back there
    bool applying_view_ = false;
    bool locating_missing_ = false;  // Locate repairing a series that went missing: a failed dataset read waits on it
    bool applying_setting_ = false;
    // The newest dataset view asked for, and the last request shown or refused.
    std::uint64_t view_request_ = 0, view_applied_ = 0;
#if EDI_UI_INSTRUMENTATION
    int trace_applied_dataset_ = -1;
    QJsonObject trace_pattern_capture_;
    std::uint64_t trace_pattern_capture_started_ = 0;
    void tracePatternCaptureRequest(int index);
    QJsonObject tracePatternCaptureStart(std::uint64_t request, bool captures_pattern);
#endif
    int view_wanted_ = -1;       // the dataset of the newest request
    int projected_dataset_ = -1;  // the dataset the model holds now (a failed read leaves the one before)
    bool listing_dataset_folder_ = false;
    QList<QUrl> listed_folder_files_;  // the last listDatasetFolder answer
    bool view_reading_ = false;  // a read is in flight
    // A followed file's pattern from the scan's fit (its dataset and the frame), until its dataset is shown.
    std::optional<std::pair<int, edi::FitFrame>> follow_frame_;
    // A running parametric fit's latest iterate (ADR-0116): the shown dataset is drawn with its point's values.
    std::optional<edi::ParametricIterate> live_iterate_;
    // A followed file handed over while a scan runs, its dataset and name, until the chart is drawn with it: once
    // its dataset is applied, the main window's first frame synchronised after that, which draws it; or never, when
    // the read or the application fails, or the read or the drawing takes longer than kRenderWaitMs (edi ADR-0029).
    // The receipt is bound to what was drawn: the followed dataset still in the model, and a shown chart that has
    // presented the pattern generation its application set (or a later one). Any other view request releases it.
    int follow_index_ = -1;
    std::string follow_file_;
    std::uint64_t follow_token_ = 0;
    std::uint64_t follow_before_ = 0;  // the pattern generation when it was handed over
    std::uint64_t follow_generation_ = 0;
    bool follow_issuing_ = false;  // the followed file's own view request is being made
    bool follow_selection_ = false;  // the followed file is presented as the current dataset (followScanSelection)
    std::set<const QObject*> scan_views_shown_;
    std::set<const QObject*> experiment_lists_shown_;
    std::map<const QObject*, std::multiset<int>> experiment_rows_watched_;
    bool experimentRowDemanded(int row) const;
    void wantWatchedRows();
    int render_swaps_ = -1;  // 1 while a followed file waits for its frame, -1 while nothing waits for one
    // Set while a followed file waits for its frame; cleared at the start of the next frame (QQuickWindow::afterAnimating).
    std::atomic<bool> render_armed_{false};
    // Set at the start of the frame that takes a followed file's points; the render thread clears it once that frame is
    // synchronised, and the receipt follows on this thread.
    std::atomic<bool> render_synced_{false};
    // The hand-over that frame takes: the receipt carries it and counts only while it is still the current one.
    std::atomic<std::uint64_t> render_token_{0};
    QTimer render_wait_;
    QMetaObject::Connection render_connection_;
    QMetaObject::Connection render_sync_connection_;
    void handFollowed(int index, const std::string& file, std::uint64_t token);
    void awaitRender();
    bool presentedFollowed() const;
    void followRendered(bool drawn);
    // Reads the newest requested dataset off the GUI thread; its delivery applies it, or reads a newer one.
    void startViewRead();
    // Shows a dataset at once: the one a project opens on (`reread`: its file is read), or the shown one again from
    // its changed row.
    void viewDatasetNow(int index, bool reread);
    // Shows the current dataset again once Undo or Redo put the template back, `steps` made: as its own single fit left
    // it when the template holds that fit unrounded, with the starts typed for it since, else with its results row.
    void viewAfterStep(const std::vector<const edi::History::Step*>& steps);
    // The dataset's single fit the template still holds, else none.
    const StepExtra* heldFitOf(const std::string& file, const std::vector<const edi::History::Step*>& steps) const;
    // The undo steps, without the one with this id: the one going back.
    std::vector<const edi::History::Step*> stepsBut(edi::History::Id going) const;
    QStringList engine_told_;  // what was warned of in the last fit, and the saves and calculations since, listed once each
    bool opened_told_ = false;  // tellCalculationWarnings has listed them
    std::string view_fitted_;  // the dataset viewDatasetNow shows as its own fit left it
    std::uint64_t view_last_start_ = 0;  // and that fit's last_start
    // The identity of the template a run is fitting from (ScanSession::templateIdentity), for its provenance.
    std::string run_identity_;
    // A Continue's earlier provenance (its rows stay), for the run's own at its end.
    std::optional<ScanSession::Run> previous_run_;
    std::optional<ScanSession::Cleared> cleared_for_run_;  // taken away for a run that has written nothing yet
    bool results_tried_ = false;                           // closing, they could not be put back
    // Why the results taken away for a run that did not start are not back yet: until they are, the project is held.
    QString results_missing_;
    void putResultsBack();
    std::optional<QByteArray> run_note_;  // the result files as the run found them, until it changes one
    bool run_took_row_ = false;           // the run has reported a row
    bool run_wrote_ = false;              // the run has changed a result file
    void loadScan();
    // The scan declaration (_sequential_fit and its extraction rules) as one string, and the result columns it names.
    static std::string scanDeclaration(const edi::Project& project);
    // The file an HDF5 series is read from, by its place or link; empty without one.
    static std::string seriesFile(const edi::Project& project);
    static QStringList scanColumns(const edi::Project& project);
    // The first extract rule's heading with its unit, "Temperature (K)", for a chart's axis; empty without a rule.
    QString extractedTitle() const;
    void makeScanSession();
    // A scan of a project not saved yet keeps its results in a working folder, as one copied into the project does.
    void ensureScanFolder();
    // A changed declaration lists, reads and admits the scan again (publish).
    // `copied`: the scan reads copies of the same files now, so how the last run ended still holds.
    void followScanDeclaration(bool copied = false);
    // Re-derives whether the scan modes can run (a single template experiment and a listed scan).
    void syncScanAdmission();
    // The project's experiments are the scan's: one for a scan, those a series of joint fits names, in order.
    bool seriesMatches() const;
    // Shows a dataset: its projection is read off the GUI thread and applied when ready. `refresh`: again, even
    // when it is the shown one (its results row changed).
    bool viewDataset(int index, bool refresh = false);
    void refuseDatasetView(std::uint64_t request, int index, const QString& refusal, bool awaited = false);
    // A dataset's projection, read off the GUI thread: its data, the values it is shown with and, while a scan
    // runs, its calculated pattern; or the refusal.
    struct DatasetView {
        std::optional<edi::PdDataBase> data;
        std::vector<edi::PdDataBase> series;  // a series of joint fits' point: each experiment's file, project order
        edi::Edit::ScanValues values;
        // A Le Bail or Pawley scan's point: each experiment's extracted intensities (edi ADR-0114 §6).
        edi::Edit::ScanIntensities intensities;
        std::optional<edi::FitFrame> frame;
        std::vector<edi::PatternSource> d_frames;  // each experiment's frame on d, when a chart is on d
#if EDI_UI_INSTRUMENTATION
        QJsonObject trace_capture_work;
#endif
        QString error;
        bool waits_download = false;  // its file is not here yet: shown once it has come
    };
    // Applies a projection read for request `request`, unless a newer one was asked for since.
    void applyDatasetView(std::uint64_t request, int index, DatasetView view);
    void showCarriedReflections(int index);
    // Names the files of the scan's dataset `index`, just shown, that hold only zero counts: a scan skips them.
    void tellZeroCounts(int index);
    // The values dataset `index` is shown with: its results row's, and a series point's per-experiment row's over them.
    edi::Edit::ScanValues pointValues(int index) const;
    // The extracted intensities dataset `index` is shown with, read from `from` (the template) and its results row
    // `row` (empty: not fitted); none for a scan whose structures are all Rietveld (edi ADR-0114 §6).
    static edi::Edit::ScanIntensities pointIntensities(const edi::Project& from, const std::vector<std::string>& row);
    // What every row of a series' list shows alike, when it last announced them all (syncDatasets).
    QString dataset_rows_signature_;
    // Reads dataset `index` into `view`: its file, or a series point's file of each experiment (beam modes in
    // project order). Throws as edi::read_scan_dataset does.
    // `serving` is the project's series file and its registration (seriesServing), which the read keeps to.
    // `recorded` is the outside series file and its recorded SHA-256 (edi::recorded_series_link), checked first.
    static void readDataset(DatasetView& view, const edi::ScanDatasets& datasets, int index,
                            const std::vector<edi::BeamModeEnum>& modes,
                            const edi::InstrumentPreset& known,
                            const std::pair<std::string, std::uint64_t>& serving,
                            const std::pair<std::string, std::string>& recorded);
    std::pair<std::string, std::uint64_t> seriesServing() const;
    std::vector<edi::BeamModeEnum> beamModes() const;
    edi::InstrumentPreset templateCalibration() const;
    void syncDatasets();
    // One dataset's row in the lists (its outcome, extracted values, template tag).
    void syncDataset(int index);
    ExperimentListModel::Dataset datasetRow(int index) const;
    // How many of the scan's `count` datasets the last fit fitted, each read as its Datasets row reads it.
    int scanFittedCount(int count) const;
    // A scan's fitted datasets, one flag per file, and their count: counted in full when the groups are listed, then
    // kept one result at a time, so a fit of thousands of files never walks every file per result.
    std::vector<char> scan_fitted_;
    int scan_fitted_total_ = 0;
    void recountScanFitted();
    ExperimentGroupListModel::Group scanGroup();
    // The template, or the model when no dataset view holds one apart.
    // The results' outdated state, from their provenance against the template.
    void syncOutOfDate();
    void markTemplateChanged();
    mutable std::optional<SavedFiles> saved_files_;
    // A structure's file as a save of the calculated project writes it, by name, with the geometry it was made from:
    // a view's texts take it (makeTextsLater).
    std::map<std::string, std::pair<const void*, std::string>> structure_texts_;
    // A structure's text being made in the background (makeStructureTextLater), by file, with the geometry it is for.
    std::map<std::string, const void*> structure_text_pending_;
    int structure_texts_made_off_gui_ = 0;  // how many such texts were made away from the GUI thread (the tests read it)
    void makeStructureTextLater(const std::string& file, const std::string& structure, const void* source);
    mutable std::optional<SavedFiles> discovered_files_;  // a save of a copy: nothing calculated (discoveredFile)
    // ADR-0020: the calculation runs on the worker; every edit goes through the preview, which publishes a
    // result only if no newer request exists. Deliveries arrive here by a queued call, so every model write
    // and every signal of a publication happens on this object's (the GUI) thread. The preview goes first
    // when the project closes, then the worker, which waits for a calculation in flight.
    std::unique_ptr<edi::work::Worker> worker_;
    std::unique_ptr<edi::LivePreview> preview_;
    // Load data in two phases (edi ADR-0089 point 7): the route's checks, then one background job reads every file it
    // needs (a copied scan's files copied first), then the route's own code runs again here with those reads.
    struct DataReadOrder {
        DataReadOrder(std::string reader_path, std::string source_path, edi::DataKind read_kind)
            : reader(std::move(reader_path)), source(std::move(source_path)), kind(read_kind) {
            // Every such read ends in the load's popup, which asks for what a NeXus axis conversion lacks.
            kind.defer_axis = true;
        }
        std::string reader;  // the file read, the key the second phase asks for
        std::string source;  // the user's file, for its name
        std::string from{};  // the file read when `reader` is its copy in the project
        edi::DataKind kind;
        // The experiment the file lands on, as the load started (a copy), and whether it takes the file's name: the
        // job previews the load on it for the popup's question (edi ADR-0126), off the GUI thread.
        std::shared_ptr<const edi::BraggPdExperiment> base;
        bool take_file_name = false;
        edi::DatasetBanks banks{};  // the banks whose calibration a file of several banks keeps
    };
    // One pattern of a load: its file and its place among the file's patterns. Everything the popup carries from a preview to
    // the experiment goes by it: an experiment's name can end as a bank's does, and two files can have a bank of one number.
    struct PatternKey {
        std::string file;  // the reader key
        std::size_t at = 0;
        auto operator<=>(const PatternKey&) const = default;
    };
    // One experiment a read makes, as the popup asks about it (edi ADR-0126): the regions the detector proposes
    // and the essential values it lacks. Made in the read's job.
    struct ReadPreview {
        PatternKey pattern;
        std::shared_ptr<const edi::BraggPdExperiment> experiment;
        std::vector<std::pair<double, double>> regions;
        std::vector<edi::EssentialValue> missing;
        bool copy_only = false;  // a GSAS file's pattern, which a project never links
        // A time-of-flight GSAS pattern is one detector's, so its DIFC has a field of its own in a load of several patterns:
        bool own_detector = false;
        QString bank{};       // its bank, in a file of several
        QString bank_file{};  // its file, in a load of several
        std::size_t unmeasured = 0;  // its runs of points that were not measured, which are not among `regions`
        // The answers last checked for this pattern and what was refused, by field: checked again only for other answers.
        struct Checked {
            quint64 revision = 0;
            std::vector<std::pair<std::string, double>> answers;
            QMap<QString, QString> refused;
        };
        std::optional<Checked> checked{};
    };
    static void previewRegions(ReadPreview& preview);  // what the detector proposes for it
    // What a load says once, however many files it has, after all of them are in: of GSAS files (edi ADR-0136), and of any
    // file whose uncertainties were not all taken as given (edi ADR-0126).
    struct GsasNotes {
        bool bin_counts = false;        // some file was converted as PlainDataLoad::bin_counts
        QString experiment;             // whose detector the files below did not use
        QStringList calibration, settings;  // PlainDataLoad::calibration_left_out, settings_left_out
        QStringList start_angle;        // PlainDataLoad::start_angle
        std::vector<bool> continued;    // PlainDataLoad::continued, of a load in the place of a dataset
        std::vector<edi::PlainDataLoad::Calibration> conversions;  // PlainDataLoad::calibration, of such a load
        QString conversions_from;                                  // and the name of its file
        void over(const edi::PlainDataLoad& load) {
            continued = load.continued;
            conversions = load.calibration;
            conversions_from = QString::fromStdString(load.file_name);
        }
        QList<std::pair<QString, QStringList>> uncertainties;  // each PlainDataLoad::uncertainties, with its files
        void add(const edi::PlainDataLoad& load, const QString& file) {
            bin_counts = bin_counts || load.bin_counts;
            if (load.calibration_left_out) calibration.append(file);
            if (load.settings_left_out) settings.append(file);
            if (load.start_angle) start_angle.append(file);
            if (load.uncertainties.empty()) return;
            const QString note = QString::fromStdString(load.uncertainties);
            const auto same = std::find_if(uncertainties.begin(), uncertainties.end(), [&note](const auto& one) { return one.first == note; });
            if (same != uncertainties.end()) same->second.append(file);
            else uncertainties.append({note, {file}});
        }
    };
    // What a route's first phase makes of its reads (edi ADR-0126): the project as the load leaves it, before the
    // options, on a copy; `produced` the experiments the load made or reloaded, `files` parallel to it. The options
    // are applied to `next` off the GUI thread, then `publish` takes the prepared experiments into the live project
    // as one edit; `revision` is the live project's revision the plan was built from, which the publish re-checks.
    struct LoadPlan {
        std::shared_ptr<edi::Project> next;
        std::vector<std::size_t> produced;
        std::vector<std::string> files;
        quint64 revision = 0;
        std::string path;  // the project's save location the plan was built against
        GsasNotes gsas;
        bool linked = false;  // the user chose to link the files: the next save keeps them so (publishPlan)
        bool first_data = false;      // `produced` had no data before: see orderLoadedBanks
        std::vector<Reread> rereads;  // by `produced`: how its file is read again; empty, not known
        // By `produced`, found off the GUI thread before publishPlan; null for a plan completed in its own call.
        std::shared_ptr<std::vector<std::optional<edi::DataPlace>>> places;
        std::function<bool(const LoadPlan&, const LoadNotes&)> publish;
    };
    struct PreparedScan {  // a copied scan's folder, made by the first phase and filled by the job
        QString directory;
        QString fresh_root;  // a working folder made for a project not yet saved
        QString folder;      // relative to `directory`
        QStringList names{};  // the copies' names in the order the files were chosen, once the job has made them
        bool bin_counts = false;  // some copy was converted from a time-of-flight GSAS file, not only the first
    };
    struct ReadOutcome {
        std::optional<edi::DataFileRead> read;
        QString error;
        std::vector<ReadPreview> previews;  // the load as the job previewed it on the read's base; none when it failed
        QString preview_error;              // why it could not be previewed
        // An HDF5 file's layout, read by the job just before its first point, so the second phase takes the series'
        // shape and member from the read it publishes instead of opening the file again on this thread.
        std::optional<edi::nexus::Layout> layout;
        // A downloaded series to link (DataLoadOrder::link): the link's record and the file's place in the data cache,
        // or why it was not linked.
        std::shared_ptr<const edi::BraggPdExperiment> linked;
        std::string linked_file;
        QString link_error;
    };
    struct DataLoadOrder {
        QPointer<ExperimentViewModel> target;  // null for a new experiment
        QStringList files;
        CollectionOrigin origin;  // of the first file, when they were downloaded
        std::vector<DataReadOrder> reads;
        std::optional<PreparedScan> scan;
        std::function<bool()> second;
        // Copy or link, when it was chosen already: the popup does not ask it again.
        std::optional<bool> stored_copy;
        bool links = false;  // the route links the files itself
        // The files are a new scan's: each is checked before the popup asks anything.
        bool new_scan = false;
        // A downloaded series linked to where it came from: the job hashes the file and keeps it in the data cache.
        std::optional<CollectionOrigin> link;
    };
    // The copied scan or series folder a load made (edi ADR-0126): owned by the pending load from the moment no job
    // writes it until a publication takes it, and removed with its owner on every other exit, a project closing in a
    // notification included.
    struct ScanCopy {
        std::optional<PreparedScan> scan;
        bool owned = false;
        ScanCopy() = default;
        ScanCopy(const ScanCopy&) = delete;
        ScanCopy& operator=(const ScanCopy&) = delete;
        ScanCopy(ScanCopy&& other) noexcept : scan(std::move(other.scan)), owned(std::exchange(other.owned, false)) {}
        ScanCopy& operator=(ScanCopy&& other) noexcept {
            if (this != &other) {
                release();
                scan = std::move(other.scan);
                owned = std::exchange(other.owned, false);
            }
            return *this;
        }
        ~ScanCopy() { release(); }
        void own() noexcept { owned = scan.has_value(); }  // the job that wrote it is done
        void transfer() noexcept { owned = false; }        // the publication holds it now
        void release() noexcept {
            if (owned) removeScanCopy(scan);
            owned = false;
        }
    };
    struct HeldCopy {
        ScanCopy copy;
        explicit HeldCopy(ScanCopy&& value) noexcept : copy(std::move(value)) {}
        HeldCopy(const HeldCopy&) = delete;
        HeldCopy& operator=(const HeldCopy&) = delete;
        ~HeldCopy() { copy.transfer(); }  // a calculation that did not refuse leaves it to the project
    };
    // The popup's answer as given, before it is matched with the patterns read.
    struct LoadAnswer {
        QList<DataLoadAnswer> essentials;
        bool excluded_regions = true;
        bool background = true;
        bool scale = true;
        bool copy = true;
    };
    struct PendingLoad {
        int id = 0;
        QString text;
        QString preparing_text;
        ScanCopy copy;
        WebUploads uploads;  // the browser's copies of the files, while this load may read them
        std::function<bool()> second;
        std::shared_ptr<std::atomic<bool>> cancelled;
        QMetaObject::Connection watch;  // the target experiment's removal
        // Between the reads and the publication (edi ADR-0126): the reads kept for the route's first phase, the
        // load as the job previewed it, the plan once the first phase made it (the series route makes its plan in
        // its worker), and whether the popup is asking or the options job is preparing.
        bool asking = false;
        bool preparing = false;
        // A job still writes a copied folder: dropped now, the job removes it and only then settles the load.
        bool job_copies = false;
        std::map<std::string, ReadOutcome> outcomes;
        std::vector<ReadPreview> previews;
        std::optional<LoadPlan> plan;
        ChosenFiles chosen;
        // Where the one file came from when it may be linked (ADR-0130): a collection entry or a web address, and the
        // size of the bytes received.
        CollectionOrigin origin;
        qint64 origin_bytes = -1;
        std::optional<bool> stored_copy;     // DataLoadOrder::stored_copy, or stored_copy_
        bool links = false;                  // DataLoadOrder::links
        // Create experiment's (NewExperiment): the route that starts it again, and its files as they were read.
        bool for_new = false;
        std::function<bool()> again;
        std::shared_ptr<std::vector<edi::DataPlace>> read_files;
        bool matching = false;  // it waits for the match of the instrument file's banks
    };
    // The popup's choices, parsed, for the options job.
    // The fields of Create experiment's dialog the user typed, changed or, with no value, cleared.
    using OwnFields = std::vector<std::pair<std::string, std::optional<double>>>;
    struct LoadChoices {
        struct Pattern {
            std::vector<std::pair<std::string, double>> essentials;
            std::vector<std::pair<double, double>> regions;
        };
        std::map<PatternKey, Pattern> patterns;
        bool excluded_regions = true;
        bool background = true;
        bool scale = true;
        // ADR-0130: false links the file to where it came from instead of copying it.
        bool copy = true;
        // Create experiment's: its instrument file's bank by pattern, and the user's own fields with the patterns they are for.
        std::shared_ptr<const edi::InstrumentFile> instrument;
        std::map<PatternKey, std::string> banks;
        OwnFields own;
        std::set<PatternKey> own_for;
        // The preview's pattern: a file chosen twice was previewed once.
        PatternKey previewed(PatternKey pattern) const;
    };
    // The popup's field that holds `item` of this preview: the item, or a bank's own field.
    static QString essentialKey(const ReadPreview& preview, const std::string& item);
    // The answers to what this preview lacks, as item and value.
    static std::vector<std::pair<std::string, double>> answersFor(const ReadPreview& preview, const QHash<QString, double>& answers);
    // The pattern each of the plan's `produced` experiments was made from.
    static std::vector<PatternKey> plannedPatterns(const LoadPlan& plan);
    // The options the experiment made from `pattern` takes: the popup's choices while there are any, else the defaults.
    static edi::DataLoadOptions optionsFor(const std::optional<LoadChoices>& choices, PatternKey pattern,
                                           const edi::ExperimentBase& loaded);
    // The banks a series' files go to by detector angle; none unless every experiment is one, of two or more.
    std::vector<edi::SeriesBank> seriesBanks() const;
    // What the worker of a series of joint fits makes, for the window thread to publish.
    struct SeriesJob {
        std::shared_ptr<edi::Project> next;
        QString error, freshRoot, target, left_out;
        // The series' experiments as the load's options path asks about them (edi ADR-0126).
        std::vector<std::size_t> produced;
        std::vector<std::string> firsts;
        std::vector<Reread> rereads;  // by `produced`
        std::vector<ReadPreview> previews;
        GsasNotes gsas;
    };
    // Copies the series' files into the project's folder, or a working one, and names the copies in what follows; false
    // when refused or cancelled, with the reason in the job.
    static bool copySeriesFiles(SeriesJob& job, const std::shared_ptr<const edi::Project>& base,
                                const std::vector<edi::SeriesBank>& banks,
                                const std::shared_ptr<std::atomic<bool>>& cancelled,
                                std::vector<edi::SeriesGroup>& groups, std::vector<std::string>& names,
                                std::map<std::string, std::string>& chosen, QString& directory, QString& from,
                                QString& declared);
    // Groups the series' files, copies them if asked, declares the series and reads each experiment's first pattern.
    static void prepareSeriesJob(SeriesJob& job, const std::shared_ptr<const edi::Project>& base, const QString& folder,
                                 std::vector<std::string>& names, const std::vector<edi::SeriesBank>& banks, bool copy,
                                 const std::shared_ptr<std::atomic<bool>>& cancelled);
    // Removes the folder the series' files were copied into, if any.
    static void discardSeriesCopy(const SeriesJob& job);
    // Why a linked series cannot take `folder`: it holds other files of the series than `paths`.
    static QString otherSeriesFiles(const edi::Project& series, const QString& folder, const QStringList& paths);
    // The worker's answer on the window thread: the series goes on as a load's plan, or is refused and its copies removed.
    static void finishSeriesLoad(const QPointer<ProjectViewModel>& self, SeriesJob job,
                                 const std::shared_ptr<const edi::Project>& base, quint64 revision, int id, bool copy,
                                 bool on_banks);
    // Drops load `id`, which reads `files`, when the experiment they are read for goes.
    QMetaObject::Connection watchLoadTarget(ExperimentViewModel* model, int id, const QStringList& files);
    // What the load's popup shows of a read, and what it asks. Runs on the worker, as the three below.
    static void previewRead(ReadOutcome& outcome, const DataReadOrder& wanted,
                            const std::shared_ptr<std::atomic<bool>>& cancelled);
    static void linkRead(ReadOutcome& outcome, const DataReadOrder& wanted, const std::optional<CollectionOrigin>& link,
                         const std::shared_ptr<std::atomic<bool>>& cancelled);
    static void copyNewScan(std::optional<PreparedScan>& scan, const QStringList& copies, const QString& into,
                            const std::vector<DataReadOrder>& reads,
                            const std::shared_ptr<std::atomic<bool>>& cancelled, QString& copy_error);
    static void checkNewScan(const std::optional<PreparedScan>& scan, const QStringList& linked, const QString& into,
                             const std::shared_ptr<std::atomic<bool>>& cancelled, QString& copy_error);
    bool startDataLoad(DataLoadOrder order);

    // Create experiment's dialog while it is open (edi ADR-0149); everything it collects goes with it. The load routes run on `base`, a copy of the project
    // with the new experiment last, while loading_new_ is set: choosing stops after their first phase, Create runs them again.
    struct NewExperiment {
        // What the menus and the routes are given to load into; `shown` is the project it belongs to.
        ExperimentViewModel* model = nullptr;
        std::shared_ptr<edi::Project> shown;
        std::shared_ptr<edi::Project> base;
        std::shared_ptr<const edi::InstrumentFile> instrument;
        QString instrument_path;
        std::vector<std::optional<std::string>> banks;  // the file's bank for each pattern, or for the one experiment
        std::vector<std::pair<QString, std::optional<double>>> matched;  // the patterns they were chosen for
        struct Data {
            std::function<bool()> load;
            ChosenFiles chosen;
            WebUploads uploads;
            std::vector<ReadPreview> previews;
            LoadAnswer answer;
            QSet<QString> asked;    // the fields its question had
            bool linkable = false;  // it asked to copy or to link
            std::shared_ptr<std::vector<edi::DataPlace>> files;
            QStringList left_out;  // what Messages says of its folder once the experiment is made
        };
        std::optional<Data> data;
        std::pair<QStringList, QStringList> listed;  // a folder's files and what is said of those left out
        QList<DataLoadAnswer> values;  // the fields, as Create was pressed
        OwnFields own;
        QStringList notes;  // of the instrument file's banks, said once the experiment is made
        // A file refused as it was chosen takes the place of the one before, until another is chosen.
        std::optional<QString> refused_instrument;
        std::optional<ChosenFiles> refused_data;
        QString instrument_refusal, data_refusal, refusal;
        bool creating = false;
        std::shared_ptr<bool> waits;  // Create was pressed over a change still being calculated
        int load = 0;  // the load Create started
        std::function<bool()> again;  // the route now starting, which would start it again, and its files
        ChosenFiles again_files;
        ScanCopy copy;             // a folder a route copied before its plan was read (planNewLoad)
        QString settling_refusal;  // why the calculation refused the loads now settled
    };
    std::unique_ptr<NewExperiment> new_;
    int loading_new_ = 0;           // above 0 while a route works for the new experiment
    struct NewLoad {
        explicit NewLoad(ProjectViewModel& owner, bool own = true) : owner(own ? &owner : nullptr) {
            if (own) ++owner.loading_new_;
        }
        ~NewLoad() {
            if (owner) --owner->loading_new_;
        }
        NewLoad(const NewLoad&) = delete;
        NewLoad& operator=(const NewLoad&) = delete;
        QPointer<ProjectViewModel> owner;
    };
    bool isNewTarget(const ExperimentViewModel* experiment) const { return new_ && experiment != nullptr && experiment == new_->model; }
    bool collecting() const { return loading_new_ > 0 && new_ && !new_->creating; }
    // The project the route now running loads into, and the place in it of the experiment it was given; -1 when it has gone.
    const edi::Project& loadProject() const { return loading_new_ > 0 && new_ ? *new_->base : *project_; }
    int loadIndex(const ExperimentViewModel* experiment) const;
    ExperimentViewModel* loadTarget(int index) const;
    // Called by each public route: only the outermost is what starts the load again.
    void noteRoute(std::function<bool()> again, const QList<QUrl>& files = {}, const CollectionOrigin& origin = {});
    void makeNewTarget();
    void renewBase();
    // The step a load publishes: Create experiment's carries its marks (edi ADR-0149 point 17).
    std::shared_ptr<StepExtra> loadExtra() const;
    edi::Footprint loadFootprint() const;
    // The one way the user's fields reach an experiment Create makes: they replace what its files gave, an emptied field
    // too. Returns what is to be written, with `answers` for what the experiment does not know itself.
    static std::vector<std::pair<std::string, double>> newAnswers(edi::BraggPdExperiment& experiment, const OwnFields& own,
                                                                  std::vector<std::pair<std::string, double>> answers);
    OwnFields ownFields(const QList<DataLoadAnswer>& typed) const;
    // Whether `files` are still those `chosen` names; without `chosen`, notes them.
    static QString checkChosenFiles(const QStringList& files, const std::shared_ptr<std::vector<edi::DataPlace>>& read,
                                    const std::shared_ptr<std::vector<edi::DataPlace>>& chosen);
    bool planNewLoad(LoadPlan plan);
    // The load was read: its banks are matched and its question asked, or, at Create, compared with what was answered.
    void newLoadRead(PendingLoad pending, std::map<std::string, ReadOutcome> outcomes);
    void askNewLoad(PendingLoad pending, std::map<std::string, ReadOutcome> outcomes);
    void keepNewLoad(PendingLoad pending, const DataLoadQuestion& question, const LoadAnswer& answer);
    void refuseNewLoad(PendingLoad pending, const QString& refusal);
    // What the dialog was last told of it: each property's signal follows a change of its own value.
    struct NewShown {
        ExperimentViewModel* target = nullptr;
        QString instrument_file, instrument_refusal, data_file, data_refusal, refusal;
        int data_count = 0;
        bool holds_files = false;
        bool ready = true;
        bool waiting = false;
    };
    NewShown shown_new_;
    void announceNew();
    // A path, a web address, or the folder of several files.
    static QString shownFile(const ChosenFiles& chosen);
    void refuseNewData(const QString& refusal);
    void refuseNewInstrument(const QString& path, const QString& refusal);
    void refuseNew(const QString& refusal);  // Create was refused: the dialog stays open and says why
    void settleNewLoad(int load, bool loaded);
    void closeNew(bool created);
    static std::vector<std::pair<QString, std::optional<double>>> patternBanks(const std::vector<ReadPreview>& previews);
    // What each pattern lacks, with the bank it takes of the instrument file.
    void applyNewInstrument(std::vector<ReadPreview>& previews) const;
    // The chosen bank and the user's fields, on an experiment the load made: what is still to be written of them and of
    // `answers`. Runs on the worker.
    static std::vector<std::pair<std::string, double>> takeNewFields(edi::BraggPdExperiment& experiment, const LoadChoices& choices,
                                                                     PatternKey pattern, std::vector<std::pair<std::string, double>> answers);
    InstrumentLoadPlan matchInstrument(const QString& path, const QList<int>& blocks);
    const std::vector<ReadPreview>* newPatterns() const;  // of the load that waits, or else of the data chosen
    edi::BraggPdExperiment newWithFiles() const;          // the new experiment with its files' own values
    bool chooseNewInstrument(const QString& path, const std::shared_ptr<const edi::InstrumentFile>& file,
                             const QList<int>& blocks, const QStringList& banks);
    static LoadChoices choicesFrom(const PendingLoad& pending, const LoadAnswer& answer);
    void finishDataLoad(int id, std::map<std::string, ReadOutcome> outcomes, const QString& copy_error);
    // After the reads (edi ADR-0126): the popup when the previews ask for it, else straight on.
    void askOrProceed(PendingLoad pending, std::map<std::string, ReadOutcome> outcomes);
    // The route's first phase on the reads (which stages its plan), then the options job on the plan.
    void proceedDataLoad(PendingLoad pending, std::map<std::string, ReadOutcome> outcomes,
                         std::optional<LoadChoices> choices);
    // Publishes a load's plan, every route's, so that the next save keeps what the user chose to link.
    static void orderLoadedBanks(LoadPlan& plan);
    bool publishPlan(LoadPlan plan, const LoadNotes& notes);
    void keepLinkedOnSave(edi::History::Id load);
    void followLinkedLoad(edi::History::Id step, bool stands);
    // The options applied to the plan's detached project in a background job, then publishLoadPlan.
    void prepareLoadPlan(PendingLoad pending, LoadPlan plan, std::optional<LoadChoices> choices);
    // The one live edit, on the GUI thread, once the plan is prepared: refused when the project moved meanwhile.
    void publishLoadPlan(int id, const LoadNotes& notes, const QString& error);
    // A route's first phase hands its plan here: staged for the job when the route started in the background, else
    // (the assistant's admitted input, a non-local file) prepared and published in this call.
    bool stageLoadPlan(LoadPlan plan);
    bool completePlanNow(const LoadPlan& plan);
    // The copied scan folder a dropped or refused load leaves behind.
    static void removeScanCopy(const std::optional<PreparedScan>& scan) noexcept;
    // The popup's question for the load as previewed (edi ADR-0126); empty when nothing is asked and the Settings
    // switch is off.
    DataLoadQuestion dataLoadQuestionFor(const PendingLoad& pending) const;
    std::optional<LoadPlan> staged_plan_;
    void noteLoaded(const LoadNotes& notes, const GsasNotes& gsas);
    void noteConversions(const LoadNotes& notes, const GsasNotes& gsas);
    void noteLoaded(const QString& name, const edi::DataLoadOutcome& outcome);
    DataLoadQuestion data_load_question_;
    DraftChecks draft_checks_;
    bool ask_data_load_options_ = true;
    // Drops the running load and settles it as not loaded.
    void dropDataLoad(const QString& refusal = {});  // with the reason, unless the user dropped it
    static QString projectChangedWhileRead();
    static QString changedWhileRead(const QString& file, const std::string& experiment);
    // The file's rows as the route's second phase takes them from the job, or read now for a synchronous caller.
    edi::PlainDataLoad readDataFile(const edi::BraggPdExperiment& experiment, const std::string& reader,
                                    const std::string& source, bool take_file_name, const edi::DatasetBanks& banks = {});
    // Puts what was read for experiment `index` into the plan's copy of the project; `replace_project` is set when more
    // than that experiment changes, and `loaded_name` when the data goes under another name.
    static void placeLoadedData(LoadPlan& plan, int index, edi::PlainDataLoad& load, const edi::Project& project,
                                const edi::BraggPdExperiment& experiment, bool& replace_project, QString& loaded_name);
    // The labels of the essential values the loaded experiments lack, and the first one's item; both empty without one.
    static QString missingEssentials(const LoadPlan& plan, QString& item);
    // The whole project replaced by the plan's, for a load that changes more than one experiment; the refusal, if any.
    QString applyWholeLoad(const LoadPlan& done, const std::shared_ptr<WidgetFileInput>& input);
    bool loadDataNow(int index, const QUrl& file);
    // Keep where the one file of the load starting now came from, so its storage choice may link it (ADR-0130).
    void rememberLoadOrigin(const CollectionOrigin& origin, const QUrl& file);
    QHash<QUrl, CollectionOrigin> downloaded_;  // noteDownloaded
    bool loadDataIntoNewExperimentNow(const QUrl& file, const QString& sampleForm, const QString& beamMode,
                                      const QString& radiationProbe);
    // Whether a scan of a whole folder's files is refused, because they are not one kind of file.
    bool refusedMixedFolder(const QList<QUrl>& files);
    // A copied scan's new folder in the project; none when two files share a name or it cannot be made.
    static std::optional<PreparedScan> makeScanFolder(const edi::Project& project, const QList<QUrl>& files);
    // `joining`: the files are added to `experiment` as datasets of it (ADR-0134), decided when the request arrived;
    // `firstPattern` takes a series file's first pattern as one dataset instead of the series; `stored` is the
    // user's answer to copy or link, if given already.
    bool startDatasets(ExperimentViewModel* experiment, const QList<QUrl>& files, bool asScan, bool copy,
                       const QList<CollectionOrigin>& origins, bool joining, bool firstPattern,
                       std::optional<bool> stored);
    bool loadDatasetsNow(ExperimentViewModel* experiment, const QList<QUrl>& files, bool asScan, bool copy,
                         const QList<CollectionOrigin>& origins, bool joining, bool firstPattern = false);
    struct DatasetsLoad;  // what loadDatasetsNow shares with its routes
    bool linkSeriesFileAsScan(const DatasetsLoad& run, const edi::nexus::Layout& series);
    bool replaceScanByOneFile(const DatasetsLoad& run);
    bool loadFilesAsExperiments(const DatasetsLoad& run);
    bool linkEntryAsScan(const DatasetsLoad& run);
    bool linkFolderAsScan(const DatasetsLoad& run);
    bool copyFilesAsScan(const DatasetsLoad& run);
    bool stageReplacement(edi::Project next, std::vector<std::size_t> produced, std::vector<std::string> sources,
                          std::function<void()> after, std::function<void()> on_refused,
                          const std::function<bool(const QString&)>& refuse, const GsasNotes& gsas, bool copy,
                          const edi::BraggPdExperiment& source, std::vector<Reread> rereads = {});
    // The layout of the series `path` holds, from the read being published or, outside one, the file; none when it
    // holds one pattern or cannot be read.
    std::optional<edi::nexus::Layout> seriesLayout(const std::string& path) const;
    void noteFirstPattern(const QString& file, std::size_t patterns, const QString& experiment);
    std::optional<PendingLoad> pending_load_;
    // The origin of the single file the load starting in this call reads (loadDataInto, loadDataIntoNewExperiment).
    CollectionOrigin load_origin_;
    qint64 load_origin_bytes_ = -1;
    std::optional<bool> stored_copy_;  // the same, for loadFirstPattern and loadDataStored
    std::optional<QStringList> held_refusals_;  // set between holdRefusals and releaseRefusals
    int stored_load_ = 0;              // the load whose refusal comes as storedLoadRefused
    int second_load_ = 0;              // the load whose second phase runs, or ran last (second_phase_)
    // A load attempt while it is staged and published, by its load id (edi ADR-0126, the copy's states): its copied
    // folder, and whether an edit of its own publication applied. The edit that applies the publication hands the
    // folder to the project; only this attempt's own refusals remove it, before they are announced, so another load
    // refused meanwhile (one a notification of this publication started) never touches it.
    struct SettlingLoad {
        ScanCopy copy;
        bool applied = false;
    };
    std::map<int, SettlingLoad> settling_loads_;
    int publishing_load_ = 0;  // the attempt whose publication is running, 0 for none
    int staging_load_ = 0;     // the attempt whose second phase enters the route next; the route takes it once
    // An edit of `load`'s publication applied: its folder is the project's from here, whatever is announced next.
    // Until its first calculation, the folder rides with that calculation: a refusal undoes the load and removes it.
    void settleApplied(int load) {
        SettlingLoad& settling = settling_loads_[load];
        settling.applied = true;
        const bool undecided = edit_calculation_ && edit_calculation_->load && !edit_calculation_->copy;
        if (settling.copy.owned && undecided) {
            const auto held = std::make_shared<HeldCopy>(std::move(settling.copy));
            edit_calculation_->copy = held;
        }
        settling.copy.transfer();
        // Its first calculation decides whether it stays, so the load ends with that calculation.
        if (edit_calculation_ && edit_calculation_->load && std::ranges::find(edit_calculation_->loads, load) == edit_calculation_->loads.end())
            edit_calculation_->loads.push_back(load);
    }
    void releaseLoadCopy(int load) {
        if (const auto found = settling_loads_.find(load); found != settling_loads_.end()) found->second.copy.release();
    }
    int load_serial_ = 0;
    int started_load_ = 0;  // the load the latest route call started, 0 when it started none
    // The status bar shows a load once it has worked a second, the time its popup asks not counted, and names its
    // preparation only once that has taken a second too.
    void showLoadWork();
    void endLoadWork();
    QTimer load_timer_;
    QString load_text_;
    struct SaveCopy {
        QElapsedTimer started, shown;
        QMetaObject::Connection closed;
        bool stopped = false;
    };
    std::optional<SaveCopy> save_copy_;  // while a save copies a scan's files
    // The SHA-256 of each large file the current save read, with the file's state just before (linkedInputsKey).
    mutable QHash<QString, std::pair<QJsonObject, QString>> large_hashes_;
    /// The SHA-256 of `file`; one of megabytes is read once in a save while its state stays. `was`: the place it was
    /// moved from with its folder, when it was.
    QString savedFileHash(const QString& file, const QString& was = {}) const;
    std::map<std::string, ReadOutcome> preread_;
    bool second_phase_ = false;
    std::optional<PreparedScan> prepared_scan_;
    bool pending_structural_ = false;
    // A free-flag edit is publishing: it changes no file's categories, so the sidebar's groups need no new save.
    bool free_flag_edit_ = false;
    bool free_flag_calculation_ = false;  // that edit's calculation spells the fields off the GUI thread too
    bool editing_ = false;
    bool edit_publication_failed_ = false;
    StepRecorder* recording_ = nullptr;  // the step the next write belongs to
    void finishRecordedEdit() noexcept;
    // The Undo step a slider drag is making, trimmed to what the drag changed when it is let go (edi ADR-0070).
    std::unique_ptr<StepRecorder> drag_undo_;
    void closeDragUndo() noexcept;
    // `measured_alone`: from the measured pattern, also where a calculated one is there to subtract.
    EditOutcome estimateBackgroundFor(const edi::ExperimentBase* expected,EditOutcome* receipt,bool announce=false,bool measured_alone=false);
    // A project set-up's estimate, the same whether its steps are shown (calculated as they go) or not (ADR-0126).
    EditOutcome estimateSetupBackground(const edi::ExperimentBase* expected,EditOutcome* receipt) { return estimateBackgroundFor(expected,receipt,false,true); }
    EditOutcome* estimate_receipt_ = nullptr;
    // Every edit goes through here, and one that changes the project is a step of its own, or part of the open one.
    EditOutcome applyEdit(const edi::Edit& change, bool structural, bool restoring = false);
    // Estimates again the backgrounds due after an edit; `applied_result` of that edit takes over what changed.
    static QString fittedBackgroundReplaced(const QString& name, const QString& note = {});
    // `fitted`: the fitted backgrounds before the edit (edi::fitted_backgrounds).
    void refreshBackgroundEstimates(edi::Edit::AppliedResult* applied_result,
                                    const std::map<std::string, std::vector<double>>& fitted);
    // What an edit settles as soon as it is applied; `load` is the load whose publication it is, or 0.
    void settleAppliedEdit(int load);
    // Brings a scan's template after an edit made while one of its datasets is shown.
    void templateFollowsEdit(bool structural);
    // The edit itself, with what follows it, and no step.
    EditOutcome writeEdit(const edi::Edit& change, bool structural, bool restoring);
    QString editReadinessRefusal(bool restoring, bool trial = false) const;
    bool calculating_ = false;
    bool adjusting_ = false;
    edi::History::Id linked_load_ = 0;  // the load include_data_on_save_ comes from; 0 for the user's own choice
    std::optional<QString> include_data_on_save_;  // chosen before the project has a folder to key it by
    bool adjusted_ = false;  // a drag step left the full publish for the release
    edi::PreviewResult adjust_result_;  // the newest drag step's calculation, published in full on release
    bool template_change_held_ = false;
    bool out_of_date_held_ = false;  // a check deferred while a fit runs, done once it ends
    bool modified_held_ = false;  // a drag step changed the project: modified and `edited` are announced on release  // a drag step changed a scan's template: its identity is hashed on release
    bool template_promotion_held_ = false;  // a drag step changed a shown dataset: the template takes it on release
    void promoteShownToTemplate();
    // The files of the dataset that `held`, a scan's template, starts from: with their folder, one per experiment.
    std::string templateFiles(const edi::Project& held) const;
    // Another folder, pattern or order makes another file the template's: its data are read from that file, and the
    // reflections saved with the data before go.
    void readTemplateFiles();
    // The shown model before an edit, so that only what the edit changes reaches the scan's template.
    struct ShownBeforeEdit {
        struct Row {
            std::string name;
            edi::Parameter parameter;
        };
        edi::Capture parts;
        std::vector<Row> rows;
        std::map<const edi::Parameter*, std::size_t> at;
        std::vector<edi::FittedParameter> members;  // what the shown point's fit varied
    };
    std::optional<ShownBeforeEdit> shown_before_edit_;
    void noteShownBeforeEdit();
    struct OneWayAsk {
        QString name;  // of the question's dialog
        QString title;
        QString consequence;
        std::function<QByteArray()> target;  // what is lost, as it is now
        std::function<void()> proceed;
        std::function<void()> declined;
    };
    struct OneWayAnswer {
        QString name;
        QByteArray target;
    };
    std::map<int, std::pair<OneWayAsk, QByteArray>> one_way_asked_;
    std::optional<OneWayAnswer> one_way_agreed_;
    bool rows_waited_ = false;  // rowsWaiting as it was last told
    int one_way_question_ = 0;
    // Whether the edit may go on. Without a window to ask in, the call is itself the decision.
    bool agreedOneWay(OneWayAsk ask);
    // Says which aliases and constraints a removal took along, unless its question has said it.
    void tellRemovedNames(const edi::Edit& change);
    QString told_removed_names_;
    bool asksOneWay() const;
    QByteArray measuredTarget(const std::vector<std::size_t>& blocks) const;
    QByteArray resultsTarget() const;
    bool mayRemove(const std::vector<std::size_t>& blocks, bool dataset, std::function<void()> retry);
    OneWayAsk replacingAsk(ExperimentViewModel* experiment, std::function<void()> proceed);
    bool losesData(const ExperimentViewModel* experiment) const;
    // Whether a load for `experiment` may replace what is there; `files` stay until the answer.
    bool mayReplace(ExperimentViewModel* experiment, bool joining, const QList<QUrl>& files,
                    std::function<void()> retry);
    std::optional<QByteArray> replacing_agreed_;  // what the user agreed the load now chosen replaces
    // One load's call, whose entries call one another: the answer it took ends with the outermost.
    struct LoadEntry {
        // `target`: what it loads into, the new experiment or one of the project.
        explicit LoadEntry(ProjectViewModel& owner, const ExperimentViewModel* target = nullptr)
            : owner(&owner), fresh(owner, owner.isNewTarget(target)) {
            if (fresh.owner && owner.load_entries_ == 0) owner.renewBase();
            ++owner.load_entries_;
        }
        ~LoadEntry() {
            if (owner && --owner->load_entries_ == 0) owner->replacing_used_.reset();
        }
        LoadEntry(const LoadEntry&) = delete;
        LoadEntry& operator=(const LoadEntry&) = delete;
        QPointer<ProjectViewModel> owner;
        NewLoad fresh;
    };
    int load_entries_ = 0;
    std::optional<QByteArray> replacing_used_;
    // Whether a fit that continues the scan would fit its fitted datasets again.
    bool scanRefitsDatasets() const;
    std::shared_ptr<QJSValue> text_settled_;  // told once the open question about a text is answered
    bool text_asked_ = false;                 // the last applyText waits for that answer
    void eraseExperiment(int index);
    // The shown scan point while the scan has results: its name (file, or series key).
    struct ShownPoint {
        std::string point;
    };
    std::optional<ShownPoint> shownPoint() const;
   public:
    // After a scan fit: the point starts it used go from the model and the template, exactly those (an edit made while
    // it ran is kept); the project is modified when that changed it.
    void dropUsedStarts(const std::vector<std::uint64_t>& used);
    // The scan's own decision, reported before its first fit: whether it fits every file anew over retained rows.
    void scanPassDecided(bool new_pass);
    // The run prepared by prepareScan was taken, or refused: results cleared for it go for good, or come back.
    QString scanAdmitted();
    void scanNotStarted();
    // Whether the run has changed a result file; its first change empties redo and adjusts the older steps. `certain`:
    // it has reported a row.
    bool runChangedFiles(bool certain);
    // Whether the run changed a result file since `run_note_`; and, once it is over, what is set aside for it.
    // Whether the run changed a result file; none when the files cannot be read.
    std::optional<bool> runWroteFiles() const;
    // The end of a run whose files could not be read: the project is held until they can, and it is settled then.
    void holdUnreadRun(const ScanSession::Run& provenance);
    void settleUnreadRun(const ScanSession::Run& provenance);
    // Results an earlier app or another one set aside: taken back, or the project held until they can be.
    void takeSetAside();
    // Names each folder of results that stays set aside once per opened project, and where it is after a save that
    // moved the project from `before`.
    void tellKeptResults(const QString& reason, const QStringList& places);
    void tellMovedResults(const QDir& before);
    QStringList kept_told_;
    // Results that were missing are there: read again, with the chosen dataset.
    void showReturnedResults();
    // The run ended without a dataset: what was set aside for it comes back, or stays where it is
    // when the files hold rows it did not report.
    void returnResults();
    // Before a save: says how many pending scan edits it will not keep (they live in the running model only).
    void announceUnfittedEdits();

   private:
    edi::Edit valueEdit(edi::Parameter& parameter, double value, const std::string& text = {});
    // What a held slider deferred, done once (release, or a save during the hold).
    void settleHeld();
    // On release the edit's and the calculation's publications run as one: the fields, texts and report once.
    bool releasing_ = false;
    bool release_owed_ = false;
    CollectionFetcher collection_fetcher_;
    CollectionAddresser collection_addresser_;
    ScanFilesFetcher scan_files_fetcher_;
    ScanFilesFetcher scan_list_fetcher_;
    ScanMemberFetcher scan_member_fetcher_;
    // A web-linked series read in blocks (ADR-0130 §5): the range reader, the request for its block table, and the
    // sparse copy being served, which stops being served when this project goes.
    RangeFetcher* range_fetcher_ = nullptr;
    // A linked scan read on demand: its files fetched as views and the fit need them, a few ahead (the owner,
    // 2026-12-09). The dataset whose view waits for its files, or -1.
    ScanDownloader* scan_downloader_ = nullptr;
    // Every parameter's share refusal while the registry publishes (publishRegistry), else none.
    std::optional<std::unordered_map<const edi::Parameter*, std::string>> share_refusals_;
    std::optional<std::unordered_map<const edi::Parameter*, edi::SharedMark>> shared_marks_;
    int view_waits_download_ = -1;
    bool view_waits_pass_ = false;  // the wanted dataset is read once the run has told its pass (ScanSession::rowNow)
    void readWaitingView();
    // Whether dataset `index` has another results row now than `asked`, the one its read took.
    bool scanRowMoved(int index, const std::vector<std::string>& asked);
    // The scan demand whose template file was here but could not be read: reported once, not at every arrival.
    std::shared_ptr<edi::ScanDemand> template_refused_;
    void watchScanDemand(const std::shared_ptr<edi::ScanDemand>& demand);
    void scanFilesArrived();
    QNetworkAccessManager* table_network_ = nullptr;
    std::string served_series_;
    std::shared_ptr<const void> serving_;  // keeps served_series_ served (nexus::serve_blocks)
    // A linked scan whose files are not in the data cache yet (ADR-0130).
    bool linkedScanPending() const;
    // The app's one way to its linked data (ADR-0130): edi::online::prepare_linked_data, the path the command line and
    // Python take, run off the GUI thread on a copy of the project and then applied to it. Every call checks the
    // cache again, whatever the project already holds; `done` hears why not (empty on success) and whether anything
    // was filled.
    void prepareLinkedData(const std::function<void(const QString& error, bool filled)>& done);
    // In the browser, keeps this project's linked entries of the memory cache in the browser's storage for the next
    // page load, each as its link names it.
    void keepCacheEntries();
    std::vector<edi_app::web_data_cache::Wanted> linkedCacheEntries() const;
    // Why a fit of this project cannot start here, empty when it can: the single-thread browser build refuses a scan of
    // a series still read in blocks (Download first). Download itself is never refused for it.
    QString scanFitNeedsDownload() const;
    // The same attempt again (`operation`, from RangeFetcher::beginOperation), keeping the answers it already had.
    void prepareLinkedData(const std::function<void(const QString& error, bool filled)>& done, std::uint64_t operation);
    struct LinkedReaders;  // how its bytes are read, defined beside it
    // Holds the data cache entries every link of the project and its scan template names (edi ADR-0130).
    void holdCacheEntries();
    // Applies what prepare_linked_data left the copy reading from, if the experiments it ran for are still the
    // project's, with the same links; else why not.
    // `copy` is the project the preparation ran on: a single file's pattern is taken from it, read from checked bytes.
    QString applyPreparedData(const std::vector<std::pair<const edi::ExperimentBase*, std::string>>& ran,
                              const edi::Project& copy, const edi::online::PreparedData& prepared, bool& filled);
    // The scan lists its datasets from the prepared folder, and the template shows the data it took.
    void publishPreparedScan();
    quint64 collection_fetch_ = 0;  // the collection data fetch under way: only it fills or answers
    bool collection_fetching_ = false;
    // What a request waits for: each experiment without data that names a collection entry, by the experiment itself,
    // its entry and its digest (edi ADR-0069). Equal entries of two experiments are two targets.
    struct CollectionTarget {
        const edi::ExperimentBase* experiment = nullptr;
        QString id;
        QString identity;  // prepared_identity: the whole link the download is for
        bool operator==(const CollectionTarget&) const = default;
    };
    struct CollectionWaiter {
        std::vector<CollectionTarget> targets;
        std::function<void(const QString&)> done;
    };
    std::vector<CollectionTarget> collectionTargets() const;
    bool collectionTargetsFilled(const std::vector<CollectionTarget>& targets) const;
    // Why `targets` can no longer be filled (one left the project or names another entry or digest), else empty.
    QString collectionTargetsChanged(const std::vector<CollectionTarget>& targets) const;
    // A request with its own targets, kept as they were when it was made, through every retry.
    void fetchCollectionFor(CollectionWaiter waiter);
    std::vector<CollectionWaiter> collection_waiters_;  // told once when the fetch ends
    std::vector<CollectionWaiter> collection_later_;    // need more than the fetch under way
    QString refused_links_;  // the links the last preparation left without data (PreparedData::refused), or empty
    std::vector<CollectionTarget> collection_fetch_targets_;  // what the fetch under way fills
    // The cached copy of an experiment's collection file (its digest names it), and filling the experiment from a file
    // whose digest was checked; whether it filled.
    QString collectionCacheFile(const edi::ExperimentBase& experiment) const;
    bool fillCollectionData(std::size_t index, const QString& file);
    // Fetches every block of the series read in blocks that is not here yet, checks the whole file against its
    // digest and keeps it in the cache as the whole file, which the series then reads: what Download and a save that
    // copies the series need. `done` hears the error, empty on success; nothing to do answers at once.
    void completeServedSeries(std::function<void(const QString&)> done);
    void publishFilledData();  // a release left its calculation running: its publication carries the release
    bool released_registry_ = false;
    bool released_texts_due_ = false;
    void publishRegistry();
    void refreshTextsAndReport();
    bool modified_ = false;
    bool unrecorded_change_ = false;  // a change since the last save that no undo step takes back
    quint64 revision_ = 0;
    QString last_error_;
    void announceRefused(const QString& message);  // every `refused`, unless it was shown already
    void announceRefusal(const QString& message);  // the same, with the file it attaches
    void announceLoadRefused(int id, const QString& message);
    void announceBrokenRelations();
    QString broken_relations_;  // the relation problem last announced (announceBrokenRelations)
    QString published_name_, published_title_, published_description_, published_last_modified_;
    QString published_authors_, published_su_rule_;
    bool published_pattern_d_spacing_ = false;
    QString published_pattern_x_axis_;
    QString session_pattern_x_axis_;  // Q or sinθ/λ, which the file cannot name yet; empty: the project's axis
    bool published_evolution_error_bars_ = true;
    bool published_evolution_range_with_su_ = false;
    StructureViewModel* published_structure_ = nullptr;
    ExperimentViewModel* published_experiment_ = nullptr;
    int published_structure_index_ = -1;
    int published_experiment_index_ = -1;
    bool published_can_load_structure_ = false;
    bool published_can_create_experiment_ = false;
};

}  // namespace edi_app

#endif  // EDI_APP_PROJECT_VIEW_MODEL_HPP
