// SPDX-License-Identifier: BSD-3-Clause
#include "report_view_model.hpp"
#include <QScopeGuard>

#include <QByteArray>
#include <QCoreApplication>
#include <QPointer>
#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QTimeZone>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QJsonDocument>
#include <algorithm>
#include <chrono>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "background.hpp"
#include "correlation_view_model.hpp"
#include "edi/io.hpp"
#include "edi/report_html.hpp"
#include "edi/report_save.hpp"
#include "fit_view_model.hpp"
#include "project_view_model.hpp"
#include "report_pdf.hpp"
#include "ui_probe.hpp"
#include "web_files.hpp"

namespace edi_app {

namespace {

QJsonObject report_request(std::uint64_t generation) {
    return {{"builder", "report"}, {"view", "V12/report"}, {"generation", static_cast<qint64>(generation)}};
}

}  // namespace

#if EDI_UI_INSTRUMENTATION
QJsonObject ReportViewModel::traceCurrentWork() const {
    if (!active_ || !current() || trace_work_generation_ == 0 || trace_work_generation_ != adopted_generation_) return {};
    return report_request(trace_work_generation_);
}
#endif

ReportViewModel::ReportViewModel(ProjectViewModel& project, QObject* parent)
    : QObject(parent), project_(project), colour_scheme_(project.colourScheme()) {
    connect(this, &ReportViewModel::modelChanged, this, &ReportViewModel::modelRevisionChanged);
    connect(this, &ReportViewModel::modelChanged, this, &ReportViewModel::headerChanged);
    connect(this, &ReportViewModel::modelChanged, this, &ReportViewModel::completeChanged);
    connect(this, &ReportViewModel::savedReportsChanged, this, &ReportViewModel::lastSavedFiguresChanged);
    // A slider release can mark the report stale after announcing the end of its calculation.
    connect(&project_, &ProjectViewModel::calculatingChanged, this, &ReportViewModel::calculatingChanged,
            Qt::QueuedConnection);
    // The structure figures take the structure view's element colours.
    if (StructureViewOptions* view = project_.structureViewOptions()) {
        connect(view, &StructureViewOptions::colorSchemeChanged, this, &ReportViewModel::refresh);
    }
    // The charts take each block's colour at its position in the palette, as the app's pages do.
    connect(&project_, &ProjectViewModel::colourPositionsChanged, this, &ReportViewModel::refresh);
    connect(&project_, &ProjectViewModel::structureMarksChanged, this, &ReportViewModel::refresh);
    refresh();
}

bool ReportViewModel::calculating() const {
    // A fit counts until it ends: between its own calculations the project is idle, but the report is not yet the
    // fit's outcome.
    const FitViewModel* fit = project_.fit();
    return project_.calculating() || (fit != nullptr && fit->running());
}

void ReportViewModel::setColourScheme(const QString& scheme) {
    if (scheme != colour_scheme_) {
        colour_scheme_ = scheme;
        emit colourSchemeChanged();
        refresh();
    }
}

void ReportViewModel::setActive(bool active) {
    if (active != active_) {
        active_ = active;
        EDI_UI_TRACE("view-visibility", {{"view", "V12/report"}, {"shown", active_}});
        // A build whose whole report is on view ends hidden too: only its saved reports are left to judge, and a page
        // shown again would make it all anew.
        if (!active_) {
            if (!shown_whole_) withdrawBuilds();
            report_time_.clear();
            // A save keeps the page active: one still taking figures has gone with its page, as when a tutorial sets
            // the project aside.
            const QPointer<ReportViewModel> self(this);
            endFigures();
            if (!self) return;
        } else if (!current() && (dirty_ || !shown_whole_)) {
            requestBuild();
        }
        emit activeChanged();
    }
}

void ReportViewModel::withdrawBuilds() const {
    if (queued_generation_ == 0 && (running_generation_ == 0 || running_generation_ != build_generation_)) return;
    const std::uint64_t withdrawn = build_generation_;
    if (withdrawn == running_generation_) running_withdrawn_ = true;
    queued_generation_ = 0;
    EDI_UI_TRACE("request-withdrawn", report_request(withdrawn));
    wanted_->store(++build_generation_);
    dirty_ = true;
}

std::pair<qint64, qint64> ReportViewModel::input() const {
    const auto* scan = project_.scanSession();
    return {static_cast<qint64>(project_.revision()), scan ? static_cast<qint64>(scan->index().end) : qint64{-1}};
}

void ReportViewModel::refresh() {
    project_.invalidateSnapshots();  // whatever asked for the refresh changed what the report reads
    // The settings the project now states, announced when they changed (an edit, or its undo).
    if (const QStringList keys = hidden(); keys != published_hidden_) {
        published_hidden_ = keys;
        emit hiddenChanged();
    }
    if (const bool embedded = embedLibraries(); embedded != published_embed_) {
        published_embed_ = embedded;
        emit embedLibrariesChanged();
    }
    const auto publish = [this](bool& published, bool now, void (ReportViewModel::*signal)()) {
        if (now != published) {
            published = now;
            emit(this->*signal)();
        }
    };
    publish(published_writes_html_, writesHtml(), &ReportViewModel::writesHtmlChanged);
    publish(published_writes_pdf_, writesPdf(), &ReportViewModel::writesPdfChanged);
    publish(published_writes_cif_, writesCif(), &ReportViewModel::writesCifChanged);
    // A hidden report already stale for this same input has nothing new to wait for: a change notifies it more than
    // once, and the build when shown reads everything anyway.
    if (!active_ && dirty_ && !behind()) return;
    marked_input_ = input();
    dirty_ = true;
    EDI_UI_TRACE("view-invalidation", traceViewState());
    // A hidden page waits: its saved reports' states need the model, and building it for every change of a running
    // scan made each fitted dataset rebuild the whole report. The page builds once when shown (setActive); a build
    // running when the change came is superseded.
    if (!active_) {
        withdrawBuilds();
#if EDI_UI_INSTRUMENTATION
        if (ui_trace_series_work()) {
            if (const auto* session = project_.scanSession()) {
                emit traceIndexInvalidated(session->index().end, static_cast<qint64>(project_.revision()));
            }
        }
#endif
        return;
    }
    requestBuild();
}

void ReportViewModel::ensureBuilt() const {
    // A read asks a worker for the model and reads the last one until the new one lands (ADR-0102 rule 3): the
    // preview reads the model as its page is shown, before the page's active binding has turned. Only a save builds
    // here (saveReport).
    // A hidden page's read takes the last model: only a shown page asks for a build (rule 1).
    if (active_ && dirty_ && running_generation_ == 0) {
        const_cast<ReportViewModel*>(this)->requestBuild();  // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }
}

ReportHeader ReportViewModel::header() const {
    edi::ReportOptions options;
    options.generated = report_time_;
    const edi::ReportModel model = edi::report_header(project_.project(), options);
    report_time_ = model.generated;
    ReportHeader header{QString::fromStdString(model.title), QString::fromStdString(model.name),
                        QString::fromStdString(model.authors), QString::fromStdString(model.description), {}, {}, {},
                        QString::fromStdString(model.generated)};
    for (const std::string& id : model.structure_ids) header.structure_ids << QString::fromStdString(id);
    for (const std::string& id : model.experiment_ids) header.experiment_ids << QString::fromStdString(id);
    for (const edi::ReportSection section : model.sections) header.sections << QString::fromUtf8(edi::report_section_name(section));
    return header;
}

void ReportViewModel::publishModel() {
    emit modelChanged();
    const QString stem = fileStem();
    if (stem != published_file_stem_) {
        published_file_stem_ = stem;
        emit fileStemChanged();
    }
}

void ReportViewModel::showsPart(const QString& section, const QString& id, const QString& category) {
    const Part part{section.toStdString(), id.toStdString()};
    in_view_->set({part, category.toStdString()});
    // Not waited for: the page goes to the report's start, which is then made first. A build already replaced says
    // nothing of the next one's parts.
    if (running_generation_ != 0 && running_generation_ == build_generation_ && !id.isEmpty() && !build_parts_.contains(part))
        emit partRemoved(section, id, {});
}

std::optional<std::size_t> ReportViewModel::placeOf(const edi::ReportModel& report, const Part& part) {
    const auto among = [&part](const auto& list) -> std::optional<std::size_t> {
        const auto found = std::ranges::find_if(list, [&part](const auto& item) { return item.id == part.second; });
        return found == list.end() ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(found - list.begin()));
    };
    if (part.first == "structures") return among(report.structures);
    if (part.first != "experiments") return std::nullopt;
    const auto place = among(report.experiments);
    return place ? std::optional<std::size_t>(report.structures.size() + *place) : std::nullopt;
}

ReportViewModel::Part ReportViewModel::partAt(const edi::ReportModel& report, std::size_t place) {
    const std::size_t structures = report.structures.size();
    return place < structures ? Part{"structures", report.structures[place].id} : Part{"experiments", report.experiments[place - structures].id};
}

ReportViewModel::Inputs ReportViewModel::prepare() const {
    // The project's report settings (ADR-0036 §7) and the app's choices, given as the CLI and Python give them: the
    // Preferences' palette and, of a fit of several experiments, the experiment the Analysis page shows; then the
    // blocks' positions in the palette and the structure view's element colours.
    const edi::Project& project = project_.project();
    Inputs inputs;
    inputs.in_view = in_view_;
    edi::ReportOverrides& choices = inputs.choices;
    if (edi::colour_scheme_from_name(colour_scheme_.toStdString())) {
        choices.colour_scheme = colour_scheme_.toStdString();
    }
    // The pattern chart's x axis, also one the project file cannot name yet (Q, sinθ/λ).
    choices.x_axis = project_.patternXAxis().toStdString();
    const int shown = project_.currentExperimentIndex();
    if (!project_.scan() && shown > 0 && static_cast<std::size_t>(shown) < project.experiments.size()) {
        choices.correlation_experiment = project.experiments[static_cast<std::size_t>(shown)]->name.value();
    }
    const StructureViewOptions* view = project_.structureViewOptions();
    inputs.vesta = view != nullptr && view->colorScheme() == QLatin1String("vesta");
    inputs.colour_positions = project_.colourPositions();
    inputs.structure_marks = project_.structureMarks();
    // Shared, not copied here: a scan's template copy is made again only when the template changes (ADR-0102 rule 3).
    inputs.input = project_.reportSnapshot();
    const QDir reports(reportsDirectory());
    for (const auto& file : project.report_files) {
        if (reports.exists(QString::fromStdString(file->name.value()))) {
            inputs.formats.push_back(file->format.value());
        }
    }
    inputs.embed = embedLibraries();
    if (inputs.embed) {
        if (const edi::ReportLibraries* read = libraries()) {
            inputs.libraries = std::make_shared<const edi::ReportLibraries>(*read);
        }
    }
    return inputs;
}

namespace {

QStringList figure_gaps(const edi::Project& project, const edi::ReportModel& report) {
    QStringList gaps;
    for (const auto& experiment : project.experiments) {
        if (experiment->linked_structures.size() == 0) continue;
        for (const edi::ReportExperiment& shown : report.experiments) {
            if (shown.id != experiment->name.value()) continue;
            const auto& series = shown.pattern.presentation.series;
            const bool calc = std::any_of(series.begin(), series.end(),
                                          [](const edi::PatternSeries& one) { return one.id == "calc"; });
            if (!calc) gaps << QStringLiteral("experiment %1: no calculated pattern").arg(QString::fromStdString(shown.id));
        }
    }
    for (const auto& structure : project.structures) {
        if (structure->atom_sites.size() == 0) continue;
        for (const edi::ReportStructure& shown : report.structures) {
            if (shown.id == structure->name.value() && shown.scene.atoms.empty()) {
                gaps << QStringLiteral("structure %1: no atoms in its view").arg(QString::fromStdString(shown.id));
            }
        }
    }
    return gaps;
}

}  // namespace

void ReportViewModel::present(Built& built) {
    // The text sections' values for QML; the charts read report_ through their controllers.
    edi::ReportModel text = built.report;
    for (edi::ReportStructure& structure : text.structures) {
        structure.scene = {};
        structure.view = {};
        structure.drawing = {};
    }
    for (edi::ReportExperiment& experiment : text.experiments) {
        experiment.pattern = {};
    }
    built.model = QJsonDocument::fromJson(QByteArray::fromStdString(edi::report_to_json(text))).toVariant().toMap();
    // A long table's rows leave the QML model: converting thousands of rows to QML values was most of a shown
    // Report's cost (ADR-0102 rule 2). The table keeps its key and count, and its rows are read from rowsModel.
    std::function<void(QVariant&, const QString&)> strip = [&](QVariant& value, const QString& path) {
        if (value.typeId() == QMetaType::QVariantMap) {
            QVariantMap map = value.toMap();
            if (auto table = map.find(QStringLiteral("table")); table != map.end() && table->typeId() == QMetaType::QVariantMap) {
                QVariantMap fields = table->toMap();
                const QVariantList rows = fields.value(QStringLiteral("rows")).toList();
                if (rows.size() > 100) {
                    QStringList joined;
                    joined.reserve(rows.size());
                    for (const QVariant& row : rows) joined.append(row.toStringList().join(QChar(0x1f)));
                    built.rows.insert(path, joined);
                    fields.insert(QStringLiteral("rows"), QVariantList());
                    fields.insert(QStringLiteral("rows_key"), path);
                    fields.insert(QStringLiteral("row_count"), rows.size());
                    *table = fields;
                }
            }
            for (auto it = map.begin(); it != map.end(); ++it) strip(it.value(), path + QLatin1Char('/') + it.key());
            value = map;
        } else if (value.typeId() == QMetaType::QVariantList) {
            QVariantList list = value.toList();
            for (qsizetype i = 0; i < list.size(); ++i) strip(list[i], path + QLatin1Char('/') + QString::number(i));
            value = list;
        }
    };
    QVariant root = built.model;
    strip(root, QString());
    built.model = root.toMap();
    // The pattern style table holds a style per dataset (tens of thousands for a long scan, most of the model); the
    // QML preview reads only the measured style, the charts read the table from reportModel().
    QVariantList measured;
    for (const QVariant& style : built.model.value(QStringLiteral("pattern_styles")).toList()) {
        if (style.toMap().value(QStringLiteral("key")).toString() == QLatin1String("meas.0")) measured.append(style);
    }
    built.model.insert(QStringLiteral("pattern_styles"), measured);
}

ReportViewModel::Built ReportViewModel::make(const Inputs& inputs, const Deliver& deliver) {
    Built built;
    const auto options_for = [&inputs](const edi::Project& project) {
        edi::ReportOptions options = edi::effective_report_options(project, inputs.choices);
        options.element_colours = inputs.vesta ? edi::ColorScheme::Vesta : edi::ColorScheme::Jmol;
        options.colour_positions = inputs.colour_positions;
        options.structure_marks = inputs.structure_marks;
        return options;
    };
    // The page's report states the time its title block shows already; the options kept for a save state none.
    const auto timed = [&inputs](edi::ReportOptions options) {
        options.generated = inputs.generated;
        return options;
    };
    // The report so far, for a page that shows none yet: its layout before anything is calculated, then each section as
    // it is made, a few a second at most, whatever banks are still to come.
    std::optional<std::chrono::steady_clock::time_point> last;
    const auto part = [&](const edi::ReportModel& report, const edi::ReportOptions& options) {
        constexpr auto kPause = std::chrono::milliseconds(300);
        const auto now = std::chrono::steady_clock::now();
        if (last && now - *last < kPause) return true;
        Built so_far;
        so_far.report = report;
        so_far.options = options;
        present(so_far);
        const bool wanted = deliver(std::move(so_far));
        last = std::chrono::steady_clock::now();
        return wanted;
    };
    // The report so far, for a page that shows a whole one: only the part in view, as soon as it is made.
    std::optional<Part> renewed;
    const auto renew = [&](const edi::ReportModel& report, const edi::ReportOptions& options) {
        if (!inputs.wanted()) return false;
        const Place asked = inputs.in_view->get();
        const std::size_t structures = report.structures.size();
        if (renewed && asked.part != *renewed) renewed.reset();  // asked for again later, it is shown again (see startBuild)
        if (renewed || asked.part.first.empty() || structures + report.experiments.size() == 0) return true;
        const std::size_t place = placeOf(report, asked.part).value_or(0);  // removed since: the start of the report
        if (place < structures ? report.structures[place].categories.empty() : report.experiments[place - structures].categories.empty()) return true;
        renewed = asked.part;
        Built so_far;
        so_far.report = report;
        so_far.options = options;
        so_far.renewed = place;
        so_far.asked = asked;
        present(so_far);
        return deliver(std::move(so_far));
    };
    if (deliver && !inputs.renews) {
        try {
            const edi::ReportOptions options = options_for(*inputs.input);
            if (!part(edi::report_layout(*inputs.input, timed(options)), options)) return built;
            last.reset();  // the first tables follow at once
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the build below says what it can
        }
    }
    // A project's computed state (its calculated patterns, its structures' computed categories) does not survive a
    // copy, and the input is the project's shared copy: one that is not a scan is calculated here first, as the report
    // builder calculates a scan's template itself. Built from the copy alone, a joint TOF project's report drew only
    // its measured data and empty structure views (the owner, 2026-11-21).
    std::optional<edi::Project> calculated;
    if (!edi::fits_a_scan(*inputs.input)) {
        calculated.emplace(*inputs.input);
        try {
            edi::apply_relations(*calculated);
            calculated->calculate();
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — a refused calculation reports what it has
        }
    }
    const edi::Project& source = calculated ? *calculated : *inputs.input;
    try {
        built.options = options_for(source);
        bool stopped = false;
        edi::ReportProgress progress;
        if (deliver)
            progress = [&](const edi::ReportModel& so_far) {
                stopped = !(inputs.renews ? renew(so_far, built.options) : part(so_far, built.options));
                return !stopped;
            };
        const edi::ReportModel layout = deliver ? edi::report_layout(source, timed(built.options)) : edi::ReportModel{};
        built.report = edi::build_report(source, timed(built.options), progress,
                                         [&inputs, &layout] { return placeOf(layout, inputs.in_view->get().part).value_or(0); });
        if (stopped) return built;  // a newer request replaced this one, which is then not shown
        built.figure_gaps = figure_gaps(source, built.report);
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — a project the builder refuses shows no report
        built.options = {};
        built.report = {};
    }
    present(built);
    // Whole now: shown before the saved reports are judged below, which no page waits for.
    if (deliver && !inputs.renews && !built.report.sections.empty()) {
        Built whole;
        whole.model = built.model;
        whole.rows = built.rows;
        whole.report = built.report;
        whole.options = built.options;
        whole.figure_gaps = built.figure_gaps;
        whole.whole = true;
        if (!deliver(std::move(whole))) return built;
    }
    built.json = edi::report_to_json(built.report);
    // The saved reports are judged against what each format's writer would write now (savedReports).
    const edi::ReportModel* judged = &built.report;
    if (edi::chooses_presentation(built.options)) {
        try {
            built.judged = edi::build_report(source, edi::report_file_options(built.options));
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — as above: no report
            built.judged = edi::ReportModel{};
        }
        judged = &*built.judged;
    }
    static const edi::ReportLibraries kOnline;
    for (const std::string& format : inputs.formats) {
        const QString key = QString::fromStdString(format);
        if (built.digests.contains(key)) continue;
        if (format == "cif") {
            try {
                built.cif_digest = edi::fnv1a64(edi::cif_report_text(source));
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — no CIF report: judged out of date
                built.cif_digest = std::string();
            }
            built.digests.insert(key, QString::fromStdString(*built.cif_digest));
        } else {
            const edi::ReportLibraries& used = format == "html" && inputs.libraries ? *inputs.libraries : kOnline;
            built.digests.insert(key, QString::fromStdString(edi::report_digest(*judged, format, used)));
        }
    }
    return built;
}

bool ReportViewModel::adopt(Built&& built) const {
    options_ = std::move(built.options);
    judged_ = std::move(built.judged);
    cif_digest_ = std::move(built.cif_digest);
    digests_ = std::move(built.digests);
    figure_gaps_ = std::move(built.figure_gaps);
    // With parts of a later report on view the same text is shown again: that report may have been given up.
    if (built.json == json_ && !std::exchange(renewed_, false)) {
        return false;
    }
    renewed_ = false;
    json_ = std::move(built.json);
    holds_whole_ = true;
    shown_sections_ = 0;
    if (std::exchange(shown_whole_, false)) return false;  // this build's own, already on view (showPart)
    show(std::move(built));
    return true;
}

void ReportViewModel::show(Built&& built) const {
    rows_ = std::move(built.rows);
    for (auto it = rows_models_.begin(); it != rows_models_.end(); ++it) it.value()->setRows(rows_.value(it.key()));
    report_ = std::move(built.report);
    model_ = std::move(built.model);
    ++model_revision_;
}

void ReportViewModel::showPart(Built&& built) {
    // A build begun again (the page left and opened) takes nothing away that the page already shows.
    std::size_t sections = 1;
    for (const edi::ReportStructure& structure : built.report.structures) sections += structure.categories.empty() ? std::size_t{0} : std::size_t{1};
    for (const edi::ReportExperiment& experiment : built.report.experiments) sections += experiment.categories.empty() ? std::size_t{0} : std::size_t{1};
    if (sections < shown_sections_) return;
    shown_sections_ = sections;
#if EDI_UI_INSTRUMENTATION
    trace_parts_generation_ = build_generation_;
#endif
    shown_whole_ = built.whole;
    holds_whole_ = built.whole;
    options_ = built.options;
    figure_gaps_ = std::move(built.figure_gaps);
    const std::size_t structures = built.report.structures.size();
    for (std::size_t at = 0; at < structures; ++at)
        if (built.whole || !built.report.structures[at].categories.empty()) made_parts_.insert(partAt(built.report, at));
    for (std::size_t at = 0; at < built.report.experiments.size(); ++at)
        if (built.whole || !built.report.experiments[at].categories.empty()) made_parts_.insert(partAt(built.report, structures + at));
    show(std::move(built));
    publishModel();
    emit partsMadeChanged();
}

void ReportViewModel::showRenewed(Built&& built) {
    // The report on view keeps its list until the whole one comes, so the part has a place in each, found by its id.
    if (!built.renewed) return;
    const std::size_t renewed = *built.renewed;
    const Part part = partAt(built.report, renewed);
    const QPointer<ReportViewModel> self(this);
    const auto has = [&asked = built.asked](const auto& record) {
        return std::ranges::any_of(record.categories, [&asked](const auto& category) { return category.id == asked.category; });
    };
    const std::size_t structures = built.report.structures.size();
    const bool gone = part != built.asked.part;
    const bool left_out = !gone && !built.asked.category.empty() &&
                          !(renewed < structures ? has(built.report.structures[renewed])
                                                 : has(built.report.experiments[renewed - structures]));
    const auto tell_removed = qScopeGuard([&self, gone, left_out, asked = built.asked] {
        if (self && (gone || left_out))
            emit self->partRemoved(QString::fromStdString(asked.part.first), QString::fromStdString(asked.part.second),
                                   left_out ? QString::fromStdString(asked.category) : QString());
    });
    const std::optional<std::size_t> held = placeOf(report_, part);
    if (!held) return;  // new in this report: shown with the whole
    const bool structure = part.first == "structures";
    const std::size_t from = structure ? renewed : renewed - built.report.structures.size();
    const std::size_t place = structure ? *held : *held - report_.structures.size();
    const auto at = static_cast<qsizetype>(place);
    const QString section = QString::fromStdString(part.first);
    QVariant made = built.model.value(section).toList().value(static_cast<qsizetype>(from));
    QVariantList shown = model_.value(section).toList();
    if (at >= shown.size()) return;
    made_parts_.insert(part);
    if (structure) report_.structures[place] = std::move(built.report.structures[from]);
    else report_.experiments[place] = std::move(built.report.experiments[from]);
    const QString own = QStringLiteral("/%1/%2/").arg(section).arg(at);
    if (from != place) {
        // Its long tables' rows are kept by its place.
        const QString theirs = QStringLiteral("/%1/%2/").arg(section).arg(from);
        QHash<QString, QStringList> moved;
        for (auto it = built.rows.cbegin(); it != built.rows.cend(); ++it)
            if (it.key().startsWith(theirs)) moved.insert(own + it.key().sliced(theirs.size()), it.value());
        built.rows = std::move(moved);
        QVariantMap record = made.toMap();
        QVariantList categories = record.value(QStringLiteral("categories")).toList();
        for (QVariant& category : categories) {
            QVariantMap fields = category.toMap();
            QVariantMap table = fields.value(QStringLiteral("table")).toMap();
            const QString key = table.value(QStringLiteral("rows_key")).toString();
            if (!key.startsWith(theirs)) continue;
            table.insert(QStringLiteral("rows_key"), own + key.sliced(theirs.size()));
            fields.insert(QStringLiteral("table"), table);
            category = fields;
        }
        record.insert(QStringLiteral("categories"), categories);
        made = record;
    }
    rows_.removeIf([&own](const auto& table) { return table.key().startsWith(own); });
    for (auto it = built.rows.cbegin(); it != built.rows.cend(); ++it)
        if (it.key().startsWith(own)) rows_.insert(it.key(), it.value());
    for (auto it = rows_models_.begin(); it != rows_models_.end(); ++it)
        if (it.key().startsWith(own)) it.value()->setRows(rows_.value(it.key()));
    shown[at] = made;
    model_.insert(section, shown);
    ++model_revision_;
    renewed_ = true;
    publishModel();
    emit partsMadeChanged();
}

bool ReportViewModel::build() const {
    // Saving builds here, so an outstanding request to build for the preview is no longer needed.
    withdrawBuilds();
    dirty_ = false;
    shown_whole_ = false;
    const std::uint64_t generation = ++build_generation_;
    wanted_->store(generation);
    judged_.reset();
    cif_digest_.reset();
    digests_.clear();
#if EDI_UI_INSTRUMENTATION
    trace_project_revision_ = static_cast<qint64>(project_.revision());
#endif
    const bool changed = adopt(make(prepare()));
    adopted_generation_ = generation;
    return changed;
}

void ReportViewModel::requestBuild() {
    dirty_ = false;
    const std::uint64_t replaced = running_generation_ == build_generation_ ? running_generation_ : queued_generation_;
    const bool replaced_queued = queued_generation_ != 0;
    const std::uint64_t generation = ++build_generation_;
    if (running_generation_ != 0) queued_generation_ = generation;
    if (ui_trace_on()) {
        std::vector<std::pair<const char*, QJsonObject>> events{{"request", report_request(generation)}};
        if (replaced != 0) {
            QJsonObject superseded = report_request(replaced);
            superseded.insert(QStringLiteral("replacement"), static_cast<qint64>(generation));
            events.emplace_back("supersede", superseded);
        }
        ui_trace_group(events);
        if (replaced_queued) EDI_UI_TRACE("cancel", report_request(replaced));
    }
    wanted_->store(generation);
    if (running_generation_ == 0) startBuild(generation);
}

void ReportViewModel::startBuild(std::uint64_t generation) {
    running_generation_ = generation;
    running_withdrawn_ = false;
    const bool renews = holds_whole_;
    shown_whole_ = false;
    made_parts_.clear();
    build_parts_.clear();
    for (const auto* structure : edi::ActiveView(reportInput()).structures()) build_parts_.insert({"structures", std::string(structure->name.value())});
    for (const auto& experiment : reportInput().experiments) build_parts_.insert({"experiments", std::string(experiment->name.value())});
    in_view_ = std::make_shared<InView>();
    const QPointer<ReportViewModel> self(this);
    emit partsMadeChanged();  // the page says which part it shows now, before the report is begun
    if (!self) return;
    Inputs asked = prepare();
    asked.renews = renews;
    if (report_time_.empty()) (void)header();
    asked.generated = report_time_;
    asked.wanted = [wanted = wanted_, generation] { return wanted->load() == generation; };
    const auto* session = project_.scanSession();
    const qint64 index_end = session ? session->index().end : 0;
    EDI_UI_TRACE("view-refresh", {{"view", "V12/report"}, {"generation", static_cast<qint64>(generation)},
                                  {"index_end", index_end}});
    run_in_background([self, generation, index_end, wanted = wanted_,
#if EDI_UI_INSTRUMENTATION
                       revision = static_cast<qint64>(project_.revision()),
#endif
                       inputs = std::move(asked)]() {
        // A build superseded while it waited for a worker is not made.
        std::shared_ptr<Built> built;
        if (wanted->load() == generation) {
            if (ui_trace_on()) {
                QJsonObject started = report_request(generation);
                started.insert(QStringLiteral("scales"), true);
                EDI_UI_TRACE("build", started);
            }
            const Deliver deliver = [&](Built&& part) {
                QMetaObject::invokeMethod(
                    QCoreApplication::instance(),
                    [self, generation, part = std::make_shared<Built>(std::move(part))]() {
                        if (!self || generation != self->build_generation_ || !self->active_) return;
                        if (!part->renewed) self->showPart(std::move(*part));
                        // One scrolled out of view meanwhile gives way to the one in view now.
                        else if (part->asked.part == self->in_view_->get().part) self->showRenewed(std::move(*part));
                    },
                    Qt::QueuedConnection);
                return wanted->load() == generation;
            };
            built = std::make_shared<Built>(make(inputs, deliver));
            EDI_UI_TRACE("built", report_request(generation));
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, generation, index_end, built
#if EDI_UI_INSTRUMENTATION
             , revision
#endif
            ]() {
                if (!self) return;  // the page is gone
                self->running_generation_ = 0;
                self->report_time_.clear();
                if (built) EDI_UI_TRACE("result-arrival", report_request(generation));
                // Only the newest wanted build, on a shown page, becomes the model.
                if (built && generation == self->build_generation_ && (self->active_ || self->shown_whole_)) {
                    const bool changed = self->adopt(std::move(*built));
                    self->adopted_generation_ = generation;
                    self->adopted_index_end_ = index_end;
#if EDI_UI_INSTRUMENTATION
                    self->trace_project_revision_ = revision;
                    // A report shown part by part leaves nothing to change at its end: the page has drawn it all the same.
                    self->trace_work_generation_ = changed || self->trace_parts_generation_ == generation ? generation : 0;
                    ++self->trace_completed_refreshes_;
#endif
                    EDI_UI_TRACE("deliver", report_request(generation));
                    EDI_UI_TRACE("view-publication", self->traceViewState());
                    if (changed) {
                        // cppcheck-suppress nullPointerRedundantCheck ; checked again below, after calls that can delete it
                        self->publishModel();
                        if (!self) return;
                    }
                    emit self->savedReportsChanged();
                    return;
                }
                if (built) {
                    EDI_UI_TRACE("discard", report_request(generation));
                } else if (!self->running_withdrawn_) {
                    EDI_UI_TRACE("cancel", report_request(generation));
                }
                if (const auto queued = std::exchange(self->queued_generation_, std::uint64_t{0}); queued != 0) {
                    self->startBuild(queued);
                }
            },
            Qt::QueuedConnection);
    });
}

