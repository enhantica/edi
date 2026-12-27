// SPDX-License-Identifier: BSD-3-Clause
#include "fit_view_model.hpp"
#include "parameter_item.hpp"

#include <utility>
#include <QCryptographicHash>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QPointer>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <exception>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <limits>
#include <optional>
#include <set>
#include <string_view>

#include "analysis_view_model.hpp"
#include "category_list_model.hpp"
#include "edi/background_estimate.hpp"
#include "edi/display.hpp"
#include "edi/duration_text.hpp"
#include "edi/edit.hpp"
#include "edi/fit_reading.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/fittability.hpp"
#include "edi/io.hpp"
#include "edi/pattern_export.hpp"
#include "edi/report.hpp"
#include "edi/report_model.hpp"
#include "edi/selectors.hpp"
#include "edi/su_text.hpp"
#include "label_registry.hpp"
#include "parameter_registry.hpp"
#include "project_view_model.hpp"
#include "run_log.hpp"
#include "scan_session.hpp"
#include "ui_probe.hpp"

namespace edi_app {
namespace {

// The goodness-of-fit and the fit-results table show χ² in its dictionary format.
QString chi(double value) { return QString::fromStdString(edi::shown_text("fit_result.reduced_chi_square", value)); }
// A recorded χ² that was not a number is none, and shows as nothing.
QString chi(const std::optional<double>& value) { return value.has_value() ? chi(*value) : QString(); }
// The goodness-of-fit's dictionary label (`reduced χ²`).
QString chi_label() { return QString::fromStdString(edi::label("fit_result.reduced_chi_square")); }

// How the fit ended: the outcome key (FitOutcomes.qml draws its icon and colour) and its word, the same in the
// status bar and the results window.
QString outcome_key(edi::FitStatus status) {
    switch (status) {
        case edi::FitStatus::DONE: return QStringLiteral("success");
        case edi::FitStatus::MAX_ITER: return QStringLiteral("maxIterations");
        case edi::FitStatus::NO_STEP: return QStringLiteral("noStep");
        case edi::FitStatus::NOT_PHYSICAL: return QStringLiteral("notPhysical");
        case edi::FitStatus::CANCELLED: return QStringLiteral("stopped");
        case edi::FitStatus::SUPERSEDED: return QStringLiteral("superseded");
        case edi::FitStatus::UNAVAILABLE:
        case edi::FitStatus::ERROR: break;
    }
    return QStringLiteral("failed");
}

QString status_text(edi::FitStatus status) {
    switch (status) {
        case edi::FitStatus::DONE: return FitViewModel::tr("Success");
        case edi::FitStatus::MAX_ITER: return FitViewModel::tr("Max iterations");
        case edi::FitStatus::NO_STEP: return FitViewModel::tr("No step");
        case edi::FitStatus::NOT_PHYSICAL: return FitViewModel::tr("Not physical");
        case edi::FitStatus::CANCELLED: return FitViewModel::tr("Stopped");
        case edi::FitStatus::SUPERSEDED: return FitViewModel::tr("Superseded");
        case edi::FitStatus::UNAVAILABLE:
        case edi::FitStatus::ERROR: break;
    }
    return FitViewModel::tr("Failed");
}

// How a fit ended as the app shows it: its status, unless a Le Bail fit ended at the lowest state it passed
// (crysta's `best_state` stop), which says so whatever its status.
struct ShownStatus {
    edi::FitStatus status;
    bool best_state;
};

ShownStatus shown_status(edi::FitStatus status, std::string_view stopping_rule) {
    return {status, stopping_rule == "best_state"};
}

ShownStatus shown_status(const edi::FitReading& fit) { return shown_status(fit.status, fit.stopping_rule); }

QString outcome_key(ShownStatus shown) {
    return shown.best_state ? QStringLiteral("bestState") : outcome_key(shown.status);
}

QString status_text(ShownStatus shown) {
    return shown.best_state ? FitViewModel::tr("Best state kept") : status_text(shown.status);
}

// A hand-back names the stage it stopped at; the stages before it are kept.
QString handed_back_text(const edi::FitSequenceReport& sequence, const QList<ParameterItem*>& items) {
    int number = 0;
    QString at;
    for (const auto* stage : sequence.in_order()) {
        if (stage->status != "skipped") ++number;
        if (stage->status == "handed_back" && !stage->name.empty())
            at = FitViewModel::stagedName(number, stage->name, stage->added.empty() ? stage->tried : stage->added, items);
    }
    return at.isEmpty() ? FitViewModel::tr("Handed back") : FitViewModel::tr("Handed back at %1").arg(at);
}

// A fit's time as the status bar shows it: two significant digits, never fewer than the whole seconds (0.41s, 3.2s,
// 127s; edi::duration_text).
QString duration(double seconds) { return QString::fromStdString(edi::duration_text(seconds)) + QStringLiteral("s"); }
// The same time as the fit results table writes it, with a space before the unit: 1.3 s (the owner, 2026-10-21).
QString seconds(double value) { return QString::fromStdString(edi::duration_text(value)) + QStringLiteral(" s"); }

}  // namespace

QString recorded_outcome(const edi::FitReading& fit) { return fit.ended ? outcome_key(shown_status(fit)) : QString(); }

// ---- FitResultListModel --------------------------------------------------------------------------

FitResultListModel::FitResultListModel(QObject* parent)
    : RowTableModel({"icon", "metric", "value", "outcome"}, parent), agreement_(new FitAgreementModel(this)) {}

void FitResultListModel::setRecord(const edi::Project& project, const QString& sequence_outcome,
                                   const QString& sequence_status) {
    // diffraction-lib's rows (analysis/fit_helpers/reporting.py, _build_fit_results_rows) down to the global reduced
    // χ², from the result the project records; the agreement factors are the second table (edi ADR-0045). The
    // status bar names the minimizer, so the table does not.
    const edi::FitReading fit = edi::recorded_fit(project);
    if (!fit.held()) {
        clear();
        return;
    }
    QList<Row> rows;
    int key = 0;
    const auto row = [&rows, &key](const QString& icon, const QString& metric, const QString& value,
                                   const QString& outcome = QString()) {
        rows.append(
            {reinterpret_cast<const void*>(static_cast<std::uintptr_t>(++key)), {icon, metric, value, outcome}});
    };
    const ShownStatus recorded = shown_status(fit);
    if (sequence_outcome.isEmpty()) {
        row(QString(), tr("Overall status"), status_text(recorded), outcome_key(recorded));
    } else {
        row(QString(), tr("Overall status"), sequence_status, sequence_outcome);
    }
    // The dataset that decided a scan's or a series' status.
    if (!fit.where.empty()) row(QString(), tr("Dataset"), QString::fromStdString(fit.where));
    if (fit.fitting_time) row(QStringLiteral("stopwatch"), tr("Fitting time"), seconds(*fit.fitting_time));
    if (fit.iterations) row(QStringLiteral("redo"), tr("Iterations"), QString::number(*fit.iterations));
    // A scan's numbers are its datasets', and a parametric series has those of its one fit; the values here are the
    // start values of both.
    if (fit.of != edi::FitReading::Of::own_values) {
        if (fit.n_data_points) row(QString(), tr("Data points"), QString::number(*fit.n_data_points));
        if (fit.n_free_parameters) row(QString(), tr("Free parameters"), QString::number(*fit.n_free_parameters));
        if (fit.reduced_chi_square)
            row(QStringLiteral("ruler"), tr("Goodness-of-fit (%1)").arg(chi_label()), chi(fit.reduced_chi_square));
        if (fit.of == edi::FitReading::Of::dataset)
            row(QString(), tr("Checked"), tr("No: the numbers are the fit's, not those of the saved values"));
        setTableRows(rows);
        agreement_->setRecord(project);
        return;
    }
    const edi::FitResultRecord& result = project.fit_result;  // which parameters it left undetermined
    // The extracted intensities, apart from the parameters: Pawley's fitted, Le Bail's shared out from the data (edi
    // ADR-0114 §5). Named by the registry's row for the category and the dictionary's method names.
    const edi::IntensityCounts intensities = edi::extracted_intensity_counts(project);
    const QString label_key = QStringLiteral("extracted_intensity");
    const LabelForms* forms = find_label_forms(label_key);
    const QString label = forms != nullptr ? forms->long_text : label_key;
    const QString icon = forms != nullptr ? forms->icon : QString();
    const auto method = [](const char* token) {
        return QString::fromStdString(edi::option_label("structure.calc_method", token));
    };
    if (intensities.pawley > 0)
        row(icon, label, tr("%1 (%2, fitted)").arg(intensities.pawley).arg(method("pawley")));
    if (intensities.le_bail > 0)
        row(icon, label, tr("%1 (%2, shared from the data)").arg(intensities.le_bail).arg(method("le_bail")));
    row(QStringLiteral("ruler"), tr("Goodness-of-fit (%1)").arg(chi_label()), chi(fit.reduced_chi_square));
    // The parameters the fit varied and left without an s.u., whatever is free now. Where the fit's rank shows why, the
    // data cannot separate them (cosio-d20 with Gs free: U, W and Gs, as Gs sec² = Gs + Gs tan²), so as many
    // of them as the rank leaves open must be fixed; otherwise no advice.
    const edi::UndeterminedNames names = edi::undetermined_names(
        project, [](const edi::Parameter& parameter) { return parameter_short_name(parameter).toStdString(); });
    if (!names.ranked.empty())
        row(QStringLiteral("exclamation-triangle"), tr("Undetermined"),
            QString::fromStdString(edi::rank_text(names.ranked, result.rank_deficiency)));
    if (!names.others.empty()) {
        QStringList other;
        for (const std::string& name : names.others) other << QString::fromStdString(name);
        row(QStringLiteral("exclamation-triangle"), tr("Undetermined"),
            tr("%1: the fit gave no usable s.u. (none, or zero)").arg(other.join(QStringLiteral(", "))));
    }
    setTableRows(rows);
    agreement_->setRecord(project);
}

// ---- FitAgreementModel ---------------------------------------------------------------------------

FitAgreementModel::FitAgreementModel(QObject* parent) : RowTableModel({"label", "place", "values"}, parent) {}

void FitAgreementModel::setRecord(const edi::Project& project) {
    const edi::FitReading result = edi::recorded_fit(project);
    if (result.of != edi::FitReading::Of::own_values) {
        clear();
        return;
    }
    // crysta's R factors are fractions; each shows in its dictionary format, in per cent as FullProf prints them.
    const auto percent = [](const char* uid, const std::optional<double>& value, std::string_view variant = {}) {
        return value.has_value() ? QString::fromStdString(edi::shown_text(uid, *value, variant)) : QString();
    };
    // The profile factors in the order FullProf prints them, then each linked structure's two (the owner,
    // 2026-10-21).
    QList<AgreementColumn> columns;
    const auto column = [&columns](const QString& factor, const QString& structure = QString(), int place = -1,
                                   const QString& reason = QString()) {
        columns.append(AgreementColumn{factor, structure, place, reason});
    };
    // A single crystal's fit is over F²: crysta records its R(F²) and wR(F²) as the profile pair, which the dictionary
    // names by the sample form.
    const bool single_crystal =
        !project.experiments.empty() &&
        std::all_of(project.experiments.begin(), project.experiments.end(),
                    [](const auto& experiment) { return experiment->reflections.has_value(); });
    if (single_crystal) {
        const std::string form = edi::token(edi::SampleFormEnum::SINGLE_CRYSTAL);
        column(QString::fromStdString(edi::label("fit_result.prof_r_factor", form)));
        column(QString::fromStdString(edi::label("fit_result.prof_wr_factor", form)));
        // Then which reflections the fit used (crysta's admission): Rint and R-sigma with their units, a dash
        // where undefined (edi::statistic_text), the merge mode and the counts.
        column(QStringLiteral("R<sub>int</sub>"));
        column(QStringLiteral("R<sub>sigma</sub>"));
        column(tr("Merge"));
        column(tr("Measured"));
        column(tr("Unique"));
        column(tr("Used"));
        column(tr("Excluded"));
        column(tr("Absent"));
        QList<Row> rows;
        // The row of all datasets as for powder data, below: the reflections are counted for each dataset alone.
        std::size_t datasets = 0;
        for (std::size_t i = 0; i < project.experiments.size(); ++i) {
            datasets += edi::recorded_share(project, i).held() ? 1U : 0U;
        }
        if (datasets > 1) {
            QStringList values{percent("fit_result.prof_r_factor", result.prof_r_factor, form),
                               percent("fit_result.prof_wr_factor", result.prof_wr_factor, form)};
            while (values.size() < columns.size()) values << QString();
            rows.append({reinterpret_cast<const void*>(static_cast<std::uintptr_t>(project.experiments.size() + 1)),
                         {tr("All datasets"), -1, values}});
        }
        for (std::size_t i = 0; i < project.experiments.size(); ++i) {
            const edi::ExperimentBase& experiment = *project.experiments[i];
            const edi::FitReading fit = edi::recorded_share(project, i);
            QStringList values{percent("fit_result.prof_r_factor", fit.prof_r_factor, form),
                               percent("fit_result.prof_wr_factor", fit.prof_wr_factor, form)};
            std::optional<edi::ReflectionAdmission> admitted;
            try {
                admitted = edi::fitted_reflection_admission(project, i);
            } catch (const std::exception&) {
                admitted.reset();  // a project crysta cannot take shows no admission
            }
            // Each with its units, as the sidebar and the report show them (edi::statistic_text).
            const auto ratio = [](const char* uid, const std::optional<double>& value) {
                return QString::fromStdString(edi::statistic_text(uid, value));
            };
            if (admitted) {
                values << ratio("fit_result_bank.r_int", admitted->r_int) << ratio("fit_result_bank.r_sigma", admitted->r_sigma)
                       << QString::fromStdString(edi::option_label("reflns.merge", experiment.reflns_merge.value_or("none")))
                       << QString::number(admitted->measured) << QString::number(admitted->unique)
                       << QString::number(admitted->used) << QString::number(admitted->excluded)
                       << QString::number(admitted->absent);
            } else {
                for (int empty = 0; empty < 8; ++empty) values << QString();
            }
            rows.append({reinterpret_cast<const void*>(static_cast<std::uintptr_t>(i + 1)),
                         {QString::fromStdString(experiment.name.value()), static_cast<int>(i), values}});
        }
        if (columns != columns_) {
            columns_ = columns;
            emit columnsChanged();
        }
        setTableRows(rows);
        return;
    }
    column(QStringLiteral("R<sub>p</sub>"));
    column(QStringLiteral("R<sub>wp</sub>"));
    column(QStringLiteral("R<sub>exp</sub>"));
    column(QStringLiteral("cR<sub>p</sub>"));
    column(QStringLiteral("cR<sub>wp</sub>"));
    // A link with no structure id names the project's first structure.
    const auto structure_of = [&project](const edi::LinkedStructure& link) {
        const std::string& linked = link.structure_id.value();
        return linked.empty() && !project.structures.empty() ? project.structures.front()->name.value() : linked;
    };
    // A disabled link appears nowhere: only enabled links give columns.
    std::vector<std::string> structures;
    for (const auto& experiment : project.experiments) {
        for (const auto& link : experiment->linked_structures) {
            if (!link->enabled.get()) continue;
            const std::string name = structure_of(*link);
            if (std::find(structures.begin(), structures.end(), name) == structures.end()) {
                structures.push_back(name);
            }
        }
    }
    // In the project's structure order.
    std::vector<std::pair<std::string, int>> ordered;
    for (std::size_t i = 0; i < project.structures.size(); ++i) {
        const std::string& name = project.structures[i]->name.value();
        if (std::find(structures.begin(), structures.end(), name) != structures.end()) {
            ordered.emplace_back(name, static_cast<int>(i));
        }
    }
    // A structure with magnetic scattering also has its magnetic R factor (edi #139).
    std::vector<std::string> magnetic;
    for (const auto& experiment : project.experiments) {
        for (const auto& link : experiment->linked_structures) {
            if (link->enabled.get() && link->fit_magnetic_r_factor.has_value() &&
                std::find(magnetic.begin(), magnetic.end(), structure_of(*link)) == magnetic.end()) {
                magnetic.push_back(structure_of(*link));
            }
        }
    }
    const auto has_magnetic = [&magnetic](const std::string& name) {
        return std::find(magnetic.begin(), magnetic.end(), name) != magnetic.end();
    };
    // A Le Bail or Pawley fit records no R factors for the structure: its intensities come from the pattern (edi
    // ADR-0114). A factor the record holds is shown, so a Rietveld fit's stay after a switch without a new fit.
    const auto recorded = [&](const std::string& name) {
        for (const auto& experiment : project.experiments) {
            for (const auto& link : experiment->linked_structures) {
                if (structure_of(*link) == name &&
                    (link->fit_bragg_r_factor.has_value() || link->fit_f_r_factor.has_value() ||
                     link->fit_magnetic_r_factor.has_value())) {
                    return true;
                }
            }
        }
        return false;
    };
    const auto extracted = [&](const std::string& name) {
        for (const auto& structure : project.structures) {
            if (structure->name.value() == name) {
                try {
                    return edi::extracts_intensities(*structure) && !recorded(name);
                } catch (const std::exception&) {
                    return false;
                }
            }
        }
        return false;
    };
    const QString no_factor = tr("No R factor: the structure's intensities are extracted");
    for (const auto& [name, place] : ordered) {
        const QString reason = extracted(name) ? no_factor : QString();
        column(QStringLiteral("R<sub>Bragg</sub>"), QString::fromStdString(name), place, reason);
        column(QStringLiteral("R<sub>F</sub>"), QString::fromStdString(name), place, reason);
        if (has_magnetic(name)) {
            column(QStringLiteral("R<sub>mag</sub>"), QString::fromStdString(name), place, reason);
        }
    }

    QList<Row> rows;
    int key = 0;
    const auto row = [&rows, &key](const QString& label, int place, const QStringList& values) {
        rows.append({reinterpret_cast<const void*>(static_cast<std::uintptr_t>(++key)), {label, place, values}});
    };
    // The datasets of the fit, as the experiment selector reads them (ExperimentListModel).
    std::vector<edi::FitReading> fits;
    fits.reserve(project.experiments.size());
    for (std::size_t i = 0; i < project.experiments.size(); ++i) {
        fits.push_back(edi::recorded_share(project, i));
    }
    const auto in_fit = [&fits](std::size_t i) { return fits[i].held(); };
    std::size_t datasets = 0;
    for (std::size_t i = 0; i < project.experiments.size(); ++i) {
        datasets += in_fit(i) ? 1U : 0U;
    }
    const QStringList blank_structures(static_cast<qsizetype>(2 * ordered.size() + magnetic.size()));
    const QStringList global{percent("fit_result.prof_r_factor", result.prof_r_factor),
                             percent("fit_result.prof_wr_factor", result.prof_wr_factor),
                             percent("fit_result.prof_wr_expected", result.prof_wr_expected),
                             percent("fit_result.prof_cr_factor", result.prof_cr_factor),
                             percent("fit_result.prof_cwr_factor", result.prof_cwr_factor)};
    // The global row only when it does not repeat a single dataset's own (the owner, 2026-10-21); a phase factor is
    // not defined over several datasets.
    if (datasets != 1) {
        row(tr("All datasets"), -1, global + blank_structures);
    }
    for (std::size_t i = 0; i < project.experiments.size(); ++i) {
        if (!in_fit(i)) {
            continue;
        }
        const edi::ExperimentBase& experiment = *project.experiments[i];
        QStringList values{percent("fit_result_bank.prof_r_factor", fits[i].prof_r_factor),
                           percent("fit_result_bank.prof_wr_factor", fits[i].prof_wr_factor),
                           percent("fit_result_bank.prof_wr_expected", fits[i].prof_wr_expected),
                           percent("fit_result_bank.prof_cr_factor", fits[i].prof_cr_factor),
                           percent("fit_result_bank.prof_cwr_factor", fits[i].prof_cwr_factor)};
        for (const auto& [name, place] : ordered) {
            QString bragg, f, mag;
            for (const auto& link : experiment.linked_structures) {
                if (link->enabled.get() && structure_of(*link) == name) {
                    bragg = percent("fit_result_phase.bragg_r_factor", link->fit_bragg_r_factor);
                    f = percent("fit_result_phase.f_r_factor", link->fit_f_r_factor);
                    mag = percent("fit_result_phase.magnetic_r_factor", link->fit_magnetic_r_factor);
                    if (extracted(name)) {
                        bragg = f = mag = QString(QChar(0x2014));  // an em dash
                    }
                }
            }
            values << bragg << f;
            if (has_magnetic(name)) {
                values << mag;
            }
        }
        row(QString::fromStdString(experiment.name), static_cast<int>(i), values);
    }
    if (columns != columns_) {
        columns_ = columns;
        emit columnsChanged();
    }
    setTableRows(rows);
}

void FitAgreementModel::clear() {
    setTableRows({});
    if (!columns_.isEmpty()) {
        columns_.clear();
        emit columnsChanged();
    }
}

namespace {

QString chi_range(const ScanSummary& summary) {
    return summary.chi_min == summary.chi_max ? chi(summary.chi_min)
                                              : QStringLiteral("%1–%2").arg(chi(summary.chi_min), chi(summary.chi_max));
}

QString outcome_word(const QString& key) {
    if (key == QLatin1String("success")) return FitViewModel::tr("Success");
    if (key == QLatin1String("maxIterations")) return FitViewModel::tr("Max iterations");
    if (key == QLatin1String("noStep")) return FitViewModel::tr("No step");
    if (key == QLatin1String("notPhysical")) return FitViewModel::tr("Not physical");
    if (key == QLatin1String("bestState")) return FitViewModel::tr("Best state kept");
    if (key == QLatin1String("notConverged")) return FitViewModel::tr("Not converged");
    if (key == QLatin1String("handedBack")) return FitViewModel::tr("Handed back");
    if (key == QLatin1String("stopped")) return FitViewModel::tr("Stopped");
    if (key == QLatin1String("skipped")) return FitViewModel::tr("Skipped");
    if (key == QLatin1String("refused")) return FitViewModel::tr("Refused");
    if (key == QLatin1String("notApplied")) return FitViewModel::tr("Fit not applied");
    return FitViewModel::tr("Failed");
}

}  // namespace

void FitResultListModel::setScan(const ScanSummary& summary) {
    agreement_->clear();  // a scan's agreement factors are in the Evolution tab
    if (summary.processed() == 0 && summary.outcome.isEmpty()) {
        clear();
        return;
    }
    QList<Row> rows;
    int key = 0;
    const auto row = [&rows, &key](const QString& icon, const QString& metric, const QString& value,
                                   const QString& outcome = QString()) {
        rows.append(
            {reinterpret_cast<const void*>(static_cast<std::uintptr_t>(++key)), {icon, metric, value, outcome}});
    };
    row(QString(), tr("Overall status"), outcome_word(summary.outcome), summary.outcome);
    // The run's time when this app ran it; the driver's results record none.
    if (summary.seconds >= 0.0) {
        row(QStringLiteral("stopwatch"), tr("Fitting time"), seconds(summary.seconds));
    }
    if (summary.parametric) {
        // One fit of every pattern: its size, iterations and joint χ², never files converged or failed.
        row(QStringLiteral("copy"), tr("Patterns fitted together"), QString::number(summary.fitted));
        if (!summary.iterations.isEmpty()) row(QStringLiteral("sync-alt"), tr("Iterations"), summary.iterations);
        if (!summary.joint_chi.isEmpty()) {
            row(QStringLiteral("thumbs-up"), tr("Joint %1").arg(chi_label()), summary.joint_chi);
        }
    } else {
        row(QStringLiteral("copy"), tr("Files fitted"), QStringLiteral("%1/%2").arg(summary.fitted).arg(summary.files));
        row(QStringLiteral("check-circle"), tr("Converged"), QString::number(summary.ok));
        row(QStringLiteral("times-circle"), tr("Failed"), QString::number(summary.failed));
    }
    if (summary.patterns_saved > 0) {
        row(QStringLiteral("save"), tr("Patterns saved in analysis/patterns"), QString::number(summary.patterns_saved));
    }
    if (summary.skipped > 0) {
        row(QStringLiteral("minus-circle"), tr("Skipped (not fitted)"), QString::number(summary.skipped));
    }
    if (summary.negative_points > 0) {
        row(QStringLiteral("minus-circle"), tr("Points skipped (negative intensity)"),
            QString::number(summary.negative_points));
    }
    if (summary.fitted > 0) {
        row(QStringLiteral("ruler"), tr("Goodness-of-fit range (%1)").arg(chi_label()), chi_range(summary));
    }
    // Rp and Rwp as ranges like χ² (the owner, 2026-11-16), each in its dictionary format.
    if (summary.factors) {
        // With the dictionary's unit, as the pattern header shows an R value ("7.23 %").
        const auto range = [](const char* uid, double low, double high) {
            const QString a = QString::fromStdString(edi::shown_text(uid, low));
            const QString b = QString::fromStdString(edi::shown_text(uid, high));
            const QString unit = QString::fromStdString(edi::units_label(uid));
            const QString text = a == b ? a : QStringLiteral("%1–%2").arg(a, b);
            return unit.isEmpty() ? text : text + u' ' + unit;
        };
        row(QStringLiteral("ruler"), tr("%1 range").arg(QString::fromStdString(edi::label("fit_result.prof_r_factor"))),
            range("fit_result.prof_r_factor", summary.rp_min, summary.rp_max));
        row(QStringLiteral("ruler"), tr("%1 range").arg(QString::fromStdString(edi::label("fit_result.prof_wr_factor"))),
            range("fit_result.prof_wr_factor", summary.rwp_min, summary.rwp_max));
    }
    setTableRows(rows);
}

void FitResultListModel::clear() {
    setTableRows({});
    agreement_->clear();
}

// ---- FitViewModel ---------------------------------------------------------------------------------

namespace {
// The shortest time between two files a followed scan shows (edi ADR-0029): fast fits show the latest file about
// twice a second, slow ones every file. "About once a second" doubles it.
constexpr int kFollowIntervalMs = 500;
constexpr int kOncePerSecondMs = 1000;
// The pattern-update modes (FitViewModel::patternUpdates).
constexpr int kEveryPattern = 0;
constexpr int kOncePerSecond = 1;
constexpr int kAdaptive = 2;
constexpr int kAtEnd = 3;
constexpr int kCatchUp = FitViewModel::kCatchUpMode;
}  // namespace

FitViewModel::FitViewModel(edi::Project& project, edi::work::Worker& worker, ProjectViewModel& owner, QObject* parent)
    : QObject(parent), project_(project), owner_(owner), results_(new FitResultListModel(this)) {
    // One frame per display frame at most: a frame waits for the tick, and the next is calculated only
    // once it is shown (edi::FitJob::frame_shown).
    frame_timer_.setSingleShot(true);
    frame_timer_.setInterval(16);
    connect(&frame_timer_, &QTimer::timeout, this, &FitViewModel::showFrame);
    follow_timer_.setSingleShot(true);
    connect(&follow_timer_, &QTimer::timeout, this, &FitViewModel::followLatest);
    clock_timer_.setInterval(1000);
    connect(&clock_timer_, &QTimer::timeout, this, [this] {
        if (scanning_) {
            setElapsed(duration(static_cast<double>(clock_.elapsed()) / 1000.0));
            showTimeLeft();
        } else if (running_ || waiting_for_data_ || (job_ && job_->running())) {
            // From Start to now: what the wait has been, a download, the solver and Finishing included.
            setElapsed(duration(static_cast<double>(clock_.elapsed()) / 1000.0));
        } else {
            // Refused or cancelled before admission: nothing runs, so the display clock stops.
            clock_timer_.stop();
            clock_from_start_ = false;
        }
    });
    stage_timer_.setInterval(200);
    connect(&stage_timer_, &QTimer::timeout, this, [this] {
        const ProjectViewModel::PublicationScope publication(owner_);
        if (!owner_.retired_) setWorkProgress(job_ ? job_->long_work(std::chrono::seconds(2)) : std::nullopt);
    });
    connect(this, &FitViewModel::iterationsChanged, this, &FitViewModel::syncStepText);
    connect(this, &FitViewModel::workStageChanged, this, &FitViewModel::syncStepText);
    connect(this, &FitViewModel::workDoneChanged, this, &FitViewModel::syncStepText);
    connect(this, &FitViewModel::workTotalChanged, this, &FitViewModel::syncStepText);
    connect(this, &FitViewModel::roundDoneChanged, this, &FitViewModel::syncStepText);
    edi::FitJob::Hooks hooks;
    hooks.started = [this](const edi::FitPreamble& preamble) { started(preamble); };
    hooks.iterated = [this](const edi::IterationRecord& record) { iterated(record); };
    hooks.frame = [this](const edi::FitFrame& shown) { frame(shown); };
    hooks.finished = [this](const edi::FitReport& report) { ended(report); };
    hooks.scan_started = [this](const edi::ScanPreamble& preamble) { scanStarted(preamble); };
    hooks.joint_round = [this](std::size_t done, std::size_t) {
        if (const int count = static_cast<int>(done); count != round_done_) {
            round_done_ = count;
            emit roundDoneChanged();
        }
    };
    hooks.files_completed = [this](const std::vector<edi::ScanFileRecord>& records) { filesCompleted(records); };
    hooks.file_frame = [this](const std::string& file, const edi::FitFrame& shown) { scanFrame(file, shown); };
    // ADR-0116: a parametric fit redraws from its latest iterate (the job sends at most four a second, and the last).
    hooks.parametric_iterate = [this](const edi::ParametricIterate& iterate) { owner_.showParametricIterate(iterate); };
    hooks.finishing = [this] {
        const ProjectViewModel::PublicationScope publication(owner_);
        if (!owner_.retired_) startFitStep(FitStep::Finishing);
    };
    // A save waits for the fit's results files (saveRefusal reads finishing()), so it never holds the fitted model with
    // the files of the fit before.
    hooks.record_writing = [this] {
        if (!std::exchange(record_writing_, true)) ++finishing_;
    };
    hooks.record_written = [this] {
        if (std::exchange(record_writing_, false)) --finishing_;
    };
    hooks.sequence_counted = [this](const edi::FitSequenceCounts& counts) {
        if (!owner_.retired_ && running_) owner_.parameters()->setFitCounts(std::make_pair(counts.free, counts.fixed));
    };
    hooks.sequence_waits = [this] {
        if (!staged_waits_ || !staged_waits_()) return false;
        QTimer::singleShot(100, this, [this] { if (job_) job_->deliver_held(); });
        return true;
    };
    preview_worker_ = std::make_unique<edi::work::Worker>([this](edi::work::Delivery delivery) {
        QMetaObject::invokeMethod(this, std::move(delivery), Qt::QueuedConnection);
    });
    job_ = std::make_unique<edi::FitJob>(project_, worker, std::move(hooks));
    job_->preview_on(preview_worker_.get());
    job_->wait_for_patterns(waitsForView(pattern_updates_));
    job_->send_every_pattern(pattern_updates_ == kCatchUp);
    showRecord();
    sync();
    // Single fits the shown experiment, so what it can fit follows the selection.
    connect(&owner_, &ProjectViewModel::currentExperimentIndexChanged, this, [this] {
        if (!owner_.retired_ && project_.experiments.size() > 1 && !project_.sequential_fit.declared()) sync();
    });
}

void FitViewModel::showRecord() {
    const edi::FitReading fit = edi::recorded_fit(project_);
    if (!fit.held()) {
        return;
    }
    record_note_ = fit.of == edi::FitReading::Of::dataset
                       ? tr(" (%1, not checked on the saved values)").arg(QString::fromStdString(fit.where))
                       : QString();
    // A reopened project knows its last fit's χ², not the one before it. A scan's numbers are its datasets'.
    setProgress(fit.iterations ? QString::number(*fit.iterations) : QString(), chi(fit.reduced_chi_square),
                status_text(shown_status(fit)) + record_note_, recorded_outcome(fit));
    setElapsed(fit.fitting_time ? duration(*fit.fitting_time) : QString());
    results_->setRecord(project_);
}

void FitViewModel::showScan(const ScanSummary& summary, bool scan_last) {
    scan_ = summary;
    scan_last_ = scan_last;
    setScanRefused(false);
    sync();
    emit scanSummaryChanged();
    emit scanFilesChanged();
    emit scanOkChanged();
    emit scanFailedChanged();
    emit scanProgressChanged();
    emit scanProcessedChanged();
    emit scanFittedChanged();
    emit scanTotalChanged();
    // After a single fit on a dataset the status bar and the results window show that fit's own record (also when
    // an Undo or a reopen brings it back).
    if (!scan_last_) {
        showRecord();
        return;
    }
    if (scan_.fitted == 0) {
        // A run that failed or was stopped before its first file still says so, here and in the results window;
        // so does one that skipped every file it reached (no χ² to show).
        setProgress(QString(), QString(), scan_.outcome.isEmpty() ? QString() : outcome_word(scan_.outcome),
                    scan_.outcome);
        setElapsed(scan_.seconds >= 0.0 ? duration(scan_.seconds) : QString());
        results_->setScan(jointView(scan_));
        return;
    }
    // A parametric fit is one fit: its last iteration and joint χ² stay, with its one outcome.
    if (parametric_ && !iterations_.isEmpty()) {
        setProgress(iterations_, goodness_of_fit_, outcome_word(scan_.outcome), scan_.outcome);
    } else {
        setProgress(QString(), chi_range(scan_), outcome_word(scan_.outcome), scan_.outcome);
    }
    setElapsed(scan_.seconds >= 0.0 ? duration(scan_.seconds) : QString());
    results_->setScan(jointView(scan_));
}

void FitViewModel::showScanRefused(const QString& error, const QString& run_outcome, double seconds) {
    scan_.outcome = run_outcome.isEmpty() ? QStringLiteral("refused") : run_outcome;
    scan_.seconds = seconds;
    scan_last_ = true;
    setScanRefused(true);
    sync();
    emit scanSummaryChanged();
    setProgress(QString(), QString(), outcome_word(scan_.outcome), scan_.outcome);
    setElapsed(seconds >= 0.0 ? duration(seconds) : QString());
    results_->setScan(jointView(scan_));
    if (!scan_index_refused_) {
        scan_index_refused_ = true;
        emit refused(error);
    }
}

FitViewModel::~FitViewModel() { close(); }

void FitViewModel::close() {
    invalidateFitUndo();
    accepted_fit_.reset();
    starting_ = undo_target_ = {};
    replaced_backgrounds_.clear();
    candidate_ = stop_rollback_ = manual_since_accepted_ = false;
    trial_files_.clear();
    pending_accept_.reset();
    scan_ending_.reset();
    latest_attempt_ = submitted_attempt_ = finished_attempt_ = native_attempt_ = 0;
    catch_up_.clear();
    caught_up_pending_ = false;
    frame_timer_.stop();
    follow_timer_.stop();
    clock_timer_.stop();
    pending_frame_.reset();
    job_.reset();
    stage_timer_.stop();
    setWorkProgress(std::nullopt);
}

std::uint64_t FitViewModel::beginAttempt() noexcept {
    undo_attempt_ = 0;
    latest_attempt_ = !owner_.retired_ && attempt_serial_ != UINT64_MAX ? ++attempt_serial_ : 0;
    return latest_attempt_;
}
std::uint64_t FitViewModel::prepareNativeCompletion(std::function<void(const edi::FitReport&, bool)> completion,
                                                    std::uint64_t attempt, quint64 owner) {
    if (!attempt || attempt != latest_attempt_) throw std::runtime_error("The original fit attempt is no longer current");
    if (nativeRunning() || waiting_for_data_ || scan_ending_ || native_completion_ || native_completion_serial_ == UINT64_MAX)
        throw std::runtime_error("A native fit is already owned or its completion identity is exhausted");
    native_attempt_ = attempt;
    native_owner_ = owner;
    native_trial_admitted_ = native_opened_trial_ = native_admitted_ = native_scan_ = native_scan_changed_ = false;
    native_took_files_ = false;
    native_completion_ = std::move(completion); // Callback ownership precedes either real start entrance.
    return ++native_completion_serial_;
}
void FitViewModel::discardNativePreparation(std::uint64_t token) noexcept {
    if (native_completion_serial_ == token && !nativeActive()) native_completion_ = {};
}
void FitViewModel::startNative(std::function<void(const edi::FitReport&, bool)> completion, std::uint64_t attempt,
                               quint64 owner) {
    startNativeFit(std::nullopt, std::move(completion), attempt, owner);
}

void FitViewModel::startNativeSequence(edi::FitSequenceOptions options,
                                       std::function<void(const edi::FitReport&, bool)> completion,
                                       std::uint64_t attempt, quint64 owner) {
    startNativeFit(std::move(options), std::move(completion), attempt, owner);
}

void FitViewModel::startNativeFit(std::optional<edi::FitSequenceOptions> sequence,
                                  std::function<void(const edi::FitReport&, bool)> completion, std::uint64_t attempt,
                                  quint64 owner) {
    if (!attempt) attempt = beginAttempt();
    save_patterns_ = true;
    const auto token = prepareNativeCompletion(std::move(completion), attempt, owner);
    const QPointer<FitViewModel> self(this);
    try { startWithData(attempt, std::move(sequence)); }
    catch (...) {
        if (self) self->discardNativePreparation(token);
        throw;
    }
    if (self) self->discardNativePreparation(token);
}

const edi::FitSequencePlan* FitViewModel::beginStagedSequence(
    edi::FitSequenceOptions options, std::uint64_t attempt,
    std::function<void(const std::vector<edi::FitSequenceStageOutcome>&)> fit_ended) {
    // Its plan and copy are taken from the project as it holds its data: no step of it waits for a download, and one
    // without its data is refused in the plan.
    if (!job_ || job_->running() || job_->sequence_begun() || running_ || waiting_for_data_ || native_completion_)
        return nullptr;
    const auto* plan = job_->begin_sequence(std::move(options));
    if (!plan) return nullptr;
    staged_fit_ended_ = std::move(fit_ended);
    staged_finishing_ = false;
    staged_rows_ = false;
    staged_number_ = 0;
    // Its one Undo step goes back to the project as it was now, before the first stage is shown.
    owner_.noteFitStart();
    starting_ = {attempt, std::make_shared<const edi::Project>(project_), accepted_fit_, !manual_since_accepted_,
                 accepted_step_};
    return plan;
}

bool FitViewModel::startStagedFit(std::uint64_t attempt) {
    if (!job_ || !job_->sequence_begun() || job_->running()) return false;
    staged_quiet_ = true;
    const auto quiet = qScopeGuard([this] { staged_quiet_ = false; });
    startWithData(attempt);
    if (!job_->running())
        qCInfo(lcApp, "staged fit not started: %s", qPrintable(owner_.criticalEditRefusal(false, false) + " | " +
               owner_.editReadinessRefusal(false, false)));
    return job_->running();
}

void FitViewModel::setStagedText(const QString& text, const QString& end) {
    const ProjectViewModel::PublicationScope publication(owner_);
    const bool shown = text != staged_text_;
    staged_text_ = text;
    staged_end_ = end;
    if (shown) emit stagedTextChanged();
    if (!owner_.retired_) syncStepText();
}

void FitViewModel::announceStagedFit(const edi::FitSequenceInputs& inputs) {
    const auto& items = owner_.registry_->items();
    const auto name = stagedName(inputs.number, inputs.name, inputs.added, items);
    if (name != staged_name_) {
        staged_name_ = name;
        emit stagedNameChanged();
    }
    QString text = stagedClick(name, inputs.kind, inputs.held, inputs.subset, items);
    // Short enough for the status bar: the one dataset by its name, several by how many of the project's they are.
    if (const auto all = project_.experiments.size(), fitted = inputs.experiments.size(); all > 1 && fitted == 1) {
        text += QStringLiteral(" · ") + QString::fromStdString(inputs.experiments.front());
    } else if (all > 1) {
        text += QStringLiteral(" · ") + (inputs.mode == "independent" ? tr("independent") : tr("joint"));
        if (fitted < all) text += QLatin1Char(' ') + tr("%1 of %2").arg(fitted).arg(all);
    }
    setStagedText(text);
}

bool FitViewModel::abandonStagedSequence() {
    setStagedText({});
    staged_fit_ended_ = {};
    staged_finishing_ = false;
    staged_flags_.clear();
    if (!job_ || !job_->sequence_begun()) return false;
    const bool shown = job_->sequence_shown();
    if (job_->abandon_sequence()) {
        if (shown) showSequenceStart();
        return true;
    }
    staged_abandoning_ = true;
    job_->cancel();
    return true;
}

// An abandoned shown sequence: the start's values are back on the project; the table follows and the pattern is
// calculated again.
void FitViewModel::showSequenceStart() {
    const ProjectViewModel::PublicationScope publication(owner_);
    if (owner_.retired_) return;
    owner_.publish(staged_rows_);
    if (owner_.retired_) return;
    owner_.preview_->recalculate();
}

void FitViewModel::finishStagedSequence(std::function<void(const edi::FitReport&, bool)> completion,
                                        std::uint64_t attempt, std::vector<std::pair<std::string, bool>> flags,
                                        bool relations) {
    if (!job_ || !job_->sequence_begun()) throw std::runtime_error("No staged fit sequence is open");
    staged_finishing_ = true;
    staged_flags_ = std::move(flags);
    staged_relations_ = relations;
    staged_fit_ended_ = {};
    setStagedText({});
    startNativeFit(std::nullopt, std::move(completion), attempt);  // startImpl takes staged_finishing_
}

// A kept stage's reduced chi-square before and after; for one that is not kept, the retained fit's, which the pattern
// on screen is, and the trial's beside it.
QString FitViewModel::stagedChange(const edi::FitSequenceStageOutcome& outcome) {
    if (!std::isfinite(outcome.chi_square_after)) return {};
    if (!std::isfinite(outcome.chi_square_before)) return tr("trial %1").arg(chi(outcome.chi_square_after));
    if (outcome.status == "accepted" || outcome.status == "reduced")
        return QStringLiteral("%1 → %2").arg(chi(outcome.chi_square_before), chi(outcome.chi_square_after));
    return tr("%1 kept, trial %2").arg(chi(outcome.chi_square_before), chi(outcome.chi_square_after));
}

// What a stage frees, in the app's own words (edi ADR-0124): the one place its shown name comes from. A row says its
// group's title, or the category's own (nullptr), with the parameters' table names after it when `named`; with an empty
// title it is the names alone. In the order a name lists them.
namespace {
struct StageWords {
    const char* category;
    std::initializer_list<const char*> terms;  // what a parameter's name starts with; none: every one
    const char* title;                         // nullptr: the category's own
    bool named;
    const char* titled_as = nullptr;           // with no title: the category whose title the row shows
};
const StageWords kStageWords[] = {
    {"linked_structure", {"scale"}, "", true},
    {"cell", {}, nullptr, false},
    {"instrument", {}, "", true},
    {"background", {}, nullptr, false},
    {"instrument_profile", {"broad_"}, QT_TRANSLATE_NOOP("FitViewModel", "Peak broadening"), true},
    {"peak_profile", {"broad_"}, QT_TRANSLATE_NOOP("FitViewModel", "Peak broadening"), true},
    {"peak_profile", {"mixing_"}, QT_TRANSLATE_NOOP("FitViewModel", "Peak mixing"), true},
    {"instrument_profile", {"asym_", "rise_", "decay_"}, QT_TRANSLATE_NOOP("FitViewModel", "Peak asymmetry"), true},
    {"peak_profile", {"asym_", "rise_", "decay_"}, QT_TRANSLATE_NOOP("FitViewModel", "Peak asymmetry"), true},
    {"absorption", {}, nullptr, false},
    {"extinction", {}, nullptr, false},
    {"atom_site", {"fract_"}, QT_TRANSLATE_NOOP("FitViewModel", "Atomic coordinates"), false},
    {"atom_site", {"occupancy"}, QT_TRANSLATE_NOOP("FitViewModel", "Atomic occupancies"), false},
    {"atom_site", {"adp_"}, nullptr, false, "atom_site_aniso"},
    {"atom_site_aniso", {}, nullptr, false},
};
}  // namespace

// A parameter's place in the words above and its table name. One the open project does not have, as in an older
// conversation's report, is read from its path.
namespace {
struct StagedTerm {
    QString category, name, table;
};
StagedTerm staged_term(const QString& path, const QList<ParameterItem*>& items) {
    const auto found = std::find_if(items.begin(), items.end(), [&](const auto* item) { return item->path() == path; });
    if (found != items.end()) return {(*found)->category(), (*found)->name(), (*found)->tableName()};
    static const QRegularExpression grammar(QStringLiteral(R"(([a-z_]+)(?:\[[^\]]*\])?\.(\w+)$)"));
    const auto match = grammar.match(path);
    if (!match.hasMatch()) return {};
    StagedTerm term{match.captured(1), match.captured(2), {}};
    if (term.category == QLatin1String("atom_sites") || term.category == QLatin1String("linked_structures")) term.category.chop(1);
    const auto uid = term.category + QLatin1Char('.') + term.name;
    if (const auto* names = find_parameter_names(uid); names && !names->table.contains(QLatin1String("%1"))) term.table = names->table;
    else {
        try {
            term.table = QString::fromStdString(edi::label(uid.toStdString()));
        } catch (const std::exception&) {
            term.table = QString(term.name).replace(QLatin1Char('_'), QLatin1Char(' '));
        }
    }
    return term;
}
}  // namespace

namespace {
struct StagedPart {
    std::size_t order = 0;
    QString title;
    bool named = true;
    QStringList names;
};
// The parameters by their groups, in the order a name lists them.
std::vector<StagedPart> staged_parts(const std::vector<std::string>& paths, const QList<ParameterItem*>& items) {
    std::vector<StagedPart> parts;
    for (const auto& path : paths) {
        const auto term = staged_term(QString::fromStdString(path), items);
        if (term.category.isEmpty()) continue;
        const auto row = std::find_if(std::begin(kStageWords), std::end(kStageWords), [&](const auto& words) {
            return term.category == QLatin1String(words.category) &&
                   (words.terms.size() == 0 || std::any_of(words.terms.begin(), words.terms.end(), [&](const char* start) { return term.name.startsWith(QLatin1String(start)); }));
        });
        const bool listed = row != std::end(kStageWords);
        const auto title = listed && row->title ? (*row->title ? FitViewModel::tr(row->title) : QString())
                                                : category_presentation(listed && row->titled_as ? QString::fromLatin1(row->titled_as) : term.category).title;
        const auto order = static_cast<std::size_t>(row - std::begin(kStageWords));
        // Two rows of one title, such as the widths of the instrument and of the profile, are one group.
        auto part = std::find_if(parts.begin(), parts.end(), [&](const auto& known) { return known.title == title && (!title.isEmpty() || known.order == order); });
        if (part == parts.end()) part = parts.insert(parts.end(), StagedPart{order, title, !listed || row->named, {}});
        if (!part->names.contains(term.table)) part->names << term.table;
    }
    std::stable_sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.order < b.order; });
    return parts;
}
// The groups with their terms, "Scale, cell, peak broadening U, V, W".
QString staged_words(const std::vector<std::string>& paths, const QList<ParameterItem*>& items, bool sentence) {
    QStringList shown;
    for (const auto& part : staged_parts(paths, items)) {
        // A long list of terms says less than its group.
        const auto names = part.named && (part.title.isEmpty() || part.names.size() <= 4) ? part.names.join(QStringLiteral(", ")) : QString();
        auto text = part.title.isEmpty() ? names : names.isEmpty() ? part.title : part.title + QLatin1Char(' ') + names;
        if (text.isEmpty()) continue;
        // A capital first when it begins a name, and small ones after it but for a name such as TOF.
        if (sentence && shown.isEmpty()) text[0] = text.at(0).toUpper();
        else if (text.size() > 1 && text.at(1).isLower()) text[0] = text.at(0).toLower();
        shown << text;
    }
    return shown.join(QStringLiteral(", "));
}
QString staged_item_name(const QString& path, const QList<ParameterItem*>& items);
// What was held, each parameter as the Held table names it.
QString staged_held(const std::vector<std::string>& paths, const QList<ParameterItem*>& items) {
    QStringList names;
    for (const auto& path : paths) names << staged_item_name(QString::fromStdString(path), items);
    names.removeDuplicates();
    return names.join(QStringLiteral(", "));
}
// A group or a fit at the end by its id alone.
QString staged_id_words(QString id) {
    static const std::map<QString, const char*> known{
        {"first_fit", QT_TRANSLATE_NOOP("FitViewModel", "All selected parameters at once")},
        {"profile.cell", QT_TRANSLATE_NOOP("FitViewModel", "Cell, background and peak widths")},
        {"profile.widths", QT_TRANSLATE_NOOP("FitViewModel", "Size and strain")},
        {"profile.shape", QT_TRANSLATE_NOOP("FitViewModel", "Peak shape")},
        {"profile.pulse", QT_TRANSLATE_NOOP("FitViewModel", "Rise and decay")},
        {"structure.scale", QT_TRANSLATE_NOOP("FitViewModel", "Scale and background")},
        {"structure.coordinates", QT_TRANSLATE_NOOP("FitViewModel", "Atomic coordinates")},
        {"structure.effects", QT_TRANSLATE_NOOP("FitViewModel", "Corrections")},
        {"structure.displacements", QT_TRANSLATE_NOOP("FitViewModel", "Atomic displacements")},
        {"everything", QT_TRANSLATE_NOOP("FitViewModel", "All parameters at once")},
        {"weak_terms", QT_TRANSLATE_NOOP("FitViewModel", "Weakly determined parameters")},
        {"physical_values", QT_TRANSLATE_NOOP("FitViewModel", "Physical values only")},
    };
    const auto key = QString(id).replace(QLatin1Char(' '), QLatin1Char('_'));
    if (const auto found = known.find(key); found != known.end()) return FitViewModel::tr(found->second);
    // Stages named by what the dictionary already names.
    if (key == QLatin1String("structure.moments")) return category_presentation(QStringLiteral("atom_site_moment")).title;
    if (key.startsWith(QLatin1String("effect."))) return category_presentation(key.mid(7)).title;
    id.replace(QLatin1Char('_'), QLatin1Char(' '));
    if (!id.isEmpty()) id[0] = id.at(0).toUpper();
    return id;
}
}  // namespace

