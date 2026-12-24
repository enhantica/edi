// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_EXPERIMENT_VIEW_MODEL_HPP
#define EDI_APP_EXPERIMENT_VIEW_MODEL_HPP

#include <QObject>
#include <QJsonObject>
#include <QList>
#include <QVariantMap>
#include <QSet>
#include <QtNumeric>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <array>
#include <map>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "block_text.hpp"
#include "category_list_model.hpp"
#include "edi/background_estimate.hpp"
#include "edi/instrument_file.hpp"
#include "edi/model.hpp"
#include "edi/presentation.hpp"
#include "experiment_models.hpp"
#include "option_list_model.hpp"
#include "parameter_item.hpp"
#include "pattern_model.hpp"
#include "project_editor.hpp"

namespace edi_app {

class ParameterRegistry;
class ProjectEditor;

// Which of a single crystal's reflections the fit uses, as crysta's admission counts them: `available` is false
// without measured reflections; Rint and R-sigma are NaN when undefined.
struct ReflectionAdmissionSummary {
    Q_GADGET
    QML_VALUE_TYPE(reflectionAdmissionSummary)
    Q_PROPERTY(bool available MEMBER available CONSTANT)
    Q_PROPERTY(int measured MEMBER measured CONSTANT)
    Q_PROPERTY(int unique MEMBER unique CONSTANT)
    Q_PROPERTY(int used MEMBER used CONSTANT)
    Q_PROPERTY(int excluded MEMBER excluded CONSTANT)
    Q_PROPERTY(int absent MEMBER absent CONSTANT)
    Q_PROPERTY(double rInt MEMBER rInt CONSTANT)
    Q_PROPERTY(double rSigma MEMBER rSigma CONSTANT)
    Q_PROPERTY(double absentMeanIOverSigma MEMBER absentMeanIOverSigma CONSTANT)

   public:
    bool available = false;
    int measured = 0, unique = 0, used = 0, excluded = 0, absent = 0;
    double rInt = qQNaN(), rSigma = qQNaN(), absentMeanIOverSigma = 0.0;
    // NaN, an undefined factor, equals NaN here, so an unchanged admission is no change.
    bool operator==(const ReflectionAdmissionSummary& other) const {
        const auto same = [](double a, double b) { return a == b || (qIsNaN(a) && qIsNaN(b)); };
        return available == other.available && measured == other.measured && unique == other.unique &&
               used == other.used && excluded == other.excluded && absent == other.absent &&
               same(rInt, other.rInt) && same(rSigma, other.rSigma) &&
               same(absentMeanIOverSigma, other.absentMeanIOverSigma);
    }
};

struct MeasCalcPlotPoints {
    Q_GADGET
    QML_VALUE_TYPE(measCalcPlotPoints)
    Q_PROPERTY(QList<double> calc MEMBER calc CONSTANT)
    Q_PROPERTY(QList<double> meas MEMBER meas CONSTANT)
    Q_PROPERTY(QList<double> su MEMBER su CONSTANT)
    Q_PROPERTY(double low MEMBER low CONSTANT)
    Q_PROPERTY(double high MEMBER high CONSTANT)

   public:
    QList<double> calc;
    QList<double> meas;
    QList<double> su;
    double low = 0.0;
    double high = 1.0;
};

struct MicrostructureLine {
    Q_GADGET
    QML_VALUE_TYPE(microstructureLine)
    Q_PROPERTY(QString phase MEMBER phase CONSTANT)
    Q_PROPERTY(QString kind MEMBER kind CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* fields MEMBER fields CONSTANT)

