// SPDX-License-Identifier: BSD-3-Clause
// A long answer of the crystallography database (COD) comes 100 entries at a time, and the fields it does not search
// itself are compared in the app. Few or none of the first 100 may fit: the dialog says so and offers the next ones,
// one press at a time. The database is a server on 127.0.0.1.
//
// The same server holds a collection of measured data, whose list of entries can be held back.
//
// edi_online_search_tests runs these cases after those of online_search_paging_tests.cpp.
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>
#include <QtTest/QtTest>

#include <algorithm>
#include <memory>
#include <utility>

#include "engine_setup.hpp"
#include "online_search.hpp"
#include "project_view_model.hpp"
#include "session.hpp"

using edi_app::OnlineSearch;

namespace {

// The answer to each name searched: ids from 0 to `count` - 1, those in `quartz` with the formula SiO2, all others TiO2.
struct Answer {
    int count;
    QSet<int> quartz;
};
const QMap<QString, Answer> kAnswers{{"late", {250, {120, 130, 249}}}, {"few", {150, {5, 6, 7}}}, {"none", {150, {}}}};

class Database : public QTcpServer {
   public:
    int pages = 0;         // the requests for entries so far, each of at most 100
    bool failing = false;  // answers no request for entries
    bool holding = false;  // the collection's list gets no answer until release()
    int lists = 0;         // the requests for it so far
    int most = 0;          // the most of them that waited at once

    Database() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket* socket = nextPendingConnection())
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                    const QUrl url(QString::fromLatin1(socket->readAll().split(' ').value(1)));
                    if (url.path().endsWith("/index.json")) {
                        ++lists;
                        held_.append({socket, url.path().startsWith("/other/") ? "x-ray" : "neutron"});
                        most = std::max(most, waiting());
                        if (!holding) release();
                    } else if (url.path().startsWith("/collection/") || url.path().startsWith("/other/")) send(socket, "404 Not Found", {});
                    else reply(socket, QUrlQuery(url));
                });
        });
        listen(QHostAddress::LocalHost);
    }
    // How many requests for the list wait now; one given up has closed its connection.
    int waiting() const {
        return static_cast<int>(std::count_if(held_.begin(), held_.end(), [](const Held& held) { return held.waits(); }));
    }
    // Answers the one that has waited longest, or the newest, with an entry of this radiation.
    void answer(bool newest, const QByteArray& radiation) {
        const Held held = newest ? held_.takeLast() : held_.takeFirst();
        send(held.socket, "200 OK", list(radiation));
    }
    void release() {
        holding = false;
        for (const Held& held : std::exchange(held_, {}))
            if (held.waits())
                send(held.socket, "200 OK", list(held.radiation));
    }

   private:
    struct Held {
        QPointer<QTcpSocket> socket;
        QByteArray radiation;  // of the list's one entry
        bool waits() const { return socket && socket->state() == QTcpSocket::ConnectedState; }
    };
    QString name_;
    QList<Held> held_;
    static QByteArray list(const QByteArray& radiation) {
        return QByteArray(R"({"schema": "edi-data-index/1", "entries": [{"id": "one", "kind": "data", "name": "One", "radiation": "RADIATION",
            "technique": "constant wavelength", "files": [{"path": "data/one.xye", "format": "xye", "bytes": 5, "sha256": ""}]}]})").replace("RADIATION", radiation);
    }
    static void send(QTcpSocket* socket, const QByteArray& status, const QByteArray& body) {
        socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) +
                      "\r\n\r\n" + body);
        socket->disconnectFromHost();
    }
    void reply(QTcpSocket* socket, const QUrlQuery& query) {
        const QString format = query.queryItemValue("format");
        if (query.hasQueryItem("text")) name_ = query.queryItemValue("text");
        const Answer answer = kAnswers.value(name_, {250, {}});
        QByteArray body;
        if (format == "count") body = QByteArray::number(answer.count);
        else if (format == "lst")
            for (int id = 0; id < answer.count; ++id) body += QByteArray::number(id) + '\n';
        else {
            ++pages;
            QJsonArray rows;
            for (const QString& id : query.queryItemValue("id", QUrl::FullyDecoded).split(',', Qt::SkipEmptyParts))
                rows.append(QJsonObject{{"file", id}, {"formula", name_ == "all" || answer.quartz.contains(id.toInt()) ? "- O2 Si -" : "- O2 Ti -"}});
            body = QJsonDocument(rows).toJson();
        }
        send(socket, failing && format == "json" ? "500 Broken" : "200 OK", body);
    }
};

