// SPDX-License-Identifier: BSD-3-Clause
#include "pattern_model.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "edi/data_load.hpp"
#include "edi/report.hpp"

namespace edi_app {

// ---- RangeViewModel -----------------------------------------------------------------------------

QString position_text(const edi::PdDataBase& data, std::size_t row) {
    const std::vector<double>& axis = data.axis();
    const double value = axis[row];
    if (data.axis_text && data.axis_text->size() == axis.size()) {
        const QString text = QString::fromStdString((*data.axis_text)[row]);
        bool number = false;
        if (text.toDouble(&number) == value && number) return text;
    }
    if (!std::isfinite(value)) return {};
    // Twelve digits show no arithmetic noise; more only where two neighbouring points would read alike.
    const auto same = [&](std::size_t other, int digits) {
        return axis[other] != value && QString::number(axis[other], 'g', digits) == QString::number(value, 'g', digits);
    };
    int digits = 12;
    while (digits < 17 && ((row > 0 && same(row - 1, digits)) || (row + 1 < axis.size() && same(row + 1, digits)))) ++digits;
    return QString::number(value, 'g', digits);
}

RangeViewModel::RangeViewModel(const edi::ExperimentBase& experiment, QObject* parent)
    : QObject(parent), experiment_(experiment) {
    sync();
}

void RangeViewModel::sync() {
    double minimum = 0.0, maximum = 0.0, step = 0.0, step_minimum = 0.0, step_maximum = 0.0;
    int points = 0, unmeasured = 0;
    QString longest, longest_intensity, longest_uncertainty;
    if (experiment_.data.has_value()) {
        try {
            const std::vector<double>& axis = experiment_.data->axis();
            points = static_cast<int>(axis.size());
            unmeasured = static_cast<int>(edi::unmeasured_points(experiment_));
            if (!axis.empty()) {
                minimum = *std::min_element(axis.begin(), axis.end());
                maximum = *std::max_element(axis.begin(), axis.end());
            }
            for (std::size_t row = 0; row < axis.size(); ++row)
                if (const QString text = position_text(*experiment_.data, row); text.size() > longest.size()) longest = text;
            const auto longest_input = [](const std::vector<double>& values) {
                QString text;
                for (const double value : values)
                    if (const QString each = std::isfinite(value) ? QString::fromStdString(edi::input_number(value)) : QString(); each.size() > text.size()) text = each;
                return text;
            };
            longest_intensity = longest_input(experiment_.data->intensity_meas);
            longest_uncertainty = longest_input(experiment_.data->intensity_meas_su);
            step = points > 1 ? (maximum - minimum) / (points - 1) : 0.0;
            // The steps between neighbouring points, in axis order.
            std::vector<double> sorted(axis);
            std::sort(sorted.begin(), sorted.end());
            for (std::size_t i = 1; i < sorted.size(); ++i) {
                const double gap = sorted[i] - sorted[i - 1];
                step_minimum = i == 1 ? gap : std::min(step_minimum, gap);
                step_maximum = i == 1 ? gap : std::max(step_maximum, gap);
            }
        } catch (const std::exception&) {
            points = unmeasured = 0;  // no single engaged axis: nothing to summarise (the pattern names why)
        }
    }
    const auto update = [this](auto& member, const auto& value, void (RangeViewModel::*signal)()) {
        if (member != value) {
            member = value;
            emit(this->*signal)();
        }
    };
    update(minimum_, minimum, &RangeViewModel::minimumChanged);
    update(maximum_, maximum, &RangeViewModel::maximumChanged);
    update(step_, step, &RangeViewModel::stepChanged);
    update(step_minimum_, step_minimum, &RangeViewModel::stepMinimumChanged);
    update(step_maximum_, step_maximum, &RangeViewModel::stepMaximumChanged);
    update(points_, points, &RangeViewModel::pointsChanged);
    update(unmeasured_, unmeasured, &RangeViewModel::unmeasuredChanged);
    update(longest_position_, longest, &RangeViewModel::longestPositionChanged);
    update(longest_intensity_, longest_intensity, &RangeViewModel::longestIntensityChanged);
    update(longest_uncertainty_, longest_uncertainty, &RangeViewModel::longestUncertaintyChanged);
}

bool outside_two_theta(const edi::ExperimentBase& experiment, double angle) {
    if (experiment.effective_beam_mode() != edi::BeamModeEnum::CONSTANT_WAVELENGTH) return false;
    const auto& offset = experiment.instrument.calib_twotheta_offset;
    const double corrected = angle - (offset ? offset->value.get() : 0.0);
    return !(corrected > 0.0 && corrected < 180.0);
}

// ---- PatternModel -------------------------------------------------------------------------------

PatternModel::PatternModel(const edi::ExperimentBase& experiment, QObject* parent)
    : QAbstractListModel(parent), experiment_(experiment) {
    readAxis();
}

void PatternModel::readAxis() {
    count_ = 0;
    x_min_ = x_max_ = 0.0;
    const std::uint64_t written = experiment_.data.has_value() ? experiment_.data->written.value() : 0;
    if (written != data_written_) exclusions_.clear();
    data_written_ = written;
    if (experiment_.reflections.has_value()) {
        return;  // a single crystal has reflections, not a pattern: nothing for this model to hold
    }
    if (!experiment_.data.has_value()) {
        calculation_error_ = missing_data_;
        return;
    }
    try {
        const std::vector<double>& axis = experiment_.data->axis();
        count_ = static_cast<int>(axis.size());
        if (!axis.empty()) {
            x_min_ = *std::min_element(axis.begin(), axis.end());
            x_max_ = *std::max_element(axis.begin(), axis.end());
        }
        axis_kind_ = experiment_.data->two_theta.has_value() ? TwoTheta : TimeOfFlight;
        if (exclusions_.size() != axis.size())
            exclusions_ = edi::point_exclusions(axis, experiment_.data->intensity_meas_su.get());
    } catch (const std::exception& refusal) {
        calculation_error_ = QString::fromUtf8(refusal.what());
    }
}

int PatternModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count_; }