void ReportRowsModel::setRows(const QStringList& rows) {
    const qsizetype kept = std::min(rows.size(), rows_.size());
    const auto differs = [&](qsizetype row) { return rows.at(row) != rows_.at(row); };
    qsizetype first = 0, last = kept;
    while (first < kept && !differs(first)) ++first;
    while (last > first && !differs(last - 1)) --last;
    for (qsizetype row = first; row < last; ++row) rows_[row] = rows.at(row);
    if (first < last) emit dataChanged(index(static_cast<int>(first)), index(static_cast<int>(last - 1)));
    if (rows_.size() > rows.size()) {
        beginRemoveRows({}, static_cast<int>(kept), static_cast<int>(rows_.size() - 1));
        rows_ = rows;
        endRemoveRows();
    } else if (rows_.size() < rows.size()) {
        beginInsertRows({}, static_cast<int>(kept), static_cast<int>(rows.size() - 1));
        rows_ = rows;
        endInsertRows();
    }
}

QVariant ReportRowsModel::data(const QModelIndex& index, int role) const {
    if (role != Qt::UserRole + 1 || !index.isValid() || index.row() >= rows_.size()) return {};
    return rows_.at(index.row());
}

QObject* ReportViewModel::rowsModel(const QString& key) {
    ReportRowsModel*& model = rows_models_[key];
    if (model == nullptr) {
        model = new ReportRowsModel(this);
        model->setRows(rows_.value(key));
    }
    return model;
}