// Waits in the event loop; QTRY_VERIFY sleeps between two looks.
template <typename Condition>
bool soon(Condition condition, QDeadlineTimer end = QDeadlineTimer(5000)) {
    QTimer wake;
    wake.start(50);
    while (!condition() && !end.hasExpired()) QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    return condition();
}

}  // namespace

class OnlineSearchMore : public QObject {
    Q_OBJECT

    QTemporaryDir folder_;
    Database database_;
    std::unique_ptr<QQmlApplicationEngine> engine_;
    std::unique_ptr<QObject> window_;
    QObject* dialog_ = nullptr;
    OnlineSearch* search_ = nullptr;
    edi_app::OnlineSourcesModel* sources_ = nullptr;

    QQuickItem* item(const QString& name) const {
        QList<QQuickItem*> items{dialog_->property("contentItem").value<QQuickItem*>()};
        while (!items.isEmpty()) {
            QQuickItem* at = items.takeLast();
            if (at->objectName() == name) return at;
            items.append(at->childItems());
        }
        return nullptr;
    }
    bool shown(const QString& name) const { return item(name) != nullptr && item(name)->isVisible(); }
    QString count() const { return item("onlineLoad.count")->property("text").toString(); }
    int rows() const { return search_->results()->rowCount(); }
    void find(const QString& name) {
        database_.pages = 0;
        dialog_->setProperty("values", QVariantMap{{"name", name}, {"formula", "SiO2"}});
        QVERIFY(QMetaObject::invokeMethod(dialog_, "runSearch"));
        QVERIFY(soon([&] { return !search_->busy(); }));
        QTest::qWait(100);  // time for the table to lay out its rows, and to ask for more by itself if it would
    }
    void press(const QString& name) {
        QVERIFY2(shown(name), qPrintable(name + " is not offered"));
        QVERIFY(QMetaObject::invokeMethod(item(name), "clicked"));
        QVERIFY(soon([&] { return !search_->loadingMore(); }));
        QTest::qWait(100);
    }
    void open(const QString& kind = QStringLiteral("structure"), const QString& source = QStringLiteral("cod")) {
        const QDeadlineTimer end(5000);
        const auto* host = qobject_cast<QQuickWindow*>(window_.get());
        QVERIFY2(host && soon([&] { return host->isExposed(); }, end), "The search window is exposed before opening its dialog");
        // fromValue(nullptr) makes the same value, but MSVC warns of the code in it that nullptr never reaches (C4702).
        const QVariant null = QVariant::fromMetaType(QMetaType::fromType<std::nullptr_t>());
        QVERIFY(QMetaObject::invokeMethod(dialog_, "openFor", Q_ARG(QVariant, kind), Q_ARG(QVariant, null), Q_ARG(QVariant, false)));
        QVERIFY2(dialog_->property("visible").toBool(), "The live project admits the search dialog");
        QVERIFY2(soon([&] { return dialog_->property("opened").toBool(); }, end), "The search dialog completes its enter transition");
        QCOMPARE(search_->sourceId(), source);
    }

