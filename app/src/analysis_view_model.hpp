// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_ANALYSIS_VIEW_MODEL_HPP
#define EDI_APP_ANALYSIS_VIEW_MODEL_HPP

#include <functional>
#include <map>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <string>
#include <vector>

#include "block_text.hpp"
#include "category_list_model.hpp"
#include "edi/model.hpp"
#include "option_list_model.hpp"
#include "project_editor.hpp"
#include "entry_table_model.hpp"
#include "row_table_model.hpp"
#include "shared_options.hpp"

namespace edi_app {

class ParameterItem;

class ParameterRegistry;
class ProjectEditor;

// The joint-fit weights, in every mode (they act in joint mode): roles `experiment`, `weight`.
class JointWeightListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the analysis")

   public:
    JointWeightListModel(edi::Project& project, QObject* parent);
    void sync();

   private:
    edi::Project& project_;
};

// The scan's extraction rules (`_sequential_fit_extract`): `id`, `target` and `pattern`, editable as text, and
// `required`; append, duplicate and remove as the constraints. An edit changes the scan's declaration, so results
// fitted before it are out of date, as after any edit of the template.
class SequentialExtractListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the analysis")

   public:
    SequentialExtractListModel(edi::Project& project, ProjectEditor& editor, QObject* parent);
    void sync();
    Q_INVOKABLE bool setText(int row, const QString& role, const QString& value);
    Q_INVOKABLE bool setRequired(int row, bool required);
    // Why the edit was refused, for the page to report; empty when it was made.
    Q_INVOKABLE QString append();
    Q_INVOKABLE QString duplicate(int row);
    Q_INVOKABLE QString remove(int row);

   protected:
    bool setRole(int row, const QString& role, const QVariant& value) override;

   private:
    edi::SequentialExtractRule* ruleAt(int row) const;
    // A name of `stem` and a number that neither an id nor a target of the rules has.
    std::string unusedName(const std::string& stem) const;
    edi::Project& project_;
    ProjectEditor& editor_;
};

// The declared parameter aliases (`_alias`): `id`, editable as text, and `parameter`, the unique name of
// the parameter it stands for, chosen from `parameterNames`; append, duplicate and remove as the atom sites
// do.
class AliasListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the analysis")
    // Every refinable parameter of the project, by unique name, in the slot walk's order.
    Q_PROPERTY(QStringList parameterNames READ parameterNames NOTIFY parameterNamesChanged)
    // The same, as every row's picker shows them; an entry's text is the parameter's short name and its full name.
    Q_PROPERTY(edi_app::SharedOptions* options READ options CONSTANT)

   public:
    AliasListModel(edi::Project& project, ProjectEditor& editor, QObject* parent);
    void sync();
    QStringList parameterNames() const { return options_->names(); }
    SharedOptions* options() const { return options_; }
    // Where the entries' parameters are found by name; before it is set, and for a name it does not find, an entry shows
    // the name.
    void setParameters(std::function<ParameterItem*(const QString&)> named) { named_ = std::move(named); }
    Q_INVOKABLE bool setText(int row, const QString& role, const QString& value);
    // Why the edit was refused, for the page to report; empty when it was made.
    Q_INVOKABLE QString append();
    Q_INVOKABLE QString duplicate(int row);
    Q_INVOKABLE QString remove(int row);

   signals:
    void parameterNamesChanged();

   protected:
    bool setRole(int row, const QString& role, const QVariant& value) override { return setText(row, role, value.toString()); }

   private:
    edi::Project& project_;
    ProjectEditor& editor_;
    QString optionText(const QString& name, QObject* entry) const;

    std::function<ParameterItem*(const QString&)> named_;
    SharedOptions* options_;
};

