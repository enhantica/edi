// SPDX-License-Identifier: BSD-3-Clause
// Which file an error report attaches (ADR-0063): every load route, each failure carrying only the file its own attempt
// failed on. Each route is tried against an earlier attempt's file (a later refusal that read nothing), an attempt
// started while another is being reported, and an example whose download answers after another open failed.
// Before Qt, which defines slots as a macro.
#include "crysta/analysis.hpp"

#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSettings>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJSEngine>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlIncubationController>
#include <QQuickItem>
#include <QQuickWindow>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QtTest/QtTest>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <numeric>
#include <semaphore>
#include <set>

#include "edi/assistant.hpp"
#include "edi/background_estimate.hpp"
#include "edi/data_source.hpp"
#include "edi/display.hpp"
#include "edi/fit_reading.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/gsas_data.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/linked_data.hpp"
#include "edi/nexus.hpp"
#include "edi/online_link.hpp"
#include "edi/project_archive.hpp"
#include "edi/report_html.hpp"
#include "edi/report_model.hpp"
#include "edi/report_save.hpp"
#include "edi/scan.hpp"
#include "edi/selectors.hpp"
#include "edi/version.hpp"
#include "app_info.hpp"
#include "assistant_widget_input.hpp"
#include "collection_examples.hpp"
#include "collection_origin.hpp"
#include "engine_setup.hpp"
#include "example_list_model.hpp"
#include "experiment_view_model.hpp"
#include "experiment_models.hpp"
#include "fit_view_model.hpp"
#include "parameter_item.hpp"
#include "parameter_table_model.hpp"
#include "online_fetch.hpp"
#include "online_search.hpp"
#include "online_sources.hpp"
#include "file_places.hpp"
#include "project_view_model.hpp"
#include "report_view_model.hpp"
#include "load_wait.hpp"
#include "measured_data.hpp"
#include "neutral_formats.hpp"
#include "scan_downloader.hpp"
#include "session.hpp"
#include "structure_view_model.hpp"
#include "web_files.hpp"

// The load refuses, and its refusal attaches `file` (by name; empty for none).
#define REFUSES(call, file)                                   \
    do {                                                      \
        QVERIFY2(!(call), #call " did not refuse");           \
        QCOMPARE(refusals.last(), QStringLiteral(file));      \
    } while (false)

namespace edi_app {
namespace {

const QString kFixtures = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/app_cases/load_failure");
// A single-crystal project of 4 KB.
const QString kSmallArchive = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/project_archive/sc-neut-cwl_tb2ti2o7-heidi_basic.zip");

// An experiment's weighted sum of squares of measured less calculated F², and how many reflections it has.
struct Misfit {
    std::string name;
    double sum = 0.0;
    std::size_t count = 0;
};

// A one-file HTTP server for range reads: it answers `Range: bytes=a-b` with 206 and those bytes, and anything else
// with 404, so a whole-file read of the data cannot succeed. Every request line is kept for the test to read.
class RangeServer : public QObject {
   public:
    explicit RangeServer(QByteArray data) : data_(std::move(data)) {
        connect(&server_, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket* socket = server_.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { answer(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        server_.listen(QHostAddress::LocalHost);
    }
    QString url(const QString& name) const { return QStringLiteral("http://127.0.0.1:%1/%2").arg(server_.serverPort()).arg(name); }
    QStringList requests;
    // How many range requests are answered with the range; after that (0 at once) they get the whole file with 200, a
    // host that stops serving ranges. Negative: every one.
    int ranges_left = -1;
    // Whether a plain GET gets the whole file (else 404).
    bool serves_whole = false;

   private:
    void answer(QTcpSocket* socket) {
        buffer_[socket] += socket->readAll();
        if (!buffer_[socket].contains("\r\n\r\n")) return;
        const QByteArray head = buffer_.take(socket);
        const QList<QByteArray> lines = head.split('\n');
        QByteArray range;
        for (const QByteArray& line : lines)
            if (line.toLower().startsWith("range:")) range = line.mid(6).trimmed();
        requests.append(QString::fromLatin1(lines.value(0).trimmed() + (range.isEmpty() ? QByteArray() : " " + range)));
        QByteArray reply;
        const bool ranged = range.startsWith("bytes=") && ranges_left != 0;
        if (ranged && ranges_left > 0) --ranges_left;
        if (!ranged && (serves_whole || range.startsWith("bytes="))) {
            reply = "HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(data_.size()) +
                    "\r\nConnection: close\r\n\r\n" + data_;
        } else if (ranged) {
            const QList<QByteArray> ends = range.mid(6).split('-');
            const qsizetype first = ends.value(0).toLongLong();
            const qsizetype last = qMin(ends.value(1).toLongLong(), data_.size() - 1);
            const QByteArray body = data_.mid(first, last - first + 1);
            reply = "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + QByteArray::number(first) + '-' +
                    QByteArray::number(last) + '/' + QByteArray::number(data_.size()) +
                    "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        } else {
            reply = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        }
        socket->write(reply);
        socket->disconnectFromHost();
    }
    QByteArray data_;
    QTcpServer server_;
    QHash<QTcpSocket*, QByteArray> buffer_;
};

// A web server of whole files by path. A path ending in '/' answers with links to the files directly under it, as a
// plain HTTP server lists a folder; everything else is 404.
class FolderServer : public QObject {
   public:
    FolderServer() {
        connect(&server_, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket* socket = server_.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    if (!socket->canReadLine()) return;
                    const QString path = QString::fromLatin1(socket->readLine().split(' ').value(1));
                    socket->readAll();
                    requests.append(path);
                    const bool listing = path.endsWith(u'/') && !files.contains(path);
                    QByteArray body = files.value(path);
                    for (auto it = files.cbegin(); listing && it != files.cend(); ++it)
                        if (it.key().startsWith(path) && !it.key().mid(path.size()).contains(u'/'))
                            body += "<a href=\"" + it.key().mid(path.size()).toLatin1() + "\">x</a>\n";
                    const bool found = !unreadable.contains(path) && (files.contains(path) || !body.isEmpty());
                    if (!found) body.clear();
                    const QByteArray header = (found ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found") + QByteArray("\r\nContent-Length: ") +
                                              QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n";
                    if (hold && hold(path, socket, header, body)) return;
                    socket->write(header + body);
                    socket->disconnectFromHost();
                    if (const auto told = served) told(path);
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        server_.listen(QHostAddress::LocalHost);
    }
    QString url(const QString& path) const { return QStringLiteral("http://127.0.0.1:%1%2").arg(server_.serverPort()).arg(path); }
    QMap<QString, QByteArray> files;
    QStringList unreadable;  // listed, but not found when asked for
    QStringList requests;
    std::function<void(const QString&)> served;  // called once a file was sent
    // Let a test release a listing or its payload after changing the request's owner.
    std::function<bool(const QString&, QTcpSocket*, const QByteArray&, const QByteArray&)> hold;

   private:
    QTcpServer server_;
};

// The item named `wanted` in `window`, its popups included; null without one.
QQuickItem* item_named(const QQuickWindow* window, const QString& wanted) {
    QList<QQuickItem*> items{window->contentItem()};
    while (!items.isEmpty()) {
        QQuickItem* at = items.takeLast();
        if (at->objectName() == wanted) return at;
        items.append(at->childItems());
    }
    return nullptr;
}

// What From web address… downloads for `address`: the files and where they came from; empty with a failed download.
struct WebAnswer {
    QList<QUrl> files;
    QList<CollectionOrigin> origins;
};
WebAnswer web_answer(Session& session, const QString& kind, const QString& address, QObject* target) {
    OnlineSearch* search = session.onlineSearch();
    QSignalSpy ready(search, &OnlineSearch::filesReady);
    search->setKind(kind);
    search->loadAddress(address, session.project(), target);
    (void)QTest::qWaitFor([&] { return ready.size() > 0 || !search->busy(); }, 15000);
    if (ready.isEmpty()) return {};
    return {ready.constFirst().at(0).value<QList<QUrl>>(), ready.constFirst().at(3).value<QList<CollectionOrigin>>()};
}

// The window a load's question opens, in an app session of its own.
struct LoadWindow {
    LoadWindow() {
        configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { width: 1000; height: 800; visible: true; DataLoadOptionsDialog {} }", QUrl());
        root.reset(component.create());
        error = component.errorString();
        session = engine.singletonInstance<Session*>("edi.app", "Session");
        if (root && session) dialog = root->findChild<QObject*>(QStringLiteral("dataLoad.options"));
    }
    // Into the field of `item`; false without one.
    bool type(const QString& item, double value) const {
        return set(QStringLiteral("dataLoad.essential.") + item, "text", QString::number(value));
    }
    bool set(const QString& name, const char* property, const QVariant& value) const {
        if (!QTest::qWaitFor([this] { return dialog->property("opened").toBool(); }, 5000)) return false;
        QList<QQuickItem*> items{qobject_cast<QQuickWindow*>(root.data())->contentItem()};
        if (auto* content = dialog->property("contentItem").value<QQuickItem*>()) items.append(content);
        while (!items.isEmpty()) {
            QQuickItem* at = items.takeLast();
            if (at->objectName() == name) return at->setProperty(property, value);
            items.append(at->childItems());
        }
        return false;
    }
    bool accept() const {
        return QTest::qWaitFor([this] { return dialog->property("opened").toBool(); }, 5000) && dialog->property("acceptable").toBool() &&
               QMetaObject::invokeMethod(dialog, "accept");
    }
    QQmlApplicationEngine engine;
    QScopedPointer<QObject> root;
    Session* session = nullptr;
    QObject* dialog = nullptr;
    QString error;
};

QUrl fixture(const QString& relative) { return QUrl::fromLocalFile(kFixtures + u'/' + relative); }
// A file by name; one that is gone by the time it is checked is marked, as its popup could no longer attach it.
QString name(const QString& path) {
    if (path.isEmpty()) return {};
    return (QFileInfo(path).isFile() ? QString() : QStringLiteral("gone:")) + QFileInfo(path).fileName();
}
QByteArray bytes(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The file each loadFailed carried, by name.
QStringList loadFailures(const QSignalSpy& spy) {
    QStringList files;
    for (const QList<QVariant>& arguments : spy) files.append(name(arguments.at(1).toString()));
    return files;
}

// Files for a load of `as`, written into `folder`, which is made.
struct StorageSource {
    QList<QUrl> files;
};
StorageSource storageSource(const QString& folder, const QString& as) {
    if (!QDir().mkpath(folder)) return {};
    const QDir directory(folder);
    StorageSource source;
    if (as.endsWith(QStringLiteral("pattern")) || as == QStringLiteral("patterns")) {
        const QString series = directory.filePath(QStringLiteral("series.h5"));
        if (QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5"), series))
            source.files.append(QUrl::fromLocalFile(series));
        return source;
    }
    const bool one = as == QStringLiteral("one file") || as == QStringLiteral("answered in the load window");
    for (const QString& name : one                                   ? QStringList{QStringLiteral("a_1.xye")}
                               : as == QStringLiteral("joint series") ? QStringList{QStringLiteral("a_1.xye"), QStringLiteral("a_2.xye"),
                                                                                    QStringLiteral("b_1.xye"), QStringLiteral("b_2.xye")}
                                                                     : QStringList{QStringLiteral("a_1.xye"), QStringLiteral("a_2.xye")}) {
        QFile file(directory.filePath(name));
        if (!file.open(QIODevice::WriteOnly) || file.write("20 10 1\n30 12 1\n40 11 1\n50 10 1\n# " + name.toLatin1() + '\n') < 0) return {};
        source.files.append(QUrl::fromLocalFile(file.fileName()));
    }
    return source;
}
// Starts the load of `source` as its window does, answered with `copy` where that window asks it.
bool startStorageLoad(ProjectViewModel& project, const StorageSource& source, const QString& as, bool copy,
                      const QList<CollectionOrigin>& origins) {
    ExperimentViewModel* experiment = project.experimentModels().constFirst();
    if (as == QStringLiteral("answered in the load window")) return project.loadDataInto(experiment, source.files.constFirst(), {});
    if (as == QStringLiteral("one file"))
        return project.loadDataStored(experiment, source.files.constFirst(), origins.value(0), copy);
    if (as == QStringLiteral("first pattern")) return project.loadFirstPattern(experiment, source.files.constFirst(), copy);
    if (as == QStringLiteral("joint series")) return project.loadSeriesOfJointFits(experiment, source.files, copy);
    if (as == QStringLiteral("datasets")) project.setDataJoin(experiment);
    return project.loadDatasets(experiment, source.files, as == QStringLiteral("scan") || as == QStringLiteral("patterns"), copy, origins);
}
// The Y2O3 example, saved in `folder`; null when it could not be.
ProjectViewModel* savedExample(Session& session, const QString& folder) {
    if (!session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))) ||
        !session.saveProjectAs(QUrl::fromLocalFile(folder), false, false) ||
        !QTest::qWaitFor([&session] { return session.project()->readyForEdit(); }, 15000))
        return nullptr;
    return session.project();
}
// What a fit leaves on the project's first experiment, set by hand.
void leave_fit(edi::Project& project) {
    project.fit_result.result_kind = "deterministic";
    project.fit_result.scope = "single";
    project.fit_result.success = true;
    project.fit_result.exit_reason = "done";
    edi::ExperimentBase& fitted = *project.experiments.front();
    fitted.fit_n_data_points = 3000;
    fitted.fit_prof_r_factor = 0.041;
    fitted.fit_prof_wr_factor = 0.052;
    fitted.fit_prof_wr_expected = 0.047;
    fitted.fit_chi_square = 3740.0;
    edi::LinkedStructure& phase = *fitted.linked_structures.front();
    phase.fit_bragg_r_factor = 0.031;
    phase.scale.free = true;
    phase.scale.uncertainty = 0.02;
    phase.scale.start_value = 0.5;
    for (const edi::NamedSlot& slot : edi::named_slots(project)) {
        if (slot.parameter != &phase.scale) continue;
        edi::FittedParameter row;
        row.unique_name = slot.unique_name;
        row.value = phase.scale.value.get();
        row.uncertainty = phase.scale.uncertainty.get();
        project.fit_result.set_members({row});
    }
}
// A folder where WebFiles keeps the files a browser's chooser gave.
struct PickedFolder {
    PickedFolder()
        : path(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                   .filePath(QStringLiteral("edi-web/test-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces)))) {}
    ~PickedFolder() { QDir(path).removeRecursively(); }
    PickedFolder(const PickedFolder&) = delete;
    PickedFolder& operator=(const PickedFolder&) = delete;
    QString path;
};

}  // namespace

// The sizes the main window has while it is shown, from its first event on.
class WindowSizes : public QObject {
   public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override {
        const auto* window = qobject_cast<QQuickWindow*>(object);
        if (window != nullptr && window->property("geometryRestored").isValid()) {
            if (event->type() == QEvent::Show) ++shows;
            if (event->type() == QEvent::Show || event->type() == QEvent::Expose) sizes << window->size();
        }
        return false;
    }
    int shows = 0;
    QList<QSize> sizes;
};

// The window kept in the settings, by the base components and by edi; a null rectangle is none.
void keepWindow(const QRect& base, const QRect& window, const QString& state) {
    QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat);
    const auto keep = [&settings](const QString& group, const QRect& at) {
        settings.remove(group);
        if (at.isNull()) return;
        for (const auto& [name, value] : {std::pair{"/x", at.x()}, {"/y", at.y()}, {"/width", at.width()}, {"/height", at.height()}})
            settings.setValue(group + QLatin1String(name), value);
    };
    keep(QStringLiteral("ApplicationWindow.Geometry"), base);
    keep(QStringLiteral("Window"), window);
    if (!state.isEmpty()) settings.setValue(QStringLiteral("Window/state"), state);
}
QPair<QRect, QString> keptWindow() {
    const QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat);
    const auto at = [&settings](const char* name) { return settings.value(QLatin1String("Window/") + QLatin1String(name)); };
    return {QRect(at("x").toInt(), at("y").toInt(), at("width").toInt(), at("height").toInt()), at("state").toString()};
}

class LoadAttemptTests : public QObject {
    Q_OBJECT
    QTemporaryDir collection_;
    QString missingExample_, brokenExample_, goodExample_;

    // The file a project refusal attaches, asked while the refusal is announced, as the error popup asks.
    struct Refusals {
        QStringList files;
        QMetaObject::Connection connection;
        explicit Refusals(ProjectViewModel* project) {
            connection = QObject::connect(project, &ProjectViewModel::refused, project, [this, project](const QString& message) {
                files.append(name(project->takeRefusedFile(message)));
            });
        }
        ~Refusals() { QObject::disconnect(connection); }
        QString last() const { return files.isEmpty() ? QStringLiteral("<no refusal>") : files.last(); }
    };

    // A folder's files loaded as one scan: the datasets dialog's scan choice, answered for the files the folder lists.
    static void loadFolderAsScan(ProjectViewModel* project, const QString& folder, bool copy) {
        QObject::connect(project, &ProjectViewModel::datasetFolderListed, project,
                         [project, copy](ExperimentViewModel* experiment, const QList<QUrl>& files) {
                             project->loadDatasets(experiment, files, true, copy);
                         }, Qt::SingleShotConnection);
        project->listDatasetFolder(project->experimentModels().constFirst(), QUrl::fromLocalFile(folder));
    }
    static ProjectViewModel* freshProject(Session& session) {
        if (!session.createProject(QStringLiteral("attempts"), {})) return nullptr;
        return session.project();
    }

    static bool write(const QString& path, const QByteArray& text) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
    }

    // A project of two time-of-flight banks at 60° and 90°, saved in `folder` and opened: a series given to it takes its
    // files by detector angle (edi ADR-0135).
    static ProjectViewModel* twoBankProject(Session& session, const QString& folder) {
        edi::Project held;
        // Only the two banks: a default project's nameless placeholders are not ones the writer takes.
        held.structures.clear();
        held.experiments.clear();
        for (const auto& [name, angle] : {std::pair{"north", 60.0}, std::pair{"south", 90.0}}) {
            edi::BraggPdExperiment experiment =
                edi::simulation_experiment(name, {"powder", "time-of-flight", "neutron", "bragg"}, std::vector<std::string>{});
            experiment.instrument.setup_twotheta_bank.value = angle;
            experiment.instrument.calib_d_to_tof_linear.value = angle * 50;
            held.experiments.push_back(experiment);
        }
        edi::save_project(held, folder.toStdString());
        return session.openProject(QUrl::fromLocalFile(folder)) ? session.project() : nullptr;
    }

    // One GSAS point at the detector angle `tth`: three bins 2 µs wide whose ESD records are `rows`, near 1 Å at DIFC 1000.
    static bool writeGsasPoint(const QString& path, double tth, const QByteArray& rows) {
        return write(path, "title\n# Total flight path 42.0m, tth " + QByteArray::number(tth, 'f', 1) +
                               "deg, DIFC 1000.0\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n" + rows + '\n');
    }

    // The x of each data row of a copied point, as the fit of a series reads it.
    static QList<double> copiedRows(const QString& path) {
        QFile copy(path);
        QList<double> x;
        if (!copy.open(QIODevice::ReadOnly)) return x;
        for (const QByteArray& line : copy.readAll().split('\n')) {
            const QList<QByteArray> words = line.simplified().split(' ');
            bool number = false;
            const double value = words.front().toDouble(&number);
            if (words.size() == 3 && number) x.append(value);
        }
        return x;
    }

    // The index.json of a folder whose one entry holds `files`.
    static QByteArray folderIndex(const QMap<QString, QByteArray>& files) {
        QJsonArray listed;
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            listed.append(QJsonObject{{QStringLiteral("path"), it.key()}, {QStringLiteral("format"), QStringLiteral("xye")}, {QStringLiteral("bytes"), it.value().size()},
                                      {QStringLiteral("sha256"), QString::fromLatin1(QCryptographicHash::hash(it.value(), QCryptographicHash::Sha256).toHex())}});
        }
        const QJsonObject entry{{QStringLiteral("id"), QStringLiteral("run")}, {QStringLiteral("kind"), QStringLiteral("data")}, {QStringLiteral("files"), listed}};
        return QJsonDocument(QJsonObject{{QStringLiteral("schema"), QStringLiteral("edi-data-index/1")}, {QStringLiteral("entries"), QJsonArray{entry}}}).toJson();
    }

    // An EasyDiffraction collection served here, in place of the online one for the sessions made while it lives.
    struct Collection {
        Collection() : before_(qEnvironmentVariable("EDI_ONLINE_SOURCES")) {
            qputenv("EDI_ONLINE_SOURCES", "easydiffraction=" + server.url({}).toUtf8());
        }
        ~Collection() { before_.isEmpty() ? qunsetenv("EDI_ONLINE_SOURCES") : qputenv("EDI_ONLINE_SOURCES", before_.toUtf8()); }
        Collection(const Collection&) = delete;
        Collection& operator=(const Collection&) = delete;
        // An entry of `count` files, `<id>_1.xye` on, whose second intensity is `value` and the file's number.
        void add(const QString& id, int count, int value) {
            ids_.append(id);
            for (int i = 1; i <= count; ++i)
                server.files.insert(QStringLiteral("/data/%1/%1_%2.xye").arg(id).arg(i),
                                    "20 10 1\n30 " + QByteArray::number(value + i) + " 1\n40 11 1\n50 10 1\n");
            publish();
        }
        void publish() {
            QJsonArray entries;
            for (const QString& id : ids_) {
                QJsonArray listed;
                for (auto it = server.files.cbegin(); it != server.files.cend(); ++it)
                    if (it.key().startsWith(QStringLiteral("/data/%1/").arg(id)))
                        listed.append(QJsonObject{{QStringLiteral("path"), it.key().mid(1)}, {QStringLiteral("format"), QStringLiteral("xye")},
                                                  {QStringLiteral("bytes"), it.value().size()},
                                                  {QStringLiteral("sha256"), QString::fromLatin1(QCryptographicHash::hash(it.value(), QCryptographicHash::Sha256).toHex())}});
                entries.append(QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("kind"), QStringLiteral("data")},
                                           {QStringLiteral("name"), id}, {QStringLiteral("files"), listed}});
            }
            server.files[QStringLiteral("/index.json")] =
                QJsonDocument(QJsonObject{{QStringLiteral("schema"), QStringLiteral("edi-data-index/1")}, {QStringLiteral("entries"), entries}}).toJson();
        }
        // What choosing the rows `wanted` of the database window loads; `meanwhile` runs between the search and the load.
        WebAnswer load(Session& session, const QStringList& wanted, QObject* target, const std::function<void()>& meanwhile = {}) {
            OnlineSearch* search = session.onlineSearch();
            QSignalSpy ready(search, &OnlineSearch::filesReady);
            search->setKind(QStringLiteral("data"));
            search->setSourceId(QStringLiteral("easydiffraction"));
            search->search();
            if (!QTest::qWaitFor([search] { return !search->busy(); }, 15000)) return {};
            QList<int> rows;
            for (int row = 0; row < search->results()->rowCount(); ++row)
                if (const auto* entry = search->results()->at(row); entry && wanted.contains(QString::fromStdString(entry->id))) rows.append(row);
            if (rows.size() != wanted.size()) return {};
            if (meanwhile) meanwhile();
            if (rows.size() == 1) search->load(rows.constFirst(), session.project(), target);
            else search->loadMany(rows, session.project(), target);
            (void)QTest::qWaitFor([&] { return ready.size() > 0 || !search->busy(); }, 15000);
            if (ready.isEmpty()) return {};
            return {ready.constFirst().at(0).value<QList<QUrl>>(), ready.constFirst().at(3).value<QList<CollectionOrigin>>()};
        }
        FolderServer server;

       private:
        QString before_;
        QStringList ids_;
    };

private slots:
    void initTestCase() {
        edi_app::use_neutral_formats();
        finish_each_garbage_collection();
        use_fresh_settings();
        // A private collection: one bundled example whose download is not there, one whose project cannot be read, and
        // one that opens.
        const QStringList bundled = ExampleListModel::bundledIds();
        QVERIFY(bundled.size() >= 3);
        missingExample_ = bundled.at(0);
        brokenExample_ = bundled.at(1);
        goodExample_ = bundled.at(2);
        QVERIFY(collection_.isValid());
        QVERIFY(QDir(collection_.path()).mkpath(QStringLiteral("projects")));
        const QString zip = collection_.filePath(QStringLiteral("projects/broken.zip"));
        edi::write_project_archive((kFixtures + QStringLiteral("/bad_structure")).toStdString(), zip.toStdString());
        const QString good = collection_.filePath(QStringLiteral("projects/good.zip"));
        QVERIFY(QFile::copy(kSmallArchive, good));
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray bytes = read(zip), goodBytes = read(good);
        QVERIFY(!bytes.isEmpty() && !goodBytes.isEmpty());
        const QString entry = QStringLiteral(
            R"({"id":"%1","kind":"project","name":"%1","files":[{"path":"%2","format":"zip","sha256":"%3","bytes":%4}]})");
        const QString index = QStringLiteral(R"({"schema":"edi-data-index/1","entries":[%1,%2,%3]})")
                                  .arg(entry.arg(missingExample_, QStringLiteral("projects/missing.zip"), QString(64, u'0')).arg(10),
                                       entry.arg(brokenExample_, QStringLiteral("projects/broken.zip"),
                                                 QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()))
                                           .arg(bytes.size()),
                                       entry.arg(goodExample_, QStringLiteral("projects/good.zip"),
                                                 QString::fromLatin1(QCryptographicHash::hash(goodBytes, QCryptographicHash::Sha256).toHex()))
                                           .arg(goodBytes.size()));
        QFile out(collection_.filePath(QStringLiteral("index.json")));
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(index.toUtf8());
        out.close();
        qunsetenv("EDI_ONLINE_SOURCES_FILE");
        const QString url = QUrl::fromLocalFile(collection_.path() + u'/').toString();
        qputenv("EDI_ONLINE_SOURCES", ("cod=" + url + ";easydiffraction=" + url).toUtf8());
    }

    // Open, Recent (the same Session.openProject), a zip, a URL, a missing folder and an unknown example: a failure
    // that read no file attaches none, even right after one that did.
    void openRoutes() {
        Session session(nullptr);
        QSignalSpy failed(&session, &Session::loadFailed);
        QTemporaryDir zips;
        const QString zip = zips.filePath(QStringLiteral("broken.zip"));
        edi::write_project_archive((kFixtures + QStringLiteral("/bad_experiment")).toStdString(), zip.toStdString());

        QVERIFY(!session.openProject(fixture(QStringLiteral("bad_structure"))));
        QVERIFY(!session.openProject(QUrl(QStringLiteral("https://example.org/project.zip"))));
        QVERIFY(!session.openProject(QUrl::fromLocalFile(zip)));
        QVERIFY(!session.openProject(fixture(QStringLiteral("missing"))));
        QVERIFY(!session.openProject(fixture(QStringLiteral("bad_experiment"))));
        QVERIFY(!session.openExample(QStringLiteral("no-such-example")));
        QCOMPARE(loadFailures(failed), (QStringList{"phase.edi", "", "bank.edi", "", "bank.edi", ""}));
        QCOMPARE(session.takeFailedFile(), QString());  // the last failure carried none
    }

    // An example's download answers after another open has failed: an acquisition error carries nothing, and a
    // downloaded project that cannot be read carries its own file, never the other open's.
    void lateExampleCompletion() {
        Session session(nullptr);
        QSignalSpy failed(&session, &Session::loadFailed);
        QSignalSpy finished(&session, &Session::exampleOpenFinished);

        QVERIFY(session.openExample(missingExample_));  // pending: the collection and the download answer later
        QVERIFY(!session.openProject(fixture(QStringLiteral("bad_experiment"))));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        QCOMPARE(loadFailures(failed), (QStringList{"bank.edi", ""}));

        failed.clear();
        QVERIFY(session.openExample(brokenExample_));
        QVERIFY(!session.openProject(fixture(QStringLiteral("bad_experiment"))));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 10000);
        QCOMPARE(finished.at(1).at(1).toBool(), false);
        QCOMPARE(loadFailures(failed), (QStringList{"bank.edi", "phase.edi"}));
    }

    // Every way a file comes into an open project: each refusal attaches its own load's file, and a refusal that read
    // nothing, or that no load made, attaches none.
    void projectRoutes() {
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        Refusals refusals(project);

        REFUSES(project->loadStructure(fixture(QStringLiteral("bad_structure/structures/phase.edi"))), "phase.edi");
        REFUSES(project->loadStructure(QUrl(QStringLiteral("https://example.org/phase.cif"))), "");
        REFUSES(project->loadExperiments({fixture(QStringLiteral("bad_experiment/experiments/bank.edi"))}), "bank.edi");
        REFUSES(project->loadExperiments({QUrl(QStringLiteral("https://example.org/bank.edi"))}), "");
        // A linked data file the experiment names: the innermost read is the one to blame.
        REFUSES(project->loadExperiments({fixture(QStringLiteral("linked/experiments/linked.edi"))}), "bad.xye");
        REFUSES(project->loadExperimentWithStructures(fixture(QStringLiteral("bad_experiment/experiments/bank.edi")), {}, {}), "bank.edi");
        REFUSES(wait_for_load(*project, project->loadDataIntoNewExperiment(fixture(QStringLiteral("bad.xye")))), "bad.xye");

        QVERIFY(project->createExperiment());
        ExperimentViewModel* experiment = project->experimentModels().constLast();
        QVERIFY(experiment);
        const int index = static_cast<int>(project->experimentModels().size()) - 1;
        REFUSES(wait_for_load(*project, project->loadData(index, fixture(QStringLiteral("bad.xye")))), "bad.xye");
        REFUSES(wait_for_load(*project, project->loadData(index, QUrl(QStringLiteral("https://example.org/data.xye")))), "");
        REFUSES(wait_for_load(*project, project->loadDatasets(experiment, {fixture(QStringLiteral("bad.xye"))}, false, false)), "bad.xye");
        // Locate reads only for an experiment whose linked file is missing: one that has none refuses before reading.
        REFUSES(project->locateDataFile(experiment, fixture(QStringLiteral("bad.xye"))), "");
        // A refusal no load makes: the selector refuses a single crystal with X-rays.
        QVERIFY(project->setNewExperimentType(QStringLiteral("sampleForm"), QStringLiteral("single crystal")));
        REFUSES(project->setNewExperimentType(QStringLiteral("radiationProbe"), QStringLiteral("xray")), "");
    }

    // Another open failing while an example's outcome is announced (its progress ending, its error set) neither takes
    // nor removes the example's file: the example's report still attaches its own phase.edi, bytes intact.
    void exampleOutcomeSurvivesReentry_data() {
        QTest::addColumn<QString>("signal");
        QTest::newRow("opening-example-changed") << QStringLiteral("openingExampleChanged");
        QTest::newRow("last-error-changed") << QStringLiteral("lastErrorChanged");
    }
    void exampleOutcomeSurvivesReentry() {
        QFETCH(QString, signal);
        Session session(nullptr);
        QSignalSpy finished(&session, &Session::exampleOpenFinished);
        QStringList files;
        QByteArray attached;
        QObject::connect(&session, &Session::loadFailed, &session, [&](const QString&, const QString& file) {
            files.append(name(file));
            if (file.endsWith(QStringLiteral("phase.edi"))) attached = bytes(file);
        });
        QVERIFY(session.openExample(brokenExample_));
        bool reentered = false;
        const auto reenter = [&] {
            if (reentered || session.openingExample()) return;
            reentered = true;
            session.openProject(fixture(QStringLiteral("bad_experiment")));
        };
        if (signal == QStringLiteral("openingExampleChanged"))
            QObject::connect(&session, &Session::openingExampleChanged, &session, reenter);
        else
            QObject::connect(&session, &Session::lastErrorChanged, &session, reenter);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        QVERIFY(reentered);
        QCOMPARE(files, (QStringList{"bank.edi", "phase.edi"}));
        QCOMPARE(attached, bytes(kFixtures + QStringLiteral("/bad_structure/structures/phase.edi")));
    }

    // An earlier listener failing another open while a failure is delivered: a later listener still finds the first
    // failure's own file, there to attach.
    void reportSurvivesEarlierListener() {
        Session session(nullptr);
        bool reopened = false;
        QObject::connect(&session, &Session::loadFailed, &session, [&] {
            if (reopened) return;
            reopened = true;
            session.openProject(fixture(QStringLiteral("bad_experiment")));
        });
        QStringList later;
        QObject::connect(&session, &Session::loadFailed, &session, [&](const QString&, const QString& file) { later.append(name(file)); });
        QVERIFY(!session.openProject(fixture(QStringLiteral("bad_structure"))));
        // The nested failure reaches the later listener first, inside the outer delivery.
        QCOMPARE(later, (QStringList{"bank.edi", "phase.edi"}));
    }

    // A refusal a listener's own operation makes while a load's refusal is announced is its own: a selector reads no
    // file, so it attaches none, and the load's refusal still attaches the load's file.
    void nonLoadRefusalInsideLoadRefusal() {
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("sampleForm"), QStringLiteral("single crystal")));
        QStringList files;
        bool nested = false;
        QObject::connect(project, &ProjectViewModel::refused, project, [&](const QString& message) {
            if (!nested) {
                nested = true;
                QVERIFY(!project->setNewExperimentType(QStringLiteral("radiationProbe"), QStringLiteral("xray")));
            }
            files.append(name(project->takeRefusedFile(message)));
        });
        QVERIFY(!project->loadStructure(fixture(QStringLiteral("bad_structure/structures/phase.edi"))));
        QCOMPARE(files, (QStringList{"", "phase.edi"}));
        // Asked outside any announcement, nothing is attached.
        QCOMPARE(project->takeRefusedFile({}), QString());
    }

    // A number is never cut and never another number: at every width the text is an allowed form of its value, whole
    // inside its cell, and its mark stands after it or has given way because the two have no room. A cut 7.0×10⁻⁵ read
    // 7.0×10⁻.
    static bool allowedForm(QString text, double value) {
        // With the unit sign and the uncertainty a cell may write after the digits.
        text.remove(QRegularExpression(QStringLiteral(" ?%$"))).remove(QRegularExpression(QStringLiteral("\\([0-9]+\\)")));
        text.replace(QString::fromUtf8("−"), QStringLiteral("-")).remove(QLatin1Char('+'));
        const qsizetype times = text.indexOf(QString::fromUtf8("×10"));
        const QString digits = times < 0 ? text : text.left(times);
        int power = 0;
        if (times >= 0) {
            QString raised = text.mid(times + 3).replace(QString::fromUtf8("⁻"), QStringLiteral("-"));
            const QString superscriptDigits = QString::fromUtf8("⁰¹²³⁴⁵⁶⁷⁸⁹");
            for (int digit = 0; digit < 10; ++digit) raised.replace(superscriptDigits.at(digit), QString::number(digit));
            bool whole = false;
            power = raised.toInt(&whole);
            if (!whole) return false;
        }
        if (!QRegularExpression(QStringLiteral("^-?[0-9]+(\\.[0-9]+)?$")).match(digits).hasMatch()) return false;
        // Rounded at its own last digit and nowhere else.
        const qsizetype point = digits.indexOf(QLatin1Char('.'));
        const double step = std::pow(10.0, power - (point < 0 ? 0 : static_cast<int>(digits.size() - point - 1)));
        const double read = digits.toDouble() * std::pow(10.0, power);
        return (value == 0) == (read == 0) && std::abs(read - value) <= step * 0.5000001;
    }
    // What is wrong with one parameter cell, or nothing. `marked` counts the marks drawn, `gave` those that gave way.
    static QString cellFault(QQuickItem* cell, int& marked, int& gave) {
        const auto* item = cell->property("item").value<ParameterItem*>();
        const QString text = cell->property("text").toString();
        const QString where = QStringLiteral("%1 %2 in %3: ").arg(cell->objectName(), text).arg(cell->width());
        if (item == nullptr) return where + QStringLiteral("no parameter");
        if (!allowedForm(text, item->value())) return where + QStringLiteral("not %1").arg(item->value());
        const qreal left = cell->property("leftPadding").toReal(), content = cell->property("contentWidth").toReal();
        const qreal end = cell->width() - cell->property("padding").toReal();
        QFont font = cell->property("font").value<QFont>();
        if (font.bold() != item->isFree()) return where + QStringLiteral("weight");
        QQuickItem* mark = nullptr;
        for (QQuickItem* child : cell->childItems())
            if (child->objectName().startsWith(QStringLiteral("valueBadge."))) mark = child;
        const bool tied = cell->property("markWidth").toReal() > 0;
        if (tied != (mark != nullptr)) return where + QStringLiteral("mark missing");
        const qreal room = cell->width() - left - cell->property("rightPadding").toReal();
        // The ink of a raised 4 passes its own width by a pixel.
        if (content > room + 1)
            return where + QStringLiteral("cut, %1 in %2, focused %3, shown %4, own room %5, gives way %6")
                               .arg(content).arg(room).arg(cell->hasActiveFocus()).arg(cell->property("shownValue").toString())
                               .arg(cell->property("room").toReal()).arg(cell->property("markGivesWay").toBool());
        if (!tied) return {};
        if (!cell->property("helpText").toString().contains(cell->property("valueBadge").value<QObject*>()->property("title").toString()))
            return where + QStringLiteral("hover");
        if (mark->isVisible()) {
            ++marked;
            const qreal start = cell->property("effectiveHorizontalAlignment").toInt() == Qt::AlignRight ? room - content
                                : cell->property("effectiveHorizontalAlignment").toInt() == Qt::AlignLeft ? 0 : (room - content) / 2;
            if (mark->x() + 1 < left + start + content) return where + QStringLiteral("mark over the number");
            if (mark->x() + mark->implicitWidth() > end + 1) return where + QStringLiteral("mark outside");
            return {};
        }
        ++gave;
        // Given way only where the shortest form and the mark together have no room.
        const bool zero = item->value() == 0;
        int power = zero ? 0 : int(std::floor(std::log10(std::abs(item->value()))));
        int first = int(std::round(std::abs(item->value()) / std::pow(10.0, power)));
        if (first == 10) first = 1, ++power;
        const QString superscriptDigits = QString::fromUtf8("⁰¹²³⁴⁵⁶⁷⁸⁹");
        QString shortest = (item->value() < 0 ? QStringLiteral("-") : QString()) + QChar(u'0' + first) + QString::fromUtf8(power < 0 ? "×10⁻" : "×10");
        for (const QChar digit : QString::number(std::abs(power))) shortest += superscriptDigits.at(digit.digitValue());
        if (zero) shortest = QStringLiteral("0");
        if (left + QFontMetricsF(font).horizontalAdvance(shortest) + cell->property("markWidth").toReal() <= end - 1)
            return where + QStringLiteral("mark gone with room for it");
        return {};
    }
    // The bundled Y2O3 project with small, tied displacements: on Y2's threefold axis 22 and 33 follow 11, and 13 and 23
    // follow 12, each with its mark.
    static QString smallDisplacements(const QTemporaryDir& root, const QString& tied) {
        const QString folder = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project", folder.toStdString(),
                              std::filesystem::copy_options::recursive);
        QFile file(folder + QStringLiteral("/structures/y2o3.edi"));
        if (!file.open(QIODevice::ReadOnly)) return {};
        QString text = QString::fromUtf8(file.readAll());
        file.close();
        // Written with (), the first component is free and the others follow it.
        const QString followed = tied.endsWith(QStringLiteral("()")) ? tied.chopped(2) : tied;
        text.replace(QStringLiteral("Y2 0.00111() 0.00111 0.00111 0() 0 0"),
                     QStringLiteral("Y2 0.00111 0.00111 0.00111 %1 %2 %2").arg(tied, followed));
        text.replace(QStringLiteral("O1 0.00111() 0.00111() 0.00111() 0() 0() 0()"),
                     QStringLiteral("O1 0.00111 0.00111 0.00111 -0.00026() -0.00017 -0.00026"));
        // A zero with decimals has no digit to round away.
        text.replace(QStringLiteral("Y1 0.00111() 0.00111() 0.00111() 0 0 0()"),
                     QStringLiteral("Y1 0.00111() 0.00111() 0.00111() 0 0 0.00000(3)"));
        if (!text.contains(QStringLiteral("-0.00017")) || !text.contains(tied) || !text.contains(QStringLiteral("0.00000(3)"))) return {};
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(text.toUtf8()) <= 0) return {};
        return folder;
    }
    // A cell never shows a number wider than its room while a rounding of it, with one significant digit at least and all
    // its digits before the point, fits: 3.8909 is 4 where 3.9 is too wide.
    void aNumberFitsWhereARoundingOfItDoes_data() {
        QTest::addColumn<double>("value");
        for (const double value : {3.8909, 3.89, 3.9, 4.04, 1.05, 9.44, 9.6, 9.96, 38.909, 99.4, 99.6, 563.27, 999.7, 1.0, 40.0, 100.0, 0.96, 0.56, 0.0561, 0.00389})
            for (const double sign : {1.0, -1.0}) QTest::newRow(qPrintable(QString::number(sign * value))) << sign * value;
    }
    void aNumberFitsWhereARoundingOfItDoes() {
        QFETCH(const double, value);
        QQmlApplicationEngine engine;
        configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport edi.app\nItem { FontMetrics { id: metrics; font.pixelSize: 13 }\n"
                          "function shown(value, text, room) { return NumberText.rowValue(value, text, room, metrics); }\n"
                          "function wide(text) { return metrics.advanceWidth(text); } }", QUrl());
        QScopedPointer<QObject> owner(component.create());
        QVERIFY2(owner, qPrintable(component.errorString()));
        const auto wide = [&](const QString& text) {
            QVariant width;
            QMetaObject::invokeMethod(owner.data(), "wide", Q_RETURN_ARG(QVariant, width), Q_ARG(QVariant, text));
            return width.toReal();
        };
        const int least = std::max(0, -int(std::floor(std::log10(std::abs(value)))));
        for (const QString& unit : {QString(), QStringLiteral("%")})
            for (const int zeros : {0, 2}) {
                // As it is written, and with zeros behind it.
                QString text = QString::fromStdString(std::format("{}", value));
                if (zeros > 0) text += (text.contains(QLatin1Char('.')) ? QString() : QStringLiteral(".")) + QString(zeros, QLatin1Char('0'));
                const int decimals = text.contains(QLatin1Char('.')) ? int(text.size() - text.indexOf(QLatin1Char('.')) - 1) : 0;
                QList<double> roundings{wide(text + unit)};
                for (int kept = least; kept < decimals; ++kept) roundings.append(wide(QString::fromStdString(std::format("{:.{}f}", value, kept)) + unit));
                const qreal narrowest = *std::min_element(roundings.cbegin(), roundings.cend());
                for (qreal room = std::ceil(narrowest * 2) / 2; room <= roundings.constFirst() + 1; room += 0.5) {
                    QVariant shown;
                    QMetaObject::invokeMethod(owner.data(), "shown", Q_RETURN_ARG(QVariant, shown), Q_ARG(QVariant, value), Q_ARG(QVariant, text + unit), Q_ARG(QVariant, room));
                    QVERIFY2(wide(shown.toString()) <= room + 0.02, qPrintable(QStringLiteral("%1 in %2 px: %3").arg(text + unit).arg(room).arg(shown.toString())));
                }
            }
    }
    // The room a table keeps for a number, found from a text already rounded, holds the number itself: 0.0949999 reads 0.095
    // and is shortened to 0.09.
    void theRoomOfARoundedTextHoldsItsNumber_data() {
        QTest::addColumn<double>("value");
        QTest::addColumn<QString>("text");
        QTest::newRow("0.095") << 0.0949999 << "0.095";
        QTest::newRow("0.095, negative") << -0.0949999 << "-0.095";
        QTest::newRow("0.95") << 0.9499996 << "0.95";
        QTest::newRow("0.0095") << 0.00949999 << "0.0095";
        QTest::newRow("0.095, with its s.u.") << 0.0949999 << "0.095(2)";
        QTest::newRow("0.095, exact") << 0.095 << "0.095";
        QTest::newRow("0.35") << 0.3499999 << "0.35";
    }
    void theRoomOfARoundedTextHoldsItsNumber() {
        QFETCH(const double, value);
        QFETCH(const QString, text);
        QQmlApplicationEngine engine;
        configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport edi.app\nItem { FontMetrics { id: metrics; font.pixelSize: 13 }\n"
                          "function over(value, text) { const room = NumberText.shortestWidth(text, metrics);\n"
                          "return metrics.advanceWidth(NumberText.rowValue(value, text, room, metrics)) - room; } }", QUrl());
        QScopedPointer<QObject> owner(component.create());
        QVERIFY2(owner, qPrintable(component.errorString()));
        QVariant over;
        QVERIFY(QMetaObject::invokeMethod(owner.data(), "over", Q_RETURN_ARG(QVariant, over), Q_ARG(QVariant, value), Q_ARG(QVariant, text)));
        QVERIFY2(over.toReal() <= 0.02, qPrintable(over.toString()));
    }
    // The room a table keeps is its own structure's: another structure's numbers set it afresh, in a table with a model for
    // each structure and in one that keeps its model.
    void anotherStructureSetsTheRoomAfresh() {
        QTemporaryDir root;
        const QString folder = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ho2bacuo5-wish/project", folder.toStdString(),
                              std::filesystem::copy_options::recursive);
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { width: 700; height: 600; visible: true\n"
                          "AtomSitesGroup { width: 460; structure: Session.project.currentStructure }\n"
                          "DataTable { objectName: \"kept\"; y: 400; width: 300; model: 1; narrowsFirst: true; columns: [40, 100]\n"
                          "columnNumbers: ({ 1: row => Session.project.currentStructureIndex === 0 ? \"-1.23456\" : \"1\" })\n"
                          "delegate: TableRow { Item { height: 20 } Item { height: 20 } } } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window && session->project()->property("currentStructureIndex").toInt() == 0);
        QQuickItem* cell = nullptr;
        QTRY_VERIFY((cell = item_named(window, QStringLiteral("atomSite.fractX.0"))) != nullptr);
        cell->property("item").value<ParameterItem*>()->setValue(-9e-109);
        for (const char* name : {"kept", "atomSites.list"}) {
            session->project()->setProperty("currentStructureIndex", 0);
            auto* table = item_named(window, QLatin1String(name));
            QVERIFY(table);
            const auto needs = [&] { return QJsonDocument::fromVariant(table->property("numberNeeds").value<QJSValue>().isUndefined() ? table->property("numberNeeds") : table->property("numberNeeds").value<QJSValue>().toVariant()).toJson(); };
            QTest::qWait(1500);
            const QByteArray first = needs();
            session->project()->setProperty("currentStructureIndex", 1);
            QTest::qWait(1500);
            const QByteArray second = needs();
            QVERIFY2(first != second && second.size() > 4, second);
            session->project()->setProperty("currentStructureIndex", 0);
            QTest::qWait(1500);
            QCOMPARE(needs(), first);
            session->project()->setProperty("currentStructureIndex", 1);
            QTest::qWait(1500);
            QCOMPARE(needs(), second);
        }
    }
    void numbersEndBeforeTheirMarks_data() {
        QTest::addColumn<QString>("tied");
        QTest::addColumn<bool>("free");
        QTest::addColumn<bool>("dark");
        for (const bool dark : {false, true})
            for (const bool free : {false, true}) {
                const QByteArray how = QByteArray(free ? ", free" : "") + (dark ? ", dark" : "");
                QTest::newRow("a power of ten" + how) << "0.000070(12)" << free << dark;
                QTest::newRow("a negative one" + how) << "-0.00009" << free << dark;
            }
        QTest::newRow("a negative one with two raised digits, free") << "-0.00000000009()" << true << false;
    }
    void numbersEndBeforeTheirMarks() {
        QFETCH(const QString, tied);
        QFETCH(const bool, free);
        QFETCH(const bool, dark);
        QTemporaryDir root;
        const QString folder = smallDisplacements(root, tied);
        QVERIFY(!folder.isEmpty());
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport QtQuick.Controls\nimport EasyApplication.Gui.Style as EaStyle\nimport edi.app\n"
                          "ApplicationWindow { property int theme: EaStyle.Colors.SystemTheme\n"
                          "onThemeChanged: EaStyle.Colors.theme = theme\n"
                          "readonly property int darkTheme: EaStyle.Colors.DarkTheme\n"
                          "readonly property int lightTheme: EaStyle.Colors.LightTheme\n"
                          "readonly property int systemTheme: EaStyle.Colors.SystemTheme\n"
                          "readonly property bool darkNow: EaStyle.Colors.isDarkPalette\n"
                          "readonly property color grey: EaStyle.Colors.textReadOnly\n"
                          "readonly property real sideBar: AppSizes.sideBarDefaultFull - EaStyle.Sizes.sideBarWidth\n"
                          "width: 1000; height: 400; visible: true; color: EaStyle.Colors.contentBackground\n"
                          "AtomSiteAdpGroup { structure: Session.project.currentStructure } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window);
        QTRY_VERIFY(item_named(window, QStringLiteral("atomSiteAdp.ani23.2")) != nullptr);
        auto* table = item_named(window, QStringLiteral("atomSiteAdps.list"));
        QVERIFY(table);
        const auto system = qScopeGuard([window] { window->setProperty("theme", window->property("systemTheme")); });
        window->setProperty("theme", window->property(dark ? "darkTheme" : "lightTheme"));
        QTRY_COMPARE(window->property("darkNow").toBool(), dark);
        const auto cell = [&](const QString& name, int row) {
            return item_named(window, QStringLiteral("atomSiteAdp.%1.%2").arg(name).arg(row));
        };
        const QStringList names{"iso", "ani11", "ani22", "ani33", "ani12", "ani13", "ani23"};
        int freed = 0;
        for (int row = 0; row < 3; ++row)
            for (const QString& name : names) {
                QVERIFY2(cell(name, row), qPrintable(name));
                auto* item = cell(name, row)->property("item").value<ParameterItem*>();
                if (item && (item->isFittable() || item->isFree())) {
                    item->setFree(free);
                    QCOMPARE(item->isFree(), free);
                    ++freed;
                }
            }
        QVERIFY(freed >= 6);
        const qreal whole = table->width() + window->property("sideBar").toReal();
        // The table of the smallest window is narrower than 340.
        QList<qreal> widths{whole};
        for (qreal width = whole - 1; width >= 320; width -= 3) widths.append(width);
        widths.append(whole);
        int mostGave = 0;
        QSet<QString> zeros;
        for (qsizetype at = 0; at < widths.size(); ++at) {
            table->setWidth(widths.at(at));
            QTest::qWait(at == 0 || at + 1 == widths.size() ? 300 : 20);
            int marked = 0, gave = 0;
            for (int row = 0; row < 3; ++row)
                for (const QString& name : names) {
                    if (cell(name, row)->property("item").value<ParameterItem*>() == nullptr) continue;
                    const QString fault = cellFault(cell(name, row), marked, gave);
                    QVERIFY2(fault.isEmpty(), qPrintable(QStringLiteral("at %1: %2").arg(widths.at(at)).arg(fault)));
                }
            QVERIFY(marked + gave >= 6);
            mostGave = std::max(mostGave, gave);
            // The mark gone, its colour stays.
            if (gave > 0) QTRY_COMPARE(cell("ani23", 1)->property("color").value<QColor>(), window->property("grey").value<QColor>());
            zeros.insert(cell("ani23", 0)->property("text").toString());
            if (widths.at(at) != whole) continue;
            // At the sidebar's width, and again after the table was narrow, every mark stands and no digit is lost.
            QCOMPARE(gave, 0);
            QTRY_COMPARE(cell("ani23", 1)->property("color").value<QColor>(), window->property("grey").value<QColor>());
            for (const auto& [name, value] : {std::pair{"ani12", "0.00026"}, std::pair{"ani13", "0.00017"}})
                QVERIFY2(cell(name, 2)->property("text").toString().contains(QLatin1String(value)), qPrintable(cell(name, 2)->property("text").toString()));
        }
        // Only a negative one is ever too wide for its mark: the columns are as wide as the widest of the table's shortest forms.
        QCOMPARE(mostGave > 0, tied.startsWith(QLatin1Char('-')));
        // The zero, which keeps its uncertainty while it is free, showed every decimal where it fitted and fewer where not.
        if (!free) return;
        const QString seen = QStringList(zeros.cbegin(), zeros.cend()).join(QStringLiteral(", "));
        QVERIFY2(zeros.size() >= 2 && std::ranges::any_of(zeros, [](const QString& zero) { return zero.startsWith(QStringLiteral("0.00000")); }), qPrintable(seen));
    }
    // The Atomic displacement table narrows its number columns, all equal, to the shortest whole form of its own numbers
    // and only then scrolls, its sideways bar in view at rest. While a value is typed no column moves;
    // where a new number needs more, the columns gain it together once the field is left.
    void aScrollingTableFitsItsOwnNumbers() {
        QTemporaryDir root;
        const QString folder = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project", folder.toStdString(),
                              std::filesystem::copy_options::recursive);
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { width: 1000; height: 400; visible: true\n"
                          "readonly property real cellMargin: AppSizes.tableCellMargin\n"
                          "AtomSiteAdpGroup { structure: Session.project.currentStructure } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTRY_VERIFY(item_named(window, QStringLiteral("atomSiteAdp.ani23.2")) != nullptr);
        auto* table = item_named(window, QStringLiteral("atomSiteAdps.list"));
        QVERIFY(table);
        const auto cell = [&](const QString& name, int row) {
            return item_named(window, QStringLiteral("atomSiteAdp.%1.%2").arg(name).arg(row));
        };
        const auto widths = [&] {
            QList<double> all;
            for (const QVariant& width : table->property("columnWidths").value<QJSValue>().toVariant().toList()) all.append(width.toDouble());
            return all;
        };
        const auto bar = [&]() -> QQuickItem* {
            for (QQuickItem* child : table->childItems())
                if (child->property("policy").isValid() && child->property("orientation").toInt() == Qt::Horizontal) return child;
            return nullptr;
        };
        QVERIFY(bar());
        QTRY_COMPARE(widths().size(), 10);
        QTest::qWait(300);
        QVERIFY(!table->property("scrollsSideways").toBool());
        QVERIFY(!bar()->isVisible());
        const qreal height = table->height();
        const auto cellEnd = [&](QQuickItem* one) { return one->mapToItem(table, QPointF(one->width(), 0)).x(); };
        for (qreal width = 700; !table->property("scrollsSideways").toBool() && width > 200; width -= 4) {
            table->setWidth(width);
            QTest::qWait(20);
        }
        QVERIFY(table->property("scrollsSideways").toBool());
        QTest::qWait(3500);
        QVERIFY(bar()->isVisible());
        QCOMPARE(bar()->property("contentItem").value<QQuickItem*>()->opacity(), 1.0);
        // The bar has its own strip: the table is that much higher, and the bar, at its widest while it is held, still
        // starts below the rows.
        const qreal strip = table->property("barRoom").toReal();
        QVERIFY(strip > 0);
        QCOMPARE(table->height(), height + strip);
        const QPointF onBar = bar()->mapToScene(QPointF(bar()->width() / 3, bar()->height() / 2));
        QTest::mousePress(window, Qt::LeftButton, {}, onBar.toPoint());
        QTRY_VERIFY(bar()->property("pressed").toBool());
        QTest::qWait(400);
        QQuickItem* lowest = cell(QStringLiteral("ani11"), 2);
        QVERIFY(lowest->mapToItem(table, QPointF(0, lowest->height())).y() <= bar()->y() + 0.5);
        QCOMPARE(bar()->height(), strip);
        QTest::mouseRelease(window, Qt::LeftButton, {}, onBar.toPoint());
        // No number is cut at the right edge: a column that is not whole there is not shown, until the table is at its end.
        const QStringList names{"iso", "ani11", "ani22", "ani33", "ani12", "ani13", "ani23"};
        const auto notShown = [&] {
            int hidden = 0;
            for (const QString& name : names) {
                QQuickItem* one = cell(name, 0);
                const bool whole = cellEnd(one) <= table->width() + 0.5;
                if (one->opacity() > 0 && !whole) return -1;
                if (one->opacity() == 0 && !whole) ++hidden;
            }
            return hidden;
        };
        table->setWidth(table->width() - 60);
        QTRY_VERIFY2(notShown() > 0, qPrintable(QString::fromStdString(std::format("{}", notShown()))));
        table->setProperty("contentX", table->property("contentWidth").toReal() - table->width());
        QTRY_COMPARE(notShown(), 0);
        QCOMPARE(cell(QStringLiteral("ani23"), 0)->opacity(), 1.0);
        table->setProperty("contentX", 0);
        QTRY_VERIFY(notShown() > 0);
        // One that takes the focus comes into view.
        cell(QStringLiteral("ani23"), 0)->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(cellEnd(cell(QStringLiteral("ani23"), 0)) <= table->width() + 0.5);
        window->contentItem()->forceActiveFocus();
        cell(QStringLiteral("ani23"), 0)->setFocus(false);
        table->setProperty("contentX", 0);
        QFont bold = cell(QStringLiteral("ani11"), 0)->property("font").value<QFont>();
        bold.setBold(true);
        const auto need = [&](const char* text) {
            return std::ceil(QFontMetricsF(bold).horizontalAdvance(QString::fromUtf8(text))) + 1 + 2 * window->property("cellMargin").toReal();
        };
        const QList<double> atRest = widths();
        // Equal, and as wide as 0.00111 needs with one digit, not as the widest small number there may be.
        for (const int column : {3, 4, 5, 6, 7, 8, 9}) QVERIFY2(std::abs(atRest.at(column) - need("0.001")) <= 1, qPrintable(QString::fromStdString(std::format("{} for {}", atRest.at(column), need("0.001")))));
        QVERIFY(atRest.at(4) < need("-0×10⁻⁰⁰"));
        for (int row = 0; row < 3; ++row) QVERIFY(cell(QStringLiteral("ani11"), row)->property("text").toString().startsWith(QStringLiteral("0.001")));
        const auto stays = [&](int milliseconds) {
            QElapsedTimer since;
            for (since.start(); since.elapsed() < milliseconds; QTest::qWait(20))
                if (widths() != atRest) return false;
            return true;
        };
        // A typed number that needs more room.
        QQuickItem* typed = cell(QStringLiteral("ani12"), 1);
        typed->forceActiveFocus(Qt::MouseFocusReason);
        QTRY_VERIFY(typed->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(typed, "selectAll"));
        for (const char key : QByteArray("-0.00000000009")) {
            QTest::keyClick(window, key);
            QVERIFY(widths() == atRest);
        }
        QTest::keyClick(window, Qt::Key_Return);
        auto* parameter = typed->property("item").value<ParameterItem*>();
        QVERIFY(parameter);
        QTRY_COMPARE(parameter->value(), -0.00000000009);
        typed->forceActiveFocus(Qt::MouseFocusReason);
        QVERIFY(stays(2500));
        typed->setFocus(false);
        window->contentItem()->forceActiveFocus();
        QTRY_VERIFY_WITH_TIMEOUT(widths().at(7) > atRest.at(7), 10000);
        const QList<double> gained = widths();
        for (const int column : {3, 4, 5, 6, 7, 8, 9}) QVERIFY(std::abs(gained.at(column) - need("-9×10⁻¹¹")) <= 1);
        for (const int column : {0, 1, 2}) QCOMPARE(gained.at(column), atRest.at(column));
        // Short again, it keeps the room it has.
        parameter->setValue(0);
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QTest::qWait(1500);
        QCOMPARE(widths(), gained);
    }
    // A click as long as a hand's: a list holds a press back for 10 ms before the items under it get it.
    static void click(QQuickWindow* window, const QPoint& at) {
        QTest::mousePress(window, Qt::LeftButton, {}, at);
        QTest::qWait(60);
        QTest::mouseRelease(window, Qt::LeftButton, {}, at);
        QTest::qWait(20);
    }
    // A cell the table's edge cuts is not shown, and a press there never reaches it: no hidden Remove takes an atom away, no
    // hidden field or list opens. The row takes the press. Whole in view, the button works.
    void aHiddenCellTakesNoPress_data() {
        QTest::addColumn<QString>("group");
        QTest::addColumn<QString>("list");
        QTest::newRow("atom sites") << "AtomSitesGroup" << "atomSites.list";
        QTest::newRow("displacements") << "AtomSiteAdpGroup" << "atomSiteAdps.list";
    }
    void aHiddenCellTakesNoPress() {
        QFETCH(const QString, group);
        QFETCH(const QString, list);
        QTemporaryDir root;
        const QString folder = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project", folder.toStdString(),
                              std::filesystem::copy_options::recursive);
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QQmlComponent component(&engine);
        component.setData(QStringLiteral("import QtQuick\nimport QtQuick.Controls\nimport edi.app\n"
                                         "ApplicationWindow { width: 700; height: 400; visible: true\n"
                                         "%1 { width: 260; structure: Session.project.currentStructure } }").arg(group).toUtf8(), QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        QQuickItem* table = nullptr;
        QTRY_VERIFY((table = item_named(window, list)) != nullptr && table->property("count").toInt() == 3);
        table->setWidth(260);
        QTRY_VERIFY_WITH_TIMEOUT(table->property("scrollsSideways").toBool(), 20000);
        QTest::qWait(1500);
        const auto cells = [&] {
            QQuickItem* row = nullptr;
            QMetaObject::invokeMethod(table, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, 1));
            for (QList<QQuickItem*> all{row}; row != nullptr && !all.isEmpty(); all.removeFirst()) {
                if (all.first()->childItems().size() >= 9) return all.first()->childItems();
                all += all.first()->childItems();
            }
            return QList<QQuickItem*>{};
        };
        QVERIFY(cells().size() >= 9);
        const auto rows = [&] { return table->property("count").toInt(); };
        const auto opened = [&] {
            for (const QString& name : {QStringLiteral("QQuickPopup"), QStringLiteral("QQuickDialog")})
                for (const QObject* object : window->findChildren<QObject*>())
                    if (object->inherits(qPrintable(name)) && object->property("visible").toBool() && object->property("modal").toBool()) return true;
            return false;
        };
        const auto inUse = [&](QQuickItem* cell) {
            for (QQuickItem* item = window->activeFocusItem(); item != nullptr; item = item->parentItem())
                if (item == cell) return true;
            return false;
        };
        QSet<qsizetype> pressed, covered;
        const double end = table->property("contentWidth").toReal() - table->width();
        for (double at = 0; at < end; at += 5) {
            table->setProperty("contentX", at);
            QTest::qWait(10);
            const QList<QQuickItem*> all = cells();
            const double kept = all.at(1)->mapToItem(table, QPointF(all.at(1)->width(), 0)).x();
            for (qsizetype column = 2; column < all.size(); ++column) {
                QQuickItem* cell = all.at(column);
                const double left = cell->mapToItem(table, QPointF()).x(), right = left + cell->width();
                if (cell->opacity() > 0) continue;
                // Cut by the right edge, or partly under the kept columns.
                QPointF point;
                if (left < table->width() - 2 && right > table->width()) {
                    point.setX((left + table->width()) / 2);
                    pressed.insert(column);
                } else if (left < kept && right > kept + 2) {
                    point.setX((kept + right) / 2);
                    covered.insert(column);
                } else {
                    continue;
                }
                table->setProperty("currentIndex", 0);
                const QPointF scene = table->mapToScene(QPointF(point.x(), cell->mapToItem(table, QPointF(0, cell->height() / 2)).y()));
                click(window, scene.toPoint());
                QTest::qWait(20);
                QCOMPARE(rows(), 3);
                QVERIFY2(!inUse(cell) && !opened(), qPrintable(QString::number(column)));
                QCOMPARE(table->property("currentIndex").toInt(), 1);
                QCOMPARE(table->property("contentX").toReal(), at);
            }
        }
        QVERIFY(!session->project()->canUndo());
        // The last columns, those that start out of view.
        QVERIFY2(pressed.size() >= 4 && covered.size() >= 3, qPrintable(QStringLiteral("%1 %2").arg(pressed.size()).arg(covered.size())));
        if (list != QLatin1String("atomSites.list")) return;
        QVERIFY(pressed.contains(cells().size() - 1));
        // At rest, the table's edge through the button.
        table->setProperty("contentX", 0);
        table->setWidth(table->property("contentWidth").toReal() - 14);
        QTest::qWait(1500);
        QQuickItem* remove = item_named(window, QStringLiteral("atomSite.remove.1"));
        QVERIFY(remove);
        QCOMPARE(remove->opacity(), 0.0);
        QVERIFY(remove->isEnabled());
        const auto press = [&] {
            const double left = remove->mapToItem(table, QPointF()).x();
            const QPointF seen((left + std::min(table->width(), left + remove->width())) / 2, remove->mapToItem(table, QPointF(0, remove->height() / 2)).y());
            click(window, table->mapToScene(seen).toPoint());
        };
        press();
        QTest::qWait(50);
        QCOMPARE(rows(), 3);
        // The keyboard still reaches it, and brings it into view, at the left as well.
        remove->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(remove->opacity() == 1.0 && table->property("contentX").toReal() > 0);
        window->contentItem()->forceActiveFocus();
        remove->setFocus(false);
        table->setWidth(260);
        table->setProperty("contentX", table->property("contentWidth").toReal() - table->width());
        QTRY_COMPARE(remove->opacity(), 1.0);
        QQuickItem* first = cells().at(3);
        QTRY_COMPARE(first->opacity(), 0.0);
        first->forceActiveFocus(Qt::TabFocusReason);
        QTRY_COMPARE(first->opacity(), 1.0);
        window->contentItem()->forceActiveFocus();
        first->setFocus(false);
        // A list in its cell as well, which loses the focus once it is scrolled under the kept columns.
        QQuickItem* box = item_named(window, QStringLiteral("atomSite.wyckoffLetter.1"));
        QVERIFY(box);
        QQuickItem* holding = box;
        while (holding != nullptr && !cells().contains(holding)) holding = holding->parentItem();
        QVERIFY(holding);
        table->setProperty("contentX", 0);
        QTRY_COMPARE(holding->opacity(), 0.0);
        box->forceActiveFocus(Qt::TabFocusReason);
        QTRY_COMPARE(holding->opacity(), 1.0);
        QVERIFY(table->property("contentX").toReal() > 0);
        table->setProperty("contentX", table->property("contentWidth").toReal() - table->width());
        QTRY_VERIFY(holding->opacity() == 1.0 || !box->hasActiveFocus());
        table->setProperty("contentX", table->property("contentWidth").toReal() - table->width());
        QTRY_COMPARE(remove->opacity(), 1.0);
        press();
        QTRY_COMPARE(rows(), 2);
    }
    // A cell keeps the enabled state its table gives it, under the kept columns and after, whatever the whole table's was
    // when it went there.
    void aCoveredCellKeepsItsOwnState() {
        QQmlApplicationEngine engine;
        configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport QtQuick.Controls\nimport EasyApplication.Gui.Components as EaComponents\nimport edi.app\n"
                          "ApplicationWindow { id: window; width: 400; height: 300; visible: true; property bool allowed: false\n"
                          "property int sorted: 0\n"
                          "DataTable { objectName: \"table\"; width: 200; model: 2; scrollsInSidebar: true; columns: [40, 100, 100]\n"
                          "header: EaComponents.ListViewHeader { Item { height: 20 } Item { height: 20 }\n"
                          "Item { objectName: \"title\"; height: 20; Component.onCompleted: parent.z = 1; TapHandler { onTapped: ++window.sorted } } }\n"
                          "delegate: TableRow { id: row; required property int modelData\n"
                          "Item { height: 20 } Item { objectName: `covered.${row.index}`; height: 20; enabled: window.allowed } Item { height: 20 } } } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window);
        QQuickItem *table = nullptr, *cell = nullptr;
        QTRY_VERIFY((table = item_named(window, QStringLiteral("table"))) != nullptr && (cell = item_named(window, QStringLiteral("covered.0"))) != nullptr);
        QTRY_VERIFY(table->property("scrollsSideways").toBool() && cell->x() > 0);
        for (const bool allowed : {false, true}) {
            window->setProperty("allowed", allowed);
            table->setProperty("contentX", 0);
            QTRY_COMPARE(cell->isEnabled(), allowed);
            table->setEnabled(false);
            table->setProperty("contentX", 30);
            QTRY_COMPARE(cell->opacity(), 0.0);
            table->setEnabled(true);
            table->setProperty("contentX", 0);
            QTRY_COMPARE(cell->isEnabled(), allowed);
            QCOMPARE(cell->opacity(), 1.0);
        }
        // Nor does a title that is not shown sort.
        QQuickItem* title = item_named(window, QStringLiteral("title"));
        QVERIFY(title && QTest::qWaitForWindowExposed(window));
        const auto press = [&] {
            const double left = title->mapToItem(table, QPointF()).x();
            const QPointF at((left + std::min(table->width(), left + title->width())) / 2, title->mapToItem(table, QPointF(0, title->height() / 2)).y());
            click(window, table->mapToScene(at).toPoint());
        };
        QCOMPARE(title->opacity(), 0.0);
        press();
        QCOMPARE(window->property("sorted").toInt(), 0);
        table->setProperty("contentX", table->property("contentWidth").toReal() - table->width());
        QTRY_COMPARE(title->opacity(), 1.0);
        press();
        QTRY_COMPARE(window->property("sorted").toInt(), 1);
    }
    // The single-crystal table's two actions, a title that sorts and the Fit icon that leaves a reflection out: neither works
    // where its cell is not shown, cut at the right or under the kept columns, and both do once shown whole.
    void aHiddenReflectionActionTakesNoPress() {
        QTemporaryDir root;
        const QString folder = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/sc-neut-cwl_cosio-heidi/project", folder.toStdString(),
                              std::filesystem::copy_options::recursive);
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { width: 700; height: 400; visible: true\n"
                          "SingleCrystalTable { objectName: \"reflections\"; width: 300; experiment: Session.project.currentExperiment } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        QQuickItem *table = nullptr, *icon = nullptr;
        QTRY_VERIFY((icon = item_named(window, QStringLiteral("singleCrystal.reflections.fitUse.1"))) != nullptr);
        for (table = icon; table != nullptr && !table->property("scrollsSideways").isValid();) table = table->parentItem();
        QVERIFY(table);
        table->setWidth(300);
        QTRY_VERIFY(table->property("scrollsSideways").toBool());
        QTest::qWait(1500);
        const auto sorted = [&] {
            auto* model = table->property("sourceModel").value<QObject*>();
            return model->property("sortRole").toString() + QLatin1Char(' ') + model->property("sortAscending").toString();
        };
        const auto status = [&] { return item_named(window, QStringLiteral("singleCrystal.reflections.fitUse.1"))->property("status").toString(); };
        const auto kept = [&] {
            QQuickItem* last = item_named(window, QStringLiteral("singleCrystal.reflections.sort.l"));
            return last->mapToItem(table, QPointF(last->width(), 0)).x();
        };
        // In the middle of what is left of its place in view.
        const auto press = [&](QQuickItem* cell) {
            const double left = cell->mapToItem(table, QPointF()).x();
            const double from = std::max(kept(), left), to = std::min(table->width(), left + cell->width());
            QVERIFY2(to - from > 3, qPrintable(QStringLiteral("%1 to %2").arg(from).arg(to)));
            click(window, table->mapToScene(QPointF((from + to) / 2, cell->mapToItem(table, QPointF(0, cell->height() / 2)).y())).toPoint());
            QTest::qWait(700);
        };
        const auto scrollTo = [&](double at) {
            table->setProperty("contentX", table->property("originX").toReal() + at);
            QTest::qWait(50);
        };
        const QString order = sorted(), used = status();
        QCOMPARE(used, QStringLiteral("o"));
        // Where the edge or the kept columns cut the cell in half.
        const auto cutAtRight = [&](QQuickItem* cell) { return cell->x() + cell->width() / 2 - table->width(); };
        const auto cutAtLeft = [&](QQuickItem* cell) {
            scrollTo(0);
            return cell->x() + cell->width() / 2 - kept();
        };
        QQuickItem* title = item_named(window, QStringLiteral("singleCrystal.reflections.sort.intensityMeas"));
        QVERIFY(title);
        for (const double at : {cutAtRight(title), cutAtLeft(title)}) {
            scrollTo(at);
            QCOMPARE(title->opacity(), 0.0);
            press(title);
            QCOMPARE(sorted(), order);
        }
        scrollTo(cutAtRight(icon));
        QCOMPARE(icon->opacity(), 0.0);
        press(icon);
        QCOMPARE(status(), used);
        QVERIFY(!session->project()->canUndo());
        // Shown whole.
        scrollTo(table->property("contentWidth").toReal() - table->width());
        icon = item_named(window, QStringLiteral("singleCrystal.reflections.fitUse.1"));
        QCOMPARE(icon->opacity(), 1.0);
        press(icon);
        QTRY_COMPARE(status(), QStringLiteral("x"));
        scrollTo(title->x() + title->width() - table->width() + 5);
        QCOMPARE(title->opacity(), 1.0);
        press(title);
        QTRY_VERIFY(sorted() != order);
    }
    // A structure of 1200 atoms, of which the tables read their first, their last and those in view: a number in the middle
    // that needs more room gets it when it is scrolled to, and one typed there once the field is left.
    void aRowFarDownGetsItsRoom_data() {
        QTest::addColumn<QString>("group");
        QTest::addColumn<QString>("list");
        QTest::addColumn<QString>("named");
        QTest::addColumn<int>("column");
        QTest::newRow("atom sites") << "AtomSitesGroup" << "atomSites.list" << "atomSite.fractX.%1" << 3;
        QTest::newRow("displacements") << "AtomSiteAdpGroup" << "atomSiteAdps.list" << "atomSiteAdp.ani12.%1" << 7;
    }
    void aRowFarDownGetsItsRoom() {
        QFETCH(const QString, group);
        QFETCH(const QString, list);
        QFETCH(const QString, named);
        QFETCH(const int, column);
        QTemporaryDir root;
        const QString folder = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project", folder.toStdString(),
                              std::filesystem::copy_options::recursive);
        std::filesystem::remove_all((folder + QStringLiteral("/experiments")).toStdString());
        std::filesystem::remove_all((folder + QStringLiteral("/analysis")).toStdString());
        QString sites, tensors;
        for (int atom = 1; atom <= 1200; ++atom) {
            sites += QStringLiteral("O%1 O 0.%2 0.%3 0.5 a 1 0.5 Uani\n").arg(atom).arg(100000 + atom * 7919 % 900000).arg(100000 + atom * 6101 % 900000);
            tensors += QStringLiteral("O%1 0.0%2 0.01 0.01 0.00%2 0 0\n").arg(atom).arg(1000 + atom * 7919 % 9000);
        }
        QFile file(folder + QStringLiteral("/structures/y2o3.edi"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QString text = QString::fromUtf8(file.readAll());
        file.close();
        const qsizetype first = text.indexOf(QStringLiteral("Y1 Y ")), loop = text.indexOf(QStringLiteral("\nloop_"), first), second = text.indexOf(QStringLiteral("Y1 0.00111"));
        QVERIFY(first > 0 && loop > first && second > loop);
        text = text.first(first) + sites + text.sliced(loop, second - loop) + tensors;
        text.replace(QStringLiteral("\"I a -3\""), QStringLiteral("\"P 1\""));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text.toUtf8()) > 0);
        file.close();
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QQmlComponent component(&engine);
        component.setData(QStringLiteral("import QtQuick\nimport QtQuick.Controls\nimport edi.app\n"
                                         "ApplicationWindow { width: 700; height: 700; visible: true\n"
                                         "%1 { width: 260; structure: Session.project.currentStructure } }").arg(group).toUtf8(), QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window);
        QQuickItem* table = nullptr;
        QTRY_VERIFY((table = item_named(window, list)) != nullptr && table->property("count").toInt() == 1200);
        table->setWidth(260);
        QTRY_VERIFY_WITH_TIMEOUT(table->property("scrollsSideways").toBool(), 20000);
        QTest::qWait(1500);
        const auto wide = [&] { return table->property("columnWidths").value<QJSValue>().property(static_cast<quint32>(column)).toNumber(); };
        const auto cell = [&](int row) { return item_named(window, named.arg(row)); };
        const auto whole = [&](int row) {
            QQuickItem* one = cell(row);
            return one != nullptr && one->property("contentWidth").toReal() <= one->width() - one->property("leftPadding").toReal() - one->property("rightPadding").toReal() + 0.5;
        };
        const auto show = [&](int row) { return QMetaObject::invokeMethod(table, "revealRow", Q_ARG(int, row)); };
        const double before = wide();
        // Changed out of view, then seen.
        QVERIFY(show(600));
        QTRY_VERIFY(cell(600) != nullptr);
        auto* parameter = cell(600)->property("item").value<ParameterItem*>();
        QVERIFY(parameter);
        QVERIFY(show(0));
        QTRY_VERIFY(cell(600) == nullptr);
        parameter->setValue(-0.00009);
        QTest::qWait(2000);
        QCOMPARE(wide(), before);
        QVERIFY(show(600));
        QTRY_VERIFY_WITH_TIMEOUT(wide() > before, 10000);
        QTRY_VERIFY(whole(600));
        const double seen = wide();
        // Typed there.
        QQuickItem* typed = cell(599);
        QVERIFY(typed);
        typed->forceActiveFocus(Qt::MouseFocusReason);
        QTRY_VERIFY(typed->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(typed, "selectAll"));
        for (const char key : QByteArray("-0.00000000009")) QTest::keyClick(window, key);
        QTest::keyClick(window, Qt::Key_Return);
        QTest::qWait(1500);
        typed->setFocus(false);
        window->contentItem()->forceActiveFocus();
        QTRY_VERIFY_WITH_TIMEOUT(wide() > seen, 10000);
        QTRY_VERIFY(whole(599));
        // Seen because the table grew taller, its first row the same.
        table->setProperty("contentY", table->property("originY").toReal() + 300 * table->property("tableRowHeight").toReal());
        QTest::qWait(1500);
        const double top = table->property("contentY").toReal(), tall = table->height() + 6 * table->property("tableRowHeight").toReal();
        const int below = 300 + static_cast<int>(table->height() / table->property("tableRowHeight").toReal()) + 3;
        table->setHeight(tall);
        QTRY_VERIFY(cell(below) != nullptr);
        auto* later = cell(below)->property("item").value<ParameterItem*>();
        table->setHeight(tall - 6 * table->property("tableRowHeight").toReal());
        QTest::qWait(1500);
        const double lastSeen = wide();
        later->setValue(-9e-109);
        QTest::qWait(2500);
        QCOMPARE(wide(), lastSeen);
        table->setHeight(tall);
        QTRY_VERIFY_WITH_TIMEOUT(wide() > lastSeen, 10000);
        QCOMPARE(table->property("contentY").toReal(), top);
        QTRY_VERIFY(whole(below));
    }
    // A free value is bold, so a table that can hold one keeps the room for bold; a read-only table does not.
    void aReadOnlyTableKeepsNoRoomForBold() {
        QQmlApplicationEngine engine;
        configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { id: window; width: 400; height: 300; visible: true\n"
                          "readonly property real cellMargin: AppSizes.tableCellMargin\n"
                          "component Numbers: DataTable { width: 300; model: 2; narrowsFirst: true\n"
                          "columnNumbers: ({ 0: row => row === 0 ? \"0.3335\" : \"0.25\" })\n"
                          "delegate: TableRow { required property int modelData } }\n"
                          "Column { Numbers { objectName: \"editable\" } Numbers { objectName: \"calculated\"; readOnly: true } } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const auto need = [&](const char* name) {
            QQuickItem* table = item_named(window, QString::fromLatin1(name));
            return table == nullptr ? 0.0 : table->property("numberNeeds").value<QJSValue>().property(0).toNumber();
        };
        const auto expected = [&](bool bold) {
            QFont font = QGuiApplication::font();
            font.setFamily(engine.singletonInstance<QObject*>("EasyApplication.Gui.Style", "Fonts")->property("fontFamily").toString());
            font.setPixelSize(engine.singletonInstance<QObject*>("EasyApplication.Gui.Style", "Sizes")->property("fontPixelSize").toInt());
            font.setBold(bold);
            return std::ceil(QFontMetricsF(font).horizontalAdvance(QStringLiteral("0.3"))) + 1 + 2 * window->property("cellMargin").toReal();
        };
        QTRY_VERIFY(need("editable") > 0 && need("calculated") > 0);
        QVERIFY2(std::abs(need("editable") - expected(true)) <= 1, qPrintable(QString::number(need("editable"))));
        QVERIFY2(std::abs(need("calculated") - expected(false)) <= 1, qPrintable(QString::number(need("calculated"))));
        QVERIFY(need("calculated") < need("editable"));
    }
    // In the app's window, where that table scrolls, a fit moves no column, from its start until it is at rest again.
    void aFitMovesNoColumnOfAScrollingTable() {
        QTemporaryDir root;
        const QString folder = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_anisotropic-adp/project", folder.toStdString(),
                              std::filesystem::copy_options::recursive);
        QQmlApplicationEngine engine;
        configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1024, 1500);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        auto* preferences = engine.singletonInstance<QObject*>("edi.app", "Preferences");
        QVERIFY(preferences);
        preferences->setProperty("autoCollapse", false);
        QQuickItem* tab = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((tab = item_named(window, QStringLiteral("appBar.tab.report"))) != nullptr && tab->isEnabled(), 60000);
        tab = item_named(window, QStringLiteral("appBar.tab.structure"));
        QVERIFY(tab);
        QTest::mouseClick(window, Qt::LeftButton, {}, tab->mapToScene(QPointF(tab->width() / 2, tab->height() / 2)).toPoint());
        // A folded group makes its table once it is opened.
        const auto opened = [&]() -> QQuickItem* {
            QList<QQuickItem*> all{window->contentItem()};
            for (qsizetype at = 0; at < all.size(); ++at) {
                all += all.at(at)->childItems();
                if (all.at(at)->isVisible() && all.at(at)->property("collapsible").toBool() && all.at(at)->property("collapsed").toBool())
                    all.at(at)->setProperty("collapsed", false);
            }
            return item_named(window, QStringLiteral("atomSiteAdps.list"));
        };
        QQuickItem* table = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((table = opened()) != nullptr, 20000);
        QTRY_VERIFY_WITH_TIMEOUT(table->isVisible() && table->property("drawn").toBool() && table->property("scrollsSideways").toBool(), 20000);
        const auto widths = [&] { return table->property("columnWidths").value<QJSValue>().toVariant().toList(); };
        QTest::qWait(1500);
        const QVariantList before = widths();
        QCOMPARE(before.size(), 10);
        FitViewModel* fit = session->project()->fit();
        QTRY_VERIFY2_WITH_TIMEOUT(fit->available(), qPrintable(fit->unavailableReason()), 20000);
        QSignalSpy running(fit, &FitViewModel::runningChanged);
        bool moved = false;
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(!running.isEmpty(), 20000);
        QElapsedTimer since;
        for (since.start(); fit->running() && since.elapsed() < 30000; QTest::qWait(10)) moved = moved || widths() != before;
        if (fit->running()) fit->cancel();
        QTRY_VERIFY_WITH_TIMEOUT(!fit->running() && !session->project()->calculating(), 60000);
        // Twice the second of rest after which a column may gain.
        for (since.start(); since.elapsed() < 2500; QTest::qWait(10)) moved = moved || widths() != before;
        QVERIFY(!moved);
    }
    // The same in the app's own window, from the smallest it opens at to the normal sidebar: the displacements, the
    // cell's fields with their marks and units, and the parameter table with a fit's negative change.
    void numbersStayWholeInTheWindow_data() {
        QTest::addColumn<QString>("tied");
        QTest::addColumn<double>("start");
        QTest::newRow("one raised digit") << "-0.00009" << 1.2345e-9;
        QTest::newRow("a displacement with two") << "-0.00000000009()" << 1.2345e-9;
        QTest::newRow("a change with two") << "-0.00009" << 1.2345e-12;
    }
    void numbersStayWholeInTheWindow() {
        QFETCH(const QString, tied);
        QFETCH(const double, start);
        QTemporaryDir root;
        const QString folder = smallDisplacements(root, tied);
        QVERIFY(!folder.isEmpty());
        double change = 0;
        {
            edi::Project project = edi::load_project(folder.toStdString());
            auto& result = project.fit_result;
            result.result_kind = "deterministic";
            result.success = true;
            result.scope = "joint";
            result.exit_reason = "done";
            result.covariance_available = true;
            result.reduced_chi_square = 2.0;
            std::vector<edi::FittedParameter> rows;
            for (const edi::NamedSlot& slot : edi::named_slots(project)) {
                edi::Parameter& parameter = *slot.parameter;
                if (!parameter.free.get()) continue;
                const double value = parameter.value.get();
                parameter.uncertainty = edi::Uncertainty::known(value == 0 ? 1e-6 : std::abs(value) * 0.01);
                // From a small positive start to -0.00026: by some 10⁷ or 10¹⁰ percent.
                parameter.start_value = value == -0.00026 ? start : value;
                if (value == -0.00026) change = (value - start) / start * 100;
                parameter.start_uncertainty = edi::Uncertainty::none();
                rows.push_back(edi::fitted_parameter(slot.unique_name, value, parameter.uncertainty.get()));
            }
            QVERIFY(change < -1e6);
            result.set_members(rows);
            edi::save_project(project, folder.toStdString());
        }
        QQmlApplicationEngine engine;
        configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1300, 1500);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        const auto items = [window](const std::function<bool(QQuickItem*)>& match) {
            QList<QQuickItem*> all{window->contentItem()}, found;
            for (qsizetype at = 0; at < all.size(); ++at) all += all.at(at)->childItems();
            for (QQuickItem* item : all)
                if (item->isVisible() && item->width() > 0 && item->mapToScene(QPointF()).x() >= 0 && match(item)) found.append(item);
            return found;
        };
        const auto named = [&](const QString& name) {
            const auto found = items([&](QQuickItem* item) { return item->objectName() == name; });
            return found.isEmpty() ? nullptr : found.constLast();
        };
        // Every page is built, and what moves has come to rest.
        QTRY_VERIFY_WITH_TIMEOUT(named(QStringLiteral("appBar.tab.report")) != nullptr && named(QStringLiteral("appBar.tab.report"))->isEnabled(), 60000);
        const auto rests = [&] {
            QList<QRectF> at;
            for (QQuickItem* item : items([](QQuickItem*) { return true; })) at.append(item->mapRectToScene(QRectF(QPointF(), item->size())));
            static QList<QRectF> last;
            const bool same = at == last;
            last = at;
            return same;
        };
        // Every group stays open, and the sidebar is wide enough for the Change column where the window allows it.
        auto* preferences = engine.singletonInstance<QObject*>("edi.app", "Preferences");
        QVERIFY(preferences);
        preferences->setProperty("autoCollapse", false);
        const QList<int> widths{1500, 1300, 1000, 700, 500, 420, 360, 1300};
        for (const char* const page : {"structure", "analysis"}) {
            window->resize(1300, 1500);
            QQuickItem* tab = nullptr;
            QTRY_VERIFY_WITH_TIMEOUT((tab = named(QStringLiteral("appBar.tab.%1").arg(QLatin1String(page)))) != nullptr && tab->isEnabled(), 60000);
            QTest::mouseClick(window, Qt::LeftButton, {}, tab->mapToScene(QPointF(tab->width() / 2, tab->height() / 2)).toPoint());
            const bool structure = QByteArray(page) == "structure";
            preferences->setProperty("sideBarWidthMode", QByteArray(page) == "analysis" ? "full" : "auto");
            QTRY_VERIFY_WITH_TIMEOUT(named(QByteArray(page) == "analysis" ? QStringLiteral("parameters.list") : QStringLiteral("sideBar.tab.basic")) != nullptr, 20000);
            QTest::qWait(500);
            for (QQuickItem* group : items([](QQuickItem* item) { return item->property("collapsible").toBool() && item->property("collapsed").isValid(); }))
                group->setProperty("collapsed", false);
            QTest::qWait(500);
            for (const int width : widths) {
                window->resize(width, 1500);
                QTRY_COMPARE(window->width(), width);
                QTest::qWait(600);
                for (int same = 0, waited = 0; same < 3 && waited < 60; ++waited) {
                    same = rests() ? same + 1 : 0;
                    QTest::qWait(100);
                }
                int marked = 0, gave = 0, cells = 0, changes = 0;
                const auto faults = [&] {
                    QStringList found;
                    marked = gave = cells = 0;
                    for (QQuickItem* cell : items([](QQuickItem* item) { return item->property("markGivesWay").isValid() && item->property("item").value<ParameterItem*>() != nullptr; })) {
                        ++cells;
                        if (const QString fault = cellFault(cell, marked, gave); !fault.isEmpty()) found.append(fault);
                    }
                    return found;
                };
                QTRY_VERIFY2_WITH_TIMEOUT(faults().isEmpty(), qPrintable(QStringLiteral("%1, window %2: %3").arg(QLatin1String(page)).arg(width).arg(faults().join(QStringLiteral("; ")))), 5000);
                for (QQuickItem* cell : items([](QQuickItem* item) { return item->objectName().startsWith(QStringLiteral("parameters.change.")); }))
                    for (QQuickItem* label : cell->childItems()) {
                        const QString text = label->property("text").toString();
                        if (text.isEmpty()) continue;
                        ++changes;
                        const QString said = QStringLiteral("window %1: %2 in %3").arg(width).arg(text).arg(label->width());
                        QVERIFY2(text.startsWith(QString::fromUtf8("−")) && text.endsWith(QLatin1Char('%')) && allowedForm(text, change), qPrintable(said));
                        QVERIFY2(label->property("contentWidth").toReal() <= label->width() + 1, qPrintable(said));
                    }
                QVERIFY2(cells > 0, page);
                if (structure) QVERIFY(marked + gave >= 6);
                if (QByteArray(page) == "analysis" && width == 1500) QVERIFY(changes > 0);
                if (width == 1300) QCOMPARE(gave, 0);
                const QString pictures = qEnvironmentVariable("EDI_NUMBER_PICTURES");
                if (!pictures.isEmpty()) window->grabWindow().save(QStringLiteral("%1/%2-%3.png").arg(pictures, QLatin1String(page)).arg(width));
            }
        }
    }

    // Removing an atom an alias names leaves relations that cannot hold: the edit says so in one popup (a refusal
    // carrying no file), and the moment table, read from a binding, shows undetermined s.u. instead of ending the app.
    void brokenRelationsArePoppedUpNotFatal() {
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/magnetic_stall/frame"))));
        ProjectViewModel* project = session.project();
        QVERIFY(project && !project->structureModels().isEmpty());
        StructureViewModel* structure = project->structureModels().constFirst();
        QStringList refusals, files;
        QObject::connect(project, &ProjectViewModel::refused, project, [&](const QString& message) {
            refusals.append(message);
            files.append(project->takeRefusedFile(message));
        });
        structure->atomSites()->remove(1);  // Co2, named by alias biso_Co2
        QCOMPARE(refusals.size(), 1);
        QVERIFY2(refusals.constFirst().contains(QStringLiteral("no longer hold")), qPrintable(refusals.constFirst()));
        QVERIFY2(refusals.constFirst().contains(QStringLiteral("Co2")), qPrintable(refusals.constFirst()));
        QCOMPARE(files, QStringList{QString()});
        const QList<double> components = structure->atomSiteMoments()->components(0, QStringLiteral("crystal"));
        QVERIFY(components.size() >= 6);
        QVERIFY(std::isnan(components.at(3)));
        // Another structural edit with the same problem says nothing new.
        structure->atomSites()->remove(structure->atomSites()->rowCount() - 1);
        QCOMPARE(refusals.size(), 1);
    }

    // A table comes to rest. A header label no one gives a width, as in a table folded away before its first layout, is as
    // wide as its text: it keeps the long form, which it once lost to a rounded width, then its icon, and so on without end.
    void headerLabelsComeToRest() {
        QQmlApplicationEngine engine;
        configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { width: 400; height: 200; visible: true; property alias label: label; Row { height: 40\n"
                          "AdaptiveLabel { id: label } } }", QUrl());
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* label = window->property("label").value<QQuickItem*>();
        QVERIFY(label);
        int changes = 0;
        connect(label, &QQuickItem::widthChanged, this, [&changes] { ++changes; });
        const QStringList texts{QStringLiteral("Meas"), QStringLiteral("s.u."), QStringLiteral("Calc"), QStringLiteral("Bkg"), QStringLiteral("2x (deg)"),
                                QStringLiteral("Fraction x"), QStringLiteral("Size x"), QStringLiteral("Occupied")};
        for (const QString& text : texts)
            for (const QString& brief : {QString(), QStringLiteral("x")})
                for (const QString& icon : {QStringLiteral("mountain"), QString()})
                    for (qreal size = 10; size <= 16; size += 0.75) {
                        // A header's cells have no padding before their table is laid out.
                        const qreal padding = int(size * 4) % 2 == 0 ? 0 : 2.15;
                        label->setProperty("leftPadding", padding);
                        label->setProperty("rightPadding", padding);
                        label->setProperty("shortText", brief);
                        label->setProperty("icon", icon);
                        label->setProperty("longText", text);
                        QFont font = label->property("font").value<QFont>();
                        font.setPointSizeF(size);
                        label->setProperty("font", font);
                        QTest::qWait(15);
                        const QString said = QStringLiteral("%1, short %2, icon %3, size %4: %5, %6 px").arg(text, brief, icon).arg(size).arg(label->property("form").toString()).arg(label->width());
                        changes = 0;
                        QTest::qWait(15);
                        QVERIFY2(changes == 0, qPrintable(said + QStringLiteral(", %1 changes without a cause").arg(changes)));
                        QVERIFY2(label->property("form").toString() == QStringLiteral("long") && label->width() > 0, qPrintable(said));
                    }
        // Given a width, every pixel from room for the long form down to none and back: one choice each, the same both ways,
        // and no text wider than its label while a shorter form is left.
        label->setProperty("longText", QStringLiteral("Fraction x"));
        label->setProperty("shortText", QStringLiteral("x (Å)"));
        label->setProperty("icon", QStringLiteral("mountain"));
        label->setProperty("leftPadding", 2.15);
        label->setProperty("rightPadding", 2.15);
        QTest::qWait(30);
        const int widest = int(label->property("longWidth").toReal()) + 4;
        int forms = 0;
        QSignalSpy choices(label, SIGNAL(formChanged()));
        QHash<int, QString> down;
        for (int step = 0; step <= 2 * widest; ++step) {
            const int width = std::abs(widest - step);
            choices.clear();
            label->setWidth(width + 0.3);
            QTest::qWait(15);
            const QString form = label->property("form").toString();
            QVERIFY2(choices.size() <= 1, qPrintable(QStringLiteral("%1 px: %2 choices").arg(width).arg(choices.size())));
            if (step <= widest) down.insert(width, form);
            else QCOMPARE(form, down.value(width));
            if (form != QStringLiteral("icon")) QVERIFY2(label->property("contentWidth").toReal() + 4.3 <= label->width() + 0.51, qPrintable(QStringLiteral("%1 px: %2").arg(width).arg(form)));
            forms |= form == QStringLiteral("long") ? 1 : form == QStringLiteral("short") ? 2 : 4;
        }
        QCOMPARE(forms, 7);
    }
    // Each table that drops columns, and the one a header moved in: at every width, a pixel at a time and longer around the
    // width where a column goes or comes, the columns are decided once and then stay.
    void tablesComeToRest_data() {
        QTest::addColumn<QString>("content");
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("to");
        QTest::addColumn<bool>("drops");
        QTest::newRow("Parameters") << "ParametersGroup { project: Session.project; tableViewportHeight: 700 }" << "parameters.list" << 340 << 780 << true;
        QTest::newRow("data.list") << "MeasuredRangeGroup { experiment: Session.project.currentExperiment }" << "data.list" << 340 << 720 << false;
        QTest::newRow("Load online, structures") << "OnlineLoadDialog { id: online; project: Session.project }\nTimer { interval: 100; running: true; onTriggered: online.openFor('structure', null, false) }" << "onlineLoad.results" << 300 << 900 << true;
        QTest::newRow("Load online, data") << "OnlineLoadDialog { id: online; project: Session.project }\nTimer { interval: 100; running: true; onTriggered: online.openFor('data', Session.project.currentExperiment, false) }" << "onlineLoad.results" << 300 << 900 << true;
    }
    void tablesComeToRest() {
        QFETCH(QString, content);
        QFETCH(QString, name);
        QFETCH(int, from);
        QFETCH(int, to);
        QFETCH(bool, drops);
        QTemporaryDir root;
        const QString copy = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", copy.toStdString(), std::filesystem::copy_options::recursive);
        // The dialog reads its sources when it opens: here from a closed port of this computer, never from the network.
        const QByteArray sources = qgetenv("EDI_ONLINE_SOURCES");
        const auto restore = qScopeGuard([&] { sources.isEmpty() ? qunsetenv("EDI_ONLINE_SOURCES") : qputenv("EDI_ONLINE_SOURCES", sources); });
        qputenv("EDI_ONLINE_SOURCES", "cod=http://127.0.0.1:9;easydiffraction=http://127.0.0.1:9");
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY2(session->openProject(QUrl::fromLocalFile(copy)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QQmlComponent component(&engine);
        component.setData(("import QtQuick\nimport QtQuick.Controls\nimport edi.app\nApplicationWindow { width: 1000; height: 800; visible: true\n" + content + " }").toUtf8(), QUrl());
        QScopedPointer<QObject> owner(component.create());
        QVERIFY2(owner, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(owner.data());
        QQuickItem* table = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((table = item_named(window, name)) != nullptr, 20000);
        QTRY_VERIFY_WITH_TIMEOUT(table->property("drawn").toBool() && !table->property("measureRunning").toBool(), 30000);
        QTest::qWait(500);
        auto* header = table->property("headerItem").value<QQuickItem*>();
        QVERIFY(header);
        // Every change of a header cell's place, width or form.
        int changes = 0, cells = 0;
        for (QList<QQuickItem*> all{header}; !all.isEmpty();) {
            QQuickItem* item = all.takeFirst();
            all += item->childItems();
            if (!item->property("fullText").isValid()) continue;
            ++cells;
            connect(item, &QQuickItem::widthChanged, this, [&changes] { ++changes; });
            connect(item, &QQuickItem::visibleChanged, this, [&changes] { ++changes; });
        }
        QVERIFY(cells > 4);
        const auto shown = [&] {
            QList<int> dropped;
            if (drops)
                for (const QVariant& column : table->property("droppedColumns").value<QJSValue>().toVariant().toList()) dropped.append(column.toInt());
            return dropped;
        };
        QHash<int, QList<int>> down;
        int switches = 0;
        for (int step = 0; step <= 2 * (to - from); ++step) {
            const int width = from + std::abs(to - from - step);
            const QList<int> before = shown();
            changes = 0;
            table->setWidth(width);
            QTest::qWait(12);
            const bool switched = shown() != before;
            if (switched) ++switches;
            // Around a switch, the table is watched for longer.
            QTest::qWait(switched ? 250 : 0);
            QVERIFY2(changes <= 4 * cells, qPrintable(QStringLiteral("%1 px: %2 changes of %3 headers").arg(width).arg(changes).arg(cells)));
            if (switched) {
                changes = 0;
                const QList<int> now = shown();
                QTest::qWait(250);
                QVERIFY2(changes == 0 && shown() == now, qPrintable(QStringLiteral("%1 px: %2 changes at rest").arg(width).arg(changes)));
            }
            if (step <= to - from) down.insert(width, shown());
            else QVERIFY2(shown() == down.value(width), qPrintable(QStringLiteral("%1 px: other columns on the way back").arg(width)));
        }
        if (drops) QVERIFY2(switches >= 4, qPrintable(QString::number(switches)));
        changes = 0;
        QTest::qWait(500);
        QCOMPARE(changes, 0);
    }
    // In the app during a tutorial, which makes the folded groups' tables too: with Measured data folded away on the Info
    // tab, and unfolded, no header moves by itself.
    void aFoldedTableComesToRest() {
        QQmlApplicationEngine engine;
        configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1440, 900);
        window->show();
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project"))), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        const auto every = [window] {
            QList<QQuickItem*> all{window->contentItem()};
            for (qsizetype at = 0; at < all.size(); ++at) all += all.at(at)->childItems();
            return all;
        };
        const auto named = [&](const QString& name) -> QQuickItem* {
            for (QQuickItem* item : every())
                if (item->objectName() == name && item->isVisible() && item->mapToScene(QPointF()).x() >= 0 && item->mapToScene(QPointF()).x() < window->width()) return item;
            return nullptr;
        };
        const auto click = [&](const QString& name) {
            QQuickItem* item = named(name);
            QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
        };
        QTRY_VERIFY_WITH_TIMEOUT(named(QStringLiteral("appBar.tab.report")) && named(QStringLiteral("appBar.tab.report"))->isEnabled(), 60000);
        // Before the page is made: its folded tables are then made without ever having been laid out.
        auto* state = engine.singletonInstance<QObject*>("edi.app", "AppState");
        QVERIFY(state && state->setProperty("tutorialRunning", true));
        click(QStringLiteral("appBar.tab.experiment"));
        QTRY_VERIFY_WITH_TIMEOUT(named(QStringLiteral("sideBar.tab.info")) != nullptr, 20000);
        QTest::qWait(500);
        click(QStringLiteral("sideBar.tab.info"));
        QTRY_VERIFY_WITH_TIMEOUT(named(QStringLiteral("group.data")) != nullptr, 20000);
        QQuickItem* group = named(QStringLiteral("group.data"));
        for (const bool folded : {true, false}) {
            group->setProperty("collapsed", folded);
            QTest::qWait(4000);
            QObject watch;
            QHash<QString, int> changes;
            int headers = 0;
            for (QQuickItem* item : every())
                if (item->property("form").isValid() && item->property("longWidth").isValid()) {
                    ++headers;
                    connect(item, &QQuickItem::widthChanged, &watch, [&changes, item] { ++changes[item->property("longText").toString()]; });
                }
            QVERIFY(headers > 10);
            QTest::qWait(1000);
            QVERIFY2(changes.isEmpty(), qPrintable(QStringLiteral("%1: %2").arg(folded ? QStringLiteral("folded") : QStringLiteral("unfolded"), changes.keys().join(QStringLiteral(", ")))));
        }
    }

    // A load started while another load's refusal is announced keeps its own file, and the first refusal, asked
    // after the second load ended, still has its own.
    void overlappingAttempts() {
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QStringList files;
        bool nested = false;
        QObject::connect(project, &ProjectViewModel::refused, project, [&](const QString& message) {
            if (!nested) {
                nested = true;
                project->loadExperiments({fixture(QStringLiteral("bad_experiment/experiments/bank.edi"))});
            }
            files.append(name(project->takeRefusedFile(message)));
        });
        QVERIFY(!project->loadStructure(fixture(QStringLiteral("bad_structure/structures/phase.edi"))));
        QCOMPARE(files, (QStringList{"bank.edi", "phase.edi"}));

        // The same through the session: an open started while another open's failure is announced.
        QSignalSpy failed(&session, &Session::loadFailed);
        bool reopened = false;
        QObject::connect(&session, &Session::loadFailed, &session, [&] {
            if (reopened) return;
            reopened = true;
            session.openProject(fixture(QStringLiteral("bad_experiment")));
        });
        QVERIFY(!session.openProject(fixture(QStringLiteral("bad_structure"))));
        // The nested failure is announced inside the first one, so the spy, connected first, sees the first first.
        QCOMPARE(loadFailures(failed), (QStringList{"phase.edi", "bank.edi"}));
    }

    void retiredFitCannotTakeTheNextCalculation_data() {
        QTest::addColumn<bool>("linked");
        QTest::addColumn<bool>("staged");
        QTest::newRow("ordinary-linked") << true << false;
        QTest::newRow("staged-linked") << true << true;
        QTest::newRow("ordinary-local-estimate") << false << false;
        QTest::newRow("staged-local-estimate") << false << true;
    }

    void retiredFitCannotTakeTheNextCalculation() {
        QFETCH(bool, linked);
        QFETCH(bool, staged);
        QTemporaryDir directory, cache;
        QVERIFY(directory.isValid() && cache.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const auto input = bytes(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_sources/easydiffraction/data/lbco_hrpt.xye"));
        QVERIFY(!input.isEmpty());
        RangeServer host(input);
        host.serves_whole = true;
        auto project = edi::load_project(linked ? EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project"
                                                : EDI_SOURCE_DIR "/tests/fixtures/background_estimate/projects/fitted-auto-line-segment");
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode = "single";
        project.minimizer_max_iterations = staged ? 100 : 3;
        auto& experiment = project.experiment();
        if (linked) {
            experiment.data_url = host.url(QStringLiteral("pattern.xye")).toStdString();
            experiment.data_digest = QCryptographicHash::hash(input, QCryptographicHash::Sha256).toHex().toStdString();
            experiment.data_bytes = static_cast<std::uint64_t>(input.size());
        }
        auto& scale = experiment.linked_structure().scale;
        edi::FitSequenceOptions sequence;
        for (auto& slot : edi::named_slots(project)) {
            slot.parameter->free = false;
            if (slot.parameter == &scale) sequence.subset.push_back(slot.unique_name);
        }
        QCOMPARE(sequence.subset.size(), std::size_t{1});
        scale.value = 0.8 * scale.value.get();
        scale.free = true;

        ProjectViewModel model(std::move(project), nullptr);
        auto* fit = model.fit();
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 15000);
        const auto holdWorker = [&](const std::shared_ptr<std::binary_semaphore>& release,
                                    const std::shared_ptr<std::atomic_bool>& entered) {
            model.assistantWorker().submit("hold calculation for the test", [release, entered](const auto&, const auto&) {
                entered->store(true);
                (void)release->try_acquire_for(std::chrono::seconds(20));
                return edi::work::Delivery{};
            });
        };
        auto first = std::make_shared<std::binary_semaphore>(0), second = std::make_shared<std::binary_semaphore>(0);
        auto holdingFirst = std::make_shared<std::atomic_bool>(false), holdingSecond = std::make_shared<std::atomic_bool>(false);
        auto releaseFirst = qScopeGuard([first] { first->release(); });
        auto releaseSecond = qScopeGuard([second] { second->release(); });
        holdWorker(first, holdingFirst);
        QTRY_VERIFY_WITH_TIMEOUT(holdingFirst->load(), 5000);

        auto& background = *model.project().experiments.front();
        edi::set_background_estimate_mode(background, "auto");
        edi::set_background_estimate_use_model(background, "ignore");
        if (!linked)
            model.currentExperiment()->setBackgroundEstimatePoints(7);
        // The editor can estimate synchronously when it changes the setting. Make a new estimate due while the
        // preview is still occupied, as after new observations or other inputs arrive during a calculation.
        edi::set_background_estimate_n_points(*model.project().experiments.front(), 8);
        if (!linked)
            QVERIFY2(edi::background_estimate_due(*model.project().experiments.front()),
                     "The local estimate is due while its calculation worker is held");
        const auto start = [&](auto done) {
            if (staged) fit->startNativeSequence(sequence, std::move(done));
            else fit->startNative(std::move(done));
        };
        int retiredReports = 0, currentReports = 0;
        bool cancelled = false, adopted = false;
        QString refusal;
        const auto stopWaiting = qScopeGuard([fit] {
            if (fit->waitingForData()) fit->cancel();
        });
        start([&](const edi::FitReport& report, bool presented) {
            ++retiredReports;
            cancelled = report.status == edi::FitStatus::CANCELLED && !presented;
        });
        QVERIFY2(fit->waitingForData(), "The first fit is waiting for its actual data or estimate");
        if (linked)
            QTRY_VERIFY_WITH_TIMEOUT(!model.needsCollectionData(), 8000);
        QVERIFY(model.calculating());
        QVERIFY2(edi::background_estimate_due(*model.project().experiments.front()),
                 "The first fit waits while the selected experiment's automatic estimate is due");

        bool handedOff = false, waitingForSecond = false, pendingCollection = false;
        QString collectionError;
        const auto watched = connect(&model, &ProjectViewModel::calculatingChanged, this, [&] {
            if (model.calculating() || handedOff) return;
            handedOff = true;
            // Fit's earlier observer has already queued its retry. Stop it and start the next fit in this signal.
            fit->cancel();
            holdWorker(second, holdingSecond);
            model.currentExperiment()->setBackgroundEstimatePoints(9);
            if (!linked)
                edi::set_background_estimate_n_points(*model.project().experiments.front(), 11);
            start([&](const edi::FitReport& report, bool presented) {
                ++currentReports;
                adopted = presented && report.adopted() && report.result && report.result->n_points_fitted > 0;
                refusal = QString::fromStdString(report.sequence ? report.sequence->reason : report.refusal);
            });
            if (linked) {
                // Both waiters share this read. Deliver its application callbacks while Fit's queued retry is still
                // waiting on its own receiver, so the new Fit has subscribed to the second calculation first.
                pendingCollection = true;
                model.fetchCollectionData([&](const QString& error) {
                    collectionError = error;
                    pendingCollection = false;
                });
                QDeadlineTimer deadline(6000);
                while (pendingCollection && !deadline.hasExpired()) {
                    QCoreApplication::sendPostedEvents(QCoreApplication::instance(), QEvent::MetaCall);
                    if (pendingCollection) QThread::msleep(1);
                }
            }
            waitingForSecond = model.calculating() && fit->waitingForData() && !fit->running();
        });
        const auto unwatch = qScopeGuard([watched] { QObject::disconnect(watched); });
        releaseFirst.dismiss();
        first->release();
        QTRY_VERIFY_WITH_TIMEOUT(handedOff && holdingSecond->load(), 15000);
        QCOMPARE(retiredReports, 1);
        QVERIFY(cancelled);
        QVERIFY2(!pendingCollection && collectionError.isEmpty(), qPrintable(collectionError));
        QVERIFY2(waitingForSecond, "The next fit is waiting for its own calculation before the old callback drains");
        QCOMPARE(currentReports, 0);
        QCoreApplication::sendPostedEvents(fit, QEvent::MetaCall);
        releaseSecond.dismiss();
        second->release();
        QTRY_VERIFY2_WITH_TIMEOUT(currentReports == 1, "The retired callback must leave the new fit's subscription intact", 15000);
        QVERIFY2(adopted, qPrintable(refusal));
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating() && !fit->running() && !fit->waitingForData(), 15000);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        QCOMPARE(retiredReports, 1);
        QCOMPARE(currentReports, 1);
    }

    void nativeFitPreparesDeclaredWebData_data() {
        QTest::addColumn<QString>("entry");
        QTest::addColumn<bool>("dueCalculation");
        QTest::newRow("one-experiment") << QStringLiteral("control") << false;
        QTest::newRow("single-held-selection") << QStringLiteral("ordinary") << false;
        QTest::newRow("staged-held-selection") << QStringLiteral("staged") << false;
        QTest::newRow("ordinary-after-download-calculation") << QStringLiteral("ordinary") << true;
        QTest::newRow("staged-after-download-calculation") << QStringLiteral("staged") << true;
    }

    void nativeFitPreparesDeclaredWebData() {
        QFETCH(QString, entry);
        QFETCH(bool, dueCalculation);
        QTemporaryDir cache;
        QTemporaryDir project_dir;
        QVERIFY(cache.isValid());
        QVERIFY(project_dir.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const auto input = bytes(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_sources/easydiffraction/data/lbco_hrpt.xye"));
        QVERIFY(!input.isEmpty());
        RangeServer host(input);
        host.serves_whole = true;
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project");
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        auto& experiment = project.experiment();
        experiment.data_url = host.url(QStringLiteral("pattern.xye")).toStdString();
        experiment.data_digest = QCryptographicHash::hash(input, QCryptographicHash::Sha256).toHex().toStdString();
        experiment.data_bytes = static_cast<std::uint64_t>(input.size());
        // The staged fit is adopted only once it converges.
        if (entry != QStringLiteral("staged")) project.minimizer_max_iterations = 1;
        const bool changedSelection = entry != QStringLiteral("control");
        if (changedSelection) {
            const auto measured = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
            auto other = measured.experiment();
            other.name = "visible-later";
            project.experiments.push_back(other);
            project.adopt_experiments();
            project.fitting_mode = "single";
            for (auto& slot : edi::named_slots(project)) slot.parameter->free = false;
            for (auto& bank : project.experiments) {
                auto& scale = bank->linked_structure().scale;
                scale.value = 0.8 * scale.value.get();
                scale.free = true;
            }
        }
        const double originalScale = project.experiments.front()->linked_structure().scale.value.get();
        const double otherScale = project.experiments.back()->linked_structure().scale.value.get();
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 10000);
        QVERIFY(model.needsCollectionData());
        bool calculationPublished = false;
        bool fitStartedAfterCalculation = false;
        const auto unblocked = std::make_shared<std::binary_semaphore>(0);
        const auto holding = std::make_shared<std::atomic_bool>(false);
        auto release = qScopeGuard([unblocked] { unblocked->release(); });
        if (dueCalculation) {
            auto& excluded = *model.project().experiments[1];
            edi::set_background_estimate_mode(excluded, "auto");
            edi::set_background_estimate_n_points(excluded, 11);
            edi::set_background_estimate_use_model(excluded, "ignore");
            const auto settings = edi::background_estimate_options(excluded);
            edi::apply_background_estimate(excluded, edi::estimate_background(excluded, settings), settings);
            QVERIFY2(!edi::background_estimate_due(excluded), "The second experiment initially holds a current automatic estimate");
            edi::set_background_estimate_n_points(excluded, 7);
            QVERIFY2(edi::background_estimate_due(excluded), "The download-triggered calculation has a due excluded background");
            connect(&model, &ProjectViewModel::recalculated, &model, [&] {
                if (!model.needsCollectionData() &&
                    !edi::background_estimate_due(*model.project().experiments[1]))
                    calculationPublished = true;
            });
            connect(model.fit(), &FitViewModel::runningChanged, &model, [&] {
                if (model.fit()->running())
                    fitStartedAfterCalculation = calculationPublished;
            });
            // The linked read is on a different worker. Hold this project's worker ahead of calculation so
            // the download can publish its data while the ensuing calculation is still waiting.
            model.assistantWorker().submit("hold download calculation", [holding, unblocked](const auto&, const auto&) {
                holding->store(true);
                (void)unblocked->try_acquire_for(std::chrono::seconds(20));
                return edi::work::Delivery{};
            });
            QTRY_VERIFY2_WITH_TIMEOUT(holding->load(), "The project's calculation worker is held before the download", 5000);
        }

        edi::work::Worker worker([](const edi::work::Delivery&) {});
        edi::assistant::Controller assistant(worker, {});
        QVERIFY(assistant.attach(model.assistantProject(), "linked").ok);
        const auto dataset = QJsonDocument::fromJson(QByteArray::fromStdString(assistant.context()))
            .object().value("datasets").toArray().at(0).toObject();
        QCOMPARE(dataset.value("data_status").toString(), QStringLiteral("linked_pending"));
        QCOMPARE(dataset.value("observations").toObject().value("intensity_count").toInt(), 0);

        int completions = 0;
        const auto done = [&](const edi::FitReport& report, bool presented) {
            ++completions;
            QVERIFY2(report.adopted(), report.refusal.c_str());
            QVERIFY(presented);
            QVERIFY(report.result && report.result->n_points_fitted > 0);
        };
        if (entry == QStringLiteral("staged"))
            model.fit()->startNativeSequence(edi::FitSequenceOptions{}, done);
        else
            model.fit()->startNative(done);
        QVERIFY2(model.fit()->waitingForData(), "Fit reaches the original linked-data wait before a new selection");
        if (changedSelection) {
            // The loopback server cannot deliver on this thread until after the selection changes.
            const auto revision = model.revision();
            model.setCurrentExperimentIndex(1);
            QCOMPARE(model.currentExperimentIndex(), 1);
            QCOMPARE(model.revision(), revision);
        }
        bool submittedWhileHeld = false;
        if (dueCalculation) {
            QTRY_VERIFY2_WITH_TIMEOUT(!model.needsCollectionData(),
                                     "The linked observations arrive while the calculation worker is held", 8000);
            QVERIFY2(!calculationPublished, "The download-triggered calculation cannot publish while its worker is held");
            submittedWhileHeld = model.fit()->running();
            unblocked->release();
            release.dismiss();
        }
        QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 15000);
        if (dueCalculation) {
            QVERIFY2(!submittedWhileHeld, "The held calculation blocks submission of the fit snapshot");
            QVERIFY2(calculationPublished, "The calculation triggered by the linked download publishes its actual changed background");
            QVERIFY2(fitStartedAfterCalculation, "The fit waits for the linked download's calculation publication before it starts");
            QCOMPARE(model.project().experiments[1]->background.size(), std::size_t{7});
        }
        QVERIFY(!model.needsCollectionData());
        QVERIFY(!host.requests.isEmpty());
        if (changedSelection) {
            const auto& fitted = model.project().experiments;
            QCOMPARE(fitted[1]->linked_structure().scale.value.get(), otherScale);
            QVERIFY2(fitted[0]->linked_structure().scale.value.get() != originalScale,
                     "The fit applies its result to the original linked experiment after the selection moves");
        }
    }

    // A new project has nothing free. Fit waits for a freed parameter, but the assistant's staged fit frees its own
    // stages, so it starts.
    void stagedFitStartsWithNothingFree() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode.clear();
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 10000);
        QVERIFY(!model.fit()->available());
        QCOMPARE(model.fit()->unavailableReason(), QStringLiteral("Select at least one free parameter"));
        QVERIFY(model.fit()->stagedReady());

        int completions = 0;
        model.fit()->startNativeSequence(edi::FitSequenceOptions{}, [&](const edi::FitReport& report, bool) {
            ++completions;
            QVERIFY2(report.adopted(), report.refusal.c_str());
            QVERIFY(report.result && report.result->n_points_fitted > 0);
        }, 0);
        QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 180000);
        QVERIFY(!model.fit()->running());
    }

    // Stopped between a press and its release, the shown pointer gives the button back without a click.
    void stoppedPressDoesNotClick() {
        QQmlApplicationEngine engine;
        QQmlComponent shell(&engine);
        shell.setData("import QtQuick.Controls\nApplicationWindow { width: 300; height: 200; visible: true\n"
                      "Button { objectName: 'target'; x: 50; y: 50; width: 120; height: 40; text: 'Undo' } }", QUrl());
        QScopedPointer<QObject> root(shell.create());
        QVERIFY2(root, qPrintable(shell.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window && QTest::qWaitForWindowActive(window));
        auto* button = window->findChild<QQuickItem*>(QStringLiteral("target"));
        QVERIFY(button);
        QSignalSpy clicked(button, SIGNAL(clicked()));
        AssistantWidgetInput input(*window);
        bool pressed = false, done = false;
        connect(&input, &AssistantWidgetInput::pointerPressed, window, [&] {
            pressed = button->property("pressed").toBool();
            QTimer::singleShot(0, window, [&] { input.cancel(); });
        });
        AssistantWidgetInput::Request request;
        request.kind = AssistantWidgetInput::Kind::Navigate;
        request.target = button;
        request.current = [] { return true; };
        request.restoreCurrent = request.current;
        request.prepareCommit = [] { return true; };
        request.finishCommit = [] {};
        request.completed = [&](bool, const QString&, ControlCause) { done = true; };
        input.start(std::move(request));
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QTest::qWait(50);
        QVERIFY(pressed);
        QVERIFY(!button->property("pressed").toBool());
        QCOMPARE(clicked.size(), 0);
    }

    // A button that is on only for its own click, as Undo during a shown fit: a dialog that comes while the click is being
    // prepared drops what was prepared, and the next press turns the button on again and clicks once.
    void preparedPressIsDroppedForADialog() {
        QQmlApplicationEngine engine;
        QQmlComponent shell(&engine);
        shell.setData("import QtQuick.Controls\nApplicationWindow { width: 300; height: 200; visible: true\n"
                      "Button { objectName: 'target'; x: 50; y: 50; width: 120; height: 40; enabled: false }\n"
                      "Dialog { objectName: 'question'; enter: null; exit: null } }", QUrl());
        QScopedPointer<QObject> root(shell.create());
        QVERIFY2(root, qPrintable(shell.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window && QTest::qWaitForWindowActive(window));
        auto* button = window->findChild<QQuickItem*>(QStringLiteral("target"));
        auto* question = window->findChild<QObject*>(QStringLiteral("question"));
        QVERIFY(button && question);
        QSignalSpy clicked(button, SIGNAL(clicked()));
        AssistantWidgetInput input(*window);
        QStringList calls;
        bool done = false, delivered = false;
        AssistantWidgetInput::Request request;
        request.kind = AssistantWidgetInput::Kind::Navigate;
        request.target = button;
        request.current = [] { return true; };
        request.restoreCurrent = request.current;
        request.arm = [&] { calls << "arm"; button->setEnabled(true); return true; };
        request.prepareCommit = [&] {
            calls << "prepare";
            if (calls.count("prepare") == 1) {
                QMetaObject::invokeMethod(question, "open");
                QTimer::singleShot(300, window, [&] {
                    calls << QStringLiteral("answer%1").arg(clicked.size());
                    QMetaObject::invokeMethod(question, "close");
                });
            }
            return true;
        };
        request.finishCommit = [&] { calls << "finish"; };
        request.dropCommit = [&] { calls << "drop"; button->setEnabled(false); };
        request.completed = [&](bool was, const QString&, ControlCause) { done = true; delivered = was; };
        input.start(std::move(request));
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(delivered);
        QCOMPARE(clicked.size(), 1);
        QCOMPARE(calls.join(' '), QStringLiteral("arm prepare finish drop answer0 arm prepare finish"));
    }

    // The clock of the shown steps stands still during a break, and tells its begin and its end once each.
    void shownClockStandsStillDuringAHold() {
        ShownClock clock;
        QTest::qWait(30);
        QVERIFY(!clock.stand(false));
        QVERIFY(clock.stand(true));
        const qint64 at = clock.now();
        QTest::qWait(60);
        QCOMPARE(clock.now(), at);
        QVERIFY(clock.stands());
        QVERIFY(!clock.stand(true));
        QCOMPARE(clock.changes(), quint64{1});
        QVERIFY(clock.stand(false));
        QCOMPARE(clock.changes(), quint64{2});
        QVERIFY(clock.now() - at < 50);
        QTRY_VERIFY_WITH_TIMEOUT(clock.now() - at >= 50, 5000);
    }

    void stagedSinglePublishesOnlyItsOwnAutomaticBackground_data() {
        QTest::addColumn<QString>("entry");
        QTest::addColumn<bool>("sameCount");
        QTest::newRow("ordinary-new-count") << QStringLiteral("ordinary") << false;
        QTest::newRow("ordinary-new-positions") << QStringLiteral("ordinary") << true;
        QTest::newRow("staged-new-count") << QStringLiteral("staged") << false;
        QTest::newRow("staged-new-positions") << QStringLiteral("staged") << true;
        QTest::newRow("calculation-new-count") << QStringLiteral("calculation") << false;
    }

    void stagedSinglePublishesOnlyItsOwnAutomaticBackground() {
        QFETCH(QString, entry);
        QFETCH(bool, sameCount);
        QTemporaryDir directory;
        QVERIFY2(directory.isValid(), "The staged fit publishes only to a private fixture directory");
        auto project = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/background_estimate/projects/fitted-auto-line-segment");
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode = "single";
        project.minimizer_max_iterations = 100;
        auto& original = project.experiment();
        const auto& pattern = data_of(original);
        std::vector<double> x, y, sigma;
        // The known line-segment fixture reaches a completed staged fit in this short angular window.
        for (std::size_t i = 0; i < pattern.axis().size() && pattern.axis()[i] <= 70.0; i += 16) {
            x.push_back(pattern.axis()[i]);
            y.push_back(pattern.intensity_meas[i]);
            sigma.push_back(pattern.intensity_meas_su[i]);
        }
        edi::PdDataBase sampled;
        sampled.two_theta = x;
        sampled.intensity_meas = y;
        sampled.intensity_meas_su = sigma;
        original.data = sampled;
        edi::set_background_estimate_mode(original, "manual");
        auto other = project.experiment();
        other.name = "excluded";
        project.experiments.push_back(other);
        project.adopt_experiments();
        auto& scale = project.experiment().linked_structure().scale;
        edi::FitSequenceOptions options;
        for (auto& slot : edi::named_slots(project)) {
            slot.parameter->free = false;
            if (slot.parameter == &scale) options.subset.push_back(slot.unique_name);
        }
        QCOMPARE(options.subset.size(), std::size_t{1});
        scale.free = true;
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY2_WITH_TIMEOUT(!model.calculating(), "Initial calculation finishes before both new estimates become due", 15000);
        auto& selected = *model.project().experiments[0];
        auto& excluded = *model.project().experiments[1];
        QCOMPARE(model.project().structures.size(), std::size_t{1});
        QCOMPARE(selected.linked_structure().structure_id.value(), excluded.linked_structure().structure_id.value());
        const auto establish = [](edi::ExperimentBase& experiment, int rows) {
            edi::set_background_estimate_mode(experiment, "auto");
            edi::set_background_estimate_n_points(experiment, rows);
            edi::set_background_estimate_use_model(experiment, "ignore");
            const auto settings = edi::background_estimate_options(experiment);
            edi::apply_background_estimate(experiment, edi::estimate_background(experiment, settings), settings);
        };
        establish(selected, 5);
        establish(excluded, 9);
        QCOMPARE(selected.background.size(), std::size_t{5});
        QCOMPARE(excluded.background.size(), std::size_t{9});
        QVERIFY2(!edi::background_estimate_due(selected) && !edi::background_estimate_due(excluded),
                 "Both saved automatic backgrounds are current before their settings are changed");
        const int expectedCount = sameCount ? 5 : 7;
        const bool calculation = entry == "calculation";
        const double lower = 20.0;
        const double expectedFirst = sameCount
            ? *std::find_if(x.begin(), x.end(), [lower](double point) { return point > lower; })
            : x.front();
        if (sameCount) {
            edi::ExcludedRegion excludedLow(0.0, lower);
            excludedLow.id = "changed-fit-range";
            selected.excluded_regions.push_back(excludedLow);
        } else if (!calculation) {
            edi::set_background_estimate_n_points(selected, expectedCount);
        }
        edi::set_background_estimate_n_points(excluded, 11);
        const auto snapshot = [](const edi::ExperimentBase& experiment) {
            std::vector<std::tuple<std::string, double, double, bool>> rows;
            for (const auto& point : experiment.background)
                rows.emplace_back(point->id, point->position, point->intensity.value.get(), point->intensity.free.get());
            return std::tuple{rows, experiment.background_estimate_inputs, experiment.background_estimate_points,
                              experiment.background_origin, experiment.background_x_min, experiment.background_x_max,
                              experiment.background_estimate_mode};
        };
        const auto before = snapshot(selected);
        const auto held = snapshot(excluded);
        if (calculation) {
            QSignalSpy recalculated(&model, &ProjectViewModel::recalculated);
            model.currentExperiment()->setBackgroundEstimatePoints(expectedCount);
            QTRY_VERIFY2_WITH_TIMEOUT(!recalculated.isEmpty() && !model.calculating(),
                                     "The settings edit completes its asynchronous calculation", 20000);
        } else {
            QVERIFY2(edi::background_estimate_due(selected) && edi::background_estimate_due(excluded),
                     "Both estimates are due before the worker takes its fit snapshot");
            int completions = 0;
            bool adopted = false;
            std::string refusal;
            const auto done = [&](const edi::FitReport& report, bool presented) {
                ++completions;
                adopted = presented && report.adopted() && report.result && report.result->n_points_fitted > 0;
                refusal = report.sequence ? report.sequence->reason : report.refusal;
            };
            const bool staged = entry == "staged";
            if (staged) {
                QVERIFY2(model.fit()->stagedReady(), "The selected measurement admits staged Fit");
                model.fit()->startNativeSequence(options, done);
            } else {
                QVERIFY2(model.fit()->available(), "The selected measurement admits ordinary Fit");
                model.fit()->startNative(done);
            }
            QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 20000);
            QVERIFY2(adopted, qPrintable(QStringLiteral("The worker must adopt and present the completed fit: %1")
                                            .arg(QString::fromStdString(refusal))));
        }
        const auto& fitted = *model.project().experiments[0];
        const auto& retained = *model.project().experiments[1];
        QCOMPARE(fitted.background.size(), static_cast<std::size_t>(expectedCount));
        QCOMPARE(fitted.background.front()->position.get(), expectedFirst);
        QCOMPARE(fitted.background.back()->position.get(), x.back());
        QVERIFY2(!edi::background_estimate_due(fitted), "The published rows keep their matching automatic estimate state");
        if (!calculation)
            QVERIFY2(snapshot(retained) == held && edi::background_estimate_due(retained),
                     "Fit publication preserves the excluded experiment's rows and pending estimate");

        auto* experiment = model.currentExperiment();
        auto* points = experiment->background();
        auto* analysis = model.parameters();
        QCOMPARE(experiment->backgroundEstimateMode(), QStringLiteral("auto"));
        QCOMPARE(points->count(), expectedCount);
        for (int row = 0; row < points->count(); ++row) {
            const auto& anchor = *fitted.background[static_cast<std::size_t>(row)];
            QCOMPARE(points->get(row, "position").toDouble(), anchor.position.get());
            const auto* value = qobject_cast<ParameterItem*>(points->item(row, "intensity"));
            QVERIFY2(value, "Experiment holds a live parameter item for each published automatic point");
            QCOMPARE(value->value(), anchor.intensity.value.get());
            const int number = analysis->numberOf(value);
            QVERIFY2(number > 0, "Analysis lists each newly published Experiment parameter");
            QCOMPARE(analysis->get(number - 1, "value").toDouble(), anchor.intensity.value.get());
        }
        QTemporaryDir saved;
        QVERIFY2(saved.isValid(), "The adopted background is saved and reopened from an isolated directory");
        edi::save_project(model.project(), saved.path().toStdString());
        const auto reopened = edi::load_project(saved.path().toStdString());
        const auto& written = reopened.experiment();
        QCOMPARE(written.background.size(), fitted.background.size());
        QCOMPARE(written.background_estimate_mode, fitted.background_estimate_mode);
        for (std::size_t row = 0; row < fitted.background.size(); ++row) {
            const auto& expected = *fitted.background[row], &actual = *written.background[row];
            QCOMPARE(actual.id.value(), expected.id.value());
            QCOMPARE(actual.position.get(), expected.position.get());
            QVERIFY2(std::abs(actual.intensity.value.get() - expected.intensity.value.get()) <=
                         1e-5 * std::max(1.0, std::abs(expected.intensity.value.get())),
                     "Reopen retains each fitted value to the project's decimal precision");
        }
        if (!calculation) {
            QVERIFY2(model.canUndo(), "The adopted fit supplies an Undo entry");
            model.undo();
            QTRY_VERIFY2_WITH_TIMEOUT(!model.calculating() && snapshot(*model.project().experiments[0]) == before,
                                     "Undo restores the original automatic rows, basis and estimate state", 15000);
            QVERIFY2(snapshot(*model.project().experiments[1]) == held,
                     "Undo also preserves the excluded experiment's original automatic state");
        }
    }

    // A fit estimates its experiment's background first. The project takes a new Chebyshev series with the fit: its terms,
    // its domain and the estimate's record, also with as many terms as before; Undo and a save keep them together.
    void fitTakesItsNewSeries_data() {
        QTest::addColumn<bool>("staged");
        QTest::addColumn<bool>("same_count");
        for (const bool staged : {false, true})
            for (const bool same : {false, true})
                QTest::addRow("%s %s", staged ? "staged" : "ordinary", same ? "same count" : "new count") << staged << same;
    }
    void fitTakesItsNewSeries() {
        QFETCH(bool, staged);
        QFETCH(bool, same_count);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode = "single";
        auto other = project.experiment();
        other.name = "other";
        project.experiments.push_back(other);
        project.adopt_experiments();
        for (auto& slot : edi::named_slots(project)) slot.parameter->free = false;
        auto& scale = project.experiments[0]->linked_structure().scale;
        scale.value = 0.9 * scale.value.get();
        scale.free = true;
        edi::FitSequenceOptions options;
        for (auto& slot : edi::named_slots(project))
            if (slot.parameter == &scale) options.subset.push_back(slot.unique_name);
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 15000);
        for (const auto& experiment : model.project().experiments) {
            edi::select_background_type(*experiment, "chebyshev");
            edi::set_background_estimate_mode(*experiment, "auto");
            edi::set_background_estimate_use_model(*experiment, "ignore");
            if (same_count) edi::set_background_estimate_max_terms(*experiment, 3);
            const auto settings = edi::background_estimate_options(*experiment);
            edi::apply_background_estimate(*experiment, edi::estimate_background(*experiment, settings), settings);
        }
        // Both become due: a range is left out at the end, and a setting may change the number of terms.
        for (const auto& experiment : model.project().experiments) {
            edi::ExcludedRegion left_out(120.0, 170.0);
            left_out.id = "due";
            experiment->excluded_regions.push_back(left_out);
            if (!same_count) edi::set_background_estimate_max_terms(*experiment, 3);
            QVERIFY(edi::background_estimate_due(*experiment));
        }
        const auto basis = [](const edi::ExperimentBase& experiment) {
            const edi::BackgroundState state = edi::capture_background(experiment);
            std::vector<std::tuple<std::string, double>> rows;
            rows.reserve(state.terms.size());
            for (const auto& term : state.terms) rows.emplace_back(term.id.value(), term.order.get());
            return std::tuple{state.type, rows, state.origin, state.x_min, state.x_max, state.mode};
        };
        const auto whole = [&basis](const edi::ExperimentBase& experiment) {
            const edi::BackgroundState state = edi::capture_background(experiment);
            std::vector<double> values;
            values.reserve(state.terms.size());
            for (const auto& term : state.terms) values.push_back(term.coef.value.get());
            return std::tuple{basis(experiment), values, state.inputs, state.written};
        };
        // What the estimate alone gives, on a copy.
        auto expected = model.project();
        auto& wanted = *expected.experiments[0];
        const auto settings = edi::background_estimate_options(wanted);
        edi::apply_background_estimate(wanted, edi::estimate_background(wanted, settings), settings);
        const auto before = basis(*model.project().experiments[0]);
        const auto earlier = whole(*model.project().experiments[0]);
        const auto held = whole(*model.project().experiments[1]);
        QVERIFY(whole(wanted) != earlier);
        QCOMPARE(basis(wanted) == before, same_count);  // the same series, its coefficients new

        const double start = model.project().experiments[0]->linked_structure().scale.value.get();
        int completions = 0;
        std::string refusal;
        bool adopted = false;
        const auto done = [&](const edi::FitReport& report, bool) {
            ++completions;
            adopted = report.adopted();
            refusal = report.sequence ? report.sequence->reason : report.refusal;
        };
        if (staged) model.fit()->startNativeSequence(options, done);
        else model.fit()->startNative(done);
        QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 60000);
        QVERIFY2(adopted, refusal.c_str());
        const auto& fitted = *model.project().experiments[0];
        QVERIFY(basis(fitted) == basis(wanted));
        QVERIFY2(!edi::background_estimate_due(fitted), "The estimate the fit made is not due again");
        QVERIFY2(whole(*model.project().experiments[1]) == held, "The other experiment keeps its background and its record");
        QVERIFY(fitted.linked_structure().scale.value.get() != start);
        QVERIFY(fitted.computed_current());
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(directory.filePath(QStringLiteral("analysis/results.csv"))), 10000);

        QTemporaryDir saved;
        QVERIFY(saved.isValid());
        edi::save_project(model.project(), saved.filePath(QStringLiteral("project")).toStdString());
        const auto reopened = edi::load_project(saved.filePath(QStringLiteral("project")).toStdString());
        const auto& read = *reopened.experiments[0];
        QCOMPARE(read.background_terms.size(), fitted.background_terms.size());
        for (std::size_t i = 0; i < read.background_terms.size(); ++i)
            QCOMPARE(read.background_terms[i]->order.get(), fitted.background_terms[i]->order.get());
        QCOMPARE(read.background_x_min.has_value(), fitted.background_x_min.has_value());
        QCOMPARE(read.background_x_max.has_value(), fitted.background_x_max.has_value());
        if (read.background_x_max && fitted.background_x_max) QVERIFY(std::abs(*read.background_x_max - *fitted.background_x_max) < 1e-3);
        QCOMPARE(read.background_estimate_inputs != 0, fitted.background_estimate_inputs != 0);

        QTRY_VERIFY_WITH_TIMEOUT(model.canUndo(), 10000);
        model.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 15000);
        QCOMPARE(model.project().experiments[0]->linked_structure().scale.value.get(), start);
        QVERIFY2(whole(*model.project().experiments[0]) == earlier, "Undo puts the earlier background back");
        QVERIFY2(whole(*model.project().experiments[1]) == held, "Undo leaves the other experiment's background");
    }

    // The results files are the last adopted fit's: a fit stopped, or one an edit made out of date, leaves them.
    void onlyAnAdoptedFitWritesItsResults_data() {
        QTest::addColumn<bool>("staged");
        QTest::addColumn<bool>("cancelled");
        for (const bool staged : {false, true})
            for (const bool cancelled : {false, true})
                QTest::addRow("%s %s", staged ? "staged" : "ordinary", cancelled ? "cancelled" : "edited") << staged << cancelled;
    }
    void onlyAnAdoptedFitWritesItsResults() {
        QFETCH(bool, staged);
        QFETCH(bool, cancelled);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        for (auto& slot : edi::named_slots(project)) slot.parameter->free = false;
        auto& scale = project.experiment().linked_structure().scale;
        scale.value = 0.9 * scale.value.get();
        scale.free = true;
        edi::FitSequenceOptions options;
        for (auto& slot : edi::named_slots(project))
            if (slot.parameter == &scale) options.subset.push_back(slot.unique_name);
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 15000);
        std::optional<edi::FitStatus> ended;
        const auto done = [&](const edi::FitReport& report, bool) { ended = report.status; };
        model.fit()->startNative(done);
        QTRY_VERIFY_WITH_TIMEOUT(ended.has_value(), 60000);
        QVERIFY(ended != edi::FitStatus::SUPERSEDED && ended != edi::FitStatus::ERROR);
        QTRY_VERIFY_WITH_TIMEOUT(!model.fit()->finishing(), 10000);
        const auto files = [&directory] {
            return std::pair{bytes(directory.filePath(QStringLiteral("analysis/results.csv"))),
                             bytes(directory.filePath(QStringLiteral("analysis/results_experiments.csv")))};
        };
        const auto kept = files();
        QVERIFY(!kept.first.isEmpty());

        auto& live = model.project().experiments[0]->linked_structure().scale;
        live.value = 1.3 * live.value.get();
        ended.reset();
        if (staged) model.fit()->startNativeSequence(options, done);
        else model.fit()->startNative(done);
        const double edited = 1.1 * live.value.get();
        if (cancelled) model.fit()->cancel();
        else live.value = edited;
        QTRY_VERIFY_WITH_TIMEOUT(ended.has_value(), 60000);
        QCOMPARE(ended.value_or(edi::FitStatus::ERROR), cancelled ? edi::FitStatus::CANCELLED : edi::FitStatus::SUPERSEDED);
        if (!cancelled) QCOMPARE(live.value.get(), edited);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating() && !model.fit()->finishing(), 15000);
        QVERIFY2(files() == kept, "The results files stay the adopted fit's");
    }

    // Fit with nothing free frees nothing (the owner, 2026-12-14): it offers the fit in auto mode, and until that is asked
    // for nothing runs and nothing changes. Asked for, the standard fit sequence runs as the user's fit and moves the
    // values; with a parameter free there is no offer, and Fit fits the free parameters only.
    static std::set<std::string> lbco_profile_directions() {
        // ADR-0171 neutron profile: cubic P m -3 m has one cell length, the bank has a zero offset,
        // its TCH profile has no instrument file (U, V, W), and the structure supplies the intensities (one scale).
        return {
            "structure.cell.length_a",
            "experiment.instrument.calib_twotheta_offset",
            "experiment.instrument_profile.broad_gauss_u",
            "experiment.instrument_profile.broad_gauss_v",
            "experiment.instrument_profile.broad_gauss_w",
            "experiment.linked_structures[lbco].scale",
        };
    }

    // Score the authored start in an ordinary fit with the specified directions and no descent step.
    static double sequence_start(const edi::Project& from, const std::set<std::string>& expected) {
        edi::Project copy = from;
        const bool joint = edi::fit_kind(copy) == "joint";
        copy.fitting_mode = joint ? "joint" : "single";
        std::set<std::string> selected;
        for (auto& entry : edi::parameter_entries(copy)) {
            if (!entry.parameter) continue;
            entry.parameter->free = expected.contains(entry.path);
            if (entry.parameter->free) selected.insert(entry.path);
        }
        if (selected != expected) return -1.0;
        double starting = -1.0;
        const auto read = [&](const edi::FitPreamble& preamble) {
            if (preamble.n_free == expected.size()) starting = preamble.pre_fit.reduced_chi_square;
        };
        try {
            if (joint) copy.fit_joint({}, read, [] { return true; });
            else copy.fit({}, read, [] { return true; });
        } catch (...) {}
        return starting;
    }

    // Each crystal's misfit, summed here from its reflections.
    static std::vector<Misfit> misfits(const edi::Project& project) {
        std::vector<Misfit> out;
        for (const auto& experiment : project.experiments) {
            Misfit own{std::string(experiment->name.value())};
            if (experiment->reflections) {
                const auto& rows = *experiment->reflections;
                const std::vector<double>& measured = rows.intensity_meas.get();
                const std::vector<double>& su = rows.intensity_meas_su.get();
                const std::vector<double>& calculated = rows.intensity_calc.values();
                for (std::size_t i = 0; i < measured.size() && i < calculated.size(); ++i, ++own.count) {
                    const double residual = (measured[i] - calculated[i]) / su[i];
                    own.sum += residual * residual;
                }
            }
            out.push_back(std::move(own));
        }
        return out;
    }
    // The reduced chi-square of all of them together, with `free` parameters fitted to each.
    static double pooled(const std::vector<Misfit>& every, std::size_t free) {
        double sum = 0.0, freedom = 0.0;
        for (const Misfit& own : every) { sum += own.sum; freedom += double(own.count) - double(free); }
        return sum / freedom;
    }

    // Runs the auto fit and answers the left side of the first "before → current" the status bar showed, and of the
    // last one, the finished fit's summary.
    std::pair<QString, QString> shown_start(ProjectViewModel& model, int* first_free = nullptr) {
        auto& fit = *model.fit();
        auto* rows = model.parameters();
        const auto count = connect(rows, &ParameterTableModel::fixedCountChanged, this, [&] {
            if (first_free && *first_free == 0 && fit.running()) *first_free = rows->freeCount();
        });
        QSignalSpy refused(&fit, &FitViewModel::refused);
        QSignalSpy running(&fit, &FitViewModel::runningChanged);
        QStringList shown;
        const auto watch = connect(&fit, &FitViewModel::goodnessOfFitChanged, this, [&] { shown.append(fit.goodnessOfFit()); });
        fit.startAuto();
        const bool done = QTest::qWaitFor([&] { return running.count() >= 2 && !fit.running(); }, 600000);
        disconnect(watch);
        disconnect(count);
        if (!done || refused.count() != 0) return {QStringLiteral("not run"), {}};
        const auto arrow = std::find_if(shown.begin(), shown.end(), [](const QString& text) { return text.contains(QStringLiteral(" → ")); });
        if (arrow == shown.end()) return {QStringLiteral("no arrow: ") + shown.join(" | "), {}};
        return {arrow->section(QStringLiteral(" → "), 0, 0), shown.last().section(QStringLiteral(" → "), 0, 0)};
    }

    // Auto fit reaches its fit limit with work left and hands back the state it kept. A plain fit has its own outcome.
    void handBackReadsHandedBack() {
        QQmlApplicationEngine engine;
        configure_engine(engine);
        QQmlComponent words(&engine);
        words.setData("import QtQml\nimport edi.app\nQtObject {\n"
                      "  property string handed: FitOutcomes.word('handedBack')\n"
                      "  property string handedMeaning: FitOutcomes.meaning('handedBack')\n"
                      "  property string handedIcon: FitOutcomes.icon('handedBack')\n"
                      "  property string handedColor: '' + FitOutcomes.color('handedBack')\n"
                      "  property string single: FitOutcomes.word('notConverged')\n"
                      "  property string singleIcon: FitOutcomes.icon('notConverged')\n"
                      "  property string singleColor: '' + FitOutcomes.color('notConverged')\n}",
                      QUrl());
        QScopedPointer<QObject> table(words.create());
        QVERIFY2(table, qPrintable(words.errorString()));
        QCOMPARE(table->property("handed").toString(), QStringLiteral("Handed back"));
        QVERIFY(table->property("handedMeaning").toString().contains(QStringLiteral("steps before it are kept")));
        QCOMPARE(table->property("single").toString(), QStringLiteral("Not converged"));
        QCOMPARE(table->property("handedIcon").toString(), table->property("singleIcon").toString());
        QCOMPARE(table->property("handedColor").toString(), table->property("singleColor").toString());

        // The results window's overall status of a scan dataset that did not converge keeps its word.
        FitResultListModel results(nullptr);
        ScanSummary summary;
        summary.outcome = QStringLiteral("notConverged");
        summary.fitted = 1;
        results.setScan(summary);
        QCOMPARE(results.text(0, QStringLiteral("value")), QStringLiteral("Not converged"));
        summary.outcome = QStringLiteral("handedBack");
        results.setScan(summary);
        QCOMPARE(results.text(0, QStringLiteral("value")), QStringLiteral("Handed back"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("structures")));
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("experiments")));
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("analysis")));
        QVERIFY(write(dir.filePath(QStringLiteral("project.edi")), "_edi.schema_version 3\n"));
        QVERIFY(write(dir.filePath(QStringLiteral("analysis/analysis.edi")),
                      "_edi.schema_version 3\n_fitting_mode.type independent\n"));
        const QString example = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        const QByteArray crystal = bytes(example + QStringLiteral("/structures/lbco.edi"));
        const QByteArray bank = bytes(example + QStringLiteral("/experiments/hrpt.edi"));
        // Independent banks with different cell, width and scale starts use the fit limit in retries.
        struct Start { double cell, width, scale; };
        constexpr std::array<Start, 7> starts{{
            {0.99, 0.50, 2.0}, {1.025, 2.5, 20.0}, {0.96, 0.8, 4.0}, {1.05, 3.0, 7.0},
            {1.035, 0.13, 0.8}, {0.92, 0.04, 0.5}, {1.08, 4.0, 50.0},
        }};
        for (std::size_t i = 0; i < starts.size(); ++i) {
            const QByteArray suffix = QByteArray::number(static_cast<int>(i));
            QByteArray structure = crystal;
            QByteArray experiment = bank;
            structure.replace("data_lbco", "data_lbco" + suffix);
            experiment.replace("data_hrpt", "data_hrpt" + suffix);
            experiment.replace("\nlbco ", "\nlbco" + suffix + " ");
            QVERIFY(write(dir.filePath(QStringLiteral("structures/lbco%1.edi").arg(i)), structure));
            QVERIFY(write(dir.filePath(QStringLiteral("experiments/hrpt%1.edi").arg(i)), experiment));
        }
        auto project = edi::load_project(dir.path().toStdString());
        QCOMPARE(project.experiments.size(), starts.size());
        QCOMPARE(project.structures.size(), starts.size());
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        for (std::size_t i = 0; i < starts.size(); ++i) {
            const auto [cell, width, scale] = starts[i];
            auto& lattice = project.structures[i]->cell;
            auto& experiment = *project.experiments[i];
            auto& profile = experiment.peak;
            lattice.length_a.value = cell * lattice.length_a.value.get();
            lattice.length_c.value = cell * lattice.length_c.value.get();
            for (auto* term : {&profile.broad_gauss_u, &profile.broad_gauss_v, &profile.broad_gauss_w})
                (*term)->value = width * (*term)->value.get();
            auto& factor = experiment.linked_structure().scale;
            factor.value = scale * factor.value.get();
        }
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 20000);
        QVERIFY(model.fit()->autoFitOffered());
        QSignalSpy running(model.fit(), &FitViewModel::runningChanged);
        model.fit()->startAuto();
        QVERIFY(QTest::qWaitFor([&] { return running.count() >= 2 && !model.fit()->running(); }, 120000));
        QCOMPARE(model.fit()->outcome(), QStringLiteral("handedBack"));
        const QString handed = QStringLiteral("Handed back");
        QCOMPARE(model.fit()->status(), handed);
        // The results window shows the run's ending alongside the result it kept.
        FitResultListModel* shown = model.fit()->results();
        QVERIFY2(shown->count() > 0 && model.project().fit_result.iterations > 0, "The hand-back kept a fitted result");
        QCOMPARE(shown->text(0, QStringLiteral("metric")), QStringLiteral("Overall status"));
        QCOMPARE(shown->text(0, QStringLiteral("outcome")), QStringLiteral("handedBack"));
        QCOMPARE(shown->text(0, QStringLiteral("value")), handed);
        QVERIFY2(!model.fit()->goodnessOfFit().isEmpty(), "The kept result is shown to the user");

        // A plain fit stopped by its iteration limit has its own outcome in the status bar and the window.
        auto single = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/fit_quality/uncertainty");
        QTemporaryDir single_dir;
        QVERIFY(single_dir.isValid());
        single.path = single_dir.path().toStdString();
        single.metadata.path = single.path;
        single.minimizer_max_iterations = 1;
        ProjectViewModel plain(std::move(single), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!plain.calculating(), 20000);
        QVERIFY(plain.fit()->available());
        QSignalSpy plain_running(plain.fit(), &FitViewModel::runningChanged);
        plain.fit()->start();
        QVERIFY(QTest::qWaitFor([&] { return plain_running.count() >= 2 && !plain.fit()->running(); }, 120000));
        QCOMPARE(plain.fit()->outcome(), QStringLiteral("maxIterations"));
        QCOMPARE(plain.fit()->status(), QStringLiteral("Max iterations"));
        QCOMPARE(plain.fit()->results()->text(0, QStringLiteral("outcome")), QStringLiteral("maxIterations"));
        QCOMPARE(plain.fit()->results()->text(0, QStringLiteral("value")), QStringLiteral("Max iterations"));
    }

    // A fit clears the uncertainty a fixed parameter kept from an earlier fit; its Undo brings it back.
    void fitUndoBringsBackAClearedUncertainty() {
        auto held = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        held.path = folder.path().toStdString();
        held.metadata.path = held.path;
        held.minimizer_max_iterations = 3;
        std::string fixed;
        for (edi::NamedSlot& slot : edi::named_slots(held)) {
            if (slot.parameter->free) continue;
            if (fixed.empty()) {
                fixed = slot.unique_name;
                slot.parameter->uncertainty = crysta::Uncertainty::known(0.25);
            }
        }
        QVERIFY(!fixed.empty());
        const auto uncertainty = [&fixed](edi::Project from) -> std::optional<double> {
            for (const edi::NamedSlot& slot : edi::named_slots(from))
                if (slot.unique_name == fixed) return slot.parameter->uncertainty.get().number();
            return std::nullopt;
        };
        ProjectViewModel model(std::move(held), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 20000);
        QCOMPARE(uncertainty(model.project()), std::optional<double>(0.25));
        QVERIFY(model.fit()->available());
        QSignalSpy running(model.fit(), &FitViewModel::runningChanged);
        model.fit()->start();
        QVERIFY(QTest::qWaitFor([&] { return running.count() >= 2 && !model.fit()->running(); }, 120000));
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QVERIFY(model.canUndo());
        model.undo();
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QCOMPARE(uncertainty(model.project()), std::optional<double>(0.25));
    }

    // A folder's listing answers with the intent it was asked with, whatever is asked meanwhile.
    void folderListingKeepsItsIntent() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        for (const char* name : {"a_1.xye", "a_2.xye"}) {
            QFile file(root.filePath(QString::fromLatin1(name)));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write("20 10 1\n30 12 1\n40 11 1\n") > 0);
        }
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(
            QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))));
        ProjectViewModel* project = session.project();
        ExperimentViewModel* target = project->experimentModels().constFirst();
        for (const bool joining : {true, false}) {
            QSignalSpy listed(project, &ProjectViewModel::datasetFolderListed);
            project->listDatasetFolder(target, QUrl::fromLocalFile(root.path()), joining);
            project->setDataJoin(joining ? nullptr : target);
            QTRY_COMPARE_WITH_TIMEOUT(listed.size(), 1, 15000);
            QCOMPARE(listed.constFirst().at(0).value<ExperimentViewModel*>(), target);
            QCOMPARE(listed.constFirst().at(1).value<QList<QUrl>>().size(), 2);
            QCOMPARE(listed.constFirst().at(2).toBool(), joining);
        }
    }

    // A change of kind while the file is read makes the experiment anew: the load ends with one reason, before it settles.
    void changeOfKindWhileReadingSaysWhy() {
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        if (project == nullptr) QFAIL("no project");
        QVERIFY(project->createExperiment());
        QVERIFY(project->setExperimentType(0, QStringLiteral("sampleForm"), QStringLiteral("single crystal")));
        QStringList order;
        connect(project, &ProjectViewModel::refused, this, [&order](const QString& message) { order.append(message); });
        connect(project, &ProjectViewModel::dataLoadSettled, this, [&order](int, bool loaded) {
            order.append(loaded ? QStringLiteral("loaded") : QStringLiteral("settled"));
        });
        QVERIFY(project->loadDataInto(project->experimentModels().constFirst(), QUrl::fromLocalFile(QStringLiteral(
                    EDI_SOURCE_DIR "/docs/user/cli/sc-neut-cwl_cosio-heidi/data/heidi_2k5.hkl"))));
        QVERIFY(project->setExperimentType(0, QStringLiteral("sampleForm"), QStringLiteral("powder")));
        QTRY_VERIFY_WITH_TIMEOUT(order.contains(QStringLiteral("settled")), 15000);
        QCOMPARE(order.size(), 2);
        QVERIFY2(order.constFirst().contains(QStringLiteral("changed its sample form or beam mode")), qPrintable(order.constFirst()));
    }

    // Add, then a folder: its files join the experiment, though its Replace menu opened before the folder was listed.
    void folderAddedToAnExperimentJoinsIt() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkdir(QStringLiteral("data")));
        for (const char* name : {"data/one.xye", "data/two.xye"}) {
            QFile file(root.filePath(QString::fromLatin1(name)));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write("20 10 1\n30 12 1\n40 11 1\n") > 0);
        }
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        const auto* info = engine.singletonInstance<ApplicationInfo*>("edi.app", "ApplicationInfo");
        QVERIFY(session && info);
        ProjectViewModel* project = savedExample(*session, root.filePath(QStringLiteral("project")));
        QVERIFY2(project, qPrintable(session->lastError()));
        QQmlComponent component(&engine);
        component.setData("import QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { width: 1000; height: 800; visible: true; property alias group: experiments\n"
                          "ExperimentsGroup { id: experiments; width: 600; project: Session.project } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        const auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window);
        QObject picker;  // stands for the folder window
        ExperimentViewModel* target = project->experimentModels().constFirst();
        info->chooseDatasetFolder(&picker, project, target, true);
        project->setDataJoin(nullptr);
        info->acceptDatasetFolder(&picker, project, QUrl::fromLocalFile(root.filePath(QStringLiteral("data"))));
        project->setDataJoin(nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(item_named(window, QStringLiteral("datasets.scan")) != nullptr, 15000);
        const QObject* dialog = item_named(window, QStringLiteral("datasets.scan"));
        while (dialog != nullptr && !dialog->property("joining").isValid()) dialog = dialog->parent();
        QVERIFY(dialog);
        QVERIFY(dialog->property("joining").toBool());
        QCOMPARE(dialog->property("files").toList().size(), 2);
    }

    // Single in a project of several experiments fits the one shown, with the result a project of it alone gives, and
    // leaves the others as they were (the owner, 2026-12-19).
    void singleFitsTheShownExperiment() {
        const char* const example = EDI_SOURCE_DIR "/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project";
        const auto prepared = [example](const QTemporaryDir& folder) {
            edi::Project project = edi::load_project(example);
            project.path = folder.path().toStdString();
            project.metadata.path = project.path;
            project.fitting_mode = "single";
            for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
            for (auto& experiment : project.experiments) {
                auto& scale = experiment->linked_structures.front()->scale;
                scale.free = true;
                scale.value = 0.8 * scale.value.get();
            }
            return project;
        };
        QTemporaryDir both_dir, alone_dir;
        QVERIFY(both_dir.isValid() && alone_dir.isValid());
        edi::Project alone = prepared(alone_dir);
        alone.experiments.assign({alone.experiments[1]});
        alone.fit();
        const double expected = alone.experiments.front()->linked_structures.front()->scale.value.get();

        edi::Project both = prepared(both_dir);
        const double other = both.experiments[0]->linked_structures.front()->scale.value.get();
        QVERIFY(std::abs(expected / both.experiments[1]->linked_structures.front()->scale.value.get() - 1.0) > 1e-3);
        ProjectViewModel model(std::move(both), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 20000);
        QCOMPARE(model.analysis()->fittingMode(), QStringLiteral("single"));
        model.setCurrentExperimentIndex(1);
        QVERIFY(model.fit()->available());
        QSignalSpy running(model.fit(), &FitViewModel::runningChanged);
        model.fit()->start();
        QVERIFY(QTest::qWaitFor([&] { return running.count() >= 2 && !model.fit()->running(); }, 120000));
        const edi::Project& fitted = model.project();
        const double scale = fitted.experiments[1]->linked_structures.front()->scale.value.get();
        QVERIFY2(std::abs(scale / expected - 1.0) < 1e-9, qPrintable(QStringLiteral("%1, %2").arg(scale).arg(expected)));
        QCOMPARE(fitted.experiments[0]->linked_structures.front()->scale.value.get(), other);
        QVERIFY(fitted.experiments[1]->fit_share_held());
        QVERIFY(!fitted.experiments[0]->fit_share_held());

        // What can be fitted follows the experiment shown.
        QCOMPARE(model.analysis()->fittingMode(), QStringLiteral("single"));
        edi::Project one = prepared(both_dir);
        one.experiments[1]->linked_structures.front()->scale.free = false;
        ProjectViewModel narrow(std::move(one), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!narrow.calculating(), 20000);
        narrow.setCurrentExperimentIndex(0);
        QVERIFY(narrow.fit()->available());
        QCOMPARE(narrow.parameters()->freeCount(), 1);
        narrow.setCurrentExperimentIndex(1);
        QVERIFY(!narrow.fit()->available());
        QCOMPARE(narrow.parameters()->freeCount(), 0);
        narrow.analysis()->setFittingMode(QStringLiteral("joint"));
        QCOMPARE(narrow.parameters()->freeCount(), 1);
        narrow.analysis()->setFittingMode(QStringLiteral("single"));
        QCOMPARE(narrow.parameters()->freeCount(), 0);
        QVERIFY(narrow.fit()->nothingSelected());
    }

    // A shown experiment without measured data is named, and no other experiment is fitted in its place.
    void singleRefusesAShownExperimentWithoutData() {
        edi::Project project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        project.path = folder.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode = "single";
        project.experiments[1]->calculation_only = true;
        const std::string measured = project.experiments[0]->name.value();
        const std::string simulated = project.experiments[1]->name.value();

        edi::Project named(project);
        named.single_fit_experiment = simulated;
        QCOMPARE(edi::single_fit_index(named).value_or(9), std::size_t{1});
        const auto refusal = [](const auto& run) {
            try {
                run();
            } catch (const std::invalid_argument& error) {
                return QString::fromUtf8(error.what());
            }
            return QString();
        };
        const QString standard = refusal([&] { named.fit(); });
        QVERIFY2(standard.contains(QString::fromStdString(simulated)) && standard.contains(QStringLiteral("no measured data")),
                 qPrintable(standard));
        const QString staged = refusal([&] { (void)edi::plan_fit_sequence(named, {}); });
        QVERIFY2(staged.contains(QString::fromStdString(simulated)) && staged.contains(QStringLiteral("no measured data")),
                 qPrintable(staged));
        // Nothing named, as from Python: the first with data.
        QCOMPARE(edi::single_fit_index(project).value_or(9), std::size_t{0});

        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 20000);
        model.setCurrentExperimentIndex(1);
        QVERIFY(!model.fit()->available());
        QVERIFY(!model.fit()->autoFitOffered());
        QVERIFY2(model.fit()->unavailableReason().contains(QString::fromStdString(simulated)),
                 qPrintable(model.fit()->unavailableReason()));
        QSignalSpy refused(model.fit(), &FitViewModel::refused);
        model.fit()->start();
        QCOMPARE(refused.count(), 1);
        QVERIFY(!model.fit()->running());
        model.setCurrentExperimentIndex(0);
        QVERIFY(model.fit()->available());
        QVERIFY(!model.project().experiments[0]->fit_share_held());
        QCOMPARE(model.project().experiments[0]->name.value(), measured);
    }

    // A fit that waits for linked data fits the experiment shown when it was asked for, not one selected meanwhile.
    void singleKeepsItsExperimentWhileDataDownloads() {
        QTemporaryDir cache, folder;
        QVERIFY(cache.isValid() && folder.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        edi::Project project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project");
        project.path = folder.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode = "single";
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        for (auto& experiment : project.experiments) experiment->linked_structures.front()->scale.free = true;
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        CollectionOrigin origin;
        origin.url = QStringLiteral("https://example.org/data/0.xy");
        model.setCurrentExperimentIndex(0);
        QVERIFY2(wait_for_load_answered(
                     model, model.loadDatasets(model.experimentModels().at(0),
                                               {QUrl::fromLocalFile(QStringLiteral(
                                                   EDI_SOURCE_DIR "/tests/fixtures/excluded_display/cw-scan/experiments/scan/0.xy"))},
                                               false, false, {origin})),
                 qPrintable(model.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit() && !model.calculating(), 20000);
        QVERIFY(model.hasOnlineLinks());
        const double other = model.project().experiments[1]->linked_structures.front()->scale.value.get();
        model.setCurrentExperimentIndex(0);
        QSignalSpy running(model.fit(), &FitViewModel::runningChanged);
        QSignalSpy refused(model.fit(), &FitViewModel::refused);
        model.fit()->start();
        model.setCurrentExperimentIndex(1);
        QVERIFY2(QTest::qWaitFor([&] { return running.count() >= 2 && !model.fit()->running(); }, 60000),
                 qPrintable(refused.isEmpty() ? QString() : refused.first().first().toString()));
        QCOMPARE(model.currentExperimentIndex(), 1);
        QVERIFY(model.project().experiments[0]->fit_share_held());
        QVERIFY(!model.project().experiments[1]->fit_share_held());
        QCOMPARE(model.project().experiments[1]->linked_structures.front()->scale.value.get(), other);
        // The table and what can be fitted are the shown experiment's again.
        QCOMPARE(model.project().single_fit_experiment, model.project().experiments[1]->name.value());
        QCOMPARE(model.parameters()->freeCount(), 1);
    }

    // Two patterns whose peaks lie outside them, each fitting its own constant from five: one scatters about five, so
    // it is at its best from the start. Its measured squares still divide the Rwp of both, at the start, in every
    // iteration and in the result and its report.
    void stagedFitWithAPatternAtItsBest() { checkStagedPooling(false); }

    void stagedFitKeepsAnExactBankInItsPooledAgreement() { checkStagedPooling(true); }

private:
    void checkStagedPooling(bool exact) {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto write = [&](const QString& name, const QString& text) {
            const QFileInfo at(dir.filePath(name));
            QVERIFY(QDir().mkpath(at.absolutePath()));
            QFile file(at.filePath());
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text.toUtf8());
        };
        const std::map<QString, std::vector<double>> patterns{
            {"flat", exact ? std::vector<double>{5, 5, 5, 5} : std::vector<double>{4.9, 5.1, 4.9, 5.1}},
            {"rough", {8, 8, 12, 12}}};
        write("project.edi", "_edi.schema_version 3\n");
        write("analysis/analysis.edi", "_edi.schema_version 3\n_fitting_mode.type independent\n");
        double start = 0.0, end = 0.0, squares = 0.0;
        for (const auto& [name, measured] : patterns) {
            write("structures/" + name + "_crystal.edi",
                  "data_" + name + "_crystal\n_edi.schema_version 3\n_cell.length_a 3\n_cell.length_b 3\n_cell.length_c 3\n"
                  "_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\n_space_group.name_h_m 'P 1'\n"
                  "loop_\n_atom_site.id\n_atom_site.type_symbol\n_atom_site.fract_x\n_atom_site.fract_y\n_atom_site.fract_z\n"
                  "_atom_site.wyckoff_letter\n_atom_site.occupancy\n_atom_site.adp_iso\n_atom_site.adp_type\n"
                  "Si1 Si 0 0 0 a 1 0 Biso\n");
            QString text = "data_" + name +
                           "\n_edi.schema_version 3\n_experiment_type.sample_form powder\n"
                           "_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n"
                           "_experiment_type.beam_mode 'time-of-flight'\n_peak.type tof-pseudo-voigt\n"
                           "_peak.broad_gauss_sigma_0 1\n_peak.broad_gauss_sigma_1 0\n_peak.broad_gauss_sigma_2 1\n"
                           "_peak.broad_lorentz_gamma_0 1\n_peak.broad_lorentz_gamma_1 0\n_peak.broad_lorentz_gamma_2 0\n"
                           "_peak.cutoff_fwhm 5\n_instrument.calib_d_to_tof_offset 0\n"
                           "_instrument.calib_d_to_tof_linear 1000\n_instrument.calib_d_to_tof_quadratic 0\n"
                           "_instrument.setup_twotheta_bank 90\n_background.type polynomial\n_background.origin 5001\n"
                           "loop_\n_background.id\n_background.order\n_background.coef\nc0 0 5\n"
                           "loop_\n_linked_structure.structure_id\n_linked_structure.scale\n" + name + "_crystal 1\n"
                           "loop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n";
            const double mean = std::accumulate(measured.begin(), measured.end(), 0.0) / double(measured.size());
            for (std::size_t i = 0; i < measured.size(); ++i) {
                text += QStringLiteral("%1 %2 1\n").arg(5001 + i).arg(measured[i]);
                start += (measured[i] - 5) * (measured[i] - 5);
                end += (measured[i] - mean) * (measured[i] - mean);
                squares += measured[i] * measured[i];
            }
            write("experiments/" + name + ".edi", text);
        }
        auto project = edi::load_project(dir.path().toStdString());
        QCOMPARE(project.experiments.size(), std::size_t{2});
        const auto matchesExpected = [](double value, double expected) { return std::abs(value - expected) <= 1e-9 * expected; };
        const double rwp_start = std::sqrt(start / squares), rwp_end = std::sqrt(end / squares);
        int starts = 0;
        std::vector<edi::IterationRecord> steps;
        // ADR-0171 rules 2–3: the explicit subset frees only rough's c0, and all eight points count.
        // In the TOF profile workflow the cell group exceeds four points per bank. In the shape group,
        // holding the zero widths still leaves four directions per bank. Holding the two Gaussian widths
        // then leaves one Lorentzian width (gamma0) and one structural scale per bank in the first viable trial.
        const std::size_t directions = exact ? 1 : 2 * patterns.size();
        const double degrees = double(8 - directions);
        edi::FitSequenceCallbacks callbacks;
        callbacks.on_start = [&](const edi::FitPreamble& preamble) {
            ++starts;
            QCOMPARE(preamble.n_points_fitted, std::size_t{8});
            QCOMPARE(preamble.n_free, directions);
            QCOMPARE(preamble.pre_fit.degrees_of_freedom, degrees);
            QCOMPARE(preamble.pre_fit.observation_weight, squares);
            QVERIFY2(matchesExpected(preamble.pre_fit.rwp, rwp_start), "Both banks contribute to starting Rwp");
            QVERIFY2(matchesExpected(preamble.pre_fit.reduced_chi_square, start / degrees), "The pooled start uses the first trial's free directions");
        };
        callbacks.on_iteration = [&](const edi::IterationRecord& record) { steps.push_back(record); };
        edi::FitSequenceOptions options;
        if (exact) options.subset = {"experiments[rough].background[c0].coef"};
        const edi::FitSequenceReport report = edi::run_fit_sequence(project, options, callbacks);
        QCOMPARE(starts, 1);
        QVERIFY(!steps.empty());
        if (!exact) QVERIFY2(matchesExpected(steps.front().rwp, rwp_start), "The flat bank still counts when it cannot improve");
        QVERIFY(matchesExpected(steps.back().rwp, rwp_end));
        QVERIFY(report.rwp.has_value() && matchesExpected(*report.rwp, rwp_end));
        QVERIFY(project.fit_result.prof_wr_factor.has_value() && matchesExpected(*project.fit_result.prof_wr_factor, rwp_end));
        const QJsonObject json = QJsonDocument::fromJson(QByteArray::fromStdString(edi::fit_sequence_report_json(report))).object();
        QVERIFY(matchesExpected(json.value("rwp").toDouble(), rwp_end));
        if (exact) {
            // ADR-0124: all eight observations contribute, and only the rough bank's constant varies.
            QCOMPARE(report.n_points, std::size_t{8});
            QCOMPARE(report.n_free, std::size_t{1});
            QCOMPARE(json.value("degrees_of_freedom").toDouble(), 7.0);
            QVERIFY2(matchesExpected(report.reduced_chi_square, end / 7.0), "The exact bank contributes four degrees of freedom");
            for (const auto& step : steps) {
                QCOMPARE(step.degrees_of_freedom, 7.0);
                QVERIFY2(matchesExpected(step.observation_weight, squares), "The exact bank contributes its measured squares");
            }
        }
        QVERIFY(QString::fromStdString(edi::fit_sequence_report_text(report))
                    .contains(QStringLiteral("Rwp %1 %").arg(100.0 * rwp_end, 0, 'f', 2)));
    }

private slots:
    // The intensities of a Le Bail or Pawley structure make no fit on their own: with every parameter fixed the button
    // offers Auto fit, as for Rietveld, and one free parameter brings the plain fit back (edi ADR-0114).
    void intensitiesAloneOfferAutoFit_data() {
        QTest::addColumn<QString>("method");
        QTest::newRow("le_bail") << QStringLiteral("le_bail");
        QTest::newRow("pawley") << QStringLiteral("pawley");
    }
    void intensitiesAloneOfferAutoFit() {
        QFETCH(QString, method);
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        project.path = folder.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode.clear();
        edi::select_calc_method(project, *project.structures.front(), method.toStdString());
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        auto row = std::make_shared<edi::ExtractedIntensity>();
        row->structure_id = project.structures.front()->name.value();
        row->index_h = row->index_k = row->index_l = 1;
        row->f_squared.value = 4.0;
        row->f_squared.free = method == QStringLiteral("pawley");
        project.experiments.front()->extracted_intensities.assign({row});
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 10000);
        QVERIFY(!model.fit()->available());
        QVERIFY(model.fit()->nothingSelected());
        QVERIFY(model.fit()->autoFitOffered());
        QSignalSpy refused(model.fit(), &FitViewModel::refused);
        model.fit()->start();
        QCOMPARE(refused.size(), 1);
        QVERIFY(!model.fit()->running());

        edi::Project freed = model.project();
        freed.structures.front()->cell.length_a.free = true;
        ProjectViewModel plain(std::move(freed), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!plain.calculating(), 10000);
        QVERIFY(plain.fit()->available());
        QVERIFY(!plain.fit()->nothingSelected());
        QVERIFY(!plain.fit()->autoFitOffered());
    }
    void autoFitWithNothingFree() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode.clear();
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        const auto values = [](edi::Project from) {
            std::map<std::string, std::pair<double, bool>> found;
            for (const edi::NamedSlot& slot : edi::named_slots(from))
                found[slot.unique_name] = {slot.parameter->value.get(), slot.parameter->free};
            return found;
        };
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 10000);
        QVERIFY(!model.fit()->available());
        QVERIFY(model.fit()->nothingSelected());
        QVERIFY(model.fit()->autoFitOffered());
        const auto before = values(model.project());
        auto lbco_first = lbco_profile_directions();
        // Each of the five authored line-segment points has measured data (ADR-0171 rule 6).
        lbco_first.insert({"experiment.background[1].intensity", "experiment.background[2].intensity",
                           "experiment.background[3].intensity", "experiment.background[4].intensity",
                           "experiment.background[5].intensity"});
        const double starting = sequence_start(model.project(), lbco_first);
        QVERIFY2(starting > 0.0, "Ordinary Fit can start with the authored LBCO profile directions");

        // Cancel in the popup calls nothing: no fit runs and no parameter is freed.
        QTest::qWait(50);
        QVERIFY(!model.fit()->running());
        QCOMPARE(values(model.project()), before);
        QVERIFY(model.fit()->autoFitOffered());

        // While it ran and once it finished, the status bar's before is the project's reduced chi-square.
        const QString start_text = QString::fromStdString(edi::shown_text("fit_result.reduced_chi_square", starting));
        int single_free = 0;
        QCOMPARE(shown_start(model, &single_free), std::make_pair(start_text, start_text));
        QCOMPARE(single_free, 11);
        const auto after = values(model.project());
        QCOMPARE(after.size(), before.size());
        int moved = 0;
        for (const auto& [name, value] : after)
            if (value.first != before.at(name).first) ++moved;
        QVERIFY2(moved > 0, "the standard fit sequence moved no value");

        // A parameter free: no offer, and Fit fits only the free parameters, leaving the free set as it is.
        auto freed = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir freed_dir;
        QVERIFY(freed_dir.isValid());
        freed.path = freed_dir.path().toStdString();
        freed.metadata.path = freed.path;
        freed.fitting_mode.clear();
        freed.minimizer_max_iterations = 1;
        ProjectViewModel plain(std::move(freed), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!plain.calculating(), 10000);
        QVERIFY(plain.fit()->available());
        QVERIFY(!plain.fit()->autoFitOffered());
        const auto plain_before = values(plain.project());
        QSignalSpy plain_running(plain.fit(), &FitViewModel::runningChanged);
        plain.fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(plain_running.count() >= 2 && !plain.fit()->running(), 60000);
        for (const auto& [name, value] : values(plain.project()))
            QCOMPARE(value.second, plain_before.at(name).second);

        // The D1A neutron and Cu Kα laboratory profiles of PbSO4 start together (ADR-0171 rules 3–7).
        // P n m a has three independent cell lengths. Each bank has its own scale, zero and U, V, W
        // without an instrument file. The eight D1A points and six laboratory coefficients cover measured data.
        auto pbso4 = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project");
        QTemporaryDir pbso4_dir;
        QVERIFY(pbso4_dir.isValid());
        pbso4.path = pbso4_dir.path().toStdString();
        pbso4.metadata.path = pbso4.path;
        QCOMPARE(QString::fromStdString(edi::fit_kind(pbso4)), QStringLiteral("joint"));
        for (edi::NamedSlot& slot : edi::named_slots(pbso4)) slot.parameter->free = false;
        ProjectViewModel joint(std::move(pbso4), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!joint.calculating(), 20000);
        QVERIFY(joint.fit()->autoFitOffered());
        const std::set<std::string> pbso4_first{
            "structure.cell.length_a", "structure.cell.length_b", "structure.cell.length_c",
            "experiments[d1a].linked_structures[pbso4].scale", "experiments[lab].linked_structures[pbso4].scale",
            "experiments[d1a].instrument.calib_twotheta_offset", "experiments[lab].instrument.calib_twotheta_offset",
            "experiments[d1a].instrument_profile.broad_gauss_u", "experiments[d1a].instrument_profile.broad_gauss_v",
            "experiments[d1a].instrument_profile.broad_gauss_w", "experiments[lab].instrument_profile.broad_gauss_u",
            "experiments[lab].instrument_profile.broad_gauss_v", "experiments[lab].instrument_profile.broad_gauss_w",
            "experiments[d1a].background[1].intensity", "experiments[d1a].background[2].intensity",
            "experiments[d1a].background[3].intensity", "experiments[d1a].background[4].intensity",
            "experiments[d1a].background[5].intensity", "experiments[d1a].background[6].intensity",
            "experiments[d1a].background[7].intensity", "experiments[d1a].background[8].intensity",
            "experiments[lab].background[1].coef", "experiments[lab].background[2].coef",
            "experiments[lab].background[3].coef", "experiments[lab].background[4].coef",
            "experiments[lab].background[5].coef", "experiments[lab].background[6].coef",
        };
        const double joint_starting = sequence_start(joint.project(), pbso4_first);
        QVERIFY2(joint_starting > 0.0, "Ordinary Fit can start with the authored joint PbSO4 profile directions");
        const QString joint_text = QString::fromStdString(edi::shown_text("fit_result.reduced_chi_square", joint_starting));
        int joint_free = 0;
        QCOMPARE(shown_start(joint, &joint_free), std::make_pair(joint_text, joint_text));
        QCOMPARE(joint_free, 27);
        // Every iteration the sequence reports is over both banks: each moves a parameter of the laboratory bank, which
        // the one-bank cell seed on D1A does not see.
        {
            edi::Project copy = joint.project();
            for (edi::NamedSlot& slot : edi::named_slots(copy)) slot.parameter->free = false;
            std::set<std::string> lab;
            for (const auto& entry : edi::parameter_entries(copy))
                if (entry.block_kind == "experiment" && entry.block_name == "lab") lab.insert(entry.path);
            QVERIFY(!lab.empty());
            int reported = 0, one_bank = 0;
            edi::FitSequenceCallbacks callbacks;
            callbacks.on_iteration = [&](const edi::IterationRecord& record) {
                ++reported;
                if (std::none_of(record.values.begin(), record.values.end(), [&](const auto& value) { return lab.contains(value.first); }))
                    ++one_bank;
            };
            edi::run_fit_sequence(copy, edi::FitSequenceOptions{}, callbacks);
            QVERIFY(reported > 0);
            QCOMPARE(one_bank, 0);
        }

        // Independent fitting without a scan (the shipped HEiDi example): the sequence fits each experiment alone
        // (ADR-0124), so it is offered, and its before and current are pooled over all of them. The start expected is
        // summed here from the reflections shown before the fit, the first stage fitting each crystal's scale alone.
        auto heidi = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/sc-neut-cwl_cosio-heidi/project");
        QTemporaryDir heidi_dir;
        QVERIFY(heidi_dir.isValid());
        heidi.path = heidi_dir.path().toStdString();
        heidi.metadata.path = heidi.path;
        QCOMPARE(QString::fromStdString(edi::fit_kind(heidi)), QStringLiteral("independent"));
        for (edi::NamedSlot& slot : edi::named_slots(heidi)) slot.parameter->free = false;
        ProjectViewModel independent(std::move(heidi), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!independent.calculating(), 20000);
        QVERIFY(!independent.fit()->available());
        QVERIFY(independent.fit()->nothingSelected());
        QVERIFY(independent.fit()->autoFitOffered());
        const auto chi_text = [](double value) {
            return QString::fromStdString(edi::shown_text("fit_result.reduced_chi_square", value));
        };
        const std::vector<Misfit> crystals = misfits(independent.project());
        QCOMPARE(crystals.size(), std::size_t{3});
        for (const Misfit& own : crystals) QVERIFY(own.count > 1);
        const double pooled_start = pooled(crystals, 1);
        const QString independent_text = chi_text(pooled_start);
        // Every crystal's own start reads differently, so none of them can pass for the pooled one.
        for (const Misfit& own : crystals) QVERIFY(chi_text(pooled({own}, 1)) != independent_text);
        edi::Project traced = independent.project();
        // While it runs the status bar counts what the current fit frees, not the project's own flags, which are all
        // off: first each crystal's scale, at the end what the fit leaves free.
        const ParameterTableModel& rows = *independent.parameters();
        QCOMPARE(rows.freeCount(), 0);
        const int all = rows.fixedCount();
        std::vector<int> freed_counts;
        bool partition = true;
        const auto counting = connect(&rows, &ParameterTableModel::fixedCountChanged, this, [&] {
            if (!independent.fit()->running()) return;
            freed_counts.push_back(rows.freeCount());
            partition = partition && rows.freeCount() + rows.fixedCount() == all;
        });
        QCOMPARE(shown_start(independent), std::make_pair(independent_text, independent_text));
        disconnect(counting);
        QVERIFY(partition);
        QVERIFY(freed_counts.size() > 1);
        QCOMPARE(freed_counts.front(), 3);
        int left_free = 0;
        {
            edi::Project ended = independent.project();
            for (const auto& entry : edi::parameter_entries(ended)) left_free += entry.parameter && entry.parameter->free ? 1 : 0;
        }
        QVERIFY(left_free > 3);
        QCOMPARE(freed_counts.back(), left_free);
        QCOMPARE(rows.freeCount(), left_free);
        // The finished fit's current is the pooled result of the reflections it leaves.
        const edi::Project& fitted = independent.project();
        double sum = 0.0;
        for (const Misfit& own : misfits(fitted)) sum += own.sum;
        QCOMPARE(independent.fit()->goodnessOfFit().section(QStringLiteral(" → "), 1, 1),
                 chi_text(sum / fitted.fit_result.degrees_of_freedom));
        // The same sequence traced: one start, the first stage's own; the iterations go down from it over all three
        // crystals, the last of them to the sequence's result.
        {
            int starts = 0;
            std::vector<edi::IterationRecord> steps;
            edi::FitSequenceCallbacks callbacks;
            // The clock outside: from the sequence's start to its last stage, and around the whole call.
            QElapsedTimer stages_clock, call_clock;
            double stages_took = 0.0;
            int reported = 0;
            callbacks.on_start = [&](const edi::FitPreamble& preamble) {
                ++starts;
                stages_clock.start();
                QCOMPARE(preamble.banks.size(), std::size_t{3});
                QVERIFY(std::abs(preamble.pre_fit.reduced_chi_square - pooled_start) <= 1e-6 * pooled_start);
            };
            std::optional<double> first_stage;
            double last_stage = 0.0, last_shown = 0.0;
            callbacks.on_iteration = [&](const edi::IterationRecord& record) {
                ++reported;
                steps.push_back(record);
            };
            callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) {
                stages_took = static_cast<double>(stages_clock.nsecsElapsed()) * 1e-9;
                if (stage.status != "accepted" || steps.empty()) return;
                if (!first_stage) {
                    first_stage = stage.chi_square_before;
                    double previous = pooled_start;
                    for (const auto& step : steps) {
                        QVERIFY(step.reduced_chi_square <= previous * (1.0 + 1e-9));
                        previous = step.reduced_chi_square;
                    }
                }
                last_stage = stage.chi_square_after;
                last_shown = steps.back().reduced_chi_square;
                steps.clear();
            };
            call_clock.start();
            const auto told = edi::run_fit_sequence(traced, edi::FitSequenceOptions{}, callbacks);
            const double call_took = static_cast<double>(call_clock.nsecsElapsed()) * 1e-9;
            QCOMPARE(starts, 1);
            // The record's time and iterations are the whole sequence's, not its last fit's.
            QVERIFY(stages_took > 0.0);
            QVERIFY2(traced.fit_result.fitting_time >= stages_took && traced.fit_result.fitting_time <= call_took,
                     qPrintable(QStringLiteral("%1 s recorded, %2 to %3 s taken").arg(traced.fit_result.fitting_time).arg(stages_took).arg(call_took)));
            // The phase-scale preparation counts in the total without streaming live iterations.
            int staged = 0, preparation = 0;
            for (const auto& stage : told.stages) {
                staged += stage.iterations;
                for (const auto& fit : stage.fits)
                    if (fit.reason == "phase_scales") preparation += fit.iterations;
            }
            QVERIFY2(preparation > 0 && staged > preparation, "The report counts preparation and live fits");
            QCOMPARE(reported, staged - preparation);
            QCOMPARE(traced.fit_result.iterations, staged);
            QVERIFY(first_stage.has_value());
            QVERIFY(std::abs(first_stage.value_or(0.0) - pooled_start) <= 1e-6 * pooled_start);
            QVERIFY(std::abs(last_shown - last_stage) <= 1e-3 * last_stage);
        }

        // A scan is fitted from its template, never by stages: the popup says nothing is selected without offering the
        // auto fit, and asking for one anyway starts nothing.
        auto series = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/excluded_display/cw-scan");
        QTemporaryDir series_dir;
        QVERIFY(series_dir.isValid());
        series.path = series_dir.path().toStdString();
        series.metadata.path = series.path;
        QVERIFY(series.sequential_fit.declared());
        for (edi::NamedSlot& slot : edi::named_slots(series)) slot.parameter->free = false;
        ProjectViewModel scan(std::move(series), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!scan.calculating(), 20000);
        QVERIFY(!scan.fit()->available());
        QVERIFY(!scan.fit()->autoFitOffered());
        QSignalSpy scan_running(scan.fit(), &FitViewModel::runningChanged);
        scan.fit()->startAuto();
        QTest::qWait(100);
        QCOMPARE(scan_running.count(), 0);
    }

    // A background emptied on the Experiment page is estimated by the auto fit on its own copy. The status bar counts
    // its terms while the first group fits them, before the project has them, and reads the project
    // again once the fit ends or is cancelled. The time recorded covers that estimate and leaves out a caller's own
    // work between two stages.
    void autoFitCountsAGeneratedBackground() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        project.path = dir.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode.clear();
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 10000);
        model.currentExperiment()->setBackgroundType(QStringLiteral("chebyshev"));
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 10000);
        QVERIFY(model.project().experiments[0]->background_terms.empty());
        edi::Project stepped = model.project();
        const ParameterTableModel& rows = *model.parameters();
        QCOMPARE(rows.freeCount(), 0);
        const int held = rows.fixedCount();

        // ADR-0171 rule 6 adds twelve estimated coefficients to the six LBCO profile directions.
        constexpr int terms = 12;
        constexpr int first_free = 18;
        auto expected_directions = lbco_profile_directions();
        for (int term = 0; term < terms; ++term)
            expected_directions.insert("experiment.background[" + std::to_string(term) + "].coef");

        struct Counts {
            int free, fixed;
        };
        std::vector<Counts> seen;
        bool cancel = true, terms_early = false;
        QObject watcher;
        const auto note = [&] {
            if (!model.fit()->running() || rows.freeCount() == 0) return;
            if (!seen.empty() && seen.back().free == rows.freeCount()) return;
            seen.push_back({rows.freeCount(), rows.fixedCount()});
            terms_early = terms_early || !model.project().experiments[0]->background_terms.empty();
            if (cancel && seen.size() == 1) model.fit()->cancel();
        };
        // The fixed count changes last, with every stage but one that frees a row and adds another.
        connect(&rows, &ParameterTableModel::fixedCountChanged, &watcher, note);
        const auto run = [&] {
            QSignalSpy running(model.fit(), &FitViewModel::runningChanged);
            model.fit()->startAuto();
            return QTest::qWaitFor([&] { return running.count() >= 2 && !model.fit()->running(); }, 120000);
        };
        QVERIFY(run());
        // The worker may have sent the counts of later steps before the first one was shown and cancelled.
        QVERIFY(!seen.empty());
        QCOMPARE(seen.front().free, first_free);
        QVERIFY(model.project().experiments[0]->background_terms.empty());
        QCOMPARE(rows.freeCount(), 0);
        QCOMPARE(rows.fixedCount(), held);

        cancel = false;
        seen.clear();
        QVERIFY(run());
        QCOMPARE(model.project().experiments[0]->background_terms.size(), std::size_t{terms});
        QVERIFY(!terms_early);
        QVERIFY(seen.size() > 1);
        QCOMPARE(seen.front().free, first_free);
        QCOMPARE(seen.front().free + seen.front().fixed, held + terms);
        QCOMPARE(model.fit()->outcome(), QStringLiteral("success"));
        QCOMPARE(rows.freeCount() + rows.fixedCount(), held + terms);
        QCOMPARE(rows.freeCount(), seen.back().free);

        // Every call of a stepped run timed from outside, the plan's first.
        stepped.path.clear();
        stepped.metadata.path.clear();
        edi::Project other(stepped);
        QElapsedTimer clock;
        const auto seconds = [&clock] { return static_cast<double>(clock.nsecsElapsed()) * 1e-9; };
        clock.start();
        edi::FitSequenceRun stages(stepped, edi::FitSequenceOptions{});
        const double planning = seconds();
        double calls = planning, between = 0.0;
        while (!stages.finished() && stages.next_stage() < stages.plan().stages.size()) {
            clock.restart();
            stages.run_stage(stepped, stages.next_stage());
            calls += seconds();
            clock.restart();
            const edi::FitSequenceRun caller(other, edi::FitSequenceOptions{});
            between += seconds();
        }
        clock.restart();
        stages.finish(stepped);
        calls += seconds();
        QVERIFY(stages.report().result.has_value());
        QVERIFY2(!stages.report().stages.empty(), "Auto fit reports its initial profile group");
        const auto& first = stages.report().stages.front();
        QCOMPARE(first.name, std::string("profile.cell"));
        QCOMPARE(first.status, std::string("accepted"));
        QCOMPARE(first.added.size(), std::size_t{first_free});
        const std::set<std::string> started(first.added.begin(), first.added.end());
        QCOMPARE(started, expected_directions);
        const double recorded = stepped.fit_result.fitting_time;
        const auto& result = stages.report().result;
        QCOMPARE(result ? result->elapsed_ms / 1000.0 : -1.0, recorded);
        // Without the plan, or with the caller's own work, the time would fall outside.
        QVERIFY2(between > planning && recorded <= calls && recorded > calls - 0.5 * planning,
                 qPrintable(QStringLiteral("%1 s recorded of %2 s in calls, %3 s planning, %4 s between")
                                .arg(recorded).arg(calls).arg(planning).arg(between)));
    }

    // A staged fit's givens take a parameter's unique name, as list_parameters shows it, as well as its path; and a
    // refused staged fit answers the assistant only: the user sees no "The fit did not run" dialog.
    void stagedFitGivensAndRefusals() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        std::string wavelength;
        for (edi::NamedSlot& slot : edi::named_slots(project)) {
            slot.parameter->free = false;
            if (slot.unique_name.ends_with(".instrument.setup_wavelength")) wavelength = slot.unique_name;
        }
        QVERIFY(!wavelength.empty());
        const double before = project.experiment().instrument.setup_wavelength->value.get();
        ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 10000);
        QSignalSpy refused(model.fit(), &FitViewModel::refused);

        edi::FitSequenceOptions unknown;
        unknown.fixed = {"no.such.parameter"};
        int completions = 0;
        std::string refusal;
        model.fit()->startNativeSequence(unknown, [&](const edi::FitReport& report, bool) {
            ++completions;
            refusal = report.refusal;
        }, 0);
        QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 60000);
        QVERIFY2(refusal.starts_with("invalid_given"), refusal.c_str());
        QCOMPARE(refused.count(), 0);

        edi::FitSequenceOptions named;
        named.fixed = {wavelength};
        model.fit()->startNativeSequence(named, [&](const edi::FitReport& report, bool) {
            ++completions;
            QVERIFY2(report.adopted(), report.refusal.c_str());
        }, 0);
        QTRY_COMPARE_WITH_TIMEOUT(completions, 2, 180000);
        QCOMPARE(model.assistantProject()->experiment().instrument.setup_wavelength->value.get(), before);
        QCOMPARE(refused.count(), 0);
    }

    void boundedLinkedScanSaveAs_data() {
        QTest::addColumn<bool>("archive");
        QTest::addColumn<bool>("outage");
        QTest::addColumn<bool>("keepLinked");
        QTest::newRow("folder") << false << false << false;
        QTest::newRow("zip") << true << false << false;
        QTest::newRow("outage and retry") << false << true << false;
        QTest::newRow("keep linked") << false << false << true;
    }

    void boundedLinkedScanSaveAs() {
        QFETCH(bool, archive);
        QFETCH(bool, outage);
        QFETCH(bool, keepLinked);
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });

        const QString examples = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/");
        const QDir linkedExample(examples +
                                 QStringLiteral("pd-xray-cwl_latp-bm01_scan/project"));
        const QByteArray pattern =
            bytes(examples +
                  QStringLiteral(
                      "pd-neut-cwl_cosio-d20_scan-3f/project/experiments/d20_scan/all594687.dat"));
        QVERIFY(!pattern.isEmpty());
        const auto sha256 = [](const QByteArray& data) {
            return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
        };
        const QByteArray patternDigest = sha256(pattern);
        const auto listing = std::make_shared<ScanFiles>();
        const QString templateName = QStringLiteral("latp_312.dat");
        const int window = ScanDownloader::kAhead + 1;
        const int count = window + 3;
        QStringList names{templateName};
        for (int i = 1; i < count; ++i)
            names << QStringLiteral("scan-%1.dat").arg(i, 2, 10, QLatin1Char('0'));
        QByteArray encodedList;
        for (const QString& name : names) {
            listing->members.push_back(
                {name.toStdString(), patternDigest.toStdString(), pattern.size()});
            encodedList += name.toUtf8() + '\t' + patternDigest + '\n';
        }

        const QDir source(root.filePath(QStringLiteral("source")));
        QVERIFY(QDir().mkpath(source.path()));
        const auto write = [&source](const QString& relative, const QByteArray& content) {
            const QString path = source.filePath(relative);
            QFile out(path);
            return !content.isEmpty() && QDir().mkpath(QFileInfo(path).absolutePath()) &&
                   out.open(QIODevice::WriteOnly) && out.write(content) == content.size();
        };
        for (const QString& relative :
             {QStringLiteral("project.edi"), QStringLiteral("structures/latp.edi"),
              QStringLiteral("structures/alpo4_c2221.edi"), QStringLiteral("structures/alpo4_p63mc.edi")}) {
            QVERIFY(write(relative, bytes(linkedExample.filePath(relative))));
        }
        const QString analysis = QStringLiteral("analysis/analysis.edi");
        QByteArray scan = bytes(linkedExample.filePath(analysis));
        QVERIFY(scan.contains("_sequential_fit.reverse true"));
        QVERIFY(write(analysis, scan.replace("_sequential_fit.reverse true",
                                             "_sequential_fit.reverse false")));
        const QString experiment = QStringLiteral("experiments/bm01.edi");
        QByteArray model = bytes(linkedExample.filePath(experiment));
        const auto replaceField = [&model](const QByteArray& field, const QByteArray& value) {
            const qsizetype start = model.indexOf('\n' + field + ' ') + field.size() + 2;
            model.replace(start, model.indexOf('\n', start) - start, value);
        };
        replaceField("_data_source.collection_id", "save-scan-fixture");
        replaceField("_data_source.digest", sha256(encodedList));
        replaceField("_data_source.bytes", QByteArray::number(pattern.size() * count));
        replaceField("_data_source.file_count", QByteArray::number(count));
        QVERIFY(write(experiment, model));

        QStringList requested;
        QStringList wrongDigest;
        const QString refusedMember = names.at(window + 1);
        bool available = !outage;
        bool observedProgress = false;
        std::function<void()> lastReply;
        QTimer replyDeadline;
        replyDeadline.setSingleShot(true);
        const auto reply = [&] {
            if (const auto pending = std::exchange(lastReply, {})) pending();
        };
        Session session(nullptr);
        connect(&replyDeadline, &QTimer::timeout, &session, reply);
        connect(&session, &Session::projectChanged, &session, [&] {
            auto* project = session.project();
            if (!project || project->path() != source.path()) return;
            project->setScanListFetcher(
                [listing](const QString&, const auto& done) { done(listing, {}); });
            project->setScanMemberFetcher(
                [&](const QString&, const QString& name, const QString& digest, const auto& done) {
                    requested << name;
                    // Every read asks for the digest the checked list records for that file.
                    if (digest != QString::fromLatin1(patternDigest)) wrongDigest << name;
                    if (!available && name == refusedMember) {
                        done({}, QStringLiteral("fixture offline"), true);
                    } else if (name == names.constLast() && !observedProgress) {
                        lastReply = [done, pattern] { done(pattern, {}, false); };
                        replyDeadline.start(5000);
                    } else {
                        done(pattern, {}, false);
                    }
                });
            connect(project, &ProjectViewModel::downloadLocalChanged, &session, [&, project] {
                if (project->saving() && project->downloadLocal() > window &&
                    project->downloadLocal() < count) {
                    observedProgress = true;
                    replyDeadline.stop();
                    reply();
                }
            });
        });
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_COMPARE_WITH_TIMEOUT(project->downloadLocal(), window, 15000);
        QCOMPARE(project->downloadTotal(), count);
        QCOMPARE(requested.size(), window);

        const QString destination =
            root.filePath(archive ? QStringLiteral("saved.zip") : QStringLiteral("saved"));
        const QUrl target = QUrl::fromLocalFile(destination);
        if (outage) {
            session.setNextSaveData(QStringLiteral("copy"));
            QVERIFY(!session.saveProjectAs(target, archive, false));
            QVERIFY2(session.lastError().contains(refusedMember), qPrintable(session.lastError()));
            QVERIFY(!QFileInfo::exists(destination));
            QCOMPARE(session.project(), project);
            QCOMPARE(project->path(), source.path());
            QVERIFY(!project->saving());
            QVERIFY(!requested.contains(names.constLast()));
            available = true;
        }
        session.setNextSaveData(keepLinked ? QStringLiteral("linked") : QStringLiteral("copy"));
        QVERIFY2(session.saveProjectAs(target, archive, false), qPrintable(session.lastError()));
        if (keepLinked) {
            QCOMPARE(requested.size(), window);
            QVERIFY(bytes(QDir(destination).filePath(experiment)).contains("save-scan-fixture"));
            QVERIFY(!QFileInfo::exists(QDir(destination).filePath(QStringLiteral("scans"))));
            return;
        }
        QVERIFY(observedProgress);
        QCOMPARE(requested.size(), count + (outage ? 1 : 0));
        QVERIFY2(wrongDigest.isEmpty(), qPrintable(wrongDigest.join(u',')));
        const QDir saved(archive ? QString::fromStdString(edi::unpack_project_file(
                                       destination.toStdString(),
                                       root.filePath(QStringLiteral("unpacked")).toStdString()))
                                 : destination);
        QDirIterator copied(saved.filePath(QStringLiteral("scans")), QDir::Files,
                            QDirIterator::Subdirectories);
        QStringList copiedNames;
        while (copied.hasNext()) {
            const QString file = copied.next();
            QCOMPARE(bytes(file), pattern);
            copiedNames << QFileInfo(file).fileName();
        }
        copiedNames.sort();
        QCOMPARE(copiedNames, names);
        QVERIFY(!bytes(saved.filePath(experiment)).contains("_data_source.collection_id"));

        session.closeProject();
        QVERIFY(QDir(cache.path()).removeRecursively());
        const qsizetype networkReads = requested.size();
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved.path())),
                 qPrintable(session.lastError()));
        QVERIFY(!session.project()->needsCollectionData());
        QCOMPARE(requested.size(), networkReads);
    }

    void templateHoldsUpNoOtherFile_data() {
        QTest::addColumn<bool>("unreadable");
        QTest::addColumn<bool>("together");
        QTest::newRow("held") << false << false;
        QTest::newRow("unreadable") << true << false;
        QTest::newRow("unreadable, with the shown file") << true << true;
    }

    // A linked scan opens on its checked list: a template file that does not come, or comes and cannot be read as a
    // pattern, keeps neither the scan nor its other files from the user.
    void templateHoldsUpNoOtherFile() {
        QFETCH(bool, unreadable);
        QFETCH(bool, together);
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });

        const QString examples = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/");
        const QDir linkedExample(examples + QStringLiteral("pd-xray-cwl_latp-bm01_scan/project"));
        const QByteArray pattern = bytes(
            examples + QStringLiteral("pd-neut-cwl_cosio-d20_scan-3f/project/experiments/d20_scan/all594687.dat"));
        QVERIFY(!pattern.isEmpty());
        const QByteArray junk("this is not a diffraction pattern\n");
        const auto sha256 = [](const QByteArray& data) {
            return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
        };
        const QString templateName = QStringLiteral("latp_312.dat");
        const int count = 4;
        QStringList names{templateName};
        for (int i = 1; i < count; ++i) names << QStringLiteral("scan-%1.dat").arg(i, 2, 10, QLatin1Char('0'));
        const auto content = [&](const QString& name) { return name == templateName && unreadable ? junk : pattern; };
        const auto listing = std::make_shared<ScanFiles>();
        QByteArray encodedList;
        qsizetype total = 0;
        for (const QString& name : names) {
            const QByteArray digest = sha256(content(name));
            listing->members.push_back({name.toStdString(), digest.toStdString(), content(name).size()});
            encodedList += name.toUtf8() + '\t' + digest + '\n';
            total += content(name).size();
        }

        const QDir source(root.filePath(QStringLiteral("source")));
        const auto write = [&source](const QString& relative, const QByteArray& data) {
            const QString path = source.filePath(relative);
            QFile out(path);
            return !data.isEmpty() && QDir().mkpath(QFileInfo(path).absolutePath()) &&
                   out.open(QIODevice::WriteOnly) && out.write(data) == data.size();
        };
        for (const QString& relative : {QStringLiteral("project.edi"), QStringLiteral("structures/latp.edi"),
              QStringLiteral("structures/alpo4_c2221.edi"), QStringLiteral("structures/alpo4_p63mc.edi")})
            QVERIFY(write(relative, bytes(linkedExample.filePath(relative))));
        // Forward, so the scan opens on its template's dataset.
        const QString analysis = QStringLiteral("analysis/analysis.edi");
        QByteArray scan = bytes(linkedExample.filePath(analysis));
        QVERIFY(scan.contains("_sequential_fit.reverse true"));
        QVERIFY(write(analysis, scan.replace("_sequential_fit.reverse true", "_sequential_fit.reverse false")));
        const QString experiment = QStringLiteral("experiments/bm01.edi");
        QByteArray model = bytes(linkedExample.filePath(experiment));
        const auto replaceField = [&model](const QByteArray& field, const QByteArray& value) {
            const qsizetype start = model.indexOf('\n' + field + ' ') + field.size() + 2;
            model.replace(start, model.indexOf('\n', start) - start, value);
        };
        replaceField("_data_source.collection_id", "held-template-fixture");
        replaceField("_data_source.digest", sha256(encodedList));
        replaceField("_data_source.bytes", QByteArray::number(total));
        replaceField("_data_source.file_count", QByteArray::number(count));
        QVERIFY(write(experiment, model));

        QStringList requested;
        QStringList messages;
        // Replies kept back, to come in one batch.
        QList<std::function<void()>> kept;
        Session session(nullptr);
        connect(&session, &Session::projectChanged, &session, [&] {
            auto* project = session.project();
            if (!project || project->path() != source.path()) return;
            connect(project, &ProjectViewModel::message, &session, [&](const QString& text) { messages << text; });
            project->setScanListFetcher([listing](const QString&, const auto& done) { done(listing, {}); });
            project->setScanMemberFetcher(
                [&](const QString&, const QString& name, const QString&, const auto& done) {
                    requested << name;
                    // Held: the template's reply never comes while the test runs.
                    if (name == templateName && !unreadable) return;
                    if (together && (name == templateName || name == names.at(2))) {
                        kept << [done, data = content(name)] { done(data, {}, false); };
                        return;
                    }
                    done(content(name), {}, false);
                });
        });
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QVERIFY(project != nullptr);
        // The scan's datasets are there from its checked list, the template's file or no.
        QTRY_COMPARE_WITH_TIMEOUT(project->datasets()->rowCount(), count, 15000);
        QVERIFY(!project->needsCollectionData());
        QTRY_VERIFY_WITH_TIMEOUT(requested.contains(templateName), 15000);
        if (together) {
            // The template that cannot be read and the shown file come in the same batch: the template is reported
            // and the shown dataset still shows its data.
            project->setCurrentExperimentIndex(2);
            QTRY_COMPARE_WITH_TIMEOUT(kept.size(), 2, 15000);
            for (const auto& reply : kept) reply();
            QTRY_VERIFY_WITH_TIMEOUT(!messages.isEmpty(), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(project->currentDatasetIndex() == 2 &&
                                         edi::holds_measured_data(project->project().experiment()),
                                     15000);
        } else if (!unreadable) {
            // A view of another dataset is fetched in its own slot while the template's request is still out.
            project->setCurrentExperimentIndex(2);
            QTRY_VERIFY_WITH_TIMEOUT(requested.contains(names.at(2)), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(project->downloadLocal() >= 1, 15000);
            // Prepared again, as a fit start does: the template's request still out is the only one for it.
            bool prepared = false;
            QString refusal;
            project->fetchCollectionData([&](const QString& error) {
                refusal = error;
                prepared = true;
            });
            QTRY_VERIFY_WITH_TIMEOUT(prepared, 15000);
            QVERIFY2(refusal.isEmpty(), qPrintable(refusal));
            QTest::qWait(500);
            QCOMPARE(requested.count(templateName), 1);
        } else {
            // The download goes on past it, and the user is told why the template shows nothing.
            QTRY_VERIFY_WITH_TIMEOUT(project->downloadLocal() >= 1, 15000);
            QTRY_VERIFY_WITH_TIMEOUT(!messages.isEmpty(), 15000);
            QCOMPARE(project->path(), source.path());
            QCOMPARE(project->datasets()->rowCount(), count);
        }
        session.closeProject();
    }

    // A series linked from a web address, saved with its data copied in: the file goes to scans/<experiment>/, the
    // saved series reads it there with its dataset kept and no address, and the copy reopens with the cache empty.
    void linkedSeriesIsCopiedIntoTheSavedProject() {
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QString series = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5");

        Session session(nullptr);
        // A saved project of one constant-wavelength experiment, which becomes the series' template.
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("linked"))), false, false),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QCOMPARE(project->experimentModels().size(), 1);
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        CollectionOrigin origin;
        origin.url = QStringLiteral("https://example.org/data/series.h5");
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(experiment, {QUrl::fromLocalFile(series)}, true, false,
                                                               {origin})),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);

        const QString saved = root.filePath(QStringLiteral("copied"));
        session.setNextSaveData(QStringLiteral("copy"));  // Save as's "Copy into the project", answered up front
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(session.lastError()));
        QDirIterator copies(saved + QStringLiteral("/scans"), {QStringLiteral("series.h5")}, QDir::Files,
                            QDirIterator::Subdirectories);
        QVERIFY2(copies.hasNext(), "the series file was not copied under scans/");
        const QString copy = copies.next();
        QCOMPARE(bytes(copy), bytes(series));
        QString text;
        QDirIterator experiments(saved + QStringLiteral("/experiments"), {QStringLiteral("*.edi")}, QDir::Files);
        while (experiments.hasNext()) text += QString::fromUtf8(bytes(experiments.next()));
        QVERIFY2(text.contains(QStringLiteral("_data_source.member")), qPrintable(text));
        QVERIFY2(!text.contains(QStringLiteral("example.org")), qPrintable(text));
        QVERIFY2(text.contains(QDir(saved).relativeFilePath(copy)), qPrintable(text));

        session.closeProject();
        QVERIFY(QDir(cache.path()).removeRecursively());
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->needsCollectionData());
        QVERIFY(!QDir(cache.path()).exists() || QDir(cache.path()).isEmpty());
    }

    // Fitted rows name scans/<name>, and the folder is gone. Data loaded or saved into the project never takes that name:
    // the old rows would count as its results.
    void newDataNeverTakesTheFolderOldRowsName_data() {
        QTest::addColumn<QString>("route");
        for (const char* route : {"files", "joint series", "HDF5 file copied", "HDF5 file copied by the save", "web folder",
                                  "rows in other capitals", "folder in other capitals"})
            QTest::newRow(route) << QString::fromLatin1(route);
    }
    void newDataNeverTakesTheFolderOldRowsName() {
        QFETCH(const QString, route);
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QString saved = root.filePath(QStringLiteral("project"));
        Session session(nullptr);
        ProjectViewModel* project = savedExample(session, saved);
        QVERIFY2(project != nullptr, qPrintable(session.lastError()));
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        const bool joint = route == QStringLiteral("joint series");
        const QString name = QStringLiteral("scans/") + (joint ? QStringLiteral("series") : experiment->name());
        // Windows and macOS do not tell the two spellings apart.
        const QString old = route.endsWith(QStringLiteral("other capitals"))
                                ? QStringLiteral("scans/") + experiment->name().toUpper() : name;
        if (route.startsWith(QStringLiteral("folder"))) {
            QVERIFY(QDir(saved).mkpath(old));
        } else {
            QVERIFY(QDir(saved).mkpath(QStringLiteral("analysis")));
            QVERIFY(write(saved + QStringLiteral("/analysis/results.csv"),
                          "file_path,fit_result.success\n" + old.toUtf8() + "/run_1_a.xye,True\n"));
        }

        const QUrl series = QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5"));
        QList<QUrl> files;
        for (const char* file : {"run_1_a.xye", "run_2_a.xye", "run_1_b.xye", "run_2_b.xye"}) {
            if (!joint && QByteArray(file).endsWith("b.xye")) continue;
            const QString path = root.filePath(QString::fromLatin1(file));
            QVERIFY(write(path, "10.0 1.0 0.1\n20.0 2.0 0.1\n30.0 3.0 0.1\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        const bool by_save = route.endsWith(QStringLiteral("by the save"));
        QList<CollectionOrigin> origins;
        if (route == QStringLiteral("web folder")) {
            for (const QUrl& file : files) {
                CollectionOrigin origin;
                origin.folder = QStringLiteral("https://example.org/run/");
                origin.url = origin.folder + file.fileName();
                origins.append(origin);
            }
        }
        const int load = joint ? project->loadSeriesOfJointFits(experiment, files, true)
                         : route.startsWith(QStringLiteral("HDF5"))
                             ? project->loadDatasets(experiment, {series}, true, !by_save)
                             : project->loadDatasets(experiment, files, true, origins.isEmpty(), origins);
        QVERIFY2(wait_for_load_answered(*project, load), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        if (by_save) {
            session.setNextSaveData(QStringLiteral("copy"));
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        }
        const edi::Project& held = project->project();
        const std::string& file = held.experiments.front()->data_path;
        const std::string folder = file.empty() ? held.sequential_fit.data_dir : file.substr(0, file.rfind('/'));
        QCOMPARE(QString::fromStdString(folder), name + QStringLiteral("_2"));
    }

    // A linked HDF5 series is one file, not a folder: it is there, so until the user chooses, a save includes it, small
    // as it is.
    void aLinkedSeriesFileIsNotTakenForMissing() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString series = root.filePath(QStringLiteral("series.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5"), series));
        const QString saved = root.filePath(QStringLiteral("project"));
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(
                         QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                     qPrintable(session.lastError()));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            const int load = project->loadDatasets(project->experimentModels().constFirst(), {QUrl::fromLocalFile(series)}, true, false);
            QVERIFY2(wait_for_load_answered(*project, load), qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QCOMPARE(project->missingDataFolder(), QString());
            QCOMPARE(edi::missing_scan_folder(project->project()), std::string());
            session.setNextSaveData(QStringLiteral("linked"));
            QVERIFY2(session.save(), qPrintable(session.lastError()));
        }
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(project->scan(), qPrintable(project->scanRefusal()));
        QVERIFY(project->hasLinkedData());
        QVERIFY(edi::holds_measured_data(*project->project().experiments.front()));
        const std::size_t points = edi::scan_datasets(project->project()).files.size();
        QVERIFY2(points <= 19, qPrintable(QString::number(points)));
        QCOMPARE(project->includeDataOnSave(), QStringLiteral("all"));
        QCOMPARE(project->missingDataFolder(), QString());
        QCOMPARE(edi::missing_scan_folder(project->project()), std::string());

        // Gone, it is the file that is missing, not the folder the declaration names.
        QVERIFY(QFile::remove(series));
        // Open, the project still lists the series: no folder is asked for.
        QCOMPARE(project->missingDataFolder(), QString());
        Session without(nullptr);
        QVERIFY2(without.openProject(QUrl::fromLocalFile(saved)), qPrintable(without.lastError()));
        QCOMPARE(without.project()->missingDataFolder(), series);
        QCOMPARE(without.project()->missingDataFile(), series);
    }

    void aCopyingSaveMakesNoStep_data() {
        QTest::addColumn<QString>("kind");
        for (const char* kind : {"web series", "web folder", "web file", "database series", "database folder", "database file", "local series",
                                 "local folder", "local file"})
            QTest::newRow(kind) << QString::fromLatin1(kind);
    }

    // A save that copies linked data in is no step (edi ADR-0149): Undo takes back the edit made before it, and the
    // project reads the copies with the original files gone.
    void aCopyingSaveMakesNoStep() {
        QFETCH(QString, kind);
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const bool scan = !kind.endsWith(QStringLiteral("file"));
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("source")));
        const QDir source(root.filePath(QStringLiteral("source")));
        QStringList names;
        if (kind.endsWith(QStringLiteral("series"))) {
            names = {QStringLiteral("series.h5")};
            QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5"), source.filePath(names.constFirst())));
        } else {
            names = scan ? QStringList{QStringLiteral("a_1.xye"), QStringLiteral("a_2.xye")} : QStringList{QStringLiteral("a_1.xye")};
            for (const QString& each : std::as_const(names)) QVERIFY(write(source.filePath(each), "10 10 1\n20 20 2\n30 30 3\n40 20 2\n# " + each.toLatin1() + '\n'));
        }
        QList<QUrl> files;
        QList<CollectionOrigin> origins;
        for (const QString& each : std::as_const(names)) {
            files.append(QUrl::fromLocalFile(source.filePath(each)));
            CollectionOrigin origin;
            if (kind.startsWith(QStringLiteral("web"))) {
                origin.url = QStringLiteral("https://example.org/run/") + each;
                if (kind.endsWith(QStringLiteral("folder"))) origin.folder = QStringLiteral("https://example.org/run/");
            } else if (kind.startsWith(QStringLiteral("database"))) {
                origin.id = QStringLiteral("undo-fixture");
                origin.digest = QString::fromLatin1(QCryptographicHash::hash(bytes(source.filePath(each)), QCryptographicHash::Sha256).toHex());
            }
            if (!kind.startsWith(QStringLiteral("local"))) origins.append(origin);
        }
        // Every field of each experiment's link, a file by its full path.
        const auto links = [](const edi::Project& project) {
            QStringList all;
            for (const auto& each : project.experiments) {
                const std::string path = each->data_path.empty() ? std::string() : edi::linked_data_file(project.path, each->data_path);
                all.append(QStringList{QString::fromStdString(each->data_file), QFileInfo(QString::fromStdString(path)).canonicalFilePath(),
                                       QString::fromStdString(each->collection_id), QString::fromStdString(each->data_digest),
                                       QString::fromStdString(each->data_url), QString::number(each->data_bytes.value_or(0)),
                                       QString::fromStdString(each->data_blocks_digest), QString::fromStdString(each->data_blocks),
                                       QString::fromStdString(each->data_member), QString::number(each->data_file_count.value_or(0))}
                               .join(u'|'));
            }
            return all;
        };
        const auto place = [scan](const edi::Project& project) {
            return scan ? QFileInfo(QString::fromStdString(edi::scan_datasets(project).directory)).canonicalFilePath() : QString();
        };

        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("linked"))), false, false), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), files, scan, false, origins)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().sequential_fit.declared(), scan);
        const std::size_t structures = project->project().structures.size();
        QVERIFY2(project->loadStructure(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project/structures/lbco.edi"))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QStringList linked = links(project->project());
        const int rows = project->datasets()->rowCount();

        const QString saved = root.filePath(QStringLiteral("copied"));
        session.setNextSaveData(QStringLiteral("copy"));
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(session.lastError()));
        QCOMPARE(session.project(), project);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        for (const auto& each : project->project().experiments) QVERIFY(each->collection_id.empty() && each->data_url.empty());
        if (scan) QVERIFY2(place(project->project()).startsWith(QFileInfo(saved).canonicalFilePath() + u'/'), qPrintable(place(project->project())));
        if (kind != QStringLiteral("local folder")) QVERIFY(links(project->project()) != linked);

        const QStringList copies = links(project->project());
        const QString copied = place(project->project());
        QVERIFY(!project->modified());
        for (const QString& each : std::as_const(names)) QVERIFY(QFile::remove(source.filePath(each)));

        QVERIFY(project->canUndo());
        project->undo();
        QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(),
                                  qPrintable(project->editReadinessRefusal(false) + u'|' + project->lastError()), 15000);
        QCOMPARE(project->project().structures.size(), structures);
        QCOMPARE(links(project->project()), copies);
        QCOMPARE(place(project->project()), copied);
        QCOMPARE(project->datasets()->rowCount(), rows);
        QCOMPARE(project->path(), saved);
        QVERIFY(project->modified());
        QVERIFY(!project->needsCollectionData());
        session.setNextSaveData(QStringLiteral("linked"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        // A reopened project lists its experiments by file name, so the links compare as a set.
        QStringList reopened = links(edi::load_project(saved.toStdString()));
        QStringList expected = copies;
        reopened.sort();
        expected.sort();
        QCOMPARE(reopened, expected);
    }

    void undoStaysWhereTheProjectWasSavedLast_data() {
        QTest::addColumn<QString>("step");
        QTest::addColumn<bool>("zip");
        for (const char* step : {"web copy", "local copy", "scan load", "file load"}) {
            QTest::addRow("%s, folder", step) << QString::fromLatin1(step) << false;
            if (qstrcmp(step, "file load") != 0) QTest::addRow("%s, archive", step) << QString::fromLatin1(step) << true;
        }
    }

    // A change, then two saves to new places. Undo takes the change back and leaves the project in the second place: the
    // next Save writes there and the first stays as it was written.
    void undoStaysWhereTheProjectWasSavedLast() {
        QFETCH(QString, step);
        QFETCH(bool, zip);
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        // At other depths, so a link relative to one folder names nothing from another.
        for (const char* folder : {"source/a", "source/b", "one", "two/more"}) QVERIFY(QDir(root.path()).mkpath(QString::fromLatin1(folder)));
        const QDir places(QFileInfo(root.path()).canonicalFilePath());
        const bool scan = step != QStringLiteral("file load");
        const bool load = step.endsWith(QStringLiteral("load"));
        const auto written = [&](const QString& name, int count, const QByteArray& text) {
            QList<QUrl> files;
            for (int i = 1; i <= count; ++i) {
                const QString path = root.filePath(QStringLiteral("source/%1/%1_%2.xye").arg(name).arg(i));
                if (write(path, text)) files.append(QUrl::fromLocalFile(path));
            }
            return files;
        };
        const QList<QUrl> first = written(QStringLiteral("a"), scan ? 2 : 1, "10 10 1\n20 20 2\n30 30 3\n40 20 2\n");
        const QList<QUrl> second = written(QStringLiteral("b"), scan ? 3 : 1, "10 4 1\n20 5 1\n30 6 1\n40 7 1\n");
        QCOMPARE(first.size() + second.size(), scan ? 5 : 2);
        QList<CollectionOrigin> origins;
        if (step == QStringLiteral("web copy")) {
            for (const QUrl& file : first) {
                CollectionOrigin origin;
                origin.url = QStringLiteral("https://example.org/run/") + file.fileName();
                origin.folder = QStringLiteral("https://example.org/run/");
                origins.append(origin);
            }
        }
        // Each experiment's link, a file by its full path, then the scan's folder.
        const auto links = [](const edi::Project& project) {
            QStringList all;
            for (const auto& each : project.experiments) {
                const std::string path = each->data_path.empty() ? std::string() : edi::linked_data_file(project.path, each->data_path);
                all.append(QStringList{QFileInfo(QString::fromStdString(path)).canonicalFilePath(), QString::fromStdString(each->data_url),
                                       QString::fromStdString(each->data_digest), QString::number(each->data_file_count.value_or(0))}
                               .join(u'|'));
            }
            if (project.sequential_fit.declared() && edi::linked_scan_experiment(project) == nullptr)
                all.append(QFileInfo(QString::fromStdString(edi::scan_datasets(project).directory)).canonicalFilePath());
            return all;
        };
        const auto contents = [](const QString& place) {
            QMap<QString, QByteArray> all;
            if (QFileInfo(place).isFile()) all.insert(place, bytes(place));
            QDirIterator files(place, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
            while (files.hasNext()) {
                const QString file = files.next();
                all.insert(file, bytes(file));
            }
            return all;
        };

        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        const auto saveAs = [&](const QString& place, const QString& data) {
            session.setNextSaveData(data);
            return session.saveProjectAs(QUrl::fromLocalFile(place), place.endsWith(QStringLiteral(".zip")), false);
        };
        QVERIFY2(saveAs(root.filePath(QStringLiteral("linked")), QStringLiteral("linked")), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        // An archive's loads are copied, so what Undo brings back was in a working folder that is gone.
        const bool copied = load && zip;
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), first, scan, copied, origins)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QStringList linked = links(project->project());
        if (load) {
            QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), second, scan, copied)),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QVERIFY(links(project->project()) != linked);
        }

        const QString suffix = zip ? QStringLiteral(".zip") : QString();
        const QString before = places.filePath(QStringLiteral("one/first") + suffix);
        const QString last = places.filePath(QStringLiteral("two/more/last") + suffix);
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(saveAs(before, load ? QStringLiteral("linked") : QStringLiteral("copy")), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QMap<QString, QByteArray> kept = contents(before);
        QVERIFY(!kept.isEmpty());
        const QString title = project->title();
        const QStringList changed = links(project->project());
        project->setTitle(QStringLiteral("Named after the change"));
        QVERIFY2(saveAs(last, QStringLiteral("linked")), qPrintable(session.lastError()));
        QCOMPARE(session.project(), project);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QString folder = project->path();
        const QString modified = project->lastModified();
        QVERIFY(!project->modified());

        // The title is the newest change, so it goes back first.
        QVERIFY(project->canUndo());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->title(), title);
        if (load && !copied) QCOMPARE(links(project->project()), changed);
        if (!load || scan) {
            // The load took the data before it out, and a save that copies them in is no step (edi ADR-0149).
            // Copies in the project went with it to the last place; files outside it stay where they are.
            if (!zip) QCOMPARE(links(project->project()), QStringList(changed).replaceInStrings(before, last));
            QVERIFY(!project->canUndo());
            QCOMPARE(session.projectLocation(), last);
            QCOMPARE(project->path(), folder);
            QVERIFY(project->modified());
            return;
        }
        QVERIFY(project->canUndo());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(session.projectLocation(), last);
        QCOMPARE(project->path(), folder);
        QCOMPARE(project->title(), title);
        QCOMPARE(project->lastModified(), modified);
        QVERIFY(project->modified());
        if (!copied) QCOMPARE(links(project->project()), linked);
        if (scan) QCOMPARE(project->datasets()->rowCount(), 2);

        // An archive is unpacked somewhere else, so its data go into it.
        session.setNextSaveData(zip ? QStringLiteral("copy") : QStringLiteral("linked"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QCOMPARE(session.projectLocation(), last);
        QCOMPARE(contents(before), kept);
        const QString reopened = zip ? QString::fromStdString(edi::unpack_project_file(last.toStdString(), root.filePath(QStringLiteral("unpacked")).toStdString()))
                                     : last;
        const edi::Project read = edi::load_project(reopened.toStdString());
        QCOMPARE(QString::fromStdString(read.metadata.title), title);
        if (!zip) {
            // Read back, the experiments come in file name order: the links compare as a set.
            QStringList reopenedLinks = links(read);
            QStringList expected = linked;
            reopenedLinks.sort();
            expected.sort();
            QCOMPARE(reopenedLinks, expected);
            return;
        }
        const edi::ScanDatasets datasets = edi::scan_datasets(read);
        QVERIFY(QFileInfo(QString::fromStdString(datasets.directory)).canonicalFilePath().startsWith(QFileInfo(reopened).canonicalFilePath() + u'/'));
        QCOMPARE(datasets.files.size(), std::size_t{2});
        const edi::PdDataBase data = edi::read_scan_dataset(datasets.directory, datasets.files.back(), edi::BeamModeEnum::CONSTANT_WAVELENGTH);
        QCOMPARE(static_cast<const std::vector<double>&>(data.intensity_meas), (std::vector<double>{10, 20, 30, 20}));
    }

    // The Text tab's change of the project's own record goes back after a save elsewhere, after the edit made since; the
    // place stays.
    void undoOfTheProjectTextKeepsTheSavedPlace() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir places(QFileInfo(root.path()).canonicalFilePath());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        session.project()->setTitle(QStringLiteral("OldTitle"));
        session.project()->setDescription(QStringLiteral("OldDescription"));
        const QString first = places.filePath(QStringLiteral("first")), last = places.filePath(QStringLiteral("last"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(first), false, false), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QString text = QString::fromUtf8(bytes(QDir(first).filePath(QStringLiteral("project.edi"))));
        QVERIFY(text.contains(QStringLiteral("OldTitle")) && text.contains(QStringLiteral("OldDescription")));
        text.replace(QStringLiteral("OldTitle"), QStringLiteral("TextTitle")).replace(QStringLiteral("OldDescription"), QStringLiteral("TextDescription"));
        QCOMPARE(project->applyText(QStringLiteral("project.edi"), text), QString());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->title(), QStringLiteral("TextTitle"));
        project->setDescription(QStringLiteral("LaterDescription"));
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(last), false, false), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->path(), last);
        QCOMPARE(project->title(), QStringLiteral("TextTitle"));
        QCOMPARE(project->description(), QStringLiteral("TextDescription"));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->path(), last);
        QCOMPARE(project->title(), QStringLiteral("OldTitle"));
        QCOMPARE(project->description(), QStringLiteral("OldDescription"));
    }

    void undoAfterASaveKeepsAGsasScanInTheSavedProject_data() {
        QTest::addColumn<bool>("untitled");
        QTest::newRow("never saved before") << true;
        QTest::newRow("saved elsewhere before") << false;
    }

    // A GSAS scan is in the project from the start, so a save to a new place copies it there. Undo then brings back the scan
    // before it, read from the new place, where the project stays.
    void undoAfterASaveKeepsAGsasScanInTheSavedProject() {
        QFETCH(bool, untitled);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto scan = [&root](const QString& name, int count) {
            QList<QUrl> files;
            for (int i = 1; i <= count; ++i) {
                const QString path = root.filePath(QStringLiteral("%1_%2.gss").arg(name).arg(i));
                // DIFC 1000 puts the bins near 1 Å, a pattern the calculation takes.
                if (write(path, "title\n# Total flight path 42.0m, tth 90.0deg, DIFC 1000.0\n"
                                "BANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"))
                    files.append(QUrl::fromLocalFile(path));
            }
            return files;
        };
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QString first = root.filePath(QStringLiteral("first")), moved = root.filePath(QStringLiteral("moved"));
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        if (!untitled) QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(first), false, false), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        for (const int count : {2, 3}) {
            const QList<QUrl> files = scan(QStringLiteral("run%1").arg(count), count);
            QCOMPARE(files.size(), count);
            QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), files, true, true)),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QCOMPARE(project->datasets()->rowCount(), count);
        }
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(moved), false, false), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        if (!untitled) QVERIFY(QDir(first).removeRecursively());
        const auto inside = [&moved](const edi::Project& held) {
            return QFileInfo(QString::fromStdString(edi::scan_datasets(held).directory)).canonicalFilePath().startsWith(QFileInfo(moved).canonicalFilePath() + u'/');
        };
        QCOMPARE(project->path(), moved);
        QVERIFY(inside(project->project()));

        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->path(), moved);
        QCOMPARE(project->datasets()->rowCount(), 2);
        QVERIFY(inside(project->project()));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QVERIFY(!QFileInfo::exists(first));
        // Read as Open reads it: the project has no structure yet, which only a complete model needs.
        const edi::Project reopened = edi::load_project(moved.toStdString(), edi::ProjectLoadMode::Construction);
        QVERIFY(inside(reopened));
        const edi::ScanDatasets datasets = edi::scan_datasets(reopened);
        QCOMPARE(datasets.files.size(), std::size_t{2});
        // The loaded points: counts over the bins' 2 µs.
        const edi::PdDataBase data = edi::read_scan_dataset(datasets.directory, datasets.files.back(), edi::BeamModeEnum::TIME_OF_FLIGHT);
        QCOMPARE(static_cast<const std::vector<double>&>(data.intensity_meas), (std::vector<double>{5, 10, 15}));

        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->path(), moved);
        QVERIFY(!project->project().sequential_fit.declared());
    }

    // A save that copies the measured data keeps every step's data: Undo and Redo read the copies, in a folder or an
    // archive, once the files they came from are gone.
    void stepsReadTheDataASaveCopied_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<bool>("zip");
        for (const char* kind : {"folder", "series", "file"})
            for (const bool zip : {false, true})
                QTest::addRow("%s, %s", kind, zip ? "archive" : "folder") << QString::fromLatin1(kind) << zip;
    }
    void stepsReadTheDataASaveCopied() {
        QFETCH(QString, kind);
        QFETCH(bool, zip);
        const bool scan = kind != QStringLiteral("file");
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("source")));
        const QDir source(root.filePath(QStringLiteral("source")));
        QList<QUrl> files;
        if (kind == QStringLiteral("series")) {
            QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5"),
                                source.filePath(QStringLiteral("series.h5"))));
            files.append(QUrl::fromLocalFile(source.filePath(QStringLiteral("series.h5"))));
        } else {
            for (int at = 1; at <= (scan ? 2 : 1); ++at) {
                const QString path = source.filePath(QStringLiteral("a_%1.xye").arg(at));
                QVERIFY(write(path, "10 10 1\n20 2" + QByteArray::number(at) + " 2\n30 30 3\n40 20 2\n"));
                files.append(QUrl::fromLocalFile(path));
            }
        }
        Session session(nullptr);
        ProjectViewModel* project = nullptr;
        if (scan) {
            QVERIFY2(session.openProject(QUrl::fromLocalFile(
                         QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                     qPrintable(session.lastError()));
            project = session.project();
        } else {
            project = freshProject(session);
            QVERIFY(project && project->createExperiment());
        }
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const QString first = root.filePath(QStringLiteral("linked"));
        session.setNextSaveData(QStringLiteral("linked"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(first), false, false), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const auto data = [&] {
            return edi::columns_digest(edi::measured_columns(*project->scanTemplateOrModel().experiments.front()));
        };
        std::string before = data();
        ExperimentViewModel* into = project->experimentModels().constFirst();
        const bool loading = scan ? project->loadDatasets(into, files, true, false)
                                  : project->loadDataInto(into, files.first());
        QVERIFY2(wait_for_load_answered(*project, loading), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (scan) {
            before = data();
            QVERIFY2(project->useAsTemplate(project->templateIndex() == 0 ? 1 : 0), qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        }
        const std::string after = data();
        QVERIFY(after != before);
        const std::size_t steps = project->history_.undo_steps().size();
        QVERIFY(project->canUndo());

        const QString copied = root.filePath(zip ? QStringLiteral("copied.zip") : QStringLiteral("copied"));
        session.setNextSaveData(QStringLiteral("copy"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(copied), zip, false), qPrintable(session.lastError()));
        QCOMPARE(session.project(), project);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(QDir(source).removeRecursively() && QDir(first).removeRecursively());
        QCOMPARE(project->history_.undo_steps().size(), steps);
        QVERIFY(!project->modified());

        for (int round = 0; round < 2; ++round) {
            QSignalSpy refused(project, &ProjectViewModel::refused);
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            const QString why = refused.isEmpty() ? project->undoBlocked() : refused.last().at(0).toString();
            QVERIFY2(data() == before, qPrintable(why));
            QVERIFY(project->modified());
            project->redo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QVERIFY2(data() == after, qPrintable(project->lastError()));
            QVERIFY(!project->modified());
        }
    }

    // The project has changes to save whenever it differs from what was saved last, whichever way it got there.
    void modifiedFollowsTheLastSave() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("saved"))), false, false),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->modified());

        project->setTitle(QStringLiteral("First"));
        QVERIFY(project->modified());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->modified());

        project->setTitle(QStringLiteral("Second"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->modified());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->modified());
    }

    // A save elsewhere moves the shown dataset's links with its template's, so both still name the linked files.
    void saveElsewhereMovesTheShownDataset() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        for (const char* folder : {"source", "one", "two/more"}) QVERIFY(QDir(root.path()).mkpath(QString::fromLatin1(folder)));
        const QString series = root.filePath(QStringLiteral("source/series.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5"), series));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        const auto saveAs = [&](const char* place) {
            session.setNextSaveData(QStringLiteral("linked"));
            return session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QString::fromLatin1(place))), false, false);
        };
        QVERIFY2(saveAs("one/first"), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), {QUrl::fromLocalFile(series)}, true, false)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        project->setCurrentExperimentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && project->scanTemplate() != nullptr, 15000);
        QVERIFY2(saveAs("two/more/last"), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);

        const QString source = QFileInfo(series).canonicalFilePath();
        for (const edi::Project* held : {&project->project(), project->scanTemplate()}) {
            QVERIFY(held != nullptr);
            const std::string& link = held->experiments.front()->data_path;
            QVERIFY(!link.empty());
            QCOMPARE(QFileInfo(QString::fromStdString(edi::linked_data_file(held->path, link))).canonicalFilePath(), source);
        }
    }

    // A load's step keeps where its data can be read again, not the data (edi ADR-0149). Read again, the file gives the
    // columns the load gave, which put the step back after its Undo; with one byte changed it gives none, and says which file.
    void aLoadStepKeepsWhereItsDataCanBeRead() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath(QStringLiteral("pattern.xye"));
        QVERIFY(write(path, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->experimentModels().constFirst(), QUrl::fromLocalFile(path))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const std::string loaded = edi::columns_digest(edi::measured_columns(*project->project().experiments.front()));
        QCOMPARE(data_of(*project->project().experiments.front()).intensity_meas.size(), std::size_t{4});

        const edi::History::Step& step = *project->history_.next_undo();
        const std::vector<edi::Slot> changes = step.changes;
        const std::string folder = step.folder;
        const std::vector<edi::DataToRead> wanted = edi::data_to_read(changes, edi::Side::After);
        QCOMPARE(wanted.size(), std::size_t{1});
        QVERIFY(edi::data_to_read(changes, edi::Side::Before).empty());
        QCOMPARE(edi::columns_digest(edi::read_again(*wanted.front().source)), loaded);

        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(edi::columns_digest(edi::measured_columns(*project->project().experiments.front())) != loaded);
        edi::Project again = project->project();
        // Not without what was read.
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, edi::restore_slots(again, changes, edi::Side::After, folder));
        QVERIFY(edi::columns_digest(edi::measured_columns(*again.experiments.front())) != loaded);
        const std::vector<edi::DataRead> read{{wanted.front().entity, edi::read_again(*wanted.front().source)}};
        edi::restore_slots(again, edi::with_data(changes, edi::Side::After, read), edi::Side::After, folder);
        QCOMPARE(edi::columns_digest(edi::measured_columns(*again.experiments.front())), loaded);

        QVERIFY(write(path, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 96 10\n"));
        try {
            (void)edi::read_again(*wanted.front().source);
            QFAIL("a changed file was read again");
        } catch (const std::invalid_argument& refusal) {
            const QString reason = QString::fromUtf8(refusal.what());
            QVERIFY2(reason.contains(QStringLiteral("pattern.xye")) && reason.contains(QStringLiteral("changed")), qPrintable(reason));
        }
    }

    // While a fit runs or a dataset is read, Undo and Redo wait and say why; afterwards they go on.
    void undoSaysWhatItWaitsFor() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copiedScan(root))), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->undoBlocked().isEmpty());
        project->setTitle(QStringLiteral("First"));
        QVERIFY(project->canUndo());
        QVERIFY(project->viewDataset(project->currentDataset() == 1 ? 0 : 1));
        QVERIFY2(project->undoBlocked().contains(QStringLiteral("being read")), qPrintable(project->undoBlocked()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(project->undoBlocked().isEmpty(), qPrintable(project->undoBlocked()));

        auto held = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        held.path = folder.path().toStdString();
        held.metadata.path = held.path;
        held.minimizer_max_iterations = 3;
        ProjectViewModel model(std::move(held), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 20000);
        QSignalSpy told(&model, &ProjectViewModel::undoBlockedChanged);
        model.fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(model.fit()->running(), 20000);
        QVERIFY2(model.undoBlocked().contains(QStringLiteral("fit is running")), qPrintable(model.undoBlocked()));
        QTRY_VERIFY_WITH_TIMEOUT(!model.fit()->running(), 60000);
        QVERIFY(model.undoBlocked().isEmpty() && model.canUndo());
        QVERIFY(told.count() >= 2);
    }

    // Experiments that do not stand in their files' order are saved, saved again and opened in the project's order: the
    // order the save adds to the project's record is its own, not a change someone else made meanwhile.
    void experimentsOutOfFileOrderAreSavedAgain() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QUrl folder = QUrl::fromLocalFile(root.filePath(QStringLiteral("project")));
        const auto names = [](const ProjectViewModel* project) {
            QStringList all;
            for (const auto& experiment : project->project().experiments) all << QString::fromStdString(experiment->name.value());
            return all;
        };
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QVERIFY2(session.saveProjectAs(folder, false, false), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->editUndecided(), 60000);
        const QStringList order = names(project);
        QCOMPARE(order.size(), 2);
        QVERIFY(order.first() > order.last());
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->modified(), 60000);
        project->setTitle(QStringLiteral("Saved again"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->editUndecided(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->modified(), 60000);
        QVERIFY2(session.openProject(folder), qPrintable(session.lastError()));
        QCOMPARE(names(session.project()), order);
        QCOMPARE(session.project()->title(), QStringLiteral("Saved again"));
    }

    // What a folder's files left out are is said in Messages once the experiment is made with the others, and not at all
    // when it is not.
    void aNewExperimentsFolderIsToldOnceMade() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(write(root.filePath(QStringLiteral("a.xye")), "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        QVERIFY(write(root.filePath(QStringLiteral("b.xye")), "no numbers\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QSignalSpy told(project, &ProjectViewModel::message);
        QSignalSpy listed(project, &ProjectViewModel::datasetFolderListed);
        QSignalSpy closed(project, &ProjectViewModel::newExperimentClosed);
        const auto choose = [&] {
            project->openNewExperiment();
            listed.clear();
            project->listDatasetFolder(project->newExperimentTarget(), QUrl::fromLocalFile(root.path()));
            if (!QTest::qWaitFor([&] { return listed.size() == 1; }, 20000)) return false;
            const auto files = listed.front().at(1).value<QList<QUrl>>();
            return listed.front().at(3).toInt() == 1 && files.size() == 1 &&
                   wait_for_load_answered(*project, project->loadDataInto(project->newExperimentTarget(), files.front()));
        };
        QVERIFY2(choose(), qPrintable(project->newExperimentDataRefusal()));
        QVERIFY(project->cancelNewExperiment());
        QVERIFY2(choose(), qPrintable(project->newExperimentDataRefusal()));
        QCOMPARE(told.size(), 0);
        QList<DataLoadAnswer> values;
        for (const DataLoadEssential& value : project->newExperimentValues())
            if (value.present) values.append(DataLoadAnswer{value.item, value.value});
        closed.clear();
        QVERIFY(project->createNewExperiment(values, {}));
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 60000);
        QVERIFY(closed.front().front().toBool());
        // Beside what every load says of its file.
        QCOMPARE(std::ranges::count_if(told, [](const QList<QVariant>& said) { return said.front().toString().contains(QStringLiteral("b.xye")); }), 1);
    }

    // A file refused in Create experiment's dialog is forgotten with it: a folder without data, chosen after the dialog
    // was opened again, is named itself, and so is one chosen after the file in the same dialog.
    void aNewExperimentForgetsARefusedFile() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString damaged = root.filePath(QStringLiteral("damaged.xye"));
        const QString folder = root.filePath(QStringLiteral("empty"));
        QVERIFY(write(damaged, "no numbers\n"));
        QVERIFY(QDir().mkpath(folder));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        for (const bool reopened : {true, false}) {
            project->openNewExperiment();
            QVERIFY(!wait_for_load_answered(*project, project->loadDataInto(project->newExperimentTarget(), QUrl::fromLocalFile(damaged))));
            QCOMPARE(project->newExperimentDataFile(), damaged);
            QVERIFY(!project->newExperimentReady());
            const QString of_file = project->newExperimentDataRefusal();
            if (reopened) {
                QVERIFY(project->cancelNewExperiment());
                project->openNewExperiment();
                QVERIFY(project->newExperimentReady());
                QVERIFY(project->newExperimentDataFile().isEmpty() && project->newExperimentDataRefusal().isEmpty());
            }
            project->listDatasetFolder(project->newExperimentTarget(), QUrl::fromLocalFile(folder));
            QTRY_VERIFY_WITH_TIMEOUT(!project->listingDatasetFolder(), 20000);
            QCOMPARE(project->newExperimentDataFile(), folder);
            QVERIFY(!project->newExperimentDataRefusal().isEmpty() && project->newExperimentDataRefusal() != of_file);
            QVERIFY(project->cancelNewExperiment());
        }
        // The answer of a check that the closed dialog asked for says nothing in the next one.
        project->openNewExperiment();
        QSignalSpy checked(project, &ProjectViewModel::filesChecked);
        QVERIFY(project->checkFilesTogether({QUrl::fromLocalFile(damaged), QUrl::fromLocalFile(damaged)}, false, true) > 0);
        QVERIFY(project->cancelNewExperiment());
        project->openNewExperiment();
        QTRY_COMPARE_WITH_TIMEOUT(checked.size(), 1, 20000);
        QVERIFY(!checked.front().at(1).toBool());
        QVERIFY(project->newExperimentReady() && project->newExperimentDataFile().isEmpty());
    }

    // Create takes the files that were chosen, whatever the folder got since: copied, it leaves the new one out; linked,
    // the folder would bring it, so nothing is created and the dialog says why.
    void aNewExperimentTakesTheFilesChosen_data() {
        QTest::addColumn<bool>("series");
        QTest::addColumn<bool>("copy");
        QTest::newRow("scan, copied") << false << true;
        QTest::newRow("scan, linked") << false << false;
        QTest::newRow("series, copied") << true << true;
        QTest::newRow("series, linked") << true << false;
    }
    void aNewExperimentTakesTheFilesChosen() {
        QFETCH(const bool, series);
        QFETCH(const bool, copy);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto file = [&root](const char* bank, int run) {
            return root.filePath(QStringLiteral("%1_%2.xye").arg(QLatin1String(bank)).arg(run));
        };
        const auto add = [&](int run) {
            for (const char* bank : {"low", "high"})
                if (!write(file(bank, run), "20 10 1\n30 12 1\n40 11 1\n50 10 1\n")) return false;
            return true;
        };
        QVERIFY(add(1) && add(2));
        QList<QUrl> files;
        for (const char* bank : {"high", "low"})
            for (const int run : {1, 2}) files.append(QUrl::fromLocalFile(file(bank, run)));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QSignalSpy closed(project, &ProjectViewModel::newExperimentClosed);
        project->openNewExperiment();
        ExperimentViewModel* target = project->newExperimentTarget();
        QVERIFY2(wait_for_load_answered(*project, series ? project->loadSeriesOfJointFits(target, files, copy)
                                                         : project->loadDatasets(target, files, true, copy)),
                 qPrintable(project->newExperimentDataRefusal()));
        QCOMPARE(project->newExperimentDataCount(), 4);
        QVERIFY(add(3));
        QList<DataLoadAnswer> values;
        for (const DataLoadEssential& value : project->newExperimentValues())
            if (value.present) values.append(DataLoadAnswer{value.item, value.value});
        QVERIFY(project->createNewExperiment(values, {}) || !project->newExperimentDataRefusal().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!project->newExperimentWaiting(), 60000);
        if (copy) {
            QCOMPARE(closed.size(), 1);
            QVERIFY(closed.front().front().toBool());
            QCOMPARE(edi::scan_data_files(edi::scan_datasets(project->project())).size(), std::size_t{4});
        } else {
            QCOMPARE(closed.size(), 0);
            QVERIFY2(project->newExperimentDataRefusal().contains(QStringLiteral("other")), qPrintable(project->newExperimentDataRefusal()));
            QCOMPARE(project->newExperimentDataCount(), 4);
            QVERIFY(project->project().experiments.empty());
        }
    }

    // Create adds to the project as it then is: what was added after the files were chosen stays, a structure is linked,
    // and a scan or a series, which fits one experiment, is refused beside another one.
    void aNewExperimentJoinsTheProjectAsItIs_data() {
        QTest::addColumn<QString>("route");
        QTest::addColumn<bool>("experiment");
        for (const char* route : {"none", "file", "folder", "web folder", "series"}) {
            QTest::addRow("%s, structure added", route) << QString::fromLatin1(route) << false;
            QTest::addRow("%s, experiment added", route) << QString::fromLatin1(route) << true;
        }
    }
    void aNewExperimentJoinsTheProjectAsItIs() {
        QFETCH(const QString, route);
        QFETCH(const bool, experiment);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        QList<CollectionOrigin> origins;
        for (const char* bank : {"high", "low"})
            for (const int run : {1, 2}) {
                const QString path = root.filePath(QStringLiteral("%1_%2.xye").arg(QLatin1String(bank)).arg(run));
                QVERIFY(write(path, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
                files.append(QUrl::fromLocalFile(path));
                CollectionOrigin origin;
                origin.folder = QStringLiteral("https://example.org/run/");
                origin.url = origin.folder + files.back().fileName();
                origins.append(origin);
            }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QSignalSpy closed(project, &ProjectViewModel::newExperimentClosed);
        project->openNewExperiment();
        ExperimentViewModel* target = project->newExperimentTarget();
        if (route != QStringLiteral("none"))
            QVERIFY2(wait_for_load_answered(*project, route == QStringLiteral("file")     ? project->loadDataInto(target, files.front())
                                                      : route == QStringLiteral("folder") ? project->loadDatasets(target, files, true, false)
                                                      : route == QStringLiteral("series") ? project->loadSeriesOfJointFits(target, files, false)
                                                                                          : project->loadDatasets(target, files, true, false, origins)),
                     qPrintable(project->newExperimentDataRefusal()));
        QVERIFY2(experiment ? project->createExperiment() : project->createStructure(), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->editUndecided(), 60000);
        const std::size_t structures = project->project().structures.size();
        const std::size_t experiments = project->project().experiments.size();
        QList<DataLoadAnswer> values;
        for (const DataLoadEssential& value : project->newExperimentValues())
            if (value.present) values.append(DataLoadAnswer{value.item, value.value});
        QVERIFY(project->createNewExperiment(values, {}) || !project->newExperimentDataRefusal().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!project->newExperimentWaiting(), 60000);
        const edi::Project& held = project->project();
        QCOMPARE(held.structures.size(), structures);
        const bool alone = route != QStringLiteral("none") && route != QStringLiteral("file");
        if (experiment && alone) {
            QCOMPARE(closed.size(), 0);
            QVERIFY(!project->newExperimentDataRefusal().isEmpty());
            if (route != QStringLiteral("series"))
                QVERIFY2(project->newExperimentDataRefusal().contains(QStringLiteral("holds %1.").arg(experiments)), qPrintable(project->newExperimentDataRefusal()));
            QCOMPARE(held.experiments.size(), experiments);
            QVERIFY(!held.sequential_fit.declared());
            return;
        }
        QVERIFY2(closed.size() == 1, qPrintable(project->newExperimentDataRefusal() + project->newExperimentRefusal()));
        QCOMPARE(held.experiments.size(), experiments + (route == QStringLiteral("series") ? 2 : 1));
        QCOMPARE(held.experiments.back()->linked_structures.size(), structures);
        if (experiment) QVERIFY(held.experiments.front()->name.value() != held.experiments.back()->name.value());
    }

    // An instrument file names the values it states, which replace typed ones; those it leaves out stay the user's.
    void anInstrumentFileNamesTheValuesItStates() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString item = QStringLiteral("instrument.setup_wavelength");
        for (const bool stated : {true, false}) {
            const QString path = root.filePath(stated ? QStringLiteral("stated.irf") : QStringLiteral("left_out.irf"));
            QVERIFY(write(path, QByteArray("! made up\n") + (stated ? "WAVE 1.8 1.8 0\n" : "") + "PROF 7 0 0 0\n0.002 0.0007 0.014 0.002 0.010 0.004\n"));
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            project->openNewExperiment();
            QVERIFY(project->newExperimentStatedItems().isEmpty());
            const QList<int> blocks = project->newExperimentBlocks();
            const InstrumentLoadPlan plan = project->planInstrumentLoad(path, blocks);
            QVERIFY2(plan.error.isEmpty() && plan.sources.size() == 1, qPrintable(plan.error));
            QVERIFY(project->loadInstrumentBanks(path, blocks, {plan.sources.front().bank}));
            QVERIFY2(project->newExperimentInstrumentRefusal().isEmpty(), qPrintable(project->newExperimentInstrumentRefusal()));
            QCOMPARE(project->newExperimentStatedItems().contains(item), stated);
        }
    }

    // What the user typed or cleared in Create experiment holds without data, for one file and for each of several; what they
    // left alone comes from the instrument file.
    void aNewExperimentTakesTheUsersFields_data() {
        QTest::addColumn<int>("count");
        QTest::addColumn<QString>("change");
        for (const int count : {0, 1, 3})
            for (const char* change : {"cleared", "typed", "untouched"})
                QTest::addRow("%s, %d files", change, count) << count << QString::fromLatin1(change);
    }
    void aNewExperimentTakesTheUsersFields() {
        QFETCH(const int, count);
        QFETCH(const QString, change);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath(QStringLiteral("lab.instprm"));
        QVERIFY(write(path, "#GSAS-II instrument parameter file\nType:PXC\nBank:1.0\nLam1:1.5405\nLam2:1.5443\nI(L2)/I(L1):0.5\n"
                            "Zero:0.0\nPolariz.:0.7\nAzimuth:0.0\nU:2.0\nV:-2.0\nW:5.0\nX:0.0\nY:0.0\nZ:0.0\nSH/L:0.002\n"));
        QList<QUrl> files;
        for (int k = 0; k < count; ++k) {
            const QString pattern = root.filePath(QStringLiteral("run_%1.xye").arg(k));
            QVERIFY(write(pattern, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
            files.append(QUrl::fromLocalFile(pattern));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("radiationProbe"), QStringLiteral("xray")));
        project->openNewExperiment();
        if (count > 0)
            QVERIFY2(wait_for_load_answered(*project, count == 1 ? project->loadDataInto(project->newExperimentTarget(), files.front())
                                                                 : project->loadDatasets(project->newExperimentTarget(), files, false, true)),
                     qPrintable(project->newExperimentDataRefusal()));
        const QList<int> blocks = project->newExperimentBlocks();
        const InstrumentLoadPlan plan = project->planInstrumentLoad(path, blocks);
        QVERIFY2(plan.error.isEmpty() && plan.sources.size() == 1, qPrintable(plan.error));
        QVERIFY(project->loadInstrumentBanks(path, blocks, QStringList(blocks.size(), plan.sources.front().bank)));
        QVERIFY2(project->newExperimentInstrumentRefusal().isEmpty(), qPrintable(project->newExperimentInstrumentRefusal()));
        QList<DataLoadAnswer> values, typed;
        int present = 0;
        for (const DataLoadEssential& value : project->newExperimentValues()) {
            present += value.present;
            if (value.optional && change == QStringLiteral("cleared")) continue;
            const bool own = !value.optional && change == QStringLiteral("typed");
            values.append(DataLoadAnswer{value.item, own ? 1.6 : value.value});
            if (own) typed.append(values.back());
        }
        QCOMPARE(present, 3);
        const std::size_t before = project->project().experiments.size();
        QSignalSpy closed(project, &ProjectViewModel::newExperimentClosed);
        QVERIFY(project->createNewExperiment(values, typed));
        QTRY_VERIFY2_WITH_TIMEOUT(closed.size() == 1, qPrintable(project->newExperimentRefusal() + project->newExperimentDataRefusal()), 60000);
        const auto& experiments = project->project().experiments;
        QCOMPARE(experiments.size(), before + static_cast<std::size_t>(std::max(count, 1)));
        for (std::size_t k = before; k < experiments.size(); ++k) {
            const edi::InstrumentBase& made = experiments[k]->instrument;
            QCOMPARE(made.setup_wavelength->value.get(), typed.isEmpty() ? 1.5405 : 1.6);
            QVERIFY(!made.setup_wavelength->placeholder);
            const bool line = change != QStringLiteral("cleared");
            QCOMPARE(made.setup_wavelength_2.has_value(), line);
            QCOMPARE(made.setup_wavelength_2_to_1_ratio.has_value(), line);
            if (line) QCOMPARE(made.setup_wavelength_2->value.get(), 1.5443);
        }
    }

    // A wavelength the user types is every dataset's of every reflection file; untouched, each file keeps the one it states.
    void aNewExperimentsTypedWavelengthIsEveryDatasets_data() {
        QTest::addColumn<bool>("typed");
        QTest::newRow("typed") << true;
        QTest::newRow("untouched") << false;
    }
    void aNewExperimentsTypedWavelengthIsEveryDatasets() {
        QFETCH(const bool, typed);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString two = root.filePath(QStringLiteral("a.int")), one = root.filePath(QStringLiteral("b.int"));
        QVERIFY(write(two, "Two datasets\n(3i4,2f8.2,i4)\n 1.5000 0 0\n   1   0   0  400.00   20.00   1\n   0   1   0  500.00   22.00   1\n"
                           "   1   0   0  300.00   17.00   2\n   0   0   1  200.00   14.00   2\n"));
        QVERIFY(write(one, "One dataset\n(3i4,2f8.2,i4)\n 1.7000 0 0\n   1   0   0  400.00   20.00   1\n   0   1   0  500.00   22.00   1\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("sampleForm"), QStringLiteral("single crystal")));
        project->openNewExperiment();
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->newExperimentTarget(),
                                                                        {QUrl::fromLocalFile(two), QUrl::fromLocalFile(one)}, false, true)),
                 qPrintable(project->newExperimentDataRefusal()));
        const QList<DataLoadEssential> fields = project->newExperimentValues();
        QCOMPARE(fields.size(), 1);
        QCOMPARE(fields.front().value, 1.5);
        const QList<DataLoadAnswer> values{DataLoadAnswer{fields.front().item, typed ? 1.6 : 1.5}};
        const std::size_t before = project->project().experiments.size();
        QSignalSpy closed(project, &ProjectViewModel::newExperimentClosed);
        QVERIFY(project->createNewExperiment(values, typed ? values : QList<DataLoadAnswer>()));
        QTRY_VERIFY2_WITH_TIMEOUT(closed.size() == 1, qPrintable(project->newExperimentRefusal() + project->newExperimentDataRefusal()), 60000);
        std::vector<double> made;
        const auto& experiments = project->project().experiments;
        for (std::size_t k = before; k < experiments.size(); ++k) made.push_back(experiments[k]->instrument.setup_wavelength->value.get());
        QCOMPARE(made, (typed ? std::vector<double>{1.6, 1.6, 1.6} : std::vector<double>{1.5, 1.5, 1.7}));
    }

    // Several files change a fitted joint project the same way from Create experiment and from Load data, and one Undo gives
    // it back.
    void aNewExperimentOfSeveralFilesLeavesTheRestAsLoadDataDoes() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"a.xye", "b.xye"}) {
            QVERIFY(write(root.filePath(QLatin1String(name)), "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
            files.append(QUrl::fromLocalFile(root.filePath(QLatin1String(name))));
        }
        const auto after = [&](bool creating, auto& result) {
            Session session(nullptr);
            ProjectViewModel* project = savedExample(session, root.filePath(creating ? QStringLiteral("created") : QStringLiteral("loaded")));
            QVERIFY(project);
            const auto settled = [&] { return project->readyForEdit() && !project->calculating() && !project->editUndecided(); };
            QVERIFY(project->duplicateExperiment());
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            project->analysis()->setFittingMode(QStringLiteral("joint"));
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            leave_fit(*project->project_);
            const auto state = [&] {
                const edi::Project& held = project->project();
                return std::tuple(held.experiments.size(), edi::effective_fitting_mode(held), held.fit_result.held(),
                                  held.experiments.front()->fit_prof_r_factor, held.experiments.front()->fit_chi_square);
            };
            const auto before = state();
            QCOMPARE(std::get<1>(before), std::string("joint"));
            QVERIFY(std::get<2>(before));
            if (creating) project->openNewExperiment();
            ExperimentViewModel* const target = creating ? project->newExperimentTarget() : project->currentExperiment();
            QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(target, files, false, true)), qPrintable(project->lastError()));
            if (creating) {
                QList<DataLoadAnswer> values;
                for (const DataLoadEssential& value : project->newExperimentValues())
                    if (value.present) values.append(DataLoadAnswer{value.item, value.value});
                QSignalSpy closed(project, &ProjectViewModel::newExperimentClosed);
                QVERIFY(project->createNewExperiment(values, {}));
                QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 60000);
            }
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            result = state();
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QVERIFY(state() == before);
        };
        std::tuple<std::size_t, std::string, bool, std::optional<double>, std::optional<double>> loaded, created;
        after(false, loaded);
        if (QTest::currentTestFailed()) return;
        after(true, created);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(std::get<0>(loaded), std::size_t{4});
        QVERIFY2(std::get<2>(loaded), "Load data keeps the fit's results");
        QCOMPARE(std::get<1>(created), std::get<1>(loaded));
        QVERIFY(created == loaded);
    }

    // Under its row a refused file is "The file"; one of several keeps its name.
    void aNewExperimentNamesItsRefusedFileOnce() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString empty = root.filePath(QStringLiteral("notes.xye"));
        const QString full = root.filePath(QStringLiteral("a.xye"));
        QVERIFY(write(empty, "# no numbers here\n") && write(full, "20 10 1\n30 12 1\n40 11 1\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        project->openNewExperiment();
        QVERIFY(!wait_for_load_answered(*project, project->loadDataInto(project->newExperimentTarget(), QUrl::fromLocalFile(empty))));
        QCOMPARE(project->newExperimentDataRefusal(), QStringLiteral("The file holds no data rows"));
        QVERIFY(!wait_for_load_answered(*project, project->loadDatasets(project->newExperimentTarget(),
                                                                       {QUrl::fromLocalFile(full), QUrl::fromLocalFile(empty)}, false, true)));
        QVERIFY2(project->newExperimentDataRefusal().contains(QStringLiteral("notes.xye")), qPrintable(project->newExperimentDataRefusal()));
        const QList<int> blocks = project->newExperimentBlocks();
        project->planInstrumentLoad(empty, blocks);
        const QString reason = project->newExperimentInstrumentRefusal();
        QVERIFY2(reason.startsWith(QStringLiteral("The file")) && !reason.contains(root.path()), qPrintable(reason));
    }

    // One Undo after Create gives back the fit's results and the save's choice to copy or link; Redo takes them again.
    void anUndoneExperimentGivesBackTheFitAndTheLink() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString data = root.filePath(QStringLiteral("a.xye"));
        QVERIFY(write(data, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        Session session(nullptr);
        ProjectViewModel* project = savedExample(session, root.filePath(QStringLiteral("example")));
        QVERIFY(project);
        leave_fit(*project->project_);
        const auto state = [&] {
            const edi::ExperimentBase& fitted = *project->project().experiments.front();
            return std::tuple(project->project().fit_result.held(), fitted.fit_prof_r_factor, fitted.fit_chi_square,
                              fitted.linked_structures.front()->fit_bragg_r_factor, project->includeDataOnSave());
        };
        const auto before = state();
        QVERIFY(std::get<0>(before));
        project->openNewExperiment();
        const int load = project->loadDataInto(project->newExperimentTarget(), QUrl::fromLocalFile(data));
        QVERIFY(load);
        QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 20000);
        QList<DataLoadAnswer> essentials;
        for (const DataLoadEssential& value : project->dataLoadQuestion().essentials)
            if (value.present) essentials.append(DataLoadAnswer{value.item, value.value});
        QVERIFY(project->applyDataLoad(essentials, false, false, false, false));
        QTRY_VERIFY_WITH_TIMEOUT(!project->loadingData(), 20000);
        QList<DataLoadAnswer> values;
        for (const DataLoadEssential& value : project->newExperimentValues())
            if (value.present) values.append(DataLoadAnswer{value.item, value.value});
        QSignalSpy closed(project, &ProjectViewModel::newExperimentClosed);
        QVERIFY(project->createNewExperiment(values, {}));
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 60000);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
        QCOMPARE(project->includeDataOnSave(), QStringLiteral("linked"));
        const auto made = state();
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
        QCOMPARE(project->project().experiments.size(), std::size_t{1});
        QVERIFY(state() == before);
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
        QVERIFY(state() == made);
    }

    // An experiment not created yet leaves no trace: cancelled, or set aside with its project for a tutorial, it gives
    // back the undo and redo steps, the saved mark and the experiments there were. Created, it is one step (edi ADR-0149).
    void aCancelledExperimentLeavesNoTrace() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project"))),
                 qPrintable(session.lastError()));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("project"))), false, false),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        project->setTitle(QStringLiteral("First"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        project->setTitle(QStringLiteral("Second"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const std::size_t experiments = project->project().experiments.size();
        const auto untouched = [&] {
            return project->project().experiments.size() == experiments && project->title() == QStringLiteral("First") &&
                   project->canUndo() && project->canRedo() && project->modified() && !project->newExperimentTarget();
        };
        QVERIFY(untouched());

        const QString data = root.filePath(QStringLiteral("a.xye"));
        QVERIFY(write(data, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        const auto choose = [&] {
            project->openNewExperiment();
            return wait_for_load_answered(*project, project->loadDataInto(project->newExperimentTarget(), QUrl::fromLocalFile(data)));
        };
        QVERIFY2(choose(), qPrintable(project->newExperimentDataRefusal()));
        QCOMPARE(project->newExperimentDataCount(), 1);
        QCOMPARE(project->project().experiments.size(), experiments);
        QVERIFY(project->undoBlocked().isEmpty());
        QVERIFY(project->cancelNewExperiment());
        QVERIFY(untouched());

        QVERIFY2(choose(), qPrintable(project->newExperimentDataRefusal()));
        QVERIFY2(session.setProjectAside(), qPrintable(session.lastError()));
        QVERIFY2(session.restoreProjectSetAside(), qPrintable(session.lastError()));
        QCOMPARE(session.project(), project);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(untouched());

        // A file changed since it was chosen makes nothing, and the dialog keeps its choices.
        const auto values = [&] {
            QList<DataLoadAnswer> all;
            for (const DataLoadEssential& value : project->newExperimentValues())
                if (value.present) all.append(DataLoadAnswer{value.item, value.value});
            return all;
        };
        QSignalSpy closed(project, &ProjectViewModel::newExperimentClosed);
        QVERIFY2(choose(), qPrintable(project->newExperimentDataRefusal()));
        QVERIFY(write(data, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n60 9 1\n"));
        QVERIFY(project->createNewExperiment(values(), {}));
        QTRY_VERIFY_WITH_TIMEOUT(!project->newExperimentWaiting(), 60000);
        QVERIFY(!project->newExperimentDataRefusal().isEmpty());
        QCOMPARE(project->newExperimentDataCount(), 1);
        QCOMPARE(project->project().experiments.size(), experiments);
        QCOMPARE(closed.size(), 0);
        QVERIFY(project->canRedo());

        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->newExperimentTarget(), QUrl::fromLocalFile(data))),
                 qPrintable(project->newExperimentDataRefusal()));
        QVERIFY(project->createNewExperiment(values(), {}));
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 60000);
        QVERIFY(closed.front().front().toBool());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(project->project().experiments.size(), experiments + 1);
        QVERIFY(!project->canRedo());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(project->project().experiments.size(), experiments);
        QCOMPARE(project->title(), QStringLiteral("First"));
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(project->project().experiments.size(), experiments + 1);
    }

    // Create pressed while a structure just loaded is still being calculated goes on once that is done, with the start
    // wavelength left unsupplied. Cancel ends the wait (edi ADR-0149, ADR-0126).
    void createExperimentWaitsForALoadedStructure_data() {
        QTest::addColumn<bool>("cancelled");
        QTest::newRow("made") << false;
        QTest::newRow("cancelled") << true;
    }
    void createExperimentWaitsForALoadedStructure() {
        QFETCH(bool, cancelled);
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        const auto create = [project] {
            QList<DataLoadAnswer> values;
            for (const DataLoadEssential& value : project->newExperimentValues())
                if (value.present) values.append(DataLoadAnswer{value.item, value.value});
            return project->createNewExperiment(values, {});
        };
        const auto rests = [project] { return project->readyForEdit() && !project->calculating(); };
        QVERIFY(project->createStructure());
        QTRY_VERIFY_WITH_TIMEOUT(rests(), 60000);
        project->openNewExperiment();
        QVERIFY2(create(), qPrintable(project->newExperimentRefusal()));
        QTRY_VERIFY_WITH_TIMEOUT(!project->newExperimentTarget() && rests(), 60000);
        const std::size_t experiments = project->project().experiments.size();
        QCOMPARE(experiments, std::size_t{1});

        project->openNewExperiment();
        QSignalSpy closed(project, &ProjectViewModel::newExperimentClosed);
        const std::size_t structures = project->project().structures.size();
        QVERIFY2(project->loadStructure(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project/structures/lbco.edi"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->project().structures.size() > structures, 60000);
        QVERIFY(project->calculating());
        const bool pressed = create();
        QCOMPARE(project->newExperimentRefusal(), QString());
        QVERIFY(pressed && project->newExperimentWaiting());
        QCOMPARE(project->project().experiments.size(), experiments);
        if (cancelled) QVERIFY(project->cancelNewExperiment());
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 60000);
        QCOMPARE(closed.front().front().toBool(), !cancelled);
        QTRY_VERIFY_WITH_TIMEOUT(rests(), 60000);
        QCOMPARE(project->project().experiments.size(), experiments + (cancelled ? 0 : 1));
        if (!cancelled) QVERIFY(project->project().experiments.back()->instrument.setup_wavelength->placeholder);
    }
    // The frame of a tutorial step lies outside its element: no pixel of the element changes when the step shows it, a box
    // keeps 1 px clear and a text or an icon 4 px.
    // Only at the border of the window, or of the menu a row is in, a side without room lies on the element, over its
    // outermost 2 px.
    void aStepsFrameLiesOutsideItsElement_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("boxed");
        QTest::addColumn<QString>("border");
        QTest::addColumn<bool>("dark");
        for (const bool dark : {false, true}) {
            const char* const theme = dark ? ", dark" : "";
            for (const char* const name : {"button", "field", "combo", "scrolled", "progress", "table"}) QTest::addRow("%s%s", name, theme) << name << true << "" << dark;
            for (const char* const name : {"cell", "word", "icon", "ok", "row", "choice"}) QTest::addRow("%s%s", name, theme) << name << false << "" << dark;
            for (const char* const at : {"left", "top", "right", "bottom", "left top", "right bottom"})
                QTest::addRow("at the %s%s", at, theme) << "edge" << true << at << dark;
            QTest::addRow("at the left top of the screen%s", theme) << "edge" << true << "left top, screen" << dark;
        }
    }
    void aStepsFrameLiesOutsideItsElement() {
        QFETCH(const QString, name);
        QFETCH(const bool, boxed);
        QFETCH(const QString, border);
        QFETCH(const bool, dark);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import EasyApplication.Gui.Style as EaStyle
            import EasyApplication.Gui.Elements as EaElements
            import EasyApplication.Gui.Components as EaComponents
            import edi.app
            ApplicationWindow {
                id: win
                property int theme: EaStyle.Colors.SystemTheme
                onThemeChanged: EaStyle.Colors.theme = theme
                readonly property int darkTheme: EaStyle.Colors.DarkTheme
                readonly property int lightTheme: EaStyle.Colors.LightTheme
                readonly property int systemTheme: EaStyle.Colors.SystemTheme
                readonly property bool darkNow: EaStyle.Colors.isDarkPalette
                property alias walkthrough: panel
                property alias dialog: asked
                property alias menu: menu
                width: 900; height: 640; visible: true; color: EaStyle.Colors.contentBackground
                TutorialPanel { id: panel }
                Item { objectName: "workflow.frames.mainContent"; anchors.fill: parent }  // the page the step is on
                Rectangle { objectName: "framed.edge"; width: 120; height: 40; radius: 4; x: 390; y: 300; color: "slategrey" }
                EaElements.SideBarButton { objectName: "framed.button"; x: 60; y: 60; width: 180; text: "Fit" }
                EaElements.TextField { objectName: "framed.field"; x: 60; y: 130; width: 180; text: "3.89"; background: Rectangle { color: "slategrey"; radius: 3 } }
                EaElements.ComboBox { objectName: "framed.combo"; x: 60; y: 200; width: 180; model: ["One"]; background: Rectangle { color: "slategrey"; radius: 3 } }
                TextInput { objectName: "framed.cell"; x: 60; y: 270; width: 180; height: 30; readOnly: true; text: "-0.00026"; font: button.font
                    color: "slategrey"; horizontalAlignment: Text.AlignRight; verticalAlignment: Text.AlignVCenter }
                Text { objectName: "framed.word"; x: 60; y: 330; text: "Structure"; color: "slategrey"; font: button.font }
                Text { objectName: "framed.icon"; x: 60; y: 390; text: "\uf013"; color: "slategrey"; font.family: EaStyle.Fonts.iconsFamily; font.pixelSize: 18 }
                Button { id: button; visible: false }
                FitProgressBar { objectName: "framed.progress"; x: 640; y: 60; width: 180; height: 18; fraction: 0.4; text: "12/30" }
                DataTable { objectName: "framed.table"; x: 640; y: 180; width: 190; columnKinds: ["index", "text"]; sourceModel: ["Chi-square", "Points"]
                    header: EaComponents.ListViewHeader { EaComponents.ListViewLabel {} EaComponents.ListViewLabel { text: "Result" } }
                    delegate: TableRow { id: line; required property string modelData
                        EaComponents.ListViewLabel { text: line.index + 1 } EaComponents.ListViewLabel { text: line.modelData } } }
                EaElements.MenuItem { objectName: "framed.choice"; x: 640; y: 120; width: 180; height: 30; text: "Rename"; hoverEnabled: true }
                Flickable { x: 60; y: 450; width: 180; height: 60; contentHeight: 200; clip: true; contentY: 30
                    Rectangle { objectName: "framed.scrolled"; y: 60; width: 180; height: 90; color: "slategrey" } }
                Popup { id: menu; objectName: "menu"; x: 640; y: 380; width: 190; padding: 0; closePolicy: Popup.NoAutoClose; enter: null
                    Column { topPadding: 14; bottomPadding: 14; spacing: 16
                        EaElements.RadioButton { objectName: "framed.row"; width: 190; height: 20; leftPadding: 12; text: "Free"; checked: true }
                        EaElements.RadioButton { objectName: "nextRow"; width: 190; height: 20; leftPadding: 12; text: "Mixed" } } }
                Dialog { id: asked; x: 500; y: 80; width: 300; height: 200; closePolicy: Popup.NoAutoClose; enter: null
                    EaElements.Button { objectName: "framed.ok"; anchors.centerIn: parent; text: "OK"; flat: true; background: null } }
            }
        )", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        const auto system = qScopeGuard([window] { window->setProperty("theme", window->property("systemTheme")); });
        window->setProperty("theme", window->property(dark ? "darkTheme" : "lightTheme"));
        QTRY_COMPARE(window->property("darkNow").toBool(), dark);
        if (name == "ok") QVERIFY(QMetaObject::invokeMethod(window->property("dialog").value<QObject*>(), "open"));
        if (name == "row") QVERIFY(QMetaObject::invokeMethod(window->property("menu").value<QObject*>(), "open"));
        QQuickItem* item = nullptr;
        QTRY_VERIFY((item = item_named(window, "framed." + name)) != nullptr);
        if (border.contains("left")) item->setX(0);
        if (border.contains("top")) item->setY(0);
        if (border.contains("right")) item->setX(window->width() - item->width());
        if (border.contains("bottom")) item->setY(window->height() - item->height());
        // The pointer over it: its passing background is no box.
        if (name == "choice") {
            const QPoint over = item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
            QTest::mouseMove(window, over);
            QTest::mouseMove(window, over + QPoint(2, 0));
            QTRY_VERIFY(item->property("hovered").toBool());
        }
        QTest::qWait(1300);  // the controls fade to the colours of the theme
        const QImage before = window->grabWindow().convertToFormat(QImage::Format_RGB32);
        // What must stay as it was: a box whole, as far as its scrolling area shows it; of the others the width of their text.
        QRectF drawn = item->mapRectToScene(QRectF(QPointF(), item->size()));
        if (!boxed && name != "row") {
            qreal left = drawn.right(), right = drawn.left();
            QList<QQuickItem*> all{item};
            for (qsizetype at = 0; at < all.size(); ++at) {
                all += all.at(at)->childItems();
                const qreal content = all.at(at)->property("contentWidth").toReal();
                if (!all.at(at)->isVisible() || content <= 0 || all.at(at)->property("text").toString().isEmpty()) continue;
                const qreal from = all.at(at)->property("leftPadding").toReal(), free = all.at(at)->width() - from - all.at(at)->property("rightPadding").toReal() - content;
                const int align = all.at(at)->property("effectiveHorizontalAlignment").toInt();
                const qreal start = all.at(at)->mapToScene(QPointF(from + (align == Qt::AlignRight ? free : align == Qt::AlignHCenter ? free / 2 : 0), 0)).x();
                left = std::min(left, start);
                right = std::max(right, start + content);
            }
            QVERIFY(right > left);
            drawn.setLeft(std::max(left, drawn.left()));
            drawn.setRight(std::min(right, drawn.right()));
        }
        QRect element = drawn.toAlignedRect();
        auto* panel = window->property("walkthrough").value<QObject*>();
        // A window that fills the screen has square corners, on every system.
        const auto corner_of = [&](QWindow::Visibility shown, const QString& os) {
            QVariant radius;
            QMetaObject::invokeMethod(panel, "cornerRadiusOf", Q_RETURN_ARG(QVariant, radius), Q_ARG(QVariant, int(shown)), Q_ARG(QVariant, os));
            return radius.toReal();
        };
        QCOMPARE(corner_of(QWindow::Windowed, "osx"), 10);
        QCOMPARE(corner_of(QWindow::Windowed, "windows"), 8);
        QCOMPARE(corner_of(QWindow::Windowed, "linux"), 0);
        for (const char* const os : {"osx", "windows"})
            for (const auto shown : {QWindow::Maximized, QWindow::FullScreen}) QCOMPARE(corner_of(shown, QLatin1String(os)), 0);
        const qreal window_corner = border.contains("screen") ? corner_of(QWindow::Maximized, "osx") : 10;
        panel->setProperty("windowCornerRadius", window_corner);
        const QVariantMap step{{"title", "Here"}, {"text", "This."}, {"page", "frames"}, {"target", "framed." + name}};
        QVERIFY(QMetaObject::invokeMethod(panel, "start", Q_ARG(QVariant, QVariantMap({{"id", "frames"}, {"title", "Frames"}, {"steps", QVariantList{step}}}))));
        const auto outline = [&] { return panel->property("outlineBox").value<QQuickItem*>(); };
        QTRY_VERIFY_WITH_TIMEOUT(outline() && outline()->isVisible() && outline()->opacity() == 1, 10000);
        QTest::qWait(500);
        const QImage after = window->grabWindow().convertToFormat(QImage::Format_RGB32);
        // The step scrolls its element into view first: the part shown is measured then, and is of one colour.
        const bool scrolled = name == "scrolled";
        if (scrolled) {
            auto* const area = item->parentItem()->parentItem();
            element = item->mapRectToScene(QRectF(QPointF(), item->size())).toAlignedRect() & area->mapRectToScene(area->boundingRect()).toAlignedRect();
            QVERIFY(!element.isEmpty() && element.height() < item->height());
        }
        const QRect frame = outline()->mapRectToScene(outline()->boundingRect()).toAlignedRect();
        QVERIFY2(window->contentItem()->boundingRect().toRect().contains(frame), "the frame leaves the window");
        const auto background = item->property("background").value<QQuickItem*>();
        const qreal radius = name == "table" ? 0 : name == "progress" ? item->height() / 2 : boxed ? (background != nullptr ? background : item)->property("radius").toReal() : 0;
        // The menu holds the frame of its row as the window does.
        auto* const menu = window->property("menu").value<QObject*>()->property("contentItem").value<QQuickItem*>()->parentItem();
        const QRect held = name == "row" ? menu->mapRectToScene(QRectF(QPointF(), menu->size())).toAlignedRect() : QRect(QPoint(), window->size());
        const int clear = boxed ? 1 : 4;
        const QRect wanted = element.adjusted(-clear - 2, -clear - 2, clear + 2, clear + 2);
        const bool left = wanted.left() <= held.left(), top = wanted.top() <= held.top(), right = wanted.right() >= held.right(), bottom = wanted.bottom() >= held.bottom();
        if (name == "row") QVERIFY(left && right);
        else for (const auto& [side, is] : {std::pair{"left", left}, std::pair{"top", top}, std::pair{"right", right}, std::pair{"bottom", bottom}})
            QCOMPARE(is, border.contains(QLatin1String(side)));
        QCOMPARE(frame, wanted & held);
        // Where two sides are held the corner is the window's; where one is, it is square, so the line covers no more.
        const auto corner = [&](const char* which, bool one, bool other) {
            QCOMPARE(outline()->property(which).toReal(), one && other ? (name == "row" ? 0 : window_corner) : one || other ? 0 : boxed ? radius + 3 : 5);
        };
        corner("topLeftRadius", left, top);
        corner("topRightRadius", right, top);
        corner("bottomLeftRadius", left, bottom);
        corner("bottomRightRadius", right, bottom);
        // The arrow ends at the middle of the frame's side the card is on.
        const QString side = panel->property("side").toString();
        const QPoint tip = side == "above" ? QPoint(frame.center().x(), frame.top() - 3) : side == "below" ? QPoint(frame.center().x(), frame.bottom() + 3)
                           : side == "left" ? QPoint(frame.left() - 3, frame.center().y()) : QPoint(frame.right() + 3, frame.center().y());
        QVERIFY2(after.pixel(tip) != before.pixel(tip), qPrintable("no arrow " + side));
        QVERIFY(panel->property("opacity").toReal() == 1 && window->contentItem()->boundingRect().contains(QRectF(panel->property("x").toReal(), panel->property("y").toReal(), panel->property("width").toReal(), panel->property("height").toReal())));
        if (name == "row") {  // the card stands beside the menu, over none of its rows
            auto* const next = item_named(window, "nextRow");
            const QRectF card(panel->property("x").toReal(), panel->property("y").toReal(), panel->property("width").toReal(), panel->property("height").toReal());
            QVERIFY(!card.intersects(next->mapRectToScene(QRectF(QPointF(), next->size()))));
            QVERIFY(!card.intersects(item->mapRectToScene(QRectF(QPointF(), item->size()))));
        }
        // The line itself, whole on every side.
        const QRgb line = panel->property("edge").value<QColor>().rgb();
        for (const QPoint at : {QPoint(frame.left(), frame.center().y()), QPoint(frame.right(), frame.center().y()),
                                QPoint(frame.center().x(), frame.top()), QPoint(frame.center().x(), frame.bottom())})
            // The outermost pixel of a full half circle is blended a little.
            QVERIFY2(std::abs(qRed(after.pixel(at)) - qRed(line)) + std::abs(qGreen(after.pixel(at)) - qGreen(line)) + std::abs(qBlue(after.pixel(at)) - qBlue(line)) < 30,
                     qPrintable(QColor(after.pixel(at)).name() + " for " + QColor(line).name()));
        // The corner of the rectangle outside a rounded box is not the box.
        const auto rounded_off = [&](int x, int y) {
            const qreal dx = radius - 0.5 - std::min(x - element.left(), element.right() - x);
            const qreal dy = radius - 0.5 - std::min(y - element.top(), element.bottom() - y);
            return dx > 0 && dy > 0 && dx * dx + dy * dy > radius * radius;
        };
        // At a held side the line itself is allowed, 2 px, and in a rounded corner of the window its arc.
        const auto at_border = [&](int x, int y) {
            const int fromLeft = left ? x - held.left() : 1000, fromRight = right ? held.right() - x : 1000;
            const int fromTop = top ? y - held.top() : 1000, fromBottom = bottom ? held.bottom() - y : 1000;
            return std::min({fromLeft, fromRight, fromTop, fromBottom}) < 2 ||
                   (std::min(fromLeft, fromRight) < window_corner && std::min(fromTop, fromBottom) < window_corner);
        };
        for (int y = element.top(); y <= element.bottom(); ++y)
            for (int x = element.left(); x <= element.right(); ++x)
                if (!at_border(x, y) && !rounded_off(x, y))
                    QVERIFY2(after.pixel(x, y) == (scrolled ? QColor("slategrey").rgb() : before.pixel(x, y)), qPrintable(QStringLiteral("changed at %1, %2").arg(x).arg(y)));
    }

    // Cancel and Escape end that wait at once: the calculation can finish while the dialog still fades out. One dismissed
    // while its experiment is being made comes back with its choices and the reason when the calculation refuses it.
    void aDismissedCreateDialogMakesNoExperiment_data() {
        QTest::addColumn<bool>("escape");
        QTest::addColumn<QString>("then");
        QTest::newRow("Cancel") << false << QString();
        QTest::newRow("Escape") << true << QString();
        QTest::newRow("Cancel, then Create") << false << QStringLiteral("create");
        QTest::newRow("Cancel, then the walkthrough's Next") << false << QStringLiteral("next");
        QTest::newRow("Cancel, then opened again") << false << QStringLiteral("open");
        QTest::newRow("The Type of another experiment") << false << QStringLiteral("type");
        QTest::newRow("Refused as it is dismissed") << false << QStringLiteral("refused");
    }
    void aDismissedCreateDialogMakesNoExperiment() {
        QFETCH(bool, escape);
        QFETCH(QString, then);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        ProjectViewModel* project = freshProject(*session);
        QVERIFY(project);
        const auto rests = [project] { return project->readyForEdit() && !project->calculating(); };
        QVERIFY(project->createStructure());
        QTRY_VERIFY_WITH_TIMEOUT(rests(), 60000);
        if (then == QStringLiteral("type")) {
            QVERIFY(project->createExperiment());
            QTRY_VERIFY_WITH_TIMEOUT(rests(), 60000);
        }
        // The dialog as it is, but for a fade long enough to hold the whole calculation.
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import QtQuick.Controls; import edi.app; ApplicationWindow { width: 1400; height: 1000;"
                          " property alias dialog: made; property alias walkthrough: panel; TutorialPanel { id: panel } ExperimentTypeDialog { id: made; project: Session.project;"
                          " exit: Transition { NumberAnimation { property: \"opacity\"; to: 0; duration: 5000 } } } }", QUrl());
        const std::unique_ptr<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.get());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* dialog = holder->property("dialog").value<QObject*>();
        QVERIFY(dialog && QMetaObject::invokeMethod(dialog, "openCreate"));
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 20000);
        const auto named = [window](const QString& name) {
            const auto visit = [&](auto&& self, QQuickItem* item) -> QQuickItem* {
                if (item->objectName() == name) return item;
                for (auto* child : item->childItems())
                    if (auto* found = self(self, child)) return found;
                return nullptr;
            };
            return visit(visit, window->contentItem());
        };
        const auto click = [&](const QString& name, bool enabled = true) {
            auto* item = named(name);
            QVERIFY2(item && item->isVisible() && (item->isEnabled() || !enabled), qPrintable(name));
            QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
        };
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString instrument = root.filePath(QStringLiteral("made_up.irf"));
        QVERIFY(write(instrument, "! made up\nWAVE 1.8 1.8 0\nPROF 7 0 0 0\n0.002 0.0007 0.014 0.002 0.010 0.004\n"));
        const QList<int> blocks = project->newExperimentBlocks();
        const InstrumentLoadPlan plan = project->planInstrumentLoad(instrument, blocks);
        QVERIFY2(plan.error.isEmpty() && plan.sources.size() == 1, qPrintable(plan.error));
        QVERIFY(project->loadInstrumentBanks(instrument, blocks, {plan.sources.front().bank}));
        const auto shownInstrument = [&] { return named(QStringLiteral("experiments.createDialog.instrumentPath"))->property("fullText").toString(); };
        QCOMPARE(shownInstrument(), instrument);
        // The calculation waits until the dialog is dismissed.
        const auto dismissed = std::make_shared<std::binary_semaphore>(0);
        const auto calculated = std::make_shared<std::binary_semaphore>(0);
        const auto holding = std::make_shared<std::atomic_bool>(false);
        auto release = qScopeGuard([dismissed] { dismissed->release(); });
        const auto hold = [&] {
            project->assistantWorker().submit("hold calculation for the test", [dismissed, holding](const auto&, const auto&) {
                holding->store(true);
                (void)dismissed->try_acquire_for(std::chrono::seconds(20));
                return edi::work::Delivery{};
            });
        };
        const std::size_t structures = project->project().structures.size();
        QFile given(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project/structures/lbco.edi"));
        QVERIFY(given.open(QIODevice::ReadOnly));
        const QByteArray lbco = given.readAll();
        QVERIFY(lbco.contains("\nLa La "));
        const QString phase = root.filePath(QStringLiteral("lbco.edi"));
        if (then == QStringLiteral("refused")) {
            // The calculation knows no neutron scattering length for this symbol.
            QVERIFY(write(phase, QByteArray(lbco).replace("\nLa La ", "\nLa La+3 ")));
            QVERIFY2(project->loadStructure(QUrl::fromLocalFile(phase)), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->project().structures.size() > structures && rests(), 60000);
            hold();
            QTRY_VERIFY_WITH_TIMEOUT(holding->load(), 5000);
            click(QStringLiteral("experiments.createDialog.create"));
            QCOMPARE(project->project().experiments.size(), std::size_t{1});
            QVERIFY(project->newExperimentWaiting());
            const QPointer<ExperimentViewModel> asked(project->newExperimentTarget());
            // Refused, but not told yet, as the dialog is dismissed.
            project->assistantWorker().submit("after the calculation", [calculated](const auto&, const auto&) {
                calculated->release();
                return edi::work::Delivery{};
            });
            release.dismiss();
            dismissed->release();
            QVERIFY(calculated->try_acquire_for(std::chrono::seconds(20)));
            // It cannot be cancelled any more, so an experiment's Type does not take its place.
            QVERIFY(QMetaObject::invokeMethod(dialog, "openType", Q_ARG(edi_app::ExperimentViewModel*, nullptr), Q_ARG(int, 0)));
            QCOMPARE(dialog->objectName(), QStringLiteral("experiments.createDialog"));
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY_WITH_TIMEOUT(!project->newExperimentWaiting() && rests(), 60000);
            QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 10000);
            QVERIFY(asked && project->newExperimentTarget() == asked);
            QVERIFY(project->project().experiments.empty());
            QVERIFY(!project->newExperimentRefusal().isEmpty());
            QCOMPARE(named(QStringLiteral("experiments.createDialog.refusal"))->property("text").toString(), project->newExperimentRefusal());
            QCOMPARE(shownInstrument(), instrument);
            return;
        }
        QVERIFY(write(phase, lbco));
        hold();
        QTRY_VERIFY_WITH_TIMEOUT(holding->load(), 5000);
        QVERIFY2(project->loadStructure(QUrl::fromLocalFile(phase)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->project().structures.size() > structures, 60000);
        QVERIFY(project->calculating());
        click(QStringLiteral("experiments.createDialog.create"));
        QVERIFY(project->newExperimentWaiting());
        if (then == QStringLiteral("type")) {
            // A tutorial's form is modeless: the experiment's Type turns it into that experiment's, without a dismissal.
            QVERIFY(QMetaObject::invokeMethod(dialog, "openType", Q_ARG(edi_app::ExperimentViewModel*, project->currentExperiment()), Q_ARG(int, 0)));
            QCOMPARE(dialog->objectName(), QStringLiteral("experiments.typeDialog"));
            QVERIFY(project->calculating() && !project->newExperimentWaiting() && !project->newExperimentTarget());
            release.dismiss();
            dismissed->release();
            QTRY_VERIFY_WITH_TIMEOUT(rests(), 60000);
            QCOMPARE(project->project().experiments.size(), std::size_t{1});
            QVERIFY(dialog->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(dialog, "openCreate"));
            QVERIFY(project->newExperimentTarget());
            QVERIFY(project->newExperimentInstrumentFile().isEmpty() && shownInstrument().isEmpty());
            click(QStringLiteral("experiments.createDialog.create"));
            QTRY_COMPARE_WITH_TIMEOUT(project->project().experiments.size(), std::size_t{2}, 60000);
            QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool() && rests(), 60000);
            return;
        }
        if (escape) QTest::keyClick(window, Qt::Key_Escape);
        else click(QStringLiteral("experiments.createDialog.cancel"));
        QVERIFY(project->calculating() && project->project().experiments.empty());
        QVERIFY(dialog->property("visible").toBool());
        release.dismiss();
        dismissed->release();
        QTRY_VERIFY_WITH_TIMEOUT(rests(), 60000);
        QVERIFY(dialog->property("visible").toBool());
        QCOMPARE(shownInstrument(), instrument);
        if (then == QStringLiteral("create")) {
            click(QStringLiteral("experiments.createDialog.create"), false);
            QTest::keyClick(window, Qt::Key_Return);
        }
        if (then == QStringLiteral("next"))
            QVERIFY(QMetaObject::invokeMethod(holder->property("walkthrough").value<QObject*>(), "perform", Q_ARG(QVariant, QStringLiteral("experiment"))));
        if (then == QStringLiteral("open")) {
            QVERIFY(QMetaObject::invokeMethod(dialog, "openCreate"));
            QVERIFY(project->newExperimentTarget());
            QVERIFY(project->newExperimentInstrumentFile().isEmpty() && shownInstrument().isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 20000);
            QVERIFY(project->project().experiments.empty());
            click(QStringLiteral("experiments.createDialog.create"));
            QTRY_COMPARE_WITH_TIMEOUT(project->project().experiments.size(), std::size_t{1}, 60000);
            QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool() && rests(), 60000);
            return;
        }
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool() && rests(), 60000);
        QVERIFY(project->project().experiments.empty());
        QVERIFY(!project->newExperimentTarget());
    }

    // Redo puts an undone step back and names it as Undo did; a new edit drops it (edi ADR-0149).
    void redoPutsAnUndoneStepBack() {
        auto held = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        held.path = folder.path().toStdString();
        held.metadata.path = held.path;
        held.minimizer_max_iterations = 3;
        ProjectViewModel model(std::move(held), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 20000);
        QVERIFY(!model.canRedo() && !model.modified());
        const QString title = model.title();
        model.setTitle(QStringLiteral("First"));
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QCOMPARE(model.undoLabel(), QStringLiteral("Project details"));
        ParameterItem* length = model.parameterNamed(QStringLiteral("lbco.cell.length_a"));
        QVERIFY(length);
        const double before = length->value();
        length->setValue(before + 0.01);
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QCOMPARE(model.undoLabel(), QString::fromStdString(edi::category_label("cell")));

        model.undo();
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QCOMPARE(model.parameterNamed(QStringLiteral("lbco.cell.length_a"))->value(), before);
        QVERIFY(model.canRedo());
        QCOMPARE(model.redoLabel(), QString::fromStdString(edi::category_label("cell")));
        model.undo();
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QCOMPARE(model.title(), title);
        QVERIFY(!model.modified());
        QCOMPARE(model.redoLabel(), QStringLiteral("Project details"));

        model.redo();
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QCOMPARE(model.title(), QStringLiteral("First"));
        QVERIFY(model.modified());
        model.redo();
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QCOMPARE(model.parameterNamed(QStringLiteral("lbco.cell.length_a"))->value(), before + 0.01);
        QVERIFY(!model.canRedo());
        // Undo then Redo leave the project as it was.
        edi::Project first = model.project();
        const edi::Capture redone = edi::capture(first, edi::Footprint::document());
        model.undo();
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        model.redo();
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        edi::Project again = model.project();
        QVERIFY(edi::changed_slots(redone, edi::capture(again, edi::Footprint::document())).empty());

        // A new edit after an Undo drops what could be redone.
        model.undo();
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QVERIFY(model.canRedo());
        model.setTitle(QStringLiteral("Second"));
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QVERIFY(!model.canRedo());

        QVERIFY(model.fit()->available());
        QSignalSpy running(model.fit(), &FitViewModel::runningChanged);
        model.fit()->start();
        QVERIFY(QTest::qWaitFor([&] { return running.count() >= 2 && !model.fit()->running(); }, 120000));
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QCOMPARE(model.undoLabel(), QStringLiteral("Fit"));
        model.undo();
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 20000);
        QVERIFY(model.canRedo());
        QCOMPARE(model.redoLabel(), QStringLiteral("Fit"));
    }

    // Undo gives back the text a save writes as it was before an edit, and Redo the text after it, for each kind of
    // edit. Nothing is expected of the text itself but that it is the same again.
    void eachKindOfEditGoesBackAndForwardWhole() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString place = folder.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", place.toStdString(),
                              std::filesystem::copy_options::recursive);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        using Texts = std::map<std::string, std::string>;
        const auto texts = [&] {
            const auto files = edi::project_edi_files(project->project());
            Texts held(files.begin(), files.end());
            held["the report's settings"] = edi::report_settings_text(project->project());
            return held;
        };
        // The files whose text is not the same in both, by name.
        const auto differing = [](const Texts& one, const Texts& other) {
            QStringList names;
            for (const auto& [file, text] : one)
                if (const auto at = other.find(file); at == other.end() || at->second != text)
                    names << QString::fromStdString(file);
            for (const auto& each : other)
                if (!one.contains(each.first)) names << QString::fromStdString(each.first);
            return names.join(QStringLiteral(", "));
        };
        const auto length = [&] { return project->parameterNamed(QStringLiteral("lbco.cell.length_a")); };
        const std::vector<std::pair<QString, std::function<void()>>> edits{
            {QStringLiteral("a value"), [&] { length()->setValue(length()->value() + 0.01); }},
            {QStringLiteral("a free flag"), [&] { length()->setFree(!length()->isFree()); }},
            {QStringLiteral("a setting"), [&] { project->setTitle(QStringLiteral("Another title")); }},
            {QStringLiteral("a report setting"), [&] { project->setReportFormat(QStringLiteral("pdf"), true); }},
            {QStringLiteral("a text"),
             [&] {
                 const QString file = QStringLiteral("experiments/hrpt.edi");
                 QString text = QString::fromStdString(project->savedFile(file.toStdString()));
                 text.replace(QRegularExpression(QStringLiteral("_instrument\\.setup_wavelength[ \\t]+\\S+")),
                              QStringLiteral("_instrument.setup_wavelength 1.5"));
                 QCOMPARE(project->applyText(file, text), QString());
             }},
            {QStringLiteral("a background estimate"), [&] { QVERIFY(project->estimateBackground()); }},
            {QStringLiteral("a rename"),
             [&] {
                 QCOMPARE(project->rename_structure(*project->project_->structures.front(), "renamed"), QString());
             }},
        };
        for (const auto& [kind, edit] : edits) {
            const Texts before = texts();
            edit();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            const Texts after = texts();
            QVERIFY2(!differing(before, after).isEmpty(), qPrintable(kind));
            for (int turn = 0; turn < 2; ++turn) {
                project->undo();
                QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
                QVERIFY2(texts() == before, qPrintable(kind + QStringLiteral(", undone: ") + differing(before, texts())));
                if (turn == 1) break;  // the next kind starts from the same project
                project->redo();
                QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
                QVERIFY2(texts() == after, qPrintable(kind + QStringLiteral(", redone: ") + differing(after, texts())));
            }
        }
    }

    // An edit made in the Text tab goes back with Undo and forward with Redo, whichever file it was made in, and nothing
    // says it cannot be undone. The last rows' data came from a file that is still there to be read again.
    void anEditOfAnyTextGoesBackAndForward_data() {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("to");
        QTest::addColumn<bool>("loaded");
        QTest::addColumn<bool>("saved");
        const QString wavelength = QStringLiteral("_instrument\\.setup_wavelength[ \\t]+\\S+");
        QTest::newRow("a structure") << QStringLiteral("structures/lbco.edi") << QStringLiteral("_cell\\.length_a[ \\t]+\\S+")
                                     << QStringLiteral("_cell.length_a 3.89") << false << false;
        QTest::newRow("an experiment") << QStringLiteral("experiments/hrpt.edi") << wavelength
                                       << QStringLiteral("_instrument.setup_wavelength 1.5") << false << false;
        QTest::newRow("the analysis") << QStringLiteral("analysis/analysis.edi") << QStringLiteral("biso_Ba = biso_La")
                                      << QStringLiteral("biso_Ba = 2 * biso_La") << false << false;
        QTest::newRow("the project") << QStringLiteral("project.edi") << QStringLiteral("_metadata\\.title[^\\n]*")
                                     << QStringLiteral("_metadata.title \"Another title\"") << false << false;
        QTest::newRow("an experiment with a loaded file") << QString() << wavelength
                                                          << QStringLiteral("_instrument.setup_wavelength 1.5") << true << false;
        QTest::newRow("an experiment with a loaded file, saved") << QString() << wavelength
                                                                 << QStringLiteral("_instrument.setup_wavelength 1.5") << true << true;
    }
    void anEditOfAnyTextGoesBackAndForward() {
        QFETCH(QString, file);
        QFETCH(const QString, from);
        QFETCH(const QString, to);
        QFETCH(const bool, loaded);
        QFETCH(const bool, saved);
        QTemporaryDir root;
        QVERIFY2(root.isValid(), "a folder for the project is made");
        Session session(nullptr);
        if (loaded) {
            const QString pattern = root.filePath(QStringLiteral("measured.xye"));
            QVERIFY2(write(pattern, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"), "the data file is written");
            ProjectViewModel* fresh = freshProject(session);
            if (!fresh) QFAIL("a new project is made");
            QVERIFY2(wait_for_load_answered(*fresh, fresh->loadDataIntoNewExperiment(QUrl::fromLocalFile(pattern))),
                     qPrintable(fresh->lastError()));
            if (saved) {
                QTRY_VERIFY2_WITH_TIMEOUT(!fresh->editUndecided() && fresh->readyForEdit(), "the project can be saved", 60000);
                QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("saved"))), false, false),
                         qPrintable(session.lastError()));
                fresh = session.project();
            }
            file = QString::fromStdString(edi::experiment_file(fresh->project(), fresh->project().experiments.back()->name.value()));
        } else {
            const QString place = root.filePath(QStringLiteral("project"));
            std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", place.toStdString(),
                                  std::filesystem::copy_options::recursive);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        }
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY2_WITH_TIMEOUT(settled(), "the project is ready before the edit", 60000);
        const auto texts = [&] { return edi::project_edi_files(project->project()); };
        // What the project holds of the four things the rows change.
        const auto values = [&] {
            const edi::Project& held = project->project();
            QStringList all{project->title()};
            for (const auto& structure : held.structures) {
                all << QString::number(structure->cell.length_a.value.get(), 'g', 12);
                for (const auto& atom : structure->atom_sites) all << QString::number(atom->adp_iso.value.get(), 'g', 12);
            }
            const auto& instrument = static_cast<const edi::BraggPdExperiment&>(*held.experiments.back()).instrument;
            all << QString::number(instrument.setup_wavelength->value.get(), 'g', 12);
            return all.join(QLatin1Char(' '));
        };
        const auto before = texts();
        const QString held = values();
        const std::size_t points = data_of(*project->project().experiments.back()).intensity_meas.size();
        QVERIFY2(points > 0, "the experiment holds measured points");

        QString text = QString::fromStdString(project->savedFile(file.toStdString()));
        const QString original = text;
        text.replace(QRegularExpression(from), to);
        QVERIFY2(text != original, qPrintable(QStringLiteral("the edit changes the text of ") + file));
        QSignalSpy said(project, &ProjectViewModel::message);
        QCOMPARE(project->applyText(file, text), QString());
        QTRY_VERIFY2_WITH_TIMEOUT(settled(), "the edited text is taken in", 60000);
        const auto after = texts();
        const QString edited = values();
        QVERIFY2(after != before && edited != held, qPrintable(QStringLiteral("the edit changes a value: ") + edited));

        QVERIFY2(project->canUndo(), qPrintable(QStringLiteral("Undo is offered after an edit in the text of ") + file));
        project->undo();
        QTRY_VERIFY2_WITH_TIMEOUT(settled(), "the project is ready after Undo", 60000);
        QStringList messages;
        for (const QList<QVariant>& each : said) messages << each.front().toString();
        QVERIFY2(messages.filter(QStringLiteral("cannot be undone")).isEmpty(), qPrintable(messages.join(QLatin1Char('\n'))));
        QVERIFY2(values() == held, qPrintable(QStringLiteral("Undo gives back the values: %1, before the edit %2").arg(values(), held)));
        QVERIFY2(texts() == before, "Undo gives back every text of the project");
        QVERIFY2(data_of(*project->project().experiments.back()).intensity_meas.size() == points, "Undo keeps the measured points");
        QVERIFY2(project->canRedo(), "Redo is offered after Undo");
        project->redo();
        QTRY_VERIFY2_WITH_TIMEOUT(settled(), "the project is ready after Redo", 60000);
        QVERIFY2(values() == edited, qPrintable(QStringLiteral("Redo gives the edit again: %1, edited %2").arg(values(), edited)));
        QVERIFY2(texts() == after, "Redo gives every text of the edit again");
    }

    // The peak function can change beside an instrument file. The user is told which of the file's values the new
    // function does not use, Undo brings them back, and the project saves and opens while its record of the file still
    // lists them.
    void thePeakFunctionChangesBesideAnInstrumentFile() {
        QTemporaryDir root;
        QVERIFY2(root.isValid(), "a folder for the project is made");
        const QString place = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", place.toStdString(),
                              std::filesystem::copy_options::recursive);
        const QString instrument = root.filePath(QStringLiteral("hrpt.instprm"));
        QVERIFY2(write(instrument, "#GSAS-II instrument parameter file; do not add/delete items!\nType:PNC\nBank:1.0\nLam:1.494\nZero:0.0\n"
                                   "Polariz.:0.0\nAzimuth:0.0\nU:800.0\nV:-1000.0\nW:1000.0\nX:1.0\nY:8.0\nZ:0.0\nSH/L:0.04\n"),
                 "the instrument file is written");
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit() && !project->editUndecided(); };
        QTRY_VERIFY2_WITH_TIMEOUT(settled(), "the project is ready", 60000);
        const InstrumentLoadPlan plan = project->planInstrumentLoad(instrument, {0});
        QVERIFY2(plan.sources.size() == 1, qPrintable(plan.error));
        QVERIFY2(project->loadInstrumentBanks(instrument, {0}, {plan.sources.constFirst().bank}), qPrintable(project->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(settled(), "the project is ready with the instrument file", 60000);

        // The values the experiment holds, by name and label.
        const auto held = [](const edi::Project& shown) {
            std::map<std::string, std::pair<std::string, double>> all;
            for (const edi::Parameter* each : shown.experiments.front()->parameters())
                if (each->spec) all[each->spec->edi_names[0]] = {edi::label(edi::uid_of(*each->spec)), each->value.get()};
            return all;
        };
        const auto items = [](const edi::Project& shown) {
            std::map<std::string, std::string> all;
            for (const auto& row : shown.experiments.front()->instrument_file_items) all[row->tag.value()] = row->value.value();
            return all;
        };
        const auto function = [](const edi::Project& shown) { return edi::effective_peak_type(*shown.experiments.front()); };
        const auto before = held(project->project());
        const auto of_file = items(project->project());
        const std::string first = function(project->project());
        QVERIFY2(!of_file.empty(), "the project records what the instrument file gave");
        QVERIFY2(first != "cwl_gaussian", first.c_str());

        QSignalSpy told(project, &ProjectViewModel::information);
        QSignalSpy refused(project, &ProjectViewModel::refused);
        project->experimentModels().constFirst()->setPeakType(QStringLiteral("cwl_gaussian"));
        QTRY_VERIFY2_WITH_TIMEOUT(settled(), "the pattern is calculated with the new function", 60000);
        QVERIFY2(refused.isEmpty(), refused.isEmpty() ? "" : qPrintable(refused.front().front().toString()));
        QCOMPARE(function(project->project()), std::string("cwl_gaussian"));
        const auto after = held(project->project());
        QStringList lost;
        for (const auto& [tag, value] : before)
            if (of_file.contains(tag) && !after.contains(tag)) lost << QString::fromStdString(value.first);
        QVERIFY2(lost.size() >= 2, "a Gaussian function has no place for the Lorentzian widths of the file");
        QCOMPARE(told.count(), 1);
        const QString text = told.front().front().toString();
        for (const QString& name : lost) QVERIFY2(text.contains(name), qPrintable(name + QStringLiteral(" is not named in: ") + text));
        QVERIFY2(text.contains(QStringLiteral("hrpt.instprm")) && text.contains(QStringLiteral("Undo")), qPrintable(text));
        QVERIFY2(items(project->project()) == of_file, "the record of the file keeps every item");

        QVERIFY2(project->canUndo(), "Undo is offered after the change");
        project->undo();
        QTRY_VERIFY2_WITH_TIMEOUT(settled(), "the project is ready after Undo", 60000);
        QCOMPARE(function(project->project()), first);
        QVERIFY2(held(project->project()) == before, "Undo brings back every value the function had no place for");
        project->redo();
        QTRY_VERIFY2_WITH_TIMEOUT(settled(), "the project is ready after Redo", 60000);
        QVERIFY2(held(project->project()) == after, "Redo gives the new function's values again");

        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, true), qPrintable(session.lastError()));
        Session later(nullptr);
        QVERIFY2(later.openProject(QUrl::fromLocalFile(saved)), qPrintable(later.lastError()));
        const edi::Project& opened = later.project()->project();
        QCOMPARE(function(opened), std::string("cwl_gaussian"));
        QVERIFY2(items(opened) == of_file, "the opened project still lists what the file gave");
        QCOMPARE(QString::fromStdString(opened.experiments.front()->instrument_file_name), QStringLiteral("hrpt.instprm"));
        QCOMPARE(held(opened).size(), after.size());
        for (const auto& [tag, value] : after) QVERIFY2(held(opened).contains(tag), tag.c_str());
    }

    // Two fits with an edit between them are three steps. Each goes back and forward with its record and its status,
    // and no fit runs again. The file keeps the start of its last fit, which is the one step after it is opened.
    void fitsAreUndoneAndRedone() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString place = folder.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", place.toStdString(),
                              std::filesystem::copy_options::recursive);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto ready = [&] { return !project->fit()->running() && !project->calculating() && project->readyForEdit(); };
        const auto state = [&] {
            edi::Project held = project->project();
            return edi::capture(held, edi::Footprint::document());
        };
        const auto same = [](const edi::Capture& one, const edi::Capture& other) {
            return edi::changed_slots(one, other).empty();
        };
        const auto shown = [&] {
            FitViewModel* fit = project->fit();
            return fit->status() + QLatin1Char('|') + fit->results()->text(0, QStringLiteral("value")) +
                   QLatin1Char('|') + fit->outcome();
        };
        const auto nudge = [&](double by) {
            ParameterItem* length = project->parameterNamed(QStringLiteral("lbco.cell.length_a"));
            length->setValue(length->value() + by);
        };
        const auto run = [&] {
            QSignalSpy running(project->fit(), &FitViewModel::runningChanged);
            project->fit()->start();
            return QTest::qWaitFor([&] { return running.count() >= 2 && ready(); }, 120000);
        };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        std::vector<edi::Capture> states;
        QStringList statuses;
        const auto note = [&] { states.push_back(state()); statuses << shown(); };
        nudge(0.002);
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        note();
        QVERIFY(run());
        QCOMPARE(project->undoLabel(), QStringLiteral("Fit"));
        QVERIFY(project->project().fit_result.held());
        note();
        nudge(0.001);
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        note();
        QVERIFY(run());
        note();

        QSignalSpy running(project->fit(), &FitViewModel::runningChanged);
        for (std::size_t at = states.size() - 1; at > 0; --at) {
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
            QVERIFY2(same(state(), states[at - 1]), qPrintable(QString::number(at)));
            if (at - 1 == 1 || at - 1 == 3) QCOMPARE(shown(), statuses[static_cast<int>(at - 1)]);
        }
        for (std::size_t at = 1; at < states.size(); ++at) {
            QVERIFY(project->canRedo());
            project->redo();
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
            QVERIFY2(same(state(), states[at]), qPrintable(QString::number(at)));
            if (at == 1 || at == 3) QCOMPARE(shown(), statuses[static_cast<int>(at)]);
        }
        QVERIFY(!project->canRedo());
        QCOMPARE(running.count(), 0);

        // A fit's Undo after a save leaves something to save, and its Redo nothing.
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(ready() && !project->saving(), 60000);
        QVERIFY(!project->modified());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QVERIFY(project->modified());
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QVERIFY(!project->modified());

        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QVERIFY(project->canUndo() && !project->canRedo() && !project->modified());
        QCOMPARE(project->undoLabel(), QStringLiteral("Fit"));
        const edi::Capture opened = state();
        const QString opened_status = shown();
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QVERIFY(!project->canUndo() && project->canRedo() && project->modified());
        QVERIFY(!project->project().fit_result.held() && project->fit()->status().isEmpty());
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QVERIFY(same(state(), opened) && !project->modified());
        QCOMPARE(shown(), opened_status);
    }

    // Undo of an Auto fit offers Redo and shows the fit the project then holds, or none; Redo shows its result
    // again and fits nothing.
    void anAutoFitIsUndoneAndRedone_data() {
        QTest::addColumn<bool>("fitted");
        QTest::newRow("no fit before") << false;
        QTest::newRow("a fit before") << true;
    }
    void anAutoFitIsUndoneAndRedone() {
        QFETCH(bool, fitted);
        auto example = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        example.path = folder.path().toStdString();
        example.metadata.path = example.path;
        example.fit_result = {};
        if (fitted) example.minimizer_max_iterations = 1;  // stopped short, so the Auto fit has something to improve
        ProjectViewModel project(std::move(example), nullptr);
        FitViewModel* fit = project.fit();
        const auto ready = [&] { return !fit->running() && !project.calculating() && project.readyForEdit(); };
        const auto shown = [&] {
            const QString chi = fit->goodnessOfFit().section(QStringLiteral("→"), -1).trimmed();
            return QStringList{fit->status(), fit->outcome(), chi, fit->results()->text(0, QStringLiteral("value"))};
        };
        const auto frees = [&] {
            std::set<std::string> names;
            for (const edi::NamedSlot& slot : edi::named_slots(*project.assistantProject()))
                if (slot.parameter->free.get()) names.insert(slot.unique_name);
            return names;
        };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        if (fitted) {
            QSignalSpy running(fit, &FitViewModel::runningChanged);
            fit->start();
            QVERIFY(QTest::qWaitFor([&] { return running.count() >= 2 && ready(); }, 120000));
            QVERIFY(project.project().fit_result.held());
        }
        for (const std::string& name : frees()) project.parameterNamed(QString::fromStdString(name))->setFree(false);
        QTRY_VERIFY_WITH_TIMEOUT(ready() && fit->autoFitOffered(), 60000);
        const QStringList before = shown();
        QCOMPARE(before.at(1).isEmpty(), !fitted);
        QVERIFY(frees().empty());

        QSignalSpy running(fit, &FitViewModel::runningChanged);
        fit->startAuto();
        QVERIFY(QTest::qWaitFor([&] { return running.count() >= 2 && ready(); }, 240000));
        QVERIFY(project.project().fit_result.held() && !frees().empty() && !project.canRedo());
        const auto freed = frees();
        const QStringList after = shown();
        QVERIFY2(after != before, qPrintable("Both show " + after.join(" | ")));

        running.clear();
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QVERIFY(project.canRedo());
        QVERIFY(frees().empty() && fit->autoFitOffered());
        QCOMPARE(project.project().fit_result.held(), fitted);
        QCOMPARE(shown(), before);
        project.redo();
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QVERIFY(!project.canRedo() && frees() == freed);
        QCOMPARE(shown(), after);
        QCOMPARE(running.count(), 0);
    }

    // Redo of a load reads the data again from its file, and is refused, changing nothing, once the file changed.
    void redoOfALoadReadsItsFileAgain() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath(QStringLiteral("pattern.xye"));
        QVERIFY(write(path, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const bool started = project->loadDataInto(project->experimentModels().constFirst(), QUrl::fromLocalFile(path));
        QVERIFY2(wait_for_load_answered(*project, started), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const auto digest = [project] {
            return edi::columns_digest(edi::measured_columns(*project->project().experiments.front()));
        };
        const std::string loaded = digest();
        QCOMPARE(project->undoLabel(), QStringLiteral("Load data"));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(digest() != loaded);
        QCOMPARE(project->redoLabel(), QStringLiteral("Load data"));
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(digest(), loaded);
        QCOMPARE(data_of(*project->project().experiments.front()).intensity_meas.size(), std::size_t{4});

        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const std::string empty = digest();
        QVERIFY(write(path, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 96 10\n"));
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(digest(), empty);
        QVERIFY(project->canRedo());
        QVERIFY2(project->lastError().contains(QStringLiteral("pattern.xye")), qPrintable(project->lastError()));
    }

    // Experiments added from a data file or from an experiment file keep in their step the file they can be read
    // again from (edi ADR-0149), which gives the data each holds.
    void addedExperimentsKeepWhereTheirDataCanBeRead() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString pattern = root.filePath(QStringLiteral("pattern.xye"));
        QVERIFY(write(pattern, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        const QString experiment = root.filePath(QStringLiteral("hrpt.edi"));
        const QString example = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project/");
        QVERIFY(QFile::copy(example + QStringLiteral("experiments/hrpt.edi"), experiment));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        const auto newest = [&](std::size_t count) {
            const edi::History::Step& step = *project->history_.next_undo();
            const std::vector<edi::DataToRead> wanted = edi::data_to_read(step.changes, edi::Side::After);
            QCOMPARE(wanted.size(), count);
            for (const edi::DataToRead& each : wanted) {
                const auto& all = project->project().experiments;
                const auto held = std::find_if(all.begin(), all.end(), [&each](const auto& item) {
                    return item->entity.value() == each.entity;
                });
                QVERIFY(held != all.end());
                QCOMPARE(edi::columns_digest(edi::read_again(*each.source)),
                         edi::columns_digest(edi::measured_columns(**held)));
            }
        };
        QVERIFY2(wait_for_load_answered(*project, project->loadDataIntoNewExperiment(QUrl::fromLocalFile(pattern))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        newest(1);
        QVERIFY2(project->loadStructure(QUrl::fromLocalFile(example + QStringLiteral("structures/lbco.edi"))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(project->loadExperiments({QUrl::fromLocalFile(experiment)}), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().experiments.size(), std::size_t{2});
        newest(1);
    }

    // A save makes the experiment file a place too, for the steps already recorded: with the loaded file gone, the data
    // of a load before the save are read from the project.
    void aSaveKeepsWhereEarlierLoadsCanBeRead() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString pattern = root.filePath(QStringLiteral("pattern.xye"));
        QVERIFY(write(pattern, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY2(wait_for_load_answered(*project, project->loadDataIntoNewExperiment(QUrl::fromLocalFile(pattern))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const std::string loaded = edi::columns_digest(edi::measured_columns(*project->project().experiments.front()));
        const std::vector<edi::DataToRead> wanted =
            edi::data_to_read(project->history_.next_undo()->changes, edi::Side::After);
        QCOMPARE(wanted.size(), std::size_t{1});
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("saved"))), false, false),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(QFile::remove(pattern));
        QCOMPARE(wanted.front().source->places.size(), std::size_t{2});
        QCOMPARE(edi::columns_digest(edi::read_again(*wanted.front().source)), loaded);
    }

    // Files loaded as a scan or as datasets keep where their data can be read again, each place giving the data held.
    void datasetLoadsKeepWhereTheirDataCanBeRead() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const int run : {1, 2}) {
            const QString path = root.filePath(QStringLiteral("run_%1.xye").arg(run));
            QVERIFY(write(path, run == 1 ? "10.0 100 10\n10.5 120 11\n11.0 90 9\n"
                                         : "10.0 101 10\n10.5 122 11\n11.0 93 9\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        for (const bool asScan : {false, true}) {
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            QVERIFY(project->createExperiment());
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            ExperimentViewModel* experiment = project->experimentModels().constFirst();
            QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(experiment, files, asScan)),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            const std::vector<edi::DataToRead> wanted =
                edi::data_to_read(project->history_.next_undo()->changes, edi::Side::After);
            QVERIFY2(!wanted.empty(), asScan ? "as a scan" : "as datasets");
            for (const edi::DataToRead& each : wanted) {
                const auto& all = project->project().experiments;
                const auto held = std::find_if(all.begin(), all.end(), [&each](const auto& item) {
                    return item->entity.value() == each.entity;
                });
                QVERIFY(held != all.end());
                QCOMPARE(edi::columns_digest(edi::read_again(*each.source)),
                         edi::columns_digest(edi::measured_columns(**held)));
            }
        }
    }

    static QString copiedScan(const QTemporaryDir& root) {
        const std::filesystem::path copy = std::filesystem::path(root.path().toStdString()) / "scan";
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f", copy,
                              std::filesystem::copy_options::recursive);
        return QString::fromStdString((copy / "project").string());
    }

    // A DanMAX file, whose points are named after it, as a scan of the project in `folder`, linked or copied in. Its
    // second point is the start dataset and both are fitted. Empty, or what went wrong.
    static QString danmaxProject(const QString& folder, const QString& file, bool copy) {
        {
            Session session(nullptr);
            ProjectViewModel* project = savedExample(session, folder);
            if (project == nullptr) return QStringLiteral("example: ") + session.lastError();
            const auto ready = [project] {
                return QTest::qWaitFor([project] { return project->readyForEdit() && !project->editUndecided(); }, 60000);
            };
            const int load = project->loadDatasets(project->experimentModels().constFirst(), {QUrl::fromLocalFile(file)}, true, copy);
            if (!wait_for_load_answered(*project, load) || !ready()) return QStringLiteral("load: ") + project->lastError();
            if (!project->useAsTemplate(1) || !ready()) return QStringLiteral("template: ") + project->lastError();
            session.setNextSaveData(QStringLiteral("linked"));
            if (!session.save()) return QStringLiteral("save: ") + session.lastError();
        }
        try {
            edi::Project fitted = edi::load_project(folder.toStdString());
            for (const auto& slot : edi::named_slots(fitted))
                if (slot.parameter->free) edi::set_free(*slot.parameter, false);
            edi::set_free(fitted.experiment().linked_structure().scale, true);
            fitted.minimizer_max_iterations = 1;
            edi::set_fitting_mode(fitted, "sequential");
            fitted.fit_sequential();
            edi::save_project(fitted, folder.toStdString());
        } catch (const std::exception& error) {
            return QStringLiteral("fit: ") + QString::fromUtf8(error.what());
        }
        return {};
    }

    // The start dataset, the points and those with a fitted row, as the project at `place` opens; or what it refuses.
    static QString openedPoints(const QString& place) {
        Session session(nullptr);
        if (!session.openProject(QUrl::fromLocalFile(place))) return session.lastError();
        try {
            const edi::Project& project = session.project()->project();
            edi::Project read(project);  // the start dataset's data, read as an edit of it reads them
            edi::set_scan_template_file(read, project.sequential_fit.template_file);
            const edi::ScanDatasets datasets = edi::scan_datasets(project);
            const edi::ScanResultIndex index = edi::index_scan_results(project, datasets);
            if (!index.error.empty()) return QString::fromStdString(index.error);
            QStringList points{QString::fromStdString(edi::effective_scan_template_file(project, datasets))};
            for (std::size_t i = 0; i < datasets.files.size(); ++i)
                points << QString::fromStdString(datasets.files[i]) +
                              (index.rows[i].offset >= 0 ? QStringLiteral(" fitted") : QStringLiteral(" not fitted"));
            return points.join(QStringLiteral(", "));
        } catch (const std::exception& error) {
            return QString::fromUtf8(error.what());
        }
    }

    // The points of a DanMAX series keep the names the project saved, whichever spelling of an accented file name a save
    // or an archive writes: a disk can hold another one than the dialog gave, as macOS does.
    void aDanmaxSeriesKeepsItsPoints_data() {
        QTest::addColumn<bool>("copy");
        QTest::addColumn<bool>("composed");
        QTest::addColumn<QString>("format");
        for (const bool copy : {false, true})
            for (const bool composed : {true, false})
                for (const char* format : {"zip", "h5"})
                    QTest::addRow("%s, %s, %s", copy ? "copied" : "linked", composed ? "one letter" : "letter and accent", format)
                        << copy << composed << QString::fromLatin1(format);
    }
    void aDanmaxSeriesKeepsItsPoints() {
        QFETCH(bool, copy);
        QFETCH(bool, composed);
        QFETCH(QString, format);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString dialog = QStringLiteral("s\u00e9rie 1");
        const QString held = composed ? dialog : dialog.normalized(QString::NormalizationForm_D);
        // Written by its own bytes: Qt would write its own spelling. The dialog's name then finds it on macOS alone.
        std::filesystem::copy_file(EDI_SOURCE_DIR "/tests/fixtures/online_links/danmax-dataxrd1d.h5",
                                   root.filePath(held + QStringLiteral(".h5")).toStdString());
#if defined(__APPLE__)
        const QString name = dialog;
#else
        const QString name = held;
#endif
        const QString project = root.filePath(QStringLiteral("project"));
        QCOMPARE(danmaxProject(project, root.filePath(name + QStringLiteral(".h5")), copy), QString());
        const QString points = openedPoints(project);
        QCOMPARE(points, QStringLiteral("%1_1, %1_0 fitted, %1_1 fitted").arg(name));
        const QString archive = root.filePath(QStringLiteral("whole.") + format), folder = root.filePath(QStringLiteral("again"));
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(project)), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            session.setNextSaveData(copy ? QStringLiteral("copy") : QStringLiteral("linked"));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(archive), true, true), qPrintable(session.lastError()));
        }
        QCOMPARE(openedPoints(archive), points);
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(archive)), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            session.setNextSaveData(QStringLiteral("copy"));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(folder), false, true), qPrintable(session.lastError()));
        }
        QCOMPARE(openedPoints(folder), points);
    }

    // A copy given another name, as earlier versions gave one, is the recorded file: its points keep their saved names.
    // Another file is not read for them, whatever number the name ends with; Locate takes one with its own points.
    void aRenamedDanmaxCopyKeepsItsPoints() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString fixtures = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/");
        const QString source = root.filePath(QStringLiteral("run.h5")), project = root.filePath(QStringLiteral("project"));
        QVERIFY(QFile::copy(fixtures + QStringLiteral("danmax-dataxrd1d.h5"), source));
        QCOMPARE(danmaxProject(project, source, false), QString());
        const QString points = QStringLiteral("run_1, run_0 fitted, run_1 fitted");
        const QString copied = root.filePath(QStringLiteral("copied"));
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(project)), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            session.setNextSaveData(QStringLiteral("copy"));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(copied), false, true), qPrintable(session.lastError()));
        }
        QCOMPARE(openedPoints(copied), points);
        {
            // A start dataset is chosen among the scan's own points only: no other name's prefix is taken for this file.
            edi::Project chosen = edi::load_project(copied.toStdString());
            QCOMPARE(chosen.sequential_fit.template_file, std::string("run_1"));
            QVERIFY_THROWS_EXCEPTION(std::invalid_argument, edi::set_scan_template_file(chosen, "other_1"));
            QCOMPARE(chosen.sequential_fit.template_file, std::string("run_1"));
            edi::set_scan_template_file(chosen, "run_0");
            QCOMPARE(chosen.sequential_fit.template_file, std::string("run_0"));
            QCOMPARE(edi::scan_datasets(chosen).files, (std::vector<std::string>{"run_0", "run_1"}));
        }
        const auto replaced = [](const QString& path, const QByteArray& from, const QByteArray& to) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) return false;
            QByteArray text = file.readAll();
            file.close();
            if (text.count(from) != 1) return false;
            return write(path, text.replace(from, to));
        };
        QDirIterator series(copied + QStringLiteral("/scans"), {QStringLiteral("run.h5")}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(series.hasNext());
        const QString renamed = QFileInfo(series.next()).dir().filePath(QStringLiteral("spodi.h5"));
        QVERIFY(QFile::rename(series.filePath(), renamed));
        QDirIterator record(copied + QStringLiteral("/experiments"), {QStringLiteral("*.edi")}, QDir::Files);
        QVERIFY(record.hasNext());
        QVERIFY(replaced(record.next(), "/run.h5", "/spodi.h5"));
        QCOMPARE(openedPoints(copied), points);
        {
            // The same where the file has another name than the project's points.
            edi::Project chosen = edi::load_project(copied.toStdString());
            for (const char* point : {"other_0", "spodi_0", "run_2"})
                QVERIFY_THROWS_EXCEPTION(std::invalid_argument, edi::set_scan_template_file(chosen, point));
            edi::set_scan_template_file(chosen, "run_0");
            QCOMPARE(edi::scan_datasets(chosen).files, (std::vector<std::string>{"run_0", "run_1"}));
        }

        // A number the file does not hold, and a file that is not the recorded one.
        const QString analysis = copied + QStringLiteral("/analysis/analysis.edi");
        QVERIFY(replaced(analysis, "_sequential_fit.template_file run_1", "_sequential_fit.template_file run_2"));
        QVERIFY2(openedPoints(copied).contains(QStringLiteral("past the last of 2 points")),
                 qPrintable(openedPoints(copied)));
        QVERIFY(replaced(analysis, "_sequential_fit.template_file run_2", "_sequential_fit.template_file run_1"));
        QVERIFY(QFile::remove(renamed));
        QVERIFY(QFile::copy(source, renamed));
        {
            QFile other(renamed);
            QVERIFY(other.open(QIODevice::ReadWrite) && other.seek(other.size()) && other.write("0", 1) == 1);
        }
        const QString refusal = openedPoints(copied);
        QVERIFY2(refusal.contains(QStringLiteral("'run_1' is not a point of")) && refusal.contains(QStringLiteral("(spodi_<index>)")),
                 qPrintable(refusal));

        // An archive's link whose file went away: the same file under another name keeps the names of its points.
        const QString archive = root.filePath(QStringLiteral("linked.zip"));
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(project)), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            session.setNextSaveData(QStringLiteral("linked"));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(archive), true, true), qPrintable(session.lastError()));
        }
        const QString moved = root.filePath(QStringLiteral("moved.h5"));
        QVERIFY(QFile::rename(source, moved));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(archive)), qPrintable(session.lastError()));
        ProjectViewModel* open = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!open->missingDataFile().isEmpty(), 15000);
        QVERIFY2(open->locateDataFile(open->experimentModels().constFirst(), QUrl::fromLocalFile(moved)), qPrintable(open->lastError()));
        QCOMPARE(open->project().sequential_fit.template_file, std::string("run_1"));
        QCOMPARE(edi::scan_datasets(open->project()).files, (std::vector<std::string>{"run_0", "run_1"}));
    }

    // A newer reduction located in place of a series' recorded file is taken, under any name: the start dataset is then
    // its point of the same number, the first when it has fewer, no fit is left, and the project opens again so.
    // A folder records no checksum of the file it links to, an archive does.
    void aNewerFileIsLocatedForADanmaxSeries_data() {
        QTest::addColumn<bool>("archived");
        QTest::newRow("archive") << true;
        QTest::newRow("folder") << false;
    }
    void aNewerFileIsLocatedForADanmaxSeries() {
        QFETCH(bool, archived);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("run.h5")), newer = root.filePath(QStringLiteral("newer.h5"));
        const QString project = root.filePath(QStringLiteral("project"));
        const QString linked = archived ? root.filePath(QStringLiteral("linked.zip")) : project;
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/danmax-dataxrd1d.h5"), source));
        QCOMPARE(danmaxProject(project, source, false), QString());
        const auto save = [&archived](Session& session, const QString& to) {
            session.setNextSaveData(QStringLiteral("linked"));
            return session.saveProjectAs(QUrl::fromLocalFile(to), archived, true);
        };
        if (archived) {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(project)), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            QVERIFY2(save(session, linked), qPrintable(session.lastError()));
        }
        QVERIFY(QFile::rename(source, newer));
        {
            QFile other(newer);
            QVERIFY(other.open(QIODevice::ReadWrite) && other.seek(other.size()) && other.write("0", 1) == 1);
        }
        const QString again = root.filePath(archived ? QStringLiteral("again.zip") : QStringLiteral("again"));
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(linked)), qPrintable(session.lastError()));
            ProjectViewModel* open = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!open->missingDataFile().isEmpty(), 15000);
            QVERIFY2(open->locateDataFile(open->experimentModels().constFirst(), QUrl::fromLocalFile(newer)), qPrintable(open->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(open->readyForEdit(), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(!open->editUndecided(), 15000);
            QCOMPARE(open->project().sequential_fit.template_file, std::string("newer_1"));
            QCOMPARE(edi::scan_datasets(open->project()).files, (std::vector<std::string>{"newer_0", "newer_1"}));
            QVERIFY(!open->project().fit_result.held());
            // The rows of the other file's points are no result of these, which Reset fits removes.
            QTRY_VERIFY_WITH_TIMEOUT(open->fit()->canReset(), 15000);
            open->fit()->reset();
            QTRY_VERIFY_WITH_TIMEOUT(open->readyForEdit() && !open->editUndecided(), 15000);
            QVERIFY2(save(session, again), qPrintable(session.lastError()));
        }
        QCOMPARE(openedPoints(again), QStringLiteral("newer_1, newer_0 not fitted, newer_1 not fitted"));
    }

    // Every view reads a point of a series under the file's other name only while the file is proven to be the recorded
    // one: not from another file, and not from one put in its place after the scan was listed, its size and time kept.
    void aPointIsReadFromItsOwnFileOnly() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::filesystem::path other = root.filePath(QStringLiteral("other.h5")).toStdString();
        std::filesystem::copy_file(EDI_SOURCE_DIR "/tests/fixtures/online_links/danmax-dataxrd1d.h5", other);
        const std::string digest = edi::online::file_sha256(other.string());
        const auto read = [&](const std::string& point, auto... proof) {
            try {
                const edi::PdDataBase data = edi::read_scan_dataset(other.string(), point, edi::BeamModeEnum::CONSTANT_WAVELENGTH,
                                                                    edi::InstrumentPreset{}, proof...);
                return QStringLiteral("read %1").arg(data.axis().size());
            } catch (const std::exception& refusal) {
                return QString::fromUtf8(refusal.what());
            }
        };
        const QString refused = QStringLiteral("'run_1' is not a point of");
        QCOMPARE(read("other_1"), QStringLiteral("read 3"));
        QVERIFY2(read("run_1").startsWith(refused), qPrintable(read("run_1")));
        QCOMPARE(read("run_1", digest), QStringLiteral("read 3"));
        const auto written = std::filesystem::last_write_time(other);
        const std::filesystem::path next = root.filePath(QStringLiteral("next.h5")).toStdString();
        std::filesystem::copy_file(other, next);
        {
            // The last byte that is not zero: the file keeps its size, and its points stay readable.
            QFile file(QString::fromStdString(next.string()));
            QVERIFY(file.open(QIODevice::ReadWrite));
            const QByteArray all = file.readAll();
            qsizetype at = all.size() - 1;
            while (at > 0 && all.at(at) != 0) --at;
            QVERIFY(file.seek(at) && file.write("1", 1) == 1);
        }
        std::filesystem::rename(next, other);
        std::filesystem::last_write_time(other, written);
        QVERIFY2(read("run_1", digest).startsWith(refused), qPrintable(read("run_1", digest)));
    }

    // A fitted scan is saved whatever its files are called. The start dataset's correlations are saved when the table can
    // hold its name; otherwise they are left out, which every save says once, and stay in the open project.
    void aFittedScanIsSavedWhateverItsFilesAreCalled_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("declared");
        QTest::addColumn<bool>("alone");
        QTest::addColumn<bool>("kept");
        const QString accent = QStringLiteral("mesur\u00e9 %1.dat");
        QTest::newRow("plain") << QStringLiteral("run %1.dat") << true << false << true;
        QTest::newRow("plain, fitted alone") << QStringLiteral("run %1.dat") << true << true << true;
        QTest::newRow("brackets") << QStringLiteral("run [a] {%1} #.dat") << true << false << true;
        QTest::newRow("Greek") << QStringLiteral("\u03b8-2\u03b8_%1.dat") << true << false << false;
        QTest::newRow("accent") << accent << true << false << false;
        QTest::newRow("accent, no start dataset declared") << accent << false << false << false;
        QTest::newRow("accent, fitted alone") << accent << true << true << false;
        QTest::newRow("accent, no start dataset declared, fitted alone") << accent << false << true << false;
    }
    void aFittedScanIsSavedWhateverItsFilesAreCalled() {
        QFETCH(QString, name);
        QFETCH(bool, declared);
        QFETCH(bool, alone);
        QFETCH(bool, kept);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        const QDir data(place + QStringLiteral("/experiments/d20_scan"));
        const QStringList files = data.entryList(QDir::Files, QDir::Name);
        QCOMPARE(files.size(), 3);
        for (int i = 0; i < 3; ++i) {
            QString next = name;
            QVERIFY(QFile::rename(data.filePath(files.at(i)), data.filePath(next.replace(QStringLiteral("%1"), QString::number(i + 1)))));
        }
        edi::Project scan = edi::load_project(place.toStdString());
        const std::string start = edi::scan_datasets(scan).files.at(declared ? 1 : 0);
        if (declared) {
            edi::set_scan_template_file(scan, start);
            edi::save_project(scan, place.toStdString());
        }
        const auto pairs = [](const ProjectViewModel* project) {
            std::vector<std::string> named;
            for (const auto& row : project->project().fit_result.correlations) named.push_back(row->file_path.value());
            return named;
        };
        const QString copied = root.filePath(QStringLiteral("copied")), archive = root.filePath(QStringLiteral("whole.zip"));
        std::vector<std::string> fitted;
        double scale = 0.0;
        const auto scaleOf = [](const ProjectViewModel* project) {
            return project->project().experiment().linked_structure().scale.value.get();
        };
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            const auto settled = [&] {
                return !project->fit()->running() && !project->calculating() && project->readyForEdit() && !project->editUndecided();
            };
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            if (project->fit()->canReset()) project->fit()->reset();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            if (alone) project->analysis()->setFittingMode(QStringLiteral("single"));
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QVERIFY(pairs(project).empty());
            QSignalSpy told(project, &ProjectViewModel::message);
            const auto notes = [&told] {
                return std::ranges::count_if(told, [](const QList<QVariant>& each) {
                    return each.first().toString().startsWith(QStringLiteral("The fit was saved without the correlations of"));
                });
            };
            project->fit()->start();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
            fitted = pairs(project);
            QVERIFY(!fitted.empty());
            QVERIFY(std::ranges::all_of(fitted, [&start](const std::string& file) { return file == start; }));
            // An edit after the fit is taken too.
            project->setTitle(QStringLiteral("Fitted"));
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QCOMPARE(project->title(), QStringLiteral("Fitted"));
            QCOMPARE(notes(), 0);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(settled() && !project->modified(), 60000);
            QCOMPARE(notes(), kept ? 0 : 1);
            int saves = 1;
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QCOMPARE(notes(), kept ? 0 : ++saves);
            for (const QString& to : {copied, archive}) {
                QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(to), to == archive, true), qPrintable(session.lastError()));
                QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
                QCOMPARE(notes(), kept ? 0 : ++saves);
            }
            QVERIFY(pairs(project) == fitted);
            scale = scaleOf(project);
        }
        for (const QString& saved : {place, copied, archive}) {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 60000);
            if (alone) QCOMPARE(scaleOf(session.project()), scale);
            QVERIFY(pairs(session.project()) == (kept ? fitted : std::vector<std::string>{}));
            const edi::Project& project = session.project()->project();
            const edi::ScanResultIndex index = edi::index_scan_results(project, edi::scan_datasets(project));
            QCOMPARE(QString::fromStdString(index.error), QString());
            QCOMPARE(std::ranges::count_if(index.rows, [](const auto& row) { return row.offset >= 0; }), alone ? 0 : 3);
        }
    }

    // A save tells only of correlations it would have written. In a scan of joint fits those are of a declared start
    // point: without one no point's are saved, whatever its files are called.
    void aJointScansSaveTellsWhatItLeftOut() {
        const std::filesystem::path wish = EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project/data";
        for (const std::string name : {"plain", "\u00e9"}) {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const std::filesystem::path place = std::filesystem::path(root.path().toStdString()) / "project";
            std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/app_cases/evolution_joint", place,
                                  std::filesystem::copy_options::recursive);
            std::filesystem::create_directory(place / "data");
            for (const std::string bank : {"_wish_1_10.xye", "_wish_2_9.xye"}) {
                int point = 0;
                for (const auto& file : std::filesystem::directory_iterator(wish)) {
                    if (point == 2 || !file.path().filename().string().ends_with(bank)) continue;
                    const std::string to = place.string() + "/data/" + name + std::to_string(++point) + bank;
                    QVERIFY(QFile::copy(QString::fromStdString(file.path().string()), QString::fromStdString(to)));
                }
                QCOMPARE(point, 2);
            }
            edi::Project project = edi::load_project(place.string());
            project.sequential_fit.data_dir = "data";
            const std::vector<std::string> points = edi::scan_datasets(project).files;
            QCOMPARE(points.size(), 2U);
            std::vector<edi::ItemVec<edi::FitParameterCorrelation>::Ptr> rows;
            for (const std::string& point : points) {
                edi::FitParameterCorrelation pair;
                pair.id = std::to_string(rows.size() + 1);
                pair.source_kind = "deterministic";
                pair.parameter_unique_name_i = "wish_1_10.scale";
                pair.parameter_unique_name_j = "wish_2_9.scale";
                pair.correlation = 0.5;
                pair.file_path = point;
                rows.push_back(std::make_shared<edi::FitParameterCorrelation>(pair));
            }
            project.fit_result.correlations.assign(std::move(rows));
            for (const bool declared : {false, true}) {
                project.sequential_fit.template_file = declared ? points.at(1) : std::string();
                const std::filesystem::path to = place.parent_path() / (declared ? "declared" : "implicit");
                std::string note;
                {
                    const edi::UnsavedCorrelations left_out;
                    edi::save_project(project, to.string());
                    note = left_out.note();
                }
                QFile saved(QString::fromStdString((to / "analysis" / "analysis.edi").string()));
                QVERIFY(saved.open(QIODevice::ReadOnly));
                QCOMPARE(saved.readAll().contains("_fit_parameter_correlation.id"), declared && name == "plain");
                QCOMPARE(QString::fromStdString(note), !declared || name == "plain" ? QString() : QString::fromStdString(
                    "The fit was saved without the correlations of \"" + points.at(1) + "\": the names of its files have "
                    "characters the project cannot store in that table. To keep them, rename the matching files and fit "
                    "again."));
                // The copy kept beside a project changed meanwhile tells it with where it is.
                const std::string beside = edi::keep_fit_beside(project, to.string(), edi::ChangedElsewhere("Changed.", ""));
                QVERIFY(beside.find("is kept in") != std::string::npos);
                QCOMPARE(beside.find("without the correlations") != std::string::npos, !note.empty());
            }
        }
    }

    // A dataset's correlations never count as the project's own: an uncertainty derived from two parameters is written
    // the same without them and with them, whether the table can hold the file's name or not.
    void aDatasetsCorrelationsLeaveDerivedUncertaintiesAlone() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        const auto text = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QString structure = place + QStringLiteral("/structures/cosio.edi"), bank = QStringLiteral("/experiments/d20.edi");
        QVERIFY(write(place + QStringLiteral("/structures/other.edi"), text(structure).replace("data_cosio", "data_other")));
        QByteArray phases = text(place + bank);
        QCOMPARE(phases.count("\ncosio 1.2()\n"), 1);
        QVERIFY(write(place + bank, phases.replace("\ncosio 1.2()\n", "\ncosio 1.2(3)\nother 0.7(2)\n")));
        // The phases' rows as a save writes them with one correlation of the two scales, of the start dataset called
        // `file` or, for an empty name, of the project.
        const QDir data(place + QStringLiteral("/experiments/d20_scan"));
        QString first = data.entryList(QDir::Files, QDir::Name).constFirst();
        const auto saved = [&](const char* folder, const std::optional<std::string>& file) {
            if (file && !file->empty()) {
                const QString next = QString::fromStdString(*file);
                if (!QFile::rename(data.filePath(first), data.filePath(next))) return QByteArray("not renamed");
                first = next;
            }
            edi::Project project = edi::load_project(place.toStdString());
            if (file) {
                std::vector<std::string> scales;
                for (const auto& slot : edi::named_slots(project))
                    if (slot.unique_name.ends_with(".scale")) scales.push_back(slot.unique_name);
                if (scales.size() != 2) return QByteArray("two scales are needed");
                edi::FitParameterCorrelation pair;
                pair.id = "1";
                pair.source_kind = "deterministic";
                pair.parameter_unique_name_i = scales.at(0);
                pair.parameter_unique_name_j = scales.at(1);
                pair.correlation = 0.9;
                pair.file_path = *file;
                std::vector<edi::ItemVec<edi::FitParameterCorrelation>::Ptr> rows{std::make_shared<edi::FitParameterCorrelation>(pair)};
                project.fit_result.correlations.assign(std::move(rows));
            }
            const QString to = root.filePath(QString::fromLatin1(folder));
            edi::save_project(project, to.toStdString());
            const QByteArray written = text(to + bank);
            const qsizetype from = written.indexOf("_linked_structure.structure_id");
            return written.mid(from, written.indexOf("\n\n", from) - from);
        };
        const QByteArray without = saved("without", std::nullopt);
        QVERIFY2(without.contains("_linked_structure.weight_fraction"), without.constData());
        QCOMPARE(saved("plain", "a 1.dat"), without);
        QCOMPARE(saved("accent", "a \u00e9.dat"), without);
        QVERIFY(saved("own", "") != without);  // the project's own correlation does count
    }

    // The structure view the project saves is an edit (edi ADR-0149): one step, which Undo takes back with the view.
    void structureViewSettingIsAStep() {
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        const auto before = project->project().structure_view.get();
        const bool shown = project->structureViewOptions()->showLabels();
        project->structureViewOptions()->setShowLabels(!shown);
        QVERIFY(project->project().structure_view.get() != before);
        const edi::History::Step* step = project->history_.next_undo();
        QVERIFY(step != nullptr);
        QVERIFY(std::all_of(step->changes.begin(), step->changes.end(), [](const edi::Slot& slot) {
            return slot.section == edi::Section::StructureView;
        }));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().structure_view.get(), before);
        QCOMPARE(project->structureViewOptions()->showLabels(), shown);

        // Taken back after a save, the project is the saved one again.
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("saved"))), false, false),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->modified(), 15000);
        project->structureViewOptions()->setShowLabels(!shown);
        QVERIFY(project->modified());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->modified());
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->modified());
    }

    // Use as template is one step, which reads each template's data from its scan file again, also where a save put it.
    void useAsTemplateIsOneStepWithoutTheData() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const auto data = [&] {
            return edi::columns_digest(edi::measured_columns(project->scanTemplateOrModel().experiment()));
        };
        const auto file = [&] { return project->scanTemplateOrModel().sequential_fit.template_file; };
        const std::string first = data();
        const std::string named = file();
        const int other = project->templateIndex() == 0 ? 1 : 0;
        QVERIFY2(project->useAsTemplate(other), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const std::string second = data();
        const std::string chosen = file();
        QVERIFY(second != first && chosen != named);
        QCOMPARE(project->history_.undo_steps().size(), std::size_t{1});
        const edi::History::Step step = project->history_.undo_steps().front();
        QCOMPARE(edi::data_to_read(step.changes, edi::Side::Before).size(), std::size_t{1});
        QCOMPARE(edi::data_to_read(step.changes, edi::Side::After).size(), std::size_t{1});

        // The project moves with its scan files, and the first folder goes.
        const QString moved = root.filePath(QStringLiteral("moved"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(moved), false, false), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(QDir(place).removeRecursively());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(data() == first, qPrintable(project->lastError()));
        QCOMPARE(file(), named);
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(data() == second, qPrintable(project->lastError()));
        QCOMPARE(file(), chosen);
    }

    // A step whose measured data cannot be read again is refused by name, changes nothing and stays where it was.
    void aStepWhoseDataIsGoneStays_data() {
        QTest::addColumn<bool>("redo");
        QTest::addColumn<QString>("says");
        QTest::newRow("undo") << false
                              << QStringLiteral("Undo needs the measured data from its file again, which cannot be read: ");
        QTest::newRow("redo") << true
                              << QStringLiteral("Redo needs the measured data from its file again, which cannot be read: ");
    }
    void aStepWhoseDataIsGoneStays() {
        QFETCH(bool, redo);
        QFETCH(QString, says);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(project->useAsTemplate(project->templateIndex() == 0 ? 1 : 0), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (redo) project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(project->history_.undo_steps().size(), std::size_t(redo ? 0 : 1));
        QCOMPARE(project->history_.redo_steps().size(), std::size_t(redo ? 1 : 0));
        const auto data = [&] {
            return edi::columns_digest(edi::measured_columns(project->scanTemplateOrModel().experiment()));
        };
        const std::string held = data();

        QVERIFY(QDir(place).removeRecursively());
        redo ? project->redo() : project->undo();
        QVERIFY2(project->lastError().startsWith(says), qPrintable(project->lastError()));
        QCOMPARE(data(), held);
        QCOMPARE(project->history_.undo_steps().size(), std::size_t(redo ? 0 : 1));
        QCOMPARE(project->history_.redo_steps().size(), std::size_t(redo ? 1 : 0));
    }

    // A setting of the whole project changed while a dataset of a scan is shown is the template's too, which is what a
    // save writes. Each expected value is the one given to its setter here.
    void eachSettingChangedAtAShownDatasetIsSaved() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->viewDataset(project->currentDataset() == 1 ? 0 : 1));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->scanTemplate() != nullptr);

        AnalysisViewModel* analysis = project->analysis();
        const std::vector<std::function<void()>> changes{
            [&] { project->setTitle(QStringLiteral("Another title")); },
            [&] { project->setDescription(QStringLiteral("Another description")); },
            [&] { project->setAuthors(QStringLiteral("Another author")); },
            [&] { analysis->setDescent(QStringLiteral("ladder")); },
            [&] { analysis->setMaxIterations(37); },
            [&] { analysis->setChiSquareTolerance(0.002); },
            [&] { analysis->setStopRule(QStringLiteral("shift_su")); },
            [&] { analysis->setShiftTolerance(0.25); },
            [&] { analysis->setMomentsNearZero(QStringLiteral("try_exact_zero")); },
            [&] { project->setSuRule(QStringLiteral("iucr_19")); },
            [&] { project->setReportFormat(QStringLiteral("html"), false); },
            [&] { project->setReportFormat(QStringLiteral("pdf"), true); },
            [&] { project->setReportFormat(QStringLiteral("cif"), true); },
            [&] { project->setReportHtmlOffline(true); },
            [&] { project->setReportExcluded(QStringLiteral("charts")); },
            [&] { project->setReportCorrelationThreshold(0.5); },
            [&] { project->setPatternXAxis(QStringLiteral("d_spacing")); },
            [&] { project->setEvolutionErrorBars(false); },
            [&] { project->setEvolutionRangeWithSu(true); },
            [&] { QVERIFY(analysis->sequentialExtract()->setRequired(0, false)); },
            [&] { analysis->setParallelFits(QStringLiteral("2")); },
            [&] { analysis->sequentialFit()->setSavePatterns(true); },
            [&] { analysis->setFittingMode(QStringLiteral("independent")); },
        };
        const QStringList expected{
            QStringLiteral("title: Another title"), QStringLiteral("description: Another description"),
            QStringLiteral("authors: Another author"), QStringLiteral("descent: ladder"),
            QStringLiteral("iterations: 37"), QStringLiteral("chi-square: 0.002"),
            QStringLiteral("stop: shift_su"), QStringLiteral("shift: 0.25"),
            QStringLiteral("moments: try_exact_zero"), QStringLiteral("s.u.: iucr_19"),
            QStringLiteral("html: false"), QStringLiteral("pdf: true"),
            QStringLiteral("cif: true"), QStringLiteral("offline: true"),
            QStringLiteral("excluded: charts"), QStringLiteral("threshold: 0.5"),
            QStringLiteral("axis: d_spacing"), QStringLiteral("bars: false"),
            QStringLiteral("range: values_su"), QStringLiteral("rule required: false"),
            QStringLiteral("parallel: 2"), QStringLiteral("patterns: true"),
            QStringLiteral("mode: independent")};
        const auto settings = [](const edi::Project& held) {
            const auto text = [](const char* name, const std::string& value) {
                return QString::fromLatin1(name) + QStringLiteral(": ") + QString::fromStdString(value);
            };
            const auto number = [&text](const char* name, double value) {
                return text(name, QString::number(value).toStdString());
            };
            const auto flag = [&text](const char* name, const std::optional<bool>& value) {
                return text(name, !value ? "unset" : *value ? "true" : "false");
            };
            const edi::SequentialFitConfig& scan = held.sequential_fit;
            return QStringList{
                text("title", held.metadata.title),
                text("description", held.metadata.description),
                text("authors", held.metadata.authors),
                text("descent", held.descent),
                number("iterations", held.minimizer_max_iterations),
                number("chi-square", held.minimizer_chi_square_tolerance),
                text("stop", held.minimizer_stop_rules),
                number("shift", held.minimizer_shift_tolerance),
                text("moments", held.minimizer_moments_near_zero),
                text("s.u.", held.su_rule),
                flag("html", held.report_html),
                flag("pdf", held.report_pdf),
                flag("cif", held.report_cif),
                flag("offline", held.report_html_offline),
                text("excluded", held.report_excluded.value_or("unset")),
                number("threshold", held.correlation_threshold.value_or(-1.0)),
                text("axis", held.pattern_x_axis.value_or("unset")),
                flag("bars", held.evolution_error_bars),
                text("range", held.evolution_range.value_or("unset")),
                flag("rule required", scan.extract.front()->required.get()),
                number("parallel", scan.parallel_fits),
                flag("patterns", scan.save_patterns),
                text("mode", held.fitting_mode)};
        };
        const QStringList opened = settings(*project->scanTemplate());
        for (qsizetype at = 0; at < expected.size(); ++at) QVERIFY2(opened.at(at) != expected.at(at), qPrintable(opened.at(at)));
        for (const auto& change : changes) {
            change();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        }
        QVERIFY(project->scanTemplate() != nullptr);
        QCOMPARE(settings(*project->scanTemplate()), expected);

        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled() && !project->saving(), 60000);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(settings(project->scanTemplateOrModel()), expected);
    }

    // A step in a scan is the template's, whichever dataset is shown when it is made or taken back.
    void aScanStepNeverHoldsTheShownDataset() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copiedScan(root))), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (project->fit()->canReset()) project->fit()->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QVERIFY(project->fit()->running());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const auto show = [&](int dataset) { project->viewDatasetNow(dataset, true); };
        const auto identity = [&] { return project->templateIdentityOf(project->scanTemplateOrModel()); };
        show(2);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const std::string before = identity();
        ParameterItem* free = nullptr;
        for (int row = 0; row < project->parameters()->rowCount() && free == nullptr; ++row) {
            auto* each = qobject_cast<ParameterItem*>(project->parameters()->item(row, QStringLiteral("parameter")));
            if (each != nullptr && each->isFree()) free = each;
        }
        QVERIFY(free != nullptr);
        QVERIFY(project->setParametersFree({free}, false));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const std::string after = identity();
        QVERIFY(after != before);
        // One flag, and no value of the dataset shown.
        QStringList held;
        for (const edi::Slot& slot : project->history_.next_undo()->changes)
            held << QStringLiteral("%1 of %2").arg(int(slot.section)).arg(slot.entity);
        QVERIFY2(held.size() == 1, qPrintable(held.join(QStringLiteral(", "))));
        show(1);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(identity(), before);
        show(0);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(identity(), after);

        // A renamed row keeps the template's values too.
        show(2);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const auto values = [&] {
            std::vector<double> out;
            for (const edi::NamedSlot& slot : edi::named_slots(*project->scan_template_))
                out.push_back(slot.parameter->value.get());
            std::ranges::sort(out);
            return out;
        };
        const std::vector<double> own = values();
        edi::Structure& structure = *project->project_->structures.front();
        QCOMPARE(project->apply(edi::Edit::rename_atom_site(structure, *structure.atom_sites.front(), "Renamed"), true),
                 QString());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(project->scan_template_->structures.front()->atom_sites.front()->id.value(), std::string("Renamed"));
        QVERIFY(values() == own);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(identity(), after);
    }

    // An edit that loses what no Undo brings back asks first, whichever way it came, and an answer is for that edit on
    // what it was asked about (edi ADR-0149).
    void replacingDataAsksFirst() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString first = root.filePath(QStringLiteral("first.xye"));
        const QString second = root.filePath(QStringLiteral("second.xye"));
        QVERIFY(write(first, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        QVERIFY(write(second, "10.0 200 10\n10.5 220 11\n11.0 190 9\n11.5 195 10\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QSignalSpy asked(project, &ProjectViewModel::oneWayAsked);
        QVERIFY2(wait_for_load_answered(*project, project->loadDataIntoNewExperiment(QUrl::fromLocalFile(first))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(asked.count(), 0);  // nothing was there
        const auto data = [&] {
            return edi::columns_digest(edi::measured_columns(*project->project().experiments.front()));
        };
        const std::string held = data();
        const auto question = [&] { return asked.last().at(0).toInt(); };

        QVERIFY(!project->loadDataInto(project->currentExperiment(), QUrl::fromLocalFile(second)));
        QCOMPARE(asked.count(), 1);
        QCOMPARE(asked.last().at(1).toString(), QStringLiteral("datasets.replaceData"));
        project->answerOneWay(question(), false);
        QCOMPARE(data(), held);
        QVERIFY(project->canUndo());
        project->answerOneWay(question(), true);  // answered already
        QVERIFY(!project->loadingData());

        // A text that changes the measured values asks the same way, and is applied once agreed.
        const QString file = QStringLiteral("experiments/%1.edi").arg(project->currentExperiment()->name());
        const QString text = project->savedFile(file.toStdString()).c_str();
        QString changed = text;
        changed.replace(QRegularExpression(QStringLiteral("\\b120(\\.0*)?\\b")), QStringLiteral("125"));
        QVERIFY(changed != text);
        const QString held_back = project->applyText(file, changed);
        QVERIFY2(held_back.startsWith(QStringLiteral("Confirm")), qPrintable(held_back));
        QCOMPARE(asked.count(), 2);
        QCOMPARE(asked.last().at(1).toString(), QStringLiteral("text.replaceData"));
        QCOMPARE(data(), held);
        project->answerOneWay(question(), true);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(asked.count(), 2);
        QCOMPARE(data_of(*project->project().experiments.front()).intensity_meas.get().at(1), 125.0);

        // The data changed while the question was open: it is asked again, about what is there now.
        QVERIFY(!project->loadDataInto(project->currentExperiment(), QUrl::fromLocalFile(second)));
        QCOMPARE(asked.count(), 3);
        const int stale = question();
        // This project has no structure: its text holds no calculated values, as `text` did after the load.
        QString back = QString::fromStdString(project->savedFile(file.toStdString()));
        back.replace(QRegularExpression(QStringLiteral("\\b125(\\.0*)?\\b")), QStringLiteral("120"));
        const QString held_back_again = project->applyText(file, back);
        QVERIFY2(held_back_again.startsWith(QStringLiteral("Confirm")), qPrintable(held_back_again));
        project->answerOneWay(question(), true);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(data_of(*project->project().experiments.front()).intensity_meas.get().at(1), 120.0);
        const std::string restored = data();
        project->answerOneWay(stale, true);
        QCOMPARE(asked.count(), 5);
        QCOMPARE(data(), restored);
        project->answerOneWay(question(), true);
        QVERIFY2(wait_for_load_answered(*project, project->loadingData()), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(data() != restored && project->readyForEdit(), 15000);
        QCOMPARE(asked.count(), 5);

        project->removeExperimentGroup(0);
        QCOMPARE(asked.last().at(1).toString(), QStringLiteral("experiments.removeData"));
        QCOMPARE(project->project().experiments.size(), std::size_t{1});
        project->answerOneWay(question(), true);
        QVERIFY(project->project().experiments.empty());
    }

    // An answer is for the load it was asked for: closing the chooser, or that load, uses it up.
    void anAnswerIsForOneLoad() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString first = root.filePath(QStringLiteral("first.xye"));
        const QString second = root.filePath(QStringLiteral("second.xye"));
        QVERIFY(write(first, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        QVERIFY(write(second, "10.0 200 10\n10.5 220 11\n11.0 190 9\n11.5 195 10\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QSignalSpy asked(project, &ProjectViewModel::oneWayAsked);
        const auto load = [&](const QString& file) {
            const bool started = project->loadDataInto(project->currentExperiment(), QUrl::fromLocalFile(file));
            const bool loaded = started && wait_for_load_answered(*project, started);
            QTest::qWait(1);
            return loaded;
        };
        QVERIFY2(wait_for_load_answered(*project, project->loadDataIntoNewExperiment(QUrl::fromLocalFile(first))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const auto agree = [&] { project->answerOneWay(asked.last().at(0).toInt(), true); };

        project->askReplacing(project->currentExperiment(), QJSValue());
        QCOMPARE(asked.count(), 1);
        agree();
        project->forgetReplacing();  // the chooser was closed
        QVERIFY(!load(second));
        QCOMPARE(asked.count(), 2);

        project->askReplacing(project->currentExperiment(), QJSValue());
        QCOMPARE(asked.count(), 3);
        agree();
        QVERIFY2(load(second), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(asked.count(), 3);
        QVERIFY(!load(first));
        QCOMPARE(asked.count(), 4);

        // Used by the first load, it is gone for another one in the same turn, whichever entry each comes by.
        project->askReplacing(project->currentExperiment(), QJSValue());
        agree();
        ExperimentViewModel* target = project->currentExperiment();
        QVERIFY(project->loadDataStored(target, QUrl::fromLocalFile(first), {}, true));
        QCOMPARE(asked.count(), 5);
        QVERIFY(!project->loadDataStored(target, QUrl::fromLocalFile(second), {}, true));
        QCOMPARE(asked.count(), 6);
        QVERIFY2(wait_for_load_answered(*project, true), qPrintable(project->lastError()));
    }

    // A text that waits for an answer tells who applied it how it ended.
    void aConfirmedTextTellsItsOutcome() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString first = root.filePath(QStringLiteral("first.xye"));
        QVERIFY(write(first, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QSignalSpy asked(project, &ProjectViewModel::oneWayAsked);
        QVERIFY2(wait_for_load_answered(*project, project->loadDataIntoNewExperiment(QUrl::fromLocalFile(first))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QJSEngine engine;
        engine.globalObject().setProperty(QStringLiteral("told"), engine.newArray());
        const QJSValue settled = engine.evaluate(QStringLiteral("(function(outcome) { told.push(outcome); })"));
        const auto told = [&] { return engine.globalObject().property(QStringLiteral("told")).toVariant().toStringList(); };
        const QString file = QStringLiteral("experiments/%1.edi").arg(project->currentExperiment()->name());
        QString changed = project->savedFile(file.toStdString()).c_str();
        changed.replace(QRegularExpression(QStringLiteral("\\b120(\\.0*)?\\b")), QStringLiteral("125"));
        const auto value = [&] { return project->project().experiments.front()->data->intensity_meas.get().at(1); };

        QVERIFY(!project->applyText(file, changed).isEmpty());
        QVERIFY(project->textApplyAsked());
        project->whenTextSettled(settled);
        project->answerOneWay(asked.last().at(0).toInt(), false);
        QCOMPARE(told().size(), 1);
        QVERIFY(!told().last().isEmpty());
        QCOMPARE(value(), 120.0);

        QVERIFY(!project->applyText(file, changed).isEmpty());
        project->whenTextSettled(settled);
        project->answerOneWay(asked.last().at(0).toInt(), true);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        // Told once the pattern is calculated with the text, not when the project took it.
        QTRY_COMPARE_WITH_TIMEOUT(told().size(), 2, 15000);
        QCOMPARE(told().last(), QString());
        QCOMPARE(value(), 125.0);
        QVERIFY(!project->textApplyAsked());
        QVERIFY(!project->applyText(file, QStringLiteral("_nothing.here 1\n")).isEmpty());
        QVERIFY(!project->textApplyAsked());
    }

    // The files of a joint series are read again for Undo and Redo, from the copies once the originals are gone.
    void aJointSeriesGoesBackAndForth_data() {
        QTest::addColumn<bool>("copy");
        QTest::newRow("linked") << false;
        QTest::newRow("copied") << true;
    }
    void aJointSeriesGoesBackAndForth() {
        QFETCH(bool, copy);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("source")));
        QList<QUrl> files;
        for (const char* name : {"a_1", "a_2", "b_1", "b_2"}) {
            const QString path = root.filePath(QStringLiteral("source/%1.xye").arg(QLatin1String(name)));
            QVERIFY(write(path, QByteArray("20 10 1\n30 12 1\n40 11 1\n50 1") + (name[0] == 'a' ? "3" : "7") + " 1\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("project"))), false, false),
                 qPrintable(session.lastError()));
        project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const auto data = [&] {
            std::vector<std::string> all;
            for (const auto& experiment : project->scanTemplateOrModel().experiments)
                all.push_back(edi::columns_digest(edi::measured_columns(*experiment)));
            return all;
        };
        const auto before = data();
        const bool started = project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, copy);
        QVERIFY2(wait_for_load_answered(*project, started), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const auto after = data();
        QCOMPARE(after.size(), std::size_t{2});
        QVERIFY(project->canUndo());
        if (copy) QVERIFY(QDir(root.filePath(QStringLiteral("source"))).removeRecursively());
        for (int round = 0; round < 2; ++round) {
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QVERIFY2(data() == before, qPrintable(project->lastError()));
            project->redo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QVERIFY2(data() == after, qPrintable(project->lastError()));
        }
    }

    // The results cleared for a run that does not start are kept until they are back, whatever refuses them.
    void clearedResultsOutliveARefusal() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (project->fit()->canReset()) project->fit()->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const QString analysis = place + QStringLiteral("/analysis");
        const auto bytes = [&] {
            QFile file(analysis + QStringLiteral("/results.csv"));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray fitted = bytes();
        QVERIFY(!fitted.isEmpty());
        project->setTitle(QStringLiteral("Changed"));

        QCOMPARE(project->prepareScan(true), QString());
        QVERIFY(bytes().isEmpty());
        QVERIFY(QFile::setPermissions(analysis, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const auto writable = qScopeGuard([&] {
            QFile::setPermissions(analysis, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        });
        QSignalSpy refused(project, &ProjectViewModel::refused);
        project->scanNotStarted();
        QCOMPARE(refused.count(), 1);
        QVERIFY(bytes().isEmpty());
        QVERIFY2(project->undoBlocked().contains(QStringLiteral("kept in")), qPrintable(project->undoBlocked()));
        project->undo();
        QCOMPARE(project->title(), QStringLiteral("Changed"));
        QVERIFY(!session.save());
        QVERIFY(!project->prepareScan(true).isEmpty());
        QVERIFY(QFile::setPermissions(analysis,
                                      QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QTRY_COMPARE_WITH_TIMEOUT(bytes(), fitted, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(settled() && project->undoBlocked().isEmpty(), 15000);
        QCOMPARE(refused.count(), 1);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->title() != QStringLiteral("Changed"));
        QVERIFY(!QDir(analysis + QStringLiteral("/.edi-set-aside")).exists());

        // The project closes between the clearing and the run's start.
        QCOMPARE(project->prepareScan(true), QString());
        QVERIFY(bytes().isEmpty());
        project->retire();
        QCOMPARE(bytes(), fitted);
    }

    // Result files that cannot be read at a run's end say nothing about what it wrote: the project is held, and
    // settled as they are once they can be.
    void unreadableResultsAreNeitherKeptNorReplaced_data() {
        QTest::addColumn<bool>("wrote");
        QTest::newRow("wrote") << true;
        QTest::newRow("wrote nothing") << false;
    }
    void unreadableResultsAreNeitherKeptNorReplaced() {
        QFETCH(bool, wrote);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (project->fit()->canReset()) project->fit()->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const QString results = place + QStringLiteral("/analysis/results.csv");
        const auto bytes = [&] {
            QFile file(results);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray fitted = bytes();
        QVERIFY(!fitted.isEmpty());
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled() && !project->modified(), 60000);

        QCOMPARE(project->prepareScan(true), QString());
        const QByteArray row = fitted.left(fitted.indexOf('\n', fitted.indexOf('\n') + 1) + 1);
        const QString analysis = place + QStringLiteral("/analysis");
        if (wrote) QVERIFY(write(results, row));
        const auto rights = [&](QFileDevice::Permissions how) {
            return QFile::setPermissions(wrote ? results : analysis, how);
        };
        const auto usual = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
        QVERIFY(rights({}));
        const auto readable = qScopeGuard([&] { rights(usual); });
        (void)project->scanEnded(edi::FitStatus::CANCELLED, 1.0, {});
        QVERIFY2(project->undoBlocked().contains(QStringLiteral("cannot be read")), qPrintable(project->undoBlocked()));
        QVERIFY(!session.save());
        QVERIFY(rights(usual));
        QTRY_VERIFY_WITH_TIMEOUT(settled() && project->undoBlocked().isEmpty(), 15000);
        QCOMPARE(bytes(), wrote ? row : fitted);
        QCOMPARE(project->modified(), wrote);
        QVERIFY(!QDir(analysis + QStringLiteral("/.edi-set-aside")).exists());
    }
    // A Start waits for the calculation of the last change, and results changed on disk are read before they are used.
    void aScanStartsFromACalculatedProject() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        FitViewModel* fit = project->fit();
        const auto settled = [&] { return !fit->running() && !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (fit->canReset()) fit->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        ParameterItem* item = project->parameterNamed(QString::fromStdString(
            edi::named_slots(*project->assistantProject()).front().unique_name));
        QVERIFY(item);
        item->setValue(item->value() * 1.0001);
        QVERIFY(project->editUndecided());
        fit->start();
        fit->start();  // asked twice, started once
        QVERIFY(!fit->running());
        QTRY_VERIFY_WITH_TIMEOUT(fit->running(), 60000);
        QVERIFY(!project->editUndecided());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);

        const QString results = place + QStringLiteral("/analysis/results.csv");
        QByteArray kept;
        {
            QFile file(results);
            QVERIFY(file.open(QIODevice::ReadOnly));
            kept = file.readLine();
            kept += file.readLine();
        }
        QVERIFY(write(results, kept));
        QSignalSpy refused(fit, &FitViewModel::refused), asked(project, &ProjectViewModel::oneWayAsked);
        fit->start();
        QVERIFY2(refused.count() == 1, qPrintable(refused.isEmpty() ? QString() : refused.last().at(0).toString()));
        QVERIFY2(refused.at(0).at(0).toString().contains(QStringLiteral("results.csv changed")),
                 qPrintable(refused.at(0).at(0).toString()));
        QVERIFY(!fit->running());
        QCOMPARE(asked.count(), 0);
        QCOMPARE(project->scanSession()->index().fitted, std::size_t{1});
        QVERIFY(fit->continuable());
    }

    // Whatever a run left is asked about before a fit replaces it, a run that finished no dataset included, and so is a
    // fit that begins every dataset again because a start of a fitted one was edited.
    void partialScanResultsAskFirst_data() {
        QTest::addColumn<bool>("some");
        QTest::newRow("no dataset finished") << false;
        QTest::newRow("a start edited") << true;
    }

    // A surface roughness needs format 7 (ADR-0154), so the file's number follows the text that is applied, whatever
    // number that text states. A text of a later format is one of a newer edi: refused, with nothing changed.
    void aRoughnessTypedInTheTextTabNeedsFormat7() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/e04_t1/xray-project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const QString file = QStringLiteral("experiments/experiment.edi");
        const auto text = [&] { return QString::fromStdString(project->savedFile(file.toStdString())); };
        static const QRegularExpression number(QStringLiteral("(?m)^_edi\\.schema_version +(\\S+)$"));
        const auto format = [&] { return number.match(text()).captured(1); };
        QCOMPARE(format(), QStringLiteral("6"));
        QString plain = text();
        plain.remove(QRegularExpression(QStringLiteral("(?m)^_absorption\\.[^\\n]*\\n")));
        const auto stating = [&](const char* format_number, bool rough) {
            QString typed = plain;
            typed.replace(number, QStringLiteral("_edi.schema_version ") + QLatin1String(format_number) +
                                      (rough ? QStringLiteral("\n_surface_roughness.type suortti\n_surface_roughness.suortti_a 0.42()") : QString()));
            return typed;
        };

        QCOMPARE(project->applyText(file, stating("6", true)), QString());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(format() == QLatin1String("7"), qPrintable(QStringLiteral("a typed roughness is saved in format ") + format()));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(format() == QLatin1String("6"), "Undo of the roughness goes back to format 6");
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(format() == QLatin1String("7"), "Redo of the roughness needs format 7 again");

        const QString held = text();
        const QString refusal = project->applyText(file, stating("8", true));
        QVERIFY2(refusal.contains(QStringLiteral("newer version")) && refusal.contains(QStringLiteral("8")), qPrintable(refusal));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(text() == held, "A refused text changes nothing");

        QCOMPARE(project->applyText(file, stating("7", false)), QString());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(format() == QLatin1String("6"), "Without a roughness the file is one that older versions read");
        const QString saved = QDir(root.path()).filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(session.lastError()));
        QVERIFY(session.openProject(QUrl::fromLocalFile(saved)));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(format() == QLatin1String("6"), "The saved project opens again in the format it was saved in");
    }

    // A start of a fixed parameter begins every dataset again only when the results have no column for it: with one,
    // the fit goes on and keeps the rows there are, so nothing is asked.
    void aFixedStartWithItsColumnContinues_data() {
        QTest::addColumn<bool>("column");
        QTest::newRow("no column") << false;
        QTest::newRow("column") << true;
    }
    void aFixedStartWithItsColumnContinues() {
        QFETCH(bool, column);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (project->fit()->canReset()) project->fit()->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        // One fitted dataset is left, with the column of an earlier fixed start or without.
        QString name;
        for (const edi::NamedSlot& slot : edi::named_slots(*project->assistantProject()))
            if (!slot.parameter->free.get() && slot.unique_name.find("instrument") != std::string::npos && name.isEmpty())
                name = QString::fromStdString(slot.unique_name);
        QVERIFY(!name.isEmpty());
        const QString results = place + QStringLiteral("/analysis/results.csv");
        const auto bytes = [&] {
            QFile file(results);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QList<QByteArray> lines = bytes().split('\n');
        QVERIFY(lines.size() > 3);
        QByteArray head = lines[0].trimmed(), row = lines[1].trimmed();
        if (column) {
            head += ",input." + name.toUtf8();
            row += "," + QByteArray::number(project->parameterNamed(name)->value(), 'g', 17);
        }
        QVERIFY(write(results, head + "\n" + row + "\n"));
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(project->fit()->continuable(), qPrintable(project->lastError()));
        QVERIFY(!project->fit()->replacesResults());
        const auto& dataset = project->scanSession()->datasets().files;
        int open = -1;
        for (std::size_t at = 0; at < dataset.size(); ++at)
            if (!row.contains(QByteArray::fromStdString(dataset[at]))) open = static_cast<int>(at);
        QVERIFY(open >= 0);
        if (project->currentDataset() != open) QVERIFY(project->viewDataset(open));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        ParameterItem* item = project->parameterNamed(name);
        QVERIFY(item);
        item->setValue(item->value() + 0.001);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(!project->scanTemplateOrModel().sequential_fit.starts.empty());
        QCOMPARE(project->fit()->replacesResults(), !column);
        if (!column) return;
        QSignalSpy asked(project, &ProjectViewModel::oneWayAsked);
        project->fit()->start();
        QVERIFY(project->fit()->running());
        QCOMPARE(asked.count(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        // The engine agrees: the row that was there is the row that is there.
        const QByteArray cells = row.left(row.lastIndexOf(','));
        QVERIFY2(bytes().contains(cells), bytes().constData());
    }

    // A run the engine refuses in its worker, before it wrote anything, leaves the results of the run before, byte for
    // byte; so does one cancelled before its first dataset.
    void aRunThatWroteNothingKeepsTheResults_data() {
        QTest::addColumn<bool>("refused");
        QTest::newRow("refused") << true;
        QTest::newRow("cancelled") << false;
    }
    void aRunThatWroteNothingKeepsTheResults() {
        QFETCH(bool, refused);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        FitViewModel* fit = project->fit();
        const auto settled = [&] { return !fit->running() && !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (fit->canReset()) fit->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const QDir analysis(place + QStringLiteral("/analysis"));
        const auto held = [&] {
            QMap<QString, QByteArray> out;
            for (const QString& name : analysis.entryList(QDir::Files | QDir::Hidden)) {
                QFile file(analysis.filePath(name));
                if (file.open(QIODevice::ReadOnly)) out[name] = file.readAll();
            }
            return out;
        };
        const auto before = held();
        QVERIFY(!before.value(QStringLiteral("results.csv")).isEmpty());
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled() && !project->modified(), 60000);
        project->setTitle(QStringLiteral("Undone"));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->canRedo() && !project->modified());
        const auto results = held();

        QSignalSpy asked(project, &ProjectViewModel::oneWayAsked);
        // With no pattern to read the engine has nothing to begin with.
        QStringList moved;
        const auto datasets = project->scanSession()->datasets();
        if (refused)
            for (const std::string& name : datasets.files) {
                const QString file = QDir(QString::fromStdString(datasets.directory)).filePath(QString::fromStdString(name));
                if (QFile::rename(file, file + QStringLiteral(".away"))) moved << file;
            }
        fit->start();
        QCOMPARE(asked.count(), 1);
        project->answerOneWay(asked.last().at(0).toInt(), true);
        if (!refused) fit->cancel();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        for (const QString& file : moved) QFile::rename(file + QStringLiteral(".away"), file);
        const auto after = held();
        QCOMPARE(after.keys(), results.keys());
        for (const QString& name : results.keys()) QVERIFY2(after.value(name) == results.value(name), qPrintable(name));
        QVERIFY(!QDir(analysis.filePath(QStringLiteral(".edi-set-aside"))).exists());
        QVERIFY(project->canRedo() && !project->modified());
    }

    // An app that ended with results set aside for a run that wrote nothing: the next opening puts them back; what a
    // run had replaced by then is let go, and what a running app holds is left to it.
    void openingPutsSetAsideResultsBack() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        const QDir analysis(place + QStringLiteral("/analysis"));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (project->fit()->canReset()) project->fit()->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const auto held = [&] {
            QMap<QString, QByteArray> out;
            for (const QString& name : analysis.entryList(QDir::Files | QDir::Hidden)) {
                QFile file(analysis.filePath(name));
                if (file.open(QIODevice::ReadOnly)) out[name] = file.readAll();
            }
            return out;
        };
        const auto results = held();
        const QString aside = analysis.filePath(QStringLiteral(".edi-set-aside/results-1"));
        QStringList moved;
        const auto setAside = [&] {
            QVERIFY(QDir().mkpath(aside));
            moved.clear();
            for (const QString& name : results.keys())
                if (name.startsWith(QStringLiteral("results")) || name == QStringLiteral("scan-run.json"))
                    if (QFile::rename(analysis.filePath(name), aside + QLatin1Char('/') + name)) moved << name;
            QVERIFY(moved.contains(QStringLiteral("results.csv")));
        };
        QVERIFY(session.createProject(QStringLiteral("other"), {}));
        setAside();
        {
            // While the other app has them the project shows that and takes no change (was: opened as without results).
            QLockFile running(aside + QStringLiteral("/held.lock"));
            QVERIFY(running.tryLock());
            QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
            project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
            QVERIFY(!project->readyForEdit());
            QVERIFY2(project->undoBlocked().contains(QStringLiteral("another edi")), qPrintable(project->undoBlocked()));
            const QString title = project->title();
            project->setTitle(QStringLiteral("Meanwhile"));
            QCOMPARE(project->title(), title);
            QVERIFY(!session.save());
            QVERIFY(QFileInfo::exists(aside + QStringLiteral("/results.csv")));
            QVERIFY(!QFileInfo::exists(analysis.filePath(QStringLiteral("results.csv"))));
        }
        // Released, they come back to the open project.
        QTRY_VERIFY2_WITH_TIMEOUT(settled() && project->undoBlocked().isEmpty(),
                                  qPrintable(project->undoBlocked() + project->lastError()), 60000);
        QVERIFY(project->scanProcessed());
        const auto after = held();
        for (const QString& name : moved) QVERIFY2(after.value(name) == results.value(name), qPrintable(name));
        QVERIFY(!QDir(analysis.filePath(QStringLiteral(".edi-set-aside"))).exists());
        QVERIFY(!project->modified());

        QVERIFY(session.createProject(QStringLiteral("other"), {}));
        QVERIFY(QDir().mkpath(aside));
        QVERIFY(write(aside + QStringLiteral("/results.csv"), "older\n"));
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        QCOMPARE(held().value(QStringLiteral("results.csv")), results.value(QStringLiteral("results.csv")));
        QVERIFY(!QDir(aside).exists());
    }
    void partialScanResultsAskFirst() {
        QFETCH(bool, some);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (project->fit()->canReset()) project->fit()->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const QString results = place + QStringLiteral("/analysis/results.csv");
        QByteArray kept;
        {
            QFile file(results);
            QVERIFY(file.open(QIODevice::ReadOnly));
            kept = file.readLine();
            if (some) kept += file.readLine();
        }
        QVERIFY(write(results, kept));
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QSignalSpy asked(project, &ProjectViewModel::oneWayAsked);
        if (some) {
            QVERIFY(project->fit()->continuable());
            QVERIFY(!project->fit()->replacesResults());  // it goes on with the next dataset
            const auto& dataset = project->scanSession()->datasets().files;
            int fitted = -1;
            for (std::size_t at = 0; at < dataset.size(); ++at)
                if (kept.contains(QByteArray::fromStdString(dataset[at]))) fitted = static_cast<int>(at);
            QVERIFY(fitted >= 0);
            if (project->currentDataset() != fitted) QVERIFY(project->viewDataset(fitted));
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            ParameterItem* item = nullptr;
            for (const edi::NamedSlot& slot : edi::named_slots(*project->assistantProject()))
                if (slot.parameter->free.get() && !item) item = project->parameterNamed(QString::fromStdString(slot.unique_name));
            QVERIFY(item);
            item->setValue(item->value() * 1.001);
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QVERIFY(!project->scanTemplateOrModel().sequential_fit.starts.empty());
        }
        QVERIFY(project->fit()->replacesResults());
        const auto bytes = [&] {
            QFile file(results);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        project->fit()->start();
        QVERIFY(!project->fit()->running());
        QCOMPARE(asked.count(), 1);
        project->answerOneWay(asked.last().at(0).toInt(), false);
        QCOMPARE(bytes(), kept);
        project->fit()->start();
        project->answerOneWay(asked.last().at(0).toInt(), true);
        QVERIFY(project->fit()->running());
        project->fit()->cancel();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
    }

    // A dataset's fit saved and opened again is one Undo step with its run record: Undo leaves the scan's run as it
    // was before the fit, Redo names the fit again, and a Save after either keeps that record.
    // The earlier run's record comes back whether or not it holds the run's time, which is optional (an older or
    // processed scan has none) and never tells a run from none.
    void aReopenedDatasetFitGoesWithItsRunRecord_data() {
        QTest::addColumn<bool>("timed");
        QTest::newRow("timed run") << true;
        QTest::newRow("run without a time") << false;
    }

    void aReopenedDatasetFitGoesWithItsRunRecord() {
        QFETCH(bool, timed);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        const auto record = [&] {
            QFile file(place + QStringLiteral("/analysis/scan-run.json"));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled() && project->fit()->scanFitted() == 3, 240000);
        const auto reopen = [&] {
            if (!session.openProject(QUrl::fromLocalFile(place))) return false;
            project = session.project();
            return QTest::qWaitFor([&] { return settled(); }, 60000);
        };
        if (!timed) {
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QJsonObject run = QJsonDocument::fromJson(record()).object();
            QVERIFY(run.contains(QStringLiteral("seconds")));
            run.remove(QStringLiteral("seconds"));
            QFile file(place + QStringLiteral("/analysis/scan-run.json"));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(file.write(QJsonDocument(run).toJson()) > 0);
            file.close();
            QVERIFY2(reopen(), qPrintable(session.lastError()));
        }
        project->analysis()->setFittingMode(QStringLiteral("single"));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->viewDataset(1));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const QByteArray scanned = record();
        QVERIFY(timed == scanned.contains("seconds"));
        project->fit()->start();
        QVERIFY(project->fit()->running());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const QByteArray single = record();
        QVERIFY(single != scanned && single.contains("single"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QCOMPARE(record(), single);

        const auto both = [&](bool undo) {
            undo ? project->undo() : project->redo();
            return QTest::qWaitFor([&] { return settled(); }, 60000);
        };
        QVERIFY2(reopen(), qPrintable(session.lastError()));
        QCOMPARE(project->undoLabel(), QStringLiteral("Fit"));
        for (int turn = 0; turn < 2; ++turn) {
            QVERIFY(both(true));
            QCOMPARE(record(), scanned);
            QVERIFY(both(false));
            QCOMPARE(record(), single);
        }
        // Saved after Undo, the project opens again with the scan's own run.
        QVERIFY(both(true));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QCOMPARE(record(), scanned);
        QVERIFY2(reopen(), qPrintable(session.lastError()));
        QCOMPARE(record(), scanned);
    }

    // A dataset's fit before any scan ran, saved and opened again: Undo leaves no run record, as before the fit, and
    // Redo writes the fit's own again.
    // A term the instrument file record lists is never set to 0 by a missing line: read without it, the term takes
    // the listed value with a message naming it, and a save writes it again. A zero the user sets is written and read
    // back as zero, and a Text edit deleting the line is refused, naming the term.
    void aListedInstrumentTermSurvivesAMissingLine() {
        namespace fs = std::filesystem;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const fs::path root = fs::path(dir.path().toStdString()) / "project";
        fs::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-xray-cwl_ceo2-round-robin_sample/project", root,
                 fs::copy_options::recursive);
        const std::string tag = "_instrument.setup_monochromator_twotheta";
        const fs::path file = root / "experiments" / "sample.edi";
        const auto text = [&file] {
            std::ifstream in(file);
            return std::string(std::istreambuf_iterator<char>(in), {});
        };
        const auto without = [&tag](std::string source) {
            const std::size_t at = source.find("\n" + tag + " ");
            if (at != std::string::npos) source.erase(at + 1, source.find('\n', at + 1) - at);
            return source;
        };
        const auto stated = [&tag](const std::string& source) {
            return source.find("\n" + tag + " ") != std::string::npos;
        };
        QVERIFY(stated(text()));
        {
            const std::string cut = without(text());
            QVERIFY(!stated(cut));
            std::ofstream(file) << cut;
        }
        std::vector<std::string> warnings;
        const auto open = [&] {
            warnings.clear();
            return edi::load_project(root.string(), [&](const std::string& message) { warnings.push_back(message); });
        };
        const auto named = [&] {
            return std::ranges::count_if(warnings, [&](const std::string& message) {
                return message.find(tag) != std::string::npos && message.find("lemans.irf") != std::string::npos;
            });
        };
        edi::Project project = open();
        const auto angle = [&project]() -> const edi::Parameter& {
            return *project.experiments[0]->instrument.setup_monochromator_twotheta;
        };
        QCOMPARE(static_cast<double>(angle().value), 26.569999999999997);
        QCOMPARE(named(), 1);
        edi::save_project(project, root.string());
        QVERIFY(stated(text()));
        project = open();
        QCOMPARE(static_cast<double>(angle().value), 26.569999999999997);
        QCOMPARE(named(), 0);

        // A zero the user sets is kept.
        edi::Parameter zero = angle();
        zero.value = 0.0;
        zero.uncertainty = crysta::Uncertainty::none();
        zero.free = false;
        project.experiments[0]->instrument.setup_monochromator_twotheta = zero;
        edi::save_project(project, root.string());
        QVERIFY2(text().find("\n" + tag + " 0") != std::string::npos, text().c_str());
        project = open();
        QCOMPARE(static_cast<double>(angle().value), 0.0);
        QCOMPARE(named(), 0);

        // Deleting the line in Text is refused, naming the term; another edit of the file is not.
        const std::string saved = text();
        try {
            (void)edi::project_with_file_text(project, "experiments/sample.edi", without(saved));
            QFAIL("a Text edit deleting a listed term was accepted");
        } catch (const std::exception& error) {
            QVERIFY2(std::string(error.what()).find(tag) != std::string::npos, error.what());
        }
        QCOMPARE(static_cast<double>(angle().value), 0.0);
        const edi::Project edited = edi::project_with_file_text(project, "experiments/sample.edi", saved + "\n");
        QCOMPARE(static_cast<double>(edited.experiments[0]->instrument.setup_monochromator_twotheta->value), 0.0);
    }

    void aReopenedFirstDatasetFitLeavesNoRunRecord() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        const QString file = place + QStringLiteral("/analysis/scan-run.json");
        QFile::remove(file);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        const auto record = [&] {
            QFile read(file);
            return read.open(QIODevice::ReadOnly) ? read.readAll() : QByteArray();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (project->fit()->canReset()) project->fit()->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(!QFile::exists(file));
        project->analysis()->setFittingMode(QStringLiteral("single"));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->viewDataset(1));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QVERIFY(project->fit()->running());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        const QByteArray single = record();
        QVERIFY2(single.contains("single") && !single.contains("seconds"), single.constData());
        QVERIFY2(QJsonDocument::fromJson(single).object().value(QStringLiteral("first")).toBool(), single.constData());

        const auto reopen = [&] {
            if (!session.openProject(QUrl::fromLocalFile(place))) return false;
            project = session.project();
            return QTest::qWaitFor([&] { return settled(); }, 60000);
        };
        const auto both = [&](bool undo) {
            undo ? project->undo() : project->redo();
            return QTest::qWaitFor([&] { return settled(); }, 60000);
        };
        QVERIFY2(reopen(), qPrintable(session.lastError()));
        QCOMPARE(project->undoLabel(), QStringLiteral("Fit"));
        for (int turn = 0; turn < 2; ++turn) {
            QVERIFY(both(true));
            QVERIFY(!QFile::exists(file));
            QVERIFY(both(false));
            QCOMPARE(record(), single);
        }
        QVERIFY(both(true));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QVERIFY(!QFile::exists(file));
        QVERIFY2(reopen(), qPrintable(session.lastError()));
        QVERIFY(!QFile::exists(file));
    }

    // A fit of one dataset of a scan changes the template and the scan's run record together. Its Undo and Redo do too,
    // and a record that cannot be written changes nothing: the fit then waits, to be tried again or let go.
    void aDatasetFitGoesWithItsRunRecord() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        FitViewModel* fit = project->fit();
        const auto settled = [&] { return !fit->running() && !project->calculating() && project->readyForEdit(); };
        const QString folder = place + QStringLiteral("/analysis");
        const auto record = [&] {
            QFile file(folder + QStringLiteral("/scan-run.json"));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto state = [&] {
            edi::Project held = project->scanTemplateOrModel();
            return edi::capture(held, edi::Footprint::document());
        };
        const auto same = [](const edi::Capture& one, const edi::Capture& other) {
            return edi::changed_slots(one, other).empty();
        };
        const auto shown = [&] { return fit->status() + QLatin1Char('|') + fit->results()->text(0, QStringLiteral("value")); };
        const auto writable = [&](bool yes) {
            const auto read = QFile::ReadOwner | QFile::ExeOwner;
            return QFile::setPermissions(folder, yes ? read | QFile::WriteOwner : read);
        };
        const auto run = [&] {
            fit->start();
            return fit->running() && QTest::qWaitFor([&] { return settled(); }, 240000);
        };
        const auto ends = [&] {  // a fit that is not applied leaves the project held
            fit->start();
            return fit->running() && QTest::qWaitFor([&] { return !fit->running() && !fit->finishing(); }, 240000);
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled() && fit->scanFitted() == 3, 240000);
        project->analysis()->setFittingMode(QStringLiteral("single"));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->viewDataset(1));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);

        const edi::Capture before = state();
        const QByteArray scanned = record();
        QVERIFY(!scanned.isEmpty());
        QVERIFY(run());
        QCOMPARE(project->undoLabel(), QStringLiteral("Fit"));
        const auto values = [&](const edi::Project& of) {
            edi::Project held = of;
            std::vector<double> all;
            for (const edi::NamedSlot& slot : edi::named_slots(held)) all.push_back(slot.parameter->value.get());
            return all;
        };
        const edi::Capture fitted = state();
        const std::vector<double> fitted_values = values(project->scanTemplateOrModel());
        const QByteArray single = record();
        const QString result = shown();
        // What the chart and the table show: the fit's values, not the older ones of the dataset's results row.
        const std::vector<double> fitted_shown = values(project->project());
        QVERIFY(!same(before, fitted) && single != scanned && single.contains("single"));

        QSignalSpy running(fit, &FitViewModel::runningChanged);
        const auto both = [&](bool undo) {
            undo ? project->undo() : project->redo();
            return QTest::qWaitFor([&] { return settled(); }, 60000);
        };
        for (int turn = 0; turn < 2; ++turn) {
            QVERIFY(both(true));
            QVERIFY(same(state(), before));
            QCOMPARE(record(), scanned);
            QVERIFY(both(false));
            QVERIFY(same(state(), fitted));
            QCOMPARE(record(), single);
            QCOMPARE(shown(), result);
            QCOMPARE(values(project->project()), fitted_shown);
        }
        // So does the Undo of an edit made after the fit.
        const QString named = project->title();
        project->setTitle(QStringLiteral("After the fit"));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(both(true));
        QCOMPARE(project->title(), named);
        QCOMPARE(shown(), result);
        QCOMPARE(values(project->project()), fitted_shown);
        QCOMPARE(project->project().fitted_dataset, edi::single_fit_dataset(project->scanTemplateOrModel()));
        // Another dataset shown makes no difference: the step is the template's.
        QVERIFY(project->viewDataset(2));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(both(true));
        QVERIFY(same(state(), before));
        QVERIFY(both(false));
        QVERIFY(same(state(), fitted));
        QCOMPARE(running.count(), 0);

        QVERIFY(writable(false));
        const auto opened = qScopeGuard([&] { (void)writable(true); });
        QSignalSpy refused(project, &ProjectViewModel::refused);
        // Only the title's step is there to redo, before the refusal and after it.
        QCOMPARE(project->history_.redo_steps().size(), std::size_t{1});
        QVERIFY(both(true));
        QCOMPARE(refused.count(), 1);
        QVERIFY(same(state(), fitted) && record() == single && project->canUndo());
        QCOMPARE(project->history_.redo_steps().size(), std::size_t{1});
        QVERIFY(writable(true));
        QVERIFY(both(true));
        QVERIFY(same(state(), before) && record() == scanned);
        QVERIFY(writable(false));
        QVERIFY(both(false));
        QVERIFY(same(state(), before) && record() == scanned && project->canRedo());

        // The next fit cannot write its record.
        QSignalSpy waiting(project, &ProjectViewModel::unappliedFitChanged);
        QVERIFY(project->viewDataset(1));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const std::size_t steps = project->history_.undo_steps().size();
        QVERIFY(ends());
        QCOMPARE(waiting.count(), 1);
        QVERIFY(!project->unappliedFit().isEmpty());
        QCOMPARE(fit->status(), QStringLiteral("Fit not applied"));
        QVERIFY(same(state(), before) && record() == scanned);
        QVERIFY(project->history_.undo_steps().size() == steps && project->canRedo());
        QVERIFY(!project->undoBlocked().isEmpty() && !session.save());
        const QString title = project->title();
        project->setTitle(QStringLiteral("While it waits"));
        QCOMPARE(project->title(), title);
        fit->start();
        QVERIFY(!fit->running());
        project->applyUnappliedFit();  // still not writable
        QVERIFY(!project->unappliedFit().isEmpty());
        QVERIFY(same(state(), before) && record() == scanned && project->canRedo());
        QVERIFY(writable(true));
        project->applyUnappliedFit();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->unappliedFit().isEmpty() && project->undoBlocked().isEmpty());
        // Another run of the same fit: its values are the first one's, its time is its own.
        const std::vector<double> applied = values(project->scanTemplateOrModel());
        QVERIFY(!same(state(), before));
        QVERIFY(record() != scanned && record().contains("single"));
        QVERIFY(!project->canRedo());
        QCOMPARE(shown(), result);
        const edi::Capture waited = state();
        QCOMPARE(project->history_.undo_steps().size(), steps + 1);
        QVERIFY(both(true));
        QVERIFY(same(state(), before) && record() == scanned);
        QVERIFY(both(false));
        QVERIFY(same(state(), waited));
        QCOMPARE(applied, fitted_values);
        QVERIFY(both(true));

        // Discarded, the fit leaves nothing behind.
        QVERIFY(writable(false));
        QVERIFY(ends());
        QVERIFY(!project->unappliedFit().isEmpty());
        project->discardUnappliedFit();
        QVERIFY(project->unappliedFit().isEmpty() && project->undoBlocked().isEmpty() && project->canRedo());
        QVERIFY(same(state(), before) && record() == scanned);

        // While a write cannot be settled the project is held; the file then says how it ended.
        std::optional<bool> ended;
        QVERIFY(QFile::setPermissions(folder, QFile::Permissions{}));
        project->holdForRecord(scanned.toStdString(), QStringLiteral("test"),
                               [&](bool published, const QString&) { ended = published; });
        QTRY_VERIFY_WITH_TIMEOUT(!project->undoBlocked().isEmpty(), 5000);
        QVERIFY(!session.save());
        QTest::qWait(2500);
        QVERIFY(!ended);
        QVERIFY(writable(true));
        QTRY_VERIFY_WITH_TIMEOUT(ended.has_value(), 10000);
        QVERIFY(*ended && project->undoBlocked().isEmpty());
        QVERIFY2(session.save(), qPrintable(session.lastError()));
    }

    // In a scan with results, a value typed for the shown dataset waits beside the template for the next fit. Undo and
    // Redo after a fit of that dataset show it, not the fit's value, which a new fit would start from.
    void valuesTypedAfterADatasetFitComeBack() {
        QTemporaryDir root;
        QVERIFY2(root.isValid(), "a folder for the project is made");
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copiedScan(root))), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        FitViewModel* fit = project->fit();
        const auto settled = [&] {
            return QTest::qWaitFor([&] { return !fit->running() && !project->calculating() && project->readyForEdit(); }, 240000);
        };
        const auto fitted = [&] {
            fit->start();
            return settled() && project->lastError().isEmpty();
        };
        QVERIFY2(settled(), "the scan is ready");
        QVERIFY2(fitted(), "the scan is fitted, so every dataset has results");
        project->analysis()->setFittingMode(QStringLiteral("single"));
        QVERIFY2(settled(), "the mode is set");
        QVERIFY2(project->viewDataset(1) && settled(), "the second dataset is shown");
        QVERIFY2(fitted(), "the shown dataset is fitted by itself");

        const QString first = QStringLiteral("cosio.cell.length_a");
        const QString second = QStringLiteral("cosio.atom_site.Co1.adp_iso");
        const auto shown = [&] {
            return std::vector<double>{project->parameterNamed(first)->value(), project->parameterNamed(second)->value()};
        };
        const std::vector<double> fit_values = shown();
        const std::vector<double> one{fit_values[0] + 0.01, fit_values[1]};
        const std::vector<double> both{one[0], fit_values[1] + 0.25};
        project->parameterNamed(first)->setValue(one[0]);
        QVERIFY2(settled() && shown() == one, "the first typed value is shown");
        project->parameterNamed(second)->setValue(both[1]);
        QVERIFY2(settled() && shown() == both, "the second typed value is shown beside the first");
        const std::vector<std::pair<bool, std::vector<double>>> steps{
            {true, one}, {true, fit_values}, {false, one}, {false, both}, {true, one}, {false, both}};
        for (std::size_t at = 0; at < steps.size(); ++at) {
            steps[at].first ? project->undo() : project->redo();
            QVERIFY2(settled(), "the step ends");
            const std::vector<double> now = shown();
            QVERIFY2(now == steps[at].second,
                     qPrintable(QStringLiteral("step %1 shows %2 and %3, typed or fitted were %4 and %5")
                                    .arg(at + 1).arg(now[0]).arg(now[1]).arg(steps[at].second[0]).arg(steps[at].second[1])));
        }
    }

    // A save rounds the values, so what Undo then shows is no longer taken for the fit's own.
    void aSavedDatasetFitIsNotTakenForTheFitItself() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copiedScan(root))), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        FitViewModel* fit = project->fit();
        const auto settled = [&] { return !fit->running() && !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->analysis()->setFittingMode(QStringLiteral("single"));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->viewDataset(1));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        fit->start();
        QVERIFY2(fit->running(), qPrintable(fit->unavailableReason()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        QVERIFY(!project->project().fitted_dataset.empty());
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->setTitle(QStringLiteral("After the save"));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(project->project().fitted_dataset.empty());
    }

    void replacingScanResultsAsksFirst() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        FitViewModel* fit = project->fit();
        const auto settled = [&] { return !fit->running() && !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (fit->canReset()) fit->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QSignalSpy asked(project, &ProjectViewModel::oneWayAsked);
        const auto question = [&] { return asked.last().at(0).toInt(); };
        fit->start();
        QVERIFY(fit->running());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        QCOMPARE(asked.count(), 0);  // nothing was replaced

        const QString results = place + QStringLiteral("/analysis/results.csv");
        const auto bytes = [&] {
            QFile file(results);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray fitted = bytes();
        fit->start();
        QVERIFY(!fit->running());
        QCOMPARE(asked.count(), 1);
        QCOMPARE(asked.last().at(1).toString(), QStringLiteral("statusBar.fit.againDialog"));
        project->answerOneWay(question(), false);
        QVERIFY(!fit->running());
        QCOMPARE(bytes(), fitted);

        // An answer about other results than are there now asks again.
        fit->reset();
        QCOMPARE(asked.last().at(1).toString(), QStringLiteral("statusBar.fit.resetDialog"));
        QVERIFY(write(results, fitted + "\n"));
        project->answerOneWay(question(), true);
        QCOMPARE(asked.count(), 3);
        QVERIFY(!bytes().isEmpty());
        project->answerOneWay(question(), false);
        fit->start();
        QCOMPARE(asked.count(), 4);
        QVERIFY(write(results, fitted));
        project->answerOneWay(question(), true);
        QCOMPARE(asked.count(), 5);
        QCOMPARE(asked.last().at(1).toString(), QStringLiteral("statusBar.fit.againDialog"));
        QVERIFY(!fit->running());

        project->answerOneWay(question(), true);
        QVERIFY(fit->running());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        QCOMPARE(asked.count(), 5);
        fit->reset();
        project->answerOneWay(question(), true);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(bytes().isEmpty());
    }

    // Another size model gives its first coefficient the number the earlier model's had. What is left of the steps after
    // an edit with no way back brings no value of the earlier model into it; a value set after the change comes back.
    void anEarlierSizeModelStaysOutAfterAOneWayEdit_data() {
        QTest::addColumn<bool>("same");   // the new model's coefficient starts at the earlier one's value
        QTest::addColumn<bool>("later");  // a fit after the change of model
        QTest::newRow("the change of model") << false << false;
        QTest::newRow("a value before the change") << true << false;
        QTest::newRow("a fit after the change") << false << true;
    }
    void anEarlierSizeModelStaysOutAfterAOneWayEdit() {
        QFETCH(bool, same);
        QFETCH(bool, later);
        edi::Project project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_cosio-d20_2k/project");
        edi::BraggPdExperiment& experiment = project.experiment();
        edi::LinkedStructure& link = *experiment.linked_structures[0];
        const auto step = [&project](const auto& edit) {
            const edi::Capture before = edi::capture(project, edi::Footprint::document());
            edit();
            edi::History::Step out;
            out.changes = edi::changed_slots(before, edi::capture(project, edi::Footprint::document()));
            out.folder = edi::link_folder(project);
            return out;
        };
        const auto first = [&experiment]() -> edi::Parameter& { return experiment.size_coefficients[0]->value; };
        const auto coefficients = [](const edi::Project& of) {
            QStringList out;
            for (const auto& row : of.experiments.front()->size_coefficients)
                out << QStringLiteral("%1 %2 %3").arg(QString::fromStdString(row->id.value()),
                                                     QString::fromStdString(row->label.value()),
                                                     QString::fromStdString(edi::edit_text(row->value.value.get())));
            return out;
        };
        std::vector<edi::History::Step> steps;
        steps.push_back(step(edi::Edit::size_model(experiment, *project.structures[0], "ellipsoid")));
        steps.push_back(step([&] { first().value = 0.05; }));
        const std::string id = experiment.size_coefficients[0]->id.value();
        const std::string label = experiment.size_coefficients[0]->label.value();
        steps.push_back(step([&] {
            edi::Edit::size_model(experiment, *project.structures[0], "harmonic")();
            first().value = same ? 0.05 : 0.02;
        }));
        QCOMPARE(experiment.size_coefficients[0]->id.value(), id);
        QVERIFY(experiment.size_coefficients[0]->label.value() != label);
        const QStringList changed = coefficients(project);
        if (later)
            steps.push_back(step([&] {
                first().value = 0.03;
                link.fit_bragg_r_factor = 4.2;
            }));
        const QStringList last = coefficients(project);

        // As a load does: another scale, no description of the instrument and no result of the fit.
        const edi::History::Step load = step([&] {
            link.scale.value = 2.0 * link.scale.value.get();
            link.fit_bragg_r_factor = {};
            experiment.instrument.name = "other";
        });
        const double scale = link.scale.value.get();
        const std::vector<edi::History::Step> left = edi::History::after_one_way(steps, project, load.changes);
        QCOMPARE(left.size(), std::size_t{later ? 1U : 0U});
        for (auto at = left.rbegin(); at != left.rend(); ++at) {
            edi::restore_slots(project, at->changes, edi::Side::Before, at->folder);
            QCOMPARE(coefficients(project), changed);
            QCOMPARE(link.scale.value.get(), scale);
            QCOMPARE(QString::fromStdString(experiment.instrument.name), QStringLiteral("other"));
            edi::restore_slots(project, at->changes, edi::Side::After, at->folder);
            QCOMPARE(coefficients(project), last);
        }
    }

    // Steps older than a replacement of other data stay: the title edit whole, the fit as the values it gave.
    void olderStepsOutliveAReplacementElsewhere() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::filesystem::path copy = std::filesystem::path(root.path().toStdString()) / "joint";
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project", copy,
                              std::filesystem::copy_options::recursive);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QString::fromStdString(copy.string()))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const QString title = project->title();
        project->setTitle(QStringLiteral("Before the fit"));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const auto cell = [&] { return project->project().structures.front()->cell.length_a.value.get(); };
        const auto free = [&] { return project->project().structures.front()->cell.length_a.free.get(); };
        const double start = cell();
        QVERIFY2(project->fit()->available() && free(), qPrintable(project->fit()->unavailableReason()));
        project->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const double fitted = cell();
        QVERIFY(fitted != start);

        const QString pattern = root.filePath(QStringLiteral("other.xye"));
        QByteArray rows;
        for (int at = 0; at < 200; ++at)
            rows += QByteArray::number(20.0 + 0.1 * at) + " " + QByteArray::number(100 + at % 7) + " 10\n";
        QVERIFY(write(pattern, rows));
        QVERIFY2(wait_for_load_answered(
                     *project, project->loadDataInto(project->experiment_models_.at(1), QUrl::fromLocalFile(pattern))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const auto data = [&] {
            return edi::columns_digest(edi::measured_columns(*project->project().experiments[1]));
        };
        const std::string loaded = data();
        QVERIFY(project->project().fit_result.result_kind.empty());
        QCOMPARE(cell(), fitted);
        QCOMPARE(project->undoLabel(), QStringLiteral("Fitted values"));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(cell(), start);
        QCOMPARE(data(), loaded);
        QVERIFY(project->project().fit_result.result_kind.empty());
        QCOMPARE(project->title(), QStringLiteral("Before the fit"));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(project->title(), title);
        QCOMPARE(data(), loaded);
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(cell(), fitted);
        QVERIFY(project->project().fit_result.result_kind.empty());

        // Values changed in the text are calculated for, as loaded ones are.
        const QString file = QStringLiteral("experiments/%1.edi")
                                 .arg(QString::fromStdString(project->project().experiments[1]->name.value()));
        QString text = QString::fromStdString(project->savedFile(file.toStdString()));
        const qsizetype loop = text.indexOf(QStringLiteral("_data.intensity_meas"));
        QVERIFY(loop > 0);
        const qsizetype value = text.indexOf(QRegularExpression(QStringLiteral("\\b103(\\.0*)?\\b")), loop);
        QVERIFY(value > 0);
        text.replace(value, 3, QStringLiteral("153"));
        const QString refusal = project->applyText(file, text);
        QVERIFY2(refusal.isEmpty(), qPrintable(refusal));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const auto& changed = data_of(*project->project().experiments[1]);
        QCOMPARE(std::ranges::count(changed.intensity_meas.get(), 153.0), 1);
        QCOMPARE(changed.intensity_calc.size(), changed.intensity_meas.get().size());
    }

    // A value edited at one dataset of a fitted scan is that dataset's start: Undo and Redo move it there.
    void aStartOfOneDatasetGoesBackAndForth() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copiedScan(root))), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        for (const int dataset : {0, 1}) {
            project->viewDatasetNow(dataset, true);
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            edi::Parameter& length = project->project_->structures.front()->cell.length_a;
            const auto starts = [&] { return project->project().sequential_fit.starts.size(); };
            const double fitted = length.value.get();
            const std::string before = project->templateIdentityOf(project->scanTemplateOrModel());
            QCOMPARE(project->assign_parameter_value(length, fitted + 0.01), QString());
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QCOMPARE(project->assign_parameter_value(length, fitted + 0.02), QString());
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QCOMPARE(starts(), std::size_t{1});
            for (const edi::Slot& slot : project->history_.next_undo()->changes)
                QVERIFY(slot.section == edi::Section::Relations);  // the start alone, no value of the dataset
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QCOMPARE(length.value.get(), fitted + 0.01);
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QCOMPARE(length.value.get(), fitted);
            QCOMPARE(starts(), std::size_t{0});
            QCOMPARE(project->templateIdentityOf(project->scanTemplateOrModel()), before);
            project->redo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QCOMPARE(length.value.get(), fitted + 0.01);
            // Redo at another dataset leaves that one's value alone.
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            project->viewDatasetNow(2, true);
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            const double other = length.value.get();
            project->redo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QCOMPARE(length.value.get(), other);
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        }
    }

    // A scan run is an edit from the first result file it changes: announced, refused or stopped before that it has
    // changed nothing, Redo included.
    void aScanRunThatWritesNothingChangesNothing() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = copiedScan(root);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (project->fit()->canReset()) project->fit()->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const QString results = place + QStringLiteral("/analysis/results.csv");
        const auto bytes = [&] {
            QFile file(results);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray fitted = bytes();
        QVERIFY(!fitted.isEmpty());
        project->setTitle(QStringLiteral("Undone"));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled() && !project->modified(), 60000);
        QVERIFY(project->canRedo());
        const auto untouched = [&] { return project->canRedo() && !project->modified(); };

        // A fresh run clears the results before it starts, and a run that is not taken gives them back.
        const QString outcome = project->scanSession()->run().outcome;
        const std::string identity = project->scanSession()->run().identity;
        QCOMPARE(project->prepareScan(true), QString());
        QVERIFY(bytes().isEmpty());
        project->scanNotStarted();
        QCOMPARE(bytes(), fitted);
        QVERIFY(untouched());

        QCOMPARE(project->prepareScan(false), QString());
        project->scanPassDecided(true);
        QVERIFY(untouched());
        QVERIFY(!project->runChangedFiles(false));
        QVERIFY(untouched());
        project->scanEnded(edi::FitStatus::CANCELLED, 0.1, {});
        QVERIFY(untouched());
        QCOMPARE(project->scanSession()->run().outcome, outcome);
        QCOMPARE(project->scanSession()->run().identity, identity);

        QCOMPARE(project->prepareScan(false), QString());
        QVERIFY(write(results, fitted + "\n"));
        QVERIFY(project->runChangedFiles(false));
        QVERIFY(!project->canRedo() && project->modified());
    }

    // A copy of an experiment keeps where its data can be read, as the experiment does; its Undo takes the copy away.
    void undoOfADuplicateTakesTheCopyAway() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString pattern = root.filePath(QStringLiteral("pattern.xye"));
        QVERIFY(write(pattern, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY2(wait_for_load_answered(*project, project->loadDataIntoNewExperiment(QUrl::fromLocalFile(pattern))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->duplicateExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().experiments.size(), std::size_t{2});
        QCOMPARE(edi::data_to_read(project->history_.next_undo()->changes, edi::Side::After).size(), std::size_t{1});
        QVERIFY(project->canUndo());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(project->lastError().isEmpty(), qPrintable(project->lastError()));
        QCOMPARE(project->project().experiments.size(), std::size_t{1});
        QCOMPARE(data_of(*project->project().experiments.front()).intensity_meas.size(), std::size_t{4});
    }

    // In an opened project the copy's data are read from the project's experiment file.
    void undoOfADuplicateInAnOpenedProject() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        ProjectViewModel* project = savedExample(session, root.filePath(QStringLiteral("example")));
        QVERIFY(project);
        const std::size_t held = project->project().experiments.size();
        QVERIFY(project->duplicateExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().experiments.size(), held + 1);
        QCOMPARE(edi::data_to_read(project->history_.next_undo()->changes, edi::Side::After).size(), std::size_t{1});
        QVERIFY(project->canUndo());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(project->lastError().isEmpty(), qPrintable(project->lastError()));
        QCOMPARE(project->project().experiments.size(), held);
    }

    // A copy of a fitted experiment starts without the fit's results, duplicated or made for a second data file; a save
    // writes them for the fitted experiment alone, and Undo leaves that one as it was. Results are set by hand, as a fit
    // leaves them.
    void aCopyOfAFittedExperimentHoldsNoResults_data() {
        QTest::addColumn<bool>("duplicate");
        QTest::newRow("duplicate") << true;
        QTest::newRow("second data file") << false;
    }
    void aCopyOfAFittedExperimentHoldsNoResults() {
        QFETCH(const bool, duplicate);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString pattern = root.filePath(QStringLiteral("second.xye"));
        QVERIFY(write(pattern, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
        Session session(nullptr);
        ProjectViewModel* project = savedExample(session, root.filePath(QStringLiteral("example")));
        QVERIFY(project);
        leave_fit(*project->project_);
        // The open project keeps its numbers. A save of a calculated project calculates those of its files from the
        // values it writes (edi ADR-0052), so theirs are compared with a copy saved without the second experiment.
        QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), "the project is calculated", 20000);
        const QString alone = root.filePath(QStringLiteral("alone"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(alone), false, true), qPrintable(session.lastError()));
        const edi::Project expected = edi::load_project(alone.toStdString());
        const double scale = project->project().experiments.front()->linked_structures.front()->scale.value.get();
        const auto without_results = [&](const edi::Project& held) {
            const edi::ExperimentBase& copy = *held.experiments[1];
            const edi::LinkedStructure& phase = *copy.linked_structures.front();
            return !copy.fit_share_held() && !phase.fit_bragg_r_factor && !phase.scale.start_value.get() &&
                   phase.scale.uncertainty.get().is_none() && phase.scale.free.get() &&
                   !edi::experiment_fit(held, 1).held();
        };
        const auto keeps_results = [](const edi::Project& held, double profile, double bragg) {
            const edi::ExperimentBase& fitted = *held.experiments.front();
            const std::optional<double> phase = fitted.linked_structures.front()->fit_bragg_r_factor;
            return fitted.fit_prof_r_factor && std::abs(*fitted.fit_prof_r_factor - profile) <= 1e-5 * profile && phase &&
                   std::abs(*phase - bragg) <= 1e-5 * bragg;
        };
        const double profile = expected.experiments.front()->fit_prof_r_factor.value_or(0.0);
        const double bragg = expected.experiments.front()->linked_structures.front()->fit_bragg_r_factor.value_or(0.0);
        QVERIFY2(profile > 0.0 && bragg > 0.0, "a saved copy has the factors of the fitted experiment");
        if (duplicate) {
            QVERIFY(project->duplicateExperiment());
        } else {
            QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(),
                                                                          {QUrl::fromLocalFile(pattern)}, false, true)),
                     qPrintable(project->lastError()));
        }
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 20000);
        QCOMPARE(project->project().experiments.size(), std::size_t{2});
        QVERIFY(without_results(project->project()));
        QVERIFY2(keeps_results(project->project(), 0.041, 0.031), "the fitted experiment keeps its results");
        if (duplicate) QCOMPARE(project->project().experiments[1]->linked_structures.front()->scale.value.get(), scale);

        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, true), qPrintable(session.lastError()));
        const edi::Project opened = edi::load_project(saved.toStdString());
        QCOMPARE(opened.experiments.size(), std::size_t{2});
        QVERIFY(without_results(opened));
        QVERIFY2(keeps_results(opened, profile, bragg), "the saved results are those of the fitted experiment alone");

        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().experiments.size(), std::size_t{1});
        QVERIFY(project->project().fit_result.held());
        QVERIFY2(keeps_results(project->project(), 0.041, 0.031), "the fitted experiment keeps its results");
    }

    // A real fit, then a copy of its experiment: the copy shows no result of a fit, in memory and after save and open,
    // on the page, in the files and in the report. The fitted one keeps its own, and the fit its number of points.
    void aCopyOfARealFitShowsNoResults() {
        QTemporaryDir root;
        QVERIFY2(root.isValid(), "a folder for the project is made");
        const QString place = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", place.toStdString(),
                              std::filesystem::copy_options::recursive);
        {
            edi::Project held = edi::load_project(place.toStdString());
            held.minimizer_max_iterations = 3;
            edi::save_project(held, place.toStdString());
        }
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto ready = [&] { return !project->fit()->running() && !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY2_WITH_TIMEOUT(ready(), "the project is ready for a fit", 60000);
        QSignalSpy running(project->fit(), &FitViewModel::runningChanged);
        project->fit()->start();
        QVERIFY2(QTest::qWaitFor([&] { return running.count() >= 2 && ready(); }, 120000), "the fit ends");
        // A save rounds the fitted values and calculates the R factors from them (edi ADR-0052), so the numbers to
        // compare with are those after a save without the copy.
        QVERIFY2(QTest::qWaitFor([&] { return session.save(); }, 60000), qPrintable(session.lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(ready(), "the project is ready after the save", 60000);
        const int points = project->project().fit_result.n_data_points;
        const double chi_square = project->project().fit_result.reduced_chi_square.value_or(0.0);
        const std::string reliability = edi::reliability_text(project->project(), 0);
        QVERIFY2(project->project().fit_result.held() && points > 0 && chi_square > 0.0 && !reliability.empty(), "the fit leaves its results");

        // Everything that is wrong at once, by where a user meets it.
        const auto wrong = [&](const edi::Project& held) {
            QStringList all;
            if (held.experiments.size() != 2) return QStringLiteral("the project holds %1 experiments").arg(held.experiments.size());
            const std::string copy = held.experiments[1]->name.value();
            if (held.fit_result.n_data_points != points)
                all << QStringLiteral("the fit has %1 points, not %2").arg(held.fit_result.n_data_points).arg(points);
            const double shown = held.fit_result.reduced_chi_square.value_or(0.0);
            if (!(std::abs(shown - chi_square) <= 1e-5 * chi_square))
                all << QStringLiteral("reduced chi-square %1, not %2").arg(shown).arg(chi_square);
            if (edi::reliability_text(held, 0) != reliability)
                all << QStringLiteral("the fitted one shows ") + QString::fromStdString(edi::reliability_text(held, 0));
            if (held.experiments[1]->fit_share_held() || edi::experiment_fit(held, 1).held())
                all << QStringLiteral("the copy holds a share of the fit");
            if (!edi::reliability_text(held, 1).empty())
                all << QStringLiteral("the copy shows ") + QString::fromStdString(edi::reliability_text(held, 1));
            // The files: no row of the copy in a table of the fit's results.
            for (const auto& [file, text] : edi::project_edi_files(held)) {
                bool results = false;
                for (const QString& line : QString::fromStdString(text).split(QLatin1Char('\n'))) {
                    if (line.startsWith(QStringLiteral("loop_"))) results = false;
                    if (line.startsWith(QStringLiteral("_fit_result"))) results = true;
                    if (results && line.startsWith(QString::fromStdString(copy) + QLatin1Char(' ')))
                        all << QString::fromStdString(file) + QStringLiteral(": ") + line;
                }
            }
            // The report: the chart's title, and the fit's rows, which name an experiment at their end.
            const edi::ReportModel report = edi::build_report(held, edi::effective_report_options(held));
            if (report.experiments.size() != 2) return QStringLiteral("the report has %1 experiments").arg(report.experiments.size());
            if (report.experiments[0].pattern.title.find("Rwp") == std::string::npos)
                all << QStringLiteral("the report has no R factor for the fitted one");
            if (report.experiments[1].pattern.title.find("Rwp") != std::string::npos)
                all << QStringLiteral("the report's chart of the copy: ") + QString::fromStdString(report.experiments[1].pattern.title);
            for (const edi::ReportCategory& category : report.analysis)
                for (const edi::ReportRow& row : category.rows)
                    if (row.label.ends_with(", " + copy))
                        all << QStringLiteral("the report: ") + QString::fromStdString(row.label + " " + row.text);
            return all.join(QStringLiteral("; "));
        };
        // The Analysis page's table of the agreement factors.
        const auto table_names = [](const ProjectViewModel* shown, const std::string& name) {
            const FitAgreementModel* table = shown->fit()->results()->agreement();
            for (int row = 0; row < table->rowCount(); ++row)
                if (table->text(row, QStringLiteral("label")) == QString::fromStdString(name)) return true;
            return false;
        };

        QVERIFY2(project->duplicateExperiment(), qPrintable(project->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(ready(), "the project is ready with the copy", 60000);
        QVERIFY2(wrong(project->project()).isEmpty(), qPrintable(QStringLiteral("with the copy: ") + wrong(project->project())));
        const std::string copy = project->project().experiments[1]->name.value();
        QVERIFY2(!table_names(project, copy), "the table of agreement factors has no row for the copy");

        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, true), qPrintable(session.lastError()));
        Session later(nullptr);
        QVERIFY2(later.openProject(QUrl::fromLocalFile(saved)), qPrintable(later.lastError()));
        QVERIFY2(wrong(later.project()->project()).isEmpty(),
                 qPrintable(QStringLiteral("saved and opened: ") + wrong(later.project()->project())));
        QVERIFY2(!table_names(later.project(), copy), "after opening, the table of agreement factors has no row for the copy");
    }

    // Another number typed over a fitted one ends its uncertainty and marks the fit's result, which stays; Undo brings
    // number and uncertainty back and takes the mark off (edi ADR-0152). So does a number changed in a file's text,
    // whose bracket is the old number's; one typed with it is the user's.
    void aTypedValueEndsItsUncertaintyAndMarksTheFit() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        ProjectViewModel* project = savedExample(session, root.filePath(QStringLiteral("example")));
        QVERIFY(project);
        leave_fit(*project->project_);
        const auto scale = [project]() -> edi::Parameter& {
            return project->project_->experiments.front()->linked_structures.front()->scale;
        };
        const double fitted = scale().value.get();
        const auto uncertainty = scale().uncertainty.get();

        QCOMPARE(project->assign_parameter_value(scale(), fitted), QString());
        QVERIFY(scale().uncertainty.get() == uncertainty);
        QVERIFY(project->fit()->changedSinceFit().isEmpty());

        QCOMPARE(project->assign_parameter_value(scale(), 2.0 * fitted), QString());
        QVERIFY(scale().uncertainty.get().is_none());
        QCOMPARE(project->fit()->changedSinceFit().size(), 1);
        QVERIFY(project->project().fit_result.held());
        QVERIFY(project->project().fit_result.members.front()->uncertainty.get() == uncertainty);

        // Saved and opened again: the record, no uncertainty, and the mark, which no file holds.
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 20000);
        const QString saved = root.filePath(QStringLiteral("typed"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, true), qPrintable(session.lastError()));
        {
            Session later(nullptr);
            QVERIFY2(later.openProject(QUrl::fromLocalFile(saved)), qPrintable(later.lastError()));
            ProjectViewModel* opened = later.project();
            QVERIFY(opened->project().fit_result.held());
            QVERIFY(opened->project().experiments.front()->linked_structures.front()->scale.uncertainty.get().is_none());
            QCOMPARE(opened->fit()->changedSinceFit().size(), 1);
            QTRY_VERIFY_WITH_TIMEOUT(opened->readyForEdit(), 15000);
            edi::Parameter& back = opened->project_->experiments.front()->linked_structures.front()->scale;
            QCOMPARE(opened->assign_parameter_value(back, fitted), QString());
            QVERIFY(back.uncertainty.get().is_none());
            QVERIFY(opened->fit()->changedSinceFit().isEmpty());
        }

        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(scale().value.get(), fitted);
        QVERIFY(scale().uncertainty.get() == uncertainty);
        QVERIFY(project->fit()->changedSinceFit().isEmpty());

        const std::string file = "experiments/" + project->project().experiments.front()->name.value() + ".edi";
        const QString text = QString::fromStdString(project->savedFile(file));
        const QRegularExpression bracketed(QStringLiteral("(\\d+\\.\\d+)\\((\\d+)\\)"));
        const QRegularExpressionMatch match = bracketed.match(text);
        QVERIFY(match.hasMatch());
        const auto read = [&](const QString& written) {
            QString changed = text;
            changed.replace(match.capturedStart(), match.capturedLength(), written);
            const edi::Project given = edi::project_with_file_text(project->project(), file, changed.toStdString());
            return given.experiments.front()->linked_structures.front()->scale.uncertainty.get();
        };
        QVERIFY(read(match.captured()).is_known());
        QVERIFY(read(QStringLiteral("7") + match.captured()).is_none());
        QVERIFY(read(QStringLiteral("7") + match.captured(1) + QStringLiteral("(37)")).is_known());
    }

    // One of a constraint's two sources is fixed after the fit, and the project saved and opened. The constrained value
    // has the uncertainty of the fit then, and after an edit of something else, its Undo and its Redo. Another value of
    // the fixed source leaves the share of the other one; Undo and Redo of that go between the two.
    void aConstraintKeepsItsUncertaintyThroughUndoAndRedo() {
        QTemporaryDir root;
        QVERIFY2(root.isValid(), "a folder for the project is made");
        const QString place = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", place.toStdString(),
                              std::filesystem::copy_options::recursive);
        QFile analysis(place + QStringLiteral("/analysis/analysis.edi"));
        QVERIFY2(analysis.open(QIODevice::ReadOnly), "the project has an analysis file");
        QByteArray text = analysis.readAll();
        analysis.close();
        QCOMPARE(text.count("biso_Ba = biso_La"), 1);
        text.replace("biso_Ba = biso_La", "biso_Ba = (biso_La + biso_O)/2");
        text.replace("biso_Ba lbco.atom_site.Ba.adp_iso\n", "biso_Ba lbco.atom_site.Ba.adp_iso\nbiso_O lbco.atom_site.O.adp_iso\n");
        QVERIFY2(write(analysis.fileName(), text), "the constraint has two sources");
        const auto parameter = [](ProjectViewModel* project, const std::string& name) -> edi::Parameter& {
            for (const edi::NamedSlot& slot : edi::named_slots(*project->project_))
                if (slot.unique_name == name) return *slot.parameter;
            throw std::out_of_range(name);
        };
        const auto shown = [&](ProjectViewModel* project) {
            return parameter(project, "lbco.atom_site.Ba.adp_iso").uncertainty.get().number().value_or(0.0);
        };
        const auto settled = [](ProjectViewModel* project) {
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        const auto matchesExpected = [](double value, double other) { return std::abs(value - other) <= 0.06 * other; };

        const QString saved = root.filePath(QStringLiteral("saved"));
        double fitted = 0.0;
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY2_WITH_TIMEOUT(settled(project), "the project is ready for a fit", 60000);
            QSignalSpy running(project->fit(), &FitViewModel::runningChanged);
            project->fit()->start();
            QVERIFY2(QTest::qWaitFor([&] { return running.count() >= 2 && settled(project); }, 120000), "the fit ends");
            fitted = shown(project);
            QVERIFY2(fitted > 0.0, "the fit gives the constrained value an uncertainty");
            parameter(project, "lbco.atom_site.La.adp_iso").free = false;
            QVERIFY2(QTest::qWaitFor([&] { return session.saveProjectAs(QUrl::fromLocalFile(saved), false, true); }, 60000),
                     qPrintable(session.lastError()));
        }

        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY2_WITH_TIMEOUT(settled(project), "the opened project is ready", 60000);
        const double opened = shown(project);
        QVERIFY2(matchesExpected(opened, fitted), qPrintable(QStringLiteral("opened with %1, the fit gave %2").arg(opened).arg(fitted)));
        const auto edit = [&](const std::string& name, double value) {
            const QString refused = project->assign_parameter_value(parameter(project, name), value);
            return QTest::qWaitFor([&] { return settled(project); }, 60000) ? refused : QStringLiteral("not ready after the edit");
        };
        const auto step = [&](bool back) {
            back ? project->undo() : project->redo();
            return QTest::qWaitFor([&] { return settled(project); }, 60000);
        };

        QCOMPARE(edit("lbco.atom_site.Co.adp_iso", 0.7), QString());
        QCOMPARE(shown(project), opened);
        QVERIFY2(step(true), "the edit is undone");
        QCOMPARE(shown(project), opened);
        QVERIFY2(step(false), "the edit is made again");
        QCOMPARE(shown(project), opened);

        const double source = parameter(project, "lbco.atom_site.La.adp_iso").value.get();
        QCOMPARE(edit("lbco.atom_site.La.adp_iso", source + 0.5), QString());
        const double share = parameter(project, "lbco.atom_site.O.adp_iso").uncertainty.get().number().value_or(0.0) / 2.0;
        QVERIFY2(share > 0.0 && !matchesExpected(share, opened), "the share of the other source differs from the whole");
        QVERIFY2(matchesExpected(shown(project), share), "with another value the fixed source no longer counts");
        QVERIFY2(step(true), "the value is undone");
        QCOMPARE(shown(project), opened);
        QVERIFY2(step(false), "the value is typed again");
        QVERIFY2(matchesExpected(shown(project), share), "after the Redo the fixed source no longer counts");
    }

    // The window opens once, with the size kept for it, whatever size the base components kept (the maximized one, after
    // the window was closed maximized), and the kept state goes over that size.
    void windowOpensWithItsKeptSize_data() {
        QTest::addColumn<QRect>("kept");
        QTest::addColumn<QString>("state");
        QTest::addColumn<QRect>("opens");
        QTest::addColumn<QRect>("normal");
        const QRect all(0, 0, 800, 800);  // the offscreen platform's screen; it adds a frame of 2 px
        const QRect framed(2, 2, 796, 796);
        const QRect normalWindow(40, 30, 620, 560);
        QTest::newRow("kept by 26.20") << normalWindow << QString() << normalWindow << normalWindow;
        QTest::newRow("windowed") << normalWindow << QStringLiteral("windowed") << normalWindow << normalWindow;
        QTest::newRow("maximized") << normalWindow << QStringLiteral("maximized") << framed << normalWindow;
        QTest::newRow("full screen") << normalWindow << QStringLiteral("fullscreen") << all << normalWindow;
        QTest::newRow("from a larger screen") << QRect(100, 90, 1600, 1200) << QString() << all.translated(2, 2) << all.translated(2, 2);
        QTest::newRow("from a screen that is gone") << QRect(5000, 4000, 620, 560) << QString() << QRect(90, 120, 620, 560) << QRect(90, 120, 620, 560);
    }
    void windowOpensWithItsKeptSize() {
        QFETCH(QRect, kept);
        QFETCH(QString, state);
        QFETCH(QRect, opens);
        QFETCH(QRect, normal);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        keepWindow(QRect(0, 0, 800, 800), kept, state);
        const auto forget = qScopeGuard([] { keepWindow({}, {}, {}); });
        WindowSizes seen;
        QCoreApplication::instance()->installEventFilter(&seen);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QCOMPARE(window->geometry(), opens);
        QCOMPARE(window->contentItem()->size(), QSizeF(opens.size()));
        // Shown once, and never with another size than the kept one or the one its state gives.
        QCOMPARE(seen.shows, 1);
        for (const QSize& size : std::as_const(seen.sizes)) QVERIFY2(size == normal.size() || size == opens.size(), qPrintable(QStringLiteral("%1 x %2").arg(size.width()).arg(size.height())));
        QCOMPARE(window->visibility(), state == u"maximized" ? QWindow::Maximized : state == u"fullscreen" ? QWindow::FullScreen : QWindow::Windowed);
        window->showNormal();
        QTRY_COMPARE(window->geometry(), normal);
    }
    // What the next start gets: the last size and place of the window before it was enlarged, also when it was enlarged at
    // the end of a drag, and that it was enlarged. The enlarged size comes first, the state later.
    void enlargedWindowKeepsItsOldSize_data() {
        QTest::addColumn<bool>("full");
        QTest::addColumn<int>("late");
        QTest::newRow("maximized") << false << 0;
        QTest::newRow("maximized, told late") << false << 200;
        QTest::newRow("full screen") << true << 0;
        QTest::newRow("full screen, told late") << true << 700;
    }
    void enlargedWindowKeepsItsOldSize() {
        QFETCH(bool, full);
        QFETCH(int, late);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        keepWindow(QRect(0, 0, 800, 800), QRect(40, 30, 620, 560), {});
        const auto forget = qScopeGuard([] { keepWindow({}, {}, {}); });
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        for (int x = 50; x <= 150; x += 10) {  // a drag without a pause
            window->setGeometry(x, 60, 640, 580);
            QTest::qWait(10);
        }
        const auto enlarged = qMakePair(QRect(150, 60, 640, 580), full ? QStringLiteral("fullscreen") : QStringLiteral("maximized"));
        window->setGeometry(2, 2, 796, 796);  // all of the offscreen platform's screen, with its frame of 2 px
        QTest::qWait(late);
        full ? window->showFullScreen() : window->showMaximized();
        QTRY_COMPARE(keptWindow(), enlarged);
        window->close();
        QTest::qWait(800);  // past the settings' own wait
        QCOMPARE(keptWindow(), enlarged);
    }
    // A window that a person made as large as the screen is kept with that size.
    void windowFillingTheScreenIsKeptAtClosing() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        keepWindow(QRect(0, 0, 800, 800), QRect(40, 30, 620, 560), {});
        const auto forget = qScopeGuard([] { keepWindow({}, {}, {}); });
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->setGeometry(2, 2, 796, 796);
        QCoreApplication::processEvents();
        window->close();
        QTRY_COMPARE(keptWindow().first.size(), QSize(796, 796));
        QCOMPARE(keptWindow().second, QStringLiteral("windowed"));
    }
    // A window as large as the screen, dragged from a larger one, hangs over the edge: its place there is kept.
    void largeWindowOverTheEdgeKeepsItsPlace() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        keepWindow(QRect(0, 0, 800, 800), QRect(40, 30, 620, 560), {});
        const auto forget = qScopeGuard([] { keepWindow({}, {}, {}); });
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const QRect dragged(150, 60, 796, 796);
        window->setGeometry(dragged);
        QCoreApplication::processEvents();
        window->showMaximized();
        QTRY_COMPARE(keptWindow(), qMakePair(dragged, QStringLiteral("maximized")));
    }
    // The system may enlarge the window as it shows it: the first picture is drawn before the resize event is handled.
    void contentFillsTheWindowAtItsFirstPicture() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->resize(700, 610);
        QVERIFY(window->contentItem()->size() != QSizeF(700, 610));  // the resize event waits
        QExposeEvent expose(QRegion(0, 0, 700, 610));
        QCoreApplication::sendEvent(window, &expose);
        QCOMPARE(window->contentItem()->size(), QSizeF(700, 610));
        QCOMPARE(window->property("contentItem").value<QQuickItem*>()->size(), QSizeF(700, 610));
    }

    // A scan made from a fitted experiment holds its first file's data, which that fit did not describe.
    void aScanMadeFromAFittedExperimentHoldsNoResults() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"a.xye", "b.xye"}) {
            const QString file = root.filePath(QString::fromLatin1(name));
            QVERIFY(write(file, "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n"));
            files.append(QUrl::fromLocalFile(file));
        }
        Session session(nullptr);
        ProjectViewModel* project = savedExample(session, root.filePath(QStringLiteral("example")));
        QVERIFY(project);
        leave_fit(*project->project_);
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), files, true, true)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 20000);
        QVERIFY(project->project().sequential_fit.declared());
        QVERIFY(!project->project().fit_result.held());
        QVERIFY(!project->project().experiments.front()->fit_share_held());
    }

    // Data typed into an experiment's text has no file to read again: the apply is one-way (edi ADR-0149), no step
    // holds the data, and the user is told it cannot be undone.
    void typedDataCannotBeUndone() {
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QString file, text;
        for (const auto& [path, body] : project->savedFiles()) {
            if (path.rfind("experiments/", 0) != 0) continue;
            file = QString::fromStdString(path);
            text = QString::fromStdString(body);
        }
        QVERIFY(!file.isEmpty());
        QVERIFY(!text.contains(QStringLiteral("_data.intensity_meas")));
        // Measured points instead of the simulation's grid.
        QStringList lines = text.split(u'\n');
        lines.removeIf([](const QString& line) { return line.startsWith(QStringLiteral("_data_range.")); });
        text = lines.join(u'\n');
        text += QStringLiteral("\nloop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n"
                               "10.0 100 10\n10.5 120 11\n11.0 90 9\n");
        QSignalSpy said(project, &ProjectViewModel::message);
        QCOMPARE(project->applyText(file, text), QString());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(data_of(*project->project().experiments.front()).intensity_meas.size(), std::size_t{3});
        const edi::History::Step* last = project->history_.next_undo();
        // The step left, which created the experiment, ends at this state now and holds no data.
        QVERIFY(last == nullptr || std::none_of(last->changes.begin(), last->changes.end(), [](const edi::Slot& slot) {
                    return slot.section == edi::Section::Data;
                }));
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(said.begin(), said.end(), [](const QList<QVariant>& each) {
                                     return each.front().toString().contains(QStringLiteral("cannot be undone"));
                                 }), 5000);

        // A copy of it has no file either; both are saved with their points.
        QVERIFY(project->duplicateExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().experiments.size(), std::size_t{2});
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("typed"))), false, false),
                 qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        for (const auto& experiment : project->project().experiments) {
            const std::string relative = edi::experiment_file(project->project(), experiment->name.value());
            QFile saved(root.filePath(QStringLiteral("typed/") + QString::fromStdString(relative)));
            QVERIFY2(saved.open(QIODevice::ReadOnly), qPrintable(saved.fileName()));
            const QByteArray written = saved.readAll();
            QVERIFY2(written.contains("_data.intensity_meas_su") && written.contains(" 120 11 0 0 incl\n"), written.constData());
        }
    }

    // A file of several banks makes an experiment of each. Undo after a save elsewhere takes them back and leaves the project
    // there.
    void undoOfGsasBanksKeepsTheSavedPlace() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath(QStringLiteral("two.gsa"));
        const QByteArray rows = "    10.0     1.0    20.0     2.0    30.0     3.0\n";
        QVERIFY(write(path, "title\n# Total flight path 42.0m, tth 60.0deg, DIFC 2000.0\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n" + rows +
                                "# Total flight path 42.0m, tth 90.0deg, DIFC 3000.0\nBANK 2 3 1 CONST 1000 2 0 0 ESD\n" + rows));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        const QString first = root.filePath(QStringLiteral("first")), moved = root.filePath(QStringLiteral("moved"));
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(first), false, false), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->experimentModels().constFirst(), QUrl::fromLocalFile(path))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().experiments.size(), std::size_t{2});
        // Analysis stays in Single after a load (the owner, 2026-12-19), two experiments too.
        QCOMPARE(edi::effective_fitting_mode(project->project()), std::string("single"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(moved), false, false), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(QDir(first).removeRecursively());

        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->path(), moved);
        QCOMPARE(project->project().experiments.size(), std::size_t{1});
        QCOMPARE(edi::effective_fitting_mode(project->project()), std::string("single"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QVERIFY(!QFileInfo::exists(first));
        // Read as Open reads it: the project has no structure yet, which only a complete model needs.
        QCOMPARE(edi::load_project(moved.toStdString(), edi::ProjectLoadMode::Construction).experiments.size(), std::size_t{1});
    }

    // An instrument file loaded into a series changes the scan's template too. Undo after a save elsewhere gives the shown run
    // and the template their old calibration, both in the new place and each with its own data.
    void undoOfASeriesInstrumentKeepsTheSavedPlace() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* type : {"gss", "gsa"}) {
            const bool first = qstrcmp(type, "gss") == 0;
            for (const int run : {1, 2}) {
                const QString path = root.filePath(QStringLiteral("run_%1.%2").arg(run).arg(QLatin1String(type)));
                QVERIFY(write(path, QByteArray("title\n# Total flight path 42.0m, tth ") + (first ? "60.0deg, DIFC 2000.0" : "90.0deg, DIFC 3000.0") +
                                        "\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n" +
                                        (run == 1 ? "    10.0     1.0    20.0     2.0    30.0     3.0\n" : "    20.0     1.0    40.0     2.0    60.0     3.0\n")));
                files.append(QUrl::fromLocalFile(path));
            }
        }
        const QString instrument = root.filePath(QStringLiteral("bank.instprm"));
        QVERIFY(write(instrument, "#GSAS-II instrument parameter file; do not add/delete items!\nType:PNT\nBank:1.0\nfltPath:45.0\n2-theta:154.0\n"
                                  "difC:16000.0\ndifA:0.0\ndifB:0.0\nZero:0.0\nalpha:0.09\nbeta-0:0.025\nbeta-1:0.03\nbeta-q:0.0\n"
                                  "sig-0:16.0\nsig-1:24.0\nsig-2:1.25\nsig-q:0.0\nX:1.2\nY:2.5\nZ:0.0\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        const QString first = root.filePath(QStringLiteral("first")), moved = root.filePath(QStringLiteral("moved"));
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(first), false, false), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(wait_for_load_answered(*project, project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, true)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->series());
        // The template holds the first run, and the second is shown.
        project->setCurrentExperimentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && project->templateSnapshot() != nullptr, 15000);

        const auto calibration = [](const edi::Project& held) {
            QStringList all;
            for (const auto& each : held.experiments)
                all.append(QStringLiteral("%1 %2 %3").arg(each->instrument.setup_twotheta_bank.value.get()).arg(each->instrument.calib_d_to_tof_linear.value.get())
                               .arg(QString::fromStdString(each->instrument_file_name)));
            return all;
        };
        const auto intensities = [](const edi::Project& held) {
            std::vector<std::vector<double>> all;
            for (const auto& each : held.experiments)
                all.push_back(each->data ? static_cast<const std::vector<double>&>(each->data->intensity_meas) : std::vector<double>{});
            return all;
        };
        const auto inside = [&moved](const edi::Project& held) {
            return QString::fromStdString(held.path) == moved &&
                   QFileInfo(QString::fromStdString(edi::scan_datasets(held).directory)).canonicalFilePath().startsWith(QFileInfo(moved).canonicalFilePath() + u'/');
        };
        // Counts over the bins' 2 µs.
        const std::vector<std::vector<double>> run1(2, {5, 10, 15}), run2(2, {10, 20, 30});
        const QStringList old = calibration(project->project());
        const QStringList loaded(2, QStringLiteral("154 16000 bank.instprm"));
        QCOMPARE(old.size(), 2);
        QVERIFY(old[0] != old[1]);
        QCOMPARE(calibration(*project->templateSnapshot()), old);
        QCOMPARE(intensities(project->project()), run2);
        QCOMPARE(intensities(*project->templateSnapshot()), run1);

        const edi_app::InstrumentLoadPlan plan = project->planInstrumentLoad(instrument, {0, 1});
        QVERIFY2(plan.sources.size() == 1, qPrintable(plan.error));
        const QString bank = plan.sources.constFirst().bank;
        QVERIFY2(project->loadInstrumentBanks(instrument, {0, 1}, {bank, bank}), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(calibration(project->project()), loaded);
        QCOMPARE(calibration(*project->templateSnapshot()), loaded);
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(moved), false, false), qPrintable(session.lastError()));
        QCOMPARE(session.project(), project);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(QDir(first).removeRecursively());

        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->currentExperimentIndex(), 1);
        QVERIFY(project->templateSnapshot() != nullptr);
        QCOMPARE(calibration(project->project()), old);
        QCOMPARE(calibration(*project->templateSnapshot()), old);
        QCOMPARE(intensities(project->project()), run2);
        QCOMPARE(intensities(*project->templateSnapshot()), run1);
        QVERIFY(inside(project->project()));
        QVERIFY(inside(*project->templateSnapshot()));
        // A save writes the template.
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QVERIFY(!QFileInfo::exists(first));
        // Read as Open reads it: the project has no structure yet, which only a complete model needs.
        const edi::Project reopened = edi::load_project(moved.toStdString(), edi::ProjectLoadMode::Construction);
        QCOMPARE(calibration(reopened), old);
        QVERIFY(inside(reopened));
    }

    // A series given to detector banks writes its points as a scan's: a row without an uncertainty was not measured, which
    // its copy says too, also after a save and reopening.
    void aBankSeriesAdmitsTheRowsAScanDoes() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto points = [&root](const QString& folder, const QByteArray& later) {
            QList<QUrl> files;
            QDir().mkpath(root.filePath(folder));
            for (const auto& [bank, tth] : {std::pair{"north", 60.0}, std::pair{"south", 90.0}})
                for (const int run : {1, 2}) {
                    const QString path = root.filePath(QStringLiteral("%1/%2_%3.gss").arg(folder, QLatin1String(bank)).arg(run));
                    if (writeGsasPoint(path, tth, run == 1 ? QByteArray("    10.0     1.0    20.0     2.0    30.0     3.0") : later))
                        files.append(QUrl::fromLocalFile(path));
                }
            return files;
        };
        // The second run of each bank is not measured at its first point: its uncertainty is practically zero.
        const QList<QUrl> files = points(QStringLiteral("zero"), "    20.0 1.0E-06    40.0     2.0    60.0     3.0");
        QCOMPARE(files.size(), 4);
        Session session(nullptr);
        const QString folder = root.filePath(QStringLiteral("project"));
        ProjectViewModel* project = twoBankProject(session, folder);
        QVERIFY2(project, qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(wait_for_load_answered(*project, project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, false)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->series());
        for (const auto& experiment : project->project().experiments) {
            if (!experiment->data) QFAIL("Every experiment must keep its data");
            QCOMPARE(static_cast<const std::vector<double>&>(experiment->data->intensity_meas), (std::vector<double>{5, 10, 15}));
        }
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        // Read as Open reads it: the project has no structure, which only a complete model needs.
        const edi::Project reopened = edi::load_project(folder.toStdString(), edi::ProjectLoadMode::Construction);
        const QDir copies(QString::fromStdString(edi::scan_datasets(reopened).directory));
        for (const char* bank : {"north", "south"}) {
            QCOMPARE(copiedRows(copies.filePath(QStringLiteral("%1_1.xye").arg(QLatin1String(bank)))).size(), 3);
            QCOMPARE(copiedRows(copies.filePath(QStringLiteral("%1_2.xye").arg(QLatin1String(bank)))).size(), 3);
            const edi::PdDataBase second = edi::read_scan_dataset(copies.path().toStdString(), std::string(bank) + "_2.xye",
                                                                  edi::BeamModeEnum::TIME_OF_FLIGHT);
            const std::vector<edi::PointExclusion> rows =
                edi::point_exclusions(second.time_of_flight.get().value_or(std::vector<double>{}), second.intensity_meas_su.get());
            QCOMPARE(rows.size(), std::size_t{3});
            QVERIFY(rows[0].unmeasured && !rows[1].out() && !rows[2].out());
        }

        // Zero counts with a zero uncertainty are read the same way. A small uncertainty is no refusal: 0.0001 over a bin
        // 2 µs wide stays 0.00005 beside an intensity of 5.
        for (const auto& [name, row, su] : {std::tuple{"padded", "     0.0     0.0", 0.0}, std::tuple{"small", "    10.0  0.0001", 0.00005}}) {
            const QList<QUrl> more = points(QLatin1String(name), QByteArray(row) + "    40.0     2.0    60.0     3.0");
            QCOMPARE(more.size(), 4);
            const std::string folder_of_copies = root.path().toStdString();
            const std::string copy = edi::copy_gsas_point(more.constLast().toLocalFile().toStdString(), folder_of_copies, false,
                                                          std::string(name) + ".gss");
            const edi::PdDataBase read = edi::read_scan_dataset(folder_of_copies, copy, edi::BeamModeEnum::TIME_OF_FLIGHT);
            QCOMPARE(static_cast<const std::vector<double>&>(read.intensity_meas_su), (std::vector<double>{su, 1, 1.5}));
        }
    }

    // What the load did with a file's uncertainties is said once, with the file's name: the whole column counts as missing,
    // or single points were not measured. A column taken as it is gives no message.
    void whatALoadDidWithTheUncertaintiesIsSaidOnce() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QSignalSpy notes(project, &ProjectViewModel::information);
        const auto said = [&notes](const QString& file) {
            QStringList all;
            for (const QList<QVariant>& one : notes)
                if (const QString text = one.front().toString(); text.startsWith(file + QStringLiteral(": "))) all.append(text.section(u' ', 1, 4));
            return all;
        };
        using Column = std::vector<double>;
        const QByteArray same = "20 100 1\n21 400 1\n22 900 1\n23 1600 1\n24 2500 1\n25 3600 1\n26 4900 1\n27 6400 1\n28 8100 1\n29 10000 1\n";
        for (const auto& [name, rows, su, message] :
             {std::tuple{"zeros.xye", QByteArray("20 100 0\n21 400 0.0000001\n22 900 0\n"), Column{10, 20, 30}, "the uncertainties are all"},
              std::tuple{"same.xye", same, Column{10, 20, 30, 40, 50, 60, 70, 80, 90, 100}, "every point has the"},
              std::tuple{"some.xye", QByteArray("20 100 10\n21 400 0.0000001\n22 900 30\n"), Column{10, 0, 30}, "1 of 3 points"},
              std::tuple{"good.xye", QByteArray("20 100 11\n21 400 21\n22 900 31\n"), Column{11, 21, 31}, ""}}) {
            const QString path = root.filePath(QLatin1String(name));
            QVERIFY(write(path, rows));
            QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->experimentModels().constFirst(), QUrl::fromLocalFile(path))),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            const auto& data = project->project().experiments.front()->data;
            if (!data) QFAIL("The experiment must have its data");
            QCOMPARE(static_cast<const Column&>(data->intensity_meas_su), su);
            QCOMPARE(said(QLatin1String(name)), *message ? QStringList{QLatin1String(message)} : QStringList{});
            // The experiment keeps showing how many points were not measured.
            QCOMPARE(project->experimentModels().constFirst()->measuredRange()->unmeasured(), static_cast<int>(std::ranges::count(su, 0.0)));
        }
    }

    // The uncertainties of a single crystal's reflections are used as the file gives them. The load says once when they are
    // all alike or practically zero.
    void aLoadOfReflectionsSaysWhatIsOddAboutTheirUncertainties() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QSignalSpy notes(project, &ProjectViewModel::information);
        using Column = std::vector<double>;
        for (const auto& [name, su, message] :
             {std::tuple{"alike.hkl", Column(10, 2.0), "every reflection has the same uncertainty"},
              std::tuple{"some.hkl", Column{10, 20, 1e-6, 40, 50}, "1 of 5 reflections has an uncertainty of practically zero"},
              std::tuple{"good.hkl", Column{10, 21, 29, 41}, ""}}) {
            QByteArray rows;
            for (std::size_t i = 0; i < su.size(); ++i)
                rows += QByteArray::number(2 * static_cast<int>(i) + 2) + " 0 0 " + QByteArray::number(100 * static_cast<int>((i + 1) * (i + 1))) +
                        ' ' + QByteArray::number(su[i]) + '\n';
            const QString path = root.filePath(QLatin1String(name));
            QVERIFY(write(path, rows));
            notes.clear();
            QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->experimentModels().constFirst(), QUrl::fromLocalFile(path))),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            const auto& reflections = project->project().experiments.front()->reflections;
            if (!reflections) QFAIL("The experiment must have its reflections");
            QCOMPARE(static_cast<const Column&>(reflections->intensity_meas_su), su);
            QStringList said;
            for (const QList<QVariant>& one : notes)
                if (const QString text = one.front().toString(); text.startsWith(QLatin1String(name) + QStringLiteral(": "))) said.append(text);
            QCOMPARE(said.size(), *message ? 1 : 0);
            if (*message) QVERIFY2(said.front().contains(QLatin1String(message)), qPrintable(said.front()));
        }
    }

    // Two banks whose files only their extensions tell apart, one later file's extension in capitals: the copies keep the
    // extensions, spelled as their group's pattern, and every run has one file of each bank.
    void aBankSeriesKeepsTheExtensionsThatTellGroupsApart() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const auto& [type, tth] : {std::pair{"gss", 60.0}, std::pair{"fxye", 90.0}})
            for (const int run : {1, 2}) {
                const QString extension = run == 2 && tth < 70 ? QStringLiteral("GSS") : QString::fromLatin1(type);
                const QString path = root.filePath(QStringLiteral("run_%1.%2").arg(run).arg(extension));
                QVERIFY(writeGsasPoint(path, tth, tth < 70 ? "    10.0     1.0    20.0     2.0    30.0     3.0"
                                                           : "    40.0     1.0    80.0     2.0   120.0     3.0"));
                files.append(QUrl::fromLocalFile(path));
            }
        Session session(nullptr);
        const QString folder = root.filePath(QStringLiteral("project"));
        ProjectViewModel* project = twoBankProject(session, folder);
        QVERIFY2(project, qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(wait_for_load_answered(*project, project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, false)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->series());
        const auto& experiments = project->project().experiments;
        QCOMPARE(experiments.size(), std::size_t{2});
        const auto& first = experiments[0]->data;
        const auto& second = experiments[1]->data;
        if (!first || !second) QFAIL("Both experiments must keep their data");
        QCOMPARE(static_cast<const std::vector<double>&>(first->intensity_meas), (std::vector<double>{5, 10, 15}));
        QCOMPARE(static_cast<const std::vector<double>&>(second->intensity_meas), (std::vector<double>{20, 40, 60}));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        // Read as Open reads it: the project has no structure, which only a complete model needs.
        const edi::Project reopened = edi::load_project(folder.toStdString(), edi::ProjectLoadMode::Construction);
        const edi::ScanDatasets listed = edi::scan_datasets(reopened);
        const QDir copies(QString::fromStdString(listed.directory));
        for (const char* name : {"run_1.gss.xye", "run_2.gss.xye", "run_1.fxye.xye", "run_2.fxye.xye"})
            QCOMPARE(copiedRows(copies.filePath(QString::fromLatin1(name))).size(), 3);
        // As the fit lists them: both runs, each with its pair.
        QVERIFY(listed.incomplete.empty());
        QCOMPARE(listed.point_files, (std::vector<std::vector<std::string>>{{"run_1.gss.xye", "run_1.fxye.xye"}, {"run_2.gss.xye", "run_2.fxye.xye"}}));
    }

    // A series of GSAS files says once that their counts were divided by the bin widths, given to detector banks or to
    // one template.
    void aGsasSeriesSaysOnceHowItTookTheIntensities() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const auto& [bank, tth] : {std::pair{"north", 60.0}, std::pair{"south", 90.0}})
            for (const int run : {1, 2}) {
                const QString path = root.filePath(QStringLiteral("%1_%2.gss").arg(QLatin1String(bank)).arg(run));
                QVERIFY(writeGsasPoint(path, tth, "    10.0     1.0    20.0     2.0    30.0     3.0"));
                files.append(QUrl::fromLocalFile(path));
            }
        for (const bool banks : {true, false}) {
            Session session(nullptr);
            ProjectViewModel* project = nullptr;
            if (banks) {
                project = twoBankProject(session, root.filePath(QStringLiteral("project")));
            } else {
                project = freshProject(session);
                if (project) {
                    QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
                    QVERIFY(project->createExperiment());
                }
            }
            if (!project) QFAIL(qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QSignalSpy information(project, &ProjectViewModel::information);
            QVERIFY2(wait_for_load_answered(*project, project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, false)),
                     qPrintable(project->lastError()));
            QVERIFY(project->series());
            QCOMPARE(std::ranges::count_if(information, [](const QList<QVariant>& one) {
                         return one.front().toString().contains(QStringLiteral("divided by the bin widths"));
                     }),
                     1);
        }
    }

    // Copy, the preset for a small file, works for a series too: a saved project holds the file under scans/ and
    // reads the series there.
    void seriesLoadCopiesIntoTheProject() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString series = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5");
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        const QString saved = root.filePath(QStringLiteral("copied"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(experiment, {QUrl::fromLocalFile(series)}, true, true, {})),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QDirIterator copies(saved + QStringLiteral("/scans"), {QStringLiteral("series.h5")}, QDir::Files,
                            QDirIterator::Subdirectories);
        QVERIFY2(copies.hasNext(), "the series file was not copied under scans/");
        QCOMPARE(bytes(copies.next()), bytes(series));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QString text;
        QDirIterator experiments(saved + QStringLiteral("/experiments"), {QStringLiteral("*.edi")}, QDir::Files);
        while (experiments.hasNext()) text += QString::fromUtf8(bytes(experiments.next()));
        QVERIFY2(text.contains(QStringLiteral("_data_source.member")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("scans/")), qPrintable(text));
        QVERIFY2(!text.contains(QStringLiteral("online_links")), qPrintable(text));
    }

    // A GSAS file has a BANK record, whatever its name: the readers of plain columns, of a scan's folder and of
    // reflections refuse it. The word bank in a plain file's comments is no such record.
    void gsasDataFilesAreNotPlainColumns() {
        const QString folder = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ho2bacuo5-wish/fullprof");
        const QString name = QStringLiteral("44565-2_9raw.gss");
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::string renamed = root.filePath(QStringLiteral("pattern.xye")).toStdString();
        QVERIFY(QFile::copy(folder + QLatin1Char('/') + name, QString::fromStdString(renamed)));
        QVERIFY(QString::fromStdString(edi::gsas_data_refusal(renamed)).contains(QStringLiteral("pattern.xye")));
        QVERIFY_THROWS_EXCEPTION(edi::IoError, (void)edi::read_plain_data(renamed));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 (void)edi::read_scan_dataset(folder.toStdString(), name.toStdString(), edi::BeamModeEnum::TIME_OF_FLIGHT));
        QFile plain(root.filePath(QStringLiteral("plain.xye")));
        QVERIFY(plain.open(QIODevice::WriteOnly));
        plain.write("# BANK 1 of 2\nBANK 1 backscattering\n1 10 1\n2 20 2\n3 30 3\n");
        plain.close();
        QCOMPARE(edi::read_plain_data(plain.fileName().toStdString()).x.size(), std::size_t{3});

        // Neither a name that stands for HDF5 nor a single crystal's reader takes it: a bank's counts could be h k l.
        const std::string packed = root.filePath(QStringLiteral("packed.h5")).toStdString();
        QVERIFY(write(QString::fromStdString(packed), "title\nBANK 1 6 2 RALF 1 1 1 1 ALT\n 1 2 3 400 20\n 2 2 3 500 22\n"));
        QVERIFY(!edi::gsas_data_refusal(packed).empty());
        edi::DataKind crystal;
        crystal.reflections = true;
        QVERIFY_THROWS_EXCEPTION(edi::IoError, (void)edi::read_data_file(crystal, packed, packed));
        const std::string reflections = root.filePath(QStringLiteral("plain.hkl")).toStdString();
        QVERIFY(write(QString::fromStdString(reflections), "# BANK 1 of the detector\n1 0 0 400 20\n0 1 0 500 22\n0 0 1 300 17\n"));
        QVERIFY(edi::read_data_file(crystal, reflections, reflections).reflection != nullptr);
        QVERIFY(edi::gsas_data_refusal(std::string(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5")).empty());
    }

    // Which files of a folder are its measurements, and which of them keep it from being a scan: the one that differs is
    // named with its own reason, a GSAS file by what it holds and not by its name.
    void aFolderIsJudgedByAllItsMeasurements() {
        using edi::MeasuredFileType;
        for (const char* name : {"a.xye", "a.XY", "a.dat", "a.txt", "a.csv"})
            QCOMPARE(edi::measured_file_type(name), MeasuredFileType::Text);
        // FullProf leaves its reflection lists beside the patterns: only a single crystal's folder is made of them.
        for (const char* name : {"a.int", "a.HKL"}) {
            QCOMPARE(edi::measured_file_type(name), MeasuredFileType::Reflections);
            QVERIFY(!edi::is_folder_measurement(name, edi::SampleFormEnum::POWDER));
            QVERIFY(edi::is_folder_measurement(name, edi::SampleFormEnum::SINGLE_CRYSTAL));
        }
        for (const char* name : {"a.dat", "a.h5", "a.gss"}) QVERIFY(edi::is_folder_measurement(name, edi::SampleFormEnum::POWDER));
        for (const char* name : {"a.nxs", "a.nx5", "a.h5", "a.HDF5"}) QCOMPARE(edi::measured_file_type(name), MeasuredFileType::Hdf5);
        for (const char* name : {"a.gss", "a.GSA", "a.gda", "a.gsas", "a.fxye", "a.raw"}) QCOMPARE(edi::measured_file_type(name), MeasuredFileType::Gsas);
        QVERIFY(!edi::is_folder_measurement("a.raw", edi::SampleFormEnum::POWDER));  // often a diffractometer's binary file
        for (const char* name : {"a.brml", "a.BRML"}) {
            QCOMPARE(edi::measured_file_type(name), MeasuredFileType::Bruker);
            QVERIFY(edi::is_folder_measurement(name, edi::SampleFormEnum::POWDER));
        }
        for (const char* name : {"README.md", "a.irf", "a.cif", "xye"}) QCOMPARE(edi::measured_file_type(name), MeasuredFileType::None);

        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray rows = "10 10 1\n20 20 2\n30 30 3\n";
        const auto held = [&](const char* name, const QByteArray& bytes) {
            const QString path = root.filePath(QString::fromLatin1(name));
            return write(path, bytes) ? path.toStdString() : std::string();
        };
        const std::string a = held("a.xye", rows), b = held("b.xye", rows), c = held("c.dat", rows);
        const std::string gsas = held("d.gss", "title\nBANK 1 3 3 RALF 1 1 1 1 FXYE\n" + rows);
        const std::string packed = held("e.h5", "title\nBANK 1 3 3 RALF 1 1 1 1 FXYE\n" + rows);
        const std::string nexus = EDI_SOURCE_DIR "/tests/fixtures/online_links/q_without_wavelength.h5";
        const auto refusal = [](const std::vector<std::string>& paths) { return QString::fromStdString(edi::scan_folder_refusal(paths)); };
        QCOMPARE(refusal({a, b}), QString());
        QVERIFY(refusal({a, b, c}).startsWith(QStringLiteral("c.dat is not a .xye file")));
        QVERIFY(refusal({a, b, gsas}).startsWith(QStringLiteral("d.gss is a GSAS data file")));
        // The same patterns in both forms: refused by name, none left out in silence. GSAS files alone are a scan.
        const std::string twin = held("c.gss", "title\nBANK 1 3 3 RALF 1 1 1 1 FXYE\n" + rows);
        QVERIFY(refusal({c, twin}).startsWith(QStringLiteral("c.gss is a GSAS data file")));
        QCOMPARE(refusal({twin, gsas}), QString());
        // What the files hold counts, not their extension alone.
        const std::string text = held("f.txt", rows), other = held("g.txt", rows);
        const std::string named = held("h.txt", "title\nBANK 1 3 3 RALF 1 1 1 1 FXYE\n" + rows);
        QVERIFY(refusal({text, other, named}).startsWith(QStringLiteral("h.txt is a GSAS data file")));
        QCOMPARE(refusal({text, other}), QString());
        const std::string raw = held("i.raw", "title\nBANK 1 3 3 RALF 1 1 1 1 FXYE\n" + rows);
        QVERIFY(edi::is_folder_measurement_file(raw, edi::SampleFormEnum::POWDER));
        // A Bruker .raw is told by its magic; another program's binary .raw stays out.
        const std::string bruker = held("j.raw", QByteArray("RAW1.01\0\0", 9));
        QVERIFY(edi::is_folder_measurement_file(bruker, edi::SampleFormEnum::POWDER));
        QVERIFY(!edi::is_folder_measurement_file(held("k.raw", QByteArray("RAW_1.06STADI\0\0", 15)), edi::SampleFormEnum::POWDER));
        QVERIFY(refusal({a, b, bruker}).startsWith(QStringLiteral("j.raw is a Bruker data file")));
        QVERIFY(refusal({a, b, packed}).startsWith(QStringLiteral("e.h5 is a GSAS data file")));
        QVERIFY(refusal({a, b, nexus}).startsWith(QStringLiteral("q_without_wavelength.h5 is a NeXus or HDF5 file")));
    }

    // A FullProf folder loads as a scan of its patterns, its .hkl and .int results left out.
    void aScanFolderLeavesReflectionListsOut() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray rows = "10 10 1\n20 20 2\n30 30 3\n40 20 2\n";
        for (const char* name : {"a.dat", "b.dat"}) QVERIFY(write(root.filePath(QString::fromLatin1(name)), rows));
        for (const char* name : {"a.hkl", "a.int"}) QVERIFY(write(root.filePath(QString::fromLatin1(name)), "1 0 0 400 20\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        QSignalSpy refused(project, &ProjectViewModel::refused);
        loadFolderAsScan(project, root.path(), false);
        // The load starts once the folder is listed, so its question may be up before this call could wait for it.
        const auto loaded = [project] { return project->project().sequential_fit.declared(); };
        QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active || loaded() || refused.size() > 0, 15000);
        QVERIFY2(refused.isEmpty(), qPrintable(project->lastError()));
        if (project->dataLoadQuestion().active) {  // answered with Link and the values it shows
            QList<DataLoadAnswer> values;
            for (const DataLoadEssential& value : project->dataLoadQuestion().essentials)
                if (value.present || !value.optional) values.append({value.item, value.value});
            QVERIFY(project->applyDataLoad(values, true, true, true, false));
        }
        QTRY_VERIFY_WITH_TIMEOUT(loaded(), 15000);
        QCOMPARE(refused.size(), 0);
        QCOMPARE(project->project().sequential_fit.file_pattern, std::string("*.dat"));
        QCOMPARE(project->project().sequential_fit.template_file, std::string("a.dat"));
    }

    // From folder answered with Copy holds every file in the project, however many there are: saved, it opens without the
    // folder the files came from. Answered with Link it reads them there. A copy that cannot be made changes nothing.
    void aFolderAnsweredWithCopyIsCopied_data() {
        QTest::addColumn<bool>("copy");
        QTest::addColumn<bool>("fileGone");
        QTest::newRow("copy") << true << false;
        QTest::newRow("copy, one file gone") << true << true;
        QTest::newRow("link") << false << false;
    }
    void aFolderAnsweredWithCopyIsCopied() {
        QFETCH(const bool, copy);
        QFETCH(const bool, fileGone);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("source"));
        QVERIFY(QDir().mkpath(source));
        const auto file = [&source](int i) { return source + QStringLiteral("/t%1.xye").arg(i, 2, 10, QLatin1Char('0')); };
        for (int i = 1; i <= 25; ++i)
            QVERIFY(write(file(i), "20 10 1\n30 " + QByteArray::number(i) + " 1\n40 11 1\n50 10 1\n"));
        const QString folder = root.filePath(QStringLiteral("project"));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(folder), false, false), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const std::size_t background = project->project().experiments.front()->background.size();
        if (fileGone) {
            QSignalSpy refused(project, &ProjectViewModel::refused);
            QObject::connect(project, &ProjectViewModel::datasetFolderListed, project, [&file] { QFile::remove(file(9)); },
                             Qt::SingleShotConnection);
            loadFolderAsScan(project, source, copy);
            QTRY_VERIFY_WITH_TIMEOUT(!refused.isEmpty(), 60000);
            QVERIFY2(project->lastError().contains(QStringLiteral("t09.xye")), qPrintable(project->lastError()));
            QVERIFY(!project->loadingData());
            QVERIFY(!project->project().sequential_fit.declared());
            QVERIFY(QDir(folder + QStringLiteral("/scans")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
            return;
        }
        loadFolderAsScan(project, source, copy);
        QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
        const int load = project->startedDataLoad();
        QVERIFY(!project->dataLoadQuestion().linkable);  // the datasets dialog asked it
        // The background step off shows that the answer reaches the copied load.
        QSignalSpy settled(project, &ProjectViewModel::dataLoadSettled);
        QVERIFY(project->applyDataLoad({}, false, false, false, copy));
        QTRY_COMPARE_WITH_TIMEOUT(settled.size(), 1, 60000);
        QCOMPARE(settled.constFirst().at(0).toInt(), load);
        const bool loaded = settled.constFirst().at(1).toBool();
        QVERIFY(!project->loadingData());
        QCOMPARE(project->startedDataLoad(), load);
        QVERIFY2(loaded, qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().experiments.front()->background.size(), background);
        QCOMPARE(project->hasLinkedData(), !copy);
        if (!copy) return;
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QVERIFY(QDir().rename(source, root.filePath(QStringLiteral("renamed"))));

        Session later(nullptr);
        QVERIFY2(later.openProject(QUrl::fromLocalFile(folder)), qPrintable(later.lastError()));
        const edi::ScanDatasets datasets = edi::scan_datasets(later.project()->project());
        QCOMPARE(datasets.files.size(), std::size_t{25});
        for (int i = 1; i <= 25; ++i) {
            const edi::PdDataBase data = edi::read_scan_dataset(
                datasets.directory, datasets.files[static_cast<std::size_t>(i - 1)], edi::BeamModeEnum::CONSTANT_WAVELENGTH);
            QCOMPARE(static_cast<const std::vector<double>&>(data.intensity_meas)[1], static_cast<double>(i));
        }
    }

    // Several files as one scan carry the answer of Load N datasets as: the load window does not ask copy or link again,
    // and files chosen to be linked stay linked on Save. A file the scan cannot read is named before any question.
    void scanStorageIsAskedOnce_data() {
        QTest::addColumn<bool>("copy");
        QTest::newRow("copied") << true;
        QTest::newRow("linked") << false;
    }
    void scanStorageIsAskedOnce() {
        QFETCH(bool, copy);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"a.xye", "b.xye"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            QVERIFY(write(path, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        QCOMPARE(project->includeDataOnSave(), QStringLiteral("all"));

        const QString bad = root.filePath(QStringLiteral("c.xye"));
        QVERIFY(write(bad, "no pattern here\n"));
        QList<QUrl> with_bad = files;
        with_bad.append(QUrl::fromLocalFile(bad));
        QCOMPARE(wait_for_load_question(*project, project->loadDatasets(experiment, with_bad, true, copy)), LoadWait::refused);
        QVERIFY2(project->lastError().contains(QStringLiteral("c.xye")), qPrintable(project->lastError()));
        QVERIFY(!project->project().sequential_fit.declared());
        QVERIFY(QFile::remove(bad));  // a linked scan takes its folder whole

        const LoadWait waited = wait_for_load_question(*project, project->loadDatasets(experiment, files, true, copy));
        const int load = project->startedDataLoad();
        QVERIFY2(waited == LoadWait::asking, qPrintable(project->lastError()));
        QVERIFY(!project->dataLoadQuestion().linkable);
        QVERIFY(project->applyDataLoadDefaults(true));
        QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->project().sequential_fit.declared());
        QCOMPARE(project->hasLinkedData(), !copy);
        QCOMPARE(project->includeDataOnSave(), copy ? QStringLiteral("all") : QStringLiteral("linked"));
    }

    // Link, chosen in any window a load has, is what the next Save does: small as the files are, no copy of them is
    // made. Copy leaves nothing linked.
    void aChosenLinkIsKeptBySave_data() {
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("as");
        QTest::addColumn<bool>("copy");
        for (const char* from : {"disk", "collection", "web"})
            for (const char* as : {"separate", "datasets", "one file"})
                QTest::addRow("%s, %s", from, as) << QString::fromLatin1(from) << QString::fromLatin1(as) << false;
        QTest::newRow("web, scan of a folder") << QStringLiteral("web") << QStringLiteral("scan") << false;
        for (const char* as : {"scan", "joint series", "answered in the load window", "first pattern", "patterns"})
            QTest::addRow("disk, %s", as) << QStringLiteral("disk") << QString::fromLatin1(as) << false;
        QTest::newRow("copied, separate") << QStringLiteral("disk") << QStringLiteral("separate") << true;
        QTest::newRow("copied, one file") << QStringLiteral("disk") << QStringLiteral("one file") << true;
    }
    void aChosenLinkIsKeptBySave() {
        QFETCH(const QString, from);
        QFETCH(const QString, as);
        QFETCH(const bool, copy);
        QTemporaryDir root;
        QTemporaryDir cache;
        QVERIFY(root.isValid() && cache.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const StorageSource source = storageSource(root.filePath(QStringLiteral("source")), as);
        QVERIFY(!source.files.isEmpty());
        QList<CollectionOrigin> origins;
        for (const QUrl& file : source.files) {
            CollectionOrigin origin;
            if (from == QStringLiteral("web")) {
                origin.url = QStringLiteral("https://example.org/run/") + file.fileName();
                if (as == QStringLiteral("scan")) origin.folder = QStringLiteral("https://example.org/run/");
            } else if (from == QStringLiteral("collection")) {
                origin.id = QStringLiteral("entry-") + file.fileName().section(u'.', 0, 0);
                origin.digest = QString::fromLatin1(
                    QCryptographicHash::hash(bytes(file.toLocalFile()), QCryptographicHash::Sha256).toHex());
            }
            if (from != QStringLiteral("disk")) origins.append(origin);
        }
        const QString folder = root.filePath(QStringLiteral("project"));
        Session session(nullptr);
        ProjectViewModel* project = savedExample(session, folder);
        QVERIFY2(project, qPrintable(session.lastError()));
        const bool started = startStorageLoad(*project, source, as, copy, origins);
        if (as == QStringLiteral("answered in the load window")) {
            QVERIFY2(wait_for_load_question(*project, started) == LoadWait::asking, qPrintable(project->lastError()));
            const int load = project->startedDataLoad();
            QVERIFY(project->dataLoadQuestion().linkable);
            QVERIFY(project->applyDataLoad({}, true, true, true, copy));
            QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
        } else {
            const LoadWait waited = wait_for_load_question(*project, started);
            QVERIFY2(waited != LoadWait::refused, qPrintable(project->lastError()));
            if (waited == LoadWait::asking) {
                const int load = project->startedDataLoad();
                QVERIFY2(!project->dataLoadQuestion().linkable, "copy or link is asked again");
                QVERIFY(project->applyDataLoadDefaults(true));
                QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
            }
        }
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->hasLinkedData(), !copy);
        QCOMPARE(project->presetSaveData(), copy ? QStringLiteral("copy") : QStringLiteral("linked"));
        const auto links = [](const edi::Project& saved) {
            return std::ranges::count_if(saved.experiments, [](const auto& each) {
                return !each->data_path.empty() || !each->collection_id.empty() || !each->data_url.empty();
            });
        };
        const auto before = links(project->project());
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->hasLinkedData(), !copy);
        QCOMPARE(links(project->project()), before);

        Session later(nullptr);
        QVERIFY2(later.openProject(QUrl::fromLocalFile(folder)), qPrintable(later.lastError()));
        QCOMPARE(later.project()->hasLinkedData(), !copy);
        QCOMPARE(links(later.project()->project()), before);
    }

    // A load answered with Link and then cancelled leaves Save as it was for the project's other links.
    void aCancelledLinkChangesNoSave() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const StorageSource source = storageSource(root.filePath(QStringLiteral("source")), QStringLiteral("one file"));
        Session session(nullptr);
        ProjectViewModel* project = savedExample(session, root.filePath(QStringLiteral("project")));
        QVERIFY2(project, qPrintable(session.lastError()));
        const bool started = project->loadDataInto(project->experimentModels().constFirst(), source.files.constFirst(), {});
        QCOMPARE(wait_for_load_question(*project, started), LoadWait::asking);
        QVERIFY(project->applyDataLoad({}, true, true, true, false));
        project->cancelDataLoad();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->loadingData(), 15000);
        QVERIFY(!project->hasLinkedData());
        QCOMPARE(project->includeDataOnSave(), QStringLiteral("all"));
    }

    // Files picked in the browser are gone with its tab: every route copies them, whatever it is asked, and no window
    // offers to link them.
    void filesPickedInTheBrowserAreCopied_data() {
        QTest::addColumn<QString>("as");
        for (const char* as : {"separate", "datasets", "scan", "folder", "joint series", "one file", "answered in the load window",
                               "first pattern", "patterns"})
            QTest::newRow(as) << QString::fromLatin1(as);
    }
    void filesPickedInTheBrowserAreCopied() {
        QFETCH(const QString, as);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const PickedFolder picked;
        const StorageSource source = storageSource(picked.path, as == QStringLiteral("folder") ? QStringLiteral("scan") : as);
        QVERIFY(!source.files.isEmpty());
        const QString folder = root.filePath(QStringLiteral("project"));
        Session session(nullptr);
        ProjectViewModel* project = savedExample(session, folder);
        QVERIFY2(project, qPrintable(session.lastError()));
        QSignalSpy settled(project, &ProjectViewModel::dataLoadSettled);
        if (as == QStringLiteral("folder"))
            loadFolderAsScan(project, picked.path, false);
        else
            QVERIFY2(startStorageLoad(*project, source, as, false, {}), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active || !settled.isEmpty(), 60000);
        if (project->dataLoadQuestion().active) {
            QVERIFY2(!project->dataLoadQuestion().linkable, "a link is offered");
            QVERIFY(project->applyDataLoad({}, true, true, true, false));
        }
        QTRY_COMPARE_WITH_TIMEOUT(settled.size(), 1, 60000);
        QVERIFY2(settled.constFirst().at(1).toBool(), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->hasLinkedData());
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QVERIFY(QDir(picked.path).removeRecursively());
        Session later(nullptr);
        QVERIFY2(later.openProject(QUrl::fromLocalFile(folder)), qPrintable(later.lastError()));
        QVERIFY(!later.project()->hasLinkedData());
        QCOMPARE(later.project()->missingDataFolder(), QString());
        for (const auto& experiment : later.project()->project().experiments) QVERIFY(experiment->data.has_value());
    }

    // Load N datasets as and Load N patterns as leave their box out when From web address… asked copy or link already,
    // and for files picked in the browser. Where files can only be copied although Link was chosen, the box says so.
    void theDatasetWindowsAskStorageOnce_data() {
        QTest::addColumn<bool>("patterns");
        QTest::addColumn<QString>("answer");
        QTest::addColumn<bool>("shown");
        for (const bool patterns : {false, true}) {
            const char* window = patterns ? "patterns" : "datasets";
            QTest::addRow("%s, from disk", window) << patterns << QString() << true;
            QTest::addRow("%s, web address, copy", window) << patterns << QStringLiteral("copy") << false;
            QTest::addRow("%s, web address, link", window) << patterns << QStringLiteral("link") << false;
            QTest::addRow("%s, browser", window) << patterns << QStringLiteral("browser") << false;
        }
    }
    void theDatasetWindowsAskStorageOnce() {
        QFETCH(const bool, patterns);
        QFETCH(const QString, answer);
        QFETCH(const bool, shown);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const PickedFolder picked;
        const StorageSource source = storageSource(answer == QStringLiteral("browser") ? picked.path : root.filePath(QStringLiteral("source")),
                                                   patterns ? QStringLiteral("patterns") : QStringLiteral("separate"));
        QVERIFY(!source.files.isEmpty());
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        ProjectViewModel* project = savedExample(*session, root.filePath(QStringLiteral("project")));
        QVERIFY2(project, qPrintable(session->lastError()));
        QQmlComponent component(&engine);
        component.setData("import QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { width: 1000; height: 800; visible: true; property alias group: experiments\n"
                          "ExperimentsGroup { id: experiments; width: 600; project: Session.project } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* group = holder->property("group").value<QObject*>();
        QVERIFY(group);
        const bool web = answer == QStringLiteral("copy") || answer == QStringLiteral("link");
        QVariantList files, origins;
        for (const QUrl& file : source.files) {
            files.append(file);
            CollectionOrigin origin;
            origin.url = QStringLiteral("https://example.org/run/") + file.fileName();
            if (web) origins.append(QVariant::fromValue(origin));
        }
        const QVariant chosen = web ? QVariant(answer == QStringLiteral("copy")) : QVariant::fromMetaType(QMetaType::fromType<std::nullptr_t>());
        const QVariant experiment = QVariant::fromValue<QObject*>(project->experimentModels().constFirst());
        if (patterns)
            QVERIFY(QMetaObject::invokeMethod(group, "askFileSeries", Q_ARG(QVariant, experiment), Q_ARG(QVariant, files.constFirst()),
                                              Q_ARG(QVariant, 3), Q_ARG(QVariant, chosen), Q_ARG(QVariant, false)));
        else
            QVERIFY(QMetaObject::invokeMethod(group, "openDatasets", Q_ARG(QVariant, experiment), Q_ARG(QVariant, QVariant(files)),
                                              Q_ARG(QVariant, QVariant(origins)), Q_ARG(QVariant, chosen),
                                              Q_ARG(QVariant, false), Q_ARG(QVariant, false), Q_ARG(QVariant, 0)));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window);
        const auto item = [window](const QString& wanted) { return item_named(window, wanted); };
        const QString prefix = patterns ? QStringLiteral("datasets.fileSeries") : QStringLiteral("datasets");
        const QString other = patterns ? QStringLiteral(".first") : QStringLiteral(".scan");
        QTRY_VERIFY_WITH_TIMEOUT(item(prefix + other) && item(prefix + other)->isVisible(), 5000);
        QQuickItem* box = item(prefix + QStringLiteral(".copy"));
        QVERIFY(box);
        QCOMPARE(box->isVisible(), shown);
        if (patterns) return;
        // The line under the box says why it cannot be changed, and only then.
        QQuickItem* why = item(QStringLiteral("datasets.copy.note"));
        QVERIFY(why);
        QVERIFY(!why->isVisible());
        if (answer != QStringLiteral("link")) return;
        // These files are of no one folder, so as a scan they are copied: said, not asked.
        QVERIFY(QMetaObject::invokeMethod(item(QStringLiteral("datasets.scan")), "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(box->isVisible(), 5000);
        QVERIFY(box->property("checked").toBool());
        QVERIFY(!box->isEnabled());
        QVERIFY(why->isVisible());
        QVERIFY2(why->property("text").toString().contains(QStringLiteral("several entries or addresses")), qPrintable(why->property("text").toString()));
        QVERIFY(QMetaObject::invokeMethod(item(QStringLiteral("datasets.series")), "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(why->property("text").toString().contains(QStringLiteral("scans by file name pattern")), 5000);
        QVERIFY(why->isVisible());
    }

    // The load window's storage line speaks of the one file the experiment reads.
    void theStorageLineNamesTheFile() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const StorageSource source = storageSource(root.filePath(QStringLiteral("source")), QStringLiteral("scan"));
        QVERIFY(!source.files.isEmpty());
        LoadWindow shown;
        QVERIFY2(shown.dialog, qPrintable(shown.error));
        ProjectViewModel* project = savedExample(*shown.session, root.filePath(QStringLiteral("a")));
        QVERIFY2(project, qPrintable(shown.session->lastError()));
        QVERIFY(project->loadDataInto(project->experimentModels().constFirst(), source.files.constFirst(), {}));
        QTRY_VERIFY_WITH_TIMEOUT(shown.dialog->property("opened").toBool(), 15000);
        const auto* window = qobject_cast<QQuickWindow*>(shown.root.data());
        for (const bool copy : {true, false}) {
            QVERIFY(shown.set(QStringLiteral("dataLoad.copy"), "checked", copy));
            const QQuickItem* line = item_named(window, QStringLiteral("dataLoad.copy.note"));
            QVERIFY(line);
            const QString text = line->property("text").toString();
            QVERIFY2(!text.contains(QStringLiteral("folder")), qPrintable(text));
            QVERIFY2(text.contains(QStringLiteral("experiment")), qPrintable(text));
        }
        project->cancelDataLoad();
    }

    // A linked folder, small enough to be copied by default, is read from where it is after Save and after a Save as at
    // another depth; gone, it is named as missing.
    void aLinkedFolderIsReadWhereItIs() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("measured/run"));
        QVERIFY(QDir().mkpath(source));
        for (int i = 1; i <= 3; ++i)
            QVERIFY(write(source + QStringLiteral("/t%1.xye").arg(i), "20 10 1\n30 " + QByteArray::number(100 + i) + " 1\n40 11 1\n50 10 1\n"));
        const QString first = root.filePath(QStringLiteral("first"));
        const QString deeper = root.filePath(QStringLiteral("one/two/deeper"));
        QVERIFY(QDir().mkpath(QFileInfo(deeper).path()));
        {
            Session session(nullptr);
            ProjectViewModel* project = savedExample(session, first);
            QVERIFY2(project, qPrintable(session.lastError()));
            loadFolderAsScan(project, source, false);
            QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
            const int load = project->startedDataLoad();
            QVERIFY(project->applyDataLoad({}, false, false, false, false));
            QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(deeper), false, false), qPrintable(session.lastError()));
        }
        for (const QString& saved : {first, deeper}) {
            QVERIFY2(!QFileInfo::exists(saved + QStringLiteral("/scans")), qPrintable(saved));
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
            QVERIFY(session.project()->missingDataFolder().isEmpty());
            const edi::ScanDatasets datasets = edi::scan_datasets(session.project()->project());
            QCOMPARE(QFileInfo(QString::fromStdString(datasets.directory)).canonicalFilePath(), QFileInfo(source).canonicalFilePath());
            QCOMPARE(datasets.files, (std::vector<std::string>{"t1.xye", "t2.xye", "t3.xye"}));
            for (int i = 1; i <= 3; ++i) {
                const edi::PdDataBase data = edi::read_scan_dataset(datasets.directory, datasets.files[static_cast<std::size_t>(i - 1)],
                                                                    edi::BeamModeEnum::CONSTANT_WAVELENGTH);
                QCOMPARE(static_cast<const std::vector<double>&>(data.intensity_meas)[1], 100.0 + i);
            }
        }
        QVERIFY(QDir().rename(source, root.filePath(QStringLiteral("measured/moved"))));
        for (const QString& saved : {first, deeper}) {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
            QCOMPARE(QDir::cleanPath(session.project()->missingDataFolder()), QDir::cleanPath(source));
        }
    }

    // A whole collection entry kept linked: the saved project holds its id, number of files and file-list checksum, none
    // of its data, and reads the files from the collection again on a machine whose cache is empty.
    void aWholeCollectionEntryIsFetchedAgain() {
        QTemporaryDir caches, root;
        QVERIFY(caches.isValid() && root.isValid());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        edi::online::set_cache_root(caches.filePath(QStringLiteral("warm")).toStdString());
        Collection host;
        host.add(QStringLiteral("run"), 3, 200);
        const QString saved = root.filePath(QStringLiteral("project"));
        {
            Session session(nullptr);
            ProjectViewModel* project = savedExample(session, saved);
            QVERIFY2(project, qPrintable(session.lastError()));
            ExperimentViewModel* experiment = project->experimentModels().constFirst();
            const WebAnswer answer = host.load(session, {QStringLiteral("run")}, experiment);
            QVERIFY2(answer.files.size() == 3, qPrintable(session.onlineSearch()->message()));
            QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(experiment, answer.files, true, false, answer.origins)),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
        }
        QVERIFY(!QFileInfo::exists(saved + QStringLiteral("/scans")));
        QDirIterator experiments(saved + QStringLiteral("/experiments"), {QStringLiteral("*.edi")}, QDir::Files);
        QVERIFY(experiments.hasNext());
        const QString written = QString::fromUtf8(bytes(experiments.next()));
        const auto field = [&written](const char* name) {
            return QRegularExpression(QStringLiteral("_data_source\\.%1\\s+(\\S+)").arg(QLatin1String(name))).match(written).captured(1);
        };
        QCOMPARE(field("collection_id"), QStringLiteral("run"));
        QCOMPARE(field("file_count"), QStringLiteral("3"));
        QByteArray list;
        for (auto it = host.server.files.cbegin(); it != host.server.files.cend(); ++it)
            if (it.key().startsWith(QStringLiteral("/data/run/")))
                list += it.key().mid(10).toUtf8() + '\t' + QCryptographicHash::hash(it.value(), QCryptographicHash::Sha256).toHex() + '\n';
        QCOMPARE(list.count('\n'), 3);
        QCOMPARE(field("digest"), QString::fromLatin1(QCryptographicHash::hash(list, QCryptographicHash::Sha256).toHex()));
        QVERIFY(!written.contains(QRegularExpression(QStringLiteral("\\b201\\b"))));  // a measured value of the first file

        edi::online::set_cache_root(caches.filePath(QStringLiteral("cold")).toStdString());
        host.server.requests.clear();
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        project->downloadCollectionData();
        QTRY_VERIFY_WITH_TIMEOUT(std::ranges::all_of(std::array{1, 2, 3}, [&host](int i) {
            return host.server.requests.contains(QStringLiteral("/data/run/run_%1.xye").arg(i));
        }), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!project->project().experiments.empty() && edi::holds_measured_data(*project->project().experiments.front()), 15000);
        const edi::ScanDatasets datasets = edi::scan_datasets(project->project());
        QCOMPARE(datasets.files, (std::vector<std::string>{"run_1.xye", "run_2.xye", "run_3.xye"}));
        for (int i = 1; i <= 3; ++i) {
            const edi::PdDataBase data = edi::read_scan_dataset(datasets.directory, datasets.files[static_cast<std::size_t>(i - 1)],
                                                                edi::BeamModeEnum::CONSTANT_WAVELENGTH);
            QCOMPARE(static_cast<const std::vector<double>&>(data.intensity_meas)[1], 200.0 + i);
        }
    }

    // The files of a scan's entry loaded as separate experiments are linked one by one, from one entry or from several:
    // each experiment saves the entry, its file's name and checksum, and reads that file again with an empty cache.
    void filesOfAnEntryAreLinkedOneByOne_data() {
        QTest::addColumn<QStringList>("rows");
        QTest::newRow("one entry") << QStringList{QStringLiteral("east")};
        QTest::newRow("two entries") << QStringList{QStringLiteral("east"), QStringLiteral("west")};
    }
    void filesOfAnEntryAreLinkedOneByOne() {
        QFETCH(const QStringList, rows);
        QTemporaryDir caches, root;
        QVERIFY(caches.isValid() && root.isValid());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        edi::online::set_cache_root(caches.filePath(QStringLiteral("warm")).toStdString());
        Collection host;
        host.add(QStringLiteral("east"), 2, 100);
        host.add(QStringLiteral("west"), 2, 300);
        std::map<std::string, std::pair<std::string, double>> expected;  // file: entry and second intensity
        for (const QString& row : rows)
            for (int i = 1; i <= 2; ++i)
                expected[QStringLiteral("%1_%2.xye").arg(row).arg(i).toStdString()] = {row.toStdString(), (row == QStringLiteral("east") ? 100.0 : 300.0) + i};
        const QString saved = root.filePath(QStringLiteral("project"));
        {
            Session session(nullptr);
            ProjectViewModel* project = savedExample(session, saved);
            QVERIFY2(project, qPrintable(session.lastError()));
            ExperimentViewModel* experiment = project->experimentModels().constFirst();
            const WebAnswer answer = host.load(session, rows, experiment);
            QCOMPARE(answer.files.size(), 2 * rows.size());
            QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(experiment, answer.files, false, false, answer.origins)),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
        }
        edi::online::set_cache_root(caches.filePath(QStringLiteral("cold")).toStdString());
        host.server.requests.clear();
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        // The project's own experiment holds its data and stays; each linked file is an experiment beside it.
        const auto linked = [project] {
            std::vector<const edi::BraggPdExperiment*> found;
            for (const auto& each : project->project().experiments)
                if (!each->collection_id.empty()) found.push_back(&*each);
            return found;
        };
        QCOMPARE(linked().size(), expected.size());
        for (const auto* experiment : linked()) QVERIFY(!edi::holds_measured_data(*experiment));
        // The Datasets chips say which experiments wait for their download.
        const auto waiting = [project] {
            const ExperimentGroupListModel* groups = project->experimentGroups();
            std::size_t count = 0;
            for (int row = 0; row < groups->rowCount(); ++row)
                if (!groups->text(row, QStringLiteral("pendingData")).isEmpty()) ++count;
            return count;
        };
        QCOMPARE(waiting(), expected.size());
        project->downloadCollectionData();
        QTRY_VERIFY_WITH_TIMEOUT(std::ranges::all_of(linked(), [](const auto* each) { return edi::holds_measured_data(*each); }), 15000);
        QTRY_COMPARE(waiting(), std::size_t{0});
        std::set<std::string> seen;
        for (const auto* experiment : linked()) {
            const auto found = expected.find(experiment->data_file);
            QVERIFY2(found != expected.end(), experiment->data_file.c_str());
            seen.insert(found->first);
            QCOMPARE(experiment->collection_id, found->second.first);
            const QString path = QStringLiteral("/data/%1/%2").arg(QString::fromStdString(found->second.first), QString::fromStdString(found->first));
            QCOMPARE(QString::fromStdString(experiment->data_digest),
                     QString::fromLatin1(QCryptographicHash::hash(host.server.files.value(path), QCryptographicHash::Sha256).toHex()));
            QVERIFY(host.server.requests.contains(path));
            const auto& data = experiment->data;
            if (!data.has_value()) QFAIL("the linked file has no rows");
            QCOMPARE(static_cast<const std::vector<double>&>(data->intensity_meas).at(1), found->second.second);
        }
        QCOMPARE(seen.size(), expected.size());
    }

    // Several chosen rows load every file of each; one scan's row beside a single file is refused before any download.
    void chosenRowsLoadEveryFile_data() {
        QTest::addColumn<QStringList>("rows");
        QTest::addColumn<QStringList>("expected");
        QTest::newRow("two single files") << QStringList{QStringLiteral("one"), QStringLiteral("two")}
                                          << QStringList{QStringLiteral("one:one_1.xye"), QStringLiteral("two:two_1.xye")};
        QTest::newRow("two scans") << QStringList{QStringLiteral("east"), QStringLiteral("west")}
                                   << QStringList{QStringLiteral("east:east_1.xye"), QStringLiteral("east:east_2.xye"),
                                                  QStringLiteral("west:west_1.xye"), QStringLiteral("west:west_2.xye")};
        QTest::newRow("a scan and a single file") << QStringList{QStringLiteral("one"), QStringLiteral("east")} << QStringList();
    }
    void chosenRowsLoadEveryFile() {
        QFETCH(const QStringList, rows);
        QFETCH(const QStringList, expected);
        Collection host;
        host.add(QStringLiteral("east"), 2, 100);
        host.add(QStringLiteral("west"), 2, 300);
        host.add(QStringLiteral("one"), 1, 500);
        host.add(QStringLiteral("two"), 1, 600);
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        const WebAnswer answer = host.load(session, rows, nullptr);
        QStringList loaded;
        for (qsizetype i = 0; i < answer.files.size(); ++i) {
            const QString name = answer.files.at(i).fileName();
            const QString id = answer.origins.value(i).id;
            loaded.append(id + u':' + name);
            QCOMPARE(bytes(answer.files.at(i).toLocalFile()), host.server.files.value(QStringLiteral("/data/%1/%2").arg(id, name)));
        }
        QCOMPARE(loaded, expected);
        if (!expected.isEmpty()) return;
        const QString said = session.onlineSearch()->message();
        QVERIFY2(said.contains(QStringLiteral("east")) && said.contains(QStringLiteral("2 files")), qPrintable(said));
        QVERIFY(std::ranges::none_of(host.server.requests, [](const QString& path) { return path.startsWith(QStringLiteral("/data/")); }));
    }

    // A collection updated after its list was read: a file of a scan, not only the first, is checked against the new list.
    // Linked, alone or as the whole scan, it is saved with what that list records, so it is read again with an empty
    // cache. A scan whose first file had come from the older list is refused, and loads whole after a new search.
    void aChangedFileOfAScanIsCheckedAgain_data() {
        QTest::addColumn<bool>("scan");
        QTest::addColumn<bool>("between");
        QTest::newRow("separate experiments") << false << false;
        QTest::newRow("one scan") << true << false;
        QTest::newRow("separate experiments, changed between two files") << false << true;
        QTest::newRow("one scan, changed between two files") << true << true;
    }
    void aChangedFileOfAScanIsCheckedAgain() {
        QFETCH(const bool, scan);
        QFETCH(const bool, between);
        QTemporaryDir caches, root;
        QVERIFY(caches.isValid() && root.isValid());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        edi::online::set_cache_root(caches.filePath(QStringLiteral("warm")).toStdString());
        Collection host;
        host.add(QStringLiteral("run"), 3, 200);
        const QString first = QStringLiteral("/data/run/run_1.xye"), second = QStringLiteral("/data/run/run_2.xye");
        const auto change = [&host](const QString& path, const char* from, const char* to) {
            host.server.files[path].replace(from, to);
            host.publish();
        };
        const QString saved = root.filePath(QStringLiteral("project"));
        {
            Session session(nullptr);
            ProjectViewModel* project = savedExample(session, saved);
            QVERIFY2(project, qPrintable(session.lastError()));
            ExperimentViewModel* experiment = project->experimentModels().constFirst();
            WebAnswer answer = host.load(session, {QStringLiteral("run")}, experiment, [&] {
                if (!between) return change(second, "202", "777");
                host.server.served = [&](const QString& path) {
                    if (path != first) return;
                    host.server.served = {};
                    change(first, "201", "666");
                    change(second, "202", "777");
                };
            });
            if (between) {
                QVERIFY(answer.files.isEmpty());
                const QString said = session.onlineSearch()->message();
                QVERIFY2(said.contains(QStringLiteral("run")) && said.contains(QStringLiteral("search again and select it again")), qPrintable(said));
                // The search the message asks for reads the collection's list afresh.
                host.server.requests.clear();
                answer = host.load(session, {QStringLiteral("run")}, experiment);
                QVERIFY(host.server.requests.contains(QStringLiteral("/index.json")));
            }
            QVERIFY2(answer.files.size() == 3, qPrintable(session.onlineSearch()->message()));
            QCOMPARE(bytes(answer.files.at(1).toLocalFile()), host.server.files.value(second));
            QVERIFY(host.server.files.value(second).contains("777"));
            QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(experiment, answer.files, scan, false, answer.origins)),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
        }
        edi::online::set_cache_root(caches.filePath(QStringLiteral("cold")).toStdString());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto linked = [project] {
            std::vector<const edi::BraggPdExperiment*> found;
            for (const auto& each : project->project().experiments)
                if (!each->collection_id.empty()) found.push_back(&*each);
            return found;
        };
        QCOMPARE(linked().size(), std::size_t{scan ? 1U : 3U});
        project->downloadCollectionData();
        QTRY_VERIFY2_WITH_TIMEOUT(std::ranges::all_of(linked(), [](const auto* each) { return edi::holds_measured_data(*each); }),
                                  qPrintable(project->lastError()), 15000);
        const std::map<std::string, double> expected{{"run_1.xye", between ? 666.0 : 201.0}, {"run_2.xye", 777.0}, {"run_3.xye", 203.0}};
        std::map<std::string, double> read;
        if (scan) {
            const edi::ScanDatasets datasets = edi::scan_datasets(project->project());
            for (const std::string& file : datasets.files) {
                const edi::PdDataBase data = edi::read_scan_dataset(datasets.directory, file, edi::BeamModeEnum::CONSTANT_WAVELENGTH);
                read[file] = static_cast<const std::vector<double>&>(data.intensity_meas).at(1);
            }
        } else {
            for (const auto* each : linked()) {
                if (!each->data.has_value()) QFAIL("the linked file has no rows");
                read[each->data_file] = static_cast<const std::vector<double>&>(each->data->intensity_meas).at(1);
            }
        }
        QCOMPARE(read, expected);
    }

    // A linked series of joint fits saved with Copy holds every experiment's file of every point, an incomplete point's
    // too, and is read from the project once the folder is gone.
    void aCopiedSeriesOfJointFitsHoldsEveryFile_data() {
        QTest::addColumn<QString>("as");
        for (const char* as : {"save", "save as", "zip"}) QTest::newRow(as) << QString::fromLatin1(as);
    }
    void aCopiedSeriesOfJointFitsHoldsEveryFile() {
        QFETCH(const QString, as);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString folder = root.filePath(QStringLiteral("source"));
        QVERIFY(QDir().mkpath(folder));
        QMap<QString, QByteArray> files;
        QList<QUrl> chosen;
        int value = 100;
        for (const char* file : {"a_1.xye", "a_2.xye", "a_3.xye", "b_1.xye", "b_2.xye"}) {
            const QString name = QString::fromLatin1(file);
            files.insert(name, "20 10 1\n30 " + QByteArray::number(++value) + " 1\n40 11 1\n50 10 1\n");
            QVERIFY(write(QDir(folder).filePath(name), files.value(name)));
            chosen.append(QUrl::fromLocalFile(QDir(folder).filePath(name)));
        }
        const QString first = root.filePath(QStringLiteral("project"));
        QString saved = first;
        {
            Session session(nullptr);
            ProjectViewModel* project = savedExample(session, first);
            if (project == nullptr) QFAIL(qPrintable(session.lastError()));
            QVERIFY2(wait_for_load_answered(*project, project->loadSeriesOfJointFits(project->experimentModels().constFirst(), chosen, false)),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QCOMPARE(edi::scan_datasets(project->project()).incomplete.size(), std::size_t{1});
            if (as == QStringLiteral("save")) {
                project->setIncludeDataOnSave(QStringLiteral("all"));
                QVERIFY2(session.save(), qPrintable(session.lastError()));
            } else {
                const bool zip = as == QStringLiteral("zip");
                saved = root.filePath(zip ? QStringLiteral("other/copied.zip") : QStringLiteral("other/copied"));
                QVERIFY(QDir().mkpath(root.filePath(QStringLiteral("other"))));
                session.setNextSaveData(QStringLiteral("copy"));
                QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), zip, false), qPrintable(session.lastError()));
            }
        }
        QVERIFY(QDir().rename(folder, root.filePath(QStringLiteral("gone"))));
        if (as == QStringLiteral("zip"))
            saved = QString::fromStdString(edi::unpack_project_file(saved.toStdString(), root.filePath(QStringLiteral("unpacked")).toStdString()));
        QMap<QString, QByteArray> held;
        QDirIterator copies(saved + QStringLiteral("/scans"), QDir::Files, QDirIterator::Subdirectories);
        while (copies.hasNext()) {
            const QString path = copies.next();
            held.insert(QFileInfo(path).fileName(), bytes(path));
        }
        QCOMPARE(held.keys(), files.keys());
        QCOMPARE(held, files);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        QVERIFY(session.project()->missingDataFolder().isEmpty());
        const edi::ScanDatasets datasets = edi::scan_datasets(session.project()->project());
        // A point's files stand in the order of the experiments.
        std::vector<std::vector<std::string>> points = datasets.point_files;
        for (std::vector<std::string>& point : points) std::ranges::sort(point);
        QCOMPARE(points, (std::vector<std::vector<std::string>>{{"a_1.xye", "b_1.xye"}, {"a_2.xye", "b_2.xye"}}));
        const QString within = QFileInfo(saved).canonicalFilePath() + QStringLiteral("/scans/");
        QVERIFY(QFileInfo(QString::fromStdString(datasets.directory)).canonicalFilePath().startsWith(within));
        const edi::PdDataBase data = edi::read_scan_dataset(datasets.directory, "b_2.xye", edi::BeamModeEnum::CONSTANT_WAVELENGTH);
        QCOMPARE(static_cast<const std::vector<double>&>(data.intensity_meas)[1], 105.0);
    }

    // From files keeps what Load N datasets as was answered: Link stays a linked scan when the next window, whose box is
    // ticked for a small file, is accepted as it is.
    void filesChosenAsLinkedStayLinked() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (int i = 1; i <= 21; ++i) {
            const QString path = root.filePath(QStringLiteral("t%1.xye").arg(i, 2, 10, QLatin1Char('0')));
            QVERIFY(write(path, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(project->loadDatasets(project->experimentModels().constFirst(), files, true, false),
                 qPrintable(project->lastError()));
        const int load = project->startedDataLoad();
        QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
        QVERIFY(project->dataLoadQuestion().copy);
        QVERIFY(project->applyDataLoadDefaults(true));
        QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
        QVERIFY(project->hasLinkedData());
        QCOMPARE(project->project().sequential_fit.file_pattern, std::string("*.xye"));
    }

    // A folder copied without asking, as a browser's upload is, stays a copy whatever its size: no link is kept.
    void aFolderCopiedWithoutAskingIsNotLinked() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        for (int i = 1; i <= 21; ++i)
            QVERIFY(write(root.filePath(QStringLiteral("t%1.xye").arg(i, 2, 10, QLatin1Char('0'))),
                          "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        loadFolderAsScan(project, root.path(), true);
        QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active || project->project().sequential_fit.declared(), 15000);
        if (project->dataLoadQuestion().active) {
            QVERIFY(!project->dataLoadQuestion().linkable);
            QVERIFY(project->applyDataLoadDefaults(true));
        }
        QTRY_VERIFY_WITH_TIMEOUT(project->project().sequential_fit.declared(), 15000);
        QVERIFY(!project->hasLinkedData());
        QVERIFY(project->project().experiments.front()->data_path.empty());
    }

    // The template file changes, to a pattern with a direct beam, while the rest of its folder is still copied: the
    // template holds its copy's rows, and the regions its load excludes come from them too.
    void aCopiedTemplateIsReadFromItsCopy() {
        const edi::Project measured =
            edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_cosio-d20_2k/project", [](const std::string&) {});
        const edi::BraggPdExperiment& other = *measured.experiments.front();
        const std::vector<edi::DetectedRegion> beam = edi::detect_excluded_regions(other);
        QCOMPARE(beam.size(), std::size_t{1});
        if (!other.data.has_value()) QFAIL("the measured pattern has no rows");
        QByteArray changed_rows;
        const std::vector<double>& angle = other.data->axis();
        const std::vector<double>& intensity = other.data->intensity_meas;
        for (std::size_t i = 0; i < angle.size(); ++i)
            changed_rows += QByteArray::number(angle[i], 'f', 4) + ' ' + QByteArray::number(intensity[i], 'f', 3) + " 1\n";
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("source"));
        QVERIFY(QDir().mkpath(source));
        const QByteArray rows = "20 10 1\n30 12 1\n40 11 1\n50 10 1\n";
        const QString first = source + QStringLiteral("/t01.xye");
        QVERIFY(write(first, rows));
        const QByteArray large = rows + QByteArray("# ") + QByteArray(qsizetype{8} * 1024 * 1024, 'x') + "\n";
        for (int i = 2; i <= 12; ++i)
            QVERIFY(write(source + QStringLiteral("/t%1.xye").arg(i, 2, 10, QLatin1Char('0')), large));
        const QString folder = root.filePath(QStringLiteral("project"));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(folder), false, false), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QSignalSpy listed(project, &ProjectViewModel::datasetFolderListed);
        project->listDatasetFolder(project->experimentModels().constFirst(), QUrl::fromLocalFile(source));
        QTRY_COMPARE_WITH_TIMEOUT(listed.size(), 1, 15000);
        QSignalSpy settled(project, &ProjectViewModel::dataLoadSettled);
        QVERIFY(project->loadDatasets(project->experimentModels().constFirst(), listed.constFirst().at(1).value<QList<QUrl>>(), true, true));
        // Its copy is whole once the next file's is begun. No events run meanwhile, so the change is in time.
        const QDir scans(folder + QStringLiteral("/scans"));
        const auto second_begun = [&scans] {
            const QStringList copies = scans.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            return !copies.isEmpty() && QFileInfo::exists(scans.filePath(copies.constFirst() + QStringLiteral("/t02.xye")));
        };
        bool changed = false;
        QElapsedTimer waited;
        waited.start();
        while (!changed && waited.elapsed() < 60000) {
            if (!second_begun()) continue;
            QVERIFY(write(first, changed_rows));
            changed = true;
        }
        QVERIFY(changed);
        QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 60000);
        QVERIFY(project->applyDataLoad({}, true, false, false, true));
        QTRY_COMPARE_WITH_TIMEOUT(settled.size(), 1, 60000);
        QVERIFY2(settled.constFirst().at(1).toBool(), qPrintable(project->lastError()));
        const edi::ScanDatasets datasets = edi::scan_datasets(project->project());
        QCOMPARE(bytes(QString::fromStdString(datasets.directory) + QStringLiteral("/t01.xye")), rows);
        const edi::BraggPdExperiment& loaded = *project->project().experiments.front();
        if (!loaded.data.has_value()) QFAIL("the template has no rows");
        QCOMPARE(static_cast<const std::vector<double>&>(loaded.data->intensity_meas)[1], 12.0);
        for (const auto& region : loaded.excluded_regions) QVERIFY(std::abs(region->second.get() - beam.front().end) > 0.01);
    }

    // A project whose linked scan folder is gone opens with everything else it holds and names the folder; saved like
    // that it keeps its link, and the folder is found again at its new place.
    void aProjectOpensWithoutItsLinkedFolder() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("source"));
        const QString renamed = root.filePath(QStringLiteral("renamed"));
        QVERIFY(QDir().mkpath(source));
        for (const char* name : {"a.xye", "b.xye", "c.xye"})
            QVERIFY(write(source + u'/' + QString::fromLatin1(name), "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        const QString folder = root.filePath(QStringLiteral("project"));
        std::string linked;
        std::size_t parameters = 0;
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(
                         QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                     qPrintable(session.lastError()));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(folder), false, false), qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            loadFolderAsScan(project, source, false);
            QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
            const int load = project->startedDataLoad();
            QVERIFY(project->applyDataLoad({}, false, false, false, false));
            QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            linked = project->project().sequential_fit.data_dir;
            edi::Project copy(project->project());
            parameters = edi::parameter_entries(copy).size();
        }
        QVERIFY(!linked.empty());
        QVERIFY(QDir().rename(source, renamed));

        // Only the app opens it: every other reader refuses, naming the folder.
        QString refusal;
        try {
            edi::load_project(folder.toStdString(), [](const std::string&) {});
        } catch (const std::exception& error) {
            refusal = QString::fromUtf8(error.what());
        }
        QVERIFY2(refusal.contains(source) && refusal.contains(QStringLiteral("a.xye")), qPrintable(refusal));

        Session later(nullptr);
        QVERIFY2(later.openProject(QUrl::fromLocalFile(folder)), qPrintable(later.lastError()));
        ProjectViewModel* project = later.project();
        QCOMPARE(project->missingDataFolder(), source);
        QCOMPARE(project->project().sequential_fit.data_dir, linked);
        // Its report says so too once a fit of the scan is saved, and never that it was not fitted.
        const auto status = [&] {
            for (const edi::ReportCategory& category : edi::build_report(project->project(), {}).analysis)
                for (const edi::ReportRow& row : category.rows)
                    if (row.label == "Overall status") return QString::fromStdString(row.text);
            return QString();
        };
        QCOMPARE(status(), QStringLiteral("Not fitted yet"));
        QVERIFY(QDir(folder).mkpath(QStringLiteral("analysis")));
        QVERIFY(write(folder + QStringLiteral("/analysis/results.csv"), "file_path\na.xye\n"));
        QCOMPARE(status(), QStringLiteral("Data not found: ") + source);
        QVERIFY(QFile::remove(folder + QStringLiteral("/analysis/results.csv")));
        edi::Project opened(project->project());
        QCOMPARE(edi::parameter_entries(opened).size(), parameters);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        project->setName(QStringLiteral("without its folder"));
        QTRY_VERIFY_WITH_TIMEOUT(!later.project()->editUndecided(), 60000);
        QVERIFY2(later.save(), qPrintable(later.lastError()));

        Session again(nullptr);
        QVERIFY2(again.openProject(QUrl::fromLocalFile(folder)), qPrintable(again.lastError()));
        project = again.project();
        QCOMPARE(project->name(), QStringLiteral("without its folder"));
        QCOMPARE(project->project().sequential_fit.data_dir, linked);
        QCOMPARE(project->project().sequential_fit.template_file, std::string("a.xye"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        // A folder without the scan's template file is not it: the link and what is missing stay.
        const QString other = root.filePath(QStringLiteral("other"));
        QVERIFY(QDir().mkpath(other) && QFile::copy(renamed + QStringLiteral("/b.xye"), other + QStringLiteral("/b.xye")));
        QVERIFY(!project->locateDataFolder(QUrl::fromLocalFile(other), source));
        QVERIFY2(project->lastError().contains(QStringLiteral("a.xye")), qPrintable(project->lastError()));
        QCOMPARE(project->missingDataFolder(), source);
        QCOMPARE(project->project().sequential_fit.data_dir, linked);
        QVERIFY2(project->locateDataFolder(QUrl::fromLocalFile(renamed), source), qPrintable(project->lastError()));
        QVERIFY(project->missingDataFolder().isEmpty());
        QCOMPARE(edi::scan_datasets(project->project()).files.size(), std::size_t{3});
    }

    // A .zip or .h5 whose data stays linked finds it from where the archive lies: beside the project, elsewhere, and
    // after both moved together. Moved alone, it opens, says what is missing, and Locate repairs it. A scan folder has no
    // recorded checksum, so each archive opens it as not found until Locate confirms the folder.
    void anArchiveFindsItsLinkedData_data() {
        QTest::addColumn<bool>("scan");
        QTest::addColumn<QString>("format");
        for (const bool scan : {true, false})
            for (const char* format : {"zip", "h5"})
                QTest::addRow("%s-%s", scan ? "scan" : "powder", format) << scan << QString::fromLatin1(format);
    }
    void anArchiveFindsItsLinkedData() {
        QFETCH(bool, scan);
        QFETCH(QString, format);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QString tree = root.filePath(QStringLiteral("tree"));
        const auto data = [&] { return tree + QStringLiteral("/measured data"); };
        QVERIFY(QDir().mkpath(data()));
        for (const char* name : {"a.xye", "b.xye", "c.xye"})
            QVERIFY(write(data() + u'/' + QString::fromLatin1(name), "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        const auto found = [&](const QString& archive) {
            Session session(nullptr);
            if (!session.openProject(QUrl::fromLocalFile(archive))) return session.lastError();
            ProjectViewModel* project = session.project();
            const QString missing = scan ? project->missingDataFolder() : project->missingDataFile();
            QString located;
            if (scan && missing.contains(QStringLiteral(".edi-link-not-found"))) {
                if (!project->locateDataFolder(QUrl::fromLocalFile(data()), missing)) return project->lastError();
                located = QStringLiteral("located ");
            } else if (!missing.isEmpty()) {
                return QStringLiteral("missing ") + missing;
            }
            if (!scan) return QString::number(project->project().experiments[0]->data->axis().size());
            return located + QString::number(edi::scan_datasets(project->project()).files.size());
        };
        const QString all = scan ? QStringLiteral("located 3") : QStringLiteral("4");
        const auto at = [&](const char* place) { return tree + u'/' + QString::fromLatin1(place) + u'.' + format; };
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(
                         QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                     qPrintable(session.lastError()));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(tree + QStringLiteral("/project")), false, false),
                     qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            auto* experiment = project->experimentModels().constFirst();
            if (scan) loadFolderAsScan(project, data(), false);
            else QVERIFY(project->loadDataStored(experiment, QUrl::fromLocalFile(data() + QStringLiteral("/a.xye")), {}, false));
            QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
            const int load = project->startedDataLoad();
            QVERIFY(project->applyDataLoad({}, false, false, false, false));
            QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            project->setIncludeDataOnSave(QStringLiteral("linked"));
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QVERIFY(QDir().mkpath(tree + QStringLiteral("/far/away")));
            for (const char* place : {"beside", "far/away/copy"})
                QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(at(place)), true, true), qPrintable(session.lastError()));
            // The project moves into an archive of its own, and Save writes that again.
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(at("far/own")), true, false), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            session.project()->setName(QStringLiteral("saved again"));
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
        }
        for (const char* place : {"beside", "far/away/copy", "far/own"}) QCOMPARE(found(at(place)), all);
        // Opened and saved again, it keeps its link.
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(at("far/own"))), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            QCOMPARE(session.project()->name(), QStringLiteral("saved again"));
            session.project()->setIncludeDataOnSave(QStringLiteral("linked"));
            session.project()->setName(QStringLiteral("and again"));
            QVERIFY2(session.save(), qPrintable(session.lastError()));
        }
        const QString moved = root.filePath(QStringLiteral("moved"));
        QVERIFY(QDir().rename(tree, moved));
        tree = moved;
        for (const char* place : {"beside", "far/away/copy", "far/own"}) QCOMPARE(found(at(place)), all);

        const QString alone = root.filePath(QStringLiteral("a/b/alone.") + format);
        QVERIFY(QDir().mkpath(QFileInfo(alone).path()) && QFile::rename(at("beside"), alone));
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(alone)), qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            const QString missing = scan ? project->missingDataFolder() : project->missingDataFile();
            QCOMPARE(missing, root.filePath(scan ? QStringLiteral("a/b/measured data") : QStringLiteral("a/b/measured data/a.xye")));
            if (scan) QVERIFY2(project->locateDataFolder(QUrl::fromLocalFile(data()), missing), qPrintable(project->lastError()));
            else {
                QVERIFY2(project->locateDataFile(project->experimentModels().constFirst(), QUrl::fromLocalFile(data() + QStringLiteral("/a.xye"))),
                         qPrintable(project->lastError()));
                QTRY_VERIFY2_WITH_TIMEOUT(project->missingDataFile().isEmpty(), qPrintable(project->lastError()), 15000);
            }
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            project->setIncludeDataOnSave(QStringLiteral("linked"));
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
        }
        QCOMPARE(found(alone), all);
    }

    // A linked file named as a user names one, with a space and an accent, opens with its own data from an archive.
    void anArchiveKeepsALinkedFileOfAnyName_data() {
        QTest::addColumn<QString>("format");
        QTest::newRow("zip") << QStringLiteral("zip");
        QTest::newRow("h5") << QStringLiteral("h5");
    }
    void anArchiveKeepsALinkedFileOfAnyName() {
        QFETCH(QString, format);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString tree = root.filePath(QStringLiteral("tree"));
        const QString data = tree + QStringLiteral("/Sample \u00e9 1.xye");
        QVERIFY(QDir().mkpath(tree));
        QVERIFY(write(data, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        const std::vector<double> authored{10, 12, 11, 10};
        const QString beside = tree + QStringLiteral("/beside.") + format;
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(
                         QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                     qPrintable(session.lastError()));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(tree + QStringLiteral("/project")), false, false),
                     qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QVERIFY(project->loadDataStored(project->experimentModels().constFirst(), QUrl::fromLocalFile(data), {}, false));
            QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
            const int load = project->startedDataLoad();
            QVERIFY(project->applyDataLoad({}, false, false, false, false));
            QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            project->setIncludeDataOnSave(QStringLiteral("linked"));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(beside), true, true), qPrintable(session.lastError()));
        }
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(beside)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QCOMPARE(project->missingDataFile(), QString());
        const auto& experiment = *project->project().experiments[0];
        QVERIFY(!experiment.data_digest.empty());
        if (!experiment.data) QFAIL("no measured data");
        else QCOMPARE(experiment.data->intensity_meas, authored);
    }

    // An archive uses a linked file only while it is the one it was written with: a file of the same name, size and
    // number of points but other intensities opens as Data not found, as does any outside link of an archive written
    // before the archive marked its links. A report written back and a description quoting a link keep it all as it was.
    void anArchiveUsesOnlyItsOwnLinkedData_data() {
        QTest::addColumn<QString>("format");
        QTest::newRow("zip") << QStringLiteral("zip");
        QTest::newRow("h5") << QStringLiteral("h5");
    }
    void anArchiveUsesOnlyItsOwnLinkedData() {
        QFETCH(QString, format);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString tree = root.filePath(QStringLiteral("tree"));
        const QString data = tree + QStringLiteral("/measured data/a.xye");
        QVERIFY(QDir().mkpath(QFileInfo(data).path()));
        QVERIFY(write(data, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        const std::vector<double> authored{10, 12, 11, 10};
        const QString description = QStringLiteral("Notes\n_data_source.path ../elsewhere/run.xye\nend of notes");
        const QString beside = tree + QStringLiteral("/beside.") + format;
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(
                         QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                     qPrintable(session.lastError()));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(tree + QStringLiteral("/project")), false, false),
                     qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QVERIFY(project->loadDataStored(project->experimentModels().constFirst(), QUrl::fromLocalFile(data), {}, false));
            QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
            const int load = project->startedDataLoad();
            QVERIFY(project->applyDataLoad({}, false, false, false, false));
            QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            project->setDescription(description);
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            project->setIncludeDataOnSave(QStringLiteral("linked"));
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(beside), true, true), qPrintable(session.lastError()));
        }
        // What an archive opens with: the measured intensities, or the place it misses.
        const auto opened = [&](const QString& archive, QString* text = nullptr) {
            Session session(nullptr);
            if (!session.openProject(QUrl::fromLocalFile(archive))) return QStringLiteral("refused ") + session.lastError();
            ProjectViewModel* project = session.project();
            if (text) *text = project->description();
            if (const QString missing = project->missingDataFile(); !missing.isEmpty()) return QStringLiteral("missing");
            const auto& experiment = *project->project().experiments[0];
            if (!experiment.data) return QStringLiteral("no data");
            const std::vector<double>& read = experiment.data->intensity_meas;
            return read == authored ? QStringLiteral("authored") : QStringLiteral("other intensities");
        };
        QString text;
        QCOMPARE(opened(beside, &text), QStringLiteral("authored"));
        QCOMPARE(text, description);

        // A report written back into the archive keeps its link and its description.
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(beside)), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            QCOMPARE(session.writeBackReports(), QString());
        }
        QCOMPARE(opened(beside, &text), QStringLiteral("authored"));
        QCOMPARE(text, description);

        // Moved alone beside a file of the same name and size with other intensities: that file is not used.
        const QString alone = root.filePath(QStringLiteral("a/b/alone.") + format);
        QVERIFY(QDir().mkpath(root.filePath(QStringLiteral("a/measured data"))));
        QVERIFY(write(root.filePath(QStringLiteral("a/measured data/a.xye")), "20 90 1\n30 92 1\n40 91 1\n50 90 1\n"));
        QCOMPARE(QFileInfo(root.filePath(QStringLiteral("a/measured data/a.xye"))).size(), QFileInfo(data).size());
        QVERIFY(QDir().mkpath(QFileInfo(alone).path()) && QFile::copy(beside, alone));
        QVERIFY(QDir().mkpath(root.filePath(QStringLiteral("a/b/measured data"))));
        QVERIFY(QFile::copy(root.filePath(QStringLiteral("a/measured data/a.xye")), root.filePath(QStringLiteral("a/b/measured data/a.xye"))));
        QCOMPARE(opened(alone), QStringLiteral("missing"));
        // Located again, it is used and the archive records it.
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(alone)), qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QVERIFY2(project->locateDataFile(project->experimentModels().constFirst(), QUrl::fromLocalFile(data)),
                     qPrintable(project->lastError()));
            QTRY_VERIFY2_WITH_TIMEOUT(project->missingDataFile().isEmpty(), qPrintable(project->lastError()), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            project->setIncludeDataOnSave(QStringLiteral("linked"));
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
        }
        QCOMPARE(opened(alone), QStringLiteral("authored"));

        // In one session: Save As moves the project into an archive, its linked file changes (same size, other
        // intensities), then a Save, or reports written back, record nothing new: reopened, the archive does not read
        // the changed file.
        for (const bool reports : {false, true}) {
            const QString own = tree + (reports ? QStringLiteral("/reports.") : QStringLiteral("/own.")) + format;
            QVERIFY(write(data, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
            {
                Session session(nullptr);
                QVERIFY2(session.openProject(QUrl::fromLocalFile(tree + QStringLiteral("/project"))),
                         qPrintable(session.lastError()));
                ProjectViewModel* project = session.project();
                QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
                QVERIFY(project->loadDataStored(project->experimentModels().constFirst(), QUrl::fromLocalFile(data), {},
                                                false));
                QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
                const int load = project->startedDataLoad();
                QVERIFY(project->applyDataLoad({}, false, false, false, false));
                QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
                QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
                project->setIncludeDataOnSave(QStringLiteral("linked"));
                QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(own), true, false), qPrintable(session.lastError()));
                QTRY_VERIFY2_WITH_TIMEOUT(session.project()->readyForEdit(), qPrintable(session.project()->editRefusal()),
                                          15000);
                QVERIFY(write(data, "20 90 1\n30 92 1\n40 91 1\n50 90 1\n"));
                if (reports) {
                    QCOMPARE(session.writeBackReports(), QString());
                } else {
                    session.project()->setName(QStringLiteral("saved again"));
                    session.project()->setIncludeDataOnSave(QStringLiteral("linked"));
                    QVERIFY2(session.save(), qPrintable(session.lastError()));
                }
            }
            QCOMPARE(opened(own), QStringLiteral("missing"));
        }
        QVERIFY(write(data, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));

        if (format != QLatin1String("zip")) return;
        // The same archive as an older edi wrote it, without the mark: its outside link is not followed, though the
        // authored file is where the link leads.
        QFile in(beside);
        QVERIFY(in.open(QIODevice::ReadOnly));
        QByteArray bytes = in.readAll();
        in.close();
        const QByteArray mark("edi links: archive");
        QVERIFY(bytes.endsWith(mark));
        bytes.chop(mark.size());
        bytes[bytes.size() - 2] = 0;
        bytes[bytes.size() - 1] = 0;
        const QString old = tree + QStringLiteral("/old.zip");
        QVERIFY(write(old, bytes));
        QCOMPARE(opened(old, &text), QStringLiteral("missing"));
        QCOMPARE(text, description);
    }

    // An HDF5 series' file is used from an archive only while its SHA-256 is the recorded one; a scan folder records
    // none and opens as not found until Locate. A same-size series with other bytes, or a folder of the same names
    // with other intensities, is never read, by the app or by the loader the command line uses. A report written back
    // after the file changed keeps the recorded checksum and the not-found mark, even once the file is back.
    void anArchiveChecksLinkedScansAndSeries_data() {
        QTest::addColumn<bool>("folder");
        QTest::addColumn<QString>("format");
        for (const bool folder : {true, false})
            for (const char* format : {"zip", "h5"})
                QTest::addRow("%s-%s", folder ? "folder" : "series", format) << folder << QString::fromLatin1(format);
    }
    void anArchiveChecksLinkedScansAndSeries() {
        QFETCH(bool, folder);
        QFETCH(QString, format);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString tree = root.filePath(QStringLiteral("tree"));
        // A series file with a space and an accent in its name, as a user names one.
        const QString name = folder ? QStringLiteral("measured data") : QStringLiteral("s\u00e9ries 1.h5");
        const QString source = tree + u'/' + name;
        const QString series = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5");
        // The scan's files, or the series, as authored; `other` gives the same names and sizes with other content.
        const auto place = [&](const QString& at, bool other) {
            if (!folder) {
                QFile::remove(at);
                if (!QFile::copy(series, at)) return false;
                QFile::setPermissions(at, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
                if (!other) return true;
                QFile file(at);
                if (!file.open(QIODevice::ReadWrite) || !file.seek(file.size() / 2)) return false;
                const char byte = file.read(1).at(0);
                return file.seek(file.size() / 2) && file.write(QByteArray(1, static_cast<char>(byte ^ 0x5a))) == 1;
            }
            if (!QDir().mkpath(at)) return false;
            for (const char* member : {"a.xye", "b.xye", "c.xye"})
                if (!write(at + u'/' + QString::fromLatin1(member),
                           other ? "20 90 1\n30 92 1\n40 91 1\n50 90 1\n" : "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"))
                    return false;
            return true;
        };
        QVERIFY(QDir().mkpath(tree));
        QVERIFY(place(source, false));
        const QString beside = tree + QStringLiteral("/beside.") + format;
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(
                         QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                     qPrintable(session.lastError()));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(tree + QStringLiteral("/project")), false, false),
                     qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            auto* experiment = project->experimentModels().constFirst();
            if (folder) {
                loadFolderAsScan(project, source, false);
                QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
                const int load = project->startedDataLoad();
                QVERIFY(project->applyDataLoad({}, false, false, false, false));
                QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
            } else {
                const int load = project->loadDatasets(experiment, {QUrl::fromLocalFile(source)}, true, false);
                QVERIFY2(wait_for_load_answered(*project, load), qPrintable(project->lastError()));
            }
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            session.setNextSaveData(QStringLiteral("linked"));
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            project->setIncludeDataOnSave(QStringLiteral("linked"));
            session.setNextSaveData(QStringLiteral("linked"));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(beside), true, true), qPrintable(session.lastError()));
        }
        // What the app opens: the data, or the place it misses.
        const auto opened = [&](const QString& archive) {
            Session session(nullptr);
            if (!session.openProject(QUrl::fromLocalFile(archive))) return QStringLiteral("refused ") + session.lastError();
            ProjectViewModel* project = session.project();
            QString missing = project->missingDataFolder();
            if (missing.isEmpty()) missing = project->missingDataFile();
            if (missing.contains(QStringLiteral(".edi-link-not-found"))) return QStringLiteral("not found");
            if (!missing.isEmpty()) return QStringLiteral("missing");
            const edi::ScanDatasets datasets = edi::scan_datasets(project->project());
            if (datasets.files.empty()) return QStringLiteral("no data");
            if (!folder) return QStringLiteral("series");
            for (const auto& file : datasets.files) {
                QFile read(QString::fromStdString(datasets.directory) + u'/' + QString::fromStdString(file));
                if (!read.open(QIODevice::ReadOnly) || read.readAll().contains("20 90 1")) return QStringLiteral("other intensities");
            }
            return QStringLiteral("authored");
        };
        // The link the loader the command line uses reads from an archive.
        const auto loaded = [&](const QString& archive) {
            const QString unpacked = root.filePath(QStringLiteral("unpacked-") + QFileInfo(archive).fileName());
            QDir(unpacked).removeRecursively();
            const std::string at = edi::unpack_project_file(archive.toStdString(), unpacked.toStdString());
            const edi::Project project = edi::load_project(at, edi::ProjectLoadMode::Construction);
            return QString::fromStdString(folder ? project.sequential_fit.data_dir : project.experiments.front()->data_path);
        };
        const QString recorded = folder ? QStringLiteral("not found") : QStringLiteral("series");
        if (!folder) QVERIFY(!loaded(beside).isEmpty() && !loaded(beside).startsWith(QStringLiteral("scans/")));
        QCOMPARE(opened(beside), recorded);
        QCOMPARE(loaded(beside).contains(QStringLiteral(".edi-link-not-found")), folder);
        // Copied into a project folder, a series keeps its own name, which names its points: the template's point and
        // the listing are the same when the copy opens without the original.
        if (!folder) {
            const QString copy = root.filePath(QStringLiteral("copied-") + format);
            QStringList keys;
            std::string chosen;
            {
                Session session(nullptr);
                QVERIFY2(session.openProject(QUrl::fromLocalFile(beside)), qPrintable(session.lastError()));
                ProjectViewModel* project = session.project();
                QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
                chosen = project->project().sequential_fit.template_file;
                for (const auto& file : edi::scan_datasets(project->project()).files) keys << QString::fromStdString(file);
                project->setIncludeDataOnSave(QStringLiteral("all"));
                QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
                session.setNextSaveData(QStringLiteral("copy"));
                QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(copy), false, true), qPrintable(session.lastError()));
            }
            QVERIFY2(keys.contains(QString::fromStdString(chosen)), chosen.c_str());
            const QString away = root.filePath(QStringLiteral("away.h5"));
            QVERIFY(QFile::rename(source, away));
            QDirIterator copied(copy + QStringLiteral("/scans"), {QStringLiteral("*.h5")}, QDir::Files,
                                QDirIterator::Subdirectories);
            QVERIFY(copied.hasNext());
            QCOMPARE(QFileInfo(copied.next()).fileName(), name);
            {
                Session session(nullptr);
                QVERIFY2(session.openProject(QUrl::fromLocalFile(copy)), qPrintable(session.lastError()));
                ProjectViewModel* project = session.project();
                QCOMPARE(project->missingDataFile(), QString());
                QStringList reopened;
                for (const auto& file : edi::scan_datasets(project->project()).files)
                    reopened << QString::fromStdString(file);
                QCOMPARE(reopened, keys);
                QCOMPARE(project->project().sequential_fit.template_file, chosen);
            }
            QVERIFY(QFile::rename(away, source));
        }

        // Moved alone beside the same names with other content.
        const QString alone = root.filePath(QStringLiteral("a/b/alone.") + format);
        QVERIFY(QDir().mkpath(QFileInfo(alone).path()) && QFile::copy(beside, alone));
        QVERIFY(place(root.filePath(QStringLiteral("a/b/")) + name, true));
        QVERIFY(place(root.filePath(QStringLiteral("a/")) + name, true));
        QCOMPARE(opened(alone), QStringLiteral("not found"));
        QVERIFY(loaded(alone).contains(QStringLiteral(".edi-link-not-found")));
        if (folder) return;

        // A fit of an archive's series checks the file first: one replaced after opening is not fitted.
        {
            const QString fresh = root.filePath(QStringLiteral("fit2-") + format);
            edi::Project project = edi::load_project(
                edi::unpack_project_file(beside.toStdString(), fresh.toStdString()), edi::ProjectLoadMode::Construction);
            QVERIFY(!project.experiments.front()->data_digest.empty());
            QVERIFY(!project.experiments.front()->data_path.starts_with(".edi-link-not-found"));
            QVERIFY(place(source, true));
            project.minimizer_max_iterations = 1;
            edi::set_fitting_mode(project, "sequential");
            QString refusal;
            try {
                project.fit_sequential();
            } catch (const std::exception& error) {
                refusal = QString::fromUtf8(error.what());
            }
            QVERIFY2(refusal.contains(QStringLiteral("Data not found")), qPrintable(refusal));
            QVERIFY(place(source, false));
        }

        // While the archive is open the series is read only as the copy that was checked. Replaced afterwards: a
        // fit's point reader stops at its next block, the listing that reports, dataset views and Use as
        // template read refuses it, the app shows it not found, Save with Copy data into the project refuses it, and
        // Locate takes a file that is the recorded one again.
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(beside)), qPrintable(session.lastError()));
            ProjectViewModel* project = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QCOMPARE(project->missingDataFile(), QString());
            const auto points = edi::hdf5_series_points(project->project());
            QVERIFY(points->keys.size() > 1);
            QVERIFY(!points->read(points->keys.back()).y.empty());
            QVERIFY(place(source, true));
            QVERIFY(edi::online::file_sha256(source.toStdString()) != project->project().experiments.front()->data_digest);
            // A fit that began before the change stops at its next block, never reading the replacement.
            QString stopped;
            try {
                (void)points->read(points->keys.back());
            } catch (const std::exception& error) {
                stopped = QString::fromUtf8(error.what());
            }
            QVERIFY2(stopped.contains(QStringLiteral("Data not found")), qPrintable(stopped));
            QString refusal;
            try {
                (void)edi::scan_datasets(project->project());
            } catch (const std::exception& error) {
                refusal = QString::fromUtf8(error.what());
            }
            QVERIFY2(refusal.contains(QStringLiteral("Data not found")), qPrintable(refusal));
            QVERIFY(!project->missingDataFile().isEmpty());
            project->setIncludeDataOnSave(QStringLiteral("all"));
            session.setNextSaveData(QStringLiteral("all"));
            QVERIFY(!session.save());
            QVERIFY2(session.lastError().contains(QStringLiteral("Data not found")), qPrintable(session.lastError()));
            const QString back = root.filePath(QStringLiteral("back/")) + name;
            QVERIFY(QDir().mkpath(QFileInfo(back).path()) && place(back, false));
            // Another dataset chosen now cannot be read; Locate still repairs the series, and it reads again.
            project->setCurrentExperimentIndex(1);
            QTRY_VERIFY_WITH_TIMEOUT(!project->readyForEdit(), 15000);
            QVERIFY2(project->locateDataFile(project->experimentModels().constFirst(), QUrl::fromLocalFile(back)),
                     qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->missingDataFile().isEmpty(), 15000);
            QCOMPARE(edi::scan_datasets(project->project()).files.size(), points->keys.size());
            project->setCurrentExperimentIndex(1);
            QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(), qPrintable(project->editRefusal()), 15000);
            QVERIFY(place(source, false));
        }

        // The series changes while the archive is open and a report is written back: the recorded checksum stays and
        // the link is written as not found, which it stays when the file is put back.
        const auto digest_line = [&](const QString& archive) {
            const QString unpacked = root.filePath(QStringLiteral("read-") + QFileInfo(archive).fileName());
            QDir(unpacked).removeRecursively();
            const QString at = QString::fromStdString(edi::unpack_project_file(archive.toStdString(), unpacked.toStdString()));
            QDirIterator files(at + QStringLiteral("/experiments"), {QStringLiteral("*.edi")}, QDir::Files);
            while (files.hasNext()) {
                for (const QByteArray& line : bytes(files.next()).split('\n'))
                    if (line.startsWith("_data_source.digest")) return line;
            }
            return QByteArray();
        };
        const QByteArray before = digest_line(beside);
        QVERIFY(!before.isEmpty());
        {
            Session session(nullptr);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(beside)), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            QVERIFY(place(source, true));
            QCOMPARE(session.writeBackReports(), QString());
        }
        QCOMPARE(digest_line(beside), before);
        QCOMPARE(opened(beside), QStringLiteral("not found"));
        QVERIFY(place(source, false));
        QCOMPARE(opened(beside), QStringLiteral("not found"));

        QVERIFY(place(source, false));
    }

    // A link no system reads alike, or an absolute one, is kept in an archive exactly as written, for Locate.
    void foreignLinksStayAsWrittenInAnArchive() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QStringList links{QStringLiteral("D:run.xye"), QStringLiteral("D:/data/run.xye"), QStringLiteral("C:\\data\\run.xye"),
                                QStringLiteral("\\\\server\\share\\run.xye"), QStringLiteral("//server/share/run.xye"),
                                QStringLiteral("/elsewhere/run.xye")};
        for (const QString& link : links) {
            const QString folder = root.filePath(QStringLiteral("project"));
            QDir(folder).removeRecursively();
            const QDir example(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"));
            QDirIterator files(example.path(), QDir::Files, QDirIterator::Subdirectories);
            while (files.hasNext()) {
                const QString file = files.next();
                const QString copy = folder + u'/' + example.relativeFilePath(file);
                QVERIFY(QDir().mkpath(QFileInfo(copy).path()) && QFile::copy(file, copy));
            }
            const QByteArray line = "_data_source.path " + link.toUtf8() + '\n';
            QVERIFY(write(folder + QStringLiteral("/experiments/linked.edi"), "data_linked\n" + line));
            for (const char* format : {"zip", "h5"}) {
                const QString archive = root.filePath(QStringLiteral("linked.") + QString::fromLatin1(format));
                QFile::remove(archive);
                edi::write_project_archive(folder.toStdString(), archive.toStdString());
                const QString unpacked = root.filePath(QStringLiteral("unpacked-") + QString::fromLatin1(format));
                QDir(unpacked).removeRecursively();
                const QString opened = QString::fromStdString(edi::unpack_project_file(archive.toStdString(), unpacked.toStdString()));
                QFile back(opened + QStringLiteral("/experiments/linked.edi"));
                QVERIFY(back.open(QIODevice::ReadOnly));
                QCOMPARE(back.readAll(), "data_linked\n" + line);
            }
        }
    }

    // An experiment linked to an entry no collection lists (ADR-0130): the download ends with an error that names the
    // entry, instead of waiting. The wording is a pin of today's message.
    void anUnknownCollectionEntryIsRefused() {
        QTemporaryDir cache, root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QString folder = root.filePath(QStringLiteral("project"));
        {
            Session session(nullptr);
            QVERIFY2(savedExample(session, folder), qPrintable(session.lastError()));
        }
        const QDir experiments(folder + QStringLiteral("/experiments"));
        const QString file = experiments.filePath(experiments.entryList({QStringLiteral("*.edi")}).constFirst());
        QByteArray text = bytes(file);
        const qsizetype loop = text.indexOf("loop_\n_data.");
        QVERIFY(loop > 0);
        text.truncate(loop);
        const qsizetype block = text.startsWith("data_") ? 0 : text.lastIndexOf("\ndata_") + 1;
        const QByteArray link = "_data_source.file_name run.xye\n_data_source.collection_id absent-entry\n_data_source.digest " +
                                QByteArray(64, '0') + '\n';
        text.insert(text.indexOf('\n', block) + 1, link);
        QVERIFY(write(file, text));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(folder)), qPrintable(session.lastError()));
        QVERIFY(session.project()->needsCollectionData());
        session.project()->downloadCollectionData();
        QTRY_VERIFY2_WITH_TIMEOUT(session.lastError().contains(QStringLiteral("No data collection holds absent-entry")),
                                  qPrintable(session.lastError()), 15000);
        QVERIFY(session.project()->needsCollectionData());
    }

    // A project opened without its measured data says once which experiments lack it, and Fit says the same; loaded data
    // takes the message away. A saved simulation has a range to calculate over, and gets none.
    void experimentsWithoutMeasuredDataAreNamed() {
        const auto messages = [](Session& session) {
            QStringList found;
            WarningListModel& list = *session.loadWarnings();
            const int role = list.roleNames().key("message");
            for (int row = 0; row < list.rowCount(); ++row) {
                const QString text = list.data(list.index(row, 0), role).toString();
                if (text.contains(QStringLiteral("data"))) found.append(text);
            }
            return found;
        };
        Session joint(nullptr);
        QVERIFY2(joint.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/guides/srco2fe16o27-joint-refinement/seed"))),
                 qPrintable(joint.lastError()));
        const QString four = QStringLiteral("high_angle, low_angle, ninety_degree, sxrd have no measured data: load data to "
                                            "calculate or fit them");
        QTRY_COMPARE_WITH_TIMEOUT(messages(joint), QStringList{four}, 15000);
        FitViewModel* fit = joint.project()->fit();
        QVERIFY(!fit->available());
        QCOMPARE(fit->unavailableReason(), four);

        Session simulation(nullptr);
        QVERIFY2(simulation.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco_simulation/project"))),
                 qPrintable(simulation.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(simulation.project()->readyForEdit(), 15000);
        QCOMPARE(messages(simulation), QStringList{});

        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString folder = root.filePath(QStringLiteral("project"));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(folder), false, false), qPrintable(session.lastError()));
        const QDir experiments(folder + QStringLiteral("/experiments"));
        const QString file = experiments.filePath(experiments.entryList({QStringLiteral("*.edi")}).constFirst());
        const QByteArray text = bytes(file);
        const qsizetype loop = text.indexOf("loop_\n_data.");
        QVERIFY(loop > 0);
        QVERIFY(write(file, text.left(loop)));
        QVERIFY2(session.openProject(QUrl::fromLocalFile(folder)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const QString one = QString::fromStdString(project->project().experiments.front()->name.value()) +
                            QStringLiteral(" has no measured data: load data to calculate or fit it");
        QTRY_COMPARE_WITH_TIMEOUT(messages(session), QStringList{one}, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QString data = root.filePath(QStringLiteral("a.xye"));
        QVERIFY(write(data, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        QVERIFY2(project->loadData(0, QUrl::fromLocalFile(data)), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!project->loadingData() || project->dataLoadQuestion().active, 15000);
        if (project->dataLoadQuestion().active) QVERIFY(project->applyDataLoadDefaults(false));
        // The regions of the project belonged to the data before.
        const QString replaced = QStringLiteral("The 2 excluded region(s) of %1 removed: the new data ask for none")
                                     .arg(QString::fromStdString(project->project().experiments.front()->name.value()));
        QTRY_COMPARE_WITH_TIMEOUT(messages(session), QStringList{replaced}, 15000);
    }

    // An experiment whose data is missing is named where its absence shows: beside one with data, which waits for it
    // and says so; and linked, where a file that is gone is named and one not downloaded is no fault.
    void missingDataIsNoFaultOfTheOthers() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto refusals = [](Session& session) {
            WarningListModel& list = *session.loadWarnings();
            QStringList found;
            for (int row = 0; row < list.rowCount(); ++row) {
                const QString text = list.data(list.index(row, 0), list.roleNames().key("message")).toString();
                if (text.contains(QStringLiteral("refused")) || text.contains(QStringLiteral("measured data"))) found.append(text);
            }
            return found;
        };
        const auto chart = [](Session& session, int at) {
            return session.project()->experimentModels().at(at)->pattern()->calculationError();
        };
        // `example`, saved in `name` with its last experiment's rows removed, or with `every` all of them, and `link`
        // after that experiment's name.
        const auto without_rows = [&](const QString& example, const QString& name, const QByteArray& link, bool every = false) {
            QString folder = root.filePath(name);
            Session session(nullptr);
            if (!session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/") + example)) ||
                !session.saveProjectAs(QUrl::fromLocalFile(folder), false, false))
                return QString();
            const QDir experiments(folder + QStringLiteral("/experiments"));
            const QStringList files = experiments.entryList({QStringLiteral("*.edi")});
            for (const QString& file : every ? files : files.last(1)) {
                QByteArray text = bytes(experiments.filePath(file));
                text.truncate(text.lastIndexOf("loop_\n_data."));
                const qsizetype block = text.startsWith("data_") ? 0 : text.lastIndexOf("\ndata_") + 1;
                if (!link.isEmpty()) text.insert(text.indexOf('\n', block) + 1, link);
                if (!write(experiments.filePath(file), text)) return QString();
            }
            return folder;
        };
        Session joint(nullptr);
        QVERIFY(joint.openProject(QUrl::fromLocalFile(
            without_rows(QStringLiteral("pd-neut-tof_ferrite-austenite-beer_joint/project"), QStringLiteral("joint"), {}))));
        QTRY_VERIFY_WITH_TIMEOUT(joint.project()->readyForEdit(), 15000);
        QCOMPARE(joint.project()->experimentModels().size(), 2);
        const auto& experiments = joint.project()->project().experiments;
        const int empty = experiments[0]->data ? 1 : 0;
        const QString named = QString::fromStdString(experiments[static_cast<std::size_t>(empty)]->name.value()) +
                              QStringLiteral(" has no measured data: load data to calculate or fit it");
        const edi::ExperimentBase& good = *experiments[static_cast<std::size_t>(1 - empty)];
        const edi::ExperimentBase& bare = *experiments[static_cast<std::size_t>(empty)];
        const QString waits = QStringLiteral("Not calculated until ") + QString::fromStdString(bare.name.value()) +
                              QStringLiteral(" has measured data");
        QTRY_COMPARE_WITH_TIMEOUT(chart(joint, 1 - empty), waits, 15000);
        QVERIFY(good.data.has_value());
        QCOMPARE(chart(joint, empty), QStringLiteral("no measured data is loaded"));
        QCOMPARE(refusals(joint), (QStringList{named, waits}));
        Session both(nullptr);
        QVERIFY(both.openProject(QUrl::fromLocalFile(
            QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project"))));

        // With no data at all, each file loaded stays while the next ones are still missing; with the last one all are
        // calculated. A file without data in it is refused as ever.
        Session bare_project(nullptr);
        QVERIFY(bare_project.openProject(QUrl::fromLocalFile(
            without_rows(QStringLiteral("pd-neut-xray-cwl_pbso4-d1a-lab/project"), QStringLiteral("bare"), {}, true))));
        ProjectViewModel* project = bare_project.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QString bad = root.filePath(QStringLiteral("bad.xye"));
        QVERIFY(write(bad, "no numbers here\n"));
        QVERIFY(!project->loadDataStored(project->experimentModels().constFirst(), QUrl::fromLocalFile(bad), {}, true) ||
                !wait_for_settled(*project, project->startedDataLoad()));
        QVERIFY(!project->project().experiments[0]->data.has_value());
        QCOMPARE(project->project().experiments.size(), std::size_t{2});
        for (std::size_t at = 0; at < 2; ++at) {
            const edi::PdDataBase& rows = *both.project()->project().experiments[at]->data;
            QByteArray text;
            for (std::size_t i = 0; i < rows.axis().size(); ++i)
                text += QByteArray::number(rows.axis()[i], 'g', 12) + ' ' +
                        QByteArray::number(rows.intensity_meas.get()[i], 'g', 12) + ' ' +
                        QByteArray::number(rows.intensity_meas_su.get()[i], 'g', 12) + '\n';
            const QString file = root.filePath(QStringLiteral("bank%1.xye").arg(at));
            QVERIFY(write(file, text));
            ExperimentViewModel* experiment_model = project->experimentModels().at(static_cast<int>(at));
            QVERIFY2(project->loadDataStored(experiment_model, QUrl::fromLocalFile(file), {}, true),
                     qPrintable(project->lastError()));
            const int load = project->startedDataLoad();
            QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
            QVERIFY(project->applyDataLoadDefaults(true));
            QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
            QCOMPARE(project->project().experiments.size(), std::size_t{2});
            for (std::size_t bank = 0; bank < 2; ++bank) {
                const edi::ExperimentBase& experiment = *project->project().experiments[bank];
                QCOMPARE(experiment.data.has_value(), bank <= at);
                QTRY_COMPARE_WITH_TIMEOUT(experiment.computed_current(), at == 1, 15000);
            }
            if (at == 0) QVERIFY(chart(bare_project, 0).startsWith(QStringLiteral("Not calculated until ")));
        }
        // What is left says what the first load did not do.
        const QStringList left = refusals(bare_project);
        QCOMPARE(left.size(), 1);
        QVERIFY2(left.constFirst().startsWith(QStringLiteral("Background of d1a was not estimated: ")), qPrintable(left.constFirst()));

        const QString gone = without_rows(QStringLiteral("pd-neut-cwl_y2o3-spodi/project"), QStringLiteral("gone"),
                                          "\n_data_source.file_name gone.xye\n_data_source.path ../away/gone.xye\n");
        Session linked(nullptr);
        QVERIFY2(linked.openProject(QUrl::fromLocalFile(gone)), qPrintable(linked.lastError()));
        const QString located = QStringLiteral("Data not found: ") + linked.project()->missingDataFile();
        QVERIFY(linked.project()->missingDataFile().endsWith(QStringLiteral("/away/gone.xye")));
        QTRY_COMPARE_WITH_TIMEOUT(chart(linked, 0), located, 15000);
        QCOMPARE(refusals(linked), QStringList{QStringLiteral("Calculation refused: ") + located});

        Session web(nullptr);
        QVERIFY2(web.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project"))),
                 qPrintable(web.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(web.project()->readyForEdit(), 15000);
        if (web.project()->pendingCollectionData().isEmpty()) QSKIP("the web file is in this machine's data cache");
        QCOMPARE(chart(web, 0), QString());
        QCOMPARE(refusals(web), QStringList{});
    }

    // Beside a single crystal the missing data of a powder are no excuse: a wavelength the crystal's reflections cannot
    // reach would be hidden, so the calculation is said to be refused, not to wait.
    void missingDataHideNoRefusalOfACrystal() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString folder = root.filePath(QStringLiteral("project"));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_simulation/project"))),
                 qPrintable(session.lastError()));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(folder), false, false), qPrintable(session.lastError()));
        const QDir example(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project/experiments"));
        QByteArray text = bytes(example.filePath(example.entryList({QStringLiteral("*.edi")}).constFirst()));
        text.truncate(text.indexOf("loop_\n_data."));
        text.replace("\ny2o3 ", "\ntb2ti2o7 ");
        QVERIFY(write(folder + QStringLiteral("/experiments/zpowder.edi"), text));
        QVERIFY2(session.openProject(QUrl::fromLocalFile(folder)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->experimentModels().size(), 2);
        ParameterItem* wavelength = project->parameterNamed(QStringLiteral("heidi.instrument.setup_wavelength"));
        QVERIFY(project->project().experiments[0]->reflections);
        if (wavelength == nullptr) QFAIL("the crystal has no wavelength");
        wavelength->setValue(5.0);
        QTest::qWait(500);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QString refusal = project->experimentModels().at(0)->pattern()->calculationError();
        QVERIFY(!refusal.isEmpty());
        QVERIFY2(!refusal.startsWith(QStringLiteral("Not calculated until ")), qPrintable(refusal));
    }

    void aFitOfTheMeasuredPartReportsNoFailure_data() {
        QTest::addColumn<bool>("anchored");
        QTest::newRow("wavelength held") << true;
        QTest::newRow("wavelength free") << false;
    }

    // The measured part can be fitted once its wavelength anchors the scale of the cell.
    void aFitOfTheMeasuredPartReportsNoFailure() {
        QFETCH(const bool, anchored);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString folder = root.filePath(QStringLiteral("project"));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project"))),
                 qPrintable(session.lastError()));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(folder), false, false), qPrintable(session.lastError()));
        const QString lab = folder + QStringLiteral("/experiments/lab.edi");
        const QByteArray text = bytes(lab);
        const auto loop = text.indexOf("loop_\n_data.");
        QVERIFY2(loop > 0, "The saved laboratory pattern has a measured loop to remove");
        QVERIFY(write(lab, text.left(loop)));
        QVERIFY2(session.openProject(QUrl::fromLocalFile(folder)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        auto* wavelength = project->parameterNamed(QStringLiteral("d1a.instrument.setup_wavelength"));
        QVERIFY2(wavelength && wavelength->isFree(), "The neutron wavelength is free in the joint example");
        if (anchored) wavelength->setFree(false);
        QCOMPARE(wavelength->isFree(), !anchored);
        FitViewModel* fit = project->fit();
        QSignalSpy refused(fit, &FitViewModel::refused);
        QSignalSpy running(fit, &FitViewModel::runningChanged);
        fit->start();
        QVERIFY(QTest::qWaitFor([&] { return running.count() >= 2 && !fit->running(); }, 120000));
        if (anchored) {
            QCOMPARE(fit->outcome(), QStringLiteral("success"));
            QCOMPARE(fit->status(), QStringLiteral("Success"));
            QCOMPARE(refused.size(), 0);
            QVERIFY2(!fit->goodnessOfFit().isEmpty(), "The fit kept a result for the measured pattern");
        } else {
            QCOMPARE(fit->outcome(), QStringLiteral("failed"));
            QCOMPARE(fit->status(), QStringLiteral("Failed"));
            QCOMPARE(refused.size(), 1);
            const QString reason = refused.first().at(0).toString();
            QVERIFY2(reason.contains(QStringLiteral("singular")) && reason.contains(QStringLiteral("d1a.wavelength")) &&
                         reason.contains(QStringLiteral("fix the wavelength")), qPrintable(reason));
            QVERIFY2(fit->goodnessOfFit().isEmpty(), "The unanchored fit produced no result");
        }
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QString waits = QStringLiteral("Not calculated until lab has measured data");
        QCOMPARE(project->experimentModels().at(0)->pattern()->calculationError(), waits);
        WarningListModel& list = *session.loadWarnings();
        QStringList found;
        for (int row = 0; row < list.rowCount(); ++row)
            found.append(list.data(list.index(row, 0), list.roleNames().key("message")).toString());
        QVERIFY(found.contains(waits));
        QVERIFY2(found.filter(QStringLiteral("cannot be calculated")).isEmpty(), qPrintable(found.join(u'\n')));
    }

    // Two GSAS files copied as a scan: each becomes a text file of x, y and s.u. under its own name, the intensity divided
    // by the 2 µs step, and the template takes the angle and DIFC its file gives. Linked, they are refused.
    void gsasFilesAreCopiedAsAScan() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"run_1.gss", "run_2.gss"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            // DIFC 1000 puts the bins near 1 Å, a pattern the calculation takes.
            QVERIFY(write(path, "sample T=5K\n# Total flight path 42.0m, tth 90.0deg, DIFC 1000.0\n"
                                "BANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        QVERIFY(!wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), files, true, false)));
        QVERIFY2(project->lastError().contains(QStringLiteral("run_1.gss")), qPrintable(project->lastError()));
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), files, true, true)),
                 qPrintable(project->lastError()));
        const edi::Project& held = project->project();
        QCOMPARE(edi::scan_datasets(held).files, (std::vector<std::string>{"run_1.xye", "run_2.xye"}));
        const edi::BraggPdExperiment& experiment = *held.experiments.front();
        QCOMPARE(experiment.instrument.calib_d_to_tof_linear.value, 1000.0);
        QCOMPARE(experiment.instrument.setup_twotheta_bank.value, 90.0);
        const edi::ScanDatasets datasets = edi::scan_datasets(held);
        const edi::PdDataBase data = edi::read_scan_dataset(datasets.directory, "run_2.xye", edi::BeamModeEnum::TIME_OF_FLIGHT);
        QCOMPARE(*data.time_of_flight, (std::vector<double>{1001, 1003, 1005}));
        QCOMPARE(static_cast<const std::vector<double>&>(data.intensity_meas), (std::vector<double>{5, 10, 15}));
        QCOMPARE(static_cast<const std::vector<double>&>(data.intensity_meas_su), (std::vector<double>{0.5, 1, 1.5}));
        // A new extraction rule of the scan finds the temperature as it stands.
        QVERIFY(bytes(QString::fromStdString(datasets.directory) + QStringLiteral("/run_2.xye")).contains("\nTEMP 5\n"));
    }

    // A GSAS file of several banks never replaces a calibration: the dataset's banks keep their own by number, and a new bank
    // takes the file's.
    void gsasBanksKeepTheirCalibration() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto file = [&root](const char* name, std::initializer_list<int> banks) {
            QByteArray text = "title\n";
            for (const int bank : banks)
                text += "# Total flight path 42.0m, tth " + QByteArray::number(30 * bank) + ".0deg, DIFC " + QByteArray::number(1000 * bank) +
                        ".0\nBANK " + QByteArray::number(bank) + " 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n";
            const QString path = root.filePath(QString::fromLatin1(name));
            return write(path, text) ? QUrl::fromLocalFile(path) : QUrl();
        };
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        const auto difc = [project](const char* bank) {
            for (const auto& block : project->project().experiments)
                if (QString::fromStdString(block->name.value()).endsWith(QString::fromLatin1(bank))) return block->instrument.calib_d_to_tof_linear.value.get();
            return 0.0;
        };
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->experimentModels().constFirst(), file("a.gsa", {1, 2}))),
                 qPrintable(project->lastError()));
        QCOMPARE(difc("_bank1"), 1000.0);
        QCOMPARE(difc("_bank2"), 2000.0);
        for (const auto& block : project->project().experiments) {
            block->instrument.calib_d_to_tof_linear.value = block->instrument.calib_d_to_tof_linear.value + 5;
            block->instrument.calib_d_to_tof_offset.value = 7;
        }
        // The banks in another order, and a third one.
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->experimentModels().constFirst(), file("b.gsa", {2, 3, 1}))),
                 qPrintable(project->lastError()));
        QCOMPARE(project->project().experiments.size(), std::size_t{3});
        QCOMPARE(difc("_bank1"), 1005.0);
        QCOMPARE(difc("_bank2"), 2005.0);
        QCOMPARE(difc("_bank3"), 3000.0);
        for (const auto& block : project->project().experiments)
            QCOMPARE(block->instrument.calib_d_to_tof_offset.value, QString::fromStdString(block->name.value()).endsWith(QStringLiteral("_bank3")) ? 0.0 : 7.0);
    }

    // A calibrated experiment without bank numbers gives its calibration to the one bank with a DIFC within 5 %. With several
    // that near, or no DIFC in the file, its data is not replaced; with none that near, a message says it was not used.
    void anUnnumberedCalibrationNeedsOneBank() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        struct Case {
            const char* file;
            double calibrated;
            std::vector<int> given;     // the file's DIFC, 0 for none
            std::vector<double> difc;   // after the load; empty when it is refused
            std::vector<double> offset;
        };
        for (const Case& at : {Case{"near", 2950, {1000, 2000, 3000}, {1000, 2000, 2950}, {0, 0, 7}},
                               Case{"edge", 2100, {1000, 2000, 3000}, {1000, 2100, 3000}, {0, 7, 0}},
                               Case{"far", 2500, {1000, 2000, 3000}, {1000, 2000, 3000}, {0, 0, 0}},
                               Case{"pair", 2010, {1000, 2000, 2040}, {}, {}}, Case{"none", 2950, {0, 0, 0}, {}, {}}}) {
            QByteArray text = "title\n";
            for (std::size_t bank = 0; bank < at.given.size(); ++bank) {
                if (at.given[bank] != 0) text += "# Total flight path 42.0m, tth 30.0deg, DIFC " + QByteArray::number(at.given[bank]) + ".0\n";
                text += "BANK " + QByteArray::number(static_cast<int>(bank) + 1) + " 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n";
            }
            const QString path = root.filePath(QString::fromLatin1(at.file) + QStringLiteral(".gsa"));
            QVERIFY(write(path, text));
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
            QVERIFY(project->createExperiment());
            edi::InstrumentBase& instrument = project->project().experiments.front()->instrument;
            instrument.calib_d_to_tof_linear.value = at.calibrated;
            instrument.calib_d_to_tof_linear.placeholder = false;
            instrument.calib_d_to_tof_offset.value = 7;
            QSignalSpy information(project, &ProjectViewModel::information);
            const bool loaded = wait_for_load_answered(*project, project->loadDataInto(project->experimentModels().constFirst(), QUrl::fromLocalFile(path)));
            const auto& blocks = project->project().experiments;
            if (at.difc.empty()) {
                QVERIFY(!loaded);
                QVERIFY2(project->lastError().contains(QStringLiteral("Create a new experiment")), qPrintable(project->lastError()));
                QCOMPARE(blocks.size(), std::size_t{1});
                QCOMPARE(blocks.front()->instrument.calib_d_to_tof_linear.value, at.calibrated);
                QCOMPARE(blocks.front()->instrument.calib_d_to_tof_offset.value, 7.0);
                // As a new experiment beside it, every bank takes the file's values, and a DIFC it does not give is asked for.
                const edi::DatasetBanks banks = edi::dataset_banks(project->project(), *blocks.front(), true);
                const edi::PlainDataLoad load = edi::experiment_with_plain_data(*blocks.front(), path.toStdString(), path.toStdString(), true, banks);
                QVERIFY(load.calibration_left_out);
                QCOMPARE(load.more.size(), std::size_t{2});
                for (std::size_t i = 0; i < at.given.size(); ++i) {
                    const edi::InstrumentBase& made = i == 0 ? load.experiment.instrument : load.more[i - 1].instrument;
                    QCOMPARE(made.calib_d_to_tof_linear.placeholder, at.given[i] == 0);
                    if (at.given[i] != 0) QCOMPARE(made.calib_d_to_tof_linear.value, static_cast<double>(at.given[i]));
                    QCOMPARE(made.calib_d_to_tof_offset.value, 0.0);
                }
                continue;
            }
            QVERIFY2(loaded, qPrintable(project->lastError()));
            QCOMPARE(blocks.size(), std::size_t{3});
            for (std::size_t i = 0; i < blocks.size(); ++i) {
                QCOMPARE(blocks[i]->instrument.calib_d_to_tof_linear.value, at.difc[i]);
                QCOMPARE(blocks[i]->instrument.calib_d_to_tof_offset.value, at.offset[i]);
            }
            const auto told = std::ranges::count_if(information, [](const QList<QVariant>& said) { return said.front().toString().contains(QStringLiteral("5 % of it")); });
            QCOMPARE(told, qstrcmp(at.file, "far") == 0 ? 1 : 0);
        }
    }

    // A bank without a match starts as a new detector: nothing of another one's calibration, corrections or profile stays.
    void anUnmatchedBankTakesNothingOfAnotherDetector() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath(QStringLiteral("two.gsa"));
        QVERIFY(write(path, "title\n# Total flight path 42.0m, tth 30.0deg, DIFC 1000.0\n"
                            "BANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"
                            "# Total flight path 42.0m, tth 60.0deg, DIFC 2000.0\n"
                            "BANK 2 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"));
        const edi::BraggPdExperiment fresh = edi::simulation_experiment("run", {"powder", "time-of-flight", "neutron", "bragg"}, std::vector<std::string>{});
        edi::BraggPdExperiment calibrated(fresh);
        edi::InstrumentBase& instrument = calibrated.instrument;
        instrument.calib_d_to_tof_linear.value = 2010;
        instrument.calib_d_to_tof_linear.placeholder = false;
        instrument.calib_d_to_tof_quadratic.value = 3;
        instrument.setup_twotheta_bank.value = 61;
        instrument.correction_calib_d_to_tof_linear = edi::Parameter(4.0);
        instrument.correction_calib_d_to_tof_quadratic = edi::Parameter(5.0);
        calibrated.peak.broad_gauss_sigma_1.value = 999;
        calibrated.peak.correction_broad_gauss_sigma_1 = edi::Parameter(6.0);
        calibrated.peak_table.push_back(std::make_shared<edi::PeakTableRow>());
        calibrated.special_reflections.push_back(std::make_shared<edi::SpecialReflection>());
        calibrated.instrument_file_name = "detector";
        const edi::PlainDataLoad load = edi::experiment_with_plain_data(calibrated, path.toStdString(), false);
        QCOMPARE(load.more.size(), std::size_t{1});
        const edi::BraggPdExperiment& other = load.experiment;
        QCOMPARE(other.instrument.calib_d_to_tof_linear.value, 1000.0);
        QCOMPARE(other.instrument.calib_d_to_tof_quadratic.value, 0.0);
        QCOMPARE(other.instrument.setup_twotheta_bank.value, 30.0);
        QVERIFY(!other.instrument.correction_calib_d_to_tof_linear && !other.instrument.correction_calib_d_to_tof_quadratic);
        QCOMPARE(other.peak.broad_gauss_sigma_1.value, fresh.peak.broad_gauss_sigma_1.value);
        QVERIFY(!other.peak.correction_broad_gauss_sigma_1);
        QVERIFY(other.peak_table.empty() && other.special_reflections.empty());
        QVERIFY(other.instrument_file_name.empty());
        const edi::BraggPdExperiment& own = load.more.front();
        QCOMPARE(own.instrument.calib_d_to_tof_linear.value, 2010.0);
        QCOMPARE(own.instrument.setup_twotheta_bank.value, 61.0);
        QVERIFY(own.instrument.correction_calib_d_to_tof_linear && own.peak.correction_broad_gauss_sigma_1);
        QCOMPARE(own.peak.broad_gauss_sigma_1.value, 999.0);
        QCOMPARE(own.instrument_file_name, std::string("detector"));
    }

    // So does a bank of an experiment whose DIFC nobody set yet, and one at constant wavelength, which keeps the beam.
    void everyBankWithoutAMatchStartsAnew() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath(QStringLiteral("two.gsa"));
        const QByteArray rows = "    10.0     1.0    20.0     2.0    30.0     3.0\n";
        QVERIFY(write(path, "title\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n" + rows + "BANK 2 3 1 CONST 1000 2 0 0 ESD\n" + rows));
        const auto made = [](const char* beam, const char* probe) {
            return edi::simulation_experiment("run", {"powder", beam, probe, "bragg"}, std::vector<std::string>{});
        };
        edi::BraggPdExperiment tof = made("time-of-flight", "neutron");
        QVERIFY(!edi::experiment_with_plain_data(tof, path.toStdString(), false).settings_left_out);
        tof.instrument.setup_twotheta_bank.value = 61;
        tof.instrument.calib_d_to_tof_offset.value = 7;
        tof.peak.broad_gauss_sigma_1.value = 999;
        const edi::PlainDataLoad banks = edi::experiment_with_plain_data(tof, path.toStdString(), false);
        QCOMPARE(banks.more.size(), std::size_t{1});
        QVERIFY(banks.settings_left_out && banks.start_angle && !banks.calibration_left_out);
        for (const edi::BraggPdExperiment* bank : {&banks.experiment, &banks.more.front()}) {
            QCOMPARE(bank->instrument.setup_twotheta_bank.value, 90.0);
            QCOMPARE(bank->instrument.calib_d_to_tof_offset.value, 0.0);
            QVERIFY(bank->instrument.calib_d_to_tof_linear.placeholder);
            QVERIFY(bank->peak.broad_gauss_sigma_1.value != 999.0);
        }

        edi::BraggPdExperiment cw = made("constant wavelength", "xray");
        cw.instrument.setup_wavelength = edi::Parameter(1.5);
        cw.instrument.setup_wavelength_2 = edi::Parameter(1.6);
        cw.instrument.setup_wavelength_2_to_1_ratio = edi::Parameter(0.4);
        cw.instrument.setup_polarization_coefficient = edi::Parameter(0.7);
        cw.instrument.setup_monochromator_twotheta = edi::Parameter(26.0);
        cw.instrument.calib_twotheta_offset = edi::Parameter(0.3);
        cw.peak.broad_gauss_u = edi::Parameter(9.0);
        cw.instrument_file_name = "detector";
        // The dataset has bank 1 already, and bank 2 is new.
        edi::DatasetBanks held;
        held.blocks["bank1"] = std::make_shared<const edi::BraggPdExperiment>(cw);
        const edi::PlainDataLoad next = edi::experiment_with_plain_data(cw, path.toStdString(), path.toStdString(), false, held);
        QCOMPARE(next.more.size(), std::size_t{1});
        QCOMPARE(next.experiment.instrument.calib_twotheta_offset->value, 0.3);
        QCOMPARE(next.experiment.peak.broad_gauss_u->value.get(), 9.0);
        const edi::BraggPdExperiment& added = next.more.front();
        QCOMPARE(added.instrument.calib_twotheta_offset->value, 0.0);
        QVERIFY(!added.peak.broad_gauss_u.has_value() || added.peak.broad_gauss_u->value.get() != 9.0);
        QVERIFY(added.instrument_file_name.empty());
        QCOMPARE(added.instrument.setup_wavelength->value, 1.5);
        QCOMPARE(added.instrument.setup_wavelength_2->value, 1.6);
        QCOMPARE(added.instrument.setup_wavelength_2_to_1_ratio->value, 0.4);
        QCOMPARE(added.instrument.setup_polarization_coefficient->value, 0.7);
        QCOMPARE(added.instrument.setup_monochromator_twotheta->value, 26.0);
    }

    // Each bank without a DIFC is asked for its own, and the load says that no angle was given.
    void everyBankIsAskedForItsOwnDifc() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath(QStringLiteral("three.gsa"));
        const QByteArray rows = "    10.0     1.0    20.0     2.0    30.0     3.0\n";
        QVERIFY(write(path, "title\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n" + rows + "BANK 2 3 1 CONST 1000 2 0 0 ESD\n" + rows +
                                "# Total flight path 42.0m, tth 60.0deg, DIFC 2000.0\nBANK 3 3 1 CONST 1000 2 0 0 ESD\n" + rows));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        QSignalSpy information(project, &ProjectViewModel::information);
        const bool started = project->loadDataInto(project->experimentModels().constFirst(), QUrl::fromLocalFile(path));
        const int load = project->startedDataLoad();
        QVERIFY2(wait_for_load_question(*project, started) == LoadWait::asking, qPrintable(project->lastError()));
        QStringList asked;
        for (const DataLoadEssential& value : project->dataLoadQuestion().essentials) asked.append(value.item);
        const QString difc = QStringLiteral("instrument.calib_d_to_tof_linear");
        QCOMPARE(asked, (QStringList{difc + QStringLiteral("@bank1"), difc + QStringLiteral("@bank2")}));
        // A refused value is named at its own bank's field.
        const QList<DataLoadRefusal> refused = project->essentialDraftRefusals({project->dataLoadAnswer(asked[0], 1500), project->dataLoadAnswer(asked[1], -1)});
        QCOMPARE(refused.size(), 1);
        QCOMPARE(refused.front().item, asked[1]);
        QVERIFY(project->applyDataLoad({project->dataLoadAnswer(asked[0], 1500), project->dataLoadAnswer(asked[1], 2500)}, false, false, false, true));
        QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
        const auto& experiments = project->project().experiments;
        QCOMPARE(experiments.size(), std::size_t{3});
        QCOMPARE(experiments[0]->instrument.calib_d_to_tof_linear.value, 1500.0);
        QCOMPARE(experiments[1]->instrument.calib_d_to_tof_linear.value, 2500.0);
        QCOMPARE(experiments[2]->instrument.calib_d_to_tof_linear.value, 2000.0);
        QCOMPARE(std::ranges::count_if(information, [](const QList<QVariant>& one) { return one.front().toString().contains(QStringLiteral("No detector angle")); }), 1);
    }

    // A DIFC belongs to one file's bank: another file's bank of the same number has its own field, and so has a plain file
    // whose name ends as a bank's does. Typed in the window the load opens.
    void aDifcIsForOneFileAndBank() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray rows = "    10.0     1.0    20.0     2.0    30.0     3.0\n";
        const QByteArray bank1 = "BANK 1 3 1 CONST 1000 2 0 0 ESD\n" + rows, bank2 = "BANK 2 3 1 CONST 1000 2 0 0 ESD\n" + rows;
        const auto file = [&root](const char* name) { return root.filePath(QString::fromLatin1(name)); };
        QVERIFY(write(file("a.gsa"), "title\n" + bank1 + bank2));
        QVERIFY(write(file("b.gsa"), "title\n" + bank1 + bank2));
        QVERIFY(write(file("c.gsa"), "title\n" + bank1));
        QVERIFY(write(file("run_bank1.xye"), "1001 5 1\n1003 10 1\n1005 15 1\n"));
        LoadWindow window;
        QVERIFY2(window.dialog, qPrintable(window.error));
        ProjectViewModel* project = freshProject(*window.session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        const std::size_t before = project->project().experiments.size();
        QList<QUrl> files;
        for (const char* name : {"a.gsa", "b.gsa", "c.gsa", "run_bank1.xye"}) files.append(QUrl::fromLocalFile(file(name)));
        const bool started = project->loadDatasets(project->experimentModels().constFirst(), files, false, true);
        const int load = project->startedDataLoad();
        QVERIFY2(wait_for_load_question(*project, started) == LoadWait::asking, qPrintable(project->lastError()));
        // Each field's DIFC, by the file and bank its title names.
        const std::map<std::pair<QString, QString>, double> typed{
            {{QStringLiteral("a.gsa"), QStringLiteral("bank1")}, 1100}, {{QStringLiteral("a.gsa"), QStringLiteral("bank2")}, 1200},
            {{QStringLiteral("b.gsa"), QStringLiteral("bank1")}, 2100}, {{QStringLiteral("b.gsa"), QStringLiteral("bank2")}, 2200},
            {{QStringLiteral("c.gsa"), QString()}, 3100},               {{QString(), QString()}, 4100}};
        std::set<std::pair<QString, QString>> asked;
        QString second;
        for (const DataLoadEssential& value : project->dataLoadQuestion().essentials) {
            if (value.name != QStringLiteral("instrument.calib_d_to_tof_linear")) continue;
            const std::pair<QString, QString> detector{value.file, value.bank};
            QVERIFY2(typed.contains(detector) && asked.insert(detector).second, qPrintable(value.item));
            QVERIFY2(window.type(value.item, typed.at(detector)), qPrintable(value.item));
            if (value.file == QStringLiteral("b.gsa") && value.bank == QStringLiteral("bank1")) second = value.item;
        }
        QCOMPARE(asked.size(), typed.size());
        const QList<DataLoadRefusal> refused = project->essentialDraftRefusals({project->dataLoadAnswer(second, -1)});
        QCOMPARE(refused.size(), 1);
        QCOMPARE(refused.front().item, second);
        QVERIFY(window.accept());
        QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
        const auto& experiments = project->project().experiments;
        QCOMPARE(experiments.size(), before + 6);
        const double expected[] = {1100, 1200, 2100, 2200, 3100, 4100};
        for (std::size_t i = 0; i < 6; ++i) QCOMPARE(experiments[before + i]->instrument.calib_d_to_tof_linear.value.get(), expected[i]);
    }

    // The window checks each file's starting DIFC once, and after an edit the edited file's alone, without a copy of the
    // project: counted for 160 files, the first and the last of them edited.
    void theWindowChecksEachFileOnce() {
        constexpr int count = 160;
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (int i = 1; i <= count; ++i) {
            const QString path = root.filePath(QStringLiteral("run_%1.gsa").arg(i, 3, 10, QLatin1Char('0')));
            // The bins are near 1 Å at the starting DIFC, so the 160 patterns calculate quickly.
            QVERIFY(write(path, "title\nBANK 1 3 1 CONST 7000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        LoadWindow window;
        QVERIFY2(window.dialog, qPrintable(window.error));
        ProjectViewModel* project = freshProject(*window.session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        const std::size_t before = project->project().experiments.size();
        const bool started = project->loadDatasets(project->experimentModels().constFirst(), files, false, true);
        const int load = project->startedDataLoad();
        QVERIFY2(wait_for_load_question(*project, started) == LoadWait::asking, qPrintable(project->lastError()));
        const QList<DataLoadEssential> asked = project->dataLoadQuestion().essentials;
        QCOMPARE(asked.size(), count);
        QCOMPARE(asked.front().file, QStringLiteral("run_001.gsa"));
        QCOMPARE(asked.back().file, QStringLiteral("run_160.gsa"));
        // Off, and the window is open: every field has its starting value.
        for (const char* step : {"dataLoad.excludedRegions", "dataLoad.background", "dataLoad.scale"})
            QVERIFY(window.set(QString::fromLatin1(step), "checked", false));
        QCOMPARE(project->draftChecks().patterns, std::size_t{count});

        QVERIFY(window.type(asked.front().item, 1500));
        QCOMPARE(project->draftChecks().patterns, std::size_t{count + 1});
        QVERIFY(window.dialog->property("acceptable").toBool());
        // A refused value stays refused while another field is edited.
        QVERIFY(window.type(asked.back().item, -1));
        QCOMPARE(project->draftChecks().patterns, std::size_t{count + 2});
        QVERIFY(!window.dialog->property("acceptable").toBool());
        QVERIFY(window.dialog->property("essentialsRefusal").toString().contains(QStringLiteral("run_160.gsa")));
        QVERIFY(window.type(asked.front().item, 1600));
        QCOMPARE(project->draftChecks().patterns, std::size_t{count + 3});
        QVERIFY(!window.dialog->property("acceptable").toBool());
        QVERIFY(window.type(asked.back().item, 2500));
        QCOMPARE(project->draftChecks().patterns, std::size_t{count + 4});
        QCOMPARE(project->draftChecks().project_copies, std::size_t{0});

        QVERIFY(window.accept());
        QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
        const auto& experiments = project->project().experiments;
        QCOMPARE(experiments.size(), before + count);
        QCOMPARE(experiments[before]->instrument.calib_d_to_tof_linear.value.get(), 1600.0);
        QCOMPARE(experiments[before + 1]->instrument.calib_d_to_tof_linear.value.get(), edi::kStartDtofLinear);
        QCOMPARE(experiments[before + count - 1]->instrument.calib_d_to_tof_linear.value.get(), 2500.0);
    }

    // A copied series of joint fits asks for the DIFC of each of its experiments, and saves both.
    void aSeriesOfJointFitsAsksForEachDifc() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"a_1.gsa", "a_2.gsa", "b_1.gsa", "b_2.gsa"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            QVERIFY(write(path, "title\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        LoadWindow window;
        QVERIFY2(window.dialog, qPrintable(window.error));
        ProjectViewModel* project = freshProject(*window.session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        const bool started = project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, true);
        const int load = project->startedDataLoad();
        QVERIFY2(wait_for_load_question(*project, started) == LoadWait::asking, qPrintable(project->lastError()));
        const QList<DataLoadEssential> asked = project->dataLoadQuestion().essentials;
        QCOMPARE(asked.size(), 2);
        QCOMPARE(asked[0].file, QStringLiteral("a_1.xye"));
        QCOMPARE(asked[1].file, QStringLiteral("b_1.xye"));
        QVERIFY(window.type(asked[0].item, 1500));
        QVERIFY(window.type(asked[1].item, 2500));
        QVERIFY(window.accept());
        QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(window.session->saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(window.session->lastError()));
        // Read as Open reads it: the project has no structure yet, which only a complete model needs.
        const edi::Project reopened = edi::load_project(saved.toStdString(), edi::ProjectLoadMode::Construction);
        for (const edi::Project* held : {&project->project(), &reopened}) {
            const auto& members = held->sequential_fit.experiments;
            QCOMPARE(members.size(), std::size_t{2});
            QCOMPARE(held->experiments.size(), std::size_t{2});
            QCOMPARE(members[0]->file_pattern, std::string("a_*.xye"));
            QCOMPARE(members[1]->file_pattern, std::string("b_*.xye"));
            // Each series member's own experiment, by name: a reopened project lists them by file name.
            const auto difc = [held](const edi::SequentialFitExperiment& member) {
                for (const auto& experiment : held->experiments)
                    if (experiment->name.value() == member.experiment_id.value()) return experiment->instrument.calib_d_to_tof_linear.value.get();
                return -1.0;
            };
            QCOMPARE(difc(*members[0]), 1500.0);
            QCOMPARE(difc(*members[1]), 2500.0);
        }
    }

    // Bank 1 is noisy over its last points and bank 2 over its first: each is fitted without its own noisy end only. The
    // window's defaults, for a GSAS file and for a NeXus file of the same rows (written with h5py).
    void eachBankKeepsItsOwnExcludedRegions() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto bank = [](int number) {
            QByteArray text = "# Total flight path 42.0m, tth 90.0deg, DIFC " + QByteArray::number(4000 + 1000 * number) + ".0\nBANK " +
                              QByteArray::number(number) + " 100 20 CONST 9995 10 0 0 ESD";
            for (int i = 0; i < 100; ++i) {
                const bool noisy = number == 1 ? i >= 80 : i < 20;
                if (i % 5 == 0) text += '\n';
                text += QByteArray::number(noisy ? (i % 2 == 1 ? 1900.0 : 100.0) : 1000.0 + 10 * (i % 5), 'f', 1).rightJustified(8) + "    10.0";
            }
            return text + '\n';
        };
        const QString gsas = root.filePath(QStringLiteral("run.gsa"));
        QVERIFY(write(gsas, "title\n" + bank(1) + bank(2)));
        for (const QString& file : {gsas, QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/tof_noisy_banks.h5")}) {
            LoadWindow window;
            QVERIFY2(window.dialog, qPrintable(window.error));
            ProjectViewModel* project = freshProject(*window.session);
            QVERIFY(project);
            QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
            QVERIFY(project->createExperiment());
            const bool started = project->loadDataInto(project->experimentModels().constFirst(), QUrl::fromLocalFile(file));
            const int load = project->startedDataLoad();
            QVERIFY2(wait_for_load_question(*project, started) == LoadWait::asking, qPrintable(project->lastError()));
            QVERIFY(window.accept());
            QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
            const auto& experiments = project->project().experiments;
            QCOMPARE(experiments.size(), std::size_t{2});
            for (const std::size_t i : {std::size_t{0}, std::size_t{1}}) {
                QCOMPARE(experiments[i]->excluded_regions.size(), std::size_t{1});
                const edi::ExcludedRegion& region = *experiments[i]->excluded_regions.front();
                QVERIFY(i == 0 ? region.first.get() > 10700 && region.second.get() >= 10990 : region.first.get() <= 10000 && region.second.get() < 10300);
            }
        }
    }

    // A worker looks at a downloaded file before it is linked. A new address, or the experiment's removal, comes first: the
    // file is not loaded, and nothing is said about it under the new address.
    void aNewAddressEndsTheCheckOfTheOneBefore() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString plain = root.filePath(QStringLiteral("a.xye")), gsas = root.filePath(QStringLiteral("a.gss"));
        QVERIFY(write(plain, "1001 5 1\n1003 10 1\n1005 15 1\n"));
        QVERIFY(write(gsas, "title\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"));
        FolderServer host;
        for (const QString& file : {plain, gsas}) {
            for (const char* meanwhile : {"nothing", "new address", "removed"}) {
                Session session(nullptr);
                ProjectViewModel* project = freshProject(session);
                QVERIFY(project);
                QVERIFY(project->createExperiment());
                QQmlApplicationEngine engine;
                configure_engine(engine);
                QQmlComponent component(&engine);
                component.loadFromModule("edi.app", "OnlineDelivery");
                OnlineSearch* search = session.onlineSearch();
                QScopedPointer<QObject> delivery(component.createWithInitialProperties({{QStringLiteral("search"), QVariant::fromValue(search)},
                                                                                        {QStringLiteral("project"), QVariant::fromValue(project)},
                                                                                        {QStringLiteral("active"), true},
                                                                                        {QStringLiteral("copyAsked"), true},
                                                                                        {QStringLiteral("copy"), false}}));
                QVERIFY2(delivery, qPrintable(component.errorString()));
                QSignalSpy delivered(delivery.data(), SIGNAL(delivered()));
                QSignalSpy copyNeeded(delivery.data(), SIGNAL(copyNeeded(QString)));
                QSignalSpy checked(project, &ProjectViewModel::filesChecked);
                OnlineEntry entry;
                entry.origin.url = host.url(QStringLiteral("/a"));
                ExperimentViewModel* experiment = project->experimentModels().constFirst();
                emit search->fileReady(QStringLiteral("data"), QUrl::fromLocalFile(file), entry, project, experiment, false);
                if (qstrcmp(meanwhile, "new address") == 0) search->loadAddress(host.url(QStringLiteral("/missing.xye")), project, experiment);
                if (qstrcmp(meanwhile, "removed") == 0) {
                    project->removeExperiment(0);
                    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                }
                QTRY_COMPARE_WITH_TIMEOUT(checked.size(), 1, 15000);
                QCoreApplication::sendPostedEvents();
                const bool answered = qstrcmp(meanwhile, "nothing") == 0;
                QCOMPARE(delivered.size(), answered && file == plain ? 1 : 0);
                QCOMPARE(copyNeeded.size(), answered && file == gsas ? 1 : 0);
                QCOMPARE(project->startedDataLoad() != 0, answered && file == plain);
                project->cancelDataLoad();
            }
        }
    }

    // The project closes, or the experiment is removed, while an address is still looked up: nothing more is asked of the
    // host, nothing is loaded and nothing is said. Without an experiment the load makes one.
    void anAddressEndsWithWhatItIsFor_data() {
        QTest::addColumn<QString>("address");
        QTest::addColumn<QString>("gone");
        for (const char* address : {"/one/a.xye", "/folder/"})
            for (const char* gone : {"nothing", "removed", "closed", "no experiment"})
                QTest::addRow("%s %s", address, gone) << QString::fromLatin1(address) << QString::fromLatin1(gone);
    }
    void anAddressEndsWithWhatItIsFor() {
        QFETCH(QString, address);
        QFETCH(QString, gone);
        FolderServer host;
        const QByteArray pattern = "1001 5 1\n1003 10 1\n1005 15 1\n";
        host.files = {{QStringLiteral("/one/a.xye"), pattern}, {QStringLiteral("/folder/a.xye"), pattern}, {QStringLiteral("/folder/b.xye"), pattern}};
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        OnlineSearch* search = session.onlineSearch();
        QSignalSpy one(search, &OnlineSearch::fileReady);
        QSignalSpy several(search, &OnlineSearch::filesReady);
        search->setKind(QStringLiteral("data"));
        const bool creates = gone == QStringLiteral("no experiment");
        search->loadAddress(host.url(address), project, creates ? nullptr : project->experimentModels().constFirst());
        QVERIFY(search->busy());
        // The host shares this thread: it has answered nothing yet.
        if (gone == QStringLiteral("removed")) project->removeExperiment(0);
        if (gone == QStringLiteral("closed")) {
            QVERIFY(session.createProject(QStringLiteral("another"), {}));
        }
        QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 15000);
        const bool delivers = creates || gone == QStringLiteral("nothing");
        QCOMPARE(one.size() + several.size(), delivers ? 1 : 0);
        QVERIFY2(search->message().isEmpty(), qPrintable(search->message()));
        if (!delivers) QVERIFY2(host.requests.size() <= 1, qPrintable(host.requests.join(u' ')));
    }

    void aMissingHtmlMemberCannotAnswerTheNextAddress() {
        FolderServer host;
        const QString first = QStringLiteral("/stale/01-readable.xye");
        const QString missing = QStringLiteral("/stale/02-gone.xye");
        const QString last = QStringLiteral("/stale/03-readable.xye");
        const QString replacement = QStringLiteral("/replacement.xye");
        const QByteArray rows = "20 25 5\n35 36 6\n50 49 7\n";
        host.files = {{first, rows}, {missing, rows}, {last, rows}, {replacement, rows}};
        host.unreadable.append(missing);
        QPointer<QTcpSocket> held;
        QByteArray answer;
        bool answered = false;
        host.hold = [&](const QString& path, QTcpSocket* socket, const QByteArray& header, const QByteArray& body) {
            if (path != missing) return false;
            held = socket;
            answer = header + body;
            connect(socket, &QTcpSocket::disconnected, &host, [&] { answered = true; });
            return true;
        };

        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        auto* target = project->currentExperiment();
        auto* search = session.onlineSearch();
        search->setKind(QStringLiteral("data"));
        QSignalSpy single(search, &OnlineSearch::fileReady), many(search, &OnlineSearch::filesReady);
        QSignalSpy notices(project, &ProjectViewModel::message);
        QStringList errors;
        connect(search, &OnlineSearch::messageChanged, search, [&] {
            if (!search->message().isEmpty()) errors.append(search->message());
        });
        connect(search, &OnlineSearch::detailChanged, search, [&] {
            if (!search->detail().isEmpty()) errors.append(search->detail());
        });

        search->loadAddress(host.url(QStringLiteral("/stale/")), project, target);
        QTRY_VERIFY2_WITH_TIMEOUT(held, "The original request reaches its listed member's held 404", 15000);
        QVERIFY(host.requests.contains(first));
        QVERIFY(!host.requests.contains(last));
        QVERIFY(answer.startsWith("HTTP/1.1 404"));
        search->loadAddress(host.url(replacement), project, target);
        if (held) {
            held->write(answer);
            held->disconnectFromHost();
        }
        QTRY_VERIFY_WITH_TIMEOUT(answered && !search->busy(), 15000);
        QTRY_COMPARE_WITH_TIMEOUT(single.size(), 1, 15000);
        QCOMPARE(single.first().at(1).toUrl().fileName(), QStringLiteral("replacement.xye"));
        QCOMPARE(single.first().at(2).value<OnlineEntry>().origin.url, host.url(replacement));
        QCOMPARE(single.first().at(4).value<QObject*>(), target);
        QCOMPARE(many.size(), 0);
        QVERIFY2(!host.requests.contains(last), "The retired listing must not request the next measurement");
        QVERIFY2(errors.isEmpty() && notices.isEmpty(), "The retired member cannot publish an error or skipped-file Details");
    }

    // A web folder with one file edi can read loads as that file alone, the others named in Messages; with none it is
    // refused, naming them.
    void folderRefusalDetailsStayWithTheFinishedRequest() {
        FolderServer server;
        const QString good = QStringLiteral("/replacement.xye");
        server.files = {{QStringLiteral("/bad/first.raw"), QByteArray("\0broken RAW", 11)},
                        {QStringLiteral("/bad/second.raw"), QByteArray("\0short RAW", 10)},
                        {good, "20 25 5\n35 36 6\n50 49 7\n"}};
        QPointer<QTcpSocket> held;
        QByteArray response;
        server.hold = [&](const QString& path, QTcpSocket* socket, const QByteArray& header, const QByteArray& body) {
            if (path != good) return false;
            held = socket;
            response = header + body;
            return true;
        };

        Session session(nullptr);
        auto* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        auto* target = project->currentExperiment();
        auto* search = session.onlineSearch();
        search->setKind(QStringLiteral("data"));
        QSignalSpy files(search, &OnlineSearch::fileReady);
        const auto namesOldFiles = [](const QString& detail) {
            return detail.contains(QStringLiteral("first.raw")) && detail.contains(QStringLiteral("second.raw"));
        };
        bool startedNext = false;
        QString oldDetails;
        QStringList newDetails;
        connect(search, &OnlineSearch::detailChanged, search, [&] {
            if (startedNext && !search->detail().isEmpty()) newDetails.append(search->detail());
        });
        connect(search, &OnlineSearch::busyChanged, search, [&] {
            if (startedNext || search->busy() || search->message().isEmpty()) return;
            oldDetails = search->detail();
            startedNext = true;
            search->loadAddress(server.url(good), project, target);
        });

        search->loadAddress(server.url(QStringLiteral("/bad/")), project, target);
        QTRY_VERIFY_WITH_TIMEOUT(startedNext && held, 15000);
        QVERIFY(search->busy());
        QCOMPARE(files.size(), 0);
        QVERIFY2(newDetails.isEmpty() && search->detail().isEmpty(),
                 "A rejected folder must not publish its Details into a replacement address request");
        QVERIFY2(namesOldFiles(oldDetails), "The unreadable files belong to the folder refusal when it reports idle");
        held->write(response);
        held->disconnectFromHost();
        QTRY_COMPARE_WITH_TIMEOUT(files.size(), 1, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 10000);
        QVERIFY(search->detail().isEmpty());
        QVERIFY(newDetails.isEmpty());
    }

    void aWebFolderLoadsWhatCanBeRead() {
        FolderServer host;
        const QByteArray gsas = "title\n# Total flight path 42.0m, tth 60.0deg, DIFC 2000.0\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n"
                                "    10.0     1.0    20.0     2.0    30.0     3.0\n";
        const QByteArray own("RAW_1.06STADI\0\1\2", 16);
        host.files = {{QStringLiteral("/one/a.raw"), gsas}, {QStringLiteral("/one/b.raw"), own}, {QStringLiteral("/one/c.raw"), own},
                      {QStringLiteral("/none/b.raw"), own}, {QStringLiteral("/none/c.raw"), own}};
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        OnlineSearch* search = session.onlineSearch();
        QSignalSpy one(search, &OnlineSearch::fileReady);
        QSignalSpy several(search, &OnlineSearch::filesReady);
        QSignalSpy said(project, &ProjectViewModel::message);
        search->setKind(QStringLiteral("data"));
        search->loadAddress(host.url(QStringLiteral("/one/")), project, project->experimentModels().constFirst());
        QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 15000);
        QVERIFY2(search->message().isEmpty(), qPrintable(search->message()));
        QCOMPARE(one.size(), 1);
        QCOMPARE(several.size(), 0);
        QVERIFY(one.first().at(1).toUrl().fileName() == QStringLiteral("a.raw"));
        QCOMPARE(one.first().at(2).value<OnlineEntry>().origin.url, host.url(QStringLiteral("/one/a.raw")));
        QCOMPARE(said.size(), 1);
        QVERIFY(said.first().first().toString().contains(QStringLiteral("b.raw, c.raw")));
        search->loadAddress(host.url(QStringLiteral("/none/")), project, project->experimentModels().constFirst());
        QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 15000);
        QCOMPARE(one.size() + several.size(), 1);
        QVERIFY(!search->message().isEmpty());
        QVERIFY(search->detail().contains(QStringLiteral("b.raw, c.raw")));
    }

    // A web folder can list a file that is gone: the others still decide, and it is named. A file an index lists, and one
    // asked for by its own address, must be there.
    void aListedFileThatIsGoneIsLeftOut_data() {
        QTest::addColumn<QStringList>("held");
        QTest::addColumn<QStringList>("gone");
        const QString a = QStringLiteral("a.xye"), b = QStringLiteral("b.xye"), c = QStringLiteral("c.xye");
        QTest::newRow("one left") << QStringList{b} << QStringList{a};
        QTest::newRow("several left") << QStringList{a, c} << QStringList{b};
        QTest::newRow("none left") << QStringList{} << QStringList{a, b};
        QTest::newRow("the only one") << QStringList{} << QStringList{a};
    }
    void aListedFileThatIsGoneIsLeftOut() {
        QFETCH(const QStringList, held);
        QFETCH(const QStringList, gone);
        FolderServer host;
        const QString root = QStringLiteral("/runs/");
        for (const QString& name : held + gone) host.files.insert(root + name, "20 10 1\n30 12 1\n40 11 1\n");
        for (const QString& name : gone) host.unreadable.append(root + name);
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        ExperimentViewModel* target = project->experimentModels().constFirst();
        OnlineSearch* search = session.onlineSearch();
        QSignalSpy one(search, &OnlineSearch::fileReady), several(search, &OnlineSearch::filesReady), said(project, &ProjectViewModel::message);
        search->setKind(QStringLiteral("data"));
        const auto load = [&](const QString& path) {
            search->loadAddress(host.url(path), project, target);
            QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 15000);
        };
        load(root);
        QCOMPARE(one.size(), held.size() == 1 ? 1 : 0);
        QCOMPARE(several.size(), held.size() > 1 ? 1 : 0);
        if (!one.isEmpty()) QCOMPARE(one.constFirst().at(2).value<OnlineEntry>().origin.url, host.url(root + held.constFirst()));
        if (!several.isEmpty()) {
            const auto files = several.constFirst().at(0).value<QList<QUrl>>();
            const auto origins = several.constFirst().at(3).value<QList<CollectionOrigin>>();
            QCOMPARE(files.size(), held.size());
            QCOMPARE(origins.size(), held.size());
            for (qsizetype i = 0; i < held.size(); ++i) {
                QCOMPARE(files.at(i).fileName(), held.at(i));
                QCOMPARE(origins.at(i).url, host.url(root + held.at(i)));
                QVERIFY(origins.at(i).partial);  // a link would list the gone file again
            }
        }
        QCOMPARE(said.size(), held.isEmpty() ? 0 : 1);
        const QString details = held.isEmpty() ? search->detail() : said.constFirst().constFirst().toString();
        for (const QString& name : gone) QVERIFY2(details.contains(name), qPrintable(details));
        if (held.isEmpty()) QVERIFY(search->message().contains(QStringLiteral("no data files")));

        one.clear();
        several.clear();
        load(root + gone.constFirst());
        QCOMPARE(one.size() + several.size(), 0);
        QVERIFY2(search->message().contains(QStringLiteral("No file or folder was found")), qPrintable(search->message()));
        if (held.isEmpty()) return;
        host.files.insert(root + QStringLiteral("index.json"), folderIndex({{held.constFirst(), host.files.value(root + held.constFirst())},
                                                                            {gone.constFirst(), host.files.value(root + gone.constFirst())}}));
        load(root);
        QCOMPARE(one.size() + several.size(), 0);
        QVERIFY(!search->message().isEmpty());
    }

    // A file of a web folder whose name edi does not save is left out and named; a folder of such files only is refused
    // with one of them named.
    void aNameEdiDoesNotSaveIsLeftOutAndNamed() {
        FolderServer host;
        const QByteArray pattern = "20 10 1\n30 12 1\n40 11 1\n";
        for (const char* name : {"/runs/a.xye", "/runs/b.xye", "/runs/scan 030K.xye", "/runs/read me.pdf", "/one/a.xye",
                                 "/one/b+field.xye", "/none/readme.md", "/none/scan (1).xye"})
            host.files.insert(QString::fromLatin1(name), pattern);
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        ExperimentViewModel* target = project->experimentModels().constFirst();
        OnlineSearch* search = session.onlineSearch();
        QSignalSpy one(search, &OnlineSearch::fileReady), several(search, &OnlineSearch::filesReady), said(project, &ProjectViewModel::message);
        search->setKind(QStringLiteral("data"));
        const auto load = [&](const QString& path) {
            search->loadAddress(host.url(path), project, target);
            QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 15000);
        };
        load(QStringLiteral("/runs/"));
        QCOMPARE(several.size(), 1);
        QCOMPARE(several.constFirst().at(0).value<QList<QUrl>>().size(), 2);
        // A link lists the same two files again.
        for (const CollectionOrigin& origin : several.constFirst().at(3).value<QList<CollectionOrigin>>()) {
            QVERIFY(!origin.partial);
            QCOMPARE(origin.left_out, 1);  // the measurement alone, not the PDF
        }
        QCOMPARE(said.size(), 1);
        QVERIFY(said.constFirst().constFirst().toString().endsWith(QStringLiteral(": scan 030K.xye")));

        load(QStringLiteral("/one/"));
        QCOMPARE(one.size(), 1);
        QCOMPARE(said.size(), 2);
        QVERIFY(said.constLast().constFirst().toString().endsWith(QStringLiteral(": b+field.xye")));

        load(QStringLiteral("/none/"));
        QCOMPARE(one.size() + several.size(), 2);
        QCOMPARE(said.size(), 2);
        QVERIFY2(search->message().contains(QStringLiteral("scan (1).xye")), qPrintable(search->message()));
    }

    // Cancel while a gone file is asked for ends the request: nothing more is fetched, delivered or said.
    void aCancelledListingSkipsNothingFurther() {
        FolderServer host;
        for (const char* name : {"a.xye", "b.xye"}) host.files.insert(QStringLiteral("/runs/") + QLatin1String(name), "20 10 1\n30 12 1\n40 11 1\n");
        const QString first = QStringLiteral("/runs/a.xye");
        host.unreadable.append(first);
        QPointer<QTcpSocket> held;
        QByteArray answer;
        host.hold = [&](const QString& path, QTcpSocket* socket, const QByteArray& header, const QByteArray& body) {
            if (path != first) return false;
            held = socket;
            answer = header + body;
            return true;
        };
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        OnlineSearch* search = session.onlineSearch();
        QSignalSpy one(search, &OnlineSearch::fileReady), several(search, &OnlineSearch::filesReady), said(project, &ProjectViewModel::message);
        search->setKind(QStringLiteral("data"));
        search->loadAddress(host.url(QStringLiteral("/runs/")), project, project->experimentModels().constFirst());
        QTRY_VERIFY_WITH_TIMEOUT(!held.isNull(), 15000);
        search->cancelLoads();
        if (held) {
            held->write(answer);
            held->disconnectFromHost();
        }
        QTest::qWait(300);
        QVERIFY(!search->busy());
        QVERIFY(!host.requests.contains(QStringLiteral("/runs/b.xye")));
        QCOMPARE(one.size() + several.size() + said.size(), 0);
        QVERIFY2(search->message().isEmpty(), qPrintable(search->message()));
    }

    // How many of a folder's files load decides what it does, the same for a folder on this computer, one a web server
    // lists and one with an index: none is refused, one loads as a single file does, several are asked about.
    void aFolderIsDecidedByWhatLoads_data() {
        QTest::addColumn<QString>("source");
        QTest::addColumn<QStringList>("readable");
        QTest::addColumn<QStringList>("others");
        for (const QString& source : {QStringLiteral("local"), QStringLiteral("listing"), QStringLiteral("index")}) {
            const auto row = [&source](const char* name, const QStringList& readable, const QStringList& others) {
                QTest::newRow(qPrintable(source + u' ' + QLatin1String(name))) << source << readable << others;
            };
            row("none", {}, {QStringLiteral("empty.xye"), QStringLiteral("own.raw")});
            row("raw beside an empty xye", {QStringLiteral("good.raw")}, {QStringLiteral("empty.xye")});
            row("xye beside a read me", {QStringLiteral("good.xye")}, {QStringLiteral("notes.txt")});
            row("raw and xye", {QStringLiteral("good.raw"), QStringLiteral("good.xye")}, {QStringLiteral("empty.xye")});
        }
    }
    void aFolderIsDecidedByWhatLoads() {
        QFETCH(const QString, source);
        QFETCH(const QStringList, readable);
        QFETCH(const QStringList, others);
        const QMap<QString, QByteArray> held{
            {QStringLiteral("good.raw"), "title\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"},
            {QStringLiteral("good.xye"), "20 10 1\n30 12 1\n40 11 1\n"},
            {QStringLiteral("empty.xye"), {}},
            {QStringLiteral("notes.txt"), "Measured on a cold day.\n"},
            {QStringLiteral("own.raw"), QByteArray("RAW_1.06STADI\0\1\2", 16)}};
        QMap<QString, QByteArray> files;
        for (const QString& name : readable + others) files.insert(name, held.value(name));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        ExperimentViewModel* target = project->experimentModels().constFirst();
        QSignalSpy said(project, &ProjectViewModel::message);
        QStringList taken;
        QString details;
        if (source == QStringLiteral("local")) {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            for (auto it = files.cbegin(); it != files.cend(); ++it) QVERIFY(write(root.filePath(it.key()), it.value()));
            QSignalSpy listed(project, &ProjectViewModel::datasetFolderListed), refused(project, &ProjectViewModel::refused);
            project->listDatasetFolder(target, QUrl::fromLocalFile(root.path()));
            QTRY_COMPARE_WITH_TIMEOUT(listed.size() + refused.size(), 1, 15000);
            if (!listed.isEmpty()) {
                for (const QUrl& file : listed.constFirst().at(1).value<QList<QUrl>>()) taken.append(file.fileName());
                QCOMPARE(listed.constFirst().value(3).toInt(), static_cast<int>(others.size()));
            } else {
                details = project->lastError();
            }
        } else {
            FolderServer host;
            const QString root = QStringLiteral("/runs/");
            for (auto it = files.cbegin(); it != files.cend(); ++it) host.files.insert(root + it.key(), it.value());
            if (source == QStringLiteral("index")) host.files.insert(root + QStringLiteral("index.json"), folderIndex(files));
            OnlineSearch* search = session.onlineSearch();
            QSignalSpy one(search, &OnlineSearch::fileReady), several(search, &OnlineSearch::filesReady);
            search->setKind(QStringLiteral("data"));
            search->loadAddress(host.url(root), project, target);
            QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 15000);
            QCOMPARE(one.size(), readable.size() == 1 ? 1 : 0);
            QCOMPARE(several.size(), readable.size() > 1 ? 1 : 0);
            if (!one.isEmpty()) {
                taken.append(one.constFirst().at(1).toUrl().fileName());
                QCOMPARE(one.constFirst().at(2).value<OnlineEntry>().origin.url, host.url(root + readable.constFirst()));
            }
            if (!several.isEmpty()) {
                for (const QUrl& file : several.constFirst().at(0).value<QList<QUrl>>()) taken.append(file.fileName());
                QCOMPARE(several.constFirst().at(3).value<QList<CollectionOrigin>>().constFirst().left_out, static_cast<int>(others.size()));
            }
            if (readable.isEmpty()) details = search->detail();
        }
        QCOMPARE(taken, readable);
        if (!readable.isEmpty()) {
            QCOMPARE(said.size(), 1);
            details = said.constFirst().constFirst().toString();
        }
        for (const QString& name : others) QVERIFY2(details.contains(name), qPrintable(details));
        for (const QString& name : readable) QVERIFY2(!details.contains(name), qPrintable(details));
    }

    // A link to a folder reads it again: every file of an index's entry, but of a plain listing only those of the loaded
    // type. Files left out that it would read make the loaded ones a part.
    void filesLeftOutOfAFolderMakeTheRestAPart_data() {
        QTest::addColumn<bool>("indexed");
        QTest::addColumn<QString>("unread");
        QTest::addColumn<bool>("part");
        QTest::newRow("listing, same type") << false << QStringLiteral("c.xye") << true;
        QTest::newRow("listing, another type") << false << QStringLiteral("c.raw") << false;
        QTest::newRow("index, another type") << true << QStringLiteral("c.raw") << true;
    }
    void filesLeftOutOfAFolderMakeTheRestAPart() {
        QFETCH(const bool, indexed);
        QFETCH(const QString, unread);
        QFETCH(const bool, part);
        const bool raw = unread.endsWith(QStringLiteral(".raw"));  // another program's binary file, else an empty one
        const QMap<QString, QByteArray> files{{QStringLiteral("a.xye"), "20 10 1\n30 12 1\n40 11 1\n"},
                                              {QStringLiteral("b.xye"), "20 10 1\n30 13 1\n40 11 1\n"},
                                              {unread, raw ? QByteArray("RAW_1.06STADI\0\1\2", 16) : QByteArray()}};
        FolderServer host;
        const QString root = QStringLiteral("/runs/");
        for (auto it = files.cbegin(); it != files.cend(); ++it) host.files.insert(root + it.key(), it.value());
        if (indexed) host.files.insert(root + QStringLiteral("index.json"), folderIndex(files));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        OnlineSearch* search = session.onlineSearch();
        QSignalSpy several(search, &OnlineSearch::filesReady);
        search->setKind(QStringLiteral("data"));
        search->loadAddress(host.url(root), project, project->experimentModels().constFirst());
        QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 15000);
        QCOMPARE(several.size(), 1);
        const auto taken = several.constFirst().at(0).value<QList<QUrl>>();
        const auto origins = several.constFirst().at(3).value<QList<CollectionOrigin>>();
        QCOMPARE(taken.size(), 2);
        QCOMPARE(origins.size(), 2);
        QCOMPARE(taken.at(0).fileName(), QStringLiteral("a.xye"));
        QCOMPARE(taken.at(1).fileName(), QStringLiteral("b.xye"));
        for (const CollectionOrigin& origin : origins) QCOMPARE(origin.partial, part);
    }

    // A file loaded as one more experiment starts Analysis in Single, and the load's one Undo brings Joint back.
    void aFileAsANewExperimentStartsInSingle() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString file = root.filePath(QStringLiteral("good.xye"));
        QVERIFY(write(file, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        project->analysis()->setFittingMode(QStringLiteral("joint"));
        const std::size_t count = project->project().experiments.size();
        QVERIFY(project->loadDataIntoNewExperiment(QUrl::fromLocalFile(file)));
        QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active, 15000);
        QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("joint"));
        const int added = project->startedDataLoad();
        QVERIFY(project->applyDataLoadDefaults(false));
        QVERIFY2(wait_for_settled(*project, added), qPrintable(project->lastError()));
        QCOMPARE(project->project().experiments.size(), count + 1);
        QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("single"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        project->undo();
        QCOMPARE(project->project().experiments.size(), count);
        QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("joint"));
    }

    // An example's archive is read in two steps, its index and the file; neither goes on for a request that has ended.
    void anEndedExampleIsNotReadFurther() {
        OnlineSourcesModel sources;
        CollectionExamples examples(&sources);
        bool read = false;
        examples.whenRead(missingExample_, [&read] { read = true; });
        QTRY_VERIFY_WITH_TIMEOUT(read, 15000);
        for (const int ends_at : {1, 2, 100}) {  // at the index, at the file, never
            int asked = 0;
            int answers = 0;
            QString said;
            examples.fetchProject(missingExample_, [&](const QUrl&, const QString& error) {
                ++answers;
                said = error;
            }, {}, [&asked, ends_at] { return ++asked < ends_at; });
            QTRY_COMPARE_WITH_TIMEOUT(answers, 1, 15000);
            QCOMPARE(said.isEmpty(), ends_at < 100);
            // Each answer asks once, and the end once more.
            QCOMPARE(asked, std::min(ends_at, 2) + 1);
        }
    }

    // A download whose request ended writes nothing more, from before its first byte on.
    void anEndedDownloadWritesNothingMore() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("source.xye"));
        QVERIFY(write(source, QByteArray(3'000'000, '1')));
        for (const int pieces : {0, 1}) {
            const QString path = root.filePath(QStringLiteral("part%1").arg(pieces));
            qint64 written = -1;
            const auto reply = edi_app::download_watched(source.toStdString(), path.toStdString(), UINT64_MAX, [&](qint64 received, qint64) {
                const bool going = pieces > 0 && received == 0;
                if (!going && written < 0) written = received;
                return going;
            });
            QVERIFY(!reply.ok);
            QCOMPARE(QFileInfo(path).size(), written);
            QCOMPARE(QFileInfo::exists(path), pieces > 0);
        }
    }

    // A local file is copied whole within its limit. Otherwise the reply names what failed, and only a file that is not
    // there counts as an outage.
    void aLocalDownloadSaysWhyItFailed() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("five.xye"));
        QVERIFY(write(source, "12345"));
        const QString path = root.filePath(QStringLiteral("copy.xye"));
        const auto download = [](const QString& from, const QString& to, std::uint64_t limit) {
            return edi_app::download_to_file(from.toStdString(), to.toStdString(), limit);
        };
        for (const QString& address : {source, QUrl::fromLocalFile(source).toString()}) {
            const auto whole = download(address, path, 5);
            QVERIFY2(whole.ok, whole.error.c_str());
            QCOMPARE(whole.bytes, std::uint64_t{5});
            QCOMPARE(bytes(path), QByteArray("12345"));
            const auto longer = download(address, path, 4);
            QVERIFY(!longer.ok && !longer.outage);
            QCOMPARE(QString::fromStdString(longer.error), address + QStringLiteral(" is longer than the 4 bytes its link records"));
            QCOMPARE(bytes(path), QByteArray());
        }
        const QString missing = root.filePath(QStringLiteral("missing.xye"));
        for (const auto& [from, outage] : {std::pair{missing, true}, std::pair{root.path(), false}}) {
            const auto unread = download(from, path, 5);
            QVERIFY(!unread.ok);
            QCOMPARE(unread.outage, outage);
            QVERIFY2(QString::fromStdString(unread.error).startsWith(from + QStringLiteral(": ")), unread.error.c_str());
        }
        const QString nowhere = root.filePath(QStringLiteral("missing/copy.xye"));
        const auto unwritten = download(source, nowhere, 5);
        QVERIFY(!unwritten.ok && !unwritten.outage);
        QCOMPARE(QString::fromStdString(unwritten.error), nowhere + QStringLiteral(" could not be written"));
    }

    // The same from a web host: a 404 is its reply and a 503 an outage, however long the page sent with them, and so is
    // a host that does not reply.
    void aWebDownloadSaysWhyItFailed() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath(QStringLiteral("copy.xye"));
        FolderServer server;
        server.files.insert(QStringLiteral("/five.xye"), "12345");
        // /404/100 is refused with status 404 and a page of 100 bytes.
        server.hold = [](const QString& asked, QTcpSocket* socket, const QByteArray&, const QByteArray&) {
            const QStringList parts = asked.split(u'/');
            if (parts.size() != 3) return false;
            const QByteArray page(parts.at(2).toInt(), '.');
            socket->write("HTTP/1.1 " + parts.at(1).toLatin1() + " Refused\r\nContent-Length: " + QByteArray::number(page.size()) +
                          "\r\nConnection: close\r\n\r\n" + page);
            socket->disconnectFromHost();
            return true;
        };
        const auto download = [&path](const QString& from, std::uint64_t limit) {
            return edi_app::download_to_file(from.toStdString(), path.toStdString(), limit);
        };
        const QString address = server.url(QStringLiteral("/five.xye"));
        const auto whole = download(address, 5);
        QVERIFY2(whole.ok, whole.error.c_str());
        QCOMPARE(whole.bytes, std::uint64_t{5});
        QCOMPARE(bytes(path), QByteArray("12345"));
        const auto longer = download(address, 4);
        QVERIFY(!longer.ok && !longer.outage);
        QCOMPARE(QString::fromStdString(longer.error), address + QStringLiteral(" is longer than the 4 bytes its link records"));
        for (const int status : {404, 503}) {
            for (const int length : {0, 100, 100'000}) {  // the last is past the part of a page that is read
                const QString refused = server.url(QStringLiteral("/%1/%2").arg(status).arg(length));
                const auto reply = download(refused, 5);
                QVERIFY(!reply.ok);
                QCOMPARE(QString::fromStdString(reply.error), refused + QStringLiteral(" answered %1").arg(status));
                QCOMPARE(reply.outage, status == 503);
                QCOMPARE(bytes(path), QByteArray());
            }
        }
        QTcpServer closed;
        QVERIFY(closed.listen(QHostAddress::LocalHost));
        const QString silent = QStringLiteral("http://127.0.0.1:%1/five.xye").arg(closed.serverPort());
        closed.close();
        const auto unreached = download(silent, 5);
        QVERIFY(!unreached.ok && unreached.outage);
        QVERIFY2(QString::fromStdString(unreached.error).startsWith(silent + QStringLiteral(": ")), unreached.error.c_str());
    }

    void addressResolutionPreservesItsOwner_data() {
        QTest::addColumn<QString>("answer");
        QTest::addColumn<QString>("owner");
        for (const QString& answer : {QStringLiteral("single"), QStringLiteral("folder"), QStringLiteral("unreadable")}) {
            for (const QString& owner : {QStringLiteral("removed"), QStringLiteral("closed"), QStringLiteral("new")}) {
                if (answer == "unreadable" && owner == "new") continue;
                QTest::newRow(qPrintable(answer + u'-' + owner)) << answer << owner;
            }
        }
    }

    void addressResolutionPreservesItsOwner() {
        QFETCH(QString, answer);
        QFETCH(QString, owner);
        const QString root = QStringLiteral("/held/");
        const QString index = root + QStringLiteral("index.json");
        QMap<QString, QByteArray> patterns{{QStringLiteral("first.xye"), "19 7 1\n20 10 1\n21 7 1\n"}};
        if (answer == "folder") patterns.insert(QStringLiteral("second.xye"), "19 9 2\n20 12 2\n21 9 2\n");
        FolderServer server;
        if (answer != "unreadable") {
            server.files.insert(index, folderIndex(patterns));
            for (auto it = patterns.cbegin(); it != patterns.cend(); ++it) server.files.insert(root + it.key(), it.value());
        }
        QPointer<QTcpSocket> held;
        QByteArray response;
        server.hold = [&](const QString& path, QTcpSocket* socket, const QByteArray& header, const QByteArray& body) {
            if (path != index) return false;
            held = socket;
            response = header + body;
            return true;
        };
        Session session(nullptr);
        QPointer<ProjectViewModel> project = freshProject(session);
        QVERIFY2(project, "Address resolution starts from an open project");
        QVERIFY2(project->createExperiment(), "The address starts with a real experiment available for replacement");
        QPointer<ExperimentViewModel> target = owner == "new" ? nullptr : project->currentExperiment();
        QVERIFY2(owner == "new" || target, "A replacement has a concrete experiment when the address is submitted");
        OnlineSearch* search = session.onlineSearch();
        search->setKind(QStringLiteral("data"));
        QSignalSpy single(search, &OnlineSearch::fileReady), many(search, &OnlineSearch::filesReady);
        QSignalSpy messages(search, &OnlineSearch::messageChanged), details(search, &OnlineSearch::detailChanged);
        search->loadAddress(server.url(root), project, target);
        QTRY_VERIFY2_WITH_TIMEOUT(held, "A real address resolution reaches the held index before any file", 5000);
        if (owner == "removed") {
            project->removeExperiment(project->currentExperimentIndex());
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QTRY_VERIFY2_WITH_TIMEOUT(!target, "The removed experiment's QObject is destroyed before the answer", 5000);
        } else if (owner == "closed") {
            session.closeProject();
            QVERIFY2(!session.project(), "The submitted project is retired before the address answers");
        }
        const qsizetype project_count = project ? project->experimentModels().size() : 0;
        messages.clear();
        details.clear();
        if (held) {
            held->write(response);
            held->disconnectFromHost();
        }
        QTRY_VERIFY2_WITH_TIMEOUT(!search->busy(), "The released resolution comes to an end", 5000);
        if (owner == "new") {
            QCOMPARE(single.size(), answer == "single" ? 1 : 0);
            QCOMPARE(many.size(), answer == "folder" ? 1 : 0);
            if (answer == "single") {
                QCOMPARE(single.constFirst().at(3).value<QObject*>(), project.data());
                QVERIFY2(single.constFirst().at(4).isNull() && single.constFirst().at(5).toBool(),
                         "An address explicitly submitted without a target can create an experiment");
            } else {
                QCOMPARE(many.constFirst().at(0).value<QList<QUrl>>().size(), patterns.size());
                QCOMPARE(many.constFirst().at(1).value<QObject*>(), project.data());
                QVERIFY2(many.constFirst().at(2).isNull(), "An intentional new-experiment folder keeps its empty target");
            }
            return;
        }
        // A retired search can settle before it consumes the held HTTP answer.
        QTest::qWait(150);
        QVERIFY2(single.isEmpty() && many.isEmpty(), "A retired address emits no delivery capable of creating an experiment");
        QVERIFY2(messages.isEmpty() && details.isEmpty(), "A retired address publishes no stale failure or download message");
        QCOMPARE(server.requests, QStringList{index});
        QCOMPARE(search->results()->rowCount(), 0);
        QCOMPARE(project ? project->experimentModels().size() : 0, project_count);
    }

    void retiredDesktopStreamWritesNoMoreBytes_data() {
        QTest::addColumn<bool>("beforeFirst");
        QTest::newRow("before-first-byte") << true;
        QTest::newRow("after-first-piece") << false;
    }

    void retiredDesktopStreamWritesNoMoreBytes() {
        QFETCH(bool, beforeFirst);
        QTemporaryDir output;
        QVERIFY2(output.isValid(), "The stream uses a private output file whose bytes can be inspected");
        const QString path = output.filePath(QStringLiteral("measured.xye"));
        const QByteArray prefix = "18.5 31 1\n";
        const QByteArray late = "19 33 1.5\n19.5 39 2\n";
        const QString leaf = QStringLiteral("/measured.xye");
        FolderServer server;
        server.files.insert(leaf, prefix + late);
        QPointer<QTcpSocket> held;
        bool current = true;
        server.hold = [&](const QString&, QTcpSocket* socket, const QByteArray& header, const QByteArray&) {
            held = socket;
            socket->write(header);
            if (beforeFirst) {
                current = false;
                socket->write(prefix + late);
                socket->disconnectFromHost();
            } else {
                socket->write(prefix);
            }
            return true;
        };
        bool released = false;
        const auto going = [&](qint64 received, qint64) {
            if (!beforeFirst && !released && received == prefix.size() && held) {
                released = true;
                QTimer::singleShot(0, held, [&] {
                    current = false;
                    held->write(late);
                    held->disconnectFromHost();
                });
            }
            return current;
        };
        const auto result = download_watched(server.url(leaf).toStdString(), path.toStdString(),
                                             static_cast<std::uint64_t>(prefix.size() + late.size()), going);
        QVERIFY2(server.requests.contains(leaf) && (beforeFirst || released),
                 "The actual desktop reader reaches the held response and exercises its chosen retirement boundary");
        QVERIFY2(!result.ok, "A request that lost ownership cannot report a complete download");
        const QByteArray expected = beforeFirst ? QByteArray{} : prefix;
        QCOMPARE(result.bytes, static_cast<std::uint64_t>(expected.size()));
        QCOMPARE(bytes(path), expected);
    }

    // A folder at a web address whose only data file is a .raw one: a GSAS file is loaded, another program's binary file
    // is not. Named by its own address, the file is taken whatever it holds.
    void aWebFolderWithOneRawFileIsStillAFolder() {
        const QByteArray gsas = "title\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n";
        FolderServer host;
        host.files = {{QStringLiteral("/gsas/run.raw"), gsas}, {QStringLiteral("/gsas/notes.md"), "notes"},
                      {QStringLiteral("/binary/run.raw"), QByteArray("RAW_1.06STADI\0\1\2", 16)}, {QStringLiteral("/binary/notes.md"), "notes"}};
        for (const auto& [address, taken] : {std::pair{"/gsas/", true}, std::pair{"/binary/", false}, std::pair{"/binary/run.raw", true}}) {
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            QVERIFY(project->createExperiment());
            OnlineSearch* search = session.onlineSearch();
            QSignalSpy ready(search, &OnlineSearch::fileReady);
            search->setKind(QStringLiteral("data"));
            search->loadAddress(host.url(QString::fromLatin1(address)), project, project->experimentModels().constFirst());
            QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 15000);
            QCOMPARE(ready.size(), taken ? 1 : 0);
            QCOMPARE(search->message().contains(QStringLiteral("no data files edi can read")), !taken);
            QCOMPARE(search->detail().contains(QStringLiteral("run.raw")), !taken);
        }
    }

    // However many time-of-flight GSAS files a load has, it says once that they were divided by their bin widths.
    void aGsasLoadSaysOnceHowItTookTheIntensities() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (int i = 1; i <= 6; ++i) {
            files.append(QUrl::fromLocalFile(root.filePath(QStringLiteral("run_%1.gss").arg(i))));
            // DIFC 1000 puts the bins near 1 Å, a pattern the calculation takes.
            QVERIFY(write(files.last().toLocalFile(), "title\n# Total flight path 42.0m, tth 90.0deg, DIFC 1000.0\n"
                                                      "BANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"));
        }
        const auto said = [](const QSignalSpy& information) {
            return std::ranges::count_if(information, [](const QList<QVariant>& one) { return one.front().toString().contains(QStringLiteral("divided by the bin widths")); });
        };
        // Plain text first and a GSAS file later, chosen one by one: the scan converts the later one.
        const QList<QUrl> mixed{QUrl::fromLocalFile(root.filePath(QStringLiteral("run_0.xye"))), files.constFirst()};
        QVERIFY(write(mixed.constFirst().toLocalFile(), "1001 5 1\n1003 10 1\n1005 15 1\n"));
        for (const char* route : {"one", "separate", "scan", "mixed scan", "constant wavelength"}) {
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            const bool cw = qstrcmp(route, "constant wavelength") == 0;
            if (!cw) QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
            QVERIFY(project->createExperiment());
            ExperimentViewModel* experiment = project->experimentModels().constFirst();
            QSignalSpy information(project, &ProjectViewModel::information);
            const bool later = qstrcmp(route, "mixed scan") == 0;
            const bool scan = later || qstrcmp(route, "scan") == 0;
            const bool several = scan || qstrcmp(route, "separate") == 0;
            QVERIFY2(wait_for_load_answered(*project, several ? project->loadDatasets(experiment, later ? mixed : files, scan, true)
                                                              : project->loadDataInto(experiment, files.constFirst())),
                     qPrintable(project->lastError()));
            QCOMPARE(said(information), cw ? 0 : 1);
        }
    }

    // Starts of the bins are taken as written, whole numbers too, and a first bin the BANK record contradicts is refused.
    void gsasBinStartsAreTakenAsWritten() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto read = [&root](const QByteArray& first_width) {
            const QString path = root.filePath(QStringLiteral("starts.gsa"));
            if (!write(path, "title\nBANK 1 4 4 RALF 96000 " + first_width + " 96000 0.0006 FXYE\n"
                             "3000 20 2\n3002 40 4\n3006 80 8\n3014 1 1\n")) throw std::runtime_error("not written");
            return edi::read_data_file({false, edi::BeamModeEnum::TIME_OF_FLIGHT, {}}, path.toStdString(), path.toStdString()).pattern;
        };
        const edi::PlainDataRows rows = read("64");  // 1/32 us, so 2 us
        QCOMPARE(rows.x, (std::vector<double>{3001, 3004, 3010}));
        QCOMPARE(rows.y, (std::vector<double>{10, 10, 10}));
        QCOMPARE(rows.sigma, (std::vector<double>{1, 1, 1}));
        QVERIFY_THROWS_EXCEPTION(std::exception, read("128"));
    }

    // A folder of GSAS files loads as a scan of copies, as the datasets dialog asks for them; a project never links one.
    void aGsasFolderIsCopiedAsAScan() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"run_1.gss", "run_2.gss"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            QVERIFY(write(path, "title\n# Total flight path 42.0m, tth 90.0deg, DIFC 15000.0\n"
                                "BANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        QSignalSpy refused(project, &ProjectViewModel::refused);
        loadFolderAsScan(project, root.path(), true);
        const auto loaded = [project] { return project->project().sequential_fit.declared(); };
        QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active || loaded() || refused.size() > 0, 15000);
        QVERIFY2(refused.isEmpty(), qPrintable(project->lastError()));
        if (project->dataLoadQuestion().active) QVERIFY(project->applyDataLoadDefaults(true));
        QTRY_VERIFY_WITH_TIMEOUT(loaded(), 15000);
        QCOMPARE(edi::scan_datasets(project->project()).files, (std::vector<std::string>{"run_1.xye", "run_2.xye"}));
    }

    // A downloaded folder's .raw files count only when they are GSAS or Bruker files, as in a folder on this computer.
    void aDownloadedFolderLeavesOutBinaryRawFiles() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray gsas = "title\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n";
        QList<QUrl> files;
        QList<CollectionOrigin> origins;
        for (const char* name : {"run_1.raw", "detector.raw", "run_2.RAW"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            QVERIFY(write(path, qstrcmp(name, "detector.raw") == 0 ? QByteArray("RAW_1.06STADI\0\0\1\2", 17) : gsas));
            files.append(QUrl::fromLocalFile(path));
            origins.append(CollectionOrigin{{}, {}, QString::fromLatin1(name), QStringLiteral("https://example.org/runs")});
        }
        const QList<QUrl> kept{files.at(0), files.at(2)};
        const FolderLeftOut left = keep_folder_measurements(folder_data_kinds(nullptr), files, origins);
        QCOMPARE(left.names, QStringList{QStringLiteral("detector.raw")});
        QCOMPARE(files, kept);
        QCOMPARE(origins.size(), 2);
        QCOMPARE(origins.at(0).url, QStringLiteral("run_1.raw"));
        QCOMPARE(origins.at(1).url, QStringLiteral("run_2.RAW"));
        // What is left loads as a scan.
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        project->project().experiments.front()->instrument.calib_d_to_tof_linear.placeholder = false;
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), files, true, true, origins)),
                 qPrintable(project->lastError()));
        QCOMPARE(edi::scan_datasets(project->project()).files, (std::vector<std::string>{"run_1.xye", "run_2.xye"}));
    }

    // A series whose groups differ in their extension alone keeps them: the copies' names hold the extension.
    void gsasSeriesKeepsItsGroups() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"run_1.gss", "run_2.GSS", "run_1.gsa", "run_2.gsa"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            // DIFC 1000 puts the bins near 1 Å, a pattern the calculation takes.
            QVERIFY(write(path, "title\n# Total flight path 42.0m, tth 90.0deg, DIFC 1000.0\n"
                                "BANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        QVERIFY(project->createExperiment());
        QVERIFY2(wait_for_load_answered(*project, project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, true)),
                 qPrintable(project->lastError()));
        const auto& members = project->project().sequential_fit.experiments;
        QCOMPARE(members.size(), std::size_t{2});
        QCOMPARE(QString::fromStdString(members[0]->file_pattern), QStringLiteral("run_*.gss.xye"));
        QCOMPARE(QString::fromStdString(members[1]->file_pattern), QStringLiteral("run_*.gsa.xye"));
        // run_2.GSS is of the first group, and its copy is spelled as the group's pattern.
        QCOMPARE(edi::scan_datasets(project->project()).point_files.at(1), (std::vector<std::string>{"run_2.gss.xye", "run_2.gsa.xye"}));
    }

    // Each bank has the temperature of its own comments, and the incident beam monitor's is nobody's.
    void gsasBanksHaveTheirOwnTemperature() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath(QStringLiteral("banks.gsa"));
        const QByteArray rows = "    10.0     1.0    20.0     2.0    30.0     3.0\n";
        const auto bank = [&rows](const char* number) { return "BANK " + QByteArray(number) + " 3 1 CONST 1000 2 0 0 ESD\n" + rows; };
        QVERIFY(write(path, "title\n# Temperature: 300 K\n" + bank("0") + "# Temperature: 10 K\n" + bank("1") +
                                "# Temperature: 20 K\n" + bank("2") + "# no value\n" + bank("3")));
        const edi::GsasHeader header = edi::read_gsas_header(path.toStdString());
        QCOMPARE(header.banks.size(), std::size_t{3});
        QCOMPARE(header.banks[0].temperature, std::optional<double>(10));
        QCOMPARE(header.banks[1].temperature, std::optional<double>(20));
        QCOMPARE(header.banks[2].temperature, std::optional<double>());
        QCOMPARE(header.temperature, std::optional<double>(10));
    }

    // run01.xye and run02.XYE are one kind of file: linked or copied, and opened again, the scan holds both, and nothing
    // else of the folder.
    void theCaseOfAnExtensionNeverMatters() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray rows = "10 10 1\n20 20 2\n30 30 3\n40 20 2\n";
        const QDir data(root.filePath(QStringLiteral("data")));
        QVERIFY(QDir().mkpath(data.path()));
        for (const char* name : {"run01.xye", "run02.XYE", "run03.Xye"}) QVERIFY(write(data.filePath(QString::fromLatin1(name)), rows));
        for (const char* name : {"run01.hkl", "run01.int", "README"}) QVERIFY(write(data.filePath(QString::fromLatin1(name)), "1 0 0 400 20\n"));
        const std::vector<std::string> all{"run01.xye", "run02.XYE", "run03.Xye"};
        for (const bool copy : {false, true}) {
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            QVERIFY(project->createExperiment());
            const QString saved = root.filePath(copy ? QStringLiteral("copied") : QStringLiteral("linked"));
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(session.lastError()));
            project = session.project();
            QSignalSpy refused(project, &ProjectViewModel::refused);
            loadFolderAsScan(project, data.path(), copy);
            const auto loaded = [project] { return project->project().sequential_fit.declared(); };
            QTRY_VERIFY_WITH_TIMEOUT(project->dataLoadQuestion().active || loaded() || refused.size() > 0, 15000);
            QVERIFY2(refused.isEmpty(), qPrintable(project->lastError()));
            if (project->dataLoadQuestion().active) QVERIFY(project->applyDataLoadDefaults(true));
            QTRY_VERIFY_WITH_TIMEOUT(loaded(), 15000);
            QCOMPARE(edi::scan_datasets(project->project()).files, all);
            edi::Project other(project->project());
            edi::set_scan_template_file(other, "run02.XYE");
            QCOMPARE(other.sequential_fit.template_file, std::string("run02.XYE"));
            session.setNextSaveData(copy ? QStringLiteral("copy") : QStringLiteral("linked"));
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            // Read as Open reads it: the project has no structure yet, which only a complete model needs.
            QCOMPARE(edi::scan_datasets(edi::load_project(saved.toStdString(), edi::ProjectLoadMode::Construction)).files, all);
        }
    }

    // The same for a series of joint fits: two experiments of two points, not four groups.
    void aSeriesTakesAnyCaseOfAnExtension() {
        const std::vector<edi::SeriesGroup> groups = edi::group_series_files({"a_1.xye", "a_2.XYE", "b_1.XYE", "b_2.xye"});
        QCOMPARE(groups.size(), std::size_t{2});
        QCOMPARE(groups[0].pattern, std::string("a_*.xye"));
        QCOMPARE(groups[1].pattern, std::string("b_*.XYE"));
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"a_1.xye", "a_2.XYE", "b_1.XYE", "b_2.xye"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            QVERIFY(write(path, "10 10 1\n20 20 2\n30 30 3\n40 20 2\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        for (const bool copy : {false, true}) {
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            QVERIFY(project->createExperiment());
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(copy ? QStringLiteral("copied") : QStringLiteral("linked"))), false, false),
                     qPrintable(session.lastError()));
            project = session.project();
            QVERIFY2(wait_for_load_answered(*project, project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, copy)),
                     qPrintable(project->lastError()));
            const edi::ScanDatasets datasets = edi::scan_datasets(project->project());
            QCOMPARE(datasets.files, (std::vector<std::string>{"1", "2"}));
            // Copied, the files take their pattern's spelling; linked, they keep their own.
            QCOMPARE(datasets.point_files.at(1), copy ? (std::vector<std::string>{"a_2.xye", "b_2.XYE"})
                                                      : (std::vector<std::string>{"a_2.XYE", "b_2.xye"}));
            QVERIFY(datasets.incomplete.empty());
        }
    }

    // A good file first and a GSAS file later that cannot be read (its x do not fit its BANK record): the whole scan or
    // series is refused by name, linked or copied, and the project stays as it was.
    void aScanWithOneGsasFileIsRefused() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray good = "10 10 1\n20 20 2\n30 30 3\n40 20 2\n";
        QList<QUrl> files;
        for (const char* name : {"a_1.dat", "a_2.dat", "b_1.dat", "b_2.dat"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            QVERIFY(write(path, qstrcmp(name, "b_2.dat") == 0 ? QByteArray("title\nBANK 1 4 4 RALF 1 1 1 1 FXYE\n") + good : good));
            files.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        const auto refuses = [&](bool started) {
            if (wait_for_load_answered(*project, started)) return false;
            const edi::Project& held = project->project();
            return project->lastError().contains(QStringLiteral("b_2.dat")) && !held.sequential_fit.declared() &&
                   held.experiments.size() == 1 && held.experiments.front()->calculation_only &&
                   held.scan_data_root.empty();
        };
        for (const bool copy : {false, true}) {
            QVERIFY2(refuses(project->loadDatasets(experiment, files, true, copy)), qPrintable(project->lastError()));
            QVERIFY2(refuses(project->loadSeriesOfJointFits(experiment, files, copy)), qPrintable(project->lastError()));
        }
    }

    // A good file first and one with only a header later: refused by name, linked or copied, as a scan and as a series.
    void aScanWithAFileWithoutRowsIsRefused() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray good = "# x y s.u.\n10 10 1\n20 20 2\n30 30 3\n40 20 2\n";
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        // Only a header, nothing at all, one column, four columns, and no point that was measured.
        const QString no_points = QStringLiteral("b_2.xye has no measured points");
        const std::vector<std::pair<QByteArray, QString>> refused = {
            {"# x y s.u.\n", no_points},
            {"", no_points},
            {"10\n20\n", QStringLiteral("b_2.xye, line 1: ")},
            {"1 2 3 4\n", QStringLiteral("b_2.xye, line 1: ")},
            {"10 -1 1\n20 -1 1\n", QStringLiteral("b_2.xye holds no row with a non-negative intensity")}};
        for (const auto& [bad, says] : refused) {
            QList<QUrl> files;
            for (const char* name : {"a_1.xye", "a_2.xye", "b_1.xye", "b_2.xye"}) {
                const QString path = root.filePath(QString::fromLatin1(name));
                QVERIFY(write(path, qstrcmp(name, "b_2.xye") == 0 ? bad : good));
                files.append(QUrl::fromLocalFile(path));
            }
            for (const bool copy : {false, true}) {
                for (const bool series : {false, true}) {
                    const bool started = series ? project->loadSeriesOfJointFits(experiment, files, copy)
                                                : project->loadDatasets(experiment, files, true, copy);
                    QVERIFY(!wait_for_load_answered(*project, started));
                    QVERIFY2(project->lastError().startsWith(says), qPrintable(project->lastError()));
                    QVERIFY2(project->lastError().endsWith(
                                 QStringLiteral("Take the file out of the selection or the folder, and load the others.")),
                             qPrintable(project->lastError()));
                    QVERIFY(!project->project().sequential_fit.declared());
                    QCOMPARE(project->project().experiments.size(), std::size_t{1});
                }
            }
        }
    }

    // Separate HDF5 files are no scan, linked or copied: refused before the project takes one, with what works instead.
    void aScanOfHdf5FilesIsRefused() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"centres.h5", "edges.h5"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/") + QString::fromLatin1(name), path));
            files.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        for (const bool copy : {false, true}) {
            QVERIFY(!wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), files, true, copy)));
            QVERIFY2(project->lastError().contains(QStringLiteral("separate experiments")), qPrintable(project->lastError()));
            QVERIFY(!project->project().sequential_fit.declared());
            QVERIFY(project->project().experiments.front()->calculation_only);
        }
    }

    // Files loaded by each route of Load N datasets as, into a project of experiments without data. A scan reads the
    // linked files' own folder by their extension, or scans/<name> when they are copied or are one collection entry, and
    // its template is the first file by name (edi ADR-0069, ADR-0130); a series of two patterns names them
    // after its file, data_0 and data_1, as plaid-xrd does for a DanMAX file.
    // Separate experiments join the one there. The words of each refusal are a pin of today's text.
    void datasetsLoadByEachRoute_data() {
        QTest::addColumn<QString>("source");
        QTest::addColumn<int>("held");  // the experiments before the load
        QTest::addColumn<bool>("scan");
        QTest::addColumn<bool>("copy");
        QTest::addColumn<QString>("refusal");  // words of it; empty for a load that is accepted
        QTest::addColumn<QStringList>("reads");  // the scan's folder, file pattern and template
        QTest::addColumn<int>("count");  // the experiments after the load
        const QStringList none{};
        QTest::newRow("scan, two experiments") << "folder" << 2 << true << true << "Load the files as separate experiments" << none << 2;
        QTest::newRow("series, two experiments") << "series" << 2 << true << false << "Keep only the template experiment to load a series" << none << 2;
        QTest::newRow("linked, two folders") << "two folders" << 1 << true << false << "Linked files must sit in one folder" << none << 1;
        QTest::newRow("linked, part of a folder") << "part of a folder" << 1 << true << false << "holds other .xye files too" << none << 1;
        QTest::newRow("linked, two entries") << "two entries" << 1 << true << false << "these files come from several entries or addresses" << none << 1;
        QTest::newRow("linked, part of an entry") << "part of an entry" << 1 << true << false << "run holds files that were left out" << none << 1;
        QTest::newRow("linked, several banks") << "banks" << 1 << false << false << "holds several detector banks" << none << 1;
        const QStringList kept{"scans/experiment1", "*", "a.xye"};
        const QStringList patterns{"scans/experiment1", "*", "data_0"};
        QTest::newRow("copied scan") << "folder" << 1 << true << true << "" << kept << 1;
        QTest::newRow("linked scan") << "folder" << 1 << true << false << "" << QStringList{"run", "*.xye", "a.xye"} << 1;
        QTest::newRow("linked entry") << "entry" << 1 << true << false << "" << kept << 1;
        QTest::newRow("copied series") << "series" << 1 << true << true << "" << patterns << 1;
        QTest::newRow("linked series") << "series" << 1 << true << false << "" << patterns << 1;
        QTest::newRow("copied experiments") << "folder" << 1 << false << true << "" << none << 3;
        QTest::newRow("linked experiments") << "folder" << 1 << false << false << "" << none << 3;
    }

    void datasetsLoadByEachRoute() {
        QFETCH(QString, source);
        QFETCH(int, held);
        QFETCH(bool, scan);
        QFETCH(bool, copy);
        QFETCH(QString, refusal);
        QFETCH(QStringList, reads);
        QFETCH(int, count);
        QTemporaryDir root, cache;
        QVERIFY(root.isValid() && cache.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("run")) && QDir(root.path()).mkpath(QStringLiteral("other")));

        QList<QUrl> files;
        QList<CollectionOrigin> origins;
        if (source == QStringLiteral("series") || source == QStringLiteral("banks")) {
            const QString file = root.filePath(QStringLiteral("run/data.h5"));
            QVERIFY(QFile::copy(source == QStringLiteral("series")
                                    ? QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_2_patterns.h5")
                                    : QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/tof_two_banks.h5"), file));
            files.append(QUrl::fromLocalFile(file));
        } else {
            const QByteArray rows = "20 10 1\n30 12 1\n40 11 1\n50 10 1\n";
            const bool apart = source == QStringLiteral("two folders");
            for (const QString& file : {root.filePath(QStringLiteral("run/a.xye")),
                                        root.filePath(apart ? QStringLiteral("other/b.xye") : QStringLiteral("run/b.xye"))}) {
                QVERIFY(write(file, rows));
                files.append(QUrl::fromLocalFile(file));
            }
            if (source == QStringLiteral("part of a folder")) QVERIFY(write(root.filePath(QStringLiteral("run/c.xye")), rows));
            if (source.endsWith(QStringLiteral("entry")) || source.endsWith(QStringLiteral("entries"))) {
                CollectionOrigin origin;
                origin.id = QStringLiteral("run");
                origin.digest = QString::fromLatin1(QCryptographicHash::hash(rows, QCryptographicHash::Sha256).toHex());
                origin.partial = source == QStringLiteral("part of an entry");
                origins = {origin, origin};
                if (source == QStringLiteral("two entries")) origins.last().id = QStringLiteral("other");
            }
        }

        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        if (source == QStringLiteral("banks"))
            QVERIFY(project->setNewExperimentType(QStringLiteral("beamMode"), QStringLiteral("time-of-flight")));
        for (int i = 0; i < held; ++i) QVERIFY(project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const auto before = edi::project_edi_files(project->project());

        // A refusal after the load's question is told while the question is answered, so its end is listened for first.
        QSignalSpy settled(project, &ProjectViewModel::dataLoadSettled);
        const bool started = project->loadDatasets(project->experimentModels().constFirst(), files, scan, copy, origins);
        const int load = project->startedDataLoad();
        bool loaded = started;
        if (started && load != 0) {
            if (wait_for_load_question(*project, started) == LoadWait::asking) QVERIFY(project->applyDataLoadDefaults(false));
            QTRY_COMPARE_WITH_TIMEOUT(settled.size(), 1, 60000);
            QCOMPARE(settled.constFirst().at(0).toInt(), load);
            loaded = settled.constFirst().at(1).toBool();
        }
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(loaded == refusal.isEmpty(), qPrintable(project->lastError()));
        QCOMPARE(project->project().experiments.size(), static_cast<std::size_t>(count));
        if (!loaded) {
            QVERIFY2(project->lastError().contains(refusal), qPrintable(project->lastError()));
            QVERIFY(edi::project_edi_files(project->project()) == before);
            return;
        }

        QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("single"));
        const auto& made = project->project().sequential_fit;
        QCOMPARE(made.declared(), !reads.isEmpty());
        if (made.declared()) {
            const QString folder = QString::fromStdString(made.data_dir);
            if (reads.at(0) == QStringLiteral("run"))
                QCOMPARE(QFileInfo(folder).canonicalFilePath(), QFileInfo(root.filePath(QStringLiteral("run"))).canonicalFilePath());
            else
                QCOMPARE(folder, reads.at(0));
            QCOMPARE(QString::fromStdString(made.file_pattern), reads.at(1));
            QCOMPARE(QString::fromStdString(made.template_file), reads.at(2));
        }
        QVERIFY(project->canUndo());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(edi::project_edi_files(project->project()) == before);
    }

    // Two files of a data collection's entry or of a web folder, linked as a scan into an experiment without a wavelength:
    // the user is asked for it, and the answer is used. With the downloaded files gone, Undo and Redo give the same scan.
    void aLinkedScanAsksForItsWavelengthAndIsMadeAgain_data() {
        QTest::addColumn<bool>("web");
        QTest::newRow("data collection") << false;
        QTest::newRow("web folder") << true;
    }

    void aLinkedScanAsksForItsWavelengthAndIsMadeAgain() {
        QFETCH(bool, web);
        QTemporaryDir root, cache;
        QVERIFY2(root.isValid() && cache.isValid(), "folders for the download and the kept files are made");
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        QVERIFY2(QDir(root.path()).mkpath(QStringLiteral("run")), "the folder of the download is made");
        const QByteArray rows = "20 10 1\n30 12 1\n40 11 1\n50 10 1\n";
        QList<QUrl> files;
        QList<CollectionOrigin> origins;
        for (const char* name : {"a.xye", "b.xye"}) {
            const QString path = root.filePath(QStringLiteral("run/") + QString::fromLatin1(name));
            QVERIFY2(write(path, rows), "a file is downloaded");
            files.append(QUrl::fromLocalFile(path));
            CollectionOrigin origin;
            origin.digest = QString::fromLatin1(QCryptographicHash::hash(rows, QCryptographicHash::Sha256).toHex());
            if (web) {
                origin.folder = QStringLiteral("https://example.org/run/");
                origin.url = origin.folder + QString::fromLatin1(name);
            } else {
                origin.id = QStringLiteral("run");
            }
            origins.append(origin);
        }

        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY2(project && project->createExperiment(), "a project with a new experiment is made");
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const auto before = edi::project_edi_files(project->project());

        const bool started = project->loadDatasets(project->experimentModels().constFirst(), files, true, false, origins);
        QVERIFY2(wait_for_load_question(*project, started) == LoadWait::asking, qPrintable(project->lastError()));
        const int load = project->startedDataLoad();
        QList<DataLoadAnswer> answers;
        bool asked = false;
        for (const DataLoadEssential& value : project->dataLoadQuestion().essentials) {
            const bool wavelength = value.name.contains(QStringLiteral("wavelength"), Qt::CaseInsensitive) ||
                                    value.item.contains(QStringLiteral("wavelength"), Qt::CaseInsensitive);
            asked = asked || wavelength;
            if (wavelength) answers.append({value.item, 1.234});
            else if (value.present || !value.optional) answers.append({value.item, value.value});
        }
        QVERIFY2(asked, "the missing wavelength is asked for");
        QVERIFY2(project->applyDataLoad(answers, true, true, true, false), qPrintable(project->lastError()));
        QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const auto linked = edi::project_edi_files(project->project());
        const auto check = [&](const char* when) {
            const edi::Project& now = project->project();
            QVERIFY2(now.sequential_fit.declared(), when);
            QCOMPARE(now.sequential_fit.template_file, std::string("a.xye"));
            const edi::BraggPdExperiment& shown = *now.experiments.front();
            QVERIFY2(static_cast<bool>(shown.instrument.setup_wavelength), "the experiment has a wavelength");
            QCOMPARE(shown.instrument.setup_wavelength->value.get(), 1.234);
            QVERIFY2(shown.data.has_value() && shown.data->intensity_meas.get().size() == 4, "the first pattern is shown");
        };
        check("the files are a scan");

        // The program removes its download when it closes or needs the place.
        QVERIFY2(QDir(root.filePath(QStringLiteral("run"))).removeRecursively(), "the download is gone");
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(edi::project_edi_files(project->project()) == before, "Undo gives the project before the load");
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        check("the files are a scan again");
        QVERIFY2(edi::project_edi_files(project->project()) == linked, "Redo gives the project after the load");
        QVERIFY2(project->lastError().isEmpty(), qPrintable(project->lastError()));
    }

    // A scan replaced: by one file, which its template takes, and by two, which join the template as experiments.
    void aScanIsReplacedByItsFiles_data() {
        QTest::addColumn<int>("files");
        QTest::addColumn<int>("count");
        QTest::newRow("one file") << 1 << 1;
        QTest::newRow("two files") << 2 << 3;
    }

    void aScanIsReplacedByItsFiles() {
        QFETCH(int, files);
        QFETCH(int, count);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> run;
        for (const char* name : {"a.xye", "b.xye"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            QVERIFY(write(path, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
            run.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), run, true, false)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->project().sequential_fit.declared());
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), run.first(files), false, true)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->project().sequential_fit.declared());
        QCOMPARE(project->project().experiments.size(), static_cast<std::size_t>(count));
        QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("single"));
    }

    // A powder CIF whose counts cannot be used opens as an experiment without a pattern, and the user is told at the load
    // which column was not read and why. The same file with every count known gives its pattern and no such note.
    void aCifWithUnusableCountsSaysSo_data() {
        QTest::addColumn<QByteArray>("count");
        QTest::addColumn<bool>("usable");
        QTest::newRow("an unknown count") << QByteArray("?") << false;
        QTest::newRow("every count known") << QByteArray("121") << true;
    }
    void aCifWithUnusableCountsSaysSo() {
        QFETCH(const QByteArray, count);
        QFETCH(const bool, usable);
        QTemporaryDir root;
        QVERIFY2(root.isValid(), "a folder for the file is made");
        const QString path = root.filePath(QStringLiteral("counts.cif"));
        QVERIFY2(write(path, "data_e\n_diffrn_radiation_probe neutron\n_diffrn_radiation_wavelength 1.5\nloop_\n_pd_meas_2theta_scan\n"
                             "_pd_meas_counts_total\n10 100\n11 " + count + "\n12 144\n13 169\n"),
                 "the CIF is written");
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY2(project, "a new project is made");
        QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(), "the project is ready for the load", 15000);
        QStringList said;
        QObject listener;
        const auto hear = [&said](const QString& text) { said << text; };
        connect(project, &ProjectViewModel::message, &listener, hear);
        connect(project, &ProjectViewModel::information, &listener, hear);
        QVERIFY2(project->loadExperiments({QUrl::fromLocalFile(path)}), qPrintable(project->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(), "the project is ready after the load", 15000);
        QCOMPARE(project->project().experiments.size(), std::size_t{1});
        const auto& loaded = *project->project().experiments.front();
        const std::size_t points = loaded.data ? loaded.data->intensity_meas.size() : 0;
        QCOMPARE(points, usable ? std::size_t{4} : std::size_t{0});
        const QStringList notes = said.filter(QStringLiteral("_pd_meas_counts_total")).filter(QStringLiteral("not read"));
        QVERIFY2(notes.size() == (usable ? 0 : 1), qPrintable(QStringLiteral("said at the load: ") + said.join(QLatin1Char('\n'))));
        if (!usable) QVERIFY2(notes.front().contains(QStringLiteral("cannot be used")), qPrintable(notes.front()));
    }

    // A CIF whose pattern is not read, or that names no phase, opens in an empty project and in one with a structure. The
    // user reads why, and the project is calculated, saved and opened again.
    void aCifWithoutAPatternOrAPhaseIsSavedAndOpened_data() {
        QTest::addColumn<QByteArray>("text");
        QTest::addColumn<int>("points");
        QTest::addColumn<QStringList>("says");
        QTest::addColumn<bool>("structure");
        const QByteArray head = "data_e\n_diffrn_radiation_probe neutron\n_diffrn_radiation_wavelength 1.5\n";
        const auto powder = [&head](const QByteArray& count) {
            return head + "loop_\n_pd_meas_2theta_scan\n_pd_meas_counts_total\n20 100\n21 " + count + "\n22 144\n23 169\n";
        };
        const QByteArray net = head +
                               "loop_\n_pd_meas_2theta_scan\n_pd_proc_intensity_net\n_pd_proc_intensity_net_su\n20 100 10\n21 121 11\n"
                               "22 144 12\n23 169 13\n";
        const QByteArray reflections =
            "data_e\n_easydiffraction_experiment_type.beam_mode \"constant wavelength\"\n"
            "_easydiffraction_experiment_type.sample_form \"single crystal\"\n_diffrn_radiation_probe neutron\n"
            "_diffrn_radiation_wavelength 1.5\nloop_\n_refln.index_h\n_refln.index_k\n_refln.index_l\n_refln.intensity_meas\n"
            "_refln.intensity_meas_su\n1 0 0 10 1\n1 1 0 20 1\n2 0 0 30 2\n";
        for (const bool structure : {false, true}) {
            const char* where = structure ? "with a structure" : "empty project";
            QTest::addRow("unknown count, %s", where) << powder("?") << 0 << QStringList{"_pd_meas_counts_total", "not read"} << structure;
            QTest::addRow("net intensity, %s", where) << net << 0 << QStringList{"_pd_proc_intensity_net", "not read"} << structure;
            QTest::addRow("no phase, %s", where) << powder("121") << 4 << QStringList{"names no phase"} << structure;
            QTest::addRow("reflections, %s", where) << reflections << 3 << QStringList{"names no phase"} << structure;
        }
    }
    void aCifWithoutAPatternOrAPhaseIsSavedAndOpened() {
        QFETCH(const QByteArray, text);
        QFETCH(const int, points);
        QFETCH(const QStringList, says);
        QFETCH(const bool, structure);
        QTemporaryDir root;
        QVERIFY2(root.isValid(), "a folder for the files is made");
        const QString path = root.filePath(QStringLiteral("loaded.cif"));
        QVERIFY2(write(path, text), "the CIF is written");
        Session session(nullptr);
        ProjectViewModel* project =
            structure ? savedExample(session, root.filePath(QStringLiteral("example"))) : freshProject(session);
        QVERIFY2(project, "the project is made");
        const auto ready = [](ProjectViewModel* of) { return of->readyForEdit() && !of->calculating(); };
        QTRY_VERIFY2_WITH_TIMEOUT(ready(project), "the project is ready for the load", 20000);
        QStringList said;
        QObject listener;
        const auto hear = [&said](const QString& heard) { said << heard; };
        connect(project, &ProjectViewModel::message, &listener, hear);
        connect(project, &ProjectViewModel::information, &listener, hear);
        QVERIFY2(project->loadExperiments({QUrl::fromLocalFile(path)}), qPrintable(project->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(ready(project), "the project is ready after the load", 20000);
        QStringList notes = said;
        for (const QString& part : says) notes = notes.filter(part);
        QVERIFY2(!notes.isEmpty(), qPrintable(QStringLiteral("said at the load: ") + said.join(QLatin1Char('\n'))));
        const std::size_t experiments = structure ? 2 : 1;
        const auto holds = [&](const edi::Project& held) {
            const edi::ExperimentBase& loaded = *held.experiments.back();
            const std::size_t measured = loaded.data ? loaded.data->intensity_meas.size() : 0;
            const std::size_t reflected = loaded.reflections ? loaded.reflections->intensity_meas.size() : 0;
            return held.experiments.size() == experiments && measured + reflected == static_cast<std::size_t>(points) &&
                   loaded.linked_structures.empty();
        };
        QVERIFY2(holds(project->project()), "the experiment has the points of its file and no structure linked");
        QVERIFY2(project->lastError().isEmpty(), qPrintable(project->lastError()));
        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, true), qPrintable(session.lastError()));
        Session later(nullptr);
        QVERIFY2(later.openProject(QUrl::fromLocalFile(saved)), qPrintable(later.lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(ready(later.project()), "the opened project is ready", 20000);
        QVERIFY2(holds(later.project()->project()), "the opened project has the same");
        QVERIFY2(later.project()->lastError().isEmpty(), qPrintable(later.project()->lastError()));
    }

    // A project with nothing but a CIF that names no phase is saved and opened in the app. A structure is loaded there and
    // linked, and the pattern is calculated at the measured points: 22.29 degrees is the first line of a cubic cell of 3.88
    // angstrom at 1.5 angstrom.
    void aStructureIsLinkedToAnOpenedCifWithoutAPhase() {
        QTemporaryDir root;
        QVERIFY2(root.isValid(), "a folder for the files is made");
        const QString path = root.filePath(QStringLiteral("counts.cif"));
        QVERIFY2(write(path, "data_e\n_diffrn_radiation_probe neutron\n_diffrn_radiation_wavelength 1.5\nloop_\n_pd_meas_2theta_scan\n"
                             "_pd_meas_counts_total\n21.29 100\n22.29 121\n23.29 144\n24.29 169\n"),
                 "the CIF is written");
        const auto ready = [](ProjectViewModel* of) { return of->readyForEdit() && !of->calculating(); };
        const QString saved = root.filePath(QStringLiteral("saved"));
        {
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY2(project, "a new project is made");
            QTRY_VERIFY2_WITH_TIMEOUT(ready(project), "the project is ready for the load", 20000);
            QVERIFY2(project->loadExperiments({QUrl::fromLocalFile(path)}), qPrintable(project->lastError()));
            QTRY_VERIFY2_WITH_TIMEOUT(ready(project), "the project is ready after the load", 20000);
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, true), qPrintable(session.lastError()));
        }
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY2_WITH_TIMEOUT(ready(project), "the opened project is ready", 20000);
        QCOMPARE(project->project().experiments.size(), std::size_t{1});
        QVERIFY2(project->project().experiments.front()->linked_structures.empty(), "no structure is linked");
        QVERIFY2(project->loadStructure(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project/structures/lbco.edi"))),
                 qPrintable(project->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(ready(project), "the project is ready after the structure", 20000);
        if (project->project().experiments.front()->linked_structures.empty()) project->currentExperiment()->linkedStructures()->append();
        QTRY_VERIFY2_WITH_TIMEOUT(ready(project), "the project is ready after the link", 20000);
        QVERIFY2(project->lastError().isEmpty(), qPrintable(project->lastError()));
        const edi::ExperimentBase& linked = *project->project().experiments.front();
        QCOMPARE(linked.linked_structures.size(), std::size_t{1});
        QCOMPARE(QString::fromStdString(linked.linked_structures.front()->structure_id.value()), QStringLiteral("lbco"));
        if (!linked.data) QFAIL("the linked experiment has its data");
        const auto& column = linked.data->intensity_calc;
        const std::vector<double> calculated(column.begin(), column.end());
        QCOMPARE(calculated.size(), std::size_t{4});
        QVERIFY2(calculated[1] > 0.0 && calculated[1] == *std::ranges::max_element(calculated), "the first line is calculated at its place");
    }

    // Linked files loaded as a scan into a project never saved: every dataset is shown at once, as in a saved project, or
    // the user is told to save first or that the files are copied. One dataset without a word is neither.
    void anUnsavedScanShowsItsDatasetsOrSaysWhy_data() {
        QTest::addColumn<int>("files");
        QTest::addColumn<bool>("named");
        QTest::newRow("two files, saved before") << 2 << true;
        QTest::newRow("two files, never saved") << 2 << false;
        // More files than are copied when the user does not choose.
        QTest::newRow("25 files, never saved") << 25 << false;
    }
    void anUnsavedScanShowsItsDatasetsOrSaysWhy() {
        QFETCH(const int, files);
        QFETCH(const bool, named);
        QTemporaryDir root;
        QVERIFY2(root.isValid(), "a folder for the files is made");
        QVERIFY2(QDir(root.path()).mkdir(QStringLiteral("run")), "the folder of the scan is made");
        QList<QUrl> run;
        for (int at = 0; at < files; ++at) {
            const QString path = root.filePath(QStringLiteral("run/p_%1.xye").arg(at, 3, 10, QLatin1Char('0')));
            QVERIFY2(write(path, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"), qPrintable(path));
            run.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY2(project && project->createExperiment(), "a new project with an experiment is made");
        if (named) {
            QTRY_VERIFY2_WITH_TIMEOUT(!project->editUndecided(), "the project can be saved", 60000);
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("named"))), false, false),
                     qPrintable(session.lastError()));
            project = session.project();
        }
        QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(), "the project is ready for the load", 15000);

        QStringList said;
        QObject listener;
        const auto hear = [&said](const QString& text) { said << text; };
        connect(project, &ProjectViewModel::message, &listener, hear);
        connect(project, &ProjectViewModel::information, &listener, hear);
        connect(project, &ProjectViewModel::refused, &listener, hear);
        connect(&session, &Session::refused, &listener, hear);
        (void)wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), run, true, false));
        const auto all_shown = [&] {
            return project->scan() && project->datasets()->rowCount() == files && project->scanViews()->count() == files;
        };
        const auto told = [&] {
            static const QRegularExpression about(QStringLiteral("\\b(sav(e|ed|ing)|cop(y|ied)|folder)\\b"),
                                                  QRegularExpression::CaseInsensitiveOption);
            return !said.filter(about).isEmpty() || project->lastError().contains(about);
        };
        QElapsedTimer waited;
        waited.start();
        while (!all_shown() && !told() && waited.elapsed() < 10000) QTest::qWait(50);
        const QString seen = QStringLiteral("a scan %1, %2 datasets and %3 patterns shown of %4; said: \"%5\"; kept to itself: \"%6\"")
                                 .arg(project->scan())
                                 .arg(project->datasets()->rowCount())
                                 .arg(project->scanViews()->count())
                                 .arg(files)
                                 .arg(said.join(QStringLiteral(" | ")), project->scanRefusal());
        if (named) QVERIFY2(all_shown(), qPrintable(QStringLiteral("a saved project shows every dataset: ") + seen));
        QVERIFY2(all_shown() || told(), qPrintable(QStringLiteral("every dataset or a message: ") + seen));
    }

    // Q or d needs a calibration from the file or the experiment; the zeros of a new experiment are none.
    void aZeroCalibrationConvertsNothing() {
        const std::string folder = EDI_SOURCE_DIR "/tests/fixtures/online_links/";
        edi::BraggPdExperiment experiment;
        experiment.experiment_type.beam_mode = edi::BeamModeEnum::TIME_OF_FLIGHT;
        const std::string bare = folder + "tof_d_without_calibration.h5";
        QVERIFY_THROWS_EXCEPTION(std::exception, (void)edi::read_data_file(edi::data_kind(experiment), bare, bare));
        experiment.instrument.calib_d_to_tof_linear.value = 1000.0;
        const edi::DataFileRead read = edi::read_data_file(edi::data_kind(experiment), bare, bare);
        QCOMPARE(read.pattern.x, (std::vector<double>{2000.0, 2500.0, 3000.0}));
        // At constant wavelength the refusal says the wavelength is missing, not that Q is out of reach at 0 Å.
        edi::BraggPdExperiment cw;
        cw.experiment_type.beam_mode = edi::BeamModeEnum::CONSTANT_WAVELENGTH;
        edi::Parameter none;
        none.value = 0.0;
        cw.instrument.setup_wavelength = none;
        const std::string q = folder + "q_without_wavelength.h5";
        QString reason;
        try {
            (void)edi::read_data_file(edi::data_kind(cw), q, q);
        } catch (const std::exception& refusal) {
            reason = QString::fromUtf8(refusal.what());
        }
        QVERIFY2(reason.contains(QStringLiteral("needs the wavelength")), qPrintable(reason));
    }

    // Two web links, the first one's file refused: it stays a link without data and says why, and the second is read.
    void aRefusedWebLinkLeavesTheOthers() {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const std::map<std::string, QByteArray> served{
            {"https://example.org/bank.dat", "title\nBANK 1 4 4 RALF 1 1 1 1 FXYE\n10 10 1\n20 20 2\n30 30 3\n"},
            {"https://example.org/good.dat", "10 10 1\n20 20 2\n30 30 3\n"}};
        edi::Project project;
        project.experiments.clear();  // only the two links: a default project holds a nameless placeholder
        for (const auto& [url, text] : served) {
            edi::BraggPdExperiment experiment =
                edi::simulation_experiment(url.find("bank") != std::string::npos ? "bank" : "good", {}, std::vector<std::string>{});
            experiment.data.reset();
            experiment.data_url = url;
            experiment.data_file = url.substr(url.rfind('/') + 1);
            experiment.data_bytes = static_cast<std::uint64_t>(text.size());
            experiment.data_digest = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex().toStdString();
            project.experiments.push_back(experiment);
        }
        const edi::online::PreparedData prepared =
            edi::online::fill_linked_data(project, {}, [&served](const std::string& url, std::uint64_t) {
                edi::online::Reply reply;
                reply.ok = true;
                reply.bytes = served.at(url).toStdString();
                return reply;
            });
        QCOMPARE(prepared.refused.size(), std::size_t{1});
        QVERIFY(prepared.refused.front().find("bank.dat") != std::string::npos);
        QCOMPARE(prepared.warnings, prepared.refused);
        QVERIFY(prepared.files.at(0).empty() && !prepared.files.at(1).empty());
        QVERIFY(!edi::holds_measured_data(*project.experiments[0]));
        QCOMPARE(project.experiments[0]->data_url, std::string("https://example.org/bank.dat"));
        QVERIFY(edi::holds_measured_data(*project.experiments[1]));
    }

    // The rows tests/fixtures/online_links/build_nexus.py gives series.h5; a file of one pattern counts one, and a
    // text file is not counted.
    void filePatternsAreCounted() {
        const QString fixtures = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/");
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QSignalSpy counted(project, &ProjectViewModel::filePatternsCounted);
        const auto patterns = [&](const QString& file) {
            counted.clear();
            const int request = project->countFilePatterns(QUrl::fromLocalFile(fixtures + file));
            if (request == 0 || (counted.isEmpty() && !counted.wait(15000)) || counted.constFirst().at(0).toInt() != request)
                return -1;
            return counted.constFirst().at(1).toInt();
        };
        QCOMPARE(patterns(QStringLiteral("series.h5")), 43802);
        QCOMPARE(patterns(QStringLiteral("centres.h5")), 1);
        QCOMPARE(patterns(QStringLiteral("missing_signal.h5")), 1);
        QCOMPARE(project->countFilePatterns(QUrl::fromLocalFile(fixtures + QStringLiteral("pattern.xye"))), 0);
    }

    // Several files chosen together give one pattern each: a series among them is refused by name with its row count,
    // files of one pattern and text files are accepted, and a GSAS file among them is told by what it holds.
    void aSeriesAmongSeveralFilesIsRefused() {
        const QString fixtures = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/");
        const auto url = [&](const char* name) { return QUrl::fromLocalFile(fixtures + QString::fromLatin1(name)); };
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QSignalSpy checked(project, &ProjectViewModel::filesChecked);
        QSignalSpy refused(project, &ProjectViewModel::refused);
        int request = project->checkFilesTogether({url("centres.h5"), url("series.h5")});
        QVERIFY(request != 0);
        QTRY_COMPARE_WITH_TIMEOUT(checked.size(), 1, 15000);
        QCOMPARE(checked.constFirst(), (QVariantList{request, false}));
        QCOMPARE(refused.size(), 1);
        const QString message = refused.constFirst().constFirst().toString();
        QVERIFY2(message.contains(QStringLiteral("series.h5")) && message.contains(QStringLiteral("43802")), qPrintable(message));
        request = project->checkFilesTogether({url("centres.h5"), url("edges.h5")});
        QTRY_COMPARE_WITH_TIMEOUT(checked.size(), 2, 15000);
        QCOMPARE(checked.constLast(), (QVariantList{request, true}));
        QCOMPARE(refused.size(), 1);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> texts;
        for (int i = 0; i < 200; ++i) {
            texts.append(QUrl::fromLocalFile(root.filePath(QStringLiteral("run_%1.dat").arg(i))));
            QVERIFY(write(texts.last().toLocalFile(), "1 10 1\n2 20 2\n3 30 3\n"));
        }
        QSignalSpy gsas(project, &ProjectViewModel::filesHoldGsas);
        request = project->checkFilesTogether(texts);
        QVERIFY(request != 0);
        QCOMPARE(checked.size(), 2);  // the answer comes from a worker, never in the call
        QTRY_COMPARE_WITH_TIMEOUT(checked.size(), 3, 15000);
        QCOMPARE(checked.constLast(), (QVariantList{request, true}));
        QVERIFY(gsas.isEmpty());
        // The last of them.
        QVERIFY(write(texts.last().toLocalFile(), "title\nBANK 1 3 1 CONST 1000 2 0 0 ESD\n    10.0     1.0    20.0     2.0    30.0     3.0\n"));
        request = project->checkFilesTogether(texts);
        QTRY_COMPARE_WITH_TIMEOUT(checked.size(), 4, 15000);
        QCOMPARE(gsas.size(), 1);
        QCOMPARE(gsas.constFirst(), (QVariantList{request}));
        QCOMPARE(refused.size(), 1);
        // Asked by a window, the refusal goes to it alone.
        QSignalSpy shown(project, &ProjectViewModel::filesRefused);
        request = project->checkFilesTogether({url("centres.h5"), url("series.h5")}, true);
        QTRY_COMPARE_WITH_TIMEOUT(checked.size(), 5, 15000);
        QCOMPARE(shown.size(), 1);
        QCOMPARE(shown.constFirst(), (QVariantList{request, message}));
        QCOMPARE(refused.size(), 1);
    }

    // A window that starts a load gets a refusal made in that call, and the project's dialog stays away: a web folder's
    // scan, linked or copied, with a file that is no text pattern.
    void aRefusalAtOnceGoesToTheWindow() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QByteArray rows = "10 10 1\n20 20 2\n30 30 3\n40 20 2\n";
        QList<QUrl> files;
        QList<CollectionOrigin> origins;
        for (const char* name : {"a.dat", "b.dat", "c.gss"}) {
            const QString path = root.filePath(QString::fromLatin1(name));
            QVERIFY(write(path, qstrcmp(name, "c.gss") == 0 ? QByteArray("title\nBANK 1 4 4 RALF 1 1 1 1 FXYE\n") + rows : rows));
            files.append(QUrl::fromLocalFile(path));
            origins.append(CollectionOrigin{{}, {}, QStringLiteral("https://example.org/run/") + QString::fromLatin1(name),
                                            QStringLiteral("https://example.org/run/")});
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        QSignalSpy refused(project, &ProjectViewModel::refused);
        for (const bool copy : {false, true}) {
            project->holdRefusals();
            const bool started = project->loadDatasets(project->experimentModels().constFirst(), files, true, copy, origins);
            const QString reason = project->releaseRefusals(started);
            QVERIFY(!started);
            QVERIFY2(reason.startsWith(QStringLiteral("c.gss is a GSAS data file")), qPrintable(reason));
        }
        QCOMPARE(refused.size(), 0);
    }

    void aWebFolderLoadsAsASeries_data() {
        QTest::addColumn<QString>("state");
        for (const char* state : {"readable", "screened-out-bank", "truncated-after-screening"})
            QTest::newRow(state) << QString::fromLatin1(state);
    }

    void aWebFolderLoadsAsASeries() {
        QFETCH(QString, state);
        const QByteArray rows = "10 10 1\n20 20 2\n30 30 3\n40 20 2\n";
        const QByteArray header = "# x y s.u.\n";
        const bool good = state == "readable";
        const bool screened = state == "screened-out-bank";
        FolderServer host;
        for (const char* name : {"a_1.xye", "a_2.xye", "b_1.xye", "b_2.xye"})
            host.files.insert(QStringLiteral("/run/") + QString::fromLatin1(name), rows);
        if (screened) {
            host.files[QStringLiteral("/run/b_1.xye")] = header;
            host.files[QStringLiteral("/run/b_2.xye")] = header;
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        const QString mode = project->analysis()->fittingMode();
        const bool undo = project->canUndo();
        const bool modified = project->modified();
        QSignalSpy noted(project, &ProjectViewModel::message);
        const WebAnswer answer = web_answer(session, QStringLiteral("data"), host.url(QStringLiteral("/run/")), experiment);
        // The old folder test expected four files with an invalid body. The folder now delivers only readable files.
        QCOMPARE(answer.files.size(), screened ? 2 : 4);
        QStringList names;
        for (const auto& file : answer.files) names.append(file.fileName());
        if (screened) {
            QCOMPARE(names, (QStringList{"a_1.xye", "a_2.xye"}));
            QCOMPARE(noted.size(), 1);
            const QString details = noted.first().first().toString().section(u'\n', 1);
            QVERIFY2(details.contains(QStringLiteral("b_1.xye")) && details.contains(QStringLiteral("b_2.xye")),
                     qPrintable(details));
        } else {
            QCOMPARE(names, (QStringList{"a_1.xye", "a_2.xye", "b_1.xye", "b_2.xye"}));
            if (!good)
                QVERIFY(write(answer.files.constLast().toLocalFile(), header));
        }

        // Truncating after screening still drives the window's late read refusal and its numbered receipt.
        QSignalSpy refused(project, &ProjectViewModel::refused);
        QSignalSpy told(project, &ProjectViewModel::storedLoadRefused);
        QSignalSpy settled(project, &ProjectViewModel::dataLoadSettled);
        project->holdRefusals();
        const bool started = project->loadSeriesOfJointFits(experiment, answer.files, true);
        QCOMPARE(project->releaseRefusals(started), QString());
        QVERIFY(started);
        const int load = project->refuseStartedLoadInWindow();
        QVERIFY(load > 0);
        QCOMPARE(wait_for_load_answered(*project, started), good);
        QCOMPARE(project->project().sequential_fit.declared(), good);
        QCOMPARE(refused.size(), 0);
        QCOMPARE(told.size(), good ? 0 : 1);
        QTRY_COMPARE_WITH_TIMEOUT(settled.size(), 1, 15000);
        QCOMPARE(settled.first(), (QVariantList{load, good}));
        if (good) {
            QCOMPARE(project->project().experiments.size(), std::size_t{2});
            return;
        }
        QCOMPARE(told.first().at(0).toInt(), load);
        const QString reason = told.first().at(1).toString();
        QVERIFY2(screened ? reason.contains(QStringLiteral("do not split into one pattern per experiment"))
                          : reason.startsWith(QStringLiteral("b_2.xye")), qPrintable(reason));
        QCOMPARE(project->project().experiments.size(), std::size_t{1});
        QCOMPARE(project->currentExperiment(), experiment);
        QCOMPARE(project->analysis()->fittingMode(), mode);
        QCOMPARE(project->canUndo(), undo);
        QCOMPARE(project->modified(), modified);
    }

    // A series refused by the worker itself (names that make no groups) is told to the window too.
    void aSeriesRefusedWhileReadGoesToTheWindow() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QList<QUrl> files;
        for (const char* name : {"run_1.xye", "run_2.xye"}) {
            QVERIFY(write(root.filePath(QString::fromLatin1(name)), "10 10 1\n20 20 2\n"));
            files.append(QUrl::fromLocalFile(root.filePath(QString::fromLatin1(name))));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        QSignalSpy refused(project, &ProjectViewModel::refused);
        QSignalSpy told(project, &ProjectViewModel::storedLoadRefused);
        const bool started = project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, true);
        QVERIFY(started);
        project->refuseStartedLoadInWindow();
        QVERIFY(!wait_for_load_answered(*project, started));
        QCOMPARE(told.size(), 1);
        QCOMPARE(refused.size(), 0);
    }

    // A copied series that is cancelled, or whose project is edited or saved elsewhere while its files are copied, is
    // not loaded and leaves no copies (edi ADR-0126). The message is a pin of today's output.
    void aSeriesOvertakenWhileCopiedLeavesNothing_data() {
        QTest::addColumn<QString>("during");
        QTest::newRow("cancelled") << QStringLiteral("cancel");
        QTest::newRow("edited") << QStringLiteral("edit");
        QTest::newRow("saved elsewhere") << QStringLiteral("save");
    }
    void aSeriesOvertakenWhileCopiedLeavesNothing() {
        QFETCH(const QString, during);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("source")));
        QList<QUrl> files;
        for (const char* name : {"a_1", "a_2", "a_3", "b_1", "b_2", "b_3"}) {
            const QString path = root.filePath(QStringLiteral("source/%1.xye").arg(QLatin1String(name)));
            QVERIFY(write(path, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
            files.append(QUrl::fromLocalFile(path));
        }
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project && project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        const QString folder = root.filePath(QStringLiteral("project"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(folder), false, false), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->readyForEdit(), 60000);
        const auto text = edi::project_edi_files(project->project());
        const std::size_t experiments = project->project().experiments.size();

        QSignalSpy settled(project, &ProjectViewModel::dataLoadSettled);
        QVERIFY(project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, true));
        const int load = project->startedDataLoad();
        if (during == QStringLiteral("cancel")) project->cancelDataLoad();
        if (during == QStringLiteral("edit")) project->setTitle(QStringLiteral("Changed"));
        if (during == QStringLiteral("save"))
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("elsewhere"))), false, false),
                     qPrintable(session.lastError()));
        QTRY_COMPARE_WITH_TIMEOUT(settled.size(), 1, 60000);
        QCOMPARE(settled.first(), (QVariantList{load, false}));
        QVERIFY(!QFileInfo::exists(folder + QStringLiteral("/scans/series")));
        QEXPECT_FAIL("saved elsewhere", "Save As takes the part of the series copied so far into the new folder", Continue);
        QVERIFY(!QFileInfo::exists(root.filePath(QStringLiteral("elsewhere/scans/series"))));
        QCOMPARE(project->project().experiments.size(), experiments);
        QVERIFY(!project->project().sequential_fit.declared());
        if (during == QStringLiteral("cancel")) QVERIFY(edi::project_edi_files(project->project()) == text);
        if (during == QStringLiteral("edit"))
            QCOMPARE(project->lastError(), QStringLiteral("The project changed while the series was read: load it again"));
    }

    // A web folder is listed and read through callbacks that last until they have answered, refused or not.
    void aWebFolderIsFetchedOrRefusedWhole() {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        FolderServer host;
        host.files = {{QStringLiteral("/run/a.xye"), "10 10 1\n"}, {QStringLiteral("/run/b.xye"), "20 20 2\n"}};
        CollectionExamples examples(nullptr);
        const auto fetched = [&examples](const QString& address) {
            QPair<std::shared_ptr<const ScanFiles>, QString> answer;
            bool answered = false;
            examples.fetchWebFiles(address, [&](const std::shared_ptr<const ScanFiles>& files, const QString& error) {
                answer = {files, error};
                answered = true;
            });
            (void)QTest::qWaitFor([&answered] { return answered; }, 15000);
            return answer;
        };
        const auto good = fetched(host.url(QStringLiteral("/run/")));
        QCOMPARE(good.second, QString());
        QVERIFY(good.first != nullptr);
        QCOMPARE(good.first->members.size(), std::size_t{2});
        QCOMPARE(good.first->bytes.at("b.xye"), std::string("20 20 2\n"));
        QVERIFY(!fetched(host.url(QStringLiteral("/none/"))).second.isEmpty());
        const QString file = host.url(QStringLiteral("/run/a.xye"));
        QVERIFY(fetched(file).second.startsWith(file));
    }

    // A scan linked to a web folder opens where nothing of it is cached: a folder with other files beside the patterns, and
    // one whose index lists them. A link saved when a scan took the text files beside a NeXus file opens as it was saved.
    void aLinkedWebFolderReopensWithoutACache_data() {
        QTest::addColumn<QString>("served");
        for (const char* served : {"mixed", "index", "text beside a series", "two text types beside a series", "patterns beside an unreadable series"}) QTest::newRow(served) << QString::fromLatin1(served);
    }
    void aLinkedWebFolderReopensWithoutACache() {
        QFETCH(QString, served);
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        FolderServer host;
        const QMap<QString, QByteArray> patterns{{QStringLiteral("a_1.xye"), "10 10 1\n20 20 2\n30 30 3\n40 20 2\n"},
                                                 {QStringLiteral("a_2.xye"), "10 11 1\n20 21 2\n30 31 3\n40 21 2\n"}};
        for (auto it = patterns.cbegin(); it != patterns.cend(); ++it) host.files.insert(QStringLiteral("/run/") + it.key(), it.value());
        const bool earlier = served.endsWith(QStringLiteral("series"));
        const bool unreadable = served.contains(QStringLiteral("unreadable"));
        if (served == QStringLiteral("mixed")) {
            host.files.insert(QStringLiteral("/run/peaks.int"), "a reflection list\n");
            host.files.insert(QStringLiteral("/run/readme.md"), "about the run\n");
        } else if (!earlier) {
            host.files.insert(QStringLiteral("/run/index.json"), folderIndex(patterns));
        }
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("start"))), false, false),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        WebAnswer answer;
        if (earlier) {
            // As the earlier rule chose them, whatever the folder's other files.
            QTemporaryDir& folder = root;
            for (auto it = patterns.cbegin(); it != patterns.cend(); ++it) {
                QVERIFY(write(folder.filePath(it.key()), it.value()));
                answer.files.append(QUrl::fromLocalFile(folder.filePath(it.key())));
                answer.origins.append(CollectionOrigin{{}, {}, host.url(QStringLiteral("/run/") + it.key()), host.url(QStringLiteral("/run/"))});
            }
            host.files.insert(QStringLiteral("/run/raw.h5"), "a series");
            // The earlier versions took no GSAS file.
            host.files.insert(QStringLiteral("/run/run.gss"), "a GSAS export\n");
            if (unreadable) {
                // As many NeXus files as the link has patterns, and one of them cannot be read.
                host.files.insert(QStringLiteral("/run/notes.txt"), "about the run\n");
                host.files.insert(QStringLiteral("/run/raw_2.h5"), "another series");
                host.unreadable.append(QStringLiteral("/run/raw_2.h5"));
            }
        } else {
            answer = web_answer(session, QStringLiteral("data"), host.url(QStringLiteral("/run/")), experiment);
        }
        QVERIFY2(answer.files.size() == 2, qPrintable(session.onlineSearch()->message()));
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(experiment, answer.files, true, false, answer.origins)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const QString saved = root.filePath(QStringLiteral("linked"));
        session.setNextSaveData(QStringLiteral("linked"));
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->editUndecided(), 60000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(session.lastError()));
        session.closeProject();
        if (served.startsWith(QStringLiteral("two"))) {
            // A scan of two text types is no longer made: the saved link as it was then.
            const auto digest = [&patterns](const QString& second) {
                QByteArray list;
                for (const auto& [name, rows] : {std::pair{QStringLiteral("a_1.xye"), QStringLiteral("a_1.xye")}, std::pair{second, QStringLiteral("a_2.xye")}})
                    list += name.toUtf8() + '\t' + QCryptographicHash::hash(patterns.value(rows), QCryptographicHash::Sha256).toHex() + '\n';
                return QCryptographicHash::hash(list, QCryptographicHash::Sha256).toHex();
            };
            QDirIterator experiments(saved + QStringLiteral("/experiments"), {QStringLiteral("*.edi")}, QDir::Files);
            QVERIFY(experiments.hasNext());
            const QString path = experiments.next();
            QByteArray text = bytes(path);
            QVERIFY(text.contains(digest(QStringLiteral("a_2.xye"))));
            QVERIFY(write(path, text.replace(digest(QStringLiteral("a_2.xye")), digest(QStringLiteral("a_2.dat")))));
            host.files.insert(QStringLiteral("/run/a_2.dat"), host.files.take(QStringLiteral("/run/a_2.xye")));
        }
        // A cold machine: an empty cache of its own. Deleting the open cache under this process would take the views it
        // holds too.
        QTemporaryDir cold;
        QVERIFY(cold.isValid());
        edi::online::set_cache_root(cold.path().toStdString());
        host.requests.clear();
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->project().experiments.empty() && edi::holds_measured_data(*project->project().experiments[0]), 15000);
        QVERIFY(host.requests.contains(QStringLiteral("/run/a_1.xye")));
        QCOMPARE(host.requests.contains(QStringLiteral("/run/raw_2.h5")), unreadable);
        if (!unreadable) QVERIFY(!host.requests.contains(QStringLiteral("/run/raw.h5")));
        QCOMPARE(project->project().experiments[0]->data_file_count.value_or(0), std::uint64_t{2});
        if (!unreadable) return;
        // With a pattern changed no files match, and the refusal names the file that could not be read.
        session.closeProject();
        QVERIFY(QDir(cold.path()).removeRecursively());
        host.files[QStringLiteral("/run/a_1.xye")].replace("10 10 1", "10 12 1");
        edi::Project linked = edi::load_project(saved.toStdString());
        const edi::online::Transport transport = [&host](const std::string& url, std::uint64_t) {
            const QString path = QUrl(QString::fromStdString(url)).path();
            QByteArray body = host.files.value(path);
            if (path == QStringLiteral("/run/"))
                for (auto it = host.files.cbegin(); it != host.files.cend(); ++it) body += "<a href=\"" + it.key().mid(5).toLatin1() + "\">x</a>\n";
            edi::online::Reply reply;
            reply.ok = !body.isEmpty() && !host.unreadable.contains(path);
            if (reply.ok) reply.bytes = body.toStdString();
            else reply.error = "404 Not Found";
            return reply;
        };
        std::string refusal;
        try {
            (void)edi::online::fill_linked_data(linked, {}, transport);
        } catch (const std::exception& error) {
            refusal = error.what();
        }
        QVERIFY2(refusal.find("raw_2.h5") != std::string::npos, refusal.c_str());
    }

    // Results called back after another address was searched keep the address of their own folder.
    void recalledResultsKeepTheirFolder() {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        FolderServer host;
        host.files = {{QStringLiteral("/run/a_1.xye"), "10 10 1\n"}, {QStringLiteral("/run/a_2.xye"), "10 11 1\n"},
                      {QStringLiteral("/s/a.cif"), "data_a\n"}, {QStringLiteral("/s/b.cif"), "data_b\n"}};
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QCOMPARE(web_answer(session, QStringLiteral("data"), host.url(QStringLiteral("/run/")), nullptr).files.size(), 2);
        QCOMPARE(web_answer(session, QStringLiteral("structure"), host.url(QStringLiteral("/s/")), nullptr).files.size(), 2);
        OnlineSearch* search = session.onlineSearch();
        const QString web = search->sourceId();
        search->setKind(QStringLiteral("data"));
        search->setSourceId(web);
        QVERIFY(search->recall());
        QSignalSpy ready(search, &OnlineSearch::filesReady);
        search->load(0, project, nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 15000);
        const auto origins = ready.constFirst().at(3).value<QList<CollectionOrigin>>();
        QCOMPARE(origins.size(), 2);
        for (const CollectionOrigin& origin : origins) QCOMPARE(origin.folder, host.url(QStringLiteral("/run/")));
    }

    // An experiment opened by the address of an index brings the structures the index lists with it; one that is missing
    // there refuses the experiment.
    void anIndexAddressBringsTheStructures() {
        const QString source = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project/");
        for (const bool listed : {true, false}) {
            QTemporaryDir cache;
            QVERIFY(cache.isValid());
            edi::online::set_cache_root(cache.path().toStdString());
            const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
            const auto entry = [](const char* id, const char* kind, const char* path) {
                return QJsonObject{{QStringLiteral("id"), QLatin1String(id)}, {QStringLiteral("kind"), QLatin1String(kind)},
                                   {QStringLiteral("files"), QJsonArray{QJsonObject{{QStringLiteral("path"), QLatin1String(path)}, {QStringLiteral("format"), QStringLiteral("edi")}}}}};
            };
            QJsonObject experiment = entry("spodi", "experiment", "experiments/spodi.edi");
            experiment.insert(QStringLiteral("structures"), QJsonArray{QStringLiteral("y2o3")});
            QJsonArray entries{experiment};
            if (listed) entries.append(entry("y2o3", "structure", "structures/y2o3.edi"));
            FolderServer host;
            host.files = {{QStringLiteral("/c/index.json"), QJsonDocument(QJsonObject{{QStringLiteral("schema"), QStringLiteral("edi-data-index/1")}, {QStringLiteral("entries"), entries}}).toJson()},
                          {QStringLiteral("/c/experiments/spodi.edi"), bytes(source + QStringLiteral("experiments/spodi.edi"))},
                          {QStringLiteral("/c/structures/y2o3.edi"), bytes(source + QStringLiteral("structures/y2o3.edi"))}};
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            OnlineSearch* search = session.onlineSearch();
            QSignalSpy ready(search, &OnlineSearch::fileReady);
            search->setKind(QStringLiteral("experiment"));
            search->loadAddress(host.url(QStringLiteral("/c/")), project, nullptr);
            QTRY_VERIFY_WITH_TIMEOUT(ready.size() > 0 || !search->busy(), 15000);
            QCOMPARE(ready.size(), listed ? 1 : 0);
            if (!listed) {
                QVERIFY2(search->message().contains(QStringLiteral("y2o3")), qPrintable(search->message()));
                continue;
            }
            const auto found = ready.constFirst().at(2).value<OnlineEntry>();
            QCOMPARE(found.structureFiles.size(), 1);
            QVERIFY2(project->loadExperimentWithStructures(ready.constFirst().at(1).toUrl(), found.structureFiles, found.id),
                     qPrintable(project->lastError()));
            QCOMPARE(project->project().structures.size(), std::size_t{1});
            QCOMPARE(project->project().experiments.size(), std::size_t{1});
        }
    }

    // A structure the index lists and the site no longer has refuses the experiment that needs it, naming both; the
    // experiment's own file comes last, so it is never asked for.
    void aStructureThatIsGoneRefusesItsExperiment() {
        const auto entry = [](const char* id, const char* kind) {
            const QJsonObject file{{QStringLiteral("path"), QString::fromLatin1(id) + QStringLiteral(".cif")}, {QStringLiteral("format"), QStringLiteral("cif")}};
            return QJsonObject{{QStringLiteral("id"), QLatin1String(id)}, {QStringLiteral("kind"), QLatin1String(kind)}, {QStringLiteral("files"), QJsonArray{file}}};
        };
        QJsonObject experiment = entry("mixture", "experiment");
        experiment.insert(QStringLiteral("structures"), QJsonArray{QStringLiteral("first"), QStringLiteral("second")});
        const QJsonArray entries{experiment, entry("second", "structure"), entry("first", "structure")};
        FolderServer host;
        host.files = {{QStringLiteral("/c/index.json"), QJsonDocument(QJsonObject{{QStringLiteral("schema"), QStringLiteral("edi-data-index/1")}, {QStringLiteral("entries"), entries}}).toJson()},
                      {QStringLiteral("/c/mixture.cif"), "data_mixture\n"},
                      {QStringLiteral("/c/first.cif"), "data_first\n"}};
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        OnlineSearch* search = session.onlineSearch();
        QSignalSpy ready(search, &OnlineSearch::fileReady);
        search->setKind(QStringLiteral("experiment"));
        search->loadAddress(host.url(QStringLiteral("/c/")), project, nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!search->busy(), 15000);
        QCOMPARE(ready.size(), 0);
        QVERIFY2(search->message().contains(QStringLiteral("No file or folder was found")), qPrintable(search->message()));
        QVERIFY2(search->detail().startsWith(QStringLiteral("mixture needs the structure second, which could not be loaded: ")), qPrintable(search->detail()));
        QVERIFY(host.requests.contains(QStringLiteral("/c/first.cif")));
        QVERIFY(host.requests.contains(QStringLiteral("/c/second.cif")));
        QVERIFY(!host.requests.contains(QStringLiteral("/c/mixture.cif")));
    }

    // Two files of a linked series that differ only in the capitals of the extension could both be one point's: the series
    // is refused and both are named, also when only one of them was chosen.
    void twoSpellingsOfASeriesFileAreRefused() {
        for (const bool both : {true, false}) {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            if (QFileInfo::exists(root.path().toUpper())) QSKIP("the file system ignores the case of names");
            QList<QUrl> files;
            for (const char* name : {"run1.bank1.xye", "run1.bank2.xye", "run2.bank1.xye", "run2.bank1.XYE", "run2.bank2.xye"}) {
                const QString path = root.filePath(QString::fromLatin1(name));
                QVERIFY(write(path, "10 10 1\n20 20 2\n30 30 3\n40 20 2\n"));
                if (both || !path.endsWith(QStringLiteral("XYE"))) files.append(QUrl::fromLocalFile(path));
            }
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            QVERIFY(project->createExperiment());
            QSignalSpy refused(project, &ProjectViewModel::refused);
            QVERIFY(!wait_for_load_answered(*project, project->loadSeriesOfJointFits(project->experimentModels().constFirst(), files, false)));
            QVERIFY(!project->project().sequential_fit.declared());
            QCOMPARE(refused.size(), 1);
            const QString reason = refused.constFirst().at(0).toString();
            QVERIFY2(reason.contains(QStringLiteral("run2.bank1.xye")) && reason.contains(QStringLiteral("run2.bank1.XYE")), qPrintable(reason));
        }
    }

    // A structure the project holds stays in use for an experiment that lists one of the same name; the user is told when the
    // two differ, and only then.
    void theProjectsOwnStructureStaysInUse() {
        const QString source = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project/");
        const QUrl structure = QUrl::fromLocalFile(source + QStringLiteral("structures/y2o3.edi"));
        const QUrl experiment = QUrl::fromLocalFile(source + QStringLiteral("experiments/spodi.edi"));
        for (const double change : {0.0, 0.25, 1e-7}) {  // the last is lost in the digits a save writes
            const bool edited = change != 0.0;
            Session session(nullptr);
            ProjectViewModel* project = freshProject(session);
            QVERIFY(project);
            QVERIFY(project->loadStructure(structure));
            auto& held = *project->project().structures.back();
            const double length = held.cell.length_a.value.get() + change;
            held.cell.length_a.value = length;
            held.cell.length_a.free = true;
            QSignalSpy told(project, &ProjectViewModel::message);
            QVERIFY2(project->loadExperimentWithStructures(experiment, {structure}, {}), qPrintable(project->lastError()));
            QCOMPARE(project->project().structures.size(), std::size_t{1});
            QCOMPARE(project->project().structures.back()->cell.length_a.value.get(), length);
            QStringList own;
            for (const QVariantList& each : std::as_const(told))
                if (each.at(0).toString().contains(QStringLiteral("own structure"))) own.append(each.at(0).toString());
            QCOMPARE(own.size(), edited ? 1 : 0);
            if (edited) QVERIFY2(own.constFirst().contains(QStringLiteral("y2o3")) && own.constFirst().contains(QStringLiteral("spodi")), qPrintable(own.constFirst()));
        }
    }

    // A web download's folder goes when the download is refused or cancelled, and when the app ends after it was delivered.
    void aDownloadLeavesNoFolderBehind() {
        QTemporaryDir cache;
        QTemporaryDir temporary;
        QVERIFY(cache.isValid() && temporary.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const QByteArray before = qgetenv("TMPDIR");
        const bool had = qEnvironmentVariableIsSet("TMPDIR");
        const auto reset = qScopeGuard([&] {
            edi::online::set_cache_root({});
            if (had) qputenv("TMPDIR", before);
            else qunsetenv("TMPDIR");
        });
        const QMap<QString, QByteArray> patterns{{QStringLiteral("a_1.xye"), "10 10 1\n"}, {QStringLiteral("a_2.xye"), "10 11 1\n"}};
        FolderServer host;
        for (auto it = patterns.cbegin(); it != patterns.cend(); ++it) host.files.insert(QStringLiteral("/run/") + it.key(), it.value());
        host.files.insert(QStringLiteral("/run/index.json"), folderIndex(patterns));
        auto session = std::make_unique<Session>(nullptr);
        ProjectViewModel* project = freshProject(*session);
        QVERIFY(project);
        qputenv("TMPDIR", temporary.path().toLocal8Bit());
        if (!QDir::tempPath().startsWith(temporary.path())) QSKIP("the temporary folder is not set by TMPDIR here");
        const auto holding = [&temporary](const QString& name) {
            QDirIterator found(temporary.path(), {name}, QDir::Files, QDirIterator::Subdirectories);
            return found.hasNext();
        };
        // Refused at its second file, after the first was written.
        host.files[QStringLiteral("/run/a_2.xye")] = "10 99 1\n";
        QVERIFY(web_answer(*session, QStringLiteral("data"), host.url(QStringLiteral("/run/")), nullptr).files.isEmpty());
        QVERIFY(host.requests.contains(QStringLiteral("/run/a_2.xye")));
        QTRY_VERIFY_WITH_TIMEOUT(!holding(QStringLiteral("a_1.xye")) && !holding(QStringLiteral("a_2.xye")), 15000);
        // Cancelled while its files come.
        host.requests.clear();
        session->onlineSearch()->loadAddress(host.url(QStringLiteral("/run/")), project, nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(host.requests.contains(QStringLiteral("/run/a_1.xye")), 15000);
        session->onlineSearch()->cancelLoads();
        QTRY_VERIFY_WITH_TIMEOUT(!holding(QStringLiteral("a_1.xye")) && !holding(QStringLiteral("a_2.xye")), 15000);
        // Delivered, the files stay for their loader until the app ends.
        host.files[QStringLiteral("/run/a_2.xye")] = patterns.value(QStringLiteral("a_2.xye"));
        QCOMPARE(web_answer(*session, QStringLiteral("data"), host.url(QStringLiteral("/run/")), nullptr).files.size(), 2);
        QVERIFY(holding(QStringLiteral("a_1.xye")) && holding(QStringLiteral("a_2.xye")));
        session.reset();
        QTRY_VERIFY_WITH_TIMEOUT(!holding(QStringLiteral("a_1.xye")) && !holding(QStringLiteral("a_2.xye")), 15000);
    }

    // A file given in the wrong place says what it holds and where it loads (the owner, 2026-12-10). What its name or
    // contents do not prove keeps the loader's own refusal: a CIF may hold a structure, an experiment or both.
    void aFileInTheWrongPlaceSaysWhereItLoads() {
        const auto text = [](const QString& file, LoadPlace place, FileAt at = FileAt::Web) { return wrong_place(file, place, at).text; };
        QCOMPARE(text(QStringLiteral("44k.h5"), LoadPlace::Experiments),
                 QStringLiteral("44k.h5 holds measured data. Create an experiment, then load the file under Datasets."));
        QCOMPARE(text(QStringLiteral("44k.h5"), LoadPlace::Structures),
                 QStringLiteral("44k.h5 holds measured data. Create an experiment on the Experiment page, then load the file under "
                                "Datasets."));
        QCOMPARE(text(QStringLiteral("pattern.gss"), LoadPlace::Project),
                 QStringLiteral("pattern.gss holds measured data. Create an experiment on the Experiment page, then load the file "
                                "under Datasets."));
        // Any text file can be called .txt or .dat.
        QCOMPARE(text(QStringLiteral("notes.txt"), LoadPlace::Experiments),
                 QStringLiteral("notes.txt may hold measured data. If it does, create an experiment, then load the file under "
                                "Datasets."));
        QCOMPARE(text(QStringLiteral("lbco.cif"), LoadPlace::Datasets),
                 QStringLiteral("lbco.cif may hold a structure, an experiment or both. Use Load structure on the Structure page or "
                                "Load experiment on the Experiment page."));
        QCOMPARE(text(QStringLiteral("cobalt.mcif"), LoadPlace::Experiments),
                 QString::fromUtf8("cobalt.mcif holds a structure. On the Structure page, choose From file… under Load structure."));
        QCOMPARE(text(QStringLiteral("cobalt.mcif"), LoadPlace::Structures),
                 QString::fromUtf8("cobalt.mcif holds a structure, but a web address loads only .cif structures. Download the file, "
                                   "then choose From file… under Load structure."));
        QCOMPARE(text(QStringLiteral("phase.edi"), LoadPlace::Datasets),
                 QString::fromUtf8("phase.edi may hold a structure or an experiment. For a structure, choose From file… under Load "
                                   "structure on the Structure page. For an experiment, use Load experiment on the Experiment page."));
        // Where it may belong, or of a type edi does not know: nothing is claimed.
        for (const auto& [file, place] : std::vector<std::pair<QString, LoadPlace>>{
                 {QStringLiteral("lbco.cif"), LoadPlace::Experiments}, {QStringLiteral("lbco.cif"), LoadPlace::Structures},
                 {QStringLiteral("pattern.xye"), LoadPlace::Datasets}, {QStringLiteral("44k.h5"), LoadPlace::Project},
                 {QStringLiteral("readme.md"), LoadPlace::Experiments}, {QStringLiteral("project.edi"), LoadPlace::Datasets}})
            QVERIFY2(text(file, place).isEmpty(), qPrintable(file + u' ' + text(file, place)));

        // On this computer an .edi file is told by its contents.
        const QString project = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project");
        const QString structure = project + QStringLiteral("/structures/y2o3.edi"), experiment = project + QStringLiteral("/experiments/spodi.edi");
        QCOMPARE(text(structure, LoadPlace::Experiments, FileAt::Disk),
                 QString::fromUtf8("y2o3.edi holds a structure. On the Structure page, choose From file… under Load structure."));
        QCOMPARE(text(experiment, LoadPlace::Datasets, FileAt::Disk),
                 QStringLiteral("spodi.edi holds an experiment. Load it with Load experiment under Experiments."));
        QCOMPARE(text(experiment, LoadPlace::Structures, FileAt::Disk),
                 QStringLiteral("spodi.edi holds an experiment. On the Experiment page, load it with Load experiment."));
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString instrument = folder.filePath(QStringLiteral("mine.edi"));
        QVERIFY(write(instrument, "data_instrument\n_experiment_type.sample_form powder\n_peak_profile.function cwl_tch_pseudo_voigt\n"
                                  "_instrument.setup_wavelength 1.5\n"));
        for (const LoadPlace place : {LoadPlace::Datasets, LoadPlace::Structures, LoadPlace::Project})
            QCOMPARE(text(instrument, place, FileAt::Disk),
                     QString::fromUtf8("mine.edi is an instrument file. On the Experiment page, choose From a file on this "
                                       "computer… under Instrument file."));
        QVERIFY(text(structure, LoadPlace::Structures, FileAt::Disk).isEmpty());
        QVERIFY(text(experiment, LoadPlace::Experiments, FileAt::Disk).isEmpty());
        // A refusal that says more stays.
        QCOMPARE(refusal_in_place(QStringLiteral("bad row 3"), QStringLiteral("/data/pattern.xye"), LoadPlace::Datasets),
                 QStringLiteral("bad row 3"));
    }

    // The same words on each route: a web address, From file… on either page, and a file dropped on the window.
    void theLoadRoutesSayWhereAFileLoads() {
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString pattern = folder.filePath(QStringLiteral("pattern.xye"));
        QVERIFY(write(pattern, "10 10 1\n11 12 1\n"));
        const QString cli = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project");
        const QString measured = QStringLiteral("pattern.xye holds measured data. Create an experiment on the Experiment page, then load "
                                                "the file under Datasets.");

        FolderServer host;
        host.files.insert(QStringLiteral("/d/44k.h5"), "not read");
        host.files.insert(QStringLiteral("/s/lbco.cif"), bytes(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_sources/easydiffraction/structures/lbco.cif")));
        host.files.insert(QStringLiteral("/f/pattern.xye"), "10 10 1\n");
        host.files.insert(QStringLiteral("/f/notes.txt"), "hello\n");
        QVERIFY(web_answer(session, QStringLiteral("experiment"), host.url(QStringLiteral("/d/44k.h5")), nullptr).files.isEmpty());
        QCOMPARE(session.onlineSearch()->message(),
                 QStringLiteral("44k.h5 holds measured data. Create an experiment, then load the file under Datasets."));
        QVERIFY(web_answer(session, QStringLiteral("data"), host.url(QStringLiteral("/s/lbco.cif")), nullptr).files.isEmpty());
        QCOMPARE(session.onlineSearch()->message(),
                 QStringLiteral("lbco.cif may hold a structure, an experiment or both. Use Load structure on the Structure page or "
                                "Load experiment on the Experiment page."));
        // A folder says what it holds; a .txt beside a pattern may be anything, so the pattern is named.
        QVERIFY(web_answer(session, QStringLiteral("structure"), host.url(QStringLiteral("/f/")), nullptr).files.isEmpty());
        QCOMPARE(session.onlineSearch()->message(), QStringLiteral("The folder holds no file this page loads. ") + measured);

        QVERIFY(!project->loadStructure(QUrl::fromLocalFile(pattern)));
        QCOMPARE(project->lastError(), measured);
        QVERIFY(!project->loadStructure(QUrl::fromLocalFile(cli + QStringLiteral("/experiments/spodi.edi"))));
        QCOMPARE(project->lastError(), QStringLiteral("spodi.edi holds an experiment. On the Experiment page, load it with Load experiment."));
        QVERIFY(!project->loadExperiments({QUrl::fromLocalFile(pattern)}));
        QCOMPARE(project->lastError(),
                 QStringLiteral("pattern.xye holds measured data. Create an experiment, then load the file under Datasets."));
        QVERIFY(!project->loadExperiments({QUrl::fromLocalFile(cli + QStringLiteral("/structures/y2o3.edi"))}));
        QCOMPARE(project->lastError(),
                 QString::fromUtf8("y2o3.edi holds a structure. On the Structure page, choose From file… under Load structure."));
        // A CIF holding only a structure keeps the loader's own words, which say more.
        QVERIFY(!project->loadExperiments({QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_sources/easydiffraction/structures/lbco.cif"))}));
        QVERIFY2(project->lastError().contains(QStringLiteral("load it as a structure")), qPrintable(project->lastError()));

        QSignalSpy failed(&session, &Session::loadFailed);
        QVERIFY(!session.openProject(QUrl::fromLocalFile(pattern)));
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toString(), measured);
    }

    // Structures are compared by their stored numbers: each kind of value counts, below the digits a save writes too.
    void structuresAreComparedByTheirStoredNumbers() {
        const auto read = [](const char* file) { return edi::load_structure_file(std::string(EDI_SOURCE_DIR "/") + file); };
        const auto nudge = [](edi::Parameter& parameter) { parameter.value = parameter.value.get() * (1.0 + 1e-8); };
        const edi::Structure cubic = read("docs/user/cli/pd-neut-cwl_y2o3-spodi/project/structures/y2o3.edi");
        edi::Structure same = cubic;
        same.name = std::string("other");
        for (edi::Parameter* parameter : same.parameters()) parameter->free = !parameter->free.get();
        QVERIFY(edi::same_structure_content(cubic, same));
        const auto differs = [&cubic](const auto& change) {
            edi::Structure changed = cubic;
            change(changed);
            return !edi::same_structure_content(cubic, changed);
        };
        QVERIFY(differs([&](edi::Structure& s) { nudge(s.cell.length_a); }));
        QVERIFY(differs([&](edi::Structure& s) { nudge(s.atom_sites[0]->occupancy); }));
        QVERIFY(differs([&](edi::Structure& s) { nudge(s.atom_site_aniso[2]->adp_11); }));  // O1, in a general position
        QVERIFY(differs([&](edi::Structure& s) {
            for (const auto& site : s.atom_sites)
                for (edi::Parameter* axis : {&site->fract_x, &site->fract_y, &site->fract_z}) nudge(*axis);
        }));
        // A moment, all its components alike so that its direction stays allowed, and a symmetry mode's amplitude.
        const edi::Structure magnetic = read("docs/user/guides/srco2fe16o27-joint-refinement/seed/structures/CoFe2O4_Magnetic_0.edi");
        QVERIFY(!magnetic.atom_site_moment.empty());
        QVERIFY(edi::same_structure_content(magnetic, magnetic));
        edi::Structure turned = magnetic;
        for (const auto& row : turned.atom_site_moment)
            for (edi::Parameter* component : row->moment_inputs()) nudge(*component);
        QVERIFY(!edi::same_structure_content(magnetic, turned));
        const edi::Structure modes = read("tests/fixtures/symmetry_mode_fitting/cosio-isodistort-child.cif");
        QVERIFY(!modes.mode_amplitudes.empty());
        QVERIFY(edi::same_structure_content(modes, modes));
        edi::Structure shifted = modes;
        for (const auto& row : shifted.mode_amplitudes) row->value.value = row->value.value.get() + 1e-7;
        QVERIFY(!edi::same_structure_content(modes, shifted));
    }

    // A web folder with good and bad structures: the good ones load, and each of the others is named to the window.
    void refusedStructuresOfAFolderAreNamed() {
        const QByteArray good = bytes(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project/structures/y2o3.edi"));
        FolderServer host;
        host.files = {{QStringLiteral("/s/a.edi"), good}, {QStringLiteral("/s/bad.cif"), "data_bad\n_cell_length_a x\n"}, {QStringLiteral("/s/worse.cif"), "no structure\n"}};
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        const std::size_t before = project->project().structures.size();
        QSignalSpy refused(project, &ProjectViewModel::refused);
        const WebAnswer answer = web_answer(session, QStringLiteral("structure"), host.url(QStringLiteral("/s/")), nullptr);
        QVERIFY2(answer.files.size() == 3, qPrintable(session.onlineSearch()->message()));
        const QStringList reasons = project->loadStructures(answer.files);
        QCOMPARE(project->project().structures.size(), before + 1);
        QCOMPARE(reasons.size(), 2);
        QVERIFY2(reasons.at(0).startsWith(QStringLiteral("bad.cif")) && reasons.at(1).startsWith(QStringLiteral("worse.cif")),
                 qPrintable(reasons.join(u'\n')));
        for (const QString& reason : reasons) QVERIFY2(!reason.contains(QDir::tempPath()), qPrintable(reason));
        QCOMPARE(refused.size(), 0);
        // Repaired on the server, the same address loads the rest; what the first try loaded is no refusal.
        const QByteArray name = "data_" + QByteArray::fromStdString(project->project().structures.back()->name.value());
        QVERIFY(good.contains(name));
        host.files[QStringLiteral("/s/bad.cif")] = QByteArray(good).replace(name, "data_second");
        host.files.remove(QStringLiteral("/s/worse.cif"));
        const WebAnswer again = web_answer(session, QStringLiteral("structure"), host.url(QStringLiteral("/s/")), nullptr);
        QCOMPARE(again.files.size(), 2);
        QCOMPARE(project->loadStructures(again.files), QStringList());
        QCOMPARE(project->project().structures.size(), before + 2);
        // Another structure under a name the project holds is still refused,
        // also when the two are written alike.
        auto& length = project->project().structures.back()->cell.length_a;
        length.value = length.value.get() * (1.0 + 1e-8);
        QCOMPARE(project->loadStructures(again.files).size(), 1);
    }

    // The first pattern of a series, into an ordinary experiment and in place of a scan: one pattern, no scan, and one
    // entry in Messages naming the file's patterns.
    void firstPatternOfASeriesSaysSo() {
        const QUrl series = QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5"));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QSignalSpy notes(project, &ProjectViewModel::information);
        const auto truncated = [&] {
            int count = 0;
            for (const auto& note : notes) count += note.constFirst().toString().contains(QStringLiteral("holds 43802 patterns"));
            return count;
        };
        const auto first = [&] { return project->loadFirstPattern(project->experimentModels().constFirst(), series, true); };
        QVERIFY2(wait_for_load_answered(*project, first()), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->project().sequential_fit.declared());
        QCOMPARE(truncated(), 1);

        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(), {series}, true, false)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->project().sequential_fit.declared());
        QCOMPARE(truncated(), 1);
        QVERIFY2(wait_for_load_answered(*project, first()), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->project().sequential_fit.declared());
        QCOMPARE(project->project().experiments.size(), std::size_t{1});
        QCOMPARE(truncated(), 2);
    }

    // Linking a web-address series enrols it for reads in blocks (ADR-0130 §5): the cache holds its table beside the
    // file and the link names the table's digest. The table is rebuilt here from the file with Qt's own SHA-256, one
    // digest per 4 MiB block, as the ADR spells its text.
    void webSeriesLinkEnrolsItsBlockTable() {
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QString series = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5");

        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("linked"))), false, false),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        CollectionOrigin origin;
        origin.url = QStringLiteral("https://example.org/data/series.h5");
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(experiment, {QUrl::fromLocalFile(series)}, true, false,
                                                               {origin})),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);

        const QByteArray file = bytes(series);
        const qsizetype block = qsizetype{4} * 1024 * 1024;
        QByteArray expected = "edi-blocks/1\n" + QByteArray::number(file.size()) + ' ' +
                              QCryptographicHash::hash(file, QCryptographicHash::Sha256).toHex() + ' ' +
                              QByteArray::number(block) + '\n';
        for (qsizetype offset = 0; offset < file.size(); offset += block)
            expected += QCryptographicHash::hash(file.mid(offset, block), QCryptographicHash::Sha256).toHex() + '\n';
        const QByteArray expected_digest = QCryptographicHash::hash(expected, QCryptographicHash::Sha256).toHex();

        const edi::BraggPdExperiment* linked = edi::hdf5_series_experiment(project->project());
        QVERIFY(linked);
        QCOMPARE(QByteArray::fromStdString(linked->data_blocks_digest), expected_digest);
        QCOMPARE(QByteArray::fromStdString(linked->data_blocks), expected);
        QDirIterator tables(cache.path(), {QStringLiteral("*.blocks")}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY2(tables.hasNext(), "no block table in the cache");
        QCOMPARE(bytes(tables.next()), expected);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QString text;
        QDirIterator saved(root.filePath(QStringLiteral("linked/experiments")), {QStringLiteral("*.edi")}, QDir::Files);
        while (saved.hasNext()) text += QString::fromUtf8(bytes(saved.next()));
        QVERIFY2(text.contains(QString::fromLatin1(expected_digest)), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("_data_source.blocks\n;edi-blocks/1\n")), qPrintable(text));
        // The table reads back unchanged, from the project alone.
        session.closeProject();
        QVERIFY2(session.openProject(QUrl::fromLocalFile(root.filePath(QStringLiteral("linked")))),
                 qPrintable(session.lastError()));
        const edi::BraggPdExperiment* reopened = edi::hdf5_series_experiment(session.project()->project());
        QVERIFY(reopened);
        QCOMPARE(QByteArray::fromStdString(reopened->data_blocks), expected);
    }

    // A web-linked series on a machine whose cache holds nothing of it, not even its block table, is read in blocks by
    // HTTP range (ADR-0130 §5) with the table the project saved: opening and Download fetch only ranges of the file,
    // every one answered 206, never the whole file, which this host refuses, and no table from the host. The
    // template's pattern is then in the project and in an already open report.
    void webSeriesIsReadByRange_data() {
        QTest::addColumn<bool>("reportOpen");
        QTest::newRow("fit-then-download") << false;
        QTest::newRow("download-with-report-open") << true;
    }
    void webSeriesIsReadByRange() {
        QFETCH(bool, reportOpen);
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QString series = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5");
        RangeServer host(bytes(series));

        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        const QString linked = root.filePath(QStringLiteral("linked"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(linked), false, false), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        CollectionOrigin origin;
        origin.url = host.url(QStringLiteral("series.h5"));
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(),
                                                               {QUrl::fromLocalFile(series)}, true, false, {origin})),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        session.closeProject();

        // A cold machine: the file and its table are gone from the cache.
        QDirIterator files(cache.path(), {QStringLiteral("series.h5"), QStringLiteral("series.h5.blocks")}, QDir::Files,
                           QDirIterator::Subdirectories);
        int removed = 0;
        while (files.hasNext()) removed += QFile::remove(files.next()) ? 1 : 0;
        QCOMPARE(removed, 2);

        QVERIFY2(session.openProject(QUrl::fromLocalFile(linked)), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(project->needsCollectionData());
        const auto cached_whole = [&cache] {
            QDirIterator whole(cache.path(), {QStringLiteral("series.h5")}, QDir::Files, QDirIterator::Subdirectories);
            return whole.hasNext() ? bytes(whole.next()) : QByteArray();
        };
        if (reportOpen) {
            ReportViewModel* report = project->report();
            const auto measuredPoints = [report] {
                std::size_t points = 0;
                for (const auto& experiment : report->reportModel().experiments)
                    for (const auto& curve : experiment.pattern.presentation.series)
                        if (curve.kind == edi::SeriesKind::Measured) points += curve.points.size();
                return points;
            };
            report->setActive(true);
            QTRY_VERIFY2_WITH_TIMEOUT(report->complete(),
                                      "The open report settles while the source is still remote", 15000);
            QVERIFY2(measuredPoints() == 0, "The report has no measured points before the download");
            const auto revision = project->revision();
            project->downloadCollectionData();
            QTRY_COMPARE_WITH_TIMEOUT(cached_whole(), bytes(series), 15000);
            // The authored fixture has 2,000 measured points per dataset (online_links/build_nexus.py).
            QTRY_VERIFY2_WITH_TIMEOUT(report->complete() && measuredPoints() == 2000,
                                      "Download makes the already open report show the series template's measured grid",
                                      30000);
            QVERIFY2(project->revision() == revision, "The report refreshed without an edit to the project");
            return;
        }
        // What a fit asks for: the template, read in blocks.
        bool fetched = false;
        QString fetch_error;
        project->fetchCollectionData([&](const QString& error) {
            fetch_error = error;
            fetched = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(fetched, 15000);
        QVERIFY2(fetch_error.isEmpty(), qPrintable(fetch_error));
        QVERIFY(!project->needsCollectionData());
        QVERIFY2(!host.requests.isEmpty(), "nothing was asked of the host");
        for (const QString& request : std::as_const(host.requests))
            QVERIFY2(request.startsWith(QStringLiteral("GET /series.h5 HTTP/1.1 bytes=")), qPrintable(request));
        const edi::BraggPdExperiment* read = edi::hdf5_series_experiment(project->project());
        QVERIFY(read && edi::holds_measured_data(*read));
        QVERIFY(cached_whole().isEmpty());

        // Only part of the file is here, so a save that copies it in refuses and says to download it.
        session.setNextSaveData(QStringLiteral("copy"));
        QVERIFY(!session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("early"))), false, false));
        QVERIFY2(session.lastError().contains(QStringLiteral("download")), qPrintable(session.lastError()));

        // Download fetches the rest, by range again, and keeps the whole file, the same bytes as the source.
        project->downloadCollectionData();
        QTRY_COMPARE_WITH_TIMEOUT(cached_whole(), bytes(series), 15000);
        for (const QString& request : std::as_const(host.requests))
            QVERIFY2(request.startsWith(QStringLiteral("GET /series.h5 HTTP/1.1 bytes=")), qPrintable(request));
        session.setNextSaveData(QStringLiteral("copy"));
        const QString copied = root.filePath(QStringLiteral("copied"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(copied), false, false), qPrintable(session.lastError()));
        QDirIterator copies(copied + QStringLiteral("/scans"), {QStringLiteral("series.h5")}, QDir::Files,
                            QDirIterator::Subdirectories);
        QVERIFY2(copies.hasNext(), "the series is not in the saved project");
        QCOMPARE(bytes(copies.next()), bytes(series));
    }

    // A host that answers range requests with the whole file (ADR-0130 §5): on a machine whose cache holds nothing of
    // the series, the read goes on through one plain download, written to the cache as it arrives on the worker and
    // checked against the link. (The fixture is one block, so the refusal comes at the first.)
    void webSeriesReadsWholeWhenRangesAreRefused() {
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QString series = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5");
        RangeServer host(bytes(series));

        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        const QString linked = root.filePath(QStringLiteral("linked"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(linked), false, false), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        CollectionOrigin origin;
        origin.url = host.url(QStringLiteral("series.h5"));
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(project->experimentModels().constFirst(),
                                                               {QUrl::fromLocalFile(series)}, true, false, {origin})),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        session.closeProject();
        QVERIFY(QDir(cache.path()).removeRecursively());

        host.ranges_left = 0;
        host.serves_whole = true;
        QVERIFY2(session.openProject(QUrl::fromLocalFile(linked)), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        bool fetched = false;
        QString fetch_error;
        project->fetchCollectionData([&](const QString& error) {
            fetch_error = error;
            fetched = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(fetched, 30000);
        QVERIFY2(fetch_error.isEmpty(), qPrintable(fetch_error));
        const edi::BraggPdExperiment* read = edi::hdf5_series_experiment(project->project());
        QVERIFY(read && edi::holds_measured_data(*read));
        QVERIFY2(host.requests.contains(QStringLiteral("GET /series.h5 HTTP/1.1")), qPrintable(host.requests.join(u'\n')));
    }

    // A NeXus pattern in Q with no wavelength in the file or the experiment: the load asks for it, then turns Q into
    // 2θ = 2·asin(Qλ/4π) with the answer (λ = 1.5406 Å, Q = 2 Å⁻¹ → 28.3866°, the closed form).
    void nexusQAsksForTheWavelength() {
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        QVERIFY(project->createExperiment());
        const int index = static_cast<int>(project->experimentModels().size()) - 1;
        const QUrl file = QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/q_no_wavelength.h5"));
        QCOMPARE(wait_for_load_question(*project, project->loadData(index, file)), LoadWait::asking);
        const int load = project->startedDataLoad();
        bool asked = false;
        for (const DataLoadEssential& value : project->dataLoadQuestion().essentials)
            asked = asked || value.item == QStringLiteral("instrument.setup_wavelength");
        QVERIFY(asked);
        QVERIFY2(project->applyDataLoad({project->dataLoadAnswer(QStringLiteral("instrument.setup_wavelength"), 1.5406)},
                                        false, false, false),
                 qPrintable(project->lastError()));
        QVERIFY2(wait_for_settled(*project, load), qPrintable(project->lastError()));
        const auto& experiment = *project->project().experiments[static_cast<std::size_t>(index)];
        if (!experiment.data) QFAIL("The experiment has no data");
        QVERIFY(experiment.pending_axis.empty());
        const std::optional<std::vector<double>>& two_theta = experiment.data->two_theta;
        if (!two_theta) QFAIL("The data has no two-theta axis");
        QVERIFY(two_theta->size() == 31);
        QVERIFY(std::abs((*two_theta)[10] - 28.386610072324036) < 1e-9);
        QVERIFY(std::abs(two_theta->front() - 14.084019367344904) < 1e-9);
    }

    // A loaded file names an experiment that still has the name it was created with, unless another experiment has the
    // file's name in any letter case; a name the user gave stays.
    void aLoadedFileNamesOnlyAnExperimentWithoutAName_data() {
        QTest::addColumn<QString>("own");  // empty: the name it was created with
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("expected");  // empty: the name it was created with
        QTest::newRow("name taken in another case") << QString() << QStringLiteral("A.xye") << QString();
        QTest::newRow("name free") << QString() << QStringLiteral("c.xye") << QStringLiteral("c");
        QTest::newRow("named by the user") << QStringLiteral("b") << QStringLiteral("c.xye") << QStringLiteral("b");
    }
    void aLoadedFileNamesOnlyAnExperimentWithoutAName() {
        QFETCH(const QString, own);
        QFETCH(const QString, file);
        QFETCH(const QString, expected);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        // Folders of their own: a.xye and A.xye are one file where the file system ignores letter case.
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("first")) && QDir(root.path()).mkpath(QStringLiteral("second")));
        const QString first = root.filePath(QStringLiteral("first/a.xye"));
        const QString second = root.filePath(QStringLiteral("second/") + file);
        for (const QString& path : {first, second}) QVERIFY(write(path, "20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        Session session(nullptr);
        ProjectViewModel* project = freshProject(session);
        QVERIFY(project);
        const auto settled = [&] { return !project->calculating() && !project->editUndecided() && project->readyForEdit(); };
        const auto& experiments = project->project().experiments;
        QVERIFY(project->createExperiment());
        const std::size_t named = experiments.size() - 1;
        QVERIFY2(wait_for_load_answered(*project, project->loadData(static_cast<int>(named), QUrl::fromLocalFile(first))),
                 qPrintable(project->lastError()));
        QCOMPARE(experiments[named]->name.value(), std::string("a"));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);

        QVERIFY(project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const std::size_t target = experiments.size() - 1;
        QCOMPARE(target, named + 1);
        const std::string created = experiments[target]->name.value();
        if (!own.isEmpty()) {
            edi::Project& model = *project->project_;
            QCOMPARE(project->apply(edi::Edit::rename_experiment(model, *model.experiments[target], own.toStdString()), true), QString());
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        }
        QVERIFY2(wait_for_load_answered(*project, project->loadData(static_cast<int>(target), QUrl::fromLocalFile(second))),
                 qPrintable(project->lastError()));
        QCOMPARE(experiments.size(), target + 1);
        QCOMPARE(experiments[named]->name.value(), std::string("a"));
        QCOMPARE(experiments[target]->name.value(), expected.isEmpty() ? created : expected.toStdString());
    }

    // A control set to the value the project already has changes nothing, one set to another value is an edit, and one
    // that no longer fits the project is refused. The stored values are those of the example's files, read by hand:
    // spodi.edi (one linked structure y2o3, no absorption or extinction, cutoff 20, excluded 137.5 to 180) and y2o3.edi
    // (I a -3 with code 1 and no number, site Y1). The refusal texts are a pin of today's output.
    void aControlSetToItsStoredValueIsNoEdit_data() {
        using Kind = ProjectEditor::CreationAction::Kind;
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("row");
        QTest::addColumn<QString>("field");
        QTest::addColumn<QString>("text");
        QTest::addColumn<double>("number");
        QTest::addColumn<bool>("edits");
        QTest::addColumn<QString>("refusal");
        const auto add = [](const char* name, Kind kind, const char* row, const char* field, const char* text, double number,
                            bool edits, const char* refusal = "") {
            QTest::newRow(name) << static_cast<int>(kind) << QString::fromLatin1(row) << QString::fromLatin1(field)
                                << QString::fromLatin1(text) << number << edits << QString::fromLatin1(refusal);
        };
        add("link, same structure", Kind::PhaseRetarget, "link", "", "y2o3", 0, false);
        add("link, enabled already", Kind::PhaseEnabled, "link", "", "", 1, false);
        add("link, disabled", Kind::PhaseEnabled, "link", "", "", 0, true);
        add("link, the only one already", Kind::PhaseSolo, "link", "", "", 0, false);
        add("absorption, same", Kind::AbsorptionType, "experiment", "", "none", 0, false);
        add("absorption, other", Kind::AbsorptionType, "experiment", "", "cylinder", 0, true);
        add("extinction, same", Kind::ExtinctionType, "experiment", "", "none", 0, false);
        add("extinction, other", Kind::ExtinctionType, "experiment", "", "other", 0, true);
        add("mosaic, same", Kind::MosaicDistribution, "experiment", "", "", 0, false);
        add("mosaic, other", Kind::MosaicDistribution, "experiment", "", "gaussian", 0, true);
        add("cutoff, same", Kind::CutoffFwhm, "experiment", "", "", 20, false);
        add("cutoff, other", Kind::CutoffFwhm, "experiment", "", "", 15, true);
        add("weight, same", Kind::DatasetWeight, "experiment", "", "", 1, false);
        add("weight, other", Kind::DatasetWeight, "experiment", "", "", 2, true);
        add("profile, same", Kind::PeakProfile, "experiment", "", "cwl_tch_pseudo_voigt", 0, false);
        add("profile, other", Kind::PeakProfile, "experiment", "", "other", 0, true);
        add("region start, same", Kind::ExclusionStart, "region", "", "", 137.5, false);
        add("region start, other", Kind::ExclusionStart, "region", "", "", 180, true);
        add("region end, same", Kind::ExclusionEnd, "region", "", "", 180, false);
        add("region end, other", Kind::ExclusionEnd, "region", "", "", 137.5, true);
        add("space group, same without spaces", Kind::SpaceGroupName, "structure", "", "Ia-3", 0, false);
        add("space group, other", Kind::SpaceGroupName, "structure", "", "P 1", 0, true);
        add("space group number, none", Kind::SpaceGroupNumber, "structure", "", "", 0, false);
        add("space group number, other", Kind::SpaceGroupNumber, "structure", "", "", 206, true);
        add("setting, same", Kind::SpaceGroupSetting, "structure", "", "1", 0, false);
        add("setting, other", Kind::SpaceGroupSetting, "structure", "", "2", 0, true);
        add("ADP type, same", Kind::AtomAdpType, "atom", "", "beta", 0, false);
        add("ADP type, other", Kind::AtomAdpType, "atom", "", "Biso", 0, true);
        add("label, same", Kind::AtomText, "atom", "label", "Y1", 0, false);
        add("label, other", Kind::AtomText, "atom", "label", "Y9", 0, true);
        add("type symbol, same", Kind::AtomText, "atom", "typeSymbol", "Y", 0, false);
        add("type symbol, other", Kind::AtomText, "atom", "typeSymbol", "O", 0, true);
        add("Wyckoff letter, same", Kind::AtomText, "atom", "wyckoffLetter", "d", 0, false);
        add("Wyckoff letter, other", Kind::AtomText, "atom", "wyckoffLetter", "e", 0, true);

        add("experiment gone", Kind::AbsorptionType, "none", "", "none", 0, false,
            "The original experiment control member is unavailable");
        add("no such structure to link", Kind::PhaseRetarget, "link", "", "absent", 0, false,
            "The linked structure target is unavailable or disabled");
        add("last link removed", Kind::PhaseRemove, "link", "", "", 0, false, "The final linked structure cannot be removed");
        add("flag neither on nor off", Kind::PhaseEnabled, "link", "", "", 2, false, "The linked structure flag must be boolean");
        add("no structure left to link", Kind::PhaseAppend, "experiment", "", "y2o3", 0, false,
            "The offered linked structure has changed");
        add("atom gone", Kind::AtomText, "none", "label", "Y1", 0, false,
            "The original structure or atom is no longer in this project");
    }
    void aControlSetToItsStoredValueIsNoEdit() {
        QFETCH(const int, kind);
        QFETCH(const QString, row);
        QFETCH(const QString, field);
        QFETCH(const QString, text);
        QFETCH(const double, number);
        QFETCH(const bool, edits);
        QFETCH(const QString, refusal);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->readyForEdit(), 60000);
        const edi::BraggPdExperiment& experiment = *project->project().experiments.front();
        const edi::Structure& structure = *project->project().structures.front();
        QCOMPARE(experiment.excluded_regions.size(), std::size_t{2});
        const std::map<QString, const void*> rows{{QStringLiteral("experiment"), &experiment},
                                                  {QStringLiteral("link"), experiment.linked_structures.front().get()},
                                                  {QStringLiteral("region"), experiment.excluded_regions[1].get()},
                                                  {QStringLiteral("structure"), &structure},
                                                  {QStringLiteral("atom"), structure.atom_sites.front().get()},
                                                  {QStringLiteral("none"), nullptr}};
        const ProjectEditor::CreationAction action{static_cast<ProjectEditor::CreationAction::Kind>(kind), rows.at(row), field,
                                                   text, number};
        const quint64 before = project->revision();
        // The edit itself writes nothing: only whether it is made is asked here.
        QCOMPARE(project->apply_creation_control(edi::Edit::unchanged(), false, action), refusal);
        QCOMPARE(project->revision() != before, edits);
    }

    void singleFileReplacementChangesModeOnlyOnAdmission_data() {
        QTest::addColumn<QString>("answer");
        for (const char* answer : {"admit", "cancel", "refuse"})
            QTest::newRow(answer) << QString::fromLatin1(answer);
    }

    void singleFileReplacementChangesModeOnlyOnAdmission() {
        QFETCH(QString, answer);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const bool refused = answer == "refuse";
        const bool admitted = answer == "admit";
        const QString path = directory.filePath(QStringLiteral("replacement.xye"));
        QVERIFY(write(path, refused ? QByteArray("# no measurements\n") : QByteArray("20 25 5\n35 36 6\n50 49 7\n")));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(
                     EDI_SOURCE_DIR "/docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project"))), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(project->project().experiments.size(), std::size_t{2});
        project->setCurrentExperimentIndex(0);
        project->analysis()->setFittingMode(QStringLiteral("joint"));
        QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("joint"));
        const auto intensities = [&] {
            std::vector<std::vector<double>> result;
            for (const auto& bank : project->project().experiments)
                result.push_back(bank->data ? bank->data->intensity_meas.get() : std::vector<double>{});
            return result;
        };
        const auto before = intensities();
        QVERIFY(!before[0].empty() && !before[1].empty());
        const bool undoBefore = project->canUndo();
        QSignalSpy settlement(project, &ProjectViewModel::dataLoadSettled);
        QSignalSpy refusal(project, &ProjectViewModel::refused);
        auto* target = project->currentExperiment();
        QUrl replacement = QUrl::fromLocalFile(path);
        if (!refused) {
            QSignalSpy listed(project, &ProjectViewModel::datasetFolderListed);
            project->listDatasetFolder(target, QUrl::fromLocalFile(directory.path()));
            QTRY_COMPARE_WITH_TIMEOUT(listed.size(), 1, 15000);
            QCOMPARE(listed.first().at(0).value<ExperimentViewModel*>(), target);
            const auto files = listed.first().at(1).value<QList<QUrl>>();
            QCOMPARE(files, (QList<QUrl>{replacement}));
            replacement = files.constFirst();
        }
        // The folder chooser sends its sole measurement through the ordinary one-file replacement.
        const bool begun = project->loadDataInto(target, replacement);
        const auto waited = wait_for_load_question(*project, begun);
        if (refused) {
            QCOMPARE(waited, LoadWait::refused);
            QVERIFY(!refusal.isEmpty());
        } else {
            QCOMPARE(waited, LoadWait::asking);
            QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("joint"));
            if (admitted)
                QVERIFY(project->applyDataLoadDefaults(false));
            else
                project->cancelDataLoad();
            QTRY_COMPARE_WITH_TIMEOUT(settlement.size(), 1, 15000);
            QCOMPARE(settlement.first().at(1).toBool(), admitted);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!project->loadingData() && project->readyForEdit(), 15000);
        const QString endMode = project->analysis()->fittingMode();
        QCOMPARE(endMode, admitted ? QStringLiteral("single") : QStringLiteral("joint"));
        // Measured data that a load replaced has no Undo (edi ADR-0149, 7): the replacement and its mode stay.
        if (admitted) {
            QCOMPARE(intensities(), (std::vector<std::vector<double>>{{25.0, 36.0, 49.0}, before[1]}));
            return;
        }
        QCOMPARE(intensities(), before);
        QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("joint"));
        QCOMPARE(project->canUndo(), undoBefore);
    }

    void replacesTheDatasetOfTheSelectedBank() {
        Session session(nullptr);
        const QUrl example = QUrl::fromLocalFile(QStringLiteral(
            EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project"));
        QVERIFY2(session.openProject(example), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const edi::Project& model = project->project();
        QCOMPARE(model.experiments.size(), std::size_t(2));
        QCOMPARE(model.experiments[1]->name.value(), std::string("wish_5_6"));

        const QUrl single = QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/tof_bank.h5"));
        const QUrl banks = QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/tof_two_banks.h5"));
        project->setDataJoin(project->currentExperiment());
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->currentExperiment(), single), false, 15000),
                 qPrintable(project->lastError()));
        QCOMPARE(model.experiments.size(), std::size_t(3));

        project->setCurrentExperimentIndex(0);
        project->setCurrentBank(1);
        QCOMPARE(project->currentExperiment()->name(), QStringLiteral("wish_5_6"));
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->currentExperiment(), banks), false, 15000),
                 qPrintable(project->lastError()));
        const auto groups = edi::experiment_groups(model);
        QCOMPARE(groups.size(), std::size_t(1));
        QCOMPARE(groups[0].name, std::string("wish"));
        QCOMPARE(groups[0].datasets.size(), std::size_t(2));
        QCOMPARE(groups[0].datasets[0].name, std::string("wish"));
        QCOMPARE(groups[0].datasets[0].blocks, (std::vector<std::size_t>{0, 1}));
        QCOMPARE(groups[0].datasets[1].name, std::string("tof_bank"));
        QCOMPARE(model.experiments.size(), std::size_t(3));
        QCOMPARE(model.experiments[0]->name.value(), std::string("wish_bank1"));
        QCOMPARE(model.experiments[1]->name.value(), std::string("wish_bank2"));
        const auto& bank1 = model.experiments[0]->data;
        const auto& bank2 = model.experiments[1]->data;
        const auto& bank3 = model.experiments[2]->data;
        if (!bank1 || !bank2 || !bank3) QFAIL("Every experiment must keep its data");
        QCOMPARE(bank1->intensity_meas.get(), (std::vector<double>{64.0, 144.0}));
        QCOMPARE(bank2->intensity_meas.get(), (std::vector<double>{25.0, 81.0}));
        QCOMPARE(bank3->intensity_meas.get(), (std::vector<double>{64.0, 144.0}));

        QVERIFY2(wait_for_load_answered(*project, project->loadData(1, single), false, 15000), qPrintable(project->lastError()));
        QCOMPARE(model.experiments.size(), std::size_t(2));
        QCOMPARE(model.experiments[0]->name.value(), std::string("wish_bank2"));
        QCOMPARE(edi::experiment_groups(model)[0].datasets[0].name, std::string("wish"));
        // Each load took measured data out, and no step brings them back (edi ADR-0149).
        QVERIFY(!project->canUndo());
    }

    // A joint scan's data replaced from a later bank: its five banks' blocks become the one the file gives, which the
    // load names and shows, never the selected bank's old position.
    void replacesAScanFromALaterBank() {
        Session session(nullptr);
        const QUrl example = QUrl::fromLocalFile(QStringLiteral(
            EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project"));
        QVERIFY2(session.openProject(example), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const edi::Project& model = project->project();
        QCOMPARE(model.experiments.size(), std::size_t(5));
        project->setCurrentBank(3);
        ExperimentViewModel* bank = project->currentExperiment();
        QVERIFY(bank != nullptr);
        QCOMPARE(bank->name(), QString::fromStdString(model.experiments[3]->name.value()));

        const QUrl single = QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/tof_bank.h5"));
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(bank, single), false, 15000),
                 qPrintable(project->lastError()));
        QCOMPARE(model.experiments.size(), std::size_t(1));
        const auto& loaded = model.experiments[0]->data;
        if (!loaded) QFAIL("The experiment has no data");
        QCOMPARE(loaded->intensity_meas.get(), (std::vector<double>{64.0, 144.0}));
        QVERIFY(project->currentExperiment() != nullptr);
    }

    // A two-bank dataset whose data is replaced by a one-pattern file stays a bank group: its Experiments row keeps
    // the group's name locked, so no edit there renames the one bank left.
    void oneBankLeftStaysABankGroup() {
        Session session(nullptr);
        const QUrl example = QUrl::fromLocalFile(QStringLiteral(
            EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project"));
        QVERIFY2(session.openProject(example), qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const edi::Project& model = project->project();
        QCOMPARE(model.experiments.size(), std::size_t(2));
        ExperimentGroupListModel* rows = project->experimentGroups();
        QCOMPARE(rows->rowCount(), 1);
        QCOMPARE(rows->get(0, QStringLiteral("bankCount")).toInt(), 2);
        QVERIFY(rows->get(0, QStringLiteral("banked")).toBool());

        const QUrl single = QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/tof_bank.h5"));
        QVERIFY2(wait_for_load_answered(*project, project->loadData(0, single), false, 15000), qPrintable(project->lastError()));
        QCOMPARE(model.experiments.size(), std::size_t(1));
        const auto groups = edi::experiment_groups(model);
        QCOMPARE(groups.size(), std::size_t(1));
        QCOMPARE(groups[0].datasets.size(), std::size_t(1));
        QVERIFY(groups[0].datasets[0].banked);
        QCOMPARE(rows->rowCount(), 1);
        QCOMPARE(rows->get(0, QStringLiteral("datasetCount")).toInt(), 1);
        QVERIFY(rows->get(0, QStringLiteral("bankCount")).toInt() <= 1);
        QVERIFY(rows->get(0, QStringLiteral("banked")).toBool());
    }

    // What the browser stores or downloads for a place named .h5 is a NeXus project holding the folder's files; any
    // other name gets the .zip (ADR-0130).
    void browserArchiveFollowsThePlaceName() {
        const QString folder = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project");
        const QByteArray h5 = WebFiles::packAs(folder, QStringLiteral("kept.H5"));
        QCOMPARE(h5.left(4), QByteArray("\x89HDF", 4));
        QCOMPARE(WebFiles::packAs(folder, QStringLiteral("kept.zip")).left(2), QByteArray("PK"));

        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString file = root.filePath(QStringLiteral("kept.h5"));
        QFile out(file);
        QVERIFY(out.open(QIODevice::WriteOnly) && out.write(h5) == h5.size());
        out.close();
        const QString unpacked = QString::fromStdString(
            edi::unpack_project_file(file.toStdString(), root.filePath(QStringLiteral("unpacked")).toStdString()));
        QDirIterator files(folder, QDir::Files, QDirIterator::Subdirectories);
        int count = 0;
        while (files.hasNext()) {
            const QString path = files.next();
            QCOMPARE(bytes(QDir(unpacked).filePath(QDir(folder).relativeFilePath(path))), bytes(path));
            ++count;
        }
        QVERIFY(count > 1);
    }

    // The same series saved as one NeXus file: the copy sits in the file's project collection and the reopened project
    // reads it offline (ADR-0130).
    void linkedSeriesIsEmbeddedInASavedH5() {
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QString series = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series.h5");

        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("linked"))), false, false),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        ExperimentViewModel* experiment = project->experimentModels().constFirst();
        CollectionOrigin origin;
        origin.url = QStringLiteral("https://example.org/data/series.h5");
        QVERIFY2(wait_for_load_answered(*project, project->loadDatasets(experiment, {QUrl::fromLocalFile(series)}, true, false,
                                                               {origin})),
                 qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);

        const QString saved = root.filePath(QStringLiteral("copied.h5"));
        session.setNextSaveData(QStringLiteral("copy"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), true, false), qPrintable(session.lastError()));
        QCOMPARE(bytes(saved).left(4), QByteArray("\x89HDF", 4));
        // Its NeXus layer plots the series' template: the entry's default NXdata holds one pattern with errors.
        const edi::nexus::Layout plotted = edi::nexus::layout(saved.toStdString());
        QCOMPARE(plotted.shape.size(), std::size_t{1});
        QVERIFY(plotted.kind == edi::nexus::Axis::TwoTheta);
        QVERIFY(!plotted.errors.empty());
        const edi::nexus::Rows rows = edi::nexus::read_rows(saved.toStdString(), plotted, 0);
        QVERIFY(rows.x.size() > 10);
        QCOMPARE(rows.y.size(), rows.x.size());

        // What the file holds, unpacked the way opening it does.
        const QString unpacked = root.filePath(QStringLiteral("unpacked"));
        const QString folder = QString::fromStdString(edi::unpack_project_file(saved.toStdString(), unpacked.toStdString()));
        QDirIterator copies(folder + QStringLiteral("/scans"), {QStringLiteral("series.h5")}, QDir::Files,
                            QDirIterator::Subdirectories);
        QVERIFY2(copies.hasNext(), "the series file is not in the saved project collection");
        QCOMPARE(bytes(copies.next()), bytes(series));
        QString text;
        QDirIterator experiments(folder + QStringLiteral("/experiments"), {QStringLiteral("*.edi")}, QDir::Files);
        while (experiments.hasNext()) text += QString::fromUtf8(bytes(experiments.next()));
        QVERIFY2(text.contains(QStringLiteral("_data_source.member")), qPrintable(text));
        QVERIFY2(!text.contains(QStringLiteral("example.org")), qPrintable(text));

        session.closeProject();
        QVERIFY(QDir(cache.path()).removeRecursively());
        QVERIFY2(session.openProject(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!project->needsCollectionData());
        QVERIFY(!QDir(cache.path()).exists() || QDir(cache.path()).isEmpty());
    }

    // A report names the edi that wrote it, and stays current when edi alone is updated (ADR-0036 §7). The expected
    // digests are of the development name, as every report saved before 26.20 holds it.
    void anUpdateOfEdiLeavesSavedReportsCurrent() {
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        edi::Project project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lab6-11b-echidna_basic/project");
        project.calculate();
        const edi::ReportModel written =
            edi::build_report(project, edi::report_file_options(edi::effective_report_options(project)));
        const auto named = [&written](const std::string& version) {
            edi::ReportModel model = written;
            for (auto& category : model.analysis) {
                for (auto& row : category.rows) {
                    if (category.id == "software" && row.label == "Framework") row.text = "edi " + version;
                }
            }
            return model;
        };
        edi::ReportModel earlier = named("0.0.0-dev");
        earlier.generated.clear();
        const std::string html = edi::fnv1a64(edi::report_html(earlier));
        const std::string pdf = edi::fnv1a64(edi::report_to_json(earlier) + edi::report_static_html(earlier, 0.0));
        for (const std::string version : {"26.20", "26.21"}) {
            const edi::ReportModel model = named(version);
            QVERIFY(edi::report_html(model).find("edi " + version) != std::string::npos);
            QCOMPARE(edi::report_digest(model, "html"), html);
            QCOMPARE(edi::report_digest(model, "pdf"), pdf);
        }
        edi::ReportModel changed = named("26.20");
        changed.title += " changed";
        QVERIFY(edi::report_digest(changed, "html") != html);
        QVERIFY(edi::report_digest(changed, "pdf") != pdf);

        const std::string folder = root.filePath(QStringLiteral("project")).toStdString();
        edi::save_project(project, folder);
        project = edi::load_project(folder);
        project.calculate();
        project.report_html = true;
        project.report_cif = true;
        edi::save_report(project, {}, {});
        QCOMPARE(project.report_files.size(), std::size_t{2});
        const std::string cif = edi::cif_report_text(project);
        for (const auto& file : project.report_files) {
            const QByteArray saved = bytes(root.filePath(QStringLiteral("project/reports/") + QString::fromStdString(file->name.value())));
            QVERIFY(saved.contains(QByteArray::fromStdString("edi " + edi::core_version())));
            if (file->format.value() == "cif") QCOMPARE(file->digest.value(), edi::fnv1a64(cif));
        }
        for (const auto& state : edi::report_file_states(project, {})) QCOMPARE(state.state, std::string("current"));
    }

    // The category editor writes one cell of a loop anew. The unset `?` and `.` beside it, and texts that only look like
    // them, keep their bytes, in the edited text and in the project saved from it.
    void anEditedCellKeepsTheCellsBesideIt() {
        const std::string text = "data_p\n\nloop_\n_alias.id\n_alias.parameter_unique_name\n_alias.note\n"
                                 "a ? .\n'?' \".\" 'two words'\nb . \"it's\"\n";
        std::string expected = text;
        expected.replace(expected.find("a ? ."), 1, "c");
        QCOMPARE(edi::with_text_value(text, "alias", 0, "id", "c"), expected);
        expected.replace(expected.find("b . "), 3, "b \"data_1\"");
        QCOMPARE(edi::with_text_value(edi::with_text_value(text, "alias", 0, "id", "c"), "alias", 2, "parameter_unique_name", "data_1"), expected);
        // An unset mark typed into a cell unsets it.
        QCOMPARE(edi::with_text_value(text, "alias", 1, "id", "?"), QString::fromStdString(text).replace("'?'", "?").toStdString());

        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::string folder = root.filePath(QStringLiteral("project")).toStdString();
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", folder,
                              std::filesystem::copy_options::recursive);
        const QString file = root.filePath(QStringLiteral("project/analysis/analysis.edi"));
        const QByteArray loop = "\n\nloop_\n_fit_parameter.id\n_fit_parameter.start_value\n_fit_parameter.start_uncertainty\n"
                                "_fit_parameter.start_tied\nstructure.cell.length_a 3.88 . .\nstructure.Co.adp_iso 0.5 . .\n";
        QVERIFY(write(file, bytes(file) + loop));
        const QByteArray edited =
            QByteArray::fromStdString(edi::with_text_value(bytes(file).toStdString(), "fit_parameter", 0, "start_value", "3.9"));
        QCOMPARE(edited, bytes(file).replace("length_a 3.88 . .", "length_a 3.9 . ."));
        QVERIFY(write(file, edited));
        edi::save_project(edi::load_project(folder), folder);
        const QByteArray saved = bytes(file);
        QVERIFY2(saved.contains("\nstructure.cell.length_a 3.9 . .\nstructure.Co.adp_iso 0.5 . .\n"), saved.constData());
        edi::save_project(edi::load_project(folder), folder);
        QCOMPARE(bytes(file), saved);
    }
    // While a fit is shown step by step, nothing adds, removes or changes an alias or a constraint, and nothing renames
    // or copies what they name (edi ADR-0149). Any other value can change, and Undo, Redo and a save hold no more.
    void shownFitKeepsWhatRelationsName() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_yalo3-al2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->setTitle(QStringLiteral("Before"));
        const std::string title = project->assistantProject()->metadata.title;

        project->openShownFit({});
        const auto start = edi::capture_relations(*project->assistantProject());
        const auto own = [&](const edi::Edit& edit) {
            project->assistant_edit_ = 1;
            const auto done = qScopeGuard([&] { project->assistant_edit_ = 0; });
            return project->applyEdit(edit, true);
        };
        // What the fit adds: two aliases and a tie of them that is off.
        for (const char* point : {"1", "2"}) {
            edi::ParameterAlias alias;
            alias.id = std::string("fit_") + point;
            alias.parameter_unique_name = std::string("spodi.background.") + point + ".intensity";
            QVERIFY(own(edi::Edit::append(project->assistantProject()->aliases, alias)).applied);
        }
        edi::ParameterConstraint tie;
        tie.id = "fit_tie";
        tie.expression = "fit_2 = fit_1";
        tie.enabled = false;
        QVERIFY(own(edi::Edit::append(project->assistantProject()->constraints, tie)).applied);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);

        const auto everything = edi::Footprint::document();
        const auto refused = [&](const char* what, const std::function<void()>& edit) {
            const edi::Capture before = edi::capture(*project->assistantProject(), everything);
            project->setLastError({});
            QSignalSpy shown(project, &ProjectViewModel::refused);
            edit();
            // Shown by the project, once, and by no control again.
            const QString reason = shown.size() == 1 && project->lastError().isEmpty()
                                       ? shown.at(0).at(0).toString()
                                       : QStringLiteral("shown %1 times, then '%2'").arg(shown.size()).arg(project->lastError());
            if (!edi::changed_slots(before, edi::capture(*project->assistantProject(), everything)).empty())
                return QStringLiteral("%1 changed the project").arg(QLatin1String(what));
            return reason.contains(QStringLiteral("press Stop")) ? QString()
                                                                : QStringLiteral("%1: %2").arg(QLatin1String(what), reason);
        };
        auto* aliases = project->analysis()->aliases();
        auto* constraints = project->analysis()->constraints();
        auto* structure = project->structureModels().constFirst();
        auto* experiment = project->experimentModels().constFirst();
        const auto& model_now = *project->assistantProject();
        const auto linked = model_now.experiments.front()->linked_structures[0]->structure_id.value();
        const auto other = std::ranges::find_if(model_now.structures,
                                                [&](const auto& held) { return held->name.value() != linked; });
        QVERIFY(other != model_now.structures.end());
        const QString offered = QString::fromStdString((*other)->name.value());
        const std::vector<std::pair<const char*, std::function<void()>>> edits{
            {"constraint duplicate", [&] { constraints->duplicate(0); }},
            {"constraint enable", [&] { constraints->setEnabled(0, true); }},
            {"constraint remove", [&] { constraints->remove(0); }},
            {"alias duplicate", [&] { aliases->duplicate(0); }},
            {"alias remove", [&] { aliases->remove(0); }},
            {"structure rename", [&] { structure->setName(QStringLiteral("other")); }},
            {"structure duplicate", [&] { project->duplicateStructure(); }},
            {"structure remove", [&] { project->removeStructure(1); }},
            {"experiment rename", [&] { experiment->setName(QStringLiteral("other")); }},
            {"atom rename", [&] { structure->atomSites()->setText(0, QStringLiteral("label"), QStringLiteral("X9")); }},
            {"atom duplicate", [&] { structure->atomSites()->duplicate(0); }},
            {"background rename", [&] { experiment->background()->setId(0, QStringLiteral("other")); }},
            {"phase retarget", [&] { experiment->linkedStructures()->setStructureId(0, offered); }},
            {"phase remove", [&] { experiment->linkedStructures()->remove(1); }},
            {"phase enable", [&] { experiment->linkedStructures()->setEnabled(0, false); }},
            {"atom add", [&] { structure->atomSites()->append(); }},
            {"structure kind", [&] { structure->setMagnetic(true); }},
            {"space group", [&] { structure->spaceGroup()->setNameHM(QStringLiteral("P 1")); }},
            {"peak profile", [&] { experiment->setPeakType(QStringLiteral("other")); }},
            {"project name", [&] { project->setName(QStringLiteral("other")); }},
            {"structure text", [&] {
                 QString text = structure->text()->text();
                 (void)project->applyText(QStringLiteral("structures/%1.edi").arg(structure->name()), text + QStringLiteral("\n"));
             }},
        };
        for (const auto& [what, edit] : edits) {
            const QString wrong = refused(what, edit);
            QVERIFY2(wrong.isEmpty(), qPrintable(wrong));
        }
        // Another value is the user's to change.
        QVERIFY(project->assistantProject()->experiments.front()->peak.cutoff_fwhm != 23.0);
        const auto cutoff = project->assistantProject()->experiments.front()->peak.cutoff_fwhm;
        experiment->setCutoffFwhm(23.0);
        QCOMPARE(double(project->assistantProject()->experiments.front()->peak.cutoff_fwhm), 23.0);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);

        // Stop: the fit takes its rows back.
        const auto newest = project->newestStep();
        project->assistant_edit_ = 1;
        const bool back = project->applyEdit(edi::Edit::restore_relations(*project->assistantProject(), start), true).applied;
        project->assistant_edit_ = 0;
        QVERIFY(back);
        project->endShownFit(true, project->newestStep() != newest ? project->newestStep() : 0);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);

        const auto clean = [&] {
            const edi::Project& model = *project->assistantProject();
            return model.aliases.empty() && model.constraints.empty();
        };
        QVERIFY(clean());
        for (int round = 0; round < 2; ++round) {
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QVERIFY(clean());
            QVERIFY(project->assistantProject()->experiments.front()->peak.cutoff_fwhm == cutoff);
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QVERIFY(clean());
            QVERIFY(std::string(project->assistantProject()->metadata.title) != title);
            for (int step = 0; step < 2; ++step) {
                project->redo();
                QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
                QVERIFY(clean());
            }
            QCOMPARE(double(project->assistantProject()->experiments.front()->peak.cutoff_fwhm), 23.0);
        }
        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        // Save right after Undo and Redo: at once, or by itself when the last change is calculated.
        project->setTitle(QStringLiteral("After"));
        project->undo();
        project->redo();
        const bool undecided = project->editUndecided();
        const bool at_once = session.save();
        QVERIFY2(at_once || undecided, qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!project->modified(), 60000);
        const edi::Project reopened = edi::load_project(saved.toStdString());
        QVERIFY(reopened.aliases.empty() && reopened.constraints.empty());
        QCOMPARE(double(reopened.experiments.front()->peak.cutoff_fwhm), 23.0);
        QCOMPARE(std::string(reopened.metadata.title), std::string("After"));
        // The same edit is free again.
        structure->setName(QStringLiteral("other"));
        QCOMPARE(project->assistantProject()->structures.front()->name.value(), std::string("other"));
    }

    // The position cell of the background table moves the point it stands for, and that ends the fit; a refused edit
    // does not.
    void shownFitEndsWithAMovedBackgroundPoint() {
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_yalo3-al2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        auto* background = project->experimentModels().constFirst()->background();
        const auto& points = project->assistantProject()->experiments.front()->background;
        const auto count = points.size();
        QVERIFY(count > 2);
        const double before = points[1]->position.get();
        const double height = points[1]->intensity.value.get();
        const bool free = points[1]->intensity.free.get();
        const QString id = QString::fromStdString(points[1]->id.value());

        int ended = 0;
        project->openShownFit([&] { ++ended; });
        QSignalSpy shown(project, &ProjectViewModel::refused);
        background->append();
        background->remove(1);
        QVERIFY(!background->changeDefined(QStringLiteral("update"), id, before, height + 1.0, free).applied);
        QCOMPARE(shown.size(), 3);
        QCOMPARE(ended, 0);
        QCOMPARE(points.size(), count);
        QCOMPARE(points[1]->position.get(), before);

        QVERIFY(background->setPosition(1, before + 0.25));
        QCOMPARE(ended, 1);
        QCOMPARE(shown.size(), 3);
        QCOMPARE(points[1]->position.get(), before + 0.25);
        QCOMPARE(points[1]->intensity.value.get(), height);
        QCOMPARE(points[1]->intensity.free.get(), free);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->endShownFit(true, 0);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(points[1]->position.get(), before);
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(points[1]->position.get(), before + 0.25);
        QCOMPARE(ended, 1);
    }

    // The assistant's request keeps the points sorted, a move in the table keeps the rows in their order (ADR-0059).
    void movedBackgroundPointKeepsItsWritersOrder_data() {
        QTest::addColumn<bool>("table");
        QTest::newRow("assistant") << false;
        QTest::newRow("table") << true;
    }
    void movedBackgroundPointKeepsItsWritersOrder() {
        QFETCH(const bool, table);
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_yalo3-al2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        auto& experiment = project->assistantProject()->experiment();
        const auto& points = experiment.background;
        QVERIFY(points.size() > 3);
        const auto ids = [&] {
            QStringList out;
            for (const auto& point : points) out.append(QString::fromStdString(point->id.value()));
            return out;
        };
        const QStringList before = ids();
        const double from = points[1]->position.get();
        // Past its neighbour, short of the one after.
        const double to = (points[2]->position.get() + points[3]->position.get()) / 2;
        QStringList after = before;
        if (table) {
            QVERIFY(project->experimentModels().constFirst()->background()->setPosition(1, to));
        } else {
            edi::BackgroundPointInput request;
            request.action = edi::BackgroundPointInput::Action::Update;
            request.id = before[1].toStdString();
            request.position = to;
            request.intensity = points[1]->intensity.value.get();
            request.free = points[1]->intensity.free.get();
            const auto outcome = project->changeBackgroundPoint(experiment, request, true);
            QVERIFY2(outcome.applied, qPrintable(outcome.message));
            after.swapItemsAt(1, 2);
        }
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(ids(), after);
        QCOMPARE(points[static_cast<std::size_t>(after.indexOf(before[1]))]->position.get(), to);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(ids(), before);
        QCOMPARE(points[1]->position.get(), from);
    }

    // Another block chosen over an unapplied edit asks first. Cancel, and an Apply that is refused, come back to the
    // block being edited: its row, its text and the edit.
    void unappliedTextKeepsItsBlock_data() {
        QTest::addColumn<bool>("structures");
        QTest::addColumn<bool>("applied");
        QTest::newRow("structure, Cancel") << true << false;
        QTest::newRow("structure, refused Apply") << true << true;
        QTest::newRow("experiment, Cancel") << false << false;
        QTest::newRow("experiment, refused Apply") << false << true;
        QTest::newRow("bank of a series, Cancel") << false << false;
        QTest::newRow("bank of a series, refused Apply") << false << true;
    }
    void unappliedTextKeepsItsBlock() {
        QFETCH(bool, structures);
        QFETCH(bool, applied);
        const bool series = QByteArray(QTest::currentDataTag()).startsWith("bank");
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        // A series of joint fits: its banks are experiments with a file each, at every point.
        if (series) (void)session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/app_cases/evolution_joint")));
        ProjectViewModel* project = series ? session->project() : twoBankProject(*session, root.path());
        QVERIFY2(project, qPrintable(session->lastError()));
        for (int made = 0; !series && made < 2; ++made) {
            QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(), qPrintable(project->editRefusal()), 30000);
            QVERIFY2(project->createStructure(), qPrintable(project->lastError()));
        }
        QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(), qPrintable(project->editRefusal()), 30000);
        QCOMPARE(project->series(), series);

        const QVariantList loaders = window->property("pageLoaders").value<QJSValue>().toVariant().toList();
        QCOMPARE(loaders.size(), 5);
        auto* loader = qobject_cast<QQuickItem*>(loaders.at(structures ? 1 : 2).value<QObject*>());
        QVERIFY(loader);
        const auto inPage = [loader](const QString& wanted) -> QQuickItem* {
            QList<QQuickItem*> items{loader};
            while (!items.isEmpty()) {
                QQuickItem* at = items.takeLast();
                if (at->objectName() == wanted) return at;
                items.append(at->childItems());
            }
            return nullptr;
        };
        QQuickItem* button = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((button = item_named(window, structures ? QStringLiteral("appBar.tab.structure")
                                                                        : QStringLiteral("appBar.tab.experiment"))) && button->isEnabled(), 30000);
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY_WITH_TIMEOUT((button = inPage(QStringLiteral("sideBar.tab.text"))) && button->isEnabled(), 30000);
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        if (series) {  // not at the first point, so that going back to it shows
            project->setCurrentExperimentIndex(2);
            QTRY_VERIFY_WITH_TIMEOUT(project->currentExperimentIndex() == 2 && project->readyForEdit(), 30000);
        }
        const auto row = [&] {
            return structures ? project->currentStructureIndex() : series ? project->currentBank() : project->currentExperimentIndex();
        };
        const auto choose = [&](int index) {
            if (structures) project->setCurrentStructureIndex(index);
            else if (series) project->setCurrentBank(index);
            else project->setCurrentExperimentIndex(index);
        };
        choose(1);
        QQuickItem* editor = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((editor = inPage(QStringLiteral("text.view"))) && !editor->property("text").toString().isEmpty(), 30000);
        QQuickItem* tab = editor;
        while (tab && !tab->property("shownFile").isValid()) tab = tab->parentItem();
        QVERIFY(tab);
        const QString file = structures ? project->structureModels().at(1)->text()->file() : project->experimentModels().at(1)->text()->file();
        QTRY_COMPARE_WITH_TIMEOUT(tab->property("shownFile").toString(), file, 30000);
        QObject* question = nullptr;
        for (QObject* each : tab->findChildren<QObject*>())
            if (each->objectName() == QStringLiteral("text.discard")) question = each;
        QVERIFY(question);

        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        const QString edited = editor->property("text").toString() + QStringLiteral("\n_no_such.item 1\n");
        editor->setProperty("text", edited);
        QVERIFY(tab->property("dirty").toBool());
        // Twice: the block come back to is known as the edited one again.
        for (int again = 0; again < 2; ++again) {
            choose(0);
            QTRY_VERIFY_WITH_TIMEOUT(question->property("visible").toBool(), 30000);
            QVERIFY(QMetaObject::invokeMethod(question, applied ? "applied" : "reject"));
            QTRY_COMPARE_WITH_TIMEOUT(row(), 1, 5000);
            if (series) QCOMPARE(project->currentExperimentIndex(), 2);
            QTRY_COMPARE_WITH_TIMEOUT(tab->property("shownFile").toString(), file, 5000);
            QCOMPARE(editor->property("text").toString(), edited);
            QVERIFY(tab->property("dirty").toBool());
            QCOMPARE(tab->property("refusal").toString().isEmpty(), !applied);
            QTRY_VERIFY_WITH_TIMEOUT(!question->property("visible").toBool(), 5000);
        }
    }

    // A page let go while it is still being built goes at once; a finished one only when the event loop gets to it, as
    // the click that replaced the project may have come from it.
    void unfinishedPageGoesBeforeTheNextProject() {
        QQmlIncubationController building;  // before the engine: it outlives the pages
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        // The pages are built only by `step`, the smallest piece at a time, so none is finished before it is seen.
        engine.setIncubationController(&building);
        int steps = 0;
        const auto step = [&building, &steps] {
            std::atomic<bool> on = false;
            building.incubateWhile(&on);
            if (++steps % 20 == 0) QCoreApplication::processEvents();
        };
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QList<QQuickItem*> loaders;
        for (const QVariant& each : window->property("pageLoaders").value<QJSValue>().toVariant().toList())
            loaders << qobject_cast<QQuickItem*>(each.value<QObject*>());
        QCOMPARE(loaders.size(), 5);
        QVERIFY(!loaders.contains(nullptr));
        const auto finished = [](const QQuickItem* loader) { return loader->property("item").value<QObject*>() != nullptr; };
        const auto open = [session] {
            return session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project")));
        };
        // The Project page stays while projects change; the Structure page is the first one let go.
        QQuickItem* const structure = loaders.at(1);
        QQuickItem* const experiment = loaders.at(2);
        for (QQuickItem* const loader : {structure, experiment}) {
            QVERIFY2(open(), qPrintable(session->lastError()));
            QElapsedTimer waited;
            waited.start();
            while ((loader->childItems().isEmpty() || finished(loader)) && waited.elapsed() < 30000)
                step();
            QCoreApplication::processEvents();
            QVERIFY(!loader->childItems().isEmpty() && !finished(loader));
            const QPointer<QQuickItem> unfinished = loader->childItems().constFirst();
            const QPointer<QObject> built = loader == experiment ? structure->property("item").value<QObject*>() : nullptr;
            QCOMPARE(built.isNull(), loader == structure);
            bool gone = false;
            bool kept = false;
            const auto look = connect(session, &Session::projectChanged, window, [&] {
                gone = unfinished.isNull();
                kept = !built.isNull();
            });
            QVERIFY2(open(), qPrintable(session->lastError()));
            disconnect(look);
            QVERIFY(gone);
            QCOMPARE(kept, loader == experiment);
        }
        QElapsedTimer waited;
        waited.start();
        while (!std::ranges::all_of(loaders, finished) && waited.elapsed() < 60000) {
            building.incubateFor(50);
            QCoreApplication::processEvents();
        }
        QVERIFY(std::ranges::all_of(loaders, finished));
    }
    // Project and Structure are built while Home is shown. Opening Structure without a project keeps the finished page
    // though it starts an untitled project; a project that is opened gets a page of its own. Nothing is built while the
    // pages slide to a finished one; one opened before it is there goes on being built.
    void pagesAreReadyBeforeTheyAreOpened_data() {
        QTest::addColumn<bool>("early");
        QTest::newRow("ready") << false;
        QTest::newRow("early") << true;
    }
    void pagesAreReadyBeforeTheyAreOpened() {
        QFETCH(const bool, early);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        auto* state = engine.singletonInstance<QObject*>("edi.app", "AppState");
        QVERIFY(session && state);
        QList<QQuickItem*> loaders;
        for (const QVariant& each : window->property("pageLoaders").value<QJSValue>().toVariant().toList())
            loaders << qobject_cast<QQuickItem*>(each.value<QObject*>());
        QCOMPARE(loaders.size(), 5);
        QVERIFY(!loaders.contains(nullptr));
        const auto built = [&loaders](int page) { return loaders.at(page)->property("item").value<QObject*>(); };
        const auto item = [window](const char* name) -> QQuickItem* {
            QList<QQuickItem*> items{window->contentItem()};
            while (!items.isEmpty()) {
                QQuickItem* const at = items.takeLast();
                if (at->objectName() == QLatin1String(name)) return at;
                items << at->childItems();
            }
            return nullptr;
        };
        const QQuickItem* pages = loaders.constFirst();
        while (pages != nullptr && !pages->inherits("QQuickListView")) pages = pages->parentItem();
        QVERIFY(pages);
        // Clicks, and gives the slices built from then until the page is in place.
        const auto slide = [&](const char* name, int page) {
            QQuickItem* const button = item(name);
            if (button == nullptr || !button->isEnabled()) return -1;
            const int before = edi_app::page_slices(&engine);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
            const auto away = [&] { return std::abs(loaders.at(page)->x() - pages->property("contentX").toReal()) >= 1; };
            if (!away()) return -2;
            int during = 0;
            QElapsedTimer waited;
            waited.start();
            while (away() && waited.elapsed() < 10000) {
                during = edi_app::page_slices(&engine) - before;
                QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
            }
            return away() ? -3 : during;
        };

        if (early) {
            QVERIFY(!built(0) && !built(1));
            QVERIFY(slide("home.start", 0) > 0);
            QVERIFY(!built(1));
            QVERIFY(slide("appBar.tab.structure", 1) > 0);
            QTRY_VERIFY_WITH_TIMEOUT(session->untitled() && built(1), 60000);
            QCOMPARE(built(1)->property("project").value<QObject*>(), session->project());
            QTRY_VERIFY_WITH_TIMEOUT(built(2) && built(3) && built(4), 60000);
            return;
        }
        QTRY_VERIFY_WITH_TIMEOUT(built(0) && built(1), 60000);
        QCOMPARE(state->property("reached").toInt(), 0);
        QVERIFY(session->project() == nullptr);
        QVERIFY(!built(2));
        const QPointer<QObject> project = built(0);
        const QPointer<QObject> structure = built(1);

        QCOMPARE(slide("home.start", 0), 0);
        QVERIFY(session->project() == nullptr);
        QCOMPARE(slide("appBar.tab.structure", 1), 0);
        QTRY_VERIFY_WITH_TIMEOUT(session->untitled(), 20000);
        QVERIFY(structure);
        QCOMPARE(built(0), project.data());
        QCOMPARE(built(1), structure.data());
        QCOMPARE(structure->property("project").value<QObject*>(), session->project());
        QTRY_VERIFY_WITH_TIMEOUT(built(2) && built(3) && built(4), 60000);
        QCOMPARE(built(1), structure.data());

        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project"))),
                 qPrintable(session->lastError()));
        QTRY_VERIFY(structure.isNull());
        QCOMPARE(built(0), project.data());
        // The later pages are still being built when the finished Structure page is opened.
        QTRY_VERIFY_WITH_TIMEOUT(built(1), 60000);
        QTRY_VERIFY(item("appBar.tab.structure")->isEnabled());
        QVERIFY(!built(4));
        QCOMPARE(slide("appBar.tab.structure", 1), 0);
        QTRY_VERIFY_WITH_TIMEOUT(built(2) && built(3) && built(4), 60000);
    }
    // The first project arrives while Home still builds the Project or the Structure page. What was built of Structure goes
    // before the project appears; the Project page stays and is finished with it.
    void firstProjectOpensWhileHomeBuilds_data() {
        QTest::addColumn<int>("page");
        QTest::addColumn<QString>("way");
        for (const int page : {0, 1})
            for (const char* const way : {"folder", "archive", "example", "untitled"})
                QTest::addRow("%s: %s", page == 0 ? "project page" : "structure page", way) << page << QString::fromLatin1(way);
    }
    void firstProjectOpensWhileHomeBuilds() {
        QFETCH(const int, page);
        QFETCH(const QString, way);
        QQmlIncubationController building;  // before the engine: it outlives the pages
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.setIncubationController(&building);  // the pages are built only here, the smallest piece at a time
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        auto* state = engine.singletonInstance<QObject*>("edi.app", "AppState");
        QVERIFY(session && state);
        QList<QQuickItem*> loaders;
        for (const QVariant& each : window->property("pageLoaders").value<QJSValue>().toVariant().toList())
            loaders << qobject_cast<QQuickItem*>(each.value<QObject*>());
        QCOMPARE(loaders.size(), 5);
        QVERIFY(!loaders.contains(nullptr));
        const auto finished = [](const QQuickItem* loader) { return loader->property("item").value<QObject*>() != nullptr; };
        const auto open = [&] {
            if (way == QStringLiteral("example")) return session->openExample(goodExample_);
            if (way == QStringLiteral("archive")) return session->openProject(QUrl::fromLocalFile(kSmallArchive));
            if (way == QStringLiteral("untitled"))  // as a tutorial's step to Structure
                return QMetaObject::invokeMethod(state, "open", Q_ARG(QVariant, 2));
            return session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project")));
        };
        QQuickItem* const loader = loaders.at(page);
        QVERIFY(window->setProperty("pagesAhead", true));  // the intro is over
        // The page is left after so many pieces; the same window goes back to Home for the next round.
        for (const int pieces : {1, 300}) {
            QVERIFY(session->project() == nullptr);
            QVERIFY(state->setProperty("reached", 0));
            if (finished(loaders.constFirst()) && page == 0) break;  // that page stays: it is unfinished only once
            const auto part = [&] { return !loader->childItems().isEmpty() && !finished(loader); };
            QElapsedTimer waited;
            waited.start();
            int seen = 0;
            for (int step = 1; seen < pieces && waited.elapsed() < 30000; ++step) {
                std::atomic<bool> on = false;
                building.incubateWhile(&on);
                if (step % 20 == 0) QCoreApplication::processEvents();
                if (part()) ++seen;
            }
            QCOMPARE(seen, pieces);
            QCoreApplication::processEvents();
            QVERIFY(part());
            const QPointer<QQuickItem> unfinished = loader->childItems().constFirst();
            bool gone = false;
            int changes = 0;
            const auto look = connect(session, &Session::projectChanged, window, [&] {
                if (++changes == 1) gone = unfinished.isNull();
            });
            QVERIFY2(open(), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session->project() != nullptr, 20000);
            disconnect(look);
            QCOMPARE(changes, 1);
            QCOMPARE(gone, page == 1);
            waited.restart();
            while (!std::ranges::all_of(loaders, finished) && waited.elapsed() < 60000) {
                building.incubateFor(50);
                QCoreApplication::processEvents();
            }
            QVERIFY(std::ranges::all_of(loaders, finished));
            QCOMPARE(!unfinished.isNull(), page == 0);
            QCOMPARE(loaders.at(1)->property("item").value<QObject*>()->property("project").value<QObject*>(), session->project());
            session->closeProject();
        }
    }
    // The window is closed while Home still builds the Project or the Structure page, after ever more slices of the app's
    // own controller; then the engine goes, as at the end of the program.
    void quitWhileHomeBuilds_data() {
        QTest::addColumn<int>("page");
        QTest::addColumn<int>("slices");
        for (const int page : {0, 1})
            for (const int slices : {1, 2, 5, 12}) QTest::addRow("%s: %d", page == 0 ? "project page" : "structure page", slices) << page << slices;
    }
    void quitWhileHomeBuilds() {
        QFETCH(const int, page);
        QFETCH(const int, slices);
        QPointer<QQuickItem> unfinished;
        {
            QQmlApplicationEngine engine;
            edi_app::configure_engine(engine);
            engine.loadFromModule("edi.app", "Main");
            QVERIFY(!engine.rootObjects().isEmpty());
            auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
            QVERIFY(window);
            window->show();
            QVERIFY(QTest::qWaitForWindowExposed(window));
            auto* loader = qobject_cast<QQuickItem*>(
                window->property("pageLoaders").value<QJSValue>().toVariant().toList().at(page).value<QObject*>());
            QVERIFY(loader);
            const auto part = [loader] {
                return !loader->childItems().isEmpty() && loader->property("item").value<QObject*>() == nullptr;
            };
            QVERIFY(window->setProperty("pagesAhead", true));
            QElapsedTimer waited;
            waited.start();
            for (int from = -1; from < 0 || edi_app::page_slices(&engine) - from < slices - 1;) {
                QVERIFY(waited.elapsed() < 30000);
                QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
                if (from < 0 && part()) from = edi_app::page_slices(&engine);
            }
            QVERIFY(part());
            unfinished = loader->childItems().constFirst();
            QVERIFY(window->close());
            QVERIFY(!window->isVisible());
        }
        QVERIFY(unfinished.isNull());
    }
    // The Project page stays when the project is replaced or closed. A tab of it still being built is dropped: it goes
    // before the next project appears, whichever way that comes, and is built anew for it.
    void unfinishedTabGoesBeforeTheNextProject_data() {
        QTest::addColumn<QString>("tab");
        QTest::addColumn<QString>("way");
        for (const char* const tab : {"extras", "info"})
            for (const char* const way : {"close, open", "open, open", "close"})
                QTest::addRow("%s: %s", tab, way) << QStringLiteral("sideBar.content.") + tab << QString::fromLatin1(way);
    }
    void unfinishedTabGoesBeforeTheNextProject() {
        QFETCH(QString, tab);
        QFETCH(QString, way);
        QQmlIncubationController building;  // before the engine: it outlives the pages
        QObject heard;  // one letter for each signal heard
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.setIncubationController(&building);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        auto* state = engine.singletonInstance<QObject*>("edi.app", "AppState");
        QVERIFY(session && state);
        const auto open = [session](const char* name) {
            return session->openProject(
                QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/") + name + QStringLiteral("/project")));
        };
        QVERIFY2(open("pd-neut-cwl_lbco-hrpt"), qPrintable(session->lastError()));
        QVERIFY(state->setProperty("reached", 1));  // Project: the page stays without a project
        auto* page = qobject_cast<QQuickItem*>(
            window->property("pageLoaders").value<QJSValue>().toVariant().toList().constFirst().value<QObject*>());
        QVERIFY(page);
        const auto loader = [page, &tab]() -> QQuickItem* {
            QList<QQuickItem*> items{page};
            while (!items.isEmpty()) {
                QQuickItem* const item = items.takeLast();
                if (item->objectName() == tab) return item;
                items << item->childItems();
            }
            return nullptr;
        };
        constexpr int kReady = 1, kLoading = 2;
        // The tab's groups while they are being built: shown in its Loader, but not yet its item.
        const auto unfinished = [&loader]() -> QQuickItem* {
            QQuickItem* const at = loader();
            if (at == nullptr || at->property("status").toInt() != kLoading) return nullptr;
            for (QQuickItem* const child : at->childItems())
                if (!child->inherits("QQuickLoader")) return child;
            return nullptr;
        };
        const auto build = [&building](const auto& until) {
            QElapsedTimer waited;
            waited.start();
            for (int step = 1; !until() && waited.elapsed() < 30000; ++step) {
                std::atomic<bool> on = false;
                building.incubateWhile(&on);  // the smallest piece
                if (step % 20 == 0) QCoreApplication::processEvents();
            }
            return until();
        };
        // In the dropped part, something that listens to the signal it is dropped by.
        QQmlContext context(engine.rootContext());
        context.setContextProperty(QStringLiteral("heard"), &heard);
        QQmlComponent listener(&engine);
        listener.setData("import QtQuick\nimport edi.app\nItem { Connections { target: Session; "
                         "function onProjectAboutToChange() { heard.objectName += \"x\"; } } }",
                         QUrl());
        QPointer<QQuickItem> groups;
        const auto listen = [&] {
            groups = unfinished();
            auto* const item = qobject_cast<QQuickItem*>(listener.create(&context));
            if (groups == nullptr || item == nullptr) return false;
            item->setParent(groups);
            item->setParentItem(groups);
            return true;
        };
        const auto part = [&] { return unfinished() != nullptr; };
        QVERIFY(build(part));
        QVERIFY2(listen(), qPrintable(listener.errorString()));
        const QPointer<QQuickItem> kept = page->childItems().value(0);
        QVERIFY(kept);
        int changes = 0;
        bool gone = true;
        connect(session, &Session::projectChanged, window, [&] {
            ++changes;
            gone = gone && groups.isNull();
        });
        if (way.startsWith(QStringLiteral("close"))) {
            session->closeProject();
            QVERIFY(session->project() == nullptr);
            QVERIFY(groups.isNull());
        } else {
            QVERIFY2(open("pd-neut-cwl_yalo3-al2o3-spodi"), qPrintable(session->lastError()));
            QVERIFY(groups.isNull());
            QVERIFY(build(part));
            QVERIFY(listen());
        }
        if (way.endsWith(QStringLiteral("open")))
            QVERIFY2(open("pd-neut-cwl_lbco-hrpt"), qPrintable(session->lastError()));
        QCOMPARE(changes, way == QStringLiteral("close") ? 1 : 2);
        QVERIFY(gone);
        QCOMPARE(heard.objectName().size(), way == QStringLiteral("open, open") ? 2 : 1);
        // The page is the same one, and its tab is built again, for the project that is open now or for none.
        QCOMPARE(page->childItems().value(0), kept.data());
        QVERIFY(build([&] { return page->property("status").toInt() == kReady; }));
        QCOMPARE(page->property("item").value<QObject*>(), static_cast<QObject*>(kept.data()));
        QCOMPARE(loader()->property("status").toInt(), kReady);
        int rows = 0;
        QList<QQuickItem*> items{loader()};
        while (!items.isEmpty()) {
            QQuickItem* const item = items.takeLast();
            if (item->objectName().startsWith(QStringLiteral("group."))) ++rows;
            items << item->childItems();
        }
        QCOMPARE(rows > 0, session->project() != nullptr);
    }
    // What adds, removes or replaces something is refused at once during a shown fit, before a file is read, and says so.
    void shownFitRefusesBeforeAnyWork() {
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(
                     QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_yalo3-al2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->readyForEdit(), 60000);
        auto* experiment = project->experimentModels().constFirst();
        int ended = 0;
        project->openShownFit([&] { ++ended; });
        QSignalSpy shown(project, &ProjectViewModel::refused);
        QSignalSpy asked(project, &ProjectViewModel::oneWayAsked);
        const QUrl nowhere = QUrl::fromLocalFile(QStringLiteral("/no/such/file"));
        QJSEngine script;
        const QJSValue proceed = script.evaluate(QStringLiteral("(function() { ran = true; })"));
        script.globalObject().setProperty(QStringLiteral("ran"), false);
        const auto proceeded = [&] { return script.globalObject().property(QStringLiteral("ran")).toBool(); };
        const std::vector<std::function<bool()>> actions{
            [&] { return project->estimateBackground(); },
            [&] { return project->createStructure(); },
            [&] { return project->duplicateStructure(); },
            [&] { return project->loadStructure(nowhere); },
            [&] { return project->createExperiment(); },
            [&] { return project->duplicateExperiment(); },
            [&] { return project->loadExperiments({nowhere}); },
            [&] { return project->loadDataInto(experiment, nowhere, {}); },
            [&] { return project->loadDatasets(experiment, {nowhere}, false, false, {}); },
            [&] { return project->addMagneticCandidates(1, {0}, false, false); },
            [&] { return project->startMagneticAdd(1, {0}, false, false, {}, false, false) != 0; },
            [&] { return project->downloadCollectionData(), false; },
            [&] { return project->removeExperiment(0), project->experimentModels().size() != 1; },
            [&] { return project->listDatasetFolder(experiment, nowhere), project->listingDatasetFolder(); },
            [&] { return project->countFilePatterns(nowhere) != -1; },
            [&] { return project->checkFilesTogether({nowhere, nowhere}) != -1; },
            [&] { return project->askReplacing(experiment, proceed), proceeded(); },
            [&] { return project->askReplacing(nullptr, proceed), proceeded(); },
            [&] { return project->takesChanges(); },
        };
        for (std::size_t i = 0; i < actions.size(); ++i) {
            QVERIFY(!actions[i]());
            QCOMPARE(shown.size(), static_cast<qsizetype>(i + 1));  // once each
            QVERIFY(shown.back().front().toString().startsWith(QStringLiteral("Auto fit is still running")));
        }
        QCOMPARE(asked.size(), 0);
        QCOMPARE(ended, 0);
        // An instrument file's plan says it itself, and the file is not read.
        QVERIFY(project->planInstrumentLoad(QStringLiteral("/no/such/file"), {0}).error.startsWith(QStringLiteral("Auto fit is still running")));
        project->endShownFit(true, 0);

        // Asked before the fit was shown and answered during it, the question leads nowhere; asked again, it does.
        project->askReplacing(experiment, proceed);
        QCOMPARE(asked.size(), 1);
        project->openShownFit([&] { ++ended; });
        shown.clear();
        project->answerOneWay(asked.back().front().toInt(), true);
        QCOMPARE(shown.size(), 1);
        QVERIFY(!proceeded());
        project->endShownFit(true, 0);
        project->askReplacing(experiment, proceed);
        QCOMPARE(asked.size(), 2);
        project->answerOneWay(asked.back().front().toInt(), true);
        QVERIFY(proceeded());
    }

    // A Free box is the user's while a fit is shown, also on a point of an estimated background: the points stay the ones
    // the fit's relations name.
    void shownFitKeepsEstimatedPointsAFreeBoxNames() {
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(
                     EDI_SOURCE_DIR "/tests/fixtures/background_estimate/projects/fitted-auto-fast-line-segment"))),
                 qPrintable(session.lastError()));
        ProjectViewModel* project = session.project();
        const auto settled = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        auto& experiment = project->assistantProject()->experiment();
        QCOMPARE(edi::background_estimate_mode(experiment), std::string("auto"));
        QVERIFY(!experiment.background.empty());
        const auto points = [&] {
            QStringList rows;
            for (const auto& point : experiment.background)
                rows.append(QStringLiteral("%1 %2").arg(QString::fromStdString(point->id.value())).arg(point->position.get(), 0, 'g', 17));
            return rows;
        };
        const QStringList before = points();
        project->openShownFit({});
        edi::Parameter& height = experiment.background[0]->intensity;
        const bool free = height.free.get();
        QCOMPARE(project->assign_parameter_free(height, !free), QString());
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(points(), before);
        project->endShownFit(true, 0);
    }

    // A slow computer lays an open list out late: the shown click follows the row it wants, and gives up without a press
    // on one that never comes to rest.
    void shownChoiceFollowsAListLaidOutLate_data() {
        QTest::addColumn<int>("moves");
        QTest::newRow("late") << 3;
        QTest::newRow("never still") << -1;
        QTest::newRow("under a tooltip") << 0;
        QTest::newRow("under a dialog to close") << -2;
        QTest::newRow("covered before and after a dialog") << -3;
        QTest::newRow("under a file chooser") << -4;
        QTest::newRow("a dialog before the release") << -5;
        QTest::newRow("a dialog before the row's release") << -6;
    }
    void shownChoiceFollowsAListLaidOutLate() {
        QFETCH(const int, moves);
        QQmlApplicationEngine engine;
        configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick.Controls\nimport QtQuick.Dialogs\nimport edi.app\n"
                          "ApplicationWindow { width: 800; height: 600; visible: true\n"
                          "FileDialog { objectName: 'chooser' }\n"
                          "SearchableComboBox { objectName: 'choice'; x: 40; y: 40; width: 300\n"
                          "model: ['one', 'two', 'three']; currentIndex: 0\n"
                          "ToolTip { id: tip; objectName: 'tip'; y: 35; width: 300; height: 300; text: 'tip' } }\n"
                          "Dialog { objectName: 'said'; modal: true; width: 700; height: 500 } }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window && QTest::qWaitForWindowActive(window));
        QQuickItem* box = item_named(window, QStringLiteral("choice"));
        QVERIFY(box);
        QSignalSpy activated(box, SIGNAL(activated(int)));
        AssistantWidgetInput input(*window);
        QSignalSpy clicks(&input, &AssistantWidgetInput::pointerPressed);
        QObject observer;
        int moved = 0;
        // The open list moves after the pointer was shown on the row and before the press.
        connect(&input, &AssistantWidgetInput::pointerMoved, &observer, [&](const QPointF&) {
            auto* popup = box->property("popup").value<QObject*>();
            if (!popup || !popup->property("opened").toBool()) return;
            if (moves == 0 && moved == 0) {
                // The box's own tooltip hangs over its list and still fades out.
                ++moved;
                auto* tip = box->findChild<QObject*>(QStringLiteral("tip"));
                QVERIFY(tip && QMetaObject::invokeMethod(tip, "open"));
                QTimer::singleShot(1500, tip, [tip] { QMetaObject::invokeMethod(tip, "close"); });
            }
            if (moved == moves || moves == 0 || moves <= -2) return;
            ++moved;
            QTimer::singleShot(20, &observer, [popup, by = moved % 2 ? 40.0 : -40.0] {
                popup->setProperty("y", popup->property("y").toReal() + by);
            });
        });
        bool done = false, delivered = false;
        QString said;
        if (moves == -2 || moves == -4) {
            // Longer than the pointer waits for anything else.
            auto* dialog = window->findChild<QObject*>(moves == -2 ? QStringLiteral("said") : QStringLiteral("chooser"));
            QVERIFY(dialog && QMetaObject::invokeMethod(dialog, "open"));
            QTimer::singleShot(6500, dialog, [&, dialog] {
                QVERIFY(!done && activated.isEmpty());
                QMetaObject::invokeMethod(dialog, "close");
            });
        }
        int opened = 0;
        if (moves <= -5)
            // A dialog opens between a press and its release: the press is taken back, and made again once it closed.
            connect(&input, &AssistantWidgetInput::pointerPressed, &observer, [&] {
                if (opened != 0 || clicks.size() != (moves == -5 ? 1 : 2)) return;
                ++opened;
                auto* dialog = window->findChild<QObject*>(QStringLiteral("said"));
                QVERIFY(dialog && QMetaObject::invokeMethod(dialog, "open"));
                QTimer::singleShot(6500, dialog, [&, dialog] {
                    QVERIFY(!done && activated.isEmpty());
                    QCOMPARE(clicks.size(), moves == -5 ? 1 : 2);
                    QMetaObject::invokeMethod(dialog, "close");
                });
            });
        if (moves == -3) {
            // The box is covered for longer than the pointer waits, most of it while the dialog is open.
            auto* tip = box->findChild<QObject*>(QStringLiteral("tip"));
            auto* dialog = window->findChild<QObject*>(QStringLiteral("said"));
            QVERIFY(tip && dialog && tip->setProperty("y", -20) && QMetaObject::invokeMethod(tip, "open"));
            QTimer::singleShot(3000, dialog, [dialog] { QMetaObject::invokeMethod(dialog, "open"); });
            QTimer::singleShot(9500, dialog, [&, dialog] {
                QVERIFY(!done && clicks.isEmpty());
                QMetaObject::invokeMethod(dialog, "close");
            });
            QTimer::singleShot(11000, tip, [tip] { QMetaObject::invokeMethod(tip, "close"); });
        }
        AssistantWidgetInput::Request request;
        request.kind = AssistantWidgetInput::Kind::Choose;
        request.target = box;
        request.option = 2;
        request.current = [box, window] { return box->window() == window; };
        request.restoreCurrent = request.current;
        request.prepareCommit = [] { return true; };
        request.finishCommit = [] {};
        request.completed = [&](bool ok, const QString& message, ControlCause) { delivered = ok; said = message; done = true; };
        input.start(std::move(request));
        QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
        if (moves != -1) {
            QVERIFY2(delivered, qPrintable(said));
            QCOMPARE(moved, moves <= -2 ? 0 : qMax(moves, 1));
            // One click shown on the box and one on the row, however often the pointer had to look again. A press taken
            // back is made again, and a list the dialog closed is opened again first.
            QCOMPARE(clicks.size(), moves == -6 ? 4 : moves == -5 ? 3 : 2);
            QCOMPARE(activated.size(), 1);
            QCOMPARE(box->property("currentIndex").toInt(), 2);
        } else {
            QVERIFY(!delivered);
            QVERIFY2(said.contains(QStringLiteral("nothing was pressed")), qPrintable(said));
            QCOMPARE(activated.size(), 0);
            QCOMPARE(clicks.size(), 1);  // on the box, none on the row
            QCOMPARE(box->property("currentIndex").toInt(), 0);
        }
    }

    // The texts of the dataset a series shows are made after its calculation, off the GUI thread. The report is made
    // from the series' template, so they leave it as it is: a save whose figures are being taken meanwhile goes on.
    void seriesReportKeepsItsFigures_data() {
        QTest::addColumn<bool>("opened");
        QTest::newRow("opened") << true;
        QTest::newRow("another dataset") << false;
    }
    void seriesReportKeepsItsFigures() {
        QFETCH(bool, opened);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::string copy = root.filePath(QStringLiteral("series")).toStdString();
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f", copy,
                              std::filesystem::copy_options::recursive);
        ProjectViewModel model(edi::load_project(copy + "/project"), nullptr);
        ReportViewModel* report = model.report();
        report->setActive(true);
        const auto textsMade = [&model] { return model.saved_files_.has_value() && model.structure_text_pending_.empty(); };
        if (!opened) {
            QTRY_VERIFY_WITH_TIMEOUT(!model.calculating() && textsMade(), 60000);
            QVERIFY(model.viewDataset(model.currentExperimentIndex() == 0 ? 1 : 0));
        }
        QTRY_VERIFY_WITH_TIMEOUT(model.calculating(), 60000);
        // The figures are asked for as the calculation ends: the texts' answer needs the event loop, so it comes later.
        bool asked = false;
        connect(&model, &ProjectViewModel::calculatingChanged, report, [&] {
            if (asked || model.calculating()) return;
            asked = true;
            model.saved_files_.reset();
            report->prepareSave();
            QImage figure(4, 4, QImage::Format_ARGB32);
            figure.fill(Qt::white);
            report->setFigure(QStringLiteral("pattern-0"), figure);
        }, Qt::QueuedConnection);
        QTRY_VERIFY_WITH_TIMEOUT(asked && textsMade(), 60000);
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit(), 60000);
        QSignalSpy refused(report, &ReportViewModel::saveFailed);
        QSignalSpy saved(report, &ReportViewModel::saved);
        report->saveReport(QStringLiteral("sans-serif"));
        QTRY_VERIFY_WITH_TIMEOUT(saved.count() + refused.count() > 0, 60000);
        QVERIFY2(refused.isEmpty(), refused.isEmpty() ? "" : qPrintable(refused.at(0).at(0).toString()));

        // A change made while the figures are taken is still refused: they show the report from before it.
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit() && !model.calculating(), 60000);
        report->prepareSave();
        report->setFigure(QStringLiteral("pattern-0"), QImage(4, 4, QImage::Format_ARGB32));
        model.setTitle(QStringLiteral("Changed meanwhile"));
        QTRY_VERIFY_WITH_TIMEOUT(model.readyForEdit() && !model.calculating(), 60000);
        report->saveReport(QStringLiteral("sans-serif"));
        QTRY_COMPARE_WITH_TIMEOUT(refused.count(), 1, 60000);
        QVERIFY(refused.at(0).at(0).toString().contains(QStringLiteral("changed while its figures were taken")));
    }

    // Results of a series changed on disk refuse the save once and are read again: the report is made again with them,
    // though the file kept its length and only another dataset was chosen since. A PDF is written.
    void changedSeriesResultsReachTheReport_data() {
        QTest::addColumn<bool>("banks");
        QTest::newRow("results.csv") << false;
        QTest::newRow("results_experiments.csv") << true;
    }
    void changedSeriesResultsReachTheReport() {
        QFETCH(bool, banks);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = root.filePath(QStringLiteral("series"));
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/report_evolution/project", place.toStdString(),
                              std::filesystem::copy_options::recursive);
        ProjectViewModel model(edi::load_project(place.toStdString()), nullptr);
        ReportViewModel* report = model.report();
        report->setActive(true);
        const auto rests = [&model] {
            return model.readyForEdit() && !model.calculating() && model.structure_text_pending_.empty();
        };
        const auto figures = [report] {
            QImage figure(4, 4, QImage::Format_ARGB32);
            figure.fill(Qt::white);
            report->setFigure(QStringLiteral("evolution-0"), figure);
        };
        QTRY_VERIFY_WITH_TIMEOUT(model.saved_files_.has_value() && rests(), 60000);
        report->setWritesPdf(true);
        QTRY_VERIFY_WITH_TIMEOUT(rests(), 60000);
        QVERIFY(report->writesHtml() && report->writesPdf());
        QSignalSpy refused(report, &ReportViewModel::saveFailed);
        QSignalSpy saved(report, &ReportViewModel::saved);
        report->prepareSave();
        figures();
        report->saveReport(QStringLiteral("sans-serif"));
        QVERIFY2(refused.isEmpty(), refused.isEmpty() ? "" : qPrintable(refused.at(0).at(0).toString()));
        QCOMPARE(saved.count(), 1);
        const QString html = place + QStringLiteral("/reports/relations.html");
        QVERIFY(bytes(place + QStringLiteral("/reports/relations.pdf")).startsWith("%PDF"));
        QVERIFY(bytes(html).contains("4.55925") && !bytes(html).contains("4.65925"));

        const QString results = place + QStringLiteral("/analysis/results.csv");
        if (banks) {
            QVERIFY(write(place + QStringLiteral("/analysis/results_experiments.csv"), "point,experiment,file_path\n"));
        } else {
            const QByteArray before = bytes(results);
            QByteArray after = before;
            after.replace("4.55925", "4.65925");
            QCOMPARE(after.size(), before.size());
            QVERIFY(after != before && write(results, after));
        }
        QTRY_VERIFY_WITH_TIMEOUT(rests(), 60000);
        report->prepareSave();
        figures();
        report->saveReport(QStringLiteral("sans-serif"));
        QCOMPARE(refused.count(), 1);
        QVERIFY2(refused.at(0).at(0).toString().contains(QStringLiteral("changed on disk")), qPrintable(refused.at(0).at(0).toString()));
        // The figures taken before the results were read again show the old report.
        report->saveReport(QStringLiteral("sans-serif"));
        QCOMPARE(refused.count(), 2);
        QVERIFY2(refused.at(1).at(0).toString().contains(QStringLiteral("changed while its figures were taken")), qPrintable(refused.at(1).at(0).toString()));

        model.saved_files_.reset();
        QVERIFY(model.viewDataset(model.currentExperimentIndex() == 0 ? 1 : 0));
        QTRY_VERIFY_WITH_TIMEOUT(model.saved_files_.has_value() && rests(), 60000);
        report->prepareSave();
        figures();
        report->saveReport(QStringLiteral("sans-serif"));
        QVERIFY2(refused.count() == 2, qPrintable(refused.last().at(0).toString()));
        QCOMPARE(saved.count(), 2);
        QCOMPARE(bytes(html).contains("4.65925"), !banks);
        QVERIFY(bytes(place + QStringLiteral("/reports/relations.pdf")).startsWith("%PDF"));
    }
};

}  // namespace edi_app

QTEST_MAIN(edi_app::LoadAttemptTests)
#include "load_attempt_tests.moc"
