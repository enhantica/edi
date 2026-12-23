// SPDX-License-Identifier: BSD-3-Clause
#include "crysta/analysis.hpp"

// Qt defines slots as a macro.
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <algorithm>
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
        model.setWanted(true);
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

    // A file padded from before the time-of-flight offset: the padding has no d, and its range must not move onto the
    // first measured point, on any axis made from d.
    void paddingWithoutADSpacingHidesNoMeasuredPoint() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project",
                                         edi::ProjectLoadMode::Construction);
        auto& experiment = *project.experiments.front();
        experiment.excluded_regions.clear();
        std::vector<double> x = experiment.data->axis(), y = experiment.data->intensity_meas.get(),
                            su = experiment.data->intensity_meas_su.get();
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

    // Every bank of a series point in one row: each point is left out by its own bank's regions, and no range covers
    // another bank's fitted point.
    void mergedBanksKeepEachBanksOwnRegions() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project",
                                         edi::ProjectLoadMode::Construction);
        for (const auto& experiment : project.experiments) experiment->excluded_regions.clear();
        project.experiments[1]->excluded_regions.push_back(edi::ExcludedRegion(20000, 40000));
        edi_app::ScanSession session(nullptr);
        QVERIFY2(session.load(project).isEmpty(), "the series must load");
        edi_app::ScanViewModel model(nullptr);
        model.setScan(&session, &project, {});
        model.setIncludedOnly(true);
        model.setShown(this, true);
        model.setWanted(true);
        model.request(this, {0});
        QTRY_VERIFY_WITH_TIMEOUT(model.patterns()[0].generation > 0 && !model.patterns()[0].x.empty(), 10000);
        const auto check = [&model](int bank, double from, double to) {
            const auto& pattern = model.patterns()[0];
            QCOMPARE(pattern.banks.size(), pattern.x.size());
            std::size_t left_out = 0, others = 0;
            double low = std::numeric_limits<double>::infinity(), high = 0.0;
            for (std::size_t i = 0; i < pattern.x.size(); ++i) {
                const bool out = pattern.banks[i] == bank && pattern.native[i] >= from && pattern.native[i] <= to;
                QCOMPARE(pattern.out[i] != 0, out);
                if (!out) continue;
                ++left_out;
                low = std::min(low, pattern.x[i]);
                high = std::max(high, pattern.x[i]);
            }
            for (std::size_t i = 0; i < pattern.x.size(); ++i) {
                if (pattern.out[i] != 0) continue;
                others += pattern.x[i] >= low && pattern.x[i] <= high ? 1 : 0;
                for (const auto& [a, b] : pattern.excluded_shown) QVERIFY(pattern.shown[i] < a || pattern.shown[i] > b);
            }
            QVERIFY(left_out > 10 && others > 10);
        };
        check(1, 20000, 40000);
        // An edit after the row was read is taken from the same points.
        project.experiments[1]->excluded_regions.clear();
        project.experiments[2]->excluded_regions.push_back(edi::ExcludedRegion(30000, 50000));
        model.setConversion(&project);
        check(2, 30000, 50000);
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    edi_app::use_neutral_formats();
    ScanRefreshTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "scan_refresh_tests.moc"
