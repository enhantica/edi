// SPDX-License-Identifier: BSD-3-Clause
#include "../../tests/fixtures/projects/example_roots.hpp"

#include "crysta/analysis.hpp"

// Qt defines slots as a macro.
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <functional>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#include "edi/data_load.hpp"
#include "edi/linked_data.hpp"
#include "edi/io.hpp"
#include "edi/online_link.hpp"
#include "edi/project_import.hpp"
#include "edi/scan.hpp"
#include "edi/scan_demand.hpp"
#include "edi/scan_views.hpp"
#include "measured_data.hpp"
#include "scan_session.hpp"
#include "neutral_formats.hpp"
#include "scan_view_model.hpp"

namespace {
// A scan in `base` of one file per value, 01.xy and on, each with its value on a "TEMP" line above its points, and a
// rule that reads it.
edi::Project scan_with_values(const std::filesystem::path& base, const std::vector<std::string>& values) {
    std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential", base,
                          std::filesystem::copy_options::recursive);
    std::filesystem::remove_all(base / "experiments" / "scan");
    std::filesystem::create_directory(base / "experiments" / "scan");
    for (std::size_t i = 0; i < values.size(); ++i) {
        std::ofstream(base / "experiments" / "scan" / ("0" + std::to_string(i + 1) + ".xy"), std::ios::binary)
            << "TEMP " << values[i] << "\n40 5 1\n44 6 1\n48 7 1\n";
    }
    std::ofstream(base / "analysis" / "analysis.edi", std::ios::binary)
        << "_edi.schema_version 3\n_fitting_mode.type sequential\n_sequential_fit.data_dir experiments/scan\n"
           "_sequential_fit.file_pattern *.xy\nloop_\n_sequential_fit_extract.id\n_sequential_fit_extract.target\n"
           "_sequential_fit_extract.pattern\n_sequential_fit_extract.required\n"
           "temperature diffrn.ambient_temperature \"^TEMP\\s+(\\S+)\" true\n";
    return edi::load_project(base.string(), edi::ProjectLoadMode::Construction);
}
}  // namespace

