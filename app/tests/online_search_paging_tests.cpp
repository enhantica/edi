// SPDX-License-Identifier: BSD-3-Clause
// A second search of the crystallography database (COD): the rows, the ids not loaded yet and the loading signs belong
// to the search shown, whatever the search before left. The database is a server on 127.0.0.1.
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>
#include <QtTest/QtTest>

#include "combined_suites.hpp"
#include "engine_setup.hpp"
#include "online_search.hpp"
#include "online_sources.hpp"

using edi_app::OnlineResultsModel;
using edi_app::OnlineSearch;
using edi_app::OnlineSourcesModel;

namespace {

// Each name searched has its own ids: `first`, `first` + 1 and so on, `count` of them.
struct Answer {
    int first, count;
};
const QMap<QString, Answer> kAnswers{
    {"quartz", {1000000, 201}}, {"moganite", {2000000, 150}}, {"coesite", {3000000, 28}}, {"nothing", {4000000, 0}}};

class Database : public QTcpServer {
   public:
    QString hold;  // a request whose address holds this text gets no answer until release()

    Database() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket* socket = nextPendingConnection())
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                    const QByteArray request = socket->readAll();
                    const QUrl url(QString::fromLatin1(request.split(' ').value(1)));
                    asked.append(url.toString());
                    if (!hold.isEmpty() && url.toString().contains(hold)) held.append({socket, url});
                    else reply(socket, url);
                });
        });
        listen(QHostAddress::LocalHost);
    }
    void release() {
        hold.clear();
        for (const auto& [socket, url] : std::exchange(held, {}))
            if (socket) reply(socket, url);
    }
    bool waiting() const { return !held.isEmpty(); }
    QStringList asked;

   private:
    static void reply(QTcpSocket* socket, const QUrl& url) {
        const QUrlQuery query(url);
        const QString name = query.queryItemValue("text"), format = query.queryItemValue("format");
        QList<int> ids;
        for (const QString& id : query.queryItemValue("id", QUrl::FullyDecoded).split(',', Qt::SkipEmptyParts)) ids.append(id.toInt());
        const Answer named = kAnswers.value(name, {0, 0});
        for (int at = 0; at < named.count; ++at) ids.append(named.first + at);
        QByteArray body;
        if (format == "count") body = QByteArray::number(ids.size());
        else if (format == "lst")
            for (const int id : ids) body += QByteArray::number(id) + '\n';
        else {
            QJsonArray rows;
            for (const int id : ids) rows.append(QJsonObject{{"file", QString::number(id)}, {"formula", "- O2 Si -"}});
            body = QJsonDocument(rows).toJson();
        }
        const bool broken = name == "broken";
        socket->write(QByteArray("HTTP/1.1 ") + (broken ? "500 Broken" : "200 OK") + "\r\nConnection: close\r\nContent-Length: " +
                      QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
    }
    QList<std::pair<QPointer<QTcpSocket>, QUrl>> held;
};

// Waits in the event loop; QTRY_VERIFY sleeps between two looks, which adds up over the many small answers.
template <typename Condition>
bool soon(Condition condition) {
    const QDeadlineTimer end(5000);
    QTimer wake;
    wake.start(50);
    while (!condition() && !end.hasExpired()) QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    return condition();
}

}  // namespace

class OnlineSearchPaging : public QObject {
    Q_OBJECT

    QTemporaryDir empty_;
    std::unique_ptr<Database> database_;
    std::unique_ptr<OnlineSourcesModel> sources_;
    std::unique_ptr<OnlineSearch> search_;

    void start(const QString& name) {
        search_->setField("name", name);
        search_->search();
    }
    // How many rows are shown, and whether each has the id its place in the answer to `name` gives it.
    int rowsOf(const QString& name) const {
        const OnlineResultsModel* rows = search_->results();
        for (int row = 0; row < rows->rowCount(); ++row)
            if (rows->data(rows->index(row), OnlineResultsModel::IdRole).toInt() != kAnswers.value(name).first + row) return -1;
        return rows->rowCount();
    }
    void longListShown() {
        start("quartz");
        QVERIFY(soon([&] { return !search_->busy(); }));
        QCOMPARE(rowsOf("quartz"), 100);
        QCOMPARE(search_->total(), 201);
        QVERIFY(search_->moreAvailable());
    }

   private slots:
    void init() {
        database_ = std::make_unique<Database>();
        // No other source is asked: the collection is an empty folder.
        qputenv("EDI_ONLINE_SOURCES", QStringLiteral("cod=http://127.0.0.1:%1;easydiffraction=%2")
                                          .arg(database_->serverPort()).arg(QUrl::fromLocalFile(empty_.path()).toString()).toUtf8());
        sources_ = std::make_unique<OnlineSourcesModel>();
        search_ = std::make_unique<OnlineSearch>(sources_.get());
        search_->setSourceId("cod");
    }
    void cleanup() {
        database_->release();
        search_.reset();
        sources_.reset();
        database_.reset();
    }

