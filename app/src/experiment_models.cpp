// SPDX-License-Identifier: BSD-3-Clause
#include "experiment_models.hpp"
#include "label_case.hpp"
#include <string_view>

#include <array>
#include <cmath>

#include <QVariantMap>
#include <QtNumeric>
#include <algorithm>
#include <exception>
#include <optional>

#include "edi/data_load.hpp"
#include "edi/display.hpp"
#include "edi/edits.hpp"
#include "edi/row_entry.hpp"
#include "edi/selectors.hpp"
#include "parameter_item.hpp"
#include "parameter_registry.hpp"
#include "project_editor.hpp"
#include "background_input.hpp"
#include <QPointer>

namespace edi_app {

// ---- ParameterListModel -------------------------------------------------------------------------

ParameterListModel::ParameterListModel(Fields fields, ParameterRegistry& registry, QObject* parent)
    : RowTableModel({"parameter", "name", "displayName", "shortName", "displayUnits", "usedByProfile"}, parent),
      fields_(std::move(fields)),
      registry_(registry) {
    sync();
}

void ParameterListModel::sync() {
    QList<Row> rows;
    int used_count = 0;
    for (const edi::CategoryField& field : fields_()) {
        used_count += field.used_by_profile ? 1 : 0;
        const edi::ParameterSpec* spec = field.parameter->spec;
        const ParameterItem* item = registry_.find(field.parameter);
        rows.append({field.parameter,
                     {parameter_role(registry_, field.parameter), QString::fromStdString(field.name),
                      spec != nullptr ? label_case(QString::fromStdString(edi::shown_label(edi::uid_of(*spec)))) : QString::fromStdString(field.name),
                      item != nullptr ? item->shortName() : QString::fromStdString(field.name),
                      item != nullptr && (item->isCoefficient() || !item->variant().isEmpty()) ? item->displayUnits()
                      : spec != nullptr ? QString::fromStdString(edi::units_label(edi::uid_of(*spec))) : QString(),
                      field.used_by_profile}});
    }
    setTableRows(rows);
    if (used_count != used_count_) {
        used_count_ = used_count;
        emit usedCountChanged();
    }
}

ParameterItem* ParameterListModel::parameterNamed(const QString& name) const {
    for (int row = 0; row < count(); ++row) {
        if (get(row, QStringLiteral("name")).toString() == name) {
            return qobject_cast<ParameterItem*>(get(row, QStringLiteral("parameter")).value<QObject*>());
        }
    }
    return nullptr;
}

PeakTableListModel::PeakTableListModel(const edi::ExperimentBase& experiment, QObject* parent)
    : RowTableModel({"position", "gaussianFwhm", "gaussianVariance", "lorentzianFwhm", "riseAlpha", "decayBeta",
                     "centreShift"}, parent),
      experiment_(experiment) {}

void PeakTableListModel::sync() {
    using Knot = edi::PeakTableRow;
    const bool tof = experiment_.effective_beam_mode() == edi::BeamModeEnum::TIME_OF_FLIGHT;
    const std::array fields{tof ? &Knot::d_spacing : &Knot::two_theta, &Knot::broad_gauss_fwhm,
                            &Knot::broad_gauss_variance, &Knot::broad_lorentz_fwhm, &Knot::rise_alpha,
                            &Knot::decay_beta, &Knot::centre_shift};
    const std::array tags{tof ? "instrument_profile_table.d_spacing" : "instrument_profile_table.two_theta", "instrument_profile_table.broad_gauss_fwhm",
                          "instrument_profile_table.broad_gauss_variance", "instrument_profile_table.broad_lorentz_fwhm", "instrument_profile_table.rise_alpha",
                          "instrument_profile_table.decay_beta", "instrument_profile_table.centre_shift"};
    std::array<bool, fields.size()> shown{true};
    QList<Row> rows;
    for (const auto& knot : experiment_.peak_table) {
        QList<QVariant> values;
        for (std::size_t column = 0; column < fields.size(); ++column) {
            const double value = ((*knot).*fields[column]).get();
            values.append(value);
            shown[column] = shown[column] || value != 0.0;
        }
        rows.append({knot.get(), std::move(values)});
    }
    QStringList columns;
    for (std::size_t column = 0; column < tags.size(); ++column) {
        if (shown[column]) {
            columns.append(QString::fromLatin1(tags[column]));
        }
    }
    const QPointer<PeakTableListModel> self(this);
    setTableRows(rows);
    if (self && columns_ != columns) {
        columns_ = std::move(columns);
        emit columnsChanged();
    }
}

// ---- BackgroundListModel ------------------------------------------------------------------------

BackgroundListModel::BackgroundListModel(edi::ExperimentBase& experiment, ProjectEditor& editor,
                                         ParameterRegistry& registry, QObject* parent)
    : RowTableModel({"id", "position", "intensity"}, parent), experiment_(experiment), editor_(editor), registry_(registry) {
    sync();
}

void BackgroundListModel::sync() {
    QList<Row> rows;
    for (const auto& point : experiment_.background) {
        rows.append({point.get(), {QString::fromStdString(point->id.value()), point->position.get(), parameter_role(registry_, &point->intensity)}});
    }
    setTableRows(rows);
}

bool BackgroundListModel::setId(int row, const QString& id) {
    auto* point = const_cast<edi::LineSegment*>(static_cast<const edi::LineSegment*>(keyAt(row)));
    if (!point) return false;
    try { return editor_.rename_background_point(experiment_, *point, id.toStdString()).isEmpty(); }
    catch (...) { return false; }
}
bool BackgroundListModel::setPosition(int row, double position) {
    auto* point = const_cast<edi::LineSegment*>(static_cast<const edi::LineSegment*>(keyAt(row)));
    if (!point) return false;
    edi::BackgroundPointInput input;
    input.action = edi::BackgroundPointInput::Action::Update; input.id = point->id.value();
    input.position = position; input.intensity = point->intensity.value.get(); input.free = point->intensity.free.get();
    return applyDefined(input).applied;
}
QString BackgroundListModel::append() {
    const QPointer<BackgroundListModel> self(this);
    try {
        const BackgroundEditOutcome outcome = applyDefined(background_append_input(experiment_));
        return outcome.applied ? QString() : outcome.message;
    }
    catch (...) {
        if (!self) return {};
        const QString message = tr("A background point could not be added");
        if (operation_error_ != message) { operation_error_ = message; emit operationErrorChanged(); }
        return message;
    }
}
BackgroundEditOutcome BackgroundListModel::changeDefined(const QString& operation, const QString& id, double position, double intensity, bool free) {
    std::optional<edi::BackgroundPointInput> input;
    try { input = background_input(operation, id, position, intensity, free, false); }
    catch (...) { return {false, false, tr("The background input is invalid or exceeds its admitted capacity")}; }
    return applyDefined(*input);
}
BackgroundEditOutcome BackgroundListModel::applyDefined(const edi::BackgroundPointInput& input) {
    const QPointer<BackgroundListModel> self(this);
    ProjectEditor::BackgroundOutcome result;
    try { result = editor_.edit_background_point(experiment_, input); }
    catch (...) { result.message = tr("The background input is invalid or exceeds its admitted capacity"); }
    const BackgroundEditOutcome outcome{result.applied, result.published, result.message};
    if (self && operation_error_ != result.message) { operation_error_ = result.message; emit operationErrorChanged(); }
    return outcome;
}
QString BackgroundListModel::remove(int row) {
    auto* point = static_cast<const edi::LineSegment*>(keyAt(row));
    if (!point) return {};
    edi::BackgroundPointInput input;
    input.action = edi::BackgroundPointInput::Action::Remove; input.id = point->id.value();
    const BackgroundEditOutcome outcome = applyDefined(input);
    return outcome.applied ? QString() : outcome.message;
}

BackgroundTermListModel::BackgroundTermListModel(edi::ExperimentBase& experiment, ProjectEditor& editor,
                                                 ParameterRegistry& registry, QObject* parent)
    : RowTableModel({"id", "order", "coef"}, parent), experiment_(experiment), editor_(editor), registry_(registry) {
    sync();
}

void BackgroundTermListModel::sync() {
    QList<Row> rows;
    for (const auto& term : experiment_.background_terms) {
        rows.append({term.get(), {QString::fromStdString(term->id.value()), term->order.get(), parameter_role(registry_, &term->coef)}});
    }
    setTableRows(rows);
}

bool BackgroundTermListModel::setId(int row, const QString& id) {
    auto* term = const_cast<edi::PolynomialTerm*>(static_cast<const edi::PolynomialTerm*>(keyAt(row)));
    return term != nullptr &&
           editor_.apply_background_edit(experiment_, edi::Edit::background_id(*term, id.toStdString()), true).isEmpty();
}

bool BackgroundTermListModel::setOrder(int row, int order) {
    auto* term = const_cast<edi::PolynomialTerm*>(static_cast<const edi::PolynomialTerm*>(keyAt(row)));
    edi::ExperimentBase& experiment = experiment_;
    return term != nullptr &&
           editor_.apply_background_edit(experiment, edi::Edit::background_term_order(experiment, *term, order), false)
               .isEmpty();
}

QString BackgroundTermListModel::append() {
    edi::ExperimentBase& experiment = experiment_;
    return editor_.apply_background_edit(experiment, edi::Edit::append_background_term(experiment), true);
}

QString BackgroundTermListModel::remove(int row) {
    if (keyAt(row) == nullptr) {
        return {};
    }
    edi::ExperimentBase& experiment = experiment_;
    return editor_.apply_background_edit(experiment, edi::Edit::erase(experiment.background_terms, static_cast<std::size_t>(row)),
                                  true);
}

// ---- ExcludedRegionListModel --------------------------------------------------------------------

ExcludedRegionListModel::ExcludedRegionListModel(edi::ExperimentBase& experiment, ProjectEditor& editor,
                                                 QObject* parent)
    : EntryTableModel({"id", "start", "end", "axis"}, parent), experiment_(experiment), editor_(editor) {
    connect(this, &EntryTableModel::entriesChanged, this, [this] { editor_.rows_waiting_changed(); });
    sync();
}

ReflectionListModel::ReflectionListModel(const edi::ExperimentBase& experiment, QObject* parent)
    : RowTableModel({"hkl", "dSpacing", "position", "fSquaredCalc", "fMPerpSquaredCalc", "fSquaredTotalCalc",
                     "fSquaredMeas", "fSquaredMeasSu", "sizeLvol", "sizeLarea", "strain"},
                    parent),
      experiment_(experiment) {
    sync();
}

void ReflectionListModel::sync() {
    // The calculation's reflections while a save writes them, else those the file carried (edi::experiment_categories).
    QList<Row> rows;
    bool magnetic = false;
    if (edi::detail::writes_calculation(experiment_)) {
        const edi::PowderReflnDataBase& refln = experiment_.refln;
        const auto& m_perp = refln.f_m_perp_squared_calc;
        const auto& total = refln.f_squared_total_calc;
        magnetic = m_perp.size() == refln.size() && total.size() == refln.size() && refln.size() > 0;
        // crysta writes these two only when some row has a value (edi ADR-0114).
        const bool meas = refln.f_squared_meas.size() == refln.size();
        const bool meas_su = refln.f_squared_meas_su.size() == refln.size();
        const auto at = [&refln](const auto& column, std::size_t i) {
            return column.size() == refln.size() ? column[i] : qQNaN();
        };
        for (std::size_t i = 0; i < refln.size(); ++i) {
            const QString hkl = QStringLiteral("%1 %2 %3").arg(refln.index_h[i]).arg(refln.index_k[i]).arg(refln.index_l[i]);
            rows.append({reinterpret_cast<const void*>(i + 1),
                         {hkl, refln.d_spacing[i], refln.position[i], refln.f_squared_calc[i],
                          magnetic ? m_perp[i] : qQNaN(), magnetic ? total[i] : qQNaN(),
                          meas ? refln.f_squared_meas[i] : qQNaN(), meas_su ? refln.f_squared_meas_su[i] : qQNaN(),
                          at(refln.size_lvol, i), at(refln.size_larea, i), at(refln.strain, i)}});
        }
    } else if (const auto& loop = experiment_.carried_reflections; loop.has_value()) {
        const auto column = [&loop](const char* name) {
            const auto found = std::find(loop->columns.begin(), loop->columns.end(), name);
            return found == loop->columns.end() ? -1 : static_cast<int>(found - loop->columns.begin());
        };
        const int h = column("index_h"), k = column("index_k"), l = column("index_l"), d = column("d_spacing"),
                  f2 = column("f_squared_calc"), m2 = column("f_m_perp_squared_calc"),
                  total = column("f_squared_total_calc"), meas = column("f_squared_meas"),
                  meas_su = column("f_squared_meas_su"), lvol = column("size_lvol"), larea = column("size_larea"),
                  strain = column("strain");
        magnetic = m2 >= 0;
        const int position = column("two_theta") >= 0 ? column("two_theta") : column("time_of_flight");
        for (std::size_t i = 0; i < loop->rows.size(); ++i) {
            const std::vector<std::string>& cells = loop->rows[i];
            const auto text = [&cells](int at) {
                return at >= 0 && at < static_cast<int>(cells.size()) ? QString::fromStdString(cells[static_cast<std::size_t>(at)]) : QString();
            };
            const auto number = [&text](int at) {
                bool ok = false;
                const double value = text(at).toDouble(&ok);
                return ok ? value : qQNaN();
            };
            rows.append({reinterpret_cast<const void*>(i + 1),
                         {QStringList{text(h), text(k), text(l)}.join(QLatin1Char(' ')), number(d), number(position),
                          number(f2), number(m2), number(total), number(meas), number(meas_su), number(lvol),
                          number(larea), number(strain)}});
        }
    }
    setTableRows(rows);
    if (magnetic != magnetic_) {
        magnetic_ = magnetic;
        emit magneticChanged();
    }
    // Which columns hold a value in some row (a `.` reads as NaN).
    const auto any = [&rows](int role) {
        return std::any_of(rows.begin(), rows.end(), [role](const Row& row) {
            return !std::isnan(row.values.at(role).toDouble());
        });
    };
    const bool extracted = any(6);
    const bool extracted_su = any(7);
    const bool calculated = any(3);
    const bool sized = any(8) || any(9) || any(10);
    if (sized != sized_) {
        sized_ = sized;
        emit sizedChanged();
    }
    if (extracted != extracted_) {
        extracted_ = extracted;
        emit extractedChanged();
    }
    if (extracted_su != extracted_su_) {
        extracted_su_ = extracted_su;
        emit extractedSuChanged();
    }
    if (calculated != calculated_) {
        calculated_ = calculated;
        emit calculatedChanged();
    }
}

namespace {

// Equal for a change signal: NaN equals NaN, so a value still not calculated is no change.
bool same(double a, double b) { return a == b || (std::isnan(a) && std::isnan(b)); }
bool same(const QList<double>& a, const QList<double>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](double x, double y) { return same(x, y); });
}
template <typename T>
bool same(const T& a, const T& b) {
    return a == b;
}

