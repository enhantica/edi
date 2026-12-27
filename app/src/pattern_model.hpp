// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_PATTERN_MODEL_HPP
#define EDI_APP_PATTERN_MODEL_HPP

#include <QAbstractListModel>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <cstdint>

#include "edi/data_load.hpp"
#include "edi/model.hpp"

namespace edi_app {

// Whether the 2θ offset puts a measured angle outside 0° to 180°: such a point takes no part in the calculation or the
// fit (the owner, 2026-11-19).
bool outside_two_theta(const edi::ExperimentBase& experiment, double angle);

// A measured point's position as its file writes it, trailing zeros included. One no text file gives (converted, generated,
// or read from a binary file) has twelve digits, and as many more as keep it apart from the points beside it.
QString position_text(const edi::PdDataBase& data, std::size_t row);

// The experiment's measured range: the data axis summarised, the step the nominal (max - min) / (n - 1)
// the original shows as "inc", and the smallest and largest step between neighbouring points, for "inc" to
// show a range when the steps differ (edi ADR-0017 §6).
class RangeViewModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to an experiment")
    Q_PROPERTY(double minimum READ minimum NOTIFY minimumChanged)
    Q_PROPERTY(double maximum READ maximum NOTIFY maximumChanged)
    Q_PROPERTY(double step READ step NOTIFY stepChanged)
    Q_PROPERTY(double stepMinimum READ stepMinimum NOTIFY stepMinimumChanged)
    Q_PROPERTY(double stepMaximum READ stepMaximum NOTIFY stepMaximumChanged)
    Q_PROPERTY(int points READ points NOTIFY pointsChanged)
    Q_PROPERTY(int unmeasured READ unmeasured NOTIFY unmeasuredChanged)  // of the points, those no fit takes as not measured
    // The longest text of its positions as the data table writes them (position_text), so the column holds them all.
    Q_PROPERTY(QString longestPosition READ longestPosition NOTIFY longestPositionChanged)
    // The longest text of its measured intensities, and of their s.u., in the six digits a cell shows.
    Q_PROPERTY(QString longestIntensity READ longestIntensity NOTIFY longestIntensityChanged)
    Q_PROPERTY(QString longestUncertainty READ longestUncertainty NOTIFY longestUncertaintyChanged)

   public:
    RangeViewModel(const edi::ExperimentBase& experiment, QObject* parent);
    double minimum() const { return minimum_; }
    double maximum() const { return maximum_; }
    double step() const { return step_; }
    double stepMinimum() const { return step_minimum_; }
    double stepMaximum() const { return step_maximum_; }
    int points() const { return points_; }
    int unmeasured() const { return unmeasured_; }
    QString longestPosition() const { return longest_position_; }
    QString longestIntensity() const { return longest_intensity_; }
    QString longestUncertainty() const { return longest_uncertainty_; }
    void sync();

   signals:
    void minimumChanged();
    void maximumChanged();
    void stepChanged();
    void stepMinimumChanged();
    void stepMaximumChanged();
    void pointsChanged();
    void unmeasuredChanged();
    void longestPositionChanged();
    void longestIntensityChanged();
    void longestUncertaintyChanged();

   private:
    const edi::ExperimentBase& experiment_;
    double minimum_ = 0.0, maximum_ = 0.0, step_ = 0.0, step_minimum_ = 0.0, step_maximum_ = 0.0;
    int points_ = 0, unmeasured_ = 0;
    QString longest_position_;
    QString longest_intensity_;
    QString longest_uncertainty_;
};

// The experiment's pattern: the data axis and intensities exactly as the core holds them, the
// calculated one after each coalesced recalculation. Roles `x`,
// `intensityMeas`, `intensityMeasSu`, `intensityCalc`, and `componentIntensities`: each structure's calculated curve above
// the background at the point, in the order of `componentNames` (the structures' names).
class PatternModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to an experiment")
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(double xMin READ xMin NOTIFY xMinChanged)
    Q_PROPERTY(double xMax READ xMax NOTIFY xMaxChanged)
    Q_PROPERTY(AxisKind axisKind READ axisKind NOTIFY axisKindChanged)
    Q_PROPERTY(QString calculationError READ calculationError NOTIFY calculationErrorChanged)
    Q_PROPERTY(bool stale READ stale NOTIFY staleChanged)
    Q_PROPERTY(QStringList componentNames READ componentNames NOTIFY componentNamesChanged)

   public:
    enum AxisKind { TwoTheta, TimeOfFlight };
    Q_ENUM(AxisKind)
    enum Role { XRole = Qt::UserRole + 1, IntensityMeasRole, IntensityMeasSuRole, IntensityCalcRole, DSpacingRole, IntensityBkgRole, CalcStatusRole, ResidualRole, ComponentIntensitiesRole, PositionTextRole, UnmeasuredRole, OutsideAxisRole };

    PatternModel(const edi::ExperimentBase& experiment, QObject* parent);
    int count() const { return count_; }
    double xMin() const { return x_min_; }
    double xMax() const { return x_max_; }
    AxisKind axisKind() const { return axis_kind_; }
    QString calculationError() const { return calculation_error_; }
    bool stale() const { return stale_; }
    std::size_t calculatedPointCount() const noexcept { return published_calc_.size(); }
    QStringList componentNames() const { return component_names_; }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // The model changed and a recalculation is queued.
    void markStale();
    // A recalculation finished: the calculated intensities (or the refusal) are the core's now. Only
    // what changed signals: an experiment whose data and intensities are unchanged emits nothing.
    void calculated(const QString& error);
    // Why a pattern without a data node is empty, empty when that is no fault (its file is downloaded later).
    void setMissingData(const QString& reason);

   signals:
    void countChanged();
    void xMinChanged();
    void xMaxChanged();
    void axisKindChanged();
    void calculationErrorChanged();
    void staleChanged();
    void componentNamesChanged();

   private:
    void readAxis();
    const edi::ExperimentBase& experiment_;
    int count_ = 0;
    double x_min_ = 0.0, x_max_ = 0.0;
    AxisKind axis_kind_ = TwoTheta;
    QString calculation_error_, missing_data_;
    bool stale_ = true;
    std::vector<double> published_d_, published_bkg_, published_residual_;
    std::vector<std::string> published_status_;
    std::vector<edi::PointExclusion> exclusions_;  // of the data `data_written_` names, without the excluded regions
    std::vector<double> published_calc_;  // the intensities the views were last told about
    std::vector<double> published_components_;  // row-major, one value per point and structure
    QStringList component_names_;
    std::uint64_t data_written_ = 0;  // PdDataBase::written of the data the views were last told about
};

}  // namespace edi_app

#endif  // EDI_APP_PATTERN_MODEL_HPP
