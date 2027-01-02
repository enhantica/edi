#include <sys/resource.h>

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QCryptographicHash>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSemaphore>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QWheelEvent>
#include <QtQml>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <numbers>
#include <numeric>
#include <optional>
#include <sstream>
#include <string_view>
#include <thread>

#undef slots
#include "crysta/analysis.hpp"
#include "crysta/constraints.hpp"
#include "crysta/model.hpp"
#include "crysta/threading.hpp"
#include "edi/categories.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/project_archive.hpp"
#include "edi/scan.hpp"
#include "edi/threading.hpp"
#include "engine_setup.hpp"
#include "evolution_view_model.hpp"
#include "measured_layer.hpp"
#include "neutral_formats.hpp"
#include "online_sources.hpp"
#include "parameter_item.hpp"
#include "project_view_model.hpp"
#include "range_animation.hpp"
#include "scan_session.hpp"
#include "session.hpp"
Q_IMPORT_QML_PLUGIN(edi_appPlugin)

void scan_contract_arm_io(const std::string&, int);
int scan_contract_disarm_io();

namespace edi_app {
QJsonObject scan_contract_browser_save(Session&);
}

namespace {
using Clock = std::chrono::steady_clock;
QJsonArray layer_points;
int layer_draws = 0;
std::ofstream work_stream, trace_stream;
// Parallel fits report from several threads; each line is written whole.
std::mutex work_lines;
std::string stage;
edi_app::ProjectViewModel* active = nullptr;
std::atomic<int> completed{0};
std::atomic<int> file_results{0};
std::atomic<int> file_fitted{0};
int stop_after = 0;
bool exercise_follow = false;
QJsonArray events;
QJsonObject expected_measurements;
std::vector<double> early_times, late_times;
Clock::time_point previous;

QJsonArray rgb(const QColor& color) {
    return {static_cast<double>(color.redF()), static_cast<double>(color.greenF()),
            static_cast<double>(color.blueF())};
}

long peak_1000 = 0, peak_end = 0;
std::size_t work_index = 0;
std::atomic<bool> worker_off_owner{true};
std::string held_read_path;
QSemaphore read_entered, read_release;
std::function<void(int)> completion_action;
std::function<void()> stage_copy_action;
std::function<void()> transfer_action;
QJsonArray native_fit_inputs;
std::function<void(edi_app::ProjectViewModel&, const edi::ParametricIterate&)> iterate_sink;
std::atomic<bool> observe_live_frame{false};
std::atomic<bool> held_live_frame{false};
QSemaphore live_frame_rendered;

long peak_memory() {
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
#ifdef __APPLE__
    return usage.ru_maxrss;
#else
    return usage.ru_maxrss * 1024L;
#endif
}

bool until(const std::function<bool()>& ready, int milliseconds = 120000) {
    if (ready()) return true;
    QEventLoop loop;
    QTimer check, deadline;
    check.setInterval(0);
    deadline.setSingleShot(true);
    QObject::connect(&check, &QTimer::timeout, &loop, [&] {
        if (ready()) loop.quit();
    });
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    check.start();
    deadline.start(milliseconds);
    loop.exec();
    return ready();
}

QJsonArray table(edi_app::RowTableModel* model) {
    QJsonArray rows;
    for (int index = 0; index < model->count(); ++index) {
        QJsonObject row;
        for (auto role : model->roleNames()) {
            row[QString::fromUtf8(role)] =
                QJsonValue::fromVariant(model->get(index, QString::fromUtf8(role)));
        }
        rows.append(row);
    }
    return rows;
}

QJsonObject state(edi_app::ProjectViewModel& view) {
    auto* fit = view.fit();
    return {{"running", fit->running()},
            {"scanning", fit->scanning()},
            {"following", fit->following()},
            {"continuable", fit->continuable()},
            {"available", fit->available()},
            {"canUndo", view.canUndo()},
            {"selected", view.currentExperimentIndex()},
            {"outcome", fit->outcome()},
            {"unavailableReason", fit->unavailableReason()},
            {"lastError", view.lastError()},
            {"scanFiles", fit->scanFiles()},
            {"ok", fit->scanOk()},
            {"failed", fit->scanFailed()}};
}

QJsonObject parameters(edi_app::ProjectViewModel& view) {
    QJsonObject values;
    auto* model = view.parameters();
    for (int row = 0; row < model->count(); ++row) {
        auto* parameter = model->get(row, "parameter").value<edi_app::ParameterItem*>();
        if (!parameter) continue;
        for (const edi::NamedParameter& entry : edi::named_parameters(view.project()))
            if (entry.parameter == parameter->parameter())
                values[QString::fromStdString(entry.unique_name)] =
                    QJsonArray{parameter->value(), parameter->hasUncertainty()
                                                       ? QJsonValue(parameter->uncertainty())
                                                       : QJsonValue()};
    }
    return values;
}

QJsonArray pattern(edi_app::ProjectViewModel& view) {
    QJsonArray points;
    auto* model = view.currentExperiment()->pattern();
    for (int row = 0; row < model->rowCount(); ++row) {
        const QModelIndex index = model->index(row);
        points.append(
            QJsonArray{model->data(index, edi_app::PatternModel::XRole).toDouble(),
                       model->data(index, edi_app::PatternModel::IntensityMeasRole).toDouble(),
                       model->data(index, edi_app::PatternModel::IntensityMeasSuRole).toDouble(),
                       model->data(index, edi_app::PatternModel::IntensityCalcRole).toDouble()});
    }
    return points;
}

QString measured_pattern_hash(edi_app::ProjectViewModel& view) {
    const QJsonArray rows = pattern(view);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (int column = 0; column < 3; ++column) {
        std::vector<double> values;
        for (const QJsonValue& row : rows) values.push_back(row.toArray()[column].toDouble());
        hash.addData(QByteArray(reinterpret_cast<const char*>(values.data()),
                                static_cast<qsizetype>(values.size() * sizeof(double))));
    }
    return QString::fromLatin1(hash.result().toHex());
}

QByteArray contents(const std::string& project, const char* relative) {
    QFile file(QString::fromStdString(project + "/" + relative));
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}

QJsonObject run(edi_app::ProjectViewModel& view, const std::string& label, int limit,
                bool follow = false) {
    stage = label;
    completed = 0;
    file_results = 0;
    file_fitted = 0;
    worker_off_owner = true;
    stop_after = limit;
    exercise_follow = follow;
    previous = Clock::now();
    active = &view;
    QJsonObject before = state(view);
    bool entered = false;
    QString refusal;
    auto refusal_connection = QObject::connect(view.fit(), &edi_app::FitViewModel::refused,
                                               [&](const QString& reason) { refusal = reason; });
    auto connection = QObject::connect(view.fit(), &edi_app::FitViewModel::runningChanged,
                                       [&] { entered = entered || view.fit()->running(); });
    view.fit()->start();
    // A scan starts once the last edit has been calculated (ADR-0149).
    until([&] { return entered || !refusal.isEmpty(); }, 20000);
    const bool ended = until([&] { return !view.fit()->running(); }, 7200000);
    QObject::disconnect(connection);
    const bool projected = !entered || until([&] {
        return !view.calculating() && !view.currentExperiment()->pattern()->stale();
    });
    QObject::disconnect(refusal_connection);
    QJsonObject after = state(view);
    active = nullptr;
    return {{"before", before},
            {"after", after},
            {"entered", entered},
            {"ended", ended},
            {"projected", projected},
            {"refusal", refusal},
            {"afterPattern", pattern(view)},
            {"completed", completed.load()},
            {"fileResults", file_results.load()},
            {"fileFitted", file_fitted.load()},
            {"workerOffOwner", worker_off_owner.load()}};
}

std::unique_ptr<edi_app::ProjectViewModel> load(const std::string& path) {
    auto view = std::make_unique<edi_app::ProjectViewModel>(edi::load_project(path), nullptr);
    QCoreApplication::processEvents();
    until([&] { return !view->calculating() && !view->currentExperiment()->pattern()->stale(); });
    return view;
}

// Persistence witnesses use the same Session that owns their edited model.
edi_app::ProjectViewModel* loadOwned(edi_app::Session& session, const std::string& path) {
    if (!session.openProject(QUrl::fromLocalFile(QString::fromStdString(path))))
        throw std::runtime_error(session.lastError().toStdString());
    auto* view = session.project();
    if (!until([&] {
            return !view->calculating() && !view->currentExperiment()->pattern()->stale();
        }))
        throw std::runtime_error("The Session-owned input settles before its scientific stimulus");
    return view;
}
QString saveOwned(edi_app::Session& session, const std::string& path, bool ordinary = false) {
    const bool saved = ordinary ? session.save()
                                : session.saveAs(QUrl::fromLocalFile(QString::fromStdString(path)));
    if (!saved && session.lastError().isEmpty())
        throw std::runtime_error(
            "An undecided or refused Session save cannot count as a written snapshot");
    return saved ? QString() : session.lastError();
}

QJsonObject inventory(const std::string& path) {
    auto view = load(path);
    const int initial = view->currentExperimentIndex();
    QJsonArray selected;
    for (int row = 0; row < view->experiments()->count(); ++row) {
        view->setCurrentExperimentIndex(row);
        QCoreApplication::processEvents();
        until([&] {
            return !view->calculating() && !view->currentExperiment()->pattern()->stale();
        });
        QCoreApplication::processEvents();
        selected.append(QJsonObject{{"index", view->currentExperimentIndex()},
                                    {"parameters", parameters(*view)},
                                    {"pattern", pattern(*view)},
                                    {"fitOutcome", view->currentExperiment()->fitOutcome()}});
    }
    return {{"rows", table(view->experiments())},
            {"columns", QJsonArray::fromStringList(view->scanColumns())},
            {"initial", initial},
            {"selected", selected}};
}

QJsonObject evolution(const std::string& path) {
    auto view = load(path);
    edi_app::MeasuredLayer layer;
    auto* model = view->evolution();
    // The points are read on a worker: each change of the choice has its own drawing.
    const auto drawn = [&](const std::function<void()>& choose) {
        const int before = layer_draws;
        choose();
        if (!until([&] { return layer_draws != before; }, 20000))
            throw std::runtime_error("the Evolution points were not drawn after a new choice");
    };
    drawn([&] { model->setLayer(&layer); });
    QJsonArray columns;
    for (int parameter = 0; parameter < model->parameters()->count(); ++parameter) {
        if (model->currentParameter() != parameter)
            drawn([&] { model->setCurrentParameter(parameter); });
        QJsonArray axes;
        for (int mode = 0; mode < 2; ++mode) {
            if (model->xMode() != mode) drawn([&] { model->setXMode(mode); });
            axes.append(QJsonObject{{"mode", mode},
                                    {"title", model->xTitle()},
                                    {"points", layer_points},
                                    {"count", model->count()}});
        }
        columns.append(QJsonObject{{"name", model->yTitle()}, {"axes", axes}});
    }
    return {{"columns", columns}};
}

QJsonObject result_files(const std::string& path) {
    QJsonObject files;
    for (const char* name :
         {"results.csv", "results-provenance.csv", "scan-run.json", "scan-notes.csv"}) {
        const QString relative = QStringLiteral("analysis/") + name;
        files[name] =
            QFileInfo::exists(QString::fromStdString(path) + "/" + relative)
                ? QJsonValue(QString::fromUtf8(contents(path, relative.toUtf8().constData())))
                : QJsonValue(QJsonValue::Null);
    }
    return files;
}

QJsonObject flow(const std::string& path) {
    auto view = load(path);
    // The app asks before it removes or replaces results (ADR-0149): answered with yes, as its dialog does.
    QJsonArray asked;
    QObject::connect(view.get(), &edi_app::ProjectViewModel::oneWayAsked, view.get(),
                     [&, model = view.get()](int question, const QString& name) {
                         asked.append(name);
                         model->answerOneWay(question, true);
                     });
    const QJsonObject original = result_files(path);
    const QJsonObject fitted = state(*view);
    // Nothing brings cleared or replaced scan results back (ADR-0149).
    view->fit()->reset();
    const QJsonObject reset_files = result_files(path), reset_state = state(*view);
    view->undo();
    const bool reset_kept = result_files(path) == reset_files;
    auto first = run(*view, "stop", 40, true);
    const QByteArray partial = contents(path, "analysis/results.csv");
    view->undo();
    const bool partial_kept = contents(path, "analysis/results.csv") == partial;
    auto continued = run(*view, "continue", 0);
    const bool retained = contents(path, "analysis/results.csv").startsWith(partial);
    const QByteArray before_edit = contents(path, "analysis/results.csv");
    const QJsonArray old_fit_rows = table(view->fit()->results());
    edi_app::MeasuredLayer old_layer;
    layer_points = {};
    view->evolution()->setLayer(&old_layer);
    until([&] { return !layer_points.isEmpty(); }, 20000);
    const QJsonArray old_points = layer_points;
    // A typed value is only the shown dataset's next start; a Free box changes the template (ADR-0116).
    for (int row = 0; row < view->parameters()->count(); ++row) {
        auto* item = view->parameters()->get(row, "parameter").value<edi_app::ParameterItem*>();
        if (item == nullptr || !item->isFree()) continue;
        item->setFree(false);
        break;
    }
    until([&] { return !view->calculating() && !view->currentExperiment()->pattern()->stale(); });
    QJsonObject edited = state(*view);
    bool stale_fit = view->fit()->property("outOfDate").toBool();
    QQmlEngine engine;
    edi_app::use_fresh_settings();
    edi_app::configure_engine(engine);
    engine.rootContext()->setContextProperty("probeProject", view.get());
    QQmlComponent chart(&engine);
    chart.setData(
        "import QtQuick\nimport edi.app\nEvolutionChart { width: 1000; height: 400; project: "
        "probeProject }",
        QUrl("qrc:/scan-stale.qml"));
    until([&] { return chart.status() != QQmlComponent::Loading; });
    std::unique_ptr<QObject> chart_object(chart.create());
    auto* marker =
        chart_object ? chart_object->findChild<QObject*>("evolution.outOfDate") : nullptr;
    const bool stale_evolution =
        marker && until([&] { return marker->property("visible").toBool(); }, 20000);
    const bool edit_kept = contents(path, "analysis/results.csv") == before_edit;
    const bool results_visible =
        !old_fit_rows.isEmpty() && old_fit_rows == table(view->fit()->results()) &&
        !old_points.isEmpty() && until([&] { return old_points == layer_points; }, 20000);
    const QJsonObject old_files = result_files(path);
    auto refit = run(*view, "refit", 0);
    const QJsonObject refit_files = result_files(path);
    const bool refit_replaced = refit_files != old_files;
    view->undo();  // the Free box, the newest step that is left
    until([&] { return !view->calculating() && !view->currentExperiment()->pattern()->stale(); });
    const bool refit_undo_kept = result_files(path) == refit_files;
    const bool refit_undo_stale = view->fit()->outOfDate();
    view->fit()->reset();
    const QJsonObject edit_reset_files = result_files(path), edit_reset_state = state(*view);
    auto restarted = run(*view, "restart", 0);
    return {{"originalFiles", original},
            {"fitted", fitted},
            {"resetFiles", reset_files},
            {"resetState", reset_state},
            {"resetKept", reset_kept},
            {"stop", first},
            {"partial", QString::fromUtf8(partial)},
            {"partialKept", partial_kept},
            {"continue", continued},
            {"prefixKept", retained},
            {"edited", edited},
            {"editKept", edit_kept},
            {"staleFit", stale_fit},
            {"staleEvolution", stale_evolution},
            {"oldResultsVisible", results_visible},
            {"refit", refit},
            {"refitReplaced", refit_replaced},
            {"refitUndoKept", refit_undo_kept},
            {"refitUndoStale", refit_undo_stale},
            {"editResetFiles", edit_reset_files},
            {"editResetState", edit_reset_state},
            {"restart", restarted},
            {"asked", asked},
            {"events", events}};
}

QJsonObject single(const std::string& path, int index) {
    edi_app::Session session(nullptr);
    auto* view = loadOwned(session, path);
    view->setCurrentExperimentIndex(index);
    if (!until([&] {
            return view->currentExperimentIndex() == index && view->readyForEdit() &&
                   !view->calculating() && !view->currentExperiment()->pattern()->stale();
        }))
        throw std::runtime_error("The chosen dataset must finish loading before selecting Single");
    QJsonObject seed = parameters(*view);
    view->analysis()->setFittingMode("single");
    if (view->analysis()->fittingMode() != "single")
        throw std::runtime_error("The project must accept Single for the chosen dataset");
    view->fit()->setFollowing(true);
    const bool following_before = view->fit()->following();
    auto result = run(*view, "single", 0);
    view->fit()->setFollowing(true);
    const bool following_after = view->fit()->following();
    const auto save = saveOwned(session, path + "-saved");
    return {{"seed", seed},
            {"run", result},
            {"followingBefore", following_before},
            {"followingAfter", following_after},
            {"saveError", save},
            {"analysis", QString::fromStdString(view->savedFile("analysis/analysis.edi"))},
            {"rows", table(view->experiments())},
            {"result", parameters(*view)}};
}

QJsonObject tree_hashes(const QString& root) {
    QJsonObject result;
    QDirIterator files(root, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        QFile file(files.next());
        if (!file.open(QIODevice::ReadOnly))
            throw std::runtime_error("source receipt must read every project file");
        result[file.fileName().mid(root.size() + 1)] = QString::fromLatin1(
            QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex());
    }
    return result;
}

// An example is downloaded from a data collection. This one holds the checkout's own project and needs no network.
void publish_example(const QString& folder, const QString& source, const QString& id) {
    const QString path = "projects/" + id + ".zip";
    if (!QDir().mkpath(folder + "/projects"))
        throw std::runtime_error("the example's collection folder cannot be made");
    edi::write_project_archive(source.toStdString(), (folder + "/" + path).toStdString());
    QFile archive(folder + "/" + path), index(folder + "/index.json");
    if (!archive.open(QIODevice::ReadOnly) || !index.open(QIODevice::WriteOnly))
        throw std::runtime_error("the example's collection cannot be written");
    const QByteArray bytes = archive.readAll();
    const QByteArray digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    const QJsonObject file{{"path", path},
                           {"format", "zip"},
                           {"sha256", QString::fromLatin1(digest)},
                           {"bytes", bytes.size()}};
    const QJsonObject entry{
        {"id", id}, {"kind", "project"}, {"name", id}, {"files", QJsonArray{file}}};
    const QJsonObject listing{{"schema", "edi-data-index/1"}, {"entries", QJsonArray{entry}}};
    index.write(QJsonDocument(listing).toJson());
}

// Opening an example is only requested: its download answers later.
bool open_example(edi_app::Session& session, const QString& folder, const QString& id) {
    auto* sources = session.onlineSources();
    sources->add();
    const QString source = sources->sources().last().id;
    sources->setKinds(source, {"project"});
    sources->setUrl(source, QUrl::fromLocalFile(folder).toString());
    std::optional<bool> answer;
    const auto connection =
        QObject::connect(&session, &edi_app::Session::exampleOpenFinished,
                         [&](const QString&, bool opened) { answer = opened; });
    const bool requested = session.openExample(id);
    if (requested) until([&] { return answer.has_value(); });
    QObject::disconnect(connection);
    return requested && answer.value_or(false);
}

QJsonObject bundle(const std::string& project, const std::string& destination,
                   const std::string& example = {}) {
    const QString source = QString::fromStdString(project);
    const QString id = QString::fromStdString(example);
    const QString collection = QString::fromStdString(destination + "-collection");
    if (!example.empty()) publish_example(collection, source, id);
    const auto open = [&](edi_app::Session& session) {
        const bool opened = example.empty() ? session.openProject(QUrl::fromLocalFile(source))
                                            : open_example(session, collection, id);
        if (opened)
            until([&] {
                auto* view = session.project();
                return !view->calculating() && !view->currentExperiment()->pattern()->stale();
            });
        return opened;
    };
    const QJsonObject original = tree_hashes(source);
    edi_app::Session session(nullptr);
    const bool opened = open(session);
    if (!opened) return {{"opened", false}, {"error", session.lastError()}};
    auto* view = session.project();
    const std::string temporary = view->project().path;
    auto result = run(*view, "bundle", 0);
    const QByteArray bytes = contents(temporary, "analysis/results.csv");
    const bool needs_save = session.needsSaveAs();
    const bool saved = session.saveAs(QUrl::fromLocalFile(QString::fromStdString(destination)));
    edi_app::Session fresh(nullptr);
    const bool fresh_opened = open(fresh);
    const QByteArray fresh_csv =
        fresh_opened ? contents(fresh.project()->project().path, "analysis/results.csv")
                     : QByteArray("missing");
    return {{"opened", opened},
            {"path", QString::fromStdString(temporary)},
            {"needsSaveAs", needs_save},
            {"afterNeedsSaveAs", session.needsSaveAs()},
            {"run", result},
            {"saved", saved},
            {"beforeSave", QString::fromUtf8(bytes)},
            {"sourceBefore", original},
            {"sourceAfter", tree_hashes(source)},
            {"savedTree", tree_hashes(QString::fromStdString(destination))},
            {"freshOpened", fresh_opened},
            {"freshCSV", QString::fromUtf8(fresh_csv)},
            {"afterSave", QString::fromUtf8(contents(destination, "analysis/results.csv"))}};
}

QJsonObject qml_views(const std::string& path, bool clicks) {
    auto view = load(path);
    QQmlEngine engine;
    edi_app::use_fresh_settings();
    edi_app::configure_engine(engine);
    engine.rootContext()->setContextProperty("probeProject", view.get());
    QQmlComponent component(&engine);
    component.setData(R"QML(import QtQuick
import QtQuick.Window
import edi.app
Window {
 width: 1000; height: 760; visible: true
 DatasetsGroup { x: 0; y: 0; width: 600; project: probeProject; collapsed: false; pageShown: true }
 BlockSelector { objectName: "probe.selector"; x: 610; y: 0; width: 350; project: probeProject
  blocks: probeProject.datasets; blocksTextRole: "name"; blockKind: "dataset"
  blockIndex: probeProject.currentDatasetIndex; outcomeRole: "fitOutcome"
  onBlockActivated: index => probeProject.currentExperimentIndex = index
 }
 EvolutionChart { x: 0; y: 350; width: 1000; height: 400; project: probeProject }
})QML",
                      QUrl("qrc:/scan-contract.qml"));
    until([&] { return component.status() != QQmlComponent::Loading; });
    std::unique_ptr<QObject> root(component.create());
    if (!root) return {{"error", component.errorString()}};
    auto* window = qobject_cast<QQuickWindow*>(root.get());
    auto actual_objects = [&] {
        QSet<QObject*> objects;
        for (auto* object : root->findChildren<QObject*>()) objects.insert(object);
        QList<QQuickItem*> pending;
        if (window) pending.append(window->contentItem());
        while (!pending.isEmpty()) {
            auto* item = pending.takeLast();
            objects.insert(item);
            pending.append(item->childItems());
        }
        return objects;
    };
    auto actual_named = [&](const QString& name) -> QObject* {
        for (auto* object : actual_objects())
            if (object->objectName() == name) return object;
        return nullptr;
    };
    auto* list = actual_named("datasets.list");
    auto* selector = actual_named("probe.selector");
    auto* pointer = qobject_cast<QQuickItem*>(actual_named("evolution.pointer"));
    if (!window || !list || !selector)
        return {{"error", "actual list/selector must be instantiated"}};
    auto count_rows = [&] {
        int count = 0;
        for (QObject* object : actual_objects())
            if (object->objectName().startsWith("datasets.row.")) ++count;
        return count;
    };
    QMetaObject::invokeMethod(list, "forceLayout");
    std::cerr << "QML wait for first visible table row; count=" << list->property("count").toInt()
              << " width=" << list->property("width").toDouble()
              << " height=" << list->property("height").toDouble() << std::endl;
    until([&] { return count_rows() > 0; });
    std::cerr << "QML first row count " << count_rows() << std::endl;
    const int first = count_rows();
    QJsonArray start_marks;
    const int initial = view->currentExperimentIndex();
    auto position = [&](int index) {
        QJSValue object = engine.newQObject(list);
        auto method = object.property("positionViewAtIndex");
        const QJSValue result = method.callWithInstance(object, {QJSValue(index), QJSValue(1)});
        if (result.isError()) throw std::runtime_error(result.toString().toStdString());
        QMetaObject::invokeMethod(list, "forceLayout");
    };
    position(initial);
    std::cerr << "QML positioned table at " << initial << std::endl;
    until([&] { return actual_named("datasets.row." + QString::number(initial)); });
    for (QObject* object : actual_objects())
        if (object->objectName().startsWith("datasets.start.") &&
            object->property("visible").toBool() && object->property("checked").toBool())
            start_marks.append(
                QJsonObject{{"site", "table"}, {"row", object->objectName().section('.', -1)}});
    const double height = list->property("height").toDouble();
    double row_height = 0;
    for (QObject* object : actual_objects())
        if (object->objectName().startsWith("datasets.row.")) {
            row_height = object->property("height").toDouble();
            break;
        }
    if (!(row_height > 0)) return {{"error", "visible table row must have positive height"}};
    const double cache = list->property("cacheBuffer").toDouble();
    const int bound = static_cast<int>(std::ceil((height + 2 * cache) / row_height)) + 2;
    position(view->experiments()->count() - 1);
    std::cerr << "QML positioned table at final dataset" << std::endl;
    until([&] {
        return actual_named("datasets.row." +
                            QString::number(view->experiments()->count() - 1));
    });
    const bool last =
        actual_named("datasets.row." + QString::number(view->experiments()->count() - 1));
    std::cerr << "QML final table row reached " << last << std::endl;
    auto* popup = selector->property("popup").value<QObject*>();
    if (popup) QMetaObject::invokeMethod(popup, "open");
    const bool popup_opened = until([&] { return popup && popup->property("opened").toBool(); });
    if (popup_opened) {
        const QString shown = "datasets.popup.start." + QString::number(initial);
        until([&] { return actual_named(shown) != nullptr; }, 5000);
        for (QObject* object : actual_objects())
            if (object->objectName().startsWith("datasets.popup.start.") &&
                !object->property("text").toString().isEmpty())
                start_marks.append(
                    QJsonObject{{"site", "selector"},
                                {"row", object->objectName().section('.', -1)},
                                {"text", object->property("text").toString()},
                                {"color", rgb(object->property("color").value<QColor>())}});
    }
    auto* content = popup ? popup->property("contentItem").value<QQuickItem*>() : nullptr;
    QObject* popup_list = content;
    if (popup_list && !popup_list->property("count").isValid()) {
        for (QObject* child : popup_list->findChildren<QObject*>())
            if (child->property("count").isValid() && child->property("contentY").isValid()) {
                popup_list = child;
                break;
            }
    }
    int delegates = -1;
    int popup_bound = -1;
    if (popup_list) {
        auto* items = popup_list->property("contentItem").value<QQuickItem*>();
        if (items) delegates = static_cast<int>(items->childItems().size());
        const double item_height = popup_list->property("height").toDouble();
        const double buffer = popup_list->property("cacheBuffer").toDouble();
        double entry_height = 0;
        if (items)
            for (auto* child : items->childItems())
                if (child->property("index").isValid() && child->height() > 0) {
                    entry_height = child->height();
                    break;
                }
        if (entry_height > 0)
            popup_bound =
                static_cast<int>(std::ceil((item_height + 2 * buffer) / entry_height)) + 4;
    }
    if (popup) QMetaObject::invokeMethod(popup, "close");
    std::cerr << "QML popup delegates " << delegates << std::endl;
    QJsonArray clicked;
    if (clicks && pointer) {
        const int wanted = std::min(17, view->experiments()->count() - 1);
        auto* model = view->evolution();
        until([&] { return layer_draws > 0 && !layer_points.isEmpty(); }, 20000);
        const int drawn = layer_draws;
        model->setXMode(1);
        until([&] { return layer_draws != drawn; }, 20000);
        std::cerr << "QML pointer geometry " << pointer->width() << " " << pointer->height()
                  << std::endl;
        until([&] {
            return pointer->width() > 0 && pointer->height() > 0 && !layer_points.isEmpty();
        });
        for (const QJsonValue& value : layer_points) {
            const QJsonArray point = value.toArray();
            if (point[0].toDouble() != wanted + 1) continue;
            const QPointF local((point[0].toDouble() - model->xMin()) /
                                    (model->xMax() - model->xMin()) * pointer->width(),
                                (model->yMax() - (point[2].toDouble() + point[3].toDouble()) / 2) /
                                    (model->yMax() - model->yMin()) * pointer->height());
            const QPointF pressed = pointer->mapToScene(local);
            QMouseEvent down(QEvent::MouseButtonPress, pressed, pressed, Qt::LeftButton,
                             Qt::LeftButton, Qt::NoModifier);
            QMouseEvent up(QEvent::MouseButtonRelease, pressed, pressed, Qt::LeftButton,
                           Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &down);
            QCoreApplication::sendEvent(window, &up);
            QCoreApplication::processEvents();
            clicked.append(QJsonObject{{"wanted", wanted},
                                       {"selected", view->currentExperimentIndex()},
                                       {"selector", selector->property("currentIndex").toInt()},
                                       {"parameters", parameters(*view)}});
            break;
        }
    }
    return {{"count", view->experiments()->count()},
            {"firstDelegates", first},
            {"lastReached", last},
            {"lastDelegates", count_rows()},
            {"tableBound", bound},
            {"popupOpened", popup_opened},
            {"popupDelegates", delegates},
            {"popupBound", popup_bound},
            {"clicked", clicked},
            {"startMarks", start_marks},
            {"modelObjects", view->findChildren<QObject*>().size()}};
}