// The reflection table's columns, in the order the delegates read them.
const QStringList kSingleCrystalReflectionRoles{"h",        "k",        "l",          "dSpacing", "sinThetaOverLambda",
                                                "intensityMeas", "intensityMeasSu", "intensityCalc", "residual",
                                                "wavelength", "fitUse", "status", "reason"};
}  // namespace

SingleCrystalReflectionModel::SingleCrystalReflectionModel(const edi::ExperimentBase& experiment,
                                                           const edi::Project& project, QObject* parent)
    : RowTableModel(kSingleCrystalReflectionRoles, parent),
      experiment_(experiment),
      project_(project) {
    sync();
}

void SingleCrystalReflectionModel::sortBy(const QString& role) {
    if (!kSingleCrystalReflectionRoles.contains(role)) {
        return;
    }
    const bool ascending = role == sort_role_ ? !sort_ascending_ : true;
    if (ascending != sort_ascending_) {
        sort_ascending_ = ascending;
        emit sortAscendingChanged();
    }
    if (role != sort_role_) {
        sort_role_ = role;
        emit sortRoleChanged();
    }
    publish();
}

void SingleCrystalReflectionModel::publish() {
    QList<Row> rows = file_rows_;
    const qsizetype column = kSingleCrystalReflectionRoles.indexOf(sort_role_);
    if (column >= 0) {
        const bool ascending = sort_ascending_;
        std::stable_sort(rows.begin(), rows.end(), [column, ascending](const Row& a, const Row& b) {
            const double x = a.values.at(column).toDouble();
            const double y = b.values.at(column).toDouble();
            if (std::isnan(x) || std::isnan(y)) {
                return !std::isnan(x) && std::isnan(y);
            }
            return ascending ? x < y : y < x;
        });
    }
    setTableRows(rows);
}

