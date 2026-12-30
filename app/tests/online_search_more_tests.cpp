// SPDX-License-Identifier: BSD-3-Clause
// A long answer of the crystallography database (COD) comes 100 entries at a time, and the fields it does not search
// itself are compared in the app. Few or none of the first 100 may fit: the dialog says so and offers the next ones,
// one press at a time. The database is a server on 127.0.0.1.
//
// edi_online_search_tests runs these cases after those of online_search_paging_tests.cpp.
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>
#include <QtTest/QtTest>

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

    Database() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket* socket = nextPendingConnection())
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                    const QUrl url(QString::fromLatin1(socket->readAll().split(' ').value(1)));
                    reply(socket, QUrlQuery(url));
                });
        });
        listen(QHostAddress::LocalHost);
    }

   private:
    QString name_;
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
        socket->write(QByteArray("HTTP/1.1 ") + (failing && format == "json" ? "500 Broken" : "200 OK") +
                      "\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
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

    QTemporaryDir empty_;
    QTemporaryDir folder_;
    Database database_;
    std::unique_ptr<QQmlApplicationEngine> engine_;
    std::unique_ptr<QObject> window_;
    QObject* dialog_ = nullptr;
    OnlineSearch* search_ = nullptr;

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
    void open() {
        const QDeadlineTimer end(5000);
        const auto* host = qobject_cast<QQuickWindow*>(window_.get());
        QVERIFY2(host && soon([&] { return host->isExposed(); }, end), "The search window is exposed before opening its dialog");
        // fromValue(nullptr) makes the same value, but MSVC warns of the code in it that nullptr never reaches (C4702).
        const QVariant null = QVariant::fromMetaType(QMetaType::fromType<std::nullptr_t>());
        QVERIFY(QMetaObject::invokeMethod(dialog_, "openFor", Q_ARG(QVariant, "structure"), Q_ARG(QVariant, null), Q_ARG(QVariant, false)));
        QVERIFY2(dialog_->property("visible").toBool(), "The live project admits the search dialog");
        QVERIFY2(soon([&] { return dialog_->property("opened").toBool(); }, end), "The search dialog completes its enter transition");
        QCOMPARE(search_->sourceId(), QStringLiteral("cod"));
    }

   private slots:
    void initTestCase() {
        qputenv("EDI_ONLINE_SOURCES", QStringLiteral("cod=http://127.0.0.1:%1;easydiffraction=%2")
                                          .arg(database_.serverPort()).arg(QUrl::fromLocalFile(empty_.path()).toString()).toUtf8());
        engine_ = std::make_unique<QQmlApplicationEngine>();
        edi_app::configure_engine(*engine_);
        // The dialog opens only for a project that takes what is found.
        auto* session = engine_->singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->createProject("search", {}, folder_.filePath("search")), qPrintable(session->lastError()));
        QVERIFY(soon([&] { return session->project() && session->project()->takesChanges(); }));
        QQmlComponent component(engine_.get());
        component.setData("import QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { width: 1200; height: 900; visible: true; property alias dialog: online\n"
                          "OnlineLoadDialog { id: online; project: Session.project; lastSource: ({structure: 'cod'}) } }", QUrl());
        window_.reset(component.create());
        QVERIFY2(window_, qPrintable(component.errorString()));
        dialog_ = window_->property("dialog").value<QObject*>();
        search_ = dialog_->property("search").value<OnlineSearch*>();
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
};

int online_search_more_tests(int argc, char** argv) {
    OnlineSearchMore test;
    return QTest::qExec(&test, argc, argv);
}

#include "online_search_more_tests.moc"
