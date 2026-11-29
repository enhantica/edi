// SPDX-License-Identifier: BSD-3-Clause
#include <QtTest/QtTest>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QProcess>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtQml/qqmlextensionplugin.h>

#include "desktop_updates.hpp"
#include "engine_setup.hpp"
#include "session.hpp"
#include "project_view_model.hpp"
Q_IMPORT_QML_PLUGIN(edi_appPlugin)

namespace {
QJsonObject release(const QString& version, const QString& title = QStringLiteral("Improved powder refinement")) {
    return {{"version", version}, {"date", "2026-11-05"}, {"commit", QString(40, 'a')},
            {"notes", QJsonObject{{"Added", QJsonArray{}}, {"Changed", QJsonArray{}},
                                  {"Fixed", QJsonArray{QJsonObject{{"title", title}, {"pull_request", 1}}}}}}};
}
QByteArray history(const QJsonArray& releases) {
    return QJsonDocument(QJsonObject{{"schema", "edi.releases/1"}, {"releases", releases}}).toJson();
}
class FeedServer {
public:
    QTcpServer server;
    explicit FeedServer(const QByteArray& body) {
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this, body] {
            auto* socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, &server, [socket, body] {
                socket->readAll();
                if (socket->state() != QAbstractSocket::ConnectedState) return;
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
        if (!server.listen(QHostAddress::LocalHost)) qFatal("Unable to bind local recorded feed");
    }
    QUrl url(const QString& path = QStringLiteral("/releases.json")) const {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(QString::number(server.serverPort()), path));
    }
};
}

class DesktopUpdateTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        const auto directory = edi_app::fresh_settings_dir() + QStringLiteral("/catalogue");
        QVERIFY(QDir().mkpath(directory));
        QFile file(directory + QStringLiteral("/index.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"schema":"edi-data-index/1","entries":[]})");
        file.close();
        const auto url = QUrl::fromLocalFile(directory + "/").toString();
        qputenv("EDI_ONLINE_SOURCES", ("cod=" + url + ";easydiffraction=" + url).toUtf8());
        qputenv("CODEX_HOME", (edi_app::fresh_settings_dir() + "/codex").toUtf8());
    }
    void calendarOrdering() {
        edi_app::DesktopUpdates updates("2026.11.0", {}, {}, false);
        QVERIFY(updates.newerVersion("2026.11.10", "2026.11.9"));
        QVERIFY(updates.newerVersion("2027.01.0", "2026.12.99"));
        QVERIFY(!updates.newerVersion("2026.11.0\n", "2026.11.0"));
        QVERIFY(!updates.newerVersion("2026.13.0", "2026.11.0"));
        QVERIFY(!updates.newerVersion("2026.11.01", "2026.11.0"));
        QVERIFY(!updates.newerVersion("2026.11.0", "git-build"));
    }
    void yearCounterOrdering() {
        // Old releases come first, then YY.N by year and counter, though 26.17 is the smaller number.
        edi_app::DesktopUpdates updates("26.17", {}, {}, false);
        const QStringList ordered{"2026.11.0", "2026.11.31", "26.17", "26.18", "27.1"};
        for (qsizetype i = 1; i < ordered.size(); ++i) {
            QVERIFY2(updates.newerVersion(ordered[i], ordered[i - 1]), qPrintable(ordered[i]));
            QVERIFY2(!updates.newerVersion(ordered[i - 1], ordered[i]), qPrintable(ordered[i]));
        }
        for (const auto* invalid : {"26.0", "26.017", "05.1", "2026.17", "126.1", "v26.17"})
            QVERIFY2(!edi_app::release_version_key(QString::fromLatin1(invalid)), invalid);
        bool valid = false;
        const auto values = edi_app::release_changes(
            history({release("2026.11.31"), release("26.18"), release("26.17"), release("2026.11.0")}), "26.17", &valid);
        QVERIFY(valid);
        QCOMPARE(values.size(), 3);
        QCOMPARE(values[0].toMap()["version"].toString(), "26.17");
        QCOMPARE(values[1].toMap()["version"].toString(), "2026.11.31");
        QCOMPARE(values[2].toMap()["version"].toString(), "2026.11.0");
    }
    void orderedBundledRangeAndEscapedTitles() {
        bool valid = false;
        const auto values = edi_app::release_changes(history({release("2026.11.0"), release("2026.11.10", "<image> [link](url)"), release("2026.11.9"), release("2026.12.0")}), "2026.11.10", &valid);
        QVERIFY(valid);
        QCOMPARE(values.size(), 3);
        QCOMPARE(values[0].toMap()["version"].toString(), "2026.11.10");
        QCOMPARE(values[1].toMap()["version"].toString(), "2026.11.9");
        QVERIFY(!values[0].toMap()["text"].toString().contains("<image>"));
        QVERIFY(values[0].toMap()["text"].toString().contains("\\[link\\]"));
    }
    void malformedHistory_data() {
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("invalid-json") << QByteArray("{broken");
        QTest::newRow("duplicate") << history({release("2026.11.0"), release("2026.11.0")});
        auto invalid = release("2026.11.0");
        invalid["date"] = "2026-02-31";
        QTest::newRow("date") << history({invalid});
        invalid = release("2026.11.0"); invalid["commit"] = "unverified";
        QTest::newRow("commit") << history({invalid});
        QTest::newRow("oversize") << QByteArray(1024 * 1024 + 1, 'x');
    }
    void malformedHistory() {
        QFETCH(QByteArray, content);
        bool valid = true;
        QVERIFY(edi_app::release_changes(content, "2026.11.0", &valid).isEmpty());
        QVERIFY(!valid);
    }
    void recordedFallbackAndNoNotificationDependency() {
        FeedServer unavailable("not release metadata");
        FeedServer primary(history({release("2026.11.0"), release("2026.11.1")}));
        edi_app::DesktopUpdates updates("2026.11.0", QCoreApplication::applicationFilePath(), {unavailable.url(), primary.url()}, false);
        QVERIFY(updates.managed());
        updates.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(!updates.checking(), 3000);
        QVERIFY(updates.available());
        QCOMPARE(updates.availableVersion(), "2026.11.1");
    }
    void upToDateStatusIncludesInstalledVersion() {
        FeedServer feed(history({release("2026.11.0")}));
        edi_app::DesktopUpdates updates("2026.11.0", QCoreApplication::applicationFilePath(), {feed.url()}, false);
        updates.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(!updates.checking(), 3000);
        QVERIFY(!updates.available());
        QCOMPARE(updates.status(), "You are using the latest release, 2026.11.0.");
    }
    void failedFeedAndDevelopmentBuild() {
        FeedServer feed("malformed");
        edi_app::DesktopUpdates managed("2026.11.0", QCoreApplication::applicationFilePath(), {feed.url()}, false);
        managed.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(!managed.checking(), 3000);
        QVERIFY(!managed.available());
        QVERIFY(managed.status().contains("Unable"));
        edi_app::DesktopUpdates development("abcdef0-dirty", QCoreApplication::applicationFilePath(), {feed.url()}, false);
        QVERIFY(!development.managed());
        development.checkNow();
        QVERIFY(!development.checking());
    }
    void previewNotesOnlyFromTestingV2() {
        // testing.json is the legacy feed for old apps now, so only testing-v2.json may carry preview notes.
        auto entry = release("26.17");
        entry["notes"] = QJsonObject{{"Added", QJsonArray{QJsonObject{{"title", "Preview build"}, {"pull_request", 0}}}},
                                     {"Changed", QJsonArray{}}, {"Fixed", QJsonArray{}}};
        FeedServer feed(QJsonDocument(QJsonObject{{"schema", "edi.preview-releases/1"}, {"releases", QJsonArray{entry}}}).toJson());
        edi_app::DesktopUpdates testing("2026.11.31", QCoreApplication::applicationFilePath(), {feed.url("/edi/releases/testing-v2.json")}, false);
        testing.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(!testing.checking(), 3000);
        QVERIFY(testing.available());
        QCOMPARE(testing.availableVersion(), "26.17");
        edi_app::DesktopUpdates legacy("2026.11.31", QCoreApplication::applicationFilePath(), {feed.url("/edi/releases/testing.json")}, false);
        legacy.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(!legacy.checking(), 3000);
        QVERIFY(!legacy.available());
        QVERIFY(legacy.status().contains("Unable"));
    }
    void updaterLaunchFailureKeepsTheApplicationOpen() {
        QTemporaryDir temp;
        const auto executable = temp.filePath("updater.exe");
        QFile script(executable);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/nonexistent-interpreter\n"); script.close();
        QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        FeedServer feed(history({release("2026.11.1")}));
        edi_app::DesktopUpdates updates("2026.11.0", executable, {feed.url()}, false);
        updates.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(!updates.checking(), 3000);
        QVERIFY(updates.available());
        QVERIFY(!updates.startUpdate());
        QVERIFY(updates.status().contains("still open"));
        QVERIFY(!updates.startMaintenance());
        QCOMPARE(updates.status(), "The Maintenance Tool could not be opened.");
    }
    void windowsStagingIsLeftToTheUpdate() {
        // An update may need its staged tool from unpacking until the Framework writes the tool from it, whatever its
        // bytes, possibly in another session, and the update removes the folder older releases staged into itself
        // (ADR-0109): the app touches none.
        QTemporaryDir temp;
        const QString executable = temp.filePath("MaintenanceTool.exe");
        const QString staged = temp.filePath("MaintenanceTool.update.exe");
        const QString legacy = temp.filePath("maintenancetool");
        const auto write = [](const QString& path, const QByteArray& bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write(executable, "new tool"));
        QVERIFY(write(staged, "new tool"));
        QVERIFY(QDir().mkdir(legacy));
        QVERIFY(!edi_app::remove_maintenance_tool_leftovers(executable));
        QVERIFY(write(staged, "partly unpacked"));
        QVERIFY(!edi_app::remove_maintenance_tool_leftovers(executable));
        QVERIFY(QFileInfo::exists(staged));
        QVERIFY(QFileInfo::exists(legacy));
    }
    void windowsToolGoesBackInPlaceAfterAStoppedRename() {
        // The Framework renames the running tool aside, then MaintenanceTool.exe.new into place, and checks neither
        // (ADR-0109 decision 9, step 5d). The app makes the rename left undone, only with files the update's record
        // names by SHA-256.
        QTemporaryDir temp;
        const QString executable = temp.filePath("MaintenanceTool.exe");
        const auto write = [](const QString& path, const QByteArray& bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto digest = [](const QByteArray& bytes) {
            return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        };
        const QString record = temp.filePath("MaintenanceTool.expected");
        QVERIFY(write(executable + ".tmp.abc.1", "previous tool"));
        QVERIFY(write(executable + ".new", "new tool"));
        // Without a record nothing is renamed.
        QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        QVERIFY(!QFileInfo::exists(executable));
        // A record naming other bytes does not let the files in either.
        QVERIFY(write(record, digest("other") + "\r\n" + digest("another") + "\r\n"));
        QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        QVERIFY(!QFileInfo::exists(executable));
        QVERIFY(write(record, digest("new tool") + "\r\n" + digest("previous tool") + "\r\n"));
        QVERIFY(edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("new tool"));
        QVERIFY(!QFileInfo::exists(executable + ".new"));
        QVERIFY(!edi_app::windows_tool_not_updated(executable));
        // The signed tool in place is left alone, whatever else is there.
        QVERIFY(write(executable + ".new", "new tool"));
        QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("new tool"));
        // Without the new tool, a tool moved aside that the record names goes back; an unknown one never does.
        QVERIFY(QFile::remove(executable));
        QVERIFY(QFile::remove(executable + ".new"));
        QFile older(executable + ".tmp.abc.1");
        QVERIFY(older.open(QIODevice::ReadWrite));
        QVERIFY(older.setFileTime(QDateTime::currentDateTime().addSecs(-60), QFileDevice::FileModificationTime));
        older.close();
        QVERIFY(write(executable + ".tmp.def.1", "unknown tool"));
        QVERIFY(edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("previous tool"));
        QVERIFY(QFileInfo::exists(executable + ".tmp.def.1"));
        // The installed tool is the one the update replaced and nothing can replace it: the final write failed (5c).
        QVERIFY(edi_app::windows_tool_not_updated(executable));
        QVERIFY(edi_app::windows_tool_recorded(executable));
        // The recovery copy the update kept puts the signed tool in place, the replaced one moving aside, but never
        // while a run, a removal or another app holds the installation (on Windows the mutex; here its stand-in).
        const QString kept = temp.filePath("MaintenanceTool.recovery-" + digest("new tool") + ".exe");
        QVERIFY(write(kept, "new tool"));
#ifndef Q_OS_WIN
        qputenv("EDI_TEST_INSTALLATION_BUSY", "1");
        QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("previous tool"));
        QVERIFY(QFileInfo::exists(kept));
        qunsetenv("EDI_TEST_INSTALLATION_BUSY");