void SingleCrystalReflectionModel::sync() {
    frame_.reset();
    status_.clear();
    reason_.clear();
    std::size_t index = project_.experiments.size();
    for (std::size_t i = 0; i < project_.experiments.size(); ++i) {
        if (project_.experiments[i].get() == &experiment_) {
            index = i;
        }
    }
    try {
        if (const auto admission = edi::reflection_admission(project_, index)) {
            status_ = admission->status;
            reason_ = admission->reason;
        }
    } catch (const std::exception&) {
        status_.clear();  // a project crysta cannot take yet: the cutoff alone decides, as before
        reason_.clear();
    }
    refresh();
}

void SingleCrystalReflectionModel::syncChart() {
    frame_.reset();
    refresh(false);
}

void SingleCrystalReflectionModel::showFrame(std::shared_ptr<const std::vector<double>> calculated) {
    frame_ = std::move(calculated);
    refresh();
}

QVariant SingleCrystalReflectionModel::fileValue(qsizetype row, const QString& role) const {
    const auto column=kSingleCrystalReflectionRoles.indexOf(role);
    if(row<0 || row>=file_rows_.size() || column<0 || column>=file_rows_.at(row).values.size())return {};
    return file_rows_.at(row).values.at(column);
}

namespace {

struct AmplitudePoints {
    QList<double> calculated;
    QList<double> measured;
    QList<double> measured_su;
    double high = 0.0;
};

// The F view, by the Xtal ADDREF convention (as cctbx's f_sq_as_f_xtal_3_7): F = √F² for F² > 0 and 0 otherwise,
// so a weak or negative reflection stays on the chart, and σ(F) = σ(F²) / (F + √(F² + σ(F²))), which is
// σ(F²) / 2F for a strong reflection and √σ(F²) at F = 0 rather than growing without bound.
AmplitudePoints amplitude_points(const QList<double>& calculated, const QList<double>& measured,
                                 const QList<double>& su) {
    QList<double> calculated_f;
    QList<double> measured_f;
    QList<double> measured_f_su;
    double high_f = 0.0;
    for (qsizetype i = 0; i < measured.size(); ++i) {
        const double calc_f = std::isfinite(calculated[i]) ? std::sqrt(std::max(calculated[i], 0.0)) : qQNaN();
        const double meas_f = std::isfinite(measured[i]) ? std::sqrt(std::max(measured[i], 0.0)) : qQNaN();
        const double su_f = std::isfinite(meas_f) && su[i] > 0.0 ? su[i] / (meas_f + std::sqrt(meas_f * meas_f + su[i]))
                                                                 : qQNaN();
        calculated_f.append(calc_f);
        measured_f.append(meas_f);
        measured_f_su.append(su_f);
        for (const double end : {meas_f + su_f, calc_f}) {
            if (std::isfinite(end)) {
                high_f = std::max(high_f, end);
            }
        }
    }
    return {calculated_f, measured_f, measured_f_su, high_f};
}

// The smallest and the largest reflection wavelength, NaN without one.
std::pair<double, double> wavelength_range(const edi::ExperimentBase& experiment) {
    double wavelength_low = qQNaN();
    double wavelength_high = qQNaN();
    if (const auto& reflections = experiment.reflections; reflections.has_value()) {
        for (const double wavelength : reflections->wavelength.get()) {
            if (std::isfinite(wavelength)) {
                wavelength_low = std::isnan(wavelength_low) ? wavelength : std::min(wavelength_low, wavelength);
                wavelength_high = std::isnan(wavelength_high) ? wavelength : std::max(wavelength_high, wavelength);
            }
        }
    }
    return {wavelength_low, wavelength_high};
}

// The table row of one measured reflection; `value` is its calculated F², NaN when nothing current is calculated.
RowTableModel::Row measured_row(const edi::ReflnDataBase& reflections, std::size_t i, double value, bool current,
                                char status, const QString& reason) {
    const double meas = reflections.intensity_meas[i];
    const double sigma = reflections.intensity_meas_su[i];
    const double residual = current && sigma > 0.0 ? (meas - value) / sigma : qQNaN();
    const auto column = [current, i](const edi::ComputedColumn<double>& values) {
        return current && i < values.size() ? values[i] : qQNaN();
    };
    return {reinterpret_cast<const void*>(i + 1),
            {reflections.index_h[i], reflections.index_k[i], reflections.index_l[i], column(reflections.d_spacing),
             column(reflections.sin_theta_over_lambda), meas, sigma, value, residual,
             i < reflections.wavelength.size() ? reflections.wavelength[i] : qQNaN(), status == 'o' ? 1.0 : 0.0,
             QString(QChar::fromLatin1(status)), reason}};
}

}  // namespace

// What one refresh gathers: the table's rows, and the chart's points with the range of their F².
struct SingleCrystalReflectionModel::Points {
    QList<Row> rows;
    QList<double> calculated;
    QList<double> measured;
    QList<double> su;
    QList<bool> used;
    double low = qInf();
    double high = -qInf();
    bool shown = false;
    QList<double> positions;
    double position_high = 0.0;
    bool simulated = false;
};

// The measured reflections, with the rows of the table only when `table` is set.
void SingleCrystalReflectionModel::addMeasured(Points& points, const std::optional<double>& cutoff, bool table) const {
    if (const auto& reflections = experiment_.reflections; reflections.has_value() && reflections->rectangular()) {
        // A fit's frame shows its own F²calc; the rest of the computed columns are the model's, as they were.
        const std::vector<double>& calc = frame_ ? *frame_ : reflections->intensity_calc.values();
        const bool current = calc.size() == reflections->size() && (frame_ || experiment_.computed_current());
        for (std::size_t i = 0; i < reflections->size(); ++i) {
            const double meas = reflections->intensity_meas[i];
            const double sigma = reflections->intensity_meas_su[i];
            const double value = current ? calc[i] : qQNaN();
            // crysta's admission (exclusions, absences, merging and the cutoff on the merged F²) when it could be
            // taken; else the cutoff on the row's own F².
            const char status = i < status_.size() ? status_[i] : (!cutoff.has_value() || meas > *cutoff * sigma ? 'o' : '<');
            const bool fitted = status == 'o';
            const QString reason = i < reason_.size() ? QString::fromStdString(reason_[i])
                                   : fitted          ? QStringLiteral("used")
                                                     : QStringLiteral("below_cutoff");
            points.used.append(fitted);
            // The table's rows (and their columns that only the table shows) are built only when the table is: a held
            // slider's step draws the chart alone (edi ADR-0070).
            if (table) {
                points.rows.append(measured_row(*reflections, i, value, current, status, reason));
            }
            points.calculated.append(value);
            points.measured.append(meas);
            points.su.append(sigma);
            for (const double end : {meas - sigma, meas + sigma, value}) {
                if (std::isfinite(end)) {
                    points.low = std::min(points.low, end);
                    points.high = std::max(points.high, end);
                }
            }
        }
        points.shown = current;
    }
}