QString FitViewModel::stagedName(int number, const std::string& stage, const std::vector<std::string>& added,
                                 const QList<ParameterItem*>& items) {
    QString text;
    if (stage != "first_fit" && stage != "everything") text = staged_words(added, items, true);
    return tr("Step %1: %2").arg(number).arg(text.isEmpty() ? staged_id_words(QString::fromStdString(stage)) : text);
}

// One click of a stage: the stage's name, and a note when the click differs from the stage's own first fit.
QString FitViewModel::stagedClick(const QString& name, const std::string& kind, const std::vector<std::string>& held,
                                  const std::vector<std::string>& subset, const QList<ParameterItem*>& items) {
    QString note;
    if (kind == "retry") note = held.empty() ? tr("retry") : tr("retry, %1 held").arg(staged_held(held, items));
    if (const auto freed = staged_words(subset, items, false); !freed.isEmpty()) note += (note.isEmpty() ? QString() : QStringLiteral(" · ")) + freed;
    return note.isEmpty() ? name : name + QStringLiteral(" · ") + note;
}

// The rules and reasons of a stage in words.
namespace {
QString staged_reason(QString rule) {
    static const std::map<QString, const char*> known{
        {"undetermined", QT_TRANSLATE_NOOP("FitViewModel", "not determined by the data")},
        {"negative", QT_TRANSLATE_NOOP("FitViewModel", "fitted below zero")},
        {"not_lower", QT_TRANSLATE_NOOP("FitViewModel", "did not lower χ²")},
        {"objective_rose", QT_TRANSLATE_NOOP("FitViewModel", "χ² rose")},
        {"correlated", QT_TRANSLATE_NOOP("FitViewModel", "strongly correlated")},
        {"correlation", QT_TRANSLATE_NOOP("FitViewModel", "strongly correlated")},
        {"correlation_after_retry", QT_TRANSLATE_NOOP("FitViewModel", "still strongly correlated after a retry")},
        {"scale", QT_TRANSLATE_NOOP("FitViewModel", "scale not above zero")},
        {"adp_iso", QT_TRANSLATE_NOOP("FitViewModel", "atomic displacement below zero")},
        {"adp_tensor", QT_TRANSLATE_NOOP("FitViewModel", "displacement tensor not positive definite")},
        {"coordinate", QT_TRANSLATE_NOOP("FitViewModel", "far from its start and not told by the data")},
        {"occupancy", QT_TRANSLATE_NOOP("FitViewModel", "occupancy outside 0 to 1")},
        {"extinction", QT_TRANSLATE_NOOP("FitViewModel", "extinction below zero")},
        {"cell", QT_TRANSLATE_NOOP("FitViewModel", "cell not possible")},
        {"width", QT_TRANSLATE_NOOP("FitViewModel", "peak width not above zero")},
        {"width_gauss", QT_TRANSLATE_NOOP("FitViewModel", "peak width not above zero")},
        {"non_finite", QT_TRANSLATE_NOOP("FitViewModel", "not a number")},
        {"non_finite_objective", QT_TRANSLATE_NOOP("FitViewModel", "χ² is not a number")},
        {"component_degraded", QT_TRANSLATE_NOOP("FitViewModel", "this dataset fits worse")},
        {"component_metric", QT_TRANSLATE_NOOP("FitViewModel", "this dataset's agreement could not be compared")},
        {"objective", QT_TRANSLATE_NOOP("FitViewModel", "χ² could not be compared")},
        {"cell_anchor", QT_TRANSLATE_NOOP("FitViewModel", "this dataset's cell could not be checked")},
        {"missing_covariance", QT_TRANSLATE_NOOP("FitViewModel", "the uncertainties could not be calculated")},
        {"engine_refusal", QT_TRANSLATE_NOOP("FitViewModel", "the fit could not run")},
        {"max_iterations", QT_TRANSLATE_NOOP("FitViewModel", "stopped at the iteration limit")},
        {"not_converged", QT_TRANSLATE_NOOP("FitViewModel", "did not converge")},
        {"cancelled", QT_TRANSLATE_NOOP("FitViewModel", "stopped")},
        {"no_remaining_subset", QT_TRANSLATE_NOOP("FitViewModel", "nothing left to fit")},
        {"nothing_to_fit", QT_TRANSLATE_NOOP("FitViewModel", "nothing left to fit")},
        {"no_eligible_parameter", QT_TRANSLATE_NOOP("FitViewModel", "no parameter to fit")},
        {"fitted_population_changed", QT_TRANSLATE_NOOP("FitViewModel", "the fitted points changed")},
        {"mixed_site_relation_refused", QT_TRANSLATE_NOOP("FitViewModel", "the constraint of the shared site could not be set")},
        {"fcj_relation_refused", QT_TRANSLATE_NOOP("FitViewModel", "the constraint of the peak asymmetry could not be set")},
        {"magnetic_scale_relation_refused", QT_TRANSLATE_NOOP("FitViewModel", "the constraint of the magnetic scale could not be set")},
        {"no_tie", QT_TRANSLATE_NOOP("FitViewModel", "no constraint to release")},
        {"relation_only", QT_TRANSLATE_NOOP("FitViewModel", "set by constraints alone")},
        {"same_selection", QT_TRANSLATE_NOOP("FitViewModel", "the same parameters as before")},
        {"no_anchor", QT_TRANSLATE_NOOP("FitViewModel", "needs a fixed cell or another dataset")},
        {"user_apertures", QT_TRANSLATE_NOOP("FitViewModel", "both apertures are given")},
        {"difference_pattern", QT_TRANSLATE_NOOP("FitViewModel", "not fitted with a difference pattern")},
        {"no_data", QT_TRANSLATE_NOOP("FitViewModel", "not fitted: no data in the fitted range")},
        {"dense_background", QT_TRANSLATE_NOOP("FitViewModel", "not fitted: more than one background point for ten data points")},
        {"not_planned", QT_TRANSLATE_NOOP("FitViewModel", "not part of Auto fit")},
        {"unsupported_fit_kind", QT_TRANSLATE_NOOP("FitViewModel", "this kind of fit is not supported")},
        {"first_fit", QT_TRANSLATE_NOOP("FitViewModel", "one fit of everything selected was enough")},
        {"everything", QT_TRANSLATE_NOOP("FitViewModel", "one fit of everything ended it")},
        {"groups", QT_TRANSLATE_NOOP("FitViewModel", "fitted group by group: the fit of everything at once was undone")},
        {"ticked_groups", QT_TRANSLATE_NOOP("FitViewModel", "fitted group by group: the fit of everything selected at once was undone")},
        {"too_many_fits", QT_TRANSLATE_NOOP("FitViewModel", "Auto fit had reached its limit of fits")},
        {"only_suggested", QT_TRANSLATE_NOOP("FitViewModel", "improves the fit: check whether your sample has it")},
        {"too_many_iterations", QT_TRANSLATE_NOOP("FitViewModel", "stopped: it took more iterations than it may")},
        {"phase_not_seen", QT_TRANSLATE_NOOP("FitViewModel", "the data do not show this phase")},
        {"no_structure", QT_TRANSLATE_NOOP("FitViewModel", "no structure to fit")},
        {"widths_from_instrument_file", QT_TRANSLATE_NOOP("FitViewModel", "none to fit: the peak widths stay those of the instrument file")},
        {"higher_end", QT_TRANSLATE_NOOP("FitViewModel", "the other fit of the same parameters ended lower")},
        {"mixing_outside", QT_TRANSLATE_NOOP("FitViewModel", "the pseudo-Voigt mixing is outside 0 to 1")},
        {"group_split", QT_TRANSLATE_NOOP("FitViewModel", "tried again in two parts")},
        {"phase_scales", QT_TRANSLATE_NOOP("FitViewModel", "scales and background alone, to see which phases are there")},
        {"no_real_improvement", QT_TRANSLATE_NOOP("FitViewModel", "no real improvement: off again")},
        {"value_not_physical", QT_TRANSLATE_NOOP("FitViewModel", "value not physical: off again")},
        {"no_sign", QT_TRANSLATE_NOOP("FitViewModel", "not tried: nothing points to it")},
        {"modes_keep_it", QT_TRANSLATE_NOOP("FitViewModel", "fixed by the parent space group of the magnetic modes")},
    };
    // What went before the reason itself, and a held parameter's stage.
    for (const auto* lead : {"reduced_set_failed:", "check_failed:", "check_unavailable:", "physical_check:"})
        if (rule.startsWith(QLatin1String(lead))) rule.remove(0, static_cast<qsizetype>(std::strlen(lead)));
    const auto text = [&](const QString& token) {
        const auto found = known.find(token);
        return found == known.end() ? QString() : FitViewModel::tr(found->second);
    };
    if (const auto whole = text(rule); !whole.isEmpty()) return whole;
    const auto head = rule.section(QLatin1Char(':'), 0, 0), rest = rule.section(QLatin1Char(':'), 1).trimmed();
    // not_converged:max_iterations, calibration:no_anchor
    if (const auto inner = text(rest); !inner.isEmpty()) return inner;
    if (auto said = text(head); !said.isEmpty() && !rest.isEmpty()) {
        if (head == QLatin1String("not_converged")) return said;
        if (head == QLatin1String("engine_refusal")) return said + QStringLiteral(": ") + rest;
        // An atom by its label, a dataset or a structure by its name.
        static const QRegularExpression row(QStringLiteral(R"(\[([^\[\]]*)\]$)"));
        const auto match = row.match(rest);
        return (match.hasMatch() ? match.captured(1) : rest) + QStringLiteral(": ") + said;
    }
    return rule.replace(QLatin1Char('_'), QLatin1Char(' '));
}
}  // namespace

