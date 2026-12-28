// SPDX-License-Identifier: BSD-3-Clause
// The end of a program while a search or a linked scan's download still runs: this program starts itself, and each
// child ends in its own way. The child's table stands for the static tables the work reads; its end is held open, so
// work that is still running then always meets it.
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest/QtTest>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "edi/online_link.hpp"
#include "edi/scan_demand.hpp"
#include "neutral_formats.hpp"
#include "program_end.hpp"
#include "scan_downloader.hpp"

namespace {

using namespace std::chrono_literals;
constexpr int kCode = 7;        // the program's own result
constexpr int kTableGone = 99;  // the work read the table after its end

std::atomic<bool> table_gone = false;
struct Table {
    ~Table() {
        table_gone = true;
        std::puts("table destroyed");
        std::fflush(stdout);
        std::this_thread::sleep_for(500ms);
    }
};

std::optional<QTemporaryDir>& folder() {
    static std::optional<QTemporaryDir> dir;
    return dir;
}
void remove_folder() {
    folder().reset();
    std::puts("cleaned up");  // left in the buffer: the end writes it
}

void search_for(std::chrono::milliseconds time) {
    const auto end = std::chrono::steady_clock::now() + time;
    while (std::chrono::steady_clock::now() < end) {
        if (table_gone) std::_Exit(kTableGone);
        std::this_thread::sleep_for(1ms);
    }
    std::puts("search finished");
}

// Opens a linked scan of three files with the app's own downloader, closes it as a closing project does while the first
// file is fetched for `time`, and returns.
void download_for(std::chrono::milliseconds time) {
    const std::string bytes = "1 2 3\n";
    const std::string digest = QCryptographicHash::hash(QByteArray::fromStdString(bytes), QCryptographicHash::Sha256).toHex().toStdString();
    const std::vector<edi::online::ListedFile> members{{"a.xye", digest, 6}, {"b.xye", digest, 6}, {"c.xye", digest, 6}};
    edi::online::set_cache_root(folder()->path().toStdString());
    edi::online::DataLink link;
    link.collection_id = "scan";
    link.file_count = 3;
    link.digest = edi::online::file_list_digest(members);
    const edi::online::VerifiedView view = edi::online::demand_view(link);
    static std::atomic<bool> started = false;
    const auto demand = std::make_shared<edi::ScanDemand>(link, members, [bytes, time](const edi::online::ListedFile&) {
        started = true;
        search_for(time);
        return edi::online::MemberReply{true, bytes, {}, false};
    }, view.path);
    edi_app::ScanDownloader downloader;
    downloader.setScan(demand, {{"a.xye"}, {"b.xye"}, {"c.xye"}});
    while (!started) std::this_thread::sleep_for(1ms);
    demand->close();
}

int child(const QByteArray& way) {
    static const Table table;
    folder().emplace();
    std::printf("folder %s\n", qPrintable(folder()->path()));
    std::atomic<bool> started = false;
    const auto start = [&started](std::chrono::milliseconds time) {
        (void)edi_app::run_search([&started, time] {
            started = true;
            search_for(time);
        });
        while (!started) std::this_thread::sleep_for(1ms);
    };
    if (way == "short") start(200ms);
    if (way == "long" || way == "left" || way == "unguarded") start(60s);
    if (way == "left") edi_app::search_pool()->releaseThread();  // as a search nobody waits for lends its place
    if (way == "queued") {
        start(200ms);
        (void)edi_app::run_search([] { search_for(60s); });
    }
    if (way == "scan") download_for(200ms);
    if (way == "scan-long") download_for(60s);
    if (way == "scan-unguarded") download_for(60s);
    if (way.endsWith("unguarded")) return kCode;
    return edi_app::end_program(kCode, remove_folder, 1s);
}

}  // namespace

class ProgramEndTests : public QObject {
    Q_OBJECT

   private slots:
    void ends_data() {
        QTest::addColumn<int>("code");
        QTest::addColumn<bool>("ordinary");
        QTest::addColumn<int>("finished");
        QTest::newRow("none") << kCode << true << 0;
        QTest::newRow("short") << kCode << true << 1;
        QTest::newRow("queued") << kCode << true << 1;
        QTest::newRow("long") << kCode << false << 0;
        QTest::newRow("left") << kCode << false << 0;
        // Without end_program() the work meets the destroyed table, so the rows above can fail.
        QTest::newRow("unguarded") << kTableGone << true << 0;
        QTest::newRow("scan") << kCode << true << 1;
        QTest::newRow("scan-long") << kCode << false << 0;
        QTest::newRow("scan-unguarded") << kTableGone << true << 0;
    }
    void ends() {
        QFETCH(int, code);
        QFETCH(bool, ordinary);
        QFETCH(int, finished);
        QProcess process;
        QElapsedTimer clock;
        clock.start();
        process.start(QCoreApplication::applicationFilePath(),
                      {QStringLiteral("--end"), QString::fromLatin1(QTest::currentDataTag())});
        QVERIFY(process.waitForFinished(20000));
        const QString out = QString::fromLocal8Bit(process.readAllStandardOutput()).remove(u'\r');
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QVERIFY2(process.exitCode() == code, qPrintable(QString::number(process.exitCode()) + u'\n' + out));
        QCOMPARE(out.contains(QStringLiteral("table destroyed")), ordinary);
        QCOMPARE(out.contains(QStringLiteral("cleaned up")), !ordinary);
        QCOMPARE(out.count(QStringLiteral("search finished")), finished);
        if (!ordinary) QVERIFY(clock.elapsed() >= 1000);
        const QString made = out.section(u'\n', 0, 0).section(u' ', 1);
        QVERIFY(!made.isEmpty());
        if (code == kCode) QVERIFY2(!QFileInfo::exists(made), qPrintable(made));
        else QDir(made).removeRecursively();
    }
};

int main(int argc, char** argv) {
    if (argc == 3 && qstrcmp(argv[1], "--end") == 0) return child(argv[2]);
    QCoreApplication app(argc, argv);
    edi_app::use_neutral_formats();
    ProgramEndTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "program_end_tests.moc"