// Without measured reflections, the ones the calculation generated up to the resolution limit: F²calc against
// sin(θ)/λ, as nothing measured can be plotted against it.
void SingleCrystalReflectionModel::addGenerated(Points& points, bool table) const {
    if (const auto& reflections = experiment_.reflections; reflections.has_value() && reflections->size() == 0) {
        const std::vector<double>& calc = frame_ ? *frame_ : reflections->intensity_calc.values();
        const std::size_t n = reflections->generated_index_h.size();
        points.simulated = n > 0 && calc.size() == n && reflections->generated_index_k.size() == n &&
                           reflections->generated_index_l.size() == n &&
                           reflections->sin_theta_over_lambda.size() == n &&
                           (frame_ || experiment_.computed_current());
        const bool spacings = reflections->d_spacing.size() == n;
        for (std::size_t i = 0; points.simulated && i < n; ++i) {
            const double value = calc[i];
            const double position = reflections->sin_theta_over_lambda[i];
            if (table) {
                points.rows.append({reinterpret_cast<const void*>(i + 1),
                                    {reflections->generated_index_h[i], reflections->generated_index_k[i],
                                     reflections->generated_index_l[i], spacings ? reflections->d_spacing[i] : qQNaN(),
                                     position, qQNaN(), qQNaN(), value, qQNaN(), qQNaN(), 1.0, QStringLiteral("o"),
                                     QStringLiteral("used")}});
            }
            points.calculated.append(value);
            points.measured.append(qQNaN());
            points.su.append(qQNaN());
            points.used.append(true);
            points.positions.append(position);
            if (std::isfinite(position)) {
                points.position_high = std::max(points.position_high, position);
            }
            if (std::isfinite(value)) {
                points.low = std::min(points.low, value);
                points.high = std::max(points.high, value);
            }
        }
        points.shown = points.simulated;
    }
}

void SingleCrystalReflectionModel::refresh(bool table) {
    Points points;
    // The fit's cutoff (`_refine_ls.threshold_sigma`): a reflection is fitted when F² > n su(F²), as crysta selects
    // them; every one without a cutoff.
    const std::optional<double> cutoff = project_.refine_ls_threshold_sigma;
    addMeasured(points, cutoff, table);
    addGenerated(points, table);
    if (table) {
        file_rows_ = points.rows;
        publish();
    }
    if (!(points.high > points.low)) {
        points.low = 0.0;
        points.high = 1.0;
    }
    const auto [calculated_f, measured_f, measured_f_su, high_f] =
        amplitude_points(points.calculated, points.measured, points.su);
    const auto [wavelength_low, wavelength_high] = wavelength_range(experiment_);
    // Each property notifies only when it changed, NaN equal to NaN; the chart then redraws once.
    const double pad = (points.high - points.low) * 0.05;
    bool changed = false;
    const auto update = [this, &changed](auto& member, const auto& value, void (SingleCrystalReflectionModel::*signal)()) {
        if (!same(member, value)) {
            member = value;
            changed = true;
            emit(this->*signal)();
        }
    };
    update(calculated_f_, calculated_f, &SingleCrystalReflectionModel::calculatedFChanged);
    update(measured_f_, measured_f, &SingleCrystalReflectionModel::measuredFChanged);
    update(measured_f_su_, measured_f_su, &SingleCrystalReflectionModel::measuredFSuChanged);
    update(low_f_, 0.0, &SingleCrystalReflectionModel::lowFChanged);
    update(high_f_, high_f > 0.0 ? high_f * 1.05 : 1.0, &SingleCrystalReflectionModel::highFChanged);
    update(calculated_, points.calculated, &SingleCrystalReflectionModel::calculatedChanged);
    update(measured_, points.measured, &SingleCrystalReflectionModel::measuredChanged);
    update(measured_su_, points.su, &SingleCrystalReflectionModel::measuredSuChanged);
    update(used_, points.used, &SingleCrystalReflectionModel::usedChanged);
    update(fit_cutoff_, cutoff.value_or(qQNaN()), &SingleCrystalReflectionModel::fitCutoffChanged);
    update(low_, std::min(0.0, points.low - pad), &SingleCrystalReflectionModel::lowChanged);
    update(high_, points.high + pad, &SingleCrystalReflectionModel::highChanged);
    update(calculated_shown_, points.shown, &SingleCrystalReflectionModel::calculatedShownChanged);
    update(wavelength_low_, wavelength_low, &SingleCrystalReflectionModel::wavelengthLowChanged);
    update(wavelength_high_, wavelength_high, &SingleCrystalReflectionModel::wavelengthHighChanged);
    update(positions_, points.positions, &SingleCrystalReflectionModel::positionsChanged);
    update(position_high_, points.position_high > 0.0 ? points.position_high * 1.05 : 1.0,
           &SingleCrystalReflectionModel::positionHighChanged);
    update(simulated_, points.simulated, &SingleCrystalReflectionModel::simulatedChanged);
    if (changed) {
        emit pointsChanged();
    }
}

QString SingleCrystalReflectionModel::hoverText(int row, bool squared) const {
    const auto& reflections = experiment_.reflections;
    if (simulated_ && reflections.has_value()) {
        if (row < 0 || static_cast<std::size_t>(row) >= reflections->generated_index_h.size()) {
            return {};
        }
        const auto at = static_cast<qsizetype>(row);
        const double calc = squared ? calculated_.value(at, qQNaN()) : calculated_f_.value(at, qQNaN());
        QStringList lines;
        for (const std::string& line : edi::reflection_hover_lines(
                 reflections->generated_index_h[static_cast<std::size_t>(row)],
                 reflections->generated_index_k[static_cast<std::size_t>(row)],
                 reflections->generated_index_l[static_cast<std::size_t>(row)], qQNaN(), qQNaN(), calc, squared, project_.su_rule)) {
            lines.append(QString::fromStdString(line));
        }
        return lines.join(QStringLiteral("<br>"));
    }
    if (!reflections.has_value() || !reflections->rectangular() || row < 0 ||
        static_cast<std::size_t>(row) >= reflections->size()) {
        return {};
    }
    const auto at = static_cast<qsizetype>(row);
    const double meas = squared ? measured_.value(at, qQNaN()) : measured_f_.value(at, qQNaN());
    const double su = squared ? measured_su_.value(at, qQNaN()) : measured_f_su_.value(at, qQNaN());
    const double calc = squared ? calculated_.value(at, qQNaN()) : calculated_f_.value(at, qQNaN());
    QStringList lines;
    const auto index = static_cast<std::size_t>(row);
    for (const std::string& line : edi::reflection_hover_lines(reflections->index_h[index], reflections->index_k[index],
                                                               reflections->index_l[index], meas, su, calc, squared,
                                                               project_.su_rule)) {
        lines.append(QString::fromStdString(line));
    }
    if (const QString left_out = leftOutText(index); !left_out.isEmpty()) lines.append(left_out);
    return lines.join(QStringLiteral("<br>"));
}

// From the admission: an exclusion or an absence is named as such; only one below the fit's cutoff names the cutoff, and
// only when there is one.
QString SingleCrystalReflectionModel::leftOutText(std::size_t row) const {
    const auto at = static_cast<qsizetype>(row);
    if (at >= used_.size() || used_.at(at)) return {};
    const std::string reason = row < reason_.size() ? reason_[row] : std::string("below_cutoff");
    if (reason == "excluded_indices") return QStringLiteral("left out of the fit: excluded by its indices");
    if (reason == "excluded_range") return QStringLiteral("left out of the fit: in an excluded range");
    if (reason == "absent") return QStringLiteral("left out of the fit: a systematic absence");
    if (std::isnan(fit_cutoff_)) return QStringLiteral("left out of the fit");
    return QStringLiteral("left out of the fit: F² at most %1 s.u.")
        .arg(QString::fromStdString(edi::shown_text("refine_ls.threshold_sigma", fit_cutoff_)));
}

