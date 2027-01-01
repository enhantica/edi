// SPDX-License-Identifier: BSD-3-Clause
// Scan results set aside for a run are taken up and removed only in real folders of the project
// (ADR-0137). What a link in their place names is left exactly as it was.
//
// edi_scan_save_tests runs these cases after its own.
#include "crysta/analysis.hpp"

// Qt defines slots as a macro.
#include <QDir>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#include "edi/io.hpp"
#include "scan_session.hpp"

namespace fs = std::filesystem;
using edi_app::ScanSession;

namespace {

void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// Every entry under `folder`: a file's text, a link's target, a folder's mark.
std::map<std::string, std::string> tree(const fs::path& folder) {
    std::map<std::string, std::string> entries;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        std::string& held = entries[entry.path().lexically_relative(folder).generic_string()];
        if (entry.is_symlink())
            held = "link " + fs::read_symlink(entry.path()).generic_string();
        else if (entry.is_directory())
            held = "folder";
        else {
            std::ifstream in(entry.path(), std::ios::binary);
            held.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
    }
    return entries;
}

// A project with a scan's results, beside another folder that holds a folder named as set-aside
// results are.
struct Place {
    QTemporaryDir root;
    fs::path other = fs::path(root.path().toStdString()) / "other";
    edi::Project project;
    fs::path analysis, aside;

    Place() {
        project.path = (fs::path(root.path().toStdString()) / "project").string();
        analysis = fs::path(project.path) / "analysis";
        aside = analysis / ".edi-set-aside";
        put(other / "results-2025/results.csv", "somebody's own results\n");
        put(other / "results-2025/report.txt", "somebody's own report\n");
        fs::create_directories(analysis);
    }
};

QString native(const fs::path& path) {
    return QDir::toNativeSeparators(QString::fromStdString(path.string()));
}

bool link(const fs::path& target, const fs::path& at) {
    std::error_code error;
    fs::create_directory_symlink(target, at, error);
    return !error;
}

}  // namespace

