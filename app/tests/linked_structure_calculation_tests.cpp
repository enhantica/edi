// SPDX-License-Identifier: BSD-3-Clause
#include "../../tests/fixtures/projects/example_roots.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QSignalSpy>
#include <QtTest/QtTest>
#include <QtQml/qqmlextensionplugin.h>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#endif
#include "edi/io.hpp"
#include "edi/live_preview.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/model.hpp"
#include "edi/selectors.hpp"
#include "edi/symmetry.hpp"
#include "edi/threading.hpp"
#include "engine_setup.hpp"
#include "neutral_formats.hpp"
#include "parameter_item.hpp"
#include "project_view_model.hpp"
Q_IMPORT_QML_PLUGIN(edi_appPlugin)

extern "C" Q_NEVER_INLINE void edi_link_probe_phase(const char* text) { qInfo("%s", text); }

// The LBCO example with three magnetic structures added as the symmetry analysis adds them.
static edi::Project lbcoWithThreeMagneticStructures(
    edi::MagneticParameters parameters = edi::MagneticParameters::SymmetryModes) {
    auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
    const auto graph = edi::magnetic_candidate_graph(*project.structures.front(), std::vector<std::string>{"0,0,0"},
                                                     std::vector<std::string>{"Co"}, false, false);
    std::vector<std::size_t> nodes;
    for (std::size_t node = 0; node < graph.nodes.size(); ++node) {
        const std::string& bns = graph.nodes[node].bns;
        if (bns == "123.345" || bns == "65.486" || bns == "166.101") nodes.push_back(node);
    }
    const auto prepared = edi::prepare_magnetic_candidates(project, 0, graph, nodes, true, false, {}, {}, {}, parameters);
    edi::Edit::prepare_magnetic_add(edi::snapshot_for_work(project), *prepared)(project)();
    return project;
}