#endif
        QVERIFY(edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("new tool"));
        QVERIFY(!QFileInfo::exists(kept));
        QVERIFY(!edi_app::windows_tool_not_updated(executable));
        // An update's unpacked copy is no recovery copy: it is this run's, not a committed update's.
        QVERIFY(QFile::remove(executable));
        for (const QString& aside : QDir(temp.path()).entryList({"MaintenanceTool.exe.tmp.*"}, QDir::Files))
            QVERIFY(QFile::remove(temp.filePath(aside)));
        QVERIFY(write(temp.filePath("MaintenanceTool.update.exe"), "new tool"));
        QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        QVERIFY(!QFileInfo::exists(executable));
    }
    void windowsToolIsReplacedWhenTheFirstRenameFailed() {
        // Step 5d with the first rename failed: the previous tool is still in place beside the written new one. The
        // app moves the previous tool aside, under a name the next update removes, and puts the new one in place.
        QTemporaryDir temp;
        const QString executable = temp.filePath("MaintenanceTool.exe");
        const auto write = [](const QString& path, const QByteArray& bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto digest = [](const QByteArray& bytes) {
            return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        };
        QVERIFY(write(executable, "previous tool"));
        QVERIFY(write(executable + ".new", "half written"));
        QVERIFY(write(temp.filePath("MaintenanceTool.expected"), digest("new tool") + "\n" + digest("previous tool")));
        // A .new that is not the recorded tool, such as one written in part, stays out.
        QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("previous tool"));
        QVERIFY(write(executable + ".new", "new tool"));
        QVERIFY(edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("new tool"));
        const QStringList aside = QDir(temp.path()).entryList({"MaintenanceTool.exe.tmp.*"}, QDir::Files);
        QCOMPARE(aside.size(), 1);
        QCOMPARE(read(temp.filePath(aside.constFirst())), QByteArray("previous tool"));
        QVERIFY(!edi_app::windows_tool_not_updated(executable));
        // A tool in place that the record names as neither tool is never opened; with no checked copy of the signed
        // tool it stays, and with one it moves aside for it and never back.
        for (const QString& name : QDir(temp.path()).entryList({"MaintenanceTool.exe.tmp.*"}, QDir::Files))
            QVERIFY(QFile::remove(temp.filePath(name)));
        QVERIFY(write(executable, "the installer's own bytes"));
        QVERIFY(QFile::remove(executable + ".new") || !QFileInfo::exists(executable + ".new"));
        QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("the installer's own bytes"));
        QVERIFY(!edi_app::windows_tool_recorded(executable));
        QVERIFY(!edi_app::windows_tool_not_updated(executable));
        QVERIFY(write(executable + ".new", "new tool"));
        QVERIFY(edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("new tool"));
        const QStringList unrecorded = QDir(temp.path()).entryList({"MaintenanceTool.exe.tmp.*"}, QDir::Files);
        QCOMPARE(unrecorded.size(), 1);
        QCOMPARE(read(temp.filePath(unrecorded.constFirst())), QByteArray("the installer's own bytes"));
        // Every installation of this app writes a record, so without one no tool is opened, the signed one included;
        // nor with one that breaks the record's rule anywhere, as a third line or an upper-case digest does.
        QVERIFY(write(executable, "new tool"));
        QVERIFY(edi_app::windows_tool_recorded(executable));
        const QString record = temp.filePath("MaintenanceTool.expected");
        // Two good lines with junk after blank space past any short read: the whole record is read, or none of it.
        const QByteArray padded = digest("new tool") + "\nnone\n" + QByteArray(2000, '\n') + "junk";
        for (const QByteArray& bad : {digest("new tool") + "\n" + digest("previous tool") + "\n" + digest("other"),
                                      digest("new tool").toUpper() + "\nnone", "X\n" + digest("new tool"), padded,
                                      "\xEF\xBB\xBF" + digest("new tool") + "\nnone",
                                      digest("new tool") + "\n\nnone"}) {
            QVERIFY(write(record, bad));
            QVERIFY(!edi_app::windows_tool_recorded(executable));
        }
        QVERIFY(write(record, digest("new tool") + "\r\nnone\r\n"));
        QVERIFY(edi_app::windows_tool_recorded(executable));
        QVERIFY(QFile::remove(temp.filePath("MaintenanceTool.expected")));
        QVERIFY(!edi_app::windows_tool_recorded(executable));
        QVERIFY(edi_app::windows_tool_recorded(temp.filePath("MaintenanceTool")));
    }
    void windowsStagedRecordRepairsTheCommittedRelease() {
        // An update from an installation with no record stopped between its commit and its record. Where there is no
        // record file, the record it staged counts once components.xml lists its release as the tool's component, and
        // the app puts the checked copy in place, with no other release needed.
        QTemporaryDir temp;
        const QString executable = temp.filePath("MaintenanceTool.exe");
        const auto write = [](const QString& path, const QByteArray& bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto digest = [](const QByteArray& bytes) {
            return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        };
        const auto committed = [&](const QByteArray& release) {
            return write(temp.filePath("components.xml"),
                         "<?xml version=\"1.0\"?>\n<Packages><ApplicationName>EasyDiffraction</ApplicationName>"
                         "<Package><Name>org.easydiffraction.app</Name><Version>" + release + "</Version></Package>"
                         "<Package><Name>org.easydiffraction.app.maintenancetool</Name><Version>" + release +
                         "</Version></Package></Packages>\n");
        };
        const QString staged = temp.filePath("MaintenanceTool.expected.staged");
        const QString record = temp.filePath("MaintenanceTool.expected");
        QVERIFY(write(executable, "the tool before records"));
        QVERIFY(write(temp.filePath("MaintenanceTool.recovery-" + digest("new tool") + ".exe"), "new tool"));
        QVERIFY(write(staged, digest("new tool") + "\r\n26.20\r\n"));
        // Before the commit components.xml lists the earlier release: nothing counts and nothing moves.
        QVERIFY(committed("26.10"));
        QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("the tool before records"));
        QVERIFY(committed("26.20"));
        // A record file beside it, even one that breaks the record's rule, leaves the staged record out.
        QVERIFY(write(record, "junk"));
        QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        QVERIFY(QFile::remove(record));
        // A staged record vouches only as a whole, as the record does.
        for (const QByteArray& bad : {digest("new tool") + "\n26.20\nmore", "\xEF\xBB\xBF" + digest("new tool") + "\n26.20",
                                      digest("new tool").toUpper() + "\n26.20", digest("new tool") + "\n26 20"}) {
            QVERIFY(write(staged, bad));
            QVERIFY(!edi_app::restore_kept_maintenance_tool(executable));
        }
        QVERIFY(write(staged, digest("new tool") + "\r\n26.20\r\n"));
        QVERIFY(!edi_app::windows_tool_recorded(executable));
        QVERIFY(edi_app::restore_kept_maintenance_tool(executable));
        QCOMPARE(read(executable), QByteArray("new tool"));
        QVERIFY(edi_app::windows_tool_recorded(executable));
        const QStringList aside = QDir(temp.path()).entryList({"MaintenanceTool.exe.tmp.*"}, QDir::Files);
        QCOMPARE(aside.size(), 1);
        QCOMPARE(read(temp.filePath(aside.constFirst())), QByteArray("the tool before records"));
        // The tool it named stays the only one that opens; the one it replaced is never named.
        QVERIFY(write(executable, "the tool before records"));
        QVERIFY(!edi_app::windows_tool_recorded(executable));
    }