// A parameter as the tables name it, and a reason that lists parameters by their paths.
namespace {
QString staged_item_name(const QString& path, const QList<ParameterItem*>& items) {
    const auto found = std::find_if(items.begin(), items.end(), [&](const auto* item) { return item->path() == path; });
    if (found == items.end()) {
        static const QRegularExpression row(QStringLiteral(R"(\[([^\]]*)\]\.\w+$)"));
        const auto match = row.match(path);
        const auto term = staged_term(path, items);
        if (term.category.isEmpty()) return path;
        return match.hasMatch() ? match.captured(1) + QLatin1Char(' ') + term.table : term.table;
    }
    const auto& item = **found;
    QSet<QString> blocks;
    for (const auto* other : items)
        if ((other->blockKind() == QLatin1String("experiment")) == (item.blockKind() == QLatin1String("experiment"))) blocks.insert(other->blockName());
    QStringList parts{blocks.size() > 1 ? item.blockName() : QString(), item.rowLabel(), item.tableName()};
    parts.removeAll(QString());
    return parts.join(QLatin1Char(' '));
}
// "rule:path path; rule:path" names its parameters as the tables do, one rule once.
QString staged_said(const std::string& reason, const QList<ParameterItem*>& items) {
    std::vector<std::pair<QString, QStringList>> parts;
    for (const auto& clause : QString::fromStdString(reason).split(QStringLiteral("; "), Qt::SkipEmptyParts)) {
        QString rule = clause;
        QStringList names;
        for (qsizetype colon = clause.indexOf(QLatin1Char(':')); colon >= 0 && names.isEmpty(); colon = clause.indexOf(QLatin1Char(':'), colon + 1)) {
            for (const auto& path : clause.mid(colon + 1).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                // Its last part is a parameter's; an atom's or a dataset's own rule is said by staged_reason.
                static const QRegularExpression parameter(QStringLiteral(R"(^(structure|experiment)s?\b.*\.\w+$)"));
                if (!parameter.match(path).hasMatch() || path.endsWith(QLatin1Char(']'))) break;
                names << staged_item_name(path, items);
            }
            if (!names.isEmpty()) rule = clause.left(colon);
        }
        const auto text = staged_reason(rule);
        const auto same = std::find_if(parts.begin(), parts.end(), [&](const auto& part) { return part.first == text; });
        if (same == parts.end()) parts.emplace_back(text, names);
        else for (const auto& name : names) if (!same->second.contains(name)) same->second << name;
    }
    QStringList shown;
    for (const auto& [text, names] : parts)
        shown << (names.isEmpty() ? text : QStringLiteral("%1: %2").arg(names.join(QStringLiteral(", ")), text));
    return shown.join(QStringLiteral("; "));
}
}  // namespace

// Every click of a stage as the chat's steps and the closing table show it. The last one ends the stage, so it carries
// the stage's result; one before it, a trial that was not kept or a dataset's own cell fit, carries its own.
QList<FitViewModel::StagedClick> FitViewModel::stagedClicks(int number, const edi::FitSequenceStageOutcome& outcome, const QList<ParameterItem*>& items) {
    const auto name = stagedName(number, outcome.name, outcome.added.empty() ? outcome.tried : outcome.added, items);
    QList<StagedClick> clicks;
    const auto subset = [&](std::size_t click) { return click < outcome.subsets.size() ? outcome.subsets[click] : std::vector<std::string>(); };
    for (std::size_t i = 0; i + 1 < outcome.fits.size(); ++i) {
        const auto& fit = outcome.fits[i];
        const auto trial = !std::isfinite(fit.chi_square) ? QString()
                           : std::isfinite(outcome.chi_square_before) ? tr("%1 kept, trial %2").arg(chi(outcome.chi_square_before), chi(fit.chi_square))
                                                                      : tr("trial %1").arg(chi(fit.chi_square));
        clicks.append({stagedClick(name, fit.kind, fit.held, subset(i), items), trial,
                       fit.reason.empty() ? tr("continued") : fit.reason == "phase_scales" ? staged_said(fit.reason, items) : tr("rejected: %1").arg(staged_said(fit.reason, items)), fit.rwp, fit.iterations, false});
    }
    auto ended = QString::fromStdString(outcome.status).replace(QLatin1Char('_'), QLatin1Char(' '));
    const auto* last = outcome.fits.empty() ? nullptr : &outcome.fits.back();
    // What was held without another fit to say so in its note.
    if (const auto told = last ? last->held.size() : 0; outcome.retry_removed.size() > told)
        ended = tr("%1, held: %2").arg(ended, staged_held({outcome.retry_removed.begin() + static_cast<std::ptrdiff_t>(told), outcome.retry_removed.end()}, items));
    // An older report says that a trial was undone and what was held then, not which fits ran.
    if (!last && outcome.undone && std::isfinite(outcome.chi_square_trial)) ended += tr(", undone trial %1").arg(chi(outcome.chi_square_trial));
    if (outcome.status != "accepted" && !outcome.reason.empty()) ended += QStringLiteral(": ") + staged_said(outcome.reason, items);
    if (outcome.many_iterations) ended += QStringLiteral("; ") + tr("anomaly: more iterations than a step should need");
    clicks.append({last ? stagedClick(name, last->kind, last->held, subset(outcome.fits.size() - 1), items) : name, stagedChange(outcome), ended,
                   outcome.rwp, last ? last->iterations : outcome.iterations, true});
    return clicks;
}