void ExcludedRegionListModel::sync() {
    QList<Row> rows;
    for (const auto& region : experiment_.excluded_regions) {
        rows.append({region.get(), {QString::fromStdString(region->id.value()), region->first.get(), region->second.get(),
                                    QString::fromStdString(region->axis.value())}});
    }
    showRows(rows);
}

bool ExcludedRegionListModel::setId(int row, const QString& id) {
    if (!stored(row)) return false;
    auto* region = const_cast<edi::ExcludedRegion*>(static_cast<const edi::ExcludedRegion*>(keyAt(row)));
    return region != nullptr && editor_.apply(edi::Edit::excluded_region_id(*region, id.toStdString()), true).isEmpty();
}

bool ExcludedRegionListModel::setStart(int row, double start) {
    edi::ExperimentBase& experiment = experiment_;
    if (!stored(row)) return false;
    return editor_.apply_creation_control(edi::Edit::excluded_region_bound(experiment, static_cast<std::size_t>(row), false, start), false,
               {ProjectEditor::CreationAction::Kind::ExclusionStart, keyAt(row), {}, {}, start}).isEmpty();
}

bool ExcludedRegionListModel::setEnd(int row, double end) {
    edi::ExperimentBase& experiment = experiment_;
    if (!stored(row)) return false;
    return editor_.apply_creation_control(edi::Edit::excluded_region_bound(experiment, static_cast<std::size_t>(row), true, end), false,
               {ProjectEditor::CreationAction::Kind::ExclusionEnd, keyAt(row), {}, {}, end}).isEmpty();
}

QString ExcludedRegionListModel::append() {
    edi::ExperimentBase& experiment = experiment_;
    double at = experiment.excluded_regions.empty() ? 0.0 : experiment.excluded_regions.back()->second.get();
    // A powder's new region starts with no width at the end of the measured range, so typing either bound first leaves
    // data to calculate: from the previous region's end, typing its far end excluded every remaining point and the
    // change was undone.
    if (!experiment.reflections && experiment.data &&
        experiment.data->two_theta.has_value() != experiment.data->time_of_flight.has_value()) {
        const std::vector<double>& axis = experiment.data->axis();
        if (!axis.empty()) at = *std::max_element(axis.begin(), axis.end());
    }
    // A single crystal's region is in d (or sin(theta)/lambda, chosen in its row); a powder's on its pattern's axis.
    return editor_.apply_creation_control(experiment.reflections ? edi::Edit::append_excluded_region(experiment, at, at, "d_spacing")
                                                          : edi::Edit::append_excluded_region(experiment, at, at),
                                   false, {ProjectEditor::CreationAction::Kind::ExclusionAppend, &experiment});
}

QString ExcludedRegionListModel::estimate() {
    edi::ExperimentBase& experiment = experiment_;
    const std::vector<edi::DetectedRegion> found = edi::detect_excluded_regions(experiment);
    if (found.empty())
        return experiment.effective_beam_mode() == edi::BeamModeEnum::TIME_OF_FLIGHT
                   ? tr("No noisy ends or unmeasured points found in the time-of-flight data")
                   : tr("No direct beam at the lowest angles and no unmeasured points found");
    // The detected regions not already held, appended together as one edit: one publication and one Undo step.
    std::vector<std::pair<double, double>> fresh;
    for (const edi::DetectedRegion& region : found) {
        bool held = region.unmeasured;  // left out as it is
        for (const auto& existing : experiment.excluded_regions)
            held = held || (existing->first.get() == region.start && existing->second.get() == region.end);
        if (!held) fresh.emplace_back(region.start, region.end);
    }
    if (fresh.empty())
        return found.size() > 1 ? tr("The detected regions are already excluded") : tr("The detected region is already excluded");
    return editor_.apply_creation_control(edi::Edit::append_excluded_regions(experiment, std::move(fresh)), false,
                                          {ProjectEditor::CreationAction::Kind::ExclusionAppend, &experiment});
}

bool ExcludedRegionListModel::setAxis(int row, const QString& axis) {
    edi::ExperimentBase& experiment = experiment_;
    if (!stored(row)) return false;
    return editor_.apply(edi::Edit::excluded_region_axis(experiment, static_cast<std::size_t>(row), axis.toStdString()), true)
        .isEmpty();
}

QString ExcludedRegionListModel::remove(int row) {
    edi::ExperimentBase& experiment = experiment_;
    if (stored(row)) {
        return editor_.apply_creation_control(edi::Edit::erase_excluded_region(experiment, static_cast<std::size_t>(row)), false,
            {ProjectEditor::CreationAction::Kind::ExclusionRemove,keyAt(row)});
    }
    dropRow(row);  // a waiting one
    return {};
}

bool ExcludedRegionListModel::direct() const { return editor_.control_prepared(); }

QList<QVariant> ExcludedRegionListModel::newRow() {
    // The next free number, as a region added without an id has it.
    std::size_t number = experiment_.excluded_regions.size() + 1;
    const auto taken = [&](std::size_t at) {
        const QString id = QString::number(at);
        for (int row = 0; row < count(); ++row)
            if (text(row, QStringLiteral("id")) == id) return true;
        return false;
    };
    while (taken(number)) ++number;
    // A single crystal's region is in d (or sin(theta)/lambda, chosen in its row); a powder's on its pattern's axis.
    return {QString::number(number), QString(), QString(), experiment_.reflections ? QStringLiteral("d_spacing") : QString()};
}

bool ExcludedRegionListModel::filled(const QList<QVariant>& values) const {
    return std::all_of(values.begin(), values.begin() + 3, [](const QVariant& value) { return !value.toString().isEmpty(); });
}

QVariant ExcludedRegionListModel::valueOf(const QString& role, const QString& text) const {
    const QString typed = text.trimmed();
    if (role != QLatin1String("start") && role != QLatin1String("end")) return typed;
    bool read = false;
    const double value = typed.toDouble(&read);
    return read ? QVariant(value) : QVariant(typed);
}

QString ExcludedRegionListModel::applyRow(const void* key, const QList<QVariant>& values) {
    if (values.at(0).toString().isEmpty()) return tr("the region needs an ID");
    for (const int column : {1, 2}) {
        const QString what = column == 1 ? tr("start") : tr("end");
        if (values.at(column).toString().isEmpty()) return tr("the region needs its %1").arg(what);
        if (values.at(column).typeId() != QMetaType::Double) return tr("the %1, %2, is not a number").arg(what, values.at(column).toString());
    }
    std::optional<std::size_t> row;
    for (std::size_t at = 0; at < experiment_.excluded_regions.size(); ++at)
        if (experiment_.excluded_regions[at].get() == key) row = at;
    if (key != nullptr && !row) return {};
    const double start = values.at(1).toDouble(), end = values.at(2).toDouble();
    if (const std::string problem = edi::excluded_region_problem(experiment_, row, start, end); !problem.empty()) return QString::fromStdString(problem);
    try {
        edi::ExcludedRegion region(start, end);
        region.id = values.at(0).toString().toStdString();
        region.axis = values.at(3).toString().toStdString();
        return editor_.apply(edi::Edit::excluded_region_row(experiment_, row, region), true);
    } catch (const std::exception& refusal) {
        return QString::fromUtf8(refusal.what());
    }
}

// ---- PrefOrientListModel ------------------------------------------------------------------------

// ---- LinkedStructureListModel --------------------------------------------------------------------