QStringList ReportViewModel::sampleRows(const QString& key) const {
    // Each row's cells joined by U+001F, as stored; the table splits the few it measures.
    const QStringList rows = rows_.value(key);
    constexpr qsizetype kSample = 200;
    QStringList sample;
    const qsizetype count = std::min(rows.size(), kSample);
    for (qsizetype k = 0; k < count; ++k) {
        const qsizetype index = rows.size() > kSample ? k * rows.size() / kSample : k;
        sample.append(rows.at(index));
    }
    return sample;
}

const edi::ReportPattern* ReportViewModel::pattern(const QString& experiment) const {
    ensureBuilt();
    const std::string id = experiment.toStdString();
    for (const edi::ReportExperiment& item : report_.experiments) {
        if (item.id == id) {
            return &item.pattern;
        }
    }
    return nullptr;
}

QString ReportViewModel::reliability(const QString& experiment) const {
    const edi::ReportPattern* found = pattern(experiment);
    return found != nullptr ? QString::fromStdString(found->title) : QString();
}

const edi::ReportStructure* ReportViewModel::structure(const QString& id) const {
    ensureBuilt();
    const std::string wanted = id.toStdString();
    for (const edi::ReportStructure& item : report_.structures) {
        if (item.id == wanted) {
            return &item;
        }
    }
    return nullptr;
}