QString FitViewModel::stagedTables(const edi::FitSequenceReport& report, const QList<ParameterItem*>& items) {
    const auto escaped = [](QString cell) {
        static const QRegularExpression special(QStringLiteral(R"(([\\`*_{}<>#|~$]))"));
        // A bracket as an entity: the chat reads \[ as the start of a formula.
        return cell.replace(special, QStringLiteral("\\\\1")).replace(QLatin1Char('['), QStringLiteral("&#91;")).replace(QLatin1Char(']'), QStringLiteral("&#93;"));
    };
    const auto row = [&](QStringList cells) {
        for (auto& cell : cells) cell = escaped(cell);
        return QStringLiteral("| %1 |\n").arg(cells.join(QLatin1String(" | ")));
    };
    const auto words = [](const std::string& token) { return QString::fromStdString(token).replace(QLatin1Char('_'), QLatin1Char(' ')); };
    // A single crystal's factors are R(F²) and wR(F²), which the dictionary names by the sample form; they have no Rexp.
    const bool crystal = report.family == edi::FitSequenceFamily::SingleCrystalCw || report.family == edi::FitSequenceFamily::SingleCrystalTof;
    const std::string form = crystal ? edi::token(edi::SampleFormEnum::SINGLE_CRYSTAL) : std::string();
    const auto factor_name = [&](const char* uid) { return QString::fromStdString(edi::label(uid, form)); };
    const auto factor_text = [&](const char* uid, const std::optional<double>& value) {
        return value && std::isfinite(*value) ? QString::fromStdString(edi::shown_text(uid, *value, form) + " " + edi::units_label(uid, form)) : QStringLiteral("—");
    };
    QString text;
    // Several datasets: say whether each stage fitted them one by one or together, as the χ² below pools them either way.
    if (report.experiments.size() > 1 && report.mode == "independent")
        text += tr("The datasets were fitted independently: each step fits each dataset on its own; the χ² below pools them.") + QStringLiteral("\n\n");
    else if (report.experiments.size() > 1 && report.mode == "joint")
        text += tr("The datasets were fitted jointly: each step fits them all together.") + QStringLiteral("\n\n");
    const auto rows = report.in_order();
    if (std::all_of(rows.begin(), rows.end(), [](const auto* outcome) { return outcome->status == "skipped"; }))
        text = tr("No fit ran: %1.").arg(report.reason.empty() ? words(report.status) : staged_said(report.reason, items)) + QLatin1Char('\n');
    else
        text = row({tr("Step"), tr("Kept"), tr("χ² before → after"), factor_name("fit_result.prof_wr_factor"), tr("Iterations"), tr("Outcome")}) + QStringLiteral("| --- | --- | --- | --- | --- | --- |\n");
    int number = 0;
    const auto stage = [&](const edi::FitSequenceStageOutcome& outcome) {
        if (outcome.status == "skipped") return;  // it fitted nothing
        const bool kept = outcome.status == "accepted" || outcome.status == "reduced";
        ++number;
        for (const auto& click : stagedClicks(number, outcome, items)) {
            const auto factor = factor_text("fit_result.prof_wr_factor", click.rwp);
            // How many of the parameters it tried the stage kept; a closing fit adds none of its own.
            const auto count = !click.last || outcome.tried.empty() ? QStringLiteral("—") : tr("%1 of %2").arg(outcome.accepted.size()).arg(outcome.tried.size());
            text += row({click.name, count, click.change, (click.last && kept) || !click.rwp ? factor : tr("trial %1").arg(factor),
                         click.iterations < 0 ? QStringLiteral("—") : QString::number(click.iterations), click.ended});
        }
    };
    for (const auto* outcome : rows) stage(*outcome);
    // The agreement of what was kept, for each dataset and for all of them together; with nothing kept, that of the
    // last fit, named as a trial the project does not hold.
    if (report.rwp || report.trial) {
        const auto agreement = [&](const QString& name, double chi_square, const std::optional<double>& rp, const std::optional<double>& rwp,
                                   const std::optional<double>& rexp) {
            QStringList cells{name, std::isfinite(chi_square) ? chi(chi_square) : QStringLiteral("—"), factor_text("fit_result.prof_r_factor", rp),
                              factor_text("fit_result.prof_wr_factor", rwp)};
            if (!crystal) cells << factor_text("fit_result.prof_wr_expected", rexp);
            return row(cells);
        };
        QStringList names{tr("Agreement"), factor_name("fit_result.reduced_chi_square"), factor_name("fit_result.prof_r_factor"), factor_name("fit_result.prof_wr_factor")};
        if (!crystal) names << factor_name("fit_result.prof_wr_expected");
        text += QLatin1Char('\n') + row(names) + QStringLiteral("| --- | --- | --- | --- |") + (crystal ? QString() : QStringLiteral(" --- |")) + QLatin1Char('\n');
        if (report.banks.size() > 1)
            for (const auto& bank : report.banks)
                // No reduced χ² of its own: the free parameters are not all one dataset's.
                text += agreement(QString::fromStdString(bank.name), std::numeric_limits<double>::quiet_NaN(), bank.rp, bank.rwp, bank.rexp);
        if (report.rwp)
            text += agreement(report.banks.size() > 1 ? tr("All datasets") : tr("Final fit"), report.reduced_chi_square, report.rp, report.rwp, report.rexp);
        else {
            // The datasets the trial covered, whenever the run had more than one.
            QString label = tr("Last trial, not kept");
            if (report.experiments.size() > 1 && !report.trial->scope.empty()) {
                QStringList datasets;
                for (const auto& name : report.trial->scope) datasets << QString::fromStdString(name);
                label += QStringLiteral(" (") + datasets.join(QStringLiteral(", ")) + QLatin1Char(')');
            }
            // Each dataset's own factors, as for a kept fit, so the one that fitted poorly shows.
            for (const auto& bank : report.trial->banks)
                text += agreement(tr("%1, not kept").arg(QString::fromStdString(bank.name)), std::numeric_limits<double>::quiet_NaN(),
                                  bank.rp, bank.rwp, bank.rexp);
            text += agreement(label, report.trial->reduced_chi_square, report.trial->rp, report.trial->rwp, report.trial->rexp);
        }
    }
    if (edi::fit_sequence_nothing_else(report))
        text += QLatin1Char('\n') + tr("The one fit of everything was not kept and nothing else could be tried: the last kept result stands.") +
                QLatin1Char('\n');
    if (!report.held.empty()) {
        text += QLatin1Char('\n') + row({tr("Held"), tr("At"), tr("Why")}) + QStringLiteral("| --- | --- | --- |\n");
        for (const auto& held : report.held) {
            const auto path = QString::fromStdString(held.path);
            const auto term = staged_term(path, items);
            QString value = QStringLiteral("—");
            if (std::isfinite(held.value)) {
                try {
                    value = QString::fromStdString(edi::display_text((term.category + QLatin1Char('.') + term.name).toStdString(), held.value));
                } catch (const std::exception&) {
                    value = QString::number(held.value);
                }
            }
            text += row({staged_item_name(path, items), value, staged_reason(QString::fromStdString(held.rule))});
        }
    }
    for (const auto& warning : report.warnings)
        text += QLatin1Char('\n') + escaped(QString::fromStdString(warning.message)) + QLatin1Char('\n');
    return text;
}

// An older conversation saved the report only as its plain text, with every parameter's value: read back, so the chat
// shows it as a new one. Empty for a text that is not that report.
QString FitViewModel::savedTables(const QString& saved, const QList<ParameterItem*>& items) {
    if (saved.startsWith(QLatin1Char('|')) || saved.startsWith(tr("No fit ran"))) return savedMarkdown(saved);
    if (!saved.startsWith(QLatin1String("Fit: ")) || (!saved.contains(QLatin1String("\nParameter | Start | Value | Unit | Step\n")) && !saved.contains(QLatin1String("\nParameter | Start | Value | Unit | Stage\n")))) return {};
    edi::FitSequenceReport report;
    const auto number = [](const QString& text) {
        bool ok = false;
        const double value = text.trimmed().toDouble(&ok);
        return ok ? value : std::numeric_limits<double>::quiet_NaN();
    };
    // "Rp 4.82 %  Rwp 7.08 %  Rexp 1.91 %", a single crystal's "R(F²) 3.10 %  wR(F²) 7.90 %"
    const auto factor = [&](const QString& line, const std::string& label) -> std::optional<double> {
        const QRegularExpression at(QStringLiteral("(?:^|\\s)%1 ([0-9.]+) %").arg(QRegularExpression::escape(QString::fromStdString(label))));
        const auto match = at.match(line);
        return match.hasMatch() ? std::optional(match.captured(1).toDouble() / 100.0) : std::nullopt;
    };
    // The factors by the dictionary's labels, which the report was written with.
    static const auto rp = edi::label("fit_result.prof_r_factor"), rexp = edi::label("fit_result.prof_wr_expected"),
                      rwp_label = edi::label("fit_result.prof_wr_factor"),
                      crystal_r = edi::label("fit_result.prof_r_factor", "single crystal"),
                      crystal_wr = edi::label("fit_result.prof_wr_factor", "single crystal");
    const auto factors = [&](const QString& line, auto& into) {
        into.rp = factor(line, rp), into.rexp = factor(line, rexp);
        auto rwp = factor(line, rwp_label);
        if (line.contains(QString::fromStdString(crystal_r))) {
            report.family = edi::FitSequenceFamily::SingleCrystalCw;
            into.rp = factor(line, crystal_r);
            rwp = factor(line, crystal_wr);
        }
        return rwp;
    };
    const auto paths = [](const QString& list) {
        std::vector<std::string> out;
        for (const auto& path : list.split(QStringLiteral(", "), Qt::SkipEmptyParts)) out.push_back(path.trimmed().toStdString());
        return out;
    };
    static const QRegularExpression first(QStringLiteral(R"(^Fit: (\w+)(?: \((.*)\))?$)")), chi_line(QStringLiteral(R"(^Reduced chi-square: (\S+))")),
        trial_line(QStringLiteral(R"(^Last trial, not kept \(([^;)]*)(?:; datasets? ([^)]*))?\): reduced chi-square (\S+))"));
    enum class In { Figures, Relations, Parameters, Held, Moments, Stages } in = In::Figures;
    const auto lines = saved.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto& line = lines.at(i);
        if (line.isEmpty()) continue;
        if (line == QLatin1String("Relations")) in = In::Relations;
        else if (line.startsWith(QLatin1String("Parameter | Start |"))) in = In::Parameters;
        else if (line == QLatin1String("Held by a rule | Rule")) in = In::Held;
        else if (line.startsWith(QLatin1String("Moment set by the magnetic modes |"))) in = In::Moments;
        else if (in == In::Figures) {
            if (const auto match = first.match(line); match.hasMatch()) {
                report.status = match.captured(1).toStdString();
                report.reason = match.captured(2).toStdString();
            } else if (line.startsWith(QLatin1String("Datasets "))) report.experiments = paths(line.mid(9));
            else if (line.startsWith(QLatin1String("Warning: "))) {
                edi::FitValueWarning warning;
                warning.message = line.mid(9).toStdString();
                report.warnings.push_back(std::move(warning));
            } else if (const auto value = chi_line.match(line); value.hasMatch()) report.reduced_chi_square = number(value.captured(1));
            else if (const auto trial = trial_line.match(line); trial.hasMatch()) {
                report.trial.emplace();
                report.trial->stage = trial.captured(1).toStdString();
                report.trial->scope = paths(trial.captured(2));
                report.trial->reduced_chi_square = number(trial.captured(3));
                report.trial->rwp = factors(line, *report.trial);
            } else if (line.startsWith(QString::fromStdString(rp) + QLatin1Char(' ')) || line.startsWith(QString::fromStdString(crystal_r) + QLatin1Char(' '))) report.rwp = factors(line, report);
            else if (line.startsWith(QLatin1String("  "))) {
                edi::FitSequenceBank bank;
                bank.name = line.trimmed().section(report.trial ? QStringLiteral(": ") : QStringLiteral("  "), 0, 0).toStdString();
                if (const auto rwp = factors(line, bank)) bank.rwp = *rwp;
                (report.trial ? report.trial->banks : report.banks).push_back(std::move(bank));
            }
        } else if (const auto cells = line.split(QStringLiteral(" | ")); in == In::Held && (cells.size() == 3 || cells.size() == 7)) {
            edi::FitSequenceHeld held{cells.at(0).toStdString(), cells.at(1).toStdString(), number(cells.at(2))};
            const auto stated = [&](qsizetype at) {
                const double value = cells.size() == 7 ? number(cells.at(at)) : std::numeric_limits<double>::quiet_NaN();
                return std::isfinite(value) ? std::optional(value) : std::nullopt;
            };
            held.fitted = stated(3);
            held.fitted_su = stated(4);
            held.chi_square_fitted = stated(5);
            held.chi_square_held = stated(6);
            report.held.push_back(std::move(held));
        }
        // A stage by its χ² before and after, which their heading has in words.
        else if (cells.size() >= 4 && !line.startsWith(QLatin1Char(' ')) && !line.startsWith(QLatin1String("Step | Status |")) && !line.startsWith(QLatin1String("Stage | Status |")) && cells.at(2).contains(QStringLiteral(" → "))) {
            in = In::Stages;
            edi::FitSequenceStageOutcome stage;
            static const QRegularExpression scoped(QStringLiteral(R"(^(\w+)(?: \((.*)\))?$)"));
            const auto named = scoped.match(cells.at(0));
            stage.name = named.captured(1).toStdString();
            stage.scope = named.captured(2).toStdString();
            stage.status = cells.at(1).toStdString();
            stage.chi_square_before = number(cells.at(2).section(QStringLiteral(" → "), 0, 0));
            stage.chi_square_after = number(cells.at(2).section(QStringLiteral(" → "), 1));
            // Rwp and the iterations came later than the first saved reports.
            stage.iterations = -1;
            if (cells.size() >= 6) {
                stage.rwp = factor(QString::fromStdString(rwp_label) + QLatin1Char(' ') + cells.at(3), rwp_label);
                stage.iterations = cells.at(4).section(QLatin1Char(' '), 0, 0).toInt();
                stage.many_iterations = cells.at(4).contains(QLatin1String("anomaly"));
            }
            // The solver's own word for why it stopped follows the reason.
            auto reason = cells.last();
            static const QRegularExpression stopped(QStringLiteral(R"((?:^| )[a-z_]+$)"));
            if (reason.contains(QLatin1Char(' ')) && !reason.contains(QLatin1String("engine_refusal"))) reason.remove(stopped);
            stage.reason = reason.trimmed().toStdString();
            for (; i + 1 < lines.size() && lines.at(i + 1).startsWith(QLatin1Char(' ')); ++i) {
                const auto detail = lines.at(i + 1).trimmed();
                if (detail.startsWith(QLatin1String("Tried "))) stage.tried = paths(detail.mid(6));
                else if (detail.startsWith(QLatin1String("Accepted "))) stage.accepted = paths(detail.mid(9));
                else if (const auto held = detail.indexOf(QLatin1String("retry held ")); detail.startsWith(QLatin1String("Undid trial ")) && held >= 0) {
                    stage.undone = true;
                    stage.retry_removed = paths(detail.mid(held + 11));
                    stage.chi_square_trial = number(detail.mid(12).section(QLatin1Char(' '), 0, 0));
                }
            }
            report.stages.push_back(std::move(stage));
        }
    }
    return stagedTables(report, items);
}