// The declared constraints (`_constraint`): `id` and `expression`, editable as text, and `enabled` (a
// disabled constraint stays in the project and is not applied); append, duplicate and remove as the
// aliases.
class ConstraintListModel : public EntryTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the analysis")
    // Why Add has nothing to add: no alias, or each has a constraint. Empty when it has.
    Q_PROPERTY(QString addBlocked READ addBlocked NOTIFY addBlockedChanged)

   public:
    ConstraintListModel(edi::Project& project, ProjectEditor& editor, QObject* parent);
    ProjectEditor::RelationOutcome appendComplete(const QString& id, const QString& expression, bool enabled);
    void sync();
    Q_INVOKABLE bool setText(int row, const QString& role, const QString& value);
    Q_INVOKABLE bool setEnabled(int row, bool enabled);
    // A click on the row's switch or on Duplicate: asked first, as an entered row is, when it ends a free state or
    // changes a value.
    Q_INVOKABLE void switchRow(int row, bool enabled);
    Q_INVOKABLE void duplicateRow(int row);
    // Why the edit was refused, for the page to report; empty when it was made.
    Q_INVOKABLE QString append();
    Q_INVOKABLE QString duplicate(int row);
    Q_INVOKABLE QString remove(int row);
    Q_INVOKABLE void answer(bool yes) override;
    QString addBlocked() const { return add_blocked_; }
    // A fit has run with the constraints as they are: a free mark they ended is not given back any more.
    void forgetFreed() { freed_.clear(); }

   signals:
    void addBlockedChanged();
    void refused(const QString& reason);

   protected:
    bool setRole(int row, const QString& role, const QVariant& value) override;
    bool direct() const override { return editor_.control_prepared(); }
    void addNow() override { append(); }
    QList<QVariant> newRow() override;
    bool suggests() const override { return true; }
    bool filled(const QList<QVariant>& values) const override;
    QVariant valueOf(const QString& role, const QString& text) const override;
    Question question(const void* key, const QList<QVariant>& values, bool typed) override;
    QString applyRow(const void* key, const QList<QVariant>& values) override;

   private:
    // The question before `change` is made to a copy of the project; empty when it changes no parameter, or meets a
    // refusal, which the edit itself then gives.
    QString consequence(const QString& expression, const std::function<void(edi::Project&)>& change, bool free_only) const;
    std::string unusedId(const std::string& stem) const;
    std::function<void(edi::Project&)> rowChange(const void* key, const QList<QVariant>& values) const;
    void ask(const QString& title, const QString& text, const std::function<QString()>& change);

    edi::Project& project_;
    ProjectEditor& editor_;
    // The parameters whose free mark each constraint ended since the last fit, by its id: they get it back when the
    // constraint goes, is switched off or sets another one.
    std::vector<std::string> endedBy(const std::function<void(edi::Project&)>& change) const;
    std::vector<std::string> takeFreed(const std::string& id);
    std::map<std::string, std::vector<std::string>> freed_;
    QString add_blocked_;
    std::function<QString()> pending_;
};

// The persisted pre-fit start state (`_fit_parameter`, read-only: a fit writes it, undo restores it):
// `id`, `startValue` and `startUncertainty` (undefined when the row has none), and `parameter`, the row's
// ParameterItem, so the table names it as the Analysis parameter table does (null until the registry is set).
class FitStartListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the analysis")

   public:
    FitStartListModel(const edi::Project& project, QObject* parent);
    void sync();
    // Every registry rebuild is followed by a sync, so the rows' items follow it.
    void setRegistry(const ParameterRegistry* registry);

   private:
    const edi::Project& project_;
    const ParameterRegistry* registry_ = nullptr;
};

class SequentialFitViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the analysis")
    Q_PROPERTY(bool declared READ declared NOTIFY declaredChanged)
    Q_PROPERTY(QString dataDir READ dataDir NOTIFY dataDirChanged)
    Q_PROPERTY(QString filePattern READ filePattern NOTIFY filePatternChanged)
    // A series of joint fits selects its files by one pattern per experiment, and the scan's own pattern is unused:
    // the experiments' names, and their patterns in the same order. Empty for a scan of one experiment.
    Q_PROPERTY(QStringList bankExperiments READ bankExperiments NOTIFY bankExperimentsChanged)
    Q_PROPERTY(QStringList bankPatterns READ bankPatterns NOTIFY bankPatternsChanged)
    Q_PROPERTY(bool reverse READ reverse NOTIFY reverseChanged)
    // Each fitted pattern saved as CSV in analysis/patterns (edi ADR-0145).
    Q_PROPERTY(bool savePatterns READ savePatterns WRITE setSavePatterns NOTIFY savePatternsChanged)
    Q_PROPERTY(int extractRules READ extractRules NOTIFY extractRulesChanged)

   public:
    SequentialFitViewModel(edi::Project& project, ProjectEditor& editor, QObject* parent);
    bool declared() const { return declared_; }
    QString dataDir() const { return data_dir_; }
    QString filePattern() const { return file_pattern_; }
    QStringList bankExperiments() const { return bank_experiments_; }
    QStringList bankPatterns() const { return bank_patterns_; }
    bool reverse() const { return reverse_; }
    bool savePatterns() const { return save_patterns_; }
    void setSavePatterns(bool on);
    int extractRules() const { return extract_rules_; }
    void sync();

   signals:
    void declaredChanged();
    void dataDirChanged();
    void filePatternChanged();
    void bankPatternsChanged();
    void bankExperimentsChanged();
    void reverseChanged();
    void savePatternsChanged();
    void extractRulesChanged();

   private:
    edi::Project& project_;
    ProjectEditor& editor_;
    bool declared_ = false, reverse_ = false, save_patterns_ = false;
    QString data_dir_, file_pattern_;
    QStringList bank_experiments_, bank_patterns_;
    int extract_rules_ = 0;
};