QVariant PatternModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= count_ || !experiment_.data.has_value()) {
        return {};
    }
    const edi::PdDataBase& data = *experiment_.data;
    const auto at = [row = static_cast<std::size_t>(index.row())](const std::vector<double>& values) -> QVariant {
        return row < values.size() ? QVariant(values[row]) : QVariant();
    };
    switch (role) {
        case XRole: return at(data.axis());
        case PositionTextRole: return position_text(data, static_cast<std::size_t>(index.row()));
        case IntensityMeasRole: return at(data.intensity_meas);
        case IntensityMeasSuRole: return at(data.intensity_meas_su);
        case IntensityCalcRole: return at(published_calc_);  // gated when published (calculated())
        case DSpacingRole: return at(published_d_);
        case IntensityBkgRole: return at(published_bkg_);
        case ResidualRole: return at(published_residual_);
        case ComponentIntensitiesRole: {
            const auto structures = static_cast<std::size_t>(component_names_.size());
            const auto row = static_cast<std::size_t>(index.row());
            QList<double> values;
            if (structures > 0 && published_components_.size() >= (row + 1) * structures) {
                for (std::size_t k = 0; k < structures; ++k) {
                    values.append(published_components_[row * structures + k]);
                }
            }
            return QVariant::fromValue(values);
        }
        case CalcStatusRole:
            return static_cast<std::size_t>(index.row()) < published_status_.size()
                       ? QVariant(QString::fromStdString(published_status_[static_cast<std::size_t>(index.row())])) : QVariant();
        case UnmeasuredRole:
            return static_cast<std::size_t>(index.row()) < exclusions_.size() &&
                   exclusions_[static_cast<std::size_t>(index.row())].unmeasured;
        case OutsideAxisRole:
            return static_cast<std::size_t>(index.row()) < data.axis().size() &&
                   outside_two_theta(experiment_, data.axis()[static_cast<std::size_t>(index.row())]);
        default: return {};
    }
}