QStringList ReportViewModel::hidden() const {
    QStringList keys;
    const edi::ReportOptions options = edi::effective_report_options(project_.project());
    for (const std::string& key : options.hidden) {
        keys.append(QString::fromStdString(key));
    }
    return keys;
}

void ReportViewModel::setHidden(const QStringList& keys) {
    QStringList next;
    for (const QString& key : keys) {
        if (!next.contains(key)) {
            next.append(key);
        }
    }
    if (next != hidden()) {
        project_.setReportExcluded(next.join(QLatin1Char(' ')));
    }
}

void ReportViewModel::setIncluded(const QString& key, bool included) {
    QStringList keys = hidden();
    keys.removeAll(key);
    if (!included) {
        keys.append(key);
    }
    setHidden(keys);
}

bool ReportViewModel::embedLibraries() const {
    return edi::effective_report_options(project_.project()).embed_libraries;
}

void ReportViewModel::setEmbedLibraries(bool on) {
    if (on != embedLibraries()) {
        project_.setReportHtmlOffline(on);
    }
}

bool ReportViewModel::writes(const char* format) const {
    const edi::Project& project = project_.project();
    const std::string_view name(format);
    if (name == "html") {
        return project.report_html.value_or(true);
    }
    return name == "pdf" ? project.report_pdf.value_or(false) : project.report_cif.value_or(false);
}