#ifndef Q_OS_WIN
    void stagingFolderStaysWhileItsUpdateRuns() {
        // macOS and Linux: an update claims the staging folder before it unpacks into it (ADR-0109). The app starting
        // before the staged item's probe file has arrived keeps it while the claiming tool runs, here this test.
        QTemporaryDir temp;
        const QString executable = temp.filePath("MaintenanceTool");
        const QString staging = temp.filePath("maintenance-update");
        const auto write = [](const QString& path, const QByteArray& bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write(executable, "tool"));
        QVERIFY(QDir().mkpath(temp.filePath("installer-runtime")));
        QVERIFY(write(temp.filePath("installer-runtime/dependencies.json"), "{}"));
        QVERIFY(QDir().mkpath(staging + "/installer-runtime/lib"));
        QProcess ps;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("TZ", "UTC0");
        environment.insert("LC_ALL", "C");
        ps.setProcessEnvironment(environment);
        const QString pid = QString::number(QCoreApplication::applicationPid());
        ps.start("/bin/ps", {"-o", "lstart=", "-p", pid});
        QVERIFY(ps.waitForFinished(5000));
        const QString started = QString::fromUtf8(ps.readAllStandardOutput()).simplified();
        QVERIFY(!started.isEmpty());
        QVERIFY(write(staging + "/.claim", ("claim " + pid + " " + started + "\n").toUtf8()));
        QVERIFY(!edi_app::remove_maintenance_tool_leftovers(executable));
        QVERIFY(QFileInfo::exists(staging + "/installer-runtime/lib"));
        // A claim without the start time cannot be told from a later process with the same number: kept.
        QVERIFY(write(staging + "/.claim", ("claim " + pid + "\n").toUtf8()));
        QVERIFY(!edi_app::remove_maintenance_tool_leftovers(executable));
        QVERIFY(QFileInfo::exists(staging + "/installer-runtime/lib"));
        // The same process number with another start time is another process: that update has ended.
        QVERIFY(write(staging + "/.claim", ("claim " + pid + " Thu Jan  1 00:00:00 1970\n").toUtf8()));
        QVERIFY(edi_app::remove_maintenance_tool_leftovers(executable));
        QVERIFY(!QFileInfo::exists(staging));
        // A staging folder nobody claims is left over too.
        QVERIFY(QDir().mkpath(staging + "/installer-runtime"));
        QVERIFY(edi_app::remove_maintenance_tool_leftovers(executable));
        QVERIFY(!QFileInfo::exists(staging));
    }