// The tables as an earlier version drew them: without the values and the link it wrote into them, and with the stages
// named as now. What is already so stays as it is.
QString FitViewModel::savedMarkdown(const QString& saved) {
    QStringList shown;
    int number = 0;
    bool stages = false, values = false;
    for (auto line : saved.split(QLatin1Char('\n'))) {
        if (line.contains(QLatin1String("](edi:report)"))) continue;
        if (line.startsWith(QLatin1String("| Parameter |"))) values = true;
        // Earlier versions called a step a stage.
        if (line.startsWith(QLatin1String("| Stage "))) line.replace(2, 5, tr("Step"));
        if (line.startsWith(QLatin1String("| ") + tr("Step") + QLatin1String(" |"))) stages = true;
        if (line.isEmpty()) stages = values = false;
        if (values) continue;
        if (stages && !line.startsWith(QLatin1String("| ") + tr("Step")) && !line.startsWith(QLatin1String("| ---"))) {
            static const QRegularExpression numbered(QStringLiteral(R"(^\| \d+: )")), first(QStringLiteral(R"(^\| ([^|]*?) \|)"));
            ++number;
            if (numbered.match(line).hasMatch()) line.insert(2, tr("Step") + QLatin1Char(' '));
            else if (const auto cell = first.match(line); cell.hasMatch())
                line.replace(2, cell.capturedLength(1), tr("Step %1: %2").arg(number).arg(staged_id_words(cell.captured(1).remove(QLatin1Char('\\')))));
        }
        shown << line;
    }
    while (!shown.isEmpty() && shown.constLast().isEmpty()) shown.removeLast();
    return shown.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QList<ParameterItem*> FitViewModel::parameterItems() const { return owner_.registry_ ? owner_.registry_->items() : QList<ParameterItem*>{}; }

// Which standard fit the project's result is of: the id its adoption wrote into the result's message (edi::FitJob), which
// a save keeps as it is; empty for any other result.
QString FitViewModel::resultKeyOf(const edi::FitResultRecord& result) {
    static const QRegularExpression id(QStringLiteral(R"(, fit ([0-9a-f]{32})$)"));
    return result.held() ? id.match(QString::fromStdString(result.message)).captured(1) : QString();
}

// The sequence's own fields of the project around an edit of the assistant's that shows it.
std::vector<std::pair<std::string, bool>> FitViewModel::stagedOwned() const {
    return job_ ? job_->sequence_owned() : std::vector<std::pair<std::string, bool>>{};
}
void FitViewModel::stagedWrote(const std::vector<std::pair<std::string, bool>>& owned) {
    if (job_) job_->sequence_wrote(owned);
}

// Offers the Undo that takes back what a staged fit left and the sequence did not keep: an entry of the project's own
// history, so the Undo button does it. False when there is nothing to take back. Offered once; called again until it is
// done.
bool FitViewModel::offerStagedUndo() {
    if (owner_.staged_undo_) return true;
    auto back = job_ ? job_->sequence_back() : std::nullopt;
    if (!back) return false;
    // The step goes from the values the sequence keeps to those the stage left, which the project holds now.
    edi::Project kept(project_);
    edi::Edit::restore_relations(kept, *back)();
    const auto everything = edi::Footprint::document();
    edi::History::Step step;
    step.folder = edi::link_folder(project_);
    step.assistant = true;
    step.changes = edi::changed_slots(edi::capture(kept, everything), edi::capture(project_, everything));
    auto extra = std::make_shared<ProjectViewModel::StepExtra>();
    extra->staged_back = true;
    step.extra = std::move(extra);
    const edi::History::Id id = owner_.history_.commit(std::move(step));
    owner_.history_.settle(id);
    owner_.staged_writes_.push_back({id, *back, *back, {}, false});
    owner_.staged_undo_ = id;
    owner_.syncUndo();
    return true;
}

// The background the sequence estimated for an experiment that holds none, before its first fit.
bool FitViewModel::showStagedBackground() {
    if (!job_) return false;
    const ProjectViewModel::PublicationScope publication(owner_);
    if (!job_->show_sequence_background()) return false;
    staged_rows_ = true;
    showSequenceStart();
    return true;
}

// The values the next staged fit starts from, where they differ from those shown.
bool FitViewModel::showStagedInputs() {
    if (!job_) return false;
    const ProjectViewModel::PublicationScope publication(owner_);
    auto before = edi::capture_relations(project_);
    if (!job_->show_sequence_inputs()) return false;
    owner_.staged_writes_.push_back({owner_.newestStep(), std::move(before), edi::capture_relations(project_), {}, true});
    showSequenceStart();
    return true;
}

// One fit of a staged sequence has ended: the fit is idle again until the next press, and the status bar shows the
// stage's own reduced chi-square before and after.
void FitViewModel::stagedFitEnded(const std::vector<edi::FitSequenceStageOutcome>& outcomes) {
    const ProjectViewModel::PublicationScope publication(owner_);
    const bool shown = job_->sequence_shown();
    const bool abandoned = std::exchange(staged_abandoning_, false) && job_->abandon_sequence();
    submitted_attempt_ = 0;
    native_completion_ = {};  // a press's completion belongs to its stage only; the sequence answers at its end
    frame_timer_.stop();
    follow_timer_.stop();
    clock_timer_.stop();
    stage_timer_.stop();
    pending_frame_.reset();
    setWorkProgress(std::nullopt);
    if (owner_.retired_) return;
    setRunning(false);
    if (owner_.retired_) return;
    // What the result is to the sequence, said before the next edit or click.
    const auto trial = abandoned ? edi::FitTrial::None : job_->sequence_trial();
    setStagedText(abandoned ? QString() : staged_text_,
                  trial == edi::FitTrial::Kept           ? tr("accepted")
                  : trial == edi::FitTrial::Rejected     ? tr("rejected")
                  : trial == edi::FitTrial::Intermediate ? tr("continues")
                                                         : QString());
    if (owner_.retired_) return;
    // The fit's values and pattern on screen, kept or not; after a stop, the start's back (ADR-0124).
    if (abandoned) {
        if (shown) showSequenceStart();
    } else {
        const bool noted = owner_.staged_fit_hold_;
        auto before = noted ? edi::capture_relations(project_) : edi::RelationsUndo{};
        bool pattern = true;
        if (job_->show_sequence_stage(&pattern)) {
            if (noted)
                owner_.staged_writes_.push_back({owner_.newestStep(), std::move(before), edi::capture_relations(project_), {}, true});
            // Recorded: the sequence's one step holds these values, or they go back with it.
            owner_.publishFit(true);
            if (owner_.retired_) return;
            if (!pattern) owner_.preview_->recalculate();  // an edit made meanwhile: the pattern is the project's own
        }
    }
    if (owner_.retired_) return;
    const auto last = std::find_if(outcomes.rbegin(), outcomes.rend(), [](const auto& outcome) { return outcome.status != "skipped"; });
    staged_number_ += static_cast<int>(std::count_if(outcomes.begin(), outcomes.end(), [](const auto& outcome) { return outcome.status != "skipped"; }));
    if (last != outcomes.rend())
        setProgress(QString(), stagedChange(*last),
                    tr("%1: %2").arg(stagedClicks(staged_number_, *last, owner_.registry_->items()).constLast().name, QString::fromStdString(last->status)),
                    QString());
    if (owner_.retired_) return;
    if (const auto told = staged_fit_ended_) told(outcomes);
}

void FitViewModel::start() {
    if (!native_completion_ && userFitLocked()) {
        emit refused(tr("The assistant is working: wait for it to finish, or stop it, before you fit"));
        return;
    }
    noteShownExperiment();
    if (const QString missing = unfittable_shown_notice(project_); !native_completion_ && !running_ && !missing.isEmpty()) {
        emit refused(missing);
        return;
    }
    // With nothing free there is nothing to fit: refused before it starts, so it never reports Failed.
    if (!native_completion_ && !running_ && !edi::fit_has_free(project_)) {
        emit refused(tr("Select at least one free parameter"));
        return;
    }
    const bool ready = !native_completion_ && !running_ && !waiting_for_data_ && available_;
    // A scan writes as it goes, so it starts from a project whose last change has been calculated: one that is refused
    // goes back first (edi ADR-0149).
    if (ready && edi::fits_a_scan(project_)) {
        if (owner_.editUndecided()) {
            if (std::exchange(start_waits_, true)) return;
            owner_.whenEditsDecided([self = QPointer(this)] {
                if (self && std::exchange(self->start_waits_, false)) self->start();
            });
            return;
        }
        // Results that changed on disk are read again. A start that replaces them asks about them as they are now.
        if (const QString changed = changedResults(); !changed.isEmpty() && !replacesResults()) {
            emit refused(changed);
            return;
        }
    }
    if (ready && !mayReplaceResults([this] { startAgreed(); })) return;
    startAgreed();
}

QString FitViewModel::changedResults() {
    QString changed;
    try {
        changed = owner_.refuseChangedResults(
            tr("analysis/%1 changed on disk since edi read it, so the fit was not started. Its results were read again: "
               "check them, then start the fit again."));
    } catch (const std::exception& problem) {
        changed = QString::fromUtf8(problem.what());
    }
    // A change from outside ends the assistant's trial as a user's edit does: going back would write the run record it
    // opened with over the one on disk now.
    if (!changed.isEmpty()) {
        dropCandidate();
        owner_.trial_left_.reset();  // for good: no refused edit brings the trial back
    }
    return changed;
}

void FitViewModel::startAgreed() {
    ask_after_download_ = false;
    // Agreed for the results as they are on disk: read as such before the attempt begins.
    if (replace_agreed_ && *replace_agreed_ == owner_.resultsTarget()) (void)changedResults();
    if (!native_completion_ && !running_ && !waiting_for_data_ && available_ && askPatternOutput()) return;
    startUserFit(true);
}

bool FitViewModel::askPatternOutput(bool downloaded) {
    if (!edi::fits_a_scan(project_)) return false;
    const edi::Project& scan = owner_.scanTemplateOrModel();
    // A parametric fit saves no pattern files (ADR-0145).
    if (!scan.sequential_fit.save_patterns || edi::fit_kind(scan) == "parametric") return false;
    // Counts already held, the scan session's datasets and the fit's processed ones: nothing is listed or read here,
    // on the GUI thread.
    const ScanSession* session = owner_.scanSession();
    const std::size_t files = std::max(static_cast<std::size_t>(std::max(0, scan_.files)),
                                       session != nullptr ? session->datasets().files.size() : std::size_t{0});
    if (files == 0) {
        // Linked data not downloaded yet: asked once it is (startWithData). Its datasets are listed only by the fit
        // itself, so then the question is asked without a count.
        if (!downloaded) {
            ask_after_download_ = owner_.hasOnlineLinks();
            return false;
        }
        emit patternOutputAsked(-1, QString());
        return true;
    }
    const std::size_t processed = static_cast<std::size_t>(std::max(0, scan_.processed()));
    const edi::PatternOutput output =
        edi::estimate_fit_patterns(scan, files, processed, processed == 0 || out_of_date_ || processed >= files);
    if (!output.large()) return false;
    emit patternOutputAsked(static_cast<int>(output.files), PatternExport::sizeText(output.bytes));
    return true;
}

void FitViewModel::startAnswered(bool savePatterns) {
    // The project may have changed while the question was open: what start() refuses is refused here too.
    noteShownExperiment();
    if (userFitLocked() || native_completion_ || running_ || !unfittable_shown_notice(project_).isEmpty() ||
        !edi::fit_has_free(project_)) return;
    startUserFit(savePatterns);
}

void FitViewModel::startUserFit(bool save_patterns) {
    save_patterns_ = save_patterns;
    const QPointer<FitViewModel> self(this);
    try { startWithData(native_completion_ ? native_attempt_ : 0); }
    catch (...) {
        if (!self) return;
        try { if (nativeRunning()) cancel(); } catch (...) {}
        if (self) try { emit refused(tr("Fitting could not be started or presented; any admitted worker is being stopped")); } catch (...) {}
    }
}

void FitViewModel::startAuto() {
    if (userFitLocked()) {
        emit refused(tr("The assistant is working: wait for it to finish, or stop it, before you fit"));
        return;
    }
    if (native_completion_ || running_ || !auto_fit_offered_) return;
    const QPointer<FitViewModel> self(this);
    try { startWithData(0, edi::FitSequenceOptions{}); }
    catch (...) {
        if (!self) return;
        try { if (nativeRunning()) cancel(); } catch (...) {}
        if (self) try { emit refused(tr("Fitting could not be started or presented; any admitted worker is being stopped")); } catch (...) {}
    }
}

void FitViewModel::releaseFitTarget() {
    const QPointer<FitViewModel> self(this);
    const std::string fitted = std::exchange(fit_target_, std::nullopt).value_or(std::string());
    noteShownExperiment();
    if (project_.single_fit_experiment != fitted) owner_.syncParameterTable();
    if (self && !owner_.retired_) sync();
}

QString FitViewModel::refusalAfterWait(std::uint64_t attempt, quint64 revision, bool staged) const {
    QString refusal;
    if (owner_.revision() != revision || (attempt && attempt != latest_attempt_))
        refusal = tr("The project changed while its data was downloaded: start the fit again");
    if (refusal.isEmpty() && owner_.needsCollectionData())
        refusal = tr("The project's linked data could not be prepared");
    // What the downloaded files showed: a scan that cannot run says why.
    if (refusal.isEmpty()) refusal = owner_.scanFitNeedsDownload();
    if (refusal.isEmpty() && !(available_ || (staged && staged_ready_)))
        refusal = unavailable_reason_;
    return refusal;
}

bool FitViewModel::startAfterWait(std::uint64_t attempt, std::optional<edi::FitSequenceOptions> sequence, QString& refusal) {
    const QPointer<FitViewModel> self(this);
    try {
        startPrepared(attempt, std::move(sequence));
        if (!self || owner_.retired_ || nativeRunning()) return false;
        refusal = tr("The native fit did not start");
    } catch (...) {
        if (!self) return false;
        if (nativeRunning()) {
            try { cancel(); } catch (...) {}
            return false;  // The worker still owns its report.
        }
        refusal = tr("Fitting could not be started");
        if (!native_completion_) emit refused(refusal);
    }
    return true;
}

void FitViewModel::startWithData(std::uint64_t attempt, std::optional<edi::FitSequenceOptions> sequence) {
    if (waiting_for_data_ || nativeRunning()) return;
    // The assistant's fit, by either of its routes (its own start, or the visible Fit button its action presses), is
    // its trial's from here, before the fit takes its start state or waits for data (edi ADR-0055).
    if (native_completion_ && attempt != 0 && attempt == native_attempt_ && native_owner_ != 0 &&
        !std::exchange(native_trial_admitted_, true))
        native_opened_trial_ = admitAssistantFit(native_owner_);
    // The wall time runs from Start: a download of linked data and the preparation are part of the wait.
    if (!running_) {
        clock_.start();
        clock_from_start_ = true;
        setElapsed(duration(0.0));
        clock_timer_.start();
    }
    // A staged sequence began once its linked data were ready and fits the copy it took then; the live data are
    // compared when it finishes. So its steps wait for no download, and no late download starts a fit of its own.
    const bool linked = owner_.hasOnlineLinks();
    if ((!linked && !backgroundOnItsWay()) || (job_ && job_->sequence_begun())) {
        startPrepared(attempt, std::move(sequence));
        return;
    }
    // Recheck the cache even when a linked file has already been read (ADR-0130).
    const QPointer<FitViewModel> self(this);
    const auto waiting = nextWait();
    const quint64 revision = owner_.revision();
    noteShownExperiment();
    const std::string target = project_.single_fit_experiment;
    if (linked) qCInfo(lcApp, "fit waits for collection data to download");
    auto ready = [self, waiting, revision, attempt, target, sequence = std::move(sequence)](const QString& error) mutable {
        if (!self || self->collection_wait_ != waiting) return;
        if (self->owner_.retired_) return;
        // The experiment shown when the fit was asked for is fitted, whatever is selected since.
        self->fit_target_ = target;
        const auto release = qScopeGuard([self] {
            if (!self || self->owner_.retired_) return;
            self->releaseFitTarget();
        });
        self->sync();
        if (!self || self->owner_.retired_) return;
        QString refusal = error;
        if (refusal.isEmpty()) refusal = self->refusalAfterWait(attempt, revision, sequence.has_value());
        // cppcheck-suppress nullPointerRedundantCheck ; checked again below, after calls that can delete it
        const auto token = self->native_completion_serial_;
        // cppcheck-suppress nullPointerRedundantCheck ; checked again below, after calls that can delete it
        self->setWaitingForData(false);
        if (!self || self->owner_.retired_ || self->collection_wait_ != waiting) return;
        // A user fit that could not count its pattern files before the download asks now, and starts once answered.
        if (refusal.isEmpty() && std::exchange(self->ask_after_download_, false) && self->askPatternOutput(true)) return;
        if (refusal.isEmpty()) {
            if (!self->startAfterWait(attempt, std::move(sequence), refusal)) return;
        } else if (!self->native_completion_) {
            emit self->refused(refusal);
        }
        if (self && self->native_completion_serial_ == token)
            self->finishDataWait(edi::FitStatus::ERROR, refusal);
    };
    try {
        setWaitingForData(true);
        if (!self || owner_.retired_ || collection_wait_ != waiting) return;
        // Arriving data is calculated, and that can estimate a background: the fit starts from the project as it is
        // after that calculation, or the calculation would count as a change made during the fit.
        auto settled = [self, waiting, ready = std::move(ready)](const QString& error) mutable {
            if (!self || self->owner_.retired_ || self->collection_wait_ != waiting) return;
            // A failed download ends here, and a scan reads its files itself.
            if (!error.isEmpty() || edi::fits_a_scan(self->project_)) return ready(error);
            self->onceCalculated(waiting, [ready = std::move(ready), error]() mutable { ready(error); });
        };
        if (linked) owner_.fetchCollectionData(std::move(settled));
        else settled({});
    } catch (...) {
        if (self && collection_wait_ == waiting) setWaitingForData(false);
        throw;
    }
}

bool FitViewModel::backgroundOnItsWay() const {
    return owner_.preview_ && owner_.preview_->busy() &&
           std::ranges::any_of(project_.experiments, [](const auto& experiment) { return edi::background_estimate_due(*experiment); });
}

// A new wait, or none after Stop: the one before it no longer listens.
std::uint64_t FitViewModel::nextWait() {
    disconnect(settling_);
    return ++collection_wait_;
}

// Only the wait still under way listens or asks again: a stopped one never takes the next fit's listener away.
void FitViewModel::onceCalculated(std::uint64_t waiting, std::function<void()> then) {
    if (collection_wait_ != waiting) return;
    const QPointer<FitViewModel> self(this);
    owner_.publishCalculating();
    if (!self || owner_.retired_ || collection_wait_ != waiting) return;
    if (!owner_.calculating()) {
        then();
        return;
    }
    disconnect(settling_);
    settling_ = connect(&owner_, &ProjectViewModel::calculatingChanged, this, [this, waiting, then = std::move(then)] {
        if (collection_wait_ != waiting || owner_.calculating()) return;
        const auto next = then;  // the connection holds what it calls
        disconnect(settling_);
        // Asked again once the calculation's own publication is over: that can ask for another.
        QMetaObject::invokeMethod(this, [this, waiting, next] { onceCalculated(waiting, next); }, Qt::QueuedConnection);
    });
}

// The assistant's fit is refused back to the assistant, with the reason; the user's own fit says it in a dialog.
void FitViewModel::refuse(const QString& why) {
    if (native_completion_) finishDataWait(edi::FitStatus::ERROR, why);
    else emit refused(why);
}

void FitViewModel::finishDataWait(edi::FitStatus status, const QString& reason) {
    if (auto completion = std::exchange(native_completion_, {})) {
        edi::FitReport report;
        report.status = status;
        report.refusal = reason.toStdString();
        try { completion(report, false); } catch (...) {}
    }
}

void FitViewModel::startPrepared(std::uint64_t attempt, std::optional<edi::FitSequenceOptions> sequence) {
    if (const QString why = owner_.scanFitNeedsDownload(); !why.isEmpty()) {
        refuse(why);
        return;
    }
    startImpl(attempt ? attempt : beginAttempt(), std::move(sequence));
}

bool FitViewModel::mayStart(std::uint64_t attempt, bool sequence) {
    const bool staged = job_ && job_->sequence_begun() && !job_->running();
    const bool trial = native_completion_ || staged_quiet_;  // the assistant's own start, which its trial admits
    // The assistant's refused stage or finish ends its sequence too: left open, the user's next Fit would run the
    // sequence's next stage. A user's own refused press leaves the assistant's playback alone.
    const auto refuseStaged = [this, staged, trial](const QString& why) {
        if (staged && trial) abandonStagedSequence();
        refuse(why);
    };
    // An open sequence's next step is the assistant's to start; a plain Fit pressed meanwhile is not one of them.
    if (staged && !trial) {
        refuse(tr("Auto fit is being shown: stop it before starting another fit"));
        return false;
    }
    if (const QString critical = owner_.criticalEditRefusal(false, trial); !critical.isEmpty()) {
        refuseStaged(critical);
        return false;
    }
    if (!attempt || attempt != latest_attempt_ || scan_ending_ || !job_ || job_->running() ||
        !(available_ || ((sequence || staged) && staged_ready_))) {
        return false;
    }
    // A chosen dataset still being read: the model still shows the one before, which is not the one to fit. A scan
    // runs from the template, whatever is shown.
    if (const QString pending = owner_.editReadinessRefusal(false, trial);
        !pending.isEmpty() && !edi::fits_a_scan(project_)) {
        refuseStaged(pending);
        if (owner_.retired_) return false;
        return false;
    }
    return true;
}

// Patterns of an earlier scan still waiting to be drawn are not, and its view is not shown again after them.
void FitViewModel::dropWaitingPatterns() {
    if (catchingUp()) {
        dropHandedFile();
        frame_shown_ = true;
    }
    catch_up_.clear();
    caught_up_pending_ = false;
    syncBehind();
}

bool FitViewModel::prepareScanRun() {
    const auto agreed = std::exchange(replace_agreed_, std::nullopt);
    if (owner_.editUndecided()) {
        refuse(tr("The last change is still being calculated: start the fit again once it is done"));
        return false;
    }
    if (const QString changed = changedResults(); !changed.isEmpty()) {
        refuse(changed);
        return false;
    }
    if (replacesResults() && owner_.asksOneWay() && (!agreed || *agreed != owner_.resultsTarget())) {
        refuse(tr("The results changed after you agreed to replace them: start the fit again"));
        return false;
    }
    if (native_completion_) native_took_files_ = true;
    const QString error = owner_.prepareScan(scan_.processed() == 0 || out_of_date_,
                                             scan_.files > 0 && scan_.processed() >= scan_.files);
    if (!error.isEmpty()) {
        refuse(error);
        if (owner_.retired_) return false;
        return false;
    }
    return true;
}

bool FitViewModel::showScanStarted() {
    scan_index_refused_ = false;
    // The job sends the first file's pattern unasked.
    frame_requested_ = true;
    frame_shown_ = true;
    dropHandedFile();
    setScanRefused(false);
    if (owner_.retired_) return false;
    setScanning(true);
    if (owner_.retired_) return false;
    setScanCounts(scan_, QString());
    return !owner_.retired_;
}

void FitViewModel::showRunStarted(bool scan, bool adopting) {
    if (scan) {
        if (const QString error = owner_.scanAdmitted(); !error.isEmpty() && !owner_.retired_) emit refused(error);
        if (owner_.retired_) return;
    }
    qCInfo(lcApp, "%s", adopting ? "standard fit: taking its result" : "fit started");
    if (scan_last_ != scan) {
        scan_last_ = scan;
        emit scanSummaryChanged();
        if (owner_.retired_) return;
    }
    if (scan && !showScanStarted()) return;
    results_->clear();
    if (owner_.retired_) return;
    // The last run's iterations go before this one's first step shows.
    fit_iteration_ = past_iterations_ = 0;
    setProgress(QString(), QString(), tr("Running"));
    if (owner_.retired_) return;
    startFitStep(FitStep::Preparing);
    if (owner_.retired_) return;
    if (!std::exchange(clock_from_start_, false)) {
        clock_.start();
        setElapsed(duration(0.0));
    }
    run_clock_.start();  // the stored scan time counts from here; the shown wall time is the session's only
    scan_began_ = std::chrono::steady_clock::now();
    stage_timer_.start();
    clock_timer_.start();
    if (owner_.retired_) return;
    value_warnings_.clear();  // of the fit before, which a scan does not replace
    setRunning(true);
    if (owner_.retired_) return;
}

void FitViewModel::startImpl(std::uint64_t attempt, std::optional<edi::FitSequenceOptions> sequence) {
    const ProjectViewModel::PublicationScope publication(owner_);
    const QPointer<FitViewModel> writing(this);
    if (native_completion_) ++fit_writing_;
    const auto written = qScopeGuard([writing, counted = static_cast<bool>(native_completion_)] {
        if (writing && counted) --writing->fit_writing_;
    });
    if (!mayStart(attempt, sequence.has_value())) return;
    const bool staged = job_ && job_->sequence_begun() && !job_->running();
    // A scan runs from the template. With no dataset fitted, or with outdated results (Refit), it starts afresh (the
    // previous result files, if any, are cleared); otherwise it continues from the first dataset without a row (edi
    // ADR-0017 §17, §19).
    noteShownExperiment();
    const bool scan = edi::fits_a_scan(project_);
    dropWaitingPatterns();
    if (scan && !prepareScanRun()) return;
    // Whatever stops the run before the job takes it, the results cleared for it come back.
    auto unprepared = qScopeGuard([owner = QPointer<ProjectViewModel>(&owner_), scan] {
        if (scan && owner) owner->scanNotStarted();
    });
    if (scan) {
        setFollowing(true);
        if (owner_.retired_) return;
        job_->follow(true);
        if (owner_.retired_) return;
    }
    if (round_done_ != 0) {
        round_done_ = 0;
        emit roundDoneChanged();
        if (owner_.retired_) return;
    }
    submitted_single_joint_ = !scan;
    submitted_attempt_ = attempt; // The real submitted job owns this identity even if a later attempt refuses.
#if EDI_UI_INSTRUMENTATION
    trace_scan_completion_ = {};
#endif
    attempted_.reset();
    if (!scan && !staged) attempted_ = edi::free_parameters(project_);
    // A staged sequence's Undo goes back to the project before its first stage, taken when it began.
    if (!scan && !staged) owner_.noteFitStart();
    if (!scan && !staged) starting_ = {attempt, std::make_shared<const edi::Project>(project_), accepted_fit_, !manual_since_accepted_,
                            accepted_step_};
    bool admitted = false, adopting = false;
    if (staged) {
        if (std::exchange(staged_finishing_, false)) {
            // Anything on the live project beyond the shown writes means the fits read another project: refuse.
            if (!job_->rebase_sequence(std::exchange(staged_flags_, {}), staged_relations_)) {
                const bool shown = job_->sequence_shown();
                job_->abandon_sequence();
                if (shown) showSequenceStart();
                staged_fit_ended_ = {};
                refuse(tr("The project changed while Auto fit was shown; its result was not adopted"));
                return;
            }
            adopting = true;
            admitted = job_->finish_sequence();
        } else {
            const QPointer<FitViewModel> self(this);
            admitted = job_->start_sequence_fit([self](const std::vector<edi::FitSequenceStageOutcome>& outcomes) {
                if (self) self->stagedFitEnded(outcomes);
            });
        }
    } else if (sequence) {
        if (scan) {
            refuse(tr("Auto fit does not fit a scan"));
            return;
        }
        chi_before_ = std::numeric_limits<double>::quiet_NaN();  // until the sequence reports its start
        admitted = job_->start_sequence(std::move(*sequence));
    } else {
        admitted = job_->start(scan ? owner_.scanTemplate() : nullptr, std::exchange(save_patterns_, true));
        patterns_saved_ = 0;
    }
    if (!admitted && submitted_attempt_ == attempt) submitted_attempt_ = 0;
    if (admitted && attempt == native_attempt_) {
        native_admitted_ = true;
        native_scan_ = scan;
        native_scan_changed_ = false;
    }
    if (owner_.retired_) return;
    if (admitted) {
        unprepared.dismiss();
        showRunStarted(scan, adopting);
    }
}

void FitViewModel::cancel() {
    if (waiting_for_data_) {
        nextWait();  // the download may go on, but this fit no longer starts after it
        const QPointer<FitViewModel> self(this);
        const auto token = native_completion_serial_;
        setWaitingForData(false);
        if (self && native_completion_serial_ == token)
            finishDataWait(edi::FitStatus::CANCELLED, owner_.hasOnlineLinks() ? tr("The fit was stopped while waiting for linked data")
                                                                             : tr("The fit was stopped before it started"));
        return;
    }
    if (job_ && job_->running()) {
        job_->cancel();
    }
}

void FitViewModel::setWaitingForData(bool waiting) {
    if (waiting == waiting_for_data_) return;
    waiting_for_data_ = waiting;
    const QPointer<FitViewModel> self(this);
    if (waiting) startFitStep(FitStep::Preparing);
    if (self) emit waitingForDataChanged();
}

namespace {
// Whether a fit estimated the background anew: other rows, or other values in rows it did not refine.
bool estimated_again(const edi::ExperimentBase& before, const edi::ExperimentBase& now) {
    const auto held = [](const edi::Parameter& a, const edi::Parameter& b) { return a.free.get() || a.value.get() == b.value.get(); };
    return before.background_type != now.background_type || before.background_estimate_inputs != now.background_estimate_inputs ||
           before.background_origin != now.background_origin || before.background_x_min != now.background_x_min ||
           before.background_x_max != now.background_x_max ||
           !std::equal(before.background.begin(), before.background.end(), now.background.begin(), now.background.end(),
                       [&held](const auto& a, const auto& b) {
                           return a->id.value() == b->id.value() && a->position.get() == b->position.get() && held(a->intensity, b->intensity);
                       }) ||
           !std::equal(before.background_terms.begin(), before.background_terms.end(), now.background_terms.begin(),
                       now.background_terms.end(), [&held](const auto& a, const auto& b) {
                           return a->id.value() == b->id.value() && a->order.get() == b->order.get() && held(a->coef, b->coef);
                       });
}

// Whether a run of Auto fit added a correction (absorption, surface roughness, extinction, preferred orientation): the experiment has other rows.
bool corrections_added(const edi::Project& before, const edi::Project& now) {
    const auto differ = [](const auto& a, const auto& b) { return a.type.value_or("none") != b.type.value_or("none"); };
    return !std::ranges::equal(before.experiments, now.experiments, [&differ](const auto& a, const auto& b) {
        return !differ(a->absorption, b->absorption) && !differ(a->surface_roughness, b->surface_roughness) && !differ(a->extinction, b->extinction) &&
               a->preferred_orientation.size() == b->preferred_orientation.size();
    });
}

// The background with no fit start of its own: an undone fit leaves none.
edi::BackgroundState earlier_background(const edi::ExperimentBase& experiment) {
    edi::BackgroundState state = edi::capture_background(experiment);
    const auto forget = [](edi::Parameter& parameter) {
        parameter.start_value.reset();
        parameter.start_uncertainty.reset();
    };
    for (auto& point : state.points) forget(point.intensity);
    for (auto& term : state.terms) forget(term.coef);
    return state;
}
}  // namespace

bool FitViewModel::undo() {
    const ProjectViewModel::PublicationScope publication(owner_);
    const auto input = owner_.fit_undo_input_;
    if (owner_.fit_undo_invoking_ && !input) return false;
    if (input && (!owner_.fit_undo_invoking_ || !input->consumed || input->started ||
                  input->attempt != undo_attempt_ || !owner_.fitUndoAvailable())) return false;
    if (running_ || !can_undo_) {
        return false;
    }
    // Through the project's one write door, as an edit: the restore, then the calculation of the pre-fit
    // state on the worker (edi::Edit::undo_fit). The fit items describe a fit the model no longer holds.
    // The assistant's Undo of a rejected fit goes back to the accepted state before it: values, flags, saved starts,
    // relations and fit record (edi ADR-0055), owned by the attempt being undone. The app's own Undo clears the
    // record, as diffraction-lib's does. Either way the accepted state is then the one before the undone fit.
    edi::Project& project = project_;
    const UndoTarget target = undo_target_.attempt == undo_attempt_ ? undo_target_ : UndoTarget{};
    // With no manual edit since the accepted fit, the whole accepted project comes back in this one step, whatever
    // the trial's setup changed (exclusions, background points and terms included); otherwise the project as the
    // undone fit started, so a manual change is never overwritten.
    const bool whole = input && target.accepted && target.owned;
    std::optional<edi::Project> back;
    if (whole) {
        back.emplace(*target.accepted);
        owner_.keepSavedPlace(*back);
        if (owner_.history_.trial_open()) ProjectViewModel::keepDescriptions(*back, *target.accepted);
    }
    std::vector<std::pair<edi::ExperimentBase*, const edi::BackgroundState*>> backgrounds;
    for (const auto& replaced : replaced_backgrounds_)
        for (const auto& experiment : project.experiments)
            if (experiment->name.value() == replaced.experiment && edi::background_estimate_basis(*experiment) == replaced.fitted)
                backgrounds.emplace_back(experiment.get(), &replaced.before);
    // The parameters of other rows cannot be matched one by one: nothing was edited since this attempt, so the project
    // as the undone fit started comes back whole.
    const bool started = !whole && target.before && ((input && !backgrounds.empty()) || corrections_added(*target.before, project));
    if (started) {
        back.emplace(*target.before);
        owner_.keepSavedPlace(*back);
        back->report_files = project.report_files;
    }
    auto edit = whole || started ? edi::Edit::replace_project(project, std::move(*back))
                : input ? edi::Edit::undo_fit_to(project, target.before, nullptr) : edi::Edit::undo_fit(project);
    if (!whole && !started)
        for (const auto& [experiment, before] : backgrounds)
            edit = edi::Edit::then(std::move(edit), edi::Edit::restore_background(*experiment, *before));
    const QPointer<FitViewModel> self(this);
    restoring_ = true;
    const auto restoration = qScopeGuard([self] { if (self) self->restoring_ = false; });
    const bool undone = owner_.applyUndo(edit, whole || started || !backgrounds.empty()).isEmpty();
    if (!self) return undone;
    restoring_ = false;
    if (undone && whole) {
        // The undone fit's entry is gone; the trial's setup entries above the accepted fit go with it.
        accepted_step_ = target.step;
        dropTrialHistory();
    }
    if (undone) accepted_step_ = owner_.newestStep();
    if (undone) {
        if (owner_.retired_) return true;
        // What the Undo left is the accepted baseline now, with its own history depth and no disarm to carry over.
        accepted_fit_ = target.attempt ? std::make_shared<const edi::Project>(project_) : nullptr;
        undo_target_ = {};
        replaced_backgrounds_.clear();
        candidate_ = manual_since_accepted_ = false;
        trial_files_.clear();
        showRestoredRecord();
        return true;
    }
    return false;
}

void FitViewModel::markCandidate(quint64 owner) noexcept {
    if (!accepted_fit_ || restoring_ || manual_since_accepted_) return;  // disarmed until the next accepted fit
    if (candidate_ && candidate_owner_ != owner) { dropCandidate(); return; }  // another session's edit
    candidate_ = true;
    candidate_owner_ = owner;
}

bool FitViewModel::admitAssistantFit(quint64 owner) {
    const bool opens = opensTrial();
    if (opens) owner_.openTrial();
    markCandidate(owner);
    return opens && owner_.history_.trial_open();
}

void FitViewModel::dropCandidate() noexcept {
    if (restoring_) return;
    try { owner_.leaveTrial(); } catch (...) { owner_.history_.clear(); }
    candidate_ = stop_rollback_ = false;
    manual_since_accepted_ = true;
    trial_files_.clear();
}

void FitViewModel::setTrialState(TrialState state) {
    candidate_ = state.candidate;
    stop_rollback_ = state.stop_rollback;
    manual_since_accepted_ = state.manual;
    candidate_owner_ = state.owner;
    trial_files_ = std::move(state.files);
}

bool FitViewModel::opensTrial() const noexcept {
    return accepted_fit_ && !restoring_ && !manual_since_accepted_ && !owner_.history_.trial_open() &&
           (!candidate_ || owner_.newestStep() == accepted_step_);
}

bool FitViewModel::undoesTrial() const noexcept {
    return undo_target_.attempt == undo_attempt_ && undo_target_.accepted && undo_target_.owned &&
           owner_.history_.trial_open();
}

bool FitViewModel::restoreAccepted(quint64 owner) {
    if (!candidate_ || candidate_owner_ != owner || !accepted_fit_ || running_ || owner_.retired_) return false;
    // The candidate and its Undo history stay until the restore has applied: a refused restore spends nothing.
    const auto accepted = accepted_fit_;
    const QPointer<FitViewModel> self(this);
    if (!owner_.editReadinessRefusal(false, true).isEmpty()) return false;
    // The scan's run record first, as the project can follow it and it is never written back.
    if (!owner_.putTrialRecord([self, owner] { if (self) (void)self->restoreAccepted(owner); })) return false;
    if (!self) return false;
    restoring_ = true;
    const auto restoration = qScopeGuard([self] { if (self) self->restoring_ = false; });
    edi::Project back(*accepted);
    const std::vector<QString> reports = keepReports(back);
    const QString refusal = owner_.restoreProject(back);
    if (!self) return false;
    if (!refusal.isEmpty() || owner_.retired_) return false;
    // The rejected trial leaves no Undo step behind: Undo continues from the accepted fit, never into the trial.
    restoreTrialFiles(reports);
    candidate_ = stop_rollback_ = false;
    dropTrialHistory();
    manual_since_accepted_ = false;
    showRestoredRecord();
    if (!self || owner_.retired_) return true;
    owner_.showTrialRecord();
    if (!self) return true;
    restoring_ = false;
    return true;
}

bool FitViewModel::trialToUndo(quint64 owner) const noexcept {
    return candidate_ && candidate_owner_ == owner && accepted_fit_ && !owner_.retired_;
}

bool FitViewModel::offerTrialUndo(quint64 owner) {
    if (!trialToUndo(owner) || running_ || presenting_) return false;
    withdrawTrialUndo();
    // A step that changes nothing itself: its Undo is restoreAccepted (ProjectViewModel::undo).
    auto extra = std::make_shared<ProjectViewModel::StepExtra>();
    extra->trial_restore = owner;
    edi::History::Step step;
    step.folder = edi::link_folder(project_);
    step.assistant = true;
    step.extra = std::move(extra);
    owner_.history_.settle(owner_.history_.commit(std::move(step)));
    owner_.syncUndo();
    return true;
}

void FitViewModel::withdrawTrialUndo() noexcept {
    const auto* extra = ProjectViewModel::extraOf(owner_.history_.next_undo());
    if (extra == nullptr || extra->trial_restore == 0) return;
    owner_.history_.drop(owner_.newestStep());
    try { owner_.syncUndo(); } catch (...) {}
}

void FitViewModel::followHistory() {
    if (accepted_fit_) accepted_fit_ = std::make_shared<const edi::Project>(project_);
    accepted_step_ = owner_.newestStep();
    undo_target_ = {};
    candidate_ = stop_rollback_ = manual_since_accepted_ = false;
    trial_files_.clear();
}

void FitViewModel::acceptProject() {
    accepted_fit_ = std::make_shared<const edi::Project>(project_);
    followHistory();
    owner_.recordFitAdoption();
}

void FitViewModel::showRestoredRecord() {
    // A restore that brought an earlier fit back (the accepted project, with its fit record) shows that fit in the
    // status bar and the results window; one that took the record away clears them.
    if (edi::recorded_fit(project_).held()) {
        showRecord();
        return;
    }
    setProgress(QString(), QString(), QString());
    setElapsed(QString());
    results_->setRecord(project_);
}

void FitViewModel::followLinks(const std::function<void(std::shared_ptr<const edi::Project>&)>& follow) {
    for (UndoTarget* held : {&starting_, &undo_target_}) {
        follow(held->before);
        follow(held->accepted);
    }
}

void FitViewModel::saved() {
    // The save calculates the values it rounded, which can end the recorded fit as not physical.
    // One of a dataset the project does not hold is history from here on.
    if (const edi::FitReading fit = edi::recorded_fit(project_);
        fit.of == edi::FitReading::Of::dataset ||
        (fit.of == edi::FitReading::Of::own_values && fit.status == edi::FitStatus::NOT_PHYSICAL))
        showRecord();
    if (!accepted_fit_) return;
    owner_.history_.accept_trial();
    accepted_fit_ = std::make_shared<const edi::Project>(project_);
    accepted_step_ = owner_.newestStep();
    candidate_ = stop_rollback_ = manual_since_accepted_ = false;
    trial_files_.clear();
}

void FitViewModel::noteTrialFile(const QString& path) {
    // Only what the assistant itself writes after an accepted fit belongs to a trial a rollback can undo; a file the
    // user saves is never touched. Its first write may come before any edit opens the candidate.
    if (owner_.assistant_edit_ == 0 || !accepted_fit_ || manual_since_accepted_ || restoring_) return;
    if (trial_files_.count(path) != 0) return;
    QFile file(path);
    if (!file.exists()) {
        trial_files_.emplace(path, TrialFile{});
    } else if (file.open(QIODevice::ReadOnly)) {
        trial_files_.emplace(path, TrialFile{file.readAll(), {}, {}});
    }
    // A file that exists but cannot be read is left out: a rollback must never remove what it could not put back.
}

void FitViewModel::noteTrialReport(const QString& path, const QByteArray& bytes, const edi::ReportFile* row) {
    const auto found = trial_files_.find(path);
    if (found == trial_files_.end()) return;
    if (row != nullptr) found->second.row = *row;
    else found->second.written = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

std::vector<QString> FitViewModel::keepReports(edi::Project& back) const {
    // A report goes back, its row with its file, where both are still what the trial wrote (edi ADR-0149).
    const auto same = [](const edi::ReportFile& one, const edi::ReportFile& other) {
        return one.format == other.format && one.saved == other.saved && one.digest == other.digest &&
               one.project_last_modified == other.project_last_modified;
    };
    const auto row_of = [](const edi::Project& project, const std::string& name) -> const edi::ReportFile* {
        for (const auto& row : project.report_files)
            if (row->name.value() == name) return row.get();
        return nullptr;
    };
    const QDir reports(QDir(QString::fromStdString(project_.path)).filePath(QStringLiteral("reports")));
    std::vector<QString> going;
    std::set<std::string> gone;
    for (const auto& [path, file] : trial_files_) {
        if (path == reports.filePath(QStringLiteral("report.edi")) || file.written.isEmpty()) continue;
        const std::string name = QFileInfo(path).fileName().toStdString();
        QFile now(path);
        const bool there = now.open(QIODevice::ReadOnly) &&
                           QCryptographicHash::hash(now.readAll(), QCryptographicHash::Sha256) == file.written;
        const edi::ReportFile* row = row_of(project_, name);
        if (there && (file.row ? row != nullptr && same(*row, *file.row) : row == nullptr)) {
            going.push_back(path);
            gone.insert(name);
        } else {
            emit owner_.message(tr("The report %1 changed since the assistant saved it, so it is kept").arg(path));
        }
    }
    std::vector<edi::ReportFile> rows;
    for (const auto& row : back.report_files)
        if (gone.contains(row->name.value()) || row_of(project_, row->name.value()) != nullptr) rows.push_back(*row);
    for (const auto& row : project_.report_files) {
        const std::string name = row->name.value();
        if (gone.contains(name)) continue;
        const auto kept = std::ranges::find(rows, name, [](const edi::ReportFile& each) { return each.name.value(); });
        if (kept != rows.end()) *kept = *row;
        else rows.push_back(*row);
    }
    back.report_files = {};
    for (const edi::ReportFile& row : rows) back.report_files.push_back(row);
    return going;
}

void FitViewModel::restoreTrialFiles(const std::vector<QString>& back) {
    const auto files = std::exchange(trial_files_, {});
    for (const QString& path : back) {
        const std::optional<QByteArray>& before = files.at(path).before;
        if (!before) {
            if (QFile::exists(path) && !QFile::remove(path)) qWarning("The trial's file %s could not be removed", qPrintable(path));
            continue;
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(*before) != before->size() || !file.commit())
            qWarning("The file %s could not be put back as the accepted state left it", qPrintable(path));
    }
    // reports/report.edi lists the project's rows again, as a Save report writes them.
    if (!files.empty() && !project_.path.empty()) {
        try {
            edi::save_report_settings(project_, project_.path);
        } catch (const std::exception& error) {
            qWarning("reports/report.edi could not be rewritten: %s", error.what());
        }
    }
}

void FitViewModel::dropTrialHistory() noexcept {
    if (owner_.history_.trial_open()) {
        owner_.history_.reject_trial();
        try { owner_.markFromHistory(); owner_.syncUndo(); } catch (...) {}
        return;
    }
    if (owner_.newestStep() > accepted_step_) {
        owner_.history_.drop_after(accepted_step_);
        try { owner_.syncUndo(); } catch (...) {}
    }
}

void FitViewModel::restoreAcceptedOnStop(quint64 owner) {
    owner_.discardUnappliedFit();
    if (owner_.retired_) return;
    if (running_ || presenting_) {
        if (candidate_ && candidate_owner_ == owner) { stop_rollback_ = true; stop_owner_ = owner; }
    }
    else (void)restoreAccepted(owner);
}

void FitViewModel::noteShownExperiment() {
    if (fit_target_) {
        project_.single_fit_experiment = *fit_target_;
        return;
    }
    const ExperimentViewModel* shown = owner_.currentExperiment();
    project_.single_fit_experiment = shown != nullptr ? shown->name().toStdString() : std::string();
}

void FitViewModel::sync() {
    noteShownExperiment();
    syncScanState();
    if (const auto key = resultKeyOf(project_.fit_result); key != result_key_) {
        result_key_ = key;
        emit resultKeyChanged();
        if (owner_.retired_) return;
    }
    // A scan mode runs only in a project whose scan resolves to datasets of one template experiment; a declared
    // scan is never fitted jointly, whatever mode the project was saved with.
    const QString mode = QString::fromStdString(edi::fit_kind(project_));
    const bool declared = project_.sequential_fit.declared();
    const bool scan = edi::is_scan_fitting_mode(mode.toStdString()) && declared;  // ADR-0081
    if (scan != scan_mode_) {
        scan_mode_ = scan;
        emit scanModeChanged();
    }
    if (const bool parametric = scan && mode == QLatin1String("parametric"); parametric != parametric_) {
        parametric_ = parametric;
        emit parametricChanged();
    }
    const bool measured = has_measured_data(project_);
    if (measured != measured_) {
        measured_ = measured;
        emit measuredChanged();
    }
    // What else a fit needs once it has measured data and a free parameter.
    QString rest;
    const auto& experiments = project_.experiments;
    const bool loaded = std::any_of(experiments.begin(), experiments.end(), [this](const auto& experiment) {
        return !experiment->calculation_only && !lacks_measured_data(project_, *experiment);
    });
    if (measured && !loaded) {
        rest = measured_data_notice(project_);
    } else if (!measured || (scan && owner_.linkedScanPending())) {
        // Without measured data nothing else is asked. A linked scan not prepared yet: Fit prepares it first (on the desktop its list, joining a preparation already
        // under way; in the browser every file), and the scan is checked again before the fit starts.
    } else if (scan) {
        // A linked scan lists its files once they are downloaded, which start() does first.
        if (!owner_.needsCollectionData()) rest = owner_.scanRefusal();
        // A complete scan is fitted again from each dataset's own latest result.
    } else if (mode == QLatin1String("joint") && declared) {
        rest = tr("This project declares a scan (_sequential_fit): its datasets are fitted in the sequential or "
                  "independent mode, not jointly");
    } else if (mode != QLatin1String("single") && mode != QLatin1String("joint") &&
               mode != QLatin1String("independent")) {  // independent without a scan: each experiment alone
        rest = tr("Start fitting runs the single, joint, sequential and independent fitting modes; this project's "
                  "is %1")
                   .arg(mode);
    }
    QString reason = rest;
    if (!measured) {
        reason = tr("A fit needs measured data: no experiment in this project has any");
    } else if (const QString missing = unfittable_shown_notice(project_); !missing.isEmpty()) {
        reason = missing;
    } else if (loaded && !edi::fit_has_free(project_)) {
        reason = tr("Select at least one free parameter");
    }
    // A staged fit frees the parameters of each stage itself, so a new project with none free can run one. A scan is
    // fitted from its template, never staged.
    staged_ready_ = measured && !scan && rest.isEmpty();
    const bool available = reason.isEmpty();
    if (available != available_) {
        available_ = available;
        emit availableChanged();
    }
    if (reason != unavailable_reason_) {
        unavailable_reason_ = reason;
        emit unavailableReasonChanged();
    }
    const bool nothing = measured && loaded && unfittable_shown_notice(project_).isEmpty() && !edi::fit_has_free(project_);
    if (nothing != nothing_selected_) {
        nothing_selected_ = nothing;
        emit nothingSelectedChanged();
    }
    const bool offered = nothing && staged_ready_ && edi::fit_sequence_supports(project_);
    if (offered != auto_fit_offered_) {
        auto_fit_offered_ = offered;
        emit autoFitOfferedChanged();
    }
    const AnalysisViewModel* analysis = owner_.analysis();
    const bool can_undo = !running_ && analysis != nullptr && analysis->fitStart()->count() > 0;
    if (can_undo != can_undo_) {
        can_undo_ = can_undo;
        emit canUndoChanged();
    }
}

void FitViewModel::started(const edi::FitPreamble& preamble) {
    for (const std::string& message : preamble.zero_starts) {
        qCInfo(lcCrysta, "%s", message.c_str());  // a free parameter the fit starts away from 0, in the run log
    }
    if (!scanning_) clock_timer_.start();
    owner_.checkRunFiles();  // datasets skipped before this one are noted on disk without an event of their own
    if (owner_.retired_) return;
    if (fit_step_ == FitStep::Preparing) startFitStep(FitStep::Fitting);
    if (owner_.retired_) return;
    chi_before_ = preamble.pre_fit.reduced_chi_square;
    // A run of several fits goes on counting.
    setProgress(iterations_.isEmpty() ? QStringLiteral("0") : iterations_, chi(chi_before_), tr("Running"));
}

void FitViewModel::iterated(const edi::IterationRecord& record) {
    const ProjectViewModel::PublicationScope publication(owner_);
    if (owner_.retired_) return;
    if (!scanning_) {
        setElapsed(duration(static_cast<double>(clock_.elapsed()) / 1000.0));
    }
    if (owner_.retired_) return;
    if (fit_step_ == FitStep::Preparing) fit_step_ = FitStep::Fitting;
    // A parametric fit shows its joint χ² (it has no pre-fit record to start the arrow from).
    if (record.iteration <= fit_iteration_) past_iterations_ += fit_iteration_;  // the run's next fit
    fit_iteration_ = record.iteration;
    setProgress(QString::number(past_iterations_ + record.iteration),
                parametric_ ? chi(record.reduced_chi_square)
                            : QStringLiteral("%1 → %2").arg(chi(chi_before_), chi(record.reduced_chi_square)),
                tr("Running"));
}

void FitViewModel::frame(const edi::FitFrame& shown) {
    pending_frame_ = shown;
    if (!frame_timer_.isActive()) {
        frame_timer_.start();
    }
}

void FitViewModel::showFrame() {
    if (!pending_frame_.has_value() || !running_) {
        return;
    }
    owner_.showFitFrame(*pending_frame_);
    pending_frame_.reset();
    if (job_) {
        job_->frame_shown();
    }
}

void FitViewModel::scanStarted(const edi::ScanPreamble& preamble) {
    owner_.scanPassDecided(preamble.new_pass);
    ScanSummary counts;
    counts.files = preamble.total_files;
    counts.fitted = static_cast<int>(preamble.completed_rows.size());
    for (const edi::ScanFileRecord& row : preamble.completed_rows) {
        ++(row.converged ? counts.ok : counts.failed);
    }
    // Files an earlier run skipped are done too: the notes it kept say which.
    if (const ScanSession* session = owner_.scanSession(); session != nullptr && session->index().error.empty()) {
        counts.skipped = static_cast<int>(session->index().skipped);
    }
    clearTimeLeft();
    time_left_.start(sinceScanBegan(preamble.started_at));
    startFitStep(FitStep::Fitting);
    if (owner_.retired_) return;
    latest_file_.clear();
    followed_file_.clear();
    follow_clock_.invalidate();
    scan_pattern_updates_ = 0;
    scan_received_ = 0;
    catch_up_.clear();
    caught_up_pending_ = false;
    emit scanPatternUpdatesChanged();
    emit scanShownFileChanged();
    emit scanReceivedChanged();
    syncBehind();
    setScanCounts(counts, preamble.completed_rows.empty()
                              ? QString()
                              : QString::fromStdString(preamble.completed_rows.back().file_name));
    if (!preamble.completed_rows.empty()) {
        setProgress(QString(), chi(preamble.completed_rows.back().reduced_chi_square), tr("Running"));
    }
}

// The summary the results window shows: a parametric fit's with its iterations and joint χ² (ADR-0116).
ScanSummary FitViewModel::jointView(const ScanSummary& summary) const {
    ScanSummary view = summary;
    view.parametric = parametric_;
    view.patterns_saved = patterns_saved_;
    if (parametric_) {
        view.iterations = iterations_;
        view.joint_chi = goodness_of_fit_;
    }
    return view;
}

void FitViewModel::fileCompleted(const edi::ScanFileRecord& record) {
    filesCompleted({record});
}

void FitViewModel::filesCompleted(const std::vector<edi::ScanFileRecord>& records) {
    // A fast scan fits files faster than the window can show each: every row is taken, and what the window shows of
    // them (counts, progress, the followed file) once, for the last.
    ScanSummary counts = scan_;
    const edi::ScanFileRecord* last = nullptr;
    QString refusal;
    bool refused = false;
    owner_.beginScanResults();
    for (const edi::ScanFileRecord& record : records) {
        refused = !takeFile(record, counts, refusal);
        if (refused) break;
        time_left_.fitted(sinceScanBegan(record.completed_at));
        last = &record;
    }
    owner_.endScanResults();
    if (last != nullptr) {
        if (!parametric_ && counts.processed() >= counts.files) startFitStep(FitStep::Finishing);
        if (!owner_.retired_) showFileTaken(*last, counts);
    }
    // After the files before it: nothing is published once a refusal is shown (ADR-0026).
    if (refused && !owner_.retired_) refuseScanIndex(refusal);
}

void FitViewModel::refuseScanIndex(const QString& refusal) {
    // The index refused what the run wrote: nothing more is published until a full read succeeds (the settle
    // when the run returns), and the refusal is shown once.
    if (!refusal.isEmpty()) owner_.setLastError(refusal);
    if (scan_index_refused_ || owner_.retired_) return;
    scan_index_refused_ = true;
    // Nothing the run writes after this can be shown, so it stops here; its end shows the refusal.
    if (job_ && job_->running()) job_->cancel();
    const ScanSession* session = owner_.scanSession();
    emit resultsUnreadable(session == nullptr || session->index().error.empty()
                               ? tr("The row just written could not be indexed")
                               : QString::fromStdString(session->index().error));
}

bool FitViewModel::takeFile(const edi::ScanFileRecord& record, ScanSummary& counts, QString& refusal) {
    // The index holds this file's row and the notes of the files skipped before it (a skipped file sends no event
    // of its own), retained rows of an earlier run included: fitted and skipped are its counts.
    (void)owner_.runChangedFiles(true);
    const int dataset = owner_.scanFileFitted(record, refusal);
    const ScanSession* session = owner_.scanSession();
    if (session != nullptr && (dataset < 0 || !session->index().error.empty())) return false;
    ++(record.converged ? counts.ok : counts.failed);
    if (session != nullptr) {
        counts.fitted = static_cast<int>(session->index().fitted);
        counts.skipped = static_cast<int>(session->index().skipped);
    } else {
        ++counts.fitted;
    }
    return true;
}

void FitViewModel::showFileTaken(const edi::ScanFileRecord& record, const ScanSummary& counts) {
    setScanCounts(counts, QString::fromStdString(record.file_name));
    // A parametric fit writes every file's row at its end: its progress stays the fit's last iteration and the
    // selection stays where the user put it (ADR-0116).
    if (parametric_) {
        return;
    }
    setProgress(QString(), chi(record.reduced_chi_square), tr("Running"));
    latest_file_ = record.file_name;
    if (following() && pattern_updates_ != kCatchUp && (owner_.patternShown() || !owner_.scanViewShown())) {
        // Stacked and Map selection follows scanFrame at the chosen cadence: changing it here bypasses that throttle.
        owner_.markScanFile(latest_file_);
    }
    followLatest();
}

void FitViewModel::scanFrame(const std::string& file, const edi::FitFrame& frame) {
    frame_requested_ = false;
    // A parametric fit's files are written at its end: their patterns are not followed, and each is acknowledged at
    // once so the job never waits for one (ADR-0116).
    if (parametric_) {
        if (job_) job_->frame_shown();
        return;
    }
    // Only at the end: the first file's pattern, which the job sends unasked, is not drawn either.
    if (!following() || pattern_updates_ == kAtEnd) {
        return;
    }
    if (pattern_updates_ == kCatchUp) {
        // A hidden pattern view must not accumulate a playback queue for a later tab switch.
        if (!owner_.patternShown() && !owner_.scanViewShown()) return;
        // Every file's pattern waits its turn; the fit has gone on already.
        catch_up_.emplace_back(file, frame);
        ++scan_received_;
        emit scanReceivedChanged();
        drainFollowed();
        syncBehind();
        return;
    }
    frame_shown_ = false;
    follow_clock_.start();
    const std::uint64_t token = handOver(file);
    if (owner_.patternShown() || !owner_.scanViewShown()) {
        owner_.followScanFrame(file, frame, token);
    } else {
        // On a Stacked view or Map the file is shown as the current dataset (edi ADR-0029, 8), in every update mode,
        // so the view moves with the scan as each file finishes (the owner, 2026-11-04).
        owner_.followScanSelection(file, token);
    }
}

bool FitViewModel::waitsForView(int mode) const {
    // Fit waits: while a pattern chart, a Stacked view or a Map is on screen, which shows every file; with none, as
    // on the Correlations or Evolution tab or another page, there is nothing to wait for.
    return mode == kEveryPattern && (owner_.patternShown() || owner_.scanViewShown());
}

bool FitViewModel::viewReady() const {
    // A pattern chart once the last view asked for is applied; a Stacked view or Map with no dataset read pending, in
    // every update mode. With neither (Meas vs calc, Correlations, Structure, Evolution, another page) the followed
    // file's model still follows at the chosen cadence, so those views and the parameter table move with the fit (the
    // owner, 2026-11-17); the fit does not wait for them (waitsForView).
    if (owner_.patternShown()) {
        return owner_.followReady();
    }
    // Settled, as for Stacked and Map: no read in flight, the last view asked for applied.
    return owner_.viewSettled();
}

std::uint64_t FitViewModel::handOver(const std::string& file) {
    handed_file_ = file;
    handed_token_ = ++last_token_;
    return handed_token_;
}

void FitViewModel::dropHandedFile() {
    // A receipt still on its way for the file handed over last no longer counts.
    if (handed_token_ != 0) {
        handed_token_ = 0;
        presented_token_ = 0;
        handed_file_.clear();
        owner_.releaseFollow();
    }
}

void FitViewModel::patternDrawn(const std::string& file) {
    followed_file_ = file;
    ++scan_pattern_updates_;
    emit scanPatternUpdatesChanged();
    emit scanShownFileChanged();
}

void FitViewModel::drainFollowed() {
    if (pattern_updates_ != kCatchUp || !frame_shown_ || catch_up_.empty()) {
        return;
    }
    // A pattern chart draws the file's pattern; without one (the Stacked or the Map view) the file is shown as the
    // current dataset.
    const bool chart = owner_.patternShown();
    if (chart ? !owner_.followReady() : !owner_.scanViewShown() || !owner_.viewSettled()) {
        return;  // shown once a view that shows it is on screen
    }
    auto [file, frame] = std::move(catch_up_.front());
    catch_up_.pop_front();
    frame_shown_ = false;
    const std::uint64_t token = handOver(file);
    if (chart) {
        owner_.followScanFrame(file, frame, token);
    } else {
        owner_.followScanSelection(file, token);
    }
}

void FitViewModel::syncBehind() {
    const bool behind = pattern_updates_ == kCatchUp && !catch_up_.empty();
    if (behind != behind_) {
        behind_ = behind;
        emit scanBehindChanged();
    }
    // The scan ended while its patterns were drawn: the view it held back is shown now that they are.
    if (!scanning_ && !catchingUp() && caught_up_pending_) {
        caught_up_pending_ = false;
        owner_.scanCaughtUp();
    }
}

void FitViewModel::followLatest() {
    if (scan_ending_ || !following() || frame_requested_ || !frame_shown_ || !job_ || !viewReady() ||
        pattern_updates_ == kAtEnd || pattern_updates_ == kCatchUp) {
        return;
    }
    const int interval = pattern_updates_ == kEveryPattern    ? 0
                         : pattern_updates_ == kOncePerSecond ? kOncePerSecondMs
                                                              : kFollowIntervalMs;
    if (follow_clock_.isValid() && follow_clock_.elapsed() < interval) {
        if (!follow_timer_.isActive()) {
            follow_timer_.start(static_cast<int>(interval - follow_clock_.elapsed()));
        }
        return;
    }
    // The job sends the pattern of the next file it fits; a file finished before that is not drawn.
    frame_requested_ = true;
    job_->frame_shown();
}

void FitViewModel::patternShownChanged() {
    if (pattern_updates_ == kCatchUp && !owner_.patternShown() && !owner_.scanViewShown()) {
        catch_up_.clear();
        dropHandedFile();
        frame_shown_ = true;
        syncBehind();
    }
    // Every pattern: the worker waits for a drawing only while a chart can draw one.
    if (job_) {
        job_->wait_for_patterns(waitsForView(pattern_updates_));
        job_->send_every_pattern(pattern_updates_ == kCatchUp);
    }
    followShown();
}

void FitViewModel::followShown() {
    if (pattern_updates_ == kCatchUp) {
        drainFollowed();
        syncBehind();
        return;
    }
    if (following() && !follow_timer_.isActive()) {
        followLatest();
    }
}

void FitViewModel::followPresented(std::uint64_t token, const std::string& file) {
    if (token == 0 || token != handed_token_ || presented_token_ == token) {
        return;
    }
    presented_token_ = token;
    // The interval runs from the drawing, so no two drawn patterns are closer than it.
    follow_clock_.start();
    patternDrawn(file);
}

void FitViewModel::followRendered(std::uint64_t token, const std::string& file, bool drawn) {
    if (token == 0 || token != handed_token_) {
        return;  // a receipt for a file handed over before the one awaited, or one already dropped
    }
    const bool presented = presented_token_ == token;
    handed_token_ = 0;
    handed_file_.clear();
    presented_token_ = 0;
    if (drawn && !presented) {
        follow_clock_.start();
        patternDrawn(file);
    }
    frame_shown_ = true;
    followShown();
}

void FitViewModel::setScanCounts(const ScanSummary& counts, const QString& file) {
    scan_.files = counts.files;
    scan_.fitted = counts.fitted;
    scan_.skipped = counts.skipped;
    scan_.ok = counts.ok;
    scan_.failed = counts.failed;
    sync();
    emit scanSummaryChanged();
    emit scanFilesChanged();
    emit scanOkChanged();
    emit scanFailedChanged();
    emit scanProgressChanged();
    emit scanProcessedChanged();
    emit scanFittedChanged();
    emit scanTotalChanged();
    const int percent = scan_.files > 0 ? static_cast<int>(100.0 * scan_.processed() / scan_.files) : 0;
    QStringList parts{QStringLiteral("%1/%2").arg(scan_.processed()).arg(scan_.files),
                      QStringLiteral("%1%").arg(percent)};
    if (!file.isEmpty()) {
        parts.append(QFileInfo(file).completeBaseName());
    }
    scan_counts_text_ = parts.join(QStringLiteral(" · "));
    syncScanText();
}

void FitViewModel::syncScanText() {
    QString text = fit_step_ == FitStep::Preparing && running_ ? tr("Preparing") : scan_counts_text_;
    if (fit_step_ == FitStep::Finishing && running_) text += QStringLiteral(" · ") + tr("Finishing");
    text += longStageText();
    if (text != scan_text_) {
        scan_text_ = text;
        emit scanTextChanged();
    }
}

QString FitViewModel::longStageText() const {
    if (!longStage()) return {};
    QString text = QStringLiteral(" · ") + workStage();
    if (workTotal() > 0) text += QStringLiteral(" %1/%2").arg(workDone()).arg(workTotal());
    return text;
}

double FitViewModel::sinceScanBegan(std::chrono::steady_clock::time_point at) const {
    return std::chrono::duration<double>(at - scan_began_).count();
}

void FitViewModel::showTimeLeft() {
    const auto seconds =
        time_left_.tick(sinceScanBegan(std::chrono::steady_clock::now()), scan_.files - scan_.processed());
    const QString eta = seconds ? duration(*seconds) : QString();
    if (eta != eta_) {
        eta_ = eta;
        emit etaChanged();
    }
}

void FitViewModel::clearTimeLeft() {
    time_left_ = {};
    if (!eta_.isEmpty()) {
        eta_.clear();
        emit etaChanged();
    }
}

void FitViewModel::setScanRefused(bool refused) {
    if (refused != scan_refused_) {
        scan_refused_ = refused;
        emit scanRefusedChanged();
    }
}

void FitViewModel::setScanning(bool scanning) {
    if (scanning != scanning_) {
        scanning_ = scanning;
        clearTimeLeft();
        emit scanningChanged();
        emit followingChanged();
    }
}

void FitViewModel::setContinuable(bool continuable) {
    if (continuable != continuable_) {
        continuable_ = continuable;
        emit continuableChanged();
    }
}

bool FitViewModel::replacesResults() const {
    // Whatever files are there: a run stopped before its first dataset leaves some too.
    if (!edi::fits_a_scan(project_) || owner_.scanSession() == nullptr || !owner_.scanSession()->holdsResults(project_))
        return false;
    return scan_.processed() == 0 || out_of_date_ || scan_.processed() >= scan_.files || owner_.scanRefitsDatasets();
}

bool FitViewModel::mayReplaceResults(std::function<void()> proceed, std::function<void()> declined) {
    replace_agreed_.reset();
    if (!replacesResults()) return true;
    const auto target = [this] { return owner_.resultsTarget(); };
    // What a fit that waits for a download or for the pattern question starts with later (startImpl).
    const auto agreed = [this, target, asked = target(), proceed = std::move(proceed), declined] {
        if (target() != asked && !mayReplaceResults(proceed, declined)) return;
        replace_agreed_ = target();
        proceed();
    };
    if (!owner_.agreedOneWay({QStringLiteral("statusBar.fit.againDialog"), tr("Fit every dataset again"),
                              tr("The new results replace the earlier ones."), target, agreed, std::move(declined)}))
        return false;
    replace_agreed_ = target();
    return true;
}

void FitViewModel::reset() {
    if (running_ || !can_reset_) {
        return;
    }
    if (!owner_.agreedOneWay({QStringLiteral("statusBar.fit.resetDialog"), tr("Reset fits"),
                              tr("The fit results of every dataset are removed."),
                              [this] { return owner_.resultsTarget(); }, [this] { reset(); }, {}}))
        return;
    if (const QString error = owner_.resetScan(); !error.isEmpty()) {
        emit refused(error);
    }
}

void FitViewModel::syncScanState() {
    // In a scan project the fit button follows the datasets' fits (owner, 2026-10-06): Start fitting while none is
    // fitted, Continue fitting while some are not; once all are, Fit fits them again, each from its own result (owner,
    // 2026-11-27). Reset fits clears them.
    const bool scan = edi::fits_a_scan(project_) && owner_.scan();
    setContinuable(scan && scan_.processed() > 0 && scan_.processed() < scan_.files);
    const ScanSession* session = owner_.scanSession();
    const bool unreadable = session != nullptr && (!session->index().error.empty() || session->run().invalid);
    const bool can_reset = scan && !running_ && (scan_.processed() > 0 || unreadable);
    if (can_reset != can_reset_) {
        can_reset_ = can_reset;
        emit canResetChanged();
    }
}

void FitViewModel::setOutOfDate(bool out_of_date) {
    if (out_of_date != out_of_date_) {
        out_of_date_ = out_of_date;
        emit outOfDateChanged();
        sync();  // outdated results make a fully fitted scan fittable again
    }
}

void FitViewModel::setChangedSinceFit(const QStringList& names) {
    if (names == changed_since_fit_) return;
    changed_since_fit_ = names;
    emit changedSinceFitChanged();
}

void FitViewModel::settleScanCounts() {
    owner_.settleScan();
    const ScanSession* session = owner_.scanSession();
    if (session == nullptr || !session->index().error.empty()) {
        return;
    }
    // Every count from the full read, converged and failed included: events the live index refused are counted
    // here, once the files read whole.
    ScanSummary counts = scan_;
    counts.fitted = static_cast<int>(session->index().fitted);
    counts.skipped = static_cast<int>(session->index().skipped);
    counts.ok = 0;
    counts.failed = 0;
    for (const edi::ScanResultIndex::Row& row : session->index().rows) {
        if (row.offset >= 0) {
            ++(row.converged ? counts.ok : counts.failed);
        }
    }
    setScanCounts(counts, QString());
}

bool FitViewModel::finishScanProjection(std::uint64_t request, int index, bool published, const QString& refusal) noexcept {
    if (!scan_ending_ || owner_.view_applied_ != request || owner_.view_request_ != request) return false;
    const ScanEnding ending = std::move(*scan_ending_);
    scan_ending_.reset();
    if (!owner_.retired_) {
        try {
            QString error = refusal;
            if (index != ending.projection_dataset) {
                error = tr("The scan ended but its final dataset was replaced before it could be shown");
            } else if (!published && error.isEmpty()) {
                error = tr("The scan ended but its final dataset could not be shown");
            }
            scanEnded(ending, error);
        } catch (...) {
            try { emit refused(tr("The scan ended but its results could not be presented")); } catch (...) {}
        }
    }
    return true;
}

void FitViewModel::scanEnded(const ScanEnding& ending, const QString& projection_refusal) {
    const ProjectViewModel::PublicationScope publication(owner_);
    const bool was_presenting = std::exchange(presenting_, true);
    ++finishing_;
    ++fit_writing_;
    const auto release = qScopeGuard([this, was_presenting] {
        --fit_writing_;
        --finishing_;
        presenting_ = was_presenting;
    });
    // The scan's summary and counts describe the same run when the progress bar closes.
    bool shown = false;
    bool presented = false;
    const auto complete = qScopeGuard([&] {
        if (ending.completion) try { ending.completion(presented); } catch (...) {}
    });
    std::exception_ptr summary_failure;
    try { shown = owner_.scanEnded(ending.status, ending.seconds, projection_refusal); }
    catch (...) { summary_failure = std::current_exception(); }
    setRunning(false);
    if (owner_.retired_) return;
    owner_.syncFitMarks(ProjectViewModel::FitMarks::Renewed);  // the shown point's result is this run's now
    if (owner_.retired_) return;
    setScanning(false);
    if (owner_.retired_) return;
    if (summary_failure) std::rethrow_exception(summary_failure);
    if (owner_.out_of_date_held_) owner_.syncOutOfDate();
    if (owner_.retired_) return;
    if (ending.status == edi::FitStatus::ERROR) {
        // The assistant's own fit has this in its answer: Messages lists it and no window opens (edi ADR-0017 §14).
        if (ending.completion) emit owner_.assistantRefused(ending.refusal);
        else emit refused(ending.refusal);
        return;
    }
    if (owner_.evolution() != nullptr) owner_.evolution()->clearIterate();
    if (!shown || owner_.retired_) return;
#if EDI_UI_INSTRUMENTATION
    if (ui_trace_on()) {
        if (const ScanSession* session = owner_.scanSession()) {
            const auto view = static_cast<qint64>(owner_.view_applied_);
            const auto index_end = static_cast<qint64>(session->index().end);
            const auto attempt = static_cast<qint64>(ending.attempt);
            EDI_UI_TRACE("results-index-publication", {{"attempt", attempt}, {"index_end", index_end},
                                                     {"completed", scanProcessed()}, {"view_request", view}});
            if (const ExperimentViewModel* experiment = owner_.currentExperiment();
                ending.projection_dataset >= 0 && experiment != nullptr) {
                trace_scan_completion_ = {{"attempt", attempt}, {"dataset", ending.projection_dataset},
                    {"view_request", view}, {"index_end", index_end}, {"completed", scanProcessed()},
                    {"source_generation", static_cast<qint64>(experiment->patternGeneration())},
                    {"experiment", static_cast<qint64>(experiment->tracePlace())}};
                EDI_UI_TRACE("fit-completion", trace_scan_completion_);
                if (ui_trace_series_work()) {
                    QJsonObject fitted = trace_scan_completion_;
                    fitted.insert("run", attempt);
                    EDI_UI_TRACE("fit-finished", fitted);
                }
            }
        }
    }
#endif
    emit scanFinished();
    if (owner_.retired_) return;
    if (ending.automatic_results) emit automaticResultsRequested();
    presented = !owner_.retired_;
}

// The step first: a presentation that fails leaves the fit to be undone. A fit whose step cannot be kept, as a file
// of it is not written, is not adopted, and everyone hears of it as one that was refused.
std::optional<edi::FitReport> FitViewModel::keepFitStep(const edi::FitReport& given) {
    std::optional<edi::FitReport> not_applied;
    // A sequence that kept nothing, such as a stopped one, has nothing to undo and leaves the history as it is.
    const bool restored = given.sequence != nullptr && given.sequence->project_restored;
    if (given.adopted() && !restored && submitted_single_joint_ && submitted_attempt_ != 0 && !owner_.retired_) {
        if (const QString why = owner_.adoptFit(given.sequence != nullptr, given.status != edi::FitStatus::CANCELLED);
            !why.isEmpty()) {
            not_applied.emplace();
            not_applied->refusal = why.toStdString();
        }
    }
    return not_applied;
}

void FitViewModel::showSavedPatterns(const edi::FitResultBase& result) {
    patterns_saved_ = static_cast<int>(result.patterns_saved);
    if (!result.patterns_problem.empty()) {
        // The fit's results are whole; only its pattern files are not.
        emit owner_.message(tr("The fitted patterns were not all saved in analysis/patterns: %1")
                                .arg(QString::fromStdString(result.patterns_problem)));
    }
}

std::exception_ptr FitViewModel::finishScan(const edi::FitReport& report, bool automatic_results, std::uint64_t attempt,
                                            std::function<void(const edi::FitReport&, bool)>& completion) {
    ScanEnding ending{report.status, QString::fromStdString(report.refusal), static_cast<double>(run_clock_.elapsed()) / 1000.0,
                      automatic_results, -1, attempt, 0, {}};
    const ScanSession* session = owner_.scanSession();
    const auto cannot_show = [] { return tr("The scan ended but its final dataset could not be shown"); };
    std::exception_ptr failure;
    try {
        if (completion) {
            ending.completion = [callback = completion, report](bool presented) { callback(report, presented); };
            completion = {};
        }
        if (catchingUp() || report.status == edi::FitStatus::ERROR || (session && !session->index().error.empty())) {
            scanEnded(ending);
        } else if (presenting_) {
            scanEnded(ending, cannot_show());
        } else {
            // Publish the final dataset's values and s.u. before announcing completion (ADR-0029).
            owner_.live_iterate_.reset();
            const int last = following() && session && !latest_file_.empty() ? session->place(latest_file_) : -1;
            const int index = last >= 0 ? last : std::max(0, owner_.current_dataset_);
            ending.projection_dataset = index;
            dropHandedFile();
            scan_ending_ = std::move(ending);
            if (!owner_.viewDataset(index, true)) {
                if (const auto pending = std::exchange(scan_ending_, std::nullopt)) {
                    scanEnded(*pending, cannot_show());
                }
            }
        }
    } catch (...) {
        failure = std::current_exception();
        if (auto pending = std::exchange(scan_ending_, std::nullopt)) {
            try { scanEnded(*pending, cannot_show()); } catch (...) {}
        }
    }
    return failure;
}

void FitViewModel::ended(const edi::FitReport& given) {
    const ProjectViewModel::PublicationScope publication(owner_);
    const std::optional<edi::FitReport> not_applied = keepFitStep(given);
    const edi::FitReport& report = not_applied ? *not_applied : given;
    // From the first announcement of the ending to the last rollback, the fit is still publishing.
    const QPointer<FitViewModel> finishing(this);
    ++finishing_;
    const auto finished_publishing = qScopeGuard([finishing] { if (finishing) --finishing->finishing_; });
    const auto attempt = submitted_attempt_;
    submitted_attempt_ = 0;
    const bool previous_presentation = presenting_;
    const bool scan_completion = scanning_;
    presenting_ = true;
    // Latch actual adoption before the first Qt notification. A later failed attempt
    // cannot borrow an older fit start; an edit during presentation retires both facts.
    const bool restored = given.sequence != nullptr && given.sequence->project_restored;
    const bool adopted = attempt && report.adopted() && submitted_single_joint_;
    if (adopted) history_attempt_ = attempt;
    if (attempt == latest_attempt_) undo_attempt_ = adopted && !restored ? attempt : 0;
    // Take the callback before any presentation/receiver can throw or replace the
    // model. FitJob owns this report through the entire completion invocation.
    auto completion = std::exchange(native_completion_, {});
    // This completed fit owns its origin even if presentation starts another fit.
    const bool automatic_results = !completion;
    std::exception_ptr failure;
    const bool visible = !owner_.retired_;
    pending_accept_.reset();
    ++fit_writing_;
    // A scan used some pending starts; the model and the template lose exactly those (ADR-0116 decision 13).
    if (visible && !report.used_starts.empty()) {
        try { owner_.dropUsedStarts(report.used_starts); } catch (...) { failure = std::current_exception(); }
    }
    try { if (visible) presentEnded(report, automatic_results, attempt); } catch (...) { failure = std::current_exception(); }
    --fit_writing_;
    presenting_ = previous_presentation;
    if (scan_completion && visible && report.result) {
        showSavedPatterns(*report.result);
    }
    if (scan_completion && visible && !owner_.retired_ && !failure) {
        failure = finishScan(report, automatic_results, attempt, completion);
    }
    // The adopted fit becomes the accepted state only once its presentation has completed; until then the trial it
    // ends is still open and a failed presentation settles like any other unaccepted ending.
    if (auto accepted = std::exchange(pending_accept_, nullptr); accepted && !failure && !stop_rollback_ && visible && !owner_.retired_) {
        accepted_fit_ = std::make_shared<const edi::Project>(project_);
        owner_.history_.accept_trial();
        accepted_step_ = owner_.newestStep();
        owner_.recordFitAdoption();  // Find k reads which experiments this kept fit covers (edi ADR-0078)
        candidate_ = stop_rollback_ = manual_since_accepted_ = false;
        trial_files_.clear();
    }
    const bool stopped = std::exchange(stop_rollback_, false);
    const auto stopped_owner = stop_owner_;
    // Even a presentation failure has a real completed optimizer/publication
    // report. Contain the internal callback independently of ordinary Qt signals.
    if (completion) try { completion(report, visible && !owner_.retired_ && !failure); } catch (...) {}
    // A Stop or disconnect armed during this fit: if its call (retired by then, or not) did not settle the trial, the
    // accepted state comes back now. The attempt's own facts were already reported or are in its report.
    if (stopped && candidate_ && latest_attempt_ == attempt && visible && !owner_.retired_)
        try { (void)restoreAccepted(stopped_owner); } catch (...) {}
    if (visible && !owner_.retired_) try { owner_.syncUndo(); owner_.syncUndoBlocked(); } catch (...) {}
    if (failure) std::rethrow_exception(failure); // Existing FitJob retains its report; no fake UI success.
}

void FitViewModel::presentUnadopted(const edi::FitReport& report, bool automatic_results, double waited) {
    // Nothing was written: the chart goes back to what the project holds.
    const bool unapplied = owner_.unapplied_.has_value();
    if (unapplied) owner_.publish(true);  // the job had put its values into the project
    if (owner_.retired_) return;
    owner_.restorePatterns();
    if (owner_.retired_) return;
    if (report.shown_start_restored) showSequenceStart();
    if (owner_.retired_) return;
    if (unapplied) setProgress(QString(), QString(), tr("Fit not applied"), QStringLiteral("notApplied"));
    else setProgress(QString(), QString(), status_text(report.status), outcome_key(report.status));
    if (owner_.retired_) return;
    setElapsed(duration(waited));
    if (owner_.retired_) return;
    sync();
    if (owner_.retired_) return;
    if (unapplied) {
        owner_.syncUndoBlocked();
        if (!owner_.retired_ && owner_.record_unsettled_.isEmpty()) emit owner_.unappliedFitChanged();
        return;
    }
    // The assistant's fit has its refusal in its report, for the assistant: only the user's own fit says it here.
    if (report.status == edi::FitStatus::ERROR && automatic_results) {
        emit refused(QString::fromStdString(report.refusal));
        if (owner_.retired_) return;
    }
}

void FitViewModel::keepUndoTarget(edi::FitStatus status, std::uint64_t attempt) {
    undo_target_ = starting_.attempt == attempt ? starting_ : UndoTarget{};
    replaced_backgrounds_.clear();
    if (undo_target_.before) {
        for (const auto& before : undo_target_.before->experiments)
            for (const auto& now : project_.experiments)
                if (now->name.value() == before->name.value() && estimated_again(*before, *now))
                    replaced_backgrounds_.push_back({now->name.value(), earlier_background(*before),
                                                     edi::background_estimate_basis(*now)});
    }
    // A fit stopped part way is not accepted: a candidate it ends goes back to the accepted state.
    if (status != edi::FitStatus::CANCELLED) pending_accept_ = std::make_shared<const edi::Project>(project_);
}

void FitViewModel::showOutcome(const edi::FitReport& report, const edi::FitResultBase& result, double waited) {
    // The trial steps the solver took before its counted iterations are steps too (crysta's descent probes).
    const QString steps = result.multistart_probe_iterations > 0
                              ? tr("%1 + %2 trial").arg(result.iterations).arg(result.multistart_probe_iterations)
                              : QString::number(result.iterations);
    // A staged fit handed back keeps its last accepted stage, which the status bar must not call a success.
    const bool handed_back = report.sequence && report.sequence->status == "handed_back";
    // One with a displacement below zero keeps its values and is not called a success either.
    const bool not_physical = report.sequence && report.sequence->status == "not_physical";
    const QString outcome = handed_back ? QStringLiteral("handedBack")
                            : not_physical ? QStringLiteral("notPhysical")
                                           : outcome_key(shown_status(report.status, result.stopping_rule));
    const QString outcome_text = handed_back    ? handed_back_text(*report.sequence, owner_.registry_->items())
                                 : not_physical ? outcome_word(outcome)
                                                : status_text(shown_status(report.status, result.stopping_rule));
    // A sequence's before is its own start, which it reported once; its result's pre-fit is its last stage's.
    const double before = report.sequence && std::isfinite(chi_before_) ? chi_before_ : result.pre_fit.reduced_chi_square;
    setProgress(steps, QStringLiteral("%1 → %2").arg(chi(before), chi(result.reduced_chi_square)),
                outcome_text, outcome);
    if (owner_.retired_) return;
    // This session saw the whole wait, so it shows it; a reopened project shows its stored fitting time.
    setElapsed(duration(waited));
    if (owner_.retired_) return;
    if (handed_back || not_physical) {
        results_->setRecord(project_, outcome, outcome_text);
    } else {
        results_->setRecord(project_);
    }
}

void FitViewModel::presentAdopted(const edi::FitReport& report, bool automatic_results, std::uint64_t attempt,
                                  double waited) {
    // The table, the χ², the chart and the texts all come from this one result, in this one step.
    value_warnings_ = report.result ? report.result->warnings : std::vector<edi::FitValueWarning>{};
    if (starting_.attempt == attempt && starting_.before && corrections_added(*starting_.before, project_)) {
        owner_.publish(true);  // the added correction brings its rows
        if (owner_.retired_) return;
    }
    owner_.publishFit(submitted_single_joint_ && attempt != 0);
    if (owner_.retired_) return;
    if (report.shown_start_restored) showSequenceStart();
    if (owner_.retired_) return;
    if (submitted_single_joint_) keepUndoTarget(report.status, attempt);
    if (!report.result && report.status == edi::FitStatus::DONE) {
        // A standard fit that only added a relation: the project's earlier fit, if any, is the one to show.
        showRestoredRecord();
        if (owner_.retired_) return;
        sync();
    }
    if (!report.result) return;
    const edi::FitResultBase& result = *report.result;
    showOutcome(report, result, waited);
    if (owner_.retired_) return;
    sync();
    if (owner_.retired_) return;
    if (report.sequence) {
        for (const std::string& hint : report.sequence->hints) {
            emit owner_.information(QString::fromStdString(hint));
            if (owner_.retired_) return;
        }
    }
    finished_attempt_ = attempt;
    const auto finish_identity = qScopeGuard([this, attempt] { if (finished_attempt_ == attempt) finished_attempt_ = 0; });
    emit finished();
    if (owner_.retired_) return;
    if (automatic_results) emit automaticResultsRequested();
    if (owner_.retired_) return;
}

void FitViewModel::presentEnded(const edi::FitReport& report, bool automatic_results, std::uint64_t attempt) {
    // The wait ends as the results arrive: the value shown is taken now, not after they are presented.
    const double waited = static_cast<double>(clock_.elapsed()) / 1000.0;
    clock_from_start_ = false;
    // The last delivery: a frame still waiting is older than what follows, and is dropped.
    frame_timer_.stop();
    follow_timer_.stop();
    clock_timer_.stop();
    pending_frame_.reset();
    frame_requested_ = false;
    // Catching up, the pattern being drawn still is.
    frame_shown_ = pattern_updates_ != kCatchUp || handed_token_ == 0;
    if (scanning_) {
        // A followed scan always ends on its last file, whatever the interval skipped; catching up, it ends on it
        // once the patterns before it are drawn.
        caught_up_pending_ = catchingUp();
        // Files skipped after the last row have sent no event: the counts are settled first, so the running bar
        // closes on every file the run processed, whatever it ended as.
        settleScanCounts();
        if (owner_.retired_) return;
        return;
    }
    stage_timer_.stop();
    setWorkProgress(std::nullopt);
    if (owner_.retired_) return;
    setRunning(false);
    if (owner_.retired_) return;
    // A fit the calculation refused for its widths: the values that give them are named as after a finished one.
    // One stopped without a result leaves the marks of the one shown, judged again if its values changed meanwhile.
    if (!report.adopted())
        owner_.syncFitMarks(report.status == edi::FitStatus::ERROR ? ProjectViewModel::FitMarks::Refused : ProjectViewModel::FitMarks::Changed);
    if (owner_.retired_) return;
    if (report.adopted()) {
        presentAdopted(report, automatic_results, attempt, waited);
        return;
    }
    presentUnadopted(report, automatic_results, waited);
}

void FitViewModel::setRunning(bool running) {
    const ProjectViewModel::PublicationScope publication(owner_);
    if (owner_.retired_) return;
    if (running != running_) {
        running_ = running;
        if (!running) {
            qCInfo(lcApp, "fit finished");
            owner_.parameters()->setFitCounts(std::nullopt);
            if (owner_.retired_) return;
        } else if (scanning_) {
            setProgress(QString(), QString(), tr("Running"));
            if (owner_.retired_) return;
        }
        // canUndo is settled before the change is announced, so a listener reading both sees one state:
        // when a fit ends, the start state it can undo is already back.
        syncScanText();
        if (owner_.retired_) return;
        sync();
        if (owner_.retired_) return;
        emit runningChanged();
        if (owner_.retired_) return;
    }
}

void FitViewModel::setFollowing(bool following) {
    const ProjectViewModel::PublicationScope publication(owner_);
    if (owner_.retired_) return;
    if (job_) {
        job_->follow(following);
    }
    if (following != following_) {
        following_ = following;
        emit followingChanged();
        if (owner_.retired_) return;
        // Follow turned on again: the newest finished file is shown now, calculated beside the scan, and the next
        // ones as they come.
        if (this->following() && !latest_file_.empty() && latest_file_ != followed_file_ &&
            pattern_updates_ != kAtEnd && !catchingUp()) {
            frame_shown_ = false;
            follow_clock_.start();
            owner_.followScanFile(latest_file_, handOver(latest_file_));
            if (owner_.retired_) return;
        }
        // Follow turned off: a file still waiting to be drawn is not counted, nor drawn.
        if (!this->following()) {
            catch_up_.clear();
            dropHandedFile();
            frame_shown_ = true;
            syncBehind();
        }
    }
    followLatest();
}

void FitViewModel::setPatternUpdates(int mode) {
    mode = mode >= kEveryPattern && mode <= kCatchUp ? mode : kAdaptive;
    if (job_) {
        job_->wait_for_patterns(waitsForView(mode));
        job_->send_every_pattern(mode == kCatchUp);
    }
    if (mode != pattern_updates_) {
        // Another mode draws the newest file from here on: the patterns still waiting are not drawn.
        catch_up_.clear();
        pattern_updates_ = mode;
        emit patternUpdatesChanged();
        syncBehind();
        if (mode == kCatchUp) {
            drainFollowed();
        } else {
            followLatest();
        }
    }
}

QString FitViewModel::workStage() const {
    if (!work_progress_) return {};
    switch (work_progress_->stage) {
        case edi::FitWorkStage::Background:
            return QString::fromStdString(edi::category_label("background"));
        case edi::FitWorkStage::AutoProbes:
            return tr("Trying settings");
        case edi::FitWorkStage::Jacobian:
            return tr("Derivatives");
        case edi::FitWorkStage::Step:
            return tr("Trying a step");
        case edi::FitWorkStage::Polish:
            return tr("Final scaling");
        case edi::FitWorkStage::Statistics:
            return tr("Uncertainties");
    }
    return {};
}

void FitViewModel::setWorkProgress(std::optional<edi::FitWorkProgress> progress) {
    const QString stage = workStage();
    const int done = workDone();
    const int total = workTotal();
    const bool long_stage = longStage();
    work_progress_ = progress;
    if (long_stage != longStage()) {
        emit longStageChanged();
        if (owner_.retired_) return;
    }
    if (stage != workStage()) {
        emit workStageChanged();
        if (owner_.retired_) return;
    }
    if (done != workDone()) {
        emit workDoneChanged();
        if (owner_.retired_) return;
    }
    if (total != workTotal()) emit workTotalChanged();
}

void FitViewModel::startFitStep(FitStep step) {
    fit_step_ = step;
    syncStepText();
}

void FitViewModel::syncStepText() {
    syncScanText();
    if (owner_.retired_) return;
    QString text;
    if (parametric_ && fit_step_ == FitStep::Fitting && iterations_.isEmpty()) {
        // What runs: the first round fits each pattern's own parameters, the shared values held, before the Joint
        // iterations (ADR-0116); the bar says it short and its tooltip in full.
        text = tr("Own parameters · %1/%2").arg(round_done_).arg(scan_.files);
    } else {
        switch (fit_step_) {
            case FitStep::Preparing:
                text = tr("Preparing");
                break;
            case FitStep::Fitting:
                text = iterations_.isEmpty() || iterations_ == QLatin1String("0") ? tr("Fitting")
                       : parametric_                     ? tr("Joint iteration %1").arg(iterations_)
                                                         : tr("Iteration %1").arg(iterations_);
                break;
            case FitStep::Finishing:
                text = tr("Finishing");
                break;
        }
    }
    text += longStageText();
    // A shown staged fit names itself first; between its fits, the last result.
    if (!staged_text_.isEmpty() && !running_) text = staged_end_;
    if (!staged_text_.isEmpty()) text = text.isEmpty() ? staged_text_ : staged_text_ + QStringLiteral(" · ") + text;
    if (text != step_text_) {
        step_text_ = text;
        emit stepTextChanged();
    }
}

void FitViewModel::setElapsed(const QString& elapsed) {
    if (elapsed != elapsed_) {
        elapsed_ = elapsed;
        emit elapsedChanged();
    }
}

void FitViewModel::setProgress(const QString& iterations, const QString& goodness, const QString& status,
                               const QString& outcome) {
    const ProjectViewModel::PublicationScope publication(owner_);
    if (owner_.retired_) return;
    if (iterations != iterations_) {
        iterations_ = iterations;
        emit iterationsChanged();
        if (owner_.retired_) return;
    }
    if (goodness != goodness_of_fit_) {
        goodness_of_fit_ = goodness;
        emit goodnessOfFitChanged();
        if (owner_.retired_) return;
    }
    if (status != status_) {
        status_ = status;
        const QString note = status_.endsWith(record_note_) ? record_note_ : QString();
        const bool other_note = note != shown_note_;
        shown_note_ = note;
        emit statusChanged();
        if (owner_.retired_) return;
        if (other_note) emit recordNoteChanged();
        if (owner_.retired_) return;
    }
    if (outcome != outcome_) {
        outcome_ = outcome;
        if (!outcome.isEmpty()) {
            qCInfo(lcCrysta, "fit %s: %s", qPrintable(outcome), qPrintable(status));  // crysta's answer, in the run log
        }
        emit outcomeChanged();
        if (owner_.retired_) return;
    }
}

}  // namespace edi_app