std::string link_refusal(const edi::Project& project, const edi::ExperimentBase& experiment,
                         const std::string& structure_id) {
    const std::string key = edi::datablock_key(structure_id, "structure");
    const auto named = [&key](const auto& structure) { return edi::datablock_key(structure->name, "structure") == key; };
    const auto found = std::find_if(project.structures.begin(), project.structures.end(), named);
    if (found == project.structures.end()) return {};
    const auto of_structure = [&key](const auto& link) {
        return edi::datablock_key(link->structure_id, "structure") == key;
    };
    const auto& links = experiment.linked_structures;
    const bool linked = std::any_of(links.begin(), links.end(), of_structure);
    const bool enabled = std::any_of(links.begin(), links.end(),
                                     [&](const auto& link) { return of_structure(link) && link->enabled.get(); });
    const auto at = std::find_if(project.experiments.begin(), project.experiments.end(),
                                 [&experiment](const auto& held) { return held.get() == &experiment; });
    if (!linked || enabled || at == project.experiments.end()) {
        return edi::calc_method_link_refusal(project, experiment, **found);
    }
    try {
        if (!edi::extracts_intensities(**found)) return {};
    } catch (const std::exception& error) {
        return error.what();
    }
    // crysta reads enabled links only, so a disabled one is asked of a copy where it is enabled.
    // The copy is changed through its cloned items, which clang-tidy cannot see.
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    edi::Project copy(project);
    auto& held = *copy.experiments[static_cast<std::size_t>(std::distance(project.experiments.begin(), at))];
    for (const auto& link : held.linked_structures) {
        if (of_structure(link)) link->enabled = true;
    }
    const auto structure = std::find_if(copy.structures.begin(), copy.structures.end(), named);
    return structure == copy.structures.end() ? std::string() : edi::calc_method_link_refusal(copy, held, **structure);
}

std::string next_link_target(const edi::Project& project, const edi::ExperimentBase& experiment, std::string& refusal) {
    refusal.clear();
    const auto spelled = [](const std::string& id) { return id.empty() ? std::string("structure") : id; };
    for (const auto& structure : project.structures) {
        const std::string name = spelled(structure->name.value());
        const bool linked = std::any_of(experiment.linked_structures.begin(), experiment.linked_structures.end(),
                                        [&](const auto& link) { return spelled(link->structure_id.value()) == name; });
        if (linked) continue;
        std::string reason = link_refusal(project, experiment, name);
        if (reason.empty()) return name;
        if (refusal.empty()) refusal = std::move(reason);
    }
    return {};
}

MagneticReflectionListModel::MagneticReflectionListModel(edi::Project& project, edi::ExperimentBase& experiment,
                                                         ProjectEditor& editor, QObject* parent)
    : SeenValuesModel({"structureId", "colorIndex", "mode", "minD", "limited", "reflections", "reflectionsAll", "extracted"},
                      "reflections", 2, parent),
      project_(project),
      experiment_(experiment),
      editor_(editor) {
    sync();
}

void MagneticReflectionListModel::sync() {
    const QStringList names = structure_keys(project_);
    QList<Row> rows;
    for (const auto& link : experiment_.linked_structures) {
        // A powder pattern's links only: a single crystal lists its measured reflections.
        if (!edi::takes_magnetic_d_limit(*link)) continue;
        const QString id = QString::fromStdString(link->structure_id.value());
        std::optional<double> d = edi::magnetic_d_min_in_use(*link);
        const bool limited = d.has_value();
        if (!d) d = edi::measured_d_min(*link);  // Full, or Auto deriving no d: the smallest d of the measured axis
        // A Le Bail or Pawley structure's stored intensities are never cut, whatever the d.
        bool extracted = false;
        const std::string key = edi::datablock_key(link->structure_id, "structure");
        for (const auto& structure : project_.structures) {
            if (edi::datablock_key(structure->name, "structure") == key) {
                try {
                    extracted = edi::extracts_intensities(*structure);
                } catch (const std::exception&) {
                    extracted = false;
                }
            }
        }
        rows.append({link.get(),
                     {id, static_cast<int>(names.indexOf(id)), QString::fromStdString(link->magnetic_d_min_mode.value()),
                      d ? QVariant(*d) : QVariant(), limited, {}, {}, extracted}});  // the counts: seenValues
    }
    seenValuesOutdated();
    setTableRows(rows);
    tellSeenValues();
}

SeenValuesModel::Values MagneticReflectionListModel::seenValues() const {
    Values values;
    for (const auto& link : experiment_.linked_structures) {
        if (!edi::takes_magnetic_d_limit(*link)) continue;
        if (const std::optional<edi::MagneticReflectionCount> count = edi::magnetic_reflection_count(*link))
            values.insert(link.get(), {QVariant(static_cast<qulonglong>(count->kept)), QVariant(static_cast<qulonglong>(count->all))});
    }
    return values;
}

edi::LinkedStructure* MagneticReflectionListModel::linkAt(int row) const {
    const auto key = keyAt(row);
    for (const auto& held : experiment_.linked_structures)
        if (held.get() == key) return held.get();
    return nullptr;
}

bool MagneticReflectionListModel::setMode(int row, const QString& mode) {
    edi::LinkedStructure* link = linkAt(row);
    if (link == nullptr ||
        (mode != QLatin1String("auto") && mode != QLatin1String("manual") && mode != QLatin1String("full")))
        return false;
    if (mode.toStdString() == link->magnetic_d_min_mode.value()) return true;
    edi::Edit change = edi::Edit::assign(link->magnetic_d_min_mode, mode.toStdString()).in_place();
    // Manual starts from the derived d, so coming from Auto the pattern does not change until a d is typed;
    // with nothing derived it starts from the smallest measured d, where nothing is left out yet.
    if (mode == QLatin1String("manual") && !link->magnetic_d_min.get()) {
        const std::optional<double> start = edi::manual_start_d(*link);
        if (!start) {  // no usable pattern: there is no range to start in
            editor_.setLastError(tr("Manual needs a smallest measured d to start from, and this experiment gives none. "
                                    "Load measured data, or correct the experiment's settings, then choose Manual"));
            return false;
        }
        change = edi::Edit::then(edi::Edit::assign(link->magnetic_d_min, start).in_place(), std::move(change));
    }
    return editor_.apply_undoable(change).isEmpty();
}

bool MagneticReflectionListModel::setMinD(int row, double d) {
    edi::LinkedStructure* link = linkAt(row);
    if (link == nullptr || link->magnetic_d_min_mode.value() != "manual" || !std::isfinite(d) || d <= 0.0) return false;
    return editor_.apply_undoable(edi::Edit::assign(link->magnetic_d_min, std::optional<double>(d)).in_place()).isEmpty();
}

namespace {
// Each link's structure's method, crysta's reading; a link naming no structure of the project is Rietveld.
QString link_method(const edi::Project& project, const edi::LinkedStructure& link) {
    const std::string key = edi::datablock_key(link.structure_id, "structure");
    for (const auto& structure : project.structures) {
        if (edi::datablock_key(structure->name, "structure") == key ||
            (link.structure_id.value().empty() && project.structures.size() == 1)) {
            try {
                return QString::fromStdString(edi::calc_method_token(*structure));
            } catch (const std::exception&) {
                break;
            }
        }
    }
    return QStringLiteral("rietveld");
}
}  // namespace

LinkedStructureListModel::LinkedStructureListModel(edi::Project& project, edi::ExperimentBase& experiment,
                                                   ProjectEditor& editor, ParameterRegistry& registry,
                                                   QObject* parent)
    : SeenValuesModel({"structureId", "scale", "enabled", "colorIndex", "weightFraction", "calcMethod", "extracted"},
                      "weightFraction", 1, parent),
      project_(project),
      experiment_(experiment),
      editor_(editor),
      registry_(registry) {
    sync();
}

QStringList structure_keys(const edi::Project& project) {
    QStringList keys;
    for (const auto& structure : project.structures) {
        keys.append(QString::fromStdString(edi::datablock_key(structure->name, "structure")));
    }
    return keys;
}

