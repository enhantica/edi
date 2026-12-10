// SPDX-License-Identifier: BSD-3-Clause
#include "crysta/analysis.hpp"

// Qt defines slots as a macro.
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/scan.hpp"
#include "edi/scan_demand.hpp"
#include "scan_session.hpp"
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
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    ScanRefreshTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "scan_refresh_tests.moc"