class LinkedStructureCalculationTests : public QObject {
    Q_OBJECT
private slots:
    void supersededRequestsCancelAndCoalesce() {
        edi::set_engine_threads(2);
        auto project = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/excluded_display/tof",
                                         edi::ProjectLoadMode::Construction);
        auto second = *project.structures.front(); second.name = "phase2";
        auto third = second; third.name = "phase3";
        project.structures.push_back(second); project.structures.push_back(third);
        std::atomic<int> calls{0};
        std::atomic<bool> cancelled{false};
        std::atomic<std::size_t> newestLinks{0};
        std::mutex mutex;
        std::condition_variable ready;
        bool release = false;
        int published = 0;
        edi::work::Worker worker([this](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(this, std::move(delivery), Qt::QueuedConnection);
        });
        edi::LivePreview::Hooks hooks;
        hooks.published = [&](const edi::PreviewResult&) { ++published; };
        edi::LivePreview::Seams seams;
        seams.calculate = [&](edi::WorkSnapshot& snapshot, const edi::work::CancelToken& token) {
            if (++calls == 1) {
                std::unique_lock lock(mutex);
                ready.wait_for(lock, std::chrono::seconds(2), [&] { return release; });
                cancelled = token.cancelled();
                edi::CalculationResult result;
                result.stamps = snapshot.stamps; result.cancelled = token.cancelled();
                return result;
            }
            newestLinks = snapshot.project.experiment().linked_structures.size();
            return edi::calculate(snapshot, token);
        };
        edi::LivePreview preview(project, worker, hooks, seams);
        preview.recalculate();
        QTRY_COMPARE_WITH_TIMEOUT(calls.load(), 1, 1000);
        for (const char* id : {"phase2", "phase3"}) {
            edi::LinkedStructure link; link.structure_id = id;
            preview.apply(edi::Edit::append(project.experiment().linked_structures, link));
        }
        { std::lock_guard lock(mutex); release = true; }
        ready.notify_one();
        QTRY_VERIFY_WITH_TIMEOUT(!preview.busy(), 10000);
        QCOMPARE(calls.load(), 2);
        QVERIFY(cancelled.load());
        QCOMPARE(newestLinks.load(), std::size_t(3));
        QCOMPARE(published, 1);
        QVERIFY(project.experiment().computed_current());
    }
    // Add with Moments and Add with symmetry modes start from moments of the same size, along directions the parent's
    // symmetry makes equivalent, so each structure gives the same powder pattern. Switching an atom-based structure to
    // modes afterwards keeps its moments as they are.
    void momentsAndModesGiveTheSamePattern() {
        edi::set_engine_threads(2);
        edi::Project moments = lbcoWithThreeMagneticStructures(edi::MagneticParameters::Moments);
        edi::Project modes = lbcoWithThreeMagneticStructures(edi::MagneticParameters::SymmetryModes);
        const auto components = [](const edi::Project& project) {
            std::vector<double> out;
            for (const auto& structure : project.structures)
                for (const auto& row : structure->atom_site_moment)
                    for (const auto* m : {&row->crystalaxis_x, &row->crystalaxis_y, &row->crystalaxis_z})
                        out.push_back(m->value.get());
            return out;
        };
        // The cells here are cubic, so a moment's size is the length of its components.
        const auto sizes = [&components](const edi::Project& project) {
            std::vector<double> out;
            const auto held = components(project);
            for (std::size_t i = 0; i + 2 < held.size(); i += 3) out.push_back(std::hypot(held[i], held[i + 1], held[i + 2]));
            return out;
        };
        // Each magnetic structure's pattern, one enabled at a time.
        const auto patterns = [](edi::Project& project) {
            std::vector<double> out;
            auto& links = project.experiment().linked_structures;
            for (std::size_t shown = 1; shown < links.size(); ++shown) {
                for (std::size_t i = 0; i < links.size(); ++i) links[i]->enabled = i == shown;
                project.calculate();
                const auto& calc = project.experiment().data->intensity_calc.values();
                out.insert(out.end(), calc.begin(), calc.end());
            }
            return out;
        };
        const auto same = [](const std::vector<double>& a, const std::vector<double>& b) {
            if (a.empty() || a.size() != b.size()) return false;
            for (std::size_t i = 0; i < a.size(); ++i)
                if (std::abs(a[i] - b[i]) > 1e-9 * std::max(1.0, std::abs(a[i]))) return false;
            return true;
        };
        QCOMPARE(moments.structures.size(), std::size_t(4));
        for (std::size_t i = 1; i < 4; ++i) {
            QVERIFY(moments.structures[i]->mode_families.empty());
            QVERIFY(moments.structures[i]->mode_amplitudes.empty());
            QVERIFY(!modes.structures[i]->mode_amplitudes.empty());
        }
        const auto started = components(moments);
        QVERIFY(std::ranges::any_of(started, [](double m) { return std::abs(m) > 1.0; }));
        QVERIFY(same(sizes(moments), sizes(modes)));
        const auto atoms = patterns(moments);
        QVERIFY(same(atoms, patterns(modes)));
        for (std::size_t i = 1; i < 4; ++i) edi::set_structure_mode_families(*moments.structures[i], {"mag"});
        QVERIFY(!moments.structures[1]->mode_amplitudes.empty());
        QVERIFY(same(started, components(moments)));
        QVERIFY(same(atoms, patterns(moments)));
    }
    // Four LBCO structures, three of them magnetic with symmetry modes. Selecting one shows what is there already;
    // fitting another or editing a scale calculates the pattern once. None of them touches a symmetry, so none works
    // out a group, a cell's freedom or a mode basis again.
    void aSwitchWorksOutNoSymmetry() {
        edi::set_engine_threads(2);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi::Project project = lbcoWithThreeMagneticStructures();
        QCOMPARE(project.structures.size(), std::size_t(4));

        edi_app::ProjectViewModel model(std::move(project), nullptr);
        auto* links = model.currentExperiment()->linkedStructures();
        QCOMPARE(links->count(), 4);
        const auto settle = [&model] {
            QTest::qWait(50);
            QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 60000);
            QTest::qWait(1200);  // the texts and the spelling are published a moment later
        };
        settle();
        QSignalSpy started(&model, &edi_app::ProjectViewModel::calculationStarted);
        struct Work {
            qsizetype calculations;
            std::uint64_t answers, conversions;
        };
        const auto work_of = [&](const char* what, const auto& action) {
            started.clear();
            const std::uint64_t answers = edi::engine_symmetry_answers();
            const std::uint64_t conversions = edi::structure_conversions();
            action();
            settle();
            const Work work{started.count(), edi::engine_symmetry_answers() - answers,
                            edi::structure_conversions() - conversions};
            qInfo("%s: %lld calculations, %llu symmetry answers, %llu structure conversions", what,
                  static_cast<long long>(work.calculations), static_cast<unsigned long long>(work.answers),
                  static_cast<unsigned long long>(work.conversions));
            return work;
        };
        for (const int index : {1, 2, 3, 0}) {
            const Work work = work_of("select a structure", [&] { model.setCurrentStructureIndex(index); });
            QCOMPARE(model.currentStructureIndex(), index);
            QCOMPARE(work.calculations, 0);
            QCOMPARE(work.answers, std::uint64_t(0));
            QCOMPARE(work.conversions, std::uint64_t(0));
        }
        // Add leaves the first new structure enabled.
        for (const int row : {2, 3, 0, 1}) {
            const Work work = work_of("fit another structure", [&] { QVERIFY(links->solo(row)); });
            QVERIFY2(model.lastError().isEmpty(), qPrintable(model.lastError()));
            QVERIFY(model.project().experiment().computed_current());
            QCOMPARE(work.calculations, 1);
            QCOMPARE(work.answers, std::uint64_t(0));
        }
        QObject* scale = links->item(0, QStringLiteral("scale"));
        QVERIFY(scale != nullptr);
        const Work work = work_of("change a scale", [&] {
            QVERIFY(scale->setProperty("value", scale->property("value").toDouble() * 1.001));
        });
        QCOMPARE(work.calculations, 1);
        QCOMPARE(work.answers, std::uint64_t(0));
    }
    // A structure no enabled link names is checked when it is edited, not at every calculation.
    void aDisabledStructureIsCheckedWhenEdited() {
        edi::Project project = lbcoWithThreeMagneticStructures();
        auto& links = project.experiment().linked_structures;
        QCOMPARE(links.size(), std::size_t(4));
        for (std::size_t row = 0; row < links.size(); ++row) links[row]->enabled = row == 0;
        project.calculate();
        const auto conversions_of = [&project](const auto& edit) {
            edit();
            const std::uint64_t before = edi::structure_conversions();
            project.calculate();
            return edi::structure_conversions() - before;
        };
        auto& scale = links[0]->scale.value;
        QCOMPARE(conversions_of([&] { scale = scale.get() * 1.001; }), std::uint64_t(0));
        edi::Structure& disabled = *project.structures[1];
        const double length = disabled.cell.length_b.value.get();
        QVERIFY(conversions_of([&] { disabled.cell.length_b.value = length * 1.01; }) > 0);
        // Its four-fold axis is along a, so c follows b.
        QCOMPARE(disabled.cell.length_b.value.get(), length * 1.01);
        QCOMPARE(disabled.cell.length_c.value.get(), length * 1.01);
        QVERIFY(disabled.geometry_current());
        // One that cannot be calculated is refused as before, and stays refused until it is put right.
        const edi::MagneticDescription magnetic = disabled.magnetic.get();
        edi::MagneticDescription incomplete = magnetic;
        incomplete.operations.pop_back();
        disabled.magnetic = incomplete;
        QVERIFY_THROWS_EXCEPTION(std::exception, project.calculate());
        QVERIFY_THROWS_EXCEPTION(std::exception, project.calculate());
        disabled.magnetic = magnetic;
        project.calculate();
        disabled.cell.length_a.value = -1.0;
        QVERIFY_THROWS_EXCEPTION(std::exception, project.calculate());
        disabled.cell.length_a.value = length;
        project.calculate();
        QVERIFY(project.experiment().computed_current());
    }
    // Out of sight the magnetic reflections are counted only when a count is read, and the table is told once it is shown:
    // each time the engine's own count for the mode in use, all of them with Full.
    void aHiddenMagneticReflectionCountFollowsTheProject() {
        edi_app::ProjectViewModel model(lbcoWithThreeMagneticStructures(), nullptr);
        const auto settled = [&] { return QTest::qWaitFor([&] { return !model.calculating(); }, 60000); };
        QVERIFY(settled());
        auto* rows = model.currentExperiment()->magneticReflections();
        QVERIFY(rows->count() > 0);
        const int kept = rows->roleNames().key("reflections"), all = rows->roleNames().key("reflectionsAll");
        const int mode = rows->roleNames().key("mode");
        int counts = 0, modes = 0;
        connect(rows, &QAbstractItemModel::dataChanged, this, [&](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
            if (roles.isEmpty() || roles.contains(kept) || roles.contains(all)) ++counts;
            if (roles.isEmpty() || roles.contains(mode)) ++modes;
        });
        const auto count = [&](const char* role) { return rows->get(0, QLatin1String(role)).toULongLong(); };
        const auto right = [&] {
            for (const auto& link : model.project().experiment().linked_structures) {
                if (!edi::takes_magnetic_d_limit(*link)) continue;
                const auto engine = edi::magnetic_reflection_count(*link);
                return engine && count("reflections") == engine->kept && count("reflectionsAll") == engine->all;
            }
            return false;
        };
        QVERIFY(right());
        const qulonglong every = count("reflectionsAll");
        QVERIFY(every > 0);
        QVERIFY2(rows->setMode(0, QStringLiteral("manual")), qPrintable(model.lastError()));
        QVERIFY(settled());
        QVERIFY(rows->setMinD(0, 2.0) && settled());
        // The rest of the row is told at once, the counts are not, and a reader gets the new one.
        QVERIFY(modes > 0);
        QCOMPARE(counts, 0);
        QVERIFY(!rows->data(rows->index(0), kept).isValid());
        QVERIFY(right());
        QVERIFY(!rows->data(rows->index(0), kept).isValid());
        const qulonglong fewer = count("reflections");
        QVERIFY(fewer > 0 && fewer < every);
        rows->setContentShown(true);
        QVERIFY(counts > 0);
        QCOMPARE(rows->data(rows->index(0), kept).toULongLong(), fewer);
        QCOMPARE(rows->data(rows->index(0), all).toULongLong(), every);
        // On screen the change of the mode is told with its count.
        counts = 0;
        QVERIFY(rows->setMode(0, QStringLiteral("full")) && settled());
        QVERIFY(counts > 0);
        QCOMPARE(count("reflections"), every);
        QVERIFY(right());
    }
    // Two phases of one structure: the weight fraction is the scale's share of their sum (Hill and Howard, with equal
    // Z M V). Out of sight it is worked out only when read; the table is told once it is shown.
    void aHiddenWeightFractionFollowsTheProject() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/excluded_display/tof",
                                         edi::ProjectLoadMode::Construction);
        auto second = *project.structures.front();
        second.name = "phase2";
        project.structures.push_back(second);
        edi::LinkedStructure link;
        link.structure_id = "phase2";
        project.experiment().linked_structures.push_back(link);
        edi_app::ProjectViewModel model(std::move(project), nullptr);
        const auto settled = [&] { return QTest::qWaitFor([&] { return !model.calculating(); }, 30000); };
        QVERIFY(settled());
        auto* links = model.currentExperiment()->linkedStructures();
        QCOMPARE(links->count(), 2);
        const auto scale = [&](int row) { return qobject_cast<edi_app::ParameterItem*>(links->item(row, "scale")); };
        QVERIFY(scale(0) != nullptr && scale(1) != nullptr);
        const int role = links->roleNames().key("weightFraction");
        QSet<int> told;
        connect(links, &QAbstractItemModel::dataChanged, this, [&](const QModelIndex& first, const QModelIndex& last, const QList<int>& roles) {
            if (roles.isEmpty() || roles.contains(role))
                for (int row = first.row(); row <= last.row(); ++row) told.insert(row);
        });
        const auto change = [&](int row, double value) {
            told.clear();
            scale(row)->setValue(value);
            return settled() && scale(row)->value() == value;
        };
        const auto right = [&] {
            const double sum = scale(0)->value() + scale(1)->value();
            for (int row = 0; row < 2; ++row) {
                const QVariant shown = links->get(row, "weightFraction").toMap().value("value");
                if (!shown.isValid() || std::abs(shown.toDouble() - scale(row)->value() / sum) > 1e-12) return false;
            }
            return true;
        };
        const auto drawn = [&](int row) { return links->data(links->index(row), role).toMap().value("value"); };
        const auto drawnRight = [&] {
            for (int row = 0; row < 2; ++row)
                if (drawn(row) != links->get(row, "weightFraction").toMap().value("value")) return false;
            return right();
        };
        // Out of sight: nothing is told, a row that is made there gets what it had, and one who asks by name the new one.
        const QVariant old = drawn(0);
        QVERIFY(change(0, 3.0));
        QVERIFY(change(1, 1.0));
        QVERIFY(told.isEmpty());
        QCOMPARE(drawn(0), old);
        QVERIFY(right());
        QCOMPARE(drawn(0), old);
        // Shown: both are told, though they were read before.
        links->setContentShown(true);
        QCOMPARE(told, (QSet<int>{0, 1}));
        QVERIFY(drawnRight());
        // On screen each edit tells, and each Undo.
        QVERIFY(change(1, 2.0));
        QCOMPARE(told, (QSet<int>{0, 1}));
        QVERIFY(right());
        told.clear();
        model.undo();
        QVERIFY(settled());
        QCOMPARE(scale(1)->value(), 1.0);
        QCOMPARE(told, (QSet<int>{0, 1}));
        QVERIFY(right());
        // Changed and back out of sight: all are told again, whatever a row was given meanwhile.
        links->setContentShown(false);
        QVERIFY(change(1, 5.0));
        QVERIFY(change(1, 1.0));
        links->setContentShown(true);
        QCOMPARE(told, (QSet<int>{0, 1}));
        QVERIFY(drawnRight());
        // A single phase has a fraction of 1, told at once also out of sight.
        links->setContentShown(false);
        told.clear();
        QVERIFY(links->setEnabled(1, false));
        QVERIFY(settled());
        QCOMPARE(told, (QSet<int>{0, 1}));
        QCOMPARE(links->get(0, "weightFraction").toMap().value("value").toDouble(), 1.0);
        QVERIFY(links->get(1, "weightFraction").toMap().isEmpty());
    }
    void oneAppendCalculatesOnce() {
        edi::set_engine_threads(2);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto project = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/excluded_display/tof",
                                         edi::ProjectLoadMode::Construction);
        auto second = *project.structures.front();
        second.name = "phase2";
        project.structures.push_back(second);
        edi_app::ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        auto* links = model.currentExperiment()->linkedStructures();
        QVERIFY(links->canAppend());
        edi::Project reference = model.project();
        edi::LinkedStructure link;
        link.structure_id = "phase2";
        reference.experiment().linked_structures.push_back(link);
        const auto referenceStart = edi::engine_structure_factor_evaluations();
        reference.calculate();
        const auto oneCalculation = edi::engine_structure_factor_evaluations() - referenceStart;
        QVERIFY(oneCalculation > 0);
        if (qEnvironmentVariableIsSet("EDI_LINK_PROBE_HOLD")) {
#ifdef Q_OS_LINUX
            prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY);