void LinkedStructureListModel::sync() {
    const QStringList names = structure_keys(project_);
    QStringList refusals;
    for (const auto& structure : project_.structures) {
        refusals.append(QString::fromStdString(link_refusal(project_, experiment_, structure->name.value())));
    }
    if (names != structure_names_) {
        structure_names_ = names;
        emit structureNamesChanged();
    }
    if (refusals != structure_refusals_) {
        structure_refusals_ = refusals;
        emit structureRefusalsChanged();
    }
    bool extracting = false;
    for (const auto& link : experiment_.linked_structures) {
        extracting = extracting || (link->enabled.get() && link_method(project_, *link) != QLatin1String("rietveld"));
    }
    QList<Row> rows;
    for (const auto& link : experiment_.linked_structures) {
        const QString id = QString::fromStdString(link->structure_id.value());
        const QString method = link_method(project_, *link);
        rows.append({link.get(),
                     {id, parameter_role(registry_, &link->scale), link->enabled.get(),
                      static_cast<int>(names.indexOf(id)),
                      {}, method, method != QLatin1String("rietveld")}});  // the fraction: seenValues
    }
    seenValuesOutdated();
    setTableRows(rows);
    const auto enabled_links = std::count_if(experiment_.linked_structures.begin(), experiment_.linked_structures.end(),
                                             [](const auto& link) { return link->enabled.get(); });
    tellSeenValues(extracting || enabled_links < 2);
    if (extracting != extracting_) {
        extracting_ = extracting;
        emit extractingChanged();
    }
    const auto linked = [this](const QString& name) {
        return std::any_of(experiment_.linked_structures.begin(), experiment_.linked_structures.end(),
                           [&](const auto& link) { return QString::fromStdString(link->structure_id.value()) == name; });
    };
    const bool can_append = std::any_of(names.begin(), names.end(), [&](const QString& name) { return !linked(name); });
    if (can_append != can_append_) {
        can_append_ = can_append;
        emit canAppendChanged();
    }
    const bool can_remove = experiment_.linked_structures.size() > 1;
    if (can_remove != can_remove_) {
        can_remove_ = can_remove;
        emit canRemoveChanged();
    }
}

SeenValuesModel::Values LinkedStructureListModel::seenValues() const {
    const auto extracts = [this](const auto& link) {
        return link->enabled.get() && link_method(project_, *link) != QLatin1String("rietveld");
    };
    const bool extracting =
        std::any_of(experiment_.linked_structures.begin(), experiment_.linked_structures.end(), extracts);
    // A single enabled structure's fraction is exactly 1, as the saved file writes it; it is shown without asking the
    // engine, which would convert the whole project for a known answer. With a Le Bail or Pawley structure enabled,
    // crysta gives none (edi ADR-0114), and the cell marks it so (`extracted`).
    const auto enabled_links = std::count_if(experiment_.linked_structures.begin(), experiment_.linked_structures.end(),
                                             [](const auto& link) { return link->enabled.get(); });
    // With several, one conversion of the project gives every link's.
    std::vector<std::optional<edi::WeightFraction>> found;
    if (!extracting && enabled_links > 1) {
        for (std::size_t i = 0; i < project_.experiments.size(); ++i) {
            if (project_.experiments[i].get() != &experiment_) continue;
            try {
                found = edi::weight_fractions(project_, i);
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — no fractions shown
            }
        }
    }
    const auto fraction = [&, enabled_links, extracting](const edi::LinkedStructure& link, std::size_t at) {
        if (extracting) {
            return QVariantMap{{QStringLiteral("extracted"), true}};
        }
        if (enabled_links > 1) {
            if (at >= found.size() || !found[at]) return QVariantMap();
            return QVariantMap{{QStringLiteral("value"), found[at]->value},
                               {QStringLiteral("uncertainty"), found[at]->uncertainty.number().value_or(0.0)},
                               {QStringLiteral("undefined"), found[at]->uncertainty.is_unknown()}};
        }
        if (link.enabled.get()) {
            return QVariantMap{{QStringLiteral("value"), 1.0}, {QStringLiteral("uncertainty"), 0.0}};
        }
        return QVariantMap();
    };
    std::size_t at = 0;
    Values values;
    for (const auto& link : experiment_.linked_structures) values.insert(link.get(), {fraction(*link, at++)});
    return values;
}

bool LinkedStructureListModel::setStructureId(int row, const QString& id) {
    const auto key=keyAt(row);
    for(const auto& held:experiment_.linked_structures)if(held.get()==key) {
        if(!held->enabled.get())return false;
        return editor_.apply_creation_control(edi::Edit::retarget_phase(project_,experiment_,*held,id.toStdString()),true,
            {ProjectEditor::CreationAction::Kind::PhaseRetarget,held.get(),{},id}).isEmpty();
    }
    return false;
}

bool LinkedStructureListModel::setEnabled(int row, bool enabled) {
    const auto key=keyAt(row);
    for(const auto& held:experiment_.linked_structures)if(held.get()==key)
        return editor_.apply_creation_control(edi::Edit::assign(held->enabled,enabled),true,
            {ProjectEditor::CreationAction::Kind::PhaseEnabled,held.get(),{},{},double(enabled)}).isEmpty();
    return false;
}

bool LinkedStructureListModel::solo(int row) {
    const auto key=keyAt(row);
    for(const auto& held:experiment_.linked_structures)if(held.get()==key) {
        return editor_.apply_creation_control(edi::Edit::solo_link(experiment_,held.get()),true,{ProjectEditor::CreationAction::Kind::PhaseSolo,held.get()}).isEmpty();
    }
    return false;
}

void LinkedStructureListModel::append() {
    // The first CURRENT project structure not linked yet that may be linked, at the original defaults.
    // Cached Qt offers/counts are presentation, never live membership authority.
    std::string refusal;
    const std::string name=next_link_target(project_,experiment_,refusal);
    if(name.empty()) {
        // Every unlinked structure is refused here: the control refuses with crysta's reason.
        if(!refusal.empty())
            editor_.apply_creation_control(edi::Edit::unchanged(),true,{ProjectEditor::CreationAction::Kind::PhaseAppend,&experiment_,{},{}});
        return;
    }
    edi::LinkedStructure link;link.structure_id=name;
    editor_.apply_creation_control(edi::Edit::append_phase(project_,experiment_,link),true,
        {ProjectEditor::CreationAction::Kind::PhaseAppend,&experiment_,{},QString::fromStdString(name)});
}

void LinkedStructureListModel::estimateScale() {
    editor_.apply_creation_control(edi::Edit::unchanged(),true,{ProjectEditor::CreationAction::Kind::PhaseScale,&experiment_,{},{}});
}

void LinkedStructureListModel::remove(int row) {
    const auto key=keyAt(row);
    if(experiment_.linked_structures.size()<=1)return;
    for(std::size_t i=0;i<experiment_.linked_structures.size();++i)if(experiment_.linked_structures[i].get()==key) {
        editor_.apply_creation_control(edi::Edit::remove_phase(project_,experiment_,i),true,
            {ProjectEditor::CreationAction::Kind::PhaseRemove,key});
        return;
    }
}

// ---- PrefOrientListModel -------------------------------------------------------------------------

PrefOrientListModel::PrefOrientListModel(const edi::Project& project, edi::ExperimentBase& experiment,
                                         ProjectEditor& editor, ParameterRegistry& registry, QObject* parent)
    : RowTableModel({"structureId", "colorIndex", "indexH", "indexK", "indexL", "marchR", "marchRandomFract"}, parent),
      project_(project),
      experiment_(experiment),
      editor_(editor),
      registry_(registry) {
    sync();
}