void ReportViewModel::setWrites(const char* format, bool on) {
    if (on != writes(format)) {
        project_.setReportFormat(QString::fromLatin1(format), on);
    }
}

const edi::ReportLibraries* ReportViewModel::libraries() const {
    if (libraries_) {
        return &*libraries_;
    }
    // The vendored libraries: the app's own copies on the desktop, the site's in the browser, so the web app's
    // download stays small. Read once.
    edi::ReportLibraries read;
    std::string* texts[] = {&read.plotly, &read.three, &read.orbit_controls};
    const auto& files = edi::report_library_files();
    for (std::size_t i = 0; i < files.size(); ++i) {
        const QString path = QString::fromLatin1(files[i]);
        QByteArray text;
        if (WebFiles::available()) {
            text = WebFiles::siteFile(path);
        } else {
            QFile resource(QStringLiteral(":/edi/") + path);
            if (resource.open(QIODevice::ReadOnly)) {
                text = resource.readAll();
            }
        }
        if (text.isEmpty()) {
            return nullptr;
        }
        *texts[i] = text.toStdString();
    }
    libraries_ = std::move(read);
    return &*libraries_;
}

QString ReportViewModel::reportsDirectory() const {
    return QDir(QString::fromStdString(project_.project().path)).filePath(QStringLiteral("reports"));
}