QJsonObject prepare_scale(const std::string& path) {
    auto project = edi::load_project(path);
    edi::Parameter* selected = nullptr;
    for (auto& entry : edi::parameter_entries(project)) {
        entry.parameter->free = false;
        if (!selected && entry.category.find("background") != std::string::npos &&
            entry.name == "intensity")
            selected = entry.parameter;
    }
    if (!selected) return {{"error", "synthetic scale needs one background parameter"}};
    selected->free = true;
    edi::save_project(project, path);
    return {{"prepared", true}};
}
#include "accident_observations.hpp"
#include "row_generation_observations.hpp"
#include "fit_publication_observations.hpp"
}  // namespace

namespace edi_app {
QJsonObject scan_contract_browser_save(Session& session) {
    // Acknowledge the browser write at the transport boundary. The actual
    // Session owns the Save plan, stage, seal and browser adoption.
    const auto operation = session.beginSave(true, true, {}, [] { return false; });
    Session::Staged staged;
    if (!operation ||
        !session.stageCopy(*operation, "web", QStringLiteral("project"), staged) ||
        !session.readyToWrite(*operation, staged)) {
        return {{"staged", false}, {"error", session.lastError()}};
    }
    QString error;
    const auto listener = QObject::connect(&session, &Session::webSaveFailed,
                                            [&](const QString& why) { error = why; });
    const auto took = session.takeWebSave(staged, session.project()->revision());
    QObject::disconnect(listener);
    if (took == Session::WebTake::Refused) QDir(staged.root).removeRecursively();
    return {{"staged", true}, {"taken", took == Session::WebTake::Taken}, {"error", error}};
}
}