   public:
    QString phase;
    QString kind;
    ParameterListModel* fields = nullptr;
    bool operator==(const MicrostructureLine&) const = default;
};

// One experiment of the project. The four type axes are read-only; the selectors offer the
// core's supported set for the type and write through the D11 core functions; everything the
// library lets a user set is editable (§15.3).
class ExperimentViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY nameChanged)
    // How the project's last fit ended on this experiment (FitOutcomes key; empty when it fitted none): set by
    // the project, which knows which experiments a fit took part.
    Q_PROPERTY(QString fitOutcome READ fitOutcome NOTIFY fitOutcomeChanged)
    Q_PROPERTY(SampleForm sampleForm READ sampleForm CONSTANT)
    Q_PROPERTY(BeamMode beamMode READ beamMode CONSTANT)
    Q_PROPERTY(RadiationProbe radiationProbe READ radiationProbe CONSTANT)
    Q_PROPERTY(ScatteringType scatteringType READ scatteringType CONSTANT)
    Q_PROPERTY(QString sampleFormToken READ sampleFormToken CONSTANT)
    Q_PROPERTY(QString beamModeToken READ beamModeToken CONSTANT)
    Q_PROPERTY(QString radiationProbeToken READ radiationProbeToken CONSTANT)
    Q_PROPERTY(QString scatteringTypeToken READ scatteringTypeToken CONSTANT)
    // ADR-0054: the experiment's description, its effective values.
    Q_PROPERTY(QString dimensionalityToken READ dimensionalityToken CONSTANT)
    Q_PROPERTY(QString polarisationToken READ polarisationToken CONSTANT)
    Q_PROPERTY(QString instrumentName READ instrumentName CONSTANT)
    Q_PROPERTY(QString facility READ facility CONSTANT)
    // The Facility and Instrument selectors: the names held, empty for "Not specified", and their options, the
    // instruments those of the chosen facility for the experiment's sample form. They can be chosen for an
    // experiment made from a data file; one read from a `.edi` or `.cif` file shows what its file states.
    Q_PROPERTY(QString facilityToken READ facilityToken WRITE setFacility NOTIFY facilityTokenChanged)
    Q_PROPERTY(QString instrumentToken READ instrumentToken WRITE setInstrument NOTIFY instrumentTokenChanged)
    Q_PROPERTY(bool descriptionEditable READ descriptionEditable NOTIFY descriptionEditableChanged)
    Q_PROPERTY(edi_app::OptionListModel* facilityOptions READ facilityOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* instrumentOptions READ instrumentOptions CONSTANT)
    // Each type axis's values by their dictionary names, for the Experiment type group's selectors.
    Q_PROPERTY(edi_app::OptionListModel* sampleFormOptions READ sampleFormOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* beamModeOptions READ beamModeOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* radiationProbeOptions READ radiationProbeOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* scatteringTypeOptions READ scatteringTypeOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* dimensionalityOptions READ dimensionalityOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* polarisationOptions READ polarisationOptions CONSTANT)
    Q_PROPERTY(QString peakType READ peakType WRITE setPeakType NOTIFY peakTypeChanged)
    Q_PROPERTY(edi_app::OptionListModel* peakTypeOptions READ peakTypeOptions CONSTANT)
    // edi ADR-0143: one set of widths for the instrument and the sample, or the two apart.
    Q_PROPERTY(QString widthModel READ widthModel WRITE setWidthModel NOTIFY widthModelChanged)
    Q_PROPERTY(edi_app::OptionListModel* widthModelOptions READ widthModelOptions CONSTANT)
    // ADR-0129: one linked structure's size and strain models (the table in the Peak profile group).
    Q_PROPERTY(edi_app::OptionListModel* broadeningPhaseOptions READ broadeningPhaseOptions CONSTANT)
    Q_PROPERTY(QString broadeningPhase READ broadeningPhase WRITE setBroadeningPhase NOTIFY broadeningPhaseChanged)
    Q_PROPERTY(edi_app::OptionListModel* sizeModelOptions READ sizeModelOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* strainModelOptions READ strainModelOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* crystalliteShapeOptions READ crystalliteShapeOptions CONSTANT)
    Q_PROPERTY(QString sizeModel READ sizeModel WRITE setSizeModel NOTIFY sizeModelChanged)
    Q_PROPERTY(QString strainModel READ strainModel WRITE setStrainModel NOTIFY strainModelChanged)
    Q_PROPERTY(QString crystalliteShape READ crystalliteShape WRITE setCrystalliteShape NOTIFY crystalliteShapeChanged)
    // An orthorhombic cylinder's axis (a, b or c), shown only for one; and "platelet" or "needle" when the shape's
    // lengths make it flat or long, empty otherwise.
    Q_PROPERTY(edi_app::OptionListModel* shapeAxisOptions READ shapeAxisOptions CONSTANT)
    // The ellipsoid's form and the axial model's platelet or needle, the Microstructure table's selectors for them.
    Q_PROPERTY(edi_app::OptionListModel* axialFormOptions READ axialFormOptions CONSTANT)
    Q_PROPERTY(QString shapeAxis READ shapeAxis WRITE setShapeAxis NOTIFY shapeAxisChanged)
    Q_PROPERTY(bool showsShapeAxis READ showsShapeAxis NOTIFY showsShapeAxisChanged)
    Q_PROPERTY(QString shapeHint READ shapeHint NOTIFY shapeHintChanged)
    Q_PROPERTY(edi_app::ParameterListModel* shapeFields READ shapeFields CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* broadeningFields READ broadeningFields CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* sizeCoefficients READ sizeCoefficients CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* strainCoefficients READ strainCoefficients CONSTANT)
    // The microstructure loops as tables, one row per phase (owner, 2026-12-06).
    Q_PROPERTY(edi_app::MicrostructureTableModel* microstructureTable READ microstructureTable CONSTANT)
    // Below it, per phase in table order, its Size and Strain lines: `phase`, `kind` and `fields` (a
    // ParameterListModel), no line for a model set to None; the page shows the selected phase's.
    Q_PROPERTY(QList<edi_app::MicrostructureLine> microstructureLines READ microstructureLines NOTIFY microstructureLinesChanged)
    Q_PROPERTY(QString absorptionType READ absorptionType WRITE setAbsorptionType NOTIFY absorptionTypeChanged)
    Q_PROPERTY(edi_app::OptionListModel* absorptionTypeOptions READ absorptionTypeOptions CONSTANT)
    // The surface roughness model, and why this experiment cannot have one (empty when it can).
    Q_PROPERTY(QString surfaceRoughnessType READ surfaceRoughnessType WRITE setSurfaceRoughnessType NOTIFY surfaceRoughnessTypeChanged)
    Q_PROPERTY(QString surfaceRoughnessRefusal READ surfaceRoughnessRefusal NOTIFY surfaceRoughnessRefusalChanged)
    Q_PROPERTY(edi_app::OptionListModel* surfaceRoughnessTypeOptions READ surfaceRoughnessTypeOptions CONSTANT)
    Q_PROPERTY(QString extinctionType READ extinctionType WRITE setExtinctionType NOTIFY extinctionTypeChanged)
    Q_PROPERTY(edi_app::OptionListModel* extinctionTypeOptions READ extinctionTypeOptions CONSTANT)
    Q_PROPERTY(QString mosaicDistribution READ mosaicDistribution WRITE setMosaicDistribution NOTIFY
                   mosaicDistributionChanged)
    Q_PROPERTY(edi_app::OptionListModel* mosaicDistributionOptions READ mosaicDistributionOptions CONSTANT)
    // A single crystal's observed threshold (edi ADR-0050): n (NaN until set; 2 by default), the basis (empty until set;
    // intensity by default) and the expression they make.
    Q_PROPERTY(double reflnsThresholdSigma READ reflnsThresholdSigma WRITE setReflnsThresholdSigma NOTIFY
                   reflnsThresholdSigmaChanged)
    Q_PROPERTY(QString reflnsThresholdBasis READ reflnsThresholdBasis WRITE setReflnsThresholdBasis NOTIFY
                   reflnsThresholdBasisChanged)
    Q_PROPERTY(edi_app::OptionListModel* reflnsThresholdBasisOptions READ reflnsThresholdBasisOptions CONSTANT)
    Q_PROPERTY(QString reflnsThresholdExpression READ reflnsThresholdExpression NOTIFY
                   reflnsThresholdExpressionChanged)
    // Which of a single crystal's reflections a fit uses: the merge mode and the absences setting (empty until set;
    // none and include by default), the admission's counts and agreement (`measured`, `unique`, `used`, `excluded`,
    // `absent`, `rInt` and `rSigma`, NaN when undefined, `absentMeanIOverSigma`), and per measured reflection its
    // `_refln.include_status` code (o, x, -, <); empty without measured reflections.
    Q_PROPERTY(QString reflnsMerge READ reflnsMerge WRITE setReflnsMerge NOTIFY reflnsMergeChanged)
    Q_PROPERTY(edi_app::OptionListModel* reflnsMergeOptions READ reflnsMergeOptions CONSTANT)
    Q_PROPERTY(QString reflnsAbsences READ reflnsAbsences WRITE setReflnsAbsences NOTIFY reflnsAbsencesChanged)
    Q_PROPERTY(edi_app::OptionListModel* reflnsAbsencesOptions READ reflnsAbsencesOptions CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* excludedRegionAxisOptions READ excludedRegionAxisOptions CONSTANT)
    Q_PROPERTY(edi_app::ReflectionAdmissionSummary reflectionAdmission READ reflectionAdmission NOTIFY reflectionAdmissionChanged)
    Q_PROPERTY(QStringList reflectionStatuses READ reflectionStatuses NOTIFY reflectionStatusesChanged)
    // The background model; another type replaces the background (edi::select_background_type).
    Q_PROPERTY(QString backgroundType READ backgroundType WRITE setBackgroundType NOTIFY backgroundTypeChanged)
    // The polynomial's origin and the Chebyshev domain's ends; NaN when the type has none.
    Q_PROPERTY(double backgroundOrigin READ backgroundOrigin WRITE setBackgroundOrigin NOTIFY backgroundOriginChanged)
    Q_PROPERTY(double backgroundXMin READ backgroundXMin WRITE setBackgroundXMin NOTIFY backgroundXMinChanged)
    Q_PROPERTY(double backgroundXMax READ backgroundXMax WRITE setBackgroundXMax NOTIFY backgroundXMaxChanged)
    Q_PROPERTY(edi_app::OptionListModel* backgroundTypeOptions READ backgroundTypeOptions CONSTANT)
    // ADR-0040: the background estimate's settings (`_background_estimate`): the mode in force (manual or auto,
    // edi::background_estimate_mode) and its options; the method and its options; each override as declared (NaN,
    // or 0 points, when blank) and the value the estimate derives for it, which a blank field shows; whether to
    // subtract the calculated peaks; and the core's warning or refusal for the derived values (empty when none).
    Q_PROPERTY(QString backgroundEstimateMode READ backgroundEstimateMode WRITE setBackgroundEstimateMode NOTIFY backgroundEstimateModeChanged)
    Q_PROPERTY(edi_app::OptionListModel* backgroundEstimateModes READ backgroundEstimateModes CONSTANT)
    Q_PROPERTY(edi_app::OptionListModel* backgroundEstimateMethods READ backgroundEstimateMethods CONSTANT)
    Q_PROPERTY(QString backgroundEstimateMethod READ backgroundEstimateMethod WRITE setBackgroundEstimateMethod NOTIFY backgroundEstimateMethodChanged)
    Q_PROPERTY(double backgroundEstimateWidth READ backgroundEstimateWidth WRITE setBackgroundEstimateWidth NOTIFY backgroundEstimateWidthChanged)
    Q_PROPERTY(double backgroundEstimateSmoothness READ backgroundEstimateSmoothness WRITE setBackgroundEstimateSmoothness NOTIFY backgroundEstimateSmoothnessChanged)
    Q_PROPERTY(int backgroundEstimatePoints READ backgroundEstimatePoints WRITE setBackgroundEstimatePoints NOTIFY backgroundEstimatePointsChanged)
    // The tolerance in noise units as declared (NaN when blank), and the one a blank field means.
    Q_PROPERTY(double backgroundEstimateTolerance READ backgroundEstimateTolerance WRITE setBackgroundEstimateTolerance NOTIFY backgroundEstimateToleranceChanged)
    Q_PROPERTY(double estimateTolerance READ estimateTolerance CONSTANT)
    // The calculated peaks (`use_model`: auto, subtract or ignore), their choices, and what an estimate now does
    // with them and why (for auto, what it measured).
    Q_PROPERTY(edi_app::OptionListModel* backgroundEstimateModels READ backgroundEstimateModels CONSTANT)
    Q_PROPERTY(QString backgroundEstimateUseModel READ backgroundEstimateUseModel WRITE setBackgroundEstimateUseModel NOTIFY backgroundEstimateUseModelChanged)
    Q_PROPERTY(QString estimateModelChoice READ estimateModelChoice NOTIFY estimateModelChoiceChanged)
    Q_PROPERTY(QString estimateModelReason READ estimateModelReason NOTIFY estimateModelReasonChanged)
    Q_PROPERTY(QString estimateMethod READ estimateMethod NOTIFY estimateMethodChanged)
    Q_PROPERTY(double estimateWidth READ estimateWidth NOTIFY estimateWidthChanged)
    Q_PROPERTY(double estimateSmoothness READ estimateSmoothness NOTIFY estimateSmoothnessChanged)
    // How many points Estimate places with the settings as they stand, when the most points is blank (else 0).
    Q_PROPERTY(int estimatePoints READ estimatePoints NOTIFY estimatePointsChanged)
    // A polynomial's or Chebyshev's most terms (0 when blank), and how many terms Estimate uses now.
    Q_PROPERTY(int backgroundEstimateMaxTerms READ backgroundEstimateMaxTerms WRITE setBackgroundEstimateMaxTerms NOTIFY backgroundEstimateMaxTermsChanged)
    Q_PROPERTY(int estimateTerms READ estimateTerms NOTIFY estimateTermsChanged)
    Q_PROPERTY(QString estimateNote READ estimateNote NOTIFY estimateNoteChanged)
    Q_PROPERTY(double cutoffFwhm READ cutoffFwhm WRITE setCutoffFwhm NOTIFY cutoffFwhmChanged)
    Q_PROPERTY(QString linkedStructureId READ linkedStructureId WRITE setLinkedStructureId NOTIFY linkedStructureIdChanged)
    Q_PROPERTY(double datasetWeight READ datasetWeight WRITE setDatasetWeight NOTIFY datasetWeightChanged)
    // Notified: a scan's template keeps its view while its data arrives (Load N datasets as), so it can turn measured.
    Q_PROPERTY(bool calculationOnly READ calculationOnly NOTIFY calculationOnlyChanged)
    // Load data… reads the experiment's measured data. `dataFile` names the plain-data file, where one exists.
    Q_PROPERTY(bool canLoadData READ canLoadData NOTIFY canLoadDataChanged)
    Q_PROPERTY(QString dataFile READ dataFile CONSTANT)
    // ADR-0129: the instrument file the resolution came from (empty without one), and whether this experiment holds an
    // instrument resolution at all (a powder pattern's).
    Q_PROPERTY(QString instrumentFile READ instrumentFile NOTIFY instrumentFileChanged)
    Q_PROPERTY(bool holdsInstrument READ holdsInstrument NOTIFY holdsInstrumentChanged)
    Q_PROPERTY(bool canLoadInstrument READ canLoadInstrument NOTIFY canLoadInstrumentChanged)
    // The file's read-only resolution knots in place of the width laws (`_instrument_profile.kind table`).
    Q_PROPERTY(bool resolutionTable READ resolutionTable NOTIFY resolutionTableChanged)
    Q_PROPERTY(edi_app::PeakTableListModel* peakTableRows READ peakTableRows CONSTANT)
    // The save dialog's name filters, one per instrument format edi writes.
    Q_PROPERTY(QStringList instrumentExportFilters READ instrumentExportFilters CONSTANT)
    Q_PROPERTY(edi_app::CategoryListModel* categories READ categories CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* instrument READ instrument CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* peak READ peak CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* peakAsymmetry READ peakAsymmetry CONSTANT)
    // `peak`'s fields by family, one sidebar row each (edi ADR-0017 §5): the pulse shape (`rise_*`, `decay_*`,
    // `storage_*`), the Gaussian broadening (`broad_gauss_*`), the Lorentzian (`broad_lorentz_*`), and any other
    // field.
    Q_PROPERTY(edi_app::ParameterListModel* peakBackToBack READ peakBackToBack CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* peakGaussian READ peakGaussian CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* peakLorentzian READ peakLorentzian CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* peakOther READ peakOther CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* absorption READ absorption CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* surfaceRoughness READ surfaceRoughness CONSTANT)
    Q_PROPERTY(edi_app::ParameterItem* scale READ scale NOTIFY scaleChanged)
    Q_PROPERTY(edi_app::BackgroundListModel* background READ background CONSTANT)
    Q_PROPERTY(edi_app::BackgroundTermListModel* backgroundTerms READ backgroundTerms CONSTANT)
    Q_PROPERTY(edi_app::ExcludedRegionListModel* excludedRegions READ excludedRegions CONSTANT)
    Q_PROPERTY(edi_app::ReflectionListModel* reflections READ reflections CONSTANT)
    Q_PROPERTY(edi_app::SingleCrystalReflectionModel* singleCrystalReflections READ singleCrystalReflections CONSTANT)
    Q_PROPERTY(edi_app::ParameterListModel* extinction READ extinction CONSTANT)
    Q_PROPERTY(edi_app::PrefOrientListModel* preferredOrientation READ preferredOrientation CONSTANT)
    Q_PROPERTY(edi_app::LinkedStructureListModel* linkedStructures READ linkedStructures CONSTANT)
    Q_PROPERTY(edi_app::MagneticReflectionListModel* magneticReflections READ magneticReflections CONSTANT)
    Q_PROPERTY(edi_app::ScatteringSourceViewModel* scatteringSource READ scatteringSource CONSTANT)
    Q_PROPERTY(edi_app::RangeViewModel* measuredRange READ measuredRange CONSTANT)
    Q_PROPERTY(edi_app::PatternModel* pattern READ pattern CONSTANT)
    Q_PROPERTY(edi_app::BlockText* text READ text CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

   public:
    enum SampleForm { Powder, SingleCrystal };
    Q_ENUM(SampleForm)
    enum BeamMode { ConstantWavelength, TimeOfFlight };
    Q_ENUM(BeamMode)
    enum RadiationProbe { Neutron, Xray };
    Q_ENUM(RadiationProbe)
    enum ScatteringType { Bragg, Total };
    Q_ENUM(ScatteringType)

    ExperimentViewModel(const SavedFile& saved, edi::Project& project, std::shared_ptr<edi::ExperimentBase> held,
                        ProjectEditor& editor, ParameterRegistry& registry, QObject* parent);

    QString name() const { return name_; }
    QString fitOutcome() const { return fit_outcome_; }
    void setFitOutcome(const QString& outcome);
    // The calculation grid of an experiment without measured data (edi::Edit::data_range): its start,
    // end and step; refused, with `lastError`, for one with data.
    Q_INVOKABLE void setRange(double start, double end, double step);
    // A powder's measured against calculated intensity, one point per data point with both finite (the Meas vs calc
    // chart, the owner, 2026-11-16): `calc`, `meas` and `su` lists of one length, and `low` and `high`, the range both
    // axes share; empty lists before a calculation. `scale` as the pattern chart's y scale: 0 linear, 1 square root,
    // 2 log; a point the scale cannot draw (a negative value, or zero on log) is left out.
    Q_INVOKABLE MeasCalcPlotPoints measCalcPoints(int scale = 0) const;
    void setName(const QString& name);
    SampleForm sampleForm() const;
    BeamMode beamMode() const;
    RadiationProbe radiationProbe() const;
    ScatteringType scatteringType() const;
    QString sampleFormToken() const;
    QString beamModeToken() const;
    QString radiationProbeToken() const;
    QString scatteringTypeToken() const;
    QString dimensionalityToken() const;
    QString polarisationToken() const;
    QString instrumentName() const;
    QString facility() const;
    QString facilityToken() const { return facility_token_; }
    QString instrumentToken() const { return instrument_token_; }
    bool descriptionEditable() const { return description_editable_; }
    OptionListModel* facilityOptions() const { return facility_options_; }
    OptionListModel* instrumentOptions() const { return instrument_options_; }
    void setFacility(const QString& facility);
    void setInstrument(const QString& instrument);
    OptionListModel* sampleFormOptions() const { return sample_form_options_; }
    OptionListModel* beamModeOptions() const { return beam_mode_options_; }
    OptionListModel* radiationProbeOptions() const { return radiation_probe_options_; }
    OptionListModel* scatteringTypeOptions() const { return scattering_type_options_; }
    OptionListModel* dimensionalityOptions() const { return dimensionality_options_; }
    OptionListModel* polarisationOptions() const { return polarisation_options_; }
    QString peakType() const { return peak_type_; }
    void setPeakType(const QString& token);
    OptionListModel* peakTypeOptions() const { return peak_type_options_; }
    QString widthModel() const { return width_model_; }
    void setWidthModel(const QString& token);
    OptionListModel* widthModelOptions() const { return width_model_options_; }
    OptionListModel* broadeningPhaseOptions() const { return broadening_phase_options_; }
    QString broadeningPhase() const { return broadening_phase_; }
    void setBroadeningPhase(const QString& structure);
    OptionListModel* sizeModelOptions() const { return size_model_options_; }
    OptionListModel* strainModelOptions() const { return strain_model_options_; }
    OptionListModel* crystalliteShapeOptions() const { return crystallite_shape_options_; }
    QString sizeModel() const { return size_model_; }
    QString strainModel() const { return strain_model_; }
    QString crystalliteShape() const { return crystallite_shape_; }
    OptionListModel* shapeAxisOptions() const { return shape_axis_options_; }
    OptionListModel* axialFormOptions() const { return axial_form_options_; }
    QString shapeAxis() const { return shape_axis_; }
    bool showsShapeAxis() const { return shows_shape_axis_; }
    QString shapeHint() const { return shape_hint_; }
    void setSizeModel(const QString& token) { selectBroadening("size_model", token); }
    void setStrainModel(const QString& token) { selectBroadening("strain_model", token); }
    void setCrystalliteShape(const QString& token) { selectBroadening("shape", token); }
    void setShapeAxis(const QString& token) { selectBroadening("shape_axis", token); }
    ParameterListModel* shapeFields() const { return shape_fields_; }
    ParameterListModel* broadeningFields() const { return broadening_fields_; }
    ParameterListModel* sizeCoefficients() const { return size_coefficients_; }
    ParameterListModel* strainCoefficients() const { return strain_coefficients_; }
    MicrostructureTableModel* microstructureTable() const { return microstructure_table_; }
    QList<MicrostructureLine> microstructureLines() const { return microstructure_lines_; }
    // A table row's selector: `item` (size_model, strain_model, shape, shape_axis) of `phase` set to `token`; the
    // refusal, empty when it was taken.
    Q_INVOKABLE QString selectMicrostructure(const QString& phase, const QString& item, const QString& token);
    QString absorptionType() const { return absorption_type_; }
    void setAbsorptionType(const QString& token);
    OptionListModel* absorptionTypeOptions() const { return absorption_type_options_; }
    QString surfaceRoughnessType() const { return surface_roughness_type_; }
    void setSurfaceRoughnessType(const QString& token);
    QString surfaceRoughnessRefusal() const { return surface_roughness_refusal_; }
    OptionListModel* surfaceRoughnessTypeOptions() const { return surface_roughness_type_options_; }
    QString extinctionType() const { return extinction_type_; }
    void setExtinctionType(const QString& token);
    OptionListModel* extinctionTypeOptions() const { return extinction_type_options_; }
    // Empty for a type without a mosaic spread.
    QString mosaicDistribution() const { return mosaic_distribution_; }
    void setMosaicDistribution(const QString& token);
    OptionListModel* mosaicDistributionOptions() const { return mosaic_distribution_options_; }
    double reflnsThresholdSigma() const { return reflns_threshold_sigma_; }
    void setReflnsThresholdSigma(double sigma);
    QString reflnsThresholdBasis() const { return reflns_threshold_basis_; }
    void setReflnsThresholdBasis(const QString& token);
    OptionListModel* reflnsThresholdBasisOptions() const { return reflns_threshold_basis_options_; }
    QString reflnsThresholdExpression() const { return reflns_threshold_expression_; }
    QString reflnsMerge() const { return reflns_merge_; }
    void setReflnsMerge(const QString& token);
    OptionListModel* reflnsMergeOptions() const { return reflns_merge_options_; }
    QString reflnsAbsences() const { return reflns_absences_; }
    void setReflnsAbsences(const QString& token);
    OptionListModel* reflnsAbsencesOptions() const { return reflns_absences_options_; }
    OptionListModel* excludedRegionAxisOptions() const { return excluded_region_axis_options_; }
    ReflectionAdmissionSummary reflectionAdmission() const { return reflection_admission_; }
    QStringList reflectionStatuses() const { return reflection_statuses_; }
    // A single crystal's reflection left out of the fit by its indices, or put back (one undo step).
    Q_INVOKABLE void toggleExcludedReflection(int h, int k, int l);
    // Whether exactly these indices are stored as left out (a tutorial's check).
    Q_INVOKABLE bool reflectionExcluded(int h, int k, int l) const;
    QString backgroundType() const { return background_type_; }
    void setBackgroundType(const QString& token);
    double backgroundOrigin() const { return background_origin_; }
    void setBackgroundOrigin(double origin);
    double backgroundXMin() const { return background_x_min_; }
    void setBackgroundXMin(double value);
    double backgroundXMax() const { return background_x_max_; }
    void setBackgroundXMax(double value);
    OptionListModel* backgroundTypeOptions() const { return background_type_options_; }
    QString backgroundEstimateMode() const { return estimate_.mode; }
    void setBackgroundEstimateMode(const QString& mode);
    OptionListModel* backgroundEstimateModes() const { return background_estimate_modes_; }
    OptionListModel* backgroundEstimateModels() const { return background_estimate_models_; }
    OptionListModel* backgroundEstimateMethods() const { return background_estimate_methods_; }
    QString backgroundEstimateMethod() const { return estimate_.method; }
    void setBackgroundEstimateMethod(const QString& method);
    double backgroundEstimateWidth() const { return estimate_.width; }
    void setBackgroundEstimateWidth(double width);
    double backgroundEstimateSmoothness() const { return estimate_.smoothness; }
    void setBackgroundEstimateSmoothness(double smoothness);
    int backgroundEstimatePoints() const { return estimate_.points; }
    double backgroundEstimateTolerance() const { return estimate_.tolerance; }
    static double estimateTolerance() { return edi::kDefaultBackgroundTolerance; }
    QString estimateModelChoice() const { return estimate_.model_choice; }
    QString estimateModelReason() const { return estimate_.model_reason; }
    void setBackgroundEstimatePoints(int points);
    void setBackgroundEstimateTolerance(double tolerance);
    QString backgroundEstimateUseModel() const { return estimate_.use_model; }
    void setBackgroundEstimateUseModel(const QString& useModel);
    QString estimateMethod() const { return estimate_.derived_method; }
    double estimateWidth() const { return estimate_.derived_width; }
    double estimateSmoothness() const { return estimate_.derived_smoothness; }
    int estimatePoints() const { settle_estimate_counts(); return estimate_.derived_points; }
    int backgroundEstimateMaxTerms() const { return estimate_.max_terms; }
    void setBackgroundEstimateMaxTerms(int maxTerms);
    int estimateTerms() const { settle_estimate_counts(); return estimate_.derived_terms; }
    QString estimateNote() const { settle_estimate_counts(); return estimate_.note; }
    double cutoffFwhm() const { return cutoff_fwhm_; }
    void setCutoffFwhm(double cutoff);
    QString linkedStructureId() const { return linked_structure_id_; }
    void setLinkedStructureId(const QString& id);
    double datasetWeight() const { return dataset_weight_; }
    void setDatasetWeight(double weight);
    bool calculationOnly() const { return calculation_only_; }
    bool canLoadData() const { return can_load_data_; }
    QString dataFile() const { return QString::fromStdString(experiment_.data_file); }
    QString instrumentFile() const { return instrument_file_; }
    bool holdsInstrument() const { return holds_instrument_; }
    bool canLoadInstrument() const { return can_load_instrument_; }
    bool resolutionTable() const { return resolution_table_; }
    PeakTableListModel* peakTableRows() const { return peak_table_rows_; }
    static QStringList instrumentExportFilters();
    // Load takes one bank of an instrument file (empty for a one-bank file), as one undoable step; Export writes
    // the instrument part in the format of the path's suffix. Each answers whether it did, else lastError says why.
    Q_INVOKABLE bool loadInstrumentFile(const QString& path, const QString& bank);
    Q_INVOKABLE bool exportInstrument(const QString& path);
    // Set by the project, which knows how the experiment was made.
    void setCanLoadData(bool can_load_data);
    CategoryListModel* categories() const { return categories_; }
    ParameterListModel* instrument() const { return instrument_; }
    ParameterListModel* peak() const { return peak_; }
    ParameterListModel* peakAsymmetry() const { return peak_asymmetry_; }
    ParameterListModel* peakBackToBack() const { return peak_families_[0]; }
    ParameterListModel* peakGaussian() const { return peak_families_[1]; }
    ParameterListModel* peakLorentzian() const { return peak_families_[2]; }
    ParameterListModel* peakOther() const { return peak_families_[3]; }
    ParameterListModel* absorption() const { return absorption_; }
    ParameterListModel* surfaceRoughness() const { return surface_roughness_; }
    ParameterListModel* extinction() const { return extinction_; }
    SingleCrystalReflectionModel* singleCrystalReflections() const { return single_crystal_reflections_; }
    ParameterItem* scale() const { return scale_; }
    BackgroundListModel* background() const { return background_; }
    BackgroundTermListModel* backgroundTerms() const { return background_terms_; }
    ExcludedRegionListModel* excludedRegions() const { return excluded_regions_; }
    ReflectionListModel* reflections() const { return reflections_; }
    PrefOrientListModel* preferredOrientation() const { return preferred_orientation_; }
    LinkedStructureListModel* linkedStructures() const { return linked_structures_; }
    MagneticReflectionListModel* magneticReflections() const { return magnetic_reflections_; }
    ScatteringSourceViewModel* scatteringSource() const { return scattering_source_; }
    RangeViewModel* measuredRange() const { return measured_range_; }
    PatternModel* pattern() const { return pattern_; }
    // The experiment's pattern as the chart draws it (edi ADR-0021 §1): immutable buffers, captured when
    // a calculation is published and when the experiment is first shown. On the d axis it is the d-spacing capture,
    // kept while a chart is on d; until there is one, the pattern on the experiment's own axis.
    // A single crystal's reflections as a pattern on Q or sinθ/λ, F² or F (edi::single_crystal_pattern), made again when
    // first asked for after the pattern changes.
    const edi::PatternSource& singleCrystalPattern(edi::PatternAxis axis, bool squared) const;
    // The pattern on `axis`: Q and sinθ/λ are converted from the d capture when first asked for after it changes.
    const edi::PatternSource& patternSource(edi::PatternAxis axis = edi::PatternAxis::Native) const {
        if (axis == edi::PatternAxis::Native || !d_source_) {
            return pattern_source_;
        }
        if (axis == edi::PatternAxis::DSpacing) {
            return *d_source_;
        }
        DerivedSource& derived = derived_[axis == edi::PatternAxis::Q ? 0 : 1];
        if (!derived.source || derived.revision != d_revision_ || derived.place != d_source_->experiment_place) {
            derived.source = edi::pattern_on_axis(*d_source_, axis);
            derived.revision = d_revision_;
            derived.place = d_source_->experiment_place;
        }
        return *derived.source;
    }
    void capturePattern(bool categories = true);
    // The sidebar's categories as the experiment holds them now (edi::experiment_categories).
    void syncCategories();
    // A running fit's pattern at one iteration: shown until the fit ends and the pattern is captured
    // again. A scan dataset's view brings its d-spacing capture too; a fit's frame does not, and the chart on d
    // keeps the last one until the fit's result is captured.
    void showPattern(edi::PatternSource source, std::optional<edi::PatternSource> d_source = std::nullopt,
                     const QJsonObject& work = {});
    // A chart's x axis: while one chart is on d, the pattern is captured on d as well.
    void setChartAxis(const QObject* chart, edi::PatternAxis axis);
    bool dSpacingWanted() const { return !d_charts_.isEmpty(); }
    // The colour of this experiment's pattern (edi::figure_colour) is the position of its place among a count: by
    // default its place among the project's experiments; a scan's template shows one dataset at a time and takes that
    // dataset's place among the scan's datasets, as the Project page lists them (setColourPlace). The positions are
    // its chart's style table's (edi::pattern_style_table): the experiments' or the datasets', then the structures'.
    std::size_t colourPlace() const { return colour_place_.value_or(place()); }
    std::size_t colourCount() const { return colour_place_ ? colour_count_ : project_.experiments.size(); }
    // The project's structures, whose ticks the pattern shows.
    std::size_t structureCount() const { return project_.structures.size(); }
    const std::vector<std::size_t>& colourPositions() const { return colour_positions_; }
    // Whether it shows one dataset of a scan, coloured as one of the scan's patterns (edi::pattern_set_colour).
    bool showsDataset() const { return colour_place_.has_value(); }
    void setColourPlace(std::optional<std::size_t> place, std::size_t count, std::vector<std::size_t> positions);
    // The structures' marks, whose magnetic and crystal parts the pattern colours (edi ADR-0084 §7).
    const std::vector<edi::StructureMark>& structureMarks() const { return structure_marks_; }
    void setStructureMarks(std::vector<edi::StructureMark> marks);
    /// Move within the same scan without reallocating its palette positions.
    void setDatasetColourPlace(std::size_t place);
    // An edit was admitted: what the pattern shows was calculated before it. The frame stays; the pattern
    // reports stale and the chart's source reports that it no longer describes the model, until the newest
    // request's publication captures the pattern again.
    void markPatternStale();
    // A parameter's slider is held (ProjectViewModel::adjusting): a pattern chart holds its y range while the
    // calculated curve stays inside it, and fits it once again when the slider is let go.
    bool adjusting() const { return adjusting_; }
    void setAdjusting(bool adjusting) {
        if (adjusting != adjusting_) {
            adjusting_ = adjusting;
            emit adjustingChanged();
        }
    }
    // Pattern charts showing this experiment's pattern register here while they are shown (on the page and the tab
    // the window shows): a followed scan file counts as drawn only while one is (edi ADR-0029).
    bool patternShown() const { return !shown_charts_.isEmpty(); }
#if EDI_UI_INSTRUMENTATION
    QString traceShownPatternView() const;
    const QJsonObject& tracePatternWork(edi::PatternAxis axis) const {
        return axis == edi::PatternAxis::Native || !d_source_ ? trace_pattern_work_ : trace_d_pattern_work_;
    }
    void clearTracePatternWork() {
        trace_pattern_work_ = {};
        trace_d_pattern_work_ = {};
    }
#endif
    void setChartShown(const QObject* chart, bool shown);
    // For a QML chart without a controller (Meas vs calc): a shown chart keeps a running fit publishing patterns.
    Q_INVOKABLE void showChart(QObject* chart, bool shown) { setChartShown(chart, shown); }
    // Each new pattern source has the next generation; a shown chart notes the one it drew, so a followed file's
    // receipt can tell that its own pattern reached the screen.
    std::uint64_t patternGeneration() const { return pattern_generation_; }
    std::uint64_t presentedGeneration() const { return presented_generation_; }
    // A chart drew the current pattern (the Meas vs calc chart calls it from QML), so a followed fit moves on.
    Q_INVOKABLE void notePresented() { presented_generation_ = pattern_generation_; }
    BlockText* text() const { return text_; }
    QString lastError() const { return last_error_; }

    const edi::ExperimentBase* experiment() const { return &experiment_; }
    // Whether the experiment still has the type this model was made for. Its options and families follow the type,
    // so an experiment whose type a text apply changed gets a new model, as one retyped on its page gets a new
    // experiment.
    bool madeForType() const;
    void sync();
    // sync() for a shown dataset or point, which changes values only: the categories are listed again only when the
    // measured data's point count changed (ADR-0102 rule 2).
    void syncValues();
#if EDI_UI_INSTRUMENTATION
    // The UI trace (ui_probe.hpp): the experiment's place in the project, to read its data there.
    std::size_t tracePlace() const { return place(); }
#endif
    // The estimate settings and what they derive, re-read: after an edit (sync) and after a calculation, which
    // changes the calculated pattern use_model reads.
    void syncEstimate();

   signals:
    void calculationOnlyChanged();
    void instrumentFileChanged();
    void holdsInstrumentChanged();
    void canLoadInstrumentChanged();
    void resolutionTableChanged();
    // An instrument file written, at `path` (in a browser, the in-memory copy it downloaded).
    void instrumentExported(const QString& path);
    // What loading an instrument file converted (a MAUD asymmetry), for the messages list.
    void information(const QString& text);
    void nameChanged();
    void canLoadDataChanged();
    void fitOutcomeChanged();
    void peakTypeChanged();
    void widthModelChanged();
    void broadeningPhaseChanged();
    void sizeModelChanged();
    void strainModelChanged();
    void crystalliteShapeChanged();
    void shapeAxisChanged();
    void showsShapeAxisChanged();
    void shapeHintChanged();
    void microstructureLinesChanged();
    void absorptionTypeChanged();
    void surfaceRoughnessTypeChanged();
    void surfaceRoughnessRefusalChanged();
    void facilityTokenChanged();
    void instrumentTokenChanged();
    void descriptionEditableChanged();
    void extinctionTypeChanged();
    void mosaicDistributionChanged();
    void reflnsThresholdSigmaChanged();
    void reflnsThresholdBasisChanged();
    void reflnsThresholdExpressionChanged();
    void reflnsMergeChanged();
    void reflnsAbsencesChanged();
    void reflectionAdmissionChanged();
    void reflectionStatusesChanged();
    void backgroundTypeChanged();
    void backgroundEstimateModeChanged();
    void backgroundEstimateMethodChanged();
    void backgroundEstimateWidthChanged();
    void backgroundEstimateSmoothnessChanged();
    void backgroundEstimatePointsChanged();
    void backgroundEstimateMaxTermsChanged();
    void estimateTermsChanged();
    void backgroundEstimateToleranceChanged();
    void estimateModelChoiceChanged();
    void estimateModelReasonChanged();
    void backgroundEstimateUseModelChanged();
    void estimateMethodChanged();
    void estimateWidthChanged();
    void estimateSmoothnessChanged();
    void estimatePointsChanged();
    void estimateNoteChanged();
    void backgroundOriginChanged();
    void backgroundXMinChanged();
    void backgroundXMaxChanged();
    void cutoffFwhmChanged();
    void linkedStructureIdChanged();
    void datasetWeightChanged();
    void scaleChanged();
    void lastErrorChanged();
    void patternSourceChanged();
    // Another experiment's or a structure's position in the palette changed (setColourPlace).
    void colourPositionsChanged();
    void patternWentStale();
    void adjustingChanged();
    void patternShownChanged();

   private:
    struct DescriptionNotifications {
        QString facility_token;
        QString instrument_token;
        bool editable = false;
    };
    DescriptionNotifications description_notifications_;
    quint64 notification_publication_ = 0;
    edi::Category category(const char* id) const;
    void setLastError(const QString& error);
    // The experiment's place in the project.
    std::size_t place() const;

    edi::Project& project_;
    // Held while this exists, as StructureViewModel holds its structure.
    std::shared_ptr<edi::ExperimentBase> held_;
    edi::ExperimentBase& experiment_;
    bool calculation_only_ = experiment_.calculation_only;
    const edi::ExperimentType made_for_;
    QSet<const QObject*> shown_charts_;
    QSet<const QObject*> d_charts_;
    std::uint64_t pattern_generation_ = 0;
    bool adjusting_ = false;
    bool values_only_ = false;  // within syncValues()
    int listed_points_ = -1;    // the measured points syncCategories last listed
    std::optional<std::size_t> colour_place_;
    std::size_t colour_count_ = 0;
    std::vector<std::size_t> colour_positions_;
    std::vector<edi::StructureMark> structure_marks_;
    std::uint64_t presented_generation_ = 0;
    ProjectEditor& editor_;
    bool can_load_data_ = false;
    QString instrument_file_;
    QString width_model_;
    bool holds_instrument_ = false;
    bool can_load_instrument_ = false;
    bool resolution_table_ = false;
    PeakTableListModel* peak_table_rows_;
    ParameterRegistry& registry_;
    QString name_, peak_type_, absorption_type_, background_type_, linked_structure_id_, last_error_, fit_outcome_;
    double background_origin_ = qQNaN(), background_x_min_ = qQNaN(), background_x_max_ = qQNaN();
    double cutoff_fwhm_ = 0.0, dataset_weight_ = 1.0;
    OptionListModel* sample_form_options_;
    OptionListModel* beam_mode_options_;
    OptionListModel* radiation_probe_options_;
    OptionListModel* scattering_type_options_;
    OptionListModel* dimensionality_options_;
    OptionListModel* polarisation_options_;
    OptionListModel* peak_type_options_;
    OptionListModel* width_model_options_;
    OptionListModel* broadening_phase_options_;
    OptionListModel* size_model_options_;
    OptionListModel* strain_model_options_;
    OptionListModel* crystallite_shape_options_;
    OptionListModel* shape_axis_options_;
    OptionListModel* axial_form_options_;
    OptionListModel* absorption_type_options_;
    OptionListModel* surface_roughness_type_options_;
    OptionListModel* facility_options_;
    OptionListModel* instrument_options_;
    QString facility_token_, instrument_token_;
    bool description_editable_ = false;
    void sync_description();
    OptionListModel* extinction_type_options_;
    OptionListModel* mosaic_distribution_options_;
    QString extinction_type_, mosaic_distribution_;
    QString surface_roughness_type_, surface_roughness_refusal_;
    OptionListModel* reflns_threshold_basis_options_;
    double reflns_threshold_sigma_ = qQNaN();
    QString reflns_threshold_basis_, reflns_threshold_expression_;
    OptionListModel* reflns_merge_options_;
    OptionListModel* reflns_absences_options_;
    OptionListModel* excluded_region_axis_options_;
    QString reflns_merge_, reflns_absences_;
    ReflectionAdmissionSummary reflection_admission_;
    QStringList reflection_statuses_;
    void syncAdmission();
    OptionListModel* background_type_options_;
    OptionListModel* background_estimate_methods_;
    OptionListModel* background_estimate_modes_;
    OptionListModel* background_estimate_models_;
    // What the estimate settings read now, compared at each sync; NaN never equals itself, so equal() compares them.
    struct EstimateSettings {
        QString mode, method, derived_method, note;
        double width = qQNaN(), smoothness = qQNaN(), tolerance = qQNaN(), derived_width = qQNaN(),
               derived_smoothness = qQNaN();
        int points = 0, derived_points = 0, max_terms = 0, derived_terms = 0;
        QString use_model = QStringLiteral("auto"), model_choice, model_reason;
    };
    // The counts a blank anchor points or most terms field shows run the estimate itself, on the shown data: worked out
    // at a sync only while something listens for them, else when next read (ADR-0102 rule 1). Everything an estimate
    // derives is worked out off the GUI thread on a copy of the experiment (ADR-0102 rule 3, ADR-0110): on a long
    // pattern one estimate takes minutes. The declared settings change at once; the derived values when ready.
    struct EstimateDerived {
        QString method, note, model_choice, model_reason;
        double width = qQNaN(), smoothness = qQNaN();
        int points = 0, terms = 0;
    };
    mutable EstimateSettings estimate_;
    mutable bool estimate_counts_owed_ = false;
    mutable quint64 estimate_request_ = 0;
    EstimateSettings declared_estimate_settings() const;
    static EstimateDerived derive_estimate(const edi::ExperimentBase& experiment, bool counts);
    void requestEstimate(bool counts) const;
    void publishEstimate(const EstimateDerived& derived, bool counts);
    void settle_estimate_counts() const;
    CategoryListModel* categories_;
    ParameterListModel* instrument_;
    ParameterListModel* peak_;
    ParameterListModel* peak_asymmetry_;
    ParameterListModel* peak_families_[4] = {};
    QString broadening_phase_;
    QString size_model_;
    QString strain_model_;
    QString crystallite_shape_;
    QString shape_axis_;
    bool shows_shape_axis_ = false;
    QString shape_hint_;
    ParameterListModel* shape_fields_ = nullptr;
    ParameterListModel* broadening_fields_ = nullptr;
    ParameterListModel* size_coefficients_ = nullptr;
    ParameterListModel* strain_coefficients_ = nullptr;
    MicrostructureTableModel* microstructure_table_ = nullptr;
    QList<MicrostructureLine> microstructure_lines_;
    // One field list per phase and kind ("size", "strain"), kept while the line shows so its fields keep their items.
    std::map<std::pair<std::string, std::string>, ParameterListModel*> line_fields_;
    const edi::SampleBroadening* phase_broadening(const std::string& phase) const;
    const edi::MicrostructureShape* phase_shape(const std::string& phase) const;
    const edi::Structure* structure_named(const std::string& phase) const;
    std::vector<edi::CategoryField> line_fields(const std::string& phase, const std::string& kind) const;
    void syncMicrostructureLines();
    // The shown phase's row, null when the experiment links no structure with one.
    edi::SampleBroadening* broadening_row() const;
    edi::MicrostructureShape* shape_row() const;
    void selectBroadening(const char* item, const QString& token);
    void syncBroadening();
    ParameterListModel* absorption_;
    ParameterListModel* surface_roughness_;
    ParameterListModel* extinction_;
    ParameterItem* scale_ = nullptr;
    BackgroundListModel* background_;
    BackgroundTermListModel* background_terms_;
    ExcludedRegionListModel* excluded_regions_;
    ReflectionListModel* reflections_;
    SingleCrystalReflectionModel* single_crystal_reflections_;
    PrefOrientListModel* preferred_orientation_;
    LinkedStructureListModel* linked_structures_;
    MagneticReflectionListModel* magnetic_reflections_;
    ScatteringSourceViewModel* scattering_source_;
    RangeViewModel* measured_range_;
    PatternModel* pattern_;
    edi::PatternSource pattern_source_;
    std::optional<edi::PatternSource> d_source_;
#if EDI_UI_INSTRUMENTATION
    QJsonObject trace_pattern_work_;
    QJsonObject trace_d_pattern_work_;
#endif
    // d_source_ on the Q and sinθ/λ axes, made from the d capture of revision `revision` (patternSource).
    struct DerivedSource {
        std::optional<edi::PatternSource> source;
        quint64 revision = 0;
        std::size_t place = 0;
    };
    mutable std::array<DerivedSource, 2> derived_;
    // singleCrystalPattern's, by axis (Q, sinθ/λ) and quantity (F², F), each made at pattern generation `revision`.
    mutable std::array<DerivedSource, 4> single_crystal_patterns_;
    // Each reflection's nuclear share of F² (edi::single_crystal_nuclear_share), made once per pattern generation.
    mutable std::vector<double> nuclear_share_;
    mutable std::optional<quint64> nuclear_share_revision_;
    quint64 d_revision_ = 0;  // counts the d captures
    BlockText* text_;
};

}  // namespace edi_app

#endif  // EDI_APP_EXPERIMENT_VIEW_MODEL_HPP
