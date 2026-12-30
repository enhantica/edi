// SPDX-License-Identifier: BSD-3-Clause
#include <QtTest/QtTest>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QPointer>
#include <QProcess>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSaveFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
#include <QtQml/qqmlextensionplugin.h>
#include <cstdlib>

#include "desktop_updates.hpp"
#include "engine_setup.hpp"
#include "neutral_formats.hpp"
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
        QVERIFY(values[0].toMap()["text"].toString().startsWith(QStringLiteral("## 🐞 Fixed\n\n")));
        QVERIFY(!values[0].toMap()["text"].toString().contains("<image>"));
        QVERIFY(values[0].toMap()["text"].toString().contains("- &lt;image&gt; [link](url)"));
    }
    void changesListedBySection() {
        // The sections come as Added, Changed, Fixed; one without changes has no heading. 512 characters fit a title.
        const auto change = [](const QString& title) { return QJsonObject{{"title", title}, {"pull_request", 1}}; };
        const QString longest(512, 'a');
        auto entry = release("26.17");
        entry["notes"] = QJsonObject{{"Fixed", QJsonArray{change(longest)}}, {"Changed", QJsonArray{}},
                                     {"Added", QJsonArray{change("First"), change("Second")}}};
        bool valid = false;
        const auto values = edi_app::release_changes(history({entry}), {}, &valid);
        QVERIFY(valid);
        QCOMPARE(values.size(), 1);
        const auto shown = values[0].toMap();
        QCOMPARE(shown["version"].toString(), "26.17");
        QCOMPARE(shown["date"].toString(), "2026-11-05");
        QVERIFY(!shown.contains("preview"));
        QCOMPARE(shown["text"].toString(),
                 QStringLiteral("## ➕ Added\n\n- First\n- Second\n\n## 🐞 Fixed\n\n- ") + longest);
    }
    void notesOfThisAppWithCodeAndIndices() {
        // Drawn: code between backticks, indices below and above. Everything else is text, and what is not for the
        // desktop app is left out, with its heading when nothing else stands there.
        const auto change = [](const QString& title, const QJsonArray& interfaces) {
            return QJsonObject{{"title", title}, {"pull_request", 1}, {"interfaces", interfaces}};
        };
        const QJsonArray all{"desktop", "web", "python"};
        auto entry = release("27.1");
        entry["notes"] = QJsonObject{
            {"Added", QJsonArray{change("Opens MAUD (`.par`) and `a_b<c>` files", all),
                                 change("Shows b<sub>c</sub> and 10<sup>-3</sup>", {"desktop"}),
                                 change("One ` alone, <sub>open and <script>alert(1)</script>", all),
                                 change("`project.export` in Python", {"python", "cli-python", "cli-standalone"}),
                                 change("See https://edi.example/a_b and www.edi.example, or write to help@edi.example", all),
                                 change("~~Never~~ *more* __than__ [this](https://edi.example)", all),
                                 change("- 1. Two  spaces &amp; an entity", all),
                                 change("1. # First", all),
                                 change("A browser tab", {"web"})}},
            {"Changed", QJsonArray{change("Only for scripts", {"python"})}},
            {"Fixed", QJsonArray{QJsonObject{{"title", "An older note"}, {"pull_request", 1}}}}};
        auto scripts = release("26.21");
        scripts["notes"] = QJsonObject{{"Added", QJsonArray{change("Only for scripts", {"python"})}},
                                       {"Changed", QJsonArray{}}, {"Fixed", QJsonArray{}}};
        bool valid = false;
        const auto values = edi_app::release_changes(history({scripts, entry}), {}, &valid);
        QVERIFY(valid);
        QCOMPARE(values.size(), 2);
        QCOMPARE(values[0].toMap()["text"].toString(),
                 QStringLiteral("## ➕ Added\n\n"
                                "- Opens MAUD (<code>.par</code>) and <code>a_b&lt;c&gt;</code> files\n"
                                "- Shows b<sub>c</sub> and 10<sup>-3</sup>\n"
                                "- One ` alone, &lt;sub&gt;open and &lt;script&gt;alert(1)&lt;/script&gt;\n"
                                "- See https://edi.example/a_b and www.edi.example, or write to help@edi.example\n"
                                "- ~~Never~~ *more* __than__ [this](https://edi.example)\n"
                                "- - 1. Two  spaces &amp;amp; an entity\n"
                                "- 1. # First\n\n"
                                "## 🐞 Fixed\n\n- An older note"));
        QCOMPARE(values[1].toMap()["text"].toString(), QString());

        // As drawn: every letter of the rest, no link, code in the app's code font and the indices really lowered and raised.
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import EasyApplication.Gui.Style as EaStyle
            import edi.app
            ApplicationWindow {
                property var given
                readonly property string codeFont: EaStyle.Fonts.monoFontFamily
                width: 1000; height: 700; visible: true
                WhatsNewDialog { onOpened: { days = withNotes(given); showAll = true } }
            }
        )", QUrl());
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        QVERIFY(window->setProperty("given", values));
        auto* dialog = window->findChild<QObject*>("whatsNew");
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(dialog->property("days").value<QJSValue>().toVariant().toList().size(), 1);
        auto* notes = dialog->findChild<QQuickItem*>("whatsNew.notes");
        QVERIFY(notes);
        QStringList drawn;
        QString code, lowered, raised;
        QList<QQuickItem*> items{notes};
        while (!items.isEmpty()) {
            QQuickItem* const item = items.takeFirst();
            items << item->childItems();
            if (!item->inherits("QQuickText") || !item->property("text").toString().startsWith("<ul>")) continue;
            QCOMPARE(item->property("textFormat").toInt(), int(Qt::RichText));
            for (int row = 0; 1 + 4 * row < item->height(); ++row)
                for (int column = 0; 1 + 4 * column < item->width(); ++column) {
                    const qreal x = 1 + 4 * column, y = 1 + 4 * row;
                    QString link;
                    QVERIFY(QMetaObject::invokeMethod(item, "linkAt", Q_RETURN_ARG(QString, link), Q_ARG(qreal, x), Q_ARG(qreal, y)));
                    QCOMPARE(link, QString());
                }
            QTextDocument document;
            document.setHtml(item->property("text").toString());
            drawn << document.toPlainText().split('\n');
            for (auto block = document.begin(); block.isValid(); block = block.next())
                for (auto part = block.begin(); !part.atEnd(); ++part) {
                    const auto format = part.fragment().charFormat();
                    QVERIFY(!format.isAnchor());
                    if (format.fontFamilies().toStringList().contains(window->property("codeFont").toString()))
                        code += part.fragment().text() + ' ';
                    if (format.verticalAlignment() == QTextCharFormat::AlignSubScript) lowered += part.fragment().text() + ' ';
                    if (format.verticalAlignment() == QTextCharFormat::AlignSuperScript) raised += part.fragment().text() + ' ';
                }
        }
        QCOMPARE(drawn, (QStringList{"Opens MAUD (.par) and a_b<c> files", "Shows bc and 10-3",
                                     "One ` alone, <sub>open and <script>alert(1)</script>",
                                     "See https://edi.example/a_b and www.edi.example, or write to help@edi.example",
                                     "~~Never~~ *more* __than__ [this](https://edi.example)",
                                     "- 1. Two  spaces &amp; an entity", "1. # First", "An older note"}));
        QCOMPARE(code, QStringLiteral(".par a_b<c> "));
        QCOMPARE(lowered, QStringLiteral("c "));
        QCOMPARE(raised, QStringLiteral("-3 "));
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
        invalid = release("2026.11.0");
        auto notes = invalid["notes"].toObject();
        notes["Known issues"] = QJsonArray{};
        invalid["notes"] = notes;
        QTest::newRow("known-issues") << history({invalid});
        QTest::newRow("oversize") << QByteArray(1024 * 1024 + 1, 'x');
        QTest::newRow("version") << history({release("2026.13.0")});
        QTest::newRow("schema") << history({release("2026.11.0")}).replace("edi.releases/1", "edi.releases/2");
        QTest::newRow("preview-schema")
            << history({release("2026.11.0")}).replace("edi.releases/1", "edi.preview-releases/1");
        QTest::newRow("releases-not-a-list") << QByteArray(R"({"schema":"edi.releases/1","releases":{}})");
        const auto with_notes = [](const QJsonValue& added, const QJsonValue& fixed) {
            auto entry = release("2026.11.0");
            entry["notes"] = QJsonObject{{"Added", added}, {"Changed", QJsonArray{}}, {"Fixed", fixed}};
            return history({entry});
        };
        const QJsonObject good{{"title", "Faster start"}, {"pull_request", 1}};
        QTest::newRow("no-changes") << with_notes(QJsonArray{}, QJsonArray{});
        QTest::newRow("section-not-a-list") << with_notes(QJsonArray{good}, "Faster start");
        // Each of these changes follows a good one, which must not be kept without it.
        const auto after_good = [&](const QString& title, int number) {
            const QJsonObject change{{"title", title}, {"pull_request", number}};
            return with_notes(QJsonArray{good}, QJsonArray{good, change});
        };
        QTest::newRow("blank-title") << after_good("  ", 2);
        QTest::newRow("long-title") << after_good(QString(513, 'a'), 2);
        QTest::newRow("line-feed-in-title") << after_good("Faster\nstart", 2);
        QTest::newRow("carriage-return-in-title") << after_good("Faster\rstart", 2);
        QTest::newRow("no-pull-request") << after_good("Smaller download", 0);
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
    void updateWithoutANoteForThisAppIsOffered() {
        auto scripts = release("27.1");
        scripts["notes"] = QJsonObject{
            {"Added", QJsonArray{QJsonObject{{"title", "Only for scripts"}, {"pull_request", 1}, {"interfaces", QJsonArray{"python"}}}}},
            {"Changed", QJsonArray{}}, {"Fixed", QJsonArray{}}};
        FeedServer feed(history({release("26.20"), scripts}));
        edi_app::DesktopUpdates updates("26.20", QCoreApplication::applicationFilePath(), {feed.url()}, false);
        updates.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(!updates.checking(), 3000);
        QVERIFY(updates.available());
        QCOMPARE(updates.availableVersion(), "27.1");
        QCOMPARE(updates.availableChanges().size(), 1);
        QCOMPARE(updates.availableChanges().constFirst().text, QString());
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
    void changedChannelCancelsPendingTestingReply_data() {
        QTest::addColumn<bool>("external");
        QTest::newRow("preferences") << false;
        QTest::newRow("maintenance-tool") << true;
    }
    void changedChannelCancelsPendingTestingReply() {
        QFETCH(bool, external);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto legacy = directory.filePath("update-channel.txt");
        QFile marker(legacy);
        QVERIFY(marker.open(QIODevice::WriteOnly));
        QCOMPARE(marker.write("testing\n"), 8);
        marker.close();

        QTcpServer server;
        QByteArrayList paths;
        QPointer<QTcpSocket> pending;
        const auto respond = [](QTcpSocket* socket, const QByteArray& body) {
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " +
                          QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
        };
        connect(&server, &QTcpServer::newConnection, this, [&] {
            auto* socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, &server, [&, socket] {
                if (!socket->canReadLine()) return;
                const auto path = socket->readLine().split(' ').value(1);
                socket->readAll();
                paths.append(path);
                if (path == "/releases/testing-v2.json") {
                    pending = socket;
                    return;
                }
                respond(socket, history({release("26.18")}));
            });
        });
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QUrl feed(QStringLiteral("http://127.0.0.1:%1/releases/stable-v2.json").arg(server.serverPort()));
        edi_app::DesktopUpdates updates("26.18", QCoreApplication::applicationFilePath(), {feed}, false);
        updates.setChannelFile(legacy);
        QVERIFY(updates.testBuilds());
        updates.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(pending, 3000);
        QVERIFY(updates.checking());

        if (external) {
            QSaveFile choice(directory.filePath("update-channel.ini"));
            QVERIFY(choice.open(QIODevice::WriteOnly));
            QCOMPARE(choice.write("[General]\nchannel=stable\n"), 25);
            QVERIFY(choice.commit());
        } else {
            updates.setTestBuilds(false);
        }
        QTRY_COMPARE_WITH_TIMEOUT(paths, QByteArrayList({"/releases/testing-v2.json", "/releases/stable-v2.json"}), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!updates.checking(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!pending, 3000);
        QVERIFY(!updates.testBuilds());
        QVERIFY(!updates.available());
        QVERIFY(!updates.availableTestBuild());
        QCOMPARE(updates.status(), "You are using the latest release, 26.18.");

        // Neither the old archive's marker nor an external switch starts the app on the old choice.
        edi_app::DesktopUpdates reopened("26.18", QCoreApplication::applicationFilePath(), {feed}, false);
        reopened.setChannelFile(legacy);
        QVERIFY(!reopened.testBuilds());
    }
    void updaterLaunchFailureKeepsTheApplicationOpen() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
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
        // Give the maintenance entry its own failed launch. A failed updater
        // child can still own the first installation's lease while it exits.
        const auto maintenance = temp.filePath("maintenance.exe");
        QVERIFY(QFile::copy(executable, maintenance));
        QVERIFY(QFile::setPermissions(maintenance, script.permissions()));
        edi_app::DesktopUpdates maintenanceUpdates("2026.11.0", maintenance, {feed.url()}, false);
        QVERIFY(maintenanceUpdates.managed());
        QVERIFY(!maintenanceUpdates.toolOpen());
        QVERIFY(!maintenanceUpdates.startMaintenance());
        QCOMPARE(maintenanceUpdates.status(), "The Maintenance Tool could not be opened.");
    }