    void aShortAnswerFollowsALongOne() {
        longListShown();
        start("coesite");
        QVERIFY(soon([&] { return !search_->busy(); }));
        QCOMPARE(rowsOf("coesite"), 28);
        search_->loadMore();  // as the table does when scrolled to its end
        QVERIFY(soon([&] { return !search_->loadingMore(); }));
        QCOMPARE(rowsOf("coesite"), 28);
        // Closed and opened again, the dialog shows the same.
        search_->cancelLoads();
        QVERIFY(search_->recall());
        QCOMPARE(rowsOf("coesite"), 28);
        QVERIFY(!search_->moreAvailable());
    }
    void theCountOfTheSearchBeforeGoes() {
        longListShown();
        start("coesite");
        QCOMPARE(search_->total(), -1);
    }
    void anEmptyAnswerFollowsALongOne() {
        longListShown();
        start("nothing");
        QVERIFY(soon([&] { return !search_->busy(); }));
        QCOMPARE(search_->total(), 0);
        QVERIFY(search_->searched() && !search_->moreAvailable());
    }
    void anErrorFollowsALongAnswer() {
        longListShown();
        start("broken");
        QVERIFY(soon([&] { return !search_->busy(); }));
        QVERIFY(!search_->message().isEmpty());
        QCOMPARE(search_->total(), -1);
        QVERIFY(!search_->moreAvailable());
    }
    void theDatabaseGoesAway() {
        longListShown();
        database_->close();
        start("coesite");
        QVERIFY(soon([&] { return !search_->busy(); }));
        QVERIFY(search_->unreachable());
        QCOMPARE(search_->total(), -1);
        QVERIFY(!search_->moreAvailable());
    }
    void aLongSearchWhileRowsLoad() {
        longListShown();
        database_->hold = "format=json";
        search_->loadMore();
        QVERIFY(search_->loadingMore());
        QVERIFY(soon([&] { return database_->waiting(); }));
        database_->hold.clear();
        start("moganite");
        QVERIFY(soon([&] { return !search_->busy(); }));
        database_->release();
        QCOMPARE(rowsOf("moganite"), 100);
        search_->loadMore();
        QVERIFY(soon([&] { return !search_->loadingMore(); }));
        QCOMPARE(rowsOf("moganite"), 150);
        QVERIFY(!search_->moreAvailable());
    }
    void aShortSearchWhileRowsLoad() {
        longListShown();
        database_->hold = "format=json";
        search_->loadMore();
        QVERIFY(soon([&] { return database_->waiting(); }));
        database_->hold.clear();
        start("coesite");
        QVERIFY(soon([&] { return !search_->busy(); }));
        QVERIFY(!search_->loadingMore());
        QCOMPARE(rowsOf("coesite"), 28);
    }
    void aSearchWhileTheFirstIsOnItsWay() {
        database_->hold = "format=lst";
        start("quartz");
        QVERIFY(soon([&] { return database_->waiting(); }));
        start("coesite");
        QVERIFY(soon([&] { return !search_->busy(); }));
        database_->release();
        QTest::qWait(20);
        QCOMPARE(rowsOf("coesite"), 28);
        QVERIFY(!search_->moreAvailable());
    }
    void closedWhileRowsLoad() {
        longListShown();
        database_->hold = "format=json";
        search_->loadMore();
        QVERIFY(soon([&] { return database_->waiting(); }));
        search_->cancelLoads();
        QVERIFY(!search_->loadingMore());
        database_->release();
        QVERIFY(search_->recall());
        QCOMPARE(rowsOf("quartz"), 100);
        search_->loadMore();
        QVERIFY(soon([&] { return !search_->loadingMore(); }));
        QCOMPARE(rowsOf("quartz"), 200);
        QVERIFY(search_->moreAvailable());
    }
    void aSearchWhileAFileLoads() {
        longListShown();
        database_->hold = ".cif";
        search_->load(0, nullptr, nullptr);
        QVERIFY(search_->progress().contains("1000000"));
        start("coesite");
        QCOMPARE(search_->progress(), QString());
        QVERIFY(soon([&] { return !search_->busy(); }));
        QCOMPARE(rowsOf("coesite"), 28);
    }
};

int online_search_more_tests(int argc, char** argv);  // online_search_more_tests.cpp
static int online_search_paging_tests(int argc, char** argv) {
    OnlineSearchPaging test;
    return QTest::qExec(&test, argc, argv);
}

int main(int argc, char** argv) {
    // The settings and folders of whoever runs the test are neither read nor written.
    const QTemporaryDir home;
    for (const char* folder : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"}) qputenv(folder, home.path().toUtf8());
    qputenv("no_proxy", "127.0.0.1");
    edi_app::finish_each_garbage_collection();
    edi_app::select_freetype_engine(argc, argv);
    const QGuiApplication app(argc, argv);
    edi_app::use_fresh_settings();
    // A named test function belongs to Paging. Listing and recording cover both suites.
    if (argc > 1 && argv[1][0] != '-') return online_search_paging_tests(argc, argv);
    return run_suites(argc, argv, {online_search_paging_tests, online_search_more_tests});
}

#include "online_search_paging_tests.moc"