const edi::Project& ReportViewModel::reportInput() const {
    // A scan's report is its template dataset's (edi ADR-0036 §3).
    const edi::Project* scan_template = project_.scanTemplate();
    return scan_template != nullptr ? *scan_template : project_.project();
}

const edi::ReportModel& ReportViewModel::judged() const {
    ensureBuilt();
    if (!edi::chooses_presentation(options_)) {
        return report_;
    }
    if (!judged_) {
        try {
            judged_ = edi::build_report(reportInput(), edi::report_file_options(options_));
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — as build(): no report
            judged_ = edi::ReportModel{};
        }
    }
    return *judged_;
}

const std::string& ReportViewModel::cifDigest() const {
    ensureBuilt();
    if (!cif_digest_) {
        try {
            cif_digest_ = edi::fnv1a64(edi::cif_report_text(reportInput()));
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — no CIF report: judged out of date
            cif_digest_ = std::string();
        }
    }
    return *cif_digest_;
}

QString ReportViewModel::fileStem() const {
    ensureBuilt();
    return QString::fromStdString(report_.name.empty() ? std::string("report") : report_.name);
}

QList<SavedReport> ReportViewModel::savedReports() const {
    ensureBuilt();
    const edi::Project& project = project_.project();
    QList<SavedReport> rows;
    const QDir reports(reportsDirectory());
    for (const auto& file : project.report_files) {
        const QString name = QString::fromStdString(file->name.value());
        const std::string format = file->format.value();
        QString state = QStringLiteral("current");
        if (!reports.exists(name)) {
            state = QStringLiteral("missing");
        } else {
            // The digest of what the format's writer would write now, made with the last build when it judged this
            // format, else here (a read before any build).
            const QString known = digests_.value(QString::fromStdString(format));
            std::string digest = known.toStdString();
            if (json_.empty() && shown_sections_ > 0) {
                digest = file->digest.value();  // a report shown as it is made is judged once it is whole
            } else if (!digests_.contains(QString::fromStdString(format))) {
                const edi::ReportLibraries* embedded = format == "html" && embedLibraries() ? libraries() : nullptr;
                static const edi::ReportLibraries kOnline;
                digest = format == "cif" ? cifDigest()
                                         : edi::report_digest(judged(), format, embedded != nullptr ? *embedded : kOnline);
            }
            if (digest != file->digest.value()) {
                state = QStringLiteral("out of date");
            }
        }
        // Shown in the user's local time, in the pattern of the project's own dates.
        const QString saved = QString::fromStdString(file->saved.value());
        const QDateTime when = QDateTime::fromString(saved, Qt::ISODate);
        rows.append({name, QString::fromStdString(format),
                     when.isValid() ? QLocale::c().toString(when.toLocalTime(), QStringLiteral("dd MMM yyyy HH:mm:ss"))
                                    : saved,
                     state});
    }
    return rows;
}

