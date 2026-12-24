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
        QVERIFY2(answer.results.has_value(), "Results in a real folder are found");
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
