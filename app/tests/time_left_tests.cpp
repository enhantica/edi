// SPDX-License-Identifier: BSD-3-Clause
// The time left of a sequential fit, with given progress and a clock of the test's own: one value a second at most,
// counting down, against the time the fit really had left.
#include <cmath>
#include <functional>
#include <vector>
#include <QtTest/QtTest>
#include "time_left.hpp"

namespace {

// The files done at each second of a fit.
using Progress = std::function<int(double)>;
constexpr int kNone = -1;

// The clock ticks `phase` seconds after each whole one; a file is told at the first tick `late` seconds past its end.
std::vector<int> shown(const Progress& done, int total, int seconds, int resumed = 0, double phase = 0.0,
                       double late = 0.0) {
    edi_app::TimeLeft left;
    left.start(0.0);
    std::vector<int> out{kNone};
    int ended = resumed;
    std::vector<double> ends;
    std::size_t told = 0;
    for (int t = 1; t <= seconds; ++t) {
        const double now = t + phase;
        for (int i = t == 1 ? 1999 : 999; i >= 0; --i)
            for (const double at = now - 0.001 * i; ended < std::min(total, done(at + 1e-6)); ++ended) ends.push_back(at);
        for (; told < ends.size() && ends[told] + late <= now; ++told) left.fitted(ends[told]);
        out.push_back(left.tick(now, total - resumed - static_cast<int>(told)).value_or(kNone));
    }
    return out;
}

// Never more than one second of growth or `drop` of fall from one second to the next.
bool calm(const std::vector<int>& values, int rise, int drop) {
    for (std::size_t t = 1; t < values.size(); ++t) {
        if (values[t - 1] == kNone) continue;
        if (values[t] == kNone || values[t] - values[t - 1] > rise || values[t - 1] - values[t] > drop) return false;
    }
    return true;
}

}  // namespace