class SetAsideFolderTests : public QObject {
    Q_OBJECT
   private slots:
    void aLinkedPlaceIsLeftAlone_data() {
        QTest::addColumn<bool>("results");
        QTest::newRow("no results in the project") << false;
        QTest::newRow("results in the project") << true;
    }
    void aLinkedPlaceIsLeftAlone() {
        QFETCH(bool, results);
        const Place place;
        if (!link(place.other, place.aside)) QSKIP("this system makes no links for this user");
        if (results) put(place.analysis / "results.csv", "the project's results\n");
        const auto before = tree(place.root.path().toStdString());
        const ScanSession session(nullptr);
        const auto answer = session.setAside(place.project);
        QVERIFY2(!answer.results, "Nothing behind the link is taken for the project's results");
        QVERIFY2(answer.why.isEmpty(), qPrintable(answer.why));  // it does not hold the project
        QVERIFY2(tree(place.root.path().toStdString()) == before,
                 "No file changes on either side of the link");
        QCOMPARE(answer.foreign, QStringList{native(place.aside)});
    }
    void aLinkedAnalysisFolderIsLeftAlone() {
        const Place place;
        fs::remove(place.analysis);
        put(place.other / ".edi-set-aside/results-1/results.csv", "another project's results\n");
        put(place.other / "results.csv", "newer\n");
        if (!link(place.other, place.analysis)) QSKIP("this system makes no links for this user");
        const auto before = tree(place.root.path().toStdString());
        const ScanSession session(nullptr);
        const auto answer = session.setAside(place.project);
        QVERIFY2(!answer.results, "Another project's results are not taken for this one's");
        QVERIFY2(tree(place.root.path().toStdString()) == before,
                 "No file changes on either side of the link");
        QCOMPARE(answer.foreign, QStringList{native(place.analysis)});
    }
    void realResultsComeBackBesideALinkedFolder() {
        const Place place;
        put(place.aside / "results-1/results.csv", "the project's results\n");
        if (!link(place.other / "results-2025", place.aside / "results-2"))
            QSKIP("this system makes no links for this user");
        const auto other = tree(place.other);
        ScanSession session(nullptr);
        const auto answer = session.setAside(place.project);
        if (!answer.results) QFAIL("Results in a real folder are found");
        QCOMPARE(answer.results->files.size(), std::size_t{1});
        QCOMPARE(answer.results->files.front().second, std::string("the project's results\n"));
        const QString refusal = session.putBack(place.project, *answer.results);
        QVERIFY2(refusal.isEmpty(), qPrintable(refusal));
        const auto now = tree(place.project.path);
        QCOMPARE(now.at("analysis/results.csv"), std::string("the project's results\n"));
        QVERIFY2(!now.contains("analysis/.edi-set-aside/results-1"),
                 "The folder they came from is removed");
        QVERIFY2(now.contains("analysis/.edi-set-aside/results-2"), "The link beside it stays");
        QVERIFY2(tree(place.other) == other, "What the link names stays as it was");
        QCOMPARE(answer.foreign, QStringList{native(place.aside / "results-2")});
    }
    // Of two folders the newest comes back, and the older one never does.
    void theOlderOfTwoFoldersStaysKept() {
        const Place place;
        put(place.aside / "results-1/results.csv", "older\n");
        put(place.aside / "results-2/results.csv", "newer\n");
        ScanSession session(nullptr);
        const auto answer = session.setAside(place.project);
        if (!answer.results) QFAIL("The newest results are found");
        QCOMPARE(answer.results->files.front().second, std::string("newer\n"));
        QCOMPARE(answer.kept, QStringList{native(place.aside / "kept-1")});
        QCOMPARE(tree(place.project.path).at("analysis/.edi-set-aside/kept-1/results.csv"), std::string("older\n"));
    }
    // What 26.20 and earlier set aside for an Undo and never let go: gone once the project holds as many results of its
    // own, kept and named when they may be the only ones or hold anything else.
    void whatEarlierVersionsSetAsideGoesOnlyWhenSuperseded_data() {
        QTest::addColumn<QString>("own");
        QTest::addColumn<QString>("aside");
        QTest::addColumn<QString>("beside");
        QTest::addColumn<bool>("goes");
        const QString one = QStringLiteral("file_path,x\na,1\n"), two = one + QStringLiteral("b,2\n");
        QTest::newRow("as many results") << two << two << QString() << true;
        QTest::newRow("more results") << two << one << QString() << true;
        QTest::newRow("fewer results") << one << two << QString() << false;
        QTest::newRow("a header only") << QStringLiteral("file_path,x\n") << one << QString() << false;
        QTest::newRow("no results") << QString() << one << QString() << false;
        QTest::newRow("a file of the user's") << two << one << QStringLiteral("notes.txt") << false;
    }
    void whatEarlierVersionsSetAsideGoesOnlyWhenSuperseded() {
        QFETCH(QString, own);
        QFETCH(QString, aside);
        QFETCH(QString, beside);
        QFETCH(bool, goes);
        const Place place;
        if (!own.isEmpty()) put(place.analysis / "results.csv", own.toStdString());
        QStringList names;
        for (const char* name : {"replaced-1763000000000-1", "taken-1763000000000-2"}) {
            put(place.aside / name / "results.csv", aside.toStdString());
            put(place.aside / name / "scan-run.json", "{}\n");
            if (!beside.isEmpty()) put(place.aside / name / beside.toStdString(), "mine\n");
            names << native(place.aside / name);
        }
        const auto before = tree(place.root.path().toStdString());
        const auto answer = ScanSession(nullptr).setAside(place.project);
        QVERIFY2(!answer.results && answer.why.isEmpty(), qPrintable(answer.why));
        QCOMPARE(answer.earlier, goes ? QStringList() : names);
        if (goes) {
            QVERIFY(!fs::exists(place.aside));
            QCOMPARE(tree(place.project.path).at("analysis/results.csv"), own.toStdString());
        } else {
            QVERIFY(tree(place.root.path().toStdString()) == before);
        }
    }
    void aLinkNamedAsEarlierResultsStays() {
        const Place place;
        put(place.analysis / "results.csv", "file_path,x\na,1\n");
        fs::create_directories(place.aside);
        if (!link(place.other / "results-2025", place.aside / "taken-1-1")) QSKIP("this system makes no links for this user");
        const auto before = tree(place.root.path().toStdString());
        const auto answer = ScanSession(nullptr).setAside(place.project);
        QCOMPARE(answer.earlier, QStringList{native(place.aside / "taken-1-1")});
        QVERIFY(tree(place.root.path().toStdString()) == before);
    }
    void aCopyLeavesOutWhatIsSetAside() {
        const Place place;
        put(place.aside / "taken-1-1/results.csv", "file_path,x\na,1\n");
        put(place.analysis / "results.csv", "file_path,x\na,1\n");
        ScanSession::leaveSetAsideOut(place.project.path);
        QVERIFY(!fs::exists(place.aside));
        QVERIFY(fs::exists(place.analysis / "results.csv"));
        if (!link(place.other, place.aside)) QSKIP("this system makes no links for this user");
        const auto other = tree(place.other);
        ScanSession::leaveSetAsideOut(place.project.path);
        QVERIFY2(!fs::exists(fs::symlink_status(place.aside)), "A link in its place goes too");
        QVERIFY2(tree(place.other) == other, "What the link names stays as it was");
        put(place.aside, "a file\n");
        ScanSession::leaveSetAsideOut(place.project.path);
        QVERIFY2(!fs::exists(place.aside), "A file in its place goes too");
    }
    void aRunSetsResultsAsideInsideTheProject() {
        const Place place;
        put(place.analysis / "results.csv", "the project's results\n");
        if (!link(place.other, place.aside)) QSKIP("this system makes no links for this user");
        const auto other = tree(place.other);
        ScanSession session(nullptr);
        ScanSession::Cleared taken;
        QString refusal = session.clearFiles(place.project, taken);
        QVERIFY2(refusal.isEmpty(), qPrintable(refusal));
        QVERIFY2(!fs::exists(place.analysis / "results.csv"),
                 "The results are out of the way for the run");
        QVERIFY2(tree(place.other) == other,
                 "No lock, no copy and no folder is made behind the link");
        refusal = session.putBack(place.project, taken);
        QVERIFY2(refusal.isEmpty(), qPrintable(refusal));
        QCOMPARE(tree(place.project.path).at("analysis/results.csv"),
                 std::string("the project's results\n"));
        QVERIFY2(!fs::exists(taken.aside), "The folder the results waited in is removed");
        QVERIFY2(tree(place.other) == other, "What the link names stays as it was");
    }
};

int set_aside_folder_tests(int argc, char** argv) {
    SetAsideFolderTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "set_aside_folder_tests.moc"