void PrefOrientListModel::sync() {
    const QStringList structures = structure_keys(project_);
    QStringList textured, names, refusals;
    QList<Row> rows;
    for (const auto& row : experiment_.preferred_orientation) {
        const QString id = QString::fromStdString(row->structure_id);
        textured.append(id);
        rows.append({row.get(),
                     {id, static_cast<int>(structures.indexOf(id)), row->index_h.get(), row->index_k.get(), row->index_l.get(),
                      parameter_role(registry_, &row->march_r), parameter_role(registry_, &row->march_random_fract)}});
    }
    for (const auto& link : experiment_.linked_structures) {
        const QString id = QString::fromStdString(link->structure_id.value());
        names.append(id);
        refusals.append(textured.contains(id) ? tr("'%1' has a preferred orientation already").arg(id) : QString());
    }
    // Before the rows, whose selectors read them.
    if (names != structure_names_) {
        structure_names_ = names;
        emit structureNamesChanged();
    }
    if (refusals != structure_refusals_) {
        structure_refusals_ = refusals;
        emit structureRefusalsChanged();
    }
    setTableRows(rows);
    // A row can be added while a linked structure has none.
    const bool can_append = refusals.contains(QString());
    if (can_append != can_append_) {
        can_append_ = can_append;
        emit canAppendChanged();
    }
}

bool PrefOrientListModel::setStructureId(int row, const QString& id) {
    auto* texture = const_cast<edi::PrefOrient*>(static_cast<const edi::PrefOrient*>(keyAt(row)));
    return texture != nullptr &&
           editor_.apply(edi::Edit::texture_structure(*texture, id.toStdString()), false).isEmpty();
}

bool PrefOrientListModel::setIndex(int row, const QString& axis, int value) {
    auto* texture = const_cast<edi::PrefOrient*>(static_cast<const edi::PrefOrient*>(keyAt(row)));
    edi::detail::Written<int> edi::PrefOrient::*component =
        axis == QLatin1String("h")   ? &edi::PrefOrient::index_h
        : axis == QLatin1String("k") ? &edi::PrefOrient::index_k
        : axis == QLatin1String("l") ? &edi::PrefOrient::index_l
                                     : nullptr;
    return texture != nullptr && component != nullptr &&
           editor_.apply(edi::Edit::texture_axis_component(*texture, component, value), false).isEmpty();
}

QString PrefOrientListModel::append() {
    if (!canAppend()) {
        return {};
    }
    edi::ExperimentBase& experiment = experiment_;
    // The first linked structure without a row.
    for (const auto& link : experiment.linked_structures) {
        const bool textured =
            std::any_of(experiment.preferred_orientation.begin(), experiment.preferred_orientation.end(),
                        [&](const auto& row) { return row->structure_id.value() == link->structure_id.value(); });
        if (!textured) {
            edi::PrefOrient row;
            row.structure_id = link->structure_id.value();
            return editor_.apply(edi::Edit::append(experiment.preferred_orientation, row), true);
        }
    }
    return {};
}

QString PrefOrientListModel::remove(int row) {
    if (keyAt(row) == nullptr) {
        return {};
    }
    edi::ExperimentBase& experiment = experiment_;
    return editor_.apply(edi::Edit::erase(experiment.preferred_orientation, static_cast<std::size_t>(row)), true);
}

// ---- ScatteringSourceViewModel ------------------------------------------------------------------

namespace {

edi::ScatteringSourceItem item_named(const QString& name) {
    for (const edi::ScatteringSourceItem item :
         {edi::ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH, edi::ScatteringSourceItem::XRAY_FORM_FACTOR,
          edi::ScatteringSourceItem::XRAY_DISPERSION}) {
        if (QString::fromStdString(edi::scattering_source_tag(item)).endsWith(QLatin1Char('.') + name)) {
            return item;
        }
    }
    return edi::ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH;
}

QString item_name(edi::ScatteringSourceItem item) {
    const QString tag = QString::fromStdString(edi::scattering_source_tag(item));
    return tag.mid(tag.indexOf(QLatin1Char('.')) + 1);
}

}  // namespace

ScatteringSourceViewModel::ScatteringSourceViewModel(edi::ExperimentBase& experiment, ProjectEditor& editor,
                                                     QObject* parent)
    : RowTableModel({"name", "token", "effectiveToken", "isDeclared", "options"}, parent),
      experiment_(experiment),
      editor_(editor) {
    sync();
}

void ScatteringSourceViewModel::sync() {
    QList<Row> rows;
    for (const edi::ScatteringSourceItem item :
         edi::scattering_source_items(experiment_.experiment_type.effective_radiation_probe())) {
        const QString name = item_name(item);
        OptionListModel*& options = options_[name];
        if (options == nullptr) {
            options = new OptionListModel(this);
        }
        options->setItemOptions("scattering_source." + name.toStdString(), edi::supported_scattering_sources(item));
        const QString token = QString::fromStdString(edi::scattering_source_value(experiment_, item));
        const QString effective = token.isEmpty() ? options->tokenAt(0) : token;
        rows.append({options, {name, token, effective, !token.isEmpty(), QVariant::fromValue<QObject*>(options)}});
    }
    setTableRows(rows);
}

bool ScatteringSourceViewModel::select(const QString& name, const QString& token) {
    edi::ExperimentBase& experiment = experiment_;
    const edi::ScatteringSourceItem item = item_named(name);
    return editor_.apply(edi::Edit::scattering_source(experiment, item, token.toStdString()), false).isEmpty();
}

OptionListModel* ScatteringSourceViewModel::optionsFor(const QString& name) const { return options_.value(name); }

MicrostructureTableModel::MicrostructureTableModel(std::function<std::vector<Line>()> source,
                                                   ParameterRegistry& registry, QObject* parent)
    : RowTableModel({"structureId", "colorIndex", "choices", "cells", "linkEnabled"}, parent),
      source_(std::move(source)), registry_(registry) {
    sync();
}

void MicrostructureTableModel::sync() {
    const std::vector<Line> lines = source_();
    QStringList columns;
    QStringList choice_columns;
    for (const Line& line : lines) {
        for (const auto& cell : line.cells) {
            if (!columns.contains(cell.first)) columns.append(cell.first);
        }
        for (const QString& name : line.choices.keys()) {
            if (!name.endsWith(QLatin1String("_options")) && !name.endsWith(QLatin1String("_readonly")) &&
                !name.endsWith(QLatin1String("_item")) && !name.endsWith(QLatin1String("_hint")) &&
                !name.endsWith(QLatin1String("_typed")) &&
                !choice_columns.contains(name))
                choice_columns.append(name);
        }
    }
    // Structure · Size model · Form · Shape axis · Strain model (owner, 2026-12-06).
    static const QStringList kOrder = {QStringLiteral("size_model"), QStringLiteral("form"),
                                       QStringLiteral("shape_axis"), QStringLiteral("strain_model")};
    std::stable_sort(choice_columns.begin(), choice_columns.end(), [](const QString& a, const QString& b) {
        const auto rank = [](const QString& name) {
            const qsizetype at = kOrder.indexOf(name);
            return at < 0 ? kOrder.size() : at;
        };
        return rank(a) < rank(b);
    });
    QList<Row> rows;
    for (const Line& line : lines) {
        QVariantList cells;
        for (const QString& column : columns) {
            QVariant cell;
            for (const auto& each : line.cells) {
                if (each.first == column) cell = parameter_role(registry_, each.second);
            }
            cells.append(cell);
        }
        rows.append({line.key, {line.phase, line.color, line.choices, cells, line.enabled}});
    }
    // The columns change before the rows, so a row never reads a cell its header lacks.
    const bool columns_changed = columns != columns_;
    const bool choice_columns_changed = choice_columns != choice_columns_;
    columns_ = std::move(columns);
    choice_columns_ = std::move(choice_columns);
    if (columns_changed) emit columnsChanged();
    if (choice_columns_changed) emit choiceColumnsChanged();
    setTableRows(rows);
}

}  // namespace edi_app