// The analysis block: the fitting mode and descent selectors, the one-entry minimizer, the
// declared minimizer conditions.
class AnalysisViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")
    Q_PROPERTY(QString fittingMode READ fittingMode WRITE setFittingMode NOTIFY fittingModeChanged)
    Q_PROPERTY(edi_app::OptionListModel* fittingModeOptions READ fittingModeOptions CONSTANT)
    // A Sequential scan's parallel fits: "1" (shown "Auto · 1", the chain) or 2, 4, 8 ... up to Cores for fitting,
    // and the project's own count, however large.
    Q_PROPERTY(QString parallelFits READ parallelFits WRITE setParallelFits NOTIFY parallelFitsChanged)
    Q_PROPERTY(edi_app::OptionListModel* parallelFitsOptions READ parallelFitsOptions CONSTANT)
    Q_PROPERTY(QString descent READ descent WRITE setDescent NOTIFY descentChanged)
    Q_PROPERTY(edi_app::OptionListModel* descentOptions READ descentOptions CONSTANT)
    Q_PROPERTY(QString minimizerType READ minimizerType CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* minimizerTypeOptions READ minimizerTypeOptions CONSTANT)
    Q_PROPERTY(int maxIterations READ maxIterations WRITE setMaxIterations NOTIFY maxIterationsChanged)
    Q_PROPERTY(bool hasMaxIterations READ hasMaxIterations NOTIFY hasMaxIterationsChanged)
    Q_PROPERTY(double chiSquareTolerance READ chiSquareTolerance WRITE setChiSquareTolerance NOTIFY chiSquareToleranceChanged)
    Q_PROPERTY(bool hasChiSquareTolerance READ hasChiSquareTolerance NOTIFY hasChiSquareToleranceChanged)
    // What ends a fit as converged, `chi_square_change` (also when none is declared) or `shift_su`, and the
    // Shift/s.u. value, declared or crysta's default.
    Q_PROPERTY(QString stopRule READ stopRule WRITE setStopRule NOTIFY stopRuleChanged)
    Q_PROPERTY(edi_app::OptionListModel* stopRuleOptions READ stopRuleOptions CONSTANT)
    Q_PROPERTY(double shiftTolerance READ shiftTolerance WRITE setShiftTolerance NOTIFY shiftToleranceChanged)
    Q_PROPERTY(bool hasShiftTolerance READ hasShiftTolerance NOTIFY hasShiftToleranceChanged)
    Q_PROPERTY(double defaultShiftTolerance READ defaultShiftTolerance CONSTANT)
    // Whether a fit tries free magnetic moments at exactly zero (`try_exact_zero`, or
    // `keep_free`, also when none is declared), and whether the project has a magnetic structure, the only one it applies to.
    Q_PROPERTY(QString momentsNearZero READ momentsNearZero WRITE setMomentsNearZero NOTIFY momentsNearZeroChanged)
    Q_PROPERTY(edi_app::OptionListModel* momentsNearZeroOptions READ momentsNearZeroOptions CONSTANT)
    Q_PROPERTY(bool magnetic READ magnetic NOTIFY magneticChanged)
    // A single-crystal fit's reflection cutoff n (`_refine_ls.threshold_sigma`, edi ADR-0050): NaN fits every reflection.
    Q_PROPERTY(double refineLsThresholdSigma READ refineLsThresholdSigma WRITE setRefineLsThresholdSigma NOTIFY
                   refineLsThresholdSigmaChanged)
    // The tolerance a fit uses when none is declared: crysta's default.
    Q_PROPERTY(double defaultChiSquareTolerance READ defaultChiSquareTolerance CONSTANT)
    // The iteration bound a fit uses when none is declared, shown as the tolerance's.
    Q_PROPERTY(int defaultMaxIterations READ defaultMaxIterations CONSTANT)
    Q_PROPERTY(edi_app::JointWeightListModel* jointWeights READ jointWeights CONSTANT)
    Q_PROPERTY(edi_app::SequentialFitViewModel* sequentialFit READ sequentialFit CONSTANT)
    Q_PROPERTY(edi_app::SequentialExtractListModel* sequentialExtract READ sequentialExtract CONSTANT)
    Q_PROPERTY(edi_app::FitStartListModel* fitStart READ fitStart CONSTANT)
    Q_PROPERTY(edi_app::AliasListModel* aliases READ aliases CONSTANT)
    Q_PROPERTY(edi_app::ConstraintListModel* constraints READ constraints CONSTANT)
    Q_PROPERTY(edi_app::CategoryListModel* categories READ categories CONSTANT)
    Q_PROPERTY(edi_app::BlockText* text READ text CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

   public:
    AnalysisViewModel(edi::Project& project, ProjectEditor& editor, const SavedFile& saved, QObject* parent);

    QString fittingMode() const { return fitting_mode_; }
    void setFittingMode(const QString& mode);
    OptionListModel* fittingModeOptions() const { return fitting_mode_options_; }
    QString parallelFits() const { return parallel_fits_; }
    void setParallelFits(const QString& count);
    OptionListModel* parallelFitsOptions() const { return parallel_fits_options_; }
    // The Parallel fits list again, for the cores budget now set (Preferences).
    Q_INVOKABLE void refreshParallelFits();
    QString descent() const { return descent_; }
    void setDescent(const QString& id);
    OptionListModel* descentOptions() const { return descent_options_; }
    QString minimizerType() const;
    OptionListModel* minimizerTypeOptions() const { return minimizer_type_options_; }
    int maxIterations() const { return max_iterations_; }
    void setMaxIterations(int bound);
    bool hasMaxIterations() const { return max_iterations_ > 0; }
    double chiSquareTolerance() const { return chi_square_tolerance_; }
    void setChiSquareTolerance(double tolerance);
    double refineLsThresholdSigma() const { return refine_ls_threshold_sigma_; }
    void setRefineLsThresholdSigma(double sigma);
    bool hasChiSquareTolerance() const { return chi_square_tolerance_ > 0.0; }
    QString stopRule() const { return stop_rule_; }
    void setStopRule(const QString& rule);
    OptionListModel* stopRuleOptions() const { return stop_rule_options_; }
    double shiftTolerance() const { return shift_tolerance_; }
    void setShiftTolerance(double tolerance);
    bool hasShiftTolerance() const { return shift_tolerance_ > 0.0; }
    double defaultShiftTolerance() const { return edi::default_shift_tolerance(); }
    QString momentsNearZero() const { return moments_near_zero_; }
    void setMomentsNearZero(const QString& option);
    OptionListModel* momentsNearZeroOptions() const { return moments_near_zero_options_; }
    bool magnetic() const { return magnetic_; }
    double defaultChiSquareTolerance() const { return edi::default_chi_square_tolerance(); }
    int defaultMaxIterations() const { return edi::default_max_iterations(); }
    JointWeightListModel* jointWeights() const { return joint_weights_; }
    SequentialFitViewModel* sequentialFit() const { return sequential_fit_; }
    SequentialExtractListModel* sequentialExtract() const { return sequential_extract_; }
    FitStartListModel* fitStart() const { return fit_start_; }
    AliasListModel* aliases() const { return aliases_; }
    ConstraintListModel* constraints() const { return constraints_; }
    CategoryListModel* categories() const { return categories_; }
    BlockText* text() const { return text_; }
    QString lastError() const { return last_error_; }
    void sync();
    // A fitting mode that no longer applies is replaced right after the edit that made it so. A load replaces it at once
    // before it starts, so the switch cannot change the project under the load's read.
    void settleFittingMode();

   signals:
    void fittingModeChanged();
    void parallelFitsChanged();
    void descentChanged();
    void maxIterationsChanged();
    void hasMaxIterationsChanged();
    void chiSquareToleranceChanged();
    void hasChiSquareToleranceChanged();
    void stopRuleChanged();
    void shiftToleranceChanged();
    void hasShiftToleranceChanged();
    void momentsNearZeroChanged();
    void magneticChanged();
    void refineLsThresholdSigmaChanged();
    void lastErrorChanged();

   private:
    std::vector<std::string> fitting_modes_;  // the modes that apply, as the selector offers them
    void setLastError(const QString& error);

    edi::Project& project_;
    ProjectEditor& editor_;
    QString fitting_mode_, descent_, stop_rule_, moments_near_zero_, last_error_;
    int max_iterations_ = 0;
    double chi_square_tolerance_ = 0.0;
    double shift_tolerance_ = 0.0;
    bool magnetic_ = false;
    double refine_ls_threshold_sigma_ = qQNaN();
    OptionListModel* fitting_mode_options_;
    OptionListModel* parallel_fits_options_;
    QString parallel_fits_;
    std::vector<std::string> parallel_fits_tokens_;
    OptionListModel* descent_options_;
    OptionListModel* stop_rule_options_;
    OptionListModel* moments_near_zero_options_;
    OptionListModel* minimizer_type_options_;
    JointWeightListModel* joint_weights_;
    SequentialFitViewModel* sequential_fit_;
    SequentialExtractListModel* sequential_extract_;
    FitStartListModel* fit_start_;
    AliasListModel* aliases_;
    ConstraintListModel* constraints_;
    CategoryListModel* categories_;
    BlockText* text_;
};

}  // namespace edi_app

#endif  // EDI_APP_ANALYSIS_VIEW_MODEL_HPP