#ifndef Q_OS_WIN
    void secondStartWaitsForTheRunningTool() {
        // The tool holds its cache lock while it runs, so a second start fails in the tool itself (seen on macOS
        // 26.17): Update and Open Maintenance Tool refuse until the tool this app started has ended.
        QTemporaryDir temp;
        const auto executable = temp.filePath("MaintenanceTool");
        QFile script(executable);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\necho started >> started.txt\nwhile [ ! -e stop ]; do sleep 0.05; done\n");
        script.close();
        QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const auto starts = [&temp] {
            QFile file(temp.filePath("started.txt"));
            return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
        };
        FeedServer feed(history({release("2026.11.1")}));
        edi_app::DesktopUpdates updates("2026.11.0", executable, {feed.url()}, false);
        updates.checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(!updates.checking(), 3000);
        QVERIFY(updates.available());
        QSignalSpy open(&updates, &edi_app::DesktopUpdates::toolOpenChanged);
        QVERIFY(!updates.toolOpen());
        QVERIFY(updates.startUpdate());
        QVERIFY(updates.toolOpen());
        QCOMPARE(open.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(starts(), 1, 3000);
        QVERIFY(!updates.startUpdate());
        QCOMPARE(updates.status(), "The updater is already open.");
        QVERIFY(!updates.startMaintenance());
        QCOMPARE(updates.status(), "The Maintenance Tool is already open.");
        QVERIFY(updates.toolOpen());
        QCOMPARE(starts(), 1);
        // Once the tool has ended, the next start goes ahead.
        QFile stop(temp.filePath("stop"));
        QVERIFY(stop.open(QIODevice::WriteOnly));
        stop.close();
        QTRY_VERIFY_WITH_TIMEOUT(!updates.toolOpen(), 5000);
        QCOMPARE(open.count(), 2);
        QVERIFY(QFile::remove(temp.filePath("stop")));
        QVERIFY(updates.startMaintenance());
        QTRY_COMPARE_WITH_TIMEOUT(starts(), 2, 3000);
        QVERIFY(QFile(temp.filePath("stop")).open(QIODevice::WriteOnly));
        QTRY_VERIFY_WITH_TIMEOUT(!updates.toolOpen(), 5000);
    }
#endif
    void toolOwnershipSurvivesLauncherExit_data() {
        QTest::addColumn<bool>("interrupt");
        QTest::newRow("interrupted-before-receipt") << true;
        QTest::newRow("receipt-path-unwritable") << false;
    }
    void toolOwnershipSurvivesLauncherExit() {
        QFETCH(bool, interrupt);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
#ifdef Q_OS_WIN
        const auto executable = temp.filePath("MaintenanceToolFixture.exe");
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), executable));
#else
        const auto executable = temp.filePath("MaintenanceToolFixture");
        QFile script(executable);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\necho started >> started.txt\n"
                     "while [ -d \"$PWD\" ] && [ ! -e stop ]; do sleep 0.05; done\n");
        script.close();
        QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