void scan_contract_before_scan_transfer() {
    if (transfer_action) transfer_action();
}

void scan_contract_stage_copy() {
    if (stage_copy_action) stage_copy_action();
}

void scan_contract_before_dataset_read(const std::string& path) {
    if (!held_read_path.empty() && std::filesystem::path(path).lexically_normal() ==
                                       std::filesystem::path(held_read_path).lexically_normal()) {
        read_entered.release();
        read_release.acquire();
    }
}

void scan_contract_layer_receipt(const QList<QPointF>& points, const QList<double>& low,
                                 const QList<double>& high) {
    ++layer_draws;
    layer_points = {};
    for (qsizetype index = 0; index < points.size(); ++index)
        layer_points.append(
            QJsonArray{points[index].x(), points[index].y(), low.value(index), high.value(index)});
}

void scan_contract_work(const std::string&, const crysta::Project& project) {
    if (active && QThread::currentThread() == qApp->thread()) worker_off_owner = false;
    if (!work_stream.is_open()) return;
    // The public entry dispatches a scan before its first dataset is populated.
    if (!project.experiment().data.get()) return;
    const auto& data = *project.experiment().data.get();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto* values : {&data.grid, &data.intensity, &data.sigma})
        hash.addData(QByteArray(reinterpret_cast<const char*>(values->data()),
                                static_cast<qsizetype>(values->size() * sizeof(double))));
    const std::lock_guard lock(work_lines);
    if (stage == "pending-fit" || stage == "settled-fit")
        native_fit_inputs.append(QString::fromLatin1(hash.result().toHex()));
    work_stream << "entry\t" << stage << '\t' << ++work_index << '\t'
                << hash.result().toHex().constData() << std::endl;
}