    // A fresh window, which has read no list yet.
    void makeWindow() {
        window_.reset();
        database_.release();
        const int lists = database_.lists;
        QVERIFY(folder_.isValid());
        QTemporaryDir destination(folder_.filePath(QStringLiteral("session-XXXXXX")));
        QVERIFY(destination.isValid());
        destination.setAutoRemove(false);  // the containing fixture removes it after the engine closes
        qputenv("EDI_ONLINE_SOURCES", QStringLiteral("cod=http://127.0.0.1:%1;easydiffraction=http://127.0.0.1:%1/collection")
                                          .arg(database_.serverPort()).toUtf8());
        engine_ = std::make_unique<QQmlApplicationEngine>();
        edi_app::configure_engine(*engine_);
        // The dialog opens only for a project that takes what is found.
        auto* session = engine_->singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->createProject("search", {}, destination.filePath("search")), qPrintable(session->lastError()));
        QVERIFY(soon([&] { return session->project() && session->project()->takesChanges(); }));
        sources_ = session->onlineSources();
        QQmlComponent component(engine_.get());
        component.setData("import QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { width: 1200; height: 900; visible: true; property alias dialog: online\n"
                          "OnlineLoadDialog { id: online; project: Session.project; lastSource: ({structure: 'cod'}) } }", QUrl());
        window_.reset(component.create());
        QVERIFY2(window_, qPrintable(component.errorString()));
        dialog_ = window_->property("dialog").value<QObject*>();
        search_ = dialog_->property("search").value<OnlineSearch*>();
        QVERIFY(soon([&] { return database_.lists > lists; }));  // the app's own examples, from the same list
    }

   private slots:
    void initTestCase() {
        makeWindow();
        open();
    }
    void cleanupTestCase() {
        window_.reset();
        engine_.reset();
    }

    void noneOfTheFirstHundredFits() {
        find("late");
        QCOMPARE(rows(), 0);
        QCOMPARE(count(), QStringLiteral("250 entries, 100 checked, 0 match"));
        QCOMPARE(database_.pages, 1);  // nothing is asked for without a press
        press("onlineLoad.more");
        QCOMPARE(count(), QStringLiteral("250 entries, 200 checked, 2 match"));
        QCOMPARE(database_.pages, 2);
        press("onlineLoad.more");
        QCOMPARE(count(), QStringLiteral("250 entries, 250 checked, 3 match"));
        QCOMPARE(rows(), 3);
        QVERIFY(!shown("onlineLoad.more"));
        QCOMPARE(database_.pages, 3);
    }
    void aFewOfTheFirstHundredFit() {
        find("few");
        QCOMPARE(count(), QStringLiteral("150 entries, 100 checked, 3 match"));
        QCOMPARE(database_.pages, 1);
        press("onlineLoad.more");
        QCOMPARE(count(), QStringLiteral("150 entries, 150 checked, 3 match"));
    }
    void noneFitsAtAll() {
        find("none");
        press("onlineLoad.more");
        QCOMPARE(count(), QStringLiteral("150 entries, 150 checked, 0 match"));
        QVERIFY(!shown("onlineLoad.more"));
        QVERIFY(search_->searched());
    }
    void theNextHundredFails() {
        find("late");
        database_.failing = true;
        press("onlineLoad.more");
        database_.failing = false;
        QVERIFY(!shown("onlineLoad.more"));
        QCOMPARE(count(), QStringLiteral("250 entries, 100 checked, 0 match"));
        press("onlineLoad.retry");
        QCOMPARE(count(), QStringLiteral("250 entries, 200 checked, 2 match"));
        QVERIFY(shown("onlineLoad.more"));
    }
    void closedAndOpenedAgain() {
        find("late");
        press("onlineLoad.more");
        QVERIFY(QMetaObject::invokeMethod(dialog_, "close"));
        QVERIFY(soon([&] { return !dialog_->property("visible").toBool(); }));
        open();
        QCOMPARE(count(), QStringLiteral("250 entries, 200 checked, 2 match"));
        press("onlineLoad.more");
        QCOMPARE(rows(), 3);
    }
    void allFit() {
        find("all");
        QVERIFY(rows() >= 100);
        QVERIFY(!shown("onlineLoad.more"));  // scrolling asks for the next ones, as before
        QQuickItem* table = item("onlineLoad.results");
        const int before = rows();
        table->setProperty("contentY", table->property("contentHeight").toDouble() - table->height());
        QVERIFY(soon([&] { return rows() > before; }));
        QVERIFY(count().endsWith(QStringLiteral(" loaded")) || rows() == 250);
    }
    // Search or Clear pressed while the collection's list still loads: Radiation and Technique become selectors once it
    // is there, and what was typed stays.
    void choicesComeAfterAnEarlyPress_data() {
        QTest::addColumn<QString>("button");
        QTest::addColumn<QVariantMap>("typed");
        QTest::addColumn<QString>("shows");  // the Radiation selector
        QTest::newRow("none") << QString() << QVariantMap{{"radiation", "neutron"}} << QStringLiteral("neutron");
        QTest::newRow("search") << QStringLiteral("onlineLoad.search") << QVariantMap{{"radiation", "neutron"}} << QStringLiteral("neutron");
        QTest::newRow("search, half a word") << QStringLiteral("onlineLoad.search") << QVariantMap{{"radiation", "neutr"}} << QStringLiteral("neutr");
        QTest::newRow("search, refused") << QStringLiteral("onlineLoad.search") << QVariantMap{{"formula", "?"}, {"radiation", "neutron"}} << QStringLiteral("neutron");
        QTest::newRow("clear") << QStringLiteral("onlineLoad.clear") << QVariantMap{{"radiation", "neutron"}} << QStringLiteral("Any radiation");
    }
    void choicesComeAfterAnEarlyPress() {
        QFETCH(const QString, button);
        QFETCH(const QVariantMap, typed);
        QFETCH(const QString, shows);
        makeWindow();
        database_.holding = true;
        open(QStringLiteral("data"), QStringLiteral("easydiffraction"));
        QVERIFY(soon([&] { return database_.waiting() == 1; }));
        dialog_->setProperty("values", typed);
        QVERIFY(shown("onlineLoad.field.radiation") && shown("onlineLoad.field.technique"));
        const int asked = database_.lists;
        database_.most = 0;
        if (!button.isEmpty()) {
            QVERIFY(QMetaObject::invokeMethod(item(button), "clicked"));
            QVERIFY(soon([&] { return database_.lists > asked && database_.waiting() == 1; }));
            QCOMPARE(database_.most, 1);  // the list is never read twice at once
            QCOMPARE(search_->message().isEmpty(), !typed.contains("formula"));
        }
        database_.release();
        QVERIFY(soon([&] { return shown("onlineLoad.choice.radiation") && shown("onlineLoad.choice.technique"); }));
        QVERIFY(!shown("onlineLoad.field.radiation") && !shown("onlineLoad.field.technique"));
        QQuickItem* const radiation = item("onlineLoad.choice.radiation");
        QCOMPARE(radiation->property("displayText").toString(), shows);
        QVERIFY(database_.lists <= asked + 1);
        if (button.endsWith("search") && !typed.contains("formula")) QVERIFY(soon([&] { return rows() == 1; }));
        // A choice made then holds.
        QVERIFY(QMetaObject::invokeMethod(radiation, "activated", Q_ARG(int, 1)));
        QCOMPARE(radiation->property("displayText").toString(), QStringLiteral("neutron"));
        QCOMPARE(dialog_->property("values").toMap().value("radiation").toString(), QStringLiteral("neutron"));
    }
    void choicesStayEmptyAfterClosing() {
        makeWindow();
        database_.holding = true;
        open(QStringLiteral("data"), QStringLiteral("easydiffraction"));
        QVERIFY(soon([&] { return database_.waiting() == 1; }));
        QVERIFY(QMetaObject::invokeMethod(dialog_, "close"));
        QVERIFY(soon([&] { return database_.waiting() == 0; }));
        database_.release();
        QTest::qWait(100);
        QVERIFY(search_->fields()->optionsAt(search_->fields()->indexOfKey("radiation")).isEmpty());
    }
    // A source's address changed in Preferences: neither the choices nor the results of the earlier one stay under it.
    void anotherAddressIsAnotherCatalogue() {
        makeWindow();
        const QString at = QStringLiteral("http://127.0.0.1:%1").arg(database_.serverPort());
        sources_->add();
        const QString id = sources_->sourcesFor(QStringLiteral("data")).constLast().id;
        const auto removed = qScopeGuard([&] { sources_->remove(id); });
        sources_->setUrl(id, at + "/collection");
        dialog_->setProperty("lastSource", QVariantMap{{"data", id}});
        const auto radiations = [&] { return search_->fields()->optionsAt(search_->fields()->indexOfKey("radiation")); };
        open(QStringLiteral("data"), id);
        QVERIFY(soon([&] { return radiations() == QStringList("neutron"); }));
        QVERIFY(QMetaObject::invokeMethod(dialog_, "runSearch"));
        QVERIFY(soon([&] { return rows() == 1; }));
        QVERIFY(QMetaObject::invokeMethod(dialog_, "close"));
        QVERIFY(soon([&] { return !dialog_->property("visible").toBool(); }));
        database_.holding = true;
        sources_->setUrl(id, at + "/other");
        open(QStringLiteral("data"), id);
        QCOMPARE(rows(), 0);
        QCOMPARE(radiations(), QStringList());
        QVERIFY(QMetaObject::invokeMethod(dialog_, "runSearch"));
        QVERIFY(search_->busy());
        database_.release();
        QVERIFY(soon([&] { return rows() == 1; }));
        QCOMPARE(radiations(), QStringList("x-ray"));
    }
    // What a press reports can end it (its reader resets the search): then nothing of it arrives.
    void endedByItsOwnNews_data() {
        QTest::addColumn<QString>("button");
        QTest::addColumn<QVariantMap>("typed");
        QTest::newRow("the choices") << QStringLiteral("onlineLoad.search") << QVariantMap{};
        QTest::newRow("a refusal") << QStringLiteral("onlineLoad.search") << QVariantMap{{"formula", "?"}};
        QTest::newRow("clear") << QStringLiteral("onlineLoad.clear") << QVariantMap{};
    }
    void endedByItsOwnNews() {
        QFETCH(const QString, button);
        QFETCH(const QVariantMap, typed);
        makeWindow();
        database_.holding = true;
        open(QStringLiteral("data"), QStringLiteral("easydiffraction"));
        QVERIFY(soon([&] { return database_.waiting() == 1; }));
        dialog_->setProperty("values", typed);
        bool ended = false;
        QObject here;  // the connections end with this test
        const auto end = [&] {
            if (std::exchange(ended, true)) return;
            search_->reset();
        };
        if (!typed.isEmpty()) connect(search_, &OnlineSearch::messageChanged, &here, [&, end] { if (!search_->message().isEmpty()) end(); });
        else if (button.endsWith("clear")) connect(search_, &OnlineSearch::searchedChanged, &here, end);
        else connect(search_, &OnlineSearch::fieldsChanged, &here, end);
        const int asked = database_.lists;
        QVERIFY(QMetaObject::invokeMethod(item(button), "clicked"));
        if (!ended) QVERIFY(soon([&] { return database_.waiting() == 1; }));
        database_.release();
        QVERIFY(soon([&] { return ended; }));
        QTest::qWait(100);
        QVERIFY(!search_->busy() && !search_->searched());
        QCOMPARE(rows(), 0);
        if (button.endsWith("clear") || !typed.isEmpty()) QVERIFY(!shown("onlineLoad.choice.radiation"));
        if (!typed.isEmpty()) QCOMPARE(database_.lists, asked);  // the refusal comes first, so nothing is asked for it
    }
    // Two requests for one list whose replies arrive the other way round: the later request's stays.
    void theLaterListStays() {
        makeWindow();
        database_.holding = true;
        open(QStringLiteral("data"), QStringLiteral("easydiffraction"));
        QVERIFY(soon([&] { return database_.waiting() == 1; }));
        search_->prepare();
        QVERIFY(soon([&] { return database_.waiting() == 2; }));
        const auto radiations = [&] { return search_->fields()->optionsAt(search_->fields()->indexOfKey("radiation")); };
        database_.answer(true, "x-ray");
        QVERIFY(soon([&] { return radiations() == QStringList("x-ray"); }));
        QSignalSpy again(search_, &OnlineSearch::fieldsChanged);
        database_.answer(false, "neutron");
        QVERIFY(soon([&] { return !again.isEmpty(); }));
        QCOMPARE(radiations(), QStringList("x-ray"));
        search_->reset();
        QVERIFY(QMetaObject::invokeMethod(dialog_, "runSearch"));
        QCOMPARE(radiations(), QStringList("x-ray"));
    }
};

int online_search_more_tests(int argc, char** argv) {
    OnlineSearchMore test;
    return QTest::qExec(&test, argc, argv);
}

#include "online_search_more_tests.moc"