QHash<int, QByteArray> PatternModel::roleNames() const {
    return {{XRole, "x"},
            {PositionTextRole, "positionText"},
            {IntensityMeasRole, "intensityMeas"},
            {IntensityMeasSuRole, "intensityMeasSu"},
            {IntensityCalcRole, "intensityCalc"},
            {DSpacingRole, "dSpacing"},
            {IntensityBkgRole, "intensityBkg"},
            {CalcStatusRole, "calcStatus"},
            {UnmeasuredRole, "unmeasured"},
            {OutsideAxisRole, "outsideAxis"},
            {ResidualRole, "residual"},
            {ComponentIntensitiesRole, "componentIntensities"}};
}

void PatternModel::markStale() {
    if (!stale_) {
        stale_ = true;
        emit staleChanged();
    }
}

void PatternModel::setMissingData(const QString& reason) {
    if (missing_data_ == reason) return;
    missing_data_ = reason;
    if (experiment_.data || experiment_.reflections || calculation_error_ == reason) return;
    calculation_error_ = reason;
    emit calculationErrorChanged();
}

void PatternModel::calculated(const QString& error) {
    const QString previous_error = calculation_error_;
    const int previous_count = count_;
    const double previous_min = x_min_, previous_max = x_max_;
    const AxisKind previous_kind = axis_kind_;
    const std::uint64_t previous_data = data_written_;
    calculation_error_.clear();
    readAxis();  // names an axis problem itself; otherwise the recalculation's refusal applies
    if (calculation_error_.isEmpty()) {
        calculation_error_ = error;
    }
    static const std::vector<double> kNone;
    // Only a calculation that describes the experiment as it is now.
    const std::vector<double>& calc = experiment_.data.has_value() && experiment_.computed_current()
                                          ? experiment_.data->intensity_calc.values()
                                          : kNone;
    // Published before the views are told, since they read it back (data()).
    const bool calc_changed = calc != published_calc_;
    published_calc_ = calc;
    const edi::PdDataBase* current = experiment_.data.has_value() && experiment_.computed_current()
                                       ? &*experiment_.data : nullptr;
    const auto d = current ? current->d_spacing.values() : std::vector<double>();
    const auto bkg = current ? current->intensity_bkg.values() : std::vector<double>();
    const auto residual = current ? current->residual.values() : std::vector<double>();
    const auto status = current ? current->calc_status.values() : std::vector<std::string>();
    const auto components = current ? current->component_intensities_net.values() : std::vector<double>();
    QStringList names;
    if (current != nullptr) {
        for (const std::string& name : current->component_order.values()) {
            names.append(QString::fromStdString(name));
        }
    }
    const bool names_changed = names != component_names_;
    const bool fields_changed = d != published_d_ || bkg != published_bkg_ || residual != published_residual_ ||
                                status != published_status_ || components != published_components_ || names_changed;
    published_components_ = components;
    component_names_ = names;
    published_d_ = d;
    published_bkg_ = bkg;
    published_residual_ = residual;
    published_status_ = status;
    if (count_ != previous_count) {
        beginResetModel();  // only when the number of points changed (a load), never on an edit
        endResetModel();
        emit countChanged();
    } else if (count_ > 0 && data_written_ != previous_data) {
        // Other data of the same length (a scan's next dataset): every role, the measured ones included. No reset, so
        // a table keeps its place.
        emit dataChanged(index(0), index(count_ - 1));
    } else if (count_ > 0 && (calc_changed || fields_changed)) {
        emit dataChanged(index(0), index(count_ - 1), {IntensityCalcRole, DSpacingRole, IntensityBkgRole, CalcStatusRole, ResidualRole, ComponentIntensitiesRole, OutsideAxisRole});
    }
    if (names_changed) {
        emit componentNamesChanged();
    }
    if (x_min_ != previous_min) {
        emit xMinChanged();
    }
    if (x_max_ != previous_max) {
        emit xMaxChanged();
    }
    if (axis_kind_ != previous_kind) {
        emit axisKindChanged();
    }
    if (calculation_error_ != previous_error) {
        emit calculationErrorChanged();
    }
    if (stale_) {
        stale_ = false;
        emit staleChanged();
    }
}

}  // namespace edi_app