void ReportViewModel::prepareSave() {
    if (!current() && build()) {
        publishModel();  // at once: the preview draws this model before its figures are taken
    }
    figures_generation_ = adopted_generation_;
    figures_.clear();
    taking_figures_ = true;
}

bool ReportViewModel::holdRefresh() {
    if (taking_figures_) refresh_held_ = true;
    return taking_figures_;
}

void ReportViewModel::endFigures() {
    taking_figures_ = false;
    if (std::exchange(refresh_held_, false) && !project_.retired_) refresh();
}

void ReportViewModel::setFigure(const QString& name, const QImage& image) {
    if (!image.isNull()) {
        figures_.insert(name, image);
    }
}

void ReportViewModel::refuseMissingFigures(const QStringList& names) {
    const QPointer<ReportViewModel> self(this);
    const auto ended = qScopeGuard([self] { if (self) self->endFigures(); });
    QStringList shown;
    for (const QString& name : names) {
        bool numbered = false;
        const std::size_t index = name.section(QLatin1Char('-'), 1).toUInt(&numbered);
        const auto of = [index, numbered](const std::vector<std::string>& ids) {
            return numbered && index < ids.size() ? QString::fromStdString(ids[index]) : QString();
        };
        if (name.startsWith(QLatin1String("structure-"))) {
            shown.append(tr("structure %1").arg(of(report_.structure_ids)));
        } else if (name.startsWith(QLatin1String("pattern-"))) {
            shown.append(tr("experiment %1").arg(of(report_.experiment_ids)));
        } else {
            const bool known = numbered && report_.evolution && index < report_.evolution->size();
            shown.append(tr("the evolution of %1").arg(known ? QString::fromStdString((*report_.evolution)[index].name) : name));
        }
    }
    emit saveFailed(shown.size() == 1 ? tr("The figure of %1 could not be drawn, so no file was saved. Try again, or untick PDF to save the other files.").arg(shown.front())
                                      : tr("These figures could not be drawn, so no file was saved: %1. Try again, or untick PDF to save the other files.").arg(shown.join(QStringLiteral(", "))));
}

QHash<QString, QImage> ReportViewModel::takeFigures() {
    // The figures belong to this save only, whatever it ends in.
    QHash<QString, QImage> images = std::exchange(figures_, {});
    last_saved_figures_.clear();
    for (auto it = images.cbegin(); it != images.cend(); ++it)
        if (!it.value().isNull()) last_saved_figures_.append(it.key());
    last_saved_figures_.sort();
    return images;
}

bool ReportViewModel::storeReportFile(const edi::Project& project, const QDir& reports, const QString& name,
                                      const QByteArray& bytes) {
    // Through the core's writer, as the command line writes: nothing behind a link in reports/ is written.
    bool stored = !bytes.isEmpty();
    if (stored && project_.fit() != nullptr) project_.fit()->noteTrialFile(reports.filePath(name));
    if (stored) {
        try {
            edi::write_report_file(project.path, name.toStdString(), bytes.toStdString());
        } catch (const std::exception&) {
            stored = false;
        }
    }
    return stored;
}

namespace {

// The row of a report file written now.
edi::ReportFile reportFileRow(const edi::Project& project, const QString& name, const char* format,
                              const std::string& digest) {
    edi::ReportFile row;
    row.name = name.toStdString();
    row.format = std::string(format);
    // Both times as ISO 8601 UTC, machine-readable as the files' other times; the project's from its STAR stamp.
    row.saved = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
    QDateTime modified = QLocale::c().toDateTime(QString::fromStdString(project.metadata.last_modified),
                                                 QStringLiteral("dd MMM yyyy HH:mm:ss"));
    modified.setTimeZone(QTimeZone::UTC);
    row.project_last_modified = modified.isValid() ? modified.toString(Qt::ISODate).toStdString()
                                                   : project.metadata.last_modified;
    row.digest = digest;
    return row;
}

}  // namespace

