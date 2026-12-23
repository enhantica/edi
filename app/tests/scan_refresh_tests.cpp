// SPDX-License-Identifier: BSD-3-Clause
#include "crysta/analysis.hpp"

// Qt defines slots as a macro.
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/linked_data.hpp"
#include "edi/io.hpp"
#include "edi/online_link.hpp"
#include "edi/scan.hpp"
#include "edi/scan_demand.hpp"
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
            EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project",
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
            EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ferrite-austenite-beer_joint/project",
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
                              "/docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project",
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
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    edi_app::use_neutral_formats();
    ScanRefreshTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "scan_refresh_tests.moc"