void scan_contract_fit_data(const std::vector<double>& grid, const std::vector<double>& observed,
                            const std::vector<double>& sigma) {
    if (stage != "pending-fit" && stage != "settled-fit") return;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto* values : {&grid, &observed, &sigma})
        hash.addData(QByteArray(reinterpret_cast<const char*>(values->data()),
                                static_cast<qsizetype>(values->size() * sizeof(double))));
    native_fit_inputs.append(QString::fromLatin1(hash.result().toHex()));
}

void scan_contract_work_receipt(const std::string& file) {
    const std::lock_guard lock(work_lines);
    if (trace_stream.is_open()) trace_stream << "work\t" << stage << "\t" << file << std::endl;
    if (work_stream.is_open())
        work_stream << "receipt\t" << stage << '\t' << work_index << '\t' << file << std::endl;
}

void scan_contract_file_fitted_observed(const std::string&) { ++file_fitted; }

void scan_contract_file_result_observed(const std::string&) { ++file_results; }

void scan_contract_file_completed(const std::string& file) {
    const int count = ++completed;
    if (const char* progress = std::getenv("SCAN_CONTRACT_PROGRESS_LOG"))
        if ((count < 1000 && count % 40 == 0) || count % 1000 == 0) {
            std::ofstream log(progress, std::ios::app);
            log << "native " << stage << " committed " << count << " datasets" << std::endl;
        }
    const auto now = Clock::now();
    const double seconds = std::chrono::duration<double>(now - previous).count();
    previous = now;
    if (count >= 1001 && count <= 2000) early_times.push_back(seconds);
    if (count >= 99001 && count <= 100000) late_times.push_back(seconds);
    if (count == 100000) peak_end = peak_memory();
    // The benchmark observes the normal worker/GUI queue. Functional Stop/Follow
    // actors synchronize below; the scale witness never drains or throttles it.
    if (stage == "scale") {
        if (count == 1000) peak_1000 = peak_memory();
        return;
    }
    if (!active) return;
    QMetaObject::invokeMethod(
        qApp,
        [file, count] {
            if (!active) return;
            // ADR-0029 delays followed patterns until the worker can publish a frame.
            // Holding that worker while waiting for the same frame would obstruct it.
            const bool projection_ready = until(
                [&] {
                    if (active->fit()->scanFitted() < count) return false;
                    if (!exercise_follow || active->fit()->following()) return true;
                    const QString selected = active->experiments()
                                                 ->get(active->currentExperimentIndex(), "file")
                                                 .toString();
                    const QString expected = expected_measurements.value(selected).toString();
                    return !expected.isEmpty() && measured_pattern_hash(*active) == expected;
                },
                5000);
            QString pattern_file;
            if (exercise_follow) {
                const QString hash = measured_pattern_hash(*active);
                if (expected_measurements.value("_template").toString() == hash) {
                    pattern_file = QStringLiteral("_template");
                } else {
                    for (auto it = expected_measurements.begin();
                         it != expected_measurements.end(); ++it)
                        if (it.value().toString() == hash) {
                            pattern_file = it.key();
                            break;
                        }
                }
            }
            if (completed <= 162)
                events.append(QJsonObject{{"file", QString::fromStdString(file)},
                                          {"stage", QString::fromStdString(stage)},
                                          {"state", state(*active)},
                                          {"projectionReady", projection_ready},
                                          {"patternFile", pattern_file},
                                          {"pattern", pattern(*active)}});
            if (completion_action) completion_action(count);
            if (exercise_follow && count == 13) active->setCurrentExperimentIndex(17);
            if (exercise_follow && count == 21) active->fit()->setFollowing(true);
            if (stop_after && count == stop_after) active->fit()->cancel();
        },
        QThread::currentThread() == qApp->thread() ? Qt::DirectConnection
                                                   : Qt::BlockingQueuedConnection);
}