#endif
    void updateActionSettlesUnsavedWorkBeforeLaunch() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QTemporaryDir projectDirectory;
        QVERIFY(session->createProject("Update guard", "Unsaved update test", projectDirectory.filePath("project")));
        QVERIFY(session->project());
        session->project()->setName("Keep this unsaved change");
        QVERIFY(session->project()->modified());
        auto* question = window->findChild<QObject*>("unsavedChanges");
        auto* failed = window->findChild<QObject*>("update.launchFailed");
        QVERIFY(question); QVERIFY(failed);
        QVERIFY(QMetaObject::invokeMethod(window, "updateApplication"));
        QTRY_VERIFY(question->property("opened").toBool());
        QVERIFY(!failed->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(question, "reject"));
        QTRY_VERIFY(!question->property("opened").toBool());
        QVERIFY(window->isVisible());
        QVERIFY(session->project()->modified());
        QVERIFY(!failed->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(window, "updateApplication"));
        QTRY_VERIFY(question->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(question, "accept"));
        QTRY_VERIFY(failed->property("opened").toBool());
        QVERIFY(!session->project()->modified());
        QVERIFY(window->isVisible());
        QVERIFY(QMetaObject::invokeMethod(failed, "close"));
        session->project()->setName("Another unsaved change");
        QVERIFY(QMetaObject::invokeMethod(window, "updateApplication"));
        QTRY_VERIFY(question->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(question, "discarded"));
        QTRY_VERIFY(failed->property("opened").toBool());
        QVERIFY(window->isVisible());
        QVERIFY(!window->property("quitting").toBool());
    }
    void whatsNewIncludesSkippedCalendarVersions() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.loadFromModule("edi.app", "WhatsNewDialog");
        QScopedPointer<QObject> dialog(component.create());
        QVERIFY2(dialog, qPrintable(component.errorString()));
        const auto days = edi_app::release_changes(history({release("2026.11.0"), release("2026.11.9"), release("2026.11.10")}), "2026.11.10");
        QVERIFY(dialog->setProperty("days", days));
        QVERIFY(dialog->setProperty("seen", "2026.11.0"));
        const auto raw = dialog->property("newDays");
        const auto list = raw.value<QJSValue>().toVariant().toList();
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].toMap()["version"].toString(), "2026.11.10");
        QCOMPARE(list[1].toMap()["version"].toString(), "2026.11.9");
        QVERIFY(dialog->setProperty("seen", ""));
        QCOMPARE(dialog->property("newDays").value<QJSValue>().toVariant().toList().size(), 3);
    }
    void updateAndCloseAreAdjacent() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 1000; height: 700; visible: true
                WhatsNewDialog { updateMode: true; Component.onCompleted: open() }
            }
        )", QUrl());
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* dialog = window->findChild<QObject*>("whatsNew");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto* update = dialog->findChild<QQuickItem*>("whatsNew.update");
        QVERIFY(update && update->isVisible());
        auto* footer = dialog->property("footer").value<QQuickItem*>();
        QVERIFY(footer);
        QQuickItem* close = nullptr;
        for (auto* item : footer->findChildren<QQuickItem*>()) {
            if (item->property("text").toString() == "Close" && item->property("down").isValid()) {
                close = item;
                break;
            }
        }
        QVERIFY(close && close->isVisible());
        const auto gap = close->mapToScene({0, 0}).x() - update->mapToScene({update->width(), 0}).x();
        QVERIFY(gap >= 0);
        QVERIFY(gap <= footer->property("spacing").toReal() + 1);
    }
    void redButtonWithNotificationsDisabled_data() {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }
    void redButtonWithNotificationsDisabled() {
        QFETCH(bool, dark);
        FeedServer feed(history({release("2026.11.1")}));
        edi_app::DesktopUpdates updates("2026.11.0", QCoreApplication::applicationFilePath(), {feed.url()}, false);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* preferences = engine.singletonInstance<QObject*>("edi.app", "Preferences");
        QVERIFY(preferences);
        preferences->setProperty("updateNotifications", false);
        engine.rootContext()->setContextProperty("recordedUpdates", &updates);
        engine.rootContext()->setContextProperty("darkTestTheme", dark);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import edi.app
            import EasyApplication.Gui.Style as EaStyle
            UpdateButton {
                updates: recordedUpdates
                Component.onCompleted: EaStyle.Colors.theme = darkTestTheme ? EaStyle.Colors.DarkTheme : EaStyle.Colors.LightTheme
            }
        )", QUrl());
        QScopedPointer<QObject> button(component.create());
        QVERIFY2(button, qPrintable(component.errorString()));
        QQuickWindow window;
        auto* item = qobject_cast<QQuickItem*>(button.data());
        QVERIFY(item);
        item->setParentItem(window.contentItem());
        window.setWidth(160); window.setHeight(60); window.show();
        QVERIFY(!button->property("visible").toBool());
        updates.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(!updates.checking(), 3000);
        QVERIFY(updates.available());
        QTRY_VERIFY(button->property("visible").toBool());
        QVERIFY(!preferences->property("updateNotifications").toBool());
        const auto ink = button->property("ink").value<QColor>();
        QVERIFY(ink.red() > ink.green());
        QVERIFY(ink.red() > ink.blue());
        QCOMPARE(button->property("keyIcon").toString(), "");
        const auto padding = button->property("leftPadding").toReal();
        QVERIFY(padding > 0);
        QCOMPARE(padding, button->property("rightPadding").toReal());
    }
};

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    edi_app::use_fresh_settings();
    DesktopUpdateTests test;
    return QTest::qExec(&test, argc, argv);
}
#include "desktop_update_tests.moc"