bool ReportViewModel::writeTickedFormats(const QHash<QString, QImage>& images, const QString& fontFamily,
                                         const FormatWriter& write) {
    bool failed = false;
    try {
        if (writes("html")) {
            const edi::ReportLibraries* embedded = embedLibraries() ? libraries() : nullptr;
            if (embedLibraries() && embedded == nullptr) {
                emit saveFailed(tr("The chart libraries could not be read"));
                failed = true;
            } else {
                static const edi::ReportLibraries kOnline;
                const edi::ReportLibraries& used = embedded != nullptr ? *embedded : kOnline;
                failed = !write("html", QByteArray::fromStdString(edi::report_html(report_, used)),
                                edi::report_digest(judged(), "html", used));
            }
        }
        if (!failed && writes("pdf")) {
            failed = !write("pdf", reportPdf(report_, images, fontFamily), edi::report_digest(judged(), "pdf"));
        }
        if (!failed && writes("cif")) {
            const std::string text = edi::cif_report_text(reportInput());
            failed = !write("cif", QByteArray::fromStdString(edi::cif_report_file(text)), edi::fnv1a64(text));
        }
    } catch (const std::exception& error) {
        emit saveFailed(QString::fromUtf8(error.what()));
        failed = true;
    }
    return !failed;
}

bool ReportViewModel::recordWrittenFiles(const std::vector<edi::ReportFile>& rows, const QDir& reports) {
    if (project_.fit() != nullptr) project_.fit()->noteTrialFile(reports.filePath(QStringLiteral("report.edi")));
    try {
        project_.recordReportFiles(rows, true);
        if (project_.fit() != nullptr)
            for (const edi::ReportFile& row : rows) {
                const QString file = reports.filePath(QString::fromStdString(row.name.value()));
                project_.fit()->noteTrialReport(file, {}, &row);
            }
    } catch (const std::exception& error) {
        emit saveFailed(QString::fromUtf8(error.what()));
        return false;
    }
    return true;
}

namespace {

// One format downloads as its file, several as <project name>-reports.zip holding reports/<name>.<ext>, as the
// project save hands the browser a zip. The files also stay in the in-browser reports/.
void downloadReports(const QList<QPair<QString, QByteArray>>& downloads, const QString& base) {
    if (WebFiles::available() && downloads.size() == 1) {
        WebFiles::download(downloads.front().second, downloads.front().first);
    } else if (WebFiles::available() && downloads.size() > 1) {
        QList<QPair<QString, QByteArray>> entries;
        for (const auto& [name, bytes] : downloads) {
            entries.append({QStringLiteral("reports/") + name, bytes});
        }
        WebFiles::download(WebFiles::packFiles(entries), base + QStringLiteral("-reports.zip"));
    }
}

}  // namespace

void ReportViewModel::saveReport(const QString& fontFamily) {
    const ProjectViewModel::PublicationScope publication(project_);
    const QPointer<ReportViewModel> self(this);
    const auto ended = qScopeGuard([self] { if (self) self->endFigures(); });
    if (const auto refusal = project_.criticalEditRefusal(); !refusal.isEmpty()) { emit saveFailed(refusal); return; }
    if (const auto refusal = project_.questionRefusal(); !refusal.isEmpty()) { emit saveFailed(refusal); return; }
    if (const auto refusal = project_.prepareSave(); !refusal.isEmpty()) { emit saveFailed(refusal); return; }
    try {
        edi::refuse_report_of_mixed_displacements(project_.project());
    } catch (const std::invalid_argument& refusal) {
        emit saveFailed(QString::fromUtf8(refusal.what()).remove(QLatin1String(edi::kMixedDisplacementCode) + QLatin1String(": ")));
        return;
    }
    project_.editing_ = true;
    const auto release = qScopeGuard([this] { project_.editing_ = false; });
    project_.notifyProjectEdited();
    if (project_.retired_) return;
    const QHash<QString, QImage> images = takeFigures();
    // The PDF's figures were taken from the model prepareSave brought up to date; a change since would write them with
    // another build's text and digest, so the save is refused and is made again.
    if (!images.isEmpty() && (!current() || adopted_generation_ != figures_generation_)) {
        emit saveFailed(tr("The report changed while its figures were taken; save it again"));
        return;
    }
    // A save writes what the project is now: it builds here when the model is not the newest.
    if (!current() && build()) {
        QMetaObject::invokeMethod(this, [this] { publishModel(); }, Qt::QueuedConnection);
    }
    const edi::Project& project = project_.project();
    const QString base = fileStem();
    const QDir reports(reportsDirectory());
    // The reports folder is made as project output when the first file is written (ADR-0039).
    if (project.path.empty()) {
        emit saveFailed(tr("The report folder %1 could not be made").arg(reports.path()));
        return;
    }
    QStringList written;
    // In the browser the saved files are also downloaded, together once all are written.
    QList<QPair<QString, QByteArray>> downloads;
    // Each ticked format: its bytes, written into reports/, then its row.
    std::vector<edi::ReportFile> rows;
    const auto write = [&](const char* format, const QByteArray& bytes, const std::string& digest) {
        const QString name = base + QLatin1Char('.') + QLatin1String(format);
        if (!storeReportFile(project, reports, name, bytes)) {
            emit saveFailed(tr("The report could not be written to %1").arg(reports.filePath(name)));
            return false;
        }
        if (project_.fit() != nullptr) project_.fit()->noteTrialReport(reports.filePath(name), bytes);
        downloads.append({name, bytes});
        rows.push_back(reportFileRow(project, name, format, digest));
        written.append(reports.filePath(name));
        return true;
    };
    // Each format is written whole or not at all; a failure stops the formats after it, and the files written before
    // it keep their rows and, in the browser, are downloaded.
    bool failed = !writeTickedFormats(images, fontFamily, write);
    // The rows, in reports/report.edi alone; the project's other files are left as they are.
    if (!rows.empty() && !recordWrittenFiles(rows, reports)) failed = true;
    downloadReports(downloads, base);
    emit savedReportsChanged();
    if (!failed) {
        emit saved(written.join(QStringLiteral(", ")));
    }
}

}  // namespace edi_app