#endif
            qInfo("Attach debugger to pid %lld", static_cast<long long>(QCoreApplication::applicationPid()));
            QTest::qWait(15000);
        }
        QSignalSpy started(&model, &edi_app::ProjectViewModel::calculationStarted);
        const auto before = edi::engine_structure_factor_evaluations();
        edi_link_probe_phase("LINK BEGIN");
        links->append();
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        // Let coalesced text/spelling publication run too.
        QTest::qWait(1200);
        edi_link_probe_phase("LINK END");
        const auto actual = edi::engine_structure_factor_evaluations() - before;
        qInfo("LINK work: %llu structure factors; one forward calculation: %llu; preview starts: %lld",
              static_cast<unsigned long long>(actual), static_cast<unsigned long long>(oneCalculation),
              static_cast<long long>(started.count()));
        QCOMPARE(links->count(), 2);
        QCOMPARE(started.count(), 1);
        QVERIFY2(model.lastError().isEmpty(), qPrintable(model.lastError()));
        // The independent control may warm Crysta's factor cache. Never exceed one forward pass;
        // count.gdb counts actual pattern calls as well, including calls that reuse those factors.
        QVERIFY(actual <= oneCalculation);
        const auto& calculated = model.project().experiment();
        QVERIFY(calculated.computed_current());
        const auto& referenceData = reference.experiment().data;
        if (!referenceData || !calculated.data) QFAIL("Both experiments must keep their data");
        const auto& expected = referenceData->intensity_calc.values();
        const auto& observed = calculated.data->intensity_calc.values();
        QCOMPARE(observed.size(), expected.size());
        for (std::size_t row = 0; row < expected.size(); ++row) {
            if (std::isnan(expected[row])) QVERIFY(std::isnan(observed[row]));
            else QCOMPARE(observed[row], expected[row]);
        }
    }
};
int main(int argc, char** argv) {
    edi_app::finish_each_garbage_collection();
    QGuiApplication app(argc, argv);
    edi_app::use_neutral_formats();
    LinkedStructureCalculationTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "linked_structure_calculation_tests.moc"