#endif
        auto key = QDir::cleanPath(QFileInfo(executable).absoluteFilePath());
#ifdef Q_OS_WIN
        key = key.toCaseFolded();
#endif
        const auto digest = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex();
        const auto receipt = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
                             QStringLiteral("/maintenance-runs/") + QString::fromLatin1(digest);
        if (!interrupt) QVERIFY(QDir().mkpath(receipt));

        QProcess launcher;
        launcher.start(QCoreApplication::applicationFilePath(),
                       {QStringLiteral("--launch-tool-fixture"), executable,
                        interrupt ? QStringLiteral("interrupt") : QStringLiteral("normal")});
        QVERIFY(launcher.waitForFinished(5000));
        QCOMPARE(launcher.exitStatus(), QProcess::NormalExit);
        QCOMPARE(launcher.exitCode(), interrupt ? 73 : 0);
        QVERIFY(!QFileInfo(receipt).isFile());

        const auto starts = [&temp] {
            QFile file(temp.filePath("started.txt"));
            return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
        };
        edi_app::DesktopUpdates reopened("26.18", executable, {}, false);
        QVERIFY(reopened.toolOpen());
        QVERIFY(!reopened.startMaintenance());
        QCOMPARE(reopened.status(), "The Maintenance Tool is already open.");
        QTRY_COMPARE_WITH_TIMEOUT(starts(), 1, 3000);

        const auto stop = temp.filePath("stop");
        QVERIFY(QFile(stop).open(QIODevice::WriteOnly));
        QTRY_VERIFY_WITH_TIMEOUT(!reopened.toolOpen(), 5000);
        QVERIFY(QFile::remove(stop));
        QVERIFY(reopened.startMaintenance());
        QTRY_COMPARE_WITH_TIMEOUT(starts(), 2, 3000);
        QVERIFY(QFile(stop).open(QIODevice::WriteOnly));
        QTRY_VERIFY_WITH_TIMEOUT(!reopened.toolOpen(), 5000);
        if (!interrupt) QVERIFY(QDir().rmdir(receipt));
        QFile::remove(receipt + QStringLiteral(".launch"));
        QFile::remove(receipt + QStringLiteral(".owner"));
    }
    void windowsStagingIsLeftToTheUpdate() {
        // Windows keeps its staged tool in maintenancetool/, as on edi main (ADR-0109 decision 9), and an update may
        // need it from unpacking until the Framework writes the tool from it, whatever its bytes: the app touches none.
        QTemporaryDir temp;
        const QString executable = temp.filePath("MaintenanceTool.exe");
        const QString staged = temp.filePath("maintenancetool/MaintenanceTool.exe");
        const auto write = [](const QString& path, const QByteArray& bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write(executable, "new tool"));
        QVERIFY(QDir().mkdir(temp.filePath("maintenancetool")));
        QVERIFY(write(staged, "new tool"));
        QVERIFY(!edi_app::remove_maintenance_tool_leftovers(executable));
        QVERIFY(write(staged, "partly unpacked"));
        QVERIFY(!edi_app::remove_maintenance_tool_leftovers(executable));
        QVERIFY(QFileInfo::exists(staged));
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
        // Close, then Update at the right end.
        const auto gap = update->mapToScene({0, 0}).x() - close->mapToScene({close->width(), 0}).x();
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
    edi_app::finish_each_garbage_collection();
    if (argc == 4 && qstrcmp(argv[1], "--launch-tool-fixture") == 0) {
        QCoreApplication app(argc, argv);
        edi_app::use_neutral_formats();
        edi_app::DesktopUpdates updates("26.18", app.arguments().at(2), {}, false);
        if (app.arguments().at(3) == "interrupt") {
            // This signal used to run after detach and before the PID receipt was written.
            QObject::connect(&updates, &edi_app::DesktopUpdates::toolOpenChanged, &updates, [] { std::_Exit(73); });
        }
        return updates.startMaintenance() ? 0 : 1;
    }
#ifdef Q_OS_WIN
    if (QFileInfo(QString::fromLocal8Bit(argv[0])).baseName() == "MaintenanceToolFixture") {
        QCoreApplication app(argc, argv);
        edi_app::use_neutral_formats();
        QFile started("started.txt");
        if (!started.open(QIODevice::Append) || started.write("started\n") != 8) return 1;
        started.close();
        QTimer stop;
        QObject::connect(&stop, &QTimer::timeout, &app, [&app] {
            if (QFileInfo::exists("stop")) app.quit();
        });
        stop.start(50);
        QTimer::singleShot(10000, &app, &QCoreApplication::quit);
        return app.exec();
    }
#endif
    QGuiApplication app(argc, argv);
    edi_app::use_neutral_formats();
    edi_app::use_fresh_settings();
    DesktopUpdateTests test;
    return QTest::qExec(&test, argc, argv);
}
#include "desktop_update_tests.moc"