class TimeLeftTests : public QObject {
    Q_OBJECT
   private slots:
    void steadyPaceCountsDown() {
        // 200 files, two a second.
        const auto values = shown([](double t) { return static_cast<int>(2 * t); }, 200, 99);
        QCOMPARE(values[1], kNone);
        QVERIFY(values[2] != kNone);
        QVERIFY(calm(values, 0, 2));
        for (std::size_t t = 3; t < 95; ++t)
            QVERIFY2(std::abs(values[t] - (100 - static_cast<int>(t))) <= 2,
                     qPrintable(QString::number(t)));
    }
    void aSteadyPaceTicksWithTheClock() {
        // Files of a steady length, whatever the clock's phase and the delivery's delay: a second a second, every one.
        for (double length : {0.7, 1.4, 3.3, 3.7}) {
            for (double phase : {0.0, 0.35, 0.8}) {
                for (double late : {0.0, 0.9}) {
                    const int files = static_cast<int>(200 / length);
                    const auto values = shown([&](double t) { return static_cast<int>(t / length); }, files, 190, 0,
                                              phase, late);
                    for (std::size_t t = 12; t < 185; ++t)
                        QVERIFY2(values[t - 1] - values[t] == 1,
                                 qPrintable(QStringLiteral("%1 s files, phase %2, late %3, at %4: %5 then %6")
                                                .arg(length).arg(phase).arg(late).arg(t).arg(values[t - 1]).arg(values[t])));
                }
            }
        }
    }
    void aSlowFirstFileIsLeftOut() {
        // 8 s for the first file, then one a second: 400 files.
        const auto values = shown([](double t) { return t < 8 ? 0 : static_cast<int>(t - 7); }, 400, 380);
        QCOMPARE(values[8], kNone);  // nothing from its time alone
        QVERIFY(calm(values, 0, 5));
        for (std::size_t t = 10; t < 380; ++t)
            QVERIFY2(std::abs(values[t] - (407 - static_cast<int>(t))) <= 12,
                     qPrintable(QString::number(t)));
    }
    void slowFirstFilesAreCaughtUpAtABoundedPace() {
        // 8 s for each of the first four files, then one a second: 400 files.
        const auto values = shown([](double t) { return t < 32 ? static_cast<int>(t / 8) : static_cast<int>(t - 28); }, 400, 420);
        QVERIFY(values[16] > 2000);
        QVERIFY(calm(values, 0, 33));
        QVERIFY(std::abs(values[400] - 28) <= 12);
    }
    void filesToldLateKeepTheirOwnTimes() {
        // One a second, told 3 s late: never up, and never far from the clock's fall.
        const auto values = shown([](double t) { return static_cast<int>(t); }, 120, 110, 0, 0.0, 3.0);
        QVERIFY(calm(values, 0, 2));
    }
    void slowFilesCountDownBetweenThem() {
        // 20 files of 8 s each: between two of them the count goes on.
        const auto values = shown([](double t) { return static_cast<int>(t / 8); }, 20, 159);
        QCOMPARE(values[15], kNone);
        QVERIFY(values[16] != kNone);
        QVERIFY(calm(values, 0, 2));
        for (std::size_t t = 20; t < 150; ++t)
            QVERIFY2(std::abs(values[t] - (160 - static_cast<int>(t))) <= 8,
                     qPrintable(QString::number(t)));
    }
    void twiceAsFastFallsSooner() {
        // One file a second to 60 s, then two: 60 + 70 s for 200.
        const auto values = shown([](double t) { return static_cast<int>(t < 60 ? t : 60 + 2 * (t - 60)); }, 200, 129);
        QVERIFY(calm(values, 0, 5));
        QVERIFY(std::abs(values[110] - 20) <= 5);
    }
    void twiceAsSlowGrowsGently() {
        // Two files a second to 40 s, then one: 40 + 120 s for 200.
        const auto values = shown([](double t) { return static_cast<int>(t < 40 ? 2 * t : 80 + (t - 40)); }, 200, 159);
        QVERIFY(calm(values, 5, 2));
        int grew = 0;
        for (std::size_t t = 41; t < 160; ++t) grew += values[t] > values[t - 1] ? 1 : 0;
        QVERIFY(grew > 0);
        QVERIFY(std::abs(values[130] - 30) <= 8);
    }
    void aPauseOfTenSecondsNeverGrows() {
        const auto done = [](double t) { return static_cast<int>(2 * (t < 40 ? t : t < 50 ? 40 : t - 10)); };
        QVERIFY(calm(shown(done, 200, 109), 0, 3));
    }
    void aResumedScanUsesItsOwnPace() {
        // 150 of 200 done before; one a second since.
        const auto values = shown([](double t) { return 150 + static_cast<int>(t); }, 200, 49, 150);
        QVERIFY(std::abs(values[5] - 45) <= 2);
        QVERIFY(calm(values, 0, 2));
    }
    void aShortScanShowsNothing() {
        for (int value : shown([](double t) { return static_cast<int>(50 * t); }, 50, 1)) QCOMPARE(value, kNone);
        // Four seconds in all: less than three are left when it could first show.
        for (int value : shown([](double t) { return static_cast<int>(10 * t); }, 40, 3)) QCOMPARE(value, kNone);
    }
    void onceShownItStays() {
        const auto values = shown([](double t) { return static_cast<int>(4 * t); }, 60, 14);
        QVERIFY(values[2] != kNone);
        for (std::size_t t = 2; t < values.size(); ++t) QVERIFY(values[t] >= 1);
    }
    void twoTicksInOneMomentChangeNothing() {
        edi_app::TimeLeft left;
        left.start(0.0);
        for (int t = 1; t <= 5; ++t) {
            left.fitted(t);
            left.tick(t, 100 - t);
        }
        QCOMPARE(left.tick(5.0, 50), left.tick(5.0, 49));
    }
};

QTEST_APPLESS_MAIN(TimeLeftTests)
#include "time_left_tests.moc"