void scan_contract_iterate(edi_app::ProjectViewModel& view, const edi::ParametricIterate& iterate) {
    if (iterate_sink) iterate_sink(view, iterate);
}

void scan_contract_admit_joint_frame(int iteration) {
    if (iteration > 0 && observe_live_frame.load() && !held_live_frame.load()) {
        // Let the production delivery throttle admit a real nonterminal frame.
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
}

void scan_contract_hold_joint_frame(int iteration) {
    if (iteration > 0 && observe_live_frame.load() && !held_live_frame.exchange(true)) {
        live_frame_rendered.tryAcquire(1, 1400);
    }
}

int main(int argc, char** argv) {
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Null);
    QGuiApplication application(argc, argv);
    edi_app::use_neutral_formats();
    if (argc < 3) return 2;
    const std::string command = argv[1], path = argv[2];
    if (const char* work = std::getenv("SCAN_CONTRACT_WORK")) work_stream.open(work);
    if (const char* trace = std::getenv("EDI_C08_NATIVE_OBSERVER_LOG"))
        trace_stream.open(trace, std::ios::app);
    stage = command;
    QJsonObject answer;
    try {
        if (command == "cached-row-publication")
            answer = cached_row_publication(path);
        else if (command == "scan-pass-undo")
            answer = scan_pass_undo(path);
        else if (command == "sequential-batch-app")
            answer = sequential_batch_app(path, argv[3], argv[4]);
        else if (command == "joint-round-history")
            answer = joint_round_history(path);
        else if (command == "joint-live-slice")
            answer = joint_live_slice(path, argc > 3 && std::string_view(argv[3]) == "d");
        else if (command == "affinity-cores")
            answer = affinity_cores();
        else if (command == "save-generation")
            answer = save_generation(path, argv[3]);
        else if (command == "bounded-scan-save")
            answer = bounded_scan_save(path, argv[3], argv[4]);
        else if (command == "scan-terminal-transfer")
            answer = scan_terminal_transfer(path, std::string_view(argv[3]) == "fault");
        else if (command == "scan-save-after-staging")
            answer = scan_save_after_staging(path, argv[3]);
        else if (command == "scan-result-publication" && argc == 4)
            answer = scan_result_publication(path, argv[3]);
        else if (command == "scan-same-value-reedit")
            answer = scan_same_value_reedit(path);
        else if (command == "row-generation")
            answer = row_generation(path, argv[3], argv[4], argv[5]);
        else if (command == "pending")
            answer = pending_action(path, argv[3]);
        else if (command == "reset-state")
            answer = reset_state(path);
        else if (command == "scan-ranges")
            answer = scan_ranges(path, argc > 3 ? argv[3] : "");
        else if (command == "io-rollback")
            answer = io_rollback(path, argv[3], std::stoi(argv[4]));
        else if (command == "mixed")
            answer = mixed_generation(path, argc > 3 ? argv[3] : "value");
        else if (command == "gestures")
            answer = gesture_accidents(path, argv[3]);
        else if (command == "live-zoom")
            answer = live_zoom(path);
        else if (command == "range-accident")
            answer = range_accident(path, argv[3], argv[4], argc > 5 ? argv[5] : "core");
        else if (command == "result-boundary")
            answer = result_boundary(path);
        else if (command == "result-path-boundary")
            answer = result_path_boundary(path, argc > 3 && std::string_view(argv[3]) == "start");
        else if (command == "outcome-settings")
            answer = outcome_settings(path);
        else if (command == "indexed-edit")
            answer = indexed_edit(path);
        else if (command == "reference") {
            auto project = crysta::load_project(path);
            crysta::fit_project(project);
            answer["csv"] = QString::fromUtf8(contents(path, "analysis/results.csv"));
        } else if (command == "reference-projection") {
            QFile cells(argv[3]);
            if (!cells.open(QIODevice::ReadOnly))
                throw std::runtime_error("independent projection cells must be readable");
            const QJsonArray rows = QJsonDocument::fromJson(cells.readAll()).array();
            auto seed = crysta::load_project(path);
            QJsonArray projected;
            for (const auto& item : rows) {
                const auto row = item.toObject();
                crysta::Project project(seed);
                QJsonObject expected;
                for (auto it = row.begin(); it != row.end(); ++it) {
                    if (!it.key().endsWith(".uncertainty")) continue;
                    const QString name = it.key().chopped(12);
                    // Independent diffraction-lib CSV grammar strips instrument tag prefixes.
                    QString canonical = name;
                    if (canonical.endsWith(".instrument.twotheta_offset"))
                        canonical.replace(".instrument.twotheta_offset",
                                          ".instrument.calib_twotheta_offset");
                    if (canonical.endsWith(".instrument.wavelength"))
                        canonical.replace(".instrument.wavelength",
                                          ".instrument.setup_wavelength");
                    auto& parameter =
                        crysta::resolve_unique_name(project, canonical.toStdString());
                    // A fitted value is admissible outside an edit range; forward calculation
                    // uses its CSV value, while bounds constrain edits and optimization only.
                    parameter.set_bounds(
                        crysta::ParameterRange(-std::numeric_limits<double>::infinity(),
                                               std::numeric_limits<double>::infinity()));
                    parameter.set_value(row[name].toString().toDouble());
                    parameter.set_uncertainty(
                        it.value().toString().isEmpty()
                            ? std::optional<double>()
                            : std::optional<double>(it.value().toString().toDouble()));
                    expected[canonical] =
                        QJsonArray{parameter.value(), parameter.uncertainty()
                                                          ? QJsonValue(*parameter.uncertainty())
                                                          : QJsonValue()};
                }
                const std::string name =
                    QFileInfo(row["file_path"].toString()).fileName().toStdString();
                project.experiment().data =
                    crysta::read_sequential_scan_data(path + "/experiments/d20_scan/" + name);
                crysta::apply_relations(project);
                crysta::calculate_project(project);
                const auto& data = *project.experiment().data.get();
                const auto& calc = project.experiment().computed().data().intensity_calc.values();
                QJsonArray points;
                for (std::size_t i = 0; i < data.grid.size(); ++i)
                    points.append(
                        QJsonArray{data.grid[i], data.intensity[i], data.sigma[i], calc[i]});
                projected.append(QJsonObject{{"parameters", expected}, {"pattern", points}});
            }
            answer["selected"] = projected;
        } else if (command == "select") {
            auto view = load(path);
            QJsonArray selected;
            for (int index : {0, std::min(513, view->experiments()->count() - 1),
                              view->experiments()->count() - 1, 0}) {
                if (trace_stream.is_open()) trace_stream << "select\t" << index << std::endl;
                view->setCurrentExperimentIndex(index);
                QCoreApplication::processEvents();
                until([&] {
                    return !view->calculating() && !view->currentExperiment()->pattern()->stale();
                });
                selected.append(QJsonObject{{"index", view->currentExperimentIndex()},
                                            {"pattern", pattern(*view)}});
            }
            answer["selected"] = selected;
        } else if (command == "eager") {
            QDirIterator files(QString::fromStdString(path + "/experiments/d20_scan"), {"*.dat"},
                               QDir::Files);
            int read = 0;
            while (files.hasNext()) {
                QFile data(files.next());
                if (!data.open(QIODevice::ReadOnly) || data.readAll().isEmpty())
                    throw std::runtime_error("eager escape must read an actual payload");
                ++read;
            }
            auto view = load(path);
            answer["eagerRead"] = read;
        } else if (command == "inventory")
            answer = inventory(path);
        else if (command == "evolution")
            answer = evolution(path);
        else if (command == "flow") {
            QFile expected(argv[3]);
            if (!expected.open(QIODevice::ReadOnly))
                throw std::runtime_error("Follow requires independent measured-file receipts");
            expected_measurements = QJsonDocument::fromJson(expected.readAll()).object();
            answer = flow(path);
        } else if (command == "joint") {
            auto view = load(path);
            const QString original = view->analysis()->fittingMode();
            view->analysis()->setFittingMode("joint");
            answer["before"] = original;
            answer["after"] = view->analysis()->fittingMode();
            answer["error"] = view->lastError();
        } else if (command == "single")
            answer = single(path, argc > 3 ? std::stoi(argv[3]) : 17);
        else if (command == "virtual")
            answer = qml_views(path, false);
        else if (command == "click")
            answer = qml_views(path, true);
        else if (command == "prepare-scale")
            answer = prepare_scale(path);
        else if (command == "bundle")
            answer = bundle(path, argv[3], argv[4]);
        else if (command == "readonly")
            answer = bundle(path, argv[3]);
        else if (command == "run" || command == "scale") {
            auto view = load(path);
            answer = run(*view, command, 0);
            if (completed == 100000) peak_end = peak_memory();
            answer["csv"] = QString::fromUtf8(contents(path, "analysis/results.csv"));
            answer["peak1000"] = static_cast<double>(peak_1000);
            answer["peak100000"] = static_cast<double>(peak_end);
            auto median = [](std::vector<double> values) {
                if (values.empty()) return 0.0;
                std::sort(values.begin(), values.end());
                return values[values.size() / 2];
            };
            answer["medianEarly"] = median(early_times);
            answer["medianLate"] = median(late_times);
            answer["earlySamples"] = static_cast<int>(early_times.size());
            answer["lateSamples"] = static_cast<int>(late_times.size());
        } else
            answer["error"] = "unknown observation command";
    } catch (const std::exception& error) {
        answer["error"] = error.what();
    }
    if (work_stream.is_open()) work_stream.close();
    std::cout << QJsonDocument(answer).toJson(QJsonDocument::Compact).constData() << '\n';
}