class ScanRefreshTests : public QObject {
    Q_OBJECT
   private slots:
    void fitReadyReportsUnreachableFileAsARefusal() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        auto project =
            edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential",
                              edi::ProjectLoadMode::Construction);
        edi::online::DataLink link;
        link.digest = std::string(64, '0');
        int requests = 0;
        project.linked_scan_demand = std::make_shared<edi::ScanDemand>(
            link,
            std::vector<edi::online::ListedFile>{
                {"unreachable-test.xy", std::string(64, '1'), 10}},
            [&](const edi::online::ListedFile&) {
                ++requests;
                return edi::online::MemberReply{false, {}, {}, true};
            },
            folder.path().toStdString());

        const auto source = edi::demand_scan_points(project);
        QVERIFY(source);
        for (int attempt = 0; attempt < 2; ++attempt) {
            try {
                source->ready("unreachable-test.xy");
                QFAIL("An unreachable scan member should give the fit a refusal");
            } catch (const std::invalid_argument& error) {
                QVERIFY(QString::fromUtf8(error.what())
                            .contains(QStringLiteral("unreachable-test.xy")));
            }
        }
        QCOMPARE(requests, 2);
        QCOMPARE(project.linked_scan_demand->local_count(), std::size_t(0));
    }

    // A request its fetcher gave up on (a Stop, a close or a time limit) still holds its slot and its member until its
    // reply comes: no second request for that member and no third download start meanwhile.
    void givenUpRequestHoldsItsSlotUntilItsReplyComes() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        edi::online::DataLink link;
        link.digest = std::string(64, '0');
        std::function<void()> settle;
        std::atomic<int> requests{0};
        const auto demand = std::make_shared<edi::ScanDemand>(
            link,
            std::vector<edi::online::ListedFile>{{"a.xy", std::string(64, '1'), 10}, {"b.xy", std::string(64, '2'), 10}},
            [&](const edi::online::ListedFile&) {
                ++requests;
                if (!settle) settle = edi::defer_scan_request();
                return edi::online::MemberReply{false, {}, "no answer in time", true};
            },
            folder.path().toStdString());
        try {
            demand->ensure("a.xy");
            QFAIL("a request given up on gives the reader no file");
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the refusal is what is asked for
        }
        QVERIFY(settle);
        QCOMPARE(requests.load(), 1);
        // While the reply is still out, a reader of either file in that slot waits instead of asking again.
        for (const char* name : {"a.xy", "b.xy"}) {
            const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
            const edi::ScanWaitCancel cancel([until] { return std::chrono::steady_clock::now() > until; });
            QVERIFY_THROWS_EXCEPTION(edi::ScanClosed, demand->ensure(name));
        }
        QCOMPARE(requests.load(), 1);
        // The other slot is free all along.
        try {
            demand->ensure("b.xy", edi::ScanDemand::Slot::ahead);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): it asks, and is refused
        }
        QCOMPARE(requests.load(), 2);
        // Its reply come, the slot asks again.
        settle();
        try {
            demand->ensure("a.xy");
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): it asks, and is refused
        }
        QCOMPARE(requests.load(), 3);
    }

    void resultsRefreshKeepsMeasuredPatterns() {
        auto project =
            edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential",
                              edi::ProjectLoadMode::Construction);
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the scan fixture must load");
        edi_app::ScanViewModel model(nullptr);
        model.setScan(&session, &project, {});
        QCOMPARE(model.count(), 2);
        // ADR-0102: a shown scan view asks for each dataset it will draw.
        const int view = 0;
        model.setWanted(true);
        model.setShown(&view, true);
        model.request(&view, {0, 1});
        QTRY_COMPARE_WITH_TIMEOUT(model.loaded(), 2, 10000);
        QCOMPARE(model.failed(), 0);
        const auto first = model.patterns()[0].generation;
        const auto second = model.patterns()[1].generation;
        const auto* shown = model.patterns()[0].shown.data();
        const auto revision = model.revision();
        QSignalSpy changed(&model, &edi_app::ScanViewModel::revisionChanged);
        model.setScan(&session, &project, {});
        QCOMPARE(model.patterns()[0].generation, first);
        QCOMPARE(model.patterns()[1].generation, second);
        QCOMPARE(model.patterns()[0].shown.data(), shown);
        QCOMPARE(model.revision(), revision);
        QCOMPARE(changed.size(), 0);
        project.experiment().excluded_regions.push_back(edi::ExcludedRegion(44, 48));
        model.setScan(&session, &project, {});
        QVERIFY(model.patterns()[0].generation != first);
        QVERIFY(model.patterns()[1].generation != second);
        QCOMPARE(changed.size(), 1);
        QVERIFY(!model.patterns()[0].excluded_shown.empty());
        QCOMPARE(model.loaded(), 2);
    }

    // The run replaces its results before it tells of a new row. A dataset chosen then has the row the files hold.
    void rowsFollowTheRunThatReplacesThem() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto base = std::filesystem::path(root.path().toStdString()) / "project";
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential", base,
                              std::filesystem::copy_options::recursive);
        auto fitted = edi::load_project(base.string(), edi::ProjectLoadMode::Construction);
        fitted.fit_sequential();
        const auto project = edi::load_project(base.string(), edi::ProjectLoadMode::Construction);
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the scan must load");
        const auto first = session.row(project, 0), second = session.row(project, 1);
        QVERIFY(!first.empty() && !second.empty());

        // Each answer, or why there is none.
        const auto now = [&](int dataset) -> std::vector<std::string> {
            try {
                return session.rowNow(project, dataset);
            } catch (const std::exception& refusal) {
                return {"refused", refusal.what()};
            }
        };
        using Rows = std::vector<std::vector<std::string>>;
        Rows at_start, emptied, untold, told, sent;
        session.beginRun();
        fitted.fit_sequential(
            [&](const edi::IterationRecord&) {
                if (emptied.empty()) emptied = {now(0), now(1)};
                if (sent.size() == 1 && told.empty()) {
                    untold = {now(0), now(1)};
                    QString error;
                    QCOMPARE(session.addRow(project, sent.front(), {}, error), 0);
                    told = {now(0), now(1)};
                }
            },
            {},
            [&](const edi::ScanPreamble& start) {
                at_start = {now(0), now(1)};
                QVERIFY(start.new_pass);
                session.passDecided(start.new_pass);
            },
            [&](const edi::ScanFileRecord& record) { sent.push_back(record.cells); });
        const std::vector<std::string> none;
        QCOMPARE(at_start, (Rows{first, second}));
        QCOMPARE(emptied, (Rows{none, none}));
        QCOMPARE(untold, (Rows{none, none}));
        QCOMPARE(sent.size(), std::size_t(2));
        QCOMPARE(told, (Rows{sent[0], none}));
        QString error;
        QCOMPARE(session.addRow(project, sent[1], {}, error), 1);
        QCOMPARE(now(1), sent[1]);

        // Somebody else's change is refused: of a row this run told, and of any row in a Continue.
        const auto results = base / "analysis" / "results.csv";
        std::ifstream input(results, std::ios::binary);
        const std::string whole(std::istreambuf_iterator<char>(input), {});
        input.close();
        const auto iterations = [&](const std::string& count) {
            auto cells = sent[1];
            cells[session.index().iterations] = count;
            std::string row, old;
            for (std::size_t i = 0; i < cells.size(); ++i) {
                row += (i ? "," : "") + cells[i];
                old += (i ? "," : "") + sent[1][i];
            }
            const auto at = whole.rfind(old);
            QVERIFY(at != std::string::npos);
            std::ofstream(results, std::ios::binary) << std::string(whole).replace(at, old.size(), row);
        };
        iterations("1234");
        QCOMPARE(now(1).front(), std::string("refused"));
        session.endRun();
        QVERIFY(session.reindex(project).isEmpty());
        session.beginRun();
        iterations("12345");
        QVERIFY_THROWS_EXCEPTION(edi_app::ScanSession::PassNotTold, session.rowNow(project, 1));
        session.passDecided(false);
        QCOMPARE(now(1).front(), std::string("refused"));
        session.endRun();
        QCOMPARE(now(1).front(), std::string("refused"));
    }

    // Nobody asks for a dataset before the run tells of its first. That one has the row it had, as in a fit of an unchanged
    // scan, or had none, as its file was skipped and has been put right since.
    void firstRowOfARunEndsTheEarlierOnes_data() {
        QTest::addColumn<bool>("skipped");
        QTest::newRow("the same row") << false;
        QTest::newRow("no row before") << true;
    }
    void firstRowOfARunEndsTheEarlierOnes() {
        QFETCH(bool, skipped);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto base = std::filesystem::path(root.path().toStdString()) / "project";
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential", base,
                              std::filesystem::copy_options::recursive);
        const auto first_file = base / "experiments" / "scan" / "01.xy";
        const auto kept = base / "01.xy";
        std::filesystem::copy_file(first_file, kept);
        if (skipped) std::ofstream(first_file, std::ios::binary) << "no numbers\n";
        auto fitted = edi::load_project(base.string(), edi::ProjectLoadMode::Construction);
        fitted.fit_sequential();
        fitted.fit_sequential();
        std::filesystem::copy_file(kept, first_file, std::filesystem::copy_options::overwrite_existing);

        const auto project = edi::load_project(base.string(), edi::ProjectLoadMode::Construction);
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the scan must load");
        const auto before = session.row(project, 0);
        QCOMPARE(before.empty(), skipped);
        QVERIFY(!session.row(project, 1).empty());
        QStringList refused;
        std::vector<std::vector<std::string>> sent, later;
        std::vector<std::size_t> counted;
        session.beginRun();
        fitted.fit_sequential({}, {},
                              [&](const edi::ScanPreamble& start) {
                                  QVERIFY(start.new_pass);
                                  session.passDecided(start.new_pass);
                              },
                              [&](const edi::ScanFileRecord& record) {
                                  sent.push_back(record.cells);
                                  QString error;
                                  if (session.addRow(project, record.cells, {}, error) < 0) refused << error;
                                  counted.push_back(session.index().fitted);
                                  try {
                                      later.push_back(session.rowNow(project, 1));
                                  } catch (const std::exception& refusal) {
                                      refused << QString::fromUtf8(refusal.what());
                                  }
                              });
        session.endRun();
        QCOMPARE(sent.size(), std::size_t(2));
        if (!skipped) QCOMPARE(sent[0], before);
        QCOMPARE(refused, QStringList());
        QCOMPARE(counted, (std::vector<std::size_t>{1, 2}));
        QCOMPARE(later, (std::vector<std::vector<std::string>>{{}, sent[1]}));
    }

    // A Joint fit of a scan replaces every row at once, then tells of them one by one.
    void rowsFollowAJointFitOfTheScan() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto base = std::filesystem::path(root.path().toStdString()) / "project";
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/projects/pd-neut-cwl_cosio-d20_scan-3f/project", base,
                              std::filesystem::copy_options::recursive);
        auto fitted = edi::load_project(base.string(), edi::ProjectLoadMode::Construction);
        fitted.minimizer_max_iterations = 2;
        fitted.fit_sequential();
        fitted.fitting_mode = "joint";
        const auto project = edi::load_project(base.string(), edi::ProjectLoadMode::Construction);
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the scan must load");
        const std::vector<std::vector<std::string>> before{session.row(project, 0), session.row(project, 1),
                                                           session.row(project, 2)};
        std::vector<std::vector<std::string>> meanwhile, at_once, sent;
        session.beginRun();
        const auto all = [&] {
            return std::vector<std::vector<std::string>>{session.rowNow(project, 0), session.rowNow(project, 1),
                                                         session.rowNow(project, 2)};
        };
        fitted.fit_scan([&](const edi::IterationRecord&) { meanwhile = all(); }, {},
                        [&](const edi::ScanPreamble& start) { session.passDecided(start.new_pass); },
                        [&](const edi::ScanFileRecord& record) {
                            if (sent.empty()) at_once = all();
                            sent.push_back(record.cells);
                        });
        QCOMPARE(meanwhile, before);
        QCOMPARE(sent.size(), std::size_t(3));
        QVERIFY(at_once != before);
        QCOMPARE(at_once, sent);
    }

    // Rows go by file until every value is read, then to their values: 100.5, 110 and 300 lie 9.5 apart at the least,
    // so the labels have one decimal, one digit past that gap. A row reaches halfway to its neighbour, an outer one as
    // far beyond as the smallest gap allows: 100.5 - 9.5 / 2 and 300 + 9.5 / 2.
    void rowsMoveToTheScanValuesOnceAllAreRead() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto project =
            scan_with_values(std::filesystem::path(root.path().toStdString()) / "project", {"300", "100.500", "110"});
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the scan must load");
        edi_app::ScanViewModel model(nullptr);
        model.setScan(&session, &project, QStringLiteral("temperature (K)"));
        QCOMPARE(model.count(), 3);
        QCOMPARE(model.valueTitle(), QStringLiteral("temperature (K)"));
        QVERIFY(!model.rowsByValue());
        QCOMPARE(model.rowTitle(), QStringLiteral("File"));
        QCOMPARE(model.rowTexts(), (QStringList{"01.xy", "02.xy", "03.xy"}));
        QCOMPARE(model.rowMin(), -0.5);
        QCOMPARE(model.rowMax(), 2.5);
        QCOMPARE(model.rowLowest(), 0.0);
        QCOMPARE(model.rowHighest(), 2.0);

        const int view = 0;
        model.setWanted(true);
        model.setShown(&view, true);
        model.request(&view, {0, 1, 2});
        QTRY_COMPARE_WITH_TIMEOUT(model.loaded(), 3, 10000);
        QCOMPARE(model.failed(), 0);
        QVERIFY(model.rowsByValue());
        QCOMPARE(model.rowTitle(), QStringLiteral("Temperature (K)"));
        QCOMPARE(model.rowTexts(), (QStringList{"300.0 K", "100.5 K", "110.0 K"}));
        QCOMPARE(model.rowNote(), QString());
        QCOMPARE(model.rowMin(), 95.75);
        QCOMPARE(model.rowMax(), 304.75);
        QCOMPARE(model.rowLowest(), 100.5);
        QCOMPARE(model.rowHighest(), 300.0);
    }

    void rowsStayByFileWhenAValueIsNoNumber() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto project =
            scan_with_values(std::filesystem::path(root.path().toStdString()) / "project", {"300", "cold", "110"});
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the scan must load");
        edi_app::ScanViewModel model(nullptr);
        model.setScan(&session, &project, QStringLiteral("temperature (K)"));
        QCOMPARE(model.rowNote(), QString());
        const int view = 0;
        model.setWanted(true);
        model.setShown(&view, true);
        model.request(&view, {0, 1, 2});
        QTRY_COMPARE_WITH_TIMEOUT(model.loaded(), 3, 10000);
        QCOMPARE(model.failed(), 0);
        QVERIFY(!model.rowsByValue());
        QCOMPARE(model.rowTitle(), QStringLiteral("File"));
        QCOMPARE(model.rowTexts(), (QStringList{"01.xy", "02.xy", "03.xy"}));
        QCOMPARE(model.rowNote(), QStringLiteral("Rows by file: 02.xy: 'cold' is not a number"));
    }

    // Six points of five banks each, the banks named as the project's datablocks.
    void seriesNamesItsBanksAndLeavesNoneBehind() {
        const auto project = edi::load_project(
            EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-5bank_scan-6p/project",
            edi::ProjectLoadMode::Construction);
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the series must load");
        edi_app::ScanViewModel model(nullptr);
        QSignalSpy series(&model, &edi_app::ScanViewModel::seriesChanged);
        QSignalSpy names(&model, &edi_app::ScanViewModel::seriesExperimentsChanged);
        model.setScan(&session, &project, {});
        const QStringList banks{"wish_1_10", "wish_2_9", "wish_3_8", "wish_4_7", "wish_5_6"};
        QVERIFY(model.series());
        QCOMPARE(model.seriesExperiments(), banks);
        QCOMPARE(model.count(), 6);
        QVERIFY(!model.nativeShared());
        QVERIFY(model.dAvailable());
        QVERIFY(model.timeOfFlight());
        QCOMPARE(series.size(), 1);
        QCOMPARE(names.size(), 1);

        model.setRowsByBank(true);
        QCOMPARE(model.count(), 5);
        QCOMPARE(model.rowTexts(), banks);

        model.setScan(nullptr, nullptr, {});
        QVERIFY(!model.series());
        QCOMPARE(model.seriesExperiments(), QStringList());
        QCOMPARE(model.count(), 0);
        QCOMPARE(model.rowTexts(), QStringList());
        QVERIFY(model.nativeShared());
        QCOMPARE(series.size(), 2);
        QCOMPARE(names.size(), 2);
    }

    // A joint fit's rows carry the names of its two datablocks, and a scan set later takes them away.
    void jointRowsCarryTheirDatablockNames() {
        const auto project = edi::load_project(
            EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ferrite-austenite-beer_joint/project",
            edi::ProjectLoadMode::Construction);
        edi_app::ScanViewModel model(nullptr);
        model.setJoint(&project);
        QVERIFY(model.joint());
        QCOMPARE(model.rowTitle(), QStringLiteral("Datablock"));
        QCOMPARE(model.rowTexts(), (QStringList{"expt_n2", "expt_s2"}));
        QCOMPARE(model.rowMin(), -0.5);
        QCOMPARE(model.rowMax(), 1.5);

        model.setScan(nullptr, nullptr, {});
        QVERIFY(!model.joint());
        QCOMPARE(model.rowLabels(), QStringList());
        QCOMPARE(model.count(), 0);
        QCOMPARE(model.rowTitle(), QStringLiteral("File"));
    }

    // A joint scan linked from a collection and read on demand: no file is here when the fit
    // starts, each point's files arrive as the fit asks for them, and the rows it writes name the
    // files where it read them, which the results reader accepts.
    void jointLinkedScanFitsWhileItsFilesArrive() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::filesystem::path base = root.path().toStdString();
        std::filesystem::copy(EDI_SOURCE_DIR
                              "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-5bank_scan-6p/project",
                              base / "project", std::filesystem::copy_options::recursive);
        std::filesystem::rename(base / "project" / "data", base / "source");
        qputenv("EDI_CACHE_DIR", QByteArray::fromStdString((base / "cache").string()));

        std::vector<edi::online::ListedFile> listing;
        std::uint64_t bytes = 0;
        for (const auto& entry : std::filesystem::directory_iterator(base / "source")) {
            const auto size = std::filesystem::file_size(entry.path());
            listing.push_back({entry.path().filename().string(),
                               edi::online::file_sha256(entry.path().string()),
                               static_cast<long long>(size)});
            bytes += size;
        }
        std::sort(listing.begin(), listing.end(),
                  [](const auto& a, const auto& b) { return a.name < b.name; });
        auto project =
            edi::load_project((base / "project").string(), edi::ProjectLoadMode::Construction);
        auto& linked = *project.experiments.front();
        linked.collection_id = "test-scan-files";
        linked.data_digest = edi::online::file_list_digest(listing);
        linked.data_bytes = bytes;
        linked.data_file_count = listing.size();
        project.minimizer_max_iterations = 2;

        std::atomic<int> fetched{0};
        const auto fetch = [&](const edi::online::ListedFile& member) {
            std::ifstream input(base / "source" / member.name, std::ios::binary);
            std::string content((std::istreambuf_iterator<char>(input)),
                                std::istreambuf_iterator<char>());
            ++fetched;
            return edi::online::MemberReply{true, std::move(content), {}, false};
        };
        edi::online::CollectionReader reader;
        reader.members = [&](const std::string&) { return listing; };
        reader.member = [&](const std::string&, const edi::online::ListedFile& member) { return fetch(member); };
        edi::set_linked_scans_on_demand(true);
        const edi::online::PreparedData prepared = edi::online::prepare_linked_data(project, reader, {});
        edi::set_linked_scans_on_demand(false);
        QVERIFY(project.linked_scan_demand);
        // Only the template's file may be here before the fit.
        QVERIFY(project.linked_scan_demand->local_count() <= 1);

        project.fit_sequential();
        QCOMPARE(fetched.load(), static_cast<int>(listing.size()));
        const edi::ScanResultIndex index =
            edi::index_scan_results(project, edi::scan_datasets(project));
        QVERIFY2(index.error.empty(), index.error.c_str());
        QCOMPARE(index.fitted, std::size_t(6));
    }

    // A run that ended while it wrote leaves a cut last row in either results file of a series, or in its notes: what is
    // complete is read, and the fit goes on with the point that row was for.
    void cutLastRowsOfASeriesAreFittedAgain() {
        const QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const std::string copy = folder.filePath(QStringLiteral("project")).toStdString();
        std::filesystem::copy(kSeries, copy, std::filesystem::copy_options::recursive);
        const auto analysis = std::filesystem::path(copy) / "analysis";
        const auto read = [&](const char* name) {
            std::ifstream input(analysis / name, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(input), {});
        };
        const auto write = [&](const char* name, const std::string& text) {
            std::ofstream(analysis / name, std::ios::binary) << text;
        };
        const auto index = [&] {
            const auto project = edi::load_project(copy, edi::ProjectLoadMode::Construction);
            return edi::index_scan_results(project, edi::scan_datasets(project));
        };
        const auto fit = [&] {
            auto project = edi::load_project(copy, edi::ProjectLoadMode::Construction);
            project.minimizer_max_iterations = 2;
            std::size_t kept = 0;
            project.fit_sequential({}, {}, [&](const edi::ScanPreamble& start) { kept = start.completed_rows.size(); });
            return kept;
        };
        fit();
        const std::string points = read("results.csv"), banks = read("results_experiments.csv");
        const std::size_t all = index().fitted;
        QVERIFY(all > 2);
        const std::string before = points.substr(0, points.rfind('\n', points.size() - 2) + 1);

        write("results.csv", points.substr(0, points.size() - 3));
        QVERIFY2(index().error.empty(), index().error.c_str());
        QVERIFY(index().cut_row && index().fitted == all - 1);
        QCOMPARE(fit(), all - 1);
        QVERIFY(read("results.csv").starts_with(before));
        QCOMPARE(index().fitted, all);
        QVERIFY(!index().cut_row);

        // The point's own row comes last, so the point of a cut experiment row has none.
        write("results.csv", before);
        write("results_experiments.csv", banks.substr(0, banks.size() - 3));
        QVERIFY2(index().error.empty(), index().error.c_str());
        QCOMPARE(index().fitted, all - 1);
        QCOMPARE(fit(), all - 1);
        QCOMPARE(index().fitted, all);

        // A point with its own row has every experiment row, whole.
        write("results.csv", points);
        write("results_experiments.csv", banks.substr(0, banks.rfind('\n', banks.size() - 2) + 1));
        QVERIFY(QString::fromStdString(index().error).contains(QStringLiteral("is fitted but has rows for")));
        write("results_experiments.csv", banks.substr(0, banks.size() - 3));
        QVERIFY(QString::fromStdString(index().error).contains(QStringLiteral("no dataset still to be fitted")));

        for (const char* name : {"results.csv", "results_experiments.csv"}) {
            write("results.csv", points);
            write("results_experiments.csv", banks);
            const std::string first = read(name).substr(read(name).find('\n') + 1, 30);
            write(name, read(name) + first);
            QVERIFY2(QString::fromStdString(index().error).contains(QStringLiteral("no dataset still to be fitted")), name);
        }

        write("results.csv", points);
        write("results_experiments.csv", banks);
        write("scan-notes.csv", "file_path,negative_points,skipped_dataset,refusal\nexperiments/sc");
        QVERIFY2(index().error.empty(), index().error.c_str());
        QCOMPARE(index().fitted, all);

        // The last point was skipped, and the run ended while it noted that for a later bank: the point is still to be
        // fitted. One noted for every bank stays skipped beside a cut note of another point.
        const auto series = edi::load_project(copy, edi::ProjectLoadMode::Construction);
        const edi::ScanDatasets datasets = edi::scan_datasets(series);
        std::string last;
        for (const std::string& file : datasets.point_files[all - 1])
            last += series.sequential_fit.data_dir + "/" + file + ",0,True,\n";
        const std::string head = "file_path,negative_points,skipped_dataset,refusal\n";
        const std::string point = "\n" + points.substr(before.size(), points.find(',', before.size()) - before.size() + 1);
        write("results.csv", before);
        write("results_experiments.csv", banks.substr(0, banks.find(point) + 1));
        for (const auto& [text, skipped] : {std::pair{last, 1}, {last.substr(0, last.size() - 4), 0},
                                            {last.substr(0, last.find('\n') + 9), 0}, {last + last.substr(0, 9), 1}}) {
            write("scan-notes.csv", head + text);
            QVERIFY2(index().error.empty(), index().error.c_str());
            QCOMPARE(index().fitted, all - 1);
            QCOMPARE(static_cast<int>(index().skipped), skipped);
            QCOMPARE(index().rows[all - 1].skipped, skipped == 1);
        }
        // The last point's data were repaired, and the run ended while it wrote its results row: the notes of the earlier
        // skip do not make it done, also when the row was cut in its name or a note was cut too. Another skip stays.
        const std::string row = points.substr(before.size()), key = row.substr(0, row.find(','));
        const std::string fewer = before.substr(0, before.rfind('\n', before.size() - 2) + 1);
        const std::string other = "\n" + before.substr(fewer.size(), before.find(',', fewer.size()) - fewer.size() + 1);
        std::string both;
        for (const std::string& file : datasets.point_files[all - 2])
            both += series.sequential_fit.data_dir + "/" + file + ",0,True,\n";
        both += last;
        write("results_experiments.csv", banks.substr(0, banks.find(other) + 1) + banks.substr(banks.find(point) + 1));
        for (const std::string& cut : {row.substr(0, row.size() - 3), key + ",", row.substr(0, 1)}) {
            for (const std::string& note : {std::string(), last.substr(0, 9)}) {
                write("results.csv", fewer + cut);
                std::string notes = head;
                notes.append(both).append(note);
                write("scan-notes.csv", notes);
                QVERIFY2(index().error.empty(), index().error.c_str());
                QCOMPARE(index().fitted, all - 2);
                QCOMPARE(index().skipped, std::size_t{1});
                if (cut.size() > 1) QVERIFY(index().rows[all - 2].skipped && !index().rows[all - 1].noted);
            }
        }
        write("results.csv", points);
        write("results_experiments.csv", banks);
        write("scan-notes.csv", "file_path,negative_points,skipped_dataset,refusal\na,1\nb,1,False,\n");
        QVERIFY(!index().error.empty());
    }

    // A file padded from before the time-of-flight offset: the padding has no d, and its range must not move onto the
    // first measured point, on any axis made from d.
    void paddingWithoutADSpacingHidesNoMeasuredPoint() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-2bank_start-3/project",
                                         edi::ProjectLoadMode::Construction);
        auto& experiment = *project.experiments.front();
        experiment.excluded_regions.clear();
        const auto& loaded = experiment.data;
        if (!loaded) QFAIL("the example has data");
        std::vector<double> x = loaded->axis(), y = loaded->intensity_meas.get(), su = loaded->intensity_meas_su.get();
        x.insert(x.begin(), {-20.0, -10.0, 0.0});
        y.insert(y.begin(), 3, 9.0e4);
        su.insert(su.begin(), 3, 0.0);
        edi::PdDataBase data;
        data.time_of_flight = x;
        data.intensity_meas = y;
        data.intensity_meas_su = su;
        experiment.data = std::move(data);
        project.calculate();
        edi_app::ScanViewModel model(nullptr);
        model.setJoint(&project);
        QVERIFY(model.dAvailable());
        model.request(this, {0});
        model.setIncludedOnly(true);
        for (const char* axis : {"native", "d_spacing", "q", "sin_theta_over_lambda"}) {
            model.setXAxis(QString::fromLatin1(axis));
            const auto& pattern = model.patterns()[0];
            QCOMPARE(std::count(pattern.out.begin(), pattern.out.end(), 1), 3);
            QVERIFY(pattern.out[2] != 0 && pattern.out[3] == 0);
            const double first = pattern.shown[3];
            QVERIFY2(std::isfinite(first), axis);
            for (const auto& [low, high] : pattern.excluded_shown) QVERIFY2(first < low || first > high, axis);
            QVERIFY2(first == model.xMin() || first == model.xMax(), axis);
        }
        QVERIFY(model.patterns()[0].excluded_shown.empty());
    }

    // A file that cannot be read after an edit leaves no earlier row standing, and is read when next asked for.
    void failedRereadEmptiesTheRowUntilItIsAskedForAgain() {
        const QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const std::string copy = folder.filePath(QStringLiteral("project")).toStdString();
        std::filesystem::copy(kSeries, copy, std::filesystem::copy_options::recursive);
        auto project = seriesOfBanks(copy);
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the series must load");
        edi_app::ScanViewModel model(nullptr);
        show(model, session, project);
        const auto points = model.patterns()[0].x.size();
        QVERIFY(points > 0);
        const auto file = std::filesystem::path(session.datasets().directory) / session.datasets().point_files[0][0];
        const auto away = std::filesystem::path(file.string() + ".away");
        std::filesystem::rename(file, away);
        project.experiments[0]->excluded_regions.push_back(edi::ExcludedRegion(20000, 40000));
        model.followRegions(&project);
        // The row before stays up until the new one is there.
        QCOMPARE(model.loaded(), 0);
        QVERIFY(model.hasPatterns());
        QTRY_COMPARE_WITH_TIMEOUT(model.failed(), 1, 10000);
        QVERIFY(!model.hasPatterns());
        QVERIFY(model.patterns()[0].x.empty() && model.patterns()[0].excluded_shown.empty());
        QVERIFY(!model.error().isEmpty());
        std::filesystem::rename(away, file);
        model.request(this, {});
        model.request(this, {0});
        QTRY_VERIFY_WITH_TIMEOUT(model.failed() == 0 && !model.patterns()[0].x.empty(), 10000);
        QCOMPARE(model.loaded(), 1);
        QVERIFY(model.error().isEmpty());
        QVERIFY(std::count(model.patterns()[0].out.begin(), model.patterns()[0].out.end(), 1) > 0);
    }

    // Rows with many excluded ranges stay within the budget: the ones no view asks for go first and come back, and a
    // shown row gives up its narrowest ranges but no break.
    void seriesRowsStayWithinTheirBudget() {
        auto project = seriesOfBanks();
        auto& regions = project.experiments[0]->excluded_regions;
        regions.clear();
        const auto& loaded = project.experiments[0]->data;
        if (!loaded) QFAIL("the example has data");
        const std::vector<double> x = loaded->axis();
        // One of every four points of the first half for itself, and one wide range.
        for (std::size_t i = 5; i + 5 < x.size() / 2; i += 4) regions.push_back(edi::ExcludedRegion(x[i], x[i]));
        regions.push_back(edi::ExcludedRegion(x[x.size() * 3 / 4], x[x.size() * 4 / 5]));
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the series must load");
        QVERIFY(session.datasets().files.size() >= 3);
        edi_app::ScanViewModel model(nullptr);
        // Room for one row with all of its ranges, not for two.
        constexpr std::size_t budget = 40000;
        model.setSeriesBudget(budget);
        show(model, session, project);
        model.setRowsExperiment(0);
        const auto ask = [&](const std::vector<std::size_t>& rows) {
            model.request(this, rows);
            QTRY_VERIFY_WITH_TIMEOUT(model.unreadDemanded() == 0 && model.pending() == 0, 10000);
            for (const std::size_t row : rows) QVERIFY(!model.patterns()[row].x.empty());
            QVERIFY2(model.seriesBytes() <= budget, qPrintable(QString::number(model.seriesBytes())));
        };
        const auto breaks = [&] {
            return std::count(model.patterns()[0].breaks.begin(), model.patterns()[0].breaks.end(), 1);
        };
        ask({0});
        const auto whole = model.patterns()[0].excluded;
        const auto parted = breaks();
        QVERIFY(whole.size() > 400 && parted > 40);
        ask({1});
        QVERIFY(model.patterns()[0].x.empty());
        ask({0});
        QCOMPARE(model.patterns()[0].excluded, whole);
        ask({0, 1});
        const auto& less = model.patterns()[0].excluded;
        QVERIFY(!less.empty() && less.size() < whole.size());
        const auto widest = *std::max_element(whole.begin(), whole.end(), [](const auto& a, const auto& b) {
            return a.second - a.first < b.second - b.first;
        });
        QVERIFY(std::find(less.begin(), less.end(), widest) != less.end());
        QCOMPARE(breaks(), parted);
        // No read follows another axis, and the ranges are placed again.
        for (const char* axis : {"q", "sin_theta_over_lambda", "d_spacing"}) {
            model.setXAxis(QString::fromLatin1(axis));
            QVERIFY2(model.seriesBytes() <= budget, axis);
            QCOMPARE(breaks(), parted);
        }
        ask({0});
        QCOMPARE(model.patterns()[0].excluded, whole);
    }

    // Every bank of a series point in one row: each point is left out by its own bank's regions, and thinning a long row,
    // before and after an edit of the regions, never takes away the highest fitted point of a stretch.
    void mergedBanksKeepEachBanksOwnRegions() {
        auto project = seriesOfBanks();
        project.experiments[1]->excluded_regions.push_back(edi::ExcludedRegion(20000, 40000));
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the series must load");
        edi_app::ScanViewModel model(nullptr);
        show(model, session, project);
        const auto check = [&](int bank, double from, double to) {
            const auto& pattern = model.patterns()[0];
            const edi::SeriesRowPattern full = wholeRow(session, project);
            QVERIFY(full.d.size() > pattern.x.size());
            // The file says how many points of that bank lie in the region.
            const edi::PdDataBase data = edi::read_scan_dataset(
                session.datasets().directory, session.datasets().point_files[0][static_cast<std::size_t>(bank)],
                edi::BeamModeEnum::TIME_OF_FLIGHT);
            const auto inside = std::count_if(data.axis().begin(), data.axis().end(),
                                              [&](double x) { return x >= from && x <= to; });
            QVERIFY(inside > 10);
            QCOMPARE(std::count(full.out.begin(), full.out.end(), 1), inside);
            for (std::size_t i = 0; i < full.d.size(); ++i) QVERIFY(full.out[i] == 0 || full.experiment[i] == bank);
            for (std::size_t i = 0; i < full.d.size(); ++i) {
                double highest = -std::numeric_limits<double>::infinity();
                const auto near = std::lower_bound(pattern.x.begin(), pattern.x.end(), full.d[i] * 0.998);
                for (auto at = near; at != pattern.x.end() && *at <= full.d[i] * 1.002; ++at) {
                    const auto k = static_cast<std::size_t>(at - pattern.x.begin());
                    if (pattern.out[k] == full.out[i]) highest = std::max(highest, pattern.intensity[k]);
                }
                QVERIFY(highest >= full.intensity[i]);
            }
            for (std::size_t i = 0; i < pattern.x.size(); ++i)
                for (const auto& [a, b] : pattern.excluded_shown)
                    QVERIFY(pattern.out[i] != 0 || pattern.shown[i] <= a || pattern.shown[i] >= b);
        };
        check(1, 20000, 40000);
        project.experiments[1]->excluded_regions.clear();
        project.experiments[2]->excluded_regions.push_back(edi::ExcludedRegion(30000, 50000));
        const auto first = model.patterns()[0].x;
        model.setConversion(&project);
        QCOMPARE(model.patterns()[0].x, first);  // what is shown stays until the row is read again
        QTRY_COMPARE_WITH_TIMEOUT(model.loaded(), 1, 10000);
        check(2, 30000, 50000);
        // An Undo puts the regions back without a calculation, here while the row is being read for another edit.
        const auto edited = project.experiments[2]->excluded_regions;
        project.experiments[2]->excluded_regions.clear();
        model.followRegions(&project);
        project.experiments[2]->excluded_regions = edited;
        model.followRegions(&project);
        QTRY_COMPARE_WITH_TIMEOUT(model.loaded(), 1, 10000);
        check(2, 30000, 50000);
        const auto generation = model.patterns()[0].generation;
        model.followRegions(&project);
        QCOMPARE(model.loaded(), 1);
        QCOMPARE(model.patterns()[0].generation, generation);
        QCOMPARE(model.failed(), 0);
        // An Undo announces the chosen bank again: only another choice changes the bank drawn.
        model.setSeriesFocus(0, 1);
        QCOMPARE(model.rowsExperiment(), 1);
        model.setRowsExperiment(-1);
        model.setSeriesFocus(0, 1);
        QCOMPARE(model.rowsExperiment(), -1);
        model.setSeriesFocus(0, 2);
        QCOMPARE(model.rowsExperiment(), 2);
    }

    // Points another bank excludes join nothing: with the other banks wholly excluded, a region of the one bank left
    // parts its line once, also a region between two of its points.
    void excludedPointsOfOtherBanksBridgeNoGap() {
        auto project = seriesOfBanks();
        for (const std::size_t bank : {0U, 2U, 3U, 4U})
            project.experiments[bank]->excluded_regions.push_back(edi::ExcludedRegion(0, 1.0e9));
        const auto& loaded = project.experiments[1]->data;
        if (!loaded) QFAIL("the example has data");
        const std::vector<double> x = loaded->axis();
        const double between = 0.5 * (x[x.size() / 2] + x[x.size() / 2 + 1]);
        const std::size_t third = x.size() / 3;
        // Every point of the bank that its file measured.
        std::ptrdiff_t measured = 0;
        {
            project.experiments[1]->excluded_regions.clear();
            edi_app::ScanSession session(nullptr);
            QVERIFY2(session.load(project).isEmpty(), "the series must load");
            const edi::SeriesRowPattern full = wholeRow(session, project);
            measured = std::count(full.out.begin(), full.out.end(), 0);
            QVERIFY(measured > 4000);
        }
        for (const auto& [from, to, taken] : std::vector<std::tuple<double, double, std::ptrdiff_t>>{
                 {between, between, 0}, {x[third], x[third + 9], 10}}) {
            project.experiments[1]->excluded_regions.clear();
            project.experiments[1]->excluded_regions.push_back(edi::ExcludedRegion(from, to));
            edi_app::ScanSession session(nullptr);
            QVERIFY2(session.load(project).isEmpty(), "the series must load");
            edi_app::ScanViewModel model(nullptr);
            show(model, session, project);
            const auto& pattern = model.patterns()[0];
            QCOMPARE(std::count(pattern.breaks.begin(), pattern.breaks.end(), 1), 1);
            const edi::SeriesRowPattern full = wholeRow(session, project);
            QCOMPARE(std::count(full.breaks.begin(), full.breaks.end(), 1), 1);
            QCOMPARE(std::count(full.out.begin(), full.out.end(), 0), measured - taken);
        }
        // With one other bank fitted there, its line goes on over the gap.
        project.experiments[0]->excluded_regions.clear();
        project.experiments[2]->excluded_regions.clear();
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the series must load");
        const edi::SeriesRowPattern full = wholeRow(session, project);
        QCOMPARE(std::count(full.breaks.begin(), full.breaks.end(), 1), 0);
    }

    // A break between two points of one pixel takes neither away, and the pixel shows the higher.
    void breakKeepsTheMeasuredPointsOfItsPixel() {
        const double gap = std::numeric_limits<double>::quiet_NaN();
        const std::vector<double> x{0.0, 1.0, 1.6, gap, 1.8, 2.5, 4.0}, y{1.0, 1.0, 90.0, gap, 2.0, 2.0, 2.0};
        const std::vector<float> few = edi::scan_pixel_values(x, y, 0.0, 4.0, 8);
        QCOMPARE(few[3], 90.0F);
        const std::vector<float> many = edi::scan_pixel_values(x, y, 0.0, 4.0, 4);
        QCOMPARE(many[1], 90.0F);
        // Not only the points next to the break: 100 is the highest of [1, 2).
        const std::vector<double> rise{0.0, gap, 1.1, 1.5, 1.9}, peak{1.0, gap, 1.0, 100.0, 1.0};
        const std::vector<float> centre = edi::scan_pixel_values(rise, peak, 0.0, 5.0, 5);
        QCOMPARE(centre[1], 100.0F);
        QVERIFY(std::isnan(centre[2]));
        QCOMPARE(edi::line_breaks({1, 2, 3, 4}, {0, 0, 1, 0}, {{3, 3}}), (std::vector<char>{0, 0, 0, 1}));
        QCOMPARE(edi::line_breaks({4, 3, 2, 1}, {0, 0, 0, 0}, {{2.4, 2.6}, {9, 9}}), (std::vector<char>{0, 0, 1, 0}));
        QCOMPARE(edi::line_breaks({1, 2, 3}, {0, 0, 0}, {{-5, 0}, {7, 8}}), (std::vector<char>{0, 0, 0}));
    }

    // A line runs on past up to three neighbouring empty bins, and breaks at a longer run and at every region.
    void lineRunsOnPastAFewEmptyBins() {
        const std::vector<double> x{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        using Ranges = std::vector<std::pair<double, double>>;
        QCOMPARE(edi::line_gaps(x, {}, {{2, 2}, {4, 6}}), Ranges{});
        QCOMPARE(edi::line_gaps(x, {}, {{2, 2}, {4, 7}}), (Ranges{{4, 7}}));
        QCOMPARE(edi::line_gaps(x, {{2.4, 2.6}, {9, 9}}, {{4, 4}}), (Ranges{{2.4, 2.6}, {9, 9}}));
    }

    // Up to five places without a measured point are named one by one, more in one line with their count.
    void unmeasuredPlacesAreNamedOrCounted() {
        const auto lines = [](std::size_t places) {
            edi::BraggPdExperiment experiment;
            edi::PdDataBase data;
            std::vector<double> x(100), y(100, 5.0), su(100, 2.0);
            std::iota(x.begin(), x.end(), 10.0);
            for (std::size_t place = 0; place < places; ++place) su[10 * place + 3] = su[10 * place + 4] = 0.0;
            data.two_theta = x;
            data.intensity_meas = y;
            data.intensity_meas_su = su;
            experiment.data = std::move(data);
            return edi::unmeasured_lines(experiment);
        };
        QVERIFY(lines(0).empty());
        QCOMPARE(lines(5).size(), 5U);
        QCOMPARE(lines(5).back().start, 53.0);
        QCOMPARE(lines(5).back().end, 54.0);
        QCOMPARE(lines(5).back().count_text(), std::string());
        QCOMPARE(lines(6).size(), 1U);
        QCOMPARE(lines(6).front().start, 13.0);
        QCOMPARE(lines(6).front().end, 64.0);
        QCOMPARE(lines(6).front().count_text(), std::string("12 points in 6 places"));
    }

    // The line that is drawn is the line that is read: no value in a gap, and each of its ends keeps its own.
    void readoutFollowsTheDrawnLine() {
        const std::vector<double> x{1, 2, 3, 5, 6}, y{10, 20, 900, 40, 60};
        const std::vector<char> out{0, 0, 1, 0, 0}, breaks{0, 0, 0, 1, 0};
        const edi::ScanLine included = edi::scan_line(x, y, out, breaks, true);
        QCOMPARE(edi::scan_line_value(included, 1.5), 15.0);
        QCOMPARE(edi::scan_line_value(included, 2.0), 20.0);
        QVERIFY(std::isnan(edi::scan_line_value(included, 2.05)));
        QVERIFY(std::isnan(edi::scan_line_value(included, 3.5)));
        QCOMPARE(edi::scan_line_value(included, 5.0), 40.0);
        QVERIFY(std::isnan(edi::scan_line_value(included, 6.5)));
        const edi::ScanLine whole = edi::scan_line(x, y, out, breaks, false);
        QCOMPARE(edi::scan_line_value(whole, 4.0), 470.0);
        // A point alone between two breaks.
        const edi::ScanLine lone = edi::scan_line(x, y, {}, std::vector<char>{0, 1, 1, 1, 0}, true);
        QCOMPARE(edi::scan_line_value(lone, 2.0), 20.0);
        QVERIFY(std::isnan(edi::scan_line_value(lone, 2.5)));
    }

    // Counts beside an uncertainty of zero neither change the unit of the scale and background nor hide a change of it.
    void unmeasuredCountsDoNotDecideTheIntensityUnit() {
        const auto data = [](std::vector<double> x, std::vector<double> y, std::vector<double> su) {
            edi::PdDataBase out;
            out.time_of_flight = std::move(x);
            out.intensity_meas = std::move(y);
            out.intensity_meas_su = std::move(su);
            return out;
        };
        const auto flat = [&data](double count, double dead) {
            std::vector<double> x(200), y(200, count), su(200, 1.0);
            std::iota(x.begin(), x.end(), 1000.0);
            y[50] = dead;
            su[50] = 0.0;
            return data(x, y, su);
        };
        // Whether the function says that they follow, and the factor the scale and each background point then have.
        const auto check = [](const edi::PdDataBase& held, const edi::PdDataBase& loaded, bool follows) {
            auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-2bank_start-3/project",
                                             edi::ProjectLoadMode::Construction);
            auto& experiment = *project.experiments.front();
            const auto values = [&experiment] {
                std::vector<double> all{experiment.linked_structures.front()->scale.value.get()};
                for (const auto& point : experiment.background) all.push_back(point->intensity.value.get());
                for (const auto& term : experiment.background_terms) all.push_back(term->coef.value.get());
                return all;
            };
            std::vector<double> expected = values();
            QVERIFY(expected.size() > 1);
            for (double& value : expected) value /= follows ? 1000.0 : 1.0;
            experiment.data = loaded;
            QCOMPARE(edi::follow_intensity_unit(experiment, held), follows);
            QCOMPARE(values(), expected);
        };
        check(flat(2000, 2000), flat(2, 2), true);
        check(flat(2000, 2000), flat(2, 4.0e5), true);
        check(flat(2, 2), flat(2, 2), false);
        check(flat(2, 4.0e5), flat(2, 2), false);
        // A strong peak before a long hole: without the hole's points the area would run from the peak across it.
        std::vector<double> x(2021), y(2021, 1.0), su(2021, 1.0);
        std::iota(x.begin(), x.end(), 9990.0);
        y[10] = 10000.0;
        const edi::PdDataBase whole = data(x, y, su);
        std::fill(su.begin() + 11, su.begin() + 2010, 0.0);
        check(data(x, y, su), whole, false);
        // The hole of zeros with a band of counts in it: only the points with counts say that the unit is the same.
        std::fill(y.begin() + 11, y.begin() + 2010, 0.0);
        std::fill(y.begin() + 960, y.begin() + 1060, 60000.0);
        check(data(x, y, su), whole, false);
    }

    // A GSAS bank whose only measured points have no counts gives no data: copied, its zeros would read as measured.
    void gsasBankWithoutAMeasuredPointIsRefused() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const std::string root = folder.path().toStdString();
        const auto file = [&root](const std::string& name, const std::vector<std::array<double, 3>>& points) {
            QStringList lines{"One bank", QString("BANK 1 %1 %1 CONST 12000.0 1.0 0 0 FXYE").arg(points.size())};
            for (const auto& [x, y, su] : points) lines << QString("%1 %2 %3").arg(x, 0, 'f', 1).arg(y).arg(su);
            std::ofstream out(root + "/" + name);
            for (const QString& line : lines) out << line.leftJustified(80).toStdString() << '\n';
            return root + "/" + name;
        };
        auto project = edi::load_project(kTwoBanks, edi::ProjectLoadMode::Construction);
        const auto& experiment = *project.experiments.front();
        const auto refused = [](const auto& read) {
            try {
                read();
            } catch (const std::exception& refusal) {
                return std::string(refusal.what()).find("holds no data rows") != std::string::npos;
            }
            return false;
        };
        // Counts without any uncertainty take their square roots (ADR-0136). A detector's mask value is no count.
        const std::string counts = file("counts.gsa", {{12000, 80, 0}, {12001, 0, 1}, {12002, 80, 0}, {12003, 80, 0}});
        const auto counted = edi::experiment_with_plain_data(experiment, counts, false).experiment;
        QCOMPARE(data_of(counted).intensity_meas.get(), (std::vector<double>{80, 80, 80}));
        QCOMPARE(data_of(counted).intensity_meas_su.get(), (std::vector<double>(3, std::sqrt(80.))));
        const std::string dead = file("dead.gsa", {{12000, 65535, 0}, {12001, 0, 1}, {12002, 65535, 0}, {12003, 65535, 0}});
        QVERIFY(refused([&] { edi::copy_gsas_point(dead, root); }));
        QVERIFY(refused([&] { edi::copy_scan_file(dead, root, edi::BeamModeEnum::TIME_OF_FLIGHT); }));
        QVERIFY(refused([&] { edi::experiment_with_plain_data(experiment, dead, false); }));
        QVERIFY(!std::filesystem::exists(root + "/dead.xye"));
        std::ofstream(root + "/dead.dat") << "12000 65535 0\n12001 0 1\n12002 65535 0\n";
        QVERIFY(refused([&] { edi::experiment_with_plain_data(experiment, root + "/dead.dat", false); }));
        // Beside one measured point the zeros stay zeros, in the first pattern's reader and in the fit's.
        const std::string copy =
            edi::copy_gsas_point(file("one.gsa", {{12000, 80, 0}, {12001, 5, 1}, {12002, 80, 0}, {12003, 80, 0}}), root);
        const std::vector<double> kept{0, 1, 0};
        const auto first = edi::experiment_with_plain_data(experiment, root + "/" + copy, false);
        const auto fitted = edi::read_scan_dataset(root, copy, edi::BeamModeEnum::TIME_OF_FLIGHT);
        for (const auto* su : {&data_of(first.experiment).intensity_meas_su.get(), &fitted.intensity_meas_su.get()}) {
            QVERIFY(su->size() >= kept.size());
            QCOMPARE(std::vector<double>(su->begin(), su->begin() + 3), kept);
        }
        *project.experiments.front() = first.experiment;
        edi::save_project_as(project, root + "/saved");
        const auto saved = edi::load_project(root + "/saved", edi::ProjectLoadMode::Construction);
        QCOMPARE(data_of(*saved.experiments.front()).intensity_meas_su.get(), data_of(first.experiment).intensity_meas_su.get());
    }

    // Of a coordinate a file repeats, the first row is held, but one without a usable uncertainty gives way to the
    // first that has one. So the two areas are of the same counts and the scale stays, also when the project was saved
    // with its data and opened again.
    void repeatedPointsKeepTheFirstCount() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const std::string root = folder.path().toStdString();
        const auto file = [&root](const std::string& name, const std::string& rows) {
            std::ofstream out(root + "/" + name);
            for (int x = 12000; x <= 12020; ++x) {
                if (x == 12010) out << rows;
                else out << x << " 1 1\n";
            }
            return root + "/" + name;
        };
        auto project = edi::load_project(kTwoBanks, edi::ProjectLoadMode::Construction);
        const auto loaded = [&](const std::string& path) {
            return edi::experiment_with_plain_data(*project.experiments.front(), path, false).experiment;
        };
        const std::string once = file("once.xye", "12010 19981 1\n");
        const auto check = [&](const edi::BraggPdExperiment& held) {
            QCOMPARE(data_of(held).intensity_meas.get().at(10), 19981.0);
            // All rows with an uncertainty state the same one, so nobody measured it: each takes the square root of its
            // counts (ADR-0126).
            QCOMPARE(data_of(held).intensity_meas_su.get().at(10), std::sqrt(19981.0));
            auto next = loaded(once);
            const double scale = next.linked_structures.front()->scale.value.get();
            QVERIFY(!edi::follow_intensity_unit(next, data_of(held)));
            QCOMPARE(next.linked_structures.front()->scale.value.get(), scale);
        };
        const std::string repeated = file("repeated.xye", "12010 1 0\n12010 19981 1\n");
        auto& front = *project.experiments.front();
        front.data = loaded(repeated).data;
        check(front);
        edi::save_project_as(project, root + "/saved");
        check(*edi::load_project(root + "/saved", edi::ProjectLoadMode::Construction).experiments.front());
        front.data_path = repeated;
        front.data_file = "repeated.xye";
        edi::save_project_as(project, root + "/linked");
        check(*edi::load_project(root + "/linked", edi::ProjectLoadMode::Construction).experiments.front());
        // Of two with an uncertainty the first is held.
        const auto both = loaded(file("both.xye", "12010 3 2\n12010 19981 1\n"));
        QCOMPARE(data_of(both).intensity_meas.get().at(10), 3.0);
        QCOMPARE(data_of(both).intensity_meas_su.get().at(10), 2.0);
        // One without counts gives way as well, and the third row does not count.
        const auto padded = loaded(file("padded.xye", "12010 0 0\n12010 5 2\n12010 9 1\n"));
        QCOMPARE(data_of(padded).intensity_meas.get().at(10), 5.0);
        QCOMPARE(data_of(padded).intensity_meas_su.get().at(10), 2.0);
    }

    // A FullProf data file can give a point the uncertainty 0 beside points without any. The point was not measured, so
    // its count is in no area, also when the PCR excludes it and when the project was saved and opened again.
    void fullprofZeroUncertaintyKeepsTheScale() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const std::string root = folder.path().toStdString();
        QFile source(EDI_SOURCE_DIR "/knowledge/verification/fullprof/pd-neut-tof_si-sepd/fixed.pcr");
        QVERIFY(source.open(QIODevice::ReadOnly));
        const auto imported = [&](QString pcr, const QString& exclusion, bool zeros_only) {
            const auto change = [&pcr](const QString& from, const QString& to) {
                if (pcr.count(from) != 1) throw std::logic_error("the PCR changed: " + from.toStdString());
                pcr.replace(from, to);
            };
            change("2000.0000 5.0009 29995.0000", "12000.0 1.0 12020.0");
            if (!exclusion.isEmpty()) {
                change("  -1   9   1  14   0 ", "  -1   9   1  14   1 ");
                change("0 !Number of refined parameters", "! Excluded regions\n" + exclusion + "\n0 !Number of refined parameters");
            }
            std::ofstream(root + "/run.pcr") << pcr.toStdString();
            std::ofstream out(root + "/run.dat");
            for (int line = 1; line <= 6; ++line) out << "! heading\n";  // FullProf reads no point from the first six lines
            for (int x = 12000; x <= 12020; ++x) out << x << (x == 12010 ? " 19981 0\n" : zeros_only ? " 1 0\n" : " 1\n");
            out.close();
            return edi::import_project(root + "/run.pcr");
        };
        const QString pcr = QString::fromLatin1(source.readAll());
        std::ofstream next_file(root + "/next.xye");
        for (int x = 12000; x <= 12020; ++x) next_file << x << " 1 1\n";
        next_file.close();
        const auto check = [&](const edi::BraggPdExperiment& held) {
            QCOMPARE(data_of(held).intensity_meas.get().at(10), 19981.0);
            QCOMPARE(data_of(held).intensity_meas_su.get().at(10), 0.0);
            QVERIFY(edi::point_exclusions(held).at(10).unmeasured);
            auto next = edi::experiment_with_plain_data(held, root + "/next.xye", false).experiment;
            const double scale = next.linked_structures.front()->scale.value.get();
            QVERIFY(!edi::follow_intensity_unit(next, data_of(held)));
            QCOMPARE(next.linked_structures.front()->scale.value.get(), scale);
        };
        for (const char* exclusion : {"", "12009.75 12010.25"}) {
            auto project = imported(pcr, exclusion, false);
            check(*project.experiments.front());
            const std::string saved = root + (*exclusion == '\0' ? "/open" : "/excluded");
            edi::save_project_as(project, saved);
            check(*edi::load_project(saved, edi::ProjectLoadMode::Construction).experiments.front());
        }
        QVERIFY_THROWS_EXCEPTION(std::exception, imported(pcr, "12009.75 12010.25", true));
        QVERIFY_THROWS_EXCEPTION(std::exception, imported(pcr, "11000 13000", true));
    }

   private:
    static constexpr const char* kTwoBanks = EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-2bank_start-3/project";
    static constexpr const char* kSeries = EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-5bank_scan-6p/project";
    static edi::Project seriesOfBanks(const std::string& path = kSeries) {
        auto project = edi::load_project(path, edi::ProjectLoadMode::Construction);
        for (const auto& experiment : project.experiments) experiment->excluded_regions.clear();
        return project;
    }
    void show(edi_app::ScanViewModel& model, const edi_app::ScanSession& session, const edi::Project& project) {
        model.setScan(&session, &project, {});
        model.setIncludedOnly(true);
        model.setShown(this, true);
        model.setWanted(true);
        model.request(this, {0});
        QTRY_COMPARE_WITH_TIMEOUT(model.loaded(), 1, 10000);
        QCOMPARE(model.failed(), 0);
    }
    // The first point's row before it is thinned.
    static edi::SeriesRowPattern wholeRow(const edi_app::ScanSession& session, const edi::Project& project) {
        const edi::ScanDatasets& datasets = session.datasets();
        std::vector<std::size_t> banks(datasets.experiments.size());
        std::iota(banks.begin(), banks.end(), std::size_t{0});
        const edi::SeriesPointCheck check =
            edi::series_point_check(session.bankRule(project), datasets, edi::ScanResultIndex{}, 0);
        return edi::series_row_pattern(project, datasets, 0, banks,
                                       edi::series_point_scales(project, datasets.files[0], check), check);
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    edi_app::use_neutral_formats();
    ScanRefreshTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "scan_refresh_tests.moc"
