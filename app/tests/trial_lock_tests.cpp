// SPDX-License-Identifier: BSD-3-Clause
#include "../../tests/fixtures/projects/example_roots.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJSEngine>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QEvent>
#include <QEventLoop>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickItem>
#include <QSet>
#include <QQuickWindow>
#include <QHash>
#include <QImage>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cmath>
#include <limits>
#include <functional>
#include <optional>
#include <thread>
#include <tuple>
#include <vector>
#ifdef Q_OS_WIN
#include "recovery_folder_acl_windows.hpp"
#endif

#include "analysis_view_model.hpp"
#include "assistant_native_tools.hpp"
#include "assistant_view_model.hpp"
#include "edi/calculation.hpp"
#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/edit.hpp"
#include "edi/history.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/report.hpp"
#include "edi/report_html.hpp"
#include "edi/report_model.hpp"
#include "edi/selectors.hpp"
#include "edi/sharing.hpp"
#include "edi/structure_scene.hpp"
#include "edi/threading.hpp"
#include "engine_setup.hpp"
#include "neutral_formats.hpp"
#include "experiment_models.hpp"
#include "experiment_view_model.hpp"
#include "fit_view_model.hpp"
#include "fit_results_test_controls.hpp"
#include "parameter_item.hpp"
#include "pattern_model.hpp"
#include "project_view_model.hpp"
#include "load_wait.hpp"
#include "measured_data.hpp"
#include "edi/background_estimate.hpp"
#include "edi/data_load.hpp"
#include "session.hpp"
#include "web_storage.hpp"
#include "structure_view_controller.hpp"
#include "structure_view_model.hpp"

namespace edi_app {
namespace {

struct WidthCheckGate {
    std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
    std::atomic<bool> cancelled_before_check{false};
    std::atomic<bool> expired{false};
    std::atomic<int> checks{0};

    void hold(const edi::work::CancelToken& token, bool closing) {
        entered = true;
        // A broken close must fail the test and let the project thread join its worker.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!release && !(closing && token.cancelled()) && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::yield();
        }
        cancelled_before_check = token.cancelled();
        expired = !release && !(closing && token.cancelled());
    }
};

// Both callbacks run on the worker. The first is after the solver returns, before the cancellation decision at the
// width-check boundary. The second runs only when that decision lets the actual width evaluation begin.
template <typename Job>
bool holdWidthCheck(Job& job, const std::shared_ptr<WidthCheckGate>& gate, bool closing) {
    auto hold = [gate, closing](const edi::work::CancelToken& token) { gate->hold(token, closing); };
    auto check = [gate] { ++gate->checks; };
    if constexpr (requires { job.set_width_check_seam(hold, check); }) {
        job.set_width_check_seam(std::move(hold), std::move(check));
        return true;
    }
    return false;
}

class RecoveryFolderRefusal {
public:
    explicit RecoveryFolderRefusal(const QString& folder) : folder_(folder) {}
    RecoveryFolderRefusal(const RecoveryFolderRefusal&) = delete;
    RecoveryFolderRefusal& operator=(const RecoveryFolderRefusal&) = delete;

    ~RecoveryFolderRefusal() {
        if (!restore()) qCritical() << "Could not restore recovery test folder access:" << folder_;
    }

    bool refuse() {
        const QTemporaryDir source(QFileInfo(folder_).absolutePath() + QStringLiteral("/recovery-probe-XXXXXX"));
        if (!source.isValid() || !restrictFolder()) return false;
        const QString destination = QDir(folder_).filePath(QFileInfo(source.path()).fileName());
        QFile probe(destination + QStringLiteral(".file"));
        const bool canWrite = probe.open(QIODevice::WriteOnly | QIODevice::NewOnly);
        if (canWrite) probe.close();
        const bool canRename = QDir().rename(source.path(), destination);
        if (!canWrite && !canRename) return true;
        if (restore()) {
            if (canWrite) probe.remove();
            if (canRename) QDir().rmdir(destination);
        }
        return false;
    }

    bool restore() {
        if (!restricted_) return true;
#ifdef Q_OS_WIN
        if (!acl_.restore(QDir::toNativeSeparators(folder_).toStdWString())) return false;
#else
        if (!QFile::setPermissions(folder_, originalPermissions_)) return false;
#endif
        restricted_ = false;
        return true;
    }

private:
    bool restrictFolder() {
#ifdef Q_OS_WIN
        restricted_ = acl_.restrictFolder(QDir::toNativeSeparators(folder_).toStdWString());
#else
        originalPermissions_ = QFile::permissions(folder_);
        restricted_ = QFile::setPermissions(folder_, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
#endif
        return restricted_;
    }

    const QString folder_;
    bool restricted_ = false;
#ifdef Q_OS_WIN
    RecoveryFolderAcl acl_;
#else
    QFileDevice::Permissions originalPermissions_{};
#endif
};

constexpr auto recoveryRefusalFailure =
    "The recovery test folder must reject both a new file and a directory rename";

}  // namespace

// The LaMnO3 example with free Isotropic size terms, or strain terms, and no other model of that kind.
static edi::Project isotropicTerms(bool size) {
    edi::Project project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lamn-3t2/project");
    edi::ExperimentBase& experiment = *project.experiments[0];
    edi::SampleBroadening& row = *experiment.sample_broadening[0];
    if (!size) edi::select_sample_broadening(experiment, *project.structures[0], "strain_model", "isotropic");
    edi::Parameter& term = size ? row.broad_lorentz_size : row.broad_lorentz_strain;
    term.value = 0.03;
    term.free = true;
    return project;
}

static void linkAdditionalPhase(edi::Project& project, edi::ExperimentBase& experiment, const char* name) {
    edi::Structure structure = *project.structures[0];
    structure.name = name;
    project.structures.push_back(structure);
    edi::LinkedStructure link;
    link.structure_id = name;
    edi::append_phase(project, experiment, link);
}

static std::string sizeTermName(const edi::ExperimentBase& experiment, const std::string& phase, const char* term) {
    return experiment.name.value() + ".microstructure." + phase + ".size_" + term;
}

class TrialLockTests : public QObject {
    Q_OBJECT
    static edi::Project model() {
        edi::Project value;
        value.metadata.name = "accepted";
        edi::Structure structure;
        structure.name = "sample";
        value.structures.push_back(structure);
        return value;
    }
    static void candidate(ProjectViewModel& project) {
        auto* fit = project.fit();
        fit->accepted_fit_ = std::make_shared<const edi::Project>(*project.assistantProject());
        fit->candidate_ = true;
        fit->candidate_owner_ = 11;
        fit->setAssistantBusy(true);
    }
private slots:
 void initTestCase() {
     edi_app::use_neutral_formats();
     use_fresh_settings();
     qunsetenv("EDI_ONLINE_SOURCES_FILE");
     const auto root = QString::fromUtf8(EDI_SOURCE_DIR);
     const auto cod = QUrl::fromLocalFile(root + "/tests/fixtures/online_sources/cod/").toString();
     const auto edb =
         QUrl::fromLocalFile(root + "/tests/fixtures/online_sources/easydiffraction/").toString();
     qputenv("EDI_ONLINE_SOURCES", ("cod=" + cod + ";easydiffraction=" + edb).toUtf8());
 }
 // A scan of three files, the third like the second, in `root`: what could not be copied, else nothing.
 static QString threeFileScan(const QTemporaryDir& root) {
     const QDir source(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential"));
     const auto copy = [&](const QString& from, const QString& to) {
         const QString target = root.filePath(to);
         return QDir().mkpath(QFileInfo(target).absolutePath()) && QFile::copy(source.filePath(from), target);
     };
     for (const QString name : {"project.edi", "structures/phase.edi", "experiments/bank.edi", "analysis/analysis.edi",
                                "experiments/scan/01.xy", "experiments/scan/02.xy"})
         if (!copy(name, name)) return name;
     return copy("experiments/scan/02.xy", "experiments/scan/03.xy") ? QString() : QStringLiteral("03.xy");
 }
 // A file handed over while the pattern chart was hidden is still being read when the chart is shown again, and a newer
 // one has finished: the chart takes the newest file, asked for once, never the older one (ADR-0029).
 void aChartShownAgainTakesTheNewestFile() {
     QTemporaryDir root;
     QVERIFY(root.isValid());
     QCOMPARE(threeFileScan(root), QString());
     Session session(nullptr);
     QVERIFY2(session.openProject(QUrl::fromLocalFile(root.path())), qPrintable(session.lastError()));
     ProjectViewModel& project = *session.project();
     FitViewModel* const fit = project.fit();
     QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && fit->available(), 30000);
     // The scan's events wait here, so the test says when each file is told of.
     std::vector<edi::ScanFileRecord> files;
     std::optional<edi::FitReport> report;
     edi::FitJob::Hooks hooks;
     hooks.started = [&](const edi::FitPreamble& preamble) { fit->started(preamble); };
     hooks.scan_started = [&](const edi::ScanPreamble& preamble) { fit->scanStarted(preamble); };
     hooks.files_completed = [&](const std::vector<edi::ScanFileRecord>& records) {
         files.insert(files.end(), records.begin(), records.end());
     };
     hooks.finished = [&](const edi::FitReport& ended) { report = ended; };
     fit->job_ = std::make_unique<edi::FitJob>(*project.assistantProject(), *project.worker_, std::move(hooks));
     fit->setPatternUpdates(2);  // Adaptive
     fit->start();
     QTRY_VERIFY_WITH_TIMEOUT(report.has_value(), 60000);
     QCOMPARE(files.size(), std::size_t(3));
     QVERIFY(fit->following() && !project.patternShown());
     QTRY_VERIFY(project.viewSettled());
     fit->setFollowing(false);
     fit->filesCompleted({files[0], files[1]});
     fit->setFollowing(true);  // reads the newest file, as the browser reads every one, while the window goes on
     QVERIFY2(!project.viewSettled(), "The second file is being read");
     fit->filesCompleted({files[2]});
     const auto asked = fit->last_token_;
     const QObject chart;
     project.currentExperiment()->setChartShown(&chart, true);
     QList<int> shown;
     const auto note = [&] {
         if (shown.isEmpty() || shown.last() != project.projected_dataset_) shown << project.projected_dataset_;
     };
     note();
     QTRY_VERIFY_WITH_TIMEOUT((note(), project.viewSettled()), 30000);
     QVERIFY2(!shown.contains(1), "The older file is not shown");
     QCOMPARE(shown.last(), 2);
     QCOMPARE(fit->last_token_ - asked, std::uint64_t(1));
     project.currentExperiment()->setChartShown(&chart, false);
     fit->ended(*report);
     QTRY_VERIFY_WITH_TIMEOUT(!fit->running() && !fit->scanning() && !project.calculating(), 30000);
 }
 // Gives an experiment file the reflections of a calculation saved with it, which no calculation here gives.
 static bool saveReflections(const QString& file) {
     QFile experiment(file);
     return experiment.open(QIODevice::Append) &&
            experiment.write("\nloop_\n_refln.id\n_refln.index_h\n_refln.index_k\n_refln.index_l\n_refln.d_spacing\n"
                             "_refln.f_squared_calc\n1 9 9 9 1.5 10\n2 9 9 8 1.6 20\n") > 0;
 }
 static bool savedOnes(const QAbstractItemModel* rows) {
     return rows->rowCount() == 2 && rows->data(rows->index(0, 0), rows->roleNames().key("hkl")).toString() == "9 9 9";
 }
 // While a scan is fitted and followed, the next file's pattern comes before its calculation: the reflections of the
 // file before never stand under its name, nor do those saved with the scan's first file.
 void aFollowedScanShowsNoEarlierReflections_data() {
     QTest::addColumn<bool>("saved");
     QTest::newRow("none saved") << false;
     QTest::newRow("saved") << true;
 }
 void aFollowedScanShowsNoEarlierReflections() {
     QFETCH(bool, saved);
     QTemporaryDir root;
     QCOMPARE(threeFileScan(root), QString());
     if (saved) QVERIFY(saveReflections(root.filePath("experiments/bank.edi")));
     Session session(nullptr);
     QVERIFY2(session.openProject(QUrl::fromLocalFile(root.path())), qPrintable(session.lastError()));
     ProjectViewModel& project = *session.project();
     FitViewModel* const fit = project.fit();
     QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && fit->available(), 30000);
     const QObject chart;
     project.currentExperiment()->setChartShown(&chart, true);
     std::vector<edi::ScanFileRecord> files;
     std::optional<edi::FitReport> report;
     edi::FitJob::Hooks hooks;
     hooks.started = [&](const edi::FitPreamble& preamble) { fit->started(preamble); };
     hooks.scan_started = [&](const edi::ScanPreamble& preamble) { fit->scanStarted(preamble); };
     hooks.files_completed = [&](const std::vector<edi::ScanFileRecord>& records) {
         files.insert(files.end(), records.begin(), records.end());
     };
     hooks.finished = [&](const edi::FitReport& ended) { report = ended; };
     fit->job_ = std::make_unique<edi::FitJob>(*project.assistantProject(), *project.worker_, std::move(hooks));
     fit->start();
     QTRY_VERIFY_WITH_TIMEOUT(report.has_value(), 60000);
     QCOMPARE(files.size(), std::size_t(3));
     QVERIFY(fit->scanning());
     const QAbstractItemModel* rows = project.currentExperiment()->reflections();
     const edi::FitFrame frame{edi::capture_pattern(*project.assistantProject(), 0)};
     QList<int> shown, uncalculated;
     connect(project.currentExperiment(), &ExperimentViewModel::patternSourceChanged, &project, [&] {
         const int at = project.projected_dataset_;
         if (shown.isEmpty() || shown.last() != at) shown << at;
         if (edi::detail::holds_calculation(*project.project().experiments[0]) || rows->rowCount() == 0) return;
         if (!saved || at != project.templateIndex() || !savedOnes(rows)) uncalculated << at;
     });
     for (const int file : {0, 1, 2}) {
         project.followScanFrame(files[static_cast<std::size_t>(file)].file_name, frame, 0);
         QTRY_COMPARE_WITH_TIMEOUT(project.projected_dataset_, file, 30000);
         QTRY_VERIFY_WITH_TIMEOUT(project.viewSettled() && !project.calculating() && rows->rowCount() > 0, 30000);
     }
     QVERIFY(shown.contains(1) && shown.contains(2));
     QVERIFY2(uncalculated.isEmpty(), "An earlier file's reflections stand under the next file's name");
     project.currentExperiment()->setChartShown(&chart, false);
     fit->filesCompleted(files);
     fit->ended(*report);
     QTRY_VERIFY_WITH_TIMEOUT(!fit->running() && !fit->scanning() && !project.calculating(), 30000);
 }
 // A series of two experiments fitted jointly, in `root`.
 static void jointSeries(const QTemporaryDir& root) {
     const std::filesystem::path fixtures(EDI_SOURCE_DIR "/tests/fixtures"), copy(root.path().toStdString());
     std::filesystem::copy(fixtures / "app_cases/evolution_joint", copy, std::filesystem::copy_options::recursive);
     QFile analysis(root.filePath("analysis/analysis.edi"));
     QVERIFY(analysis.open(QIODevice::ReadWrite));
     QByteArray text = analysis.readAll();
     text.replace("../../../../tests/fixtures", (fixtures.string()).c_str());
     QVERIFY(analysis.resize(0) && analysis.seek(0) && analysis.write(text) > 0);
     analysis.close();
 }
 // The reflections saved with a scan stand with the file they were saved with, also when the user comes back to it, and
 // with no other, where the table stays empty until that file is calculated. A series of joint fits saves them with each
 // experiment of its first point.
 void savedReflectionsStandWithTheirOwnFile_data() {
     QTest::addColumn<bool>("joint");
     QTest::newRow("scan") << false;
     QTest::newRow("joint series") << true;
 }
 void savedReflectionsStandWithTheirOwnFile() {
     QFETCH(bool, joint);
     QTemporaryDir root;
     if (joint) {
         jointSeries(root);
         if (QTest::currentTestFailed()) return;
     } else {
         QCOMPARE(threeFileScan(root), QString());
     }
     const QDir experiments(root.filePath("experiments"));
     for (const QString& file : experiments.entryList({"*.edi"})) QVERIFY(saveReflections(experiments.filePath(file)));
     Session session(nullptr);
     QVERIFY2(session.openProject(QUrl::fromLocalFile(root.path())), qPrintable(session.lastError()));
     ProjectViewModel& project = *session.project();
     QCOMPARE(project.experimentModels().size(), joint ? 2 : 1);
     for (const auto& experiment : project.project().experiments) QVERIFY(experiment->carried_reflections.has_value());
     const auto calculated = [&] {
         return project.viewSettled() && !project.calculating() &&
                edi::detail::holds_calculation(*project.project().experiments[0]);
     };
     QTRY_VERIFY_WITH_TIMEOUT(calculated(), 60000);
     const int own = project.templateIndex();
     QCOMPARE(own, 0);
     QSet<int> kept, wrong;  // the datasets that the saved rows, and that any others before their calculation, stood with
     const auto note = [&] {
         for (qsizetype at = 0; at < project.experimentModels().size(); ++at) {
             const QAbstractItemModel* rows = project.experimentModels().at(at)->reflections();
             if (edi::detail::holds_calculation(*project.project().experiments[static_cast<std::size_t>(at)]) ||
                 rows->rowCount() == 0) continue;
             (savedOnes(rows) ? kept : wrong) << project.projected_dataset_;
         }
     };
     for (const ExperimentViewModel* experiment : project.experimentModels())
         connect(experiment, &ExperimentViewModel::patternSourceChanged, &project, note);
     for (const int at : {1, 2, own}) {
         QVERIFY(project.viewDataset(at));
         QTRY_COMPARE_WITH_TIMEOUT((note(), project.projected_dataset_), at, 60000);
         note();
         QTRY_VERIFY_WITH_TIMEOUT((note(), calculated()), 60000);
     }
     QVERIFY(wrong.isEmpty());
     QCOMPARE(kept, QSet<int>{own});
 }
 // Another folder, file pattern or order can make another file the one a scan starts from: its measured data are saved
 // and reported then, never those of the file before, and the reflections saved with those go. Undo brings both back.
 void aScanStartsWithTheDataOfItsNewFile_data() {
     QTest::addColumn<QString>("way");
     for (const char* way : {"folder", "pattern", "order", "experiment's pattern"}) QTest::newRow(way) << QString(way);
 }
 void aScanStartsWithTheDataOfItsNewFile() {
     QFETCH(QString, way);
     const bool joint = way == "experiment's pattern";
     // The intensities as the file's own second column has them.
     const auto column = [](const QString& path) {
         std::vector<double> all;
         QFile file(path);
         if (!file.open(QIODevice::ReadOnly)) return all;
         for (const QByteArray& line : file.readAll().split('\n')) {
             const QList<QByteArray> cells = line.simplified().split(' ');
             bool number = false;
             const double value = cells.size() < 2 ? 0.0 : cells[1].toDouble(&number);
             if (number && !line.trimmed().startsWith('#')) all.push_back(value);
         }
         return all;
     };
     QTemporaryDir root;
     QString before, after;
     if (joint) {
         jointSeries(root);
         if (QTest::currentTestFailed()) return;
         const QString data = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/projects/pd-neut-tof_ncaf-wish-5bank_scan-6p/project/data/");
         before = data + "p000_wish_2_9.xye";
         after = data + "p000_wish_3_8.xye";
     } else {
         QCOMPARE(threeFileScan(root), QString());
         before = root.filePath("experiments/scan/01.xy");
         after = root.filePath(way == "folder" ? "experiments/other/01.xy" : "experiments/scan/03.xy");
         if (way == "folder") {
             QVERIFY(QDir().mkpath(root.filePath("experiments/other")));
             for (const auto& [from, to] : {std::pair{"02", "01"}, std::pair{"01", "02"}})
                 QVERIFY(QFile::copy(root.filePath(QString("experiments/scan/%1.xy").arg(from)),
                                     root.filePath(QString("experiments/other/%1.xy").arg(to))));
         }
     }
     const std::size_t at = joint ? 1 : 0;
     const std::vector<double> old = column(before), now = column(after);
     QVERIFY(!old.empty() && !now.empty() && old != now);
     const QDir experiments(root.filePath("experiments"));
     for (const QString& file : experiments.entryList({"*.edi"})) QVERIFY(saveReflections(experiments.filePath(file)));
     Session session(nullptr);
     QVERIFY2(session.openProject(QUrl::fromLocalFile(root.path())), qPrintable(session.lastError()));
     ProjectViewModel& project = *session.project();
     const auto settled = [&] { return project.viewSettled() && !project.calculating() && project.readyForEdit(); };
     const auto starts = [&] { return project.scanTemplateOrModel().experiments[at]->data->intensity_meas.get(); };
     QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
     // The series' own files hold other numbers than its data files.
     if (!joint) QCOMPARE(starts(), old);
     const bool done = way == "folder"    ? project.setDataFolder("experiments/other")
                       : way == "pattern" ? project.setScanFilePattern("*3.xy")
                       : way == "order"   ? project.setScanReverse(true)
                                          : project.setScanBankPattern("wish_2_9", "*_wish_3_8.xye");
     QVERIFY2(done, qPrintable(project.lastError()));
     QCOMPARE(starts(), now);  // at once: a save does not wait for the file to be shown
     QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
     QCOMPARE(starts(), now);
     QVERIFY(!project.scanTemplateOrModel().experiments[at]->carried_reflections.has_value());
     QCOMPARE(project.project().experiments[at]->data->intensity_meas.get(), now);
     QVERIFY(!savedOnes(project.experimentModels().at(static_cast<qsizetype>(at))->reflections()));
     for (const bool back : {true, false}) {
         back ? project.undo() : project.redo();
         QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
         QCOMPARE(starts(), back ? old : now);
         QCOMPARE(project.project().experiments[at]->data->intensity_meas.get(), back ? old : now);
     }
     QVERIFY2(session.save(), qPrintable(session.lastError()));
     QCOMPARE(edi::load_project(root.path().toStdString()).experiments[at]->data->intensity_meas.get(), now);
 }
 // A folder whose first file cannot be read is refused: the scan keeps its folder and that folder's data together.
 void aFolderWithAnUnreadableFirstFileChangesNothing() {
     QTemporaryDir root;
     QCOMPARE(threeFileScan(root), QString());
     QVERIFY(QDir().mkpath(root.filePath("experiments/other")));
     QFile first(root.filePath("experiments/other/01.xy"));
     QVERIFY(first.open(QIODevice::WriteOnly) && first.write("no numbers\n") > 0);
     first.close();
     QVERIFY(QFile::copy(root.filePath("experiments/scan/02.xy"), root.filePath("experiments/other/02.xy")));
     Session session(nullptr);
     QVERIFY2(session.openProject(QUrl::fromLocalFile(root.path())), qPrintable(session.lastError()));
     ProjectViewModel& project = *session.project();
     const auto settled = [&] { return project.viewSettled() && !project.calculating(); };
     QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
     const auto before = project.scanTemplateOrModel().experiment().data->intensity_meas.get();
     QVERIFY(!project.setDataFolder("experiments/other"));
     QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
     QVERIFY2(session.save(), qPrintable(session.lastError()));
     const edi::Project saved = edi::load_project(root.path().toStdString());
     QCOMPARE(saved.sequential_fit.data_dir, std::string("experiments/scan"));
     QCOMPARE(saved.experiment().data->intensity_meas.get(), before);
 }
 // Another point of a joint series: every experiment's chart shows that point's data at once, not only the one in view,
 // as the user can turn to another experiment before the calculation ends.
 void everyExperimentOfAJointSeriesShowsItsPoint() {
     QTemporaryDir root;
     jointSeries(root);
     if (QTest::currentTestFailed()) return;
     Session session(nullptr);
     QVERIFY2(session.openProject(QUrl::fromLocalFile(root.path())), qPrintable(session.lastError()));
     ProjectViewModel& project = *session.project();
     QCOMPARE(project.experimentModels().size(), 2);
     QTRY_VERIFY_WITH_TIMEOUT(project.viewSettled() && !project.calculating(), 60000);
     // The experiments whose chart does not draw the data they hold.
     const auto behind = [&] {
         QStringList names;
         for (qsizetype at = 0; at < 2; ++at) {
             const ExperimentViewModel* const experiment = project.experimentModels().at(at);
             const auto& held = project.project().experiments[static_cast<std::size_t>(at)]->data;
             const edi::PatternSource& drawn = experiment->patternSource();
             if (!held || !drawn.meas || *drawn.meas != held->intensity_meas.get()) names << experiment->name();
         }
         return names;
     };
     QCOMPARE(behind(), QStringList());
     const std::vector<double> before = project.project().experiments[1]->data->intensity_meas.get();
     QVERIFY(project.viewDataset(1));
     QTRY_COMPARE_WITH_TIMEOUT(project.projected_dataset_, 1, 60000);
     QVERIFY(project.project().experiments[1]->data->intensity_meas.get() != before);
     QVERIFY(project.calculating());
     QCOMPARE(behind(), QStringList());
     QTRY_VERIFY_WITH_TIMEOUT(project.viewSettled() && !project.calculating(), 60000);
     QCOMPARE(behind(), QStringList());
 }
 // Another file as the scan's template, and its Undo, are edits too, but put other data into the experiment.
 void anotherTemplateKeepsNoReflections() {
     QTemporaryDir root;
     QCOMPARE(threeFileScan(root), QString());
     QVERIFY(saveReflections(root.filePath("experiments/bank.edi")));
     Session session(nullptr);
     QVERIFY2(session.openProject(QUrl::fromLocalFile(root.path())), qPrintable(session.lastError()));
     ProjectViewModel& project = *session.project();
     const auto rows = [&] { return project.currentExperiment()->reflections()->rowCount(); };
     const auto calculated = [&] { return project.viewSettled() && !project.calculating() && project.readyForEdit() && rows() > 0; };
     QTRY_VERIFY_WITH_TIMEOUT(calculated(), 30000);
     const int other = project.templateIndex() == 1 ? 0 : 1;
     QVERIFY2(project.useAsTemplate(other), qPrintable(session.lastError()));
     QVERIFY(project.calculating());
     QCOMPARE(rows(), 0);
     QTRY_VERIFY_WITH_TIMEOUT(calculated(), 30000);
     project.undo();
     QVERIFY(project.calculating());
     QVERIFY(rows() == 0 || savedOnes(project.currentExperiment()->reflections()));
     QTRY_VERIFY_WITH_TIMEOUT(calculated(), 30000);
 }
 // Undo is an edit: the reflections stay until the calculation of the state it brings back, which are those of before.
 // So do those of an edit that the calculation refuses, and no other is left once it is taken back.
 void undoAndARefusedEditKeepTheReflections_data() {
     QTest::addColumn<bool>("refused");
     QTest::newRow("undo") << false;
     QTest::newRow("refused") << true;
 }
 void undoAndARefusedEditKeepTheReflections() {
     QFETCH(bool, refused);
     QTemporaryDir copy;
     QVERIFY(!lbcoCopy(copy).isEmpty());
     Session session(nullptr);
     QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
     ProjectViewModel& project = *session.project();
     const QAbstractItemModel* rows = project.experimentModels().constFirst()->reflections();
     const int position = rows->roleNames().key("position");
     const auto positions = [&] {
         QList<double> all;
         for (int row = 0; row < rows->rowCount(); ++row) all << rows->data(rows->index(row, 0), position).toDouble();
         return all;
     };
     const auto settled = [&] { return !project.calculating() && project.readyForEdit(); };
     QTRY_VERIFY_WITH_TIMEOUT(settled() && rows->rowCount() > 0, 60000);
     const auto before = positions();
     int fewest = rows->rowCount();
     const auto note = [&] { fewest = std::min(fewest, rows->rowCount()); };
     connect(rows, &QAbstractItemModel::rowsRemoved, &project, note);
     connect(rows, &QAbstractItemModel::modelReset, &project, note);
     edi::BraggPdExperiment& experiment = *project.project().experiments[0];
     if (refused) {
         QSignalSpy told(&project, &ProjectViewModel::refused);
         QVERIFY(project.assign_parameter_value(*experiment.peak.broad_gauss_w, -10.0).isEmpty());
         QCOMPARE(positions(), before);
         QTRY_COMPARE_WITH_TIMEOUT(told.size(), 1, 60000);
     } else {
         auto& length = project.project().structures[0]->cell.length_a;
         QVERIFY(project.assign_parameter_value(length, length.value.get() * 1.00001).isEmpty());
         QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
         const auto edited = positions();
         QVERIFY(edited != before);
         project.undo();
         QVERIFY(project.calculating());
         QCOMPARE(positions(), edited);
         QCOMPARE(fewest, static_cast<int>(before.size()));
     }
     QTRY_VERIFY_WITH_TIMEOUT(settled() && rows->rowCount() > 0, 60000);
     QCOMPARE(positions(), before);
 }
 void replacementOnlyDeletesItsOwnRetiredProject() {
     Session session(nullptr);
     QVERIFY(session.createProject(QStringLiteral("first"), {}));
     const QPointer<ProjectViewModel> previous(session.project());
     QVERIFY(previous);
     const QPointer<QObject> unrelated(new QObject(&session));
     unrelated->deleteLater();
     QVERIFY(session.createProject(QStringLiteral("second"), {}));
     QVERIFY(previous.isNull());
     QVERIFY(!unrelated.isNull());
     QCoreApplication::sendPostedEvents(unrelated, QEvent::DeferredDelete);
     QVERIFY(unrelated.isNull());
 }
    void settlementObservers_data() {
        QTest::addColumn<bool>("accepted");
        QTest::newRow("first-fit") << false;
        QTest::newRow("accepted-fit-without-setup") << true;
    }
    void settlementObservers() {
        QFETCH(bool, accepted);
        Session session(nullptr);
        QVERIFY(session.createProject(QStringLiteral("accepted"), {}));
        ProjectViewModel& project = *session.project();
        auto* fit = project.fit();
        if (accepted) fit->accepted_fit_ = std::make_shared<const edi::Project>(*project.assistantProject());
        fit->running_ = true;
        fit->native_completion_ = [](const edi::FitReport&, bool) {};
        QTemporaryDir destination;
        bool called = false;
        connect(fit, &FitViewModel::runningChanged, this, [&] {
            if (fit->running()) return;
            called = true;
            QVERIFY(fit->trialOpen());
            const auto outcome = project.applyRecordedEdit(edi::Edit::assign(project.assistantProject()->metadata.name, std::string("foreign")), false);
            QVERIFY(!outcome.applied);
            QVERIFY(outcome.message.contains("published"));
            QVERIFY(!session.saveAs(QUrl::fromLocalFile(destination.filePath("saved"))));
            QVERIFY(session.lastError().contains("published"));
        });
        fit->ended(edi::FitReport{});
        QVERIFY(called);
        QCOMPARE(project.assistantProject()->metadata.name, std::string("accepted"));
        QVERIFY(!QFile::exists(destination.filePath("saved/project.edi")));
    }
    // A project with a structure and every experiment removed: the view model opens
    // it, and the admission, the common scale and its application answer nothing rather than throwing.
    void projectWithoutExperimentOpens() {
        edi::Project bare = model();
        while (!bare.experiments.empty()) bare.experiments.erase_at(0);  // every experiment removed
        QVERIFY(!edi::reflection_admission(bare, 0).has_value());
        QVERIFY(!edi::common_scale_factor(bare, 0).has_value());
        QVERIFY(!edi::apply_common_scale(bare, 0).applied);
        ProjectViewModel project(bare, nullptr);
        QVERIFY(project.assistantProject() != nullptr);
    }
    // A CIF from outside edi, with no edi item: a powder pattern loads as an experiment, its beam mode read from its
    // 2θ column and its profile at the defaults; a structure CIF given as an experiment is named as one.
    void externalCifLoadsAsExperiment() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pattern = dir.filePath("pattern.cif");
        {
            QFile file(pattern);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write("data_pattern\n_diffrn_radiation_wavelength.wavelength 1.5\nloop_\n_pd_meas.2theta_scan\n"
                       "_pd_meas.intensity_total\n_pd_meas.intensity_total_su\n10.0 100 10\n10.1 110 10.5\n10.2 120 11\n");
        }
        const edi::BraggPdExperiment experiment = edi::load_experiment_file(pattern.toStdString());
        if (!experiment.data) QFAIL("the CIF loaded no measured data");
        QCOMPARE(experiment.data->intensity_meas.get().size(), std::size_t{3});
        QCOMPARE(experiment.data->intensity_meas.get()[2], 120.0);
        QCOMPARE(experiment.effective_beam_mode(), edi::BeamModeEnum::CONSTANT_WAVELENGTH);
        const QString structure = dir.filePath("structure.cif");
        {
            QFile file(structure);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write("data_lbco\n_cell.length_a 3.88\n_cell.length_b 3.88\n_cell.length_c 3.88\n_cell.angle_alpha 90\n"
                       "_cell.angle_beta 90\n_cell.angle_gamma 90\n_space_group.name_H-M_alt 'P m -3 m'\nloop_\n"
                       "_atom_site.label\n_atom_site.type_symbol\n_atom_site.fract_x\n_atom_site.fract_y\n"
                       "_atom_site.fract_z\nLa La 0 0 0\n");
        }
        try {
            (void)edi::load_experiment_file(structure.toStdString());
            QFAIL("a structure CIF loaded as an experiment");
        } catch (const std::exception& refusal) {
            QVERIFY2(QString::fromUtf8(refusal.what()).contains("no measured pattern"), refusal.what());
        }
    }
    // The common scale on data load and phase changes (lbco + HRPT, the owner's cases, 2026-11-17). The expectation is
    // the closed form the owner chose, computed here from the arrays: the measured maximum above the 10th percentile
    // of the measured points over the calculated maximum above the background. Once scaled it is 1.
    static double peakRatioOf(const edi::Project& held) {
        edi::Project copy = held;
        copy.refresh_calculated_pattern();
        const auto& measured = copy.experiments[0]->data;
        if (!measured) return 0.0;
        const auto& data = *measured;
        const auto& meas = data.intensity_meas.get();
        std::vector<double> levels;
        double calculated = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < meas.size() && i < data.intensity_calc.size(); ++i) {
            const double net = data.intensity_calc[i] - (i < data.intensity_bkg.size() ? data.intensity_bkg[i] : 0.0);
            if (!std::isfinite(net) || !std::isfinite(meas[i])) continue;
            levels.push_back(meas[i]);
            calculated = std::max(calculated, net);
        }
        if (levels.empty() || !(calculated > 0.0)) return 0.0;
        const double highest = *std::max_element(levels.begin(), levels.end());
        std::sort(levels.begin(), levels.end());
        return (highest - levels[levels.size() / 10]) / calculated;
    }
    static double tenthPercentile(const edi::Project& held) {
        const auto& measured = held.experiments[0]->data;
        if (!measured) return 0.0;
        std::vector<double> levels = measured->intensity_meas.get();
        if (levels.empty()) return 0.0;
        std::sort(levels.begin(), levels.end());
        return levels[levels.size() / 10];
    }
    // The shipped LBCO project (HRPT's 1.494 Å) before any data, its phase scale back at 1 and no background points,
    // as a new experiment starts; `wavelength` replaces the instrument's.
    // A copy of an example project under tests/fixtures/projects in `dir`, every file and folder, so a fit, which writes its
    // results next to the project, leaves docs/ as it is.
    static QString exampleCopy(const QTemporaryDir& dir, const QString& example) {
        const QDir source(QString::fromUtf8(EDI_SOURCE_DIR) + "/" EDI_TEST_FIXED_EXAMPLES_DIR "/" + example + "/project");
        QDirIterator files(source.path(), QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const QString from = files.next();
            const QString to = dir.filePath(source.relativeFilePath(from));
            if (!QDir().mkpath(QFileInfo(to).path()) || !QFile::copy(from, to)) return QString();
        }
        return dir.path();
    }
    static QString lbcoCopy(const QTemporaryDir& dir) { return exampleCopy(dir, QStringLiteral("pd-neut-cwl_lbco-hrpt")); }
    static edi::Project lbcoProject(std::optional<double> wavelength) {
        const QString root = QString::fromUtf8(EDI_SOURCE_DIR);
        edi::Project value =
            edi::load_project((root + "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco_simulation/project/project.edi").toStdString());
        edi::ExperimentBase& experiment = *value.experiments[0];
        experiment.background.clear();
        experiment.linked_structures[0]->scale.value = 1.0;
        if (wavelength) (*experiment.instrument.setup_wavelength).value = *wavelength;
        return value;
    }
    void dataLoadAndPhaseChangesKeepTheLevel() {
        const QUrl data = QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye");
        ProjectViewModel project(lbcoProject(std::nullopt), nullptr);  // HRPT's LBCO wavelength, 1.494 Å
        QSignalSpy notes(&project, &ProjectViewModel::information);
        // The load's popup answered with its defaults (edi ADR-0126): the background estimated automatically, the scale.
        QVERIFY(wait_for_load_answered(project, project.loadData(0, data)));
        {
            const edi::Project& live = *project.assistantProject();
            const edi::ExperimentBase& loaded = *live.experiments[0];
            QVERIFY(std::abs(peakRatioOf(live) - 1.0) < 1e-6);
            QVERIFY(std::abs(loaded.linked_structures[0]->scale.value.get() - 1.0) > 0.01);
            // The background estimated once for the loaded data and then left manual (the owner, 2026-12-10: the load's
            // estimate never switches to Auto; this asserted auto before); peaks that line up raise no warning.
            QVERIFY(loaded.background.size() >= std::size_t(2));
            QCOMPARE(edi::background_estimate_mode(loaded), std::string("manual"));
        }
        bool warned = false;
        for (const auto& note : notes) warned = warned || note.at(0).toString().contains("do not line up");
        QVERIFY(!warned);
        // The phase edits below are the core's, on a copy: the view model's parameter registry points into its own
        // project, which only its edits may change.
        edi::Project model = *project.assistantProject();
        edi::ExperimentBase& experiment = *model.experiments[0];
        // The standalone scale (a phase edit, Estimate) keeps its own rule: one background point for a powder without
        // any, in manual mode.
        edi::set_background_estimate_mode(experiment, "manual");
        experiment.background.clear();
        edi::Edit::rescaled(model, experiment, edi::Edit::unchanged())();
        QCOMPARE(experiment.background.size(), std::size_t(1));
        QVERIFY(std::abs(experiment.background[0]->intensity.value.get() - tenthPercentile(model)) < 1e-9);
        edi::Structure second = *model.structures[0];
        second.name = "second";
        model.structures.push_back(second);
        edi::LinkedStructure link;
        link.structure_id = "second";
        edi::Edit::rescaled(model, experiment, edi::Edit::append(experiment.linked_structures, link))();
        QVERIFY(std::abs(peakRatioOf(model) - 1.0) < 1e-6);
        QCOMPARE(experiment.background.size(), std::size_t(1));  // an existing background is never replaced
        edi::Edit::rescaled(model, experiment, edi::Edit::erase(experiment.linked_structures, 1))();
        QVERIFY(std::abs(peakRatioOf(model) - 1.0) < 1e-6);
        // A phase change's undo takes back a background point the scale started.
        experiment.background.clear();
        auto before = edi::capture_experiment_links(model, experiment);
        edi::Edit::rescaled(model, experiment, edi::Edit::append(experiment.linked_structures, link))();
        QCOMPARE(experiment.background.size(), std::size_t(1));
        edi::Edit::restore_experiment_controls(model, std::move(before))();
        QCOMPARE(experiment.background.size(), std::size_t(0));
        QCOMPARE(experiment.linked_structures.size(), std::size_t(1));
        const auto& loaded = project.assistantProject()->experiments[0]->data;
        if (!loaded) QFAIL("The experiment has no data");
        const auto observations = loaded->intensity_meas.get();
        // A measured experiment takes another load again (edi 2fe3637f6, 8 Dec 2026); this asserted a refusal before.
        // The same file loaded again leaves the same observations and the level.
        QVERIFY(wait_for_load_answered(project, project.loadData(0, data)));
        const auto& reloaded = project.assistantProject()->experiments[0]->data;
        if (!reloaded) QFAIL("The experiment has no data after the reload");
        QVERIFY2(reloaded->intensity_meas.get() == observations,
                 "The same file loaded again must give the same measured values");
        QVERIFY(std::abs(peakRatioOf(*project.assistantProject()) - 1.0) < 1e-6);
    }
    // A new project declares no minimizer settings and shows the defaults the owner chose (2026-11-17): 50 iterations,
    // a chi-square change of 1e-4 and magnetic moments kept free.
    void newProjectShowsTheMinimizerDefaults() {
        Session session(nullptr);
        QVERIFY(session.createProject(QStringLiteral("defaults"), {}));
        const AnalysisViewModel& analysis = *session.project()->analysis();
        QVERIFY(!analysis.hasMaxIterations());
        QVERIFY(!analysis.hasChiSquareTolerance());
        QCOMPARE(analysis.defaultMaxIterations(), 50);
        QCOMPARE(analysis.defaultChiSquareTolerance(), 1e-4);
        QCOMPARE(analysis.momentsNearZero(), QStringLiteral("keep_free"));
    }
    // One excluded region may be written as items instead of a loop; it is read, not passed over.
    void excludedRegionWrittenAsItemsIsRead() {
        const edi::Project held = lbcoProject(std::nullopt);
        const std::string relative = "experiments/hrpt.edi";
        std::string text;
        for (const auto& [name, file] : edi::project_edi_files(held)) {
            if (name == relative) text = file;
        }
        QVERIFY(!text.empty());
        QVERIFY(text.find("_excluded_region") == std::string::npos);
        text += "\n_excluded_region.start 10\n_excluded_region.end 12.5\n";
        const edi::Project read = edi::project_with_file_text(held, relative, text);
        const auto& regions = read.experiments[0]->excluded_regions;
        QCOMPARE(regions.size(), std::size_t(1));
        QCOMPARE(regions[0]->first.get(), 10.0);
        QCOMPARE(regions[0]->second.get(), 12.5);
        // A powder's region is on its pattern's axis: naming one is refused, written either way.
        bool refused = false;
        try {
            edi::project_with_file_text(held, relative, text + "_excluded_region.axis d_spacing\n");
        } catch (const std::exception&) {
            refused = true;
        }
        QVERIFY(refused);
    }
    void textKeepsTheLoadedInstrumentSource() {
        edi::Project input;
        input.structures.clear();
        input.experiments.clear();
        edi::ExperimentTypeTokens type;
        type.radiation_probe = "neutron";
        auto sample = edi::simulation_experiment("sample", type, std::string{});
        const auto file = edi::read_instrument_file(std::string(EDI_SOURCE_DIR) +
            "/tests/fixtures/instrument_resolution/gsas2_written/two-sections.instprm");
        edi::load_initial_instrument(sample, file, "1");
        sample.instrument_file_note = "recorded conversion";
        input.experiments.push_back(std::move(sample));
        ProjectViewModel project(std::move(input), nullptr);
        const std::string path = "experiments/sample.edi";
        const std::string original = project.savedFile(path);
        for (const auto& [tag, new_value] : {std::pair{"_instrument_file.bank", "2"},
                                             {"_instrument_file.format", "cif"},
                                             {"_instrument_file.note", "edited"}}) {
            std::string draft = original;
            const auto start = draft.find(std::string(tag) + " ");
            QVERIFY(start != std::string::npos);
            const auto end = draft.find('\n', start);
            draft.replace(start, end - start, std::string(tag) + " " + new_value);
            const QString refusal = project.applyText(QString::fromStdString(path), QString::fromStdString(draft));
            QVERIFY2(refusal.contains("sample"), qPrintable(refusal));
            QVERIFY2(refusal.contains(QString::fromLatin1(tag)), qPrintable(refusal));
            QCOMPARE(project.savedFile(path), original);
        }
    }

    void textKeepsEachWishBanksMeasuredFiles() {
        const auto path = std::string(EDI_SOURCE_DIR) +
            "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-5bank_synthetic-100p/project/project.edi";
        ProjectViewModel project(edi::load_project(path), nullptr);
        const std::string analysis = "analysis/analysis.edi";
        const std::string original = project.savedFile(analysis);
        std::string draft = original;
        const std::string first = "*_wish_1_10.xye";
        const std::string second = "*_wish_2_9.xye";
        const auto at = draft.find(first);
        const auto next = draft.find(second);
        QVERIFY(at != std::string::npos);
        QVERIFY(next != std::string::npos);
        draft.replace(at, first.size(), "__first_pattern__");
        draft.replace(draft.find(second), second.size(), first);
        draft.replace(draft.find("__first_pattern__"), std::string_view("__first_pattern__").size(), second);
        const QString refusal = project.applyText(QString::fromStdString(analysis), QString::fromStdString(draft));
        QVERIFY2(refusal.contains("wish_1_10"), qPrintable(refusal));
        QVERIFY2(refusal.contains("_sequential_fit_experiment.file_pattern"), qPrintable(refusal));
        QCOMPARE(project.savedFile(analysis), original);
    }

    // The Analysis slider never reaches outside a parameter's admissible range. The expectations are worked by hand from
    // the rule: value ± half width rounded outward to a whole unit, a side cut at a limit giving its width to the other.
    void sliderStaysInsideTheLimits() {
        const double inf = std::numeric_limits<double>::infinity();
        const auto is = [](std::pair<double, double> got, double from, double to) {
            return std::abs(got.first - from) < 1e-12 && std::abs(got.second - to) < 1e-12;
        };
        QVERIFY(is(edi::slider_limits(0.0, 1e-3, 0.01, 0.0, 10.0), 0.0, 0.01));      // B iso 0: from 0, one step up
        QVERIFY(is(edi::slider_limits(4e-4, 1e-3, 1e-4, 0.0, 10.0), 0.0, 0.002));    // near a limit: the full width above
        QVERIFY(is(edi::slider_limits(1.0, 0.5, 0.01, 0.0, 1.0), 0.0, 1.0));         // occupancy at its maximum: width 1 below
        QVERIFY(is(edi::slider_limits(10.0, 5.0, 0.01, 0.0, 10.0), 0.0, 10.0));      // a width over the whole range
        QVERIFY(is(edi::slider_limits(3.84127, 0.05, 1e-5, 0.0, inf), 3.79, 3.9));   // a cell length, inside its range
        QVERIFY(is(edi::slider_limits(-2.0, 1.0, 0.1, -inf, inf), -3.0, -1.0));      // no limits
        QVERIFY(is(edi::slider_limits(-1.0, 0.5, 0.01, 0.0, 10.0), 0.0, 1.0));       // a value kept below its range
        // Every parameter of a project with values at their limits: B iso 0, occupancy 1.
        edi::Project held = lbcoProject(std::nullopt);
        for (const auto& site : held.structures[0]->atom_sites) {
            site->adp_iso.value = 0.0;
            site->occupancy.value = 1.0;
        }
        ProjectViewModel project(std::move(held), nullptr);
        int checked = 0;
        for (const edi::NamedSlot& slot : edi::named_slots(*project.assistantProject())) {
            const ParameterItem* item = project.parameterNamed(QString::fromStdString(slot.unique_name));
            if (item == nullptr) continue;
            QVERIFY2(item->sliderLower() >= item->minimum() && item->sliderUpper() <= item->maximum() &&
                         item->sliderUpper() > item->sliderLower(),
                     slot.unique_name.c_str());
            ++checked;
        }
        QVERIFY(checked > 10);
    }
    // The Analysis slider of a size or strain coefficient spans numbers of its own scale, and a drag from zero or from the
    // example's value stays among them.
    void sliderMovesInACoefficientsScale() {
        ProjectViewModel project(edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lamn-3t2/project"), nullptr);
        const auto strain = [&](const char* basis) {
            return project.parameterNamed(QStringLiteral("pattern.microstructure_strain_coefficient.LaMnO3.%1.value").arg(QLatin1String(basis)));
        };
        const auto spans = [](const ParameterItem* item, double from, double to) {
            const double low = item->sliderLower(), high = item->sliderUpper(), step = item->sliderStep();
            return std::abs(low - from) < 1e-3 * (to - from) && std::abs(high - to) < 1e-3 * (to - from) && step > 0 &&
                   (high - low) / step >= 100;
        };
        ParameterItem* saved = strain("S040");
        ParameterItem* zero = strain("S004");
        QVERIFY(saved != nullptr);
        QVERIFY(zero != nullptr);
        QCOMPARE(saved->value(), 6.624712e-9);
        QVERIFY(spans(saved, 3e-9, 1e-8));  // the value and half of it to each side, to whole 1e-9
        QVERIFY(spans(zero, -1e-9, 1e-9));
        zero->setValue(zero->sliderLower() + 750 * ((zero->sliderUpper() - zero->sliderLower()) / 1000));
        QVERIFY(std::abs(zero->value() - 5e-10) < 1e-15);
        QVERIFY(spans(zero, -1e-9, 2e-9));
        // A typed exponent, and the limits as the boxes beside the slider show them.
        zero->setValue(QStringLiteral("4e-8").toDouble());
        QVERIFY(spans(zero, 2e-8, 6e-8));
        QVERIFY2(zero->displayText(zero->sliderUpper()).contains(QStringLiteral("e-")) ||
                     zero->displayText(zero->sliderUpper()).contains(QStringLiteral("10")),
                 qPrintable(zero->displayText(zero->sliderUpper())));
    }
    // A fitted coefficient in a field of the Peak profile group is as its file has it, not in plain decimals; the
    // Analysis table has its own form.
    void fittedCoefficientHasAPowerOfTenInItsField() {
        edi::Project fitted = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lamn-3t2/project");
        for (const auto& row : fitted.experiments.begin()->get()->strain_coefficients)
            if (row->label.value() == "S040") row->value.uncertainty = edi::Uncertainty::known(8.4e-10);
        ProjectViewModel project(std::move(fitted), nullptr);
        const ParameterItem* item = project.parameterNamed(QStringLiteral("pattern.microstructure_strain_coefficient.LaMnO3.S040.value"));
        QVERIFY(item != nullptr);
        QCOMPARE(item->fileSavedValue(), QStringLiteral("6.62e-9"));
        QCOMPARE(item->fileValue(), QStringLiteral("6.62×10⁻⁹"));
        QCOMPARE(item->fileSu(), QStringLiteral("8.4×10⁻¹⁰"));
    }
    // A save keeps every digit of a value whose rounding would stop the calculation, and the field shows them: here the
    // occupancy follows from S040 and is no number once S040 is rounded by its s.u.
    void fieldShowsEveryDigitThatASaveKeeps() {
        const QTemporaryDir directory;
        const std::string source = directory.filePath("source").toStdString(), saved = directory.filePath("saved").toStdString();
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lamn-3t2/project", source, std::filesystem::copy_options::recursive);
        std::ofstream(source + "/analysis/analysis.edi", std::ios::app)
            << "\nloop_\n_alias.id\n_alias.parameter_unique_name\ns040 pattern.microstructure_strain_coefficient.LaMnO3.S040.value\n"
               "occ LaMnO3.atom_site.La.occupancy\n\nloop_\n_constraint.id\n_constraint.expression\n"
               "c1 \"occ = sqrt((s040 - 1655.5)/100)\"\n";
        edi::Project fitted = edi::load_project(source);
        edi::BraggPdExperiment& experiment = *fitted.experiments.front();
        for (const auto& row : experiment.strain_coefficients) {
            if (row->label.value() != "S040") continue;
            row->value.value = 6.624e-9;
            row->value.uncertainty = edi::Uncertainty::known(8.37e-10);
            row->value.free = true;
        }
        edi::save_project(fitted, saved);
        edi::adopt_saved_project(fitted, saved);  // as the app's save: the open project takes what its files hold
        std::ifstream file(saved + "/experiments/pattern.edi");
        const std::string text((std::istreambuf_iterator<char>(file)), {});
        QVERIFY(text.find("LaMnO3 S040 6.624e-9(") != std::string::npos);
        const QString name = QStringLiteral("pattern.microstructure_strain_coefficient.LaMnO3.S040.value");
        ProjectViewModel held(std::move(fitted), nullptr);
        QVERIFY(held.parameterNamed(name) != nullptr);
        QCOMPARE(held.parameterNamed(name)->fileSavedValue(), QStringLiteral("6.624e-9"));
        ProjectViewModel opened(edi::load_project(saved), nullptr);
        QVERIFY(opened.parameterNamed(name) != nullptr);
        QCOMPARE(opened.parameterNamed(name)->fileSavedValue(), QStringLiteral("6.624e-9"));
    }
    // The size coefficients of each model, all zero: the span of each is a step its unit gives a meaning.
    void sliderMovesInASizeCoefficientsScale_data() {
        QTest::addColumn<QString>("model");
        QTest::addColumn<QString>("form");
        QTest::addColumn<double>("half");
        QTest::newRow("platelet") << QStringLiteral("uniaxial") << QStringLiteral("platelet") << 1e-4;
        QTest::newRow("needle") << QStringLiteral("uniaxial") << QStringLiteral("needle") << 1e-4;
        QTest::newRow("harmonics") << QStringLiteral("harmonic") << QString() << 1e-4;
        QTest::newRow("quadratic") << QStringLiteral("ellipsoid") << QStringLiteral("quadratic_hkl") << 1e-5;
    }
    void sliderMovesInASizeCoefficientsScale() {
        QFETCH(QString, model);
        QFETCH(QString, form);
        QFETCH(double, half);
        edi::Project held = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lamn-3t2/project");
        auto& experiment = *held.experiments[0];
        experiment.sample_broadening[0]->broad_lorentz_size.value = 0.0;
        experiment.sample_broadening[0]->broad_lorentz_size.free = false;
        edi::select_sample_broadening(experiment, *held.structures[0], "size_model", model.toStdString());
        if (model == QLatin1String("uniaxial")) {
            edi::select_sample_broadening(experiment, *held.structures[0], "size_axial_form", form.toStdString());
        } else if (model == QLatin1String("ellipsoid")) {
            // FullProf's form, which only an import sets: its labels are b11, b22 and so on.
            experiment.sample_broadening[0]->ellipsoid_basis = form.toStdString();
            for (const auto& row : experiment.size_coefficients) row->label = "b" + row->label.value().substr(1);
        }
        QVERIFY(!experiment.size_coefficients.empty());
        for (const auto& row : experiment.size_coefficients) row->value.value = 0.0;
        ProjectViewModel project(std::move(held), nullptr);
        int checked = 0;
        for (const edi::NamedSlot& slot : edi::named_slots(*project.assistantProject())) {
            if (slot.unique_name.find("microstructure_size_coefficient") == std::string::npos) continue;
            const ParameterItem* item = project.parameterNamed(QString::fromStdString(slot.unique_name));
            QVERIFY(item != nullptr);
            QVERIFY2(std::abs(item->sliderUpper() - half) < 1e-3 * half && item->sliderStep() < half / 50, slot.unique_name.c_str());
            ++checked;
        }
        QVERIFY(checked > 0);
    }
    // A constraint on a term the chosen model does not have refuses the choice also while the term is a fixed 0, and before
    // a shape or an Ellipsoid takes the size over. A platelet and a needle keep the terms, so they keep the constraint.
    void aConstraintMeetsTheTermsAsTheyAre_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("token");
        QTest::addColumn<double>("lorentz");
        QTest::addColumn<bool>("refused");
        for (const auto& [kind, token, refused] :
             {std::tuple{"size", "none", true}, std::tuple{"size", "harmonic", true}, std::tuple{"size", "shape", true},
              std::tuple{"size", "ellipsoid", true}, std::tuple{"size", "uniaxial", false}, std::tuple{"strain", "none", true},
              std::tuple{"strain", "stephens", true}})
            for (const double lorentz : {0.0, 0.03})
                QTest::newRow(qPrintable(QStringLiteral("%1 %2 %3").arg(QLatin1String(kind), QLatin1String(token)).arg(lorentz)))
                    << QString::fromLatin1(kind) << QString::fromLatin1(token) << lorentz << refused;
    }
    void aConstraintMeetsTheTermsAsTheyAre() {
        QFETCH(QString, kind);
        QFETCH(QString, token);
        QFETCH(double, lorentz);
        QFETCH(bool, refused);
        const bool size = kind == QLatin1String("size");
        edi::Project project = isotropicTerms(size);
        edi::ExperimentBase& experiment = *project.experiments[0];
        edi::SampleBroadening& row = *experiment.sample_broadening[0];
        edi::Parameter& gauss = size ? row.broad_gauss_size : row.broad_gauss_strain;
        edi::Parameter& term = size ? row.broad_lorentz_size : row.broad_lorentz_strain;
        // The constraint reads the Gaussian term, a fixed 0 beside the Lorentzian one.
        gauss.value = 0.0;
        gauss.free = false;
        term.value = lorentz;
        term.free = false;
        for (const auto& [id, name] : {std::pair<std::string, std::string>{"term", "pattern.microstructure.LaMnO3." + kind.toStdString() + "_gauss"},
                                       std::pair<std::string, std::string>{"scale", "pattern.linked_structure.LaMnO3.scale"}}) {
            const auto alias = std::make_shared<edi::ParameterAlias>();
            alias->id = id;
            alias->parameter_unique_name = name;
            project.aliases.push_back(alias);
        }
        const auto constraint = std::make_shared<edi::ParameterConstraint>();
        constraint->id = std::string("held");
        constraint->expression = std::string("scale = 9 + term");
        project.constraints.push_back(constraint);
        QString said;
        try {
            edi::select_sample_broadening(experiment, *project.structures[0], kind.toStdString() + "_model", token.toStdString(),
                                          edi::LeftTerms::SetToZero);
        } catch (const std::invalid_argument& refusal) {
            said = QString::fromUtf8(refusal.what());
        }
        const std::string& chosen = size ? row.size_model.value() : row.strain_model.value();
        QVERIFY2(said.contains(QStringLiteral("the constraint 'held' (scale = 9 + term) holds its ")) == refused, qPrintable(said));
        QCOMPARE(QString::fromStdString(chosen), refused ? QStringLiteral("isotropic") : token);
        QCOMPARE(term.value.get(), lorentz);
        const QTemporaryDir directory;
        const std::string saved = directory.filePath("saved").toStdString();
        edi::save_project(project, saved);
        QCOMPARE(edi::load_project(saved).constraints.size(), std::size_t(1));
    }
    // An alias no constraint reads would keep a project from being saved once its phase's row goes.
    void anAliasOfAPhaseLeftWithNoModelIsNamed() {
        edi::Project project = isotropicTerms(true);
        edi::ExperimentBase& experiment = *project.experiments[0];
        const auto alias = std::make_shared<edi::ParameterAlias>();
        alias->id = std::string("term");
        alias->parameter_unique_name = std::string("pattern.microstructure.LaMnO3.size_gauss");
        project.aliases.push_back(alias);
        const auto choose = [&](const char* item) {
            edi::select_sample_broadening(experiment, *project.structures[0], item, "none", edi::LeftTerms::SetToZero);
        };
        choose("size_model");  // the strain model keeps the row, and the alias its target
        QString said;
        try {
            choose("strain_model");
        } catch (const std::invalid_argument& refusal) {
            said = QString::fromUtf8(refusal.what());
        }
        QVERIFY2(said.contains(QStringLiteral("the alias 'term'")),
                 qPrintable(QStringLiteral("The refusal names the unused alias: %1").arg(said)));
        QCOMPARE(QString::fromStdString(experiment.sample_broadening[0]->strain_model.value()), QStringLiteral("stephens"));
        project.aliases.erase_at(0);
        choose("strain_model");
        QCOMPARE(QString::fromStdString(experiment.sample_broadening[0]->strain_model.value()), QStringLiteral("none"));
    }
    // A phase that left a shared group and is Isotropic again takes the group's value and Free state, with or without a save
    // between, and the phase that kept the group leads it in the fit. The other bank keeps its own numbers.
    void aPhaseReturnsToItsSharedGroup_data() {
        QTest::addColumn<bool>("size");
        QTest::addColumn<bool>("reopened");
        QTest::addColumn<int>("bank");
        for (const bool size : {true, false})
            for (const bool reopened : {false, true})
                for (const int bank : {0, 1})
                    QTest::newRow(qPrintable(QStringLiteral("%1 %2 bank %3").arg(QLatin1String(size ? "size" : "strain"), QLatin1String(reopened ? "reopened" : "open")).arg(bank)))
                        << size << reopened << bank;
    }
    void aPhaseReturnsToItsSharedGroup() {
        QFETCH(bool, size);
        QFETCH(bool, reopened);
        QFETCH(int, bank);
        const auto bankIndex = static_cast<std::size_t>(bank);
        // A fit writes its results beside the project, so it runs on a copy.
        const QTemporaryDir directory;
        const std::string source = directory.filePath("source").toStdString();
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ferrite-austenite-beer_joint/project", source, std::filesystem::copy_options::recursive);
        edi::Project project = edi::load_project(source);
        const std::string item = size ? "size_model" : "strain_model";
        const auto member = size ? &edi::SampleBroadening::broad_lorentz_size : &edi::SampleBroadening::broad_lorentz_strain;
        const auto term = [&](std::size_t at, std::size_t phase) -> edi::Parameter& {
            return (*edi::phase_row(project.experiments[at]->sample_broadening, project.structures[phase]->name)).*member;
        };
        const auto name_of = [&](const edi::Parameter& parameter) {
            for (const edi::NamedSlot& slot : edi::named_slots(project))
                if (slot.parameter == &parameter) return slot.unique_name;
            return std::string();
        };
        const auto choose = [&](const char* token) {
            edi::select_sample_broadening(*project.experiments[bankIndex], *project.structures[0], item, token, edi::LeftTerms::SetToZero);
        };
        for (const std::size_t at : {0U, 1U}) {
            for (std::size_t phase : {0U, 1U}) {
                edi::select_sample_broadening(*project.experiments[at], *project.structures[phase], item, "isotropic");
                term(at, phase).value = at == bankIndex ? 0.5 : 0.25;
                term(at, phase).free = at == bankIndex;
            }
        }
        const auto listed = std::make_shared<edi::ParametricSharedParameter>();
        listed->parameter_unique_name = name_of(term(bankIndex, 0));
        project.sequential_fit.shared.push_back(listed);
        choose("none");
        term(bankIndex, 1).value = 0.75;
        if (reopened) {
            const std::string saved = directory.filePath("saved").toStdString();
            edi::save_project(project, saved);
            project = edi::load_project(saved);
        }
        choose("isotropic");
        QCOMPARE(term(bankIndex, 0).value.get(), 0.75);
        QVERIFY(term(bankIndex, 0).free.get());
        QCOMPARE(term(bankIndex, 1).value.get(), 0.75);
        QVERIFY(term(bankIndex, 1).free.get());
        const std::vector<std::vector<std::string>> led{{name_of(term(bankIndex, 1)), name_of(term(bankIndex, 0))}};
        QVERIFY(edi::phase_ties(project) == led);
        project.minimizer_max_iterations = 1;
        (void)project.fit_joint();
        QVERIFY(term(bankIndex, 1).value.get() != 0.75);
        QCOMPARE(term(bankIndex, 0).value.get(), term(bankIndex, 1).value.get());
        for (std::size_t phase : {0U, 1U}) QCOMPARE(term(1U - bankIndex, phase).value.get(), 0.25);
        // When the last phase that uses the term leaves, no group is left to come back to, as after a save.
        choose("none");
        edi::select_sample_broadening(*project.experiments[bankIndex], *project.structures[1], item, "none", edi::LeftTerms::SetToZero);
        QVERIFY(project.sequential_fit.shared.empty());
    }
    // A size or strain model that cannot take the Isotropic terms over sets them to 0 and fixed as it is chosen; one Undo
    // brings values, uncertainties and Free boxes back, and Redo makes the change again (edi ADR-0129).
    void leavingIsotropicEmptiesItsTerms_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("token");
        QTest::addColumn<double>("lorentz");
        QTest::addColumn<bool>("isFree");
        for (const auto& [kind, token] : {std::pair{"size", "none"}, std::pair{"size", "harmonic"},
                                          std::pair{"strain", "none"}, std::pair{"strain", "stephens"}}) {
            const auto row = [&, kind = kind, token = token](const char* name) -> QTestData& {
                return QTest::newRow(qPrintable(QStringLiteral("%1 %2 %3").arg(QLatin1String(kind), QLatin1String(token), QLatin1String(name))))
                       << QString::fromLatin1(kind) << QString::fromLatin1(token);
            };
            row("free") << 0.03 << true;
            row("fixed") << 0.03 << false;
            row("negative") << -0.002 << true;
        }
    }
    void leavingIsotropicEmptiesItsTerms() {
        QFETCH(QString, kind);
        QFETCH(QString, token);
        QFETCH(double, lorentz);
        QFETCH(bool, isFree);
        const bool size = kind == QLatin1String("size");
        edi::Project held = isotropicTerms(size);
        const auto terms = [size](const edi::Project& project) {
            edi::SampleBroadening& row = *project.experiments[0]->sample_broadening[0];
            return size ? std::array{&row.broad_gauss_size, &row.broad_lorentz_size} : std::array{&row.broad_gauss_strain, &row.broad_lorentz_strain};
        };
        const auto [gauss, term] = terms(held);
        constexpr double gaussian = 0.005;
        gauss->value = gaussian;
        gauss->free = false;
        term->value = lorentz;
        term->free = isFree;
        if (isFree) term->uncertainty = edi::Uncertainty::known(0.0012);
        const edi::Uncertainty uncertainty = term->uncertainty.get();
        // The fit that gave the term its value.
        held.fit_result.result_kind = "deterministic";
        held.fit_result.scope = "single";
        held.fit_result.success = true;
        held.fit_result.exit_reason = "done";
        for (const edi::NamedSlot& slot : edi::named_slots(held)) {
            if (slot.parameter != term) continue;
            edi::FittedParameter row;
            row.unique_name = slot.unique_name;
            row.value = lorentz;
            row.uncertainty = uncertainty;
            held.fit_result.set_members({row});
        }
        ProjectViewModel project(std::move(held), nullptr);
        const edi::Project& model = *project.assistantProject();
        ExperimentViewModel* experiment = project.experimentModels().value(0);
        QVERIFY(experiment != nullptr);
        const auto chosen = [&] { return size ? experiment->sizeModel() : experiment->strainModel(); };
        const auto emptied = [&] {
            for (const edi::Parameter* each : terms(model))
                if (each->value.get() != 0.0 || each->free.get() || !each->uncertainty.get().is_none()) return false;
            return true;
        };
        QCOMPARE(chosen(), QStringLiteral("isotropic"));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QVERIFY(project.fit()->changedSinceFit().isEmpty());
        if (size) experiment->setSizeModel(token);
        else experiment->setStrainModel(token);
        QCOMPARE(experiment->lastError(), QString());
        QCOMPARE(chosen(), token);
        QVERIFY(emptied());
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        // The fit's result no longer describes the model.
        QVERIFY(!project.fit()->changedSinceFit().isEmpty());
        project.undo();
        QCOMPARE(chosen(), QStringLiteral("isotropic"));
        QCOMPARE(terms(model)[0]->value.get(), gaussian);
        QVERIFY2(!terms(model)[0]->free.get(), "Undo restores the fixed Gaussian term");
        QCOMPARE(terms(model)[1]->value.get(), lorentz);
        QCOMPARE(terms(model)[1]->free.get(), isFree);
        QVERIFY(terms(model)[1]->uncertainty.get() == uncertainty);
        QVERIFY(project.fit()->changedSinceFit().isEmpty());
        QVERIFY(!project.canUndo());
        project.redo();
        QCOMPARE(chosen(), token);
        QVERIFY(emptied());
    }
    void aSharedTermStaysSharedWithoutItsFirstPhase_data() {
        QTest::addColumn<bool>("size");
        QTest::newRow("Lorentzian size") << true;
        QTest::newRow("Lorentzian strain") << false;
    }
    void aSharedTermStaysSharedWithoutItsFirstPhase() {
        QFETCH(bool, size);
        // A fit writes its results beside the project, so it runs on a copy.
        const QTemporaryDir copy;
        const std::string source = copy.filePath("source").toStdString();
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ferrite-austenite-beer_joint/project", source, std::filesystem::copy_options::recursive);
        edi::Project project = edi::load_project(source);
        QVERIFY2(project.fitting_mode == "joint" && project.experiments.size() == 2 && project.structures.size() == 2,
                 "The shared broadening fixture has two phases and two banks in a joint fit");
        const std::string first = project.structures[0]->name, second = project.structures[1]->name;
        const std::string model = size ? "size_model" : "strain_model";
        const auto width = size ? &edi::SampleBroadening::broad_lorentz_size : &edi::SampleBroadening::broad_lorentz_strain;
        const auto term = [&](const edi::ExperimentBase& bank, const std::string& phase) -> edi::Parameter& {
            return (*edi::phase_row(bank.sample_broadening, phase)).*width;
        };
        for (auto& slot : edi::named_slots(project)) slot.parameter->free = false;
        for (std::size_t index = 0; index < project.experiments.size(); ++index) {
            auto& bank = *project.experiments[index];
            for (const auto& structure : project.structures) {
                edi::select_sample_broadening(bank, *structure, model, "isotropic");
                edi::Parameter& parameter = term(bank, structure->name);
                parameter.value = (size ? 0.5 : 0.03) * static_cast<double>(index + 1U);
                parameter.free = true;
            }
            const auto named = edi::named_slots(project);
            const auto leader = std::ranges::find_if(named, [&](const edi::NamedSlot& slot) {
                return slot.parameter == &term(bank, first);
            });
            QVERIFY2(leader != named.end(), "The first phase has a named Lorentzian term in this bank");
            const auto listed = std::make_shared<edi::ParametricSharedParameter>();
            listed->parameter_unique_name = leader->unique_name;
            project.sequential_fit.shared.push_back(listed);
        }
        QVERIFY2(edi::phase_ties(project).size() == 2, "Each bank starts with its own tie between the two phases");

        // Synthetic observations from the original shared widths give the fit a nonzero solution in each bank.
        project.calculate(edi::DueEstimates::Defer);
        std::vector<edi::PdDataBase> patterns;
        std::vector<double> surviving;
        for (const auto& bank : project.experiments) {
            if (!bank->data) QFAIL("Both banks have measured data for the joint fit");
            auto pattern = *bank->data;
            auto intensity = pattern.intensity_calc.values();
            const auto& measured = pattern.intensity_meas.get();
            QVERIFY2(intensity.size() == measured.size() && !intensity.empty(),
                     "The forward calculation produced one intensity per measured point in each bank");
            for (std::size_t point = 0; point < intensity.size(); ++point) {
                if (!std::isfinite(intensity[point])) intensity[point] = measured[point];
            }
            pattern.intensity_meas = std::move(intensity);
            patterns.push_back(std::move(pattern));

            const double before = term(*bank, second).value.get();
            edi::select_sample_broadening(*bank, *project.structures[0], model, "none", edi::LeftTerms::SetToZero);
            auto& other = term(*bank, second);
            QVERIFY2(other.value.get() == before && other.free.get(), "Choosing None preserves the surviving phase's width and Free state");
            other.value = before * 0.9;
            surviving.push_back(other.value.get());
        }
        QCOMPARE(project.sequential_fit.shared.size(), std::size_t(2));
        for (const auto& bank : project.experiments) {
            const auto named = edi::named_slots(project);
            const auto survivor = std::ranges::find_if(named, [&](const edi::NamedSlot& slot) {
                return slot.parameter == &term(*bank, second);
            });
            QVERIFY(survivor != named.end());
            QVERIFY(std::ranges::any_of(project.sequential_fit.shared, [&](const auto& shared) {
                return shared->parameter_unique_name.value() == survivor->unique_name;
            }));
        }
        QVERIFY2(edi::phase_ties(project).empty(), "The fit excludes both inactive terms from their phase ties");
        edi::equalize_phase_groups(project);
        bool restored = true;
        for (std::size_t index = 0; index < project.experiments.size(); ++index) {
            auto& bank = *project.experiments[index];
            auto& inactive = term(bank, first);
            auto& other = term(bank, second);
            QVERIFY2(inactive.value.get() == 0.0 && !inactive.free.get(),
                     "Equalization keeps the departing term at zero and fixed");
            QVERIFY2(other.value.get() == surviving[index] && other.free.get(),
                     "Equalization preserves the surviving phase's edited width and Free state");
            edi::select_sample_broadening(bank, *project.structures[0], model, "isotropic", edi::LeftTerms::SetToZero);
            const auto& returned = term(bank, first);
            const auto& survivor = term(bank, second);
            restored &= returned.value.get() == surviving[index] && returned.free.get() &&
                        survivor.value.get() == surviving[index] && survivor.free.get();
        }

        const auto result = project.fit_joint(patterns);
        QVERIFY2(result.status != edi::FitStatus::ERROR && result.status != edi::FitStatus::CANCELLED,
                 "The joint fit writes back a result after both phases rejoin");
        for (const auto& bank : project.experiments) {
            const auto& a = term(*bank, first);
            const auto& b = term(*bank, second);
            QVERIFY2(b.value.get() > 0.0 && b.free.get() && a.value.get() == b.value.get(),
                     "Fit writeback preserves a positive shared width and the survivor's Free state in each bank");
        }
        const QTemporaryDir directory;
        QVERIFY2(directory.isValid(), "The fitted project has a temporary save destination");
        const auto saved = directory.filePath("fitted").toStdString();
        edi::save_project(project, saved);
        const auto reopened = edi::load_project(saved);
        QVERIFY2(reopened.experiments.size() == project.experiments.size(), "Reopening retains both fitted banks");
        for (const auto& bank : reopened.experiments) {
            QVERIFY2(edi::phase_row(bank->sample_broadening, first) && edi::phase_row(bank->sample_broadening, second),
                     "Reopening retains the broadening model for both phases in each bank");
            const auto& a = term(*bank, first);
            const auto& b = term(*bank, second);
            QVERIFY2(b.value.get() > 0.0 && b.free.get() && a.value.get() == b.value.get(),
                     "A save and reopen preserve the shared positive width and the survivor's Free state in each bank");
        }
        QVERIFY2(restored, "Returning to Isotropic takes the surviving phase's value and Free state in each bank");
    }
    void aConstraintHoldsAnIsotropicTerm_data() {
        QTest::addColumn<bool>("size");
        QTest::addColumn<QString>("choice");
        QTest::addColumn<QString>("expression");
        QTest::addColumn<bool>("zeroGaussian");
        QTest::addColumn<bool>("refuses");
        for (const auto& [kind, model, refuses] : {
                 std::tuple{"size", "none", true}, std::tuple{"size", "harmonic", true},
                 std::tuple{"size", "shape", true}, std::tuple{"size", "ellipsoid", true},
                 std::tuple{"size", "platelet", false}, std::tuple{"size", "needle", false},
                 std::tuple{"strain", "none", true}, std::tuple{"strain", "stephens", true}}) {
            for (const auto& [direction, expression] : {std::pair{"sets", "term = 0*scale"}, std::pair{"reads", "scale = 1 + term"}}) {
                const auto label = QStringLiteral("%1 %2 %3 zero").arg(QLatin1String(kind), QLatin1String(model), QLatin1String(direction));
                QTest::newRow(qPrintable(label)) << (QString::fromLatin1(kind) == QLatin1String("size")) << QString::fromLatin1(model)
                                                 << QString::fromLatin1(expression) << true << refuses;
            }
        }
        for (const bool size : {true, false}) {
            QTest::newRow(size ? "sets the size" : "sets the strain")
                << size << QStringLiteral("none") << QStringLiteral("term = 0.5*scale") << false << true;
            QTest::newRow(size ? "reads the size" : "reads the strain")
                << size << QStringLiteral("none") << QStringLiteral("scale = 3*term") << false << true;
        }
    }
    void aConstraintHoldsAnIsotropicTerm() {
        QFETCH(bool, size);
        QFETCH(QString, choice);
        QFETCH(QString, expression);
        QFETCH(bool, zeroGaussian);
        QFETCH(bool, refuses);
        edi::Project held = isotropicTerms(size);
        const QString phase = QStringLiteral("LaMnO3");
        const QString kind = size ? QStringLiteral("size") : QStringLiteral("strain");
        const QString name = QStringLiteral("pattern.microstructure.LaMnO3.%1_%2").arg(
            kind, zeroGaussian ? QStringLiteral("gauss") : QStringLiteral("lorentz"));
        const QString scale = QStringLiteral("pattern.linked_structure.LaMnO3.scale");
        const bool setsTerm = expression.startsWith(QLatin1String("term"));
        const QString target = setsTerm ? name : scale;
        if (zeroGaussian) {
            auto& row = *held.experiments[0]->sample_broadening[0];
            edi::Parameter& gaussian = size ? row.broad_gauss_size : row.broad_gauss_strain;
            gaussian.value = 0.0;
            gaussian.free = false;
        }
        const QTemporaryDir directory;
        QVERIFY2(directory.isValid(), "The constraint project has a temporary save destination");
        const std::string folder = directory.filePath("project").toStdString();
        edi::save_project(held, folder);
        std::ofstream(folder + "/analysis/analysis.edi", std::ios::app)
            << "\nloop_\n_alias.id\n_alias.parameter_unique_name\nscale " << scale.toStdString()
            << "\nterm " << name.toStdString() << "\n\nloop_\n_constraint.id\n_constraint.expression\nheld \""
            << expression.toStdString() << "\"\n";
        ProjectViewModel project(edi::load_project(folder), nullptr);
        auto* experiment = project.experimentModels().value(0);
        const auto* term = project.parameterNamed(name);
        const auto* constrained = project.parameterNamed(target);
        QVERIFY2(experiment && term && constrained, "The aliased term and constraint target are present before the model change");
        if (zeroGaussian) {
            QVERIFY2(term->value() == 0.0 && !term->isFree(), "The constraint uses a Gaussian term that is zero and fixed");
            QVERIFY2(constrained->value() == (setsTerm ? 0.0 : 1.0), "The constraint has assigned its target before the change");
        }
        const double termValue = term->value(), targetValue = constrained->value();
        const bool termFree = term->isFree();
        const QString item = kind + QStringLiteral("_model");
        const QString model = refuses ? choice : QStringLiteral("uniaxial");
        const QString said = experiment->selectMicrostructure(phase, item, model);
        if (refuses) {
            const QString expected = QStringLiteral("the constraint 'held' (%1) holds its ").arg(expression);
            QVERIFY2(said.contains(QStringLiteral("Structure 'LaMnO3'")),
                     qPrintable(QStringLiteral("The refusal names the structure with its capitalization: %1").arg(said)));
            QVERIFY2(said.contains(expected), qPrintable(QStringLiteral("The refusal names the constraint: %1").arg(said)));
            QVERIFY2((size ? experiment->sizeModel() : experiment->strainModel()) == QStringLiteral("isotropic"),
                     "A refused model change leaves Isotropic selected");
            QVERIFY2(!project.canUndo(), "A refused model change does not add an undo step");
        } else {
            QVERIFY2(said.isEmpty(), qPrintable(QStringLiteral("Uniaxial accepts the constrained Isotropic term: %1").arg(said)));
            const auto formError = experiment->selectMicrostructure(phase, QStringLiteral("size_axial_form"), choice);
            QVERIFY2(formError.isEmpty(), qPrintable(QStringLiteral("The axial form accepts the constraint: %1").arg(formError)));
            const auto& row = *project.assistantProject()->experiments[0]->sample_broadening[0];
            QVERIFY2(row.size_model.value() == "uniaxial" && row.axial_form.value() == choice.toStdString(),
                     "The chosen platelet or needle is actually selected");
        }
        term = project.parameterNamed(name);
        constrained = project.parameterNamed(target);
        QVERIFY2(term && constrained, "The model edit leaves the constrained term and target present");
        QVERIFY2(term->value() == termValue && term->isFree() == termFree && constrained->value() == targetValue,
                 "The constrained parameter keeps its value, and the term keeps its value and Free state");
    }
    void aConstrainedPhaseCannotRejoinSharedSize() {
        auto project = isotropicTerms(true);
        auto& bank = project.experiment();
        auto& returning = *project.structures[0];
        linkAdditionalPhase(project, bank, "peer_one");
        linkAdditionalPhase(project, bank, "peer_two");
        for (const auto& structure : project.structures) {
            edi::select_sample_broadening(bank, *structure, "size_model", "isotropic");
            auto& width = edi::phase_row(bank.sample_broadening, structure->name)->broad_lorentz_size;
            width.value = 0.03;
            width.free = true;
        }
        edi::ParametricSharedParameter shared;
        shared.parameter_unique_name = sizeTermName(bank, "peer_one", "lorentz");
        project.sequential_fit.shared.push_back(shared);
        edi::ParameterAlias alias;
        alias.id = "width";
        alias.parameter_unique_name = sizeTermName(bank, returning.name.value(), "lorentz");
        project.aliases.push_back(alias);
        edi::ParameterConstraint constraint;
        constraint.id = "hold_width";
        constraint.expression = "width = 0";
        constraint.enabled = false;
        project.constraints.push_back(constraint);
        edi::select_sample_broadening(bank, returning, "size_model", "none", edi::LeftTerms::SetToZero);
        edi::Edit::constraint_enabled(project, *project.constraints[0], true)();
        const auto ties = edi::phase_ties(project);
        QVERIFY2(ties.size() == 1 && ties.front().size() == 2,
                 "The two phases that still use Isotropic share the size after the constraint is enabled");

        const auto edit = edi::Edit::size_model(bank, returning, "isotropic");
        const auto footprint = edi::Footprint::document();
        const auto before = edi::capture(project, footprint);
        QString said;
        try {
            edit();
        } catch (const std::invalid_argument& refusal) {
            said = QString::fromUtf8(refusal.what());
        }
        QVERIFY2(said.contains(QStringLiteral("'hold_width'")),
                 qPrintable(QStringLiteral("The refusal names the enabled constraint: %1").arg(said)));
        QVERIFY2(edi::changed_slots(before, edi::capture(project, footprint)).empty(),
                 "Refusing to rejoin leaves the whole project unchanged");
        QVERIFY2(edi::phase_ties(project) == ties, "Refusing to rejoin preserves the two surviving members' tie");

        edi::Edit::constraint_enabled(project, *project.constraints[0], false)();
        edit();
        const auto joined = edi::phase_ties(project);
        const auto& row = *edi::phase_row(bank.sample_broadening, returning.name);
        QVERIFY2(row.size_model == "isotropic" && row.broad_lorentz_size.value.get() == 0.03 &&
                     row.broad_lorentz_size.free.get() && joined.size() == 1 && joined.front().size() == 3,
                 "With the constraint disabled the phase rejoins and takes its group's width and Free state");
    }
    void removingTheLastIsotropicPhaseEndsItsGroup_data() {
        QTest::addColumn<bool>("removeStructure");
        QTest::addColumn<bool>("withAlias");
        QTest::newRow("remove structure") << true << false;
        QTest::newRow("unlink from experiment") << false << false;
        QTest::newRow("remove structure with alias") << true << true;
        QTest::newRow("unlink from experiment with alias") << false << true;
    }
    void removingTheLastIsotropicPhaseEndsItsGroup() {
        QFETCH(bool, removeStructure);
        QFETCH(bool, withAlias);
        auto project = isotropicTerms(true);
        auto& bank = project.experiment();
        auto& last = *project.structures[0];
        linkAdditionalPhase(project, bank, "peer_one");
        linkAdditionalPhase(project, bank, "peer_two");
        for (const auto& structure : project.structures) {
            edi::select_sample_broadening(bank, *structure, "size_model", "isotropic");
            edi::phase_row(bank.sample_broadening, structure->name)->broad_lorentz_size.value = 0.03;
        }
        const auto target = sizeTermName(bank, last.name.value(), "lorentz");
        edi::ParametricSharedParameter shared;
        shared.parameter_unique_name = target;
        project.sequential_fit.shared.push_back(shared);
        const auto ties = edi::phase_ties(project);
        QVERIFY2(ties.size() == 1 && ties.front().size() == 3, "All three phases initially share a size term");
        for (std::size_t index : {1U, 2U}) {
            auto& peer = *project.structures[index];
            edi::select_sample_broadening(bank, peer, "strain_model", "none", edi::LeftTerms::SetToZero);
            edi::select_sample_broadening(bank, peer, "size_model", "none", edi::LeftTerms::SetToZero);
        }
        QVERIFY2(project.sequential_fit.shared.size() == 1 && edi::phase_ties(project).empty(),
                 "The group's last user holds the declaration while two phases without models stay linked");

        const edi::Edit remove = [&] {
            if (removeStructure) return edi::Edit::remove_structure(project, 0);
            return edi::Edit::remove_phase(project, bank, 0);
        }();
        if (withAlias) {
            edi::ParameterAlias alias;
            alias.id = "last_width";
            alias.parameter_unique_name = target;
            project.aliases.push_back(alias);
            if (removeStructure) {
                remove();
                QVERIFY2(project.aliases.empty(), "The alias of the structure's width goes with the structure");
                QVERIFY2(bank.linked_structures.size() == 2 && project.structures.size() == 2,
                         "The structure goes with its link, and the two others stay");
                QVERIFY2(project.sequential_fit.shared.empty() && edi::phase_ties(project).empty(),
                         "Its shared group ends with it");
                return;
            }
            const auto footprint = edi::Footprint::document();
            const auto before = edi::capture(project, footprint);
            QString said;
            try {
                remove();
            } catch (const std::invalid_argument& refusal) {
                said = QString::fromUtf8(refusal.what());
            }
            QVERIFY2(said.contains(QStringLiteral("'last_width'")),
                     qPrintable(QStringLiteral("Removal names the unused alias that would lose its target: %1").arg(said)));
            QVERIFY2(edi::changed_slots(before, edi::capture(project, footprint)).empty(),
                     "Refusing removal preserves the links, broadening rows and relations");
            return;
        }
        remove();
        QVERIFY2(bank.linked_structures.size() == 2 && project.structures.size() == (removeStructure ? 2U : 3U),
                 "Without an alias the requested structure or link goes");
        QVERIFY2(project.sequential_fit.shared.empty() && edi::phase_ties(project).empty(),
                 "A successful removal ends the group when neither linked phase uses its term");
    }
    // Giving the last user's link another structure takes the phase away as unlinking it does.
    void replacingTheLastIsotropicPhaseEndsItsGroup() {
        auto project = isotropicTerms(true);
        auto& bank = project.experiment();
        const std::string last = project.structures[0]->name.value();
        linkAdditionalPhase(project, bank, "peer_one");
        linkAdditionalPhase(project, bank, "peer_two");
        edi::Structure offered = *project.structures[0];
        offered.name = "offered";
        project.structures.push_back(offered);
        for (std::size_t index : {1U, 2U})
            edi::select_sample_broadening(bank, *project.structures[index], "size_model", "none", edi::LeftTerms::SetToZero);
        edi::ParametricSharedParameter shared;
        shared.parameter_unique_name = sizeTermName(bank, last, "lorentz");
        project.sequential_fit.shared.push_back(shared);
        edi::ParameterAlias alias;
        alias.id = "last_width";
        alias.parameter_unique_name = shared.parameter_unique_name.value();
        project.aliases.push_back(alias);
        const auto replace = edi::Edit::retarget_phase(project, bank, *bank.linked_structures[0], "offered");
        const auto footprint = edi::Footprint::document();
        const auto before = edi::capture(project, footprint);
        QString said;
        try {
            replace();
        } catch (const std::invalid_argument& refusal) {
            said = QString::fromUtf8(refusal.what());
        }
        QVERIFY2(said.contains(QStringLiteral("the alias 'last_width'")), qPrintable(said));
        QVERIFY(edi::changed_slots(before, edi::capture(project, footprint)).empty());
        project.aliases.erase_at(0);
        replace();
        QCOMPARE(QString::fromStdString(bank.linked_structures[0]->structure_id.value()), QStringLiteral("offered"));
        QVERIFY(project.sequential_fit.shared.empty());
        const QTemporaryDir directory;
        const std::string saved = directory.path().toStdString() + "/project";
        edi::save_project(project, saved);
        const edi::Project opened = edi::load_project(saved);
        QCOMPARE(opened.experiments[0]->linked_structures.size(), std::size_t(3));
        QVERIFY(opened.sequential_fit.shared.empty());
    }
    void aDoubletChecksOnlySizeTermsItCarries_data() {
        QTest::addColumn<bool>("shareGaussian");
        QTest::addColumn<bool>("shareLorentzian");
        QTest::newRow("neither shared") << false << false;
        QTest::newRow("only Gaussian shared") << true << false;
        QTest::newRow("only Lorentzian shared") << false << true;
        QTest::newRow("both shared") << true << true;
    }
    void aDoubletChecksOnlySizeTermsItCarries() {
        QFETCH(bool, shareGaussian);
        QFETCH(bool, shareLorentzian);
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_lif_single/project");
        auto& bank = project.experiment();
        auto& returning = *project.structures[0];
        edi::select_sample_broadening(bank, returning, "size_model", "none", edi::LeftTerms::SetToZero);
        edi::select_sample_broadening(bank, returning, "size_model", "shape");
        auto& shape = *edi::phase_row(bank.microstructure_shape, returning.name);
        shape.length_1.value = 100.0;
        shape.length_2.value = 100.0;
        shape.length_3.value = 100.0;
        shape.size_tau.value = 1.0;
        linkAdditionalPhase(project, bank, "peer");
        edi::select_sample_broadening(bank, *project.structures[1], "size_model", "isotropic");
        auto& peer = *edi::phase_row(bank.sample_broadening, "peer");
        peer.broad_gauss_size.value = 0.02;
        peer.broad_gauss_size.free = false;
        peer.broad_lorentz_size.value = 0.03;
        peer.broad_lorentz_size.free = true;
        for (const auto& [share, term] : {std::pair{shareGaussian, "gauss"}, std::pair{shareLorentzian, "lorentz"}}) {
            if (!share) continue;
            edi::ParametricSharedParameter shared;
            shared.parameter_unique_name = sizeTermName(bank, "peer", term);
            project.sequential_fit.shared.push_back(shared);
        }

        const auto footprint = edi::Footprint::document();
        const auto before = edi::capture(project, footprint);
        QString said;
        try {
            edi::Edit::size_model(bank, returning, "isotropic")();
        } catch (const std::invalid_argument& refusal) {
            said = QString::fromUtf8(refusal.what());
        }
        if (!shareGaussian || !shareLorentzian) {
            QVERIFY2(said.contains(QStringLiteral("both lines of the doublet")),
                     qPrintable(QStringLiteral("A carry that cannot preserve a term on both lines refuses: %1").arg(said)));
            QVERIFY2(edi::changed_slots(before, edi::capture(project, footprint)).empty(),
                     "A refused carry preserves the shape and the shared declarations");
            return;
        }
        QVERIFY2(said.isEmpty(), qPrintable(QStringLiteral("The group supplies both terms without a carry: %1").arg(said)));
        const auto& size = *edi::phase_row(bank.sample_broadening, returning.name);
        QVERIFY2(size.size_model == "isotropic" && size.broad_gauss_size.value.get() == 0.02 &&
                     !size.broad_gauss_size.free.get() && size.broad_lorentz_size.value.get() == 0.03 &&
                     size.broad_lorentz_size.free.get(),
                 "The returning phase takes both shared widths and their separate Free states");
        QVERIFY2(edi::phase_ties(project).size() == 2, "Both of the returning phase's terms join their groups");
    }
    // An open's warning about a value in one file leaves Messages once a Text-tab edit of that file corrects it; a refused
    // edit changes nothing there, and Undo of the correction brings the warning back.
    void textEditSettlesTheOpensWarning() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QDir source(QString::fromUtf8(EDI_SOURCE_DIR) + "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        for (const QString& folder : {QStringLiteral("."), QStringLiteral("analysis"), QStringLiteral("structures"),
                                     QStringLiteral("experiments")}) {
            QVERIFY(QDir(dir.path()).mkpath(folder));
            for (const QString& name : QDir(source.filePath(folder)).entryList({QStringLiteral("*.edi")}, QDir::Files))
                QVERIFY(QFile::copy(source.filePath(folder + "/" + name), dir.filePath(folder + "/" + name)));
        }
        const QString relative = QStringLiteral("structures/lbco.edi");
        QFile structure(dir.filePath(relative));
        QVERIFY(structure.open(QIODevice::ReadOnly));
        const QString good = QString::fromUtf8(structure.readAll());
        structure.close();
        const QString row = QStringLiteral("Co Co 0.5 0.5 0.5 b 1 0.5() Biso");
        QVERIFY(good.contains(row));
        QString bad = good;
        bad.replace(row, QStringLiteral("Co Co 0.5 0.5 0.5 b 1 -0.5() Biso"));
        QVERIFY(structure.open(QIODevice::WriteOnly | QIODevice::Truncate));
        structure.write(bad.toUtf8());
        structure.close();
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(dir.path())));
        ProjectViewModel& project = *session.project();
        WarningListModel& messages = *session.loadWarnings();
        const QString opened = WarningListModel::fileKey(QStringLiteral("load-file:"), relative, {});
        QCOMPARE(messages.keys(opened).size(), 1);
        // A refused edit (an unknown category) leaves the warning.
        QVERIFY(!project.applyText(relative, good + QStringLiteral("\n_no_such_category.item 1\n")).isEmpty());
        QCOMPARE(messages.keys(opened).size(), 1);
        QVERIFY2(project.applyText(relative, good).isEmpty(), "the corrected text applies");
        QVERIFY(messages.keys(opened).isEmpty());
        QVERIFY(messages.keys(QStringLiteral("text-apply:")).isEmpty());
        project.undo();
        QCOMPARE(messages.keys(WarningListModel::fileKey(QStringLiteral("text-apply:"), relative, {})).size(), 1);
    }
    // After its last iteration a fit calculates its fitted model once, on the trial copy it proves; the project's own
    // publication takes that result instead of calculating the same model again.
    void fitCalculatesItsFittedModelOnce() {
        QTemporaryDir dir;
        QVERIFY(!lbcoCopy(dir).isEmpty());
        edi::Project project = edi::load_project(dir.filePath(QStringLiteral("project.edi")).toStdString());
        project.minimizer_max_iterations = 1;
        long long at_last_iteration = -1;
        const edi::FitResultBase result = project.fit(
            [&at_last_iteration](const edi::IterationRecord&) { at_last_iteration = edi::engine_calculations().load(); });
        QCOMPARE(result.iterations, 1);
        QVERIFY(at_last_iteration >= 0);
        QCOMPARE(edi::engine_calculations().load() - at_last_iteration, 1LL);
        QVERIFY(project.experiment().computed_current());
    }

    void fitFinishingKeepsTheRightResult_data() {
        QTest::addColumn<bool>("joint");
        QTest::addColumn<QString>("action");
        QTest::newRow("stop-single") << false << QStringLiteral("stop");
        QTest::newRow("stop-joint") << true << QStringLiteral("stop");
        QTest::newRow("stop-one-bank") << false << QStringLiteral("stop-bank");
        QTest::newRow("stop-one-bank-outdated") << false << QStringLiteral("stop-bank-outdated");
        QTest::newRow("stop-one-bank-without-record") << false << QStringLiteral("stop-bank-without-record");
        QTest::newRow("stop-one-bank-twice") << false << QStringLiteral("stop-bank-twice");
        QTest::newRow("stop-one-bank-and-close") << false << QStringLiteral("stop-bank-close");
        QTest::newRow("stop-second-independent") << false << QStringLiteral("stop-independent");
        QTest::newRow("stop-auto") << false << QStringLiteral("auto");
        QTest::newRow("close") << false << QStringLiteral("close");
        QTest::newRow("finish-single") << false << QStringLiteral("finish");
        QTest::newRow("finish-joint") << true << QStringLiteral("finish");
    }

    void fitFinishingKeepsTheRightResult() {
        QFETCH(bool, joint);
        QFETCH(QString, action);
        const bool automatic = action == QLatin1String("auto");
        const bool closing = action == QLatin1String("close");
        const bool stopping = action == QLatin1String("stop");
        const bool independent = action == QLatin1String("stop-independent");
        const bool bank_stop = action.startsWith(QLatin1String("stop-bank")) || independent;
        const bool without_record = action == QLatin1String("stop-bank-without-record");
        const bool stop_then_close = action == QLatin1String("stop-bank-close");
        const bool outdated = bank_stop && action != QLatin1String("stop-bank") && !without_record;
        const bool check_restored_results = automatic || (bank_stop && !stop_then_close);
        const bool several_banks = joint || bank_stop;
        QTemporaryDir source, output;
        QVERIFY(source.isValid() && output.isValid());
        const QString example = independent ? QStringLiteral("pd-xray-cwl_ceo2-round-robin")
                                : several_banks ? QStringLiteral("pd-neut-tof_ferrite-austenite-beer_joint")
                                                : QStringLiteral("pd-neut-cwl_lbco-hrpt");
        QVERIFY(!exampleCopy(source, example).isEmpty());
        const auto scales = [](const edi::Project& model) {
            std::vector<double> values;
            for (const auto& bank : model.experiments) values.push_back(bank->linked_structures[0]->scale.value.get());
            return values;
        };
        auto authored = edi::load_project(source.path().toStdString());
        QCOMPARE(authored.experiments.size(), several_banks ? std::size_t{2} : std::size_t{1});
        authored.minimizer_type = "crysta";
        if (independent) {
            // The standard is shipped as Le Bail. Both banks here need their own fittable Rietveld scale.
            for (const auto& structure : authored.structures) edi::select_calc_method(authored, *structure, "rietveld");
            authored.fitting_mode = "joint";
        }
        for (auto& slot : edi::named_slots(authored)) slot.parameter->free = false;
        for (const auto& bank : authored.experiments) {
            auto& scale = bank->linked_structures[0]->scale;
            scale.value = 1.2 * scale.value.get();
            scale.free = true;
        }
        std::optional<double> fitted_chi_square;
        if (automatic || closing || (bank_stop && !without_record)) {
            const auto prior = bank_stop ? authored.fit_joint() : authored.fit();
            QVERIFY2(prior.status != edi::FitStatus::ERROR && edi::recorded_fit(authored).held(),
                     "The fixture starts with a real older fit to preserve");
            QVERIFY(std::isfinite(prior.reduced_chi_square));
            fitted_chi_square = prior.reduced_chi_square;
        }
        if (bank_stop) {
            authored.fitting_mode = independent ? "independent" : "single";
            if (outdated) {
                auto& target_scale = authored.experiments[independent ? 0 : 1]->linked_structures[0]->scale;
                target_scale.value = 1.2 * target_scale.value.get();
            }
        }
        if (automatic) authored.experiment().linked_structures[0]->scale.free = false;
        edi::save_project(authored, source.path().toStdString());

        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QQmlComponent component(&engine);
        component.loadFromModule("edi.app", "Main");
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* view = qobject_cast<QQuickWindow*>(window.data());
        QVERIFY(view);
        view->resize(1440, 900);
        view->show();
        QVERIFY2(session->openProject(QUrl::fromLocalFile(source.path())), qPrintable(session->lastError()));
        auto& project = *session->project();
        auto* fit = project.fit();
        const auto ready = [](const ProjectViewModel& model) {
            return !model.calculating() && model.readyForEdit() && !model.fit()->running();
        };
        QTRY_VERIFY_WITH_TIMEOUT(ready(project), 60000);
        QCOMPARE(project.analysis()->fittingMode(), QString::fromStdString(authored.fitting_mode));
        const auto item = [view](const char* name) { return view->findChild<QQuickItem*>(QString::fromLatin1(name)); };
        const auto clickable = [view](QQuickItem* control) {
            return control && control->isVisible() && control->isEnabled() && control->width() > 0 && control->height() > 0 &&
                   QRectF(QPointF(), QSizeF(view->size())).contains(control->mapToScene(control->boundingRect().center()));
        };
        const auto click = [view](QQuickItem* control) {
            QTest::mouseClick(view, Qt::LeftButton, {}, control->mapToScene(control->boundingRect().center()).toPoint());
        };
        QTRY_VERIFY_WITH_TIMEOUT(clickable(item("appBar.tab.analysis")), 30000);
        click(item("appBar.tab.analysis"));
        QTRY_VERIFY_WITH_TIMEOUT(clickable(item("statusBar.fit.button")), 30000);

        auto* outcome = item("statusBar.fit.outcome");
        const auto click_outcome = [&] {
            const auto children = outcome->findChildren<QObject*>();
            const auto tip = std::ranges::find_if(children, [](const QObject* child) { return child->inherits("QQuickToolTip"); });
            if (tip == children.end()) return false;
            QTest::mouseMove(view, QPoint(1, 1));
            return QTest::qWaitFor([&] { return !(*tip)->property("visible").toBool(); }, 10000) &&
                   test::click_status_when_still(*view, outcome);
        };
        const auto results_dialogs = view->findChildren<QObject*>(QRegularExpression(QStringLiteral(R"(^(statusBar\.fitResults|fit\.results)$)")));
        const auto visible_results = [&results_dialogs] {
            QList<QObject*> visible;
            for (auto* dialog : results_dialogs)
                if (dialog->property("visible").toBool()) visible.append(dialog);
            return visible;
        };
        const auto results_table_is_shown = [&](const QObject& dialog, qsizetype count) {
            const auto* table = test::visible_result_item(dialog, QStringLiteral("fit.results.list"));
            return table && table->property("count").toInt() == count;
        };
        const auto snapshot_rows = [](const RowTableModel& model) {
            QList<QVariantList> rows;
            auto roles = model.roleNames().keys();
            std::ranges::sort(roles);
            for (int row = 0; row < model.count(); ++row) {
                QVariantList cells;
                for (const int role : roles) cells.append(model.data(model.index(row, 0), role));
                rows.append(std::move(cells));
            }
            return rows;
        };
        const QQuickItem* status_chi = nullptr;
        bool outcome_was_visible = false;
        QString outcome_before, meaning_before;
        // ADR-0152 §5: Outdated still shows the fit's own number, including after Save recalculates the model.
        const QString chi_before = fitted_chi_square
            ? QString::fromStdString(edi::shown_text("fit_result.reduced_chi_square", *fitted_chi_square)) : QString();
        const QString elapsed_before = fit->elapsed();
        QList<QVariantList> result_rows_before, agreement_rows_before;
        bool outdated_before = false;
        if (check_restored_results) {
            QVERIFY(outcome && !results_dialogs.isEmpty());
            status_chi = test::status_chi_readout(*view);
            QVERIFY2(status_chi, "The status bar has a chi-square readout");
            outcome_was_visible = outcome->isVisible();
            QCOMPARE(outcome_was_visible, !without_record);
            QCOMPARE(status_chi->isVisible(), outcome_was_visible);
            QCOMPARE(elapsed_before.isEmpty(), without_record);
            outcome_before = outcome->property("valueText").toString();
            meaning_before = outcome->property("meaning").toString();
            if (outcome_was_visible) {
                QVERIFY(fitted_chi_square);
                QCOMPARE(status_chi->property("text").toString(), chi_before);
                QCOMPARE(outcome_before == QStringLiteral("Outdated"), outdated);
                QVERIFY2(click_outcome(), "The earlier outcome settles and can be clicked after its tooltip closes");
                QTRY_VERIFY2_WITH_TIMEOUT(!visible_results().isEmpty(), "No Fit Results dialog opened before Fit", 10000);
                QVERIFY2(visible_results().size() == 1, "More than one Fit Results dialog opened before Fit");
                auto* results_dialog = visible_results().constFirst();
                QTRY_VERIFY_WITH_TIMEOUT(results_dialog->property("opened").toBool(), 10000);
                auto* shown = results_dialog->property("results").value<FitResultListModel*>();
                QVERIFY2(shown && shown->count() > 0, "The earlier result opens with rows before pressing Fit");
                result_rows_before = snapshot_rows(*shown);
                agreement_rows_before = snapshot_rows(*shown->agreement());
                QTRY_VERIFY_WITH_TIMEOUT(results_table_is_shown(*results_dialog, result_rows_before.size()), 10000);
                const QQuickItem* chi_cell = nullptr;
                const auto find_chi_cell = [&] {
                    chi_cell = test::result_chi_cell(*results_dialog, result_rows_before.size());
                    return chi_cell != nullptr;
                };
                QTRY_VERIFY2_WITH_TIMEOUT(
                    find_chi_cell(), "Fit Results shows the earlier chi-square before Fit", 10000);
                QCOMPARE(chi_cell->property("text").toString(), chi_before);
                QCOMPARE(visible_results().size(), 1);
                outdated_before = results_dialog->property("outdated").toBool();
                QCOMPARE(outdated_before, outdated);
                QVERIFY(QMetaObject::invokeMethod(results_dialog, "close"));
                QTRY_VERIFY_WITH_TIMEOUT(visible_results().isEmpty(), 10000);
            } else {
                QCOMPARE(fit->results()->count(), 0);
            }
        }
        const auto check_result_view = [&] {
            QVERIFY2(visible_results().isEmpty(), "Fit Results stays closed until the outcome is clicked");
            QCOMPARE(outcome->isVisible(), outcome_was_visible);
            QCOMPARE(status_chi->isVisible(), outcome_was_visible);
            QCOMPARE(status_chi->property("text").toString(), chi_before);
            QCOMPARE(fit->elapsed(), elapsed_before);
            if (!outcome_was_visible) {
                QVERIFY(fit->outcome().isEmpty());
                QVERIFY(!outcome->property("clickable").toBool());
                QCOMPARE(fit->results()->count(), 0);
                QCOMPARE(fit->results()->agreement()->count(), 0);
                return;
            }
            QCOMPARE(outcome->property("valueText").toString(), outcome_before);
            QCOMPARE(outcome->property("meaning").toString(), meaning_before);
            QVERIFY2(!outcome->property("meaning").toString().startsWith(QStringLiteral("Stop fitting was pressed")),
                     "The status bar must not say it kept the stopped fit");
            QVERIFY2(click_outcome(), "The earlier outcome still opens Fit Results after its tooltip closes");
            QTRY_VERIFY2_WITH_TIMEOUT(!visible_results().isEmpty(), "No Fit Results dialog reopened", 10000);
            QVERIFY2(visible_results().size() == 1, "More than one Fit Results dialog reopened");
            auto* results_dialog = visible_results().constFirst();
            QTRY_VERIFY_WITH_TIMEOUT(results_dialog->property("opened").toBool(), 10000);
            auto* shown = results_dialog->property("results").value<FitResultListModel*>();
            QVERIFY(shown);
            QCOMPARE(snapshot_rows(*shown), result_rows_before);
            QCOMPARE(snapshot_rows(*shown->agreement()), agreement_rows_before);
            QTRY_VERIFY_WITH_TIMEOUT(results_table_is_shown(*results_dialog, result_rows_before.size()), 10000);
            const QQuickItem* chi_cell = nullptr;
            const auto find_chi_cell = [&] {
                chi_cell = test::result_chi_cell(*results_dialog, result_rows_before.size());
                return chi_cell != nullptr;
            };
            QTRY_VERIFY2_WITH_TIMEOUT(find_chi_cell(),
                                      "Fit Results still shows the earlier chi-square", 10000);
            QCOMPARE(chi_cell->property("text").toString(), status_chi->property("text").toString());
            QCOMPARE(chi_cell->property("text").toString(), chi_before);
            QCOMPARE(visible_results().size(), 1);
            QCOMPARE(results_dialog->property("outdated").toBool(), outdated_before);
            QVERIFY(QMetaObject::invokeMethod(results_dialog, "close"));
            QTRY_VERIFY_WITH_TIMEOUT(visible_results().isEmpty(), 10000);
        };

        if (bank_stop) {
            project.setTitle(project.title() + QStringLiteral(" (Stop during Single)"));
            QTRY_VERIFY_WITH_TIMEOUT(ready(project) && project.modified() && project.canUndo(), 30000);
            QVERIFY2(session->save(), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(ready(project) && !project.saving() && !project.modified(), 60000);
            QVERIFY2(project.canUndo() && project.newestStep() != 0,
                     "A saved edit gives the stopped fit an undo position to preserve");
            if (!independent) {
                project.setCurrentExperimentIndex(1);
                QCOMPARE(project.currentExperimentIndex(), 1);
                QCOMPARE(project.project().single_fit_experiment, project.project().experiments[1]->name.value());
            }
            if (check_restored_results) {
                check_result_view();
                if (QTest::currentTestFailed()) return;
            }
        }

        const auto prior = edi::recorded_fit(project.project());
        const auto start_values = scales(project.project());
        const auto start_files = edi::project_edi_files(project.project());
        const auto analysis_bytes = [](const QString& directory) {
            QFile file(QDir(directory).filePath(QStringLiteral("analysis/analysis.edi")));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
        };
        const auto before = analysis_bytes(source.path());
        QVERIFY(!before.isEmpty());
        const auto result_files = [&source] {
            QList<QByteArray> records;
            for (const char* path : {"analysis/results.csv", "analysis/results_experiments.csv"}) {
                QFile file(source.filePath(QString::fromLatin1(path)));
                records.append(file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{});
            }
            return records;
        };
        const auto saved_results = bank_stop ? result_files() : QList<QByteArray>{};
        if (bank_stop)
            QVERIFY2(std::ranges::all_of(saved_results, [without_record](const QByteArray& file) {
                return file.isEmpty() == without_record;
            }), "The fixture has both saved results files when it has an earlier fit");
        auto expected = project.project();
        if (!automatic && !closing && !bank_stop) {
            // ADR-0020 §9: the app and direct fit adopt the same computation. A late Stop keeps its last iterate.
            const auto result = joint ? expected.fit_joint() : expected.fit();
            QVERIFY2(result.status != edi::FitStatus::ERROR && result.status != edi::FitStatus::CANCELLED,
                     "The direct fit must yield a result without Stop");
        }
        const auto expected_values = scales(expected);
        if (!automatic && !closing && !bank_stop) {
            for (std::size_t i = 0; i < start_values.size(); ++i)
                QVERIFY2(std::abs(expected_values[i] - start_values[i]) > 1e-8, "Each bank's fit moves its scale");
        }
        const auto expected_record = edi::recorded_fit(expected);
        const auto gate = std::make_shared<WidthCheckGate>();
        int first_iterations = 0, expected_first_iterations = 0;
        bool another_bank_iterated = false;
        std::set<std::string> first_bank_paths;
        std::optional<edi::FitStatus> independent_status;
        if (independent) {
            // ADR-0081 §2: nothing is published until all independent fits finish. Measure the first bank's solver
            // checkpoints separately to hold the second bank at its first checkpoint, through the real owner worker.
            auto first = edi::snapshot_for_work(project.project()).project;
            first.fitting_mode = "single";
            first.single_fit_experiment = first.experiments[0]->name.value();
            first.path.clear();
            first.scan_data_root.clear();
            int first_polls = 0;
            const edi::ScopedCores budget(edi::cores_budget_for_mode("independent"));
            const auto first_end = first.fit([&](const edi::IterationRecord& record) {
                ++expected_first_iterations;
                for (const auto& [path, value] : record.values) first_bank_paths.insert(path);
            }, {}, [&] {
                ++first_polls;
                return false;
            });
            QVERIFY2(first_end.status != edi::FitStatus::ERROR && first_end.status != edi::FitStatus::CANCELLED &&
                         first_polls > 0 && expected_first_iterations > 0 && !first_bank_paths.empty(),
                     "The first bank finishes and supplies a checkpoint boundary for the second fit");
            edi::FitJob::Hooks hooks;
            hooks.started = [fit](const auto& preamble) { fit->started(preamble); };
            hooks.iterated = [&](const edi::IterationRecord& record) {
                ++first_iterations;
                for (const auto& [path, value] : record.values)
                    another_bank_iterated = another_bank_iterated || !first_bank_paths.contains(path);
                fit->iterated(record);
            };
            hooks.finished = [&](const edi::FitReport& report) {
                independent_status = report.status;
                fit->ended(report);
            };
            fit->job_ = std::make_unique<edi::FitJob>(*project.assistantProject(), *project.worker_, std::move(hooks),
                                                    edi::FitJob::Seams{[gate, first_polls](int poll) {
                if (poll == first_polls + 1) gate->hold(edi::work::CancelToken{}, false);
            }});
        } else {
            QVERIFY2(holdWidthCheck(*fit->job_, gate, closing), "FitJob needs a worker seam around the actual width check");
        }
        const auto release_on_failure = qScopeGuard([gate] { gate->release = true; });
        QSignalSpy finished(fit, &FitViewModel::finished);
        QSignalSpy showed_results(fit, &FitViewModel::automaticResultsRequested);
        QSignalSpy fit_refused(fit, &FitViewModel::refused);
        QSignalSpy edit_refused(&project, &ProjectViewModel::refused);
        bool modified_during_fit = false;
        const auto modified_watch = connect(&project, &ProjectViewModel::modifiedChanged, &project, [&] {
            modified_during_fit = modified_during_fit || project.modified();
        });
        const auto stop_watching = qScopeGuard([&] { disconnect(modified_watch); });
        const auto capture_document = [&project] {
            return edi::capture(*project.assistantProject(), edi::Footprint::document());
        };
        std::optional<edi::Capture> bank_start;
        std::vector<edi::PatternSource> plotted;
        std::vector<edi::PatternSource> calculated;
        std::vector<edi::PatternSource::Column> reflection_f2;
        std::vector<edi::FitReading> bank_records;
        QList<int> reflection_rows;
        const auto undo_position = project.history_.revision();
        const auto undo_step = project.newestStep();
        const auto undo_count = project.history_.undo_steps().size();
        const auto redo_count = project.history_.redo_steps().size();
        const auto undo_label = project.undoLabel();
        const auto last_error = project.lastError();
        if (bank_stop) {
            bank_start = capture_document();
            for (std::size_t i = 0; i < project.project().experiments.size(); ++i) {
                const auto& bank = *project.project().experiments[i];
                const auto& scale = bank.linked_structures[0]->scale;
                if (!without_record)
                    QVERIFY2(scale.start_value.get() && scale.uncertainty.get().is_known(),
                             "Every bank's earlier result has a known scale uncertainty and fit start");
                const auto* model = project.experimentModels().at(static_cast<qsizetype>(i));
                plotted.push_back(model->patternSource());
                calculated.push_back(edi::capture_pattern(project.project(), i));
                reflection_f2.push_back(bank.refln.f_squared_calc.buffer());
                bank_records.push_back(edi::recorded_share(project.project(), i));
                reflection_rows.append(model->reflections()->rowCount());
                QVERIFY2(plotted.back().current && plotted.back().calc && !plotted.back().calc->empty() &&
                             !plotted.back().phases.empty() && reflection_rows.back() > 0 &&
                             reflection_f2.back() && !reflection_f2.back()->empty(),
                         "Every bank already has a plotted calculated curve and reflections before Fit");
                if (!without_record)
                    QVERIFY2(bank_records.back().held() && bank_records.back().prof_wr_factor,
                             "The earlier joint fit has a recorded share for every bank");
            }
        }
        auto* button = item("statusBar.fit.button");
        if (automatic) {
            QVERIFY2(prior.held() && fit->autoFitOffered(), "Auto fit starts with an earlier recorded fit and no free box");
            fit->startAuto();
        } else {
            QVERIFY2(fit->available() && button->property("clickable").toBool(), "The visible Fit button can start the plain fit");
            click(button);
        }
        QTRY_VERIFY_WITH_TIMEOUT(gate->entered.load() || !fit->running(), 120000);
        QVERIFY2(gate->entered && fit->running(), "The worker reaches its held checkpoint before publication");
        if (independent) {
            QTRY_COMPARE_WITH_TIMEOUT(first_iterations, expected_first_iterations, 10000);
        } else {
            QTRY_VERIFY_WITH_TIMEOUT(([&] {
                const auto* progress = item("statusBar.fit.progress");
                return progress && progress->isVisible() && progress->property("displayText").toString().contains(QStringLiteral("Finishing"));
            }()), 10000);
        }
        QCOMPARE(finished.count(), 0);
        QCOMPARE(scales(project.project()), start_values);
        QCOMPARE(analysis_bytes(source.path()), before);

        if (closing) {
            // ADR-0020 §9: a closed fit delivers nothing. Closing itself must cancel before any more width work.
            const QPointer<ProjectViewModel> closed(&project);
            session->closeProject();
            QVERIFY2(!session->hasProject(), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(closed.isNull(), 30000);
            QVERIFY2(!gate->expired && gate->cancelled_before_check && gate->checks == 0,
                     "Close returns by cancelling the held worker, without starting the remaining width check");
            QCOMPARE(finished.count(), 0);
            QCOMPARE(analysis_bytes(source.path()), before);
            QVERIFY2(session->openProject(QUrl::fromLocalFile(source.path())), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(ready(*session->project()), 60000);
            QCOMPARE(scales(session->project()->project()), start_values);
            QCOMPARE(edi::recorded_fit(session->project()->project()).exit_reason, prior.exit_reason);
            return;
        }

        if (stopping || automatic || bank_stop) {
            QCOMPARE(button->property("valueText").toString(), QStringLiteral("Stop"));
            QVERIFY2(clickable(button) && button->property("clickable").toBool(), "The real Stop is enabled during Finishing");
            QSignalSpy pressed(button, SIGNAL(clicked()));
            QVERIFY(pressed.isValid());
            click(button);
            const bool twice = action == QLatin1String("stop-bank-twice");
            if (twice) {
                QCOMPARE(pressed.count(), 1);
                QVERIFY2(fit->running() && !gate->release && button->property("clickable").toBool(),
                         "The second Stop is sent while the same worker is still held");
                click(button);
            }
            QCOMPARE(pressed.count(), twice ? 2 : 1);
            QCOMPARE(finished.count(), 0);
        }
        if (bank_stop) {
            // ADR-0081 §5: Single in a multi-bank project publishes no writeback when stopped.
            const auto same_samples = [](const edi::PatternSource::Column& a, const edi::PatternSource::Column& b) {
                if (!a || !b) return a == b;
                return std::ranges::equal(*a, *b, [](double x, double y) {
                    return x == y || (std::isnan(x) && std::isnan(y));
                });
            };
            const auto same_pattern = [&same_samples](const edi::PatternSource& a, const edi::PatternSource& b) {
                if (!a.current || !b.current || !a.calc || !b.calc || a.phases.empty() || b.phases.empty() ||
                    a.calc_not_physical() != b.calc_not_physical() || !same_samples(a.x, b.x) ||
                    !same_samples(a.calc.samples(), b.calc.samples()) || !same_samples(a.bkg, b.bkg) ||
                    !same_samples(a.resid, b.resid)) return false;
                return std::ranges::equal(a.phases, b.phases, [&](const auto& x, const auto& y) {
                    return x.structure_id == y.structure_id && x.magnetic == y.magnetic && x.rows == y.rows &&
                           x.position && y.position && !x.position->empty() && same_samples(x.position, y.position) &&
                           same_samples(x.readout, y.readout) && x.hkl && y.hkl && *x.hkl == *y.hkl;
                });
            };
            if (!stop_then_close) {
                gate->release = true;
                QTRY_VERIFY_WITH_TIMEOUT(ready(project), 120000);
                QVERIFY2(!gate->expired, "The test releases the held worker without its deadlock guard");
                if (independent) {
                    QCOMPARE(first_iterations, expected_first_iterations);
                    QVERIFY2(!another_bank_iterated, "Stop prevents any accepted iteration of the second bank");
                    QCOMPARE(independent_status, std::optional(edi::FitStatus::CANCELLED));
                } else {
                    QVERIFY2(gate->cancelled_before_check, "Stop reached the held worker before it resumed");
                }
                QCOMPARE(finished.count(), 0);
                QCOMPARE(showed_results.count(), 0);
                check_result_view();
            }
            const auto* error = view->findChild<QObject*>(QStringLiteral("fit.error"));
            const auto* refusal = view->findChild<QObject*>(QStringLiteral("refusal.dialog"));
            QVERIFY2(error && refusal && !error->property("visible").toBool() && !refusal->property("visible").toBool(),
                     "A stopped Single fit shows no error dialog");
            QCOMPARE(fit_refused.count(), 0);
            QCOMPARE(edit_refused.count(), 0);
            QCOMPARE(project.lastError(), last_error);
            QVERIFY2(edi::changed_slots(*bank_start, capture_document()).empty(),
                     "All parameters, uncertainties, starts and the project's prior fit record are unchanged");
            QCOMPARE(project.history_.revision(), undo_position);
            QCOMPARE(project.newestStep(), undo_step);
            QCOMPARE(project.history_.undo_steps().size(), undo_count);
            QCOMPARE(project.history_.redo_steps().size(), redo_count);
            if (!stop_then_close) QCOMPARE(project.undoLabel(), undo_label);
            QVERIFY2(!modified_during_fit && !project.modified(), "A cancelled Single fit never marks the saved project modified");
            QCOMPARE(project.project().experiments.size(), plotted.size());
            QCOMPARE(project.experimentModels().size(), reflection_rows.size());
            for (std::size_t i = 0; i < plotted.size(); ++i) {
                const auto* model = project.experimentModels().at(static_cast<qsizetype>(i));
                QVERIFY2(model->pattern()->calculationError().isEmpty(), qPrintable(model->name()));
                // While Close still holds the worker, the chart can still show a pending fit frame.
                if (!stop_then_close) QVERIFY2(same_pattern(model->patternSource(), plotted[i]), qPrintable(model->name()));
                QVERIFY2(same_pattern(edi::capture_pattern(project.project(), i), calculated[i]), qPrintable(model->name()));
                QVERIFY2(same_samples(project.project().experiments[i]->refln.f_squared_calc.buffer(), reflection_f2[i]),
                         qPrintable(model->name()));
                QCOMPARE(model->reflections()->rowCount(), reflection_rows.at(static_cast<qsizetype>(i)));
            }
            QCOMPARE(analysis_bytes(source.path()), before);
            QCOMPARE(result_files(), saved_results);

            bool history_kept_on_close = false;
            QMetaObject::Connection retiring;
            if (stop_then_close) {
                // Check the retired project's history before releasing the cancelled worker.
                retiring = connect(&project, &ProjectViewModel::closed, this, [&] {
                    history_kept_on_close = project.history_.revision() == undo_position && project.newestStep() == undo_step &&
                                            project.history_.undo_steps().size() == undo_count &&
                                            project.history_.redo_steps().size() == redo_count;
                    gate->release = true;
                });
            }
            const auto stop_watching_close = qScopeGuard([retiring] { QObject::disconnect(retiring); });
            const QPointer<ProjectViewModel> closed(&project);
            session->closeProject();
            QVERIFY2(!session->hasProject(), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(closed.isNull(), 30000);
            if (stop_then_close) {
                QVERIFY2(history_kept_on_close, "Closing preserves the undo position and step of the stopped fit's project");
                QVERIFY2(!gate->expired && gate->cancelled_before_check && gate->checks == 0,
                         "Stop and then Close skips the held width check");
                QCOMPARE(finished.count(), 0);
            }
            QCOMPARE(analysis_bytes(source.path()), before);
            QCOMPARE(result_files(), saved_results);
            QVERIFY2(session->openProject(QUrl::fromLocalFile(source.path())), qPrintable(session->lastError()));
            const auto& reopened_owner = *session->project();
            QTRY_VERIFY2_WITH_TIMEOUT(ready(reopened_owner) && reopened_owner.experimentModels().size() == reflection_rows.size() &&
                                      std::ranges::all_of(reopened_owner.experimentModels(), [](const ExperimentViewModel* model) {
                                          return !model->pattern()->stale();
                                      }), "Opening finishes the calculation and publishes each bank's pattern", 60000);
            const auto& reopened_project = reopened_owner.project();
            const auto reopened = edi::recorded_fit(reopened_project);
            QCOMPARE(reopened.held(), prior.held());
            QCOMPARE(reopened.status, prior.status);
            QCOMPARE(reopened.iterations, prior.iterations);
            QCOMPARE(reopened.reduced_chi_square, prior.reduced_chi_square);
            QCOMPARE(scales(reopened_project), start_values);
            for (std::size_t i = 0; i < bank_records.size(); ++i) {
                const auto share = edi::recorded_share(reopened_project, i);
                QCOMPARE(share.held(), bank_records[i].held());
                QCOMPARE(share.n_data_points, bank_records[i].n_data_points);
                QCOMPARE(share.prof_wr_factor, bank_records[i].prof_wr_factor);
                if (stop_then_close) {
                    const auto* model = session->project()->experimentModels().at(static_cast<qsizetype>(i));
                    QVERIFY2(same_pattern(model->patternSource(), plotted[i]), qPrintable(model->name()));
                }
            }
            return;
        }
        gate->release = true;
        QTRY_VERIFY_WITH_TIMEOUT(ready(project), 120000);
        QCOMPARE(finished.count(), automatic ? 0 : 1);
        QCOMPARE(showed_results.count(), automatic ? 0 : 1);
        QVERIFY2(!gate->expired, "The test releases the gate before its deadlock guard");
        if (stopping || automatic) {
            QVERIFY2(gate->cancelled_before_check, "Stop reached the held worker before it resumed");
        }
        if (automatic) {
            // ADR-0171 §16: Stop gives the project back unchanged, without publishing a new fit result.
            check_result_view();
            QCOMPARE(button->property("valueText").toString(), QStringLiteral("Fit"));
            auto* auto_dialog = view->findChild<QObject*>(QStringLiteral("statusBar.fit.autoDialog"));
            QVERIFY(auto_dialog);
            QVERIFY2(test::click_status_when_still(*view, button), "Fit settles and can be pressed again after Auto fit stops");
            QTRY_VERIFY_WITH_TIMEOUT(auto_dialog->property("opened").toBool(), 10000);
            QVERIFY(QMetaObject::invokeMethod(auto_dialog, "close"));
            QTRY_VERIFY_WITH_TIMEOUT(!auto_dialog->property("visible").toBool(), 10000);
        } else {
            QTRY_VERIFY_WITH_TIMEOUT(item("statusBar.fit.outcome") && item("statusBar.fit.outcome")->isVisible(), 10000);
            if (stopping) {
                QCOMPARE(item("statusBar.fit.outcome")->property("valueText").toString(), QStringLiteral("Stopped"));
                QCOMPARE(item("statusBar.fit.outcome")->property("meaning").toString(),
                         QStringLiteral("Stop fitting was pressed; the result is kept"));
            } else {
                QCOMPARE(gate->checks.load(), 1);
                QCOMPARE(item("statusBar.fit.outcome")->property("outcome").toString(), fit->outcome());
            }
        }

        const auto held = edi::recorded_fit(project.project());
        if (automatic) {
            // ADR-0171 §16 and test_stop_during_final_calculation_cannot_publish_the_sequence: the older fit stays.
            QCOMPARE(edi::project_edi_files(project.project()), start_files);
            QCOMPARE(analysis_bytes(source.path()), before);
            QCOMPARE(held.status, prior.status);
        } else {
            // ADR-0017: a stopped plain fit displays and records the result it took, including its bank shares.
            QCOMPARE(held.status, stopping ? edi::FitStatus::CANCELLED : expected_record.status);
            QCOMPARE(held.iterations, expected_record.iterations);
            QCOMPARE(held.n_data_points, expected_record.n_data_points);
            QCOMPARE(held.n_free_parameters, expected_record.n_free_parameters);
            QVERIFY(held.reduced_chi_square && expected_record.reduced_chi_square);
            QCOMPARE(*held.reduced_chi_square, *expected_record.reduced_chi_square);
            const auto values = scales(project.project());
            for (std::size_t i = 0; i < values.size(); ++i) {
                QCOMPARE(values[i], expected_values[i]);
                const auto share = edi::recorded_share(project.project(), i);
                const auto expected_share = edi::recorded_share(expected, i);
                QVERIFY2(share.held() && share.prof_wr_factor && expected_share.prof_wr_factor,
                         "The kept record has each fitted bank's Rwp");
                QCOMPARE(*share.prof_wr_factor, *expected_share.prof_wr_factor);
            }
        }

        const QString saved = output.filePath(QStringLiteral("saved"));
        const QString reference = output.filePath(QStringLiteral("direct"));
        edi::save_project(expected, reference.toStdString());
        const auto rounded = edi::load_project(reference.toStdString());
        QTRY_VERIFY_WITH_TIMEOUT(project.saveRefusal().isEmpty(), 30000);
        QSignalSpy saved_signal(session, &Session::localProjectSaved);
        QVERIFY2(session->saveAs(QUrl::fromLocalFile(saved)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(saved_signal.count() == 1 && !project.saving(), 60000);
        QCOMPARE(QFileInfo(project.path()).canonicalFilePath(), QFileInfo(saved).canonicalFilePath());
        const auto on_disk = edi::load_project(saved.toStdString());
        const auto disk_record = edi::recorded_fit(on_disk);
        QVERIFY2(disk_record.held(), "Analysis saves the result the project took or already held");
        QCOMPARE(disk_record.status, held.status);
        QCOMPARE(disk_record.iterations, held.iterations);
        QCOMPARE(scales(on_disk), scales(rounded));
        QCOMPARE(scales(on_disk), scales(project.project())); // ADR-0052: Save adopts its rounded values.
        for (std::size_t i = 0; i < on_disk.experiments.size(); ++i) {
            const auto share = edi::recorded_share(on_disk, i);
            QVERIFY2(share.held() && share.prof_wr_factor, "Each bank's share survives in the saved analysis");
        }
        session->closeProject();
        QVERIFY(!session->hasProject());
        QVERIFY2(session->openProject(QUrl::fromLocalFile(saved)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(ready(*session->project()), 60000);
        QCOMPARE(scales(session->project()->project()), scales(on_disk));
        const auto reopened = edi::recorded_fit(session->project()->project());
        QCOMPARE(reopened.status, disk_record.status);
        QCOMPARE(reopened.iterations, disk_record.iterations);
        QCOMPARE(reopened.reduced_chi_square, disk_record.reduced_chi_square);
        if (stopping) QCOMPARE(session->project()->fit()->status(), QStringLiteral("Stopped"));
    }

    void stoppingAutoFitKeepsTheLastFailureVisible() {
        QTemporaryDir directory;
        QVERIFY(!lbcoCopy(directory).isEmpty());
        auto authored = edi::load_project(directory.path().toStdString());
        edi::clear_fit_result(authored);
        auto& scale = authored.experiment().linked_structure().scale;
        QString scale_name;
        for (auto& slot : edi::named_slots(authored)) {
            slot.parameter->free = slot.parameter == &scale;
            if (slot.parameter == &scale) scale_name = QString::fromStdString(slot.unique_name);
        }
        QVERIFY(!scale_name.isEmpty());
        scale.value = 1.2 * scale.value.get();
        edi::save_project(authored, directory.path().toStdString());

        QQmlApplicationEngine engine;
        configure_engine(engine);
        QQmlComponent component(&engine);
        component.loadFromModule("edi.app", "Main");
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* view = qobject_cast<QQuickWindow*>(window.data());
        QVERIFY(view);
        view->resize(1440, 900);
        view->show();
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY2(session && session->openProject(QUrl::fromLocalFile(directory.path())),
                 session ? qPrintable(session->lastError()) : "No session");
        auto& project = *session->project();
        auto* fit = project.fit();
        const auto ready = [&] { return project.readyForEdit() && !project.calculating() && !fit->running() && !fit->finishing(); };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        auto* analysis_tab = view->findChild<QQuickItem*>(QStringLiteral("appBar.tab.analysis"));
        auto* status_bar = view->findChild<QQuickItem*>(QStringLiteral("statusBar"));
        QVERIFY(analysis_tab && status_bar);
        QTRY_VERIFY_WITH_TIMEOUT(analysis_tab->isVisible() && analysis_tab->isEnabled(), 30000);
        QTest::mouseClick(view, Qt::LeftButton, {}, analysis_tab->mapToScene(analysis_tab->boundingRect().center()).toPoint());
        QTRY_VERIFY2_WITH_TIMEOUT(analysis_tab->property("checked").toBool() && !status_bar->property("onHome").toBool(),
                                  "Analysis shows the status bar's fit outcome", 30000);
        auto* outcome = view->findChild<QQuickItem*>(QStringLiteral("statusBar.fit.outcome"));
        auto* shown_by_status = view->findChild<QObject*>(QStringLiteral("statusBar.fitResults"));
        auto* shown_on_finish = view->findChild<QObject*>(QStringLiteral("fit.results"));
        auto* error = view->findChild<QObject*>(QStringLiteral("fit.error"));
        QVERIFY(outcome && shown_by_status && shown_on_finish && error);

        // Fit A leaves an actual record and results in this session.
        QSignalSpy finished(fit, &FitViewModel::finished);
        QVERIFY(fit->available());
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1 && ready(), 120000);
        const auto earlier = edi::recorded_fit(project.project());
        QVERIFY2(earlier.held() && earlier.reduced_chi_square && fit->results()->count() > 0,
                 "Fit A leaves a kept record and result rows");
        QTRY_VERIFY_WITH_TIMEOUT(shown_on_finish->property("opened").toBool(), 10000);
        QVERIFY(QMetaObject::invokeMethod(shown_on_finish, "close"));
        QTRY_VERIFY_WITH_TIMEOUT(!shown_on_finish->property("visible").toBool(), 10000);

        // Fail B at the solver's first poll, after the job was admitted and cleared the displayed results.
        std::optional<edi::FitStatus> completion;
        edi::FitJob::Hooks hooks;
        hooks.started = [fit](const auto& preamble) { fit->started(preamble); };
        hooks.finished = [&](const edi::FitReport& report) { completion = report.status; fit->ended(report); };
        fit->job_ = std::make_unique<edi::FitJob>(*project.assistantProject(), *project.worker_, std::move(hooks),
            edi::FitJob::Seams{[](int) { throw std::runtime_error("The solver failed during Fit B"); }});
        QSignalSpy refused(fit, &FitViewModel::refused);
        QVERIFY(fit->available());
        fit->start();
        QVERIFY2(fit->running() && fit->nativeRunning(), "Fit B passes admission before its worker fails");
        QTRY_VERIFY_WITH_TIMEOUT(completion.has_value() && ready(), 120000);
        QCOMPARE(completion, std::optional(edi::FitStatus::ERROR));
        QCOMPARE(refused.count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(error->property("opened").toBool(), 10000);
        QVERIFY(QMetaObject::invokeMethod(error, "close"));
        QTRY_VERIFY_WITH_TIMEOUT(!error->property("visible").toBool(), 10000);

        auto* scale_item = project.parameterNamed(scale_name);
        QVERIFY(scale_item && scale_item->isFree());
        scale_item->setFree(false);
        QTRY_VERIFY_WITH_TIMEOUT(ready() && fit->autoFitOffered(), 30000);
        const auto check_failed_result = [&] {
            QVERIFY(outcome->isVisible());
            QCOMPARE(outcome->property("valueText").toString(), QStringLiteral("Failed"));
            QVERIFY(!outcome->property("clickable").toBool());
            QVERIFY(!shown_on_finish->property("visible").toBool() && !shown_by_status->property("visible").toBool());
            // Failed has no Results button. Inspect the same window's bound rows with it open.
            QVERIFY(QMetaObject::invokeMethod(shown_by_status, "open"));
            QTRY_VERIFY_WITH_TIMEOUT(shown_by_status->property("opened").toBool(), 10000);
            const auto* rows = shown_by_status->property("results").value<FitResultListModel*>();
            QVERIFY(rows);
            QCOMPARE(rows->count(), 0);
            QCOMPARE(rows->agreement()->count(), 0);
            const auto* table = test::visible_result_item(*shown_by_status, QStringLiteral("fit.results.list"));
            QVERIFY(table);
            QCOMPARE(table->property("count").toInt(), 0);
            QVERIFY(QMetaObject::invokeMethod(shown_by_status, "close"));
            QTRY_VERIFY_WITH_TIMEOUT(!shown_by_status->property("visible").toBool(), 10000);
        };
        check_failed_result();
        if (QTest::currentTestFailed()) return;
        const auto failed_meaning = outcome->property("meaning").toString();
        const auto failed_time = fit->elapsed();
        QVERIFY(fit->goodnessOfFit().isEmpty());

        // ADR-0171 §16: Stop C before the owner can receive its result.
        completion.reset();
        fit->startAuto();
        QVERIFY2(fit->running() && fit->nativeRunning(), "Fit C is admitted before Stop");
        fit->cancel();
        QTRY_VERIFY_WITH_TIMEOUT(completion.has_value() && ready(), 120000);
        QCOMPARE(completion, std::optional(edi::FitStatus::CANCELLED));
        QCOMPARE(finished.count(), 1);
        QCOMPARE(refused.count(), 1);
        QCOMPARE(edi::recorded_fit(project.project()).reduced_chi_square, earlier.reduced_chi_square);
        check_failed_result();
        QCOMPARE(outcome->property("meaning").toString(), failed_meaning);
        QCOMPARE(fit->elapsed(), failed_time);
        QVERIFY(fit->goodnessOfFit().isEmpty());
    }

    // A shown standard fit closed while one of its stages runs: the stage is stopped and the sequence closes when it
    // ends, so the next Fit is the user's own, never the sequence's next stage; nothing is told of that stage.
    void savingAPartialFitKeepsOnlyTheEarlierCsvPair_data() {
        QTest::addColumn<bool>("joint");
        QTest::addColumn<bool>("mid_fit");
        QTest::addColumn<bool>("earlier_fit");
        for (const bool joint : {false, true})
            for (const bool mid_fit : {false, true})
                for (const bool earlier_fit : {false, true})
                    QTest::newRow(qPrintable(QStringLiteral("%1-%2-%3")
                                      .arg(joint ? "joint" : "single", mid_fit ? "mid-fit" : "finishing",
                                           earlier_fit ? "earlier-pair" : "no-pair")))
                        << joint << mid_fit << earlier_fit;
    }

    void savingAPartialFitKeepsOnlyTheEarlierCsvPair() {
        QFETCH(bool, joint);
        QFETCH(bool, mid_fit);
        QFETCH(bool, earlier_fit);
        QTemporaryDir source, copies;
        QVERIFY(source.isValid() && copies.isValid());
        const auto example = joint ? QStringLiteral("pd-neut-tof_ferrite-austenite-beer_joint")
                                   : QStringLiteral("pd-neut-cwl_lbco-hrpt");
        QVERIFY(!exampleCopy(source, example).isEmpty());
        const std::array<QString, 2> names{QStringLiteral("analysis/results.csv"),
                                          QStringLiteral("analysis/results_experiments.csv")};
        const auto result_pair = [&names](const QString& path) {
            std::array<std::optional<QByteArray>, 2> files;
            for (std::size_t i = 0; i < names.size(); ++i) {
                QFile file(QDir(path).filePath(names[i]));
                if (file.exists()) files[i] = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
            }
            return files;
        };
        auto authored = edi::load_project(source.path().toStdString());
        edi::clear_fit_result(authored);
        authored.fitting_mode = joint ? "joint" : "single";
        authored.minimizer_type = "crysta";
        for (const auto& slot : edi::named_slots(authored)) slot.parameter->free = false;
        for (const auto& bank : authored.experiments) {
            auto& scale = bank->linked_structures.front()->scale;
            scale.value = 1.15 * scale.value.get();
            scale.free = true;
        }
        edi::save_project(authored, source.path().toStdString());
        for (const auto& name : names) {
            QFile old(source.filePath(name));
            QVERIFY(!old.exists() || old.remove());
        }

        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
        auto& project = *session.project();
        auto* fit = project.fit();
        const auto ready = [&] { return project.readyForEdit() && !project.calculating() && !fit->running() && !fit->finishing(); };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        const auto gate = std::make_shared<WidthCheckGate>();
        const auto stop_poll = std::make_shared<std::atomic<int>>(0);
        int published_iterations = 0;
        if (mid_fit) {
            // Install the seam before either fit. Both fits must use the same job and session.
            edi::FitJob::Hooks hooks;
            hooks.started = [fit](const auto& preamble) { fit->started(preamble); };
            hooks.iterated = [&](const auto& iterate) { ++published_iterations; fit->iterated(iterate); };
            hooks.finished = [fit](const auto& report) { fit->ended(report); };
            hooks.finishing = [fit] { fit->startFitStep(FitViewModel::FitStep::Finishing); };
            hooks.record_writing = [fit] { if (!std::exchange(fit->record_writing_, true)) ++fit->finishing_; };
            hooks.record_written = [fit] { if (std::exchange(fit->record_writing_, false)) --fit->finishing_; };
            fit->job_ = std::make_unique<edi::FitJob>(*project.assistantProject(), *project.worker_, std::move(hooks),
                edi::FitJob::Seams{[gate, stop_poll](int poll) {
                    if (poll == stop_poll->load()) gate->hold(edi::work::CancelToken{}, false);
                }});
        }
        const auto release_on_failure = qScopeGuard([gate] { gate->release = true; });
        QSignalSpy finished(fit, &FitViewModel::finished);
        QSignalSpy saved(&session, &Session::localProjectSaved);
        if (earlier_fit) {
            fit->start();
            QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1 && ready(), 120000);
            const auto prior = edi::recorded_fit(project.project());
            QVERIFY(prior.held() && prior.status != edi::FitStatus::CANCELLED && prior.status != edi::FitStatus::ERROR);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(saved.count() == 1 && !project.saving() && ready(), 60000);
            finished.clear();
            saved.clear();
        }
        const auto before = result_pair(source.path());
        for (const auto& file : before) {
            QCOMPARE(file.has_value(), earlier_fit);
            if (file) QVERIFY2(!file->isEmpty(), "The completed fit wrote both nonempty CSVs");
        }

        std::vector<ParameterItem*> scales;
        ParameterItem* held_width = nullptr;
        for (const auto& slot : edi::named_slots(*project.assistantProject())) {
            if (slot.unique_name.ends_with(".scale") && slot.parameter->free.get())
                scales.push_back(project.parameterNamed(QString::fromStdString(slot.unique_name)));
            if (!held_width && (slot.unique_name.ends_with(".broad_gauss_w") || slot.unique_name.ends_with(".broad_gauss_sigma_0")))
                held_width = project.parameterNamed(QString::fromStdString(slot.unique_name));
        }
        QCOMPARE(scales.size(), joint ? std::size_t{2} : std::size_t{1});
        QVERIFY(held_width && held_width->value() > 0);
        held_width->setValue(1.15 * held_width->value());
        for (auto* scale : scales) {
            QVERIFY(scale);
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
            scale->setValue(1.3 * scale->value());
        }
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        const auto values = [&] {
            std::vector<double> result;
            result.reserve(scales.size());
            for (const auto* scale : scales) result.push_back(scale->value());
            return result;
        };
        const auto starting_values = values();
        published_iterations = 0;
        if (mid_fit) {
            // Locate a poll strictly after the first accepted step and before convergence on the same input.
            auto copy = edi::snapshot_for_work(project.project()).project;
            copy.path.clear();
            copy.scan_data_root.clear();
            int polls = 0, after_first = -1;
            const auto iterated = [&](const edi::IterationRecord&) { if (after_first < 0) after_first = polls + 1; };
            const auto polled = [&] { ++polls; return false; };
            const edi::ScopedCores budget(edi::cores_budget_for_mode(joint ? "joint" : "single"));
            const auto probe = joint ? copy.fit_joint(iterated, {}, polled) : copy.fit(iterated, {}, polled);
            QVERIFY(probe.status != edi::FitStatus::ERROR && after_first > 0 && after_first <= polls);
            *stop_poll = after_first;
        } else {
            QVERIFY2(holdWidthCheck(*fit->job_, gate, false), "The actual width check has a worker seam");
        }

        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(gate->entered.load() || !fit->running(), 120000);
        QVERIFY2(gate->entered && fit->running(), "The second fit reaches the requested Stop boundary");
        if (mid_fit) QTRY_VERIFY_WITH_TIMEOUT(published_iterations > 0, 10000);
        if (mid_fit) QVERIFY(fit->fit_step_ != FitViewModel::FitStep::Finishing);
        else QTRY_VERIFY_WITH_TIMEOUT(fit->fit_step_ == FitViewModel::FitStep::Finishing, 10000);
        fit->cancel();
        gate->release = true;
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1 && ready(), 120000);
        QVERIFY(!gate->expired);
        if (!mid_fit) QVERIFY(gate->cancelled_before_check);
        QCOMPARE(edi::recorded_fit(project.project()).status, edi::FitStatus::CANCELLED);
        QVERIFY2(values() != starting_values, "This Stop adopts the partial fit rather than taking nothing over");
        QCOMPARE(result_pair(source.path()), before);

        const QString copy = copies.filePath(QStringLiteral("saved"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(saved.count() == 1 && !project.saving() && ready(), 60000);
        const auto after_save = result_pair(source.path());
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(copy)), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(saved.count() == 2 && !project.saving() && ready(), 60000);
        const auto after_save_as = result_pair(copy);
        for (std::size_t i = 0; i < names.size(); ++i) {
            QVERIFY2(after_save[i] == before[i], qPrintable(QStringLiteral("Save replaced or invented %1 for a partial fit").arg(names[i])));
            QVERIFY2(after_save_as[i] == before[i], qPrintable(QStringLiteral("Save As replaced or invented %1 for a partial fit").arg(names[i])));
        }
        const auto reopened = edi::load_project(copy.toStdString());
        QCOMPARE(edi::recorded_fit(reopened).status, edi::FitStatus::CANCELLED);
    }

    void stagedSequenceClosedDuringAStageEndsWithIt() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        auto* fit = project.fit();
        const auto attempt = fit->beginAttempt();
        bool told = false;
        QVERIFY(fit->beginStagedSequence({}, attempt, [&told](const std::vector<edi::FitSequenceStageOutcome>&) { told = true; }));
        QVERIFY(fit->startStagedFit(attempt));
        QVERIFY(fit->abandonStagedSequence());
        QTRY_VERIFY_WITH_TIMEOUT(!fit->running() && !fit->nativeRunning(), 120000);
        QVERIFY(!fit->stagedSequenceOpen());
        QVERIFY(!told);
    }
    // A staged fit's result, and the sequence's, that is ready while the user has a dialog open is taken once, after the
    // dialog closed; never after Stop or with the project closed.
    void stagedResultsWaitForADialog_data() {
        QTest::addColumn<QString>("ending");
        for (const char* ending : {"close the dialog", "stop", "close the project"}) QTest::newRow(ending) << QString::fromLatin1(ending);
    }
    void stagedResultsWaitForADialog() {
        QFETCH(const QString, ending);
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        edi::FitSequenceOptions options;
        for (edi::NamedSlot& slot : edi::named_slots(project)) {
            slot.parameter->free = false;
            if (slot.parameter == &project.experiment().linked_structure().scale) options.subset.push_back(slot.unique_name);
        }
        QCOMPARE(options.subset.size(), std::size_t{1});
        project.experiment().linked_structure().scale.value = project.experiment().linked_structure().scale.value.get() * 1.2;
        bool dialog = false;
        int looks = 0, stages = 0, completions = 0;
        edi::FitStatus status = edi::FitStatus::ERROR;
        auto model = std::make_unique<ProjectViewModel>(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 60000);
        auto* fit = model->fit();
        const auto scale = [&] { return model->project().experiment().linked_structure().scale.value.get(); };
        const double before = scale();
        const auto attempt = fit->beginAttempt();
        QVERIFY(fit->beginStagedSequence(options, attempt, [&](const std::vector<edi::FitSequenceStageOutcome>&) { ++stages; }));
        fit->holdStagedResults([&] { return dialog && ++looks; });
        dialog = true;
        QVERIFY(fit->startStagedFit(attempt));
        QTRY_VERIFY_WITH_TIMEOUT(looks > 3, 120000);
        QCOMPARE(stages, 0);
        QCOMPARE(scale(), before);
        QVERIFY(fit->running());
        dialog = false;
        QTRY_COMPARE_WITH_TIMEOUT(stages, 1, 5000);
        while (!fit->stagedSequenceFinished()) {
            QVERIFY(fit->startStagedFit(attempt));
            QTRY_VERIFY_WITH_TIMEOUT(!fit->running(), 120000);
        }
        const double shown = scale();  // as the stages left it on the page
        const auto steps = model->history_.undo_steps().size();
        looks = 0;
        dialog = true;
        fit->finishStagedSequence([&](const edi::FitReport& report, bool) { ++completions; status = report.status; }, attempt, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(looks > 3, 120000);
        QCOMPARE(completions, 0);
        QCOMPARE(scale(), shown);
        QCOMPARE(model->history_.undo_steps().size(), steps);
        if (ending == QStringLiteral("close the project")) {
            model.reset();
            QTest::qWait(300);
            QVERIFY(completions == 0 || status != edi::FitStatus::DONE);
            return;
        }
        if (ending == QStringLiteral("stop")) fit->cancel();
        else dialog = false;
        QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 5000);
        QTest::qWait(300);
        QCOMPARE(completions, 1);
        QCOMPARE(status, ending == QStringLiteral("stop") ? edi::FitStatus::CANCELLED : edi::FitStatus::DONE);
        QCOMPARE(model->history_.undo_steps().size(), steps + (ending == QStringLiteral("stop") ? 0 : 1));
        QVERIFY(!fit->running());
    }
    // A plain Fit pressed while a shown standard fit is open between its stages is the user's, not the sequence's: it
    // is refused, no stage runs, and the sequence stays the assistant's to go on with or close.
    // A stage shows which parameters its fit varied, and Stop puts back the marks the last fit left, with their s.u.
    void stoppedStageLeavesTheFittedMarks_data() {
        QTest::addColumn<bool>("final");
        QTest::newRow("after a stage") << false;
        QTest::newRow("before the final result") << true;
    }
    void stoppedStageLeavesTheFittedMarks() {
        QFETCH(const bool, final);
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        edi::Parameter& scale = project.experiment().linked_structure().scale;
        edi::FitSequenceOptions options;
        for (edi::NamedSlot& slot : edi::named_slots(project)) {
            slot.parameter->free = false;
            slot.parameter->uncertainty = edi::Uncertainty::none();
            if (slot.parameter == &scale) options.subset.push_back(slot.unique_name);
        }
        QCOMPARE(options.subset.size(), std::size_t{1});
        scale.value = scale.value.get() * 1.2;
        // The last fit varied a background point only.
        edi::Parameter& point = project.experiment().background[0]->intensity;
        point.uncertainty = edi::Uncertainty::known(0.5);
        std::string scale_name, point_name;
        for (const edi::NamedSlot& slot : edi::named_slots(project)) {
            if (slot.parameter == &scale) scale_name = slot.unique_name;
            if (slot.parameter == &point) point_name = slot.unique_name;
        }
        project.fit_result.members.push_back(edi::fitted_parameter(point_name, point.value.get(), point.uncertainty.get()));
        project.fit_result.members_recorded = true;
        auto model = std::make_unique<ProjectViewModel>(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 60000);
        using Mark = std::tuple<std::string, double, edi::Uncertainty, bool>;
        const auto marks = [&] {
            std::vector<Mark> out;
            const auto varied = edi::marked_now(const_cast<edi::Project&>(model->project()));
            for (const edi::NamedParameter& each : edi::named_parameters(model->project()))
                out.emplace_back(each.unique_name, each.parameter->value.get(), each.parameter->uncertainty.get(),
                                 varied.contains(each.unique_name));
            return out;
        };
        const auto before = marks();
        auto* fit = model->fit();
        const auto attempt = fit->beginAttempt();
        QVERIFY(fit->beginStagedSequence(options, attempt, [](const std::vector<edi::FitSequenceStageOutcome>&) {}));
        QVERIFY(fit->startStagedFit(attempt));
        QTRY_VERIFY_WITH_TIMEOUT(!fit->running(), 120000);
        const auto& live = model->project().experiment();
        const auto varied = edi::marked_now(const_cast<edi::Project&>(model->project()));
        QVERIFY(varied.contains(scale_name) && live.linked_structure().scale.uncertainty.get().is_known());
        QVERIFY(!varied.contains(point_name));
        if (final) {
            while (!fit->stagedSequenceFinished()) {
                QVERIFY(fit->startStagedFit(attempt));
                QTRY_VERIFY_WITH_TIMEOUT(!fit->running(), 120000);
            }
            bool done = false;
            fit->finishStagedSequence([&](const edi::FitReport&, bool) { done = true; }, attempt, {}, false);
            fit->cancel();
            QTRY_VERIFY_WITH_TIMEOUT(done && !fit->running(), 120000);
        } else {
            QVERIFY(fit->abandonStagedSequence());
        }
        QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 60000);
        QVERIFY(marks() == before);
    }
    void plainFitDoesNotRunAStagedStage() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        auto* fit = project.fit();
        const auto attempt = fit->beginAttempt();
        int ended = 0;
        QVERIFY(fit->beginStagedSequence({}, attempt, [&ended](const std::vector<edi::FitSequenceStageOutcome>&) { ++ended; }));
        QVERIFY(fit->startStagedFit(attempt));
        QTRY_VERIFY_WITH_TIMEOUT(ended == 1 && !fit->running(), 120000);
        QSignalSpy refused(fit, &FitViewModel::refused);
        fit->start();
        QCOMPARE(refused.count(), 1);
        QVERIFY2(refused.at(0).at(0).toString().contains("Auto fit"), qPrintable(refused.at(0).at(0).toString()));
        QVERIFY(!fit->running());
        QVERIFY(fit->stagedSequenceOpen());
        QCOMPARE(ended, 1);
        QVERIFY(fit->abandonStagedSequence());
    }
    // The assistant's last step of a shown standard fit refused before it starts (here an edit still being published):
    // the sequence closes with the refusal, so the user's next Fit does not finish it.
    void refusedStagedFinishClosesTheSequence() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        auto* fit = project.fit();
        const auto attempt = fit->beginAttempt();
        bool ended = false;
        QVERIFY(fit->beginStagedSequence({}, attempt, [&ended](const std::vector<edi::FitSequenceStageOutcome>&) { ended = true; }));
        QVERIFY(fit->startStagedFit(attempt));
        QTRY_VERIFY_WITH_TIMEOUT(ended && !fit->running(), 120000);
        QVERIFY(fit->stagedSequenceOpen());
        std::optional<edi::FitStatus> answered;
        project.editing_ = true;
        fit->finishStagedSequence([&answered](const edi::FitReport& report, bool) { answered = report.status; }, attempt,
                                  {}, false);
        project.editing_ = false;
        QVERIFY(answered && *answered == edi::FitStatus::ERROR);
        QVERIFY(!fit->stagedSequenceOpen());
    }
    // A change that stops the calculation goes back, its reason in the message window and no step left in Undo; a
    // project that opens unable to calculate keeps the text over its chart (the owner, 2026-12-10).
    void changeThatStopsTheCalculationIsUndone() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())),
                 qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        ExperimentViewModel* model = project.experimentModels().value(0);
        QVERIFY(model);
        QVERIFY2(model->pattern()->calculationError().isEmpty(), qPrintable(model->pattern()->calculationError()));
        edi::BraggPdExperiment& experiment = *project.project().experiments[0];
        QVERIFY(experiment.peak.broad_gauss_w);
        const double width = experiment.peak.broad_gauss_w->value.get();
        const std::size_t steps = project.history_.undo_steps().size();
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        // A negative Caglioti W is inside the field's range, so the edit is made; the calculation then refuses the
        // negative Gaussian variance it gives.
        const QString typed = project.assign_parameter_value(*experiment.peak.broad_gauss_w, -10.0);
        QVERIFY2(typed.isEmpty(), qPrintable(typed));
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 60000);
        QVERIFY2(refused.at(0).at(0).toString().contains(QStringLiteral("Gaussian width")),
                 qPrintable(refused.at(0).at(0).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCOMPARE(project.project().experiments[0]->peak.broad_gauss_w->value.get(), width);
        QVERIFY2(model->pattern()->calculationError().isEmpty(), qPrintable(model->pattern()->calculationError()));
        QCOMPARE(project.history_.undo_steps().size(), steps);
        QCOMPARE(refused.size(), 1);
    }
    // A refused edit gives back both stacks as it found them: the redo step, and the oldest step the bounds took when
    // the edit was added; and the mark follows the history put back (edi ADR-0149).
    void refusedEditGivesBackBothStacks() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        const auto ids = [](const std::vector<edi::History::Step>& steps) {
            std::vector<edi::History::Id> all;
            all.reserve(steps.size());
            for (const edi::History::Step& step : steps) all.push_back(step.id);
            return all;
        };
        const std::size_t bound = project.history_.limits().steps;
        for (std::size_t n = 0; n <= bound; ++n) {
            project.setTitle(QStringLiteral("Title %1").arg(n));
            QTRY_VERIFY_WITH_TIMEOUT(project.readyForEdit(), 60000);
        }
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(project.readyForEdit() && !project.calculating(), 60000);
        QCOMPARE(project.history_.undo_steps().size() + project.history_.redo_steps().size(), bound);
        QCOMPARE(project.history_.redo_steps().size(), std::size_t{1});
        const auto undo_ids = ids(project.history_.undo_steps());
        const auto redo_ids = ids(project.history_.redo_steps());
        const edi::History::Revision revision = project.history_.revision();
        QVERIFY(project.modified());

        edi::BraggPdExperiment& experiment = *project.project().experiments[0];
        const double width = experiment.peak.broad_gauss_w->value.get();
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        QVERIFY(project.assign_parameter_value(*experiment.peak.broad_gauss_w, -10.0).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 60000);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCOMPARE(project.project().experiments[0]->peak.broad_gauss_w->value.get(), width);
        QCOMPARE(ids(project.history_.undo_steps()), undo_ids);
        QCOMPARE(ids(project.history_.redo_steps()), redo_ids);
        QCOMPARE(project.history_.revision(), revision);
        QVERIFY(project.canRedo());
        QVERIFY(project.modified());

        // Back at the saved state, a refused edit leaves the project unmodified.
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!project.modified() && project.readyForEdit(), 60000);
        QVERIFY(project.assign_parameter_value(*experiment.peak.broad_gauss_w, -10.0).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 2, 60000);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QVERIFY(!project.modified());
    }

    // Whether edi takes a refused edit back or the user presses Undo first, the stacks are as the edit found them: with
    // a step to redo, and with none and the oldest step lost to the bounds.
    void undoOfARefusedEditGivesBackBothStacks_data() {
        QTest::addColumn<bool>("pressed");
        QTest::addColumn<bool>("redo");
        for (const bool pressed : {false, true})
            for (const bool redo : {false, true})
                QTest::addRow("%s, %s", pressed ? "pressed" : "by itself", redo ? "a step to redo" : "a full stack") << pressed << redo;
    }
    void undoOfARefusedEditGivesBackBothStacks() {
        QFETCH(bool, pressed);
        QFETCH(bool, redo);
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        const auto ids = [&] {
            std::vector<edi::History::Id> all;
            for (const edi::History::Step& step : project.history_.undo_steps()) all.push_back(step.id);
            all.push_back(0);
            for (const edi::History::Step& step : project.history_.redo_steps()) all.push_back(step.id);
            return all;
        };
        const std::size_t bound = project.history_.limits().steps;
        for (std::size_t n = 0; n < bound; ++n) project.setTitle(QStringLiteral("Title %1").arg(n));
        QTRY_VERIFY_WITH_TIMEOUT(project.history_.settled(), 60000);
        if (redo) project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(project.readyForEdit() && !project.calculating(), 60000);
        QCOMPARE(project.history_.undo_steps().size(), redo ? bound - 1 : bound);
        const auto found = ids();
        const double width = project.project().experiments[0]->peak.broad_gauss_w->value.get();
        QSignalSpy told(&project, &ProjectViewModel::refused);
        QVERIFY(project.assign_parameter_value(*project.project().experiments[0]->peak.broad_gauss_w, -10.0).isEmpty());
        QVERIFY(!project.history_.settled());
        if (pressed) {
            ++project.operation_holds_;  // Undo comes before the reversal, which a save would hold up
            QTRY_VERIFY_WITH_TIMEOUT(project.refused_edit_.has_value(), 60000);
            --project.operation_holds_;
            project.undo();
        }
        QTRY_COMPARE_WITH_TIMEOUT(told.size(), 1, 60000);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QCOMPARE(project.project().experiments[0]->peak.broad_gauss_w->value.get(), width);
        QVERIFY(ids() == found);
        QVERIFY(project.history_.settled());
        QCOMPARE(project.canRedo(), redo);
    }

    // An edit that calculates stands: nothing is kept for a refusal any more.
    void acceptedEditLetsTheEarlierHistoryGo() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        project.setTitle(QStringLiteral("Undone"));
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(project.readyForEdit() && project.canRedo(), 60000);
        const double width = project.project().experiments[0]->peak.broad_gauss_w->value.get();
        QVERIFY(project.assign_parameter_value(*project.project().experiments[0]->peak.broad_gauss_w, width + 0.01).isEmpty());
        QVERIFY(!project.history_.settled());
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QVERIFY(project.history_.settled() && project.one_ways_.empty() && !project.canRedo());
        // A report setting is calculated by nothing: it stands at once.
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit() && project.canRedo(), 60000);
        const auto newest = project.newestStep();
        project.setReportFormat(QStringLiteral("html"), true);
        project.setReportFormat(QStringLiteral("html"), false);
        QVERIFY(project.newestStep() != newest && !project.canRedo());
        QVERIFY(project.history_.settled());
    }

    // Two edits before one calculation: the later one goes back first, and the earlier one only if it is refused too.
    void refusedEditsGoBackOneByOne_data() {
        QTest::addColumn<double>("first");
        QTest::newRow("the first is fine") << 0.2;
        QTest::newRow("both are refused") << -5.0;
    }
    void refusedEditsGoBackOneByOne() {
        QFETCH(double, first);
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        project.setTitle(QStringLiteral("Undone"));
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(project.readyForEdit() && project.canRedo(), 60000);
        const auto width = [&] { return project.project().experiments[0]->peak.broad_gauss_w->value.get(); };
        const double before = width();
        const std::size_t steps = project.history_.undo_steps().size();
        QVERIFY(project.assign_parameter_value(*project.project().experiments[0]->peak.broad_gauss_w, first).isEmpty());
        QVERIFY(project.assign_parameter_value(*project.project().experiments[0]->peak.broad_gauss_w, -10.0).isEmpty());
        QCOMPARE(project.history_.undo_steps().size(), steps + 2);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit() && project.history_.settled() &&
                                     !project.edit_calculation_ && !project.refused_edit_, 60000);
        const bool kept = first > 0;
        QCOMPARE(width(), kept ? first : before);
        QCOMPARE(project.history_.undo_steps().size(), kept ? steps + 1 : steps);
        QCOMPARE(project.canRedo(), !kept);
    }

    // A Redo whose calculation is refused goes back as the edit would, and its step stays there to be redone.
    void refusedRedoGoesBack() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        const auto width = [&] { return project.project().experiments[0]->peak.broad_gauss_w->value.get(); };
        const double before = width();
        QVERIFY(project.assign_parameter_value(*project.project().experiments[0]->peak.broad_gauss_w, -10.0).isEmpty());
        project.undo();  // before its calculation
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QCOMPARE(width(), before);
        QVERIFY(project.canRedo());
        const auto revision = project.history_.revision();
        QSignalSpy told(&project, &ProjectViewModel::refused);
        project.redo();
        QTRY_COMPARE_WITH_TIMEOUT(told.size(), 1, 60000);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QCOMPARE(width(), before);
        QVERIFY(project.canRedo());
        QCOMPARE(project.history_.revision(), revision);
    }

    // What the project still lacks refuses no edit; what is wrong beside it does.
    void refusedEditBesideAnUnlinkedExperimentIsUndone() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        const QString added = project.apply(
            edi::Edit::create_experiment(*project.project_, edi::simulation_experiment("second", {}, std::vector<std::string>{})),
            true);
        QVERIFY2(added.isEmpty(), qPrintable(added));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QCOMPARE(project.project().experiments.size(), std::size_t(2));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QVERIFY(project.project().experiments[1]->linked_structures.empty());
        const auto width = [&] { return project.project().experiments[0]->peak.broad_gauss_w->value.get(); };
        const double before = width();
        const std::size_t steps = project.history_.undo_steps().size();
        QSignalSpy told(&project, &ProjectViewModel::refused);
        QVERIFY(project.assign_parameter_value(*project.project().experiments[0]->peak.broad_gauss_w, -10.0).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(told.size(), 1, 60000);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QCOMPARE(width(), before);
        QCOMPARE(project.history_.undo_steps().size(), steps);
    }

    // A drag is one change: several moves, the last one stopping the calculation, go back together at the release,
    // with the message and no step left in Undo (before, a later move reused the first move's step but counted from
    // after it, so the release's refusal neither undid nor said anything).
    void dragThatStopsTheCalculationIsUndone() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        ExperimentViewModel* model = project.experimentModels().value(0);
        QVERIFY(model);
        ParameterItem* item = nullptr;
        for (const edi::NamedSlot& slot : edi::named_slots(*project.assistantProject()))
            if (slot.unique_name.ends_with("broad_gauss_w")) item = project.parameterNamed(QString::fromStdString(slot.unique_name));
        if (!item) QFAIL("No broad_gauss_w parameter");
        const double width = item->value();
        const std::size_t steps = project.history_.undo_steps().size();
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        project.setAdjusting(true);
        item->setValue(width + 0.05);
        item->setValue(width - 1.0);
        item->setValue(-10.0);
        project.setAdjusting(false);
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 60000);
        QVERIFY2(refused.at(0).at(0).toString().contains(QStringLiteral("The change was undone")),
                 qPrintable(refused.at(0).at(0).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCOMPARE(project.project().experiments[0]->peak.broad_gauss_w->value.get(), width);
        QVERIFY2(model->pattern()->calculationError().isEmpty(), qPrintable(model->pattern()->calculationError()));
        QCOMPARE(project.history_.undo_steps().size(), steps);
    }
    // Measured data loaded into an open project count as a change: when their first calculation refuses, the load goes
    // back with the message (before, a load's publication was left out of the rule and the data stayed). The project
    // calculates up to 50 degrees; the loaded pattern reaches 165, and V tan + W is negative above about 77.
    // The LBCO simulation calculating up to 50 degrees, where V tan + W stays positive; the loaded pattern reaches 165, and
    // above about 77 degrees the width is negative, so the first calculation with the data refuses.
    static QString refusingSimulationCopy(const QString& dir, bool refusing = true) {
        const QString root = QString::fromUtf8(EDI_SOURCE_DIR) + "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco_simulation/project";
        for (const QString& folder : {QStringLiteral("."), QStringLiteral("analysis"), QStringLiteral("structures"),
                                     QStringLiteral("experiments")}) {
            if (!QDir(dir).mkpath(folder)) return QStringLiteral("cannot make ") + folder;
            for (const QString& name : QDir(root + "/" + folder).entryList({QStringLiteral("*.edi")}, QDir::Files))
                if (!QFile::copy(root + "/" + folder + "/" + name, QDir(dir).filePath(folder + "/" + name)))
                    return QStringLiteral("cannot copy ") + name;
        }
        if (!refusing) return {};
        QFile file(QDir(dir).filePath(QStringLiteral("experiments/hrpt.edi")));
        if (!file.open(QIODevice::ReadOnly)) return QStringLiteral("cannot read hrpt.edi");
        QString text = QString::fromUtf8(file.readAll());
        file.close();
        for (const auto& [from, to] : {std::pair{QStringLiteral("_instrument_profile.broad_gauss_u 0.1"), QStringLiteral("_instrument_profile.broad_gauss_u 0")},
                                       std::pair{QStringLiteral("_instrument_profile.broad_gauss_v -0.1"), QStringLiteral("_instrument_profile.broad_gauss_v -1")},
                                       std::pair{QStringLiteral("_instrument_profile.broad_gauss_w 0.1"), QStringLiteral("_instrument_profile.broad_gauss_w 0.8")},
                                       std::pair{QStringLiteral("_data_range.two_theta_max 160"), QStringLiteral("_data_range.two_theta_max 50")}}) {
            if (!text.contains(from)) return QStringLiteral("no line ") + from;
            text.replace(from, to);
        }
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return QStringLiteral("cannot write hrpt.edi");
        file.write(text.toUtf8());
        return {};
    }
    // The part of a pattern below 49 degrees, where the refusing copy's widths have a value.
    static bool writeLowAngles(const QString& whole, const QString& low) {
        QFile from(whole), to(low);
        if (!from.open(QIODevice::ReadOnly) || !to.open(QIODevice::WriteOnly)) return false;
        while (!from.atEnd()) {
            const QByteArray line = from.readLine();
            bool number = false;
            const double angle = line.simplified().split(' ').value(0).toDouble(&number);
            if (!number || angle < 49) to.write(line);
        }
        return true;
    }
    // The files of a folder, by their paths in it.
    static QStringList filesUnder(const QString& dir) {
        QStringList out;
        QDirIterator it(dir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) out << QDir(dir).relativeFilePath(it.next());
        out.sort();
        return out;
    }
    void loadThatStopsTheCalculationIsUndone() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        if (const QString failed = refusingSimulationCopy(dir.path()); !failed.isEmpty()) QFAIL(qPrintable(failed));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        ExperimentViewModel* model = project.experimentModels().value(0);
        QVERIFY(model);
        QVERIFY2(model->pattern()->calculationError().isEmpty(), qPrintable(model->pattern()->calculationError()));
        QVERIFY(project.project().experiments[0]->calculation_only);
        const std::size_t steps = project.history_.undo_steps().size();
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        QSignalSpy settled(&project, &ProjectViewModel::dataLoadSettled);
        const QUrl data = QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye");
        // The load ends once, not loaded, after its first calculation refused it and the undo took it back.
        QVERIFY(!wait_for_load_answered(project, project.loadData(0, data)));
        QCOMPARE(settled.size(), 1);
        QCOMPARE(settled.at(0).at(1).toBool(), false);
        QCOMPARE(refused.size(), 1);
        QCOMPARE(project.history_.undo_steps().size(), steps);
        QVERIFY2(refused.at(0).at(0).toString().contains(QStringLiteral("The data were not loaded")),
                 qPrintable(refused.at(0).at(0).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QVERIFY(project.project().experiments[0]->calculation_only);
        // The undo replaced the experiment's view: read the chart from the one now shown.
        model = project.experimentModels().value(0);
        QVERIFY(model);
        QVERIFY2(model->pattern()->calculationError().isEmpty(), qPrintable(model->pattern()->calculationError()));
        QCOMPARE(project.history_.undo_steps().size(), steps);
    }
    // Several files loaded as separate experiments into a Single-mode project switch Analysis to Joint: a refused
    // first calculation takes back the experiments and the switch together.
    void separateLoadThatStopsTheCalculationIsUndone() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        if (const QString failed = refusingSimulationCopy(dir.path()); !failed.isEmpty()) QFAIL(qPrintable(failed));
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString pattern = QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye";
        QVERIFY(QFile::copy(pattern, data.filePath(QStringLiteral("a.xye"))));
        QVERIFY(QFile::copy(pattern, data.filePath(QStringLiteral("b.xye"))));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCOMPARE(edi::effective_fitting_mode(project.project()), std::string("single"));
        QCOMPARE(project.project().experiments.size(), std::size_t(1));
        const std::size_t steps = project.history_.undo_steps().size();
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        QSignalSpy settled(&project, &ProjectViewModel::dataLoadSettled);
        QVERIFY(!wait_for_load_answered(project, project.loadDatasets(project.experimentModels().value(0),
            {QUrl::fromLocalFile(data.filePath(QStringLiteral("a.xye"))), QUrl::fromLocalFile(data.filePath(QStringLiteral("b.xye")))},
            false, false, {})));
        // Ended not loaded, with the experiments and the Joint switch already taken back.
        QCOMPARE(settled.size(), 1);
        QCOMPARE(settled.at(0).at(1).toBool(), false);
        QCOMPARE(refused.size(), 1);
        QCOMPARE(project.project().experiments.size(), std::size_t(1));
        QCOMPARE(edi::effective_fitting_mode(project.project()), std::string("single"));
        QVERIFY2(refused.at(0).at(0).toString().contains(QStringLiteral("The data were not loaded")),
                 qPrintable(refused.at(0).at(0).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCOMPARE(project.project().experiments.size(), std::size_t(1));
        QCOMPARE(edi::effective_fitting_mode(project.project()), std::string("single"));
        QCOMPARE(project.history_.undo_steps().size(), steps);
    }
    // A scan copied into the project whose first calculation refuses: the load is taken back and its folder removed.
    void copiedScanThatStopsTheCalculationIsRemoved() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        if (const QString failed = refusingSimulationCopy(dir.path()); !failed.isEmpty()) QFAIL(qPrintable(failed));
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString pattern = QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye";
        QVERIFY(QFile::copy(pattern, data.filePath(QStringLiteral("a.xye"))));
        QVERIFY(QFile::copy(pattern, data.filePath(QStringLiteral("b.xye"))));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        const QStringList before = filesUnder(dir.path());
        const std::size_t steps = project.history_.undo_steps().size();
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        QSignalSpy settled(&project, &ProjectViewModel::dataLoadSettled);
        QVERIFY(!wait_for_load_answered(project, project.loadDatasets(project.experimentModels().value(0),
            {QUrl::fromLocalFile(data.filePath(QStringLiteral("a.xye"))), QUrl::fromLocalFile(data.filePath(QStringLiteral("b.xye")))},
            true, true, {})));
        // Ended not loaded, with the copied folder already removed.
        QCOMPARE(settled.size(), 1);
        QCOMPARE(settled.at(0).at(1).toBool(), false);
        QCOMPARE(refused.size(), 1);
        QCOMPARE(filesUnder(dir.path()), before);
        QVERIFY2(refused.at(0).at(0).toString().contains(QStringLiteral("The data were not loaded")),
                 qPrintable(refused.at(0).at(0).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCOMPARE(project.history_.undo_steps().size(), steps);
        QTRY_COMPARE_WITH_TIMEOUT(filesUnder(dir.path()), before, 10000);
    }
    // Undo pressed once the load's step is there, and again while it is refused (a scan's first dataset is still
    // being read), until it goes back or the load has ended.
    static void undoUntilTakenBack(ProjectViewModel& project, std::size_t steps, const QSignalSpy& settled) {
        if (project.history_.undo_steps().size() != steps + 1 || !settled.isEmpty()) return;
        project.undo();
        if (project.history_.undo_steps().size() == steps + 1 && settled.isEmpty())
            QTimer::singleShot(1, &project, [&project, steps, &settled] { undoUntilTakenBack(project, steps, settled); });
    }
    static QMetaObject::Connection undoOnceLoaded(ProjectViewModel& project, std::size_t steps, const QSignalSpy& settled) {
        return QObject::connect(&project, &ProjectViewModel::canUndoChanged, &project, [&project, steps, &settled] {
            if (project.history_.undo_steps().size() == steps + 1)
                QMetaObject::invokeMethod(&project, [&project, steps, &settled] { undoUntilTakenBack(project, steps, settled); },
                                          Qt::QueuedConnection);
        });
    }
    // The user's Undo of a load whose first calculation is still due ends the load once, not loaded: the calculation
    // of the project put back does not report it loaded, and a copied folder goes.
    void undoBeforeTheFirstCalculationEndsTheLoad_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("data") << 0;
        QTest::newRow("separate experiments") << 1;
        QTest::newRow("copied files") << 2;
    }
    void undoBeforeTheFirstCalculationEndsTheLoad() {
        QFETCH(int, kind);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        if (const QString failed = refusingSimulationCopy(dir.path(), false); !failed.isEmpty()) QFAIL(qPrintable(failed));
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString pattern = QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye";
        QVERIFY(QFile::copy(pattern, data.filePath(QStringLiteral("a.xye"))));
        QVERIFY(QFile::copy(pattern, data.filePath(QStringLiteral("b.xye"))));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QVERIFY(project.project().experiments[0]->calculation_only);
        const QStringList before = filesUnder(dir.path());
        const std::size_t steps = project.history_.undo_steps().size();
        QSignalSpy settled(&project, &ProjectViewModel::dataLoadSettled);
        const QMetaObject::Connection undo = undoOnceLoaded(project, steps, settled);
        const QList<QUrl> files{QUrl::fromLocalFile(data.filePath(QStringLiteral("a.xye"))),
                                QUrl::fromLocalFile(data.filePath(QStringLiteral("b.xye")))};
        const bool started = kind == 0 ? project.loadData(0, QUrl::fromLocalFile(pattern))
                                       : project.loadDatasets(project.experimentModels().value(0), files, kind == 2, kind == 2, {});
        QVERIFY(!wait_for_load_answered(project, started));
        QObject::disconnect(undo);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCoreApplication::processEvents();
        QCOMPARE(settled.size(), 1);
        QCOMPARE(settled.at(0).at(1).toBool(), false);
        QCOMPARE(project.history_.undo_steps().size(), steps);
        QCOMPARE(project.project().experiments.size(), std::size_t(1));
        QVERIFY(project.project().experiments[0]->calculation_only);
        QTRY_COMPARE_WITH_TIMEOUT(filesUnder(dir.path()), before, 10000);
    }
    // A project is built piece by piece: a single crystal chosen before its structure stays, with its own Undo.
    void anIncompleteProjectKeepsTheEdit() {
        Session session(nullptr);
        QVERIFY(session.createProject(QStringLiteral("pieces"), {}));
        ProjectViewModel& project = *session.project();
        QVERIFY(project.createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QCOMPARE(project.project().experiments[0]->experiment_type.effective_sample_form(), edi::SampleFormEnum::POWDER);
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        QVERIFY2(project.setExperimentType(0, QStringLiteral("sampleForm"), QStringLiteral("single crystal")), qPrintable(project.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QTest::qWait(50);  // a reversal is queued
        QVERIFY2(refused.isEmpty(), refused.isEmpty() ? "" : qPrintable(refused.at(0).at(0).toString()));
        QCOMPARE(project.project().experiments[0]->experiment_type.effective_sample_form(), edi::SampleFormEnum::SINGLE_CRYSTAL);
        QVERIFY(project.canUndo());
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QCOMPARE(project.project().experiments[0]->experiment_type.effective_sample_form(), edi::SampleFormEnum::POWDER);
    }
    // New data over measured data has no way back: the older steps stay without what it replaced, and a refused
    // calculation brings everything back, the redo steps included (edi ADR-0149).
    void dataOverDataHasNoWayBack_data() {
        QTest::addColumn<bool>("refusing");
        QTest::newRow("kept") << false;
        QTest::newRow("refused") << true;
    }
    void dataOverDataHasNoWayBack() {
        QFETCH(bool, refusing);
        QTemporaryDir dir, data;
        QVERIFY(dir.isValid() && data.isValid());
        if (const QString failed = refusingSimulationCopy(dir.path(), refusing); !failed.isEmpty()) QFAIL(qPrintable(failed));
        // The first file ends below the angles the refusing widths cannot give.
        const QString whole = QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye";
        const QString low = data.filePath(QStringLiteral("low.xye"));
        QVERIFY(writeLowAngles(whole, low));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QVERIFY2(wait_for_load_answered(project, project.loadData(0, QUrl::fromLocalFile(low))), qPrintable(project.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QVERIFY(!project.project().experiments[0]->calculation_only);
        const QString title = project.title();
        project.setTitle(QStringLiteral("First"));
        project.setTitle(QStringLiteral("Second"));
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QCOMPARE(project.title(), QStringLiteral("First"));
        const std::size_t steps = project.history_.undo_steps().size();
        QCOMPARE(project.history_.redo_steps().size(), std::size_t(1));
        const auto revision = project.history_.revision();
        const std::size_t points = data_of(*project.project().experiments[0]).axis().size();

        QSignalSpy settled(&project, &ProjectViewModel::dataLoadSettled);
        const bool loaded = wait_for_load_answered(project, project.loadData(0, QUrl::fromLocalFile(whole)));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QTRY_COMPARE_WITH_TIMEOUT(settled.size(), 1, 60000);
        QCoreApplication::processEvents();
        QCOMPARE(settled.at(0).at(1).toBool(), !refusing);
        const std::size_t after = data_of(*project.project().experiments[0]).axis().size();
        QVERIFY(project.one_ways_.empty());
        if (refusing) {
            QCOMPARE(after, points);
            QCOMPARE(project.history_.revision(), revision);
            QCOMPARE(project.history_.undo_steps().size(), steps);
            QCOMPARE(project.history_.redo_steps().size(), std::size_t(1));
            return;
        }
        QVERIFY(loaded && after > points);
        QVERIFY(project.history_.redo_steps().empty());
        QVERIFY(project.modified());
        // The title goes back beside the new data, and no step brings the earlier data.
        QVERIFY(project.canUndo());
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QCOMPARE(project.title(), title);
        QCOMPARE(data_of(*project.project().experiments[0]).axis().size(), after);
        while (project.canUndo()) {
            project.undo();
            QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        }
        QCOMPARE(data_of(*project.project().experiments[0]).axis().size(), after);
        QVERIFY(project.modified());
    }
    // Edits made while measured data still wait for their calculation go back with them, newest first, and the load
    // ends once, not loaded; what the first of them found stands again, a step to redo included.
    void laterEditsGoBackWithARefusedLoad_data() {
        QTest::addColumn<int>("later");
        QTest::addColumn<bool>("refusing");
        QTest::newRow("a title") << 0 << true;
        QTest::newRow("a parameter") << 1 << true;
        QTest::newRow("data again") << 2 << true;
        QTest::newRow("a save") << 3 << true;
        QTest::newRow("a chart setting") << 4 << true;
        QTest::newRow("a reflection setting") << 5 << true;
        QTest::newRow("the structure view") << 6 << true;
        QTest::newRow("a title, kept") << 0 << false;
        QTest::newRow("data again, kept") << 2 << false;
        QTest::newRow("a chart setting, kept") << 4 << false;
        QTest::newRow("a reflection setting, kept") << 5 << false;
        QTest::newRow("the structure view, kept") << 6 << false;
    }
    void laterEditsGoBackWithARefusedLoad() {
        QFETCH(int, later);
        QFETCH(bool, refusing);
        QTemporaryDir dir, data;
        QVERIFY(dir.isValid() && data.isValid());
        if (const QString failed = refusingSimulationCopy(dir.path(), refusing); !failed.isEmpty()) QFAIL(qPrintable(failed));
        const QString whole = QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye";
        const QString low = data.filePath(QStringLiteral("low.xye"));
        QVERIFY(writeLowAngles(whole, low));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        // The whole pattern but for its last point: other data than the load before it.
        const QString other = data.filePath(QStringLiteral("other.xye"));
        QFile from(whole), to(other);
        QVERIFY(from.open(QIODevice::ReadOnly) && to.open(QIODevice::WriteOnly));
        const QByteArray text = from.readAll().trimmed();
        to.write(text.left(text.lastIndexOf('\n') + 1));
        to.close();
        const auto ready = [&] { return !project.calculating() && project.readyForEdit() && project.history_.settled(); };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QVERIFY2(wait_for_load_answered(project, project.loadData(0, QUrl::fromLocalFile(low))), qPrintable(project.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        project.setTitle(QStringLiteral("First"));
        project.setTitle(QStringLiteral("Second"));
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        const auto points = [&] { return project.project().experiments[0]->data->axis().size(); };
        const auto scale = [&] { return project.project().experiments[0]->linked_structures[0]->scale.value.get(); };
        const auto revision = project.history_.revision();
        const std::size_t before = points();
        const double held = scale();
        // The three settings no calculation reads, as (which, value) texts.
        const auto settings = [](const edi::Project& each) {
            QStringList view;
            for (const auto& [name, value] : each.structure_view.get())
                view << QString::fromStdString(name) + QLatin1Char('=') + QString::fromStdString(value);
            const auto sigma = each.experiments[0]->reflns_threshold_sigma;
            return QStringList{each.evolution_error_bars.value_or(true) ? QStringLiteral("bars") : QStringLiteral("no bars"),
                               sigma ? QString::number(*sigma) : QStringLiteral("none"), view.join(QLatin1Char(' '))};
        };
        const QStringList chosen = settings(project.project());

        QSignalSpy settled(&project, &ProjectViewModel::dataLoadSettled);
        const bool started = project.loadData(0, QUrl::fromLocalFile(whole));
        const int load = project.startedDataLoad();
        QVERIFY(wait_for_load_question(project, started) == LoadWait::asking);
        const auto editNow = [&] {
            QCOMPARE(project.one_ways_.size(), std::size_t(1));
            QVERIFY(project.edit_calculation_);
            QVERIFY2(project.undoBlocked().contains(QStringLiteral("cannot be undone")), qPrintable(project.undoBlocked()));
            project.undo();  // no way back yet, and no older step goes in its place
            QCOMPARE(project.title(), QStringLiteral("First"));
            QVERIFY(points() > before);
            const auto parameter = [&]() -> ParameterItem* {
                for (const edi::NamedSlot& slot : edi::named_slots(*project.assistantProject()))
                    if (slot.parameter == &project.project().experiments[0]->linked_structures[0]->scale)
                        return project.parameterNamed(QString::fromStdString(slot.unique_name));
                return nullptr;
            };
            if (later == 0) project.setTitle(QStringLiteral("Later"));
            if (later == 1) {
                QVERIFY(parameter());
                parameter()->setValue(held * 2);
                QCOMPARE(scale(), held * 2);
            }
            if (later == 2) {
                QVERIFY2(project.loadDataNow(0, QUrl::fromLocalFile(other)), qPrintable(project.lastError()));
                QCOMPARE(project.one_ways_.size(), std::size_t(2));
            }
            QVERIFY(project.history_.undo_steps().size() <= project.history_.limits().steps);
            if (later == 4) project.setEvolutionErrorBars(!project.evolutionErrorBars());
            if (later == 5) project.experimentModels().value(0)->setReflnsThresholdSigma(3.0);
            if (later == 6) project.structureViewOptions()->setAtomScale(project.structureViewOptions()->atomScale() * 0.5);
            if (later >= 4) {
                QVERIFY2(settings(project.project()) != chosen, qPrintable(project.lastError()));
                QVERIFY(project.edit_calculation_->earlier);
            }
            if (later >= 3) {  // it waits until the load is decided
                QVERIFY(!session.save());
                QVERIFY2(session.lastError().isEmpty(), qPrintable(session.lastError()));
                QVERIFY(project.modified());
            }
            // Who hears of the refusal first cannot edit before the change is back.
            if (later == 0 && refusing)
                connect(&project, &ProjectViewModel::recalculated, &project, [&project] {
                    if (project.calculation_refused_ && !project.reversing_) project.setTitle(QStringLiteral("Between"));
                });
        };
        // The data are in the project and their calculation has not come back: the check the edit asks for goes before
        // whatever the calculation has queued by then.
        struct First : QObject {
            std::function<void()> check;
            bool event(QEvent* event) override {
                if (event->type() != QEvent::User) return QObject::event(event);
                check();
                return true;
            }
        } first;
        QEventLoop pending;
        bool caught = false;
        first.check = [&] {
            if (caught || project.one_ways_.empty()) return;
            caught = true;
            pending.exit();
            editNow();
        };
        connect(&project, &ProjectViewModel::projectEdited, &pending, [&] {
            QCoreApplication::postEvent(&first, new QEvent(QEvent::User), Qt::HighEventPriority);
        });
        QTimer::singleShot(30000, &pending, &QEventLoop::quit);
        project.applyDataLoadDefaults();
        pending.exec();
        QVERIFY(caught);
        if (QTest::currentTestFailed()) return;
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 120000);
        QTRY_VERIFY_WITH_TIMEOUT(!settled.isEmpty(), 60000);
        QCoreApplication::processEvents();
        int receipts = 0;
        for (const auto& each : settled)
            if (each.at(0).toInt() == load) {
                ++receipts;
                QCOMPARE(each.at(1).toBool(), !refusing);
            }
        QCOMPARE(receipts, 1);
        QVERIFY(project.one_ways_.empty());
        if (!refusing) {
            QVERIFY(points() > before);
            QCOMPARE(project.title(), later == 0 ? QStringLiteral("Later") : QStringLiteral("First"));
            if (later >= 4) {
                QVERIFY(settings(project.project()) != chosen);
                QTRY_VERIFY_WITH_TIMEOUT(!project.modified(), 60000);
                const edi::Project saved = edi::load_project(dir.path().toStdString());
                // A powder experiment's file has no reflection threshold: the edited model alone holds it.
                QStringList written = settings(saved), made = settings(project.project());
                written[1] = made[1] = {};
                QCOMPARE(written, made);
                QCOMPARE(data_of(*saved.experiments[0]).axis().size(), points());
            }
            return;
        }
        QCOMPARE(points(), before);
        QCOMPARE(project.title(), QStringLiteral("First"));
        // A save rounds the values the project holds to those it wrote.
        QVERIFY(later >= 3 ? std::abs(scale() - held) < 1e-4 * held : scale() == held);
        QCOMPARE(project.history_.revision(), revision);
        QCOMPARE(project.history_.redo_steps().size(), std::size_t(1));
        QCOMPARE(settings(project.project()), chosen);
        if (later >= 3) {  // was: saved at once, with the refused data, and modified after they went back
            QTRY_VERIFY_WITH_TIMEOUT(!project.modified(), 60000);
            const edi::Project saved = edi::load_project(dir.path().toStdString());
            QCOMPARE(data_of(*saved.experiments[0]).axis().size(), before);
            QCOMPARE(settings(saved), chosen);
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        } else {
            QVERIFY(project.modified());
        }
        project.redo();
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QCOMPARE(project.title(), QStringLiteral("Second"));
        QVERIFY(project.modified());
    }
    // Naming the project while its last change is calculated saves it once that is done, under the name given.
    void anUntitledSaveWaitsForTheCalculation_data() {
        QTest::addColumn<bool>("dialog");
        QTest::newRow("Create") << true;
        QTest::newRow("Save as") << false;
    }
    void anUntitledSaveWaitsForTheCalculation() {
        QFETCH(bool, dialog);
        QTemporaryDir dir, places;
        QVERIFY(dir.isValid() && places.isValid());
        if (const QString failed = refusingSimulationCopy(dir.path(), false); !failed.isEmpty()) QFAIL(qPrintable(failed));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        QVERIFY(session.setUntitled(true));
        ParameterItem* scale = nullptr;
        for (const edi::NamedSlot& slot : edi::named_slots(*project.assistantProject()))
            if (slot.parameter == &project.project().experiments[0]->linked_structures[0]->scale)
                scale = project.parameterNamed(QString::fromStdString(slot.unique_name));
        if (scale == nullptr) QFAIL("the project has no scale row");
        const double value = scale->value() * 2;
        scale->setValue(value);
        QVERIFY(project.editUndecided());
        QSignalSpy settled(&session, &Session::untitledSettled), ended(&session, &Session::deferredSaveSettled);
        const QString target = places.filePath(QStringLiteral("named"));
        if (dialog) {
            const quint64 id = session.beginUntitled(QStringLiteral("save"));
            QVERIFY(id > 0);
            QVERIFY2(session.acceptUntitled(id, QStringLiteral("named"), {}, target), qPrintable(session.lastError()));
        } else {
            QVERIFY(!session.saveProjectAs(QUrl::fromLocalFile(target), false, false));
            QVERIFY(session.saveGoesOn());
        }
        QVERIFY2(session.lastError().isEmpty(), qPrintable(session.lastError()));
        QCOMPARE(settled.count(), 0);
        QVERIFY(!QFileInfo::exists(target));
        QTRY_COMPARE_WITH_TIMEOUT(settled.count(), 1, 60000);
        QCOMPARE(settled.at(0).at(1).toString(), QStringLiteral("saved"));
        QCOMPARE(ended.count(), dialog ? 0 : 1);
        if (!dialog) QVERIFY(ended.at(0).at(0).toBool());
        QVERIFY(!session.untitled() && !session.saveGoesOn());
        const double written = edi::load_project(target.toStdString()).experiments[0]->linked_structures[0]->scale.value.get();
        QVERIFY2(std::abs(written - value) < 1e-4 * value, qPrintable(QString::number(written)));
    }
    // Save as in the browser while the last change is calculated: a folder is picked on the click, once, as a later
    // picker needs a click of its own. A file is picked last, as the browser empties it at once. The place picked gets
    // what the calculation leaves.
    // Browser Open picks the next project on the click, before unsaved changes are saved or let go: the picker is
    // asked at once, and what it picked waits, the open project untouched, until that question has settled. A pick
    // let go opens nothing.
    void aBrowserOpenPicksItsProjectAtOnce() {
        QTemporaryDir dir, places;
        QVERIFY(dir.isValid() && places.isValid());
        const QString made = refusingSimulationCopy(dir.path(), false);
        QVERIFY2(made.isEmpty(), qPrintable(made));
        const QString next = places.filePath(QStringLiteral("next"));
        const QString made_next = refusingSimulationCopy(next, false);
        QVERIFY2(made_next.isEmpty(), qPrintable(made_next));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        const QPointer<ProjectViewModel> first(session.project());
        QTRY_VERIFY_WITH_TIMEOUT(!first->calculating() && first->readyForEdit(), 60000);
        const QString title = QStringLiteral("Changed before Open");
        first->setTitle(title);
        QVERIFY(first->modified());

        int asked = 0;
        QString staged;
        WebStorage::Answer answer;
        WebStorage& storage = *WebStorage::instance();
        storage.opener_ = [&](const QString& root, WebStorage::Answer given) {
            ++asked;
            staged = root;
            answer = std::move(given);
        };
        const auto cleared = qScopeGuard([&] { storage.opener_ = nullptr; });
        QJSEngine engine;
        engine.globalObject().setProperty(QStringLiteral("picks"), engine.newArray());
        const QJSValue picked = engine.evaluate(QStringLiteral("(function (pick) { picks.push(pick); })"));
        const auto last = [&] {
            const QJSValue picks = engine.globalObject().property(QStringLiteral("picks"));
            const int count = picks.property(QStringLiteral("length")).toInt();
            return count == 0 ? 0 : picks.property(static_cast<quint32>(count - 1)).toInt();
        };
        WebStorageAnswer chosen;
        chosen.ok = true;
        chosen.kind = QStringLiteral("folder");
        chosen.key = QStringLiteral("next");
        chosen.name = QStringLiteral("next");
        chosen.path = next;
        for (const bool kept : {false, true}) {
            session.pickWebProject(QStringLiteral("folder"), picked);
            QCOMPARE(asked, kept ? 2 : 1);
            QVERIFY(!staged.isEmpty() && answer);
            QVERIFY(!session.picked_web_);
            answer(chosen);
            QVERIFY2(session.picked_web_, qPrintable(session.lastError()));
            const int pick = last();
            QCOMPARE(pick, session.picked_web_->pick);
            QCOMPARE(session.project(), first.data());
            QVERIFY(first->modified() && first->title() == title);
            if (!kept) {
                session.dropPickedWebProject(pick);
                session.openPickedWebProject(pick);
                QCOMPARE(session.project(), first.data());
                continue;
            }
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QVERIFY(!first->modified());
            session.openPickedWebProject(pick);
            QTRY_VERIFY_WITH_TIMEOUT(session.project() != nullptr && session.project() != first.data(), 30000);
            QVERIFY2(session.lastError().isEmpty(), qPrintable(session.lastError()));
        }
        QFile saved(dir.filePath(QStringLiteral("project.edi")));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QVERIFY(saved.readAll().contains(title.toUtf8()));

        // A pick read after another project took over, or held while one did, opens nothing and leaves no copy: the
        // newer project stays.
        for (const bool held : {false, true}) {
            const QPointer<ProjectViewModel> before(session.project());
            session.pickWebProject(QStringLiteral("folder"), picked);
            const QString& root = staged;
            QVERIFY(QDir(root).exists());
            if (held) {
                answer(chosen);
                QVERIFY(session.picked_web_);
            }
            QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
            const QPointer<ProjectViewModel> newer(session.project());
            QVERIFY(newer && newer != before);
            if (held)
                session.openPickedWebProject(last());
            else
                answer(chosen);
            QCOMPARE(session.project(), newer.data());
            QVERIFY(!session.picked_web_ && !QDir(root).exists());
        }
    }

    // A recovery copy opens in another place than it was kept in: the rows of a fitted scan, whose data files lie
    // outside the project, still belong to it there. A name that Windows does not allow does not stop it.
    void aRecoveredScanKeepsItsResults() {
        QTemporaryDir data, places;
        QVERIFY(data.isValid() && places.isValid());
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());
        const std::filesystem::path example(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_scan-3f/project");
        const std::filesystem::path place = places.path().toStdString();
        std::filesystem::copy(example, place / "project", std::filesystem::copy_options::recursive);
        std::filesystem::rename(place / "project/experiments/d20_scan", place / "data");
        QFile analysis(places.filePath(QStringLiteral("project/analysis/analysis.edi")));
        QVERIFY(analysis.open(QIODevice::ReadWrite));
        QByteArray text = analysis.readAll();
        text.replace("_sequential_fit.data_dir experiments/d20_scan", "_sequential_fit.data_dir ../data");
        QVERIFY(text.contains("../data") && analysis.seek(0) && analysis.write(text) == text.size() && analysis.resize(text.size()));
        analysis.close();

        auto session = std::make_unique<Session>(nullptr);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(places.filePath(QStringLiteral("project")))),
                 qPrintable(session->lastError()));
        const auto settled = [&] {
            const auto* project = session->project();
            return !project->fit()->running() && !project->calculating() && project->readyForEdit();
        };
        QTRY_VERIFY_WITH_TIMEOUT(settled() && session->project()->fit()->available(), 60000);
        session->project()->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled() && session->project()->fit()->scanFitted() == 3, 120000);
        session->project()->setIncludeDataOnSave(QStringLiteral("linked"));
        // As deep in a folder as the recovery copy will be, so its links lead to the data from there.
        const QString fitted = data.filePath(QStringLiteral("made/scan/project"));
        QVERIFY(QDir().mkpath(QFileInfo(fitted).path()));
        QVERIFY2(session->saveProjectAs(QUrl::fromLocalFile(fitted), false, true), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        session = std::make_unique<Session>(nullptr);
        QVERIFY(session->startUntitledProject());
        session->project()->setTitle(QStringLiteral("Kept 4714"));
        QTRY_VERIFY_WITH_TIMEOUT(session->recovery_ && session->recovery_->idle() &&
                                     QFileInfo::exists(session->recovery_->project() + QStringLiteral("/project.edi")),
                                 30000);
        const QString id = session->recovery_->id();
        const QString kept = session->recovery_->project();
        session.reset();

        QVERIFY(QDir(kept).removeRecursively() && QDir().rename(fitted, kept));
#ifndef Q_OS_WIN
        QFile odd(kept + QStringLiteral("/run_12:30.txt"));
        QVERIFY(odd.open(QIODevice::WriteOnly) && odd.write("notes") == 5);
        odd.close();
#endif
        session = std::make_unique<Session>(nullptr);
        QCOMPARE(session->recoveryOffers().size(), 1);
        QVERIFY2(session->openRecovery(id), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(session->project()->path() != kept);
        QCOMPARE(session->project()->fit()->scanFitted(), 3);
    }

    // A browser chooser asked for after the user's click has passed, as at the end of a save or a calculation, waits
    // for a click of its own: the window is asked, its OK opens the chooser inside that click, one waiting chooser at
    // a time, and Cancel answers as the chooser's own cancel would. While the click is live it opens at once.
    void anUntitledProjectKeepsARecoveryCopyUntilItIsDeleted_data() {
        QTest::addColumn<QString>("end");
        for (const char* end : {"named", "closed", "quit after Don't save", "quit, then opened", "quit, then discarded",
                                "quit, then kept for later"})
            QTest::newRow(end) << QString::fromLatin1(end);
    }

    // The desktop keeps an untitled project's recovery copy, a whole project, in an entry only this app holds.
    // A write held just before it is put in place puts nothing there once the entry is deleted; a quit that is not a
    // Don't save keeps the copy, and the next start offers it (edi ADR-0052, "The recovery copy").
    void anUntitledProjectKeepsARecoveryCopyUntilItIsDeleted() {
        QFETCH(QString, end);
        QTemporaryDir data, places;
        QVERIFY(data.isValid() && places.isValid());
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());
        const QDir recovery(data.filePath(QStringLiteral("recovery")));
        const auto left = [&] { return recovery.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot); };
        const auto title = [](const QString& folder) {
            // An untitled project may hold no structure yet: it opens as one under construction, as Open reads it.
            return QString::fromStdString(
                edi::load_project(folder.toStdString(), edi::ProjectLoadMode::Construction).metadata.title);
        };

        auto session = std::make_unique<Session>(nullptr);
        QVERIFY(session->recoveryOffers().isEmpty());
        QVERIFY(session->startUntitledProject());
        session->project()->setTitle(QStringLiteral("Kept 4711"));
        QTRY_VERIFY_WITH_TIMEOUT(session->recovery_ && session->recovery_->idle() &&
                                     QFileInfo::exists(session->recovery_->project() + QStringLiteral("/project.edi")),
                                 30000);
        RecoveryEntry* const entry = session->recovery_.get();  // the session's own: a quit lets it go
        const QString id = entry->id();
        QCOMPARE(title(entry->project()), QStringLiteral("Kept 4711"));
        QVERIFY(RecoveryEntry::claimLeft().empty());  // held by this app: never offered elsewhere

        std::atomic<bool> reached{false}, go{false};
        entry->before_put_for_test = [&reached, &go, entry] {
            reached = true;
            while (!go && !entry->closed()) std::this_thread::yield();
        };
        session->project()->setTitle(QStringLiteral("Held 4712"));
        QTRY_VERIFY_WITH_TIMEOUT(reached.load(), 30000);
        const auto gone = [&] { return left().isEmpty(); };
        if (end == QLatin1String("named")) {
            QVERIFY2(session->createProject(QStringLiteral("named"), {}, places.filePath(QStringLiteral("named"))),
                     qPrintable(session->lastError()));
            QVERIFY(!session->untitled());
            QTRY_VERIFY_WITH_TIMEOUT(entry->idle() && gone(), 30000);
            return;
        }
        if (end == QLatin1String("closed")) {
            session->discardKeptChanges();
            session->closeProject();
            QVERIFY(!session->hasProject());
            QTRY_VERIFY_WITH_TIMEOUT(entry->idle() && gone(), 30000);
            return;
        }
        if (end == QLatin1String("quit after Don't save")) {
            session->discardKeptChanges();
            session.reset();
            QVERIFY2(gone(), qPrintable(left().join(QStringLiteral(", "))));
            return;
        }
        go = true;
        session.reset();  // a quit waits for the write it held
        QCOMPARE(left(), QStringList({id, id + QStringLiteral(".lock")}));
        session = std::make_unique<Session>(nullptr);
        QCOMPARE(session->recoveryOffers().size(), 1);
        QCOMPARE(session->recoveryOffers().at(0).id, id);
        if (end == QLatin1String("quit, then discarded")) {
            // Discard returns while the deletion is held on the entry's thread, and the folder goes after.
            std::atomic<bool> removing{false}, release{false};
            const auto releaseAtEnd = qScopeGuard([&release] { release = true; });
            session->recovery_offers_.front()->before_remove_for_test = [&removing, &release] {
                removing = true;
                while (!release) std::this_thread::yield();
            };
            session->discardRecovery(id);
            QVERIFY(session->recoveryOffers().isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(removing.load(), 30000);
            QVERIFY(!gone());
            release = true;
            QTRY_VERIFY_WITH_TIMEOUT(gone(), 30000);
            return;
        }
        if (end == QLatin1String("quit, then kept for later")) {
            session->keepRecoveryForLater(id);
            QVERIFY(session->recoveryOffers().isEmpty());
            session = std::make_unique<Session>(nullptr);
            QCOMPARE(session->recoveryOffers().size(), 1);
            return;
        }
        QVERIFY2(session->openRecovery(id), qPrintable(session->lastError()));
        ProjectViewModel& project = *session->project();
        QVERIFY(session->untitled() && project.modified() && !project.canUndo());
        QCOMPARE(project.title(), QStringLiteral("Held 4712"));
        QVERIFY(session->recoveryOffers().isEmpty());
        QCOMPARE(session->recovery_.get() != nullptr ? session->recovery_->id() : QString(), id);
        project.setTitle(QStringLiteral("Again 4713"));
        QTRY_VERIFY_WITH_TIMEOUT(
            session->recovery_->idle() && title(session->recovery_->project()) == QStringLiteral("Again 4713"), 30000);
        QVERIFY2(session->createProject(QStringLiteral("named"), {}, places.filePath(QStringLiteral("named"))),
                 qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(gone(), 30000);
    }

    // A recovery copy of a fitted project opens with no history, though opening the same folder rebuilds its fit's
    // step.
    // An entry whose stopped write cannot be put right yet is kept and not offered, then offered once it can be.
    void aRecoveryCopyOpensWithNoHistoryAndIsNeverDeletedUnrepaired() {
        QTemporaryDir data, copy;
        QVERIFY(data.isValid() && !lbcoCopy(copy).isEmpty());
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());
        QString id, folder;
        double fitted = 0.0;
        {
            Session session(nullptr);
            QVERIFY(session.openProject(QUrl::fromLocalFile(copy.path())));
            ProjectViewModel& project = *session.project();
            FitViewModel& fit = *project.fit();
            QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 30000);
            bool done = false;
            fit.startNative([&done](const edi::FitReport&, bool) { done = true; });
            QTRY_VERIFY_WITH_TIMEOUT(done && !fit.running() && project.readyForEdit(), 240000);
            QVERIFY(project.parameterNamed(QStringLiteral("lbco.cell.length_a"))->value() != 0.0);
            const auto entry = RecoveryEntry::create();
            QVERIFY(entry);
            entry->write(project.project());
            entry->join();
            id = entry->id();
            folder = entry->project();
        }
        // Opened as a folder, the fit's step is rebuilt from the start values the copy keeps.
        {
            Session plain(nullptr);
            QVERIFY(plain.openProjectCopy(QUrl::fromLocalFile(folder)));
            QVERIFY(plain.project()->canUndo());
            fitted = plain.project()->parameterNamed(QStringLiteral("lbco.cell.length_a"))->value();  // as saved
        }

        // A write stopped between its two renames: the copy is beside the folder as .earlier. While the entry's folder
        // refuses the rename that puts it back, a start keeps it as it is and does not offer it.
        const QString entryDir = QFileInfo(folder).absolutePath();
        const QString earlierDir = entryDir + QStringLiteral("/.earlier");
        QVERIFY(QDir().rename(folder, earlierDir));
        {
            RecoveryFolderRefusal refusal(entryDir);
            QVERIFY2(refusal.refuse(), recoveryRefusalFailure);
            Session refused(nullptr);
            QVERIFY(refused.recoveryOffers().isEmpty());
            QVERIFY(refusal.restore());
        }
        QVERIFY(QFileInfo::exists(earlierDir + QStringLiteral("/project.edi")));

        // At a later start the rename is allowed: the earlier copy comes back, is offered, and opens with no history.
        Session session(nullptr);
        QCOMPARE(session.recoveryOffers().size(), 1);
        // Whoever hears of the project first finds it untitled, modified, with no history and owning its entry.
        int heard = 0;
        bool firstHeard = false;
        connect(&session, &Session::projectChanged, &session, [&] {
            if (heard++ > 0 || session.project() == nullptr) return;
            const ProjectViewModel& opened = *session.project();
            firstHeard = session.untitled() && opened.modified() && !opened.canUndo() && !opened.canRedo() &&
                         session.recovery_ && session.recovery_->id() == id && session.recovery_offers_.empty();
        });
        QVERIFY2(session.openRecovery(id), qPrintable(session.lastError()));
        QVERIFY(heard > 0 && firstHeard);
        ProjectViewModel& project = *session.project();
        QVERIFY(session.untitled() && project.modified());
        QVERIFY(!project.canUndo() && !project.canRedo());
        QCOMPARE(project.parameterNamed(QStringLiteral("lbco.cell.length_a"))->value(), fitted);
    }

    // Deleting a recovery copy waits for no write: a write under way when it is deleted puts nothing in place.
    void closingARecoveryCopyWaitsForNoWrite() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());
        const auto entry = RecoveryEntry::create();
        QVERIFY(entry);
        std::atomic<bool> reached{false}, go{false};
        entry->before_put_for_test = [&reached, &go] {
            reached = true;
            while (!go) std::this_thread::yield();
        };
        entry->write(edi::empty_project("untitled", {}));
        QTRY_VERIFY_WITH_TIMEOUT(reached.load(), 30000);
        entry->close();  // returns while the write is held
        QVERIFY(!go && !entry->idle());
        go = true;
        const QDir recovery(data.filePath(QStringLiteral("recovery")));
        QTRY_VERIFY_WITH_TIMEOUT(entry->idle(), 30000);
        QVERIFY2(recovery.isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
                 qPrintable(recovery.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).join(", ")));
    }

    // Deleting a recovery copy shares one boundary with putting a copy in place: a write that has not put its copy
    // there when close returns never does, and one putting it there is done before close returns. Either way no later
    // start offers the copy, whatever a stop leaves; the same folder before the close is offered. A deletion that
    // cannot be marked on disk says so, and a later close marks it.
    void aClosedRecoveryCopyIsNeverPutInPlaceOrOfferedAfterAStop() {
        QTemporaryDir data, before, atClose, afterClose, between;
        QVERIFY(data.isValid() && before.isValid() && atClose.isValid() && afterClose.isValid() && between.isValid());
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());
        const QString recoveryRoot = data.filePath(QStringLiteral("recovery"));
        const auto snapshot = [&recoveryRoot](const QTemporaryDir& into) {
            std::error_code ec;
            std::filesystem::copy(recoveryRoot.toStdString(), into.filePath(QStringLiteral("recovery")).toStdString(),
                                  std::filesystem::copy_options::recursive, ec);
            return !ec;
        };
        const auto holds = [](const QString& project, const char* name) {
            QFile file(project + QStringLiteral("/project.edi"));
            return file.open(QIODevice::ReadOnly) && file.readAll().contains(name);
        };
        const auto empty = [](const QString& folder) {
            return QDir(folder).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
        };

        // Held before it decides: close returns at once, and the write puts nothing in place.
        auto entry = RecoveryEntry::create();
        QVERIFY(entry);
        entry->write(edi::empty_project("first-4801", {}));
        entry->join();
        QVERIFY(holds(entry->project(), "first-4801"));
        QVERIFY(snapshot(before));
        std::atomic<bool> reached{false}, go{false}, published{false};
        const auto releaseAtEnd = qScopeGuard([&go] { go = true; });
        entry->before_put_for_test = [&reached, &go] {
            reached = true;
            while (!go) std::this_thread::yield();
        };
        entry->after_put_for_test = [&published] { published = true; };
        entry->write(edi::empty_project("second-4802", {}));
        QTRY_VERIFY_WITH_TIMEOUT(reached.load(), 30000);
        QVERIFY(entry->close());
        QVERIFY(!go && !entry->idle());
        QVERIFY(snapshot(atClose));
        go = true;
        QTRY_VERIFY_WITH_TIMEOUT(entry->idle() && entry->removed(), 30000);
        QVERIFY(!published.load());
        QVERIFY(empty(recoveryRoot));

        // Held between its two renames: close waits for them, so the copy is in place before close returns.
        entry = RecoveryEntry::create();
        QVERIFY(entry);
        entry->write(edi::empty_project("third-4803", {}));
        entry->join();
        reached = go = published = false;
        entry->during_put_for_test = [&] {
            reached = true;
            (void)snapshot(between);
            while (!go) std::this_thread::yield();
        };
        entry->after_put_for_test = [&published] { published = true; };
        std::atomic<bool> copied{false};
        entry->before_remove_for_test = [&] { copied = snapshot(afterClose); };  // as a stop before the deletion
        entry->write(edi::empty_project("fourth-4804", {}));
        QTRY_VERIFY_WITH_TIMEOUT(reached.load(), 30000);
        std::atomic<bool> closed{false};
        std::thread closer([&] { closed = entry->close(); });
        QTest::qWait(200);
        QVERIFY(!closed.load());  // waits for the renames it would otherwise race
        go = true;
        closer.join();
        QVERIFY(closed.load() && published.load());
        QTRY_VERIFY_WITH_TIMEOUT(entry->idle() && entry->removed() && empty(recoveryRoot), 30000);
        QVERIFY(copied.load() && holds(afterClose.filePath(QStringLiteral("recovery/")) + entry->id() +
                                           QStringLiteral("/project"), "fourth-4804"));

        for (const QTemporaryDir* stopped : {&before, &atClose, &afterClose, &between}) {
            qputenv("EDI_APP_DATA_DIR", stopped->path().toUtf8());
            const QString left = stopped->filePath(QStringLiteral("recovery"));
            const auto offered = RecoveryEntry::claimLeft();
            if (stopped == &before) {
                QCOMPARE(offered.size(), std::size_t{1});
                QVERIFY(holds(offered.front()->project(), "first-4801"));
            } else if (stopped == &between) {
                // Stopped between the renames, before the close: the earlier copy comes back and is offered.
                QCOMPARE(offered.size(), std::size_t{1});
                QVERIFY(holds(offered.front()->project(), "third-4803"));
            } else {
                QVERIFY(offered.empty());
                QTRY_VERIFY2_WITH_TIMEOUT(empty(left), qPrintable(QDir(left).entryList(QDir::AllEntries | QDir::Hidden |
                                                                                     QDir::NoDotAndDotDot).join(", ")),
                                          30000);
            }
        }
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());

        // The mark cannot be written: close says so, the copy stays, and a later close marks it.
        entry = RecoveryEntry::create();
        QVERIFY(entry);
        entry->write(edi::empty_project("fifth-4805", {}));
        entry->join();
        RecoveryFolderRefusal refusal(recoveryRoot);
        QVERIFY2(refusal.refuse(), recoveryRefusalFailure);
        QVERIFY(!entry->close());
        QTRY_VERIFY_WITH_TIMEOUT(entry->idle(), 30000);
        QVERIFY(!entry->removed() && holds(entry->project(), "fifth-4805"));
        QVERIFY(refusal.restore());
        QVERIFY(entry->close());
        QTRY_VERIFY_WITH_TIMEOUT(entry->idle() && entry->removed() && empty(recoveryRoot), 30000);
    }

    // A write whose copy cannot be put in place, nor the earlier copy put back, leaves that earlier copy beside the
    // folder: it is never deleted, and the next write puts it back before it replaces it.
    void aRefusedRecoveryWriteKeepsTheEarlierCopy() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());
        const auto holds = [](const QString& project, const char* name) {
            QFile file(project + QStringLiteral("/project.edi"));
            return file.open(QIODevice::ReadOnly) && file.readAll().contains(name);
        };
        const auto entry = RecoveryEntry::create();
        QVERIFY(entry);
        entry->write(edi::empty_project("old-4901", {}));
        entry->join();
        QVERIFY(holds(entry->project(), "old-4901"));
        const QString folder = QFileInfo(entry->project()).absolutePath();
        const QString earlier = folder + QStringLiteral("/.earlier");
        RecoveryFolderRefusal refusal(folder);
        bool refusedWrites = false;
        const auto refuseDuringPut = [&] { refusedWrites = refusal.refuse(); };

        // Refused between the two renames: neither the new copy nor the earlier one can be put at the copy's place.
        entry->during_put_for_test = refuseDuringPut;
        entry->write(edi::empty_project("new-4902", {}));
        entry->join();
        entry->during_put_for_test = nullptr;
        QVERIFY2(refusedWrites, recoveryRefusalFailure);
        QVERIFY(!QFileInfo::exists(entry->project()));
        QVERIFY(holds(earlier, "old-4901"));
        // Still refused at the next write: the earlier copy stays.
        entry->write(edi::empty_project("next-4903", {}));
        entry->join();
        QVERIFY(holds(earlier, "old-4901"));

        // Allowed again: the next write puts the earlier copy back first, so it is the one set aside as it publishes.
        QVERIFY(refusal.restore());
        bool earlierKept = false;
        entry->during_put_for_test = [&] { earlierKept = holds(earlier, "old-4901"); };
        entry->write(edi::empty_project("last-4904", {}));
        entry->join();
        QVERIFY(earlierKept);
        QVERIFY(holds(entry->project(), "last-4904"));
        QVERIFY(!QFileInfo::exists(earlier));

        // Refused again, so only the earlier copy is left; a write that started before the entry is deleted never
        // puts it back afterwards.
        refusedWrites = false;
        entry->during_put_for_test = refuseDuringPut;
        entry->write(edi::empty_project("refused-4905", {}));
        entry->join();
        entry->during_put_for_test = nullptr;
        QVERIFY2(refusedWrites, recoveryRefusalFailure);
        QVERIFY(refusal.restore());
        QVERIFY(!QFileInfo::exists(entry->project()) && holds(earlier, "last-4904"));
        std::atomic<bool> reached{false}, go{false}, restored{true};
        const auto releaseAtEnd = qScopeGuard([&go] { go = true; });
        entry->before_put_for_test = [&reached, &go] {
            reached = true;
            while (!go) std::this_thread::yield();
        };
        entry->before_remove_for_test = [&] { restored = QFileInfo::exists(entry->project()); };
        entry->write(edi::empty_project("late-4906", {}));
        QTRY_VERIFY_WITH_TIMEOUT(reached.load(), 30000);
        QVERIFY(entry->close());
        go = true;
        QTRY_VERIFY_WITH_TIMEOUT(entry->idle() && entry->removed(), 30000);
        QVERIFY(!restored.load());
    }

    // The offer at start, as the window shows it. A copy that cannot be opened says so once, in the offer, naming
    // its folder; OK or Escape keep it and let go of its lock, so another app can take it, and the next copy is
    // asked. A Discard that cannot be recorded says so and waits for OK. Both notices name the whole folder, at the
    // window's smallest supported width too.
    void theRecoveryOfferSaysWhatItCouldNotDo() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        // A long folder, wider than the smallest window.
        const QString home = data.filePath(QStringLiteral("a folder name long enough to wrap in a narrow window"));
        QVERIFY(QDir().mkpath(home));
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", home.toUtf8());
        QString intact, damaged;
        {
            const auto first = RecoveryEntry::create();
            QVERIFY(first);
            first->write(edi::empty_project("intact-4911", {}));
            first->join();
            intact = first->id();
            const auto second = RecoveryEntry::create();
            QVERIFY(second);
            second->write(edi::empty_project("damaged-4912", {}));
            second->join();
            damaged = second->id();
            QFile file(second->project() + QStringLiteral("/project.edi"));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write("not a project\n") > 0);
            // The newer copy, asked first.
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(60), QFileDevice::FileModificationTime));
        }  // a stop: both are left for the next start

        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QCOMPARE(session->recoveryOffers().size(), 2);
        QHash<QString, QString> folders;
        for (const RecoveryOffer& offer : session->recoveryOffers())
            folders.insert(offer.id, offer.folder);
        QSignalSpy failed(session, &Session::loadFailed);
        // The real window, created and then shown as the app shows it.
        QQmlComponent component(&engine);
        component.loadFromModule("edi.app", "Main");
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->setProperty("visible", true);
        window->setProperty("width", window->property("minimumWidth"));
        const auto find = [&](const QString& name) -> QObject* {
            auto* offer = window->findChild<QObject*>(QStringLiteral("recovery"));
            if (offer == nullptr || name.isEmpty()) return offer;
            auto* button = offer->findChild<QObject*>(name);
            return button != nullptr && button->property("visible").toBool() ? button : nullptr;
        };
        QTRY_VERIFY_WITH_TIMEOUT(find({}) != nullptr, 30000);
        QObject* const dialog = find({});
        const auto asking = [&](const QString& id, const char* state) {
            return dialog->property("opened").toBool() && dialog->property("offerId").toString() == id &&
                   (state == nullptr ? !dialog->property("notice").toBool() : dialog->property(state).toBool());
        };
        const auto press = [&](const char* name) {
            QObject* button = nullptr;
            return QTest::qWaitFor([&] { return (button = find(QStringLiteral("recovery.") + QLatin1String(name))); },
                                   30000) &&
                   QMetaObject::invokeMethod(button, "click");
        };
        // The notice lies inside the window, names the whole folder within its own width, and its OK can be reached.
        const auto namesItsFolder = [&](const QString& id) {
            const double room = window->property("width").toDouble();
            const double left = dialog->property("x").toDouble();
            if (left < 0 || left + dialog->property("width").toDouble() > room) return false;
            auto* folder = qobject_cast<QQuickItem*>(dialog->findChild<QObject*>(QStringLiteral("recovery.folder")));
            auto* ok = qobject_cast<QQuickItem*>(find(QStringLiteral("recovery.ok")));
            if (folder == nullptr || ok == nullptr || !folder->isVisible()) return false;
            if (folder->property("text").toString() != folders.value(id) || folders.value(id).isEmpty()) return false;
            if (folder->property("contentWidth").toDouble() > folder->width() + 0.5) return false;
            const auto* content = qobject_cast<QQuickWindow*>(window.data())->contentItem();
            const QRectF button = ok->mapRectToItem(content, QRectF(0, 0, ok->width(), ok->height()));
            const QRectF named = folder->mapRectToItem(content, QRectF(0, 0, folder->width(), folder->height()));
            return QRectF(0, 0, room, content->height()).contains(button) &&
                   QRectF(0, 0, room, content->height()).contains(named);
        };

        // The damaged copy: Open fails, and the offer itself says so, once.
        QTRY_VERIFY_WITH_TIMEOUT(asking(damaged, nullptr), 30000);
        QVERIFY(press("open"));
        QTRY_VERIFY_WITH_TIMEOUT(asking(damaged, "failed"), 30000);
        QTRY_VERIFY_WITH_TIMEOUT(namesItsFolder(damaged), 30000);
        QCOMPARE(failed.count(), 0);
        QVERIFY(session->lastError().contains(damaged));
        // Escape keeps it as OK does: its lock is let go, so another app can take it.
        QTest::keyClick(qobject_cast<QQuickWindow*>(window.data()), Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(asking(intact, nullptr), 30000);
        {
            const auto taken = RecoveryEntry::claimLeft();
            QCOMPARE(taken.size(), std::size_t{1});
            QCOMPARE(taken.front()->id(), damaged);
        }

        // The intact copy: its Discard cannot be recorded, and the offer says so and waits.
        const QString root = home + QStringLiteral("/recovery");
        RecoveryFolderRefusal refusal(root);
        QVERIFY2(refusal.refuse(), recoveryRefusalFailure);
        QVERIFY(press("discard"));
        QTRY_VERIFY_WITH_TIMEOUT(asking(intact, "refused"), 30000);
        QTRY_VERIFY_WITH_TIMEOUT(namesItsFolder(intact), 30000);
        for (int turn = 0; turn < 10; ++turn) QCoreApplication::processEvents();
        QVERIFY(asking(intact, "refused"));  // until OK
        QVERIFY(press("ok"));
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("opened").toBool(), 30000);
        QVERIFY(refusal.restore());

        // A copy with no readable time is offered without one, not with an empty time.
        dialog->setProperty("refused", false);
        dialog->setProperty("written", QVariant());
        QString message;
        QVERIFY(QMetaObject::invokeMethod(dialog, "message", Q_RETURN_ARG(QString, message)));
        QVERIFY2(!message.contains(QStringLiteral("<b></b>")) && message.contains(QStringLiteral("can be opened")),
                 qPrintable(message));
    }

    // Opening one of three copies keeps the other two for the next start: both locks go at once, so another app
    // can take both while this one keeps the opened copy's.
    void openingOneRecoveryCopyLetsGoOfEveryOther() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());
        QStringList ids;  // oldest first
        for (int i = 0; i < 3; ++i) {
            const auto entry = RecoveryEntry::create();
            QVERIFY(entry);
            entry->write(edi::empty_project(QStringLiteral("copy-%1").arg(i).toStdString(), {}));
            entry->join();
            ids.append(entry->id());
            QFile file(entry->project() + QStringLiteral("/project.edi"));
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(qint64{60} * i), QFileDevice::FileModificationTime));
        }  // a stop: all three are left for the next start

        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QCOMPARE(session->recoveryOffers().size(), 3);
        QQmlComponent component(&engine);
        component.loadFromModule("edi.app", "Main");
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->setProperty("visible", true);
        const auto recovery = [&window] { return window->findChild<QObject*>(QStringLiteral("recovery")); };
        QTRY_VERIFY_WITH_TIMEOUT(recovery() != nullptr, 30000);
        QObject* const dialog = recovery();
        // The newest copy is asked first, and opened.
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool() &&
                                     dialog->property("offerId").toString() == ids.at(2),
                                 30000);
        const auto opener = [dialog] { return dialog->findChild<QObject*>(QStringLiteral("recovery.open")); };
        QTRY_VERIFY_WITH_TIMEOUT(opener() != nullptr && opener()->property("visible").toBool(), 30000);
        QObject* const open = opener();
        QVERIFY(QMetaObject::invokeMethod(open, "click"));
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("opened").toBool(), 30000);
        QTRY_VERIFY_WITH_TIMEOUT(session->recoveryOffers().isEmpty(), 30000);
        QVERIFY2(session->lastError().isEmpty(), qPrintable(session->lastError()));

        // Another app takes both others, and not the one this app opened.
        const auto taken = RecoveryEntry::claimLeft();
        QStringList takenIds;
        for (const auto& entry : taken) takenIds.append(entry->id());
        takenIds.sort();
        QStringList others{ids.at(0), ids.at(1)};
        others.sort();
        QCOMPARE(takenIds, others);
    }

    // Keep working at a tutorial's end closes the project it set aside without saving: that project's recovery copy is
    // deleted, as any such close's is, and no later start offers it.
    void keepWorkingDeletesTheSetAsideProjectsRecoveryCopy() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());
        const QDir recovery(data.filePath(QStringLiteral("recovery")));
        {
            Session session(nullptr);
            QVERIFY(session.startUntitledProject());
            session.project()->setTitle(QStringLiteral("Earlier 4901"));
            const auto written = [&session] {
                return session.recovery_ && session.recovery_->idle() &&
                       QFileInfo::exists(session.recovery_->project() + QStringLiteral("/project.edi"));
            };
            QTRY_VERIFY_WITH_TIMEOUT(written(), 30000);
            const std::weak_ptr<RecoveryEntry> earlier = session.recovery_;
            QVERIFY2(session.setProjectAside(), qPrintable(session.lastError()));
            QVERIFY(session.hasProjectSetAside() && !session.recovery_);
            QVERIFY(QFileInfo::exists(earlier.lock()->project()));  // kept with the project set aside
            session.dropProjectSetAside();
            const auto retired = [&earlier] {
                return !earlier.expired() && earlier.lock()->closed() && earlier.lock()->removed();
            };
            QTRY_VERIFY_WITH_TIMEOUT(retired(), 30000);
            QVERIFY2(recovery.isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
                     qPrintable(recovery.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).join(", ")));
        }
        Session later(nullptr);
        QVERIFY(later.recoveryOffers().isEmpty());
    }

    // While the assistant works on a trial an untitled project gets no recovery copy, as Save refuses it, and no tutorial
    // sets it aside; both go on once the trial has ended.
    void noRecoveryCopyAndNoTutorialDuringATrial() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] { qputenv("EDI_APP_DATA_DIR", oldData); });
        qputenv("EDI_APP_DATA_DIR", data.path().toUtf8());
        Session session(nullptr);
        QVERIFY(session.startUntitledProject());
        ProjectViewModel& project = *session.project();
        FitViewModel& fit = *project.fit();
        fit.accepted_fit_ = std::make_shared<const edi::Project>(project.project());
        fit.accepted_step_ = project.newestStep();
        fit.manual_since_accepted_ = false;
        fit.setAssistantBusy(true);
        project.openTrial();
        fit.markCandidate(11);
        QVERIFY(fit.trialOpen());
        QVERIFY(!project.saveRefusal().isEmpty());
        project.modified_ = true;
        session.keepRecoveryCopy();
        QVERIFY(!session.recovery_);
        QVERIFY(session.recovery_timer_->isActive());
        QVERIFY(!session.setProjectAside());
        QVERIFY2(session.lastError().contains(QStringLiteral("assistant")), qPrintable(session.lastError()));
        QVERIFY(session.project() == &project && !session.hasProjectSetAside());
        fit.setAssistantBusy(false);
        QVERIFY(!fit.trialOpen());
        session.keepRecoveryCopy();
        QVERIFY(session.recovery_ != nullptr);
        QVERIFY2(session.setProjectAside(), qPrintable(session.lastError()));
    }

    // A scan the assistant starts takes its trial over only at its first result file: admitted, it has not
    // changed a result file yet.
    void aScanFitTakesTheTrialAtItsFirstResult() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential"));
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi",
                                     "experiments/scan/01.xy", "experiments/scan/02.xy", "analysis/analysis.edi"}) {
            const auto target = root.filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(source.filePath(QString::fromUtf8(relative)), target));
        }
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(root.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        FitViewModel& fit = *project.fit();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 30000);
        fit.accepted_fit_ = std::make_shared<const edi::Project>(project.project());
        fit.accepted_step_ = project.newestStep();
        fit.manual_since_accepted_ = false;
        fit.setAssistantBusy(true);
        project.openTrial();
        fit.markCandidate(11);
        QVERIFY(project.history_.trial_open());
        const std::uint64_t attempt = fit.beginAttempt();
        bool done = false;
        fit.startNative([&done](const edi::FitReport&, bool) { done = true; }, attempt, 11);
        QVERIFY(fit.nativeRunning());
        QVERIFY(!fit.nativeFitSettles(attempt));  // a worker took it, no result file yet
        QTRY_VERIFY_WITH_TIMEOUT(done, 60000);
        QVERIFY(fit.nativeFitSettles(attempt));
        fit.setAssistantBusy(false);
    }

    // Files of a scan are taken several at a time. When the row of one is refused, the counts of the files before it
    // are shown first and nothing after the refusal (ADR-0026).
    void theFilesBeforeARefusedOneAreShownFirst() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        std::error_code copied;
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential",
                              std::filesystem::path(root.path().toStdString()),
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, copied);
        QVERIFY2(!copied, copied.message().c_str());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(root.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        FitViewModel& fit = *project.fit();
        const auto settled = [&] { return !fit.running() && !project.calculating() && project.readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
        fit.start();
        QTRY_VERIFY_WITH_TIMEOUT(settled() && fit.scan_.processed() == 2, 60000);
        QFile results(root.filePath("analysis/results.csv"));
        QVERIFY(results.open(QIODevice::ReadOnly));
        const auto lines = QString::fromUtf8(results.readAll()).split('\n', Qt::SkipEmptyParts);
        QVERIFY(lines.size() >= 3 && !lines[1].contains('"'));
        edi::ScanFileRecord good, bad;
        for (const QString& cell : lines[1].trimmed().split(',')) good.cells.push_back(cell.toStdString());
        good.file_name = "01.xy";
        good.converged = true;
        bad = good;
        for (std::string& cell : bad.cells) cell = "none";

        ScanSummary fresh;
        fresh.files = 2;
        fit.setScanCounts(fresh, {});
        QStringList order;
        connect(&fit, &FitViewModel::scanTextChanged, this, [&] { order << "counts"; });
        connect(&project, &ProjectViewModel::lastErrorChanged, this, [&] { order << "reason"; });
        connect(&fit, &FitViewModel::resultsUnreadable, this, [&] { order << "refused"; });
        fit.filesCompleted({good, bad});
        QCOMPARE(order, QStringList({"counts", "reason", "refused"}));
        QCOMPARE(fit.scan_.ok, 1);
        fit.filesCompleted({good});
        QCOMPARE(order.size(), 3);
    }

    // Requests that replace the project are one order: the newest wins whichever is read first. An example asked for
    // after a browser Open makes that Open's late read inert; a browser Open after an example makes the example's.
    void aNewerExampleOrOpenWinsInEitherOrder() {
        QTemporaryDir source, dir, places;
        QVERIFY(source.isValid() && dir.isValid() && places.isValid());
        const QString archive = source.filePath(QStringLiteral("project.zip"));
        const QString fixture =
            QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/project_archive/pd-neut-cwl_cosio-d20_scan-3f.zip");
        QVERIFY(QFile::copy(fixture, archive));
        QFile bytesFile(archive);
        QVERIFY(bytesFile.open(QIODevice::ReadOnly));
        const QByteArray bytes = bytesFile.readAll();
        bytesFile.close();
        const QString id = QStringLiteral("pd-neut-cwl_cosio-d20_scan-213f");
        const QString sha = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        const QJsonObject file{{"path", "project.zip"}, {"format", "zip"}, {"bytes", bytes.size()}, {"sha256", sha}};
        const QJsonObject entry{
            {"id", id}, {"kind", "project"}, {"name", "A scan example"}, {"files", QJsonArray{file}}};
        QFile index(source.filePath(QStringLiteral("index.json")));
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.write(
            QJsonDocument(QJsonObject{{"schema", "edi-data-index/1"}, {"entries", QJsonArray{entry}}}).toJson());
        index.close();
        const QByteArray oldSources = qgetenv("EDI_ONLINE_SOURCES");
        const auto restoreSources = qScopeGuard([&] { qputenv("EDI_ONLINE_SOURCES", oldSources); });
        qputenv("EDI_ONLINE_SOURCES",
                ("easydiffraction=" + QUrl::fromLocalFile(source.path()).toString() + "/").toUtf8());

        const QString made = refusingSimulationCopy(dir.path(), false);
        QVERIFY2(made.isEmpty(), qPrintable(made));
        const QString next = places.filePath(QStringLiteral("next"));
        const QString made_next = refusingSimulationCopy(next, false);
        QVERIFY2(made_next.isEmpty(), qPrintable(made_next));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 60000);
        QString staged;
        WebStorage::Answer answer;
        WebStorage& storage = *WebStorage::instance();
        storage.opener_ = [&](const QString& root, WebStorage::Answer given) {
            staged = root;
            answer = std::move(given);
        };
        const auto cleared = qScopeGuard([&] { storage.opener_ = nullptr; });
        QJSEngine engine;
        engine.globalObject().setProperty(QStringLiteral("picks"), engine.newArray());
        const QJSValue picked = engine.evaluate(QStringLiteral("(function (pick) { picks.push(pick); })"));
        const auto last = [&] {
            const QJSValue picks = engine.globalObject().property(QStringLiteral("picks"));
            const int count = picks.property(QStringLiteral("length")).toInt();
            return count == 0 ? 0 : picks.property(static_cast<quint32>(count - 1)).toInt();
        };
        WebStorageAnswer chosen;
        chosen.ok = true;
        chosen.kind = QStringLiteral("folder");
        chosen.key = QStringLiteral("next");
        chosen.name = QStringLiteral("next");
        chosen.path = next;
        QSignalSpy finished(&session, &Session::exampleOpenFinished);

        // The Open first, then the example: the Open's read arrives while the example is read, and opens nothing.
        const QPointer<ProjectViewModel> first(session.project());
        session.pickWebProject(QStringLiteral("folder"), picked);
        QVERIFY(answer);
        QVERIFY(session.openExample(id));
        const QString root = staged;
        answer(chosen);
        QVERIFY(!session.picked_web_);
        QVERIFY(!QDir(root).exists());
        QCOMPARE(session.project(), first.data());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 30000);
        QVERIFY2(finished.at(0).at(1).toBool(), qPrintable(session.lastError()));
        const QPointer<ProjectViewModel> example(session.project());
        QVERIFY(example && example != first);
        QTRY_VERIFY_WITH_TIMEOUT(example->readyForEdit(), 60000);

        // The example first, then the Open: the Open is answered and opens, and the example's read opens nothing.
        QVERIFY(session.openExample(id));
        session.pickWebProject(QStringLiteral("folder"), picked);
        answer(chosen);
        QVERIFY2(session.picked_web_, qPrintable(session.lastError()));
        session.openPickedWebProject(last());
        QTRY_VERIFY_WITH_TIMEOUT(session.project() != nullptr && session.project() != example.data(), 30000);
        const QPointer<ProjectViewModel> opened(session.project());
        // The replacement ended the example quietly, as a Close does; its read, when it comes, opens nothing.
        QVERIFY(!session.openingExample());
        QTest::qWait(2000);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(session.project(), opened.data());
    }

    void aChooserAfterTheClickWaitsForAnother() {
        WebStorage& storage = *WebStorage::instance();
        bool live = false;
        int asked = 0;
        WebStorage::Answer pending;
        storage.activation_ = [&] { return live; };
        storage.picker_ = [&](WebStorage::Answer answer) {
            ++asked;
            pending = std::move(answer);
        };
        const auto cleared = qScopeGuard([&] {
            storage.activation_ = nullptr;
            storage.picker_ = nullptr;
            storage.waiting_clicks_.clear();
        });
        QSignalSpy needed(&storage, &WebStorage::clickNeeded);
        // Save As asks for a folder, or for a file where the browser has no folders: both wait for a click.
        for (const bool folder : {true, false}) {
            const QString kind = folder ? QStringLiteral("folder") : QStringLiteral("file");
            live = false;
            asked = 0;
            needed.clear();
            QStringList answers;
            const auto pick = [&](const QString& name) {
                const WebStorage::Answer told = [&answers, name](const WebStorageAnswer& answer) {
                    answers << name + (answer.cancelled ? QStringLiteral(" cancelled") : QStringLiteral(" answered"));
                };
                if (folder)
                    storage.pickFolder(name, told);
                else
                    storage.pickFile(name, {}, told);
            };
            // The folder chooser's message names no project; the file chooser's names the file.
            const auto asks = [&](const QString& name) {
                const QString message = needed.last().at(0).toString();
                return folder ? message == QStringLiteral("Choose the folder to save in") : message.contains(name);
            };
            pick(QStringLiteral("first"));
            pick(QStringLiteral("second"));
            QCOMPARE(asked, 0);
            QCOMPARE(needed.count(), 1);
            QVERIFY2(asks(QStringLiteral("first")), qPrintable(kind));
            storage.clicked();
            QCOMPARE(asked, 1);
            QCOMPARE(needed.count(), 2);
            QVERIFY2(asks(QStringLiteral("second")), qPrintable(kind));
            WebStorageAnswer chosen;
            chosen.ok = true;
            pending(chosen);
            storage.declineClick();
            QCOMPARE(asked, 1);
            QCOMPARE(answers, (QStringList{QStringLiteral("first answered"), QStringLiteral("second cancelled")}));
            storage.clicked();  // nothing waits
            QCOMPARE(asked, 1);
            live = true;
            pick(QStringLiteral("third"));
            QCOMPARE(asked, 2);
            QCOMPARE(needed.count(), 2);
            pending(chosen);
            QCOMPARE(answers.last(), QStringLiteral("third answered"));
            QVERIFY(storage.waiting_clicks_.empty());
        }

        // A declined chooser is told so, and one whose export ended with it is dropped unasked: the browser's
        // downloads of a tutorial's files or a pattern archive report a save only once a chooser has the file.
        live = false;
        bool wanted = true, declined = false;
        int acted = 0;
        storage.onClick(QStringLiteral("one"), [&] { ++acted; }, [&] { declined = true; wanted = false; },
                        [&] { return wanted; });
        storage.onClick(QStringLiteral("two"), [&] { ++acted; }, {}, [&] { return wanted; });
        QCOMPARE(needed.count(), 3);
        storage.declineClick();
        QVERIFY(declined);
        QCOMPARE(needed.count(), 3);  // "two" is not asked for
        QVERIFY(storage.waiting_clicks_.empty());
        storage.onClick(QStringLiteral("three"), [&] { ++acted; }, {}, [&] { return wanted; });
        QVERIFY(storage.waiting_clicks_.empty());
        QCOMPARE(acted, 0);

        // A browser download says it was saved only by how its save chooser ended: written, or cancelled there.
        live = true;
        WebStorageAnswer chooser;
        storage.saver_ = [&](const QByteArray& data, const QString& name, const WebStorage::Answer& answer) {
            QCOMPARE(data, QByteArray("bytes"));
            QCOMPARE(name, QStringLiteral("file.zip"));
            answer(chooser);
        };
        const auto saverCleared = qScopeGuard([&] { storage.saver_ = nullptr; });
        QList<bool> handed;
        const auto save = [&] {
            storage.saveFile("bytes", QStringLiteral("file.zip"), [&handed](bool given) { handed << given; });
        };
        chooser.ok = true;
        save();
        chooser = WebStorageAnswer();
        chooser.cancelled = true;
        save();
        QCOMPARE(handed, QList<bool>({true, false}));
        live = false;  // its click declined: not saved either
        save();
        storage.declineClick();
        QCOMPARE(handed, QList<bool>({true, false, false}));
    }

    void aBrowserSaveAsPicksItsPlaceOnce_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<bool>("copy");
        QTest::addColumn<bool>("refused");
        QTest::addColumn<bool>("late");
        QTest::newRow("folder") << QStringLiteral("folder") << false << false << false;
        QTest::newRow("folder, picked after the calculation") << QStringLiteral("folder") << false << false << true;
        QTest::newRow("a copy as .zip") << QStringLiteral("zip") << true << false << false;
        QTest::newRow("NeXus, the change refused") << QStringLiteral("h5") << false << true << false;
        QTest::newRow("a copy, the change refused") << QStringLiteral("folder") << true << true << false;
    }
    void aBrowserSaveAsPicksItsPlaceOnce() {
        QFETCH(QString, kind);
        QFETCH(bool, copy);
        QFETCH(bool, refused);
        QFETCH(bool, late);
        QTemporaryDir dir, places;
        QVERIFY(dir.isValid() && places.isValid());
        const QString made = refusingSimulationCopy(dir.path(), refused);
        QVERIFY2(made.isEmpty(), qPrintable(made));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 60000);
        const auto scale_of = [](const edi::Project& in) {
            return in.experiments[0]->linked_structures[0]->scale.value.get();
        };
        const double before = scale_of(project.project());

        const QString target = places.filePath(QStringLiteral("picked"));
        int asked = 0, written = 0;
        bool waited = false;
        WebStorage::Answer pick;
        const auto picked = [&] {
            WebStorageAnswer given;
            given.ok = true;
            given.key = QStringLiteral("place-1");
            given.kind = kind == QLatin1String("folder") ? kind : QStringLiteral("zip");
            given.name = QStringLiteral("picked");
            std::exchange(pick, {})(given);
        };
        WebStorage& storage = *WebStorage::instance();
        storage.picker_ = [&](WebStorage::Answer answer) {
            ++asked;
            pick = std::move(answer);
            // A file's picker opens once nothing is waited for any more: answered as a user would, after it opened.
            if (kind != QLatin1String("folder")) QMetaObject::invokeMethod(&session, [&] { picked(); }, Qt::QueuedConnection);
        };
        storage.writer_ = [&](const QString& folder, const WebStorage::Answer& answer) {
            ++written;
            std::filesystem::copy(folder.toStdString(), target.toStdString(), std::filesystem::copy_options::recursive);
            WebStorageAnswer done;
            done.ok = true;
            answer(done);
        };
        const auto restored = qScopeGuard([&storage] { storage.picker_ = nullptr; storage.writer_ = nullptr; });
        QSignalSpy saved(&session, &Session::webSaved), failed(&session, &Session::webSaveFailed);
        const auto click = [&] {
            if (asked != 0 || !project.editUndecided()) return;
            session.saveWebProjectAs(kind, copy);
            waited = project.editUndecided() && asked == (kind == QLatin1String("folder") ? 1 : 0) && written == 0;
            if (!late && pick) picked();
        };
        if (refused) {
            const QUrl data = QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye");
            connect(&project, &ProjectViewModel::canUndoChanged, &project, click, Qt::QueuedConnection);
            QVERIFY(!wait_for_load_answered(project, project.loadData(0, data)));
        } else {
            for (const edi::NamedSlot& slot : edi::named_slots(*project.assistantProject()))
                if (slot.parameter == &project.project().experiments[0]->linked_structures[0]->scale)
                    project.parameterNamed(QString::fromStdString(slot.unique_name))->setValue(before * 2);
            click();
        }
        QVERIFY(waited);
        QTRY_VERIFY_WITH_TIMEOUT(!project.editUndecided() && !project.calculating(), 60000);
        if (late) {
            QCOMPARE(written, 0);
            QVERIFY(pick);
            picked();
        }
        QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 60000);
        QVERIFY2(failed.isEmpty(), qPrintable(failed.value(0).value(0).toString()));
        QCOMPARE(asked, 1);
        QCOMPARE(written, 1);
        const edi::Project held = edi::load_project(target.toStdString());
        QCOMPARE(held.experiments[0]->calculation_only, refused || project.project().experiments[0]->calculation_only);
        const double value = refused ? before : before * 2;
        QVERIFY2(std::abs(scale_of(held) - value) < 1e-4 * value, qPrintable(QString::number(scale_of(held))));
        QCOMPARE(project.modified(), copy && !refused);
    }
    // The browser empties a file when it is picked, so a save that is given up or asks again has picked none.
    void aBrowserSaveStoppedBeforeItIsWrittenPicksNoFile_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("answer");
        QTest::addColumn<bool>("gone");
        QTest::addColumn<int>("files");
        QTest::newRow("given up") << QStringLiteral("zip") << QStringLiteral("cancel") << false << 0;
        QTest::newRow("given up, NeXus") << QStringLiteral("h5") << QStringLiteral("cancel") << false << 0;
        QTest::newRow("data gone") << QStringLiteral("zip") << QStringLiteral("copy") << true << 1;
        QTest::newRow("kept linked") << QStringLiteral("zip") << QStringLiteral("linked") << false << 1;
        QTest::newRow("included") << QStringLiteral("h5") << QStringLiteral("copy") << false << 1;
    }
    void aBrowserSaveStoppedBeforeItIsWrittenPicksNoFile() {
        QFETCH(QString, kind);
        QFETCH(QString, answer);
        QFETCH(bool, gone);
        QFETCH(int, files);
        // A project whose measured data stay linked in a file beside it: a save asks what to do with them.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString from = QString::fromUtf8(EDI_SOURCE_DIR) + "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt_nexus/project";
        const QString data = dir.filePath(QStringLiteral("hrpt.nxs")), project = dir.filePath(QStringLiteral("project"));
        std::filesystem::copy(from.toStdString(), project.toStdString(), std::filesystem::copy_options::recursive);
        QVERIFY(QFile::rename(project + "/data/hrpt.nxs", data));
        QFile experiment(project + "/experiments/hrpt.edi");
        QVERIFY(experiment.open(QIODevice::ReadOnly));
        const QByteArray text = experiment.readAll().replace("_data_source.path data/hrpt.nxs", "_data_source.path ../hrpt.nxs");
        experiment.close();
        QVERIFY(text.contains("../hrpt.nxs") && experiment.open(QIODevice::WriteOnly | QIODevice::Truncate));
        experiment.write(text);
        experiment.close();
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(project)), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->calculating() && session.project()->readyForEdit(), 60000);
        session.project()->setIncludeDataOnSave(QStringLiteral("ask"));

        const auto measured = [](const edi::Project& of) {
            const auto& points = data_of(*of.experiments[0]);
            return std::vector<std::vector<double>>{points.axis(), points.intensity_meas.get(), points.intensity_meas_su.get()};
        };
        const auto original = measured(session.project()->project());
        int picked = 0, written = 0;
        WebStorage& storage = *WebStorage::instance();
        storage.picker_ = [&](const WebStorage::Answer& told) {
            ++picked;
            WebStorageAnswer given;
            given.ok = true;
            given.key = QStringLiteral("place-1");
            given.kind = QStringLiteral("zip");
            given.name = QStringLiteral("picked");
            told(given);
        };
        std::vector<std::vector<double>> saved;
        std::string link;
        storage.writer_ = [&](const QString& folder, const WebStorage::Answer& told) {
            ++written;
            if (gone) {
                const edi::Project held = edi::load_project(folder.toStdString());
                saved = measured(held);
                link = held.experiments[0]->data_path;
            }
            WebStorageAnswer done;
            done.ok = true;
            told(done);
        };
        const auto restored = qScopeGuard([&storage] { storage.picker_ = nullptr; storage.writer_ = nullptr; });
        QSignalSpy asked(&session, &Session::saveDataChoiceNeeded), failed(&session, &Session::webSaveFailed);
        session.saveWebProjectAs(kind, true);
        QTRY_COMPARE_WITH_TIMEOUT(asked.count(), 1, 60000);
        if (gone) QVERIFY(QFile::remove(data));
        session.answerSaveData(asked.at(0).at(0).toInt(), answer);
        QCoreApplication::processEvents();
        if (gone) {
            // The project changed while the question was open, so it is asked again before anything is written.
            QCOMPARE(asked.count(), 2);
            QCOMPARE(picked + written, 0);
            session.answerSaveData(asked.at(1).at(0).toInt(), answer);
            QTRY_COMPARE_WITH_TIMEOUT(written, 1, 60000);
        }
        QCOMPARE(written, files);
        QCOMPARE(picked, files);
        QVERIFY2(failed.isEmpty(), qPrintable(failed.value(0).value(0).toString()));
        QCOMPARE(asked.count(), gone ? 2 : 1);
        if (!gone) return;
        // The copy holds the data read when the project opened, and no link to the missing file.
        QCOMPARE(original.at(0).size(), std::size_t(3098));
        QVERIFY2(saved == original, "The copy holds every measured point with its intensity and uncertainty");
        QVERIFY2(link.empty(), link.c_str());
    }
    // A text that can be read and not calculated: who applied it hears the refusal once, after it went back.
    void aConfirmedTextThatStopsTheCalculationIsNotApplied() {
        QTemporaryDir dir, data;
        QVERIFY(dir.isValid() && data.isValid());
        if (const QString failed = refusingSimulationCopy(dir.path()); !failed.isEmpty()) QFAIL(qPrintable(failed));
        const QString whole = QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye";
        const QString low = data.filePath(QStringLiteral("low.xye"));
        QVERIFY(writeLowAngles(whole, low));
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        const auto ready = [&] { return !project.calculating() && project.readyForEdit() && project.history_.settled(); };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QVERIFY2(wait_for_load_answered(project, project.loadData(0, QUrl::fromLocalFile(low))), qPrintable(project.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        const std::string file = edi::experiment_file(project.project(), project.project().experiments.front()->name);
        QStringList lines = QString::fromStdString(project.savedFile(file)).split(QLatin1Char('\n'));
        // The last measured point again at 120 degrees, where the widths have no value.
        const double last = data_of(*project.project().experiments[0]).axis().back();
        int at = -1;
        for (int i = 0; i < lines.size(); ++i) {
            const QStringList cells = lines[i].simplified().split(QLatin1Char(' '));
            for (const QString& cell : cells)
                if (cells.size() > 2 && std::abs(cell.toDouble() - last) < 1e-9) at = i;
        }
        QVERIFY2(at >= 0, qPrintable(lines.mid(lines.size() - 12).join(QLatin1Char('\n'))));
        QStringList cells = lines[at].simplified().split(QLatin1Char(' '));
        for (QString& cell : cells)
            if (std::abs(cell.toDouble() - last) < 1e-9) cell = QStringLiteral("120.0");
        cells[1] = QStringLiteral("99999");  // its id, the column after the angle
        lines.insert(at + 1, cells.join(QLatin1Char(' ')));
        const QString text = lines.join(QLatin1Char('\n'));
        QJSEngine engine;
        engine.globalObject().setProperty(QStringLiteral("told"), engine.newArray());
        const QJSValue hears = engine.evaluate(QStringLiteral("(function(outcome) { told.push(outcome); })"));
        const auto told = [&] { return engine.globalObject().property(QStringLiteral("told")).toVariant().toStringList(); };
        const std::size_t before = data_of(*project.project().experiments[0]).axis().size();
        const auto revision = project.history_.revision();
        QSignalSpy asked(&project, &ProjectViewModel::oneWayAsked);
        const QString waits = project.applyText(QString::fromStdString(file), text);
        QVERIFY2(project.textApplyAsked(), qPrintable(waits));
        project.whenTextSettled(hears);
        project.answerOneWay(asked.last().at(0).toInt(), true);
        QCOMPARE(data_of(*project.project().experiments[0]).axis().size(), before + 1);
        QVERIFY(project.textApplyAsked());
        QVERIFY(told().isEmpty());  // not before the calculation decides
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        QTRY_COMPARE_WITH_TIMEOUT(told().size(), 1, 60000);
        QVERIFY(!told().first().isEmpty());
        QVERIFY(!project.textApplyAsked());
        QCOMPARE(data_of(*project.project().experiments[0]).axis().size(), before);
        QCOMPARE(project.history_.revision(), revision);
    }
    // Edits whose calculations are all still due hold no more than the history itself may, each held step once.
    void pendingEditsKeepWithinTheBounds() {
        struct Held : edi::History::Extra {
            std::size_t bytes() const noexcept override { return 100; }
        };
        for (const bool by_size : {false, true}) {
            const std::size_t one = [] {
                edi::History::Step step;
                step.extra = std::make_shared<Held>();
                return edi::History::bytes(step);
            }();
            edi::History::Limits limits;
            if (by_size) limits.bytes = 3 * one; else limits.steps = 3;
            edi::History history(limits);
            const auto commit = [&] {
                edi::History::Step step;
                step.extra = std::make_shared<Held>();
                return history.commit(std::move(step));
            };
            const auto ids = [](const std::vector<edi::History::Step>& steps) {
                std::vector<edi::History::Id> out;
                out.reserve(steps.size());
                for (const auto& step : steps) out.push_back(step.id);
                return out;
            };
            using Ids = std::vector<edi::History::Id>;
            const auto a = commit(), b = commit(), c = commit();
            history.settle(c);
            history.undone(c);
            const auto start = history.revision();
            std::vector<edi::History::Id> pending;
            for (int i = 0; i < 40; ++i) {
                QCOMPARE(history.pending_full(), i >= (by_size ? 1 : 3));  // the app takes no more edits then
                pending.push_back(commit());
                QCOMPARE(history.undo_steps().size(), std::size_t(3));
                QVERIFY(history.bytes() <= 6 * one);
            }
            QCOMPARE(history.bytes(), 6 * one);
            // What is held gives back the newest ones; the rest was let go, and the history says so.
            int back = 0;
            for (; !pending.empty() && history.take_back(pending.back()); pending.pop_back()) ++back;
            QCOMPARE(back, 6);
            QVERIFY(history.revision() != start && history.undo_steps().empty());
            history.clear();
            QVERIFY(history.settled() && history.bytes() == 0);

            // Within the allowance everything comes back in its order.
            const auto d = commit(), e = commit(), f = commit();
            history.settle(f);
            history.undone(f);
            const auto g = commit(), h = commit(), i = commit();
            QCOMPARE(ids(history.undo_steps()), (Ids{g, h, i}));
            QCOMPARE(history.bytes(), 6 * one);
            QVERIFY(history.take_back(i) && history.take_back(h));
            QCOMPARE(ids(history.undo_steps()), (Ids{d, e, g}));
            QVERIFY(history.take_back(g));
            QCOMPARE(ids(history.undo_steps()), (Ids{d, e}));
            QCOMPARE(ids(history.redo_steps()), (Ids{f}));
            QCOMPARE(history.bytes(), 3 * one);
            Q_UNUSED(a);
            Q_UNUSED(b);
        }
        // Steps of unlike sizes, as many edits as the app admits: every one refused, the stacks are as before.
        struct Sized : edi::History::Extra {
            explicit Sized(std::size_t size) : size_(size) {}
            std::size_t bytes() const noexcept override { return size_; }
            std::size_t size_;
        };
        edi::History::Limits limits;
        limits.bytes = 100'000;
        edi::History history(limits);
        const auto commit = [&](std::size_t size) {
            edi::History::Step step;
            step.extra = std::make_shared<Sized>(size);
            return history.commit(std::move(step));
        };
        const auto stacks = [&] {
            std::vector<edi::History::Id> out;
            for (const auto* steps : {&history.undo_steps(), &history.redo_steps()}) {
                for (const auto& step : *steps) out.push_back(step.id);
                out.push_back(0);
            }
            return out;
        };
        for (int i = 0; i < 5; ++i) history.settle(commit(8'000));
        history.undone(history.undo_steps().back().id);
        const auto before = stacks();
        std::vector<edi::History::Id> pending;
        for (const std::size_t size : {std::size_t{60'000}, std::size_t{70'000}, std::size_t{90'000}, std::size_t{30'000}}) {
            if (history.pending_full()) break;
            pending.push_back(commit(size));
        }
        QVERIFY(!pending.empty() && pending.size() < 4);
        for (; !pending.empty(); pending.pop_back()) QVERIFY(history.take_back(pending.back()));
        QCOMPARE(stacks(), before);
    }
    void undoBeforeTheRefusalIsTakenBackEndsTheLoad_data() {
        undoBeforeTheFirstCalculationEndsTheLoad_data();
    }
    void undoBeforeTheRefusalIsTakenBackEndsTheLoad() {
        QFETCH(int, kind);
        QTemporaryDir dir;
        QVERIFY2(dir.isValid(), "The refusing project needs a separate folder");
        if (const QString failed = refusingSimulationCopy(dir.path()); !failed.isEmpty()) QFAIL(qPrintable(failed));
        QTemporaryDir data;
        QVERIFY2(data.isValid(), "The incoming files must live outside the project");
        const QString pattern = QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye";
        const QString first = data.filePath(QStringLiteral("a.xye"));
        const QString second = data.filePath(QStringLiteral("b.xye"));
        QVERIFY2(QFile::copy(pattern, first), "The first measured input must be available");
        QVERIFY2(QFile::copy(pattern, second), "The second measured input must be available");
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        const QStringList before = filesUnder(dir.path());
        const auto mode = edi::effective_fitting_mode(project.project());
        const std::size_t steps = project.history_.undo_steps().size();
        QSignalSpy settled(&project, &ProjectViewModel::dataLoadSettled);
        bool queued = false;
        bool tookBackLoad = false;
        bool sawOwnedCopy = false;
        const QMetaObject::Connection undo = QObject::connect(&project, &ProjectViewModel::recalculated, &project, [&] {
            const auto* model = project.experimentModels().value(0);
            if (queued || !model || model->pattern()->calculationError().isEmpty() ||
                project.history_.undo_steps().size() != steps + 1) return;
            queued = true;
            // The UI can queue Undo on the published result before the automatic reversal is queued.
            QMetaObject::invokeMethod(&project, [&] {
                if (!settled.isEmpty() || project.history_.undo_steps().size() != steps + 1) return;
                sawOwnedCopy = filesUnder(dir.path()) != before;
                project.undo();
                tookBackLoad = project.history_.undo_steps().size() == steps;
            }, Qt::QueuedConnection);
        });
        const QList<QUrl> files{QUrl::fromLocalFile(first), QUrl::fromLocalFile(second)};
        const bool started = kind == 0 ? project.loadData(0, QUrl::fromLocalFile(pattern))
                                       : project.loadDatasets(project.experimentModels().value(0), files, kind == 2, kind == 2, {});
        const int load = project.startedDataLoad();
        QVERIFY2(started && load > 0, "The measured load must start with its own receipt");
        const bool reportedLoaded = wait_for_load_answered(project, started, true, 60000);
        QObject::disconnect(undo);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCoreApplication::processEvents();
        QVERIFY2(tookBackLoad, "Manual Undo must reverse the step after refusal and before automatic reversal");
        QVERIFY2(kind != 2 || sawOwnedCopy, "The copied-file case must see the owned files before Undo");
        QCOMPARE(settled.size(), 1);
        QCOMPARE(settled.at(0).at(0).toInt(), load);
        QVERIFY2(!reportedLoaded && !settled.at(0).at(1).toBool(),
                 "Undo of a refused load must settle that receipt as not loaded");
        QCOMPARE(project.history_.undo_steps().size(), steps);
        QCOMPARE(project.project().experiments.size(), std::size_t(1));
        QCOMPARE(edi::effective_fitting_mode(project.project()), mode);
        QVERIFY2(project.project().experiments[0]->calculation_only, "Undo must restore the simulation");
        QTRY_COMPARE_WITH_TIMEOUT(filesUnder(dir.path()), before, 10000);
    }
    // A structure view switched while a fit publishes without the structure's geometry draws that structure's last
    // frame, shown as not current, and the next publication makes it current (before, the switch showed an empty view
    // that stayed empty after switching back).
    void structureShownDuringAFitKeepsItsLastFrame() {
        Session session(nullptr);
        // Two structures, one edited: the Ho2BaNiO5 example kept only its magnetic structure (95928da87).
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ceb6-d20/project")),
                 qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCOMPARE(project.structureModels().size(), qsizetype(2));
        StructureViewController view;
        view.setViewportWidth(400);
        view.setViewportHeight(400);
        view.setActive(true);
        ParameterItem* item = nullptr;
        for (const edi::NamedSlot& slot : edi::named_slots(*project.assistantProject()))
            if (!item && slot.unique_name.ends_with("length_a")) item = project.parameterNamed(QString::fromStdString(slot.unique_name));
        if (!item) QFAIL("No length_a parameter");
        const double length = item->value();
        item->setValue(length * 1.001);
        // The fit's publication of this step: the edited structure's geometry is not computed yet.
        StructureViewModel* edited = nullptr;
        StructureViewModel* other = nullptr;
        for (StructureViewModel* structure : project.structureModels())
            (structure->structure()->geometry_current() ? other : edited) = structure;
        if (!edited || !other) QFAIL("Both structure views must be there");
        edited->captureScene();
        QVERIFY(!edited->sceneSource().current);
        view.setStructure(other);
        QVERIFY(view.atomCount() > 0);
        view.setStructure(edited);
        QVERIFY2(view.atomCount() > 0, "a structure switched to during a fit must draw its last frame");
        QVERIFY(!view.current());
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QTRY_VERIFY_WITH_TIMEOUT(view.current(), 10000);
        QVERIFY(view.atomCount() > 0);
    }
    void projectOpenedUnableToCalculateKeepsTheChartText() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QDir source(QString::fromUtf8(EDI_SOURCE_DIR) + "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        for (const QString& folder : {QStringLiteral("."), QStringLiteral("analysis"), QStringLiteral("structures"),
                                     QStringLiteral("experiments")}) {
            QVERIFY(QDir(dir.path()).mkpath(folder));
            for (const QString& name : QDir(source.filePath(folder)).entryList({QStringLiteral("*.edi")}, QDir::Files))
                QVERIFY(QFile::copy(source.filePath(folder + "/" + name), dir.filePath(folder + "/" + name)));
        }
        QFile file(dir.filePath(QStringLiteral("experiments/hrpt.edi")));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QString text = QString::fromUtf8(file.readAll());
        file.close();
        const QString line = QStringLiteral("_instrument_profile.broad_gauss_w 0.1()");
        QVERIFY(text.contains(line));
        text.replace(line, QStringLiteral("_instrument_profile.broad_gauss_w -10()"));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(text.toUtf8());
        file.close();
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(dir.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        ExperimentViewModel* model = project.experimentModels().value(0);
        QVERIFY(model);
        QTRY_VERIFY_WITH_TIMEOUT(model->pattern()->calculationError().contains(QStringLiteral("Gaussian width")), 10000);
        QCoreApplication::processEvents();
        QCOMPARE(refused.size(), 0);
        QCOMPARE(project.project().experiments[0]->peak.broad_gauss_w->value.get(), -10.0);
    }
    // A new excluded region starts with no width at the end of the measured range, so typing either bound first leaves
    // data to calculate. It started at the previous region's end before, and typing its far end (180°) then excluded
    // every remaining point and the change was undone.
    void aNewExcludedRegionStartsAtTheEndOfTheData() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        ExperimentViewModel* model = project.experimentModels().value(0);
        QVERIFY(model);
        const edi::ExperimentBase& experiment = *project.project().experiments[0];
        if (!experiment.data) QFAIL("The experiment has no data");
        const std::vector<double>& axis = experiment.data->axis();
        const double last = *std::max_element(axis.begin(), axis.end());
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        const std::size_t row = experiment.excluded_regions.size();
        model->excludedRegions()->append();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCOMPARE(experiment.excluded_regions.size(), row + 1);
        QCOMPARE(experiment.excluded_regions[row]->first.get(), last);
        QCOMPARE(experiment.excluded_regions[row]->second.get(), last);
        QVERIFY(model->excludedRegions()->setEnd(static_cast<int>(row), 180.0));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCoreApplication::processEvents();
        QCOMPARE(refused.size(), 0);
        QCOMPARE(project.project().experiments[0]->excluded_regions[row]->second.get(), 180.0);
        QVERIFY(model->excludedRegions()->setStart(static_cast<int>(row), last - 5.0));
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        QCoreApplication::processEvents();
        QCOMPARE(refused.size(), 0);
        QCOMPARE(project.project().experiments[0]->excluded_regions[row]->first.get(), last - 5.0);
        QVERIFY2(model->pattern()->calculationError().isEmpty(), qPrintable(model->pattern()->calculationError()));
    }
    // A structure's text, which a save writes from the calculated project, is made away from the GUI thread: made in the
    // texts' result handler before, it saved the whole project there and froze the window for 8.5 s after Fit on the
    // 32-point WISH series.
    void aStructureTextIsMadeAwayFromTheGuiThread() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        const int before = project.structure_texts_made_off_gui_;
        edi::Structure& structure = *project.project().structures[0];
        QVERIFY(project.assign_parameter_value(structure.cell.length_a, structure.cell.length_a.value.get() + 0.01).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        // The texts as a view's publication asks for them (a fit's start, a tab shown).
        project.makeTextsLater();
        const auto held = [&] { return project.project().structures[0]->geometry_source.get(); };
        QTRY_VERIFY_WITH_TIMEOUT(held() != nullptr && project.structure_text_pending_.empty() &&
                                     std::ranges::any_of(project.structure_texts_, [&](const auto& kept) { return kept.second.first == held(); }),
                                 60000);
        QVERIFY(project.structure_texts_made_off_gui_ > before);
    }
    // The Atom type dialog's isotope table keeps its rows from one element to the next: each shows its new isotope in
    // place, only the difference in number is made or dropped, and the table has one height (edi ADR-0151 point 3).
    void anotherElementKeepsTheIsotopeRows() {
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QTemporaryDir copy;
        QVERIFY(!exampleCopy(copy, QStringLiteral("pd-neut-cwl_cosio-d20")).isEmpty());
        QVERIFY2(session->openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session->lastError()));
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import edi.app
            Window {
                width: 1440
                height: 900
                visible: true
                property alias dialog: dialog
                property alias structure: dialog.structure
                AtomTypeDialog { id: dialog }
            })", QUrl());
        QScopedPointer<QObject> window(component.createWithInitialProperties(
            {{QStringLiteral("structure"), QVariant::fromValue(session->project()->structureAt(0))}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* dialog = window->property("dialog").value<QObject*>();
        QVERIFY(dialog != nullptr);
        QVERIFY(QMetaObject::invokeMethod(dialog, "openFor", Q_ARG(QVariant, 0), Q_ARG(QVariant, QStringLiteral("Co"))));
        auto* table = dialog->findChild<QQuickItem*>(QStringLiteral("atomType.isotopes"));
        QVERIFY(table != nullptr);
        const auto rows = [table] {
            QSet<QQuickItem*> found;
            for (QQuickItem* item : table->property("contentItem").value<QQuickItem*>()->childItems())
                if (item->objectName().startsWith(QLatin1String("atomType.isotope."))) found.insert(item);
            return found;
        };
        const auto count = [table] { return table->property("count").toInt(); };
        QTRY_COMPARE_WITH_TIMEOUT(static_cast<int>(rows().size()), count(), 10000);
        auto* view = qobject_cast<QQuickWindow*>(window.data());
        QVERIFY(view != nullptr && QTest::qWaitForWindowExposed(view));
        QTest::qWait(500);  // the dialog's own opening
        const double height = table->height();
        for (const char* element : {"La", "U", "Pd", "Gd", "Cm", "Ca", "Ni", "Fe", "Co", "Li"}) {
            const QSet<QQuickItem*> before = rows();
            QVERIFY(QMetaObject::invokeMethod(dialog, "choose", Q_ARG(QVariant, QString::fromLatin1(element))));
            QVERIFY(count() > 0);
            // Every frame drawn after the change shows the first row's text, none an empty table.
            for (int frame = 0; frame < 6; ++frame) {
                const QImage drawn = view->grabWindow();
                const auto* first = table->property("contentItem").value<QQuickItem*>()->childAt(table->width() / 2, 1);
                QVERIFY(first != nullptr);
                const double scale = view->effectiveDevicePixelRatio();
                const QRectF row = first->mapRectToScene(QRectF(first->width() * 0.1, 2, first->width() * 0.8, first->height() - 4));
                const QImage text = drawn.copy(QRectF(row.topLeft() * scale, row.size() * scale).toRect());
                const int background = qGray(text.pixel(0, 0));
                int ink = 0;
                for (int y = 0; y < text.height(); ++y)
                    for (int x = 0; x < text.width(); ++x) ink += std::abs(qGray(text.pixel(x, y)) - background) > 80 ? 1 : 0;
                QVERIFY2(ink > 50, qPrintable(QStringLiteral("%1, frame %2: %3 dark pixels").arg(QLatin1String(element)).arg(frame).arg(ink)));
                QTest::qWait(8);
            }
            QTRY_COMPARE_WITH_TIMEOUT(static_cast<int>(rows().size()), count(), 10000);
            const QSet<QQuickItem*> after = rows();
            QCOMPARE((before & after).size(), std::min(before.size(), after.size()));
            QCOMPARE(table->height(), height);
            QCOMPARE(table->property("markerRow").toInt(), 0);
            QCOMPARE(dialog->property("chosenKey").toString(), QString::fromLatin1(element));
            QVERIFY(std::any_of(after.begin(), after.end(), [element](const QQuickItem* row) {
                return row->objectName() == QStringLiteral("atomType.isotope.") + QLatin1String(element);
            }));
        }

        // An isotope below the last row in view: its row is in view and marked, and stays marked in a resized window.
        QVERIFY(QMetaObject::invokeMethod(dialog, "openFor", Q_ARG(QVariant, 0), Q_ARG(QVariant, QStringLiteral("124Sn"))));
        const auto marked = [table] {
            auto* item = table->property("markerItem").value<QQuickItem*>();
            return item != nullptr ? item->objectName() : QString();
        };
        QTRY_COMPARE_WITH_TIMEOUT(marked(), QStringLiteral("atomType.isotope.124Sn"), 10000);
        view->resize(1000, 900);
        QTest::qWait(300);
        view->resize(1440, 900);
        QTest::qWait(300);
        QTRY_COMPARE_WITH_TIMEOUT(marked(), QStringLiteral("atomType.isotope.124Sn"), 10000);

        // One click on a row takes its isotope and closes the dialog.
        QSignalSpy chosen(dialog, SIGNAL(chosen(int, QString)));
        const QSet<QQuickItem*> shown = rows();
        const auto last = std::find_if(shown.begin(), shown.end(), [](const QQuickItem* row) {
            return row->objectName() == QLatin1String("atomType.isotope.122Sn");
        });
        QVERIFY(last != shown.end());
        QTest::mouseClick(view, Qt::LeftButton, {}, (*last)->mapToScene(QPointF((*last)->width() / 2, (*last)->height() / 2)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(chosen.count(), 1, 10000);
        QCOMPARE(chosen.first().at(1).toString(), QStringLiteral("122Sn"));
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("opened").toBool(), 10000);
    }
    // The atom table's Type column holds the icon, the longest type and the arrow in both widths of the sidebar, and
    // choosing another type does not move it.
    void theTypeColumnHoldsItsArrow_data() {
        QTest::addColumn<QString>("example");
        QTest::addColumn<QStringList>("types");
        QTest::newRow("neutrons") << QStringLiteral("pd-neut-cwl_cosio-d20") << QStringList{"157Gd", "238U", "Co"};
        QTest::newRow("X-rays") << QStringLiteral("pd-xray-cwl_pbso4-lab") << QStringList{"Fe3+", "Mo6+", "O"};
    }
    void theTypeColumnHoldsItsArrow() {
        QFETCH(QString, example);
        QFETCH(QStringList, types);
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QTemporaryDir copy;
        QVERIFY(!exampleCopy(copy, example).isEmpty());
        QVERIFY2(session->openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session->lastError()));
        auto* structure = session->project()->structureAt(0);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EasyApplication.Gui.Style as EaStyle
            import edi.app
            Window {
                width: 1440
                height: 900
                visible: true
                property alias structure: group.structure
                property bool narrow: false
                Binding {
                    target: EaStyle.Sizes
                    property: "sideBarContentWidth"
                    value: (narrow ? AppSizes.sideBarBaseWidth : AppSizes.sideBarFullWidth) - EaStyle.Sizes.groupBoxSpacing - EaStyle.Sizes.sideBarPadding
                }
                AtomSitesGroup { id: group }
            })", QUrl());
        QScopedPointer<QObject> window(component.createWithInitialProperties({{QStringLiteral("structure"), QVariant::fromValue(structure)}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* view = qobject_cast<QQuickWindow*>(window.data());
        QVERIFY(view != nullptr && QTest::qWaitForWindowExposed(view));
        auto* sites = structure->property("atomSites").value<QObject*>();
        QVERIFY(sites != nullptr);
        for (const bool narrow : {false, true}) {
            window->setProperty("narrow", narrow);
            double column = 0;
            for (const QString& type : types) {
                bool set = false;
                QVERIFY(QMetaObject::invokeMethod(sites, "setText", Q_RETURN_ARG(bool, set), Q_ARG(int, 0),
                                                  Q_ARG(QString, QStringLiteral("typeSymbol")), Q_ARG(QString, type)));
                QVERIFY2(set, qPrintable(type));
                const auto typeArrow = [view]() -> QQuickItem* {
                    QList<QQuickItem*> items{view->contentItem()};
                    while (!items.isEmpty()) {
                        auto* item = items.takeFirst();
                        if (item->objectName() == QLatin1String("atomSite.typeArrow.0")) return item;
                        items.append(item->childItems());
                    }
                    return nullptr;
                };
                QTRY_VERIFY(typeArrow() != nullptr && typeArrow()->isVisible()
                            && typeArrow()->parentItem()->property("type").toString() == type);
                QQuickItem* arrow = typeArrow();
                const auto* cell = arrow->parentItem()->parentItem();
                const double end = arrow->mapRectToItem(cell, QRectF(0, 0, arrow->width(), 1)).right();
                qInfo("%s, %s: the arrow ends at %.2f of %.2f, table %.0f", qPrintable(type), narrow ? "narrow" : "wide", end,
                      cell->width(), cell->parentItem()->width());
                QVERIFY2(end <= cell->width(), qPrintable(type));
                if (column > 0) QCOMPARE(cell->width(), column);
                column = cell->width();
            }
        }
    }
    // The scattering source belongs to the length header. The element name stays whole as the window narrows.
    void theLengthHeaderNamesTheScatteringSource() {
        QQmlApplicationEngine engine;
        configure_engine(engine);
        auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
        QVERIFY(session);
        QTemporaryDir copy;
        QVERIFY(!exampleCopy(copy, QStringLiteral("pd-neut-cwl_lab6-11b-echidna_basic")).isEmpty());
        QVERIFY2(session->openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session->lastError()));
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            Window {
                width: 1440
                height: 900
                visible: true
                property alias dialog: dialog
                property alias structure: dialog.structure
                function helpFor(header) { return header.ToolTip.text }
                AtomTypeDialog { id: dialog }
            })", QUrl());
        QScopedPointer<QObject> window(component.createWithInitialProperties(
            {{QStringLiteral("structure"), QVariant::fromValue(session->project()->structureAt(0))}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* view = qobject_cast<QQuickWindow*>(window.data());
        QVERIFY(view != nullptr && QTest::qWaitForWindowExposed(view));
        auto* dialog = window->property("dialog").value<QObject*>();
        QVERIFY(QMetaObject::invokeMethod(dialog, "openFor", Q_ARG(QVariant, 0), Q_ARG(QVariant, QStringLiteral("La"))));
        const auto* name = dialog->findChild<QQuickItem*>(QStringLiteral("atomType.elementName"));
        QVERIFY(name != nullptr);
        for (const int width : {1440, 1100, 1025, 1000, 900}) {
            view->resize(width, 900);
            QTRY_VERIFY(dialog->findChild<QQuickItem*>(QStringLiteral("atomType.header.length")) != nullptr);
            auto* header = dialog->findChild<QQuickItem*>(QStringLiteral("atomType.header.length"));
            QTRY_VERIFY(name->isVisible() && !name->property("truncated").toBool());
            QVERIFY2(dialog->findChild<QQuickItem*>(QStringLiteral("atomType.valuesSource")) == nullptr,
                     "The element heading has no separate scattering-source line");
            QCOMPARE(header->property("text").toString(), QStringLiteral("b<sub>c</sub>, fm"));
            QVariant help;
            QVERIFY(QMetaObject::invokeMethod(window.data(), "helpFor", Q_RETURN_ARG(QVariant, help),
                                              Q_ARG(QVariant, QVariant::fromValue(header))));
            QCOMPARE(help.toString(), QStringLiteral("This structure's own scattering lengths\n"
                                                     "Change them in Structure, Extra, Scattering lengths"));
        }
    }
    // Undetermined parameters that share a short name are told apart, so a list has as many names as its count is about.
    void repeatedUndeterminedNamesAreToldApart() {
        edi::Project project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-xray-cwl_pbso4-d1a-lab/project");
        project.fit_result.rank_undetermined.clear();
        for (const auto& slot : edi::named_slots(project)) {
            if (slot.parameter->spec == nullptr) continue;
            const std::string uid = std::string(slot.parameter->spec->category) + "." + slot.parameter->spec->name;
            const bool lab = slot.unique_name.starts_with("lab.");
            const bool d1a = slot.unique_name.starts_with("d1a.");
            const bool first_two = slot.unique_name.find(".1.") != std::string::npos || slot.unique_name.find(".2.") != std::string::npos;
            if (uid == "instrument_profile.broad_gauss_u" || (d1a && uid == "instrument_profile.broad_gauss_w") ||
                (lab && uid == "background.coef" && first_two)) {
                slot.parameter->uncertainty = edi::Uncertainty::unknown();
                project.fit_result.rank_undetermined.push_back(slot.unique_name);
            }
        }
        const auto names = edi::undetermined_names(
            project, [](const edi::Parameter& parameter) { return edi::label(std::string(parameter.spec->category) + "." + parameter.spec->name); });
        QStringList ranked;
        for (const std::string& name : names.ranked) ranked << QString::fromStdString(name);
        ranked.sort();
        QCOMPARE(ranked, (QStringList{"background term 1", "background term 2", "peak broadening U (d1a)", "peak broadening U (lab)", "peak broadening W"}));
        QVERIFY(names.others.empty());
        QCOMPARE(QString::fromStdString(edi::rank_text(names.ranked, 2)),
                 QStringLiteral("peak broadening U (d1a), peak broadening W, peak broadening U (lab), background term 1, background term 2. "
                                "The data cannot separate them, so 2 of them must be fixed"));
        QCOMPARE(QString::fromStdString(edi::rank_text({"a", "b", "c", "d", "e", "f", "g"}, {})),
                 QStringLiteral("a, b, c, d, e and 2 more. The data cannot separate them, so at least one of them must be fixed"));
    }
    // A background point near which the fit used no data is named by its position, with what to do. The fit says so, not the
    // regions excluded since.
    void aBackgroundPointWithoutDataIsNamed() {
        edi::Project project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_hs-hrpt/project");
        edi::ExperimentBase& experiment = *project.experiments[0];
        auto& last = *experiment.background[experiment.background.size() - 1];
        auto region = std::make_shared<edi::ExcludedRegion>(160.0, 180.0);
        region->id = "end";
        experiment.excluded_regions.push_back(region);
        const edi::FitResultBase outcome = project.fit();
        const auto notes = [&project] { return edi::rank_notes(edi::undetermined_names(project, {}), project.fit_result.rank_deficiency); };
        const std::string told = "background point at 165°. No data near it is used, so it kept its value. Untick Free or remove the point.";
        QCOMPARE(notes(), (std::vector<std::string>{told}));
        QCOMPARE(edi::rank_note_of(edi::undetermined_names(project, {}), last.intensity, 1), told);
        QVERIFY(edi::parameter_table(outcome, &project).find(told) != std::string::npos);
        // Without the project the point has no position.
        QVERIFY(edi::parameter_table(outcome).find("background point 10. No data near it is used") != std::string::npos);
        // Moved, it stands where the fit said nothing about the data.
        last.position = 150.0;
        const std::string moved = "background point at 150°. The data cannot determine it, so fix it.";
        QCOMPARE(notes(), (std::vector<std::string>{moved}));
        QCOMPARE(edi::rank_note_of(edi::undetermined_names(project, {}), last.intensity, 1), moved);
        QVERIFY(edi::parameter_table(outcome, &project).find(moved) != std::string::npos);
        last.position = 165.0;
        QCOMPARE(notes(), (std::vector<std::string>{told}));
        region->second = 160.5;
        QCOMPARE(notes(), (std::vector<std::string>{told}));
        // A point the fit had data for keeps the general advice, whatever is excluded now.
        region->second = 180.0;
        project.fit_result.rank_without_data.clear();
        QCOMPARE(notes(), (std::vector<std::string>{"background point at 165°. The data cannot determine it, so fix it."}));
    }
    // Every one of many points without data is named, as each is to be found and removed.
    void allBackgroundPointsWithoutDataAreNamed() {
        std::vector<edi::UndeterminedParameter> list;
        for (int k = 0; k < 8; ++k) {
            edi::UndeterminedParameter& one = list.emplace_back();
            one.term.category = "background";
            one.term.name = "intensity";
            one.term.row = std::to_string(k + 1);
            one.term.place = "background point at " + std::to_string(100 + 5 * k) + "°";
            one.by_rank = one.without_data = one.kept_value = true;
        }
        QCOMPARE(edi::rank_notes(edi::undetermined_names(list), 8),
                 (std::vector<std::string>{"background points at 100°, 105°, 110°, 115°, 120°, 125°, 130°, 135°. No data near them is used, so "
                                           "they kept their values. Untick Free or remove the points."}));
        for (auto& one : list) one.term.place.clear();
        QVERIFY(edi::rank_notes(edi::undetermined_names(list), 8).front().starts_with("background points 1, 2, 3, 4, 5, 6, 7, 8. No data"));
    }
    // A size or strain coefficient is named with its basis label, with the project and without it.
    void aBroadeningCoefficientIsNamedByItsBasis() {
        edi::Project project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lamn-3t2/project");
        edi::FitResultBase outcome;
        outcome.rank_deficiency = 1;
        project.fit_result.rank_undetermined.clear();
        std::string phase;
        for (const auto& row : project.experiments[0]->strain_coefficients) {
            if (row->label.value() != "S400" && row->label.value() != "S004") continue;
            phase = row->structure_id.value();
            row->value.uncertainty = edi::Uncertainty::unknown();
            for (const auto& slot : edi::named_slots(project))
                if (slot.parameter == &row->value) project.fit_result.rank_undetermined.push_back(slot.unique_name);
        }
        for (const auto& entry : edi::parameter_entries(project)) {
            if (entry.coefficient_label != "S400" && entry.coefficient_label != "S004") continue;
            outcome.values[entry.path] = 1.0;
            outcome.undetermined_columns.push_back(entry.path);
        }
        QCOMPARE(outcome.undetermined_columns.size(), std::size_t(2));
        const std::string s400 = "phase " + phase + " strain S400";
        const std::string s004 = "phase " + phase + " strain S004";
        for (const auto& note : {edi::rank_notes(edi::undetermined_names(project, [](const edi::Parameter&) { return std::string("Value"); }), 1).front(),
                                 edi::parameter_table(outcome, &project), edi::parameter_table(outcome)}) {
            QVERIFY2(note.find(s400) != std::string::npos, note.c_str());
            QVERIFY2(note.find(s004) != std::string::npos, note.c_str());
        }
        const edi::ReportModel report = edi::build_report(project, {});
        QVERIFY(std::ranges::any_of(report.parameters, [&](const auto& row) { return row.entry == phase && row.label == "S400" && row.units == "Å⁻⁴"; }));
        // A report saved before its rows had the basis, and before it had the notes.
        edi::ReportModel earlier = report;
        earlier.rank_notes.clear();
        earlier.rank_deficiency = 1;
        earlier.fitted = true;
        for (edi::ReportParameter& row : earlier.parameters) {
            if (row.entry != phase || (row.label != "S400" && row.label != "S004")) continue;
            row.label = "Value";
            row.fitted = row.su_rank = true;
            row.su_cell = edi::kUndefinedSu;
        }
        edi::ReportView results;
        results.kind = edi::ReportViewKind::FitResults;
        const std::string page = edi::report_view_html(edi::report_from_json(edi::report_to_json(earlier)), results);
        const std::size_t at = page.find("where the fit's rank shows it:");
        QVERIFY(at != std::string::npos);
        const std::string note = page.substr(at, page.find("</li>", at) - at);
        QVERIFY2(note.find(s400) != std::string::npos && note.find(s004) != std::string::npos, note.c_str());
        QVERIFY2(note.find("strain Value") == std::string::npos, note.c_str());
    }
    // Each value of a series is named with its dataset, and all their open directions are counted.
    void aSeriesNamesTheDatasetOfAnUndeterminedValue() {
        edi::FitResultBase outcome;
        const std::string width = "experiment.instrument_profile.broad_gauss_w";
        const std::string scale = "experiment.linked_structures[lbco].scale";
        outcome.values = {{scale, 1.0}, {width, 0.2}};
        outcome.undetermined_columns = {scale, width};
        outcome.rank_deficiency = 3;
        for (const char* file : {"a.xye", "b.xye"}) {
            edi::SeriesPointResult point;
            point.point = file;
            point.values = {{width, 0.2}};
            point.undetermined_columns = {width};
            point.rank_deficiency = 1;
            outcome.series_points.push_back(point);
        }
        const QString table = QString::fromStdString(edi::parameter_table(outcome));
        const QString note = table.section(QStringLiteral("shows it:"), 1);
        for (const char* name : {"peak broadening W (a.xye)", "peak broadening W (b.xye)", "phase lbco Scale"})
            QCOMPARE(note.count(QString::fromUtf8(name), Qt::CaseInsensitive), 1);
        QVERIFY2(note.contains(QStringLiteral(". The data cannot separate them, so 3 of them must be fixed.")), qPrintable(table));
        QVERIFY(!note.contains(QStringLiteral("scale ("), Qt::CaseInsensitive));  // shared, so of no one dataset
    }
    // A fit that leaves free parameters without an s.u. shows "undetermined" for each, as the s.u. column and the popup read
    // it, and its results name them, saying the data cannot separate them and how many must be fixed. cosio-d20 with Gs freed beside U and W: Gs sec² = Gs + Gs tan², so the three have no s.u.
    void aFitWithoutSomeUncertaintiesNamesThem() {
        QTemporaryDir copy;
        QVERIFY(!exampleCopy(copy, QStringLiteral("pd-neut-cwl_cosio-d20")).isEmpty());
        QFile file(copy.filePath(QStringLiteral("experiments/d20.edi")));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QString text = QString::fromUtf8(file.readAll());
        file.close();
        // The example opens with combined peak widths and no size block (b4c2e477d), so Gs is added free.
        const QString line = QStringLiteral("cosio 1()\n");
        QVERIFY(text.contains(line));
        text.replace(line, line + QStringLiteral("\nloop_\n_microstructure.structure_id\n_microstructure.size_model\n"
                                                 "_microstructure.strain_model\n_microstructure.size_gauss\n"
                                                 "_microstructure.size_lorentz\ncosio isotropic none 0() 0\n"));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(text.toUtf8());
        file.close();
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session.lastError()));
        ProjectViewModel& project = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 60000);
        auto* fit = project.fit();
        QVERIFY2(fit->available(), qPrintable(fit->unavailableReason()));
        QSignalSpy done(fit, &FitViewModel::finished);
        fit->start();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 120000);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && !fit->running(), 60000);
        QStringList undefined;
        for (const edi::NamedSlot& slot : edi::named_slots(*project.assistantProject())) {
            const bool expected = slot.unique_name.ends_with("broad_gauss_u") || slot.unique_name.ends_with("broad_gauss_w") ||
                                  slot.unique_name.ends_with("size_gauss");
            ParameterItem* item = project.parameterNamed(QString::fromStdString(slot.unique_name));
            if (item == nullptr || !item->isFree()) continue;
            if (item->suUndefined()) undefined << QString::fromStdString(slot.unique_name);
            if (expected) {
                const std::optional<double> su = slot.parameter->uncertainty.get().number();
                QString listed;
                for (const auto& row : project.project().fit_result.members)
                    if (row->uncertainty.get().is_unknown()) listed += QString::fromStdString(row->unique_name.value()) + u' ';
                QVERIFY2(item->suUndefined(), qPrintable(QStringLiteral("%1: s.u. %2, listed: %3").arg(QString::fromStdString(slot.unique_name),
                                                                                                       su ? QString::number(*su) : QStringLiteral("none"), listed)));
                QCOMPARE(item->fileSu(), QStringLiteral("undetermined"));
            }
        }
        QCOMPARE(undefined.size(), 3);
        QStringList undetermined;
        for (const auto& note : fit->results()->notes())
            if (note.title == QStringLiteral("Not determined")) undetermined << note.text;
        QVERIFY2(undetermined.contains(QStringLiteral("peak broadening U, peak broadening W, phase cosio Size G. The data cannot separate them, so 1 of them must be fixed.")), qPrintable(undetermined.join(u'\n')));
    }
    // Several files loaded as separate experiments: each new one takes the scale and its estimated background (edi
    // ADR-0126's defaults), and one Undo takes all of it back.
    void separateExperimentsKeepTheBackgroundPoint() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString source = QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye";
        QList<QUrl> files;
        for (const QString& name : {QStringLiteral("first.xye"), QStringLiteral("second.xye")}) {
            QVERIFY(QFile::copy(source, dir.filePath(name)));
            files.append(QUrl::fromLocalFile(dir.filePath(name)));
        }
        ProjectViewModel project(lbcoProject(std::nullopt), nullptr);
        QSignalSpy notes(&project, &ProjectViewModel::information);
        const std::string mode_before = project.assistantProject()->fitting_mode;
        QVERIFY(wait_for_load_answered(project, project.loadDatasets(project.experimentModels().value(0), files, false)));
        const edi::Project& model = *project.assistantProject();
        QCOMPARE(model.experiments.size(), std::size_t(3));
        // A batch formerly selected Joint; loading the experiments now leaves Analysis in Single.
        QCOMPARE(model.fitting_mode, std::string("single"));
        QCOMPARE(project.currentExperimentIndex(), 1);  // the first of the files loaded (ADR-0134)
        int estimated = 0;
        for (const auto& note : notes) estimated += note.at(0).toString().contains("estimated automatically") ? 1 : 0;
        QCOMPARE(estimated, 2);
        for (std::size_t i = 1; i < model.experiments.size(); ++i) {
            edi::Project alone = model;
            std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> held{alone.experiments[i]};
            alone.experiments.assign(std::move(held));
            alone.adopt_experiments();
            QVERIFY(alone.experiments[0]->background.size() >= std::size_t(2));
            // Estimated once at the load, then manual (the owner, 2026-12-10; this asserted auto before).
            QCOMPARE(edi::background_estimate_mode(*alone.experiments[0]), std::string("manual"));
            QVERIFY(std::abs(peakRatioOf(alone) - 1.0) < 1e-6);
        }
        // The one Undo takes the batch, the fitting mode and the shown experiment back (edi ADR-0126).
        project.undo();
        QCOMPARE(project.assistantProject()->experiments.size(), std::size_t(1));
        QCOMPARE(project.assistantProject()->fitting_mode, mode_before);
        QCOMPARE(project.currentExperimentIndex(), 0);
    }
    // A start value nobody set is one definition across the editor, the file and the popup (edi ADR-0126): a new
    // experiment's wavelength is a placeholder, saved as `?` and read back unsupplied; confirming the shown 1 on the Main
    // tab is a write, saved as the number and read back supplied.
    void placeholderWavelengthSurvivesSaveAndOpen() {
        ProjectViewModel project(lbcoProject(std::nullopt), nullptr);
        QVERIFY(project.createExperiment());
        edi::Project& model = *project.assistantProject();
        QCOMPARE(model.experiments.size(), std::size_t(2));
        edi::ExperimentBase& fresh = *model.experiments[1];
        QVERIFY(fresh.instrument.setup_wavelength->placeholder);
        QVERIFY(!edi::essential_values(fresh)[0].known);
        const auto text_of = [&](const std::string& name) {
            for (const auto& [relative, text] : edi::project_edi_files(model))
                if (relative.ends_with(name + ".edi")) return text;
            return std::string();
        };
        std::string text = text_of(fresh.name.value());
        QVERIFY2(text.find("_instrument.setup_wavelength ?") != std::string::npos, text.c_str());
        edi::BraggPdExperiment reopened = edi::experiment_from_edi_text(text);
        QVERIFY(reopened.instrument.setup_wavelength->placeholder);
        QCOMPARE(reopened.instrument.setup_wavelength->value.get(), edi::kStartWavelength);
        QVERIFY(!edi::essential_values(reopened)[0].known);
        // The loaded experiment's wavelength came from its file: supplied, written as the number.
        QVERIFY(!model.experiments[0]->instrument.setup_wavelength->placeholder);
        QVERIFY(text_of(model.experiments[0]->name.value()).find("_instrument.setup_wavelength ?") == std::string::npos);
        // Confirming the shown value on the Main tab is a write, whatever the number.
        QVERIFY(project.assign_parameter_value(*fresh.instrument.setup_wavelength, 1.0).isEmpty());
        QVERIFY(!fresh.instrument.setup_wavelength->placeholder);
        text = text_of(fresh.name.value());
        QVERIFY(text.find("_instrument.setup_wavelength ?") == std::string::npos);
        QVERIFY(edi::essential_values(edi::experiment_from_edi_text(text))[0].known);
    }
    // The owner's first case: the experiment's default 1 Å wavelength, so the calculated peaks miss HRPT's. The peak
    // heights still set the level, and Messages warns about the positions.
    void defaultWavelengthWarnsAndStillScales() {
        const QUrl data = QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/app/tutorials/files/hrpt.xye");
        ProjectViewModel project(lbcoProject(1.0), nullptr);  // the 1 Å a new experiment starts at
        QSignalSpy notes(&project, &ProjectViewModel::information);
        QVERIFY(wait_for_load_answered(project, project.loadData(0, data)));
        QVERIFY(std::abs(peakRatioOf(*project.assistantProject()) - 1.0) < 1e-6);
        bool warned = false;
        for (const auto& note : notes) warned = warned || note.at(0).toString().contains("do not line up");
        QVERIFY(warned);
    }
    void stopKeepsOriginalOwner() {
        ProjectViewModel project(model(), nullptr);
        candidate(project);
        auto* fit = project.fit();
        fit->running_ = true;
        fit->restoreAcceptedOnStop(11);
        project.assistantProject()->structures[0]->cell.length_a.value = 9.0;
        fit->native_completion_ = [&](const edi::FitReport&, bool) { fit->candidate_owner_ = 22; };
        fit->ended(edi::FitReport{});
        QCOMPARE(project.assistantProject()->structures[0]->cell.length_a.value.get(), 9.0);
    }
    void stopDoesNotRestoreANewerAttempt() {
        ProjectViewModel project(model(), nullptr);
        candidate(project);
        auto* fit = project.fit();
        fit->submitted_attempt_ = fit->latest_attempt_ = 1;
        fit->running_ = true;
        fit->restoreAcceptedOnStop(11);
        project.assistantProject()->structures[0]->cell.length_a.value = 8.0;
        fit->native_completion_ = [&](const edi::FitReport&, bool) { fit->latest_attempt_ = 2; };
        fit->ended(edi::FitReport{});
        QCOMPARE(project.assistantProject()->structures[0]->cell.length_a.value.get(), 8.0);
    }
    void stopPreservesUndoAfterFailedPublication_data() {
        QTest::addColumn<bool>("running");
        QTest::newRow("idle") << false;
        QTest::newRow("finishing-fit") << true;
    }
    void stopPreservesUndoAfterFailedPublication() {
        QFETCH(bool, running);
        ProjectViewModel project(model(), nullptr);
        candidate(project);
        auto* fit = project.fit();
        const auto value = [&project] { return project.assistantProject()->structures[0]->cell.length_a.value.get(); };
        const double before = value();
        const double edited = before + 1.0;
        {
            ProjectViewModel::AssistantEditScope edit(&project, 7);
            auto& length = project.assistantProject()->structures[0]->cell.length_a;
            const auto outcome = project.applyRecordedEdit(project.valueEdit(length, edited), false);
            QVERIFY2(outcome.applied && outcome.published, qPrintable(outcome.message));
        }
        QCOMPARE(value(), edited);
        const auto undo_depth = project.history_.undo_steps().size();
        QVERIFY(project.canUndo());
        project.holdPublicationFailure(QStringLiteral("The trial edit could not be shown"));
        QVERIFY(project.editRefusalPersistent());

        if (running) {
            fit->submitted_attempt_ = fit->latest_attempt_ = 1;
            fit->running_ = true;
        }
        fit->restoreAcceptedOnStop(11);
        if (running) {
            QVERIFY(fit->stop_rollback_);
            fit->ended(edi::FitReport{});
        }

        QCOMPARE(value(), edited);
        QCOMPARE(project.history_.undo_steps().size(), undo_depth);
        QVERIFY(fit->candidate_);
        QVERIFY(project.editRefusalPersistent());
        fit->setAssistantBusy(false);
        QVERIFY(project.editRefusal().contains(QStringLiteral("Undo or reopen")));
        project.undo();
        QCOMPARE(value(), before);
        QCOMPARE(project.history_.undo_steps().size(), undo_depth - 1);
        QVERIFY(!project.editRefusalPersistent());
    }
    void viewSettingsRefusedDuringTrial() {
        ProjectViewModel project(model(), nullptr);
        candidate(project);
        const auto before = project.assistantProject()->structure_view.get();
        const bool labels = project.structureViewOptions()->showLabels();
        QSignalSpy refused(&project, &ProjectViewModel::refused);
        project.structureViewOptions()->setShowLabels(!labels);
        QCOMPARE(project.assistantProject()->structure_view.get(), before);
        QCOMPARE(project.structureViewOptions()->showLabels(), labels);
        QCOMPARE(refused.size(), 1);
        QVERIFY(refused.front().front().toString().startsWith("The assistant is trying a change."));
    }
    void reportRefusedBeforeWriting() {
        ProjectViewModel project(model(), nullptr);
        QTemporaryDir folder;
        project.assistantProject()->path = folder.path().toStdString();
        candidate(project);
        QSignalSpy failure(project.report(), &ReportViewModel::saveFailed);
        project.report()->saveReport(QStringLiteral("sans-serif"));
        QCOMPARE(failure.size(), 1);
        QVERIFY(!QDir(folder.path()).exists("reports"));
        QVERIFY(project.assistantProject()->report_files.empty());
    }
    // A PDF takes its figures before the report is written. The project's texts made in the background meanwhile leave
    // the report as it is until the save is over; an edit does not, also one undone again.
    void reportFiguresOutlastTheTextsButNoEdit_data() {
        QTest::addColumn<QString>("meanwhile");
        for (const char* meanwhile : {"texts", "texts, no figure", "texts, page gone", "edited", "edited and undone"})
            QTest::newRow(meanwhile) << QString::fromLatin1(meanwhile);
    }
    void reportFiguresOutlastTheTextsButNoEdit() {
        QFETCH(QString, meanwhile);
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(copy.path())));
        ProjectViewModel& project = *session.project();
        project.assistantProject()->report_html_offline = false;
        const auto settled = [&] { return !project.calculating() && project.readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
        ReportViewModel& report = *project.report();
        report.setWritesPdf(true);
        report.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(!report.calculating(), 30000);
        QImage figure(16, 16, QImage::Format_ARGB32);
        figure.fill(Qt::white);
        QSignalSpy failures(&report, &ReportViewModel::saveFailed);
        QSignalSpy saved(&report, &ReportViewModel::saved);
        report.prepareSave();
        QSignalSpy begun(&report, &ReportViewModel::partsMadeChanged);
        report.setFigure(QStringLiteral("structure-0"), figure);
        if (meanwhile.startsWith(QStringLiteral("texts"))) {
            project.saved_files_.reset();
            project.makeTextsLater();
            QTRY_VERIFY_WITH_TIMEOUT(project.saved_files_.has_value(), 30000);
            QCOMPARE(begun.count(), 0);
            if (meanwhile.endsWith(QStringLiteral("page gone"))) {
                report.setActive(false);
                QCOMPARE(begun.count(), 0);
                report.setActive(true);
                QVERIFY(begun.count() > 0);  // the page shown again makes the report the texts asked for
                return;
            }
            if (meanwhile.endsWith(QStringLiteral("no figure"))) report.refuseMissingFigures({QStringLiteral("structure-0")});
            else report.saveReport(QStringLiteral("sans-serif"));
            const bool written = meanwhile == QStringLiteral("texts");
            QCOMPARE(saved.count(), written ? 1 : 0);
            QCOMPARE(failures.count(), written ? 0 : 1);
            QVERIFY(begun.count() > 0);  // the report is made again once the save is over
            return;
        }
        auto& cell = project.assistantProject()->structures[0]->cell.length_a;
        QVERIFY(project.applyRecordedEdit(project.valueEdit(cell, cell.value.get() + 0.002), false).applied);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
        if (meanwhile.endsWith(QStringLiteral("undone"))) {
            project.undo();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
        }
        report.saveReport(QStringLiteral("sans-serif"));
        QCOMPARE(saved.count(), 0);
        QCOMPARE(failures.count(), 1);
        QVERIFY(failures.front().front().toString().contains(QStringLiteral("while its figures were taken")));
    }
    void reportBetweenTurnsRetiresCandidate() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(copy.path())));
        ProjectViewModel& project = *session.project();
        project.assistantProject()->report_html_offline = false;
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 30000);
        QTemporaryDir output;
        const QDir folder(output.filePath("saved"));
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(folder.path())), qPrintable(session.lastError()));
        AssistantViewModel assistant;
        assistant.setProject(&project);
        candidate(project);
        project.fit()->setAssistantBusy(false);
        QSignalSpy failures(project.report(), &ReportViewModel::saveFailed);
        project.report()->saveReport(QStringLiteral("sans-serif"));
        QCOMPARE(failures.size(), 0);
        QVERIFY(!project.assistantProject()->report_files.empty());
        for (const auto& row : project.assistantProject()->report_files)
            QVERIFY(QFile::exists(folder.filePath("reports/" + QString::fromStdString(row->name.value()))));
        const auto disk = edi::load_project(folder.path().toStdString());
        QCOMPARE(disk.report_files.size(), project.assistantProject()->report_files.size());
        QVERIFY(!project.fit()->candidate_);
        QVERIFY(!project.fit()->restoreAccepted(11));
        for (const auto& row : project.assistantProject()->report_files)
            QVERIFY(QFile::exists(folder.filePath("reports/" + QString::fromStdString(row->name.value()))));
    }
    // The assistant's steps stay apart while its trial is open: rejected they go and the redo steps come back; taken
    // over by the user's edit or accepted by its fit they join the others, and a refused edit leaves the trial open.
    void aTrialJoinsTheHistoryWholeOrLeavesNothing_data() {
        QTest::addColumn<QString>("end");
        for (const char* end : {"rejected", "stopped", "taken-over", "refused-edit", "undone-by-user", "saved"})
            QTest::newRow(end) << QString::fromLatin1(end);
    }
    void aTrialJoinsTheHistoryWholeOrLeavesNothing() {
        QFETCH(QString, end);
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(copy.path())));
        ProjectViewModel& project = *session.project();
        FitViewModel& fit = *project.fit();
        const auto ready = [&] { return !project.calculating() && project.readyForEdit(); };
        const auto state = [&] {
            edi::Project held = project.project();
            return edi::capture(held, edi::Footprint::document());
        };
        const auto same = [](const edi::Capture& one, const edi::Capture& other) {
            return edi::changed_slots(one, other).empty();
        };
        const auto length = [&] { return project.parameterNamed(QStringLiteral("lbco.cell.length_a")); };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
        for (int at = 0; at < 2; ++at) {
            length()->setValue(length()->value() + 0.001);
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
        }
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(ready() && project.canRedo(), 30000);
        const edi::Capture opened = state();
        const std::size_t steps = project.history_.undo_steps().size();
        const edi::History::Revision revision = project.history_.revision();
        const bool modified = project.modified();

        fit.accepted_fit_ = std::make_shared<const edi::Project>(project.project());
        fit.accepted_step_ = project.newestStep();
        fit.setAssistantBusy(true);
        // As the assistant's session does at every edit, in place of this session's own, which ran no fit.
        disconnect(&project, &ProjectViewModel::projectEdited, nullptr, nullptr);
        fit.manual_since_accepted_ = false;
        connect(&project, &ProjectViewModel::projectEdited, this, [&] {
            if (project.assistant_edit_ != 0) fit.markCandidate(11);
            else fit.dropCandidate();
        });
        const double before = length()->value();
        for (int at = 0; at < 2; ++at) {
            ProjectViewModel::AssistantEditScope edit(&project, 7);
            auto& cell = project.assistantProject()->structures[0]->cell.length_a;
            const auto outcome = project.applyRecordedEdit(project.valueEdit(cell, before + 0.002 * (at + 1)), false);
            QVERIFY2(outcome.applied, qPrintable(outcome.message));
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
        }
        QVERIFY(project.history_.trial_open() && fit.candidate_);
        QCOMPARE(project.history_.undo_steps().size(), steps + 2);
        QVERIFY(!project.canRedo());
        QVERIFY(project.undoLabel().contains(QStringLiteral("(assistant)")));
        fit.setAssistantBusy(true);  // this session's own assistant, idle, may have said otherwise after an edit
        QVERIFY2(project.undoBlocked().contains(QStringLiteral("assistant")), qPrintable(project.undoBlocked()));
        const edi::Capture tried = state();

        if (end == QLatin1String("rejected") || end == QLatin1String("stopped")) {
            if (end == QLatin1String("stopped")) fit.restoreAcceptedOnStop(11);
            else QVERIFY(fit.restoreAccepted(11));
            fit.setAssistantBusy(false);
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
            QVERIFY(!project.history_.trial_open() && !fit.candidate_ && project.undoBlocked().isEmpty());
            QVERIFY(same(state(), opened) && project.canRedo());
            QCOMPARE(project.history_.undo_steps().size(), steps);
            QCOMPARE(project.history_.revision(), revision);
            QCOMPARE(project.modified(), modified);
            return;
        }
        fit.setAssistantBusy(false);
        QVERIFY(project.undoBlocked().isEmpty());
        if (end == QLatin1String("refused-edit")) {
            // The peak widths have no value with it: the edit takes the trial over, and gives it back as it is refused.
            QSignalSpy refusals(&project, &ProjectViewModel::refused);
            edi::Parameter& width = *project.assistantProject()->experiments[0]->peak.broad_gauss_w;
            QVERIFY(project.assign_parameter_value(width, -10.0).isEmpty());
            QVERIFY(!project.history_.trial_open());
            QTRY_COMPARE_WITH_TIMEOUT(refusals.count(), 1, 30000);
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
            QVERIFY(project.history_.trial_open() && fit.candidate_ && same(state(), tried));
            QCOMPARE(project.history_.undo_steps().size(), steps + 2);
            QVERIFY(fit.restoreAccepted(11));
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
            QVERIFY(same(state(), opened) && project.canRedo());
            return;
        }
        if (end == QLatin1String("taken-over")) {
            length()->setValue(before + 0.01);
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
            QCOMPARE(project.history_.undo_steps().size(), steps + 3);
        } else if (end == QLatin1String("undone-by-user")) {
            project.undo();
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
            QCOMPARE(project.history_.undo_steps().size(), steps + 1);
            QVERIFY(project.canRedo());
            project.redo();
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
            QVERIFY(same(state(), tried));
        } else {
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(ready() && !project.saving(), 30000);
            QVERIFY(!project.modified());
        }
        QVERIFY(!project.history_.trial_open() && !fit.restoreAccepted(11));
        while (project.history_.undo_steps().size() > steps) {
            project.undo();
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
        }
        if (end != QLatin1String("saved")) QVERIFY(same(state(), opened));  // a save rounds the values
    }
    // A report the trial saved goes with it, unless its file changed since; then its row and its file stay.
    void aRejectedTrialTakesItsReport_data() {
        QTest::addColumn<bool>("changed");
        QTest::addColumn<bool>("linked");
        QTest::newRow("as-written") << false << false;
        QTest::newRow("changed-since") << true << false;
#ifndef Q_OS_WIN  // a link to a folder needs a right of its own there
        QTest::newRow("behind a link") << false << true;
#endif
    }
    void anAssistantFitIsItsTrialsFromItsStart_data() {
        QTest::addColumn<bool>("visible");
        QTest::newRow("its own start") << false;
        QTest::newRow("the Fit button its shown action presses") << true;
    }

    // A fit the assistant starts is its trial's from its start, by either route, even as the first thing it does after
    // an accepted fit: stopped, the accepted project comes back and the history is as it was; finished, its step is the
    // assistant's. A fit refused before a worker took it does not take an open trial over by itself.
    void anAssistantFitIsItsTrialsFromItsStart() {
        QFETCH(bool, visible);
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(copy.path())));
        ProjectViewModel& project = *session.project();
        FitViewModel& fit = *project.fit();
        const auto ready = [&] { return !project.calculating() && project.readyForEdit() && !fit.running(); };
        const auto state = [&] {
            edi::Project held = project.project();
            return edi::capture(held, edi::Footprint::document());
        };
        bool done = false;
        const auto finished = [&done](const edi::FitReport&, bool) { done = true; };
        // As the assistant starts its fit: through the native start, or by preparing its completion and pressing Fit.
        const auto start = [&](std::uint64_t attempt) {
            done = false;
            if (!visible) return fit.startNative(finished, attempt, 11);
            fit.prepareNativeCompletion(finished, attempt, 11);
            fit.startUserFit(true);
        };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
        fit.accepted_fit_ = std::make_shared<const edi::Project>(project.project());
        fit.accepted_step_ = project.newestStep();
        const edi::Capture accepted = state();
        const std::size_t steps = project.history_.undo_steps().size();
        fit.setAssistantBusy(true);
        fit.manual_since_accepted_ = false;

        // Stopped: as the assistant's Stop does, the rollback is asked for while the fit runs.
        QVERIFY(!project.history_.trial_open());
        std::uint64_t attempt = fit.beginAttempt();
        start(attempt);
        QVERIFY(fit.nativeActive());
        QVERIFY(project.history_.trial_open() && fit.candidate_);
        fit.restoreAcceptedOnStop(11);
        fit.cancel();
        QTRY_VERIFY_WITH_TIMEOUT(done && ready(), 240000);
        QVERIFY(fit.nativeFitSettles(attempt));
        QTRY_VERIFY_WITH_TIMEOUT(!project.history_.trial_open() && !fit.candidate_, 30000);
        QVERIFY(edi::changed_slots(state(), accepted).empty());
        QCOMPARE(project.history_.undo_steps().size(), steps);

        // Refused before a worker took it, with a trial already open: the fit view leaves it to the assistant to end.
        project.openTrial();
        fit.markCandidate(11);
        QVERIFY(project.history_.trial_open());
        fit.available_ = false;
        attempt = fit.beginAttempt();
        start(attempt);
        QVERIFY(!fit.nativeActive() && !fit.nativeFitSettles(attempt));
        QVERIFY(project.history_.trial_open() && fit.candidate_);
        fit.discardNativePreparation(fit.native_completion_serial_);
        fit.dropCandidate();
        fit.available_ = true;
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);

        // Finished: the fit's step is labelled as the assistant's, though the native job ended before adoption.
        fit.accepted_fit_ = std::make_shared<const edi::Project>(project.project());
        fit.accepted_step_ = project.newestStep();
        fit.manual_since_accepted_ = false;
        start(fit.beginAttempt());
        QTRY_VERIFY_WITH_TIMEOUT(done && ready(), 240000);
        QCOMPARE(project.undoLabel(), QStringLiteral("Fit (assistant)"));
        fit.setAssistantBusy(false);
    }

    void aRejectedTrialTakesItsReport() {
        QFETCH(bool, changed);
        QFETCH(bool, linked);
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(copy.path())));
        ProjectViewModel& project = *session.project();
        project.assistantProject()->report_html_offline = false;
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 30000);
        FitViewModel& fit = *project.fit();
        fit.accepted_fit_ = std::make_shared<const edi::Project>(project.project());
        fit.setAssistantBusy(true);
        disconnect(&project, &ProjectViewModel::projectEdited, nullptr, nullptr);
        connect(&project, &ProjectViewModel::projectEdited, this, [&] {
            if (project.assistant_edit_ != 0) fit.markCandidate(11);
            else fit.dropCandidate();
        });
        const std::size_t rows = project.project().report_files.size();
        {
            ProjectViewModel::AssistantEditScope edit(&project, 7);
            auto& cell = project.assistantProject()->structures[0]->cell.length_a;
            const double tried = cell.value.get() + 0.002;
            QVERIFY(project.applyRecordedEdit(project.valueEdit(cell, tried), false).applied);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating() && project.readyForEdit(), 30000);
        QSignalSpy failures(project.report(), &ReportViewModel::saveFailed);
        {
            ProjectViewModel::AssistantEditScope edit(&project, 7);
            project.report()->saveReport(QStringLiteral("sans-serif"));
        }
        QCOMPARE(failures.count(), 0);
        QVERIFY(project.project().report_files.size() > rows);
        const auto& row = project.project().report_files.back();
        const QString path = copy.filePath(QStringLiteral("reports/") + QString::fromStdString(row->name.value()));
        const std::string name = row->name.value();
        QVERIFY(QFile::exists(path));
        if (changed) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::Append) && file.write("\nmine\n") > 0);
        }
        // With reports/ moved away behind a link, the report goes from the project and stays in the other place (ADR-0039).
        QTemporaryDir other;
        const QString moved = other.filePath(QStringLiteral("reports"));
        if (linked) QVERIFY(QFile::rename(copy.filePath(QStringLiteral("reports")), moved) && QFile::link(moved, copy.filePath(QStringLiteral("reports"))));
        QSignalSpy told(&project, &ProjectViewModel::message);
        QVERIFY(fit.restoreAccepted(11));
        QCOMPARE(QFile::exists(path), changed);
        if (linked) QVERIFY(QFile::exists(QDir(moved).filePath(QString::fromStdString(name))));
        const auto held = [&](const edi::Project& in) {
            return std::ranges::any_of(in.report_files, [&](const auto& each) { return each->name.value() == name; });
        };
        QCOMPARE(held(project.project()), changed);
        QCOMPARE(held(edi::load_project(copy.path().toStdString())), changed);
        QCOMPARE(told.count(), changed ? 1 : 0);
        fit.setAssistantBusy(false);
    }
    void assistantFollowupCanFreeAndSave() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(copy.path())));
        ProjectViewModel& project = *session.project();
        project.assistantProject()->minimizer_max_iterations = 2;
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 30000);
        candidate(project);
        auto& coefficient = project.assistantProject()->experiment().peak.broad_gauss_u;
        {
            ProjectViewModel::AssistantEditScope edit(&project, 7);
            const auto result = project.applyRecordedEdit(edi::Edit::assign(coefficient->free, true), false);
            QVERIFY2(result.applied, qPrintable(result.message));
        }
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 30000);
        QVERIFY(coefficient->free.get());
        bool fitted = false, adopted = false;
        project.fit()->startNative([&](const edi::FitReport& report, bool presented) {
            fitted = true;
            adopted = report.adopted() && presented;
        }, 0);
        QTRY_VERIFY_WITH_TIMEOUT(fitted, 30000);
        QVERIFY(!project.fit()->native_completion_);
        QVERIFY(adopted);
        QTemporaryDir output;
        const auto target = output.filePath("saved");
        // A save waits until the fit's results files are written (e95b3f75e).
        QTRY_VERIFY_WITH_TIMEOUT(!project.fit()->finishing(), 30000);
        {
            ProjectViewModel::AssistantEditScope edit(&project, 8);
            QVERIFY2(session.saveAs(QUrl::fromLocalFile(target)), qPrintable(session.lastError()));
        }
        const auto saved = edi::load_project(target.toStdString());
        QVERIFY(saved.experiment().peak.broad_gauss_u->free.get());
        QCOMPARE(saved.experiment().peak.broad_gauss_u->value.get(), coefficient->value.get());
        QVERIFY(!project.fit()->trialOpen());
    }
    void observerCannotSaveCopyDuringOwnEdit_data() {
        QTest::addColumn<bool>("existing");
        QTest::newRow("fresh-folder") << false;
        QTest::newRow("existing-folder") << true;
    }
    void observerCannotSaveCopyDuringOwnEdit() {
        QFETCH(bool, existing);
        Session session(nullptr);
        QTemporaryDir copy;
        const auto source = lbcoCopy(copy);
        QVERIFY(!source.isEmpty());
        QVERIFY(session.openProject(QUrl::fromLocalFile(source)));
        auto* project = session.project();
        QVERIFY(project);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 30000);
        project->setModified(false);
        candidate(*project);
        QTemporaryDir output;
        const auto destination = existing ? output.path() : output.filePath("foreign");
        bool observed = false, saved = false;
        connect(project, &ProjectViewModel::modifiedChanged, this, [&] {
            if (observed) return;
            observed = true;
            saved = session.saveProjectAs(QUrl::fromLocalFile(destination), false, true);
        });
        {
            ProjectViewModel::AssistantEditScope edit(project, 7);
            const auto result = project->applyRecordedEdit(edi::Edit::assign(project->assistantProject()->metadata.title, std::string("candidate")), false);
            QVERIFY2(result.applied, qPrintable(result.message));
        }
        QVERIFY(observed);
        QVERIFY(!saved);
        QVERIFY(!QFile::exists(QDir(destination).filePath("project.edi")));
    }
    void assistantCanAddSharedSiteRelationAndFit() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        auto source = edi::load_project(copy.path().toStdString());
        source.aliases.clear();
        source.constraints.clear();
        source.minimizer_max_iterations = 2;
        auto* la = &source.structures[0]->atom_sites[0]->adp_iso;
        auto* ba = &source.structures[0]->atom_sites[1]->adp_iso;
        for (const auto& slot : edi::named_slots(source)) {
            slot.parameter->free = slot.parameter == ba;
            if (slot.parameter != la && slot.parameter != ba) continue;
            edi::ParameterAlias alias;
            alias.id = slot.parameter == la ? "b_la" : "b_ba";
            alias.parameter_unique_name = slot.unique_name;
            source.aliases.push_back(alias);
        }
        ProjectViewModel project(std::move(source), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 30000);
        candidate(project);
        ProjectEditor::RelationAction action;
        action.kind = ProjectEditor::RelationAction::Kind::ConstraintAppend;
        action.text = "shared_biso";
        action.expression = "b_la = b_ba";
        action.enabled = true;
        {
            ProjectViewModel::AssistantEditScope edit(&project, 7);
            auto input = project.prepareWidgetRelations(action);
            const auto result = project.analysis()->constraints()->appendComplete(action.text, action.expression, true);
            project.finishWidgetRelations(input);
            QVERIFY2(result.applied && result.published, qPrintable(result.message));
            QVERIFY(input->consumed);
            QCOMPARE(input->applied_result.constraint, project.assistantProject()->constraints[0].get());
        }
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 30000);
        QCOMPARE(project.assistantProject()->constraints.size(), std::size_t(1));
        bool completed = false, adopted = false;
        project.fit()->startNative([&](const edi::FitReport& report, bool presented) {
            completed = true;
            adopted = report.adopted() && presented;
        }, 0);
        QTRY_VERIFY_WITH_TIMEOUT(completed, 30000);
        QVERIFY(adopted);
        const auto& structure = *project.assistantProject()->structures[0];
        QVERIFY(std::abs(structure.atom_sites[0]->adp_iso.value.get() - structure.atom_sites[1]->adp_iso.value.get()) < 1e-8);
        QCOMPARE(project.assistantProject()->constraints[0]->expression.value(), std::string("b_la = b_ba"));
    }
    void retiringEditClearsOriginalProject() {
        ProjectViewModel original(model(), nullptr), successor(model(), nullptr);
        std::optional<ProjectViewModel::AssistantEditScope> edit;
        edit.emplace(&original, 7);
        QCOMPARE(original.assistant_edit_, std::uint64_t(7));
        edit.reset();
        QCOMPARE(original.assistant_edit_, std::uint64_t(0));
        edit.emplace(&successor, 8);
        QCOMPARE(original.assistant_edit_, std::uint64_t(0));
        edit.reset();
        QCOMPARE(successor.assistant_edit_, std::uint64_t(0));
    }
    void notificationCannotBorrowAssistantMarker() {
        ProjectViewModel project(model(), nullptr);
        candidate(project);
        project.assistant_edit_ = 7;
        connect(&project, &ProjectViewModel::projectEdited, this, [&] {
            QVERIFY(!project.criticalEditRefusal().isEmpty());
            QVERIFY(!project.saveRefusal().isEmpty());
        });
        project.notifyProjectEdited(7);
        QVERIFY(project.criticalEditRefusal().isEmpty());
        project.assistant_edit_ = 0;
        QVERIFY(!project.criticalEditRefusal().isEmpty());
    }
    void transportStopRestoresCompletedFit() {
        ProjectViewModel project(model(), nullptr);
        project.assistantProject()->fit_result.fitting_time = 1.0;
        candidate(project);
        auto* fit = project.fit();
        fit->running_ = true;
        fit->submitted_single_joint_ = true;
        fit->submitted_attempt_ = 1;
        fit->latest_attempt_ = 1;
        project.assistantProject()->structures[0]->cell.length_a.value = 7.0;
        project.assistantProject()->fit_result.fitting_time = 2.0;
        fit->restoreAcceptedOnStop(11);
        edi::FitReport report;
        report.status = edi::FitStatus::DONE;
        report.result.emplace();
        fit->ended(report);
        QCOMPARE(project.assistantProject()->structures[0]->cell.length_a.value.get(), 1.0);
        QCOMPARE(project.assistantProject()->fit_result.fitting_time, 1.0);
    }
    // A fit that ends shows how it ended before it says so. The user's own fit then asks for its results or says why
    // it was refused; the assistant's fit has both in its report.
    void endedFitShowsHowItEnded_data() {
        QTest::addColumn<bool>("adopted");
        QTest::addColumn<bool>("assistant");
        QTest::addColumn<QString>("iterations");
        QTest::addColumn<QString>("status");
        QTest::addColumn<QString>("outcome");
        QTest::addColumn<QStringList>("announced");
        // Three counted iterations after two trial ones.
        const QString steps = QStringLiteral("3 + 2 trial");
        const QString success = QStringLiteral("Success"), failed = QStringLiteral("Failed");
        QTest::newRow("adopted-user") << true << false << steps << success << QStringLiteral("success")
                                      << QStringList{QStringLiteral("finished: Success"), QStringLiteral("results")};
        QTest::newRow("adopted-assistant") << true << true << steps << success << QStringLiteral("success")
                                           << QStringList{QStringLiteral("finished: Success")};
        QTest::newRow("refused-user") << false << false << QString() << failed << QStringLiteral("failed")
                                      << QStringList{QStringLiteral("refused: The fit has no data")};
        QTest::newRow("refused-assistant") << false << true << QString() << failed << QStringLiteral("failed") << QStringList{};
    }
    void endedFitShowsHowItEnded() {
        QFETCH(bool, adopted);
        QFETCH(bool, assistant);
        QFETCH(QString, iterations);
        QFETCH(QString, status);
        QFETCH(QString, outcome);
        QFETCH(QStringList, announced);
        ProjectViewModel project(model(), nullptr);
        auto* fit = project.fit();
        fit->running_ = true;
        if (assistant) fit->native_completion_ = [](const edi::FitReport&, bool) {};
        QStringList heard;
        connect(fit, &FitViewModel::finished, this, [&] { heard << QStringLiteral("finished: ") + fit->status(); });
        connect(fit, &FitViewModel::automaticResultsRequested, this, [&] { heard << QStringLiteral("results"); });
        connect(fit, &FitViewModel::refused, this, [&](const QString& why) { heard << QStringLiteral("refused: ") + why; });
        edi::FitReport report;  // refused until it says otherwise
        if (adopted) {
            report.status = edi::FitStatus::DONE;
            auto& result = report.result.emplace();
            result.iterations = 3;
            result.multistart_probe_iterations = 2;
            result.pre_fit.reduced_chi_square = 4.0;
            result.reduced_chi_square = 2.0;
        } else {
            report.refusal = "The fit has no data";
        }
        fit->ended(report);
        const auto shown = [](double value) {
            return QString::fromStdString(edi::shown_text("fit_result.reduced_chi_square", value));
        };
        QVERIFY(!fit->running());
        QCOMPARE(heard, announced);
        QCOMPARE(fit->iterations(), iterations);
        QCOMPARE(fit->goodnessOfFit(), adopted ? QStringLiteral("%1 → %2").arg(shown(4.0), shown(2.0)) : QString());
        QCOMPARE(fit->status(), status);
        QCOMPARE(fit->outcome(), outcome);
    }
    void restoredAcceptedFitStaysInTheStatusBar() {
        ProjectViewModel project(model(), nullptr);
        auto& record = project.assistantProject()->fit_result;
        record.result_kind = "deterministic";
        record.scope = "single";
        record.exit_reason = "done";
        record.iterations = 7;
        record.reduced_chi_square = 2.5;
        record.fitting_time = 1.0;
        candidate(project);
        auto* fit = project.fit();
        // The trial's own fit is what the status bar shows until the restore.
        record.iterations = 3;
        record.reduced_chi_square = 9.0;
        fit->showRecord();
        QCOMPARE(fit->iterations(), QStringLiteral("3"));
        QVERIFY2(fit->restoreAccepted(11), "the accepted state must come back");
        QVERIFY2(project.assistantProject()->fit_result.held(), "the accepted state keeps its fit record");
        QCOMPARE(fit->iterations(), QStringLiteral("7"));
        QVERIFY2(!fit->outcome().isEmpty(), "the status bar's fit group needs the restored fit's outcome");
        QVERIFY2(!fit->status().isEmpty(), "the status bar names how the restored fit ended");
    }
    void assistantUndoShowsTheEarlierFit() {
        QTemporaryDir copy;
        QVERIFY(!lbcoCopy(copy).isEmpty());
        Session session(nullptr);
        QVERIFY(session.openProject(QUrl::fromLocalFile(copy.path())));
        ProjectViewModel& project = *session.project();
        project.assistantProject()->minimizer_max_iterations = 2;
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 30000);
        auto* fit = project.fit();
        const auto run = [&] {
            bool fitted = false;
            fit->startNative([&](const edi::FitReport&, bool) { fitted = true; }, 0);
            QTRY_VERIFY_WITH_TIMEOUT(fitted, 30000);
            QTRY_VERIFY_WITH_TIMEOUT(!fit->presenting_ && !project.calculating(), 30000);
        };
        run();
        QVERIFY2(fit->accepted_fit_, "the first fit is the accepted state");
        QVERIFY2(project.assistantProject()->fit_result.held(), "the first fit leaves its record");
        const std::optional<double> first_chi = project.assistantProject()->fit_result.reduced_chi_square;
        const int first_iterations = project.assistantProject()->fit_result.iterations;
        run();
        QVERIFY2(project.assistantProject()->fit_result.reduced_chi_square != first_chi,
                 "the second fit goes on from the first, so its chi-square differs");
        {
            ProjectViewModel::AssistantEditScope edit(&project, 9);
            const auto input = project.prepareFitUndo();
            project.undo();
            project.finishFitUndo(input);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 30000);
        const auto& back = project.assistantProject()->fit_result;
        QVERIFY2(back.held(), "the undo brings the first fit's record back");
        QVERIFY2(back.reduced_chi_square == first_chi, "the earlier fit's chi-square comes back");
        QCOMPARE(fit->iterations(), QString::number(first_iterations));
        QVERIFY2(!fit->outcome().isEmpty(), "the status bar's fit group must show the earlier fit");
    }
    // A guessed parameter path is refused with the tool that lists the exact paths, never a guessed path of its own
    // (the owner's LBCO run, 2026-12-14): a second wavelength the project lacks must not point at the first one.
    void unknownParameterPathNamesTheListingTool_data() {
        QTest::addColumn<QString>("path");
        QTest::newRow("wavelength") << QStringLiteral("experiment.instrument_radiation.wavelength");
        QTest::newRow("wavelength_2") << QStringLiteral("experiment.instrument_radiation.wavelength_2");
    }
    void unknownParameterPathNamesTheListingTool() {
        QFETCH(QString, path);
        edi::Project model = lbcoProject(1.494);
        std::vector<std::pair<std::string, bool>> before;
        const QJsonObject args{{"purpose", "Set the wavelength"},
            {"values", QJsonArray{QJsonObject{{"path", path}, {"value", 1.49}}}}};
        try {
            (void)assistant_native_edit(model, QStringLiteral("set_parameters"), args, before);
            QFAIL("an unknown parameter path was accepted");
        } catch (const std::exception& error) {
            const QString text = QString::fromUtf8(error.what());
            QCOMPARE(text, QStringLiteral("Unknown parameter path: ") + path +
                QStringLiteral(". Read the exact path with list_parameters before you retry; never guess a path."));
            QVERIFY2(!text.contains(QStringLiteral("setup_wavelength")), error.what());
        }
    }
    // While the assistant works a turn the user's Fit waits; the assistant's own visible Fit still runs.
    void userFitWaitsWhileTheAssistantWorks() {
        ProjectViewModel project(lbcoProject(1.494), nullptr);
        auto* fit = project.fit();
        QSignalSpy refused(fit, &FitViewModel::refused);
        QSignalSpy locked(fit, &FitViewModel::userFitLockedChanged);
        QVERIFY(!fit->userFitLocked());
        fit->setAssistantBusy(true);
        QVERIFY(fit->userFitLocked());
        QCOMPARE(locked.count(), 1);
        fit->start();
        fit->startAuto();
        QCOMPARE(refused.count(), 2);
        QVERIFY(refused.at(0).at(0).toString().contains(QStringLiteral("assistant")));
        QVERIFY(!fit->running());
        fit->setAssistantFitAllowed(true);
        QVERIFY(!fit->userFitLocked());
        fit->setAssistantFitAllowed(false);
        QVERIFY(fit->userFitLocked());
        fit->setAssistantBusy(false);
        QVERIFY(!fit->userFitLocked());
    }
    // A CIF in capitals (an online search's Co2SiO4) names Co and Si; its data load must not be undone over them.
    void capitalTypeSymbolsLoadAsElements() {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("capitals.cif"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("data_capitals\n_cell_length_a 4.0\n_cell_length_b 4.0\n_cell_length_c 4.0\n"
                   "_cell_angle_alpha 90\n_cell_angle_beta 90\n_cell_angle_gamma 90\n"
                   "_symmetry_space_group_name_H-M 'P m -3 m'\n"
                   "loop_\n_atom_site_label\n_atom_site_type_symbol\n_atom_site_fract_x\n_atom_site_fract_y\n"
                   "_atom_site_fract_z\n_atom_site_occupancy\n_atom_site_B_iso_or_equiv\n"
                   "Co1 CO 0 0 0 1 0.5\nSi1 SI 0.5 0.5 0.5 1 0.5\nO1 O 0 0.5 0.5 1 0.5\n");
        file.close();
        const edi::Structure structure = edi::load_structure_file(path.toStdString());
        QCOMPARE(structure.atom_sites.size(), std::size_t(3));
        QCOMPARE(structure.atom_sites[0]->type_symbol.value(), std::string("Co"));
        QCOMPARE(structure.atom_sites[1]->type_symbol.value(), std::string("Si"));
        QCOMPARE(structure.atom_sites[2]->type_symbol.value(), std::string("O"));
        QCOMPARE(edi::element_case("CO2+"), std::string("Co2+"));
        QCOMPARE(edi::element_case("2H"), std::string("2H"));
        QCOMPARE(edi::element_case("D"), std::string("D"));
        QCOMPARE(edi::element_case("XX"), std::string("XX"));
    }
    // An imported magnetic CIF in capitals keys its radial coefficients by the same symbol as its sites: both are read
    // in element case, so the coefficients stay attached to Co. A block that also spells Co keeps its CO as written.
    void capitalMagneticCifKeysFollowTheirSites() {
        QFile source(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/magnetic_k_set/coupled_p4.mcif");
        QVERIFY(source.open(QIODevice::ReadOnly));
        const QString original = QString::fromUtf8(source.readAll());
        const QString coefficients = QStringLiteral(
            "loop_\n_atom_type_scat.symbol\n_atom_type_scat.neutron_magnetic_j0_A1\n_atom_type_scat.neutron_magnetic_j0_a2\n"
            "_atom_type_scat.neutron_magnetic_j0_B1\n_atom_type_scat.neutron_magnetic_j0_b2\n"
            "_atom_type_scat.neutron_magnetic_j0_C1\n_atom_type_scat.neutron_magnetic_j0_c2\n"
            "_atom_type_scat.neutron_magnetic_j0_D\nCO 0.4 10 0.6 3 0 1 0.01\n");
        const auto load = [&](const QString& text) {
            QTemporaryDir dir;
            const QString path = dir.filePath(QStringLiteral("capitals.mcif"));
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly)) return edi::Structure{};
            file.write(text.toUtf8());
            file.close();
            return edi::load_structure_file(path.toStdString());
        };
        QString both = original;
        both.replace(QStringLiteral("Co1 Co 0 0 0 1"), QStringLiteral("Co1 CO 0 0 0 1"));
        both.replace(QStringLiteral("Co2 Co 0.5 0 0 1"), QStringLiteral("Co2 CO 0.5 0 0 1"));
        both.replace(QStringLiteral("loop_\n_atom_site_moment.label"), coefficients + QStringLiteral("loop_\n_atom_site_moment.label"));
        QCOMPARE(both.count(QStringLiteral(" CO ")), 2);
        const edi::Structure imported = load(both);
        QCOMPARE(imported.atom_sites.size(), std::size_t(2));
        for (const auto& site : imported.atom_sites) QCOMPARE(site->type_symbol.value(), std::string("Co"));
        QCOMPARE(imported.magnetic->radial_coefficients.size(), std::size_t(1));
        QCOMPARE(imported.magnetic->radial_coefficients[0].first, std::string("Co"));
        QString mixed = both;
        mixed.replace(QStringLiteral("Co2 CO 0.5 0 0 1"), QStringLiteral("Co2 Co 0.5 0 0 1"));
        const edi::Structure kept = load(mixed);
        QCOMPARE(kept.atom_sites[0]->type_symbol.value(), std::string("CO"));
        QCOMPARE(kept.magnetic->radial_coefficients[0].first, std::string("CO"));
    }
    // A saved project keeps its type symbols exactly as written, so a saved alias on a form-factor coefficient keyed HO
    // still resolves when it reopens.
    void savedProjectKeepsItsTypeSpelling() {
        QTemporaryDir copy;
        const QString root = exampleCopy(copy, QStringLiteral("pd-neut-tof_ho2bacuo5-wish"));
        QVERIFY(!root.isEmpty());
        const auto edit = [&](const QString& relative, const std::function<void(QString&)>& change) {
            QFile file(QDir(root).filePath(relative));
            if (!file.open(QIODevice::ReadOnly)) return false;
            QString text = QString::fromUtf8(file.readAll());
            file.close();
            change(text);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
            file.write(text.toUtf8());
            return true;
        };
        QVERIFY(edit(QStringLiteral("structures/Ho2BaCuO5.edi"), [](QString& text) {
            text.replace(QRegularExpression(QStringLiteral("^(Ho\\d_\\d) Ho "), QRegularExpression::MultilineOption),
                         QStringLiteral("\\1 HO "));
            text.replace(QStringLiteral("\nHo Ho3+"), QStringLiteral("\nHO Ho3+"));
            text.replace(QStringLiteral("\nHo 0.0432"), QStringLiteral("\nHO 0.0432"));
        }));
        QVERIFY(edit(QStringLiteral("analysis/analysis.edi"), [](QString& text) {
            text.replace(QStringLiteral("fp248_3 Ho2BaCuO5.atom_site.O1_4.adp_iso"),
                         QStringLiteral("fp248_3 Ho2BaCuO5.atom_site.O1_4.adp_iso\n"
                                        "fpho Ho2BaCuO5.magnetic_form_factor.HO.j2_coefficient"));
        }));
        const edi::Project project = edi::load_project((root + "/project.edi").toStdString());
        const edi::Structure* structure = nullptr;
        for (const auto& candidate : project.structures)
            if (candidate->name.value() == "Ho2BaCuO5") structure = candidate.get();
        QVERIFY(structure);
        int written = 0;
        for (const auto& site : structure->atom_sites) written += site->type_symbol.value() == "HO" ? 1 : 0;
        QCOMPARE(written, 4);
        QCOMPARE(structure->magnetic->radial_coefficients[0].first, std::string("HO"));
        QCOMPARE(structure->magnetic_form_factors[0]->id.value(), std::string("HO"));
        bool aliased = false;
        for (const auto& alias : project.aliases)
            aliased = aliased || alias->parameter_unique_name.value() == "Ho2BaCuO5.magnetic_form_factor.HO.j2_coefficient";
        QVERIFY(aliased);
    }
    // A site whose type names no element is refused in plain words, with the element a case fix gives.
    void unknownTypeSymbolIsRefusedInPlainWords_data() {
        QTest::addColumn<QString>("type");
        QTest::addColumn<QString>("refusal");
        QTest::newRow("CO") << QStringLiteral("CO")
                            << QStringLiteral("Type symbol CO is not an element name; did you mean Co?");
        QTest::newRow("XQ") << QStringLiteral("XQ") << QStringLiteral("Type symbol XQ is not an element name");
    }
    void unknownTypeSymbolIsRefusedInPlainWords() {
        QFETCH(QString, type);
        QFETCH(QString, refusal);
        edi::WorkSnapshot snapshot{lbcoProject(1.494), {}};
        bool typed = false;
        for (auto& site : snapshot.project.structures[0]->atom_sites) {
            if (site->id.value() != "Co") continue;
            site->type_symbol = type.toStdString();
            typed = true;
        }
        QVERIFY(typed);
        const edi::work::CancelToken token;
        const edi::CalculationResult result = edi::calculate(snapshot, token);
        QCOMPARE(QString::fromStdString(result.refusal), refusal);
    }
    // What the worker was given before is done and told.
    static void workerDone(ProjectViewModel& project) {
        for (int round = 0; round < 2; ++round) {
            const auto done = std::make_shared<bool>(false);
            project.worker_->submit("test", [done](const edi::work::CancelToken&, const edi::work::Emit&) -> edi::work::Delivery {
                return [done] { *done = true; };
            });
            QTRY_VERIFY_WITH_TIMEOUT(*done, 30000);
            QCoreApplication::processEvents();
        }
    }
    // A width term of the project, set by the assistant or the user.
    static void setWidth(ProjectViewModel& project, char term, double value, bool assistant = true) {
        std::optional<ProjectViewModel::AssistantEditScope> scope;
        if (assistant) scope.emplace(&project, 1);
        const auto& peak = project.assistantProject()->experiments[0]->peak;
        const edi::Parameter* parameter = term == 'u' ? &*peak.broad_gauss_u : term == 'v' ? &*peak.broad_gauss_v : &*peak.broad_gauss_w;
        for (const auto& slot : edi::named_slots(*project.assistantProject()))
            if (slot.parameter == parameter) {
                project.parameterNamed(QString::fromStdString(slot.unique_name))->setValue(value);
                break;
            }
    }
    static std::array<double, 3> widths(ProjectViewModel& project) {
        const auto& peak = project.assistantProject()->experiments[0]->peak;
        return {peak.broad_gauss_u->value.get(), peak.broad_gauss_v->value.get(), peak.broad_gauss_w->value.get()};
    }
    // The width terms the next fit of a shown Auto fit starts from, as the assistant's step sets them: in one edit, or one
    // after the other where a step has no more than one.
    static void setForNextFit(ProjectViewModel& project, const std::vector<std::pair<char, double>>& values) {
        const ProjectViewModel::AssistantEditScope scope(&project, 1);
        const auto& peak = project.assistantProject()->experiments[0]->peak;
        const auto term = [&](char name) -> const edi::Parameter* {
            return name == 'u' ? &*peak.broad_gauss_u : name == 'v' ? &*peak.broad_gauss_v : &*peak.broad_gauss_w;
        };
        const auto together = [&](auto& input) {
            if constexpr (requires { input.together; }) {
                for (const auto& [other, to] : values) input.together.emplace_back(term(other), to);
                input.next_fit = true;
                return true;
            }
            return false;
        };
        for (const auto& [name, value] : values) {
            QTRY_VERIFY_WITH_TIMEOUT(project.readyForEdit(), 30000);
            const auto input = project.prepareWidgetValue(*term(name), value);
            const bool all = together(*input);
            for (const auto& slot : edi::named_slots(*project.assistantProject()))
                if (slot.parameter == term(name)) {
                    project.parameterNamed(QString::fromStdString(slot.unique_name))->setValue(value);
                    break;
                }
            project.finishWidgetInput(input);
            QVERIFY2(input->outcome.applied, qPrintable(input->outcome.message));
            if (all) return;
            workerDone(project);
        }
    }
    // A value of a shown Auto fit that lands while the user holds a slider is the fit's: Undo of the drag takes back only what
    // the slider changed, whether it had moved before that value or not at all.
    void shownFitValueIsNoPartOfAHeldSlidersDrag_data() {
        QTest::addColumn<bool>("moved");
        QTest::addColumn<bool>("restored");
        QTest::newRow("held, the fit's value goes back") << false << true;
        QTest::newRow("held, the fit's value stays") << false << false;
        QTest::newRow("moved, the fit's value goes back") << true << true;
        QTest::newRow("moved, the fit's value stays") << true << false;
    }
    void shownFitValueIsNoPartOfAHeldSlidersDrag() {
        QFETCH(bool, moved);
        QFETCH(bool, restored);
        ProjectViewModel project(lbcoProject(std::nullopt), nullptr);
        const auto decided = [&] { return !project.calculating() && !project.editUndecided() && project.readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(decided(), 60000);
        const auto before = widths(project);
        auto fitted = before;
        fitted[2] = 0.3;
        const auto cell = [&] { return project.assistantProject()->structures[0]->cell.length_a.value.get(); };
        const double side = cell();
        const bool modified = project.modified();
        project.fit()->starting_.before = std::make_shared<edi::Project>(*project.assistantProject());
        project.openShownFit([] {});
        project.setAdjusting(true);
        if (moved) project.parameterNamed("lbco.cell.length_a")->setValue(3.9);
        QCOMPARE(cell(), moved ? 3.9 : side);
        setForNextFit(project, {{'w', 0.3}});
        if (QTest::currentTestFailed()) return;
        QCOMPARE(widths(project), fitted);
        project.setAdjusting(false);
        workerDone(project);
        if (restored) setForNextFit(project, {{'w', before[2]}});
        if (QTest::currentTestFailed()) return;
        workerDone(project);
        project.endShownFit(restored);
        QTRY_VERIFY_WITH_TIMEOUT(decided(), 30000);
        QCOMPARE(widths(project), restored ? before : fitted);
        QCOMPARE(cell(), moved ? 3.9 : side);
        QCOMPARE(project.modified(), modified || moved || !restored);
        if (!restored) {
            // What the fit left is one step of its own.
            QVERIFY(project.canUndo());
            project.undo();
            QTRY_VERIFY_WITH_TIMEOUT(decided(), 30000);
            QCOMPARE(widths(project), before);
            QCOMPARE(cell(), moved ? 3.9 : side);
        }
        QCOMPARE(project.canUndo(), moved);
        if (moved) project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(decided(), 30000);
        QCOMPARE(widths(project), before);
        QCOMPARE(cell(), side);
        QCOMPARE(project.modified(), modified);
        QVERIFY(!project.canUndo());
    }
    // A released slider announces a change of the project only when it made one, once: not for a calculation that came while it
    // was held, a move that was refused, or a value of a shown Auto fit, which announces itself.
    void releasedSliderAnnouncesOnlyItsOwnChange_data() {
        QTest::addColumn<QString>("held");
        for (const char* held : {"not moved", "moved", "moved twice", "moved and back", "shown fit: not moved", "shown fit: moved",
                                 "shown fit: move refused", "shown fit: its own value"})
            QTest::newRow(held) << held;
    }
    void releasedSliderAnnouncesOnlyItsOwnChange() {
        QFETCH(QString, held);
        ProjectViewModel project(lbcoProject(std::nullopt), nullptr);
        const auto decided = [&] { return !project.calculating() && !project.editUndecided() && project.readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(decided(), 60000);
        const bool shown = held.startsWith("shown fit"), own = held.endsWith("its own value"), refused = held.endsWith("refused");
        auto* cell = project.parameterNamed("lbco.cell.length_a");
        QVERIFY(cell);
        const double side = cell->value();
        if (shown) {
            project.fit()->starting_.before = std::make_shared<edi::Project>(*project.assistantProject());
            project.openShownFit([] {});
        }
        if (refused) setForNextFit(project, {{'w', 0.3}});
        if (QTest::currentTestFailed()) return;
        QSignalSpy edited(&project, &ProjectViewModel::projectEdited);
        project.setAdjusting(true);
        if (own) setForNextFit(project, {{'w', 0.3}});
        if (QTest::currentTestFailed()) return;
        QCOMPARE(edited.size(), own ? 1 : 0);
        const bool moved = held.contains("moved") && !held.contains("not");
        if (moved || refused) cell->setValue(3.9);
        if (held.endsWith("twice")) cell->setValue(3.91);
        if (held.endsWith("back")) cell->setValue(side);
        if (refused) QCOMPARE(cell->value(), side);
        project.preview_->recalculate();
        workerDone(project);
        QVERIFY(project.adjusted_);
        QCOMPARE(edited.size(), own ? 1 : 0);
        project.setAdjusting(false);
        workerDone(project);
        QTRY_VERIFY_WITH_TIMEOUT(!project.calculating(), 30000);
        QCOMPARE(edited.size(), moved || own ? 1 : 0);
        QVERIFY(project.assistantProject()->experiments[0]->computed_current());
    }
    // A shown Auto fit sets the values its next fit starts from, here width terms with which no pattern can be calculated.
    // They come together, and that fit decides about them: none goes back before it, however soon the calculation ends. A
    // change of the user's is refused until then; before and after, it is an ordinary one.
    void valuesOfAShownFitWaitForItsNextStep_data() {
        QTest::addColumn<QString>("then");
        for (const char* then : {"the next step", "the end", "the user's change", "the user's change at once",
                                 "the user's wrong change", "the user's wrong change at once", "the user's change after the fit",
                                 "the user's slider, held before"})
            QTest::newRow(then) << then;
    }
    void valuesOfAShownFitWaitForItsNextStep() {
        QFETCH(QString, then);
        ProjectViewModel project(lbcoProject(std::nullopt), nullptr);
        const auto decided = [&] { return !project.calculating() && !project.editUndecided() && project.readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(decided(), 60000);
        const auto before = widths(project);
        setWidth(project, 'w', 0.3, false);
        QTRY_VERIFY_WITH_TIMEOUT(decided(), 30000);
        project.undo();
        QTRY_VERIFY_WITH_TIMEOUT(decided(), 30000);
        QCOMPARE(widths(project), before);
        QVERIFY(project.canRedo() && !project.canUndo());
        const auto cell = [&] { return project.assistantProject()->structures[0]->cell.length_a.value.get(); };
        const double side = cell();
        QStringList told;
        connect(&project, &ProjectViewModel::assistantChangeTakenBack, this, [&](const QString&, const QString& reason) { told << reason; });
        const bool wrong = then.contains("wrong");
        QStringList reasons;  // as the user is told them; the takeover's own edits then clear lastError()
        connect(&project, &ProjectViewModel::refused, this, [&](const QString& message) { reasons << message; });
        const auto restore = [&] { setForNextFit(project, {{'u', before[0]}, {'v', before[1]}, {'w', before[2]}}); };
        bool ended = false;
        project.fit()->starting_.before = std::make_shared<edi::Project>(*project.assistantProject());
        project.openShownFit([&] {
            // The user takes over: the fit ends once that edit is through, here after all the worker had to do.
            QMetaObject::invokeMethod(&project, [&] {
                workerDone(project);
                restore();
                project.endShownFit(true);
                ended = true;
            }, Qt::QueuedConnection);
        });
        // Two terms for one fit and then the last by itself, as in a real Auto fit of five datasets.
        setForNextFit(project, {{'v', 0}, {'w', 0}});
        if (QTest::currentTestFailed()) return;
        workerDone(project);
        if (then.contains("slider")) project.setAdjusting(true);
        setForNextFit(project, {{'u', 0}});
        if (QTest::currentTestFailed()) return;
        if (!then.contains("at once")) workerDone(project);
        QCOMPARE(widths(project), (std::array<double, 3>{0, 0, 0}));
        if (then == "the user's change after the fit") {
            // That fit has put its values on the project: the user's change is taken in again and ends the shown fit.
            setForNextFit(project, {{'w', 0.2}});
            if (QTest::currentTestFailed()) return;
            workerDone(project);
            project.staged_writes_.push_back({project.newestStep(), edi::capture_relations(*project.assistantProject()),
                                              edi::capture_relations(*project.assistantProject()), {}, true});
            project.parameterNamed("lbco.cell.length_a")->setValue(3.9);
            QCOMPARE(cell(), 3.9);
            QTRY_VERIFY_WITH_TIMEOUT(ended && decided(), 30000);
            QCOMPARE(reasons, QStringList());
            QCOMPARE(widths(project), before);
            QCOMPARE(cell(), 3.9);
            return;
        }
        if (then.startsWith("the user's")) {
            // Refused as while a stage calculates, right or wrong: nothing changes and the shown fit goes on.
            if (wrong) setWidth(project, 'v', -5, false);
            else project.parameterNamed("lbco.cell.length_a")->setValue(3.9);
            QCOMPARE(reasons, QStringList{ProjectViewModel::shownStageRefusal()});
            QCOMPARE(widths(project), (std::array<double, 3>{0, 0, 0}));
            QCOMPARE(cell(), side);
            project.setAdjusting(false);
            workerDone(project);
            QVERIFY(!ended && project.fitHoldsProject());
        }
        if (then == "the end") restore();
        else setForNextFit(project, {{'w', 0.2}});
        if (QTest::currentTestFailed()) return;
        workerDone(project);
        project.endShownFit(then == "the end");
        QTRY_VERIFY_WITH_TIMEOUT(decided(), 30000);
        QVERIFY(!project.fitHoldsProject());
        QVERIFY2(told.isEmpty(), qPrintable(told.join('\n')));
        QVERIFY(project.assistantProject()->experiments[0]->computed_current());
        if (then == "the end") QVERIFY(project.canRedo());
        else {
            QCOMPARE(widths(project), (std::array<double, 3>{0, 0, 0.2}));
            QVERIFY(project.canUndo() && !project.canRedo());
            project.undo();
            QTRY_VERIFY_WITH_TIMEOUT(decided(), 30000);
        }
        QCOMPARE(widths(project), before);
        QVERIFY(!project.canUndo());
        if (!then.startsWith("the user's")) return;
        // Once it has ended, the same change is an ordinary one.
        reasons.clear();
        if (wrong) setWidth(project, 'v', -5, false);
        else project.parameterNamed("lbco.cell.length_a")->setValue(3.9);
        QTRY_VERIFY_WITH_TIMEOUT(decided(), 30000);
        QCOMPARE(reasons.filter("Caglioti").size(), wrong ? 1 : 0);
        QCOMPARE(widths(project), before);
        QCOMPARE(cell(), wrong ? side : 3.9);
    }
};
}
QTEST_MAIN(edi_app::TrialLockTests)
#include "trial_lock_tests.moc"
