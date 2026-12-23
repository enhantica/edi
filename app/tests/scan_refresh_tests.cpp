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
#include <numeric>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#include "edi/data_load.hpp"
#include "edi/linked_data.hpp"
#include "edi/io.hpp"
#include "edi/online_link.hpp"
#include "edi/scan.hpp"
#include "edi/scan_demand.hpp"
#include "edi/scan_views.hpp"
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
        model.setShown(this, true);
        model.request(this, {0, 1});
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

    // A new file whose bins have other widths tells no unit, though every position fits; a logarithmic grid does.
    void onlyBinsOfOneWidthTellTheIntensityUnit() {
        const auto follows = [](const std::vector<double>& held_x, const std::vector<double>& held, const std::vector<double>& x,
                                const std::vector<double>& y, const std::vector<double>& widths) {
            const auto data = [](const std::vector<double>& at, const std::vector<double>& counts) {
                edi::PdDataBase out;
                out.time_of_flight = at;
                out.intensity_meas = counts;
                out.intensity_meas_su = std::vector<double>(at.size(), 1.0);
                return out;
            };
            auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project",
                                             edi::ProjectLoadMode::Construction);
            project.experiments.front()->data = data(x, y);
            return edi::follow_intensity_unit(*project.experiments.front(), data(held_x, held), widths);
        };
        const std::vector<double> alternate{1000, 1002, 1006, 1008, 1012, 1014, 1018}, centres{1001, 1004, 1007, 1010, 1013, 1016};
        const std::vector<double> seven(7, 1000.0), six(6, 1.0);
        QVERIFY(!follows(alternate, seven, centres, six, std::vector<double>(6, 3.0)));
        QVERIFY(follows(alternate, seven, centres, six, {2, 4, 2, 4, 2, 4}));
        QVERIFY(!follows(alternate, seven, centres, six, {}));  // the file does not tell them
        // Even steps between the centres of uneven bins.
        const std::vector<double> even{1002.5, 1017.5, 1032.5, 1047.5, 1062.5}, held{8000, 11000, 280, 240, 240};
        QVERIFY(!follows(even, held, {1010, 1025, 1040, 1055}, {8, 11, 7, 6}, {20, 10, 20, 10}));
        std::vector<double> edges(400), middles(400), widths(400);
        for (std::size_t i = 0; i < edges.size(); ++i) {
            edges[i] = 5000.0 * std::pow(1.001, static_cast<double>(i));
            middles[i] = edges[i] * 1.0005;
            widths[i] = edges[i] * 0.001;
        }
        const std::vector<double> per_ms(400, 2000.0), per_us(400, 2.0);
        QVERIFY(follows(edges, per_ms, middles, per_us, widths));
        QVERIFY(follows(edges, per_ms, edges, per_us, widths));
        QVERIFY(!follows(edges, per_us, middles, per_us, widths));
        // Also a coarse one, whose bins grow by an eighth.
        std::vector<double> coarse{1000.0}, centred, wide;
        while (coarse.size() < 9) coarse.push_back(coarse.back() * 1.125);
        centred.reserve(coarse.size());
        wide.reserve(coarse.size());
        for (const double edge : coarse) {
            centred.push_back(edge * 1.0625);
            wide.push_back(edge * 0.125);
        }
        QVERIFY(follows(coarse, std::vector<double>(9, 2000.0), centred, std::vector<double>(9, 2.0), wide));
    }

    // The widths a GSAS file is divided by come with its points, without those of the points left out.
    void gsasBinWidthsStayWithTheirPoints() {
        const QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const std::string path = folder.filePath(QStringLiteral("bank.gsa")).toStdString();
        std::ofstream(path) << "Bins of 20 and 10 us\n# File generated by Mantid:\nBANK 1 4 4 RALF 32000 640 32000 0.02 FXYE\n"
                               "1010.0 160.0 4.0\n1025.0 0.0 1.0\n1040.0 140.0 4.0\n1055.0 60.0 3.0\n";
        const auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project",
                                               edi::ProjectLoadMode::Construction);
        const edi::PlainDataLoad read = edi::experiment_with_plain_data(*project.experiments.front(), path, false);
        const auto points = read.experiment.data.value_or(edi::PdDataBase{});
        QCOMPARE(points.time_of_flight.get().value_or(std::vector<double>{}), (std::vector<double>{1010, 1040, 1055}));
        QCOMPARE(read.bin_widths, (std::vector<double>{20, 20, 10}));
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
        const std::vector<double> all{1, 1, 1, 1, 1}, dead{1, 0, 1, 1, 1};
        const auto follows = [](const std::vector<double>& held, const std::vector<double>& held_su,
                                const std::vector<double>& loaded, const std::vector<double>& loaded_su, double& scale,
                                double first = 1000, double step = 1000) {
            const auto data = [](const std::vector<double>& y, const std::vector<double>& su, double from, double by) {
                edi::PdDataBase out;
                std::vector<double> x(y.size());
                for (std::size_t i = 0; i < x.size(); ++i) x[i] = from + by * static_cast<double>(i);
                out.time_of_flight = x;
                out.intensity_meas = y;
                out.intensity_meas_su = su;
                return out;
            };
            auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project",
                                             edi::ProjectLoadMode::Construction);
            auto& experiment = *project.experiments.front();
            const double before = experiment.linked_structures.front()->scale.value.get();
            experiment.data = data(loaded, loaded_su, first, step);
            const bool changed = edi::follow_intensity_unit(experiment, data(held, held_su, 1000, 1000),
                                                            std::vector<double>(loaded.size(), step));
            scale = experiment.linked_structures.front()->scale.value.get() / before;
            return changed;
        };
        double scale = 0.0;
        QVERIFY(!follows({1, 1999, 1, 1, 1}, dead, {1, 1, 1, 1, 1}, dead, scale));
        QCOMPARE(scale, 1.0);
        // A peak that only one of the files measured, whichever it is.
        QVERIFY(!follows({1, 3999, 1, 1, 1}, all, {1, 3999, 1, 1, 1}, dead, scale));
        QVERIFY(!follows({1, 3999, 1, 1, 1}, dead, {1, 3999, 1, 1, 1}, all, scale));
        QCOMPARE(scale, 1.0);
        // Also with no two neighbouring channels measured.
        const std::vector<double> apart{1, 0, 1, 0, 1};
        QVERIFY(!follows({1, 1999, 1, 1999, 1}, apart, {1, 1, 1, 1, 1}, apart, scale));
        QCOMPARE(scale, 1.0);
        QVERIFY(follows({1000, 1, 1000, 1, 1000}, apart, {1, 1.0e6, 1, 1.0e6, 1}, apart, scale));
        QCOMPARE(scale, 1.0 / 1000.0);
        QVERIFY(follows({1000, 1, 1000, 1000, 1000}, dead, {1, 1.0e6, 1, 1, 1}, all, scale));
        QCOMPARE(scale, 1.0 / 1000.0);
        // FullProf's position is the bin's lower edge and the other's its centre, or the positions are rounded.
        const std::vector<double> per_ms{1000, 2000, 5000, 2000, 1000}, per_us{1, 2, 5, 2, 1};
        QVERIFY(follows(per_ms, all, per_us, all, scale, 1500));
        QVERIFY(follows(per_ms, all, per_us, all, scale, 1000.4));
        QVERIFY(follows({1000, 1.0e7, 1000}, {1, 1, 1}, {1, 1.0e4, 1}, {1, 1, 1}, scale, 1505));
        // Too few channels in both, or positions of another binning, tell nothing.
        QVERIFY(!follows(per_ms, all, per_us, all, scale, 5000));
        QVERIFY(!follows(per_ms, all, per_us, all, scale, 1000, 2000));
        QVERIFY(!follows(per_ms, all, per_us, all, scale, 1300, 40));
        // Measured zeros are observations too, and bins that show another unit speak against the change.
        const std::vector<double> six(6, 1.0);
        QVERIFY(!follows({1000, 1000, 0, 0, 0, 0}, six, {1, 1, 10000, 10000, 10000, 10000}, six, scale));
        QVERIFY(!follows({1000, 1000, 1000, 1000, 1, 1}, six, {1, 1, 1, 1, 1, 1}, six, scale));
        QVERIFY(follows({1000, 1000, 1000, 1000, 0, 0}, six, {1, 1, 1, 1, 1, 1}, six, scale));
        // A peak in one of the patterns alone is no evidence, however the areas compare.
        QVERIFY(!follows({7997, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1}, {1, 1, 1}, scale, 1500));
        // One measured channel is one piece of evidence, and its neighbours do not stand for a channel that is dead.
        QVERIFY(!follows({1, 1000, 1}, {0, 1, 0}, {1, 1}, {1, 1}, scale, 1500));
        QVERIFY(!follows({1000, 1, 1000, 1}, {1, 0, 1, 0}, {1, 1, 1, 1}, {0, 1, 0, 1}, scale, 1500));
        QVERIFY(!follows({1, 1, 9.0e3, 1, 1}, all, {1, 1, 1, 1, 1}, all, scale));
        QCOMPARE(scale, 1.0);
    }

   private:
    static constexpr const char* kSeries = EDI_SOURCE_DIR "/docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project";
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
