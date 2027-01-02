// SPDX-License-Identifier: BSD-3-Clause
#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#include "../../tests/fixtures/projects/example_roots.hpp"

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <csignal>
#endif
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <clocale>
#include <cmath>
#include <csignal>
#include <cstring>
#include <map>
#include <numbers>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#if defined(__linux__)
#include <array>
#include <cerrno>
#include <cstddef>
#include <fcntl.h>
#include <linux/filter.h>
#include <linux/fs.h>
#include <linux/seccomp.h>
#include <sys/inotify.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QMap>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlExpression>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSettings>
#include "combined_suites.hpp"
#include "drawn_test_control.hpp"
#include "staged_fit_screen.hpp"
#include "held_lock.hpp"
#include "scan_downloader.hpp"
#include "scan_layer.hpp"
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>
#include <QtTest/QtTest>
#include <QtQml/qqmlextensionplugin.h>
#include "engine_setup.hpp"
#include "file_state.hpp"
#include "neutral_formats.hpp"
#include "online_fetch.hpp"
#include "session.hpp"
#include "assistant_data.hpp"
#include "edi/assistant.hpp"
#include "edi/assistant_limits.hpp"
#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/duration_text.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"
#include "edi/nexus.hpp"
#include "edi/edit.hpp"
#include "edi/fit_job.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/project_import.hpp"
#include "edi/linked_data.hpp"
#include "edi/nexus.hpp"
#include "edi/online_link.hpp"
#include "edi/scan_demand.hpp"
#include "edi/project_archive.hpp"
#include "edi/project_files.hpp"
#include "edi/report.hpp"
#include "edi/report_html.hpp"
#include "edi/report_model.hpp"
#include "pattern_chart_controller.hpp"
#include "category_list_model.hpp"
#include "pattern_export_view_model.hpp"
#include "analysis_view_model.hpp"
#include "parameter_item.hpp"
#include "project_view_model.hpp"
#include "scan_files.hpp"
#include "load_wait.hpp"
#include "pattern_model.hpp"
#include "structure_view_model.hpp"
#include "edi/data_source.hpp"
#include "crysta/su_format.hpp"
#include "assistant_native_tools.hpp"
#include "../../core/src/assistant_relation_edits.hpp"
#include "../../tests/fixtures/assistant_sequence/by_stages.hpp"

// Keeps what a retried check found, for the steps after it, without an assignment inside the check.
template <class T, class U>
bool take(T*& slot, U* found) {
    slot = found;
    return found != nullptr;
}

// The value an optional holds. A test that reads one where there is none stops there, by name.
template <class T>
decltype(auto) present(T&& held) {
    if (!held) throw std::logic_error("the value is not there");
    return *std::forward<T>(held);
}

// Data that are the project's own pattern.
void measureTheCalculatedPattern(edi::Project& project) {
    project.calculate();
    auto& data = present(project.experiment().data);
    auto measured = data.intensity_meas.get();
    const auto& calculated = data.intensity_calc.values();
    for (std::size_t i = 0; i < std::min(measured.size(), calculated.size()); ++i)
        if (std::isfinite(calculated[i])) measured[i] = calculated[i];
    data.intensity_meas = measured;
}

edi::Project magneticReviewProject(const QString& folder) {
    auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ceb6-d20/project");
    project.path = folder.toStdString();
    project.metadata.path = project.path;
    project.fitting_mode = "single";
    project.minimizer_type = "crysta";
    for (auto& phase : project.structures)
        if (phase->name.value() == "ceb6") phase->scattering_lengths_fm = std::map<std::string, double>{{"Ce", 4.84}, {"B", 6.65}};
    for (auto& link : project.experiment().linked_structures) link->enabled = true;
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter) entry.parameter->free = false;
    return project;
}

edi::Structure& reviewPhase(edi::Project& project, std::string_view name) {
    const auto at = std::ranges::find_if(project.structures, [&](const auto& phase) { return phase->name.value() == name; });
    if (at == project.structures.end()) throw std::logic_error("The fixture structure is absent");
    return **at;
}

edi::Parameter& reviewScale(edi::ExperimentBase& bank, std::string_view phase) {
    const auto at = std::ranges::find_if(bank.linked_structures, [&](const auto& link) { return link->structure_id.value() == phase; });
    if (at == bank.linked_structures.end()) throw std::logic_error("The fixture bank has no link for " + std::string(phase));
    return (*at)->scale;
}

edi::ParameterEntry reviewEntry(edi::Project& project, const edi::Parameter* parameter) {
    const auto entries = edi::parameter_entries(project);
    const auto at = std::ranges::find(entries, parameter, &edi::ParameterEntry::parameter);
    if (at == entries.end()) throw std::logic_error("The fixture parameter is absent");
    return *at;
}

double magneticReviewRatio(const edi::Structure& parent, const edi::Structure& magnetic) {
    const double ratio = edi::detail::cell_volume(parent) / edi::detail::cell_volume(magnetic);
    return ratio * ratio;
}

double magneticReviewTiedScale(edi::Project& project, edi::ExperimentBase& bank,
                              std::string_view parent = "ceb6", std::string_view child = "ceb6_55_360") {
    return reviewScale(bank, parent).value.get() * magneticReviewRatio(reviewPhase(project, parent), reviewPhase(project, child));
}

void measureMagneticReviewPattern(edi::Project& project,
                                  const std::vector<std::pair<edi::Parameter*, double>>& at_scales = {}) {
    std::vector<std::pair<edi::Parameter*, double>> entered;
    for (const auto& [scale, value] : at_scales) {
        entered.emplace_back(scale, scale->value.get());
        scale->value = value;
    }
    project.calculate();
    for (const auto& bank : project.experiments) {
        auto& data = present(bank->data);
        auto measured = data.intensity_meas.get();
        const auto& calculated = data.intensity_calc.values();
        if (measured.size() != calculated.size() || measured.empty())
            throw std::logic_error("The closed input did not calculate its measurement grid");
        for (std::size_t i = 0; i < measured.size(); ++i)
            if (std::isfinite(calculated[i])) measured[i] = calculated[i] + 0.02 * (static_cast<int>(i % 7) - 3);
        data.intensity_meas = measured;
    }
    for (const auto& [scale, value] : entered) scale->value = value;
}

struct MagneticObjective {
    edi::PatternSource opened;
    std::vector<std::size_t> observations;

    explicit MagneticObjective(edi::PatternSource pattern) : opened(std::move(pattern)) {
        if (!opened.x || !opened.meas || !opened.su || !opened.calc)
            throw std::logic_error("The reference needs its observed and calculated patterns");
        for (std::size_t i = 0; i < opened.x->size(); ++i) {
            const double x = (*opened.x)[i];
            if (std::isfinite((*opened.meas)[i]) && (*opened.su)[i] > 0 &&
                std::ranges::none_of(opened.excluded, [&](const auto& band) { return x >= band.x_min && x <= band.x_max; }))
                observations.push_back(i);
        }
        if (observations.empty()) throw std::logic_error("The reference must contain fitted observations");
    }

    double sum(const edi::PatternSource& pattern) const {
        if (!pattern.x || !pattern.meas || !pattern.su || !pattern.calc ||
            *pattern.x != *opened.x || *pattern.meas != *opened.meas || *pattern.su != *opened.su)
            throw std::logic_error("The three calculations must use the same observations and uncertainties");
        double result = 0.;
        for (const auto i : observations) {
            const double residual = ((*opened.meas)[i] - (*pattern.calc)[i]) / (*opened.su)[i];
            result += residual * residual;
        }
        return result;
    }
};

bool warnsAboutMagneticScale(const edi::FitSequenceReport& report, std::string_view phase) {
    return std::ranges::any_of(report.hints, [&](const auto& note) {
        return note.find(phase) != std::string::npos && note.find("moments depend on") != std::string::npos;
    });
}

void addMagneticReviewLink(edi::ExperimentBase& bank, std::string_view phase, double scale, bool enabled = true) {
    auto link = std::make_shared<edi::LinkedStructure>();
    link->structure_id = std::string(phase);
    link->scale.value = scale;
    link->enabled = enabled;
    bank.linked_structures.push_back(std::move(link));
}

edi::Project magneticReviewBanks(const QString& folder) {
    auto project = magneticReviewProject(folder);
    auto first_parent = std::make_shared<edi::Structure>(reviewPhase(project, "ceb6"));
    auto first_child = std::make_shared<edi::Structure>(reviewPhase(project, "ceb6_55_360"));
    auto second_parent = std::make_shared<edi::Structure>(*first_parent);
    auto second_child = std::make_shared<edi::Structure>(*first_child);
    first_parent->name = "b";
    first_child->name = "left";
    second_parent->name = "a_b";
    second_child->name = "right";
    project.structures.clear();
    for (const auto& phase : {first_parent, first_child, second_parent, second_child}) project.structures.push_back(phase);
    auto& first = project.experiment();
    auto second = std::make_shared<edi::BraggPdExperiment>(first);
    first.name = "bank_a";
    second->name = "bank";
    first.linked_structures.clear();
    second->linked_structures.clear();
    addMagneticReviewLink(first, "b", 2.);
    addMagneticReviewLink(first, "left", 6. * magneticReviewRatio(*first_parent, *first_child));
    addMagneticReviewLink(*second, "a_b", 5.);
    addMagneticReviewLink(*second, "right", 15. * magneticReviewRatio(*second_parent, *second_child));
    project.experiments.push_back(second);
    project.fitting_mode = "joint";
    return project;
}

// Two datasets fitted one by one, "east" and "west", each with a structure of its own, at the same start.
edi::Project twoDatasetsFittedAlone(const QString& folder) {
    auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lab6-11b-echidna_tch-fcj/project");
    project.path = folder.toStdString();
    project.metadata.path = project.path;
    project.experiment().name = std::string("east");
    auto west = std::make_shared<edi::BraggPdExperiment>(project.experiment());
    west->name = std::string("west");
    // Datasets fitted one by one share no structure: the second has a copy of its own.
    auto other = std::make_shared<edi::Structure>(*project.structures.front());
    other->name = std::string("lab6_west");
    project.structures.push_back(other);
    auto link = *west->linked_structures.front();
    link.structure_id = std::string("lab6_west");
    west->linked_structures.clear();
    west->linked_structures.push_back(std::make_shared<edi::LinkedStructure>(link));
    project.experiments.push_back(west);
    project.fitting_mode = "independent";
    return project;
}
Q_IMPORT_QML_PLUGIN(edi_appPlugin)

#if defined(__linux__) && (defined(__x86_64__) || defined(__aarch64__))
#define EDI_REFUSES_EXCLUSIVE_RENAME
constexpr const char* kNoExclusiveRename = "EDI_TEST_NO_EXCLUSIVE_RENAME";
// The kernel answers this process's exclusive renames as an NFS folder does: EINVAL. Whether it does.
bool refuse_exclusive_rename() {
    std::array<sock_filter, 6> steps{{
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_renameat2, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args[4])),
        BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, RENAME_NOREPLACE, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EINVAL),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    }};
    const sock_fprog program{static_cast<unsigned short>(steps.size()), steps.data()};
    return prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 && prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0 &&
           syscall(SYS_renameat2, AT_FDCWD, "no-such-file", AT_FDCWD, "no-such-name", RENAME_NOREPLACE) == -1 && errno == EINVAL;
}
#endif

#if defined(__linux__) && defined(__x86_64__)
// The kernel answers this call of this process with EIO, and does nothing.
bool refuse_call(unsigned int call) {
    std::array<sock_filter, 4> steps{{
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, call, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EIO),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    }};
    const sock_fprog program{static_cast<unsigned short>(steps.size()), steps.data()};
    return prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 && prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
}
#endif
// A workflow page's controls move with the page. Wait for the slide and for stable drawn bounds.
template <typename Find>
static bool click_workflow_control(QQuickWindow& window, const QString& name, Find find, bool check_selection = false) {
    const bool on_page = !name.startsWith(QLatin1String("appBar."));
    const QDeadlineTimer deadline{20000, Qt::PreciseTimer};
    QPointer<QQuickItem> control;
    const auto ready = [&] {
        if (!control || !control->isEnabled() || !control->isVisible() || control->boundingRect().isEmpty() ||
            (on_page && window.property("pagesSlide").toBool())) return false;
        const QRectF bounds = control->mapRectToScene(control->boundingRect());
        if (!QRectF(QPointF(), QSizeF(window.size())).contains(bounds)) return false;
        for (auto* parent = control->parentItem(); parent; parent = parent->parentItem()) {
            if (parent->clip() && !parent->contains(parent->mapFromScene(bounds.center()))) return false;
        }
        return true;
    };
    if (!QTest::qWaitFor([&] {
            control = find(name);
            return ready();
        }, deadline)) return false;
    QSignalSpy clicked(control.data(), SIGNAL(clicked()));
    return edi_app::test::click_drawn_control(window, control.data(), deadline, ready) && clicked.size() == 1 &&
           (!check_selection || (control && control->property("checked").toBool()));
}

template <typename Find>
static bool click_workflow_tab(QQuickWindow& window, const QString& name, Find find) {
    return click_workflow_control(window, name, find, true);
}

// The Aliases group of a copy of a delivered example in the running app, and what its tests ask of it.
struct AliasPage {
    QTemporaryDir folder;
    QQmlApplicationEngine engine;
    QQuickWindow* window = nullptr;
    edi_app::Session* session = nullptr;
    QQuickItem* shown(const QString& name) const {
        QQuickItem* found = nullptr;
        const std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
            for (QQuickItem* child : parent->childItems()) {
                const QPointF at = child->mapToScene(QPointF());
                if (child->isVisible() && at.x() >= 0 && at.x() < window->width() && child->objectName() == name) found = child;
                walk(child);
            }
        };
        walk(window->contentItem());
        return found;
    }
    void click(QQuickItem* item) const {
        QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
    }
    // Up to the closed group: its page is open.
    void open(const char* example) {
        const QString project = folder.filePath("project");
        std::filesystem::copy(std::filesystem::path(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR) / example / "project",
                              std::filesystem::path(project.toStdString()), std::filesystem::copy_options::recursive);
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1300, 850);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(project)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        for (const char* tab : {"appBar.tab.analysis", "sideBar.tab.extras"}) {
            QVERIFY2(click_workflow_tab(*window, tab, [this](const QString& name) {
                // The alias fixture waits for any preceding workflow slide, even before an app-bar press.
                return window->property("pagesSlide").toBool() ? nullptr : shown(name);
            }), tab);
        }
        QTRY_VERIFY_WITH_TIMEOUT(shown("group.alias"), 20000);
    }
    QQuickItem* box(int row) const { return shown(QStringLiteral("alias.parameter.%1").arg(row)); }
    edi_app::ParameterItem* parameter(int row) const { return box(row)->property("item").value<edi_app::ParameterItem*>(); }
    static QObject* popup(QQuickItem* box) { return box->property("popup").value<QObject*>(); }
    // The entries an open list has made, by their place in it.
    static std::map<int, QQuickItem*> entries(QQuickItem* box) {
        std::map<int, QQuickItem*> made;
        auto* list = popup(box)->property("contentItem").value<QQuickItem*>();
        const auto rows = list->property("contentItem").value<QQuickItem*>()->childItems();
        for (QQuickItem* row : rows)
            if (row->property("name").isValid() && row->isVisible() && row->height() > 0) made[row->property("index").toInt()] = row;
        return made;
    }
};

namespace {
// The atoms in the cell, with rows written here: each `x` in one row, every other coordinate 0.3.
struct CellAtoms {
    static std::string text(const std::vector<std::string>& xs) {
        std::string text = "data_cell\n\nloop_\n";
        for (const char* name : {"id", "atom_site_id", "site_symmetry", "fract_x", "fract_y", "fract_z", "cartn_x", "cartn_y", "cartn_z", "occupancy", "u_iso", "cluster_id"})
            text += std::string("_expanded_atom_site.") + name + "\n";
        for (std::size_t row = 0; row < xs.size(); ++row) text += std::to_string(row + 1) + " O1 1_555 " + xs[row] + " 0.3 0.3 3 3 3 1 0.6 1\n";
        return text;
    }
    QQmlApplicationEngine engine;
    std::unique_ptr<QObject> made;
    QQuickWindow* window = nullptr;
    // At the width the smallest window leaves a sidebar's table.
    QString open(edi_app::BlockText& block) {
        edi_app::configure_engine(engine);
        return show("source: top.block", {{"block", QVariant::fromValue(&block)}});
    }
    QString show(const QByteArray& source, const QVariantMap& values) {
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import QtQuick.Controls; import edi.app; ApplicationWindow { id: top; property BlockText block: null; property string category: \"expanded_atom_site\";"
                          "readonly property real cellMargin: AppSizes.tableCellMargin; width: 332; height: 700; visible: true;"
                          "GeneratedGroup { width: parent.width; categoryId: top.category; " + source + " } }", QUrl());
        made.reset(component.createWithInitialProperties(values));
        window = qobject_cast<QQuickWindow*>(made.get());
        return window == nullptr ? component.errorString() : QString();
    }
    QQuickItem* item(const QString& name) const {
        QList<QQuickItem*> items{window->contentItem()};
        for (qsizetype at = 0; at < items.size(); ++at) {
            if (items.at(at)->objectName() == name && items.at(at)->isVisible()) return items.at(at);
            items += items.at(at)->childItems();
        }
        return nullptr;
    }
    QQuickItem* table() const { return item(QStringLiteral("generated.expanded_atom_site.list")); }
    QQuickItem* cell(const char* name, int row) const { return item(QStringLiteral("generated.expanded_atom_site.%1.%2").arg(QLatin1StringView(name)).arg(row)); }
    // The room the x column keeps for its numbers, and what a number written `form` needs in the font of its cells.
    double kept() const { return table() == nullptr ? 0 : table()->property("numberNeeds").value<QJSValue>().property(4).toNumber(); }
    double need(const char* form) const {
        QQuickItem* one = cell("fract_y", 0);
        return one == nullptr ? -1 : std::ceil(QFontMetricsF(one->property("font").value<QFont>()).horizontalAdvance(QString::fromUtf8(form))) + 1 + 2 * window->property("cellMargin").toReal();
    }
    bool keeps(const char* form) const { return std::abs(kept() - need(form)) <= 1; }
    bool keepsNoMoreThan(const char* form) const { return kept() <= need(form) + 1; }
    void click(QQuickItem* cell) const { QTest::mouseClick(window, Qt::LeftButton, {}, cell->mapToScene(QPointF(cell->width() / 2, cell->height() / 2)).toPoint()); }
    static bool fits(QQuickItem* cell) {
        const double room = cell->width() - cell->property("leftPadding").toDouble() - cell->property("rightPadding").toDouble();
        return QFontMetricsF(cell->property("font").value<QFont>()).horizontalAdvance(cell->property("text").toString()) <= room + 0.5;
    }
    static bool whole(QQuickItem* cell) { return fits(cell) && !cell->property("text").toString().isEmpty(); }
};
}  // namespace

class ScanSaveTests : public QObject {
    Q_OBJECT
    QTemporaryDir trash_;
private slots:
    // No test puts a file into the user's own trash.
    void initTestCase() {
        edi_app::Session::trashFile = [this](const QString& file) {
            return QFile::rename(file, trash_.filePath(QFileInfo(file).fileName()));
        };
    }
    void init() {
        for (const QString& file : QDir(trash_.path()).entryList(QDir::Files)) QVERIFY(QFile::remove(trash_.filePath(file)));
    }
    // What a finished fit saved about parameters that are gone stops no change and no opening: the results are outdated,
    // Undo brings them back, and a file changed by hand opens with one message. A relation that names one stays refused,
    // in words that say what to do.
    void aFitRecordOfGoneParametersStopsNothing() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::string folder = root.path().toStdString() + "/fitted";
        const auto names_reflection = [](const std::string& name) { return name.find("special_reflection") != std::string::npos; };
        {
            edi::Project project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ho2bacuo5-wish/project",
                                                     edi::WarningSink([](const std::string&) {}));
            edi::FitResultRecord& result = project.fit_result;
            result.result_kind = "deterministic";
            result.success = true;
            result.scope = "joint";
            result.exit_reason = "done";
            result.covariance_available = true;
            result.reduced_chi_square = 2.0;
            std::vector<edi::FittedParameter> rows;
            for (const edi::NamedSlot& slot : edi::named_slots(project)) {
                edi::Parameter& parameter = *slot.parameter;
                if (!parameter.free.get()) continue;
                parameter.uncertainty = edi::Uncertainty::known(std::max(1e-6, std::abs(parameter.value.get()) * 0.01));
                parameter.start_value = parameter.value.get();
                parameter.start_uncertainty = edi::Uncertainty::none();
                rows.push_back(edi::fitted_parameter(slot.unique_name, parameter.value.get(), parameter.uncertainty.get()));
            }
            QVERIFY(std::ranges::any_of(rows, [&](const auto& row) { return names_reflection(row.unique_name.value()); }));
            result.set_members(rows);
            edi::save_project(project, folder);
        }
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QString::fromStdString(folder))), qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        QCOMPARE(project->fit()->changedSinceFit(), QStringList());
        for (int k = 0; project->currentExperiment()->name() != "wish_2_9"; ++k) {
            QVERIFY(k < 4);
            project->setCurrentExperimentIndex(k);
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        }
        const auto applied = [](edi_app::ProjectViewModel* to, edi_app::BlockText* block, const QRegularExpression& gone) {
            QString text = block->inputText();
            text.remove(gone);
            return to->applyText(block->file(), block->withOutputs(text));
        };
        const QRegularExpression loop(QStringLiteral(R"(loop_\n(?:_special_reflection\.\S+\n)+(?:[^\n]+\n)*\n?)"));
        QVERIFY(project->currentExperiment()->text()->inputText().contains(loop));

        const QString refusal = applied(project, project->currentExperiment()->text(), loop);
        // The file holds all three banks, so the loops of all three went.
        QVERIFY2(refusal.contains("the aliases 'fp65_0' (wish_4_7.special_reflection.3.broad_gauss_sigma_0), 'fp65_1'") &&
                 refusal.contains("delete the constraints 'fp65_1', 'fp66_1', 'fp67_1', 'fp222_1' and then delete these aliases"),
                 qPrintable(refusal));

        // Without those relations only the fit's rows name what goes.
        QCOMPARE(applied(project, project->analysis()->text(), QRegularExpression(QStringLiteral(R"((?m)^fp(65|66|67|222)_[01] [^\n]*\n)"))), QString());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        QCOMPARE(applied(project, project->currentExperiment()->text(), loop), QString());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        const QStringList lost{QStringLiteral("a part the fit used was removed")};
        QCOMPARE(project->fit()->changedSinceFit(), lost);
        // Another text applied keeps the mark, though no saved row names the reflections any more.
        QCOMPARE(applied(project, project->metadataText(), QRegularExpression(QStringLiteral("Ho₂(?=BaCuO₅ )"))), QString());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        QCOMPARE(project->fit()->changedSinceFit(), lost);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        QCOMPARE(project->fit()->changedSinceFit(), lost);
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        QCOMPARE(project->fit()->changedSinceFit(), QStringList());

        // The same change made in the saved files.
        const auto by_hand = [&](const char* name, const QRegularExpression& gone) {
            QFile held(QString::fromStdString(folder) + "/" + name);
            QVERIFY(held.open(QIODevice::ReadOnly));
            QString text = QString::fromUtf8(held.readAll());
            held.close();
            QVERIFY(text.contains(gone));
            text.remove(gone);
            QVERIFY(held.open(QIODevice::WriteOnly | QIODevice::Truncate));
            held.write(text.toUtf8());
        };
        by_hand("experiments/wish.edi", loop);
        by_hand("analysis/analysis.edi", QRegularExpression(QStringLiteral(R"((?m)^fp(65|66|67|222)_[01] [^\n]*\n)")));
        std::vector<std::string> said;
        const edi::Project opened = edi::load_project(folder, edi::WarningSink([&](const std::string& message) { said.push_back(message); }));
        QCOMPARE(std::ranges::count_if(said, [](const std::string& message) { return message.starts_with("The last fit's results name what the project no longer has"); }), 1);
        QVERIFY(!edi::changed_since_fit_names(opened).empty());
    }

    // Whichever row of a result names what is gone, a fitted parameter, a phase or a dataset, the result is outdated for
    // every reader, and a row is checked before it is left out.
    void aFitResultWithoutOneOfItsPartsIsOutdated() {
        QTemporaryDir root;
        const std::string folder = root.path().toStdString() + "/fitted";
        const auto quiet = edi::WarningSink([](const std::string&) {});
        const auto contains = [](const std::vector<std::string>& all, const std::string& part) {
            return std::ranges::any_of(all, [&part](const std::string& one) { return one.find(part) != std::string::npos; });
        };
        edi::Project project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project", quiet);
        for (const edi::NamedSlot& slot : edi::named_slots(project))
            slot.parameter->free = slot.unique_name.ends_with(".background.3.intensity");
        (void)project.fit();
        QCOMPARE(project.fit_result.members.size(), std::size_t(1));
        QCOMPARE(edi::changed_since_fit_names(project), std::vector<std::string>());
        edi::save_project(project, folder);
        QCOMPARE(edi::changed_since_fit_names(edi::load_project(folder, quiet)), std::vector<std::string>());
        const std::vector<std::string> none, lost{"a part the fit used was removed"};
        // In the project: the only fitted point removed, then the title changed as text. No row and no correlation names the
        // point after that, and each Undo and Redo brings what stood there.
        {
            edi::Project open = edi::load_project(folder, quiet);
            edi::History history;
            const auto step = [&](const std::function<void()>& change) {
                const edi::Capture before = edi::capture(open, edi::Footprint::loaded());
                change();
                edi::History::Step made;
                made.changes = edi::changed_slots(before, edi::capture(open, edi::Footprint::loaded()));
                made.folder = edi::link_folder(open);
                history.commit(std::move(made));
            };
            const auto undo = [&] {
                const edi::History::Step& last = *history.next_undo();
                edi::restore_slots(open, last.changes, edi::Side::Before, last.folder);
                history.undone(last.id);
                return edi::changed_since_fit_names(open);
            };
            const auto redo = [&] {
                const edi::History::Step& next = *history.next_redo();
                edi::restore_slots(open, next.changes, edi::Side::After, next.folder);
                history.redone(next.id);
                return edi::changed_since_fit_names(open);
            };
            step([&] {
                auto& points = open.experiments[0]->background;
                for (std::size_t i = points.size(); i-- > 0;)
                    if (points[i]->id.value() == "3") points.erase_at(i);
            });
            QCOMPARE(edi::changed_since_fit_names(open), lost);
            step([&] {
                std::string text;
                for (const auto& [name, held] : edi::project_edi_files(open))
                    if (name == "project.edi") text = held;
                const std::size_t title = text.find(open.metadata.title);
                QVERIFY(title != std::string::npos);
                text.insert(title, "New ");
                edi::Edit::replace_project(open, edi::project_with_file_text(open, "project.edi", text, quiet)).apply_result();
            });
            QVERIFY(open.metadata.title.find("New ") == 0);
            QVERIFY(open.fit_result.members.empty() && open.fit_result.correlations.empty());
            QCOMPARE(edi::changed_since_fit_names(open), lost);
            QVERIFY(edi::report_html(edi::build_report(open, {})).find("a part the fit used was removed") != std::string::npos);
            QCOMPARE(undo(), lost);
            QCOMPARE(undo(), none);
            QCOMPARE(redo(), lost);
            QCOMPARE(redo(), lost);
            // The next fit ends the mark.
            for (const edi::NamedSlot& slot : edi::named_slots(open)) slot.parameter->free = slot.unique_name.ends_with(".background.4.intensity");
            (void)open.fit();
            QCOMPARE(edi::changed_since_fit_names(open), none);
        }
        // In the analysis file: each text replaced once by the other.
        using Changes = std::vector<std::pair<std::string, std::string>>;
        const auto edited = [&](const Changes& changes) {
            const std::string file = "/analysis/analysis.edi";
            const std::string copy = root.path().toStdString() + "/edited";
            std::filesystem::remove_all(copy);
            std::filesystem::copy(folder, copy, std::filesystem::copy_options::recursive);
            std::ifstream in(copy + file);
            std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            in.close();
            for (const auto& [from, to] : changes) {
                const std::size_t at = text.find(from);
                if (at == std::string::npos) throw std::invalid_argument(std::string("no '").append(from).append("' in ").append(text));
                text.replace(at, from.size(), to);
            }
            std::ofstream(copy + file) << text;
            return copy;
        };
        const auto named = [&](const Changes& changes) {
            std::vector<std::string> said;
            const edi::Project opened = edi::load_project(edited(changes),
                                                          edi::WarningSink([&said](const std::string& message) { said.push_back(message); }));
            if (!contains(said, "The last fit's results name what the project no longer has")) return std::vector<std::string>();
            return edi::changed_since_fit_names(opened);
        };
        const auto refused = [&](const Changes& changes) {
            try {
                (void)edi::load_project(edited(changes), quiet);
            } catch (const std::exception& error) {
                return std::string(error.what());
            }
            return std::string("opened");
        };
        QCOMPARE(named({{"\nhrpt lbco ", "\nhrpt other "}}), lost);
        QCOMPARE(named({{"\nhrpt ", "\nd20 "}}), lost);
        const std::string start = "_fit_start_state.uncertainty\n";
        QVERIFY(refused({{start + "hrpt.background.3 ", start + "hrpt.background.3x "}}).find("'hrpt.background.3x' names no _fit_parameter row") != std::string::npos);
        const std::pair<std::string, std::string> gone{"\nhrpt.background.3.intensity ", "\nhrpt.background.99.intensity "};
        QCOMPARE(named({gone}), lost);
        // A start value of nothing is a typing error, also beside a parameter that is gone: the row that says its uncertainty
        // has lost it.
        const std::string starts = "_fit_parameter.start_tied\n";
        QVERIFY(refused({gone, {starts + "hrpt.background.3 ", starts + "hrpt.background.5x "}}).find("_fit_parameter row 'hrpt.background.5x' names no parameter") != std::string::npos);
        // A point's name is free, so one misspelt in both rows cannot be told from a point that was removed: the project opens
        // and names the row it left out. One that the fit's list explains is not named.
        const auto said = [&](const Changes& changes) {
            std::string all;
            (void)edi::load_project(edited(changes), edi::WarningSink([&all](const std::string& message) { all += message + "\n"; }));
            return all;
        };
        const Changes misspelt{gone, {starts + "hrpt.background.3 ", starts + "hrpt.background.5x "}, {start + "hrpt.background.3 ", start + "hrpt.background.5x "}};
        QCOMPARE(named(misspelt), lost);
        QVERIFY(said(misspelt).find("Left out of _fit_parameter in analysis.edi, as the project has no such parameter: 'hrpt.background.5x'. ") != std::string::npos);
        QVERIFY(said({gone, {starts + "hrpt.background.3 ", starts + "hrpt.background.99 "}, {start + "hrpt.background.3 ", start + "hrpt.background.99 "}}).find("Left out") == std::string::npos);
        // The Text tab shows no row of what was gone, so there the same row was typed.
        {
            const edi::Project open = edi::load_project(folder, quiet);
            std::string text;
            for (const auto& [name, held] : edi::project_edi_files(open))
                if (name == "analysis/analysis.edi") text = held;
            const std::string row = starts + "hrpt.background.3 ";
            const std::size_t at = text.find(row);
            QVERIFY(at != std::string::npos);
            text.replace(at, row.size(), starts + "hrpt.background.5x ");
            std::string error;
            try {
                (void)edi::project_with_file_text(open, "analysis/analysis.edi", text, quiet);
            } catch (const std::exception& problem) {
                error = problem.what();
            }
            QVERIFY2(error.find("_fit_parameter row 'hrpt.background.5x' names no parameter") != std::string::npos, error.c_str());
        }
        // A row left of a start value whose own loop was deleted is a typing error.
        std::ifstream in(folder + "/analysis/analysis.edi");
        const std::string saved{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const std::size_t loop = saved.find("loop_\n_fit_parameter.id\n");
        QVERIFY(loop != std::string::npos);
        QVERIFY(refused({{saved.substr(loop, saved.find("\n\n", loop) - loop), ""}}).find("'hrpt.background.3' names no _fit_parameter row") != std::string::npos);
        // An atom's start row has another spelling than its parameter: the atom deleted in the saved file, the project opens.
        {
            edi::Project atoms = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project", quiet);
            for (const edi::NamedSlot& slot : edi::named_slots(atoms))
                slot.parameter->free = slot.unique_name == "lbco.atom_site.Co.adp_iso" || slot.unique_name.ends_with(".background.3.intensity");
            (void)atoms.fit();
            QCOMPARE(atoms.fit_result.members.size(), std::size_t(2));
            const std::string other = root.path().toStdString() + "/atoms";
            edi::save_project(atoms, other);
            QCOMPARE(edi::changed_since_fit_names(edi::load_project(other, quiet)), none);
            const std::string file = other + "/structures/lbco.edi";
            std::ifstream held(file);
            std::string kept;
            for (std::string line; std::getline(held, line);)
                if (!line.starts_with("Co ")) kept += line + "\n";
            held.close();
            std::ofstream(file) << kept;
            QCOMPARE(edi::changed_since_fit_names(edi::load_project(other, quiet)), lost);
        }
        // A row of what is gone is no excuse for a cell that is no number.
        for (const auto& [from, to] : {std::pair{"\nhrpt lbco ", "\nhrpt other x"}, std::pair{"\nhrpt ", "\nd20 x"},
                                       std::pair{"\nhrpt.background.3.intensity ", "\nhrpt.background.99.intensity x"},
                                       std::pair{"_fit_parameter.start_tied\nhrpt.background.3 ", "_fit_parameter.start_tied\nhrpt.background.3 x"}})
            QVERIFY2(refused({{from, to}}) != "opened", to);
    }

    void extractedIntensitiesAreResultsInTheText_data() {
        QTest::addColumn<QString>("example");
        QTest::newRow("Le Bail") << QStringLiteral("pd-xray-cwl_ceo2-round-robin");
        QTest::newRow("Pawley") << QStringLiteral("pd-xray-cwl_pbso4-lab_pawley");
    }
    // Only a fit sets the extracted intensities: Editable leaves them out, and an applied text keeps them.
    void extractedIntensitiesAreResultsInTheText() {
        QFETCH(const QString, example);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::filesystem::path folder = root.filePath(QStringLiteral("project")).toStdString();
        std::filesystem::copy(std::string(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/") + example.toStdString() + "/project", folder,
                              std::filesystem::copy_options::recursive);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto open = [&] {
            return session->openProject(QUrl::fromLocalFile(QString::fromStdString(folder.string()))) ? QString() : session->lastError();
        };
        QCOMPARE(open(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 30000);
        const auto text = [&] { return session->project()->currentExperiment()->text(); };
        const QRegularExpression loop(QStringLiteral(R"(loop_\n(?:_extracted_intensity\.\S+\n)+(?:[^\n]+\n)+)"));
        const QString file = text()->file(), rows = loop.match(text()->text()).captured();
        QVERIFY(rows.count(u'\n') > 10);
        QVERIFY(!text()->inputText().contains("_extracted_intensity"));
        QCOMPARE(edi_app::category_presentation(QStringLiteral("extracted_intensity")).tier, edi_app::CategoryListModel::Tier::Info);

        const QRegularExpression cutoff(QStringLiteral(R"((?m)^_peak_profile\.cutoff_widths [^\n]*)"));
        const QString line = QStringLiteral("_peak_profile.cutoff_widths 25");
        QString edited = text()->inputText();
        edited.contains(cutoff) ? edited.replace(cutoff, line) : edited.append(QLatin1Char('\n') + line + QLatin1Char('\n'));
        // Rows typed into the text are a second loop.
        const QString pasted = edited + QLatin1Char('\n') + rows;
        QVERIFY(!session->project()->applyText(file, text()->withOutputs(pasted), pasted).isEmpty());
        QCOMPARE(session->project()->applyText(file, text()->withOutputs(edited)), QString());
        QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 30000);
        QVERIFY(text()->text().contains(line));
        QCOMPARE(loop.match(text()->text()).captured(), rows);
        // A project whose rows were edited by hand still opens, with those rows.
        session->closeProject();
        const std::filesystem::path saved = folder / file.toStdString();
        std::stringstream held;
        held << std::ifstream(saved).rdbuf();
        QString changed = QString::fromStdString(held.str());
        const QRegularExpression last(QStringLiteral(R"((_extracted_intensity\.f_squared\n\S+ \S+ \S+ \S+) \S+)"));
        QVERIFY(changed.contains(last));
        changed.replace(last, QStringLiteral("\\1 12.5"));
        std::ofstream(saved) << changed.toStdString();
        QCOMPARE(open(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 30000);
        QVERIFY(text()->text().contains(QRegularExpression(QStringLiteral(R"(_extracted_intensity\.f_squared\n\S+ \S+ \S+ \S+ 12\.5\s)"))));
    }

    void recordsOnlyTheProgramWritesAreKeptInTheText_data() {
        QTest::addColumn<QString>("example");
        QTest::addColumn<QString>("page");
        QTest::addColumn<QStringList>("categories");
        QTest::addColumn<QString>("added");
        QTest::newRow("project") << QStringLiteral("sc-neut-cwl_cosio-heidi") << QStringLiteral("project")
                                 << QStringList{QStringLiteral("project_experiment")} << QString();
        QTest::newRow("magnetic structure")
            << QStringLiteral("pd-neut-cwl_nio-d20_synthetic") << QStringLiteral("structure")
            << QStringList{QStringLiteral("parent_space_group"), QStringLiteral("space_group_magn_transforms")} << QString();
        QTest::newRow("magnetic structure with its parent")
            << QStringLiteral("pd-neut-tof_y2cugamn4o12-wish_scan-32p") << QStringLiteral("structure")
            << QStringList{QStringLiteral("edi_parent_identity"), QStringLiteral("parent_space_group"), QStringLiteral("space_group_magn_transforms")} << QString();
        QTest::newRow("crystal") << QStringLiteral("pd-neut-cwl_lbco-hrpt") << QStringLiteral("structure")
                                 << QStringList{QStringLiteral("edi_crystal_identity")}
                                 << QStringLiteral("\n_edi_crystal_identity.preserve yes\n");
        QTest::newRow("instrument file") << QStringLiteral("pd-xray-cwl_ceo2-round-robin_sample") << QStringLiteral("experiment")
                                         << QStringList{QStringLiteral("calculator"), QStringLiteral("instrument_file"),
                                                        QStringLiteral("instrument_file_item")}
                                         << QString();
        QTest::newRow("table of widths")
            << QStringLiteral("pd-neut-cwl_lbco-hrpt") << QStringLiteral("experiment")
            << QStringList{QStringLiteral("instrument_profile_table")}
            << QStringLiteral("\n_instrument_profile.kind table\n\nloop_\n_instrument_profile_table.two_theta\n"
                              "_instrument_profile_table.broad_gauss_fwhm\n_instrument_profile_table.broad_lorentz_fwhm\n"
                              "5 0.3 0.1\n90 0.25 0.1\n170 0.6 0.2\n");
    }
    // What only the program or an import records is not in the editable text, and an applied text keeps it.
    void recordsOnlyTheProgramWritesAreKeptInTheText() {
        QFETCH(const QString, example);
        QFETCH(const QString, page);
        QFETCH(const QStringList, categories);
        QFETCH(const QString, added);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::filesystem::path folder = root.filePath(QStringLiteral("project")).toStdString();
        std::filesystem::copy(std::string(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/") + example.toStdString() + "/project", folder,
                              std::filesystem::copy_options::recursive);
        if (!added.isEmpty()) {
            const std::filesystem::path files = folder / (page.toStdString() + "s");
            std::ofstream(std::filesystem::directory_iterator(files)->path(), std::ios::app) << added.toStdString();
        }
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QString::fromStdString(folder.string()))),
                 qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        const auto text = [&] {
            return page == QLatin1String("project")     ? project->metadataText()
                   : page == QLatin1String("structure") ? project->structureAt(0)->text()
                                                        : project->currentExperiment()->text();
        };
        // The lines of one category: its text field, its items, or its loop with the rows.
        const auto record = [&](const QString& whole, const QString& category) {
            const QRegularExpression lines(QStringLiteral(R"((?m)(?:^_%1\.\S+\n;(?:[^\n]*\n)+?;$|^loop_\n(?:_%1\.\S+\n)+(?:[^\n]+(?:\n|$))+|(?:^_%1\.[^\n]+(?:\n|$))+))").arg(category));
            return lines.match(whole).captured().trimmed();
        };
        const QString file = text()->file(), before = text()->text(), input = text()->inputText();
        QString pasted;
        for (const QString& category : categories) {
            const QString held = record(before, category);
            QVERIFY2(!held.isEmpty(), qPrintable(category));
            QVERIFY2(!input.contains(QStringLiteral("_%1.").arg(category)), qPrintable(category));
            QCOMPARE(edi_app::category_presentation(category).tier, edi_app::CategoryListModel::Tier::Info);
            pasted += QLatin1Char('\n') + held + QLatin1Char('\n');
        }
        // Another edit: the project's title, the cell or the peak's cutoff.
        QString edited = input;
        if (page == QLatin1String("project")) {
            edited.replace(QRegularExpression(QStringLiteral(R"((?m)^_metadata\.title[^\n]*)")), QStringLiteral("_metadata.title \"Another title\""));
        } else if (page == QLatin1String("structure")) {
            edited.replace(QRegularExpression(QStringLiteral(R"((?m)^(_cell\.length_[abc]\s+\d+\.\d)\d*)")), QStringLiteral("\\19"));
        } else {
            edited.replace(QStringLiteral("cutoff_widths 30"), QStringLiteral("cutoff_widths 25"));
        }
        QVERIFY(edited != input);
        QVERIFY2(!project->applyText(file, text()->withOutputs(edited + pasted), edited + pasted).isEmpty(), "a record typed into the text is refused");
        QCOMPARE(project->applyText(file, text()->withOutputs(edited)), QString());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 30000);
        QVERIFY(text()->text() != before);
        for (const QString& category : categories) QCOMPARE(record(text()->text(), category), record(before, category));
    }

    void recordedRowsTypedIntoTheTextAreRefused_data() {
        QTest::addColumn<QString>("example");
        QTest::addColumn<QString>("structure");
        QTest::addColumn<int>("bank");
        QTest::newRow("no rows yet") << QStringLiteral("pd-neut-cwl_lbco-hrpt") << QStringLiteral("lbco") << 0;
        QTest::newRow("a bank without rows") << QStringLiteral("pd-neut-tof_ferrite-austenite-beer_joint") << QString() << 1;
    }
    // A block without extracted intensities takes none from the text either: the typed text is looked at by itself.
    void recordedRowsTypedIntoTheTextAreRefused() {
        QFETCH(const QString, example);
        QFETCH(QString, structure);
        QFETCH(const int, bank);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/%1/project").arg(example))),
                 qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        if (structure.isEmpty()) structure = project->structureAt(0)->name();
        auto* const text = project->currentExperiment()->text();
        const QString input = text->inputText();
        QVERIFY(!text->text().contains(QLatin1String("_extracted_intensity")));
        const QString rows = QStringLiteral("\nloop_\n_extracted_intensity.structure_id\n_extracted_intensity.index_h\n_extracted_intensity.index_k\n"
                                            "_extracted_intensity.index_l\n_extracted_intensity.f_squared\n%1 1 1 1 25\n\n").arg(structure);
        // The end of the first block, or of the text.
        const qsizetype next = bank == 0 ? -1 : input.indexOf(QRegularExpression(QStringLiteral("(?m)^data_")), input.indexOf(QLatin1String("data_")) + 5);
        QCOMPARE(next < 0, bank == 0);
        for (const bool last : {true, false}) {
            QString typed = input;
            typed.insert(last || next < 0 ? typed.size() : next, rows);
            const QString refusal = project->applyText(text->file(), text->withOutputs(typed), typed);
            const auto line = typed.left(typed.indexOf(QLatin1String("_extracted_intensity"))).count(u'\n') + 1;
            QCOMPARE(refusal, QStringLiteral("Line %1: _extracted_intensity.structure_id is written by a fit, an import or the program, "
                                             "so this text cannot set it").arg(line));
        }
        QVERIFY(!text->text().contains(QLatin1String("_extracted_intensity")));
    }
    void aRecordTheProjectDoesNotHoldIsRefused_data() {
        QTest::addColumn<QString>("page");
        QTest::addColumn<QString>("record");
        const auto row = [](const char* page, const char* item, const char* value) {
            QTest::newRow(item) << QString::fromLatin1(page) << QStringLiteral("%1 %2").arg(QLatin1String(item), QLatin1String(value));
        };
        row("experiment", "_calculator.type", "crysta");
        row("experiment", "_instrument_file.name", "hrpt.irf");
        row("structure", "_edi_crystal_identity.preserve", "yes");
        row("structure", "_edi_parent_identity.record", "kept");
        row("structure", "_parent_space_group.it_number", "221");
        const auto loop = [](const char* page, const char* item, const char* value) {
            QTest::newRow(item) << QString::fromLatin1(page) << QStringLiteral("loop_\n%1\n%2\n").arg(QLatin1String(item), QLatin1String(value));
        };
        loop("experiment", "_extracted_intensity.structure_id", "lbco");
        loop("experiment", "_instrument_file_item.id", "zero");
        loop("experiment", "_instrument_profile_table.two_theta", "90");
        loop("structure", "_space_group_magn_transforms.id", "1");
        loop("project", "_project_experiment.id", "hrpt");
    }
    // A record typed into the text of a project without it is refused for what it is, not as one given twice.
    void aRecordTheProjectDoesNotHoldIsRefused() {
        QFETCH(const QString, page);
        QFETCH(const QString, record);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project"))));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        auto* const text = page == QLatin1String("project") ? project->metadataText() : page == QLatin1String("structure") ? project->structureAt(0)->text() : project->currentExperiment()->text();
        const QString item = QRegularExpression(QStringLiteral(R"(_\w+\.\w+)")).match(record).captured(), before = text->text();
        if (item != QLatin1String("_calculator.type")) QVERIFY2(!before.contains(item.section(u'.', 0, 0) + u'.'), qPrintable(before));
        const QString typed = text->inputText() + QLatin1Char('\n') + record + QLatin1Char('\n');
        const auto line = typed.left(typed.indexOf(item)).count(u'\n') + 1;
        QCOMPARE(project->applyText(text->file(), text->withOutputs(typed), typed),
                 QStringLiteral("Line %1: %2 is written by a fit, an import or the program, so this text cannot set it").arg(line).arg(item));
        QCOMPARE(text->text(), before);
    }
    // A CIF 2.0 file's text is read under its heading, which the tab does not show: an item's name inside a triple-quoted
    // value is none, and a list beside a record does not hide it.
    void aRecordIsFoundInACif2Text() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_yalo3-al2o3-spodi/project"))), qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        auto* const text = project->currentExperiment()->text();
        // A calculated pattern of two structures lists them, which only CIF 2.0 can write.
        const auto headed = [&] {
            return std::ranges::any_of(project->savedFiles(), [&](const auto& file) {
                return QString::fromStdString(file.first) == text->file() && edi::has_cif2_heading(file.second);
            });
        };
        QTRY_VERIFY_WITH_TIMEOUT(headed(), 60000);
        const QString input = text->inputText();
        QVERIFY(!input.contains(QLatin1String("CIF_2.0")));
        const QRegularExpression name(QStringLiteral(R"((?m)^_instrument\.name[^\n]*$)"));
        QVERIFY2(input.contains(name), qPrintable(input.left(600)));
        QString list = input;
        list.replace(name, QStringLiteral("_instrument.name [HRPT 'the old one']\n_calculator.type crysta"));
        const auto line = list.left(list.indexOf(QLatin1String("_calculator.type"))).count(u'\n') + 1;
        QCOMPARE(project->applyText(text->file(), text->withOutputs(list), list),
                 QStringLiteral("Line %1: _calculator.type is written by a fit, an import or the program, so this text cannot set it").arg(line));
        QString quoted = input;
        quoted.replace(name, QStringLiteral("_instrument.name \"\"\"the users' \"new\" one, _calculator.type x\"\"\""));
        QCOMPARE(project->applyText(text->file(), text->withOutputs(quoted), quoted), QString());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(text->inputText().contains(QLatin1String("the users' \"new\" one, _calculator.type x")), qPrintable(text->inputText().left(600)));
    }
    // A space group that makes two rows one reflection joins them, on the page and in the text alike.
    void rowsOfAHigherSymmetryAreJoined_data() {
        QTest::addColumn<bool>("by_text");
        QTest::newRow("on the page") << false;
        QTest::newRow("in the text") << true;
    }
    void rowsOfAHigherSymmetryAreJoined() {
        QFETCH(const bool, by_text);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::filesystem::path folder = root.filePath(QStringLiteral("project")).toStdString();
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_ceo2-round-robin/project", folder,
                              std::filesystem::copy_options::recursive);
        const auto rewrite = [&](const char* file, const auto& change) {
            std::stringstream held;
            held << std::ifstream(folder / file).rdbuf();
            QString text = QString::fromStdString(held.str());
            change(text);
            std::ofstream(folder / file) << text.toStdString();
        };
        rewrite("structures/annealed.edi", [](QString& text) {
            text.replace(QLatin1String("\"F m -3 m\""), QLatin1String("\"P m m m\""));
            text.remove(QRegularExpression(QStringLiteral(R"((?m)^_space_group\.(?:it_number|coord_system_code)[^\n]*\n)")));
            text.remove(QRegularExpression(QStringLiteral(R"(loop_\n(?:_atom_site\.\S+\n)+(?:\w+ [^\n]+\n)+)")));
        });
        rewrite("experiments/standard.edi", [](QString& text) {
            text.replace(QRegularExpression(QStringLiteral(R"((_extracted_intensity\.f_squared\n)(?:annealed [^\n]+\n)+)")),
                         QStringLiteral("\\1annealed 2 0 0 100\nannealed 0 2 0 200.0(70)\nannealed 1 1 1 50\n"));
        });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QString::fromStdString(folder.string()))), qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        auto* const structure = project->structureAt(0);
        QCOMPARE(structure->name(), QStringLiteral("annealed"));
        QString typed = structure->text()->inputText();
        typed.replace(QLatin1String("P m m m"), QLatin1String("P m -3 m"));
        typed.remove(QRegularExpression(QStringLiteral(R"((?m)^_space_group\.(?:it_number|IT_number|coord_system_code|IT_coordinate_system_code)[^\n]*\n)")));
        const auto rows = [&] {
            const QString text = project->currentExperiment()->text()->text();
            QStringList held;
            for (auto row = QRegularExpression(QStringLiteral("(?m)^annealed -?\\d+ -?\\d+ -?\\d+ .*$")).globalMatch(text); row.hasNext();) held.append(row.next().captured().simplified());
            held.sort();
            return held;
        };
        const QStringList before = rows();
        const QStringList held{QStringLiteral("annealed 0 2 0 200.0(70)"), QStringLiteral("annealed 1 1 1 50"), QStringLiteral("annealed 2 0 0 100")};
        QCOMPARE(before, held);
        QSignalSpy told(project, &edi_app::ProjectViewModel::information);
        if (by_text) {
            QCOMPARE(project->applyText(structure->text()->file(), structure->text()->withOutputs(typed), typed), QString());
        } else {
            structure->spaceGroup()->setNameHM(QStringLiteral("P m -3 m"));
        }
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        // The mean of 100 held and 200.0(70) free is free and has no s.u.; the row no other joins stays as it was.
        const QStringList joined{QStringLiteral("annealed 1 1 1 50"), QStringLiteral("annealed 2 0 0 150()")};
        QCOMPARE(rows(), joined);
        QCOMPARE(structure->spaceGroup()->nameHM(), QStringLiteral("P m -3 m"));
        if (by_text)
            QVERIFY(std::ranges::any_of(told, [](const QVariantList& said) { return said.front().toString().contains(QLatin1String("'annealed' makes reflections equal: its 3 extracted intensities are now 2")); }));
        // Undo brings the rows and the group back.
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(rows(), before);
        QCOMPARE(project->structureAt(0)->spaceGroup()->nameHM(), QStringLiteral("P m m m"));
        // A file with two rows of one reflection does not open, and both are named.
        rewrite("structures/annealed.edi", [](QString& text) { text.replace(QLatin1String("P m m m"), QLatin1String("P m -3 m")); });
        QVERIFY(!session->openProject(QUrl::fromLocalFile(QString::fromStdString(folder.string()))));
        for (const char* named : {"standard", "two rows of the reflection", "'annealed'", "2 0 0", "0 2 0"})
            QVERIFY2(session->lastError().contains(QLatin1String(named)), qPrintable(session->lastError()));
    }

    void tiedCellLengthsKeepWrittenParentPrecision() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto example = QUrl::fromLocalFile(
            QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_y2o3-spodi/project"));
        QVERIFY2(session->openProject(example), qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        auto* block = project->structureAt(0)->text();
        const QString file = block->file();
        QString input = block->inputText();
        for (const auto* axis : {"a", "b", "c"}) {
            const QString tag = QStringLiteral("_cell.length_") + QString::fromLatin1(axis);
            const QRegularExpression line(QStringLiteral("(?m)^") +
                                          QRegularExpression::escape(tag) + QStringLiteral(R"([ \t]+\S+)"));
            QVERIFY(input.contains(line));
            const QString value = tag.endsWith('a') ? QStringLiteral("10.604450(72)")
                                                    : QStringLiteral("10.60445");
            input.replace(line, tag + ' ' + value);
        }
        QCOMPARE(project->applyText(file, block->withOutputs(input)), QString());

        const QRegularExpression lengths(QStringLiteral(R"((?m)^_cell\.length_([abc])[ \t]+(\S+))"));
        const auto tokens = [&lengths](const QString& text) {
            QStringList result;
            auto matches = lengths.globalMatch(text);
            while (matches.hasNext()) {
                const auto match = matches.next();
                result.append(match.captured(1) + '=' + match.captured(2));
            }
            return result;
        };
        const QStringList expected{QStringLiteral("a=10.604450(72)"), QStringLiteral("b=10.604450"),
                                   QStringLiteral("c=10.604450")};
        QCOMPARE(tokens(project->structureAt(0)->text()->text()), expected);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        const auto saved = QUrl::fromLocalFile(root.filePath(QStringLiteral("saved")));
        QVERIFY2(session->saveProjectAs(saved, false, false), qPrintable(session->lastError()));
        QFile written(QDir(saved.toLocalFile()).filePath(file));
        QVERIFY(written.open(QIODevice::ReadOnly));
        QCOMPARE(tokens(QString::fromUtf8(written.readAll())), expected);
        written.close();

        session->closeProject();
        QVERIFY2(session->openProject(saved), qPrintable(session->lastError()));
        QCOMPARE(tokens(session->project()->structureAt(0)->text()->text()), expected);
    }

    // These are direct Session calls, with no picker and no confirmation. The
    // interactive archive replacement rule does not authorize these callers
    // to change an existing file, folder, symlink or stopped save.
    void saveAsNeverReplaces_data() {
        QTest::addColumn<QString>("there");
        QTest::addColumn<QString>("format");
        QTest::addColumn<bool>("copy");
        QTest::addColumn<bool>("untitled");
        QTest::addColumn<QString>("refusal");
        const QString folder = QStringLiteral("This folder already exists. Choose a new name.");
        const QString file = QStringLiteral("This file already exists. Choose a new name.");
        const QString link = QStringLiteral("This name belongs to a link. Choose a new name.");
        const QString stopped = QStringLiteral("A save was stopped here. Open this project to get it back, or choose a new name.");
        const QList<std::pair<QString, QString>> places{{"notes", folder}, {"empty", folder}, {"project", folder},
                                                        {"unfinished", folder}, {"file", file}, {"link", link}, {"own", folder},
                                                        {"swap", stopped}, {"new", {}}, {"late", folder}, {"late-empty", folder},
                                                        {"late-swap", stopped}};
        for (const auto& [there, why] : places) {
            const bool late = there.startsWith(QLatin1String("late"));
            for (const QString& format : {QStringLiteral("folder"), QStringLiteral("zip"), QStringLiteral("h5")}) {
                if (format != QLatin1String("folder") && there == QLatin1String("own")) continue;
                for (const bool copy : {false, true}) {
                    if (late && copy) continue;  // a copy tells nobody of itself before it writes
                    QTest::addRow("%s-%s-%s", qPrintable(there), qPrintable(format), copy ? "copy" : "move")
                        << there << format << copy << false << why;
                }
            }
            if (there != QLatin1String("own") && !late)
                QTest::addRow("%s-folder-untitled", qPrintable(there)) << there << QStringLiteral("folder") << false << true << why;
        }
        QTest::addRow("file-zip-untitled") << QStringLiteral("file") << QStringLiteral("zip") << false << true << file;
    }
    void saveAsNeverReplaces() {
        QFETCH(QString, there);
        QFETCH(QString, format);
        QFETCH(bool, copy);
        QFETCH(bool, untitled);
        QFETCH(QString, refusal);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir places(QFileInfo(root.path()).canonicalFilePath());
        const auto put = [](const QString& path, const QByteArray& text) {
            QFile out(path);
            return QDir().mkpath(QFileInfo(path).absolutePath()) && out.open(QIODevice::WriteOnly) && out.write(text) == text.size();
        };
        const auto contents = [](const QString& path) {
            QMap<QString, QByteArray> all;
            const QFileInfo top(path);
            if (top.isSymLink()) return all.insert(QStringLiteral("link"), top.symLinkTarget().toUtf8()), all;
            if (top.isFile()) {
                QFile in(path);
                return all.insert(QStringLiteral("file"), in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray("unreadable")), all;
            }
            QDirIterator entries(path, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (entries.hasNext()) {
                const QFileInfo entry = entries.nextFileInfo();
                QFile in(entry.filePath());
                all.insert(QDir(path).relativeFilePath(entry.filePath()),
                           entry.isDir() ? QByteArray("folder") : in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray("unreadable"));
            }
            return all;
        };
        const QDir fixture(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1"));
        const auto seed = [&](const QString& folder) {
            for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi", "analysis/analysis.edi"}) {
                QFile in(fixture.filePath(QString::fromUtf8(relative)));
                if (!in.open(QIODevice::ReadOnly) || !put(folder + '/' + QString::fromUtf8(relative), in.readAll())) return false;
            }
            return true;
        };
        const bool zip = format != QLatin1String("folder");
        const QString source = places.filePath(QStringLiteral("source"));
        QVERIFY(seed(source));
        QString target = places.filePath(QStringLiteral("target") + (zip ? '.' + format : QString()));
        const auto fill = [&] { return put(target + QStringLiteral("/notes.txt"), "the only copy\n") && put(target + QStringLiteral("/raw/run1.xye"), "1 2 3\n"); };
        if (there == QLatin1String("notes")) QVERIFY(fill());
        // A save of this project stopped part way, and the user edited the file since: its repair would undo the edit.
        if (there == QLatin1String("unfinished"))
            QVERIFY(seed(target) && fill() && put(target + QStringLiteral("/.crysta-write-1/journal"), "prepared\nfile\t0\t1\tnotes.txt\n") &&
                    put(target + QStringLiteral("/.crysta-write-1/old-0"), "before the edit\n"));
        // A save that stopped while it swapped folders: the name is free and its project is beside it.
        const QString beside = places.filePath('.' + QFileInfo(target).fileName() + QStringLiteral(".crysta-save-1"));
        const auto stop = [&] {
            return seed(beside + QStringLiteral("/previous")) &&
                   put(beside + QStringLiteral("/journal"), "crysta-folder-swap\nswapping\n" + QFileInfo(target).fileName().toUtf8() + '\n');
        };
        if (there == QLatin1String("swap")) QVERIFY(stop());
        if (there == QLatin1String("project")) QVERIFY(seed(target) && fill());
        if (there == QLatin1String("file")) {
            if (zip) edi::write_project_archive(source.toStdString(), target.toStdString());
            else QVERIFY(put(target, "a file\n"));
        }
        if (there == QLatin1String("link")) {
            QVERIFY(QDir().mkpath(places.filePath(QStringLiteral("linked"))));
            QVERIFY(QFile::link(places.filePath(QStringLiteral("linked")), target));
        }
        if (there == QLatin1String("empty")) QVERIFY(QDir().mkpath(target));
        if (there == QLatin1String("own")) target = source;

        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        if (untitled) {
            QVERIFY(session->startUntitledProject());
        } else {
            QVERIFY2(session->openProject(QUrl::fromLocalFile(source)), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 15000);
        }
        const QString title = QStringLiteral("Title 4711 set before saving");
        session->project()->setTitle(title);
        QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 15000);
        const QString place = session->project()->path();
        QMap<QString, QByteArray> before = contents(target);
        const QMap<QString, QByteArray> sourceBefore = contents(source);
        QMap<QString, QByteArray> besideBefore = contents(beside);
        if (there.startsWith(QLatin1String("late")))
            connect(session->project(), &edi_app::ProjectViewModel::projectEdited, this, [&] {
                if (QFileInfo::exists(target) || QFileInfo::exists(beside)) return;
                QVERIFY(there == QLatin1String("late-empty") ? QDir().mkpath(target) : there == QLatin1String("late-swap") ? stop() : fill());
                before = contents(target);
                besideBefore = contents(beside);
            });
        const auto identity = [&] {
            QByteArray seen = QByteArray::number(int(QFile::permissions(target)));
#if defined(Q_OS_UNIX)
            struct stat entry{};
            if (::lstat(QFile::encodeName(target).constData(), &entry) == 0)
                seen += ' ' + QByteArray::number(qulonglong(entry.st_dev)) + ' ' + QByteArray::number(qulonglong(entry.st_ino));
#endif
            return seen;
        };
        const QByteArray identityBefore = identity();
        const bool saved = session->saveProjectAs(QUrl::fromLocalFile(target), zip, copy);
        QCOMPARE(contents(source), sourceBefore);
        // No stage or folder moved aside is left beside the place.
        for (const QString& name : places.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
            QVERIFY2(name == QLatin1String("source") || name == QLatin1String("linked") || name == QFileInfo(target).fileName() ||
                         name == QFileInfo(beside).fileName(), qPrintable(name));
        if (!refusal.isEmpty()) {
            QVERIFY(!saved);
            const bool swap = there.endsWith(QLatin1String("swap"));
            QCOMPARE(QFileInfo(target).exists() || QFileInfo(target).isSymLink(), !swap);
            QCOMPARE(contents(target), before);
            if (!there.startsWith(QLatin1String("late"))) QCOMPARE(identity(), identityBefore);
            QCOMPARE(contents(beside), besideBefore);
            QCOMPARE(session->lastError(), refusal);
            if (swap) QVERIFY(session->projectDirectoryExists(target));  // so Recent lists it
            if (swap && !zip) {
                // Opened by that name, the project is back.
                edi_app::Session opener(nullptr);
                QVERIFY2(opener.openProject(QUrl::fromLocalFile(target)), qPrintable(opener.lastError()));
                QVERIFY(QFileInfo::exists(target + QStringLiteral("/project.edi")) && !QFileInfo::exists(beside));
            }
            QCOMPARE(session->project()->path(), place);
            QCOMPARE(session->untitled(), untitled);
            return;
        }
        // Where a rename cannot refuse an existing name, as on a network share, a new folder is refused and nothing is made.
        if (!zip && qEnvironmentVariableIsSet("EDI_TEST_NO_EXCLUSIVE_RENAME")) {
            QVERIFY(!saved);
            QVERIFY(!QFileInfo::exists(target) && !QFileInfo(target).isSymLink());
            QVERIFY2(session->lastError().contains(QStringLiteral("this drive cannot add a folder")), qPrintable(session->lastError()));
            QCOMPARE(session->project()->path(), place);
            QCOMPARE(session->untitled(), untitled);
            return;
        }
        QVERIFY2(saved, qPrintable(session->lastError()));
        QVERIFY(!session->untitled());
        if (copy) QCOMPARE(session->project()->path(), place);
        else QCOMPARE(QFileInfo(session->projectLocation()).canonicalFilePath(), QFileInfo(target).canonicalFilePath());
        edi_app::Session reopened(nullptr);
        QVERIFY2(reopened.openProject(QUrl::fromLocalFile(target)), qPrintable(reopened.lastError()));
        QCOMPARE(reopened.project()->title(), title);
        if (copy || untitled) return;
        // The project's own place takes ordinary Saves, again and again.
        for (const char* later : {"first", "second"}) {
            session->project()->setTitle(QString::fromLatin1(later));
            QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 15000);
            QVERIFY2(session->save(), qPrintable(session->lastError()));
        }
        edi_app::Session again(nullptr);
        QVERIFY2(again.openProject(QUrl::fromLocalFile(target)), qPrintable(again.lastError()));
        QCOMPARE(again.project()->title(), QStringLiteral("second"));
    }

    // Save project as with `target` as the answer of the system's dialog; `meanwhile` runs before the save goes on.
    static bool saveAsConfirmed(edi_app::Session& session, const QUrl& target, bool zip, bool copy,
                                const std::function<void()>& meanwhile = {}) {
        const int request = session.beginSaveAs(copy);
        (void)session.answerSaveAs(request, target, zip, QStringLiteral("zip"));
        if (meanwhile) meanwhile();
        return session.finishSaveAs(request);
    }

    // An edi project a person confirmed in the system's dialog is replaced; everything else there stays byte for byte,
    // and the project's own place is a Save (ADR-0052).
    void aConfirmedFileIsReplaced_data() {
        QTest::addColumn<QString>("there");
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("copy");
        QTest::addColumn<QString>("refusal");  // empty: replaced
        const QString file = QStringLiteral("This file already exists. Choose a new name.");
        const QString other = QStringLiteral("This file is not an edi project. Choose a new name.");
        const QString changed = QStringLiteral("changed after you chose to replace it; nothing was replaced.");
        for (const bool copy : {false, true}) {
            const auto row = [copy](const char* there, const char* name, const QString& refusal) {
                QTest::addRow("%s-%s-%s", there, name, copy ? "copy" : "move")
                    << QString::fromLatin1(there) << QString::fromLatin1(name) << copy << refusal;
            };
            for (const char* name : {"target.zip", "target.h5", "TARGET.ZIP"}) row("project", name, {});
            row("in its folder", "target.zip", {});
            for (const char* name : {"target.zip", "target.h5"}) row("bytes", name, other);
            row("damaged", "target.zip", other);
            row("damaged", "target.h5", QStringLiteral("This file could not be checked. Choose a new name."));
            for (const char* there : {"archive", "beside"}) row(there, "target.zip", other);
            row("counts", "target.h5", other);
            row("bytes", "notes.txt", file);
            row("bytes", "target", file);
            row("folder", "target.zip", QStringLiteral("This folder already exists. Choose a new name."));
            row("stopped-before", "target.zip",
                QStringLiteral("A save was stopped here. Open this project to get it back, or choose a new name."));
#if defined(Q_OS_UNIX)
            row("link", "target.zip", QStringLiteral("This name belongs to a link. Choose a new name."));
#endif
            row("own", "source.zip", copy ? file : QString());
            row("long list", "target.zip", QStringLiteral("This file could not be checked. Choose a new name."));
            row("own place exchanged", "source.zip", other);
            row("new", "target.zip", {});
        }
        QTest::newRow("changed") << "changed" << "target.zip" << false << changed;
        QTest::newRow("changed while asked") << "asked" << "target.zip" << false << changed;
        QTest::newRow("made while asked") << "appeared" << "target.zip" << false << file;
        QTest::newRow("gone") << "gone" << "target.zip" << false << changed;
        QTest::newRow("stopped save") << "stopped" << "target.zip" << false
                                      << QStringLiteral("A save was stopped here. Open this project to get it back, or choose a new name.");
#if defined(Q_OS_UNIX)
        if (::geteuid() != 0) QTest::newRow("unreadable") << "unreadable" << "target.zip" << false << QStringLiteral("This file could not be checked. Choose a new name.");
        QTest::newRow("made a link") << "relinked" << "target.zip" << false << changed;
#endif
        QTest::newRow("untitled") << "untitled" << "target.zip" << false << QString();
    }
    void aConfirmedFileIsReplaced() {
        QFETCH(const QString, there);
        QFETCH(const QString, name);
        QFETCH(const bool, copy);
        QFETCH(const QString, refusal);
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir places(QFileInfo(root.path()).canonicalFilePath());
        const auto bytes = [](const QString& path) {
            QFile in(path);
            return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
        };
        const auto put = [](const QString& path, const QByteArray& text) {
            QFile out(path);
            return out.open(QIODevice::WriteOnly) && out.write(text) == text.size();
        };
        const std::string fixture = EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1";
        const QString source = places.filePath(QStringLiteral("source.zip")), target = places.filePath(name);
        const QString other = places.filePath(QStringLiteral("other"));
        const QString holderName = '.' + name + QStringLiteral(".crysta-save-1");
        const QDir holder(places.filePath(holderName));
        const QString journal = holder.filePath(QStringLiteral("journal"));
        const QByteArray stoppedJournal = "crysta-folder-swap\nswapping\n" + name.toUtf8() + '\n';
        QMap<QString, QByteArray> previous;
        edi::write_project_archive(fixture, source.toStdString());
        if (!QStringList{"bytes", "archive", "beside", "in its folder", "counts", "folder", "link", "own", "own place exchanged", "new", "appeared", "long list"}.contains(there))
            edi::write_project_archive(fixture, target.toStdString());
        const QString beside = holder.path();
        const auto archive = [&](std::vector<std::pair<std::string, std::string>> members) {
            for (const std::string& member : edi::project_archive_members(fixture))
                if (there != u"archive") members.emplace_back("mine/" + member, bytes(QString::fromStdString(fixture) + u'/' + QString::fromStdString(member)).toStdString());
            return put(target, QByteArray::fromStdString(edi::archive_bytes(members)));
        };
        if (there == u"bytes") QVERIFY(put(target, "the only copy"));
        if (there == u"damaged") QVERIFY(QFile::resize(target, QFileInfo(target).size() / 2));
        if (there == u"in its folder") QVERIFY(archive({}));
        if (there == u"archive") QVERIFY(archive({{"run/counts.xye", "1 2 3"}, {"run/notes/project.edi", "notes"}}));
        if (there == u"beside") QVERIFY(archive({{"counts.xye", "1 2 3"}}));
        if (there == u"counts") QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5"), target));
        if (there == u"stopped-before") {
            const QDir input(QString::fromStdString(fixture));
            for (const QString& member : {QStringLiteral("project.edi"), QStringLiteral("structures/phase.edi"),
                                          QStringLiteral("experiments/bank.edi"), QStringLiteral("analysis/analysis.edi")}) {
                const QString path = holder.filePath(QStringLiteral("previous/") + member);
                QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()) && QFile::copy(input.filePath(member), path));
                previous.insert(path, bytes(path));
            }
            QVERIFY(put(journal, stoppedJournal) && edi::stopped_save_beside(target.toStdString()));
        }
        if (there == u"long list") {  // its end record tells of a list of 65 MiB
            QVERIFY(put(target, {}) && QFile::resize(target, 65 << 20));
            QFile out(target);
            QVERIFY(out.open(QIODevice::Append) && out.write(QByteArray::fromHex("504b0506000000000100010000001004000000000000")) == 22);
        }
        if (there == u"folder") QVERIFY(QDir().mkpath(target) && put(target + "/notes.txt", "notes"));
        if (there == u"link") QVERIFY(put(other, "linked") && QFile::link(other, target));
        const QByteArray before = bytes(target);
#if defined(Q_OS_UNIX)
        if (there == u"project") QVERIFY(::chmod(QFile::encodeName(target).constData(), 0640) == 0);
        if (there == u"unreadable") QVERIFY(::chmod(QFile::encodeName(target).constData(), 0) == 0);
#endif
        edi_app::Session session(nullptr);
        if (there == u"untitled") QVERIFY(session.startUntitledProject());
        else QVERIFY2(session.openProject(QUrl::fromLocalFile(source)), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        session.project()->setTitle(QStringLiteral("Mine"));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        if (there == u"own place exchanged") QVERIFY(put(source, "the only copy"));
        const QByteArray own = bytes(source);
        // Another program is faster than the save, which tells of itself before it writes.
        if (QStringList{"changed", "relinked", "gone", "stopped"}.contains(there))
            connect(session.project(), &edi_app::ProjectViewModel::projectEdited, this, [&] {
                if (there == u"changed") QVERIFY(put(target, "newer notes"));
                else if (there == u"gone") QFile::remove(target);
                else if (there == u"stopped") QVERIFY(QDir().mkpath(beside + "/previous"));
                else if (!QFileInfo(target).isSymLink())
                    QVERIFY(QFile::rename(target, other) && QFile::link(other, target));
            });
        const bool saved = saveAsConfirmed(session, QUrl::fromLocalFile(target), !name.endsWith(u"target"), copy, [&] {
            if (there == u"asked" || there == u"appeared") QVERIFY(put(target, "newer notes"));
        });
        const QString said = session.lastError();
#if defined(Q_OS_UNIX)
        if (there == u"unreadable") QVERIFY(::chmod(QFile::encodeName(target).constData(), 0600) == 0);
#endif
        // No draft is left beside the file.
        const QStringList known{QStringLiteral("source.zip"), name, QStringLiteral("other"), holderName};
        if (there == u"stopped-before") {
            QCOMPARE(bytes(journal), stoppedJournal);
            for (auto file = previous.cbegin(); file != previous.cend(); ++file)
                QCOMPARE(bytes(file.key()), file.value());
            QVERIFY2(bytes(target) == before,
                     "Confirming an archive name cannot overwrite the file beside a stopped save");
        }
        for (const QString& entry : places.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
            QVERIFY2(known.contains(entry), qPrintable(entry));
        // The replaced file is in the trash, whole and under a name that says what it is.
        const QStringList trashed = QDir(trash_.path()).entryList(QDir::Files);
        const bool replaced = refusal.isEmpty() && (there == u"project" || there == u"in its folder" || there == u"untitled");
        QCOMPARE(trashed.size(), replaced ? 1 : 0);
        if (replaced) {
            const QRegularExpression named(QStringLiteral("^target \\(replaced \\d{4}-\\d\\d-\\d\\d \\d\\d\\.\\d\\d\\)\\.(zip|h5|ZIP)$"),
                                           QRegularExpression::CaseInsensitiveOption);
            QVERIFY2(named.match(trashed.first()).hasMatch(), qPrintable(trashed.first()));
            QCOMPARE(bytes(trash_.filePath(trashed.first())), before);
        }
        if (!refusal.isEmpty()) {
            QVERIFY(!saved);
            QVERIFY2(said.endsWith(refusal), qPrintable(said));
            QCOMPARE(bytes(target), there == u"changed" || there == u"asked" || there == u"appeared" ? QByteArray("newer notes")
                                    : there == u"gone" ? QByteArray()
                                    : there == u"own place exchanged" ? own : before);
            QCOMPARE(bytes(source), own);
            if (there == u"folder") QCOMPARE(bytes(target + "/notes.txt"), QByteArray("notes"));
            if (there == u"link" || there == u"relinked") QVERIFY(QFileInfo(target).isSymLink());
            QCOMPARE(QFileInfo(session.projectLocation()).canonicalFilePath(), source);
            QVERIFY(session.project()->modified());
            return;
        }
        QVERIFY2(saved, qPrintable(session.lastError()));
        if (there != u"own") QCOMPARE(bytes(source), own);
        if (there != u"untitled") QCOMPARE(QFileInfo(session.projectLocation()).canonicalFilePath(), copy ? source : target);
#if defined(Q_OS_UNIX)
        struct stat entry{};
        if (there == u"project") QVERIFY(::stat(QFile::encodeName(target).constData(), &entry) == 0 && (entry.st_mode & 0777) == 0640);
#endif
        edi_app::Session reopened(nullptr);
        QVERIFY2(reopened.openProject(QUrl::fromLocalFile(target)), qPrintable(reopened.lastError()));
        QCOMPARE(reopened.project()->title(), QStringLiteral("Mine"));
        // Without the dialog the same name stays refused.
        const QByteArray now = bytes(target);
        QVERIFY(!session.saveProjectAs(QUrl::fromLocalFile(target), true, copy));
        QCOMPARE(session.lastError(), QStringLiteral("This file already exists. Choose a new name."));
        QCOMPARE(bytes(target), now);
    }

    // A file replaced while another edi works in it: that edi asks before it saves over it. And the project's own place,
    // changed by another program, is asked about as by a Save.
    void aReplacedFileIsAskedAboutWhereItIsOpen() {
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::string fixture = EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1";
        const QUrl mine = QUrl::fromLocalFile(root.filePath(QStringLiteral("mine.zip"))), theirs = QUrl::fromLocalFile(root.filePath(QStringLiteral("theirs.zip")));
        for (const QUrl& place : {mine, theirs}) edi::write_project_archive(fixture, place.toLocalFile().toStdString());
        edi_app::Session first(nullptr), second(nullptr);
        for (auto [session, place] : {std::pair{&first, mine}, std::pair{&second, theirs}}) {
            QVERIFY2(session->openProject(place), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 15000);
            session->project()->setTitle(place.fileName());
            QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 15000);
        }
        QVERIFY2(saveAsConfirmed(first, theirs, true, false), qPrintable(first.lastError()));
        QFile file(theirs.toLocalFile());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray replaced = file.readAll();
        QSignalSpy asked(&second, &edi_app::Session::saveOverwriteNeeded);
        for (const bool chosen : {false, true}) {
            QVERIFY(!(chosen ? saveAsConfirmed(second, theirs, true, false) : second.save()));
            QVERIFY(second.saveGoesOn());
            QTRY_COMPARE(asked.size(), chosen ? 2 : 1);
            second.answerSaveOverwrite(asked.last().at(0).toInt(), false);
        }
        QVERIFY(file.seek(0));
        QCOMPARE(file.readAll(), replaced);
    }

#if defined(Q_OS_UNIX)
    // The earlier archive survives both a reported write failure and a stopped writer. A stopped
    // draft survives the next save while recent and is cleaned after the retention window.
    void anUnfinishedReplacementKeepsTheFile() {
        const std::string fixture = EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1";
        const std::string earlier = EDI_SOURCE_DIR "/tests/fixtures/loop_parameter_ids/line-segment";
        static constexpr std::pair<bool, bool> interruptions[]{{false, false}, {true, false}, {true, true}};
        for (const auto& [stopped, expired] : interruptions) {
            const QTemporaryDir root;
            QVERIFY(root.isValid());
            const QString target = root.filePath(QStringLiteral("target.zip"));
            edi::write_project_archive(earlier, target.toStdString());
            QFile file(target);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QByteArray before = file.readAll();
            QVERIFY(before.startsWith("PK"));
            file.close();
            const QString kept = root.filePath(QStringLiteral("kept.zip"));
            const edi::Project project = edi::load_project(fixture);
            const auto seen = edi::read_project_files(target.toStdString());
            const pid_t child = ::fork();
            if (child == 0) {
                if (stopped) ::signal(SIGXFSZ, [](int) { ::_exit(4); });
                else ::signal(SIGXFSZ, SIG_IGN);
                const rlimit size{600, 600};  // bytes, less than the archive
                ::setrlimit(RLIMIT_FSIZE, &size);
                try {
                    edi::detail::write_project_archive_over(fixture, target.toStdString(), project, *seen, kept.toStdString());
                } catch (const std::exception&) {
                    ::_exit(3);
                }
                ::_exit(0);
            }
            int ended = 0;
            QVERIFY(child > 0 && ::waitpid(child, &ended, 0) == child);
            QVERIFY(WIFEXITED(ended));
            QCOMPARE(WEXITSTATUS(ended), stopped ? 4 : 3);
            const auto bytes = [](const QString& path) {
                QFile input(path);
                return input.open(QIODevice::ReadOnly) ? input.readAll() : QByteArray{};
            };
            QCOMPARE(bytes(target), before);
            const QDir folder(root.path());
            constexpr auto entries = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
            QStringList unexpired;
            QString draftName;
            QByteArray partial;
            if (stopped) {
                const auto drafts = folder.entryList({QStringLiteral("publish-*")}, QDir::Dirs);
                QCOMPARE(drafts.size(), 1);
                draftName = drafts.constFirst();
                const auto draft = folder.filePath(draftName + "/archive");
                partial = bytes(draft);
                QVERIFY2(!partial.isEmpty() && before != partial,
                         "The stopped writer leaves its partial archive beside the complete one");
                const auto lock = folder.filePath(draftName + ".lock");
                QVERIFY2(QFileInfo(lock).isFile(), "The stopped draft has its own marked lock file");
                unexpired = {draftName, draftName + ".lock"};
                if (expired) {
                    const auto old = std::filesystem::file_time_type::clock::now() - std::chrono::days(31);
                    for (const auto& entry : {draft, folder.filePath(draftName), lock})
                        std::filesystem::last_write_time(entry.toStdString(), old);
                }
            }
            QStringList beforeReplacement = unexpired;
            beforeReplacement << QStringLiteral("target.zip");
            QCOMPARE(folder.entryList(entries), beforeReplacement);
            edi::load_project(target.toStdString());  // the original can still be opened after the stop
            QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5"), kept));
            const QByteArray alreadyKept = bytes(kept);
            QVERIFY_THROWS_EXCEPTION(std::exception, edi::detail::write_project_archive_over(fixture, target.toStdString(), project, *seen, kept.toStdString()));
            QCOMPARE(bytes(kept), alreadyKept);
            QCOMPARE(bytes(target), before);
            QVERIFY(QFile::remove(kept));
            const auto written = edi::detail::write_project_archive_over(fixture, target.toStdString(), project, *seen, kept.toStdString());
            const auto now = edi::read_project_files(target.toStdString());
            QVERIFY(written && now && written->place == now->place && written->one_file && written->digests == now->digests);
            QVERIFY(bytes(target) != before);
            QCOMPARE(bytes(kept), before);
            edi::load_project(target.toStdString());  // a whole archive
            QStringList remaining{QStringLiteral("kept.zip")};
            if (stopped && !expired) {
                remaining += unexpired;
                QCOMPARE(bytes(folder.filePath(draftName + "/archive")), partial);
            }
            remaining << QStringLiteral("target.zip");
            QCOMPARE(folder.entryList(entries), remaining);
        }
    }
#endif

    // Without a trash the replaced file stays beside the new one, a second one of the same minute too, and edi says so.
#if defined(__linux__) && defined(__x86_64__)
    // The earlier file keeps its second name when the exchange reports a failure, also on a disk without hard links,
    // where a whole copy gets that name.
    void aFailedExchangeKeepsTheEarlierFile() {
        const std::string fixture = EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1";
        for (const bool linked : {true, false}) {
            for (const bool exchanged : {true, false}) {
                const QTemporaryDir root;
                const QString target = root.filePath(QStringLiteral("target.zip")), kept = root.filePath(QStringLiteral("kept.zip"));
                const auto bytes = [](const QString& path) {
                    QFile in(path);
                    return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
                };
                QFile file(target);
                QVERIFY(file.open(QIODevice::WriteOnly) && file.write("the only copy") > 0);
                file.close();
                const edi::Project project = edi::load_project(fixture);
                const auto seen = edi::read_project_files(target.toStdString());
                const pid_t child = ::fork();
                if (child == 0) {
                    if (!linked && !(refuse_call(SYS_link) && refuse_call(SYS_linkat))) ::_exit(5);
                    if (!exchanged && !refuse_call(SYS_rename)) ::_exit(5);
                    try {
                        edi::detail::write_project_archive_over(fixture, target.toStdString(), project, *seen, kept.toStdString());
                    } catch (const std::exception& refusal) {
                        const QByteArray said = refusal.what();  // the new file may be there
                        ::_exit(said.contains("kept as " + kept.toUtf8()) && !said.contains("cannot write") ? 3 : 4);
                    }
                    ::_exit(0);
                }
                int ended = 0;
                QVERIFY(child > 0 && ::waitpid(child, &ended, 0) == child);
                QVERIFY(WIFEXITED(ended));
                QCOMPARE(WEXITSTATUS(ended), exchanged ? 0 : 3);
                QCOMPARE(bytes(kept), QByteArray("the only copy"));
                QCOMPARE(bytes(target) == "the only copy", !exchanged);
                QCOMPARE(QDir(root.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size(), 2);
            }
        }
    }
#endif
    void aReplacedFileStaysWithoutATrash() {
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::string fixture = EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1";
        const QString source = root.filePath(QStringLiteral("source.zip")), target = root.filePath(QStringLiteral("run.1.zip"));
        for (const QString& place : {source, target}) edi::write_project_archive(fixture, place.toStdString());
        const auto digest = [](const QString& file) { return edi::read_project_files(file.toStdString())->digests.begin()->second; };
        const auto trash = std::exchange(edi_app::Session::trashFile, [](const QString&) { return false; });
        const auto back = qScopeGuard([&trash] { edi_app::Session::trashFile = trash; });
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source)), qPrintable(session.lastError()));
        std::set<std::string> earlier;
        for (const int saves : {1, 2}) {
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            session.project()->setTitle(QStringLiteral("Mine %1").arg(saves));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
            earlier.insert(digest(target));
            QSignalSpy said(session.project(), &edi_app::ProjectViewModel::message);
            QVERIFY2(saveAsConfirmed(session, QUrl::fromLocalFile(target), true, true), qPrintable(session.lastError()));
            const QStringList kept = QDir(root.path()).entryList({QStringLiteral("run.1 (replaced *.zip")}, QDir::Files);
            QCOMPARE(kept.size(), saves);
            QVERIFY(said.size() == 1 && said.first().at(0).toString().contains(QStringLiteral("could not go to the trash. It is still there as run.1 (replaced ")));
            std::set<std::string> there;
            for (const QString& file : kept) there.insert(digest(root.filePath(file)));
            QVERIFY(there == earlier);
        }
    }

#if defined(Q_OS_UNIX)
    // The folder the name led to at the answer is the one written to, and one that cannot be looked through may hold
    // a stopped save.
    void theConfirmedFolderIsTheOneWrittenTo() {
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::string fixture = EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1";
        const QString source = root.filePath(QStringLiteral("source.zip")), link = root.filePath(QStringLiteral("link"));
        const QString one = root.filePath(QStringLiteral("one")), two = root.filePath(QStringLiteral("two"));
        edi::write_project_archive(fixture, source.toStdString());
        for (const QString& folder : {one, two}) QVERIFY(QDir().mkpath(folder) && QFile::copy(source, folder + "/target.zip"));
        const auto before = edi::read_project_files(source.toStdString())->digests.begin()->second;
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source)), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        session.project()->setTitle(QStringLiteral("Mine"));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        const auto refused = [&](const char* why, const std::function<void()>& meanwhile) {
            QVERIFY(QFile::link(one, link));
            const bool saved = saveAsConfirmed(session, QUrl::fromLocalFile(link + "/target.zip"), true, false, meanwhile);
            QVERIFY(::chmod(QFile::encodeName(one).constData(), 0700) == 0 && QFile::remove(link));
            QVERIFY(!saved);
            QVERIFY2(session.lastError().contains(QString::fromLatin1(why)), qPrintable(session.lastError()));
            for (const QString& folder : {one, two})
                QCOMPARE(edi::read_project_files((folder + "/target.zip").toStdString())->digests.begin()->second, before);
        };
        refused("changed after you chose to replace it", [&] { QVERIFY(QFile::remove(link) && QFile::link(two, link)); });
        if (::geteuid() != 0) refused("could not be checked; nothing was replaced", [&] { QVERIFY(::chmod(QFile::encodeName(one).constData(), 0300) == 0); });
    }
#endif

    // Measured data is never replaced, whoever reads it and whichever name leads to it, nor is an edi project the open
    // one links its data from. The answer about linked data belongs to the Save as it was given for.
    void measuredDataIsNotReplaced() {
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto at = [&](const char* name) { return root.filePath(QString::fromLatin1(name)); };
        QVERIFY(QDir().mkpath(at("data")));
        const QString series = at("data/run.h5");
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5"), series));
        const auto bytes = [&] {
            QFile in(series);
            return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
        };
        const QByteArray measured = bytes();
        QVERIFY(!measured.isEmpty());
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_y2o3-spodi/project"))),
                 qPrintable(session.lastError()));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(at("project")), false, false), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const int load = project->loadDatasets(project->experimentModels().constFirst(), {QUrl::fromLocalFile(series)}, true, false);
        QVERIFY2(wait_for_load_answered(*project, load), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && project->hasLinkedData(), 60000);
        QVERIFY(QFile::copy(series, at("other.h5")));  // no link of this project
        QStringList names{series, at("data/../data/run.h5"), at("other.h5")};
#if defined(Q_OS_UNIX)
        QVERIFY(QFile::link(at("data"), at("linked")));
        QVERIFY(::link(QFile::encodeName(series).constData(), QFile::encodeName(at("again.h5")).constData()) == 0);
        names << at("linked/run.h5") << at("again.h5");
#endif
        const auto refused = [&](const QString& name, const char* why) {
            for (const bool copy : {false, true})
                for (const char* data : {"linked", "copy"}) {
                    const QByteArray before = bytes();
                    session.setNextSaveData(QString::fromLatin1(data));
                    QVERIFY(!saveAsConfirmed(session, QUrl::fromLocalFile(name), true, copy));
                    QVERIFY2(session.lastError().contains(QString::fromLatin1(why)), qPrintable(session.lastError()));
                    QCOMPARE(bytes(), before);
                }
        };
        for (const QString& name : std::as_const(names)) refused(name, "This file is not an edi project");
        QCOMPARE(bytes(), measured);
        QVERIFY(!project->readsDataAt(at("data/other.h5")));
        QVERIFY(project->readsDataAt(at("data")));  // it goes with its folder
        // The answer given for this Save as holds, whatever is asked for another save meanwhile.
        session.setNextSaveData(QStringLiteral("linked"));
        QVERIFY2(saveAsConfirmed(session, QUrl::fromLocalFile(at("new.zip")), true, true,
                                 [&] { session.setNextSaveData(QStringLiteral("copy")); }), qPrintable(session.lastError()));
        session.setNextSaveData(QStringLiteral("copy"));
        QVERIFY2(saveAsConfirmed(session, QUrl::fromLocalFile(at("whole.zip")), true, true), qPrintable(session.lastError()));
        QVERIFY(QFileInfo(at("new.zip")).size() < QFileInfo(at("whole.zip")).size());
        // Refused before it began, a save leaves its answer to no other: the next one keeps the link.
        bool tried = false;
        const auto inside = connect(project, &edi_app::ProjectViewModel::projectEdited, this, [&] {
            if (std::exchange(tried, true)) return;
            session.setNextSaveData(QStringLiteral("copy"));
            QVERIFY(!saveAsConfirmed(session, QUrl::fromLocalFile(at("early.zip")), true, true));
        });
        project->setTitle(QStringLiteral("Mine"));
        QVERIFY(tried && disconnect(inside) && !QFileInfo::exists(at("early.zip")));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(at("next.zip")), true, true), qPrintable(session.lastError()));
        QVERIFY(QFileInfo(at("next.zip")).size() < QFileInfo(at("whole.zip")).size());
        // The linked file is an edi project now, which alone would be replaced.
        QVERIFY(QFile::remove(series));
        edi::write_project_archive(EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1", series.toStdString());
        refused(series, "reads measured data from");
        QVERIFY(QFile::remove(series) && QFile::copy(at("other.h5"), series));  // the measured data again
        QCOMPARE(bytes(), measured);
        // The answer holds through the later question about a file changed elsewhere while the first one was open.
        project->setIncludeDataOnSave(QStringLiteral("ask"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QSignalSpy data(&session, &edi_app::Session::saveDataChoiceNeeded), over(&session, &edi_app::Session::saveOverwriteNeeded);
        session.setNextSaveData(QStringLiteral("linked"));
        QVERIFY2(saveAsConfirmed(session, QUrl::fromLocalFile(at("mine.zip")), true, false), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        project->setTitle(QStringLiteral("Mine again"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QVERIFY(!session.save());
        QCOMPARE(data.size(), 1);
        edi::write_project_archive(EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1", at("mine.zip").toStdString());
        session.answerSaveData(data.first().at(0).toInt(), QStringLiteral("linked"));
        QTRY_COMPARE(over.size(), 1);
        session.answerSaveOverwrite(over.first().at(0).toInt(), true);
        QTRY_VERIFY2_WITH_TIMEOUT(!project->modified(), qPrintable(session.lastError()), 15000);
        QCOMPARE(data.size(), 1);
        QVERIFY(project->hasLinkedData());
    }

    void saveAsPreservesLinkedMeasurements_data() {
        QTest::addColumn<bool>("banked");
        QTest::newRow("banked-hdf5") << true;
        QTest::newRow("scan-folder") << false;
    }

    void saveAsPreservesLinkedMeasurements() {
        QFETCH(bool, banked);
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = root.filePath(QStringLiteral("current"));
        const QString dataPath = root.filePath(QStringLiteral("measurements"));
        QVERIFY(QDir().mkpath(dataPath));
        const auto bytes = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QDir data(dataPath);
        QStringList names;
        if (banked) {
            names << QStringLiteral("series.h5");
            QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/table_widths/series/twelve-series.h5"),
                                data.filePath(names.first())));
        } else {
            const QDir originals(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/scan_template/project/experiments/d20_scan"));
            names = originals.entryList({QStringLiteral("*.dat")}, QDir::Files, QDir::Name).mid(0, 2);
            QCOMPARE(names.size(), 2);
            for (const QString& name : std::as_const(names))
                QVERIFY(QFile::copy(originals.filePath(name), data.filePath(name)));
        }
        QList<QUrl> scans;
        QMap<QString, QByteArray> before;
        for (const QString& name : std::as_const(names)) {
            const QString input = data.filePath(name);
            scans.append(QUrl::fromLocalFile(input));
            const QByteArray original = bytes(input);
            QVERIFY(!original.isEmpty());
            before.insert(input, original);
        }

        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(
                     EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_y2o3-spodi/project"))), qPrintable(session.lastError()));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(place), false, false), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        const int load = project->loadDatasets(project->experimentModels().constFirst(), scans, true, false);
        QVERIFY2(wait_for_load_answered(*project, load), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && project->hasLinkedData(), 60000);
        project->setTitle(QStringLiteral("The edit must stay available"));
        QVERIFY(project->modified());

        const QString point = data.filePath(names.first());
        const QString spelled = root.filePath(QStringLiteral("measurements/../measurements/") + names.first());
        QList<std::pair<QString, bool>> destinations{{point, true}, {spelled, true}};
        if (!banked) destinations.append({dataPath, false});
#if defined(Q_OS_UNIX)
        const QString symbolic = root.filePath(QStringLiteral("through-link.h5"));
        QVERIFY(QFile::link(point, symbolic));
        const QString sameFile = root.filePath(QStringLiteral("hard-linked.h5"));
        QVERIFY(::link(QFile::encodeName(point).constData(), QFile::encodeName(sameFile).constData()) == 0);
        destinations.append({symbolic, true});
        destinations.append({sameFile, true});
#endif
        const QDir destination(root.path());
        const auto entries = [&] {
            return destination.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        };
        const QStringList originalEntries = entries();
        for (const auto& [target, archive] : std::as_const(destinations)) {
            for (const bool copy : {false, true}) {
                for (const QString& choice : {QStringLiteral("linked"), QStringLiteral("copy")}) {
                    session.setNextSaveData(choice);
                    QVERIFY2(!saveAsConfirmed(session, QUrl::fromLocalFile(target), archive, copy), qPrintable(target));
                    QVERIFY2(!session.lastError().isEmpty(), "The refusal must tell the user why the save did not happen");
                    QCOMPARE(QFileInfo(session.projectLocation()).canonicalFilePath(), QFileInfo(place).canonicalFilePath());
                    QVERIFY(session.project() == project && project->modified() && project->hasLinkedData());
                    QCOMPARE(entries(), originalEntries);
                    QCOMPARE(data.entryList(QDir::Files | QDir::Hidden, QDir::Name), names);
                    for (auto file = before.cbegin(); file != before.cend(); ++file)
                        QCOMPARE(bytes(file.key()), file.value());
#if defined(Q_OS_UNIX)
                    QVERIFY(QFileInfo(symbolic).isSymLink());
                    QVERIFY(std::filesystem::equivalent(point.toStdString(), sameFile.toStdString()));
                    QCOMPARE(bytes(symbolic), before.value(point));
                    QCOMPARE(bytes(sameFile), before.value(point));
#endif
                }
            }
        }
        const QUrl unrelated = QUrl::fromLocalFile(root.filePath(QStringLiteral("unrelated.h5")));
        QVERIFY2(saveAsConfirmed(session, unrelated, true, true), qPrintable(session.lastError()));
        edi_app::Session reopened(nullptr);
        QVERIFY2(reopened.openProject(unrelated), qPrintable(reopened.lastError()));
        QCOMPARE(reopened.project()->title(), QStringLiteral("The edit must stay available"));
    }

    // One Save as at a time: the next one, a Cancel or another project ends it, and its answer then does nothing.
    void anEndedSaveAsDoesNothing() {
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::string fixture = EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1";
        const QString source = root.filePath(QStringLiteral("source.zip")), target = root.filePath(QStringLiteral("target.zip"));
        for (const QString& place : {source, target}) edi::write_project_archive(fixture, place.toStdString());
        const auto before = edi::read_project_files(target.toStdString())->digests;
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source)), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        session.project()->setTitle(QStringLiteral("Mine"));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        const auto asked = [&](bool copy) {
            const int request = session.beginSaveAs(copy);
            // Named without its ending, so edi asks about the file.
            const QString asks = session.answerSaveAs(request, QUrl::fromLocalFile(root.filePath(QStringLiteral("target"))), true, QStringLiteral("zip"));
            return asks == target ? request : 0;
        };
        const auto ended = [&](int request) {
            return !session.saveAsCurrent(request) && !session.finishSaveAs(request) && !session.cancelSaveAs(request) &&
                   edi::read_project_files(target.toStdString())->digests == before;
        };
        QVERIFY(ended(0));  // a dialog that never opened
        const int first = asked(false), second = asked(true);
        QVERIFY(first > 0 && second > 0);
        QVERIFY(ended(first) && session.saveAsCurrent(second));
        QVERIFY(session.cancelSaveAs(second) && ended(second));
        const int direct = asked(false);  // one without a dialog, as the assistant's, ends it too
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("direct.zip"))), true, true), qPrintable(session.lastError()));
        QVERIFY(ended(direct));
        const int replaced = asked(true);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source)), qPrintable(session.lastError()));
        QVERIFY(ended(replaced));
    }

    // The ending edi adds to a typed name can name a file the system did not ask about: edi asks, once.
    void anAddedEndingIsAskedAbout() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("ReplaceProjectDialog.qml")));
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::string fixture = EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1";
        const QString source = root.filePath(QStringLiteral("source.zip")), target = root.filePath(QStringLiteral("target.zip"));
        for (const QString& place : {source, target}) edi::write_project_archive(fixture, place.toStdString());
        const auto bytes = [&] {
            QFile in(target);
            return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
        };
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(window && session);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY2(session->openProject(QUrl::fromLocalFile(source)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 60000);
        auto* chooser = window->findChild<QObject*>("project.saveZipChooser");
        auto* question = window->findChild<QObject*>("saveAs.replace");
        QVERIFY(chooser && question);
        // Named as the system's dialog returns it.
        const auto choose = [&](const QString& name) {
            chooser->setProperty("request", session->beginSaveAs(false));
            chooser->setProperty("selectedFile", QUrl::fromLocalFile(root.filePath(name)));
            return QMetaObject::invokeMethod(chooser, "accepted");
        };
        const auto location = [&] { return QFileInfo(session->projectLocation()).canonicalFilePath(); };
        const QByteArray before = bytes();
        for (const bool accepted : {false, true}) {
            QVERIFY(choose(QStringLiteral("target")));
            QTRY_VERIFY(question->property("opened").toBool());
            QCOMPARE(question->property("projectName").toString(), QStringLiteral("target.zip"));
            QCOMPARE(bytes(), before);
            QVERIFY(QMetaObject::invokeMethod(question, accepted ? "accept" : "reject"));
            QTRY_VERIFY(!question->property("visible").toBool());
            if (!accepted) QCOMPARE(bytes(), before);
        }
        QVERIFY(bytes() != before);
        QCOMPARE(location(), QFileInfo(target).canonicalFilePath());
        // A name the system asked about in full, and a name nothing has: no question.
        QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 60000);
        QVERIFY(choose(QStringLiteral("source.zip")));
        QVERIFY(!question->property("visible").toBool());
        QCOMPARE(location(), QFileInfo(source).canonicalFilePath());
        QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 60000);
        QVERIFY(choose(QStringLiteral("free")));
        QVERIFY(!question->property("visible").toBool());
        QCOMPARE(location(), QFileInfo(root.filePath(QStringLiteral("free.zip"))).canonicalFilePath());
    }

#if defined(Q_OS_UNIX)
    // An .h5 file that cannot be written, as on a full disk, is refused, and the app still ends without a crash.
    void aFailedH5WriteDoesNotCrashTheEnd() {
        const QByteArray folder = qgetenv("EDI_TEST_FAILED_H5");
        if (!folder.isEmpty()) {  // the process below: its write fails, then it ends as the app does
            const std::string place = folder.toStdString();
            std::signal(SIGXFSZ, SIG_IGN);
            rlimit usual{};
            QCOMPARE(getrlimit(RLIMIT_FSIZE, &usual), 0);
            rlimit small = usual;
            small.rlim_cur = 2000;
            QCOMPARE(setrlimit(RLIMIT_FSIZE, &small), 0);
            QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                     edi::nexus::write_project_h5(place + "/p", {"project.edi"}, place + "/a.h5"));
            QCOMPARE(setrlimit(RLIMIT_FSIZE, &usual), 0);
            return;
        }
        QTemporaryDir root;
        QVERIFY(QDir(root.path()).mkdir(QStringLiteral("p")));
        QFile file(root.filePath(QStringLiteral("p/project.edi")));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(QByteArray(20000, '#')) == 20000);
        file.close();
        QProcess app;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("EDI_TEST_FAILED_H5"), root.path());
        app.setProcessEnvironment(environment);
        app.setProcessChannelMode(QProcess::MergedChannels);
        app.start(QCoreApplication::applicationFilePath(), {QStringLiteral("aFailedH5WriteDoesNotCrashTheEnd")});
        QVERIFY(app.waitForFinished(60000));
        const QByteArray said = app.readAll();
        QVERIFY2(said.contains("Totals"), said.constData());
        QVERIFY2(app.exitStatus() == QProcess::NormalExit && app.exitCode() == 0, said.constData());
    }

    // A project saved under a new name takes the permissions of the project it was copied from (ADR-0137).
    void aCopyTakesTheAccessOfItsProject_data() {
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("to");
        QTest::addColumn<int>("own");
        QTest::addColumn<int>("mask");
        QTest::addColumn<bool>("copy");
        QTest::addColumn<int>("expected");
        const QString folder = QStringLiteral("folder");
        const QString zip = QStringLiteral("zip");
        for (const bool copy : {false, true}) {
            const char* way = copy ? "copy" : "move";
            QTest::addRow("private, %s", way) << folder << folder << 0700 << 0022 << copy << 0700;
            QTest::addRow("open to a group, %s", way) << folder << folder << 0750 << 0022 << copy << 0750;
            QTest::addRow("private to .zip, %s", way) << folder << zip << 0700 << 0022 << copy << 0600;
        }
        QTest::addRow("open to all") << folder << folder << 0755 << 0022 << false << 0755;
        QTest::addRow("no more than the mask allows") << folder << folder << 0775 << 0077 << false << 0700;
        QTest::addRow("private and protected") << folder << folder << 0500 << 0022 << false << 0700;
        QTest::addRow("an open example, protected") << folder << folder << 0555 << 0022 << false << 0755;
        QTest::addRow("untitled") << QStringLiteral("untitled") << folder << 0 << 0022 << false << 0755;
        QTest::addRow("an archive") << zip << folder << 0600 << 0022 << false << 0755;
        QTest::addRow("private to .h5") << folder << QStringLiteral("h5") << 0700 << 0022 << false << 0600;
        QTest::addRow("open to a group to .zip") << folder << zip << 0750 << 0022 << false << 0640;
        QTest::addRow("open to all to .zip") << folder << zip << 0755 << 0022 << false << 0644;
        QTest::addRow("untitled to .zip") << QStringLiteral("untitled") << zip << 0 << 0022 << false << 0644;
        QTest::addRow("a private archive to .zip") << zip << zip << 0600 << 0022 << false << 0600;
    }
    void aCopyTakesTheAccessOfItsProject() {
        QFETCH(QString, from);
        QFETCH(QString, to);
        QFETCH(int, own);
        QFETCH(int, mask);
        QFETCH(bool, copy);
        QFETCH(int, expected);
        const mode_t usual = ::umask(static_cast<mode_t>(mask));
        const auto again = qScopeGuard([usual] { ::umask(usual); });
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir places(QFileInfo(root.path()).canonicalFilePath());
        const QString source = places.filePath(QStringLiteral("source"));
        const QDir fixture(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1"));
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi", "analysis/analysis.edi"}) {
            const QString file = QDir(source).filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
            QVERIFY(QFile::copy(fixture.filePath(QString::fromUtf8(relative)), file));
        }
        QString opened = source;
        if (from == QLatin1String("zip")) {
            opened = places.filePath(QStringLiteral("source.zip"));
            edi::write_project_archive(source.toStdString(), opened.toStdString());
        }
        if (from != QLatin1String("untitled"))
            QCOMPARE(::chmod(QFile::encodeName(opened).constData(), static_cast<mode_t>(own)), 0);
        // Writable again at the end, so that the test's folder can be removed.
        const auto open_up = qScopeGuard([&source] { ::chmod(QFile::encodeName(source).constData(), 0700); });

        edi_app::Session session(nullptr);
        if (from == QLatin1String("untitled")) {
            QVERIFY(session.startUntitledProject());
        } else {
            QVERIFY2(session.openProject(QUrl::fromLocalFile(opened)), qPrintable(session.lastError()));
        }
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        const auto mode = [](const QString& path) {
            struct stat entry{};
            return ::stat(QFile::encodeName(path).constData(), &entry) == 0 ? static_cast<int>(entry.st_mode & 07777) : -1;
        };
        const bool archive = to != QLatin1String("folder");
        const QString target = places.filePath(QStringLiteral("target") + (archive ? '.' + to : QString()));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(target), archive, copy), qPrintable(session.lastError()));
        QCOMPARE(mode(target), expected);
        if (from != QLatin1String("untitled")) QCOMPARE(mode(opened), own);
        // Saved again, an archive keeps the permissions it has by then.
        if (!archive || copy) return;
        QCOMPARE(::chmod(QFile::encodeName(target).constData(), 0660), 0);
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        session.project()->setTitle(QStringLiteral("Title 4711 set before saving"));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QCOMPARE(mode(target), 0660);
    }
#endif
#if defined(EDI_REFUSES_EXCLUSIVE_RENAME)
    // The same saves where the system refuses a rename that replaces nothing, as a network share does.
    void saveAsNeverReplacesWithoutAnExclusiveRename() {
        if (qEnvironmentVariableIsSet(kNoExclusiveRename)) QSKIP("this is that process");
        QProcess process;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QString::fromLatin1(kNoExclusiveRename), QStringLiteral("1"));
        process.setProcessEnvironment(environment);
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("saveAsNeverReplaces")});
        QVERIFY(process.waitForFinished(240000));
        QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, process.readAll().constData());
    }
#endif

    // The time shown is the wait from Start until the results arrive; the results' Fitting time is the solver's own.
    void fitShowsTheWaitAndResultsTheSolverTime() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1"));
        const QDir destination(root.path());
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi", "analysis/analysis.edi"}) {
            QFile input(source.filePath(QString::fromUtf8(relative)));
            QVERIFY(input.open(QIODevice::ReadOnly));
            QByteArray text = input.readAll();
            if (QString::fromUtf8(relative) == "analysis/analysis.edi")
                text = "_edi.schema_version 3\n_fitting_mode.type single\n_minimizer.max_iterations 3\n";
            const auto target = destination.filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QFile output(target);
            QVERIFY(output.open(QIODevice::WriteOnly));
            QCOMPARE(output.write(text), text.size());
        }
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 15000);
        auto* fit = session->project()->fit();
        QVERIFY2(fit->available(), qPrintable(fit->unavailableReason()));
        QList<double> runningTimes;
        connect(fit, &edi_app::FitViewModel::elapsedChanged, this, [&] {
            if (!fit->running()) return;
            QString text = fit->elapsed();
            text.chop(1);
            bool ok = false;
            const double value = text.toDouble(&ok);
            if (ok) runningTimes.append(value);
        });
        QSignalSpy done(fit, &edi_app::FitViewModel::finished);
        fit->start();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 15000);
        QVERIFY(!runningTimes.isEmpty());
        const auto& result = session->project()->project().fit_result;
        const QString duration = QString::fromStdString(edi::duration_text(result.fitting_time));
        QCOMPARE(fit->results()->text(1, "value"), duration + " s");
        QString shown = fit->elapsed();
        QVERIFY(shown.endsWith(QLatin1Char('s')));
        shown.chop(1);
        bool ok = false;
        const double waited = shown.toDouble(&ok);
        QVERIFY(ok);
        QVERIFY2(waited >= duration.toDouble(), qPrintable(QStringLiteral("%1 s shown, %2 s solving").arg(waited).arg(duration)));
        for (const double time : runningTimes) QVERIFY(time <= waited);
    }
    void nativeScanCompletesAfterResultsArePublished() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential"));
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi",
                                     "experiments/scan/01.xy", "experiments/scan/02.xy", "analysis/analysis.edi"}) {
            const auto target = root.filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(source.filePath(QString::fromUtf8(relative)), target));
        }
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 10000);
        auto* fit = project->fit();
        fit->setPatternUpdates(3);
        QVERIFY2(fit->available(), qPrintable(fit->unavailableReason()));
        QSignalSpy finished(fit, &edi_app::FitViewModel::scanFinished);
        QSignalSpy automatic(fit, &edi_app::FitViewModel::automaticResultsRequested);
        QSignalSpy refused(fit, &edi_app::FitViewModel::refused);
        int completions = 0;
        fit->startNative([&](const edi::FitReport& report, bool presented) {
            ++completions;
            QVERIFY(report.scan);
            QVERIFY(report.adopted());
            QVERIFY2(presented, qPrintable(project->lastError()));
            QCOMPARE(finished.count(), 1);
            QVERIFY(!fit->running());
            QCOMPARE(fit->scanCounts().files, 2);
            QCOMPARE(fit->scanCounts().fitted, 2);
        });
        QVERIFY2(fit->nativeRunning(), refused.isEmpty() ? "The scan did not start" : qPrintable(refused.first().first().toString()));
        QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 15000);
        QCOMPARE(automatic.count(), 0);
        QVERIFY(QFileInfo(root.filePath("analysis/results.csv")).size() > 0);
    }

#if defined(Q_OS_UNIX)
    // The patterns of a private scan are saved in a folder as private as its project (ADR-0137).
    void savedPatternsTakeTheAccessOfTheProject() {
        QTemporaryDir root;
        QTemporaryDir place;
        QVERIFY(root.isValid() && place.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential"));
        const QDir folder(root.filePath(QStringLiteral("project")));
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi",
                                     "experiments/scan/01.xy", "experiments/scan/02.xy", "analysis/analysis.edi"}) {
            const auto target = folder.filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(source.filePath(QString::fromUtf8(relative)), target));
        }
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(folder.path())), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 10000);
        int completions = 0;
        project->fit()->startNative([&](const edi::FitReport&, bool) { ++completions; });
        QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 15000);
        // Set after the fit: a save of the project may give its folder the usual permissions.
        QCOMPARE(::chmod(QFile::encodeName(folder.path()).constData(), 0700), 0);
        QSignalSpy saved(project->patternExport(), &edi_app::PatternExport::saved);
        QSignalSpy failed(project->patternExport(), &edi_app::PatternExport::failed);
        project->patternExport()->saveAll(QUrl::fromLocalFile(place.path()));
        QTRY_VERIFY_WITH_TIMEOUT(saved.count() + failed.count() == 1, 15000);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));
        const QStringList made = QDir(place.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(made.size(), 1);
        struct stat entry{};
        QCOMPARE(::stat(QFile::encodeName(place.filePath(made.first())).constData(), &entry), 0);
        QCOMPARE(static_cast<int>(entry.st_mode & 07777), 0700);
    }
#endif

    // A scan fitted first as one dataset, then as a scan: the save's second write updates the run record's template
    // digest, and Save As still lands (lesson 6.5 stopped here: the copy was refused as changed while saving).
    void saveAsLandsAfterASingleFitThenAScan() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_latp_scan-4f/project"));
        const QString folder = root.filePath(QStringLiteral("project"));
        for (const auto& relative : {"project.edi", "structures/alpo4_c2221.edi", "structures/alpo4_p63mc.edi",
                                     "structures/latp.edi", "experiments/bm01.edi", "experiments/bm01_scan/latp_288.dat",
                                     "experiments/bm01_scan/latp_296.dat", "experiments/bm01_scan/latp_304.dat",
                                     "experiments/bm01_scan/latp_312.dat", "analysis/analysis.edi"}) {
            const auto target = QDir(folder).filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(source.filePath(QString::fromUtf8(relative)), target));
        }
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        auto* fit = project->fit();
        QVERIFY2(fit->available(), qPrintable(fit->unavailableReason()));
        const auto runAs = [&](const QString& mode) {
            project->analysis()->setFittingMode(mode);
            QCOMPARE(project->analysis()->fittingMode(), mode);
            QSignalSpy ended(fit, mode == QLatin1String("single") ? &edi_app::FitViewModel::finished
                                                                   : &edi_app::FitViewModel::scanFinished);
            fit->start();
            QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 1, 300000);
            QTRY_VERIFY_WITH_TIMEOUT(project->saveRefusal().isEmpty(), 20000);
        };
        runAs(QStringLiteral("single"));
        if (QTest::currentTestFailed()) return;
        runAs(QStringLiteral("sequential"));
        if (QTest::currentTestFailed()) return;
        QVERIFY(QFileInfo::exists(QDir(folder).filePath("analysis/scan-run.json")));
        const QString saved = root.filePath(QStringLiteral("latp_scan"));
        QVERIFY2(session->saveProjectAs(QUrl::fromLocalFile(saved), false, false), qPrintable(session->lastError()));
        QCOMPARE(QFileInfo(session->projectLocation()).canonicalFilePath(), QFileInfo(saved).canonicalFilePath());
        QVERIFY(QFileInfo::exists(QDir(saved).filePath("analysis/scan-run.json")));
    }

    // A magnetic structure keeps its view settings in its own file and the project record has none, as in projects
    // made before the view moved to the record (#242): every save writes them into the record, which is not a change
    // made while saving. Windows line endings in the entity files and apostrophes in the folder name, as reported.
    void projectWithoutAViewRecordSavesEveryWay() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project"));
        const QString folder = root.filePath(QStringLiteral("P6_3c'm'_example"));
        for (const auto& relative : {"structures/cosio.edi", "experiments/d20.edi", "analysis/analysis.edi"}) {
            QFile in(source.filePath(QString::fromUtf8(relative)));
            QVERIFY(in.open(QIODevice::ReadOnly));
            QByteArray text = in.readAll().replace("\r\n", "\n").replace("\n", "\r\n");
            QVERIFY(text.contains("_structure_view.") || QByteArray(relative) != "structures/cosio.edi");
            const QString target = QDir(folder).filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QFile out(target);
            QVERIFY(out.open(QIODevice::WriteOnly) && out.write(text) == text.size());
        }
        const auto write = [&](const char* relative, const QByteArray& text) {
            const QString target = QDir(folder).filePath(QString::fromUtf8(relative));
            QDir().mkpath(QFileInfo(target).absolutePath());
            QFile out(target);
            return out.open(QIODevice::WriteOnly) && out.write(text) == text.size();
        };
        QVERIFY(write("project.edi", "_metadata.name             example\n"
                                     "_metadata.title            \"Untitled Project\"\n"
                                     "_metadata.description      ?\n"
                                     "_metadata.created          \"1 Dec 2026 10:00:00\"\n"
                                     "_metadata.last_modified    \"1 Dec 2026 10:30:00\"\n"
                                     "_metadata.timestamp        ?\n\n"
                                     "_su_format.rule iucr_99\n\n"
                                     "_edi.schema_version 3\n"
                                     "_report.html_offline false\n"));
        QVERIFY(write("reports/report.edi", "_edi.schema_version 3\n"));
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QVERIFY2(session->save(), qPrintable(session->lastError()));
        QVERIFY2(session->saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("as folder"))), false, false),
                 qPrintable(session->lastError()));
        QVERIFY2(session->saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("as.zip"))), true, false),
                 qPrintable(session->lastError()));
        QVERIFY2(session->saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("a copy"))), false, true),
                 qPrintable(session->lastError()));
        QVERIFY(QFileInfo(root.filePath(QStringLiteral("as.zip"))).size() > 0);
        QVERIFY(QFileInfo::exists(QDir(root.filePath(QStringLiteral("a copy"))).filePath("project.edi")));
    }

    void zipSaveLeavesOnlyTheZip() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project"));
        const QString folder = root.filePath(QStringLiteral("project"));
        for (const auto& relative : {"project.edi", "structures/cosio.edi", "experiments/d20.edi", "analysis/analysis.edi"}) {
            const QString target = QDir(folder).filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(source.filePath(QString::fromUtf8(relative)), target));
        }
        const QDir out(root.filePath(QStringLiteral("out")));
        QVERIFY(QDir().mkpath(out.path()));
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QVERIFY2(session->saveProjectAs(QUrl::fromLocalFile(out.filePath(QStringLiteral("as.zip"))), true, false),
                 qPrintable(session->lastError()));
        // The project works on from a folder of its own elsewhere, as an opened zip does: the user's folder holds the zip.
        const auto beside = [&out] { return out.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden); };
        QCOMPARE(beside(), QStringList{QStringLiteral("as.zip")});
        QVERIFY2(session->save(), qPrintable(session->lastError()));
        QCOMPARE(beside(), QStringList{QStringLiteral("as.zip")});
        session->closeProject();
        QCoreApplication::processEvents();
        QCOMPARE(beside(), QStringList{QStringLiteral("as.zip")});
    }

    // ADR-0017 §21: plain decimals unless the power of ten is strictly shorter, lengths counted by hand; below 0.0001 always
    // with it, from there to 1 never, and no zeros at the end of a number without an s.u.
    void numbersTakeTheirShorterForm_data() {
        QTest::addColumn<double>("value");
        QTest::addColumn<QString>("number");
        QTest::addColumn<QString>("su");
        QTest::addColumn<QString>("shown");
        QTest::addColumn<QString>("shownSu");
        QTest::newRow("tof linear") << 4677.88 << "4677.88" << "0.56" << "4677.88" << "0.56";
        QTest::newRow("no su") << 4677.88 << "4677.88" << "" << "4680" << "";
        QTest::newRow("ten thousand") << 10000.0 << "10000" << "" << "10000" << "";
        QTest::newRow("small without zeros") << 0.00056 << "0.00056" << "" << "0.00056" << "";
        QTest::newRow("smallest plain") << -0.0001 << "-0.0001" << "" << "-0.0001" << "";
        QTest::newRow("largest with a power") << -0.00009 << "-0.00009" << "" << "-9×10⁻⁵" << "";
        QTest::newRow("rounded up to plain") << 0.00009996 << "0.00009996" << "" << "0.0001" << "";
        QTest::newRow("three digits") << 0.00048731 << "0.00048731" << "" << "0.000487" << "";
        QTest::newRow("decimals without zeros") << 1.5 << "1.50000" << "" << "1.5" << "";
        QTest::newRow("small power without zeros") << 5e-7 << "0.0000005" << "" << "5×10⁻⁷" << "";
        QTest::newRow("round number stays plain") << 100000.0 << "100000" << "" << "100000" << "";
        QTest::newRow("zeros of the su") << 0.05 << "0.0500" << "0.0012" << "0.0500" << "0.0012";
        QTest::newRow("large tie") << 12500000.0 << "12500000" << "" << "12500000" << "";
        QTest::newRow("shorter") << 125000000.0 << "125000000" << "" << "1.25×10⁸" << "";
        QTest::newRow("negative") << -1.87e-10 << "-0.000000000187" << "" << "-1.87×10⁻¹⁰" << "";
        QTest::newRow("small pair") << 3.7e-6 << "0.000003700" << "0.000000008" << "3.700×10⁻⁶" << "8×10⁻⁹";
        QTest::newRow("su alone shorter") << 3.89086 << "3.89086" << "0.00002" << "3.89086" << "2×10⁻⁵";
        QTest::newRow("su below the limit") << 3.890864 << "3.890864" << "0.000018" << "3.890864" << "1.8×10⁻⁵";
        QTest::newRow("whole pair") << 22900000.0 << "22900000" << "100000" << "22900000" << "100000";
        QTest::newRow("su ending in zero") << 156.0 << "156" << "80" << "156" << "80";
        QTest::newRow("large su ending in zero") << 156000000.0 << "156000000" << "80000000" << "1.56×10⁸" << "8.0×10⁷";
        QTest::newRow("zero") << 0.0 << "0.00000" << "0.00018" << "0.00000" << "0.00018";
    }
    void numbersTakeTheirShorterForm() {
        QFETCH(double, value);
        QFETCH(QString, number);
        QFETCH(QString, su);
        QFETCH(QString, shown);
        QFETCH(QString, shownSu);
        if (su.isEmpty()) {
            QCOMPARE(QString::fromStdString(edi::table_number(value, number.toStdString(), true)), shown);
            return;
        }
        const auto [text, suText] = edi::table_value_su(value, number.toStdString(), su.toStdString(), true);
        QCOMPARE(QString::fromStdString(text), shown);
        QCOMPARE(QString::fromStdString(suText), shownSu);
    }
    // A statistic keeps the zeros of its precision, with and without a power of ten.
    void smallStatisticsKeepTheirZeros() {
        const auto shown = [](const char* uid, double value) { return QString::fromStdString(edi::shown_text(uid, value)); };
        QCOMPARE(shown("fit_result.reduced_chi_square", 0.00012), QStringLiteral("0.000120"));
        QCOMPARE(shown("fit_result.reduced_chi_square", 0.000012), QStringLiteral("1.20×10⁻⁵"));
        QCOMPARE(QString::fromStdString(edi::statistic_text("fit_result.reduced_chi_square", 0.00012)), QStringLiteral("0.000120"));
        QCOMPARE(QString::fromStdString(edi::table_number(0.00012, "0.00", true, true)), QStringLiteral("0.000120"));
        QCOMPARE(QString::fromStdString(edi::table_number(0.00012, "0.00012", true)), QStringLiteral("0.00012"));
    }
    void aNumberAtRestIsWrittenFromItsValue_data() {
        QTest::addColumn<QString>("token");
        QTest::addColumn<QString>("resting");
        QTest::addColumn<QString>("item");
        QTest::addColumn<QString>("edited");
        QTest::newRow("a power of ten") << "1e-4" << "0.0001" << "0.0001" << "0.0001";
        QTest::newRow("zeros at the end") << "0.000120" << "0.00012" << "0.00012" << "0.00012";
        QTest::newRow("an s.u. as a decimal") << "0.000003700(0.00000000809)" << "3.7000(81)×10⁻⁶" << "" << "";
        QTest::newRow("an s.u. of the last digits") << "0.00000012367(67)" << "1.2367(67)×10⁻⁷" << "" << "";
        QTest::newRow("a rounded value with its zeros") << "2.500(10)" << "2.500(10)" << "" << "";
        QTest::newRow("a small number") << "0.0000012345678" << "1.2345678×10⁻⁶" << "1.23457×10⁻⁶" << "0.0000012345678";
        QTest::newRow("every digit") << "40126.4375" << "40126.4375" << "40126.4" << "40126.4375";
        QTest::newRow("a round number") << "-100000" << "-100000" << "-100000" << "-100000";
        QTest::newRow("a large number") << "125000000" << "1.25×10⁸" << "1.25×10⁸" << "125000000";
        QTest::newRow("zero") << "0.0" << "0" << "0" << "0";
        QTest::newRow("a name") << "Fe1" << "Fe1" << "" << "";
    }
    // Every place that shows a number while it is not edited, whatever the file wrote.
    void aNumberAtRestIsWrittenFromItsValue() {
        QFETCH(const QString, token);
        QFETCH(const QString, resting);
        QFETCH(const QString, item);
        QFETCH(const QString, edited);
        const auto read = edi::parameter_text_value(token.toStdString());
        QCOMPARE(read.has_value(), token != u"Fe1");
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadData(QStringLiteral(R"(
import QtQuick
import edi.app
Window {
    width: 1500; height: 200; visible: true
    property string token
    property var number: ""
    Row {
        width: 1500; height: 40
        TextCell { objectName: "parameter"; width: 300; value: token; parameterValue: true; accepts: "number" }
        TextCell { objectName: "limit"; width: 300; value: token; numberCell: true }
        ValueField { objectName: "typed"; width: 300; accepts: "number"; fieldValue: number }
        ValueField { objectName: "typedText"; width: 300; accepts: "number"; fieldValue: token }
        ValueField { objectName: "typedItem"; width: 300; accepts: "number"; uid: "minimizer.chi_square_tolerance"; fieldValue: number }
    }
})").toUtf8());
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        window->setProperty("token", token);
        const auto named = [&](const char* name) { return window->findChild<QQuickItem*>(QLatin1String(name)); };
        const auto focus = [&](QQuickItem* one, bool on) {
            on ? one->forceActiveFocus(Qt::MouseFocusReason) : one->setFocus(false);
            QTRY_COMPARE(one->hasActiveFocus(), on);
        };
        for (const char* name : {"parameter", "limit"}) {
            QTRY_COMPARE(named(name)->property("shown").toString(), resting);
            focus(named(name), true);
            QTRY_COMPARE(named(name)->property("shown").toString(), token);
            focus(named(name), false);
            QTRY_COMPARE(named(name)->property("shown").toString(), resting);
            QCOMPARE(named(name)->property("fullText").toString(), token);
        }
        QTRY_COMPARE(named("typedText")->property("text").toString(), resting);
        if (!read) return;
        // A field of the page and a typed field have the number, not its text.
        const QString alone = QString(resting).remove(QRegularExpression(QStringLiteral(R"(\(\d+\))")));
        QJSValue numberText = engine.singletonInstance<QJSValue>("edi.app", "NumberText");
        QCOMPARE(numberText.property("resting").callWithInstance(numberText, {read->first, read->second}).toString(), alone);
        if (read->second > 0) return;
        QVERIFY(window->setProperty("number", read->first));
        for (const char* name : {"typed", "typedItem"}) {
            // An item's number shows the six digits of its file form.
            const QString atRest = name == std::string_view("typed") ? resting : item;
            QTRY_COMPARE(named(name)->property("text").toString(), atRest);
            QSignalSpy committed(named(name), SIGNAL(committed(QString)));
            focus(named(name), true);
            QTRY_COMPARE(named(name)->property("text").toString(), edited);
            focus(named(name), false);
            QTRY_COMPARE(named(name)->property("text").toString(), atRest);
            QCOMPARE(committed.count(), 0);
        }
    }
    // Editing, copying and hovering start from every digit of a number, though it shows six.
    void aNumberIsEditedAndCopiedWhole() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadData(R"(
import QtQuick
import edi.app
Window {
    width: 1500; height: 200; visible: true
    property real number: 0.0000012345678
    Row {
        width: 1500; height: 40
        ValueField { objectName: "field"; width: 300; accepts: "number"; uid: "minimizer.chi_square_tolerance"; fieldValue: number }
        TextCell { objectName: "cell"; width: 300; accepts: "number"; uid: "background.position"; whole: true; value: number }
        TextCell { objectName: "limit"; width: 300; numberCell: true; uid: "excluded_region.start"; whole: true; value: number }
        ValueField { objectName: "range"; width: 300; editable: false; accepts: "number"; uid: "data_range.two_theta_min"; fieldValue: number }
        TextCell { objectName: "locked"; width: 300; locked: true; accepts: "number"; uid: "background.position"; value: number }
    }
})");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        const struct { double number; const char* whole; } rows[] = {
            {0.0000012345678, "0.0000012345678"}, {0.000001, "0.000001"}, {40126.4375123, "40126.4375123"}};
        for (const auto& row : rows) {
            QVERIFY(window->setProperty("number", row.number));
            const QString whole = QString::fromLatin1(row.whole);
            for (const char* name : {"field", "cell", "limit", "range", "locked"}) {
                auto* const item = window->findChild<QQuickItem*>(QLatin1String(name));
                const bool editable = name != std::string_view("range") && name != std::string_view("locked");
                item->forceActiveFocus(Qt::MouseFocusReason);
                QTRY_VERIFY(item->hasActiveFocus());
                if (editable) QTRY_COMPARE(item->property("text").toString(), whole);
                QGuiApplication::clipboard()->clear();
                QVERIFY(QMetaObject::invokeMethod(item, "selectAll"));
                QTest::keySequence(window, QKeySequence::Copy);
                QTRY_VERIFY2(QGuiApplication::clipboard()->text() == whole, qPrintable(QLatin1String(name) + QLatin1Char(' ') + QGuiApplication::clipboard()->text()));
                if (item->property("numeric").toBool()) QCOMPARE(item->property("fullText").toString(), whole);
            }
        }
    }
    // A read-only number shown with fewer digits than it has is whole on hover, its help with it; one that is typed into
    // shows its digits on a click, and its help alone on hover.
    void aRoundedNumberIsWholeOnHover() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadData(R"(
import QtQuick
import QtQuick.Controls
import edi.app
Window {
    width: 1500; height: 300; visible: true
    property real number: 0
    Row {
        y: 100; width: 1500; height: 40; spacing: 20
        ValueField { objectName: "item"; width: 250; accepts: "number"; uid: "minimizer.chi_square_tolerance"; fieldValue: number }
        ValueField { objectName: "range"; width: 250; editable: false; accepts: "number"; uid: "data_range.two_theta_min"; fieldValue: number }
        ValueField { objectName: "field"; width: 250; accepts: "number"; fieldValue: number }
        TextCell { objectName: "cell"; width: 250; accepts: "number"; uid: "background.intensity"; value: number }
        TextCell { objectName: "locked"; width: 250; locked: true; accepts: "number"; uid: "background.intensity"; value: number }
    }
})");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        const struct { double number; const char* whole; bool rounded; } rows[] = {
            {0.0000012345678, "0.0000012345678", true}, {40126.4375123, "40126.4375123", true}, {0.000001, "0.000001", false}, {2.5, "2.5", false}};
        for (const auto& row : rows) {
            QVERIFY(window->setProperty("number", row.number));
            const QString whole = QString::fromLatin1(row.whole);
            for (const char* name : {"item", "range", "field", "cell", "locked"}) {
                auto* const item = window->findChild<QQuickItem*>(QLatin1String(name));
                const bool read_only = name == std::string_view("range") || name == std::string_view("locked");
                QTest::mouseMove(window, QPoint(5, 5));
                QTest::mouseMove(window, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
                // The text of every popup shown now.
                const auto popups = [&] {
                    QStringList texts;
                    for (auto* const popup : window->findChildren<QObject*>())
                        if (popup->inherits("QQuickToolTip") && popup->property("visible").toBool()) texts << popup->property("text").toString();
                    return texts;
                };
                const auto told = [&] { return popups().join(u'|'); };
                if (row.rounded && read_only) {
                    QTRY_VERIFY2(told().contains(whole), qPrintable(QLatin1String(name) + u' ' + told() + u' ' + item->property("text").toString()));
                    if (name == std::string_view("range")) QVERIFY2(told().size() > whole.size() + 10, qPrintable(told()));
                } else {
                    QTest::qWait(700);
                    QVERIFY2(!told().contains(whole), qPrintable(QLatin1String(name) + u' ' + told()));
                }
            }
        }
    }
    // The same digits where the computer writes a decimal comma.
    void numbersReadTheSameWithADecimalComma() {
        const std::string before = std::setlocale(LC_NUMERIC, nullptr);
        const QByteArray folders = qgetenv("LOCPATH");
        const bool had_folders = qEnvironmentVariableIsSet("LOCPATH");
        const auto back = qScopeGuard([&] {
            if (had_folders) qputenv("LOCPATH", folders);
            else qunsetenv("LOCPATH");
            std::setlocale(LC_NUMERIC, before.c_str());
        });
        const auto comma = [](const char* name) {
            return std::setlocale(LC_NUMERIC, name) != nullptr && std::string(std::localeconv()->decimal_point) == ",";
        };
        const char* const names[] = {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "de-DE", "fr_FR.UTF-8", "da_DK.UTF-8"};
        if (!std::any_of(std::begin(names), std::end(names), comma)) {
#if defined(__linux__)
            // A Linux computer may have English alone, so the case makes a locale that writes a comma.
            const QTemporaryDir made;
            QVERIFY(made.isValid());
            QFile source(made.filePath(QStringLiteral("source")));
            QVERIFY(source.open(QIODevice::WriteOnly));
            source.write("comment_char %\nescape_char /\nLC_NUMERIC\ndecimal_point \"<U002C>\"\nthousands_sep \"\"\ngrouping -1\nEND LC_NUMERIC\n");
            source.close();
            QProcess compiler;  // it warns of the parts the source leaves out
            compiler.start(QStringLiteral("localedef"), {QStringLiteral("-c"), QStringLiteral("-i"), source.fileName(), QStringLiteral("-f"),
                                                         QStringLiteral("UTF-8"), made.filePath(QStringLiteral("comma"))});
            QVERIFY2(compiler.waitForFinished(), qPrintable(compiler.errorString()));
            const QByteArray told = compiler.readAllStandardError();
            qputenv("LOCPATH", QFile::encodeName(made.path()));
            QVERIFY2(comma("comma"), told.constData());
#else
            QSKIP("no locale with a decimal comma on this computer");
#endif
        }
        QCOMPARE(edi::typed_number_text("1.5"), std::string("1.5"));
        const auto typed = [](const char* text) {
            const std::string plain = edi::typed_number_text(text);
            return QByteArray(plain.c_str()).toDouble();
        };
        QCOMPARE(typed("1.5"), 1.5);
        QCOMPARE(typed("1×10⁻⁶"), 1e-6);
        QCOMPARE(typed("6.52(84)×10⁻⁹"), 6.52e-9);
        QCOMPARE(edi::table_text(1.865e-10, "0.0000000001865(15)", true), std::string("1.865(15)×10⁻¹⁰"));
        QCOMPARE(edi::table_text(99999.96, "99999.96(12)", true), std::string("99999.96(12)"));
    }
    void aNumberFromAReportIsTyped_data() {
        QTest::addColumn<QString>("pasted");
        QTest::addColumn<double>("value");
        QTest::newRow("a power of ten") << "1×10⁻⁶" << 1e-6;
        QTest::newRow("with its s.u.") << "6.52(84)×10⁻⁹" << 6.52e-9;
        QTest::newRow("a decimal s.u.") << "2.5(1.2)×10²" << 250.;
        QTest::newRow("a minus sign") << "−1.25×10⁸" << -1.25e8;
        QTest::newRow("spaces") << " 1.5 × 10⁻¹² " << 1.5e-12;
        QTest::newRow("a point and a caret") << "3·10^-4" << 3e-4;
        QTest::newRow("a letter and a plus") << "2 x 10⁺³" << 2000.;
        QTest::newRow("two digits above the line") << "4·10⁻¹⁰" << 4e-10;
        QTest::newRow("a plain number") << "0.0000012345678" << 0.0000012345678;
        for (const char* text : {"2²", "10²", "1x106", "1×106", "1×10", "×10⁻⁶", "1×10⁻", "1×10^", "1×10⁻^6", "1×10⁶6", "1,5×10⁻⁶", "1×10⁻⁶ 2", "6.52(84×10⁻⁹", "1⁻×10⁶"})
            QTest::newRow(text) << text << std::numeric_limits<double>::quiet_NaN();
    }
    // A number copied from a report or a paper is read by every input of a number.
    void aNumberFromAReportIsTyped() {
        QFETCH(const QString, pasted);
        QFETCH(const double, value);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project"))));
        QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 30000);
        engine.loadData(R"(
import QtQuick
import edi.app
Window {
    width: 1500; height: 200; visible: true
    property ParameterItem chosen: Session.project.parameterNamed("hrpt.instrument.calib_twotheta_offset")
    property var taken: ({})
    Row {
        width: 1500; height: 40
        ValueField { objectName: "field"; width: 300; accepts: "number"; fieldValue: 7; onCommitted: text => taken = { field: Number(text) } }
        TextCell { objectName: "cell"; width: 300; accepts: "number"; value: 7; onCommitted: text => taken = { cell: Number(text) } }
        TextCell { objectName: "limit"; width: 300; accepts: "number"; numberCell: true; value: 7; onCommitted: text => taken = { limit: Number(text) } }
        ParameterField { objectName: "parameter"; width: 300; opensPopup: false; item: chosen }
    }
})");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        auto* const parameter = window->property("chosen").value<edi_app::ParameterItem*>();
        QVERIFY(parameter);
        for (const char* name : {"field", "cell", "limit", "parameter"}) {
            auto* const item = window->findChild<QQuickItem*>(QLatin1String(name));
            const double before = parameter->value();
            item->forceActiveFocus(Qt::MouseFocusReason);
            QTRY_VERIFY(item->hasActiveFocus());
            QGuiApplication::clipboard()->setText(pasted);
            QVERIFY(QMetaObject::invokeMethod(item, "selectAll"));
            QTest::keySequence(window, QKeySequence::Paste);
            QTRY_COMPARE(item->property("text").toString(), pasted);
            QTest::keyClick(window, Qt::Key_Return);
            const bool of_parameter = name == std::string_view("parameter");
            const auto taken = [&] {
                return of_parameter ? parameter->value() : window->property("taken").value<QJSValue>().property(QLatin1String(name)).toNumber();
            };
            if (std::isnan(value)) {
                QTRY_VERIFY(!item->property("refusal").toString().isEmpty());
                if (of_parameter) QCOMPARE(parameter->value(), before);
                else QVERIFY(std::isnan(taken()));
            } else {
                QTRY_VERIFY2(taken() == value, qPrintable(QLatin1String(name) + QLatin1Char(' ') + QString::number(taken(), 'g', 17) + QLatin1Char(' ') + item->property("refusal").toString()));
                QVERIFY2(item->property("refusal").toString().isEmpty(), qPrintable(item->property("refusal").toString()));
            }
        }
    }
    // An input keeps up to six digits where a table has three; a round number reads alike in both.
    void anInputKeepsSixDigits() {
        const auto input = [](double value) { return QString::fromStdString(edi::input_number(value)); };
        QCOMPARE(input(2401), QStringLiteral("2401"));
        QCOMPARE(input(-2401), QStringLiteral("-2401"));
        QCOMPARE(input(1000), QStringLiteral("1000"));
        QCOMPARE(input(22580.5), QStringLiteral("22580.5"));
        QCOMPARE(input(22580.57), QStringLiteral("22580.6"));
        QCOMPARE(input(100000), QStringLiteral("100000"));
        QCOMPARE(input(1.25e8), QStringLiteral("1.25×10⁸"));
        QCOMPARE(input(0.00012345), QStringLiteral("0.00012345"));
        QCOMPARE(input(0.00000123456789), QStringLiteral("1.23457×10⁻⁶"));
        for (const double value : {0.0001, 0.00056, 4680.0, 10000.0, 100000.0, 1.25e7, 1.25e8, 8.4e-6})
            QCOMPARE(input(value), QString::fromStdString(edi::table_number(value, {}, true)));
    }
    void axisTicksAndBracketsTakeTheirShorterForm() {
        const auto labels = [](const std::vector<double>& ticks) {
            QStringList out;
            const auto format = edi_app::axis_labels(ticks);
            for (const double tick : ticks) out << edi_app::axis_label(tick, format);
            return out.join(u' ');
        };
        QCOMPARE(labels({0, 500, 1000, 1500}), QStringLiteral("0 500 1000 1500"));
        QCOMPARE(labels({10000, 20000}), QStringLiteral("10000 20000"));
        QCOMPARE(labels({0, 25000, 50000, 75000, 100000}), QStringLiteral("0 25000 50000 75000 100000"));
        QCOMPARE(labels({0, 1e6, 2e6}), QStringLiteral("0 1×10⁶ 2×10⁶"));
        QCOMPARE(labels({100, 1e8}), QStringLiteral("1×10² 1×10⁸"));
        const auto kept = edi_app::axis_labels_from_text(edi_app::axis_labels_text(edi_app::axis_labels({100, 1e8})));
        QCOMPARE(edi_app::axis_label(100, kept), QStringLiteral("1×10²"));
        QCOMPARE(labels({1e8, 1.25e8}), QStringLiteral("1×10⁸ 1.25×10⁸"));
        QCOMPARE(labels({0.0005, 0.001}), QStringLiteral("0.0005 0.001"));
        QCOMPARE(QString::fromStdString(edi::table_text(4677.88, "4677.88(56)", true)), QStringLiteral("4677.88(56)"));
        QCOMPARE(QString::fromStdString(edi::table_text(1.865e-10, "0.0000000001865(15)", true)), QStringLiteral("1.865(15)×10⁻¹⁰"));
        QCOMPARE(QString::fromStdString(edi::display_exponents("1.23e3 %, 7.45e9 %")), QStringLiteral("1230 %, 7.45×10⁹ %"));
        // The command line's forms are unchanged.
        const auto [value, su] = edi::table_value_su(4677.88, "4677.88", "0.56", false);
        QCOMPARE(QString::fromStdString(value + " " + su), QStringLiteral("4.67788e3 0.00056e3"));
        QCOMPARE(QString::fromStdString(edi::table_number(4677.88, "4677.88", false)), QStringLiteral("4.68e3"));
        // One s.u. digit under iucr_19.
        const auto [oneDigit, oneDigitSu] = edi::table_value_su(1.6e8, "160000000", "80000000", true, "iucr_19");
        QCOMPARE(QString::fromStdString(oneDigit + " " + oneDigitSu), QStringLiteral("1.6×10⁸ 8×10⁷"));
    }
    // Both Evolution axes write their ticks in one form, where each tick alone would choose differently, in the Analysis
    // chart and in the report's.
    void evolutionAxesKeepOneForm_data() {
        QTest::addColumn<QByteArray>("source");
        QTest::newRow("analysis") << QByteArray("project: Session.project");
        QTest::newRow("report") << QByteArray("reportSeries: ({name: \"a\", units: \"\", x_title: \"x\", points: ["
                                              "{x: 0.000002, y: 0.000002, su: 0, text: \"\"}, {x: 0.00001, y: 0.00001, su: 0, text: \"\"}]})");
    }
    void evolutionAxesKeepOneForm() {
        QFETCH(QByteArray, source);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(EDI_SOURCE_DIR "/tests/fixtures/report_evolution/project")), qPrintable(session->lastError()));
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import edi.app; EvolutionChart { width: 800; height: 500; " + source + " }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* chart = qobject_cast<QQuickItem*>(holder.data());
        QVERIFY(chart);
        QQuickWindow window;
        window.resize(800, 500);
        chart->setParentItem(window.contentItem());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY(chart->property("fitted").toBool());
        const QList<double> zoom{0.0, 1.05e-5, 0.0, 1.05e-5};
        QVERIFY(chart->setProperty("zoom", QVariant::fromValue(zoom)));
        const auto labels = [chart](const QString& name) {
            QStringList out;
            const std::function<void(QQuickItem*)> walk = [&](QQuickItem* item) {
                if (item->objectName() == name && item->isVisible() && !item->property("text").toString().isEmpty())
                    out << item->childItems().constFirst()->property("text").toString();
                for (auto* child : item->childItems()) walk(child);
            };
            walk(chart);
            out.removeDuplicates();
            return out;
        };
        QTRY_COMPARE(labels("evolution.xTick").join(u' '),
                     QStringLiteral("0 1×10⁻⁶ 2×10⁻⁶ 3×10⁻⁶ 4×10⁻⁶ 5×10⁻⁶ 6×10⁻⁶ 7×10⁻⁶ 8×10⁻⁶ 9×10⁻⁶ 1×10⁻⁵"));
        QTRY_COMPARE(labels("evolution.yTick").join(u' '), QStringLiteral("0 2×10⁻⁶ 4×10⁻⁶ 6×10⁻⁶ 8×10⁻⁶ 1×10⁻⁵"));
    }
    // A field and the Analysis slider write a mode amplitude with six digits where its table has five decimals.
    void anInputKeepsSixDigitsOfAModeAmplitude() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport edi.app\nQtObject {\n"
                          "function shown(text, value) { return NumberText.entered({fileValue: text, value: value, hasUncertainty: false, uncertainty: 0}); }\n"
                          "readonly property string rounded: shown(\"0.01235\", 0.0123456789)\n"
                          "readonly property string whole: shown(\"0.01230\", 0.0123)\n"
                          "readonly property string fraction: shown(\"1/3\", 1 / 3)\n}", QUrl());
        const std::unique_ptr<QObject> made(component.create());
        QVERIFY2(made, qPrintable(component.errorString()));
        QCOMPARE(made->property("rounded").toString(), QStringLiteral("0.0123457"));
        QCOMPARE(made->property("whole").toString(), QStringLiteral("0.01230"));
        QCOMPARE(made->property("fraction").toString(), QStringLiteral("1/3"));
    }
    // A shortened read-only number shows its full value in the single tooltip. Editable parameters show their help,
    // and None suppresses all three tooltips (ADR-0076).
    void narrowNumbersShowTheirValueOnHover_data() {
        QTest::addColumn<QByteArray>("type");
        QTest::addColumn<QString>("level");
        QTest::addColumn<bool>("readOnlyValue");
        const QByteArray item = "item: Session.project.parameterNamed(\"lbco.cell.length_a\"); property string full: NumberText.plainFull(item.value);";
        for (const auto* level : {"All", "Important", "Off"}) {
            QTest::addRow("cell with help, %s", level) << "ParameterCell { helpToolTip: true; ToolTip.text: \"Help\"; " + item << level << false;
            QTest::addRow("field, %s", level) << "ParameterField { hint: \"Help\"; " + item << level << false;
            QTest::addRow("text cell, %s", level)
                << QByteArray("TextCell { readOnly: true; numberCell: true; value: \"-12.34567\"; ToolTip.text: \"Help\"; property string full: \"-12.34567\";") << level << true;
            QTest::addRow("editable text cell, %s", level)
                << QByteArray("TextCell { numberCell: true; parameterValue: true; value: \"-18000(5100)\"; ToolTip.text: \"Help\"; property string full: \"-18000(5100)\";") << level << false;
            QTest::addRow("factor in percent, %s", level)
                << QByteArray("TextCell { readOnly: true; displayed: true; uid: \"fit_result_phase.bragg_r_factor\"; accepts: \"number\"; value: 0.1432; ToolTip.text: \"Help\"; property string full: \"14.32\";") << level << true;
        }
    }
    void narrowNumbersShowTheirValueOnHover() {
        QFETCH(QByteArray, type);
        QFETCH(QString, level);
        QFETCH(bool, readOnlyValue);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project")),
                 qPrintable(session->lastError()));
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import QtQuick.Controls; import EasyApplication.Gui.Globals as EaGlobals; import edi.app;"
                          "ApplicationWindow { width: 600; height: 300; visible: true; property alias cell: made;"
                          "function setLevel(level) { EaGlobals.Vars.toolTipLevel = level; EaGlobals.Vars.toolTipDelay = 0 }" + type +
                          " id: made; x: 100; y: 100; width: 400; height: 24 } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(holder.data());
        QVERIFY(window);
        QVERIFY(QMetaObject::invokeMethod(window, "setLevel", Q_ARG(QVariant, level)));
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* cell = window->property("cell").value<QQuickItem*>();
        QVERIFY(cell);
        const QString full = cell->property("full").toString();
        QVERIFY(!full.isEmpty());
        const double content = cell->property("contentWidth").toDouble();
        const double padding = cell->property("leftPadding").toDouble() + cell->property("rightPadding").toDouble();
        // The tooltips the hover asked for and, of them, the texts of the open ones.
        const auto tips = [cell](bool open) {
            QStringList out;
            for (auto* object : cell->findChildren<QObject*>())
                if (object->property("requested").toBool() && (!open || object->property("opened").toBool())) out << object->property("text").toString();
            return out;
        };
        const auto hover = [&] {
            QTest::mouseMove(window, QPoint(5, 5));
            QTRY_VERIFY(tips(false).isEmpty());
            QTest::mouseMove(window, cell->mapToScene(QPointF(cell->width() / 2, cell->height() / 2)).toPoint());
            QTRY_VERIFY(!tips(false).isEmpty());
        };
        const bool help = level != QLatin1String("Off");
        hover();
        QTRY_COMPARE(tips(true), help ? QStringList{"Help"} : QStringList());
        cell->setWidth(padding + content * 0.6);
        hover();
        QTRY_COMPARE(tips(true), help ? QStringList{readOnlyValue ? full + "\nHelp" : QStringLiteral("Help")} : QStringList());
    }
    // A ratio its table shows in percent keeps the percent in every shorter form and in the text the hover shows.
    void aFactorInPercentStaysInPercentWhereItIsNarrow() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import edi.app; TextCell { readOnly: true; displayed: true; accepts: \"number\";"
                          "uid: \"fit_result_phase.bragg_r_factor\"; value: 0.1432; width: 200; height: 24 }", QUrl());
        const std::unique_ptr<QObject> made(component.create());
        QVERIFY2(made, qPrintable(component.errorString()));
        auto* cell = qobject_cast<QQuickItem*>(made.get());
        QVERIFY(cell);
        const QFontMetricsF metrics(cell->property("font").value<QFont>());
        const double padding = cell->property("leftPadding").toDouble() + cell->property("rightPadding").toDouble();
        for (const char* shown : {"14.32", "14.3", "14"}) {
            cell->setWidth(padding + metrics.horizontalAdvance(QString::fromLatin1(shown)) + 0.5);
            QTRY_COMPARE(cell->property("text").toString(), QString::fromLatin1(shown));
            QCOMPARE(cell->property("fullText").toString(), QStringLiteral("14.32"));
        }
        cell->setWidth(padding + 1);
        QTRY_COMPARE(cell->property("text").toString(), QStringLiteral("14"));
        cell->setProperty("value", 0.143217);
        QTRY_COMPARE(cell->property("fullText").toString(), QStringLiteral("14.3217"));
        cell->setProperty("value", 1);
        for (const char* shown : {"100.00", "100"}) {
            cell->setWidth(padding + metrics.horizontalAdvance(QString::fromLatin1(shown)) + 0.5);
            QTRY_COMPARE(cell->property("text").toString(), QString::fromLatin1(shown));
        }
    }
    // A column narrows no further than the number its cells round, not the one their text writes: 0.094999, written 0.09500,
    // is 0.09 with one digit, 0.095001 is 0.1. The other coordinates are as wide.
    void aFloorMeasuresTheNumberItsCellRounds() {
        edi_app::BlockText below([] { return CellAtoms::text({"0.094999", "0.3"}); }, nullptr), above([] { return CellAtoms::text({"0.095001", "0.3"}); }, nullptr);
        for (const auto& [block, form] : {std::pair{&below, "0.09"}, std::pair{&above, "0.1"}}) {
            CellAtoms atoms;
            QCOMPARE(atoms.open(*block), QString());
            QTRY_VERIFY2_WITH_TIMEOUT(atoms.kept() >= atoms.need(form) - 1 && atoms.keepsNoMoreThan("0.09"), qPrintable(QStringLiteral("%1 for %2").arg(atoms.kept()).arg(form)), 10000);
            QTRY_VERIFY(atoms.table()->property("scrollsSideways").toBool());
            QTRY_COMPARE(atoms.cell("fract_x", 0)->property("text").toString(), QString::fromLatin1(form));
            QVERIFY(CellAtoms::whole(atoms.cell("fract_x", 0)));
            QVERIFY(CellAtoms::whole(atoms.cell("fract_y", 0)));
            for (const char* name : {"fract_x", "fract_y", "fract_z", "cartn_x"}) QCOMPARE(atoms.cell(name, 0)->width(), atoms.cell("cartn_z", 0)->width());
        }
    }
    // The table keeps its model for another structure, whose numbers set the room afresh in both directions, here with as many
    // atoms in each.
    void anotherStructureSetsTheRoomOfItsAtoms() {
        QTemporaryDir root;
        const QString folder = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_y2o3-spodi/project", folder.toStdString(), std::filesystem::copy_options::recursive);
        QFile source(folder + QStringLiteral("/structures/y2o3.edi"));
        QVERIFY(source.open(QIODevice::ReadOnly));
        const QString written = QString::fromUtf8(source.readAll()).replace(QStringLiteral("Y1 Y -0.03()"), QStringLiteral("Y1 Y 0.3()"));
        source.close();
        for (const auto& [name, x] : {std::pair{QStringLiteral("fine"), QStringLiteral("0.094999()")}, std::pair{QStringLiteral("coarse"), QStringLiteral("0.39()")}}) {
            QString text = written;
            text.replace(QStringLiteral("data_y2o3"), QStringLiteral("data_") + name).replace(QStringLiteral("O1 O 0.39()"), QStringLiteral("O1 O ") + x);
            QVERIFY(text.contains(x) && text.contains(QStringLiteral("data_") + name));
            QFile file(folder + QStringLiteral("/structures/") + name + QStringLiteral(".edi"));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(text.toUtf8()) > 0);
        }
        CellAtoms atoms;
        edi_app::configure_engine(atoms.engine);
        auto* session = atoms.engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(folder)), qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        const auto choose = [&](const QString& name) {
            for (int index = 0; index < 3; ++index) {
                project->setCurrentStructureIndex(index);
                if (project->currentStructure()->name() == name) return true;
            }
            return false;
        };
        QVERIFY(choose(QStringLiteral("fine")));
        QCOMPARE(atoms.show("source: Session.project.currentStructure.text", {}), QString());
        QTRY_VERIFY2_WITH_TIMEOUT(atoms.keeps("0.09"), qPrintable(QString::number(atoms.kept())), 20000);
        QQuickItem* table = atoms.table();
        const int rows = table->property("count").toInt();
        QVERIFY(rows > 50);
        for (const char* name : {"coarse", "fine", "coarse", "fine"}) {
            QVERIFY(choose(QString::fromLatin1(name)));
            const char* form = *name == 'c' ? "0.1" : "0.09";
            QTRY_VERIFY2(atoms.keeps(form), qPrintable(QStringLiteral("%1 for %2").arg(atoms.kept()).arg(form)));
            QCOMPARE(atoms.table(), table);
            QCOMPARE(table->property("count").toInt(), rows);
        }
    }
    // A calculated number shows no piece of itself when it is clicked or reached by Tab, and is copied whole.
    void aCalculatedNumberStaysFittedWhenClicked() {
        edi_app::BlockText block([] { return CellAtoms::text({"0.094999", "0.3"}); }, nullptr);
        CellAtoms atoms;
        QCOMPARE(atoms.open(block), QString());
        QVERIFY(QTest::qWaitForWindowExposed(atoms.window));
        QTRY_VERIFY_WITH_TIMEOUT(atoms.keeps("0.09"), 10000);
        QQuickItem* cell = atoms.cell("fract_x", 0);
        QTRY_VERIFY(CellAtoms::whole(cell) && cell->x() > 100);
        QCOMPARE(cell->property("fullText").toString(), QStringLiteral("0.094999"));
        atoms.click(cell);
        QTRY_VERIFY(cell->hasActiveFocus());
        QTest::qWait(300);
        QVERIFY2(CellAtoms::whole(cell), qPrintable(cell->property("text").toString()));
        QGuiApplication::clipboard()->clear();
        QVERIFY(QMetaObject::invokeMethod(cell, "selectAll"));
        QTest::keySequence(atoms.window, QKeySequence::Copy);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("0.094999"));
    }
    void aCalculatedNumberStaysFittedAfterTab() {
        edi_app::BlockText block([] { return CellAtoms::text({"0.094999", "0.3"}); }, nullptr);
        CellAtoms atoms;
        QCOMPARE(atoms.open(block), QString());
        QVERIFY(QTest::qWaitForWindowExposed(atoms.window));
        QTRY_VERIFY_WITH_TIMEOUT(atoms.keeps("0.09"), 10000);
        QQuickItem* symmetry = atoms.cell("site_symmetry", 0);
        QTRY_VERIFY(CellAtoms::whole(atoms.cell("fract_x", 0)) && symmetry->x() > 50);
        atoms.click(symmetry);
        QTRY_VERIFY(symmetry->hasActiveFocus());
        for (const char* name : {"fract_x", "fract_y"}) {
            QTest::keyClick(atoms.window, Qt::Key_Tab);
            QTRY_VERIFY(atoms.cell(name, 0)->hasActiveFocus());
            QTest::qWait(300);
            QVERIFY2(CellAtoms::whole(atoms.cell(name, 0)), qPrintable(atoms.cell(name, 0)->property("text").toString()));
        }
    }
    // A focused calculated number that the right edge comes to cut, in a narrower window or scrolled back, is hidden as any
    // other cell.
    void aFocusedNumberIsNeverCutByTheEdge_data() {
        QTest::addColumn<bool>("tabbed");
        QTest::newRow("clicked") << false;
        QTest::newRow("reached by Tab") << true;
    }
    void aFocusedNumberIsNeverCutByTheEdge() {
        QFETCH(bool, tabbed);
        edi_app::BlockText block([] { return CellAtoms::text({"0.094999", "0.3"}); }, nullptr);
        CellAtoms atoms;
        QCOMPARE(atoms.open(block), QString());
        QVERIFY(QTest::qWaitForWindowExposed(atoms.window));
        QTRY_VERIFY_WITH_TIMEOUT(atoms.keeps("0.09"), 10000);
        QTRY_VERIFY(atoms.table()->property("scrollsSideways").toBool());
        QTest::qWait(300);
        QQuickItem* table = atoms.table();
        const auto edge = [&](QQuickItem* cell) { return cell->mapToItem(table, QPointF(cell->width(), 0)).x(); };
        const auto cut = [&] {
            for (QQuickItem* cell : atoms.cell("fract_x", 0)->parentItem()->childItems())
                if (cell->isVisible() && cell->opacity() > 0 && cell->width() > 0 && edge(cell) > table->width() + 0.5) return cell->objectName();
            return QString();
        };
        // The last number of the row that is whole in view, or with Tab the one after it, which comes into view.
        const QStringList names{"fract_x", "fract_y", "fract_z", "cartn_x", "cartn_y", "cartn_z", "occupancy", "u_iso"};
        qsizetype last = 0;
        while (last + 1 < names.size() && edge(atoms.cell(qPrintable(names[last + 1]), 0)) <= table->width()) ++last;
        QVERIFY(last > 0 && last + 1 < names.size());
        QQuickItem* cell = atoms.cell(qPrintable(names[last]), 0);
        atoms.click(cell);
        QTRY_VERIFY(cell->hasActiveFocus());
        if (tabbed) {
            QTest::keyClick(atoms.window, Qt::Key_Tab);
            cell = atoms.cell(qPrintable(names[last + 1]), 0);
            QTRY_VERIFY(cell->hasActiveFocus());
        }
        QTRY_VERIFY(cell->opacity() == 1 && edge(cell) <= table->width() + 0.5);
        QCOMPARE(cut(), QString());
        if (tabbed) {
            const double shift = table->property("contentX").toDouble() - table->property("originX").toDouble();
            QVERIFY(shift > 4);
            for (int step = 0; 4.0 * step <= shift; ++step) {
                table->setProperty("contentX", table->property("originX").toDouble() + (shift - 4.0 * step));
                QCOMPARE(cut(), QString());
            }
            table->setProperty("contentX", table->property("originX").toDouble());
        } else {
            for (int width = 331; width > 280; width -= 3) {
                atoms.window->resize(width, atoms.window->height());
                QTRY_VERIFY(std::abs(table->width() - width) < 1);
                QCOMPARE(cut(), QString());
            }
        }
        QVERIFY(cell->hasActiveFocus());
        QCOMPARE(cell->opacity(), 0.0);
        QTest::qWait(300);
        QCOMPARE(cut(), QString());
    }
    // A reading that comes before the rows in view are laid out is done again once they are, with nothing else happening.
    void aReadingBeforeItsRowsAreThereIsDoneAgain() {
        edi_app::BlockText block([] {
            std::vector<std::string> xs(400, "0.3");
            for (std::size_t row = 195; row < 205; ++row) xs[row] = "0.00021";
            return CellAtoms::text(xs);
        }, nullptr);
        CellAtoms atoms;
        QCOMPARE(atoms.open(block), QString());
        QTRY_VERIFY_WITH_TIMEOUT(atoms.keeps("0.3"), 10000);
        QTRY_VERIFY(atoms.table()->property("scrollsSideways").toBool());
        QQuickItem* table = atoms.table();
        QVERIFY(QMetaObject::invokeMethod(table, "positionViewAtIndex", Q_ARG(int, 200), Q_ARG(int, 1)));
        QTRY_VERIFY(atoms.cell("fract_x", 200) != nullptr);
        QVERIFY(atoms.keeps("0.3"));
        // The view is where no row is made while it reads, and back, with no signal of it.
        const double there = table->property("contentY").toDouble();
        table->blockSignals(true);
        table->setProperty("contentY", there + 1e6);
        int row = 0;
        const bool asked = QMetaObject::invokeMethod(table, "indexAt", Q_RETURN_ARG(int, row), Q_ARG(double, table->property("contentX").toDouble() + 1), Q_ARG(double, there + 1e6 + 60));
        const bool read = QMetaObject::invokeMethod(table, "readNumbers");
        table->setProperty("contentY", there);
        table->blockSignals(false);
        QVERIFY(asked && read);
        QCOMPARE(row, -1);
        QTRY_VERIFY(atoms.cell("fract_x", 200) != nullptr);
        QQuickItem* cell = atoms.cell("fract_x", 200);
        if (cell->property("text").toString().isEmpty()) {
            QVERIFY(cell->property("shortened").toBool() && cell->property("fullTextOnHover").toBool());
            QCOMPARE(cell->property("fullText").toString(), QStringLiteral("0.00021"));
        }
        QTRY_VERIFY(CellAtoms::whole(atoms.cell("fract_x", 200)));
        QVERIFY(!atoms.keeps("0.3"));
    }
    // A calculated count, which its table holds as text, is copied whole too; a name as it is selected.
    void aShortenedCountIsCopiedWhole() {
        edi_app::BlockText block([] { return std::string("data_analysis\n\nloop_\n_fit_result_bank.experiment_id\n_fit_result_bank.n_data_points\n"
                                                         "_fit_result_bank.prof_r_factor\n_fit_result_bank.prof_wr_factor\n_fit_result_bank.chi_square\nfirst 1 1 0 8\nsecond 1234567 0.1432 0 7.89\n"); }, nullptr);
        CellAtoms banks;
        edi_app::configure_engine(banks.engine);
        QCOMPARE(banks.show("source: top.block", {{"block", QVariant::fromValue(&block)}, {"category", "fit_result_bank"}}), QString());
        QVERIFY(QTest::qWaitForWindowExposed(banks.window));
        const auto cell = [&](const char* name) { return banks.item(QStringLiteral("generated.fit_result_bank.%1.1").arg(QLatin1StringView(name))); };
        QTRY_VERIFY(cell("n_data_points") != nullptr && cell("n_data_points")->width() > 0);
        QTest::qWait(300);
        for (int width = 330; width > 120 && cell("n_data_points")->property("text").toString() == QStringLiteral("1234567"); width -= 10) {
            banks.window->resize(width, banks.window->height());
            QTest::qWait(60);
        }
        QVERIFY(cell("n_data_points")->property("text").toString() != QStringLiteral("1234567"));
        for (const auto& [name, whole] : {std::pair{"n_data_points", "1234567"}, std::pair{"experiment_id", "second"}}) {
            QGuiApplication::clipboard()->clear();
            cell(name)->forceActiveFocus(Qt::MouseFocusReason);
            QTRY_VERIFY(cell(name)->hasActiveFocus());
            QVERIFY(QMetaObject::invokeMethod(cell(name), "selectAll"));
            QTest::keySequence(banks.window, QKeySequence::Copy);
            QCOMPARE(QGuiApplication::clipboard()->text(), QString::fromLatin1(whole));
        }
    }
    // A long table reads the room of a row far down once it is seen; until then a number too wide for it is not drawn, also
    // with the focus in the table.
    void aRowNotYetReadShowsNoPieceOfANumber_data() {
        QTest::addColumn<bool>("clicked");
        QTest::newRow("scrolled to") << false;
        QTest::newRow("clicked first") << true;
    }
    void aRowNotYetReadShowsNoPieceOfANumber() {
        QFETCH(bool, clicked);
        edi_app::BlockText block([] {
            std::vector<std::string> xs(400, "0.3");
            for (std::size_t row = 195; row < 205; ++row) xs[row] = "0.00021";
            return CellAtoms::text(xs);
        }, nullptr);
        CellAtoms atoms;
        QCOMPARE(atoms.open(block), QString());
        QVERIFY(QTest::qWaitForWindowExposed(atoms.window));
        QTRY_VERIFY_WITH_TIMEOUT(atoms.keeps("0.3"), 10000);
        QTRY_VERIFY(atoms.table()->property("scrollsSideways").toBool());
        const double before = atoms.kept();
        if (clicked) {
            QTRY_VERIFY(CellAtoms::whole(atoms.cell("fract_y", 0)) && atoms.cell("fract_y", 0)->x() > 100);
            atoms.click(atoms.cell("fract_y", 0));
            QTRY_VERIFY(atoms.cell("fract_y", 0)->hasActiveFocus());
        }
        QVERIFY(QMetaObject::invokeMethod(atoms.table(), "positionViewAtIndex", Q_ARG(int, 200), Q_ARG(int, 1)));
        QTRY_VERIFY(atoms.cell("fract_x", 200) != nullptr);
        QStringList pieces;
        QElapsedTimer since;
        for (since.start(); since.elapsed() < 4000; QTest::qWait(10))
            if (QQuickItem* cell = atoms.cell("fract_x", 200); cell && cell->width() > 0 && !CellAtoms::fits(cell))
                pieces.append(QStringLiteral("%1 after %2 ms").arg(cell->property("text").toString()).arg(since.elapsed()));
        QVERIFY2(pieces.isEmpty(), qPrintable(QStringLiteral("%1 times, last %2").arg(pieces.size()).arg(pieces.isEmpty() ? QString() : pieces.last())));
        QVERIFY(atoms.kept() > before);
        QVERIFY(CellAtoms::whole(atoms.cell("fract_x", 200)));
    }
    // With the row number, the ID and the site kept in view in the smallest window, scrolling brings every other column whole
    // between them and the right edge.
    void everyColumnIsReachedBesideTheKeptOnes() {
        edi_app::BlockText block([] { return CellAtoms::text(std::vector<std::string>(120, "0.094999")); }, nullptr);
        CellAtoms atoms;
        QCOMPARE(atoms.open(block), QString());
        QTRY_VERIFY_WITH_TIMEOUT(atoms.keeps("0.09"), 10000);
        QTRY_VERIFY(atoms.table()->property("scrollsSideways").toBool());
        QTest::qWait(500);
        QQuickItem* table = atoms.table();
        const QList<QQuickItem*> cells = atoms.cell("fract_x", 0)->parentItem()->childItems();
        const auto columns = table->property("columnKinds").toList().size();
        QVERIFY(columns == 13 && cells.size() >= columns);
        const auto left = [&](QQuickItem* cell) { return cell->mapToItem(table, QPointF()).x(); };
        const QList<double> kept{left(cells[0]), left(cells[1]), left(cells[2])};
        QSet<qsizetype> reached;
        const double last = table->property("rowsWidth").toDouble() - table->width();
        for (int step = 0; 4.0 * step < last + 4; ++step) {
            table->setProperty("contentX", table->property("originX").toDouble() + std::min(4.0 * step, last));
            QTest::qWait(1);
            for (int pinned : {0, 1, 2}) QVERIFY2(std::abs(left(cells[pinned]) - kept[pinned]) < 0.5 && cells[pinned]->opacity() == 1, qPrintable(QStringLiteral("%1 at %2, kept at %3").arg(pinned).arg(left(cells[pinned])).arg(kept[pinned])));
            for (qsizetype column = 3; column < columns; ++column)
                if (cells[column]->opacity() == 1) {
                    QVERIFY2(left(cells[column]) >= kept[2] + cells[2]->width() - 0.5 && left(cells[column]) + cells[column]->width() <= table->width() + 0.5, qPrintable(QString::number(column)));
                    reached.insert(column);
                }
        }
        QCOMPARE(reached.size(), columns - 3);
    }
    // The table and the fields made from the dictionary take a count from its type, not from how the number is written: a
    // ratio written 1 is 100 under its title's percent, beside one written 0.1432.
    void aGeneratedRatioWrittenWholeIsInPercent() {
        std::string text = "data_analysis\n\n_fit_result.success true\n_fit_result.iterations 17\n_fit_result.prof_wr_factor 1\n"
                                 "_fit_result.prof_r_factor 0.1432\n\nloop_\n_fit_result_bank.experiment_id\n_fit_result_bank.n_data_points\n"
                                 "_fit_result_bank.prof_r_factor\n_fit_result_bank.prof_wr_factor\n_fit_result_bank.chi_square\nfirst 1 1 0 8\nsecond 1234567 0.1432 -0 7.89\n";
        edi_app::BlockText block([&text] { return text; }, nullptr);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import QtQuick.Controls; import edi.app; ApplicationWindow { id: top; required property BlockText block;"
                          "width: 900; height: 700; visible: true; Column { width: 600;"
                          "GeneratedGroup { source: top.block; categoryId: \"fit_result\" }"
                          "GeneratedGroup { source: top.block; categoryId: \"fit_result_bank\" } } }", QUrl());
        const std::unique_ptr<QObject> made(component.createWithInitialProperties({{"block", QVariant::fromValue(&block)}}));
        QVERIFY2(made, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(made.get());
        QVERIFY(window);
        const auto shown = [window](const QString& name, const char* property) {
            QString found = QStringLiteral("not there");
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    if (child->isVisible() && child->objectName() == name) found = child->property(property).toString();
                    walk(child);
                }
            };
            walk(window->contentItem());
            return found;
        };
        const auto cell = [&shown](const char* name, int row) { return shown(QStringLiteral("generated.fit_result_bank.%1.%2").arg(QLatin1String(name)).arg(row), "text"); };
        QTRY_COMPARE_WITH_TIMEOUT(cell("prof_r_factor", 0), QStringLiteral("100.00"), 20000);  // the item's two decimals
        QTRY_COMPARE(cell("prof_r_factor", 1), QStringLiteral("14.32"));
        QCOMPARE(shown(QStringLiteral("generated.fit_result_bank.prof_r_factor.0"), "fullText"), QStringLiteral("100"));
        QCOMPARE(cell("n_data_points", 0), QStringLiteral("1"));
        QCOMPARE(shown(QStringLiteral("generated.fit_result_bank.n_data_points.1"), "value"), QStringLiteral("1234567"));
        QCOMPARE(cell("chi_square", 0).toDouble(), 8.0);
        // An exact zero keeps its item's decimals where they fit, and has no sign.
        QCOMPARE(cell("prof_wr_factor", 0), QStringLiteral("0.00"));
        QCOMPARE(cell("prof_wr_factor", 1), QStringLiteral("0.00"));
        QCOMPARE(shown(QStringLiteral("generated.fit_result.prof_wr_factor"), "fieldValue"), QStringLiteral("100.00"));
        QCOMPARE(shown(QStringLiteral("generated.fit_result.prof_r_factor"), "fieldValue"), QStringLiteral("14.32"));
        QCOMPARE(shown(QStringLiteral("generated.fit_result.iterations"), "fieldValue"), QStringLiteral("17"));
    }
    // The owner's digits table (2026-12-10 23:41), each row a case: the popup's text, then what a field row shows where
    // the field is wide, fits four digits, and fits two. Each width is the expected text's own at the field's font, so
    // the row shows the most digits that width holds; the font itself is checked after a fit below.
    void fieldRowsFollowTheDigitsTable_data() {
        QTest::addColumn<double>("stored");
        QTest::addColumn<QString>("popup");
        QTest::addColumn<QStringList>("rows");
        const QString small = QStringLiteral("5.1×10⁻⁶");
        QTest::newRow("fitted, small") << 0.014262465 << "0.0143" << QStringList{"0.0143", "0.0143", "0.014"};
        QTest::newRow("fitted, negative") << -0.52803 << "-0.528" << QStringList{"-0.528", "-0.528", "-0.53"};
        QTest::newRow("fitted, precise") << 10.314271 << "10.31427" << QStringList{"10.31427", "10.31", "10"};
        QTest::newRow("fitted, hundreds") << 563.38 << "563.4" << QStringList{"563.4", "563.4", "563"};
        QTest::newRow("fitted, very small") << 0.00000510678 << "0.0000051" << QStringList{small, small, small};
        QTest::newRow("fitted, scale") << 1.32804 << "1.328" << QStringList{"1.328", "1.328", "1.3"};
        QTest::newRow("fixed, short") << 0.1 << "0.1" << QStringList{"0.1", "0.1", "0.1"};
        QTest::newRow("fixed, long") << 0.123456789 << "0.123456789" << QStringList{"0.12346", "0.1235", "0.12"};
        QTest::newRow("fixed, zero") << 0.0 << "0" << QStringList{"0", "0", "0"};
        QTest::newRow("fixed, whole") << 160.0 << "160" << QStringList{"160", "160", "160"};
        QTest::newRow("setting") << 8.0 << "8" << QStringList{"8", "8", "8"};
    }
    void fieldRowsFollowTheDigitsTable() {
        QFETCH(double, stored);
        QFETCH(QString, popup);
        QFETCH(QStringList, rows);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import EasyApplication.Gui.Style as EaStyle; import edi.app; QtObject {"
                          "property FontMetrics metrics: FontMetrics { font.family: EaStyle.Fonts.fontFamily; "
                          "font.pixelSize: EaStyle.Sizes.fontPixelSize }"
                          "function row(value, popup, shown) { return NumberText.rowValue({value: value}, popup, "
                          "NumberText.renderedWidth(shown, metrics) + 0.5, metrics) } }", QUrl());
        const std::unique_ptr<QObject> made(component.create());
        QVERIFY2(made, qPrintable(component.errorString()));
        for (const QString& expected : rows) {
            QVariant shown;
            QVERIFY(QMetaObject::invokeMethod(made.get(), "row", Q_RETURN_ARG(QVariant, shown), Q_ARG(QVariant, stored),
                                              Q_ARG(QVariant, popup), Q_ARG(QVariant, expected)));
            QCOMPARE(shown.toString(), expected);
        }
    }
    // Only digits in brackets directly behind a number are its uncertainty; any other text with brackets stays whole in a
    // column too narrow for it.
    void textWithBracketsStaysWhole_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("narrow");
        QTest::addColumn<bool>("number");
        QTest::newRow("title with a unit") << "field (T)" << "field (T)" << false;
        QTest::newRow("angle with a unit") << "beta (deg)" << "beta (deg)" << false;
        QTest::newRow("site") << "Fe (1)" << "Fe (1)" << false;
        QTest::newRow("space group") << "P2(1)/c" << "P2(1)/c" << false;
        QTest::newRow("file name") << "scan(2).xye" << "scan(2).xye" << false;
        QTest::newRow("number and a count") << "12 (3)" << "12 (3)" << false;
        QTest::newRow("uncertainty") << "5.43(12)" << "5.4" << true;
        QTest::newRow("uncertainty with a point") << "105.4(1.2)" << "105" << true;
        QTest::newRow("small value") << "-0.00010(2000)" << "-0.00010" << true;
        QTest::newRow("power of ten") << QStringLiteral("1.2(3)×10⁻⁵") << QStringLiteral("1.2×10⁻⁵") << true;
    }
    void textWithBracketsStaysWhole() {
        QFETCH(QString, text);
        QFETCH(QString, narrow);
        QFETCH(bool, number);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import EasyApplication.Gui.Style as EaStyle; import edi.app; QtObject {"
                          "property FontMetrics metrics: FontMetrics { font.family: EaStyle.Fonts.fontFamily; "
                          "font.pixelSize: EaStyle.Sizes.fontPixelSize }"
                          "function narrow(text, shown) { return NumberText.rowValue(NumberText.numberOf(text), text, "
                          "NumberText.renderedWidth(shown, metrics) - (shown === text ? 5 : -0.5), metrics) }"
                          "function number(text) { return NumberText.isNumber(text) && !isNaN(NumberText.numberOf(text)) } }", QUrl());
        const std::unique_ptr<QObject> made(component.create());
        QVERIFY2(made, qPrintable(component.errorString()));
        QVariant shown;
        QVERIFY(QMetaObject::invokeMethod(made.get(), "narrow", Q_RETURN_ARG(QVariant, shown), Q_ARG(QVariant, text),
                                          Q_ARG(QVariant, narrow)));
        QCOMPARE(shown.toString(), narrow);
        QVERIFY(QMetaObject::invokeMethod(made.get(), "number", Q_RETURN_ARG(QVariant, shown), Q_ARG(QVariant, text)));
        QCOMPARE(shown.toBool(), number);
    }
    // After a fit a field row keeps its font, and the popup's editor shows the value as the .edi writes it, rounded by
    // its s.u.; opening and leaving it writes nothing, so the stored value keeps every digit (the owner, 2026-12-10).
    // A structure imported from a Crystal report keeps its identity, and a save writes its cell with every digit, also
    // after a fit (the Y2O3 tutorial's): its editor keeps that text, while the Analysis table and the field read the
    // value rounded by its s.u., as every other fitted value does.
    void fittedFieldsKeepTheirFontAndThePopupItsRounding_data() {
        QTest::addColumn<QString>("example");
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("exact");
        QTest::newRow("rounded cell") << "pd-neut-cwl_lbco-hrpt" << "lbco.cell.length_a" << false;
        QTest::newRow("exact cell") << "pd-neut-cwl_y2o3-spodi" << "y2o3.cell.length_a" << true;
    }
    void fittedFieldsKeepTheirFontAndThePopupItsRounding() {
        QFETCH(QString, example);
        QFETCH(QString, name);
        QFETCH(bool, exact);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/") + example + "/project");
        QTemporaryDir copy;
        QVERIFY(copy.isValid());
        QDirIterator files(source.path(), QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const QString from = files.next();
            const QString to = copy.filePath(source.relativeFilePath(from));
            QVERIFY(QDir().mkpath(QFileInfo(to).path()) && QFile::copy(from, to));
        }
        if (exact) {
            QFile structure(copy.filePath(QStringLiteral("structures/y2o3.edi")));
            QVERIFY(structure.open(QIODevice::Append));
            structure.write("\n_edi_crystal_identity.preserve yes\n");
        }
        QVERIFY2(session->openProject(QUrl::fromLocalFile(copy.path())), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QQmlComponent component(&engine);
        component.setData(QStringLiteral("import QtQuick; import edi.app; Item { width: 600; height: 100; property alias field: page; "
                                         "property alias editor: popup; property var item: Session.project.parameterNamed(\"%1\");"
                                         "ParameterField { id: page; width: 400; item: parent.item }"
                                         "ParameterField { id: popup; y: 40; width: 400; opensPopup: false; item: parent.item } }")
                              .arg(name)
                              .toUtf8(),
                          QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* field = holder->property("field").value<QQuickItem*>();
        auto* editor = holder->property("editor").value<QQuickItem*>();
        auto* item = holder->property("item").value<QObject*>();
        QVERIFY(field && editor && item);
        const int full = field->property("font").value<QFont>().pixelSize();
        auto* fit = session->project()->fit();
        QVERIFY2(fit->available(), qPrintable(fit->unavailableReason()));
        QSignalSpy done(fit, &edi_app::FitViewModel::finished);
        fit->start();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 120000);
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        QCoreApplication::processEvents();
        QVERIFY(item->property("hasUncertainty").toBool());
        // Which digits a save writes is worked out beside the window after a fit: for this cell all of them.
        if (exact) QTRY_COMPARE(item->property("fileSavedValue").toString().toDouble(), item->property("value").toDouble());
        const QString saved = item->property("fileSavedValue").toString();
        QVERIFY2(saved.contains(u'.') && !saved.contains(u'('), qPrintable(saved));
        QCOMPARE(editor->property("text").toString(), saved);
        QCOMPARE(field->property("font").value<QFont>().pixelSize(), full);
        // Narrower than the popup's text: fewer digits, same font, the digits before the point kept.
        const double padding = field->property("leftPadding").toDouble() + field->property("rightPadding").toDouble();
        field->setWidth(padding + field->property("contentWidth").toDouble() * 0.6);
        QCoreApplication::processEvents();
        const QString narrow = field->property("text").toString();
        QVERIFY2(narrow.size() < saved.size() && narrow.startsWith(saved.section(u'.', 0, 0)), qPrintable(narrow));
        QCOMPARE(field->property("font").value<QFont>().pixelSize(), full);
        // Into the popup's editor and out again: no write, the stored value unchanged.
        const double stored = item->property("value").toDouble();
        editor->forceActiveFocus();
        QCoreApplication::processEvents();
        QCOMPARE(editor->property("text").toString(), saved);
        field->forceActiveFocus();
        QCoreApplication::processEvents();
        QCOMPARE(item->property("value").toDouble(), stored);
        // The table's value and s.u.: the value to the s.u.'s last decimal, the s.u. with one or two significant digits.
        // An s.u. below 0.0001 has a power of ten.
        const auto power = [](const QString& text) {
            QString digits = text.section(QStringLiteral("×10"), 1);
            const QString raised = QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹");
            for (QChar& one : digits)
                one = one == u'⁻' ? QChar(u'-') : QChar(u'0' + static_cast<char16_t>(raised.indexOf(one)));
            return digits.toInt();
        };
        const auto decimals = [&](const QString& text) {
            const QString plain = text.section(QStringLiteral("×10"), 0, 0);
            const qsizetype dot = plain.indexOf(u'.');
            return (dot < 0 ? 0 : static_cast<int>(plain.size() - dot - 1)) - power(text);
        };
        const QString shown = item->property("fileValue").toString();
        const QString su = item->property("fileSu").toString();
        const double uncertainty = item->property("uncertainty").toDouble();
        const QString message = QStringLiteral("%1 (%2) for %3 ± %4, saved %5")
                                    .arg(shown, su)
                                    .arg(stored, 0, 'g', 17)
                                    .arg(uncertainty, 0, 'g', 17)
                                    .arg(saved);
        const QString mantissa = su.section(QStringLiteral("×10"), 0, 0);
        const QString digits = QString(mantissa).remove(u'.').remove(QRegularExpression(QStringLiteral("^0+")));
        QVERIFY2(digits.size() >= 1 && digits.size() <= 2, qPrintable(message));
        QCOMPARE(su.contains(QStringLiteral("×10")), uncertainty < 1e-4);
        QVERIFY2(decimals(shown) == decimals(su), qPrintable(message));
        QVERIFY2(std::abs(shown.toDouble() - stored) <= uncertainty, qPrintable(message));
        if (exact) {
            // The save and the editor keep every digit: the text reads back as the stored number.
            QVERIFY2(saved.toDouble() == stored, qPrintable(message));
            QVERIFY2(decimals(saved) > decimals(shown), qPrintable(message));
        } else {
            QVERIFY(saved.toDouble() != stored);
        }
        auto* parameter = qobject_cast<edi_app::ParameterItem*>(item);
        QVERIFY(parameter);
        edi::Parameter* core = nullptr;
        QString path;
        for (const edi::ParameterEntry& entry : edi::parameter_entries(*session->project()->assistantProject()))
            if (entry.parameter == parameter->parameter()) {
                core = entry.parameter;
                path = QString::fromStdString(entry.path);
            }
        QVERIFY(core && core->uncertainty.get().has_value());
        // The assistant is given the pair as the file's text only where the field shows that text; the number and
        // its s.u. go with every row. A fitted value of the experiment, whose text is rounded in both rows, shows
        // that the file's text is current.
        const auto rowOf = [](const edi::Parameter& given, const QString& givenPath) {
            return QJsonObject{{"path", givenPath},
                               {"value", given.value.get()},
                               {"uncertainty", *given.uncertainty.get()},
                               {"free", given.free.get()},
                               {"dependence", "independent"}};
        };
        const auto rowsFor = [&](const edi::Parameter& first, const QString& firstPath) {
            QJsonArray rows{rowOf(first, firstPath)};
            for (const edi::ParameterEntry& entry : edi::parameter_entries(*session->project()->assistantProject()))
                if (rows.size() == 1 && entry.path.starts_with("experiment") && entry.parameter->free.get() &&
                    entry.parameter->uncertainty.get().has_value() &&
                    entry.parameter->dependence == edi::Dependence::Independent)
                    rows.append(rowOf(*entry.parameter, QString::fromStdString(entry.path)));
            return rows;
        };
        QJsonArray given;
        const auto current = [&](const QJsonArray& rows) {
            given = session->project()->assistantParameterText(rows);
            return given.size() == 2 && given.at(1).toObject().contains("file_value");
        };
        const QJsonArray rows = rowsFor(*core, path);
        QCOMPARE(rows.size(), qsizetype(2));
        QCOMPARE(core->dependence, edi::Dependence::Independent);
        QTRY_VERIFY2_WITH_TIMEOUT(current(rows), QJsonDocument(given).toJson(QJsonDocument::Compact).constData(), 20000);
        const QJsonObject row = given.at(0).toObject();
        const QString text = QString::fromUtf8(QJsonDocument(row).toJson(QJsonDocument::Compact));
        if (exact) {
            QVERIFY2(!row.contains("file_value") && !row.contains("file_su"), qPrintable(text));
        } else {
            QVERIFY2(row.value("file_value").toString() == shown && row.value("file_su").toString() == su,
                     qPrintable(text));
        }
        QCOMPARE(row.value("value").toDouble(), stored);
        // A new s.u. that leaves the value's text as it is still tells the table its s.u. changed.
        // One step of the s.u.'s last digit, as the rule rounds it up, never across a power of ten.
        const double unit = std::pow(10.0, -decimals(su));
        core->uncertainty = crysta::Uncertainty::known(mantissa.toDouble() * std::pow(10.0, power(su)) + (mantissa.back().digitValue() <= 7 ? 0.5 * unit : -1.5 * unit));
        QSignalSpy valueSpy(item, SIGNAL(fileValueChanged()));
        QSignalSpy suSpy(item, SIGNAL(fileSuChanged()));
        parameter->publish();
        const QString moved = item->property("fileSu").toString();
        QVERIFY2(item->property("fileValue").toString() == shown && moved != su,
                 qPrintable(message + QStringLiteral(" -> ") + item->property("fileValue").toString() + " (" + moved + ")"));
        QCOMPARE(valueSpy.count(), 0);
        QCOMPARE(suSpy.count(), 1);
        if (!exact) return;
        // Saved and opened again, the exact cell keeps its stored number.
        holder.reset();
        QTRY_VERIFY_WITH_TIMEOUT(!fit->finishing(), 30000);
        const QString again = copy.filePath(QStringLiteral("saved"));
        QVERIFY2(session->saveProjectAs(QUrl::fromLocalFile(again), false, false), qPrintable(session->lastError()));
        session->closeProject();
        QVERIFY2(session->openProject(QUrl::fromLocalFile(again)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        const auto* reopened = session->project()->parameterNamed(name);
        QVERIFY(reopened);
        QCOMPARE(reopened->value(), stored);
        QVERIFY2(reopened->fileSavedValue() != reopened->fileValue(), qPrintable(reopened->fileSavedValue()));
        // An exact-written value whose text reads the same rounded by its s.u. gives the assistant the file's text.
        session->closeProject();
        QFile cell(QDir(again).filePath(QStringLiteral("structures/y2o3.edi")));
        QVERIFY(cell.open(QIODevice::ReadOnly));
        QString cellText = QString::fromUtf8(cell.readAll());
        cell.close();
        const QRegularExpression lengthA(QStringLiteral("_cell\\.length_a [^\\n]*"));
        QVERIFY(cellText.contains(lengthA));
        cellText.replace(lengthA, QStringLiteral("_cell.length_a 10.612(12)"));
        QVERIFY(cell.open(QIODevice::WriteOnly | QIODevice::Truncate));
        cell.write(cellText.toUtf8());
        cell.close();
        QVERIFY2(session->openProject(QUrl::fromLocalFile(again)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 60000);
        const auto* matching = session->project()->parameterNamed(name);
        QVERIFY(matching);
        QCOMPARE(matching->fileSavedValue(), QStringLiteral("10.612"));
        QCOMPARE(matching->fileValue(), QStringLiteral("10.612"));
        QCOMPARE(matching->fileSu(), QStringLiteral("0.012"));
        const edi::Parameter* written = matching->parameter();
        QString writtenPath;
        for (const edi::ParameterEntry& entry : edi::parameter_entries(*session->project()->assistantProject()))
            if (entry.parameter == written) writtenPath = QString::fromStdString(entry.path);
        QVERIFY(!writtenPath.isEmpty());
        const QJsonArray same = rowsFor(*written, writtenPath);
        QCOMPARE(same.size(), qsizetype(2));
        QTRY_VERIFY_WITH_TIMEOUT(current(same), 20000);
        const QJsonObject sameRow = given.at(0).toObject();
        QVERIFY2(sameRow.value("file_value").toString() == QStringLiteral("10.612") &&
                     sameRow.value("file_su").toString() == QStringLiteral("0.012"),
                 qPrintable(QString::fromUtf8(QJsonDocument(sameRow).toJson(QJsonDocument::Compact))));
    }
    // A cell too narrow for its number keeps its font and shows fewer digits, then two digits times a power of ten
    // (NumberText.rowValue); at its own width it shows the number as written again.
    void narrowCellsKeepTheirNumber_data() {
        QTest::addColumn<QByteArray>("cell");
        QTest::addColumn<QString>("shown");
        // The texts a cell shows as it narrows, each at the width that holds it and nothing longer, worked by hand
        // from the owner's rule (2026-12-10): the leading digits one at a time, never fewer than two and never one
        // before the decimal point, then two digits times a power of ten, without a zero at the end (1×10⁶); a number
        // written with a power of ten loses digits in that form.
        QTest::addColumn<QStringList>("narrowed");
        QTest::newRow("label") << QByteArray("NumberLabel { number: \"12600000\"") << "12600000"
                               << QStringList{QStringLiteral("1.3×10⁷")};
        QTest::newRow("numeric text") << QByteArray("TextCell { accepts: \"number\"; value: 1038980; height: 20") << "1040000"
                                      << QStringList{QStringLiteral("1×10⁶")};
        // 1×10⁴ is the last form of 10400, and narrower.
        QTest::newRow("five digits") << QByteArray("TextCell { accepts: \"number\"; value: 10389.8; height: 20") << "10400"
                                     << QStringList{QStringLiteral("10400")};
        QTest::newRow("number written as text") << QByteArray("TextCell { readOnly: true; numberCell: true; value: \"-12.34567\"; height: 20") << "-12.34567"
                                                << QStringList{QStringLiteral("-12.3457"), QStringLiteral("-12.346"), QStringLiteral("-12.35"),
                                                               QStringLiteral("-12.3"), QStringLiteral("-12")};
        // The power of ten comes only where it is narrower than the plain digits: -1.2×10¹ is wider than -12, so a
        // short number never reaches it; a long one does.
        QTest::newRow("derived") << QByteArray("DerivedCell { shownValue: \"1234567.8°\"; height: 20") << "1234567.8°"
                                 << QStringList{QStringLiteral("1234568°"), QStringLiteral("1.2×10⁶°")};
        QTest::newRow("exponential text") << QByteArray("TextCell { readOnly: true; numberCell: true; value: \"1.2346×10⁻⁶\"; height: 20") << "1.2346×10⁻⁶"
                                          << QStringList{QStringLiteral("1.235×10⁻⁶"), QStringLiteral("1.23×10⁻⁶"), QStringLiteral("1.2×10⁻⁶")};
        QTest::newRow("parameter") << QByteArray("ParameterCell { item: Session.project.parameterNamed(\"lbco.cell.length_a\"); height: 20") << QString()
                                   << QStringList{};
    }
    void narrowCellsKeepTheirNumber() {
        QFETCH(QByteArray, cell);
        QFETCH(QString, shown);
        QFETCH(QStringList, narrowed);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project")),
                 qPrintable(session->lastError()));
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import edi.app; Item { property alias cell: made; " + cell + "; id: made } }", QUrl());
        QScopedPointer<QObject> holder(component.create());
        QVERIFY2(holder, qPrintable(component.errorString()));
        auto* item = holder->property("cell").value<QQuickItem*>();
        QVERIFY(item);
        const double padding = item->property("leftPadding").toDouble() + item->property("rightPadding").toDouble();
        item->setWidth(400);
        QCoreApplication::processEvents();
        const double content = item->property("contentWidth").toDouble();
        // A derived cell's text ends with its mark.
        const QString text = item->property("text").toString();
        if (!shown.isEmpty()) QVERIFY2(text.startsWith(shown), qPrintable(text));
        QVERIFY(!text.isEmpty());
        const int full = item->property("font").value<QFont>().pixelSize();
        item->setWidth(padding + content * 0.6);
        QCoreApplication::processEvents();
        const QString narrow = item->property("text").toString();
        // The font never changes; the text has fewer digits, or a power of ten, or stays when nothing can go.
        QCOMPARE(item->property("font").value<QFont>().pixelSize(), full);
        QVERIFY2(narrow != text || item->property("contentWidth").toDouble() <= item->width() - padding + 0.5
                     || !narrow.contains(QRegularExpression(QStringLiteral("[0-9]{3,}"))) || narrowed == QStringList{text},
                 qPrintable(narrow));
        if (narrow != text) {
            // The digits that stay are the number's own: its leading ones in plain form, or two with a power of ten; one
            // only where even two do not fit.
            const QString digits = QString(text).remove(QRegularExpression(QStringLiteral("[^0-9]")));
            const QString kept = QString(narrow).split(QStringLiteral("×")).first().remove(QRegularExpression(QStringLiteral("[^0-9]")));
            const bool twoFit = QFontMetricsF(item->property("font").value<QFont>()).horizontalAdvance(narrowed.isEmpty() ? text : narrowed.constLast()) <= item->width() - padding;
            QVERIFY2((kept.size() >= 2 || (kept.size() == 1 && !twoFit)) && kept.size() < digits.size(), qPrintable(narrow));
        }
        // At the width that holds one expected text and nothing longer, the cell shows exactly that text (a derived
        // cell's mark after it); the right padding holds the mark's room.
        const QFontMetricsF metrics(item->property("font").value<QFont>());
        for (const QString& want : narrowed) {
            item->setWidth(padding + metrics.horizontalAdvance(want) + 1);
            QCoreApplication::processEvents();
            const QString got = item->property("text").toString();
            QVERIFY2(got == want || (got.startsWith(want) && !got.mid(want.size()).contains(QRegularExpression(QStringLiteral("[0-9]")))),
                     qPrintable(QStringLiteral("%1 at the width of %2 (%3 px for %4; the cell's content %5 px in %6 %7 px)")
                                    .arg(got, want)
                                    .arg(metrics.horizontalAdvance(want))
                                    .arg(metrics.horizontalAdvance(got))
                                    .arg(item->property("contentWidth").toDouble())
                                    .arg(item->property("font").value<QFont>().family())
                                    .arg(item->property("font").value<QFont>().pixelSize())));
        }
        item->setWidth(400);
        QCoreApplication::processEvents();
        QCOMPARE(item->property("text").toString(), text);
        QCOMPARE(item->property("font").value<QFont>().pixelSize(), full);
    }
    // "constrain co1 and co2 biso": a batch edi cannot take names the field, crysta's reason and the form it
    // accepts, never a generic refusal, so the assistant can read it, inspect and send a corrected batch.
    void cobaltBisoTieNamesTheRefusedField() {
        const auto open = [] { return edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20/project"); };
        const auto json = [](const char* text) { return QJsonDocument::fromJson(QByteArray(text)).object(); };
        const auto refusal = [&](const char* arguments) -> std::string {
            auto project = open();
            std::vector<std::pair<std::string, bool>> flags;
            try {
                (void)edi_app::assistant_native_edit(project, QStringLiteral("add_relations"), json(arguments), flags);
            } catch (const edi::assistant::detail::Refusal& refused) {
                return refused.what();
            } catch (const std::exception& other) {
                return std::string("not a named refusal: ") + other.what();
            }
            return "accepted";
        };
        {
            // A new tie lands.
            auto project = open();
            std::vector<std::pair<std::string, bool>> flags;
            auto edit = edi_app::assistant_native_edit(project, QStringLiteral("add_relations"),
                json(R"({"aliases":[{"id":"o1","path":"structure.atom_sites[O1].adp_iso"},
                    {"id":"o2","path":"structure.atom_sites[O2].adp_iso"}],
                    "constraints":[{"id":"o_tie","expression":"o2 = o1","enabled":true}]})"), flags);
            if (!edit) QFAIL("add_relations was refused");
            (*edit)();
            edi::complete_relations(project);
            bool tied = false;
            for (const auto& entry : edi::parameter_entries(project))
                if (entry.path == "structure.atom_sites[O2].adp_iso") tied = entry.parameter->dependence != edi::Dependence::Independent;
            QVERIFY(tied);
        }
        // field, then a word of crysta's own reason the message must carry (empty when edi refuses before crysta)
        const std::vector<std::tuple<const char*, const char*, const char*>> refused{
            // This project already sets Co2 by biso_Co2 = biso_Co1: asking for the tie again is a second
            // constraint on Co2, refused with crysta's reason.
            {R"({"aliases":[{"id":"co1_biso","path":"structure.atom_sites[Co1].adp_iso"},
                {"id":"co2_biso","path":"structure.atom_sites[Co2].adp_iso"}],
                "constraints":[{"id":"shared_co_biso","expression":"co2_biso = co1_biso","enabled":true}]})",
             "constraints", "biso_Co2"},
            {R"({"aliases":[],"constraints":[{"id":"t","expression":"biso_Co2 = 2 * biso_Co1","enabled":true}]})",
             "constraints", "biso_Co2"},
            // crysta's reason for tie_O2 quotes tie_O1 as the undeclared alias it uses: the field is tie_O2's.
            {R"({"aliases":[{"id":"o1","path":"structure.atom_sites[O1].adp_iso"},{"id":"o2","path":"structure.atom_sites[O2].adp_iso"},
                {"id":"o3","path":"structure.atom_sites[O3].adp_iso"}],
                "constraints":[{"id":"tie_O1","expression":"o1 = o3","enabled":true},
                {"id":"tie_O2","expression":"o2 = tie_O1","enabled":true}]})", "constraints[1].expression", "tie_O1"},
            {R"({"aliases":[{"id":"a","path":"structure.atom_sites[Co1].biso"}],"constraints":[]})", "aliases[0].path", ""},
            {R"({"aliases":[{"id":"a","path":"structure.atom_sites[O1].adp_iso"},{"id":"a","path":"structure.atom_sites[O2].adp_iso"}],
                "constraints":[]})", "aliases[1].id", ""},
            {R"({"aliases":[{"id":"a","path":"structure.atom_sites[O1].adp_iso"},{"id":"b","path":"structure.atom_sites[O2].adp_iso"}],
                "constraints":[{"id":"t","expression":"b == a +","enabled":true}]})", "constraints[0].expression", ""},
        };
        for (const auto& [arguments, field, reason] : refused) {
            const auto message = refusal(arguments);
            QVERIFY2(message.starts_with(std::string(field) + ":"), (std::string(field) + " <- " + message).c_str());
            QVERIFY2(message.find(reason) != std::string::npos, message.c_str());
            QVERIFY2(message.find("list_parameters") != std::string::npos, message.c_str());
            QVERIFY2(message.size() < edi::assistant::Limits::error_bytes, message.c_str());
        }
    }
    // A batch with several faults is refused for the first one: the texts of the aliases, those of the constraints,
    // a project without a structure, each alias (its path before its id), then the ids of the constraints. Each case
    // below holds two faults next to each other in that order, which is the present one; the message starts with the
    // field that holds the earlier fault.
    void relationAppendNamesTheFirstFault() {
        using Aliases = std::vector<edi::assistant::detail::NativeAliasInput>;
        using Constraints = std::vector<edi::assistant::detail::NativeConstraintInput>;
        const auto open = [] { return edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20/project"); };
        const auto refusal = [](edi::Project& project, const Aliases& aliases, const Constraints& constraints) -> std::string {
            try {
                (void)edi::assistant::detail::prepare_relation_append(project, aliases, constraints);
            } catch (const edi::assistant::detail::Refusal& refused) {
                return refused.what();
            }
            return "accepted";
        };
        const std::string o1 = "structure.atom_sites[O1].adp_iso", o2 = "structure.atom_sites[O2].adp_iso";
        const std::string longer(edi::assistant::Limits::id_bytes + 1, 'a');
        // The project declares the alias biso_Co1 and the constraint biso_Co2 already.
        struct Faulty {
            Aliases aliases;
            Constraints constraints;
            std::string start;
        };
        const std::vector<Faulty> refused{
            {{}, {}, "Supply at least one alias or constraint"},
            {{{"", longer}}, {}, "aliases[0].id:"},
            {{{"a", longer}}, {{"", "a = b", true}}, "aliases[0].path:"},
            {{{"a", "nowhere"}}, {{"\xff", "", true}}, "constraints[0].id:"},
            {{{"a", "nowhere"}}, {{"t", "", true}}, "constraints[0].expression:"},
            {{{"biso_Co1", "nowhere"}}, {}, "aliases[0].path:"},
            {{{"biso_Co1", o1}, {"b", "nowhere"}}, {}, "aliases[0].id:"},
            {{{"a", o1}, {"a", o2}}, {{"biso_Co2", "a = biso_Co1", true}}, "aliases[1].id:"},
            {{{"a", o1}}, {{"t", "a = biso_Co1", true}, {"t", "a = +", true}}, "constraints[1].id:"},
            {{}, {{"biso_Co2", "+", true}}, "constraints[0].id:"},
        };
        for (const auto& [aliases, constraints, start] : refused) {
            auto project = open();
            const auto message = refusal(project, aliases, constraints);
            std::string shown = start;
            shown += " <- ";
            shown += message;
            QVERIFY2(message.starts_with(start), shown.c_str());
        }
        auto empty = open();
        empty.structures.clear();
        QVERIFY(refusal(empty, {{"a", ""}}, {}).starts_with("aliases[0].path:"));
        QVERIFY(refusal(empty, {{"a", "nowhere"}}, {}).find("require a structure") != std::string::npos);
        // A parameter of a phase that is switched off is not one a path can name.
        auto off = open();
        off.experiment().linked_structures[0]->enabled = false;
        QVERIFY(refusal(off, {{"a", o1}}, {}).starts_with("aliases[0].path:"));
    }
    // A relation added on a scan keeps its Shared names and point starts.
    void relationAppendKeepsScanSharedAndStarts() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_latp_scan-4f/project");
        auto& scan = project.sequential_fit;
        std::string shared_name, start_name;
        for (const auto& slot : edi::named_slots(project)) {
            if (shared_name.empty() && slot.unique_name.ends_with(".cell.length_a")) shared_name = slot.unique_name;
            if (start_name.empty() && slot.unique_name.ends_with(".cell.length_c")) start_name = slot.unique_name;
        }
        QVERIFY(!shared_name.empty() && !start_name.empty());
        auto shared = std::make_shared<edi::ParametricSharedParameter>();
        shared->parameter_unique_name = shared_name;
        scan.shared.push_back(shared);
        auto start = std::make_shared<edi::ParametricFitStart>();
        start->point = std::string("point-2");
        start->parameter_unique_name = start_name;
        start->value = 8.5;
        scan.starts.push_back(start);
        const auto before = edi::capture_relations(project);
        QCOMPARE(before.shared.size(), std::size_t(1));
        QCOMPARE(before.starts.size(), std::size_t(1));
        std::string path;
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.path.ends_with(".adp_iso")) { path = entry.path; break; }
        QVERIFY(!path.empty());
        const auto arguments = QJsonObject{{"aliases", QJsonArray{QJsonObject{{"id", "b1"}, {"path", QString::fromStdString(path)}}}},
                                           {"constraints", QJsonArray{}}};
        std::vector<std::pair<std::string, bool>> flags;
        auto edit = edi_app::assistant_native_edit(project, QStringLiteral("add_relations"), arguments, flags);
        if (!edit) QFAIL("add_relations was refused");
        (*edit)();
        const auto after = edi::capture_relations(project);
        QCOMPARE(after.aliases.size(), before.aliases.size() + 1);
        QCOMPARE(after.shared, before.shared);
        QCOMPARE(after.starts.size(), before.starts.size());
        QCOMPARE(after.starts.front().point, before.starts.front().point);
        QCOMPARE(after.starts.front().unique_name, before.starts.front().unique_name);
        QCOMPARE(after.starts.front().value, before.starts.front().value);
    }
    // A tie that makes a Shared parameter dependent drops its Shared row, as the ordinary editor does (ADR-0116).
    void relationAppendDropsASharedRowItMakesDependent() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_latp_scan-4f/project");
        std::string a, c;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (a.empty() && entry.path.ends_with("cell.length_a")) a = entry.path;
            if (c.empty() && entry.path.ends_with("cell.length_c")) c = entry.path;
        }
        std::string shared_name;
        for (const auto& slot : edi::named_slots(project))
            if (shared_name.empty() && slot.unique_name.ends_with(".cell.length_a")) shared_name = slot.unique_name;
        QVERIFY(!a.empty() && !c.empty() && !shared_name.empty());
        auto shared = std::make_shared<edi::ParametricSharedParameter>();
        shared->parameter_unique_name = shared_name;
        project.sequential_fit.shared.push_back(shared);
        const auto arguments = QJsonObject{
            {"aliases", QJsonArray{QJsonObject{{"id", "la"}, {"path", QString::fromStdString(a)}},
                                   QJsonObject{{"id", "lc"}, {"path", QString::fromStdString(c)}}}},
            {"constraints", QJsonArray{QJsonObject{{"id", "tie_a"}, {"expression", "la = lc"}, {"enabled", true}}}}};
        std::vector<std::pair<std::string, bool>> flags;
        auto edit = edi_app::assistant_native_edit(project, QStringLiteral("add_relations"), arguments, flags);
        if (!edit) QFAIL("add_relations was refused");
        (*edit)();
        QVERIFY(edi::capture_relations(project).shared.empty());
    }
    void denseFixedBackgroundDoesNotCrowdOutProjectContext() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lab6-echidna_fcj-asymmetry/project");
        auto& anchors = project.experiment().background;
        QCOMPARE(anchors.size(), std::size_t(3194));
        anchors.back()->intensity.free = true;
        edi::work::Worker worker([](const edi::work::Delivery&) {});
        edi::assistant::Controller assistant(worker, {});
        QVERIFY(assistant.attach(&project, "fcj").ok);

        const auto selection = QJsonDocument::fromJson(QByteArray::fromStdString(assistant.selected_file_context())).object();
        QVERIFY(selection.value("files").isArray());
        QVERIFY(selection.value("files").toArray().isEmpty());
        const QByteArray context = QByteArray::fromStdString(assistant.context());
        const auto dataset = QJsonDocument::fromJson(context).object().value("datasets").toArray().at(0).toObject();
        const auto background = dataset.value("background").toObject();
        QCOMPARE(background.value("fixed_anchors_omitted").toInt(), 3193);
        QCOMPARE(background.value("anchors").toArray().size(), 1);
        const auto page = edi_app::assistant_data::background(project.experiment(), 3192, 2);
        QCOMPARE(page.value("total").toInt(), 3194);
        const auto rows = page.value("rows").toArray();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toObject().value("position").toDouble(), anchors[3192]->position.get());
        QCOMPARE(rows.at(1).toObject().value("intensity").toDouble(), anchors[3193]->intensity.value.get());
        QCOMPARE(rows.at(1).toObject().value("free").toBool(), true);

        for (const auto& point : anchors) point->intensity.free = true;
        // A large scientific context is sent whole, and the selected files can still change beside it.
        const QByteArray large = QByteArray::fromStdString(assistant.context());
        QVERIFY(static_cast<std::uint64_t>(large.size()) > edi::assistant::Limits::context_bytes);
        const auto complete = QJsonDocument::fromJson(large).object();
        QVERIFY(!complete.contains("error"));
        const auto every = complete.value("datasets").toArray().at(0).toObject().value("background").toObject();
        QCOMPARE(every.value("anchors").toArray().size(), 3194);
        QCOMPARE(every.value("fixed_anchors_omitted").toInt(), 0);
        const auto files = [&] {
            return QJsonDocument::fromJson(QByteArray::fromStdString(assistant.selected_file_context())).object().value("files").toArray();
        };
        const auto added = assistant.update_selected_files("files", 0, {{"note", "note.txt", {'h', 'i'}}}, {});
        QVERIFY2(added.ok, added.value.c_str());
        QCOMPARE(files().size(), 1);
        const auto removed = assistant.update_selected_files("files", 1, {}, {"note"});
        QVERIFY2(removed.ok, removed.value.c_str());
        QVERIFY(files().isEmpty());
    }

    void jointSequenceKeepsTheProjectsAliases() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ho2bacuo5-wish/project");
        // The example starts from its tutorial values, far from the fit, with a short iteration limit.
        project.minimizer_max_iterations = edi::default_max_iterations();
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        bool kept = false;
        const auto before = project.aliases.size();
        edi::FitSequenceCallbacks callbacks;
        callbacks.should_cancel = [&] { return kept; };
        callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) {
            if (kept || (stage.status != "accepted" && stage.status != "reduced")) return;
            kept = true;
        };
        const auto report = edi::run_fit_sequence(project, byStages(project), callbacks);
        QVERIFY2(kept, report.reason.c_str());
        QCOMPARE(project.aliases.size(), before);
        // A stopped run has no result, so it says of no dataset where the result fits badly.
        for (const auto* row : report.in_order()) QVERIFY2(row->residual_windows.empty(), row->name.c_str());
    }

    // Where each pattern fits badly is said once, of the result the project has: beside the last step that was kept, not
    // the last one tried.
    void jointSequenceSaysWhereItsResultFitsBadly() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-xray-cwl_pbso4-d1a-lab/project");
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        const auto report = edi::run_fit_sequence(project, {});
        QVERIFY2(report.status == "completed", (report.status + ": " + report.reason).c_str());
        const edi::FitSequenceStageOutcome* last = nullptr;
        for (const auto& row : report.stages)
            if (row.status == "accepted" || row.status == "reduced") last = &row;
        QVERIFY(last);
        QVERIFY2(last != &report.stages.back(), "The example ends with a step that is not kept");
        for (const auto& row : report.stages)
            if (&row != last) QVERIFY2(row.residual_windows.empty(), row.name.c_str());
        QCOMPARE(project.experiments.size(), std::size_t{2});
        QCOMPARE(last->residual_windows.size(), project.experiments.size());
        // The figures are those of the patterns the project ends with, summed here.
        project.calculate();
        for (std::size_t bank = 0; bank < project.experiments.size(); ++bank) {
            const auto told = QJsonDocument::fromJson(QByteArray::fromStdString(last->residual_windows.at(bank))).object();
            QCOMPARE(told.value("dataset_id").toString().toStdString(), std::string(project.experiments[bank]->name.value()));
            const auto pattern = edi::capture_pattern(project, bank);
            QVERIFY(pattern.x && pattern.meas && pattern.su && pattern.calc);
            double sum = 0;
            int points = 0;
            for (std::size_t i = 0; i < pattern.x->size(); ++i) {
                const double x = (*pattern.x)[i];
                const double residual = ((*pattern.meas)[i] - (*pattern.calc)[i]) / (*pattern.su)[i];
                if (!std::isfinite(residual) || std::any_of(pattern.excluded.begin(), pattern.excluded.end(),
                                                            [&](const auto& band) { return x >= band.x_min && x <= band.x_max; })) continue;
                sum += residual * residual;
                ++points;
            }
            QVERIFY(points > 0);
            QCOMPARE(told.value("points").toInt(), points);
            const double rms = std::sqrt(sum / points), said = told.value("weighted_rms").toDouble();
            QVERIFY2(std::abs(said - rms) < 1e-6 * rms, qPrintable(QStringLiteral("%1 vs %2").arg(said).arg(rms)));
        }
    }

    // A dataset shown as its own fit left it, after another dataset's stored fit was shown, takes that fit's whole
    // record: a value only the other dataset's fit varied is no longer marked as fitted.
    void aFittedViewForgetsTheOtherDatasetsValues() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        const auto fitted = std::make_shared<const edi::Project>(project);
        const std::string scale = edi::named_parameters(project).front().unique_name;
        const auto& measured = project.experiment().data;
        if (!measured) QFAIL("the example has its data");
        const edi::PdDataBase data = *measured;
        edi::detail::ScanViewValues values;
        values.push_back({scale, 1.0, edi::Uncertainty(0.1), std::nullopt, true});
        edi::Edit::scan_view(project, project.experiment(), values, data)();
        QVERIFY(edi::shown_fitted(project.fit_result, scale));
        edi::Edit::fitted_view(project, project.experiment(), fitted, data, "other.xye", 0)();
        QVERIFY(!edi::shown_fitted(project.fit_result, scale));
    }

    // A caller of the sequence itself that stops it during the fit of everything gets a cancelled report and its project
    // as it was, not what the last group left.
    void stopDuringTheLastFitKeepsTheProject() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        std::map<std::string, double> before;
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.parameter) before[entry.path] = entry.parameter->value.get();
        edi::FitSequenceRun run(project, byStages(project));
        run.begin();
        while (!run.finished() && run.next_name() != "everything") run.run_fit(project);
        QVERIFY2(!run.finished(), "the run reached no fit of everything");
        edi::FitSequenceCallbacks callbacks;
        callbacks.should_cancel = [] { return true; };
        run.run_fit(project, callbacks);
        QVERIFY(run.finished());
        const auto& report = run.report();
        QCOMPARE(QString::fromStdString(report.status), QStringLiteral("cancelled"));
        QVERIFY(report.project_restored);
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.parameter) QCOMPARE(entry.parameter->value.get(), before.at(entry.path));
    }

    // A new project as the assistant's intake builds it: the structure, one D20 experiment made for it with the file's
    // points, the owner's wavelength (1.87 Å) and low angles excluded (0-5.395°), nothing free, no relation.
    static edi::Project intake(const QString& dir, const edi::Structure& structure, const std::string& data) {
        auto project = edi::empty_project("cosio", "");
        project.path = dir.toStdString();
        project.metadata.path = project.path;
        edi::Edit::add_structure(project, structure)();
        const std::string id(project.structures.back()->name.value());
        auto loaded = edi::experiment_with_plain_data(edi::simulation_experiment("d20", {}, id), data, false);
        loaded.experiment.instrument.setup_wavelength->value = 1.87;
        loaded.experiment.excluded_regions = edi::excluded_region_rows({{0.0, 5.395}});
        edi::Edit::create_experiment(project, std::move(loaded.experiment))();
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        return project;
    }

    // Co2SiO4 from its starting values, nothing free and no tie: Co1's Biso is poorly fixed. The run goes on past it, and
    // whatever a group holds or finds below zero is named.
    void sequenceGoesOnPastAPoorlyFixedAdp() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = intake(project_dir.path(), edi::load_structure_file(EDI_SOURCE_DIR
                              "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20/project/structures/cosio.edi"),
                              EDI_SOURCE_DIR "/tests/fixtures/cosio_intake/d20_300K.xye");
        const auto report = edi::run_fit_sequence(project, {});
        for (const auto& stage : report.stages) {
            QString removed;
            for (const auto& path : stage.retry_removed) removed += QString::fromStdString(path) + " ";
            qInfo("stage %s %s chi2 %.3f -> %.3f reason %s retry_removed %s", stage.name.c_str(), stage.status.c_str(),
                  stage.chi_square_before, stage.chi_square_after, stage.reason.c_str(), qPrintable(removed));
        }
        for (const auto& parameter : report.parameters)
            if (parameter.path.find("Co1") != std::string::npos || parameter.label.find("Co1") != std::string::npos)
                qInfo("%s %s = %.4f su %.4f", parameter.path.c_str(), parameter.label.c_str(), parameter.value,
                      parameter.su.value_or(std::nan("")));
        qInfo("sequence %s %s chi2 %.3f", report.status.c_str(), report.reason.c_str(), report.reduced_chi_square);
        QVERIFY2(report.reason.find("adp_iso") == std::string::npos, report.reason.c_str());
        const auto coordinates = std::find_if(report.stages.begin(), report.stages.end(),
                                              [](const auto& stage) { return stage.name == "structure.coordinates"; });
        QVERIFY(coordinates != report.stages.end());
        QVERIFY2(coordinates->status == "accepted" || coordinates->status == "reduced", coordinates->reason.c_str());
        std::set<std::string> fitted, listed;
        for (const auto& row : report.parameters) fitted.insert(row.path);
        for (const auto& row : report.held) listed.insert(row.path);
        for (const auto& stage : report.stages)
            for (const auto& path : stage.retry_removed) {
                QVERIFY2(std::ranges::find(stage.accepted, path) == stage.accepted.end(), path.c_str());
                QVERIFY2(listed.contains(path) != fitted.contains(path), path.c_str());  // held at the end, or freed again
            }
        std::set<std::string> below;
        for (const auto& row : report.parameters)
            if (row.path.ends_with(".adp_iso") && row.value < 0) below.insert(row.path);
        std::set<std::string> warned;
        for (const auto& warning : report.warnings) warned.insert(warning.path);
        QCOMPARE(warned, below);
    }

    // The rollback line of the report table names its cause from the row's record alone. The last fit of the weak terms of
    // YAlO3/Al2O3 on SPODI held Al1's ADP again for its check and succeeded without it: the line names the check, not
    // the unrelated a0/b0 pair recorded under it. A correlation retry names the pair it removed a member of; a stage
    // that held for a check and then dropped a pair member names both.
    void heldTermsAreToldWithTheirCause() {
        edi::FitSequenceStageOutcome physical;
        physical.name = "weak_terms";
        physical.status = "accepted";
        physical.undone = true;
        physical.reason = "physical_check:adp_iso:structures[Al2O3].atom_sites[Al1].adp_iso";
        physical.pair_first = "experiment.instrument_profile.asym_bb_a0";
        physical.pair_second = "experiment.instrument_profile.asym_bb_b0";
        physical.pair_correlation = 0.912332;
        physical.chi_square_trial = 9.731473;
        physical.retry_removed = {"structures[Al2O3].atom_sites[Al1].adp_iso"};
        auto correlation = physical;
        correlation.name = "profile.shape";
        correlation.status = "reduced";
        correlation.reason.clear();
        correlation.pair_first = "experiments[wish_2_9].instrument_profile.asym_alpha0";
        correlation.pair_second = "experiments[wish_2_9].instrument_profile.asym_alpha1";
        correlation.pair_correlation = -0.991059;
        correlation.retry_removed = {correlation.pair_second};
        correlation.chi_square_trial = 14.81;
        auto mixed = physical;
        mixed.name = "structure.displacements";
        mixed.status = "reduced";
        mixed.retry_removed = {"structures[Al2O3].atom_sites[Al1].adp_iso", physical.pair_second};
        edi::FitSequenceReport report;
        report.status = "completed";
        report.result.emplace();
        report.stages = {correlation, mixed, physical};
        // The row gives the cause, the pair is told by itself, and what is held for them follows.
        const auto text = QString::fromStdString(edi::fit_sequence_report_text(report));
        QVERIFY2(!text.contains("Undid trial"), qPrintable(text));
        const auto rows = text.section("\nprofile.shape", 1).split('\n', Qt::SkipEmptyParts);
        const auto after = [&](const QString& start) {
            const auto at = std::find_if(rows.begin(), rows.end(), [&](const auto& line) { return line.startsWith(start); });
            return QStringList(at, rows.end());
        };
        const auto held = [](const edi::FitSequenceStageOutcome& row) {
            QStringList names;
            for (const auto& path : row.retry_removed) names << QString::fromStdString(path);
            return "  Held " + names.join(", ");
        };
        const auto reason = QString::fromStdString(physical.reason);
        QVERIFY2(!rows.first().contains("physical_check"), qPrintable(text));
        QCOMPARE(rows.value(1), QStringLiteral("  Strongest pair experiments[wish_2_9].instrument_profile.asym_alpha0 / "
                                               "experiments[wish_2_9].instrument_profile.asym_alpha1 (-0.991059)"));
        QCOMPARE(rows.value(2), held(correlation));
        for (const auto* row : {&mixed, &physical}) {
            const auto lines = after(QString::fromStdString(row->name));
            QVERIFY2(!lines.isEmpty() && lines.first().endsWith(reason), qPrintable(text));
            QCOMPARE(lines.value(1), QStringLiteral("  Strongest pair experiment.instrument_profile.asym_bb_a0 / experiment.instrument_profile.asym_bb_b0 (0.912332)"));
            QCOMPARE(lines.value(2), held(*row));
        }
    }

    // Magnetic mode amplitudes, every one at 0: the staged fit's magnetic stage fits them, and a plain Fit with them
    // free moves them too (dI/dA is 0 at 0, so the fit seeds a start), never leaving them at 0.
    void magneticModesFitFromZero_data() {
        QTest::addColumn<bool>("cosio");
        QTest::addColumn<bool>("staged");
        // The owner's case: ISODISTORT's Co2SiO4 model (4 mGM1+ modes, all 0) and the 2 K D20 points.
        QTest::newRow("Co2SiO4 2 K staged") << true << true;
        QTest::newRow("Co2SiO4 2 K plain") << true << false;
        QTest::newRow("CeB6 plain") << false << false;
    }
    void magneticModesFitFromZero() {
        QFETCH(bool, cosio);
        QFETCH(bool, staged);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        edi::Project project;
        if (cosio) {
            project = intake(project_dir.path(),
                             edi::load_structure_file(EDI_SOURCE_DIR "/data/collection/structures/cosio-magnetic.cif"),
                             EDI_SOURCE_DIR "/tests/fixtures/cosio_intake/d20_2K.xye");
        } else {
            project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ceb6-d20/project");
            project.path = project_dir.path().toStdString();
            project.metadata.path = project.path;
            for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        }
        std::vector<std::string> modes;
        for (auto& entry : edi::parameter_entries(project)) {
            if (entry.category != "iso_magneticmode" || !entry.parameter) continue;
            entry.parameter->value = 0.0;
            if (!staged) entry.parameter->free = true;
            modes.push_back(entry.path);
        }
        QVERIFY(!modes.empty());
        if (staged) {
            const auto report = edi::run_fit_sequence(project, {});
            const auto magnetic = std::find_if(report.stages.begin(), report.stages.end(),
                                               [](const auto& stage) { return stage.name == "structure.moments"; });
            QVERIFY2(magnetic != report.stages.end(), report.reason.c_str());
            qInfo("magnetic stage %s chi2 %.3f -> %.3f, %zu tried", magnetic->status.c_str(),
                  magnetic->chi_square_before, magnetic->chi_square_after, magnetic->tried.size());
            QCOMPARE(magnetic->tried.size(), modes.size());
            QVERIFY2(magnetic->status == "accepted" || magnetic->status == "reduced", magnetic->reason.c_str());
            if (cosio) {
                // Both Lorentzian terms are tried, and what a group holds is named: by its reason, its pair or the report.
                std::set<std::string> lorentzian;
                for (const auto& stage : report.stages) {
                    qInfo("stage %s %s reason %s", stage.name.c_str(), stage.status.c_str(), stage.reason.c_str());
                    for (const auto& path : stage.tried)
                        if (path.find(".broad_lorentz_") != std::string::npos) lorentzian.insert(path);
                    // An accepted row has no reason to give: what the run then holds for good, the report's list has, and a
                    // sentence at the end names it.
                    for (const auto& path : stage.retry_removed) {
                        const auto held = std::find_if(report.held.begin(), report.held.end(),
                                                       [&](const auto& term) { return term.path == path; });
                        QVERIFY2(stage.reason.find(path) != std::string::npos || stage.pair_first == path ||
                                     stage.pair_second == path || (stage.status == "accepted" && held != report.held.end()),
                                 path.c_str());
                    }
                }
                QCOMPARE(lorentzian.size(), std::size_t(2));
                // Co1's B would be below zero: held at 0, and the user reads which one it is.
                const auto cobalt = std::find_if(report.held.begin(), report.held.end(), [](const auto& term) {
                    return term.path == "structure.atom_sites[Co1_1].adp_iso";
                });
                QVERIFY(cobalt != report.held.end());
                QCOMPARE(cobalt->value, 0.0);
                QVERIFY(cobalt->fitted.value_or(0.0) < 0.0);
                // Every term held because its fitted value cannot be is named in a sentence. A term that is only weak has
                // its place in the list.
                for (const auto& term : report.held) {
                    if (!term.fitted) continue;
                    const auto row = term.path.find('['), end = term.path.find(']');
                    const std::string name = row == std::string::npos ? term.path.substr(term.path.rfind('.') + 1)
                                                                      : term.path.substr(row + 1, end - row - 1);
                    QVERIFY2(std::any_of(report.hints.begin(), report.hints.end(),
                                         [&](const std::string& hint) {
                                             return hint.find(name) != std::string::npos &&
                                                    hint.find("eld at") != std::string::npos;
                                         }),
                             term.path.c_str());
                }
            }
        } else {
            // The plain Fit fits exactly what is free, here the modes alone on the intake's nuclear model: they must
            // leave 0 and the fit converge, but nothing ties them to FullProf's answer, which needs the refined model.
            const auto result = project.fit({});
            QVERIFY(result.converged);
        }
        bool moved = false;
        for (auto& entry : edi::parameter_entries(project))
            if (entry.category == "iso_magneticmode" && entry.parameter) {
                qInfo("%s = %.4f", entry.path.c_str(), entry.parameter->value.get());
                moved = moved || entry.parameter->value.get() != 0.0;
            }
        QVERIFY(moved);
        if (!cosio || !staged) return;
        // Neither Lorentzian term ends below 0, nor the width X tan + Y / cos, which is monotone in theta, so its ends
        // over the fitted range (5.395 degrees to the last point) bound it.
        double x = 0, y = 0;
        for (auto& entry : edi::parameter_entries(project))
            if (entry.block_kind == "experiment" && entry.parameter) {
                if (entry.name == "broad_lorentz_x") x = entry.parameter->value.get();
                if (entry.name == "broad_lorentz_y") y = entry.parameter->value.get();
            }
        const auto& data = project.experiment().data;
        if (!data) QFAIL("the experiment has no data");
        const auto axis = data->axis();
        qInfo("Lorentz X = %.4f, Y = %.4f", x, y);
        QVERIFY(x >= 0 && y >= 0);
        for (const double two_theta : {5.395, axis.back()}) {
            const double theta = two_theta / 2 * std::numbers::pi / 180;
            QVERIFY2(x * std::tan(theta) + y / std::cos(theta) >= 0, qPrintable(QString::number(two_theta)));
        }
        // FullProf's fit of the same pattern (the 2.3 K case provenance): Co1 (1.01, 3.02,
        // 0.0) and Co2 (0, 2.62, 0) μB. This intake differs from that project (form factor, background, profile), so a
        // component counts within 0.4 μB; Co1's Mz is left out, as powder data barely set it. The overall sign is free.
        const std::map<std::pair<std::string, std::string>, double> fullprof{
            {{"Co1_1", "crystalaxis_x"}, 1.01}, {{"Co1_1", "crystalaxis_y"}, 3.02}, {{"Co2_1", "crystalaxis_y"}, 2.62}};
        std::size_t compared = 0;
        for (auto& entry : edi::parameter_entries(project)) {
            if (entry.category != "atom_site_moment" || !entry.parameter) continue;
            const auto reference = fullprof.find({entry.row_label, entry.name});
            if (reference == fullprof.end()) continue;
            const double value = entry.parameter->value.get();
            qInfo("%s.%s = %.3f, FullProf %.2f", entry.row_label.c_str(), entry.name.c_str(), value, reference->second);
            QVERIFY2(std::abs(std::abs(value) - reference->second) < 0.4, entry.path.c_str());
            ++compared;
        }
        QCOMPARE(compared, fullprof.size());
    }

    // A shown staged fit on a single crystal: a reflection left out, the merge mode changed or the measured table
    // replaced between stages changes what the fits read, so the job refuses to take the live project as the one its stages fitted.
    void sequenceRebaseRefusesAChangedReflectionSelection_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("reflection left out") << "excluded";
        QTest::newRow("merge mode") << "merge";
        QTest::newRow("intensities replaced") << "intensities";
        QTest::newRow("sigmas replaced") << "sigmas";
    }
    void sequenceRebaseRefusesAChangedReflectionSelection() {
        QFETCH(QString, change);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/sc-neut-cwl_tb2ti2o7-heidi/project");
        live.path = project_dir.path().toStdString();
        live.metadata.path = live.path;
        const auto options = byStages(live);
        QObject owner;
        edi::work::Worker worker([&owner](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
        });
        edi::FitJob job(live, worker, {});
        QVERIFY(job.begin_sequence(options));
        bool ended = false;
        QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>&) { ended = true; }));
        QTRY_VERIFY_WITH_TIMEOUT(ended && job.sequence_accepted(), 120000);
        QVERIFY2(job.rebase_sequence({}, false), "Nothing changed yet: the live project is the one the stage fitted");
        auto& experiment = live.experiment();
        if (change == "excluded") edi::Edit::toggle_excluded_reflection(live, experiment, 1, 1, 1)();
        else if (change == "merge")
            edi::Edit::reflns_merge(experiment, experiment.reflns_merge == "laue_class" ? "none" : "laue_class")();
        else {
            // A new table on the same reflections and wavelengths, as a re-read file brings it.
            auto table = present(experiment.reflections);
            auto column = change == "intensities" ? table.intensity_meas.get() : table.intensity_meas_su.get();
            for (double& value : column) value *= 1.5;
            if (change == "intensities") table.intensity_meas = column;
            else table.intensity_meas_su = column;
            experiment.reflections = table;
        }
        QVERIFY(!job.rebase_sequence({}, false));
        QVERIFY(job.abandon_sequence());
    }

    void shownAutoFitChangesNoValueSilently_data() {
        QTest::addColumn<bool>("ticked");
        QTest::addColumn<bool>("sets");
        QTest::addColumn<bool>("undoes");
        QTest::addColumn<QStringList>("known");  // what differs today, no more and no less
        QTest::addColumn<QStringList>("given");  // which fit gets the scales of which fit of the scales, and whose
        const QStringList none;
        const QString yap = "experiment.linked_structures[Al2O3].scale experiment.linked_structures[YAlO3].scale";
        const QString one = "experiments[expt_n2].linked_structures[austenite].scale", two = "experiments[expt_n2].linked_structures[ferrite].scale";
        const QString three = "experiments[expt_s2].linked_structures[austenite].scale", four = "experiments[expt_s2].linked_structures[ferrite].scale";
        const QString beer = QStringList{one, two, three, four}.join(' '), austenite = one + ' ' + three;
        const QString heidi = "experiments[heidi_2k5].linked_structures[cosio_2k5].scale experiments[heidi_300k].linked_structures[cosio_300k].scale "
                              "experiments[heidi_55k].linked_structures[cosio_55k].scale";
        QTest::newRow("sc-neut-cwl_cosio-heidi") << false << true << true << none << QStringList{"fit 1 to fit 2, structure.scale: " + heidi};
        QTest::newRow("pd-neut-cwl_lbco-hrpt") << false << true << false << none << none;
        QTest::newRow("pd-neut-cwl_cosio-d20_2k") << false << true << true << none << none;
        QTest::newRow("pd-neut-cwl_y2o3-spodi") << false << true << true << none << none;
        QTest::newRow("pd-neut-tof_si-sepd") << false << true << true << none << none;
        QTest::newRow("pd-neut-cwl_pbso4_beba-asymmetry") << true << true << true << none << none;
        QTest::newRow("pd-neut-cwl_yap-spodi_3k") << true << true << true << none << QStringList{"fit 1 to fit 2, first_fit: " + yap, "fit 1 to fit 3, structure.scale: " + yap};
        QTest::newRow("pd-neut-tof_ferrite-austenite-beer") << false << true << true << none << QStringList{"fit 1 to fit 2, profile.cell: " + beer, "fit 1 to fit 17, everything: " + beer};
        // The user keeps the scale of one phase.
        QTest::newRow("pd-neut-tof_ferrite-austenite-beer, ferrite held") << true << true << true << none
            << QStringList{"fit 1 to fit 2, first_fit: " + austenite, "fit 1 to fit 3, structure.scale: " + austenite};
        // A chosen Lorentzian width that starts positive and that the second try holds at zero.
        QTest::newRow("pd-neut-cwl_lamn-3t2") << true << true << true << none << none;
    }
    // Between two fits of a shown Auto fit a value changes only by the Undo or by a step that sets it, and the solver begins
    // from what was shown at the click.
    void shownAutoFitChangesNoValueSilently() {
        QFETCH(bool, ticked);
        QFETCH(bool, sets);
        QFETCH(bool, undoes);
        QFETCH(QStringList, known);
        QFETCH(QStringList, given);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        const auto name = QString::fromUtf8(QTest::currentDataTag()).section(QStringLiteral(", "), 0, 0).toStdString();
        auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/" + name + "/project");
        live.path = project_dir.path().toStdString();
        live.metadata.path = live.path;
        if (!ticked)
            for (const auto& slot : edi::named_slots(live)) slot.parameter->free = false;
        if (std::string(QTest::currentDataTag()).ends_with("ferrite held"))
            for (const auto& entry : edi::parameter_entries(live))
                if (entry.parameter && entry.path.ends_with("linked_structures[ferrite].scale")) entry.parameter->free = false;
        edi::Parameter* width = nullptr;
        if (QTest::currentDataTag() == std::string("pd-neut-cwl_lamn-3t2")) {
            for (const auto& entry : edi::parameter_entries(live))
                if (entry.parameter && entry.path == "experiment.instrument_profile.broad_lorentz_y") width = entry.parameter;
            QVERIFY(width);
            width->value = 0.05;
            width->free = true;
        }
        // The app has the pattern, and with it an automatic background, before any fit.
        auto pattern = edi::snapshot_for_work(live);
        edi::publish(live, edi::calculate(pattern, edi::work::CancelToken{}));
        auto quiet = live;
        const auto told = edi::run_fit_sequence(quiet, {});
        const auto screen = edi_test::play_staged_fit(live, {});
        QCOMPARE(screen.report.status, std::string("completed"));
        // Shown or not, the same end. Of ticked boxes the shown run fits its way back to the first attempt, close to the same.
        QVERIFY(std::abs(screen.report.reduced_chi_square - told.reduced_chi_square) <= (ticked ? 1e-6 * told.reduced_chi_square : 0.0));
        for (std::size_t i = 0; !ticked && i < std::max(told.stages.size(), screen.report.stages.size()); ++i) {
            const auto& one = told.stages.at(i);
            const auto& other = screen.report.stages.at(i);
            QCOMPARE(other.name, one.name);
            QCOMPARE(other.fits.size(), one.fits.size());
            for (std::size_t j = 0; j < one.fits.size(); ++j) QVERIFY(other.fits[j].chi_square == one.fits[j].chi_square);
        }
        QStringList differs;
        for (const auto& line : screen.unexplained) {
            QString row = QString::fromStdString(line);
            differs << row.remove(QRegularExpression("( [-+.e0-9]+)? -> \\S+$"));
        }
        QCOMPARE(differs, known);
        QStringList took;
        for (const auto& line : screen.took) took << QString::fromStdString(line);
        QCOMPARE(took, given);
        QCOMPARE(screen.unseen, 0);
        QCOMPARE(!screen.set.empty(), sets);
        QCOMPARE(screen.undos > 0, undoes);
        if (!width) return;
        QCOMPARE(screen.report.held.size(), std::size_t(1));
        QCOMPARE(screen.report.held.front().path, std::string("experiment.instrument_profile.broad_lorentz_y"));
        QCOMPARE(screen.report.held.front().value, 0.0);
    }

    // The checks above fail where the scales do not reach their fit, reach another one, or the last Undo is missing. And a fit of
    // the scales that is the last fit and is refused: its Undo goes to its click, and the values the run keeps are set after it.
    void playbackSeesItsFaults_data() {
        QTest::addColumn<int>("kind");
        QTest::addColumn<int>("refuse");
        QTest::addColumn<QStringList>("given");  // to which fits the scales go, in the first and second attempt
        QTest::addColumn<QString>("says");
        using Fault = edi_test::StagedFitFault;
        const QString yap = "pd-neut-cwl_yap-spodi_3k", heidi = "sc-neut-cwl_cosio-heidi";
        const QStringList all{"fit 1 to fit 2", "fit 8 to fit 9", "fit 10 to fit 11", "fit 12 to fit 13"};
        QTest::addRow("%s, not set", qPrintable(yap)) << int(Fault::Lost) << 0 << QStringList{} << "fit 2, first_fit first: experiment.linked_structures[Al2O3].scale";
        QTest::addRow("%s, set for a later fit", qPrintable(yap)) << int(Fault::Elsewhere) << 0 << QStringList{"fit 1 to fit 4"} << "fit 2, first_fit first: experiment.linked_structures[Al2O3].scale";
        QTest::addRow("%s, no last Undo", qPrintable(heidi)) << int(Fault::NoLastUndo) << 0 << all << "the last undo: missing";
        QTest::addRow("%s, the last refused", qPrintable(heidi)) << int(Fault::None) << 12 << all.first(3) << QString();
    }
    void playbackSeesItsFaults() {
        QFETCH(int, kind);
        QFETCH(int, refuse);
        QFETCH(QStringList, given);
        QFETCH(QString, says);
        const auto name = QString::fromUtf8(QTest::currentDataTag()).section(QStringLiteral(", "), 0, 0).toStdString();
        auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/" + name + "/project");
        auto pattern = edi::snapshot_for_work(live);
        edi::publish(live, edi::calculate(pattern, edi::work::CancelToken{}));
        const auto screen = edi_test::play_staged_fit(live, {}, {static_cast<edi_test::StagedFitFault::Kind>(kind), refuse});
        QCOMPARE(screen.report.status, std::string("completed"));
        QStringList took;
        for (const auto& line : screen.took) took << QString::fromStdString(line.substr(0, line.find(',')));
        QCOMPARE(took, given);
        if (says.isEmpty()) {
            QVERIFY2(screen.unexplained.empty(), screen.unexplained.empty() ? "" : screen.unexplained.front().c_str());
            QCOMPARE(screen.fits, refuse);
        } else QVERIFY(std::ranges::any_of(screen.unexplained, [&](const auto& line) { return line.starts_with(says.toStdString()); }));
    }

    // Every click has its row in the report, the fit of the scales that the engine refuses included. Its result is no result:
    // nothing is shown of it and the next fit begins where it was clicked.
    void refusedScaleFitHasItsRow_data() {
        QTest::addColumn<int>("which");  // of its fits of the scales
        QTest::newRow("pd-neut-cwl_yap-spodi_3k") << 1;
        // The scales alone before a dataset's second attempt, and before the last one's, after which no fit follows.
        QTest::newRow("sc-neut-cwl_cosio-heidi") << 2;
        QTest::newRow("sc-neut-cwl_cosio-heidi, the last fit") << 4;
    }
    void refusedScaleFitHasItsRow() {
        QFETCH(int, which);
        const auto name = QString::fromUtf8(QTest::currentDataTag()).section(QStringLiteral(", "), 0, 0).toStdString();
        auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/" + name + "/project");
        edi::FitSequenceOptions options;
        options.shown = true;
        edi::FitSequenceRun run(live, options);
        run.begin();
        std::size_t clicks = 0;
        std::optional<std::size_t> refused;
        while (!run.finished()) {
            const auto next = run.next_inputs();
            QVERIFY(next);
            const auto& inputs = present(next);
            const bool refuse = inputs.kind == "scales" && --which == 0;
            edi::FitSequenceCallbacks callbacks;
            if (refuse) callbacks.on_iteration = [](const edi::IterationRecord&) { throw std::runtime_error("refused here"); };
            (void)run.run_fit(live, callbacks);
            if (refuse) {
                refused = clicks;
                const auto clicked = inputs.project;
                QVERIFY(!run.trial());
                QVERIFY(run.rejected());
                const auto back = run.returns();
                QVERIFY2(back, "The Undo goes to the project it was clicked with");
                QCOMPARE(edi_test::independent_values(const_cast<edi::Project&>(*back)), edi_test::independent_values(*clicked));
                QCOMPARE(run.finished(), std::string(QTest::currentDataTag()).ends_with("the last fit"));
            }
            ++clicks;
        }
        QVERIFY2(refused, "The run has such a fit");
        std::vector<edi::FitSequenceFit> fits;
        for (const auto& stage : run.report().stages) fits.insert(fits.end(), stage.fits.begin(), stage.fits.end());
        QCOMPARE(fits.size(), clicks);
        const auto& row = fits[present(refused)];
        QCOMPARE(row.kind, std::string("scales"));
        QVERIFY2(row.reason.starts_with("engine_refusal"), row.reason.c_str());
        QVERIFY(!std::isfinite(row.chi_square));
        QCOMPARE(run.report().status, std::string("completed"));
    }
    // With every scale and the background held there is nothing to ask the phases with: the user's fit starts at once.
    void heldScalesAskNothing() {
        auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_yap-spodi_3k/project");
        for (const auto& entry : edi::parameter_entries(live))
            if (entry.parameter) entry.parameter->free = entry.path == "structures[YAlO3].cell.length_a";
        const auto screen = edi_test::play_staged_fit(live, {});
        QCOMPARE(screen.report.status, std::string("completed"));
        QVERIFY(screen.unexplained.empty());
        QCOMPARE(screen.unseen, 0);
        QVERIFY(screen.fits > 0);
        for (const auto& stage : screen.report.stages)
            for (const auto& fit : stage.fits) QVERIFY(fit.reason != "phase_scales" && fit.kind != "scales");
        QCOMPARE(screen.report.parameters.size(), std::size_t(1));
        QCOMPARE(screen.report.parameters.front().path, std::string("structures[YAlO3].cell.length_a"));
    }

    // The "not set" mark that setting a value takes away comes back with the value, however the sequence ends.
    void shownStartComesBackWithItsMark() {
        for (const bool finishing : {false, true}) {
            QTemporaryDir project_dir;
            QVERIFY(project_dir.isValid());
            auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
            live.path = project_dir.path().toStdString();
            live.metadata.path = live.path;
            edi::Parameter* term = nullptr;
            for (const auto& entry : edi::parameter_entries(live)) {
                if (!entry.parameter) continue;
                entry.parameter->free = entry.path.ends_with(".scale");
                if (entry.path.ends_with("broad_lorentz_y")) term = entry.parameter;
            }
            QVERIFY(term);
            const double value = present(term).value.get();
            term->placeholder = true;
            QObject owner;
            edi::work::Worker worker([&owner](edi::work::Delivery delivery) {
                QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
            });
            std::optional<edi::FitReport> done;
            edi::FitJob::Hooks hooks;
            hooks.finished = [&done](const edi::FitReport& report) { done = report; };
            edi::FitJob job(live, worker, hooks);
            QVERIFY(job.begin_sequence({}));
            QVERIFY(job.rebase_sequence({}, false));
            bool ended = false;
            QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>&) { ended = true; }));
            QTRY_VERIFY_WITH_TIMEOUT(ended, 120000);
            QVERIFY2(job.show_sequence_stage(), "The fit's values are shown");
            const auto owned = job.sequence_owned();
            edi::Edit::values({{term, value + 0.25}}, &live)();
            job.sequence_wrote(owned);
            QVERIFY(!term->placeholder && term->value.get() == value + 0.25);
            if (finishing) {
                QVERIFY(job.finish_sequence());
                job.cancel();
                QTRY_VERIFY_WITH_TIMEOUT(done.has_value(), 120000);
                QCOMPARE(present(done).status, edi::FitStatus::CANCELLED);
            } else QVERIFY(job.abandon_sequence());
            QCOMPARE(term->value.get(), value);
            QVERIFY(term->placeholder);
        }
    }

    // A project without a background gets the one the standard fit estimates before its first shown fit, as rows of its
    // own, so each fit's values can be shown on it; without a result they leave again, all but an edited background.
    void shownBackgroundLeavesWithTheSequence() {
        for (const bool edited : {false, true}) {
            QTemporaryDir project_dir;
            QVERIFY(project_dir.isValid());
            auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt_start-2/project");
            live.path = project_dir.path().toStdString();
            live.metadata.path = live.path;
            auto& background = live.experiments.front()->background;
            background = {};
            QObject owner;
            edi::work::Worker worker([&owner](edi::work::Delivery delivery) {
                QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
            });
            edi::FitJob job(live, worker, {});
            QVERIFY(job.begin_sequence({}));
            QVERIFY(job.show_sequence_background());
            QVERIFY(!job.show_sequence_background());
            QVERIFY(background.size() >= 2);
            QVERIFY(!background.front()->intensity.free.get());
            QVERIFY(job.rebase_sequence({}, false));
            bool ended = false;
            QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>&) { ended = true; }));
            QTRY_VERIFY_WITH_TIMEOUT(ended, 120000);
            QVERIFY2(job.show_sequence_stage(), "The fit's values are shown");
            if (edited) background.front()->intensity.value = 123.0;
            const auto rows = background.size();
            QVERIFY(job.abandon_sequence());
            QCOMPARE(background.size(), edited ? rows : std::size_t{0});
        }
    }

    // The FCJ apertures of one profile are fitted tied: the group of the peak shape has both, its fit frees S/L alone,
    // and two apertures the user set apart leave D/L held.
    void fcjAperturesArePlannedTied() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lab6-11b-echidna_tch-fcj/project");
        edi::Parameter* dl = nullptr;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;  // nothing declared: every stage takes its own parameters
            if (entry.name == "asym_fcj_dl") dl = entry.parameter;
        }
        QVERIFY(dl);
        const auto apertures = [](const edi::FitSequencePlan& plan) {
            std::vector<std::string> found;
            for (const auto& stage : plan.stages)
                for (const auto& path : stage.paths) {
                    if (path.find("asym_fcj_") == std::string::npos) continue;
                    if (stage.name != "profile.shape") throw std::runtime_error("an aperture in the group " + stage.name);
                    found.push_back(path);
                }
            return found;
        };
        {
            const auto both = apertures(edi::plan_fit_sequence(project, {}));
            QCOMPARE(both.size(), std::size_t{2});
            // What the fit starts from is the plan's: D/L follows S/L and only S/L is fitted.
            edi::FitSequenceOptions options;
            options.subset = both;
            edi::FitSequenceRun run(project, options);
            run.begin();
            const auto next = run.next_inputs();
            QVERIFY(next.has_value());
            const auto& inputs = present(next);
            QCOMPARE(inputs.name, std::string("first_fit"));
            QCOMPARE(inputs.kind, std::string("first"));
            QCOMPARE(inputs.free.size(), std::size_t{1});
            QVERIFY2(inputs.free.begin()->ends_with("asym_fcj_sl"), inputs.free.begin()->c_str());
            QCOMPARE(inputs.project->constraints.size(), std::size_t{1});
            // S/L named by an alias of the user's, the source of a relation of theirs: no tie in the fit.
            auto related = project;
            auto alias = std::make_shared<edi::ParameterAlias>();
            alias->id = std::string("mine");
            for (const auto& slot : edi::named_slots(related))
                if (slot.unique_name.ends_with("asym_fcj_sl")) alias->parameter_unique_name = slot.unique_name;
            related.aliases.push_back(alias);
            edi::FitSequenceRun untied(related, options);
            untied.begin();
            QVERIFY(present(untied.next_inputs()).project->constraints.empty());
        }
        // Run again on a project that has the tie, but disabled, and both apertures free: they are tied once more, by
        // the same row. D/L apart from S/L is held instead.
        {
            edi::FitSequenceOptions both;
            both.subset = apertures(edi::plan_fit_sequence(project, {}));
            edi::FitSequenceRun first(project, both);
            first.begin();
            auto adopted = *present(first.next_inputs()).project;
            QCOMPARE(adopted.constraints.size(), std::size_t{1});
            adopted.constraints.front()->enabled = false;
            QTemporaryDir saved;
            edi::save_project_as(adopted, saved.filePath("released").toStdString());
            auto released = edi::load_project(saved.filePath("released").toStdString());
            QCOMPARE(released.constraints.size(), std::size_t{1});
            edi::Parameter* apart = nullptr;
            for (const auto& entry : edi::parameter_entries(released))
                if (entry.parameter && entry.name.starts_with("asym_fcj_")) {
                    entry.parameter->free = true;
                    entry.parameter->value = 0.04;
                    if (entry.name == "asym_fcj_dl") apart = entry.parameter;
                }
            QCOMPARE(apertures(edi::plan_fit_sequence(released, both)).size(), std::size_t{2});
            edi::FitSequenceRun again(released, both);
            again.begin();
            const auto next = again.next_inputs();
            const auto& inputs = present(next);
            QCOMPARE(inputs.project->constraints.size(), std::size_t{1});
            QVERIFY(inputs.project->constraints.front()->enabled.get());
            QCOMPARE(inputs.free.size(), std::size_t{1});
            QVERIFY(apart);
            apart->value = 0.05;
            const auto split = edi::plan_fit_sequence(released, both);
            QCOMPARE(apertures(split).size(), std::size_t{1});
            QVERIFY(std::any_of(split.held.begin(), split.held.end(), [](const auto& row) {
                return row.rule == "profile.shape:user_apertures" && row.path.ends_with("asym_fcj_dl") && row.value == 0.05;
            }));
        }
        // D/L set apart from S/L with neither ticked: both are the user's and stay as they are.
        dl->value = 0.05;
        {
            const auto plan = edi::plan_fit_sequence(project, {});
            QVERIFY(apertures(plan).empty());
            std::map<std::string, double> held;
            for (const auto& row : plan.held)
                if (row.rule == "profile.shape:user_apertures") held[row.path.substr(row.path.rfind('.') + 1)] = row.value;
            QCOMPARE(held.size(), std::size_t{2});
            QCOMPARE(held.at("asym_fcj_dl"), 0.05);
            const auto entries = edi::parameter_entries(project);
            const auto sl = std::ranges::find_if(entries, [](const auto& entry) { return entry.parameter && entry.name == "asym_fcj_sl"; });
            QVERIFY(sl != entries.end());
            QVERIFY(sl->parameter->value.get() != 0.05);
            QCOMPARE(held.at("asym_fcj_sl"), sl->parameter->value.get());
        }
    }

    // Two datasets with the same asymmetric profile: each one's S/L and D/L are fitted tied.
    void fcjAperturesAreTiedInEveryDataset() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lab6-11b-echidna_tch-fcj/project");
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        project.experiment().name = std::string("east");
        auto west = std::make_shared<edi::BraggPdExperiment>(project.experiment());
        west->name = std::string("west");
        project.experiments.push_back(west);
        project.fitting_mode = "joint";
        edi::FitSequenceOptions options;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;
            if (!entry.name.starts_with("asym_fcj_")) continue;
            entry.parameter->value = 0.05;
            options.subset.push_back(entry.path);
        }
        QCOMPARE(options.subset.size(), std::size_t{4});
        const auto report = edi::run_fit_sequence(project, byStages(project, options));
        QVERIFY2(report.status == "completed", (report.status + ": " + report.reason).c_str());
        const auto separate = [](const std::vector<std::string>& paths) {
            return std::any_of(paths.begin(), paths.end(), [](const auto& path) { return path.ends_with("asym_fcj_dl"); });
        };
        std::set<std::string> fitted;
        for (const auto& stage : report.stages) {
            fitted.insert(stage.tried.begin(), stage.tried.end());
            QVERIFY2(!separate(stage.tried), stage.name.c_str());
        }
        QCOMPARE(fitted.size(), std::size_t{2});  // the S/L of each dataset
    }

    void magneticOnlyScaleIsHeldOrTied() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ceb6-d20/project");
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.parameter) entry.parameter->free = false;
        auto& bank = project.experiment();
        auto& magnetic = reviewScale(bank, "ceb6_55_360");
        const auto scale_path = reviewEntry(project, &magnetic).path;
        edi::FitSequenceOptions options;
        options.subset = {scale_path};
        // ADR-0171 rule 8: the sole magnetic scale can fit when asked for and the nonzero modes are held.
        const auto modes = edi::parameter_entries(project);
        const auto nonzero = std::ranges::find_if(modes, [](const auto& entry) {
            return entry.parameter && entry.category == "iso_magneticmode" && entry.parameter->value.get() != 0.;
        });
        QVERIFY(nonzero != modes.end());
        const auto fits_scale = [&](const edi::FitSequencePlan& plan) {
            return std::ranges::any_of(plan.stages, [&](const auto& stage) {
                return std::ranges::find(stage.paths, scale_path) != stage.paths.end();
            });
        };
        const auto plan = edi::plan_fit_sequence(project, options);
        QVERIFY(fits_scale(plan));
        QVERIFY(std::ranges::find(plan.held, scale_path, &edi::FitSequenceHeld::path) == plan.held.end());
        auto free_modes = options;
        free_modes.subset.push_back(nonzero->path);
        const auto with_modes = edi::plan_fit_sequence(project, free_modes);
        const auto held = std::ranges::find(with_modes.held, scale_path, &edi::FitSequenceHeld::path);
        QVERIFY(held != with_modes.held.end());
        QCOMPARE(held->rule, std::string("structure.scale:difference_pattern"));
        QVERIFY(!fits_scale(with_modes));

        // With the parent enabled, keep the shipped D20 measurements, scale, and moments as entered.
        for (auto& link : bank.linked_structures) link->enabled = true;
        const double entered = magnetic.value.get();
        project.calculate();
        const MagneticObjective objective(edi::capture_pattern(project, 0));
        const double opening = objective.sum(objective.opened);
        auto tied = project;
        reviewScale(tied.experiment(), "ceb6_55_360").value =
            reviewScale(bank, "ceb6").value.get() * magneticReviewRatio(reviewPhase(project, "ceb6"), reviewPhase(project, "ceb6_55_360"));
        tied.calculate();
        QVERIFY(objective.sum(edi::capture_pattern(tied, 0)) > 1.02 * opening);

        auto& background = bank.background[7]->intensity;
        options.subset.push_back(reviewEntry(project, &background).path);
        const auto report = edi::run_fit_sequence(project, options);
        QVERIFY2(report.status == "completed" && report.result, (report.status + ": " + report.reason).c_str());
        QVERIFY(report.relations_added.empty());
        QCOMPARE(magnetic.value.get(), entered);
        QCOMPARE(magnetic.dependence, edi::Dependence::Independent);
        QVERIFY(!magnetic.free.get());
        QVERIFY(warnsAboutMagneticScale(report, "ceb6_55_360"));
        QCOMPARE(report.n_points, objective.observations.size());
        QCOMPARE(report.n_free, std::size_t{1});
        const double dof = static_cast<double>(report.n_points - report.n_free);
        QVERIFY(std::abs(report.reduced_chi_square_start * dof - opening) < 1e-6 * opening);
        project.calculate();
        QVERIFY(objective.sum(edi::capture_pattern(project, 0)) <= 1.02 * opening);
        QVERIFY(edi::fit_sequence_report_json(report).find("\"reduced_chi_square_start\"") != std::string::npos);
        QVERIFY(edi::fit_sequence_report_text(report).find("Reduced chi-square at the start") != std::string::npos);
    }

    // The nuclear scale held at the user's value: the magnetic one still follows it, with nothing of the two refined.
    void magneticScaleFollowsAHeldNuclearScale() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ceb6-d20/project");
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        for (auto& link : project.experiment().linked_structures) link->enabled = true;
        edi::Parameter *magnetic = nullptr, *nuclear = nullptr;
        std::set<std::string> scales;
        edi::Parameter* width = nullptr;
        edi::FitSequenceOptions options;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;
            if (entry.name == "broad_gauss_w") {
                width = entry.parameter;
                options.subset.push_back(entry.path);
            }
            if (entry.category != "linked_structure" || entry.name != "scale") continue;
            (entry.row_label == "ceb6" ? nuclear : magnetic) = entry.parameter;
            options.subset.push_back(entry.path);
            scales.insert(entry.path);
            if (entry.row_label == "ceb6") options.fixed = {entry.path};
        }
        QVERIFY(magnetic && nuclear && width);
        QCOMPARE(options.subset.size(), std::size_t{3});
        const edi::Structure* phases[2] = {nullptr, nullptr};
        for (const auto& structure : project.structures) phases[structure->name.value() == "ceb6" ? 0 : 1] = structure.get();
        const double ratio = edi::detail::cell_volume(present(phases[0])) / edi::detail::cell_volume(present(phases[1]));
        const double held = nuclear->value.get(), follows = ratio * ratio * held;
        for (auto& structure : project.structures)  // the example's difference pattern has no nuclear scattering
            if (structure->name.value() == "ceb6") structure->scattering_lengths_fm = std::map<std::string, double>{{"Ce", 4.84}, {"B", 6.65}};
        magnetic->value = follows;
        measureTheCalculatedPattern(project);
        auto& intensity = present(project.experiment().data).intensity_meas;
        auto measured = intensity.get();
        for (std::size_t i = 0; i < measured.size(); ++i)
            measured[i] += 0.01 * (static_cast<int>(i % 7) - 3);
        intensity = measured;
        magnetic->value = 3.0 * follows;
        width->value = 1.1 * width->value.get();
        project.calculate();
        const MagneticObjective objective(edi::capture_pattern(project, 0));
        const double opening = objective.sum(objective.opened);
        auto tied = project;
        reviewScale(tied.experiment(), "ceb6_55_360").value = follows;
        tied.calculate();
        QVERIFY(objective.sum(edi::capture_pattern(tied, 0)) < opening);
        const auto report = edi::run_fit_sequence(project, byStages(project, options));
        QVERIFY2(report.status == "completed", (report.status + ": " + report.reason).c_str());
        const auto scaled = [&](const std::vector<std::string>& paths) {
            return std::any_of(paths.begin(), paths.end(), [&](const auto& path) { return scales.contains(path); });
        };
        for (const auto& stage : report.stages) QVERIFY2(!scaled(stage.tried) && !scaled(stage.accepted), stage.name.c_str());
        QCOMPARE(nuclear->value.get(), held);
        QVERIFY2(std::abs(magnetic->value.get() - follows) < 1e-12 * std::abs(follows), qPrintable(QString::number(magnetic->value.get())));
        QVERIFY(magnetic->dependence == edi::Dependence::Constrained && !magnetic->free.get());
        QVERIFY(!warnsAboutMagneticScale(report, "ceb6_55_360"));
        project.calculate();
        QVERIFY(objective.sum(edi::capture_pattern(project, 0)) <= 1.02 * opening);
    }

    void magneticScaleFollowsItsParentInAutoFit_data() {
        QTest::addColumn<QString>("choice");
        for (const char* row : {"nuclear-unticked", "nuclear-held", "aliases", "magnetic-unticked",
                                "magnetic-held", "user-relation", "undone", "stopped", "plain"})
            QTest::newRow(row) << QString::fromLatin1(row);
    }

    // ADR-0171 §8: manufacture the observation from a known moment and two different cell volumes.
    void magneticScaleFollowsItsParentInAutoFit() {
        QFETCH(QString, choice);
        const bool aliases = choice == "aliases" || choice == "user-relation";
        const bool user_relation = choice == "user-relation";
        const bool magnetic_held = choice == "magnetic-unticked" || choice == "magnetic-held";
        const bool undone = choice == "undone", stopped = choice == "stopped", plain = choice == "plain";
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_nio-d20_synthetic/project");
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        project.minimizer_type = "crysta";
        // In the compensation rows the shipped user's orientation constraint must not block the moment change.
        if (!plain && !magnetic_held && !user_relation) {
            project.aliases.clear();
            project.constraints.clear();
            edi::complete_relations(project);
        }
        auto magnetic = project.structures.front();
        magnetic->scattering_lengths_fm = std::map<std::string, double>{{"Ni", 0.0}, {"O", 0.0}};
        const auto append_phase = [&](const std::string& input, double value) {
            auto phase = std::make_shared<edi::Structure>(edi::structure_from_edi_text(input, "phase.edi"));
            auto link = std::make_shared<edi::LinkedStructure>();
            link->structure_id = phase->name.value();
            link->scale.value = value;
            project.structures.push_back(std::move(phase));
            project.experiment().linked_structures.push_back(link);
            return link;
        };
        constexpr double nuclear_scale = 6.4, other_scale = 0.25;
        auto nuclear_link = append_phase(R"(data_parent
_edi.schema_version 3
_space_group.name_h_m 'F m -3 m'
_space_group.it_number 225
_cell.length_a 4.175
_cell.length_b 4.175
_cell.length_c 4.175
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Ni Ni 0 0 0 1 0.3 Biso
O O 0.5 0.5 0.5 1 0.4 Biso
)", nuclear_scale);
        // A second nuclear phase makes choosing the magnetic parent significant.
        auto other_link = append_phase(R"(data_other
_edi.schema_version 3
_space_group.name_h_m 'P m -3 m'
_space_group.it_number 221
_cell.length_a 3.9
_cell.length_b 3.9
_cell.length_c 3.9
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Cu Cu 0 0 0 1 0.3 Biso
)", other_scale);
        auto magnetic_link = project.experiment().linked_structures.front();
        auto moment = magnetic->atom_site_moment.front();
        constexpr double true_y = 0.78;
        constexpr double volume_ratio_squared = 1.0 / 64.0;  // 4.175 Å parent, 8.35 Å magnetic cell
        constexpr double true_scale = nuclear_scale * volume_ratio_squared;
        constexpr double wrong_scale = 3.0 * true_scale;
        moment->crystalaxis_x.value = true_y;
        moment->crystalaxis_y.value = true_y;
        moment->crystalaxis_z.value = -2.0 * true_y;
        magnetic_link->scale.value = true_scale;

        std::string nuclear_path, magnetic_path, moment_path;
        edi::Parameter* width = nullptr;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;
            if (entry.parameter == &nuclear_link->scale) nuclear_path = entry.path;
            if (entry.parameter == &magnetic_link->scale) magnetic_path = entry.path;
            if (entry.parameter == &moment->crystalaxis_y) moment_path = entry.path;
            if (entry.name == "broad_gauss_w") width = entry.parameter;
        }
        QVERIFY(width && !magnetic_path.empty() && !nuclear_path.empty() && !moment_path.empty());
        width->value = 0.41;
        project.calculate();
        auto& data = present(project.experiment().data);
        auto observed = data.intensity_calc.values();
        QVERIFY(observed.size() > 100 && observed.size() == data.intensity_meas.size());
        QVERIFY(std::ranges::all_of(observed, [](double sample) { return std::isfinite(sample); }));
        for (std::size_t i = 0; i < observed.size(); ++i)
            observed[i] += 0.1 * (static_cast<int>(i % 7) - 3);
        data.intensity_meas = observed;

        magnetic_link->scale.value = wrong_scale;
        const bool prove_moment_exception = choice == "nuclear-unticked";
        const bool near_compensated = prove_moment_exception || undone || stopped;
        const double given_y = near_compensated ? 1.03 * true_y / std::numbers::sqrt3 : 0.62;
        moment->crystalaxis_x.value = given_y;
        moment->crystalaxis_y.value = given_y;
        moment->crystalaxis_z.value = -2.0 * given_y;
        edi::complete_relations(project);
        const std::string user_expression = "magnetic_scale = nuclear_scale * 0.046875";
        if (aliases) {
            using namespace edi::assistant::detail;
            std::vector<NativeConstraintInput> rules;
            if (user_relation) rules.push_back({"user_magnetic_scale", user_expression, true});
            prepare_relation_append(project, {{"nuclear_scale", nuclear_path}, {"magnetic_scale", magnetic_path}}, rules)();
            edi::complete_relations(project);
        }
        const auto initial_aliases = project.aliases.size();
        const auto initial_rules = project.constraints.size();
        const auto fitted_moment = [&] {
            return std::hypot(moment->crystalaxis_x.value.get(), moment->crystalaxis_y.value.get(), moment->crystalaxis_z.value.get());
        };
        const double true_moment = std::sqrt(6.0) * true_y;

        std::vector<std::string> moment_paths;
        for (auto* component : moment->parameters())
            if (component->dependence == edi::Dependence::Independent && component->value.get() != 0.0) {
                moment_paths.push_back(reviewEntry(project, component).path);
                component->free = plain;
            }
        QVERIFY(!moment_paths.empty());
        if (plain) {
            const auto outcome = project.fit();
            QCOMPARE(outcome.status, edi::FitStatus::DONE);
            QCOMPARE(nuclear_link->scale.value.get(), nuclear_scale);
            QCOMPARE(other_link->scale.value.get(), other_scale);
            QCOMPARE(magnetic_link->scale.value.get(), wrong_scale);
            QCOMPARE(project.aliases.size(), initial_aliases);
            QCOMPARE(project.constraints.size(), initial_rules);
            QVERIFY(std::abs(fitted_moment() - true_moment / std::numbers::sqrt3) < 0.02);
            return;
        }

        edi::FitSequenceOptions options;
        options.subset = moment_paths;
        if (choice != "magnetic-unticked") options.subset.push_back(magnetic_path);
        if (choice == "magnetic-held") options.fixed.push_back(magnetic_path);
        if (choice == "nuclear-held") {
            options.subset.push_back(nuclear_path);
            options.fixed.push_back(nuclear_path);
        }
        std::optional<MagneticObjective> objective;
        double opening = 0.;
        if (prove_moment_exception) {
            project.calculate();
            objective.emplace(edi::capture_pattern(project, 0));
            opening = objective->sum(objective->opened);
            auto tied = project;
            reviewScale(tied.experiment(), "nio").value = true_scale;
            tied.calculate();
            QVERIFY(objective->sum(edi::capture_pattern(tied, 0)) > 1.02 * opening);
        }
        const auto before = edi::project_edi_files(project);
        edi::FitSequenceRun run(project, options);
        edi::FitSequenceCallbacks callbacks;
        bool iterated = false;
        if (stopped) {
            callbacks.on_iteration = [&](const edi::IterationRecord&) { iterated = true; };
            callbacks.should_cancel = [&] { return iterated; };
        }
        if (undone || stopped) {
            run.begin();
            const auto prepared = run.next_inputs();
            if (!prepared) QFAIL("The prepared sequence is waiting for its first fit");
            QCOMPARE(prepared->project->constraints.size(), initial_rules + 1);
            QCOMPARE(run.report().relations_added.size(), std::size_t{1});
            if (undone) callbacks.on_iteration = [&](const edi::IterationRecord&) {
                iterated = true;
                throw std::runtime_error("The test refuses the fit after the magnetic tie passed");
            };
        }
        const auto& report = run.finish(project, callbacks);
        if (undone || stopped) {
            if (stopped) {
                QVERIFY(iterated);
                QCOMPARE(report.status, std::string("cancelled"));
            } else {
                QVERIFY(iterated);
                QVERIFY2(std::ranges::any_of(report.in_order(), [](const auto* row) { return row->status == "undone"; }),
                         (report.status + ": " + report.reason).c_str());
            }
            QVERIFY(report.project_restored && !report.result && report.relations_added.empty());
            QCOMPARE(edi::project_edi_files(project), before);
            return;
        }

        QVERIFY2(report.status == "completed" && report.result, (report.status + ": " + report.reason).c_str());
        QCOMPARE(nuclear_link->scale.value.get(), nuclear_scale);
        QCOMPARE(other_link->scale.value.get(), other_scale);
        QVERIFY(!magnetic_link->scale.free.get());
        const auto expected_dependence = magnetic_held ? edi::Dependence::Independent : edi::Dependence::Constrained;
        QCOMPARE(magnetic_link->scale.dependence, expected_dependence);
        if (magnetic_held || user_relation) {
            QVERIFY(std::abs(magnetic_link->scale.value.get() - wrong_scale) < 1e-12);
            QVERIFY(std::abs(fitted_moment() - true_moment / std::numbers::sqrt3) < 0.02);
            QVERIFY(report.relations_added.empty());
            QCOMPARE(project.aliases.size(), initial_aliases);
            QCOMPARE(project.constraints.size(), initial_rules);
            if (magnetic_held) {
                const std::string warning = "The scale of the magnetic phase nio is held at its value in the project: its moments depend on it.";
                QCOMPARE(std::ranges::count(report.hints, warning), 1);
            } else {
                QCOMPARE(std::string(project.constraints.back()->expression.value()), user_expression);
                QVERIFY(project.constraints.back()->enabled.get());
            }
        } else {
            QVERIFY(std::abs(magnetic_link->scale.value.get() - true_scale) < 1e-12);
            QVERIFY2(std::abs(fitted_moment() - true_moment) < 0.02, qPrintable(QString::number(fitted_moment())));
            QCOMPARE(project.aliases.size(), initial_aliases + (aliases ? 0u : 2u));
            QCOMPARE(project.constraints.size(), initial_rules + 1);
            QCOMPARE(report.relations_added.size(), std::size_t{1});
            const auto& expression = report.relations_added.front();
            const std::string prefix = aliases ? "magnetic_scale = nuclear_scale * " : "scale_d20_nio = scale_d20_parent * ";
            QVERIFY2(expression.starts_with(prefix), expression.c_str());
            QCOMPARE(std::stod(expression.substr(prefix.size())), volume_ratio_squared);
            QCOMPARE(std::string(project.constraints.back()->expression.value()), expression);
            QVERIFY(project.constraints.back()->enabled.get());
        }
        if (objective) {
            QVERIFY(std::ranges::any_of(report.parameters, [&](const auto& row) { return row.path == moment_path; }));
            project.calculate();
            QVERIFY(objective->sum(edi::capture_pattern(project, 0)) <= 1.02 * opening);
        }
    }

    void magneticParentSelectionFollowsTheDeclaredGroup_data() {
        QTest::addColumn<QString>("parent_case");
        QTest::addColumn<bool>("follows");
        QTest::newRow("sole-undeclared") << QStringLiteral("undeclared") << true;
        QTest::newRow("sole-wrong-group") << QStringLiteral("wrong") << false;
        QTest::newRow("two-matching-parents") << QStringLiteral("duplicate") << false;
        QTest::newRow("unique-matching-group") << QStringLiteral("unique") << true;
        QTest::newRow("parent-by-symbol-among-two-groups") << QStringLiteral("symbol") << true;
        QTest::newRow("disabled-matching-parent-is-ineligible") << QStringLiteral("disabled") << false;
    }
    void magneticParentSelectionFollowsTheDeclaredGroup() {
        QFETCH(QString, parent_case);
        QFETCH(bool, follows);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = magneticReviewProject(directory.path());
        auto& parent = reviewPhase(project, "ceb6");
        auto& magnetic = reviewPhase(project, "ceb6_55_360");
        auto& bank = project.experiment();
        auto& nuclear = reviewScale(bank, "ceb6");
        auto& follower = reviewScale(bank, "ceb6_55_360");
        nuclear.value = 2.;
        const double ratio = magneticReviewRatio(parent, magnetic);
        const double reference = nuclear.value.get() * ratio;
        follower.value = 2. * reference;
        const double entered = follower.value.get();
        if (parent_case != "undeclared") {
            auto alternative = parent_case == "duplicate" ? std::make_shared<edi::Structure>(parent)
                : std::make_shared<edi::Structure>(edi::structure_from_edi_text(R"(data_alternative
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_space_group.it_number 1
_cell.length_a 4.0
_cell.length_b 4.0
_cell.length_c 4.0
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Cu Cu 0 0 0 1 0.3 Biso
)", "alternative.edi"));
            alternative->name = "alternative";
            project.structures.push_back(alternative);
            addMagneticReviewLink(bank, "alternative", 0.3);
        }
        if (parent_case == "undeclared" || parent_case == "symbol")
            magnetic.magnetic.modify([&](edi::MagneticDescription& description) {
                description.parent.it_number.clear();
                description.parent.reference_setting.clear();
                if (parent_case == "undeclared") description.parent.name_h_m_alt.clear();
            });
        QCOMPARE(std::string(bank.linked_structures.front()->structure_id.value()), std::string("ceb6"));
        if (parent_case == "wrong") bank.linked_structures.erase_at(0);
        if (parent_case == "disabled") bank.linked_structures.front()->enabled = false;
        const auto scale_path = reviewEntry(project, &follower).path;
        edi::FitSequenceOptions options;
        options.subset = {scale_path};
        const double candidate = parent_case == "wrong" || parent_case == "disabled"
            ? magneticReviewTiedScale(project, bank, "alternative") : reference;
        measureMagneticReviewPattern(project, {{&follower, candidate}});
        double measured_scale = candidate;
        if (!follows) {
            // Rule 8 leaves the scale to the data with modes held. They include the added residual, so the
            // reference is the weighted one-column least-squares minimum, computed from two fixed profiles.
            auto fixed = project;
            auto& at = reviewScale(fixed.experiment(), "ceb6_55_360");
            at.value = 0.;
            fixed.calculate();
            const MagneticObjective zero(edi::capture_pattern(fixed, 0));
            at.value = candidate;
            fixed.calculate();
            const auto peak = edi::capture_pattern(fixed, 0);
            QVERIFY(peak.calc);
            double projection = 0., signal = 0.;
            for (const auto i : zero.observations) {
                const double base = (*zero.opened.calc)[i], su = (*zero.opened.su)[i];
                const double change = ((*peak.calc)[i] - base) / su;
                projection += change * ((*zero.opened.meas)[i] - base) / su;
                signal += change * change;
            }
            QVERIFY(signal > 0.);
            measured_scale = candidate * projection / signal;
            QVERIFY(measured_scale > 0.);
        }
        if (follows) {
            auto& background = bank.background[7]->intensity;
            background.value = background.value.get() + 0.05;
            options.subset.push_back(reviewEntry(project, &background).path);
        }
        if (!follows) {
            auto free_moments = project;
            auto with_moments = options;
            with_moments.shown = true;
            for (const auto& entry : edi::parameter_entries(free_moments))
                if (entry.parameter && entry.category == "iso_magneticmode") with_moments.subset.push_back(entry.path);
            edi::FitSequenceRun run(free_moments, with_moments);
            run.begin();
            const auto next = run.next_inputs();
            if (!next) QFAIL("The neutron modes can fit without an identified parent");
            QVERIFY(!next->free.contains(scale_path));
            QVERIFY(run.report().relations_added.empty());
            QCOMPARE(reviewScale(next->project->experiment(), "ceb6_55_360").value.get(), entered);
        }
        const auto report = edi::run_fit_sequence(project, options);
        if (follows) {
            QVERIFY2(report.status == "completed" && report.result, (report.status + ": " + report.reason).c_str());
            QCOMPARE(report.relations_added.size(), std::size_t{1});
            QVERIFY(std::abs(follower.value.get() - reference) < 1e-12);
            QCOMPARE(follower.dependence, edi::Dependence::Constrained);
            QCOMPARE(report.n_free, std::size_t{1});
        } else {
            QVERIFY2(report.status == "completed" && report.result, (report.status + ": " + report.reason).c_str());
            QVERIFY(report.relations_added.empty());
            QVERIFY2(std::abs(follower.value.get() - measured_scale) < 0.005 * measured_scale,
                     "Held modes let the data determine the untied scale");
            QCOMPARE(follower.dependence, edi::Dependence::Independent);
            QVERIFY(std::ranges::any_of(report.parameters, [&](const auto& row) { return row.path == scale_path; }));
            QVERIFY(!warnsAboutMagneticScale(report, "ceb6_55_360"));
        }
        QCOMPARE(follower.free.get(), !follows);
    }

    void magneticRelationThroughASecondAliasHasPriority_data() {
        QTest::addColumn<bool>("enabled");
        QTest::newRow("enabled") << true;
        QTest::newRow("disabled") << false;
    }
    void magneticRelationThroughASecondAliasHasPriority() {
        QFETCH(bool, enabled);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = magneticReviewProject(directory.path());
        auto& bank = project.experiment();
        auto& magnetic = reviewScale(bank, "ceb6_55_360");
        reviewScale(bank, "ceb6").value = 32.;
        const double physical_scale = 1.1 * magneticReviewTiedScale(project, bank);
        magnetic.value = physical_scale;
        const auto magnetic_path = reviewEntry(project, &magnetic).path;
        const auto background_path = reviewEntry(project, &bank.background[7]->intensity).path;
        const std::string expression = "background_knot = 5.8 + second_mag";
        edi::assistant::detail::prepare_relation_append(project,
            {{"first_mag", magnetic_path}, {"second_mag", magnetic_path}, {"background_knot", background_path}},
            {{"user_knot", expression, enabled}})();
        edi::complete_relations(project);
        const auto before = project.aliases.size();
        const auto rules = project.constraints.size();
        measureMagneticReviewPattern(project);
        magnetic.value = 0.85 * physical_scale;
        edi::FitSequenceOptions options;
        options.subset = {magnetic_path};
        const auto report = edi::run_fit_sequence(project, options);
        QVERIFY2(report.status == "completed" && report.result, (report.status + ": " + report.reason).c_str());
        QVERIFY(report.relations_added.empty());
        QCOMPARE(project.aliases.size(), before);
        QCOMPARE(project.constraints.size(), rules);
        QCOMPARE(std::string(project.constraints.back()->expression.value()), expression);
        QCOMPARE(project.constraints.back()->enabled.get(), enabled);
        QCOMPARE(magnetic.dependence, edi::Dependence::Independent);
        QVERIFY(std::abs(magnetic.value.get() - physical_scale) < 0.005 * physical_scale);
        QCOMPARE(report.n_free, std::size_t{1});
        if (enabled) QVERIFY(std::abs(bank.background[7]->intensity.value.get() - (5.8 + magnetic.value.get())) < 1e-10);
    }

    void dependentMagneticScaleDiscardsAnIndependentUncertainty() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = magneticReviewProject(directory.path());
        auto& bank = project.experiment();
        auto& nuclear = reviewScale(bank, "ceb6");
        auto& magnetic = reviewScale(bank, "ceb6_55_360");
        const double expected = nuclear.value.get() * magneticReviewRatio(reviewPhase(project, "ceb6"), reviewPhase(project, "ceb6_55_360"));
        nuclear.uncertainty = edi::Uncertainty::none();
        magnetic.uncertainty = edi::Uncertainty::known(0.004);
        magnetic.free = true;
        measureMagneticReviewPattern(project, {{&magnetic, expected}});
        edi::save_project(project, directory.path().toStdString());
        auto opened = edi::load_project(directory.path().toStdString());
        auto& follower = reviewScale(opened.experiment(), "ceb6_55_360");
        QCOMPARE(follower.uncertainty.get().number(), std::optional(0.004));
        QVERIFY(!reviewScale(opened.experiment(), "ceb6").uncertainty.get().is_known());
        QVERIFY(follower.free.get());
        edi::FitSequenceOptions options;
        auto& background = opened.experiment().background[7]->intensity;
        background.value = background.value.get() + 0.05;
        options.subset = {reviewEntry(opened, &follower).path, reviewEntry(opened, &background).path};
        const auto report = edi::run_fit_sequence(opened, options);
        QVERIFY2(report.status == "completed" && report.result, (report.status + ": " + report.reason).c_str());
        QCOMPARE(report.n_free, std::size_t{1});
        QVERIFY(std::isfinite(report.reduced_chi_square));
        QVERIFY(std::abs(follower.value.get() - expected) < 1e-12);
        QCOMPARE(follower.dependence, edi::Dependence::Constrained);
        QVERIFY(!follower.free.get());
        QVERIFY2(!follower.uncertainty.get().is_known(), "Without a leader uncertainty the new scale cannot carry its old independent s.u.");
    }

    void generatedMagneticRelationsKeepTheirOwnBankAndNames_data() {
        QTest::addColumn<QString>("choice");
        for (const auto* row : {"joint", "user-alias", "user-constraint", "two-children", "other-bank-out-of-scope"})
            QTest::newRow(row) << QString::fromLatin1(row);
    }
    void generatedMagneticRelationsKeepTheirOwnBankAndNames() {
        QFETCH(QString, choice);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = magneticReviewBanks(directory.path());
        auto& first = *project.experiments[0];
        auto& second = *project.experiments[1];
        auto& left = reviewScale(first, "left");
        auto& right = reviewScale(second, "right");
        const double left_ratio = magneticReviewRatio(reviewPhase(project, "b"), reviewPhase(project, "left"));
        const double right_ratio = magneticReviewRatio(reviewPhase(project, "a_b"), reviewPhase(project, "right"));
        const double entered_right = right.value.get();
        const auto knot = reviewEntry(project, &first.background.front()->intensity);
        constexpr auto alias_id = "scale_bank_a_b";
        constexpr auto constraint_id = "scale_bank_a_left";
        if (choice == "user-alias")
            edi::assistant::detail::prepare_relation_append(project, {{alias_id, knot.path}}, {})();
        if (choice == "user-constraint")
            edi::assistant::detail::prepare_relation_append(project, {{"entry_knot", knot.path}},
                {{constraint_id, "entry_knot = 80", false}})();

        const bool first_only = choice == "other-bank-out-of-scope";
        edi::FitSequenceOptions options;
        std::vector<std::pair<edi::Parameter*, double>> physical_scales{{&left, 2. * left_ratio}, {&right, 5. * right_ratio}};
        options.subset = {reviewEntry(project, &left).path};
        if (first_only) options.experiments = {"bank_a"};
        else options.subset.push_back(reviewEntry(project, &right).path);
        if (choice == "two-children") {
            auto child = std::make_shared<edi::Structure>(reviewPhase(project, "left"));
            child->name = "also_left";
            project.structures.push_back(child);
            addMagneticReviewLink(first, "also_left", 9. * left_ratio);
            auto& second_child = reviewScale(first, "also_left");
            options.subset.push_back(reviewEntry(project, &second_child).path);
            physical_scales.emplace_back(&second_child, 2. * left_ratio);
        }
        measureMagneticReviewPattern(project, physical_scales);
        const auto scale_count = options.subset.size();
        auto& background = first.background[7]->intensity;
        background.value = background.value.get() + 0.05;
        options.subset.push_back(reviewEntry(project, &background).path);
        const auto report = edi::run_fit_sequence(project, options);
        QVERIFY2(report.status == "completed" && report.result, (report.status + ": " + report.reason).c_str());
        QCOMPARE(report.relations_added.size(), scale_count);
        QCOMPARE(report.n_free, std::size_t{1});
        QCOMPARE(left.dependence, edi::Dependence::Constrained);
        QVERIFY(!left.free.get());
        QVERIFY(std::abs(left.value.get() - 2. * left_ratio) < 1e-12);
        if (first_only) {
            QCOMPARE(right.value.get(), entered_right);
            QCOMPARE(right.dependence, edi::Dependence::Independent);
        } else {
            QCOMPARE(right.dependence, edi::Dependence::Constrained);
            QVERIFY(!right.free.get());
            QVERIFY2(std::abs(right.value.get() - 5. * right_ratio) < 1e-12, "Bank 'bank' must follow its own nuclear scale, not that of 'bank_a'");
        }
        reviewScale(first, "b").value = 7.;
        edi::complete_relations(project);
        QVERIFY(std::abs(left.value.get() - 7. * left_ratio) < 1e-12);
        QVERIFY(std::abs(right.value.get() - (first_only ? entered_right : 5. * right_ratio)) < 1e-12);
        if (choice == "two-children") {
            auto& child = reviewScale(first, "also_left");
            QCOMPARE(child.dependence, edi::Dependence::Constrained);
            QVERIFY(!child.free.get());
            QVERIFY(std::abs(child.value.get() - 7. * left_ratio) < 1e-12);
        }
        std::set<std::string> alias_ids;
        for (const auto& row : project.aliases) QVERIFY(alias_ids.emplace(row->id.value()).second);
        std::set<std::string> constraint_ids;
        for (const auto& row : project.constraints) QVERIFY(constraint_ids.emplace(row->id.value()).second);
        if (choice == "user-alias") {
            QCOMPARE(std::string(project.aliases.front()->id.value()), std::string(alias_id));
            QCOMPARE(std::string(project.aliases.front()->parameter_unique_name.value()), edi::edi_name_of(knot));
        }
        if (choice == "user-constraint") {
            QCOMPARE(std::string(project.constraints.front()->id.value()), std::string(constraint_id));
            QCOMPARE(std::string(project.constraints.front()->expression.value()), std::string("entry_knot = 80"));
            QVERIFY(!project.constraints.front()->enabled.get());
        }
    }

    void independentMagneticRetryUsesTheRelationFromTheStartCells() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = magneticReviewBanks(directory.path());
        project.fitting_mode = "independent";
        // Use distinct generated names here. The separate collision case must not prevent this retry reaching the solver.
        project.experiments[0]->name = "east";
        const std::array<std::pair<std::string_view, std::string_view>, 2> names{{{"b", "left"}, {"a_b", "right"}}};
        std::array<double, 2> ratios{};
        const auto orthogonal_volume = [](const edi::Structure& phase) {
            return phase.cell.length_a.value.get() * phase.cell.length_b.value.get() * phase.cell.length_c.value.get();
        };
        edi::FitSequenceOptions options;
        options.shown = true;
        for (std::size_t index = 0; index < names.size(); ++index) {
            const auto [parent, child] = names[index];
            auto& leader = reviewPhase(project, parent);
            auto& bank = *project.experiments[index];
            const double volume_ratio = orthogonal_volume(leader) / orthogonal_volume(reviewPhase(project, child));
            ratios[index] = volume_ratio * volume_ratio;
            auto& nuclear = reviewScale(bank, parent);
            auto& magnetic = reviewScale(bank, child);
            magnetic.value = nuclear.value.get() * ratios[index];
            options.subset.push_back(reviewEntry(project, &nuclear).path);
            options.subset.push_back(reviewEntry(project, &magnetic).path);
            options.subset.push_back(reviewEntry(project, &leader.cell.length_a).path);
        }
        // Generate observations on a separate model. Calculation follows the cubic symmetry into b and c.
        // The run must take its relation from all three untouched start axes (ADR-0171 rule 8).
        auto generating = project;
        std::array<double, 2> start_cells{};
        for (std::size_t index = 0; index < names.size(); ++index) {
            const auto parent = names[index].first;
            start_cells[index] = reviewPhase(project, parent).cell.length_a.value.get();
            reviewPhase(generating, parent).cell.length_a.value = 1.0006 * start_cells[index];
        }
        measureMagneticReviewPattern(generating);
        for (std::size_t index = 0; index < names.size(); ++index) {
            auto& bank = *project.experiments[index];
            present(bank.data).intensity_meas = present(generating.experiments[index]->data).intensity_meas.get();
            auto& nuclear = reviewScale(bank, names[index].first);
            nuclear.value = nuclear.value.get() * 0.9;
            reviewScale(bank, names[index].second).value = 0.99 * nuclear.value.get() * ratios[index];
        }

        edi::FitSequenceRun run(project, options);
        run.begin();
        const auto listed = run.next_inputs();
        if (!listed) QFAIL("The sequence lists its first fit");
        QCOMPARE(run.report().relations_added.size(), std::size_t{0});
        for (std::size_t index = 0; index < names.size(); ++index) {
            const auto& [parent, child] = names[index];
            auto& bank = *listed->project->experiments[index];
            auto& follower = reviewScale(bank, child);
            const auto target = reviewEntry(*listed->project, &follower).path;
            QCOMPARE(follower.dependence, edi::Dependence::Independent);
            QVERIFY(!listed->free.contains(target));
            QVERIFY(std::ranges::any_of(run.plan().held, [&](const auto& row) {
                return row.path == target && row.rule == "structure.scale:magnetic_scale_relation_unchecked";
            }));
        }
        bool refused_together = false;
        bool refused_first_bank = false;
        bool retried_first_bank = false;
        QStringList attempted, wrong_trials;
        int attempts = 0;
        while (const auto next = run.next_inputs()) {
            QVERIFY2(++attempts <= 24, "The refusal must lead to a finite retry sequence");
            bool reject_both = false, reject_bank = false;
            edi::FitSequenceCallbacks callbacks;
            callbacks.on_counts = [&](const edi::FitSequenceCounts&) {
                const auto checked = run.next_inputs();
                QVERIFY(checked.has_value());
                auto& trial = *checked->project;
                // The shown editor takes only independent start values and then applies its relations.
                edi::complete_relations(trial);
                QStringList banks;
                for (const auto& bank : checked->experiments) banks << QString::fromStdString(bank);
                attempted << QString::fromStdString(checked->name + "/" + checked->kind) + " " + banks.join(",");
                for (std::size_t index = 0; index < names.size(); ++index) {
                    auto& bank = *trial.experiments[index];
                    if (std::ranges::find(checked->experiments, bank.name.value()) == checked->experiments.end()) continue;
                    const auto [parent, child] = names[index];
                    auto& follower = reviewScale(bank, child);
                    const auto target = reviewEntry(trial, &follower).path;
                    if (follower.dependence != edi::Dependence::Constrained || checked->free.contains(target) ||
                        std::abs(follower.value.get() - ratios[index] * reviewScale(bank, parent).value.get()) > 1e-12)
                        wrong_trials << QString::fromStdString(checked->name + "/" + checked->kind + " " + std::string(bank.name.value()));
                }
                const bool first_attempt = checked->name == "first_fit" && checked->kind == "first";
                const bool only_first_bank = checked->experiments == std::vector<std::string>{"bank"};
                reject_both = first_attempt && checked->experiments.size() == 2 && !refused_together;
                reject_bank = first_attempt && only_first_bank && !refused_first_bank;
                retried_first_bank |= refused_first_bank && only_first_bank && checked->name == "first_fit" && checked->kind == "scales";
            };
            callbacks.on_iteration = [&](const edi::IterationRecord&) {
                if (!reject_both && !reject_bank) return;
                refused_together |= reject_both;
                refused_first_bank |= reject_bank;
                throw std::runtime_error("The test refuses the first solver attempt");
            };
            run.run_fit(project, callbacks);
        }
        QVERIFY2(refused_together && refused_first_bank, qPrintable(attempted.join("; ")));
        QVERIFY2(retried_first_bank, qPrintable(QStringLiteral("The refused bank must retry scales first. ") + attempted.join("; ")));
        QVERIFY2(wrong_trials.isEmpty(), qPrintable(QStringLiteral("Missing or changed start-cell tie: ") + wrong_trials.join(", ")));
        const auto& report = run.report();
        QVERIFY2(report.status == "completed" && report.result, (report.status + ": " + report.reason).c_str());
        QCOMPARE(report.relations_added.size(), names.size());
        for (std::size_t index = 0; index < names.size(); ++index) {
            const auto [parent, child] = names[index];
            auto& bank = *project.experiments[index];
            const auto& follower = reviewScale(bank, child);
            QCOMPARE(follower.dependence, edi::Dependence::Constrained);
            QVERIFY(!follower.free.get());
            QVERIFY(std::abs(follower.value.get() - ratios[index] * reviewScale(bank, parent).value.get()) < 1e-12);
        }
        const auto moved = [&](std::size_t at) {
            return std::abs(reviewPhase(project, names[at].first).cell.length_a.value.get() - start_cells[at]) > 1e-5;
        };
        QVERIFY(moved(0) || moved(1));
    }

    void ceb6RefusesAnExpensiveTieWhileModesAreHeld() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = magneticReviewProject(directory.path());
        auto& bank = project.experiment();
        auto& magnetic = reviewScale(bank, "ceb6_55_360");
        const double tied_scale = magneticReviewTiedScale(project, bank);
        const double entered_scale = magnetic.value.get();
        QVERIFY(entered_scale > tied_scale);
        measureMagneticReviewPattern(project);
        auto& background = bank.background[7]->intensity;
        background.value = background.value.get() + 0.05;
        const auto background_path = reviewEntry(project, &background).path;
        edi::FitSequenceOptions options;
        options.subset = {reviewEntry(project, &magnetic).path, background_path};
        std::map<std::string, double> modes;
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.parameter && entry.category == "iso_magneticmode") {
                modes.emplace(entry.path, entry.parameter->value.get());
            }
        QVERIFY(!modes.empty());
        project.calculate();
        const MagneticObjective objective(edi::capture_pattern(project, 0));
        const double original_raw = objective.sum(objective.opened);
        auto tied = project;
        reviewScale(tied.experiment(), "ceb6_55_360").value = tied_scale;
        tied.calculate();
        const double tied_raw = objective.sum(edi::capture_pattern(tied, 0));
        QVERIFY2(tied_raw > 1.02 * original_raw,
            qPrintable(QStringLiteral("The tie must cost more than 2%: as opened %1, tied %2 (raw)").arg(original_raw).arg(tied_raw)));

        const auto report = edi::run_fit_sequence(project, options);
        QVERIFY2(report.status == "completed" && report.result && !report.project_restored, (report.status + ": " + report.reason).c_str());
        QCOMPARE(report.n_points, objective.observations.size());
        QVERIFY(report.relations_added.empty());
        QCOMPARE(magnetic.dependence, edi::Dependence::Independent);
        QCOMPARE(magnetic.value.get(), entered_scale);
        QVERIFY(!magnetic.free.get());
        QVERIFY(warnsAboutMagneticScale(report, "ceb6_55_360"));
        QCOMPARE(report.n_free, std::size_t{1});
        for (const auto& entry : edi::parameter_entries(project))
            if (const auto at = modes.find(entry.path); at != modes.end()) {
                QCOMPARE(entry.parameter->value.get(), at->second);
                QVERIFY(!entry.parameter->free.get());
            }
        project.calculate();
        const double final_raw = objective.sum(edi::capture_pattern(project, 0));
        QVERIFY(final_raw <= 1.02 * original_raw);
        const double dof = static_cast<double>(report.n_points - report.n_free);
        QVERIFY(std::abs(report.weighted_sum_of_squares - final_raw) < 1e-6 * final_raw);
        QVERIFY(std::abs(report.reduced_chi_square * dof - final_raw) < 1e-6 * final_raw);
        QVERIFY2(std::abs(report.reduced_chi_square_start * dof - original_raw) < 1e-6 * original_raw,
            qPrintable(QStringLiteral("Reported start %1, as opened %2, after the tie %3, final %4 (raw)")
                .arg(report.reduced_chi_square_start * dof).arg(original_raw).arg(tied_raw).arg(final_raw)));
    }

    void magneticTieIsJudgedWithinTwoPercent_data() {
        QTest::addColumn<QString>("scope");
        QTest::newRow("below") << QStringLiteral("below");
        QTest::newRow("above") << QStringLiteral("above");
        QTest::newRow("independent") << QStringLiteral("independent");
    }
    void magneticTieIsJudgedWithinTwoPercent() {
        QFETCH(QString, scope);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const bool independent = scope == "independent";
        auto project = independent ? magneticReviewBanks(directory.path()) : magneticReviewProject(directory.path());
        if (independent) {
            project.fitting_mode = "independent";
            project.experiments[0]->name = "east";
            project.experiments[1]->name = "west";
        }
        auto tied = project;
        const std::array<std::string_view, 2> parents = independent ? std::array<std::string_view, 2>{"b", "a_b"}
                                                                   : std::array<std::string_view, 2>{"ceb6", ""};
        const std::array<std::string_view, 2> children = independent ? std::array<std::string_view, 2>{"left", "right"}
                                                                    : std::array<std::string_view, 2>{"ceb6_55_360", ""};
        const auto wants_tie = [&](std::size_t bank) { return scope != "above" && bank == 0; };
        edi::FitSequenceOptions options;
        std::vector<double> given, prescribed, start_sums;
        std::vector<MagneticObjective> objectives;
        for (std::size_t i = 0; i < project.experiments.size(); ++i) {
            auto& bank = *project.experiments[i];
            auto& follower = reviewScale(bank, children[i]);
            given.push_back(follower.value.get());
            prescribed.push_back(magneticReviewTiedScale(project, bank, parents[i], children[i]));
            reviewScale(*tied.experiments[i], children[i]).value = prescribed.back();
            options.subset.push_back(reviewEntry(project, &follower).path);
            options.subset.push_back(reviewEntry(project, &bank.background[7]->intensity).path);
        }
        project.calculate();
        tied.calculate();
        double pooled_opening = 0., pooled_tied = 0.;
        for (std::size_t i = 0; i < project.experiments.size(); ++i) {
            const auto opened = edi::capture_pattern(project, i);
            const auto related = edi::capture_pattern(tied, i);
            QVERIFY(opened.calc && related.calc && opened.meas && opened.su);
            // Put each observation on the line between the two calculated patterns. The residuals are then t and
            // 1-t times the same difference with the same weights, so the two raw sums have the chosen ratio.
            const double expected_ratio = wants_tie(i) ? 1.0199 : 1.0201;
            const double fraction = 1. / (1. + std::sqrt(expected_ratio));
            auto samples = *opened.meas;
            const MagneticObjective original(opened);
            for (const auto index : original.observations)
                samples[index] = std::lerp((*opened.calc)[index], (*related.calc)[index], fraction);
            present(project.experiments[i]->data).intensity_meas = samples;
            present(tied.experiments[i]->data).intensity_meas = samples;
        }
        project.calculate();
        tied.calculate();
        for (std::size_t i = 0; i < project.experiments.size(); ++i) {
            const auto& objective = objectives.emplace_back(edi::capture_pattern(project, i));
            const double start = objective.sum(objective.opened);
            const double end = objective.sum(edi::capture_pattern(tied, i));
            const double ratio = end / start;
            QVERIFY2(std::abs(ratio - (wants_tie(i) ? 1.0199 : 1.0201)) < 1e-8, qPrintable(QString::number(ratio)));
            start_sums.push_back(start);
            pooled_opening += start;
            pooled_tied += end;
        }
        if (independent) QVERIFY(pooled_tied > 1.02 * pooled_opening);

        const auto report = edi::run_fit_sequence(project, options);
        QVERIFY2(report.status == "completed" && report.result && !report.project_restored, (report.status + ": " + report.reason).c_str());
        QCOMPARE(report.relations_added.size(), scope == "above" ? std::size_t{0} : std::size_t{1});
        if (independent)
            QVERIFY2(std::ranges::any_of(report.scale_warnings, [](const auto& warning) {
                return warning.find("west would fit more than 2 % worse") != std::string::npos;
            }), "The refusal must identify the bank whose independently calculated increase exceeds 2 percent");
        project.calculate();
        for (std::size_t i = 0; i < project.experiments.size(); ++i) {
            const auto& scale = reviewScale(*project.experiments[i], children[i]);
            QVERIFY(std::abs(scale.value.get() - (wants_tie(i) ? prescribed[i] : given[i])) < 1e-12);
            QCOMPARE(scale.dependence, wants_tie(i) ? edi::Dependence::Constrained : edi::Dependence::Independent);
            QVERIFY(!scale.free.get());
            QCOMPARE(warnsAboutMagneticScale(report, children[i]), !wants_tie(i));
            QVERIFY(objectives[i].sum(edi::capture_pattern(project, i)) <= 1.02 * start_sums[i]);
        }
    }

    void nativeMagneticRelationAloneChecksItsPattern_data() {
        QTest::addColumn<bool>("valid");
        QTest::addColumn<bool>("fit_background");
        QTest::newRow("valid-scale-alone-refused") << true << false;
        QTest::newRow("opened-chi-square-and-undo") << true << true;
        QTest::newRow("unusable-width") << false << false;
    }
    void nativeMagneticRelationAloneChecksItsPattern() {
        QFETCH(bool, valid);
        QFETCH(bool, fit_background);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto authored = magneticReviewProject(directory.path());
        auto& magnetic = reviewScale(authored.experiment(), "ceb6_55_360");
        magnetic.value = 0.01;
        magnetic.uncertainty = edi::Uncertainty::known(0.004);
        magnetic.free = true;
        measureMagneticReviewPattern(authored, {{&magnetic, magneticReviewTiedScale(authored, authored.experiment())}});
        edi::FitSequenceOptions options;
        options.subset = {reviewEntry(authored, &magnetic).path};
        if (fit_background) {
            auto& background = authored.experiment().background[7]->intensity;
            background.value = background.value.get() + 0.05;
            options.subset.push_back(reviewEntry(authored, &background).path);
        }
        if (!valid) authored.experiment().peak.broad_gauss_w->value = -10.;
        edi::save_project(authored, directory.path().toStdString());

        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(directory.path())), qPrintable(session.lastError()));
        auto& view = *session.project();
        QTRY_VERIFY_WITH_TIMEOUT(view.readyForEdit() && !view.calculating(), 15000);
        const auto models = view.experimentModels();
        QVERIFY(!models.isEmpty());
        const auto error = models.front()->pattern()->calculationError();
        if (valid) QVERIFY2(error.isEmpty(), qPrintable(error));
        else QVERIFY2(error.contains(QStringLiteral("Gaussian width")), qPrintable(error));
        const auto before = edi::project_edi_files(view.project());
        std::optional<MagneticObjective> objective;
        if (fit_background) {
            auto opened = view.project();
            opened.calculate(edi::DueEstimates::Defer);
            objective.emplace(edi::capture_pattern(opened, 0));
        }
        const bool can_undo = view.canUndo();
        const auto undo_label = view.undoLabel();
        std::optional<edi::FitReport> completion;
        bool adopted = false;
        view.fit()->startNativeSequence(options, [&](const edi::FitReport& report, bool presented) {
            completion = report;
            adopted = presented && report.adopted();
        });
        QTRY_VERIFY_WITH_TIMEOUT(completion.has_value(), 15000);
        if (!completion) QFAIL("The sequence reports its end");
        if (!fit_background) {
            QVERIFY(!adopted && !completion->adopted() && !completion->result);
            if (valid) QVERIFY(completion->sequence);
            if (completion->sequence) {
                QCOMPARE(completion->sequence->status, std::string("refused"));
                QCOMPARE(completion->sequence->reason, std::string("no_eligible_parameter"));
                QVERIFY(completion->sequence->relations_added.empty());
                QVERIFY(completion->sequence->stages.empty());
            }
            QCOMPARE(edi::project_edi_files(view.project()), before);
            QCOMPARE(view.canUndo(), can_undo);
            QCOMPARE(view.undoLabel(), undo_label);
            return;
        }
        QVERIFY(adopted);
        if (!completion->sequence) QFAIL("The adopted fit reports its sequence");
        if (!objective) QFAIL("The opened project's pattern was captured");
        const auto& sequence = *completion->sequence;
        QCOMPARE(sequence.relations_added.size(), std::size_t{1});
        QVERIFY(completion->result && sequence.start_as_opened);
        QCOMPARE(sequence.n_free, std::size_t{1});
        QCOMPARE(sequence.n_points, objective->observations.size());
        const double expected = objective->sum(objective->opened) / static_cast<double>(sequence.n_points - 1);
        QVERIFY(std::abs(sequence.reduced_chi_square_start - expected) < 1e-6 * expected);
        const auto bar = view.fit()->goodnessOfFit().split(QChar(u'→'));
        QCOMPARE(bar.size(), 2);
        QCOMPARE(bar.front().trimmed(), QString::fromStdString(edi::shown_text("fit_result.reduced_chi_square", expected)));
        const auto after = edi::project_edi_files(view.project());
        QVERIFY(after != before && view.canUndo());
        view.undo();
        QTRY_VERIFY_WITH_TIMEOUT(view.readyForEdit() && !view.calculating(), 15000);
        QCOMPARE(edi::project_edi_files(view.project()), before);
        QCOMPARE(view.canUndo(), can_undo);
        QCOMPARE(view.undoLabel(), undo_label);
        QVERIFY(view.canRedo());
        view.redo();
        QTRY_VERIFY_WITH_TIMEOUT(view.readyForEdit() && !view.calculating(), 15000);
        QCOMPARE(edi::project_edi_files(view.project()), after);
    }

    void autofitReportsWhatTheMagneticMomentsDependOn_data() {
        QTest::addColumn<QString>("choice");
        for (const char* row : {"unticked", "held", "nuclear-alias", "ambiguous-parent", "shared-phase", "shared-held-in-both",
                                "disabled-bank", "xray-bank", "unnamed-link", "tied", "user-constant", "fitted", "nuclear-only",
                                "adoption-refused", "late-stop"})
            QTest::newRow(row) << QString::fromLatin1(row);
    }
    void autofitReportsWhatTheMagneticMomentsDependOn() {
        QFETCH(QString, choice);
        const bool shared_held = choice == "shared-held-in-both";
        const bool fit_other = choice == "shared-phase";
        const bool ignored_bank = choice == "disabled-bank" || choice == "xray-bank";
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ceb6-d20/project");
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        project.fitting_mode = "single";
        project.minimizer_type = "crysta";
        auto& d20 = project.experiment();
        QVERIFY(d20.linked_structures.size() == 2 && project.structures.size() == 2);
        QCOMPARE(std::string(d20.linked_structures[0]->structure_id.value()), std::string("ceb6"));
        QCOMPARE(std::string(d20.linked_structures[1]->structure_id.value()), std::string("ceb6_55_360"));
        auto nuclear = project.structures.front();
        auto magnetic = project.structures.back();
        QCOMPARE(std::string(nuclear->name.value()), std::string("ceb6"));
        QCOMPARE(std::string(magnetic->name.value()), std::string("ceb6_55_360"));
        nuclear->scattering_lengths_fm = std::map<std::string, double>{{"Ce", 4.84}, {"B", 6.65}};
        d20.linked_structures[0]->enabled = true;
        auto& nuclear_scale = d20.linked_structures[0]->scale;
        const auto magnetic_link = d20.linked_structures[1];
        auto& magnetic_scale = magnetic_link->scale;
        constexpr double nuclear_truth = 6.0;
        const double ratio = edi::detail::cell_volume(*nuclear) / edi::detail::cell_volume(*magnetic);
        const double factor = ratio * ratio;
        nuclear_scale.value = nuclear_truth;
        if (choice == "tied") magnetic_scale.value = nuclear_truth * factor;
        const double entered_magnetic_scale = magnetic_scale.value.get();
        if (choice == "ambiguous-parent") {
            auto alternative = std::make_shared<edi::Structure>(*nuclear);
            alternative->name = "another_ceb6";
            project.structures.push_back(alternative);
            auto link = std::make_shared<edi::LinkedStructure>(*d20.linked_structures[0]);
            link->structure_id = "another_ceb6";
            link->scale.value = 0.6;
            d20.linked_structures.push_back(link);
        } else if (choice == "nuclear-only") {
            d20.linked_structures.erase_at(1);
            project.structures.erase_at(1);
        } else if (choice == "unnamed-link") {
            d20.linked_structures.erase_at(0);
            project.structures.erase_at(0);
            magnetic_link->structure_id = "";
            QVERIFY(magnetic_link->structure_id.value().empty());
        }
        std::shared_ptr<edi::BraggPdExperiment> other;
        if (fit_other || shared_held || ignored_bank) {
            other = std::make_shared<edi::BraggPdExperiment>(d20);
            other->name = "other_bank";
            if (choice == "disabled-bank") other->linked_structures[1]->enabled = false;
            if (choice == "xray-bank") other->experiment_type.radiation_probe = edi::RadiationProbeEnum::XRAY;
            project.experiments.push_back(other);
            project.fitting_mode = "joint";
        }

        // A closed pattern fixes the reference for the ordinary Fit and the sequence. Small scatter gives the
        // selected background and scale directions a finite covariance without making them hard to resolve.
        project.calculate();
        for (const auto& bank : project.experiments) {
            auto& data = present(bank->data);
            auto measured = data.intensity_meas.get();
            const auto& calculated = data.intensity_calc.values();
            QCOMPARE(measured.size(), calculated.size());
            for (std::size_t i = 0; i < measured.size(); ++i)
                if (std::isfinite(calculated[i])) measured[i] = calculated[i] + 0.015 * (static_cast<int>(i % 7) - 3);
            data.intensity_meas = measured;
        }
        auto& background = d20.background[7]->intensity;
        background.value = background.value.get() + 0.4;
        if (choice == "nuclear-alias" || choice == "tied") nuclear_scale.value = 0.87 * nuclear_truth;
        if (choice == "tied") magnetic_scale.value = nuclear_scale.value.get() * factor;
        if (choice == "fitted") magnetic_scale.value = 0.8 * entered_magnetic_scale;
        if (fit_other) other->linked_structures[1]->scale.value = 0.8 * entered_magnetic_scale;

        std::map<const edi::Parameter*, std::string> paths;
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.parameter) {
                entry.parameter->free = false;
                paths.emplace(entry.parameter, entry.path);
            }
        using edi::assistant::detail::prepare_relation_append;
        if (choice == "nuclear-alias" || choice == "fitted" || fit_other) {
            auto& aliased = fit_other ? other->linked_structures[0]->scale : nuclear_scale;
            std::vector<edi::assistant::detail::NativeConstraintInput> rules;
            if (choice == "fitted" || fit_other) rules.push_back({"keep_leader", "nuclear_scale = 6", true});
            prepare_relation_append(project, {{"nuclear_scale", paths.at(&aliased)}}, rules)();
            edi::complete_relations(project);
        }
        if (choice == "user-constant") {
            prepare_relation_append(project, {{"user_scale", paths.at(&magnetic_scale)}},
                                    {{"fixed_magnetic_scale", "user_scale = " + edi::detail::relation_number(entered_magnetic_scale), true}})();
            edi::complete_relations(project);
            QCOMPARE(magnetic_scale.dependence, edi::Dependence::Constrained);
        }
        edi::FitSequenceOptions options;
        options.subset = {paths.at(&background)};
        if (choice == "nuclear-alias" || choice == "tied") options.subset.push_back(paths.at(&nuclear_scale));
        if (choice == "held" || choice == "tied" || choice == "fitted") options.subset.push_back(paths.at(&magnetic_scale));
        if (choice == "held") options.fixed = {paths.at(&magnetic_scale)};
        if (fit_other) options.subset.push_back(paths.at(&other->linked_structures[1]->scale));
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.parameter)
                entry.parameter->free = std::ranges::find(options.subset, entry.path) != options.subset.end() &&
                                        std::ranges::find(options.fixed, entry.path) == options.fixed.end();

        const auto scale_warnings = [](const edi::FitSequenceReport& report) {
            std::vector<std::string> warnings;
            std::ranges::copy_if(report.hints, std::back_inserter(warnings),
                                 [](const auto& note) { return note.find("moments depend on") != std::string::npos; });
            return warnings;
        };
        if (choice == "adoption-refused") {
            // A live edit after a fit was kept makes the final image fail validation, after its report was assembled.
            std::optional<decltype(edi::project_edi_files(project))> after_edit;
            edi::FitSequenceCallbacks callbacks;
            callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) {
                if (after_edit || (stage.status != "accepted" && stage.status != "reduced")) return;
                d20.name = "renamed_after_fit";
                after_edit = edi::project_edi_files(project);
            };
            const auto report = edi::run_fit_sequence(project, options, callbacks);
            QVERIFY(after_edit.has_value());
            QCOMPARE(report.status, std::string("refused"));
            QCOMPARE(report.reason, std::string("internal_error: The fitted experiments do not match"));
            QVERIFY(report.project_restored && !report.result);
            QCOMPARE(edi::project_edi_files(project), present(after_edit));
            const auto warnings = scale_warnings(report);
            QCOMPARE(warnings.size(), std::size_t{1});
            QVERIFY(warnings.front().find("ceb6_55_360") != std::string::npos);
            QCOMPARE(report.scale_warnings, warnings);
            return;
        }
        if (choice == "late-stop") {
            auto reference = project;
            const auto completed = edi::run_fit_sequence(reference, options);
            QCOMPARE(completed.status, std::string("completed"));
            QVERIFY(completed.result);
            QCOMPARE(scale_warnings(completed).size(), std::size_t{1});

            const auto before = edi::project_edi_files(project);
            QObject owner;
            std::atomic<bool> worker_ended = false, delivery_held = false;
            edi::work::Delivery final_delivery;
            edi::work::Seams seams;
            seams.trace = [&](const edi::work::Event& event) {
                if (event.kind == edi::work::EventKind::Finished) worker_ended = true;
            };
            edi::work::Worker worker([&](edi::work::Delivery delivery) {
                if (worker_ended.exchange(false)) {
                    final_delivery = std::move(delivery);
                    delivery_held = true;
                } else {
                    QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
                }
            }, seams);
            std::optional<edi::FitReport> done;
            edi::FitJob::Hooks hooks;
            hooks.finished = [&](const edi::FitReport& report) { done = report; };
            edi::FitJob job(project, worker, std::move(hooks));
            QVERIFY(job.start_sequence(options));
            QTRY_VERIFY_WITH_TIMEOUT(delivery_held.load(), 15000);
            QVERIFY(job.running() && !done.has_value());
            job.cancel();
            std::exchange(final_delivery, {})();
            QVERIFY(done && done->sequence);
            const auto& ended = present(done);
            const auto& sequence = present(ended.sequence);
            QCOMPARE(ended.status, edi::FitStatus::CANCELLED);
            QCOMPARE(sequence.status, std::string("cancelled"));
            QVERIFY(sequence.project_restored && !ended.result && !sequence.result);
            QCOMPARE(edi::project_edi_files(project), before);
            QVERIFY(scale_warnings(sequence).empty());
            QVERIFY(sequence.scale_warnings.empty());
            return;
        }

        project.calculate(edi::DueEstimates::Defer);
        double opened_sum = 0.0;
        std::size_t points = 0;
        for (std::size_t bank = 0; bank < project.experiments.size(); ++bank) {
            const MagneticObjective objective(edi::capture_pattern(project, bank));
            opened_sum += objective.sum(objective.opened);
            points += objective.observations.size();
        }
        const auto report = edi::run_fit_sequence(project, options);
        QVERIFY2(report.status == "completed" && report.result && !report.project_restored,
                 (report.status + ": " + report.reason).c_str());
        QCOMPARE(report.n_points, points);
        QVERIFY(points > report.n_free);
        const double degrees = static_cast<double>(points - report.n_free);
        const double expected_start = opened_sum / degrees;
        QVERIFY2(std::abs(report.reduced_chi_square_start - expected_start) <= 1e-8 * std::max(1.0, std::abs(expected_start)),
                 "The opening chi-square uses measured residuals over the kept fit's degrees of freedom");
        if (choice == "tied") {
            QCOMPARE(magnetic_scale.dependence, edi::Dependence::Constrained);
            const double expected_scale = nuclear_scale.value.get() * factor;
            QVERIFY(std::abs(magnetic_scale.value.get() - expected_scale) < 1e-12);
        }
        if (choice == "fitted" || fit_other) {
            const auto& scale = fit_other ? other->linked_structures[1]->scale : magnetic_scale;
            QCOMPARE(scale.dependence, edi::Dependence::Independent);
            QVERIFY(std::abs(scale.value.get() - entered_magnetic_scale) < 0.005 * entered_magnetic_scale);
            QVERIFY(std::ranges::any_of(report.parameters, [&](const auto& row) { return row.path == paths.at(&scale); }));
            const auto constraint = std::ranges::find_if(project.constraints, [](const auto& rule) {
                return rule->id.value() == "keep_leader";
            });
            QVERIFY(constraint != project.constraints.end() && (*constraint)->enabled.get());
        }
        QCOMPARE(report.relations_added.size(), choice == "tied" ? std::size_t{1} : std::size_t{0});
        const auto warnings = scale_warnings(report);
        QCOMPARE(std::ranges::count_if(report.scale_warnings, [](const auto& note) {
            return note.find("moments depend on") != std::string::npos;
        }), warnings.size());
        const bool held = choice != "tied" && choice != "fitted" && choice != "nuclear-only" && choice != "user-constant";
        QCOMPARE(warnings.size(), held ? std::size_t{1} : std::size_t{0});
        if (held) {
            QCOMPARE(magnetic_scale.value.get(), entered_magnetic_scale);
            const auto& warning = warnings.front();
            QVERIFY(warning.find("ceb6_55_360") != std::string::npos);
            if (other) {
                QCOMPARE(warning.find("d20") != std::string::npos, !ignored_bank);
                QCOMPARE(warning.find("other_bank") != std::string::npos, shared_held);
            }
        }
    }

    // A fit undone for a parameter a physical check names runs again with it held, and the report keeps it held. Every
    // report has its R factors.
    void rejectedWidthTermIsHeldAndFittedAgain_data() {
        QTest::addColumn<QString>("project_name");
        QTest::addColumn<bool>("automatic");
        for (const char* name : {"", "_start-1", "_start-4", "_2k"}) QTest::newRow(name) << QStringLiteral("pd-neut-cwl_cosio-d20") + name << false;
        // Nothing named either, so the sequence adds both Lorentzian terms, which correlate strongly here.
        QTest::newRow("_2k automatic") << QStringLiteral("pd-neut-cwl_cosio-d20_2k") << true;
    }
    void rejectedWidthTermIsHeldAndFittedAgain() {
        QFETCH(QString, project_name);
        QFETCH(bool, automatic);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = edi::load_project((QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/") + project_name + "/project").toStdString());
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        auto options = byStages(project);
        if (automatic) options.fixed.clear();
        options.shown = true;
        project.minimizer_max_iterations = 1;  // a stage's budget is never less than its own
        const auto report = edi::run_fit_sequence(project, options, {});
        QCOMPARE(project.minimizer_max_iterations, 1);
        qInfo().noquote() << QString::fromStdString(edi::fit_sequence_report_text(report));
        QVERIFY2(report.status == "completed", (report.status + ": " + report.reason).c_str());
        QVERIFY(report.rp && report.rwp && report.rexp);
        for (const auto& bank : report.banks) QVERIFY(bank.rp && bank.rexp);
        std::set<std::string> held;
        for (const auto& row : report.held) {
            if (row.rule != "correlated") held.insert(row.path);
            // A width term below zero is held at zero, not at its start.
            if (row.rule == "negative" && row.path.find(".broad_") != std::string::npos) QCOMPARE(row.value, 0.0);
        }
        // A parameter kept though the data hardly tell it is kept for what holding it costs: more than four times the
        // reduced chi-square.
        std::set<std::string> told;
        for (const auto& stage : report.stages)
            if (stage.gain && stage.status == "accepted") {
                QVERIFY2(*stage.gain > 4, qPrintable(QString::number(*stage.gain)));
                if (stage.tried.size() == 1) told.insert(stage.tried.front());
            }
        std::set<std::string> fitted;
        for (const auto& row : report.parameters) {
            const double su = row.su.value_or(0);
            fitted.insert(row.path);
            QVERIFY2(su > 0, row.path.c_str());
            // A moment stays fitted however weak: the model has no value of its own for it. The report names it.
            const bool weak_moment = row.path.find(".atom_site_moment[") != std::string::npos && std::abs(row.value) < 2 * su;
            QCOMPARE(std::count(report.undetermined.begin(), report.undetermined.end(), row.path), weak_moment ? 1 : 0);
            QVERIFY2(std::abs(row.value) >= 2 * su || weak_moment || told.contains(row.path), row.path.c_str());
            if (row.path.find(".broad_lorentz_") != std::string::npos) QVERIFY2(row.value > 0, row.path.c_str());
        }
        std::set<std::string> lorentzian;
        for (const auto& stage : report.stages) {
            if (stage.status != "skipped") {
                QVERIFY2(stage.rwp && *stage.rwp > 0 && stage.iterations > 0, stage.name.c_str());
                QCOMPARE(stage.many_iterations, stage.iterations > 20);
            }
            for (const auto& path : stage.tried)
                if (path.find(".broad_lorentz_") != std::string::npos) lorentzian.insert(path);
        }
        QCOMPARE(lorentzian.size(), automatic ? std::size_t{2} : std::size_t{1});
        for (const auto& path : held) QVERIFY2(!fitted.contains(path), path.c_str());
    }

    void magneticScaleAloneIsRefused() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = magneticReviewProject(project_dir.path());
        edi::Parameter *magnetic = nullptr, *nuclear = nullptr;
        edi::FitSequenceOptions options;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;
            if (entry.category != "linked_structure" || entry.name != "scale") continue;
            (entry.row_label == "ceb6" ? nuclear : magnetic) = entry.parameter;
            (entry.row_label == "ceb6" ? options.fixed : options.subset).push_back(entry.path);
        }
        QVERIFY(magnetic && nuclear);
        const double held = present(nuclear).value.get();
        const double follows = magneticReviewTiedScale(project, project.experiment());
        const double entered = 3. * follows;
        magnetic->value = entered;
        measureMagneticReviewPattern(project, {{magnetic, follows}});
        const auto before = edi::project_edi_files(project);
        const auto calculations = edi::engine_calculations().load();
        options.shown = true;
        edi::FitSequenceRun run(project, options);
        run.begin();
        QVERIFY(run.finished());
        QVERIFY(!run.next_inputs().has_value());
        const auto& report = run.report();
        QCOMPARE(report.status, std::string("refused"));
        QCOMPARE(report.reason, std::string("no_eligible_parameter"));
        QVERIFY(report.project_restored && !report.result);
        QVERIFY(report.relations_added.empty() && report.stages.empty());
        QVERIFY(std::ranges::any_of(report.held, [&](const auto& row) {
            return row.path == options.subset.front() && row.rule == "structure.scale:magnetic_scale_relation_alone" &&
                   row.value == entered;
        }));
        QCOMPARE(edi::engine_calculations().load(), calculations);
        QCOMPARE(edi::project_edi_files(project), before);
        QCOMPARE(nuclear->value.get(), held);
        QCOMPARE(magnetic->dependence, edi::Dependence::Independent);
        QCOMPARE(magnetic->value.get(), entered);
        (void)edi::fit_sequence_report_json(report);
        (void)edi::fit_sequence_report_text(report);
    }

    // Versions up to 26.20 saved a magnetic parent that does not hold its child without the mark that says so. Such a file
    // opens, with the parent kept and marked, a message, and the mark in the next save. A file that states the parent is
    // declared, or whose parent cell cannot hold the child's, is refused.
    void magneticParentWithoutItsMarkIsKept_data() {
        QTest::addColumn<QString>("fixture");
        QTest::newRow("type IV") << "type-iv";
        QTest::newRow("unverified") << "unverified";
    }
    void magneticParentWithoutItsMarkIsKept() {
        QFETCH(QString, fixture);
        const QString source = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/magnetic_type_iv/gui/") + fixture;
        QFile file(source + "/structures/parent.edi");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString marked = QString::fromUtf8(file.readAll());
        const QString mark = QStringLiteral("_parent_space_group.derived true\n");
        QVERIFY(marked.contains(mark));
        const auto read = [](QString text, const QString& from, const QString& to, std::vector<std::string>& messages) {
            return edi::structure_from_edi_text(text.replace(from, to).toStdString(), "parent.edi",
                                                [&messages](const std::string& message) { messages.push_back(message); });
        };
        const auto kept = [](const std::vector<std::string>& messages) {
            return std::count_if(messages.begin(), messages.end(), [](const std::string& message) {
                return message.find("P n m a does not hold the magnetic operations. It is kept") != std::string::npos;
            });
        };
        std::vector<std::string> messages;
        const auto opened = read(marked, mark, "", messages);
        QCOMPARE(kept(messages), 1);
        messages.clear();
        QCOMPARE(opened.magnetic->parent.derived, std::string("true"));
        QCOMPARE(opened.magnetic->parent.name_h_m_alt, std::string("P n m a"));

        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto sink = [&messages](const std::string& message) { messages.push_back(message); };
        const std::string saved = folder.filePath("saved").toStdString();
        {
            const std::filesystem::path unmarked = folder.filePath("unmarked").toStdString();
            std::filesystem::copy(source.toStdString(), unmarked, std::filesystem::copy_options::recursive);
            QFile parent(folder.filePath("unmarked/structures/parent.edi"));
            QVERIFY(parent.open(QIODevice::WriteOnly));
            parent.write(QString(marked).remove(mark).toUtf8());
            parent.close();
            auto project = edi::load_project(unmarked.string(), sink);
            QCOMPARE(kept(messages), 1);
            edi::save_project_as(project, saved);
        }
        messages.clear();
        const auto again = edi::load_project(saved, sink);
        QCOMPARE(kept(messages), 0);
        QCOMPARE(again.structures.front()->magnetic->parent.derived, std::string("true"));

        QVERIFY_THROWS_EXCEPTION(std::exception, read(marked, mark, "_parent_space_group.derived false\n", messages));
        QString axes = marked;
        axes.remove(mark);
        QVERIFY_THROWS_EXCEPTION(std::exception, read(axes, "\"a,b,2c;0,0,0\"", "\"a,b,3/2c;0,0,0\"", messages));
        QCOMPARE(kept(messages), 0);
    }

    // Datasets fitted one by one: the reported start is every one's as entered, summed here from their own patterns.
    void independentDatasetsReportTheirOwnStart() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = twoDatasetsFittedAlone(project_dir.path());
        edi::FitSequenceOptions options;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;
            if (entry.category == "linked_structure" && entry.name == "scale") {
                options.subset.push_back(entry.path);
                entry.parameter->value = (options.subset.size() == 1 ? 0.9 : 1.2) * entry.parameter->value.get();
            }
        }
        QCOMPARE(options.subset.size(), std::size_t{2});
        project.calculate();
        double start_sum = 0;
        std::size_t points = 0;
        for (std::size_t at = 0; at < 2; ++at) {
            const auto pattern = edi::capture_pattern(project, at);
            QVERIFY(pattern.x && pattern.meas && pattern.su && pattern.calc);
            for (std::size_t i = 0; i < pattern.x->size(); ++i) {
                const double x = (*pattern.x)[i];
                if (std::any_of(pattern.excluded.begin(), pattern.excluded.end(),
                                [&](const auto& band) { return x >= band.x_min && x <= band.x_max; })) continue;
                const double residual = ((*pattern.meas)[i] - (*pattern.calc)[i]) / (*pattern.su)[i];
                start_sum += residual * residual;
                ++points;
            }
        }
        const auto report = edi::run_fit_sequence(project, options);
        for (const auto& stage : report.stages)
            qInfo("stage %s %s %s %s", stage.scope.c_str(), stage.name.c_str(), stage.status.c_str(), stage.reason.c_str());
        QVERIFY2(report.status == "completed", (report.status + ": " + report.reason).c_str());
        QCOMPARE(report.n_points, points);
        const double reported = report.reduced_chi_square_start * static_cast<double>(report.n_points - report.n_free);
        QVERIFY2(std::abs(reported - start_sum) < 1e-6 * start_sum, qPrintable(QStringLiteral("%1 vs %2").arg(reported).arg(start_sum)));
        QVERIFY(report.reduced_chi_square < report.reduced_chi_square_start);
    }

    // Datasets fitted one by one, one of which has something to vary: that one is what the fit is said to fit, at every
    // fit of the sequence, and the other is not.
    void independentFitNamesOnlyTheDatasetItFits() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = twoDatasetsFittedAlone(project_dir.path());
        edi::FitSequenceOptions options;
        options.shown = true;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;
            if (entry.block_name == "west" && entry.category == "linked_structure" && entry.name == "scale") {
                options.subset.push_back(entry.path);
                entry.parameter->value = 0.9 * entry.parameter->value.get();
            }
        }
        QCOMPARE(options.subset.size(), std::size_t{1});
        edi::FitSequenceRun run(project, byStages(project, options));
        run.begin();
        int fits = 0;
        while (const auto inputs = run.next_inputs()) {
            ++fits;
            QCOMPARE(inputs->mode, std::string("independent"));
            QCOMPARE(inputs->experiments, std::vector<std::string>{"west"});
            run.run_fit(project);
        }
        QVERIFY(fits >= 1);
        QVERIFY2(run.report().status == "completed", (run.report().status + ": " + run.report().reason).c_str());
        // The other dataset changed in none of them, so no fit is refused for want of its numbers.
        for (const auto* row : run.report().in_order()) QVERIFY2(row->reason.find("check_unavailable") == std::string::npos, row->reason.c_str());
    }

    // An automatic background term first stands in for a width entered too wide, then neither can be told from nothing.
    // The width goes to zero. The pattern always has a background, so its term stays fitted, however little the data tell
    // it, alone on its dataset or with the scale: the sequence's own move, never read as an edit by hand.
    void independentAutomaticBackgroundStaysFitted_data() {
        QTest::addColumn<bool>("scale_too");
        QTest::newRow("nothing else left to fit") << false;
        QTest::newRow("its scale still fitted") << true;
    }
    void independentAutomaticBackgroundStaysFitted() {
        QFETCH(bool, scale_too);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = twoDatasetsFittedAlone(project_dir.path());
        auto& east = *project.experiments[0];
        edi::Parameter *width = nullptr, *term = nullptr;
        std::string term_path;
        edi::FitSequenceOptions options;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;
            const bool scale = entry.category == "linked_structure" && entry.name == "scale" && (scale_too || entry.block_name == "west");
            const bool width_term = entry.block_name == "east" && entry.name == "broad_lorentz_x";
            const bool background = entry.parameter == &east.background_terms.back()->coef;
            if (scale || width_term || background) options.subset.push_back(entry.path);
            if (width_term) width = entry.parameter;
            if (background) {
                term = entry.parameter;
                term_path = entry.path;
            }
        }
        QVERIFY(width && term);
        const double entered = 0.5;  // the true value too, and far less than its uncertainty
        term->value = entered;
        // Data the model gives with that width at zero, one standard uncertainty above and below in turn.
        width->value = 0.0;
        project.calculate();
        auto& data = present(east.data);
        auto measured = data.intensity_meas.get();
        const auto& calculated = data.intensity_calc.values();
        const auto& su = data.intensity_meas_su.get();
        for (std::size_t i = 0; i < std::min(measured.size(), calculated.size()); ++i)
            if (std::isfinite(calculated[i])) measured[i] = calculated[i] + (i % 2 ? su[i] : -su[i]);
        data.intensity_meas = measured;
        width->value = 0.05;
        edi::set_background_estimate_mode(east, "auto");
        edi::retain_background_estimate(east);  // the terms as entered are its estimate
        edi::FitSequenceRun run(project, byStages(project, options));
        run.begin();
        while (!run.finished()) run.run_fit(project);
        const auto& report = run.report();
        qInfo().noquote() << QString::fromStdString(edi::fit_sequence_report_text(report));
        for (const auto* row : report.in_order())
            QVERIFY2(row->reason.find("check_unavailable") == std::string::npos && row->reason.find("engine_refusal") == std::string::npos,
                     row->reason.c_str());
        QVERIFY2(report.status == "completed", (report.status + ": " + report.reason).c_str());
        QCOMPARE(width->value.get(), 0.0);
        QVERIFY(std::ranges::none_of(report.held, [&](const auto& item) { return item.path == term_path; }));
        QVERIFY(term->free.get());
        const double spread = term->uncertainty.get().number().value_or(0.0);
        QVERIFY2(spread > 0 && std::abs(term->value.get() - entered) < 2 * spread, qPrintable(QStringLiteral("%1 with s.u. %2").arg(term->value.get()).arg(spread)));
        QVERIFY(std::abs(term->value.get()) < 2 * spread);  // so little that a term a model may do without would be held
    }

    // Datasets fitted one by one: one's only direction turns out to be nothing, so it is held at zero and that dataset
    // has no fit left. Its entered value was not zero, so it changes all the same, and is judged with the one fitted.
    void independentDatasetThatOnlyLosesATermIsJudgedToo() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = twoDatasetsFittedAlone(project_dir.path());
        edi::Parameter* width = nullptr;
        std::string width_path;
        edi::FitSequenceOptions options;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;
            const bool scale = entry.block_name == "west" && entry.category == "linked_structure" && entry.name == "scale";
            const bool width_term = entry.block_name == "east" && entry.name == "broad_lorentz_x";
            if (scale || width_term) options.subset.push_back(entry.path);
            if (width_term) {
                width = entry.parameter;
                width_path = entry.path;
            }
        }
        QVERIFY(width && options.subset.size() == 2);
        // Data the model gives with that width at zero, one standard uncertainty above and below in turn.
        width->value = 0.0;
        project.calculate();
        auto& data = present(project.experiments[0]->data);
        auto measured = data.intensity_meas.get();
        const auto& calculated = data.intensity_calc.values();
        const auto& su = data.intensity_meas_su.get();
        for (std::size_t i = 0; i < std::min(measured.size(), calculated.size()); ++i)
            if (std::isfinite(calculated[i])) measured[i] = calculated[i] + (i % 2 ? su[i] : -su[i]);
        data.intensity_meas = measured;
        width->value = 0.05;
        edi::FitSequenceRun run(project, byStages(project, options));
        run.begin();
        while (!run.finished()) run.run_fit(project);
        const auto& report = run.report();
        QVERIFY2(report.status == "completed", (report.status + ": " + report.reason).c_str());
        const auto held = std::ranges::find_if(report.held, [&](const auto& item) { return item.path == width_path; });
        QVERIFY(held != report.held.end());
        QVERIFY2(held->rule == "undetermined" || held->rule == "negative", held->rule.c_str());
        QCOMPARE(held->value, 0.0);
        for (const auto* row : report.in_order()) {
            QVERIFY2(row->reason.find("check_unavailable") == std::string::npos, row->reason.c_str());
        }
        QCOMPARE(width->value.get(), 0.0);
        // The held refit of the other dataset is kept with it.
        QVERIFY(std::ranges::any_of(report.stages, [&](const auto& row) {
            return row.status == "reduced" && std::ranges::find(row.retry_removed, width_path) != row.retry_removed.end();
        }));
    }

    // A dataset the model already matches exactly starts at 0, which is a start like any other.
    void independentDatasetThatStartsExactCounts() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = twoDatasetsFittedAlone(project_dir.path());
        project.calculate();
        auto& exact = present(project.experiments[1]->data);
        auto measured = exact.intensity_meas.get();
        const auto& calculated = exact.intensity_calc.values();
        for (std::size_t i = 0; i < std::min(measured.size(), calculated.size()); ++i)
            if (std::isfinite(calculated[i])) measured[i] = calculated[i];
        exact.intensity_meas = measured;
        edi::FitSequenceOptions options;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = false;
            if (entry.category != "linked_structure" || entry.name != "scale") continue;
            options.subset.push_back(entry.path);
            if (entry.block_name == "east") entry.parameter->value = 0.9 * entry.parameter->value.get();
        }
        QCOMPARE(options.subset.size(), std::size_t{2});
        const auto report = edi::run_fit_sequence(project, options);
        QVERIFY2(report.status == "completed", (report.status + ": " + report.reason).c_str());
        QCOMPARE(report.banks.size(), std::size_t{2});
        QVERIFY(std::isfinite(report.reduced_chi_square_start));
        QVERIFY(report.reduced_chi_square < report.reduced_chi_square_start);
    }

    // A start no tied fit can reach: data that are the pattern of the two scales apart, so its sum of squares is 0. The
    // scale stage hands back, and the one fit, though it lowers the tied start, is worse than the project as entered, so
    // nothing is adopted.
    void tiedScalesWorseThanTheStartAreNotAdopted() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ceb6-d20/project");
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        for (auto& link : project.experiment().linked_structures) link->enabled = true;
        edi::FitSequenceOptions options;
        for (const auto& entry : edi::parameter_entries(project)) {
            if (!entry.parameter) continue;
            entry.parameter->free = entry.category == "linked_structure" && entry.name == "scale";
            if (entry.parameter->free.get()) options.subset.push_back(entry.path);
        }
        QCOMPARE(options.subset.size(), std::size_t{2});
        for (auto& structure : project.structures)  // the example's difference pattern has no nuclear scattering
            if (structure->name.value() == "ceb6") structure->scattering_lengths_fm = std::map<std::string, double>{{"Ce", 4.84}, {"B", 6.65}};
        measureTheCalculatedPattern(project);
        const auto values = [&project] {
            std::vector<double> out;
            for (const auto* parameter : project.parameters()) out.push_back(parameter->value.get());
            return out;
        };
        const auto before = values();
        const auto report = edi::run_fit_sequence(project, options);
        qInfo("tied against apart: %s %s", report.status.c_str(), report.reason.c_str());
        for (const auto& stage : report.stages) {
            qInfo("stage %s %s %s chi2 %g -> %g", stage.name.c_str(), stage.status.c_str(), stage.reason.c_str(),
                  stage.chi_square_before, stage.chi_square_after);
            QVERIFY2(stage.accepted.empty(), stage.name.c_str());
        }
        QVERIFY2(report.status != "completed", report.reason.c_str());
        QVERIFY(report.project_restored);
        QCOMPARE(values(), before);
        QVERIFY(project.constraints.empty());
    }

    // The first shown stage reports the sequence's start, as the one-call sequence does: the status bar's before.
    void shownStageReportsTheSequenceStart_data() {
        QTest::addColumn<QString>("example");
        QTest::addColumn<bool>("marked");
        QTest::newRow("first group") << "sc-neut-cwl_tb2ti2o7-heidi" << false;
        QTest::newRow("one fit of everything marked") << "pd-neut-cwl_lbco-hrpt" << true;
    }
    void shownStageReportsTheSequenceStart() {
        QFETCH(QString, example);
        QFETCH(bool, marked);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto live = edi::load_project((QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/") + example + "/project").toStdString());
        live.path = project_dir.path().toStdString();
        live.metadata.path = live.path;
        const auto options = marked ? edi::FitSequenceOptions{} : byStages(live);
        QObject owner;
        edi::work::Worker worker([&owner](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
        });
        std::vector<double> starts;
        edi::FitJob::Hooks hooks;
        hooks.started = [&starts](const edi::FitPreamble& preamble) { starts.push_back(preamble.pre_fit.reduced_chi_square); };
        edi::FitJob job(live, worker, std::move(hooks));
        QVERIFY(job.begin_sequence(options));
        std::optional<edi::FitSequenceStageOutcome> first;
        QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>& outcomes) { if (!outcomes.empty()) first = outcomes.front(); }));
        QTRY_VERIFY_WITH_TIMEOUT(first.has_value(), 120000);
        // A single crystal has no profile, so its groups begin with the scale.
        QCOMPARE(present(first).name, marked ? std::string("first_fit") : std::string("structure.scale"));
        QCOMPARE(starts.size(), std::size_t{1});
        QVERIFY(starts.front() > 0);
        QCOMPARE(starts.front(), present(first).chi_square_before);
        QVERIFY(job.abandon_sequence());
    }

    // Shown one fit at a time, the sequence waits before each of its fits, retries and the last fits included, and ends
    // as one call of it does. A fit it does not keep is shown, and the Undo step offered then brings back the kept values.
    void sequenceWaitsBeforeEveryFit() {
        const std::string source = EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project";
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto live = edi::load_project(source);
        live.path = project_dir.path().toStdString();
        live.metadata.path = live.path;
        for (auto* parameter : live.parameters()) parameter->free = false;
        auto whole = live;
        QTemporaryDir other_dir;
        whole.path = other_dir.path().toStdString();
        whole.metadata.path = whole.path;
        edi::FitSequenceOptions as_shown;  // ends with a fit of the kept boxes, as the job's does
        as_shown.shown = true;
        const auto expected = edi::run_fit_sequence(whole, as_shown);
        // The results of an earlier fit, in the project's folder: no fit before the adoption touches them.
        const QStringList results{"results.csv", "results_experiments.csv"};
        const auto written = [&] {
            QStringList out;
            for (const auto& name : results) {
                QFile file(project_dir.filePath("analysis/" + name));
                out << (file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QStringLiteral("absent"));
            }
            return out;
        };
        QVERIFY(QDir(project_dir.path()).mkpath("analysis"));
        for (const auto& name : results) {
            QFile file(project_dir.filePath("analysis/" + name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("earlier\n");
        }
        QObject owner;
        edi::work::Worker worker([&owner](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
        });
        edi::FitJob job(live, worker, {});
        QVERIFY(job.begin_sequence({}));
        std::vector<edi::FitSequenceStageOutcome> told;
        std::map<std::string, int> fits;
        int undone = 0, rejected = 0;
        while (!job.sequence_finished()) {
            const auto inputs = job.sequence_inputs();
            if (!inputs) QFAIL("Every step of Auto fit has its inputs");
            ++fits[inputs->name];
            bool ended = false;
            QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>& outcomes) {
                told.insert(told.end(), outcomes.begin(), outcomes.end());
                ended = true;
            }));
            QTRY_VERIFY_WITH_TIMEOUT(ended, 120000);
            QCOMPARE(written(), QStringList({"earlier\n", "earlier\n"}));
            QVERIFY(job.sequence_trial() != edi::FitTrial::None);
            rejected += int(job.sequence_trial() == edi::FitTrial::Rejected);
            QVERIFY(job.show_sequence_stage());
            if (const auto back = job.sequence_back()) {
                ++undone;
                const auto owned = job.sequence_owned();
                edi::Edit::restore_relations(live, present(back))();
                job.sequence_wrote(owned);
                QVERIFY(!job.sequence_back());
            }
        }
        const auto* report = job.sequence_report();
        QVERIFY(report);
        QCOMPARE(report->status, expected.status);
        QCOMPARE(report->reason, expected.reason);
        QCOMPARE(report->reduced_chi_square, expected.reduced_chi_square);
        QCOMPARE(report->stages.size(), expected.stages.size());
        bool retried = false;
        // Everything that ended was told in the order the report keeps.
        auto rows = report->in_order();
        // A last fit left out because it would free the same had no fit to end: only the report has its row.
        QCOMPARE(edi::fit_sequence_nothing_else(*report), edi::fit_sequence_nothing_else(expected));
        if (edi::fit_sequence_nothing_else(*report)) {
            QVERIFY(rows.back()->fits.empty());
            rows.pop_back();
        }
        QCOMPARE(told.size(), rows.size());
        std::map<std::string, int> listed;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& row = *expected.in_order().at(i);
            QCOMPARE(told.at(i).name, row.name);
            QCOMPARE(rows[i]->name, row.name);
            QCOMPARE(told.at(i).status, row.status);
            QCOMPARE(told.at(i).chi_square_after, row.chi_square_after);
            int iterations = 0;
            for (const auto& fit : rows[i]->fits) iterations += fit.iterations;
            QCOMPARE(rows[i]->iterations, iterations);
            QVERIFY(row.status == "skipped" || !rows[i]->fits.empty());
            if (rows[i]->status == "accepted" || rows[i]->status == "reduced") QCOMPARE(rows[i]->fits.back().reason, std::string());
            if (!rows[i]->fits.empty()) listed[row.name] += int(rows[i]->fits.size());
            retried = retried || rows[i]->fits.size() > 1;
        }
        // Each click on Fit is one fit of the report, and the other way round.
        QCOMPARE(listed, fits);
        QVERIFY2(retried, "A stage is expected to be tried twice");
        QVERIFY(undone >= rejected);
        QVERIFY(fits["everything"] > 0);
    }

    // The fits of a group share 100 iterations. With stop rules that let the magnetic tail run on, a fit of everything uses
    // them up: it is undone, says which rule ended it, and the groups follow.
    void sequenceGoesOnWhenAStageUsesItsIterations_data() {
        QTest::addColumn<int>("limit");
        QTest::newRow("project limit 1") << 1;
        QTest::newRow("project limit 1000") << 1000;
    }
    void sequenceGoesOnWhenAStageUsesItsIterations() {
        QFETCH(int, limit);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project");
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        project.minimizer_stop_rules = "shift_su";
        project.minimizer_chi_square_tolerance = 1e-18;
        project.minimizer_shift_tolerance = 1e-6;
        project.minimizer_max_iterations = limit;
        const auto report = edi::run_fit_sequence(project, {});
        QCOMPARE(project.minimizer_max_iterations, limit);
        int most = 0;
        for (const auto* row : report.in_order()) {
            qInfo("%s %s %d iterations, %zu fits, %s", row->name.c_str(), row->status.c_str(), row->iterations, row->fits.size(), row->reason.c_str());
            most = std::max(most, row->iterations);
            QCOMPARE(row->many_iterations, row->iterations > 20);
        }
        QVERIFY(std::isfinite(report.reduced_chi_square) && report.rp && report.rwp && report.rexp);
        if (limit > 100) {  // a higher limit of the project's own raises the budget
            QCOMPARE(report.status, std::string("completed"));
            QVERIFY(most > 100);
            return;
        }
        // Both fits of everything end there and are undone. The groups, with a budget each, bring the run to its end.
        QCOMPARE(report.status, std::string("completed"));
        QCOMPARE(report.reason, std::string("ticked_groups"));
        QCOMPARE(most, 100);
        int stopped = 0;
        for (const auto* row : report.in_order()) {
            if (row->iterations < 100) continue;
            ++stopped;
            QCOMPARE(row->name, std::string("first_fit"));
            QCOMPARE(row->status, std::string("undone"));
            QVERIFY2(row->reason.ends_with("not_converged:max_iterations"), row->reason.c_str());
        }
        QCOMPARE(stopped, 2);
    }

    // A Stop may come after a fit ran and before its result was shown. The report then gives none of that fit's numbers,
    // whether its stage had ended with it, or waits for another fit.
    void stoppedReportLeavesTheUnshownFitOut_data() {
        QTest::addColumn<bool>("alone");
        QTest::addColumn<bool>("marked");
        QTest::newRow("one dataset") << false << false;
        QTest::newRow("datasets fitted alone") << true << false;
        QTest::newRow("one fit of everything marked") << false << true;
    }
    void stoppedReportLeavesTheUnshownFitOut() {
        QFETCH(bool, alone);
        QFETCH(bool, marked);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto project = alone ? twoDatasetsFittedAlone(project_dir.path())
                             : edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project");
        project.path = project_dir.path().toStdString();
        project.metadata.path = project.path;
        edi::FitSequenceRun run(project, marked ? edi::FitSequenceOptions{} : byStages(project));
        run.begin();
        int ended = 0, waiting = 0;
        while (!run.finished()) {
            const auto shown = run.report();
            run.run_fit(project);
            const auto now = run.report();
            const auto stopped = run.stopped_report();
            const auto rows = stopped.in_order();
            const auto cancelled = std::ranges::count_if(rows, [](const auto* row) { return row->status == "cancelled"; });
            QCOMPARE(cancelled, std::ptrdiff_t(1));
            const auto& row = **std::ranges::find_if(rows, [](const auto* item) { return item->status == "cancelled"; });
            QVERIFY(!row.fits.empty());
            const auto& last = row.fits.back();
            QCOMPARE(last.reason, std::string("cancelled"));
            QVERIFY(!std::isfinite(last.chi_square) && !last.rwp && last.iterations == 0);
            QVERIFY(!std::isfinite(row.chi_square_after) && !row.rwp && row.accepted.empty());
            // Nothing measured on the fit nobody saw, nor held because of it.
            QVERIFY(row.residual_windows.empty() && row.pair_first.empty() && row.pair_second.empty());
            QVERIFY(!std::isfinite(row.pair_correlation));
            QCOMPARE(row.retry_removed, last.held);
            if (row.fits.size() == 1) QVERIFY(!std::isfinite(row.chi_square_trial));
            QVERIFY(last.bank_iterations.empty());
            for (const auto& [bank, count] : row.bank_iterations) {
                int spent = 0;
                for (const auto& fit : row.fits)
                    if (const auto own = fit.bank_iterations.find(bank); own != fit.bank_iterations.end()) spent += own->second;
                QCOMPARE(count, spent);
            }
            int before = 0;
            for (const auto& fit : row.fits) before += fit.iterations;
            QCOMPARE(row.iterations, before);
            // The kept result is the one shown last.
            QCOMPARE(stopped.weighted_sum_of_squares, shown.weighted_sum_of_squares);
            QCOMPARE(stopped.n_free, shown.n_free);
            if (now.stages.size() > shown.stages.size()) ++ended;
            else ++waiting;
        }
        QVERIFY2(ended > 0, "No fit ended its group");
        if (!alone) QVERIFY2(waiting > 0, "A stage is expected to wait for its second fit");
    }

    // A fit of the scales that a Stop took back after its end is still told as one, as when it was stopped on its way.
    void aStoppedFitOfTheScalesIsNamedSo() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_yap-spodi_3k/project");
        edi::FitSequenceOptions options;
        options.shown = true;
        edi::FitSequenceRun run(project, options);
        run.begin();
        run.run_fit(project);
        const auto stopped = run.stopped_report();
        QVERIFY(!stopped.stages.empty() && !stopped.stages.back().fits.empty());
        const auto& last = stopped.stages.back().fits.back();
        QCOMPARE(last.reason, std::string("cancelled"));
        QCOMPARE(last.kind, std::string("scales"));
    }

    // Datasets fitted one by one have Rp and Rexp of their own and of all their points together.
    void independentFitsPoolTheirAgreement() {
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        // The same measurement twice: the factors of both together are those of each.
        auto project = twoDatasetsFittedAlone(project_dir.path());
        const auto both = project.fit_independent({}, {}, {}, {}, {}, {});
        QCOMPARE(both.banks.size(), std::size_t(2));
        const auto& pooled = project.fit_result;
        QVERIFY(pooled.prof_r_factor && pooled.prof_wr_expected && pooled.prof_wr_factor && pooled.reduced_chi_square);
        const auto near = [](double a, double b, double relative) { return std::abs(a - b) <= relative * std::abs(b); };
        for (const auto& bank : project.experiments) {
            QVERIFY(bank->fit_prof_r_factor && near(present(pooled.prof_r_factor), present(bank->fit_prof_r_factor), 1e-6));
            QVERIFY(bank->fit_prof_wr_expected && near(present(pooled.prof_wr_expected), present(bank->fit_prof_wr_expected), 1e-6));
        }
        // Rwp / Rexp is the square root of the reduced chi-square, whoever pooled them.
        QVERIFY(near(std::pow(present(pooled.prof_wr_factor) / present(pooled.prof_wr_expected), 2), present(pooled.reduced_chi_square), 1e-6));
    }

    // An experiment whose linked file is missing has nothing to fit: refused before any stage, with the reason.
    void sequenceRefusesAnExperimentWithoutData() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        project.experiment().data.reset();
        const edi::FitSequenceRun run(project, {});
        QVERIFY(run.finished());
        QCOMPARE(run.report().status, std::string("refused"));
        QVERIFY2(run.report().reason.starts_with("missing_prerequisite: experiment 'hrpt' holds no measured data"),
                 run.report().reason.c_str());
        QVERIFY(run.report().stages.empty() && run.report().project_restored);
        // Only the experiments the request fits matter: beside one with data, a fit of the project leaves this one out.
        auto other = std::make_shared<edi::BraggPdExperiment>(project.experiment());
        other->name = std::string("other");
        other->data = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project").experiment().data;
        project.experiments.push_back(other);
        project.fitting_mode = "joint";
        QCOMPARE(edi::fit_sequence_missing_data(project, {}), std::string());
        edi::FitSequenceOptions named;
        named.experiments = {"other"};
        QCOMPARE(edi::fit_sequence_missing_data(project, named), std::string());
        named.experiments = {"hrpt"};
        const auto missing = edi::fit_sequence_missing_data(project, named);
        QVERIFY2(missing.starts_with("missing_prerequisite: experiment 'hrpt' holds no measured data"), missing.c_str());
    }

    // ADR-0026: the desktop's fit writes the adopted fit's two records once. Save keeps those bytes, also after
    // Undo restores the model. The two routes here are a single fit and an adopted, shown sequence.
    void savedProjectKeepsTheAdoptedFitsResults_data() {
        QTest::addColumn<bool>("sequence");
        QTest::addColumn<bool>("delete_record_before_undo");
        QTest::newRow("single fit") << false << false;
        QTest::newRow("shown sequence") << true << false;
        QTest::newRow("deleted record stays absent after undo") << false << true;
        QTest::newRow("deleted shown record stays absent after undo") << true << true;
    }
    void savedProjectKeepsTheAdoptedFitsResults() {
        QFETCH(bool, sequence);
        QFETCH(bool, delete_record_before_undo);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/sc-neut-cwl_tb2ti2o7-heidi/project");
        live.path = project_dir.path().toStdString();
        live.metadata.path = live.path;
        edi::save_project(live, live.path);
        const double start_scale = reviewScale(live.experiment(), "tb2ti2o7").value.get();
        const QDir analysis(project_dir.filePath("analysis"));
        const QStringList names{QStringLiteral("results.csv"), QStringLiteral("results_experiments.csv")};
        const auto missing = [&] {
            return std::ranges::none_of(names, [&analysis](const QString& name) { return analysis.exists(name); });
        };
        QVERIFY2(missing(), "The fixture has no reports before a fit is accepted");
        const auto read = [&analysis](const QString& name) {
            QFile file(analysis.filePath(name));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
        };
        QObject owner;
        edi::work::Worker worker([&owner](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
        });
        std::optional<edi::FitReport> done;
        edi::FitJob::Hooks hooks;
        hooks.finished = [&done](const edi::FitReport& report) { done = report; };
        int writes = 0;
        hooks.record_written = [&writes] { ++writes; };
        edi::FitJob job(live, worker, std::move(hooks));
        if (sequence) {
            QVERIFY(job.begin_sequence(byStages(live)));
            bool ended = false;
            QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>&) { ended = true; }));
            QTRY_VERIFY_WITH_TIMEOUT(ended, 120000);
            QVERIFY(job.show_sequence_stage());
            QVERIFY(job.rebase_sequence({}, false));
            QVERIFY2(missing(), "A shown stage has published no reports of its own");
            QVERIFY(job.finish_sequence());
        } else {
            QVERIFY(job.start());
        }
        QTRY_VERIFY_WITH_TIMEOUT(done.has_value(), 120000);
        QVERIFY2(present(done).adopted(), present(done).refusal.c_str());
        QTRY_COMPARE_WITH_TIMEOUT(writes, 1, 30000);
        QList<QByteArray> records;
        QList<QMap<QByteArray, QByteArray>> rows;
        const QList<QByteArray> headings{"point,fit_result.reduced_chi_square,fit_result.success,fit_result.iterations,",
                                         "point,experiment,file_path,"};
        for (const QString& name : names) {
            const auto& heading = headings.at(records.size());
            records << read(name);
            QVERIFY2(!records.back().isEmpty(), qPrintable(name));
            const auto lines = records.back().split('\n');
            QCOMPARE(lines.size(), 3);  // header, one report, terminating line break
            QVERIFY2(lines.last().isEmpty(), "The accepted result row ends with a newline");
            QVERIFY2(lines.front().startsWith(heading), lines.front().constData());
            // This witness has one plain row in each file: names, the relative experiment path, and numbers.
            const auto header = lines.front().trimmed().split(',');
            const auto cells = lines[1].trimmed().split(',');
            QCOMPARE(cells.size(), header.size());
            QMap<QByteArray, QByteArray> row;
            for (qsizetype column = 0; column < header.size(); ++column)
                row.insert(header[column], cells[column]);
            QCOMPARE(row.size(), header.size());
            QCOMPARE(row.value("point"), QByteArray("fit"));
            rows << row;
        }
        const auto& fit = present(present(done).result);
        QCOMPARE(rows.front().value("fit_result.success"), QByteArray(fit.converged ? "True" : "False"));
        QCOMPARE(rows.front().value("fit_result.iterations"), QByteArray::number(fit.iterations));
        QVERIFY(std::isfinite(fit.reduced_chi_square));
        bool chi_read = false;
        const double recorded_chi = rows.front().value("fit_result.reduced_chi_square").toDouble(&chi_read);
        QVERIFY2(chi_read, "results.csv must have the adopted fit's reduced chi-square");
        QCOMPARE(recorded_chi, crysta::round_significant(fit.reduced_chi_square, 2));
        const auto& experiment = rows.back();
        QCOMPARE(experiment.value("experiment"), QByteArray("heidi"));
        QCOMPARE(experiment.value("file_path"), QByteArray("experiments/heidi.edi"));
        const auto& scale = reviewScale(live.experiment(), "tb2ti2o7");
        QVERIFY(scale.value.get() != start_scale);
        const auto rounded = edi::file_text(scale, "iucr_99");
        bool scale_read = false;
        const double recorded_scale = experiment.value("linked_structure.tb2ti2o7.scale").toDouble(&scale_read);
        QVERIFY2(scale_read, "results_experiments.csv must have the adopted scale for tb2ti2o7");
        QCOMPARE(recorded_scale, std::stod(rounded.value));
        const auto su = scale.uncertainty.get();
        QVERIFY2(su.is_known() && su.value() > 0.0, "The adopted tb2ti2o7 scale has a positive standard uncertainty");
        const auto rounded_su = crysta::round_value_su(scale.value.get(), su.value(), crysta::SuRule::Iucr99).su;
        bool su_read = false;
        const double recorded_su = experiment.value("linked_structure.tb2ti2o7.scale.uncertainty").toDouble(&su_read);
        QVERIFY2(su_read, "results_experiments.csv must have the adopted scale's standard uncertainty");
        QCOMPARE(recorded_su, std::stod(rounded_su));

        const auto save = [&live] {  // the two steps of the app's save
            edi::save_project(live, live.path);
            edi::adopt_saved_project(live, live.path);
        };
        save();
        QVERIFY(edi::load_project(live.path).fit_result.held());
        for (qsizetype index = 0; index < names.size(); ++index)
            QCOMPARE(read(names[index]), records[index]);
        if (delete_record_before_undo) {
            // ADR-0026: only a fit writes a record, so a save of the live fit leaves the deleted files away too.
            for (const QString& name : names)
                QVERIFY2(QFile::remove(analysis.filePath(name)), qPrintable(name));
            save();
            QVERIFY(edi::load_project(live.path).fit_result.held());
            QVERIFY2(missing(), "Save leaves the reports absent while the adopted fit is still held");
        }
        edi::Edit::undo_fit(live)();
        QCOMPARE(reviewScale(live.experiment(), "tb2ti2o7").value.get(), start_scale);
        QVERIFY(!live.fit_result.held());
        if (delete_record_before_undo)
            QVERIFY2(missing(), "Undo Fit leaves the removed reports absent");
        save();
        QVERIFY(!edi::load_project(live.path).fit_result.held());
        for (qsizetype index = 0; index < names.size(); ++index) {
            if (delete_record_before_undo)
                QVERIFY2(!analysis.exists(names[index]), qPrintable(names[index]));
            else
                QCOMPARE(read(names[index]), records[index]);
        }
        QCOMPARE(writes, 1);
    }

    // A fitted value was changed, so the fit is outdated: a save leaves its figures as it leaves its tables, and the
    // reopened project says so with the numbers of the fit (ADR-0152).
    void aSaveKeepsTheFiguresOfAnOutdatedFit_data() {
        QTest::addColumn<QString>("example");
        QTest::addColumn<bool>("app");
        for (const bool app : {true, false}) {
            const char* surface = app ? "app" : "command";
            QTest::addRow("single, %s", surface) << QStringLiteral("pd-neut-cwl_lbco-hrpt") << app;
            QTest::addRow("joint, %s", surface) << QStringLiteral("pd-neut-xray-cwl_pbso4-d1a-lab") << app;
        }
    }
    void aSaveKeepsTheFiguresOfAnOutdatedFit() {
        QFETCH(QString, example);
        QFETCH(bool, app);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto project = edi::load_project((QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/") + example +
                                          QStringLiteral("/project")).toStdString());
        project.path = directory.path().toStdString();
        project.metadata.path = project.path;
        edi::save_project(project, project.path);
        project = edi::load_project(project.path);
        const auto save = [&] {
            if (!app) return edi::save_project_in_place(project, true);
            edi::save_project(project, project.path);
            edi::adopt_saved_project(project, project.path);
        };
        const auto figures = [](const edi::Project& from) {
            std::vector<double> all;
            const auto add = [&all](const std::optional<double>& value) { all.push_back(value.value_or(-1.0)); };
            const edi::FitResultRecord& result = from.fit_result;
            for (const auto& value : {result.prof_wr_factor, result.prof_r_factor, result.prof_wr_expected,
                                      result.reduced_chi_square, result.objective_value})
                add(value);
            for (const auto& bank : from.experiments) {
                for (const auto& value : {bank->fit_prof_r_factor, bank->fit_prof_wr_factor, bank->fit_chi_square}) add(value);
                for (const auto& link : bank->linked_structures) add(link->fit_bragg_r_factor);
            }
            return all;
        };
        // A file holds them in fewer digits; the changed value moves them by far more.
        const auto same = [](const std::vector<double>& one, const std::vector<double>& other) {
            return std::ranges::equal(one, other, [](double a, double b) { return std::abs(a - b) <= 1e-6 * std::abs(b); });
        };
        const auto tables = [&directory] {
            QByteArrayList held;
            for (const char* name : {"/analysis/results.csv", "/analysis/results_experiments.csv"}) {
                QFile file(directory.path() + QLatin1String(name));
                held << (file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray());
            }
            return held;
        };
        for (const edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        for (const auto& bank : project.experiments) bank->linked_structures[0]->scale.free = true;
        if (project.experiments.size() > 1) (void)project.fit_joint();
        else (void)project.fit();
        save();
        const std::vector<double> fitted = figures(project);
        const QByteArrayList written = tables();
        QVERIFY(fitted[0] > 0.0 && !written.contains(QByteArray()));
        QVERIFY(!edi::fit_outdated(project));

        edi::Parameter& scale = project.experiments[0]->linked_structures[0]->scale;
        const double value = scale.value.get();
        scale.value = value * 1.1;
        QVERIFY(edi::fit_outdated(project));
        project.refresh_calculated_pattern();
        for (int round = 0; round < 2; ++round) {
            save();
            QVERIFY(same(figures(project), fitted));
            QCOMPARE(tables(), written);
            project = edi::load_project(project.path);
            QVERIFY(same(figures(project), fitted));
            QVERIFY(edi::fit_outdated(project));
        }
    }

    // The app's own Save, after another weight or a window moved over as many points: the figures in the file stay those
    // of the fit, and the fit reads as outdated before and after the project is opened again. For a held experiment too.
    void theAppsSaveKeepsAFitOfOtherPointsOrWeights_data() {
        QTest::addColumn<bool>("weight");
        QTest::addColumn<bool>("held");
        for (const bool weight : {true, false})
            for (const bool held : {true, false})
                QTest::addRow("%s, %s", weight ? "weight" : "window", held ? "held" : "fitted") << weight << held;
    }
    void theAppsSaveKeepsAFitOfOtherPointsOrWeights() {
        QFETCH(bool, weight);
        QFETCH(bool, held);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        double window = 0.0;
        double after_window = 0.0;
        {
            auto project = edi::load_project(
                EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-xray-cwl_pbso4-d1a-lab/project");
            project.path = directory.path().toStdString();
            project.metadata.path = project.path;
            for (const edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
            project.experiments[0]->linked_structures[0]->scale.free = true;
            project.experiments[1]->linked_structures[0]->scale.free = !held;
            const auto& data = project.experiments[1]->data;
            if (!data) QFAIL("the second experiment has no data");
            const std::vector<double>& x = data->axis();
            const std::size_t middle = x.size() / 2;
            const double before_window = 0.5 * (x[middle - 1] + x[middle]);
            window = 0.5 * (x[middle] + x[middle + 1]);
            after_window = 0.5 * (x[middle + 1] + x[middle + 2]);
            project.experiments[1]->excluded_regions.push_back(edi::ExcludedRegion(before_window, window));
            edi::save_project(project, project.path);
        }
        const auto figures = [&directory] {
            QFile file(directory.filePath(QStringLiteral("analysis/analysis.edi")));
            QByteArrayList kept;
            if (!file.open(QIODevice::ReadOnly)) return kept;
            bool banks = false;
            for (const QByteArray& line : file.readAll().split('\n')) {
                banks = line.startsWith("_fit_result_bank.") || (banks && !line.trimmed().isEmpty());
                if (banks || line.startsWith("_fit_result.")) kept << line;
            }
            return kept;
        };
        edi_app::Session session(nullptr);
        const auto open = [&] {
            QVERIFY2(session.openProject(QUrl::fromLocalFile(directory.path())), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->calculating(), 60000);
        };
        const auto save = [&] {
            // A save waits while a fit's results are taken over.
            QTRY_VERIFY2_WITH_TIMEOUT(session.save(), qPrintable(session.lastError()), 20000);
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->calculating(), 60000);
        };
        open();
        if (QTest::currentTestFailed()) return;
        edi_app::FitViewModel* fit = session.project()->fit();
        QSignalSpy done(fit, &edi_app::FitViewModel::finished);
        fit->start();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 120000);
        save();
        if (QTest::currentTestFailed()) return;
        const QByteArrayList fitted = figures();
        QVERIFY(fitted.size() > 10);
        QVERIFY(!fit->outdated());

        edi_app::ExperimentViewModel* second = session.project()->experimentModels().value(1);
        QVERIFY(second);
        if (weight) {
            second->setDatasetWeight(4.0);
        } else {
            const int row = static_cast<int>(session.project()->project().experiments[1]->excluded_regions.size()) - 1;
            QVERIFY(second->excludedRegions()->setEnd(row, after_window));
            QVERIFY(second->excludedRegions()->setStart(row, window));
        }
        QTRY_VERIFY_WITH_TIMEOUT(!session.project()->calculating(), 60000);
        QTRY_VERIFY(fit->outdated());
        for (int round = 0; round < 2; ++round) {
            save();
            if (QTest::currentTestFailed()) return;
            QCOMPARE(figures(), fitted);
            open();
            if (QTest::currentTestFailed()) return;
            QTRY_VERIFY(session.project()->fit()->outdated());
        }
    }

    // Stop pressed after a shown stage's fit has ended, while its result is still being prepared: the stage ends
    // stopped, no further one runs and nothing is adopted, after a middle stage and after the last one.
    void stopAfterAStagesFitEndsTheSequence_data() {
        QTest::addColumn<bool>("last");
        QTest::newRow("middle stage") << false;
        QTest::newRow("last stage") << true;
    }
    void stopAfterAStagesFitEndsTheSequence() {
        QFETCH(bool, last);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/sc-neut-cwl_tb2ti2o7-heidi/project");
        live.path = project_dir.path().toStdString();
        live.metadata.path = live.path;
        QObject owner;
        std::atomic<bool> hold = false, finished = false, held = false;
        edi::work::Delivery waiting;
        edi::work::Seams seams;
        seams.trace = [&](const edi::work::Event& event) {
            if (hold && event.kind == edi::work::EventKind::Finished) finished = true;
        };
        edi::work::Worker worker(
            [&](edi::work::Delivery delivery) {
                if (finished.exchange(false)) {
                    waiting = std::move(delivery);
                    held = true;
                } else {
                    QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
                }
            },
            seams);
        std::optional<edi::FitReport> done;
        edi::FitJob::Hooks hooks;
        hooks.finished = [&done](const edi::FitReport& report) { done = report; };
        edi::FitJob job(live, worker, std::move(hooks));
        const auto values = [&live] {
            std::vector<double> out;
            for (const auto* parameter : live.parameters()) out.push_back(parameter->value.get());
            return out;
        };
        const auto before = values();
        edi::FitSequenceOptions options = byStages(live);
        if (last) {
            options = {};
            options.subset = edi::plan_fit_sequence(live, {}).stages.front().paths;
            options = byStages(live, options);
        }
        const auto* plan = job.begin_sequence(options);
        QVERIFY(plan);
        if (last)
            for (std::size_t i = 1; i < plan->stages.size(); ++i) QVERIFY(!plan->stages[i].skipped.empty());
        hold = true;
        std::optional<edi::FitSequenceStageOutcome> stage;
        QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>& outcomes) { if (!outcomes.empty()) stage = outcomes.front(); }));
        QTRY_VERIFY_WITH_TIMEOUT(held.load(), 120000);
        hold = false;
        job.cancel();
        waiting();
        QVERIFY(stage.has_value());
        QCOMPARE(present(stage).status, std::string("cancelled"));
        QVERIFY(job.sequence_finished() && job.sequence_cancelled());
        QVERIFY(!job.show_sequence_stage());
        QVERIFY(!job.start_sequence_fit({}));
        QVERIFY(job.rebase_sequence({}, false));
        QVERIFY(job.finish_sequence());
        QTRY_VERIFY_WITH_TIMEOUT(done.has_value(), 120000);
        const auto& told = present(done);
        QCOMPARE(told.status, edi::FitStatus::CANCELLED);
        QVERIFY(told.sequence && told.sequence->project_restored);
        QCOMPARE(values(), before);
    }

    // A value edited after a shown stage is the user's: a later stage does not write over it, and however the sequence
    // ends without being adopted it stays, while everything the stages showed goes back.
    void shownStagesLeaveAnEditedValue_data() {
        QTest::addColumn<QString>("ending");
        QTest::newRow("closed") << "closed";
        QTest::newRow("edited while it finishes") << "superseded";
        QTest::newRow("a later stage shown, then closed") << "later stage";
        QTest::newRow("a row added, then closed") << "row added";
        QTest::newRow("a row removed, then closed") << "row removed";
    }
    void shownStagesLeaveAnEditedValue() {
        QFETCH(QString, ending);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/sc-neut-cwl_tb2ti2o7-heidi/project");
        live.path = project_dir.path().toStdString();
        live.metadata.path = live.path;
        const auto options = byStages(live);
        QObject owner;
        edi::work::Worker worker([&owner](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
        });
        std::optional<edi::FitReport> done;
        edi::FitJob::Hooks hooks;
        hooks.finished = [&done](const edi::FitReport& report) { done = report; };
        edi::FitJob job(live, worker, std::move(hooks));
        const auto values = [&live] {
            std::map<std::string, double> out;
            for (const auto& entry : edi::parameter_entries(live))
                if (entry.parameter) out[entry.path] = entry.parameter->value.get();
            return out;
        };
        auto before = values();
        const auto* plan = job.begin_sequence(options);
        QVERIFY(plan);
        const std::string path = plan->stages.front().paths.front();
        const auto play = [&] {
            bool ended = false;
            QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>&) { ended = true; }));
            QTRY_VERIFY_WITH_TIMEOUT(ended, 120000);
            QVERIFY(job.show_sequence_stage());
        };
        play();
        if (QTest::currentTestFailed()) return;
        QVERIFY(values() != before);
        const double typed = 1.25 * values().at(path) + 0.01;
        const auto type = [&] {
            for (const auto& entry : edi::parameter_entries(live))
                if (entry.parameter && entry.path == path) entry.parameter->value = typed;
        };
        if (ending == "superseded") {
            QVERIFY(job.rebase_sequence({}, false));
            QVERIFY(job.finish_sequence());
            type();
            QTRY_VERIFY_WITH_TIMEOUT(done.has_value(), 120000);
            QCOMPARE(present(done).status, edi::FitStatus::SUPERSEDED);
            QVERIFY(present(done).shown_start_restored);
        } else {
            type();
            if (ending == "later stage") {
                play();
                if (QTest::currentTestFailed()) return;
                QCOMPARE(values().at(path), typed);
            }
            // The user's own rows: every other value still goes back.
            const auto shown = values();
            auto& sites = live.structures.front()->atom_sites;
            if (ending == "row added") {
                auto extra = *sites.back();
                extra.id = std::string("Extra");
                edi::Edit::append(sites, extra)();
                for (const auto& [name, value] : values())
                    if (!shown.contains(name)) before[name] = value;
            } else if (ending == "row removed") {
                edi::Edit::erase(sites, sites.size() - 1)();
                const auto left = values();
                std::erase_if(before, [&](const auto& row) { return !left.contains(row.first); });
            }
            if (ending.startsWith("row")) QVERIFY(values().size() != shown.size());
            QVERIFY(!job.rebase_sequence({}, false));
            QVERIFY(job.abandon_sequence());
        }
        before[path] = typed;
        QCOMPARE(values(), before);
    }

    // The Undo offered for a fit that was not kept leaves a value the user typed over the trial's. Every other value goes
    // back: to the project's own when the next fit starts from them, else to the result kept so far. The run itself ends
    // with the result, whatever an Undo in between showed.
    void undoOfARejectedFitLeavesTheUsersValue_data() {
        QTest::addColumn<QString>("ending");
        QTest::newRow("the next fit starts from the entered values") << "entered";
        QTest::newRow("no fit follows") << "kept";
        QTest::newRow("nothing typed, to the end") << "finished";
    }
    void undoOfARejectedFitLeavesTheUsersValue() {
        QFETCH(QString, ending);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        // Its Lorentzian width is held at zero, and the fits that ask for it once more at the end are not kept.
        auto live = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lab6-11b-echidna_tch-fcj/project");
        live.path = project_dir.path().toStdString();
        live.metadata.path = live.path;
        for (auto* parameter : live.parameters()) parameter->free = false;
        const auto values_of = [](edi::Project& project) {
            std::map<std::string, double> out;
            for (const auto& entry : edi::parameter_entries(project))
                if (entry.parameter && entry.parameter->dependence == edi::Dependence::Independent) out[entry.path] = entry.parameter->value.get();
            return out;
        };
        const auto entered = values_of(live);
        // The result, from the same run on a copy with nothing shown and nothing to undo.
        edi::Project fitted(live);
        QCOMPARE(edi::run_fit_sequence(fitted, {}).status, std::string("completed"));
        const auto result = values_of(fitted);
        // A value the run ties to another one is not the fits' own: it is left out of both.
        const auto values = [&] {
            auto out = values_of(live);
            std::erase_if(out, [&](const auto& row) { return !result.contains(row.first); });
            return out;
        };
        auto expected = ending == "entered" ? entered : result;
        std::erase_if(expected, [&](const auto& row) { return !result.contains(row.first); });
        QObject owner;
        edi::work::Worker worker([&owner](edi::work::Delivery delivery) {
            QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
        });
        std::optional<edi::FitReport> done;
        edi::FitJob::Hooks hooks;
        hooks.finished = [&done](const edi::FitReport& report) { done = report; };
        edi::FitJob job(live, worker, std::move(hooks));
        QVERIFY(job.begin_sequence({}));
        const auto undo = [&] {
            const auto back = job.sequence_back();
            if (!back) return false;
            const auto owned = job.sequence_owned();
            edi::Edit::restore_relations(live, *back)();
            job.sequence_wrote(owned);
            return true;
        };
        int rejected = 0;
        while (!job.sequence_finished()) {
            bool ended = false;
            QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>&) { ended = true; }));
            QTRY_VERIFY_WITH_TIMEOUT(ended, 120000);
            const bool kept = job.sequence_trial() != edi::FitTrial::Rejected;
            QVERIFY(job.show_sequence_stage());
            rejected += !kept;
            if (!kept && ending != "finished" && (ending == "entered" || job.sequence_finished())) break;
            const bool undone = undo();
            QVERIFY(kept || undone);
        }
        QVERIFY(rejected > 0);
        if (ending == "finished") {
            QVERIFY(job.rebase_sequence({}, false));
            QVERIFY(job.finish_sequence());
            QTRY_VERIFY_WITH_TIMEOUT(done.has_value(), 120000);
            QCOMPARE(present(done).status, edi::FitStatus::DONE);
            QCOMPARE(values(), expected);
            QVERIFY(values() != entered);
            return;
        }
        QCOMPARE(job.sequence_trial(), edi::FitTrial::Rejected);
        QCOMPARE(job.sequence_finished(), ending == "kept");
        const auto trial = values();
        std::string path;
        for (const auto& [name, value] : trial)
            if (expected.at(name) != value) path = name;
        QVERIFY(!path.empty());
        const double typed = 1.5 * trial.at(path) + 0.25;
        for (const auto& entry : edi::parameter_entries(live))
            if (entry.parameter && entry.path == path) entry.parameter->value = typed;
        QVERIFY(undo());
        expected[path] = typed;
        QCOMPARE(values(), expected);
        QVERIFY(job.abandon_sequence());
        QCOMPARE(values().at(path), typed);
    }

    // Stop pressed while a shown staged fit finishes: the stop reaches the owner before the finish's delivery, so
    // nothing the sequence fitted is adopted, even when its last pattern was already being calculated.
    void stoppedStagedFinishAdoptsNothing_data() {
        QTest::addColumn<bool>("ended");
        QTest::addColumn<bool>("magnetic");
        QTest::newRow("while it runs") << false << false;
        QTest::newRow("its work ended, its delivery waiting") << true << false;
        QTest::newRow("after the magnetic relation and fitted values are shown") << true << true;
    }
    void stoppedStagedFinishAdoptsNothing() {
        QFETCH(bool, ended);
        QFETCH(bool, magnetic);
        QTemporaryDir project_dir;
        QVERIFY(project_dir.isValid());
        auto live = magnetic ? magneticReviewProject(project_dir.path())
                             : edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/sc-neut-cwl_tb2ti2o7-heidi/project");
        live.path = project_dir.path().toStdString();
        live.metadata.path = live.path;
        // The magnetic fixture starts with every box clear. Its subset below names the fit before Stop
        // (ADR-0171 rules 8 and 16). Fixing the whole project first would leave no fit to stop.
        auto options = magnetic ? edi::FitSequenceOptions{} : byStages(live);
        if (magnetic) {
            auto& scale = reviewScale(live.experiment(), "ceb6_55_360");
            const double tied = magneticReviewTiedScale(live, live.experiment());
            scale.value = 1.05 * tied;
            scale.uncertainty = edi::Uncertainty::known(0.004);
            scale.free = true;
            measureMagneticReviewPattern(live, {{&scale, tied}});
            auto& background = live.experiment().background[7]->intensity;
            background.value = background.value.get() + 0.05;
            options.subset = {reviewEntry(live, &scale).path, reviewEntry(live, &background).path};
        }
        std::optional<edi::RelationsUndo> before_shown_relation;
        if (magnetic) {
            live.calculate();
            before_shown_relation = edi::capture_relations(live);
            before_shown_relation->parameters.clear();
            before_shown_relation->fitted.reset();
        }
        const auto starting_files = magnetic ? std::optional(edi::project_edi_files(live)) : std::nullopt;
        const auto starting_rules = live.constraints.size();
        QObject owner;
        // With `hold` set, the job's own delivery, the one posted after its work ended, waits in `last`.
        std::atomic<bool> hold = false, finished = false, held = false;
        edi::work::Delivery last;
        edi::work::Seams seams;
        seams.trace = [&](const edi::work::Event& event) {
            if (hold && event.kind == edi::work::EventKind::Finished) finished = true;
        };
        edi::work::Worker worker(
            [&](edi::work::Delivery delivery) {
                if (finished.exchange(false)) {
                    last = std::move(delivery);
                    held = true;
                } else {
                    QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
                }
            },
            seams);
        std::optional<edi::FitReport> done;
        edi::FitJob::Hooks hooks;
        hooks.finished = [&done](const edi::FitReport& report) { done = report; };
        edi::FitJob job(live, worker, std::move(hooks));
        const auto values = [&live] {
            std::vector<double> out;
            for (const auto* parameter : live.parameters()) out.push_back(parameter->value.get());
            return out;
        };
        const auto uncertainties = [&live] {
            std::vector<edi::Uncertainty> out;
            for (const auto* parameter : live.parameters()) out.push_back(parameter->uncertainty.get());
            return out;
        };
        const auto free_flags = [&live] {
            std::vector<bool> out;
            for (const auto* parameter : live.parameters()) out.push_back(parameter->free.get());
            return out;
        };
        const auto before = values();
        const auto before_su = uncertainties();
        const auto before_flags = free_flags();
        // An earlier fit's results in the project's folder stay as they are.
        QVERIFY(QDir(project_dir.path()).mkpath("analysis"));
        const QStringList results{"analysis/results.csv", "analysis/results_experiments.csv"};
        for (const auto& name : results) {
            QFile file(project_dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(name.toUtf8()), static_cast<qint64>(name.toUtf8().size()));
        }
        QVERIFY(job.begin_sequence(options));
        if (magnetic) {
            const auto next = job.sequence_inputs();
            if (!next) QFAIL("The sequence has inputs for its first fit");
            QCOMPARE(next->project->constraints.size(), starting_rules);
        }
        bool staged = false;
        QVERIFY(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>&) { staged = true; }));
        QTRY_VERIFY_WITH_TIMEOUT(staged && job.sequence_accepted(), 120000);
        if (magnetic) QCOMPARE(job.sequence_accepted()->constraints.size(), starting_rules + 1);
        // The stage's values are shown on the project, as the app shows them.
        QVERIFY(job.show_sequence_stage());
        QVERIFY(values() != before);
        if (magnetic) {
            const auto owned = job.sequence_owned();
            auto fitted = *job.sequence_accepted();
            auto fitted_relations = edi::capture_relations(fitted);
            fitted_relations.parameters.clear();
            edi::Edit::restore_relations(live, std::move(fitted_relations))();
            // The Relation page completes declarations as part of applying the edit.
            edi::complete_relations(live);
            QVERIFY(!reviewScale(live.experiment(), "ceb6_55_360").free.get());
            job.sequence_wrote(owned);
        }
        QVERIFY(job.rebase_sequence({}, magnetic));
        if (magnetic) QCOMPARE(live.constraints.size(), starting_rules + 1);
        hold = ended;
        QVERIFY(job.finish_sequence());
        if (ended) QTRY_VERIFY_WITH_TIMEOUT(held.load(), 120000);
        QVERIFY(!done.has_value() && job.running());
        job.cancel();
        if (ended) last();
        QTRY_VERIFY_WITH_TIMEOUT(done.has_value(), 120000);
        const auto& told = present(done);
        QCOMPARE(told.status, edi::FitStatus::CANCELLED);
        QVERIFY(told.sequence && told.sequence->project_restored);
        // Nothing of the result that was not adopted stays in the report, only the rows of the fits that were shown.
        const auto& stopped = *told.sequence;
        QCOMPARE(stopped.status, std::string("cancelled"));
        QVERIFY(!stopped.result && !stopped.trial && !stopped.rp && !stopped.rwp && !stopped.rexp);
        QVERIFY(stopped.parameters.empty() && stopped.moments.empty() && stopped.banks.empty() && stopped.relations.empty());
        QVERIFY(stopped.relations_added.empty() && stopped.n_points == 0 && stopped.n_free == 0);
        QVERIFY(std::isnan(stopped.reduced_chi_square) && std::isnan(stopped.reduced_chi_square_start) &&
                std::isnan(stopped.weighted_sum_of_squares));
        for (const auto& row : stopped.held)
            QVERIFY2(row.rule.find(':') != std::string::npos && !row.rule.starts_with("physical_check:"), row.rule.c_str());
        QVERIFY(!stopped.stages.empty());
        QVERIFY(told.shown_start_restored);
        QCOMPARE(values(), before);
        QCOMPARE(uncertainties(), before_su);
        if (before_shown_relation) {
            // The caller rolls back its displayed relation after FitJob restores the fit values and uncertainties.
            edi::Edit::restore_relations(live, std::move(*before_shown_relation))();
            edi::complete_relations(live);
            // The shown relation cleared this box. The caller's undo restores that edit too.
            reviewScale(live.experiment(), "ceb6_55_360").free = true;
            // The app also recalculates the restored project. Compare files with both patterns current.
            live.calculate();
            if (!starting_files) QFAIL("The project's files were noted before the fit");
            QCOMPARE(edi::project_edi_files(live), *starting_files);
        }
        QCOMPARE(free_flags(), before_flags);
        for (const auto& name : results) {
            QFile file(project_dir.filePath(name));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), name.toUtf8());
        }
    }

    void finalProjectionFailureSettlesScan_data() {
        QTest::addColumn<bool>("follow");
        QTest::newRow("async-dataset-read") << true;
        QTest::newRow("sync-result-row") << false;
    }
    void finalProjectionFailureSettlesScan() {
        QFETCH(bool, follow);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential"));
        const QDir destination(root.path());
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi",
                                     "experiments/scan/01.xy", "experiments/scan/02.xy", "analysis/analysis.edi"}) {
            const auto target = destination.filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(source.filePath(QString::fromUtf8(relative)), target));
        }
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        auto* project = session->project();
        QVERIFY(project);
        project->setCurrentExperimentIndex(0);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 10000);
        auto* fit = project->fit();
        fit->setFollowing(follow);
        fit->setPatternUpdates(3);  // Only at the end
        QVERIFY2(fit->available(), qPrintable(fit->unavailableReason()));
        QSignalSpy finished(fit, &edi_app::FitViewModel::scanFinished);
        QSignalSpy automatic(fit, &edi_app::FitViewModel::automaticResultsRequested);
        QSignalSpy refused(fit, &edi_app::FitViewModel::refused);
        QString at_stop, at_scan_end;
        connect(fit, &edi_app::FitViewModel::runningChanged, this, [&] {
            if (!fit->running()) at_stop = fit->outcome();
        });
        connect(fit, &edi_app::FitViewModel::scanningChanged, this, [&] {
            if (!fit->scanning()) at_scan_end = fit->outcome();
        });
        int complete_counts = 0;
        bool damaged = false;
        connect(fit, &edi_app::FitViewModel::scanFittedChanged, this, [&] {
            if (fit->scanFitted() != 2 || !fit->running()) return;
            ++complete_counts;
            if (follow && complete_counts == 1) {
                damaged = QFile::remove(destination.filePath("experiments/scan/02.xy"));
            } else if (!follow && complete_counts == 2) {
                QFile rows(destination.filePath("analysis/results.csv"));
                damaged = rows.open(QIODevice::WriteOnly | QIODevice::Truncate);
            }
        });
        fit->start();
        QVERIFY(fit->running());
        QTRY_VERIFY_WITH_TIMEOUT(!fit->running() && !fit->scanning() && !project->calculating(), 15000);
        QVERIFY(damaged);
        QCOMPARE(fit->scanFitted(), 2);
        QCOMPARE(finished.count(), 0);
        QCOMPARE(automatic.count(), 0);
        QCOMPARE(refused.count(), 1);
        QVERIFY(fit->scanRefused());
        QCOMPARE(at_stop, QStringLiteral("refused"));
        QCOMPARE(at_scan_end, QStringLiteral("refused"));
        QCOMPARE(fit->outcome(), QStringLiteral("refused"));
        const auto refusal = refused.at(0).at(0).toString();
        QVERIFY2(refusal.contains(follow ? QStringLiteral("02.xy") : QStringLiteral("results.csv")),
                 qPrintable(refusal));
        QVERIFY(project->scanSession()->run().outcome.isEmpty());
    }
    // Opened on Analysis, at once or from another project's Analysis page, the structure view draws its atoms and the
    // parameter table fits its columns, as when the pages are visited in order.
    void projectOpenedOnAnalysisDrawsStructureAndTable() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        // The named item on screen: each page holds its own copy of the main view and the tables.
        const auto shown = [window](const QString& name) -> QQuickItem* {
            QQuickItem* result = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF());
                    if (child->objectName() == name && child->isVisible() && at.x() >= 0 && at.x() < window->width())
                        result = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return result;
        };
        // Atoms in the middle of the view: there a blank view has no letter, legend or toolbar.
        const auto drawn = [&]() {
            QQuickItem* view = shown("structure.view");
            if (view == nullptr || !view->property("has3D").toBool()) return view != nullptr && view->property("atomCount").toInt() > 0;
            const QImage image = window->grabWindow();
            const QPointF origin = view->mapToScene(QPointF());
            const QRect middle(int(origin.x() + view->width() * 0.2), int(origin.y() + view->height() * 0.3), int(view->width() * 0.4), int(view->height() * 0.5));
            const QColor background = view->property("color").value<QColor>();
            const double scale = image.width() / double(window->width());
            int marked = 0;
            for (int y = middle.top(); y < middle.bottom(); y += 2)
                for (int x = middle.left(); x < middle.right(); x += 2) {
                    const QColor pixel = image.pixelColor(int(x * scale), int(y * scale));
                    if (std::abs(pixel.red() - background.red()) + std::abs(pixel.green() - background.green()) + std::abs(pixel.blue() - background.blue()) > 60) ++marked;
                }
            return marked > middle.width() * middle.height() / 4 / 50;
        };
        // A table measured while hidden keeps its content columns at their minimum widths.
        // In Joint mode the intentional spacer between Max and Shared has no width.
        const auto fitted = [&]() {
            QQuickItem* table = shown("parameters.list");
            if (table == nullptr || table->property("unfitted").toBool() || table->property("refitting").toBool()) return false;
            const QVariantList widths = table->property("columnWidths").value<QJSValue>().toVariant().toList();
            if (widths.size() < 4) return false;
            constexpr qsizetype spacerColumn = 9;
            for (qsizetype column = 2; column < widths.size(); ++column) {
                const double width = widths[column].toDouble();
                if (column == spacerColumn && width == 0) continue;
                if (width <= 12) return false;
            }
            return true;
        };
        const QString ncaf = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish/project");
        QVERIFY2(session->openProject(QUrl::fromLocalFile(ncaf)), qPrintable(session->lastError()));
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", shown));
        // Analysis opens on Pattern; the Structure tab then draws its view at once.
        QVERIFY(click_workflow_tab(*window, "mainArea.tab.structure", shown));
        QTRY_VERIFY_WITH_TIMEOUT(shown("structure.view"), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(drawn(), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(fitted(), 60000);
        // Another project opened from Analysis: its pages are built while the Project page shows.
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_lif/project"))), qPrintable(session->lastError()));
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", shown));
        QVERIFY2(session->openProject(QUrl::fromLocalFile(ncaf)), qPrintable(session->lastError()));
        // Its Analysis page built beside the Project page, before it is shown, its table given the project's
        // parameters; the table takes the rows when it is shown (ADR-0102 rule 1).
        const auto builtHidden = [window]() {
            bool found = false;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const auto* rows =
                        qobject_cast<QAbstractItemModel*>(child->property("sourceModel").value<QObject*>());
                    if (child->objectName() == "parameters.list" && rows && rows->rowCount() > 200 &&
                        child->mapToScene(QPointF()).x() >= window->width())
                        found = true;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return found;
        };
        QTRY_VERIFY_WITH_TIMEOUT(builtHidden(), 30000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", shown));
        QVERIFY(click_workflow_tab(*window, "mainArea.tab.structure", shown));
        QTRY_VERIFY_WITH_TIMEOUT(shown("structure.view"), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(drawn(), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(fitted(), 60000);
    }
    void computedTablesReadOnlyWithFadingBarsAndNoZeroNoise() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto all = [window](const std::function<bool(QQuickItem*)>& match) {
            QList<QQuickItem*> found;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF());
                    if (child->isVisible() && at.x() >= 0 && at.x() < window->width() && match(child)) found.append(child);
                    walk(child);
                }
            };
            walk(window->contentItem());
            return found;
        };
        const auto shown = [&](const QString& name) -> QQuickItem* {
            const QList<QQuickItem*> found = all([&](QQuickItem* item) { return item->objectName() == name; });
            return found.isEmpty() ? nullptr : found.constLast();
        };
        // The page's own first group on screen first: while the pages slide, the previous page's Info tab is still
        // found and a click on it changes nothing here.
        const auto openInfo = [&](const char* page, const char* group) {
            QVERIFY2(click_workflow_tab(*window, QString::fromLatin1(page), shown), page);
            QTRY_VERIFY_WITH_TIMEOUT(shown(QString::fromLatin1(group)), 20000);
            QVERIFY(click_workflow_tab(*window, "sideBar.tab.info", shown));
        };
        const auto expand = [&](const QString& group) {
            QQuickItem* item = nullptr;
            QTRY_VERIFY_WITH_TIMEOUT(take(item, shown(group)), 20000);
            QVERIFY(item->setProperty("collapsed", false));
        };
        // A table's sideways bar shows exactly while its columns are wider than it, at rest too.
        const auto barFollowsColumns = [](QQuickItem* table) {
            for (QQuickItem* child : table->childItems())
                if (child->property("policy").isValid() && child->property("orientation").toInt() == Qt::Horizontal)
                    return child->property("policy").toInt() == (table->property("scrollsSideways").toBool() ? 2 : 1);
            return false;
        };
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project"))), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);

        openInfo("appBar.tab.structure", "group.structures");
        // One group at a time: with auto-collapse on, expanding the next folds the one before.
        expand("group.expanded_atom_site");
        QQuickItem* atoms = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(atoms, shown("generated.expanded_atom_site.list")) && atoms->property("count").toInt() > 0, 20000);
        QVERIFY(barFollowsColumns(atoms));
        // Cartesian and fractional coordinates at a rounding error from zero show as 0, never in scientific notation.
        QList<QQuickItem*> coordinates;
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            coordinates = all([](QQuickItem* item) {
                const QString name = item->objectName();
                return name.startsWith("generated.expanded_atom_site.cartn_") || name.startsWith("generated.expanded_atom_site.fract_");
            });
            return !coordinates.isEmpty();
        }(), 20000);
        int zeros = 0;
        for (QQuickItem* cell : coordinates) {
            const QString text = cell->property("text").toString();
            QVERIFY2(!text.contains(QChar(0x00D7)) && !text.contains('e'), qPrintable(cell->objectName() + ": " + text));
            if (text.toDouble() == 0.0 && !text.isEmpty()) ++zeros;
        }
        QVERIFY(zeros > 0);
        // In a narrower window every number of the table is still whole: the cells of its number columns, by the kinds
        // the table declares, each text as it is drawn and its value rounded to the digits shown, whatever their number.
        // Uiso is a displacement, columns of one kind are equally wide, and each title ends where its numbers do. The
        // named cells must be among them.
        const auto roundingOf = [](QString text, double value) {
            const qsizetype power = text.indexOf(QStringLiteral("×10"));
            QString raised;
            for (const QChar digit : power < 0 ? QString() : text.mid(power + 3)) raised += QStringLiteral("-0123456789").at(QStringLiteral("⁻⁰¹²³⁴⁵⁶⁷⁸⁹").indexOf(digit));
            if (power >= 0) text.truncate(power);
            const qsizetype decimals = text.contains('.') ? text.size() - text.indexOf('.') - 1 : 0;
            bool number = false;
            const double drawn = text.toDouble(&number) * std::pow(10, raised.toInt());
            return number && std::abs(drawn - value) <= 0.5001 * std::pow(10, raised.toInt() - int(decimals));
        };
        const auto wholeNumbers = [&](const QStringList& named, QString* problem) {
            QQuickItem* table = shown("generated.expanded_atom_site.list");
            if (table == nullptr || table->width() > 500) return *problem = "the table is not there or not narrow yet", false;
            const QVariantList kinds = table->property("columnKinds").toList();
            QSet<QString> met;
            QStringList cut;
            QHash<QString, double> widths;
            const std::function<QList<QQuickItem*>(QQuickItem*, qsizetype)> holding = [&](QQuickItem* item, qsizetype count) {
                auto children = item->childItems();
                if (children.size() >= count) return children;
                for (QQuickItem* child : std::as_const(children))
                    if (const auto found = holding(child, count); !found.isEmpty()) return found;
                return QList<QQuickItem*>();
            };
            auto* header = table->property("headerItem").value<QQuickItem*>();
            const auto titles = header == nullptr ? QList<QQuickItem*>() : holding(header, kinds.size());
            if (titles.isEmpty()) return *problem = "no titles", false;
            for (QQuickItem* first : all([](QQuickItem* item) { return item->objectName().startsWith("generated.expanded_atom_site.id."); })) {
                const auto cells = first->parentItem()->childItems();
                for (qsizetype column = 1; column < cells.size() && column < kinds.size(); ++column) {
                    QQuickItem* cell = cells[column];
                    if (kinds[column].toString() != "number" && kinds[column].toString() != "displacement") continue;
                    const QString text = cell->property("text").toString(), kind = kinds[column].toString();
                    met.insert(cell->objectName().section('.', 2));
                    if (cell->objectName().contains(".u_iso.") != (kind == "displacement")) cut.append(cell->objectName() + " is a " + kind);
                    if (std::abs(widths.value(kind, cell->width()) - cell->width()) > 0.5) cut.append(QStringLiteral("%1 is %2 wide").arg(cell->objectName()).arg(cell->width()));
                    widths.insert(kind, cell->width());
                    const double end = cell->mapToScene({cell->width() - cell->property("rightPadding").toDouble(), 0}).x();
                    const double titleEnd = titles[column]->mapToScene({titles[column]->width() - titles[column]->property("rightPadding").toDouble(), 0}).x();
                    if (std::abs(end - titleEnd) > 1 || titles[column]->property("horizontalAlignment").toInt() != Qt::AlignRight || cell->property("horizontalAlignment").toInt() != Qt::AlignRight)
                        cut.append(QStringLiteral("%1 ends at %2, its title at %3").arg(cell->objectName()).arg(end).arg(titleEnd));
                    static const QRegularExpression digit("[1-9]");
                    if (!roundingOf(text, cell->property("displayNumber").toDouble()) || cell->property("written").toString().contains(digit) != text.section(QStringLiteral("×10"), 0, 0).contains(digit))
                        cut.append(QStringLiteral("%1 shows %2 for %3").arg(cell->objectName(), text, cell->property("written").toString()));
                    const double room = cell->width() - cell->property("leftPadding").toDouble() - cell->property("rightPadding").toDouble();
                    const double width = QFontMetricsF(cell->property("font").value<QFont>()).horizontalAdvance(text);
                    if (std::max(width, cell->property("contentWidth").toDouble()) > room + 0.5) cut.append(cell->objectName() + ": " + text);
                }
            }
            for (const QString& want : named)
                if (!met.contains(want)) cut.append(want + " is not there");
            *problem = cut.join(", ");
            return cut.isEmpty();
        };
        QString problem;
        const QSize wide = window->size();
        const double before = atoms->width();
        window->resize(1024, wide.height());
        QTRY_VERIFY2_WITH_TIMEOUT(wholeNumbers({"fract_x.0", "cartn_z.0", "u_iso.0"}, &problem), qPrintable(problem), 20000);
        window->resize(wide);
        QTRY_VERIFY_WITH_TIMEOUT(atoms->width() >= before, 20000);

        expand("group.geom_bond");
        QQuickItem* bonds = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(bonds, shown("geom.bonds")) && bonds->property("count").toInt() > 0, 20000);
        QVERIFY(bonds->property("readOnly").toBool());
        QVERIFY(barFollowsColumns(bonds));
        QQuickItem* symmetry = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(symmetry, shown("geom.bonds.symmetry2.0")), 20000);
        QVERIFY2(QRegularExpression("^\\d+_\\d{3,}$").match(symmetry->property("text").toString()).hasMatch(), qPrintable(symmetry->property("text").toString()));
        // The delegate takes its contrast from the active Info pane after the pane has arrived: on Info every row
        // reads in the read-only role (the owner, 2026-12-12).
        QTRY_VERIFY2_WITH_TIMEOUT(shown("geom.bonds.site1.0") &&
                                  shown("geom.bonds.site1.0")->property("readOnlyRow").toBool(),
                                  "The read-only bonds table reads in the read-only role on Info", 20000);

        // Magnetic space group pairs Number BNS with Name BNS. The derived UNI symbol is read on Info.
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project"))), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.structure", shown));
        QVERIFY(click_workflow_tab(*window, "sideBar.tab.basic", shown));
        expand("group.space_group_magn");
        QQuickItem* bnsNumber = nullptr;
        QQuickItem* bnsName = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(bnsNumber, shown("magneticSpaceGroup.numberBns")) &&
                                 take(bnsName, shown("magneticSpaceGroup.nameBns")), 20000);
        QVERIFY(bnsName->width() > 0);
        QCOMPARE(bnsName->width(), bnsNumber->width());
        QCOMPARE(bnsName->mapToScene(QPointF()).y(), bnsNumber->mapToScene(QPointF()).y());
        QCOMPARE(bnsNumber->property("displayText").toString(), QStringLiteral("62.441"));
        QVERIFY(!bnsName->property("displayText").toString().isEmpty());
        openInfo("appBar.tab.structure", "group.structures");
        expand("group.space_group_magn_symbols");
        QQuickItem* uni = nullptr;
        QQuickItem* og = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(uni, shown("magneticSymbols.nameUni")) &&
                                 take(og, shown("magneticSymbols.nameOg")), 20000);
        QVERIFY(!uni->property("editable").toBool());
        QVERIFY(!uni->property("fieldValue").toString().isEmpty());
        QVERIFY(uni->width() > 0);
        QCOMPARE(uni->width(), og->width());

        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project"))), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        openInfo("appBar.tab.experiment", "group.experiments");
        expand("group.refln");
        QQuickItem* reflections = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(reflections, shown("reflections.list")) && reflections->property("count").toInt() > 0, 20000);
        QVERIFY(reflections->property("readOnly").toBool());
        QVERIFY(barFollowsColumns(reflections));

        // A small coordinate (0.00333) keeps a digit of its own in the same narrow table.
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_yalo3-al2o3-spodi/project"))), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        window->resize(1024, wide.height());
        openInfo("appBar.tab.structure", "group.structures");
        expand("group.expanded_atom_site");
        QTRY_VERIFY2_WITH_TIMEOUT(wholeNumbers({"fract_z.7"}, &problem), qPrintable(problem), 20000);
        // The sideways bar stands only while the columns pass the table: narrower, and gone in the wide window again.
        QTRY_VERIFY_WITH_TIMEOUT(take(atoms, shown("generated.expanded_atom_site.list")), 20000);
        window->resize(913, wide.height());
        QTRY_VERIFY_WITH_TIMEOUT(atoms->width() < 440, 20000);
        QTRY_VERIFY2_WITH_TIMEOUT(wholeNumbers({"fract_z.7"}, &problem), qPrintable(problem), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(barFollowsColumns(atoms), 5000);
        window->resize(wide);
        QTRY_VERIFY_WITH_TIMEOUT(atoms->width() >= before && !atoms->property("scrollsSideways").toBool() && barFollowsColumns(atoms), 20000);
    }
    // A table the app makes reserves each parameter's column for a full value with its uncertainty, by its kind: the values
    // of a fit and an edit move no column and none is cut. Where the room is too little a value is drawn smaller, whole.
    void generatedTableReservesValuesWithUncertainty() {
        QTemporaryDir folder;
        const QString project = folder.filePath("project");
        std::filesystem::copy(std::filesystem::path(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ho2bacuo5-wish/project"),
                              std::filesystem::path(project.toStdString()), std::filesystem::copy_options::recursive);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1300, 850);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto shown = [window](const QString& name) -> QQuickItem* {
            QQuickItem* found = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF());
                    if (child->isVisible() && at.x() >= 0 && at.x() < window->width() && child->objectName() == name) found = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return found;
        };
        QVERIFY2(session->openProject(QUrl::fromLocalFile(project)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        QQuickItem* item = nullptr;
        QVERIFY(click_workflow_tab(*window, "appBar.tab.experiment", shown));
        QTRY_VERIFY_WITH_TIMEOUT(shown("group.experiments"), 20000);
        QVERIFY(click_workflow_tab(*window, "sideBar.tab.extras", shown));
        QTRY_VERIFY_WITH_TIMEOUT(take(item, shown("group.special_reflection")), 20000);
        QVERIFY(item->setProperty("collapsed", false));
        QQuickItem* table = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(table, shown("generated.special_reflection.list")) && table->property("count").toInt() == 4 &&
                                 table->property("drawn").toBool(), 20000);
        const auto cell = [&](const char* name, int row) { return shown(QStringLiteral("generated.special_reflection.%1.%2").arg(QLatin1String(name)).arg(row)); };
        const QStringList names{"broad_gauss_sigma_0", "broad_lorentz_gamma_0", "calib_d_to_tof_offset"};
        const auto texts = [&] {
            QStringList all;
            for (int row = 0; row < 4; ++row)
                for (const QString& name : names)
                    if (QQuickItem* one = cell(name.toLatin1().constData(), row)) all.append(one->property("shown").toString());
            return all;
        };
        const auto widths = [&] {
            QList<double> all;
            for (const QVariant& width : table->property("columnWidths").value<QJSValue>().toVariant().toList()) all.append(width.toDouble());
            return all;
        };
        const auto cut = [&] {
            QStringList all;
            for (int row = 0; row < 4; ++row)
                for (const QString& name : names) {
                    QQuickItem* one = cell(name.toLatin1().constData(), row);
                    if (one == nullptr) continue;
                    const double room = one->width() - one->property("leftPadding").toDouble() - one->property("rightPadding").toDouble();
                    if (one->property("cut").toBool() || one->property("contentWidth").toDouble() > room + 0.6)
                        all.append(QStringLiteral("%1 %2: %3 in %4").arg(name).arg(row).arg(one->property("text").toString()).arg(room));
                }
            return all;
        };
        // A free value shows its number alone, bold and green, and stays free when another is typed.
        QQuickItem* free = cell("broad_gauss_sigma_0", 0);
        QCOMPARE(texts().value(0), QStringLiteral("-11201"));
        QCOMPARE(texts().value(6), QStringLiteral("-3774.98"));
        QVERIFY(free->property("font").value<QFont>().bold());
        QVERIFY(!cell("index_h", 0)->property("font").value<QFont>().bold());
        QVERIFY(free->property("color").value<QColor>() != cell("index_h", 0)->property("color").value<QColor>());
        QCOMPARE(free->property("horizontalAlignment").toInt(), int(Qt::AlignRight));
        free->forceActiveFocus(Qt::MouseFocusReason);
        QVERIFY(QMetaObject::invokeMethod(free, "selectAll"));
        for (const char key : {'-', '1', '1', '2', '0', '0'}) QTest::keyClick(window, key);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(session->project() && session->project()->currentExperiment() &&
                                 session->project()->currentExperiment()->text()->inputText().contains("-11200() 546.053()"), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(texts().value(0), QStringLiteral("-11200"), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(session->project()->readyForEdit(), 30000);
        const QList<double> before = widths();
        const auto kinds = table->property("columnKinds").toList();
        QCOMPARE(kinds.mid(5), (QVariantList{"bracketed", "bracketed", "bracketed"}));
        // The same width for one kind, but for the last column, which may hold the table's spare.
        QCOMPARE(before.at(5), before.at(6));
        QVERIFY2(cut().isEmpty(), qPrintable(cut().join("; ")));
        // The values of the owner's fit.
        auto* block = session->project()->currentExperiment()->text();
        QString text = block->inputText();
        text.replace(QStringLiteral("-11200() 546.053() 406.912()"), QStringLiteral("-18000(5100) 9300(1600) -3700(1500)"));
        QVERIFY(text.contains("-18000(5100)"));
        QCOMPARE(session->project()->applyText(block->file(), block->withOutputs(text)), QString());
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        QTRY_COMPARE_WITH_TIMEOUT(texts().value(0), QStringLiteral("-18000(5100)"), 20000);
        QCOMPARE(texts().value(1), QStringLiteral("9300(1600)"));
        QCOMPARE(texts().value(2), QStringLiteral("-3700(1500)"));
        QTRY_VERIFY2(cut().isEmpty(), qPrintable(cut().join("; ")));
        QCOMPARE(widths(), before);
        const int size = cell("broad_gauss_sigma_0", 0)->property("font").value<QFont>().pixelSize();
        // Edited, each is bold with a caret after it.
        for (const QString& name : names) {
            QQuickItem* one = cell(name.toLatin1().constData(), 0);
            QVERIFY(one);
            // A new row's cells take their column's side with the table's next measure.
            QTRY_COMPARE(one->property("horizontalAlignment").toInt(), int(Qt::AlignRight));
            one->forceActiveFocus();
            QTRY_VERIFY(one->hasActiveFocus());
            QTest::qWait(50);
            QTRY_VERIFY2(cut().isEmpty(), qPrintable(cut().join("; ")));
            QCOMPARE(widths(), before);
        }
        cell("calib_d_to_tof_offset", 0)->setFocus(false);
        // Keep the most precise form that fits, in the same font. Editing restores the full value.
        struct DisplayForms {
            QStringList byPrecision;
            QString fallback;
            QString full = byPrecision.first();
        };
        std::map<int, DisplayForms> forms{{0, {{"-18000(5100)", "-18000", "-1.8×10⁴", "-2×10⁴"}, "-18000"}},
                                          {1, {{"9300(1600)", "9300", "9.3×10³", "9×10³"}, "9300"}},
                                          {2, {{"-3700(1500)", "-3700", "-3.7×10³", "-4×10³"}, "-3700"}},
                                          {6, {{"-3774.98", "-3775", "-3.8×10³", "-4×10³"}, "-3775"}}};
        const auto wrong = [&] {
            QStringList all;
            for (const auto& [at, display] : forms) {
                const auto& written = display.byPrecision;
                QQuickItem* one = cell(names.at(at % 3).toLatin1().constData(), at / 3);
                if (one == nullptr) return QStringList{"no cell"};
                const QFontMetricsF metrics(one->property("font").value<QFont>());
                const double room = one->width() - one->property("leftPadding").toDouble() - one->property("rightPadding").toDouble();
                const auto fits = std::ranges::find_if(written, [&](const QString& form) { return metrics.horizontalAdvance(form) <= room + 0.01; });
                const QString& due = fits != written.end() ? *fits : display.fallback;
                const bool shorter = due != written.first();
                if (one->property("text").toString() != due || one->property("font").value<QFont>().pixelSize() != size ||
                    one->property("fullText").toString() != display.full ||
                    (shorter && !one->property("shortened").toBool()) || one->property("fullTextOnHover").toBool())
                    all.append(QStringLiteral("%1 for %2 in %3").arg(one->property("text").toString(), due).arg(room));
            }
            return all;
        };
        QSet<QString> met;
        const auto narrowed = [&](std::initializer_list<int> sizes) {
            for (const int width : sizes) {
                const QList<double> last = widths();
                table->setWidth(width);
                QTRY_VERIFY_WITH_TIMEOUT(widths() != last, 5000);
                // The widths take more than one step; the texts are read once they stand still.
                QList<double> seen;
                QTRY_VERIFY_WITH_TIMEOUT(widths() == std::exchange(seen, widths()), 5000);
                QTRY_VERIFY2_WITH_TIMEOUT(wrong().isEmpty(), qPrintable(QStringLiteral("%1: %2").arg(width).arg(wrong().join("; "))), 5000);
                for (const int at : {0, 2, 6}) met.insert(texts().value(at));
            }
        };
        narrowed({520, 470, 430, 390, 350, 300});
        if (QTest::currentTestFailed()) return;
        QVERIFY2(met.contains("-18000") && met.contains("-3775"), qPrintable(QStringList(met.values()).join(", ")));
        QQuickItem* narrow = cell("broad_gauss_sigma_0", 0);
        narrow->forceActiveFocus();
        QTRY_COMPARE(narrow->property("text").toString(), QStringLiteral("-18000(5100)"));
        QCOMPARE(narrow->property("font").value<QFont>().pixelSize(), size);
        narrow->setFocus(false);
        QTRY_VERIFY2(wrong().isEmpty(), qPrintable(wrong().join("; ")));
        // A small number, which has its power of ten; its full text is the file's.
        text = block->inputText();
        text.replace(QStringLiteral("-3700(1500)"), QStringLiteral("0.00000012367(67)"));
        QVERIFY(text.contains("0.00000012367(67)"));
        QCOMPARE(session->project()->applyText(block->file(), block->withOutputs(text)), QString());
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        QTRY_COMPARE_WITH_TIMEOUT(cell("calib_d_to_tof_offset", 0)->property("fullText").toString(), QStringLiteral("0.00000012367(67)"), 20000);
        forms[2] = {{"1.2367(67)×10⁻⁷", "1.2367×10⁻⁷", "1.237×10⁻⁷", "1.24×10⁻⁷", "1.2×10⁻⁷", "1×10⁻⁷"}, "1.2×10⁻⁷", "0.00000012367(67)"};
        narrowed({350, 430, 520, 620});
        if (QTest::currentTestFailed()) return;
        QVERIFY2(met.contains("1.2367×10⁻⁷") && met.contains("1×10⁻⁷"), qPrintable(QStringList(met.values()).join(", ")));
    }
    // Every edit Undo cannot take back shows its question on screen, from the controls that start it: each line of the
    // Replace measured data menu, an experiment's minus button, and any other asker of the project.
    // No answer changes nothing; Yes goes on to the chooser the line opens.
    void everyQuestionBeforeAnEditShows() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto shown = [window](const QString& name) -> QQuickItem* {
            QQuickItem* found = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF(child->width() / 2, child->height() / 2));
                    if (child->isVisible() && child->objectName() == name &&
                        QRectF(0, 0, window->width(), window->height()).contains(at))
                        found = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return found;
        };
        const auto question = [window](const QString& name) -> QObject* {
            for (QObject* asked : window->findChildren<QObject*>(name))
                if (asked->property("visible").toBool()) return asked;
            return nullptr;
        };
        const auto click = [window](QQuickItem* item) {
            const QPointF at = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
            QVERIFY2(QRectF(0, 0, window->width(), window->height()).contains(at), qPrintable(item->objectName()));
            QTest::mouseClick(window, Qt::LeftButton, {}, at.toPoint());
        };
        // The chooser of data files, which is told the experiment as it opens. The platform's choosers never show
        // offscreen.
        QObject* files = nullptr;
        const QString hrpt = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        QVERIFY2(session->openProject(QUrl::fromLocalFile(hrpt)), qPrintable(session->lastError()));
        edi_app::ProjectViewModel* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 30000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.experiment", shown));
        QQuickItem* group = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(group, shown("group.experiments")), 20000);
        QVERIFY(group->setProperty("collapsed", false));
        for (QObject* child : group->findChildren<QObject*>())
            if (child->property("families").isValid() && child->property("intent").isValid()) files = child;
        QVERIFY(files);
        const auto no_experiment = QVariant::fromValue<edi_app::ExperimentViewModel*>(nullptr);

        // The menu's lines, as the experiment's data cell opens it to replace its one dataset.
        const auto openMenu = [&]() -> QObject* {
            const auto dataMenu = [group] { return group->findChild<QObject*>("experiments.load.dataMenu"); };
            // A closing popup is still visible and blocks reopening. Its exit shares the cell's click deadline.
            const auto cellAfterMenuCloses = [&](const QString& name) -> QQuickItem* {
                const auto* previous = dataMenu();
                return previous && previous->property("visible").toBool() ? nullptr : shown(name);
            };
            if (!click_workflow_control(*window, "experiments.datasets.0", cellAfterMenuCloses)) return nullptr;
            QObject* menu = nullptr;
            if (!QTest::qWaitFor([&] { return take(menu, dataMenu()) && menu->property("opened").toBool(); }, 5000)) return nullptr;
            return menu->property("replacing").toBool() ? menu : nullptr;
        };
        QObject* menu = openMenu();
        QVERIFY(menu);
        QStringList lines;
        QTRY_VERIFY(shown("experiments.load.dataAddress"));
        std::function<void(QQuickItem*)> collect = [&](QQuickItem* parent) {
            for (QQuickItem* line : parent->childItems()) {
                const QString name = line->objectName();
                if (name.startsWith("experiments.load.data") && name != "experiments.load.dataMenu" &&
                    line->isVisible() && line->isEnabled() && !lines.contains(name))
                    lines << name;
                collect(line);
            }
        };
        collect(window->contentItem());
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        // Every line of the menu: files, a folder, a data collection and a web address.
        QVERIFY2(lines.size() == 4 && lines.contains("experiments.load.dataFiles") &&
                     lines.contains("experiments.load.dataFolder") && lines.contains("experiments.load.dataWeb") &&
                     lines.contains("experiments.load.dataAddress"), qPrintable(lines.join(' ')));
        const auto measured = [project] {
            return edi::columns_digest(edi::measured_columns(*project->project().experiments[0]));
        };
        const std::string before = measured();
        for (const QString& name : std::as_const(lines)) {
            // Declined first: the data stay and no chooser opens.
            for (const bool yes : {false, true}) {
                QVERIFY(files->setProperty("experiment", no_experiment));
                QVERIFY2(openMenu(), qPrintable(name));
                QQuickItem* line = nullptr;
                QTRY_VERIFY2(take(line, shown(name)), qPrintable(name));
                click(line);
                QObject* asked = nullptr;
                QTRY_VERIFY2_WITH_TIMEOUT(take(asked, question("datasets.replaceData")), qPrintable(name), 5000);
                QVERIFY(QMetaObject::invokeMethod(asked, yes ? "accept" : "reject"));
                QTRY_VERIFY(!question("datasets.replaceData"));
                QObject* opened = nullptr;
                if (name == "experiments.load.dataWeb" || name == "experiments.load.dataAddress") {
                    const QString dialog = name.endsWith("Web") ? "onlineLoad" : "webAddress";
                    if (yes) {
                        QTRY_VERIFY2(take(opened, question(dialog)), qPrintable(name));
                        QVERIFY(QMetaObject::invokeMethod(opened, "close"));
                        QTRY_VERIFY(!question(dialog));
                    } else {
                        QTest::qWait(50);
                        QVERIFY2(!question(dialog), qPrintable(name));
                    }
                } else if (name.endsWith("Folder")) {
                    // The folder's chooser has no such record: Yes makes it, on the next turn.
                    const auto folder = [group]() -> QObject* {
                        for (QObject* child : group->findChildren<QObject*>())
                            if (QByteArray(child->metaObject()->className()).contains("FolderDialog")) return child;
                        return nullptr;
                    };
                    QObject* chosen = nullptr;
                    if (yes) {
                        QTRY_VERIFY2(take(chosen, folder()), qPrintable(name));
                        QVERIFY(QMetaObject::invokeMethod(chosen, "reject"));
                    } else {
                        QTest::qWait(50);
                        QVERIFY2(!folder(), qPrintable(name));
                    }
                } else {
                    QTRY_COMPARE(files->property("experiment").value<edi_app::ExperimentViewModel*>() != nullptr, yes);
                    if (yes) QVERIFY(QMetaObject::invokeMethod(files, "reject"));
                    QVERIFY(files->setProperty("experiment", no_experiment));
                }
                QCOMPARE(measured(), before);
            }
        }

        // Any other edit's question shows the same way, and an answer to it after the project changed does nothing.
        emit project->oneWayAsked(1 << 20, QStringLiteral("statusBar.fit.resetDialog"), QStringLiteral("Reset fits"),
                                  QStringLiteral("The fit results of every dataset are removed."));
        QObject* reset = nullptr;
        QTRY_VERIFY(take(reset, question("statusBar.fit.resetDialog")));
        QVERIFY(QMetaObject::invokeMethod(reset, "reject"));
        QTRY_VERIFY(!question("statusBar.fit.resetDialog"));

        // The experiment's minus button asks, as a dataset's does through the same removal (shown with several
        // datasets): No keeps it, Yes removes it.
        QObject* asked = nullptr;
        QVERIFY(group->setProperty("collapsed", false));
        const std::size_t experiments = project->project().experiments.size();
        for (const bool yes : {false, true}) {
            QQuickItem* remove = nullptr;
            QTRY_VERIFY_WITH_TIMEOUT(take(remove, shown("experiments.remove.0")), 20000);
            click(remove);
            QTRY_VERIFY_WITH_TIMEOUT(take(asked, question("experiments.removeData")), 5000);
            QVERIFY(QMetaObject::invokeMethod(asked, yes ? "accept" : "reject"));
            QTRY_VERIFY(!question("experiments.removeData"));
            QTRY_COMPARE(project->project().experiments.size(), yes ? experiments - 1 : experiments);
        }
    }
    // Controls moving between a toolbar's row and its ⋯ popup, chart tabs switching and the popup opening and closing
    // leave no QML warning (the owner's log: attached tooltips binding on controls being moved or destroyed).
    // A new experiment switched from powder to single crystal shows the linked structure's simulated reflections
    // before any data, and the switch reports nothing.
    void newSingleCrystalExperimentShowsSimulatedReflections() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QTemporaryDir root;
        QVERIFY(session->createProject(QStringLiteral("sc"), {}, root.filePath(QStringLiteral("project"))));
        edi_app::ProjectViewModel* project = session->project();
        QVERIFY(project);
        QVERIFY(project->createStructure());
        QVERIFY(project->createExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 30000);
        const auto messages = [session] {
            QStringList lines;
            edi_app::WarningListModel* list = session->loadWarnings();
            const auto roles = list->roleNames();
            for (int row = 0; row < list->rowCount(); ++row)
                for (const QByteArray& role : roles)
                    lines.append(list->text(row, QString::fromUtf8(role)));
            return lines.join(QLatin1String(" | "));
        };
        const int before = session->loadWarnings()->rowCount();
        QVERIFY2(project->setExperimentType(0, QStringLiteral("sampleForm"), QStringLiteral("single crystal")),
                 qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 30000);
        edi_app::ExperimentViewModel* experiment = project->currentExperiment();
        QVERIFY(experiment);
        QCOMPARE(experiment->sampleForm(), edi_app::ExperimentViewModel::SingleCrystal);
        edi_app::SingleCrystalReflectionModel* reflections = experiment->singleCrystalReflections();
        QTRY_VERIFY2_WITH_TIMEOUT(reflections->simulated() && !reflections->calculated().isEmpty(), qPrintable(messages()), 30000);
        QVERIFY2(session->loadWarnings()->rowCount() == before, qPrintable(messages()));
    }

    // Removing a structure that is switched off everywhere lists nothing in the Messages; one in use is noted, with no warning.
    void removingAStructureRaisesNoWarning() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ceb6-d20/project"))), qPrintable(session->lastError()));
        edi_app::ProjectViewModel* project = session->project();
        QVERIFY(project);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 30000);
        const int before = session->loadWarnings()->rowCount();
        QSignalSpy warned(project, &edi_app::ProjectViewModel::message);
        QSignalSpy noted(project, &edi_app::ProjectViewModel::information);
        project->removeStructure(project->structureIndex(QStringLiteral("ceb6")));
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 30000);
        QCOMPARE(project->structureIndex(QStringLiteral("ceb6")), -1);
        QCOMPARE(session->loadWarnings()->rowCount(), before);
        project->removeStructure(project->structureIndex(QStringLiteral("ceb6_55_360")));
        QCOMPARE(noted.size(), 1);
        QVERIFY2(noted.constFirst().at(0).toString().contains(QStringLiteral("ceb6_55_360")), qPrintable(noted.constFirst().at(0).toString()));
        QCOMPARE(warned.size(), 0);
    }

    // A filter that leaves a few rows shows them at once from the table's top, with no blank band easing away.
    void filteredTableShowsItsRowsAtOnceFromTheTop() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project"))), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", [window](const QString& name) {
            return window->findChild<QQuickItem*>(name);
        }));
        QQuickItem* table = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(table, window->findChild<QQuickItem*>(QStringLiteral("parameters.list"))) && table->isVisible() && table->property("count").toInt() > table->property("maxRowCountShow").toInt(), 20000);
        // Scrolled to the end of the whole list, then filtered down to a few rows.
        const double end = table->property("originY").toDouble() + table->property("contentHeight").toDouble() - table->height();
        table->setProperty("contentY", end);
        QCOMPARE(table->property("contentY").toDouble(), end);
        auto* filter = table->property("sourceModel").value<QObject*>();
        QVERIFY(filter);
        QVERIFY(filter->setProperty("nameFilter", QStringLiteral("adp")));
        QTRY_VERIFY_WITH_TIMEOUT(table->property("count").toInt() > 0 && table->property("count").toInt() <= table->property("maxRowCountShow").toInt(), 5000);
        QCoreApplication::processEvents();
        // At the top on the first frame after the filter, with nothing left moving.
        QCOMPARE(table->property("contentY").toDouble(), table->property("originY").toDouble());
        QVERIFY(!table->property("moving").toBool());
    }

    // A parameter at zero still slides by a useful step: ±0.1° for the 2θ offset, the table's floor for its kind.
    void slidersStartWideEnoughAtZero() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project"))), qPrintable(session->lastError()));
        auto* parameters = session->project()->parameters();
        const auto find = [parameters](const QString& path) -> edi_app::ParameterItem* {
            for (int row = 0; row < parameters->rowCount(); ++row)
                if (parameters->text(row, QStringLiteral("path")).endsWith(path))
                    return qobject_cast<edi_app::ParameterItem*>(parameters->item(row, QStringLiteral("parameter")));
            return nullptr;
        };
        edi_app::ParameterItem* offset = find(QStringLiteral("instrument.calib_twotheta_offset"));
        QVERIFY(offset);
        QCOMPARE(offset->sliderHalfWidth(), std::max(0.1, std::abs(offset->value()) * 0.5));
        edi_app::ParameterItem* length = find(QStringLiteral("cell.length_a"));
        QVERIFY(length);
        QCOMPARE(length->sliderHalfWidth(), 0.05);
    }

    // Another dataset of a scan replaces the data in the experiment. A table keeps the cells it has until the model
    // names their role, also when both datasets have the same number of points.
    void nextDatasetRenewsTheMeasuredColumns() {
        auto project =
            edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential",
                              edi::ProjectLoadMode::Construction);
        auto& experiment = project.experiment();
        const auto show = [&](const std::vector<double>& x, const std::vector<double>& meas, const std::vector<double>& su) {
            edi::PdDataBase data;
            data.two_theta = x;
            data.intensity_meas = meas;
            data.intensity_meas_su = su;
            edi::Edit::scan_view(project, experiment, {}, std::move(data))();
        };
        show({40, 44, 48}, {5, 6, 7}, {1, 2, 3});
        edi_app::PatternModel model(experiment, nullptr);
        model.calculated({});

        // The first columns of the measured data table, each cell read again only when it is told to.
        const std::vector<int> roles = {edi_app::PatternModel::XRole, edi_app::PatternModel::IntensityMeasRole,
                                        edi_app::PatternModel::IntensityMeasSuRole};
        using Row = std::vector<double>;
        std::vector<Row> cells(3, Row(3));
        const auto read = [&](int first, int last, const QList<int>& changed) {
            for (int row = first; row <= last; ++row)
                for (std::size_t column = 0; column < roles.size(); ++column)
                    if (changed.isEmpty() || changed.contains(roles[column]))
                        cells[static_cast<std::size_t>(row)][column] = model.data(model.index(row), roles[column]).toDouble();
        };
        int resets = 0;
        connect(&model, &QAbstractItemModel::dataChanged, this,
                [&](const QModelIndex& first, const QModelIndex& last, const QList<int>& changed) {
                    read(first.row(), last.row(), changed);
                });
        connect(&model, &QAbstractItemModel::modelReset, this, [&] { ++resets; });
        read(0, 2, {});
        QCOMPARE(cells, (std::vector<Row>{{40, 5, 1}, {44, 6, 2}, {48, 7, 3}}));

        show({40.5, 44.5, 48.5}, {105, 106, 107}, {10, 11, 12});
        model.calculated({});
        QCOMPARE(cells, (std::vector<Row>{{40.5, 105, 10}, {44.5, 106, 11}, {48.5, 107, 12}}));
        QCOMPARE(resets, 0);  // a reset would scroll the table back to its first row

        // A calculation of the same data renews no cell.
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        model.calculated({});
        QCOMPARE(changed.size(), 0);
    }

    // A series' point fits all its banks together: with bank 1 linking one structure and bank 2 another, both
    // structures' rows are listed and counted whichever bank is selected, as the fit varies them.
    void aSeriesListsEveryBanksStructures() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::filesystem::path base = root.path().toStdString();
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-5bank_scan-6p/project", base,
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
        const auto rewrite = [](const std::filesystem::path& file, const std::function<void(std::string&)>& edit) {
            std::ifstream input(file, std::ios::binary);
            std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
            input.close();
            edit(text);
            std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
        };
        const auto replace_once = [](std::string& text, const std::string& from, const std::string& to) {
            const std::size_t at = text.find(from);
            QVERIFY2(at != std::string::npos, from.c_str());
            text.replace(at, from.size(), to);
        };
        const std::filesystem::path structures = base / "structures";
        rewrite(structures / "ncaf.edi", [&](std::string& text) {
            replace_once(text, "_cell.length_a 10.250256\n", "_cell.length_a 10.250256()\n");
        });
        std::filesystem::copy_file(structures / "ncaf.edi", structures / "second.edi");
        rewrite(structures / "second.edi", [&](std::string& text) { replace_once(text, "data_ncaf\n", "data_second\n"); });
        // Bank 2 links the second structure; every other bank links the first.
        rewrite(base / "experiments" / "wish.edi", [&](std::string& text) {
            const std::size_t bank = text.find("data_wish_2_9\n");
            QVERIFY(bank != std::string::npos);
            const std::size_t end = std::min(text.find("\ndata_", bank + 1), text.size());
            // Every structure id of that bank, its link and the rows that name it.
            std::string block = text.substr(bank, end - bank);
            int renamed = 0;
            for (std::size_t at = block.find("ncaf"); at != std::string::npos; at = block.find("ncaf", at)) {
                // A name alone, or quoted as a loop row may write it.
                const auto apart = [](char c) { return std::isspace(static_cast<unsigned char>(c)) || c == '"' || c == '\''; };
                const bool starts = at == 0 || apart(block[at - 1]);
                const bool ends = at + 4 == block.size() || apart(block[at + 4]);
                if (starts && ends) {
                    block.replace(at, 4, "second");
                    ++renamed;
                    at += 6;
                } else {
                    at += 4;
                }
            }
            QVERIFY(renamed > 0);
            text.replace(bank, end - bank, block);
        });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        QVERIFY(project->series());
        QCOMPARE(project->project().structures.size(), std::size_t(2));
        const auto fitted = [project] {
            QSet<const edi::Parameter*> free;
            for (edi::Parameter* parameter : const_cast<edi::Project&>(project->project()).free_parameters())
                free.insert(parameter);
            return free;
        };
        for (const int bank : {0, 1}) {
            project->setCurrentExperimentIndex(bank);
            auto* parameters = project->parameters();
            QSet<const edi::Parameter*> listed;
            QSet<QString> shownStructures;
            for (int row = 0; row < parameters->rowCount(); ++row) {
                auto* item = qobject_cast<edi_app::ParameterItem*>(parameters->item(row, QStringLiteral("parameter")));
                QVERIFY(item);
                if (parameters->text(row, QStringLiteral("blockKind")) == QLatin1String("structure"))
                    shownStructures.insert(parameters->text(row, QStringLiteral("blockName")));
                if (item->isFree()) listed.insert(item->parameter());
            }
            QCOMPARE(shownStructures, (QSet<QString>{QStringLiteral("ncaf"), QStringLiteral("second")}));
            QCOMPARE(listed, fitted());
            QCOMPARE(parameters->freeCount(), static_cast<int>(fitted().size()));
        }
    }

    // A fit with live updates on draws its patterns on the shown Pattern chart while it runs, not only at the end.
    // A sequential fit seen on Meas vs calc alone: each dataset it follows is drawn there, not only the first.
    void measCalcFollowsASequentialFit() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-5bank_scan-6p/project"))), qPrintable(session->lastError()));
        edi_app::ProjectViewModel* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        // The shown one of several items of that name (every page has its main view's tabs).
        const auto shown = [window](const QString& name) -> QQuickItem* {
            QQuickItem* result = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF());
                    if (child->objectName() == name && child->isVisible() && child->isEnabled() && at.x() >= 0 && at.x() < window->width()) result = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return result;
        };
        for (const char* name : {"appBar.tab.analysis", "mainArea.tab.measCalc"}) {
            QVERIFY2(click_workflow_tab(*window, QString::fromLatin1(name), shown), name);
        }
        edi_app::ExperimentViewModel* experiment = project->currentExperiment();
        QVERIFY(experiment);
        QTRY_VERIFY_WITH_TIMEOUT(experiment->patternShown(), 20000);
        edi_app::FitViewModel* fit = project->fit();
        fit->setPatternUpdates(0);  // every pattern
        int duringFit = 0;
        QObject::connect(experiment, &edi_app::ExperimentViewModel::patternSourceChanged, window, [&] {
            if (fit->running() && experiment->presentedGeneration() == experiment->patternGeneration()) ++duringFit;
        });
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(fit->running(), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(!fit->running(), 600000);
        QVERIFY2(duringFit >= 2, qPrintable(QString("datasets presented on Meas vs calc while running: %1").arg(duringFit)));
    }

    void patternChartFollowsARunningFit() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_ncaf-wish-5bank_start-5/project"))), qPrintable(session->lastError()));
        edi_app::ProjectViewModel* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", [window](const QString& name) {
            return window->findChild<QQuickItem*>(name);
        }));
        edi_app::ExperimentViewModel* experiment = project->currentExperiment();
        QVERIFY(experiment);
        QTRY_VERIFY_WITH_TIMEOUT(experiment->patternShown(), 20000);
        edi_app::FitViewModel* fit = project->fit();
        fit->setPatternUpdates(0);  // every pattern
        int duringFit = 0;
        // Counted only when the shown chart presented it: the controller draws on the same signal, before this.
        QObject::connect(experiment, &edi_app::ExperimentViewModel::patternSourceChanged, window, [&] {
            if (fit->running() && experiment->presentedGeneration() == experiment->patternGeneration()) ++duringFit;
        });
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(fit->running(), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(!fit->running(), 300000);
        QVERIFY2(duringFit >= 2, qPrintable(QString("patterns presented while running: %1").arg(duringFit)));
    }

    void toolbarOverflowLeavesNoQmlWarning() {
        static QStringList warnings;
        warnings.clear();
        static QtMessageHandler previous = nullptr;
        previous = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& message) {
            if (type != QtDebugMsg && type != QtInfoMsg && (message.contains(QLatin1String(".qml:")) || message.contains(QLatin1String("QML "))))
                warnings.append(message);
            if (previous) previous(type, context, message);
        });
        const auto restore = qScopeGuard([] { qInstallMessageHandler(previous); });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto shown = [window](const QString& name) -> QQuickItem* {
            QQuickItem* result = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF());
                    if (child->objectName() == name && child->isVisible() && at.x() >= 0 && at.x() < window->width()) result = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return result;
        };
        const auto click = [window](QQuickItem* item) {
            QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
        };
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project"))), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", shown));
        // Each chart tab at a wide and a narrow window: the narrow one puts controls in the popup, which opens and closes.
        for (const char* key : {"pattern", "measCalc", "structure", "pattern"}) {
            const QString name = QStringLiteral("mainArea.tab.%1").arg(QLatin1String(key));
            QVERIFY2(click_workflow_tab(*window, name, shown), key);
            const QString toolbar = QLatin1String(key) == QLatin1String("pattern") ? "chart.toolbar" : QLatin1String(key) == QLatin1String("measCalc") ? "measCalc.toolbar" : "structure.toolbar";
            QTRY_VERIFY_WITH_TIMEOUT(shown(toolbar), 20000);
            for (int round = 0; round < 2; ++round) {
                window->resize(1024, 700);
                const QString moreName = toolbar + ".more";
                const auto overflowButton = [&] {
                    QQuickItem* button = shown(moreName);
                    if (button == nullptr || !button->isEnabled() || button->width() <= 0 ||
                        button->height() <= 0) return static_cast<QQuickItem*>(nullptr);
                    const QPointF center = button->mapToScene(button->boundingRect().center());
                    for (auto* parent = button->parentItem(); parent != nullptr;
                         parent = parent->parentItem()) {
                        if (parent->clip() && !parent->contains(parent->mapFromScene(center))) return static_cast<QQuickItem*>(nullptr);
                    }
                    return window->contentItem()->contains(center) ? button : nullptr;
                };
                QQuickItem* more = nullptr;
                // A toolbar with fewer controls may fit. Otherwise use the item after the narrow layout has placed it.
                QPointF previousCenter{-1, -1};
                const auto settledButton = [&] {
                    more = overflowButton();
                    if (more == nullptr) return false;
                    const QPointF center = more->mapToScene(more->boundingRect().center());
                    return std::exchange(previousCenter, center) == center;
                };
                if (!QTest::qWaitFor(settledButton, 3000)) {
                    QVERIFY2(!shown(moreName), "An offered overflow control settles inside the viewport");
                    window->resize(1480, 900);
                    continue;
                }
                const auto popup = [&] { return more->parentItem()->findChild<QObject*>(moreName + ".popup"); };
                QTRY_VERIFY_WITH_TIMEOUT(popup() != nullptr, 5000);
                click(more);
                QTRY_VERIFY_WITH_TIMEOUT(popup()->property("opened").toBool(), 5000);
                QVERIFY(more->property("checked").toBool());
                click(more);
                QTRY_VERIFY_WITH_TIMEOUT(!popup()->property("visible").toBool(), 5000);
                QVERIFY(!more->property("checked").toBool());
                click(more);
                QTRY_VERIFY_WITH_TIMEOUT(popup()->property("opened").toBool(), 5000);
                QVERIFY(more->property("checked").toBool());
                // Wider with the popup open: its controls go back to the row.
                window->resize(1480, 900);
                QTRY_VERIFY_WITH_TIMEOUT(!shown(moreName), 20000);
                // Dismiss a menu left open by the resize before doing the next narrow pass.
                if (popup()->property("visible").toBool()) QTest::keyClick(window, Qt::Key_Escape);
                QTRY_VERIFY_WITH_TIMEOUT(!popup()->property("visible").toBool(), 5000);
            }
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
    // A Replace on untitled work (ADR-0100 point 6) writes over the folder the user confirmed and nothing else: a
    // dialog's answer for an operation that gave way does nothing, and a folder swapped or removed after the
    // confirmation is refused with what is there left alone.
    void untitledReplaceIsTheConfirmedFolder() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString target = root.filePath(QStringLiteral("alpha"));
        const QString moved = root.filePath(QStringLiteral("alpha-moved"));
        const auto fileText = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        };
        const auto replacedLeft = [&root] {
            return !QDir(root.path()).entryList({QStringLiteral("alpha.edi-replaced*")}, QDir::AllEntries | QDir::Hidden).isEmpty();
        };
        const auto fresh = [session] {
            if (session->hasProject()) session->closeProject();
            return !session->hasProject() && session->startUntitledProject() && session->untitled();
        };
        QVERIFY(fresh());
        QVERIFY2(session->createProject(QStringLiteral("alpha"), QStringLiteral("first"), target),
                 qPrintable(session->lastError()));
        QVERIFY(QFileInfo::exists(target + QStringLiteral("/project.edi")));

        // An answer for an operation that gave way: nothing written, no message, the newer operation still open.
        QVERIFY(fresh());
        const quint64 older = session->beginUntitled(QStringLiteral("manual-create"));
        const quint64 newer = session->beginUntitled(QStringLiteral("save"));
        QVERIFY(older > 0 && newer > older);
        const auto stale = session->createProjectWithOutcome(QStringLiteral("beta"), {}, root.filePath(QStringLiteral("beta")),
                                                             QStringLiteral("iucr_99"), {}, {}, false, {}, false, older);
        QVERIFY(!stale.success);
        QVERIFY(stale.error.isEmpty());
        QVERIFY(!QFileInfo::exists(root.filePath(QStringLiteral("beta"))));
        QVERIFY(session->untitled());
        QCOMPARE(session->untitledOperationId(), newer);

        // Confirmed, then swapped for another folder before the Create goes on: refused, both folders as they were.
        QVERIFY(session->approveUntitledReplace(newer, target));
        QVERIFY(QDir().rename(target, moved));
        QVERIFY(QDir().mkpath(target));
        {
            QFile other(target + QStringLiteral("/project.edi"));
            QVERIFY(other.open(QIODevice::WriteOnly));
            other.write("someone else's\n");
        }
        const auto swapped = session->createProjectWithOutcome(QStringLiteral("alpha"), QStringLiteral("second"), target,
                                                               QStringLiteral("iucr_99"), {}, {}, false, {}, true, newer);
        QVERIFY(!swapped.success);
        QVERIFY2(swapped.error.contains(QStringLiteral("changed after you chose")), qPrintable(swapped.error));
        QCOMPARE(fileText(target + QStringLiteral("/project.edi")), QStringLiteral("someone else's\n"));
        QVERIFY(fileText(moved + QStringLiteral("/project.edi")).contains(QStringLiteral("first")));
        QVERIFY(session->untitled());
        QVERIFY(!replacedLeft());
        QVERIFY(QDir(target).removeRecursively());
        QVERIFY(QDir().rename(moved, target));

        // Confirmed, then removed: refused, and nothing is made in its place.
        QVERIFY(fresh());
        quint64 id = session->beginUntitled(QStringLiteral("save"));
        QVERIFY(session->approveUntitledReplace(id, target));
        QVERIFY(QDir().rename(target, moved));
        QVERIFY(!session->createProjectWithOutcome(QStringLiteral("alpha"), {}, target, QStringLiteral("iucr_99"), {}, {},
                                                   false, {}, true, id).success);
        QVERIFY(!QFileInfo::exists(target));
        QVERIFY(session->untitled());
        QVERIFY(QDir().rename(moved, target));

        // Not confirmed: refused even though a project folder is there.
        QVERIFY(fresh());
        id = session->beginUntitled(QStringLiteral("save"));
        QVERIFY(!session->createProjectWithOutcome(QStringLiteral("alpha"), {}, target, QStringLiteral("iucr_99"), {}, {},
                                                   false, {}, true, id).success);
        QVERIFY(fileText(target + QStringLiteral("/project.edi")).contains(QStringLiteral("first")));

        // Confirmed and unchanged: replaced, and the old folder is gone.
        QVERIFY(fresh());
        id = session->beginUntitled(QStringLiteral("save"));
        QVERIFY(session->approveUntitledReplace(id, target));
        const auto replaced = session->createProjectWithOutcome(QStringLiteral("alpha"), QStringLiteral("second"), target,
                                                                QStringLiteral("iucr_99"), {}, {}, false, {}, true, id);
        QVERIFY2(replaced.success, qPrintable(replaced.error));
        QVERIFY(!session->untitled());
        QVERIFY(fileText(target + QStringLiteral("/project.edi")).contains(QStringLiteral("second")));
        QVERIFY(!replacedLeft());
    }
    // Create with Replace over a project folder (no untitled work open): the new project takes the folder's place,
    // the old one is gone, and a refused save leaves the old project whole.
    void createReplaceKeepsTheOldProjectUntilTheNewOneIsIn() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString target = root.filePath(QStringLiteral("alpha"));
        const auto fileText = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        };
        const auto create = [&](const QString& description, bool replace) {
            return session->createProjectWithOutcome(QStringLiteral("alpha"), description, target, QStringLiteral("iucr_99"),
                                                     {}, {}, false, {}, replace);
        };
        const auto onlyAlpha = [&root] {
            return QDir(root.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot) ==
                   QStringList{QStringLiteral("alpha")};
        };
        const auto first = create(QStringLiteral("first"), false);
        QVERIFY2(first.success, qPrintable(first.error));
        QVERIFY(fileText(target + QStringLiteral("/project.edi")).contains(QStringLiteral("first")));

        // From the saved project, still open.
        QVERIFY(session->hasProject());
        const auto second = create(QStringLiteral("second"), true);
        QVERIFY2(second.success, qPrintable(second.error));
        QVERIFY(fileText(target + QStringLiteral("/project.edi")).contains(QStringLiteral("second")));
        QVERIFY(!fileText(target + QStringLiteral("/project.edi")).contains(QStringLiteral("first")));
        QVERIFY2(onlyAlpha(), qPrintable(QDir(root.path()).entryList(QDir::AllEntries | QDir::Hidden).join(' ')));
        // It reopens.
        session->closeProject();
        QVERIFY2(session->openProject(QUrl::fromLocalFile(target)), qPrintable(session->lastError()));
        QVERIFY(session->hasProject());

#if !defined(_WIN32)
        // Refused (nothing can be staged beside the folder): the old project stays as it was.
        if (session->hasProject()) session->closeProject();
        QVERIFY(QFile::setPermissions(root.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const auto refused = create(QStringLiteral("third"), true);
        QVERIFY(QFile::setPermissions(root.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(!refused.success);
        QVERIFY(!refused.error.isEmpty());
        QVERIFY(fileText(target + QStringLiteral("/project.edi")).contains(QStringLiteral("second")));
        QVERIFY(onlyAlpha());
#endif
    }
    // Create with Replace where no project is: a file or another folder there stays byte for byte as it was (a refused
    // write leaves what was there), and nothing is left beside it.
    void createReplaceRefusesWhatIsNotAProject_data() {
        QTest::addColumn<bool>("folder");
        QTest::newRow("file") << false;
        QTest::newRow("folder") << true;
    }
    void createReplaceRefusesWhatIsNotAProject() {
        QFETCH(const bool, folder);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString target = root.filePath(QStringLiteral("alpha"));
        const QString kept = folder ? target + QStringLiteral("/notes.txt") : target;
        const QByteArray text("the only copy\n");
        QVERIFY(!folder || QDir().mkpath(target));
        {
            QFile file(kept);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write(text) == text.size());
        }
        edi_app::Session session(nullptr);
        const auto refused = session.createProjectWithOutcome(QStringLiteral("alpha"), {}, target, QStringLiteral("iucr_99"),
                                                              {}, {}, false, {}, true);
        QVERIFY(!refused.success);
        QVERIFY(!refused.saved);
        QVERIFY(!session.lastError().isEmpty());
        QFile file(kept);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), text);
        const auto entries = [](const QString& path) {
            return QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
        };
        QCOMPARE(entries(root.path()), QStringList{QStringLiteral("alpha")});
        if (folder) QCOMPARE(entries(target), QStringList{QStringLiteral("notes.txt")});
    }
    // The rule a project is created with is the one its saved folder opens with. A text that is no rule leaves the default
    // without a message: a pin of today's behaviour.
    void createKeepsTheRoundingRule_data() {
        QTest::addColumn<QString>("asked");
        QTest::addColumn<QString>("kept");
        QTest::newRow("iucr_19") << QStringLiteral("iucr_19") << QStringLiteral("iucr_19");
        QTest::newRow("iucr_99") << QStringLiteral("iucr_99") << QStringLiteral("iucr_99");
        QTest::newRow("no rule") << QStringLiteral("iucr_42") << QStringLiteral("iucr_99");
    }
    void createKeepsTheRoundingRule() {
        QFETCH(const QString, asked);
        QFETCH(const QString, kept);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString target = root.filePath(QStringLiteral("alpha"));
        edi_app::Session session(nullptr);
        QVERIFY2(session.createProject(QStringLiteral("alpha"), {}, target, asked), qPrintable(session.lastError()));
        QCOMPARE(session.lastError(), QString());
        edi_app::Session reopened(nullptr);
        QVERIFY2(reopened.openProject(QUrl::fromLocalFile(target)), qPrintable(reopened.lastError()));
        QCOMPARE(reopened.project()->suRule(), kept);
    }
    // A pattern linked by a relative path outside the project: saved as a folder at another depth, the project still
    // reads that same file.
    void saveAsKeepsARelativeLinkAtAnotherDepth() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto put = [](const QString& path, const QByteArray& text) {
            QFile out(path);
            return QDir().mkpath(QFileInfo(path).absolutePath()) && out.open(QIODevice::WriteOnly) && out.write(text) == text.size();
        };
        const QString measured = root.filePath(QStringLiteral("measured/run.xye"));
        QVERIFY(put(measured, "40 5 1\n50 6 1\n60 7 1\n70 8 1\n"));
        const QString source = root.filePath(QStringLiteral("one/source"));
        const QDir fixture(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/polynomial-1"));
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi", "analysis/analysis.edi"}) {
            const QString name = QString::fromUtf8(relative);
            QFile in(fixture.filePath(name));
            QVERIFY(in.open(QIODevice::ReadOnly));
            QByteArray text = in.readAll();
            if (name == QLatin1String("experiments/bank.edi")) {
                const qsizetype loop = text.indexOf("loop_\n_data.");
                QVERIFY(loop > 0 && text.startsWith("data_bank\n"));
                text.truncate(loop);
                text.insert(text.indexOf('\n') + 1, "_data_source.file_name run.xye\n_data_source.path ../../measured/run.xye\n");
            }
            QVERIFY(put(source + QLatin1Char('/') + name, text));
        }
        const QString deeper = root.filePath(QStringLiteral("two/three/four/deeper"));
        QVERIFY(QDir().mkpath(QFileInfo(deeper).path()));
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source)), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 15000);
        session.setNextSaveData(QStringLiteral("linked"));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(deeper), false, false), qPrintable(session.lastError()));

        const edi::Project saved = edi::load_project(deeper.toStdString());
        QCOMPARE(saved.experiments.size(), std::size_t{1});
        const auto& experiment = *saved.experiments.front();
        QVERIFY(!experiment.data_path.empty());
        const QString read = QString::fromStdString(edi::linked_data_file(deeper.toStdString(), experiment.data_path));
        QCOMPARE(QFileInfo(read).canonicalFilePath(), QFileInfo(measured).canonicalFilePath());
        const auto& data = experiment.data;
        if (!data.has_value()) QFAIL("the linked file has no rows");
        QCOMPARE(static_cast<const std::vector<double>&>(data->intensity_meas), (std::vector<double>{5, 6, 7, 8}));
    }
    // Save in the question while the last change is calculated: what was asked for goes on once the project is saved,
    // and is dropped, with the reason shown, when it cannot be.
    void whatWaitsForASaveWaitsForTheCalculation_data() {
        QTest::addColumn<bool>("refused");
        QTest::newRow("saved") << false;
        QTest::newRow("refused") << true;
    }
    void whatWaitsForASaveWaitsForTheCalculation() {
        QFETCH(bool, refused);
        QTemporaryDir root;
        const QString source = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        const QString place = root.filePath("project");
        QDirIterator files(source, QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const QString file = files.next(), copy = place + file.mid(source.size());
            QVERIFY(QDir().mkpath(QFileInfo(copy).path()) && QFile::copy(file, copy));
        }
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(window && session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(place)), qPrintable(session->lastError()));
        auto* project = session->project();
        const auto ready = [&] { return !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 60000);
        auto* question = window->findChild<QObject*>("unsavedChanges");
        auto* launched = window->findChild<QObject*>("update.launchFailed");
        auto* error = window->findChild<QObject*>("save.error");
        QVERIFY(question && launched && error);
        auto* cell = project->structureAt(0)->cell()->lengthA();
        QVERIFY(cell);
        cell->setValue(cell->value() * 1.001);
        QVERIFY(project->modified());
        QVERIFY(QMetaObject::invokeMethod(window, "updateApplication"));
        QTRY_VERIFY(question->property("opened").toBool());
        // The calculation starts again here: the machine may have finished the first one while the question opened.
        cell->setValue(cell->value() * 1.001);
        QVERIFY(project->calculating());
        QVERIFY(QMetaObject::invokeMethod(question, "accept"));
        QVERIFY(session->saveGoesOn());
        QVERIFY(project->modified() && !launched->property("opened").toBool());
        if (refused) {  // another program put a file where the project is saved
            QVERIFY(QDir(place).removeRecursively());
            QFile taken(place);
            QVERIFY(taken.open(QIODevice::WriteOnly) && taken.write("taken") == 5);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!session->saveGoesOn(), 60000);
        if (refused) {
            QTRY_VERIFY(error->property("opened").toBool());
            QVERIFY(!session->lastError().isEmpty());
            QVERIFY(project->modified() && !launched->property("opened").toBool());
        } else {
            QTRY_VERIFY(launched->property("opened").toBool());
            QVERIFY(!project->modified() && !error->property("opened").toBool());
        }
    }
    // Each untitled request stays bound to what asked for it (ADR-0100 points 3 and 5): a guard Save for another
    // question is another request, a request made while an older one settles is never lost, and a desktop Create
    // without a folder is refused rather than named.
    void untitledRequestsStayBound() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY(session->startUntitledProject());
        QSignalSpy settled(session, &edi_app::Session::untitledSettled);
        const auto settledAs = [&settled](quint64 id) {
            QStringList states;
            for (const auto& arguments : settled)
                if (arguments.at(0).toULongLong() == id) states << arguments.at(1).toString();
            return states;
        };
        const quint64 first = session->beginUntitled(QStringLiteral("guard-save"), QStringLiteral("question-1"));
        QVERIFY(first > 0);
        QCOMPARE(session->beginUntitled(QStringLiteral("guard-save"), QStringLiteral("question-1")), first);
        QVERIFY(settled.isEmpty());
        const quint64 second = session->beginUntitled(QStringLiteral("guard-save"), QStringLiteral("question-2"));
        QVERIFY(second > first);
        QCOMPARE(settledAs(first), QStringList{QStringLiteral("superseded")});

        // A listener of the settlement asks again: its request supersedes the one being opened, which reports no id.
        quint64 inner = 0;
        const auto connection = connect(session, &edi_app::Session::untitledSettled, session,
                                        [&](quint64 id, const QString&) {
                                            if (id == second && inner == 0)
                                                inner = session->beginUntitled(QStringLiteral("save"));
                                        });
        const quint64 outer = session->beginUntitled(QStringLiteral("manual-create"));
        disconnect(connection);
        QCOMPARE(outer, quint64{0});
        QVERIFY(inner > second);
        QCOMPARE(session->untitledOperationId(), inner);
        QCOMPARE(settledAs(second), QStringList{QStringLiteral("superseded")});
        QCOMPARE(settledAs(inner - 1), QStringList{QStringLiteral("superseded")});
        QVERIFY(settledAs(inner).isEmpty());

        // No folder on the desktop: refused, nothing named.
        const QString name = session->project()->name();
        QVERIFY(!session->acceptUntitled(inner, QStringLiteral("gamma"), QStringLiteral("described")));
        QCOMPARE(settledAs(inner), QStringList{QStringLiteral("refused")});
        QVERIFY(session->untitled());
        QVERIFY(!session->lastError().isEmpty());
        QCOMPARE(session->project()->name(), name);
    }
    // Work before Create (the owner, 2026-11-19): the open Project page holds an untitled project that takes a
    // structure at once, Create names and saves that same project with its structure, and the Create form's fields say
    // what each is for.
    void untitledWorkIsKeptByCreate() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && !session->hasProject());
        const auto named = [window](const QString& name) {
            const auto visit = [&](auto&& self, QQuickItem* item) -> QQuickItem* {
                if (item->objectName() == name) return item;
                for (auto* child : item->childItems()) {
                    if (auto* found = self(self, child)) return found;
                }
                return nullptr;
            };
            return visit(visit, window->contentItem());
        };
        const auto click = [&](const char* name) {
            QQuickItem* item = nullptr;
            QPointF previousCenter{-1, -1};
            const auto stable = [&] {
                if (!take(item, named(name)) || !item->isVisible() || !item->isEnabled() ||
                    !window->contentItem()->boundingRect().contains(item->mapRectToScene(item->boundingRect()))) return false;
                const auto center = item->mapToScene(item->boundingRect().center());
                return std::exchange(previousCenter, center) == center;
            };
            QTRY_VERIFY2_WITH_TIMEOUT(stable(), name, 20000);
            QTest::mouseClick(window, Qt::LeftButton, {}, previousCenter.toPoint());
        };
        QQmlExpression state(qmlContext(window), window, QStringLiteral(
            "JSON.stringify([EaGlobals.Vars.appBarCurrentIndex, AppState.reached, Session.hasProject, Session.untitled, "
            "AppState.projectPageEnabled, AppState.structurePageEnabled, AppState.experimentPageEnabled, "
            "AppState.analysisPageEnabled, AppState.reportPageEnabled])"));
        // Exercise the named-project operation on work already held by the session.
        QQmlExpression openStructure(qmlContext(window), window, QStringLiteral("AppState.open(AppState.Page.Structure)"));
        const QString startup = state.evaluate().toString();
        QVERIFY(!state.hasError());
        QCOMPARE(startup, QStringLiteral("[0,0,false,false,false,false,false,false,false]"));
        click("home.start");
        QTRY_COMPARE_WITH_TIMEOUT(state.evaluate().toString(),
                                  QStringLiteral("[1,1,false,false,true,true,false,false,false]"), 20000);
        // The tab itself starts the work, and its page stays open.
        const auto projectItem = [&] { return named("statusBar.project") && named("statusBar.project")->isVisible(); };
        QVERIFY(!projectItem());
        click("appBar.tab.structure");
        QTRY_VERIFY_WITH_TIMEOUT(session->hasProject() && session->untitled(), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(named("structures.create"), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(state.evaluate().toString(),
                                  QStringLiteral("[2,1,true,true,true,true,false,false,false]"), 20000);
        QVERIFY(session->needsSaveAs());
        QVERIFY(!projectItem());
        auto* before = session->project();
        QVERIFY(before->createStructure());
        QCOMPARE(before->project().structures.size(), std::size_t{1});
        click("appBar.tab.project");
        QTRY_VERIFY_WITH_TIMEOUT(named("mainArea.project.tab.description") &&
                                 named("mainArea.project.tab.description")->property("checked").toBool(), 20000);
        QVERIFY(click_workflow_control(*window, "project.create", named));
        QTRY_VERIFY_WITH_TIMEOUT(named("createProject.name") && named("createProject.name")->isVisible(), 20000);
        const auto placeholder = [&](const char* name) {
            const auto* field = named(name);
            return field ? field->property("placeholderText").toString() : QString();
        };
        QVERIFY2(placeholder("createProject.name").contains(QStringLiteral("project folder")), qPrintable(placeholder("createProject.name")));
        QVERIFY(placeholder("createProject.title").contains(QStringLiteral("report")));
        QVERIFY(placeholder("createProject.authors").contains(QStringLiteral("report")));
        QVERIFY(placeholder("createProject.location").contains(QStringLiteral("folder in which")));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!named("createProject.name") || !named("createProject.name")->isVisible(), 20000);
        QCOMPARE(session->project(), before);
        QVERIFY(session->untitled());
        QCOMPARE(before->project().structures.size(), std::size_t{1});
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString location = folder.path() + QStringLiteral("/lbco_hrpt-7");
        QVERIFY2(session->createProject(QStringLiteral("lbco_hrpt-7"), QStringLiteral("Before Create"), location),
                 qPrintable(session->lastError()));
        QCOMPARE(session->project(), before);
        QVERIFY(!session->untitled());
        QVERIFY(!session->needsSaveAs());
        QCOMPARE(session->project()->project().structures.size(), std::size_t{1});
        QVERIFY(QFileInfo::exists(location + QStringLiteral("/project.edi")));
        QTRY_VERIFY_WITH_TIMEOUT(projectItem(), 20000);
        click("appBar.button.reset");
        QTRY_VERIFY(!session->hasProject());
        QTRY_COMPARE(state.evaluate().toString(), startup);
        QVERIFY(!state.hasError());
        click("home.start");
        QTRY_COMPARE_WITH_TIMEOUT(state.evaluate().toString(),
                                  QStringLiteral("[1,1,false,false,true,true,false,false,false]"), 20000);
        openStructure.evaluate();
        QVERIFY(!openStructure.hasError());
        QTRY_VERIFY_WITH_TIMEOUT(session->hasProject() && session->untitled(), 20000);
        QVERIFY(session->needsSaveAs());
        QVERIFY(session->project()->project().structures.empty());
        QVERIFY(session->project()->project().experiments.empty());
        // Save on untitled work asks for its name first, and writes it with its structure.
        QVERIFY(click_workflow_control(*window, "structures.create", named));
        click("structures.createDialog.create");
        QTRY_COMPARE_WITH_TIMEOUT(session->project()->project().structures.size(), std::size_t{1}, 20000);
        // The closing dialog still takes the clicks.
        QTRY_VERIFY_WITH_TIMEOUT(!named("structures.createDialog.create") ||
                                 !named("structures.createDialog.create")->isVisible(), 20000);
        click("appBar.button.save");
        QTRY_VERIFY_WITH_TIMEOUT(named("createProject.name") && named("createProject.name")->isVisible(), 20000);
        QVERIFY(session->untitled());
        QVERIFY(!projectItem());
        QVERIFY(named("createProject.name")->setProperty("text", QStringLiteral("from_save")));
        QVERIFY(named("createProject.location")->setProperty("text", folder.path()));
        click("createProject.accept");
        QTRY_VERIFY_WITH_TIMEOUT(!session->untitled() && !session->needsSaveAs(), 20000);
        QVERIFY(QFileInfo::exists(folder.path() + QStringLiteral("/from_save/project.edi")));
        QCOMPARE(session->project()->project().structures.size(), std::size_t{1});
        QTRY_VERIFY_WITH_TIMEOUT(projectItem(), 20000);
        QCOMPARE(named("statusBar.project")->property("valueText").toString(), QStringLiteral("from_save"));
        click("appBar.button.reset");
        QTRY_VERIFY(!session->hasProject());
        QTRY_COMPARE(state.evaluate().toString(), startup);
    }

    // A 2θ offset that moves the lowest points below 0° leaves them out of the calculation instead of refusing it, and
    // says so once (the owner, 2026-11-19). The expected outcome is independent of the engine: with an offset one
    // degree above the first angle, every point below that angle plus 0° has no d-spacing.
    void offsetBelowZeroLeavesPointsOut() {
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project"))),
                 qPrintable(session.lastError()));
        edi_app::ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        edi::BraggPdExperiment& experiment = *project->project().experiments[0];
        if (!experiment.data || !experiment.instrument.calib_twotheta_offset) QFAIL("The experiment must have data and a two-theta offset");
        const std::vector<double>& axis = experiment.data->axis();
        const double offset = axis.front() + 1.0;
        const auto below = std::count_if(axis.begin(), axis.end(), [offset](double angle) { return angle - offset <= 0.0; });
        QVERIFY(below > 0);
        QVERIFY(project->assign_parameter_value(*experiment.instrument.calib_twotheta_offset, offset).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        edi_app::ExperimentViewModel* model = project->experimentModels().value(0);
        QVERIFY(model);
        QVERIFY2(model->pattern()->calculationError().isEmpty(), qPrintable(model->pattern()->calculationError()));
        QVERIFY(model->pattern()->calculatedPointCount() > 0);
        const QStringList notes = session.loadWarnings()->keys(QStringLiteral("domain:"));
        QCOMPARE(notes.size(), 1);
        QVERIFY2(notes.front().endsWith(u':' + QString::number(below)), qPrintable(notes.front()));
    }

    // A form-factor coefficient the chosen approximation does not use keeps its value but no longer fits (the owner,
    // 2026-11-19): switching Co to <j0> fixes a free C2, its row still names the type and the ion, and one Undo brings
    // back the dipole approximation with C2 free.
    void unusedFormFactorCoefficientIsFixed_data() {
        QTest::addColumn<bool>("undoEdit");
        QTest::newRow("edit-holds-inactive-coefficient") << false;
        QTest::newRow("undo-restores-approximation-and-free-flag") << true;
    }

    void unusedFormFactorCoefficientIsFixed() {
        QFETCH(bool, undoEdit);
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project"))),
                 qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const auto structure = [project] { return project->structureModels().value(0); };
        const auto rows = [&] { return structure() ? structure()->magneticFormFactors() : nullptr; };
        const auto cobalt = [&] {
            auto* factors = rows();
            if (factors != nullptr) {
                for (int row = 0; row < factors->rowCount(); ++row) {
                    if (factors->text(row, QStringLiteral("type")).startsWith(QStringLiteral("Co"))) return row;
                }
            }
            return -1;
        };
        const auto c2 = [&]() -> const edi::Parameter* {
            if (auto* view = structure()) {
                for (const auto& item : view->structure()->magnetic_form_factors) {
                    if (QString::fromStdString(item->id.value()).startsWith(QStringLiteral("Co"))) return &item->j2_coefficient;
                }
            }
            return nullptr;
        };
        const auto approximation = [&] {
            const int row = cobalt();
            return row < 0 ? QString{} : rows()->text(row, QStringLiteral("approximation"));
        };
        QVERIFY2(cobalt() >= 0, "CoSiO lists Co's form factor");
        QCOMPARE(approximation(), QStringLiteral("dipole"));
        QVERIFY(c2() != nullptr && c2()->free.get());
        const double value = c2()->value.get();

        rows()->setApproximation(cobalt(), QStringLiteral("j0"));
        QTRY_COMPARE_WITH_TIMEOUT(approximation(), QStringLiteral("j0"), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(c2() != nullptr);
        QCOMPARE(c2()->value.get(), value);
        QVERIFY(!c2()->free.get());
        QVERIFY(!rows()->text(cobalt(), QStringLiteral("type")).isEmpty());
        QVERIFY(!rows()->text(cobalt(), QStringLiteral("ion")).isEmpty());

        if (undoEdit) {
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
            QTRY_COMPARE_WITH_TIMEOUT(approximation(), QStringLiteral("dipole"), 20000);
            QVERIFY2(c2() != nullptr && c2()->free.get(), "Undo restores the active coefficient's previous free flag");
            QCOMPARE(c2()->value.get(), value);
        }
    }

    // A value smaller than its s.u. is shown rounded at the s.u.'s last decimal, its sign kept, as every other value is:
    // after a fit the written value keeps every digit (-0.000489881884487427 beside 0.003), and the table drew all of
    // them in a shrunk font.
    void valueBelowItsSuIsRoundedAtTheSu() {
        // The owner's O2 U33 after a fit: the value as the file writes it, every digit, beside its one-digit s.u.
        const double value = -0.000489881884487427;
        const auto shown = edi::table_value_su(value, "-0.000489881884487427", "0.003", true, "iucr_19");
        QCOMPARE(QString::fromStdString(shown.first), QStringLiteral("-0.000"));
        QCOMPARE(QString::fromStdString(shown.second), QStringLiteral("0.003"));
        QCOMPARE(QString::fromStdString(edi::table_value_su(-value, "0.000489881884487427", "0.003", true, "iucr_19").first),
                 QStringLiteral("0.000"));
        // A value already at its s.u.'s last decimal is unchanged, and a file keeps every digit.
        QCOMPARE(QString::fromStdString(edi::table_value_su(0.012, "0.012", "0.003", true, "iucr_19").first), QStringLiteral("0.012"));
        QVERIFY(QString::fromStdString(edi::table_value_su(value, "-0.000489881884487427", "0.003", false, "iucr_19").first)
                    .remove(u'.')
                    .contains(QStringLiteral("489881884487427")));
    }

    // The parameter table's Change cell is sized from its number at full size, so opening Analysis, and opening it
    // again, logs no binding loop (the cell had followed the size its own label fitted the number to).
    void analysisOpensWithoutBindingLoops() {
        static QStringList loops;
        loops.clear();
        static QtMessageHandler previous = nullptr;
        previous = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& text) {
            if (text.contains(QStringLiteral("Binding loop"), Qt::CaseInsensitive)) loops.append(text);
            if (previous) previous(type, context, text);
        });
        const auto restore = qScopeGuard([] { qInstallMessageHandler(previous); });
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt_start-4/project"));
        QDirIterator input(source.path(), QDir::Files, QDirIterator::Subdirectories);
        while (input.hasNext()) {
            const auto file = input.next();
            const auto target = root.filePath(source.relativeFilePath(file));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(file, target));
        }

        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        const auto shown = [window](const QString& name) -> QQuickItem* {
            QQuickItem* result = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF());
                    if (child->objectName() == name && child->isVisible() && at.x() >= 0 && at.x() < window->width()) result = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return result;
        };
        // Analysis opens once the project's structure and experiment are in.
        QQuickItem* analysisTab = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(analysisTab, shown(QStringLiteral("appBar.tab.analysis"))) && analysisTab->isEnabled(), 60000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", shown));
        QVERIFY(click_workflow_tab(*window, "sideBar.tab.basic", shown));
        // A fit gives the Change cells their numbers; then Analysis is left and opened again, as after any fit.
        auto* fit = project->fit();
        QVERIFY2(fit->available(), qPrintable(fit->unavailableReason()));
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(!fit->running(), 120000);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        QTest::qWait(500);
        // Closed as its OK closes it, keeping the fit.
        auto* results = window->findChild<QObject*>(QStringLiteral("fit.results"));
        QTRY_VERIFY_WITH_TIMEOUT(results && results->property("visible").toBool(), 20000);
        QVERIFY(QMetaObject::invokeMethod(results, "accept"));
        for (const char* page : {"appBar.tab.project", "appBar.tab.analysis", "sideBar.tab.basic"}) {
            QVERIFY2(click_workflow_tab(*window, QString::fromLatin1(page), shown), page);
            QTest::qWait(500);
        }
        // The cell that looped holds a change after the fit, so the check covers it.
        const auto changeText = [window]() -> QString {
            QString text;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    if (child->objectName().startsWith(QStringLiteral("parameters.change.")))
                        for (QQuickItem* label : child->childItems())
                            if (text.isEmpty()) text = label->property("number").toString();
                    walk(child);
                }
            };
            walk(window->contentItem());
            return text;
        };
        QTRY_VERIFY_WITH_TIMEOUT(!changeText().isEmpty(), 20000);
        QVERIFY2(loops.isEmpty(), qPrintable(loops.join(u'\n')));
    }

    void firstDataIsCalculatedAndPagesSwitch() {
        static QStringList loops;
        loops.clear();
        static QtMessageHandler previous = nullptr;
        previous = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& text) {
            if (text.contains(QStringLiteral("Binding loop"))) loops.append(text);
            if (previous) previous(type, context, text);
        });
        const auto restore = qScopeGuard([] { qInstallMessageHandler(previous); });
        QTemporaryDir copy;
        QVERIFY(copy.isValid());
        const QString source = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project");
        std::function<bool(const QString&, const QString&)> copyTree = [&](const QString& from, const QString& to) {
            if (!QDir().mkpath(to)) return false;
            for (const QFileInfo& entry : QDir(from).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
                const QString target = to + u'/' + entry.fileName();
                if (entry.isDir() ? !copyTree(entry.filePath(), target) : !QFile::copy(entry.filePath(), target)) return false;
            }
            return true;
        };
        QVERIFY(copyTree(source, copy.path() + QStringLiteral("/project")));
        const QString data = copy.path() + QStringLiteral("/d20_2K.dat");
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_scan-162f/project/experiments/d20_scan/01_001_497p3790.dat"), data));

        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(copy.path() + QStringLiteral("/project"))), qPrintable(session->lastError()));
        edi_app::ProjectViewModel* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        const auto shown = [window](const QString& name) -> QQuickItem* {
            QQuickItem* result = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF());
                    if (child->objectName() == name && child->isVisible() && child->isEnabled() && at.x() >= 0 && at.x() < window->width()) result = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return result;
        };
        QVERIFY(click_workflow_tab(*window, "appBar.tab.experiment", shown));
        QVERIFY(click_workflow_tab(*window, "mainArea.tab.measCalc", shown));
        QVERIFY(project->currentExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(project->currentExperiment()->pattern()->calculatedPointCount() > 0, 60000);

        // Hover moves across the middle of the window, where the charts are (the owner's crash came from a mouse move
        // over a chart after the measurements changed).
        const auto hover = [window] {
            for (int x = 420; x < window->width() - 40; x += 23) {
                QTest::mouseMove(window, QPoint(x, window->height() / 2 + (x % 97) - 48));
                QCoreApplication::processEvents();
            }
        };
        hover();
        QVERIFY2(project->createExperiment(), "First observations use a new experiment");
        project->setAskDataLoadOptions(false);
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(
                    project->currentExperiment(), QUrl::fromLocalFile(data))),
                 qPrintable(project->lastError()));
        hover();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        QTRY_VERIFY_WITH_TIMEOUT(project->currentExperiment()->pattern()->calculatedPointCount() > 0, 60000);
        QVERIFY2(project->currentExperiment()->fitOutcome().isEmpty(),
                 "The new experiment has no inherited fit outcome");
        for (const char* name : {"mainArea.tab.pattern", "mainArea.tab.measCalc", "appBar.tab.structure", "appBar.tab.analysis",
                                 "mainArea.tab.measCalc", "mainArea.tab.pattern", "appBar.tab.experiment", "mainArea.tab.measCalc"}) {
            QVERIFY2(click_workflow_tab(*window, QString::fromLatin1(name), shown), name);
            hover();
            QTest::qWait(200);
            hover();
        }
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        QVERIFY2(loops.isEmpty(), qPrintable(loops.join(u'\n')));
        const auto selected = project->currentExperiment()->name();
        const auto count = project->project().experiments.size();
        const auto index = static_cast<std::size_t>(project->currentExperimentIndex());
        const auto observations = [project, index] {
            return project->project().experiments[index]->data->intensity_meas.get();
        };
        QVERIFY(project->project().experiments[index]->data.has_value());
        const auto original = observations();
        const QString second = copy.path() + QStringLiteral("/replacement.dat");
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_scan-162f/project/experiments/d20_scan/01_002_497p3410.dat"), second));
        // The window asks before the data goes, as the menu does before its file chooser.
        const auto agree = connect(project, &edi_app::ProjectViewModel::oneWayAsked, project,
                                   [project](int question) { project->answerOneWay(question, true); });
        project->askReplacing(project->currentExperiment(), QJSValue());
        disconnect(agree);
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(
                     project->currentExperiment(), QUrl::fromLocalFile(second))), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(project->project().experiments.size(), count);
        QCOMPARE(project->currentExperiment()->name(), selected);
        QVERIFY(project->currentExperiment()->dataFile().endsWith(QStringLiteral("replacement.dat")));
        QVERIFY(project->project().experiments[index]->data.has_value());
        QVERIFY2(!observations().empty() && observations() != original,
                 "Revising the measured dataset replaces the observations in the same experiment");
        QTRY_VERIFY_WITH_TIMEOUT(project->currentExperiment()->pattern()->calculatedPointCount() > 0, 60000);
        QVERIFY(project->currentExperiment()->fitOutcome().isEmpty());
        hover();
        QVERIFY2(loops.isEmpty(), qPrintable(loops.join(u'\n')));
    }

    void undoFirstLoadRestoresTheAbsenceOfFit() {
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project"))),
                 qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        auto& model = const_cast<edi::Project&>(project->project());
        edi::clear_fit_result(model);
        QVERIFY2(project->createExperiment(), "Undo coverage loads data into a new row");
        project->setAskDataLoadOptions(false);
        const QString data = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_scan-162f/project/experiments/d20_scan/01_001_497p3790.dat");
        QVERIFY2(wait_for_load_answered(*project, project->loadDataInto(project->currentExperiment(), QUrl::fromLocalFile(data))), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        model.fit_result.result_kind = "deterministic";
        model.fit_result.scope = "single";
        model.fit_result.message = "describes only the initial observations";
        model.experiments.front()->fit_n_data_points = 7;
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 60000);
        QVERIFY(project->project().fit_result.result_kind.empty());
        QVERIFY(!project->project().experiments.front()->fit_share_held());
    }

    // Data loaded over a fitted experiment's has no way back (edi ADR-0149): Undo offers neither the earlier data nor
    // their fit.
    void dataReplacedTwiceKeepsTheLast() {
        static QStringList bindingLoops;
        bindingLoops.clear();
        static QtMessageHandler previousHandler = nullptr;
        previousHandler = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& text) {
            if (text.contains(QStringLiteral("Binding loop"), Qt::CaseInsensitive)) bindingLoops.append(text);
            if (previousHandler) previousHandler(type, context, text);
        });
        const auto restoreHandler = qScopeGuard([] { qInstallMessageHandler(previousHandler); });
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project"));
        QDirIterator input(source.path(), QDir::Files, QDirIterator::Subdirectories);
        while (input.hasNext()) {
            const auto file = input.next();
            const auto target = root.filePath(source.relativeFilePath(file));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(file, target));
        }

        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        auto* project = session->project();
        const auto visible = [window](const QString& name) -> QQuickItem* {
            const QRectF viewport(QPointF(), QSizeF(window->size()));
            const auto find = [&](auto&& recurse, QQuickItem* parent) -> QQuickItem* {
                for (auto* child : parent->childItems()) {
                    if (!child->isVisible() || child->opacity() == 0) continue;
                    if (child->objectName() == name && child->isEnabled() &&
                        !child->boundingRect().isEmpty() &&
                        viewport.contains(child->mapToScene(child->boundingRect().center()))) return child;
                    if (auto* result = recurse(recurse, child)) return result;
                }
                return nullptr;
            };
            return find(find, window->contentItem());
        };
        const auto clickTab = [window, &visible](const char* name) {
            return click_workflow_tab(*window, QString::fromLatin1(name), visible);
        };
        const auto sweep = [window, &visible](const char* name) {
            QRectF bounds;
            const auto stable = [&] {
                auto* plot = visible(name);
                if (plot == nullptr) return false;
                QRectF exposed(QPointF(), QSizeF(window->size()));
                exposed &= plot->mapRectToScene(plot->boundingRect());
                for (auto* parent = plot->parentItem(); parent != nullptr; parent = parent->parentItem()) {
                    if (parent->clip()) exposed &= parent->mapRectToScene(parent->boundingRect());
                }
                return exposed.width() > 10 && exposed.height() > 10 && std::exchange(bounds, exposed) == exposed;
            };
            if (!QTest::qWaitFor(stable, 20000)) return false;
            for (int step = 1; step <= 9; ++step) {
                const QPointF point(bounds.left() + bounds.width() * step / 10.0,
                                    bounds.top() + bounds.height() * (step % 2 == 0 ? 0.4 : 0.6));
                QTest::mouseMove(window, point.toPoint());
                QCoreApplication::processEvents();
            }
            return true;
        };
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        project->setAskDataLoadOptions(false);
        const auto observations = [project] {
            const auto& measured = *project->project().experiments.front()->data;
            return std::pair{measured.axis(), measured.intensity_meas.get()};
        };
        QVERIFY(project->project().experiments.front()->data.has_value());
        const auto original = observations();
        QVERIFY(!original.second.empty());
        // Every parameter as Undo puts it back: with what a fit leaves on it, or without that once the fit is removed.
        const auto fitted_by_list = [project](const std::string& name) {
            const auto& members = project->project().fit_result.members;
            return std::ranges::any_of(members, [&name](const auto& row) { return row->unique_name.value() == name; });
        };
        const auto parameters = [project, &fitted_by_list](bool marks) {
            const auto text = [](std::optional<double> number) {
                return number ? QString::fromStdString(edi::edit_text(*number)) : QStringLiteral("-");
            };
            QStringList out;
            for (const edi::NamedParameter& each : edi::named_parameters(project->project())) {
                const edi::Parameter& parameter = *each.parameter;
                const auto uncertainty = [&text](const edi::Uncertainty& su, bool unknown) {
                    return unknown && su.is_unknown() ? QStringLiteral("?") : text(su.number());
                };
                QStringList row{QString::fromStdString(each.unique_name), text(parameter.value.get()),
                                uncertainty(parameter.uncertainty.get(), marks),
                                QString::number(int(parameter.free.get()))};
                if (marks)
                    row << text(parameter.start_value.get()) << uncertainty(parameter.start_uncertainty.get(), true)
                        << QString::number(int(fitted_by_list(each.unique_name)));
                out << row.join(u' ');
            }
            return out;
        };
        const auto marked = [project] {
            return std::ranges::any_of(edi::named_parameters(project->project()), [](const edi::NamedParameter& each) {
                return each.parameter->start_value.get() || !each.parameter->start_uncertainty.get().is_none();
            });
        };
        auto* fit = project->fit();
        QVERIFY2(fit->available(), qPrintable(fit->unavailableReason()));
        const QStringList before = parameters(true);
        const QStringList valuesBefore = parameters(false);
        QSignalSpy finished(fit, &edi_app::FitViewModel::finished);
        fit->start();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 900000);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(!project->project().fit_result.result_kind.empty());
        QVERIFY(!project->currentExperiment()->fitOutcome().isEmpty());
        QVERIFY(!fit->outOfDate());
        const QStringList fitted = parameters(true);
        const QStringList valuesFitted = parameters(false);
        QVERIFY(valuesFitted != valuesBefore);
        QVERIFY(marked());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(parameters(true), before);
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(parameters(true), fitted);
        QVERIFY(clickTab("appBar.tab.experiment"));
        QVERIFY(clickTab("mainArea.tab.measCalc"));
        QVERIFY(sweep("measCalc.pointer"));

        const QDir patterns(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_scan-162f/project/experiments/d20_scan"));
        const auto replace = [&](const char* name) {
            const auto file = QUrl::fromLocalFile(patterns.filePath(QString::fromLatin1(name)));
            // The window asks before the data goes, as the menu does before its file chooser, and is answered there.
            QSignalSpy asked(project, &edi_app::ProjectViewModel::oneWayAsked);
            project->askReplacing(project->currentExperiment(), QJSValue());
            if (!asked.isEmpty()) {
                QPointer<QObject> question;
                const bool shown = QTest::qWaitFor([&] {
                    for (QObject* dialog : window->findChildren<QObject*>(QStringLiteral("datasets.replaceData")))
                        if (dialog->property("visible").toBool()) question = dialog;
                    return question != nullptr;
                }, 5000);
                if (!shown || !QMetaObject::invokeMethod(question, "accept")) return false;
                if (!QTest::qWaitFor([&] { return !question || !question->property("visible").toBool(); }, 5000))
                    return false;
            }
            return wait_for_load_answered(*project, project->loadDataInto(project->currentExperiment(), file));
        };
        QVERIFY2(replace("01_001_497p3790.dat"), qPrintable(project->lastError()));
        QVERIFY(sweep("measCalc.pointer"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(project->project().experiments.front()->data.has_value());
        const auto intermediate = observations();
        QVERIFY(intermediate != original);
        QVERIFY(project->project().fit_result.result_kind.empty());
        QVERIFY(project->currentExperiment()->fitOutcome().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(project->currentExperiment()->pattern()->calculatedPointCount() > 0, 60000);
        QVERIFY(sweep("measCalc.pointer"));
        for (const auto& [tab, plot] : {
                 std::pair{"mainArea.tab.pattern", "chart.pointer"},
                 std::pair{"mainArea.tab.measCalc", "measCalc.pointer"},
                 std::pair{"appBar.tab.structure", "structure.view"},
                 std::pair{"appBar.tab.analysis", "chart.pointer"},
                 std::pair{"mainArea.tab.measCalc", "measCalc.pointer"},
                 std::pair{"mainArea.tab.pattern", "chart.pointer"},
                 std::pair{"appBar.tab.experiment", "chart.pointer"},
                 std::pair{"mainArea.tab.measCalc", "measCalc.pointer"},
             }) {
            QVERIFY2(clickTab(tab), tab);
            QVERIFY2(sweep(plot), plot);
        }
        QVERIFY2(bindingLoops.isEmpty(), qPrintable(bindingLoops.join(u'\n')));

        QVERIFY2(replace("01_002_497p3410.dat"), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(project->project().experiments.front()->data.has_value());
        QVERIFY(observations() != intermediate && observations() != original);
        const auto last = observations();
        // A load estimates the background and the scale for the data it brings, so those are the load's: Undo and Redo
        // of the fit leave them. Every other parameter keeps the fit's value, and Undo gives the one before the fit.
        const auto loadsOwn = [](const QString& row) {
            return row.contains(QLatin1String(".background.")) || row.section(u' ', 0, 0).endsWith(QLatin1String(".scale"));
        };
        const auto others = [&loadsOwn](QStringList rows) {
            rows.removeIf(loadsOwn);
            return rows;
        };
        const auto own = [&] {
            QStringList rows = parameters(false);
            rows.removeIf([&loadsOwn](const QString& row) { return !loadsOwn(row); });
            return rows;
        };
        const QStringList loadedOwn = own();
        QCOMPARE(loadedOwn.filter(QStringLiteral(".scale ")).size(), 1);
        QVERIFY(loadedOwn.size() > 1);
        QCOMPARE(others(parameters(false)), others(valuesFitted));
        QVERIFY(!marked());
        // The loads have no way back; the fit before them leaves the values it changed as a step.
        QVERIFY(project->canUndo());
        QCOMPARE(project->undoLabel(), QStringLiteral("Fitted values"));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(!project->canUndo());
        QVERIFY(observations() == last);
        QVERIFY(project->project().fit_result.result_kind.empty());
        QVERIFY(project->currentExperiment()->fitOutcome().isEmpty());
        QCOMPARE(others(parameters(false)), others(valuesBefore));
        QCOMPARE(own(), loadedOwn);
        QVERIFY(!marked());
        project->redo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(others(parameters(false)), others(valuesFitted));
        QCOMPARE(own(), loadedOwn);
        QVERIFY(!marked());
        QVERIFY(project->project().fit_result.result_kind.empty());
        QVERIFY2(bindingLoops.isEmpty(), qPrintable(bindingLoops.join(u'\n')));
    }

    void eachPageVisitOpensItsDefaultTab() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1480, 900);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto onScreen = [window](const std::function<bool(QQuickItem*)>& match) -> QQuickItem* {
            QQuickItem* result = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF());
                    if (child->isVisible() && at.x() >= 0 && at.x() < window->width() && match(child)) result = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return result;
        };
        const auto shown = [&](const QString& name) { return onScreen([&](QQuickItem* item) { return item->objectName() == name; }); };
        // The shown page's main view, by its current tab's key.
        const auto currentKey = [&]() {
            QQuickItem* view = onScreen([](QQuickItem* item) { return item->property("defaultKey").isValid() && item->property("shown").toBool(); });
            return view ? view->property("currentKey").toString() : QString();
        };
        const QUrl lbco = QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project"));
        QVERIFY2(session->openProject(lbco), qPrintable(session->lastError()));
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("pattern"), 20000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.structure", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("structure"), 20000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.experiment", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("pattern"), 20000);
        // A different tab is available while on Analysis, and a new visit reopens Pattern.
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("pattern"), 20000);
        QVERIFY(click_workflow_tab(*window, "mainArea.tab.structure", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("structure"), 20000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.structure", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("structure"), 20000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("pattern"), 20000);
        QVERIFY(click_workflow_tab(*window, "mainArea.tab.structure", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("structure"), 20000);
        QVERIFY2(session->openProject(lbco), qPrintable(session->lastError()));
        QVERIFY(click_workflow_tab(*window, "appBar.tab.analysis", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("pattern"), 20000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.experiment", shown));
        QTRY_COMPARE_WITH_TIMEOUT(currentKey(), QStringLiteral("pattern"), 20000);
    }
    void hiddenWorkflowPagesDeferSelection() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_lif/project"))),
            qPrintable(session->lastError()));
        auto* project = session->project();
        QVERIFY(project->duplicateExperiment());
        QVERIFY(project->duplicateStructure());
        for (const auto& kind : {QString("Experiment"), QString("Structure")}) {
            const bool experiment = kind == "Experiment";
            project->setCurrentExperimentIndex(0);
            project->setCurrentStructureIndex(0);
            QQmlComponent component(&engine);
            component.setData(("import edi.app; " + kind + "Page { width: 800; height: 600; current: true }").toUtf8(), QUrl());
            QScopedPointer<QObject> page(component.create());
            QVERIFY2(page, qPrintable(component.errorString()));
            const auto field = kind.toLower().toUtf8();
            QObject* first = page->property(field).value<QObject*>();
            QVERIFY(first);
            page->setProperty("current", false);
            if (experiment) project->setCurrentExperimentIndex(1);
            else project->setCurrentStructureIndex(1);
            QCOMPARE(page->property(field).value<QObject*>(), first);
            page->setProperty("current", true);
            QObject* selected = experiment ? static_cast<QObject*>(project->currentExperiment())
                                          : static_cast<QObject*>(project->currentStructure());
            QVERIFY(selected != first);
            QCOMPARE(page->property(field).value<QObject*>(), selected);
        }
    }
    void numericPatternAxisProjection() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtGraphs
            import edi.app
            Item {
                id: chart
                property alias low: axis.min
                property alias high: axis.max
                property alias interval: axis.tickInterval
                property alias anchor: axis.tickAnchor
                property var ticks: ApplicationInfo.patternTickValues(axis)
                ValueAxis { id: axis; min: -2; max: 4; tickInterval: 2; tickAnchor: 0 }
                PatternChartController { id: controller }
                function label(text: string, scale: int): string {
                    return ApplicationInfo.patternYLabelText(text, axis, scale, "0|3|0");
                }
            }
        )", QUrl());
        QScopedPointer<QObject> chart(component.create());
        QVERIFY2(chart, qPrintable(component.errorString()));
        const auto ticks = [&] { return chart->property("ticks").value<QJSValue>().toVariant().toList(); };
        QCOMPARE(ticks(), QVariantList({-2.0, 0.0, 2.0, 4.0}));
        const auto label = [&](const QString& text, int scale) {
            QQmlExpression expression(qmlContext(chart.data()), chart.data(),
                QString(R"(label("%1", %2))").arg(text).arg(scale));
            const auto result = expression.evaluate().toString();
            if (expression.hasError()) QTest::qFail(qPrintable(expression.error().toString()), __FILE__, __LINE__);
            return result;
        };
        QCOMPARE(label("3", 0), QString("2"));
        QCOMPARE(label("2", 1), QString("4"));
        QCOMPARE(label("2", 2), QString("100"));
        QCOMPARE(label("invalid", 0), QString("invalid"));
        chart->setProperty("anchor", 1.0);
        QCOMPARE(ticks(), QVariantList({-1.0, 1.0, 3.0}));
        chart->setProperty("low", 0.0);
        QCOMPARE(ticks(), QVariantList({1.0, 3.0}));
        chart->setProperty("high", 0.0);
        QVERIFY(ticks().isEmpty());
        QCOMPARE(label("3", 0), QString("3"));
        chart->setProperty("high", 1.0);
        chart->setProperty("interval", 0.0);
        QVERIFY(ticks().isEmpty());
    }
    // Only a move without the left button names a dataset; a drag that draws a box neither names nor renames one.
    void aDrawnBoxNamesNoDataset_data() {
        QTest::addColumn<QString>("mode");
        for (const char* mode : {"map", "stacked"}) QTest::newRow(mode) << QString::fromUtf8(mode);
    }
    void aDrawnBoxNamesNoDataset() {
        QFETCH(QString, mode);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential", root.path().toStdString(),
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        QQuickWindow window;
        window.resize(900, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QQmlComponent component(&engine);
        component.setData(QStringLiteral("import edi.app; ScanViewChart { width: 900; height: 580; shown: true; "
                                         "project: Session.project; mode: \"%1\" }").arg(mode).toUtf8(), QUrl());
        QScopedPointer<QObject> made(component.create());
        auto* chart = qobject_cast<QQuickItem*>(made.data());
        QVERIFY2(chart, qPrintable(component.errorString()));
        chart->setParentItem(window.contentItem());
        auto* pointer = chart->findChild<QQuickItem*>(QStringLiteral("scanView.%1.pointer").arg(mode));
        auto* layer = chart->findChild<edi_app::ScanLayer*>(QStringLiteral("scanView.%1.layer").arg(mode));
        QVERIFY(pointer && layer);
        const auto under = [&](QPointF at) {
            const double x = layer->property("xMin").toDouble() +
                             at.x() / pointer->width() * (layer->property("xMax").toDouble() - layer->property("xMin").toDouble());
            const double y = layer->property("yMax").toDouble() -
                             at.y() / pointer->height() * (layer->property("yMax").toDouble() - layer->property("yMin").toDouble());
            return layer->datasetNear(x, y);
        };
        // The first point from the top that is nearest to the dataset; null when there is none.
        const auto place = [&](int dataset) {
            for (int y = 5; y < static_cast<int>(pointer->height()) - 5; y += 2)
                if (under({pointer->width() / 2, double(y)}) == dataset) return QPointF(pointer->width() / 2, y);
            return QPointF();
        };
        QTRY_VERIFY_WITH_TIMEOUT(!place(0).isNull() && !place(1).isNull(), 20000);
        const auto at = [&](QPointF point) { return pointer->mapToScene(point).toPoint(); };
        const auto named = [&] { return pointer->property("hovered").toInt(); };
        const QPointF first = place(0), second = place(1);

        QTest::mouseMove(&window, at(second));
        QTRY_COMPARE(named(), 1);
        QTest::mouseMove(&window, at(first));
        QTRY_COMPARE(named(), 0);

        // The box crosses the other dataset, and the plot changes its size meanwhile.
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, at(first));
        QTest::mouseMove(&window, at(second + QPointF(30, 0)));
        QVERIFY(under(second + QPointF(30, 0)) == 1);
        QCOMPARE(named(), 0);
        chart->setHeight(chart->height() - 1);
        QCoreApplication::processEvents();
        QCOMPARE(named(), 0);

        // Left and entered again with the button down: nothing is named until it is up and the pointer moves.
        QTest::mouseMove(&window, QPoint(1, 1));
        QTRY_COMPARE(named(), -1);
        QTest::mouseMove(&window, at(second));
        QCoreApplication::processEvents();
        QCOMPARE(named(), -1);
        QTest::mouseMove(&window, at(first));
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, at(first));
        QVERIFY(QMetaObject::invokeMethod(chart, "resetZoom"));
        QCoreApplication::processEvents();
        QTRY_VERIFY(!place(0).isNull() && !place(1).isNull());
        QTest::mouseMove(&window, at(place(0)));
        QTest::mouseMove(&window, at(place(1)));
        QTRY_COMPARE(named(), 1);

        // A pointer that stays keeps its dataset when another is drawn there; the read-out follows that dataset's curve.
        const auto* tip = chart->findChild<QQuickItem*>(QStringLiteral("scanView.%1.hover").arg(mode));
        QVERIFY(tip);
        const int lower = place(0).y() > place(1).y() ? 0 : 1;  // stretching the chart brings the upper one here
        const QPointF stays = pointer->mapFromScene(at(place(lower)));
        QTest::mouseMove(&window, at(stays));
        QTRY_COMPARE(named(), lower);
        chart->setHeight(chart->height() * 2);
        QTRY_COMPARE(under(stays), 1 - lower);
        QCoreApplication::processEvents();
        QCOMPARE(named(), lower);
        if (mode == QLatin1String("stacked"))
            QTRY_COMPARE(tip->property("curve").toDouble(), layer->curveAt(lower, pointer->property("atX").toDouble()));
    }
    // With only the included range, a hover tells the last measured point beside a gap and nothing past it, also where
    // the line runs on; a point alone between two gaps answers over the pixel it is drawn in.
    void readOutEndsAtTheMeasuredPoint_data() { aDrawnBoxNamesNoDataset_data(); }
    void readOutEndsAtTheMeasuredPoint() {
        QFETCH(QString, mode);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential", root.path().toStdString(),
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
        const auto counts = [](int row) { return 100.0 + 10.0 * row; };
        const std::vector<std::vector<int>> empty{{10}, {10, 11, 12}, {10, 11, 12, 13}, {10, 11, 12, 13, 15, 16, 17, 18}};
        for (std::size_t file = 0; file < empty.size(); ++file) {
            std::ofstream out(root.path().toStdString() + "/experiments/scan/0" + std::to_string(file + 1) + ".xy");
            for (int row = 0; row < 30; ++row) {
                const bool none = std::ranges::find(empty[file], row) != empty[file].end();
                out << 40 + row << ' ' << (none ? 0.0 : counts(row)) << ' ' << (none ? 0 : 1) << '\n';
            }
        }
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        QQuickWindow window;
        window.resize(900, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QQmlComponent component(&engine);
        component.setData(QStringLiteral("import edi.app; ScanViewChart { width: 900; height: 580; shown: true; "
                                         "project: Session.project; mode: \"%1\" }").arg(mode).toUtf8(), QUrl());
        QScopedPointer<QObject> made(component.create());
        auto* chart = qobject_cast<QQuickItem*>(made.data());
        QVERIFY2(chart, qPrintable(component.errorString()));
        chart->setParentItem(window.contentItem());
        auto* layer = chart->findChild<edi_app::ScanLayer*>(QStringLiteral("scanView.%1.layer").arg(mode));
        QVERIFY(layer);
        session->project()->scanViews()->setIncludedOnly(true);
        layer->setIncludedOnly(true);
        QTRY_VERIFY_WITH_TIMEOUT(std::isfinite(layer->valueAt(3, 45)), 20000);
        const double pixel = (layer->property("xMax").toDouble() - layer->property("xMin").toDouble()) / layer->width();
        QVERIFY(pixel < 0.1);
        // The Map colours whole pixel columns, so its read-out is taken clear of the point's own column.
        const double past = mode == QLatin1String("map") ? 1.5 : 0.3;
        for (std::size_t file = 0; file < empty.size(); ++file) {
            const int dataset = static_cast<int>(file);
            for (int row = 0; row < 30; ++row) {
                const auto dead = [&](int at) { return std::ranges::find(empty[file], at) != empty[file].end(); };
                const double x = 40 + row, value = layer->valueAt(dataset, x);
                const QByteArray where = QStringLiteral("file %1, row %2").arg(file + 1).arg(row).toUtf8();
                if (dead(row)) {
                    QVERIFY2(std::isnan(value), where.constData());
                    continue;
                }
                QVERIFY2(std::abs(value - counts(row)) < 1.0, where.constData());
                const bool alone = dead(row - 1) && dead(row + 1);
                for (const int side : {-1, 1}) {
                    if (!dead(row + side)) continue;
                    const double beside = layer->valueAt(dataset, x + side * past * pixel);
                    if (alone && past < 0.5) {
                        QCOMPARE(beside, counts(row));
                        QVERIFY2(std::isnan(layer->valueAt(dataset, x + side * 1.5 * pixel)), where.constData());
                    } else {
                        QVERIFY2(std::isnan(beside), where.constData());
                    }
                }
            }
        }
    }
    void hiddenChartsCreateNoDatasetLabels() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential"));
        const QDir destination(root.path());
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi",
                                     "experiments/scan/01.xy", "experiments/scan/02.xy", "analysis/analysis.edi"}) {
            const auto target = destination.filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(source.filePath(QString::fromUtf8(relative)), target));
        }
        for (int file = 3; file <= 64; ++file)
            QVERIFY(QFile::copy(source.filePath("experiments/scan/01.xy"),
                destination.filePath(QString("experiments/scan/%1.xy").arg(file, 2, 10, QLatin1Char('0')))));
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        auto* project = session->project();
        QCOMPARE(project->scanViews()->count(), 64);
        for (const auto& mode : {"stacked", "map"}) {
            QQmlComponent component(&engine);
            component.setData((QByteArray("import edi.app; ScanViewChart { width: 400; height: 300; shown: false; project: Session.project; mode: \"") + mode + "\" }").constData(), QUrl());
            QScopedPointer<QObject> chart(component.create());
            QVERIFY2(chart, qPrintable(component.errorString()));
            auto* labels = chart->findChild<QObject*>(QString("scanView.%1.labels").arg(mode));
            QVERIFY(labels);
            QCOMPARE(labels->property("count").toInt(), 0);
            chart->setProperty("shown", true);
            auto* layer = chart->findChild<edi_app::ScanLayer*>(QString("scanView.%1.layer").arg(mode));
            QVERIFY(layer);
            layer->setHeight(100);
            layer->setYMin(0);
            layer->setYMax(QString::fromUtf8(mode) == "stacked" ? 1 : 65);
            layer->setLabelGap(20);
            bool retained = false;
            for (int dataset = 16; dataset < 32; ++dataset) {
                const int before = labels->property("count").toInt();
                QQuickItem* first = nullptr;
                QVERIFY(QMetaObject::invokeMethod(labels, "itemAt", Q_RETURN_ARG(QQuickItem*, first), Q_ARG(int, 0)));
                QPointer<QQuickItem> original(first);
                layer->setCurrent(dataset);
                QCoreApplication::processEvents();  // the labels are announced once per event-loop turn
                if (before > 0 && labels->property("count").toInt() == before) {
                    QVERIFY(original);
                    QQuickItem* after = nullptr;
                    QVERIFY(QMetaObject::invokeMethod(labels, "itemAt", Q_RETURN_ARG(QQuickItem*, after), Q_ARG(int, 0)));
                    QCOMPARE(after, original.data());
                    retained = true;
                }
            }
            QVERIFY(retained);
        }
        edi_app::ScanLayer layer;
        layer.setMode("map");
        layer.setModel(project->scanViews());
        layer.setHeight(100);
        layer.setYMin(0);
        layer.setYMax(65);
        layer.setLabelGap(20);
        layer.setLabelled(true);
        layer.setCurrent(30);
        const auto labels = layer.labelledDatasets();
        QVERIFY(labels.contains(30));
        QVERIFY(labels.size() <= 7);
        // Announced once per event-loop turn, against what was last announced: a read before delivery (which
        // refreshes the cache) and a second move in the same turn still end in one announcement of the new choice,
        // and a turn with no move announces nothing.
        QSignalSpy announced(&layer, &edi_app::ScanLayer::labelledDatasetsChanged);
        QCoreApplication::processEvents();
        announced.clear();
        layer.setCurrent(5);
        QVERIFY(layer.labelledDatasets() != labels);
        layer.setHeight(100.001);
        QCOMPARE(announced.size(), 0);
        QCoreApplication::processEvents();
        QVERIFY(layer.labelledDatasets() != labels);
        QCOMPARE(announced.size(), 1);
        QCoreApplication::processEvents();
        QCOMPARE(announced.size(), 1);
        layer.setActive(false);
        QVERIFY(layer.labelledDatasets().isEmpty());
    }
    void freeMenuVisitsRowsOnlyWhileOpen() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential")),
                 qPrintable(session->lastError()));
        QQmlComponent component(&engine);
        component.setData("import edi.app; FreeHeaderMenu { project: Session.project; filter: ParameterFilterModel { sourceModel: Session.project.parameters } }", QUrl());
        QScopedPointer<QObject> menu(component.create());
        QVERIFY2(menu, qPrintable(component.errorString()));
        QQmlExpression count(QQmlEngine::contextForObject(menu.data()), menu.data(), "shown.length");
        QCOMPARE(count.evaluate().toInt(), 0);
        QQuickWindow window;
        window.setGeometry(0, 0, 400, 300);
        window.show();
        menu->setProperty("parent", QVariant::fromValue(window.contentItem()));
        QVERIFY(QMetaObject::invokeMethod(menu.data(), "open"));
        QTRY_VERIFY(menu->property("visible").toBool());
        QVERIFY(count.evaluate().toInt() > 0);
        QVERIFY(QMetaObject::invokeMethod(menu.data(), "close"));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(count.evaluate().toInt(), 0);
    }
    // The extracted value's axis has its unit on both charts of a scan: a table's cells carry it, an axis has only its title.
    void aScansValueAxisShowsItsUnit() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(EDI_SOURCE_DIR "/tests/fixtures/scan_template/project")),
                 qPrintable(session->lastError()));
        auto* project = session->project();
        QCOMPARE(project->scanColumns(), QStringList{QStringLiteral("Temperature")});
        QCOMPARE(project->evolution()->xMode(), 0);
        QCOMPARE(project->evolution()->xTitle(), QStringLiteral("Temperature (K)"));
        QCOMPARE(project->scanViews()->valueTitle(), QStringLiteral("Temperature (K)"));
        project->evolution()->setXMode(1);
        QCOMPARE(project->evolution()->xTitle(), QStringLiteral("file index"));
    }
    // A scan's strain coefficient keeps its name and unit in Evolution when its phase has another model since.
    void aKeptCoefficientKeepsItsUnitInEvolution() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const std::filesystem::path place = std::filesystem::path(dir.path().toStdString()) / "project";
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/report_evolution/project", place, std::filesystem::copy_options::recursive);
        QFile results(QString::fromStdString((place / "analysis" / "results.csv").string()));
        QVERIFY(results.open(QIODevice::ReadOnly));
        QStringList rows = QString::fromUtf8(results.readAll()).split(u'\n', Qt::SkipEmptyParts);
        results.close();
        const QString column = QStringLiteral("bank.microstructure_strain_coefficient.phase.S040.value");
        rows[0] += QStringLiteral(",%1,%1.uncertainty").arg(column);
        for (qsizetype i = 1; i < rows.size(); ++i) rows[i] += QStringLiteral(",16%10,210").arg(i);
        QVERIFY(results.open(QIODevice::WriteOnly | QIODevice::Truncate));
        results.write((rows.join(u'\n') + u'\n').toUtf8());
        results.close();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(QString::fromStdString(place.string()))), qPrintable(session->lastError()));
        auto* evolution = session->project()->evolution();
        QTRY_VERIFY(evolution->parameters()->rowCount() > 0);
        for (int i = 0; i < evolution->parameters()->rowCount() && evolution->yTitle() != column; ++i) evolution->setCurrentParameter(i);
        QCOMPARE(evolution->yTitle(), column);
        QVERIFY2(evolution->yLabel().startsWith(QStringLiteral("phase ")) && evolution->yLabel().contains(QStringLiteral("(Å⁻⁴)")),
                 qPrintable(evolution->yLabel()));
    }
    void selectionIsStoredAfterSwitchAndOnClose() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto source = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/report_context/joint");
        QVERIFY2(session->openProject(QUrl::fromLocalFile(source)), qPrintable(session->lastError()));
        auto* project = session->project();
        const auto key = QString("Selections/%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(QFileInfo(source).absoluteFilePath())));
        const auto stored = [&] { QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat); return settings.value(key).toStringList(); };
        const auto before = stored();
        project->setCurrentExperimentIndex(project->currentExperimentIndex() == 0 ? 1 : 0);
        const auto selected = project->currentExperiment()->name();
        QCOMPARE(stored(), before);
        QTRY_COMPARE_WITH_TIMEOUT(stored().value(1), selected, 2000);
        project->setCurrentExperimentIndex(project->currentExperimentIndex() == 0 ? 1 : 0);
        const auto last = project->currentExperiment()->name();
        session->closeProject();
        QTRY_COMPARE_WITH_TIMEOUT(stored().value(1), last, 2000);
    }
    void generatedRunRecordIsPartOfSave() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential"));
        const QDir destination(root.path());
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi",
                                     "experiments/scan/01.xy", "experiments/scan/02.xy", "analysis/analysis.edi"}) {
            const auto target = destination.filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(source.filePath(QString::fromUtf8(relative)), target));
        }
        QFile rows(destination.filePath("analysis/results.csv"));
        QVERIFY(rows.open(QIODevice::WriteOnly));
        rows.write("file_path,fit_result.reduced_chi_square,fit_result.success,fit_result.iterations,bank.background.base.coef,bank.background.base.coef.uncertainty,bank.background.ramp.coef,bank.background.ramp.coef.uncertainty,bank.background.curve.coef,bank.background.curve.coef.uncertainty,fit_result.descent,fit_result.chi_square_tolerance,fit_result.max_iterations,fit_result.termination\n"
                   "experiments/scan/01.xy,0.12,True,6,4.98151,0.00013,2.00,0.56,3.00,0.68,fast,0.000001,80,chi_converged\n"
                   "experiments/scan/02.xy,0.016,True,6,5.300,0.065,0.800,0.096,1.70,0.14,fast,0.000001,80,chi_converged\n");
        rows.close();
        const auto run = destination.filePath("analysis/scan-run.json");
        QVERIFY(!QFileInfo::exists(run));
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        auto* project = session->project();
        QVERIFY(project);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 10000);
        QVERIFY(project->scanProcessed());
        QVERIFY2(session->save(), qPrintable(session->lastError()));
        QVERIFY(QFileInfo(run).isFile());
        QVERIFY2(session->save(), qPrintable(session->lastError()));
    }
    // A calculated value of a reflection has a table's three digits at every size, a measured one and a position keep six;
    // the hover text has them all.
    void calculatedReflectionValuesHaveThreeDigits() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick; import QtQuick.Controls; import edi.app; ApplicationWindow { width: 1200; height: 700; visible: true;"
                          "Column { width: 1200;"
                          "ReflectionsGroup { width: parent.width; sourceModel: ListModel { ListElement { hkl: \"1 0 0\"; dSpacing: 2.5; position: 40094.5;"
                          "fSquaredCalc: 1234.56; fMPerpSquaredCalc: 0.000123456; fSquaredTotalCalc: 45678.9; fSquaredMeas: 1234.56; fSquaredMeasSu: 0.5;"
                          "sizeLvol: 1234.56; sizeLarea: 2345.67; strain: 0.000123456 } } }"
                          "SingleCrystalTable { width: parent.width; sourceModel: ListModel { ListElement { h: 1; k: 0; l: 0; dSpacing: 2.5; sinThetaOverLambda: 0.2;"
                          "intensityMeas: 1234.56; intensityMeasSu: 2.5; intensityCalc: 1235.67; residual: 0.5; wavelength: 1.5; status: \"o\"; fitUse: 1 } } } } }", QUrl());
        const std::unique_ptr<QObject> made(component.create());
        QVERIFY2(made, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(made.get());
        if (!window) QFAIL("no window");
        const auto cell = [window](const QString& name) -> QQuickItem* {
            QQuickItem* found = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    if (child->objectName() == name) found = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return found;
        };
        struct Cell {
            QString name, text, whole;
            bool drawn;
        };
        const std::vector<Cell> cells{{"reflection.fSquaredCalc.0", "1230", "1234.56", true},
                                      {"singleCrystal.reflections.intensityCalc.0", "1240", "1235.67", true},
                                      // Not drawn without moments, sizes or an extracted F².
                                      {"reflection.fMPerpSquared.0", "0.000123", "0.000123456", false},
                                      {"reflection.fSquaredTotal.0", "45700", "45678.9", false},
                                      {"reflection.sizeLvol.0", "1230", "1234.56", false},
                                      {"reflection.sizeLarea.0", "2350", "2345.67", false},
                                      {"reflection.strain.0", "0.000123", "0.000123456", false},
                                      {"reflection.fSquaredMeas.0", "1234.56", "1234.56", false}};
        const auto wide = [&cell](const Cell& want) {
            const auto* item = cell(want.name);
            return item && item->width() > 0;
        };
        QTRY_VERIFY_WITH_TIMEOUT(wide(cells[0]) && wide(cells[1]), 20000);
        QStringList wrong;
        for (const Cell& want : cells) {
            const auto* item = cell(want.name);
            if (!item) QFAIL(qPrintable(want.name + " is not there"));
            if (want.drawn) QVERIFY2(item->isVisible() && item->width() > 0, qPrintable(want.name));
            const QString text = item->property("text").toString();
            if (text != want.text) wrong.append(want.name + " shows " + text + ", not " + want.text);
            if (want.drawn && !item->property("shortened").toBool()) wrong.append(want.name + " has no hover text");
            QCOMPARE(item->property("full").toString(), want.whole);
        }
        // The number columns of the single crystal's table stay equally wide, each with room for all of 1234.56; the last
        // takes the spare width besides.
        const QQuickItem* calculated = cell("singleCrystal.reflections.intensityCalc.0");
        const QQuickItem* single = cell("singleCrystal.reflections");
        if (!calculated || !single) QFAIL("no single-crystal table");
        QTRY_VERIFY(single->property("drawn").toBool());
        const QVariantList widths = single->property("columnWidths").value<QJSValue>().toVariant().toList();
        QVERIFY(widths.size() > 9);
        const double padding = calculated->property("leftPadding").toDouble() + calculated->property("rightPadding").toDouble();
        QVERIFY(widths[4].toDouble() >= QFontMetricsF(calculated->property("font").value<QFont>()).horizontalAdvance("1234.56") + padding);
        for (qsizetype column = 5; column < 9; ++column) QCOMPARE(widths[column].toDouble(), widths[4].toDouble());
        QVERIFY(widths[9].toDouble() >= widths[4].toDouble());
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join("; ")));
    }
    // The same on Experiment, Info, Reflections of a project whose file holds a calculation and no data to repeat it: each value stands whole in a
    // cell with room for all its digits, the last columns once the table is scrolled to them.
    void calculatedReflectionValuesAreSeenWithThreeDigits() {
        AliasPage page;
        const QString project = page.folder.filePath("project");
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project", project.toStdString(), std::filesystem::copy_options::recursive);
        QFile file(project + "/experiments/hrpt.edi");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray rows = file.readAll();
        file.close();
        const qsizetype data = rows.indexOf("loop_\n_data.");
        QVERIFY(data > 0 && file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(rows.left(data)) == data);
        file.close();
        std::ofstream(project.toStdString() + "/experiments/hrpt.edi", std::ios::app)
            << "\n\nloop_\n_refln.id\n_refln.structure_id\n_refln.d_spacing\n_refln.index_h\n_refln.index_k\n_refln.index_l\n"
               "_refln.f_squared_calc\n_refln.f_m_perp_squared_calc\n_refln.f_squared_total_calc\n_refln.two_theta\n"
               "_refln.size_lvol\n_refln.size_larea\n_refln.strain\n1 lbco 2.5 1 0 0 3456.78 1234.56 4691.34 34.5 2345.67 5678.91 1234.56\n";
        edi_app::configure_engine(page.engine);
        page.engine.loadFromModule("edi.app", "Main");
        QVERIFY(!page.engine.rootObjects().isEmpty());
        page.window = qobject_cast<QQuickWindow*>(page.engine.rootObjects().constFirst());
        if (!page.window) QFAIL("no window");
        page.window->resize(1480, 900);
        page.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(page.window));
        auto* session = page.engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        if (!session) QFAIL("no session");
        QVERIFY2(session->openProject(QUrl::fromLocalFile(project)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        for (const char* tab : {"appBar.tab.experiment", "sideBar.tab.info"}) {
            QVERIFY2(click_workflow_tab(*page.window, QString::fromLatin1(tab),
                                        [&page](const QString& name) { return page.shown(name); }), tab);
        }
        QQuickItem* group = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(group, page.shown("group.refln")), 20000);
        auto* preferences = page.engine.singletonInstance<QObject*>("edi.app", "Preferences");
        if (!preferences) QFAIL("no preferences");
        QVERIFY(preferences->setProperty("experimentReflectionSizes", true));
        QVERIFY(group->setProperty("collapsed", false));
        QQuickItem* table = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(table, page.shown("reflections.list")) && table->property("drawn").toBool(), 20000);
        // A cell of the first row, also one beyond the table's edge.
        const auto cell_named = [table](const char* name) -> QQuickItem* {
            QList<QQuickItem*> items{table};
            for (qsizetype at = 0; at < items.size(); ++at) {
                if (items.at(at)->objectName() == QLatin1String(name) && items.at(at)->isVisible()) return items.at(at);
                items += items.at(at)->childItems();
            }
            return nullptr;
        };
        QTRY_VERIFY_WITH_TIMEOUT(cell_named("reflection.strain.0"), 20000);
        QTRY_VERIFY(!group->property("folding").toBool());
        QStringList wrong;
        for (const auto& [name, text, whole] : std::vector<std::array<const char*, 3>>{{"reflection.fSquaredCalc.0", "3460", "3456.78"},
                                                                                      {"reflection.fMPerpSquared.0", "1230", "1234.56"},
                                                                                      {"reflection.fSquaredTotal.0", "4690", "4691.34"},
                                                                                      {"reflection.sizeLvol.0", "2350", "2345.67"},
                                                                                      {"reflection.sizeLarea.0", "5680", "5678.91"},
                                                                                      {"reflection.strain.0", "0.00123", "0.00123456"}}) {
            QQuickItem* cell = cell_named(name);
            if (!cell) QFAIL(name);
            const auto left = [&] { return cell->mapToItem(table, QPointF()).x(); };
            const auto seen = [&] {
                const QRectF place = cell->mapRectToItem(table, QRectF(0, 0, cell->width(), cell->height()));
                const QRectF onPage = cell->mapRectToScene(QRectF(0, 0, cell->width(), cell->height()));
                return cell->opacity() == 1 && place.left() >= 0 && place.right() <= table->width() + 0.5 && place.bottom() <= table->height() + 0.5 &&
                       onPage.right() <= page.window->width() + 0.5 && onPage.bottom() <= page.window->height();
            };
            if (!seen()) table->setProperty("contentX", table->property("contentX").toDouble() + left() + cell->width() - table->width());
            QTRY_VERIFY2(seen(), name);
            const double room = cell->width() - cell->property("leftPadding").toDouble() - cell->property("rightPadding").toDouble();
            QVERIFY2(QFontMetricsF(cell->property("font").value<QFont>()).horizontalAdvance(QLatin1String(whole)) <= room, name);
            if (cell->property("text").toString() != QLatin1String(text))
                wrong.append(QStringLiteral("%1 shows %2, not %3").arg(QLatin1String(name), cell->property("text").toString(), QLatin1String(text)));
            QCOMPARE(cell->property("full").toString(), QLatin1String(whole));
        }
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join("; ")));
    }
    // A pattern calculated over a declared range shows its reflections as a measured one does, and the file stays as it was.
    void aCalculatedRangeShowsItsReflections() {
        const std::string example = EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco_simulation/project";
        edi::Project own = edi::load_project(example);
        own.calculate();
        const edi::PowderReflnDataBase& wanted = own.experiment().refln;
        QVERIFY(wanted.size() > 0);
        AliasPage page;
        page.open("pd-neut-cwl_lbco_simulation");
        if (QTest::currentTestFailed()) return;
        QTRY_VERIFY_WITH_TIMEOUT(!page.session->project()->calculating(), 30000);
        const auto* experiment = page.session->project()->experimentModels().constFirst();
        // The ticks under the pattern, which the tooltip reads too.
        const auto& phases = experiment->patternSource().phases;
        QCOMPARE(phases.size(), std::size_t(1));
        QCOMPARE(phases[0].position->size(), wanted.size());
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            QVERIFY(std::abs((*phases[0].position)[i] - wanted.position[i]) < 1e-9);
            QCOMPARE((*phases[0].hkl)[i], (std::array<std::int32_t, 3>{wanted.index_h[i], wanted.index_k[i], wanted.index_l[i]}));
        }
        const auto listed = [&] {
            const auto* model = experiment->reflections();
            const auto names = model->roleNames();
            const auto value = [&](std::size_t row, const char* name) { return model->data(model->index(int(row), 0), names.key(name)); };
            if (model->rowCount() != int(wanted.size())) return QStringLiteral("%1 reflections, not %2").arg(model->rowCount()).arg(wanted.size());
            for (std::size_t i = 0; i < wanted.size(); ++i) {
                const QString hkl = QStringLiteral("%1 %2 %3").arg(wanted.index_h[i]).arg(wanted.index_k[i]).arg(wanted.index_l[i]);
                if (value(i, "hkl").toString() != hkl || std::abs(value(i, "position").toDouble() - wanted.position[i]) > 1e-9 ||
                    std::abs(value(i, "dSpacing").toDouble() - wanted.d_spacing[i]) > 1e-9 ||
                    std::abs(value(i, "fSquaredCalc").toDouble() - wanted.f_squared_calc[i]) > 1e-9 * std::max(1.0, wanted.f_squared_calc[i]))
                    return QStringLiteral("row %1 is another one").arg(i);
            }
            return QString();
        };
        QCOMPARE(listed(), QString());
        for (const char* tab : {"appBar.tab.experiment", "sideBar.tab.info"}) {
            QVERIFY2(click_workflow_tab(*page.window, QString::fromLatin1(tab), [&page](const QString& name) { return page.shown(name); }), tab);
        }
        QQuickItem *group = nullptr, *table = nullptr;
        QTRY_VERIFY2_WITH_TIMEOUT(take(group, page.shown("group.refln")), "no Reflections on the Info tab", 10000);
        QVERIFY(group->setProperty("collapsed", false));
        QTRY_VERIFY_WITH_TIMEOUT(take(table, page.shown("reflections.list")) && table->property("drawn").toBool(), 20000);
        QCOMPARE(table->property("count").toInt(), int(wanted.size()));
        // A shorter range has fewer.
        const int all = experiment->reflections()->rowCount();
        page.session->project()->experimentModels().constFirst()->setRange(10, 80, 0.05);
        QTRY_VERIFY_WITH_TIMEOUT(!page.session->project()->calculating() && experiment->reflections()->rowCount() < all, 30000);
        QVERIFY(experiment->reflections()->rowCount() > 0);
        QVERIFY(page.shown("group.refln"));
        // A save writes the range and no reflections.
        const QString place = page.folder.filePath("saved");
        QVERIFY2(page.session->saveProjectAs(QUrl::fromLocalFile(place), false, false), qPrintable(page.session->lastError()));
        QFile file(place + "/experiments/hrpt.edi");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray text = file.readAll();
        QVERIFY(text.contains("_data_range.two_theta_max 80"));
        QVERIFY(!text.contains("_refln."));
    }
    // An edit leaves the table of reflections where the user scrolled it, and its rows follow the new calculation.
    void anEditKeepsTheReflectionsInTheirPlace_data() {
        QTest::addColumn<QByteArray>("example");
        QTest::newRow("calculated") << QByteArray("pd-neut-cwl_lbco_simulation");
        QTest::newRow("measured") << QByteArray("pd-neut-cwl_lbco-hrpt");
    }
    void anEditKeepsTheReflectionsInTheirPlace() {
        QFETCH(QByteArray, example);
        AliasPage page;
        page.open(example.constData());
        if (QTest::currentTestFailed()) return;
        auto* project = page.session->project();
        for (const char* tab : {"appBar.tab.experiment", "sideBar.tab.info"})
            QVERIFY2(click_workflow_tab(*page.window, QString::fromLatin1(tab), [&page](const QString& name) { return page.shown(name); }), tab);
        QQuickItem *group = nullptr, *found = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(group, page.shown("group.refln")), 10000);
        QVERIFY(group->setProperty("collapsed", false));
        QTRY_VERIFY_WITH_TIMEOUT(take(found, page.shown("reflections.list")) && found->property("drawn").toBool(), 20000);
        const QPointer<QQuickItem> table(found);
        const QAbstractItemModel* rows = project->experimentModels().constFirst()->reflections();
        const int position = rows->roleNames().key("position");
        const auto last = [&] { return rows->data(rows->index(rows->rowCount() - 1, 0), position).toDouble(); };
        const int count = rows->rowCount();
        QVERIFY(count > 10 && table->property("contentHeight").toDouble() > table->height());
        QVERIFY(table->setProperty("contentY", table->property("contentY").toDouble() + 60));
        const double place = table->property("contentY").toDouble(), before = last();
        int fewest = count;
        connect(rows, &QAbstractItemModel::rowsRemoved, page.window, [&] { fewest = std::min(fewest, rows->rowCount()); });
        connect(rows, &QAbstractItemModel::modelReset, page.window, [&] { fewest = std::min(fewest, rows->rowCount()); });
        // Too small a change for a reflection to come or go.
        auto* cell = project->structureAt(0)->cell()->lengthA();
        cell->setValue(cell->value() * 1.00001);
        QVERIFY(project->calculating());
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 30000);
        QCOMPARE(rows->rowCount(), count);
        const double after = last();
        QVERIFY2(after != before, "the reflections are those from before the edit");
        QCOMPARE(fewest, count);
        QVERIFY2(table && table->isVisible(), "the table was made anew");
        QCOMPARE(table->property("contentY").toDouble(), place);
        // Without its structure nothing is calculated, and no reflection of before is left.
        project->removeStructure(0);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 30000);
        if (rows->rowCount() > 0) QVERIFY(last() != after);  // those its file holds
        else QTRY_VERIFY(!page.shown("group.refln"));
    }
private:
    // The datasets of one HDF5 file outside the project, loaded as a linked series or copied in.
    // Runs the current row in a process of its own and answers what went wrong there: an app that never ends is seen, and
    // ended. Null inside that process, where the row itself runs.
    static std::optional<QString> inItsOwnProcess() {
        if (qEnvironmentVariableIsSet("EDI_TEST_OWN_PROCESS")) return std::nullopt;
        QProcess process;
        QProcessEnvironment with = QProcessEnvironment::systemEnvironment();
        with.insert(QStringLiteral("EDI_TEST_OWN_PROCESS"), QStringLiteral("1"));
        process.setProcessEnvironment(with);
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(QCoreApplication::applicationFilePath(),
                      {QLatin1String(QTest::currentTestFunction()) +
                       (QTest::currentDataTag() == nullptr ? QString() : QLatin1Char(':') + QLatin1String(QTest::currentDataTag()))});
        const bool ended = process.waitForFinished(60000);
        if (!ended) {
            process.kill();
            process.waitForFinished();
        }
        const QString out = QString::fromLocal8Bit(process.readAll());
        if (!ended) return QStringLiteral("it never ended\n") + out;
        if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) return QString();
        return QStringLiteral("%1 %2\n").arg(process.exitStatus() == QProcess::NormalExit ? "exit code" : "crashed, signal").arg(process.exitCode()) + out;
    }

    // Closes the project, or ends the program in the order its main does: the event loop first, so no answer comes any
    // more, then the reads, then the session. The milliseconds it took.
    static qint64 leave(std::unique_ptr<edi_app::Session>& session, bool quit) {
        QElapsedTimer took;
        if (quit) {
            QTimer::singleShot(0, qApp, [&took] {
                took.start();
                QCoreApplication::quit();
            });
            QCoreApplication::exec();
            edi_app::stop_worker_reads();
            QThreadPool::globalInstance()->clear();
            QThreadPool::globalInstance()->waitForDone();
            session.reset();
            edi_app::ScanDownloader::settle();
        } else {
            const QPointer<edi_app::ProjectViewModel> leaving(session->project());
            took.start();
            session->closeProject();
            while (leaving && took.elapsed() < 50000) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        }
        return took.elapsed();
    }

    static QString openWithSeries(edi_app::Session& session, const QString& file, bool copy) {
        if (session.project() == nullptr &&
            !session.openProject(QUrl::fromLocalFile(
                QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_ceo2-round-robin_sample/project"))))
            return session.lastError();
        auto* project = session.project();
        if (!QTest::qWaitFor([project] { return project->readyForEdit(); }, 60000)) return QStringLiteral("not ready");
        project->setAskDataLoadOptions(false);
        const bool started = project->loadDatasets(project->currentExperiment(), {QUrl::fromLocalFile(file)}, true, copy);
        if (!edi_app::wait_for_load(*project, started)) return QStringLiteral("load: ") + project->lastError();
        return QTest::qWaitFor([project] { return project->readyForEdit(); }, 60000) ? QString() : QStringLiteral("not ready");
    }

private slots:
    // The app quits just after its project closed, with a scan file held in the middle of its way into the cache: the
    // copy stops there, nothing half copied stays, and no thread is left that uses the cache.
    void copyIntoTheCacheEndsWithTheApp_data() {
        QTest::addColumn<QString>("held");  // the file being written when the app quits; empty: its bytes just came
        QTest::newRow("its bytes just came") << QString();
        QTest::newRow("being kept") << QStringLiteral("*.partial");
        QTest::newRow("being copied into the view") << QStringLiteral("*.part");
    }
    void copyIntoTheCacheEndsWithTheApp() {
        if (const auto wrong = inItsOwnProcess()) {
            QVERIFY2(wrong->isEmpty(), qPrintable(*wrong));
            return;
        }
        QFETCH(const QString, held);
        const QTemporaryDir cache;
        edi::online::set_cache_root(cache.path().toStdString());
        const std::string bytes(std::size_t{8} << 20, '1');
        std::vector<edi::online::ListedFile> members(1);
        members[0].name = "a.xy";
        members[0].sha256 = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
        members[0].bytes = static_cast<long long>(bytes.size());
        edi::online::DataLink link;
        link.digest = edi::online::file_list_digest(members);
        link.file_count = 1;
        const auto view = edi::online::demand_view(link);
        std::atomic<bool> there{false};
        // The copying thread itself stops at the third block of the stage, until the app ends.
        const auto hold = [&there] {
            there = true;
            while (!edi::scan_waits_ended()) QThread::msleep(1);
        };
        // However the test ends, the copying thread is gone before what it uses here.
        const auto drained = qScopeGuard([] {
            edi_app::ScanDownloader::settle();
            edi::set_scan_copy_hook({});
        });
        edi::set_scan_copy_hook([&, blocks = 0]() mutable {
            if (held.isEmpty()) return;
            QDirIterator files(cache.path(), {held}, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
            if (files.hasNext() && ++blocks == 3) hold();
        });
        const auto demand = std::make_shared<edi::ScanDemand>(link, members, [&](const edi::online::ListedFile&) {
            if (held.isEmpty()) hold();
            return edi::online::MemberReply{true, bytes, {}, false};
        }, view.path);
        auto downloads = std::make_unique<edi_app::ScanDownloader>();
        downloads->setScan(demand, {{"a.xy"}});
        QTRY_VERIFY_WITH_TIMEOUT(there, 30000);
        downloads.reset();  // the project closes, then the app ends
        edi_app::ScanDownloader::settle();
        QCOMPARE(demand.use_count(), 1L);
        QVERIFY2(!demand->local("a.xy"), "the whole file was still copied");
        QDirIterator left(cache.path(), {QStringLiteral("*.partial"), QStringLiteral("*.part")}, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        QVERIFY2(!left.hasNext(), qPrintable(left.next()));
    }
    // Another running app holds the lock of the view for as long as it likes: this one still ends.
    void lockedCacheDoesNotHoldUpTheEnd() {
        edi::online::DataLink link;
        link.digest = std::string(64, 'a');
        if (!qEnvironmentVariableIsSet("EDI_TEST_OWN_PROCESS")) {
            const QTemporaryDir cache;
            QVERIFY(QDir(cache.path()).mkpath("views"));
            const auto lock = held_lock(QFileInfo(cache.filePath("views/" + QString::fromStdString(link.digest) + ".lock")).filesystemFilePath());
            QVERIFY(lock != nullptr);
            qputenv("EDI_TEST_CACHE", cache.path().toUtf8());
            const std::optional<QString> wrong = inItsOwnProcess();
            qunsetenv("EDI_TEST_CACHE");
            if (!wrong) QFAIL("The test ran in a process of its own");
            QVERIFY2(wrong->isEmpty(), qPrintable(*wrong));
            return;
        }
        edi::online::set_cache_root(qEnvironmentVariable("EDI_TEST_CACHE").toStdString());
        std::atomic<bool> begun{false}, refused{false};
        const auto drained = qScopeGuard([] {
            edi_app::stop_worker_reads();
            QThreadPool::globalInstance()->waitForDone();
        });
        QThreadPool::globalInstance()->start([&] {  // as a scan is prepared
            begun = true;
            try {
                edi::online::demand_view(link);
            } catch (const std::invalid_argument&) {
                refused = true;
            }
        });
        QTRY_VERIFY(begun);
        QTest::qWait(200);
        QVERIFY(!refused);  // it waits for the lock
        edi_app::ScanDownloader::settle();
        QVERIFY(QThreadPool::globalInstance()->waitForDone(10000));
        QVERIFY(refused);
    }
    // A save that copied a linked file: an earlier state names the copy, with the member it has there, and any other
    // file where it was (edi ADR-0149).
    void earlierStatesNameTheCopyASaveMade() {
        edi::Project project;
        project.path = "/old/project";
        auto& experiment = project.experiment();
        edi::History history;
        const auto link = [&](const char* path, const char* member) {
            const edi::Capture before = edi::capture(project, edi::Footprint::loaded());
            experiment.data_path = path;
            experiment.data_member = member;
            edi::History::Step step;
            step.changes = edi::changed_slots(before, edi::capture(project, edi::Footprint::loaded()));
            step.folder = edi::link_folder(project);
            history.commit(std::move(step));
        };
        link("/data/other.h5", "/entry/1");
        link("../../data/run.h5", "/entry/7");
        link("/data/last.h5", "/entry/2");
        link("/data/run.h5", "/entry/7");
        edi::Project linked = project;
        edi::Project earlier = project;
        edi::adopt_save_location(project, "/new/deep/project");
        experiment.data_path = "scans/run.h5";
        experiment.data_member = "/entry/1";
        const edi::LinkMoves moves = edi::moved_links(linked, project);
        history.rebase(moves);
        edi::rebase_links(earlier, moves);
        QCOMPARE(earlier.path, project.path);
        QCOMPARE(earlier.experiments.front()->data_path, std::string("scans/run.h5"));
        QCOMPARE(earlier.experiments.front()->data_member, std::string("/entry/1"));

        const auto back = [&] {
            const edi::History::Step& step = *history.next_undo();
            edi::restore_slots(project, step.changes, edi::Side::Before, step.folder);
            history.undone(step.id);
            return std::pair(edi::linked_data_file(project, experiment.data_path), std::string(experiment.data_member));
        };
        using Link = std::pair<std::string, std::string>;
        QVERIFY(back() == Link("/data/last.h5", "/entry/2"));
        QVERIFY(back() == Link("/new/deep/project/scans/run.h5", "/entry/1"));  // written another way, the same file
        QVERIFY(back() == Link("/data/other.h5", "/entry/1"));
        const edi::History::Step& step = *history.next_redo();
        edi::restore_slots(project, step.changes, edi::Side::After, step.folder);
        QCOMPARE(experiment.data_path, std::string("scans/run.h5"));
    }

    void saveCopiesALinkedSeriesIntoTheProject() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("run.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_3_patterns.h5"), source));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithSeries(session, source, false), QString());
        session.project()->setIncludeDataOnSave(QStringLiteral("all"));
        const bool could_undo = session.project()->canUndo();
        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        // The open project reads the copy now, and saving made no step: Undo takes the link itself back.
        auto* open = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(open->readyForEdit(), 10000);
        QVERIFY(QString::fromStdString(open->project().experiments.front()->data_path).startsWith(QStringLiteral("scans/")));
        QCOMPARE(open->datasets()->rowCount(), 3);
        QVERIFY(!open->modified());
        QCOMPARE(open->canUndo(), could_undo);
        const QString title = open->title();
        open->setTitle(QStringLiteral("After the save"));
        open->undo();
        QTRY_VERIFY_WITH_TIMEOUT(open->readyForEdit(), 10000);
        QCOMPARE(open->title(), title);
        QVERIFY(!open->modified());
        QVERIFY(QString::fromStdString(open->project().experiments.front()->data_path).startsWith(QStringLiteral("scans/")));
        QVERIFY(QFile::remove(source));
        edi_app::Session reopened(nullptr);
        QVERIFY2(reopened.openProject(QUrl::fromLocalFile(saved)), qPrintable(reopened.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(reopened.project()->readyForEdit(), 60000);
        QCOMPARE(reopened.project()->datasets()->rowCount(), 3);
        QVERIFY(reopened.project()->seriesFileChanged(reopened.project()->linkedInputsKey(true), true).isEmpty());
    }

    // The fitted series goes on reading the copy, also where the file it was linked from is gone.
    void aFittedSeriesFileIsEditedAfterASaveThatCopiedIt() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("run.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_3_patterns.h5"), source));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithSeries(session, source, false), QString());
        // The choice is kept for the example's folder, and an earlier test may have made another one.
        session.project()->setIncludeDataOnSave(QStringLiteral("linked"));
        // Only one background parameter is fitted: the patterns are flat.
        const QString start = root.filePath(QStringLiteral("start"));
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(start)), qPrintable(session.lastError()));
        QVERIFY(session.createProject(QStringLiteral("other"), {}));
        {
            edi::Project flat = edi::load_project(start.toStdString());
            edi::set_fitting_mode(flat, "sequential");  // a linked series stays in the mode single until the user switches
            bool one = false;
            for (const edi::NamedSlot& slot : edi::named_slots(flat)) {
                const bool first = !one && slot.unique_name.find(".background.") != std::string::npos;
                slot.parameter->free = first;
                one = one || first;
            }
            QVERIFY(one);
            edi::save_project(flat, start.toStdString());
        }
        QVERIFY2(session.openProject(QUrl::fromLocalFile(start)), qPrintable(session.lastError()));
        auto* open = session.project();
        // Still linked: a copy made by the first save would hide the fault this test is for.
        QCOMPARE(QFileInfo(QString::fromStdString(edi::linked_data_file(
                               start.toStdString(), open->project().experiments.front()->data_path)))
                     .canonicalFilePath(),
                 QFileInfo(source).canonicalFilePath());
        const auto settled = [&open] { return !open->fit()->running() && !open->calculating() && open->readyForEdit(); };
        const auto showEvery = [&] {
            for (const int at : {1, 2, 0}) {
                open->setCurrentExperimentIndex(at);
                if (!QTest::qWaitFor(settled, 60000) || open->currentExperimentIndex() != at || !open->lastError().isEmpty())
                    return QStringLiteral("dataset %1: ").arg(at) + open->lastError();
            }
            return QString();
        };
        QTRY_VERIFY_WITH_TIMEOUT(open->fit()->available(), 30000);
        open->fit()->start();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 120000);
        QCOMPARE(open->fit()->scanFitted(), 3);
        QCOMPARE(showEvery(), QString());
        open->setIncludeDataOnSave(QStringLiteral("all"));
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("saved")))), qPrintable(session.lastError()));
        QVERIFY(QFile::remove(source));
        open = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(showEvery(), QString());
        open->setTitle(QStringLiteral("After the save"));
        QCOMPARE(open->title(), QStringLiteral("After the save"));
        QVERIFY2(open->lastError().isEmpty(), qPrintable(open->lastError()));
    }

    // A series in one HDF5 file is that one file for the project's size and for a save's receipt: its points are keys
    // inside it, never files of a folder, and the file is counted once however many experiments read it.
    void aSeriesFileCountsAsTheOneFileItIs() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("run.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_3_patterns.h5"), source));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithSeries(session, source, false), QString());
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const auto inventory = project->linkedInventory();
        QVERIFY(inventory.linked);
        QCOMPARE(inventory.files, 1);
        QCOMPARE(inventory.bytes, QFileInfo(source).size());
        QCOMPARE(inventory.scanFiles, 1);
        QCOMPARE(inventory.scanBytes, QFileInfo(source).size());
        QJsonObject frames;
        (void)project->linkedInputsKey(true, &frames);
        for (auto entry = frames.begin(); entry != frames.end(); ++entry) {
            QVERIFY2(!entry.key().startsWith(source + QLatin1Char('/')), qPrintable(entry.key()));
        }
    }

    // A series whose file went (a drive taken out) is still one missing source, never its point keys as files.
    void aMissingSeriesFileCountsAsOneSource() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("run.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_3_patterns.h5"), source));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithSeries(session, source, false), QString());
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(QFile::rename(source, root.filePath(QStringLiteral("moved.h5"))));
        const auto inventory = project->linkedInventory();
        QVERIFY(inventory.linked && inventory.missing);
        QCOMPARE(inventory.files, 1);
        QCOMPARE(inventory.scanFiles, 1);
        QCOMPARE(inventory.bytes, qint64{0});
    }

    // Kept linked through an archive, the series is read from its checked copy while its experiment names the original
    // file: still the one file the save copies.
    void anArchivedLinkedSeriesCountsOnce() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("run.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_3_patterns.h5"), source));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithSeries(session, source, false), QString());
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 60000);
        session.project()->setIncludeDataOnSave(QStringLiteral("linked"));
        const QString archive = root.filePath(QStringLiteral("saved.zip"));
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(archive)), qPrintable(session.lastError()));
        edi_app::Session reopened(nullptr);
        QVERIFY2(reopened.openProject(QUrl::fromLocalFile(archive)), qPrintable(reopened.lastError()));
        auto* project = reopened.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && project->scanSession() != nullptr, 60000);
        const auto inventory = project->linkedInventory();
        QVERIFY(inventory.linked);
        QCOMPARE(inventory.files, 1);
        QCOMPARE(inventory.bytes, QFileInfo(source).size());
    }

    // The copied file has the planned size, so only the time it last changed tells that it was written meanwhile.
    void saveRefusesASeriesFileWrittenDuringTheCopy() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("run.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_3_patterns.h5"), source));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithSeries(session, source, false), QString());
        session.project()->setIncludeDataOnSave(QStringLiteral("all"));
        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const QString receipt = project->linkedInputsKey(true);
        const QString stage = root.filePath(QStringLiteral("stage"));
        QCOMPARE(project->copyFolderAs(saved, stage), QString());
        QCOMPARE(project->carriedBytesDiffer(receipt, stage, {}, true), QString());
        QDirIterator files(saved, {QStringLiteral("*.h5")}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());
        QFile carried(files.next());
        QVERIFY(carried.open(QIODevice::ReadWrite));
        const QDateTime later = QFileInfo(carried).lastModified().addSecs(2);
        QVERIFY(carried.setFileTime(later, QFileDevice::FileModificationTime));
        carried.close();
        QVERIFY(project->carriedBytesDiffer(receipt, stage, {}, true).contains(QStringLiteral("run.h5 changed")));
    }

    // A file the save wrote is known by either spelling of its accented name where the file system takes both for one
    // file, as macOS does. Elsewhere they are two files, and the one the save did not write is refused.
    void aWrittenFileIsKnownByItsAccentedName() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("run.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_3_patterns.h5"), source));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithSeries(session, source, false), QString());
        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const QString receipt = project->linkedInputsKey(true);
        const QString stage = root.filePath(QStringLiteral("stage"));
        QCOMPARE(project->copyFolderAs(saved, stage), QString());
        const QString name = QStringLiteral("scans/new/s\u00e9ries 1.h5");
        QVERIFY(QDir(stage).mkpath(QStringLiteral("scans/new")) && QFile::copy(source, stage + u'/' + name));
        const QString refusal = QStringLiteral("was not in the project when the save was planned");
        QVERIFY(project->carriedBytesDiffer(receipt, stage, {}, true).contains(refusal));
        QCOMPARE(project->carriedBytesDiffer(receipt, stage, {name}, true), QString());
        const QString resolved = name.normalized(QString::NormalizationForm_D);
        QVERIFY(resolved != name);
#if defined(__APPLE__)
        QCOMPARE(project->carriedBytesDiffer(receipt, stage, {resolved}, true), QString());
#else
        QVERIFY(project->carriedBytesDiffer(receipt, stage, {resolved}, true).contains(refusal));
        QVERIFY(QFile::copy(source, stage + u'/' + resolved));
        QVERIFY(project->carriedBytesDiffer(receipt, stage, {resolved}, true).contains(refusal));
        QCOMPARE(project->carriedBytesDiffer(receipt, stage, {name, resolved}, true), QString());
#endif
    }

    // The time a file was written, as fine as the system keeps it: Qt's is in milliseconds.
    static std::filesystem::file_time_type writeTime(const QString& path) {
        return std::filesystem::last_write_time(std::filesystem::path(path.toStdU16String()));
    }
    static bool putWriteTimeBack(const QString& path, std::filesystem::file_time_type written) {
        std::error_code failed;
        std::filesystem::last_write_time(std::filesystem::path(path.toStdU16String()), written, failed);
        return !failed && writeTime(path) == written;
    }

    // Rewrites one byte of `path` with the same size and puts its modification time back: only the change time moves.
    static bool rewriteKeepingTime(const QString& path) {
        const auto written = writeTime(path);
        QFile file(path);
        if (!file.open(QIODevice::ReadWrite)) return false;
        const qint64 at = file.size() / 2;
        if (!file.seek(at)) return false;
        const char byte = file.read(1).at(0);
        if (!file.seek(at) || file.write(QByteArray(1, byte == '1' ? '2' : '1')) != 1) return false;
        file.close();
        return putWriteTimeBack(path, written);
    }

    // A series file rewritten at the same size in the same millisecond while it is copied is noticed: a file's time is
    // compared as fine as the system keeps it.
    void saveRefusesASeriesFileRewrittenInTheSameMillisecond() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = root.filePath(QStringLiteral("run.h5"));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_3_patterns.h5"), source));
        QFile::setPermissions(source, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        edi_app::Session session(nullptr);
        QCOMPARE(openWithSeries(session, source, false), QString());
        session.project()->setIncludeDataOnSave(QStringLiteral("all"));
        const QString saved = root.filePath(QStringLiteral("saved"));
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(saved)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const QString receipt = project->linkedInputsKey(true);
        const QString stage = root.filePath(QStringLiteral("stage"));
        QCOMPARE(project->copyFolderAs(saved, stage), QString());
        QCOMPARE(project->carriedBytesDiffer(receipt, stage, {}, true), QString());
        QDirIterator files(saved, {QStringLiteral("*.h5")}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());
        const QString carried = files.next();
        const qint64 size = QFileInfo(carried).size();
        const QDateTime written = QFileInfo(carried).lastModified();
        QVERIFY(rewriteKeepingTime(carried));
        QFile changed(carried);
        QVERIFY(changed.open(QIODevice::ReadWrite) && changed.setFileTime(written, QFileDevice::FileModificationTime));
        changed.close();
        QCOMPARE(QFileInfo(carried).size(), size);
        QCOMPARE(QFileInfo(carried).lastModified(), written);
        QVERIFY(project->carriedBytesDiffer(receipt, stage, {}, true).contains(QStringLiteral("run.h5 changed")));
    }

    // Scan frames in `folder`, loaded into the spodi example saved at `saved`; `copy` carries them into it.
    static QString openWithFrames(edi_app::Session& session, const QString& folder, const QString& saved, bool copy,
                                  const QStringList& names = {QStringLiteral("a.xye"), QStringLiteral("b.xye"),
                                                              QStringLiteral("c.xye")}) {
        if (!QDir().mkpath(folder)) return QStringLiteral("no folder");
        for (const QString& name : names) {
            QFile file(folder + u'/' + name);
            if (!file.open(QIODevice::WriteOnly) || file.write("20 10 1\n30 12 1\n40 11 1\n50 10 1\n") < 0)
                return QStringLiteral("no frame");
        }
        if (!session.openProject(QUrl::fromLocalFile(
                QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_y2o3-spodi/project"))) ||
            !session.saveProjectAs(QUrl::fromLocalFile(saved), false, false))
            return session.lastError();
        auto* project = session.project();
        if (!QTest::qWaitFor([&] { return project->readyForEdit(); }, 60000)) return QStringLiteral("not ready");
        QObject::connect(project, &edi_app::ProjectViewModel::datasetFolderListed, project,
                         [project, copy](edi_app::ExperimentViewModel* experiment, const QList<QUrl>& files) {
                             project->loadDatasets(experiment, files, true, copy);
                         }, Qt::SingleShotConnection);
        project->listDatasetFolder(project->experimentModels().constFirst(), QUrl::fromLocalFile(folder));
        if (!QTest::qWaitFor([&] { return project->dataLoadQuestion().active; }, 60000)) return QStringLiteral("no question");
        QSignalSpy settled(project, &edi_app::ProjectViewModel::dataLoadSettled);
        if (!project->applyDataLoad({}, false, false, false, copy)) return project->lastError();
        if (!QTest::qWaitFor([&] { return settled.size() == 1; }, 60000) || !settled.constFirst().at(1).toBool())
            return project->lastError();
        if (!QTest::qWaitFor([&] { return project->readyForEdit(); }, 60000)) return QStringLiteral("not ready");
        if (copy && !session.save()) return session.lastError();
        return QTest::qWaitFor([&] { return project->readyForEdit(); }, 60000) ? QString() : QStringLiteral("not ready");
    }

    // A scan frame rewritten to the same size and modification time after a Save as began, while it asks its question,
    // is not published: an outside frame is copied in only as it was when the save began, and a frame carried in the
    // project only with the content it had then, whatever the stage shares with it. By content, so on Windows too, where
    // the stage's own copy of an unchanged carried frame must also take its place.
    void saveAsKeepsTheFramesAsTheSaveBegan_data() {
        QTest::addColumn<bool>("carried");
        QTest::addColumn<bool>("rewrite");
        for (const bool carried : {false, true})
            for (const bool rewrite : {false, true})
                QTest::addRow("%s-%s", carried ? "carried" : "outside", rewrite ? "rewritten" : "unchanged")
                    << carried << rewrite;
    }
    void saveAsKeepsTheFramesAsTheSaveBegan() {
        QFETCH(bool, carried);
        QFETCH(bool, rewrite);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString saved = root.filePath(QStringLiteral("saved"));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithFrames(session, root.filePath(QStringLiteral("frames")), saved, carried), QString());
        auto* project = session.project();
        QString frame;
        for (QDirIterator it(carried ? saved : root.filePath(QStringLiteral("frames")), {QStringLiteral("c.xye")},
                             QDir::Files, QDirIterator::Subdirectories);
             it.hasNext();)
            frame = it.next();
        QVERIFY2(!frame.isEmpty(), "the frame c.xye");
        if (carried) {
            // Over the size at which a Save as asks first, taking no room on disk.
            QFile big(saved + QStringLiteral("/big.bin"));
            QVERIFY(big.open(QIODevice::WriteOnly) && big.resize(101LL * 1024 * 1024));
        } else {
            project->setIncludeDataOnSave(QStringLiteral("ask"));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        }
        QSignalSpy asked(&session, &edi_app::Session::saveDataChoiceNeeded);
        const QString copy = root.filePath(QStringLiteral("copy"));
        QVERIFY(!session.saveProjectAs(QUrl::fromLocalFile(copy), false, false));
        QCOMPARE(asked.size(), 1);
        const qint64 size = QFileInfo(frame).size();
        const QDateTime written = QFileInfo(frame).lastModified();
        if (rewrite) {
            QVERIFY(rewriteKeepingTime(frame));
            QCOMPARE(QFileInfo(frame).size(), size);
            QCOMPARE(QFileInfo(frame).lastModified(), written);
        }
        session.answerSaveData(asked.constFirst().at(0).toInt(), QStringLiteral("copy"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QString published;
        for (QDirIterator it(copy, {QStringLiteral("c.xye")}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();)
            published = it.next();
        if (rewrite) {
            QVERIFY2(session.lastError().contains(QStringLiteral("c.xye changed")), qPrintable(session.lastError()));
            QVERIFY(!QFileInfo::exists(copy));
            return;
        }
        QVERIFY2(!published.isEmpty(), qPrintable(session.lastError()));
        QFile file(published);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
        // The published frame is a file of its own: writing the project's frame later does not change it.
        QVERIFY(rewriteKeepingTime(frame));
        file.close();
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
    }

    // Frames the project carries are noted by their content: a save elsewhere that copies them, as it does when another
    // file of the project is linked, takes them as they were noted and refuses one rewritten since (edi ADR-0069).
    void carriedFramesAreCopiedAsTheyWereNoted() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString saved = root.filePath(QStringLiteral("saved"));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithFrames(session, root.filePath(QStringLiteral("frames")), saved, true), QString());
        const auto* project = session.project();
        QJsonObject frames;
        (void)project->linkedInputsKey(true, &frames);
        const auto include = [&](const QString& name) {
            edi::Project written = project->savedModel();
            const QString stage = root.filePath(name);
            edi::save_project_as(written, stage.toStdString());
            return project->includeDataInto(written, stage, nullptr, nullptr, &frames);
        };
        QCOMPARE(include(QStringLiteral("unchanged")), QString());
        QString frame;
        for (QDirIterator it(saved, {QStringLiteral("c.xye")}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();)
            frame = it.next();
        QVERIFY(rewriteKeepingTime(frame));
        const QString refusal = include(QStringLiteral("rewritten"));
        QVERIFY2(refusal.contains(QStringLiteral("c.xye changed")), qPrintable(refusal));
    }

    // A save that includes the linked frames keeps them in the project it writes, also where scans/ is a link to another
    // folder: nothing is written there (edi ADR-0039).
    void includedFramesStayInTheProjectWhereScansIsALink() {
#ifdef Q_OS_WIN
        QSKIP("making a link needs a right of its own on Windows");
#endif
        QTemporaryDir root;
        QVERIFY(root.isValid());
        edi_app::Session session(nullptr);
        QCOMPARE(openWithFrames(session, root.filePath(QStringLiteral("frames")), root.filePath(QStringLiteral("saved")), false),
                 QString());
        const auto* project = session.project();
        QJsonObject frames;
        (void)project->linkedInputsKey(true, &frames);
        project->noteLinkedFrames(frames);
        edi::Project written = project->savedModel();
        const QString stage = root.filePath(QStringLiteral("stage")), other = root.filePath(QStringLiteral("other"));
        edi::save_project_as(written, stage.toStdString());
        const QString scans = stage + QStringLiteral("/scans");
        QVERIFY(!QFileInfo::exists(scans));
        QVERIFY(QDir().mkpath(other) && QFile::link(other, scans));
        bool changed = false;
        QCOMPARE(project->includeDataInto(written, stage, nullptr, &changed, &frames), QString());
        QVERIFY(changed);
        QVERIFY(QDir(other).isEmpty());
        QVERIFY(QFileInfo(scans).isDir() && !QFileInfo(scans).isSymLink());
        // The save wrote the scan's folder relative to the project.
        const QString copied = QDir(stage).filePath(QString::fromStdString(written.sequential_fit.data_dir) + QStringLiteral("/c.xye"));
        QVERIFY2(QFileInfo(copied).canonicalFilePath().startsWith(QFileInfo(stage).canonicalFilePath()), qPrintable(copied));
        QFile file(copied);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));
    }

    // A Save in the project's own folder copies no frame it holds alone, and still refuses one rewritten since the save
    // began; a frame that another file shares gets a copy of its own (edi ADR-0069).
    void aSaveInPlaceCopiesOnlySharedFrames() {
#ifdef _WIN32
        QSKIP("every frame is copied on Windows");
#else
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString saved = root.filePath(QStringLiteral("saved"));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithFrames(session, root.filePath(QStringLiteral("frames")), saved, true), QString());
        const auto frame = [&saved](const QString& name) {
            QDirIterator it(saved, {name}, QDir::Files, QDirIterator::Subdirectories);
            return it.hasNext() ? it.next() : QString();
        };
        const auto node = [](const QString& path) {
            struct stat file {};
            return ::stat(QFile::encodeName(path).constData(), &file) == 0 ? file.st_ino : ino_t{0};
        };
        const QString alone = frame(QStringLiteral("a.xye")), shared = frame(QStringLiteral("b.xye"));
        QVERIFY(!alone.isEmpty() && !shared.isEmpty());
        const QString outside = root.filePath(QStringLiteral("outside.xye"));
        std::filesystem::create_hard_link(shared.toStdString(), outside.toStdString());
        const ino_t before = node(alone);
        session.project()->setTitle(QStringLiteral("Saved in place"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QCOMPARE(node(alone), before);
        QCOMPARE(std::filesystem::hard_link_count(alone.toStdString()), std::uintmax_t{1});
        QVERIFY(node(shared) != node(outside));
        QVERIFY(rewriteKeepingTime(outside));
        QFile held(shared);
        QVERIFY(held.open(QIODevice::ReadOnly));
        QCOMPARE(held.readAll(), QByteArray("20 10 1\n30 12 1\n40 11 1\n50 10 1\n"));

        // The stage as a save makes it, with a frame rewritten in between.
        const auto* project = session.project();
        QJsonObject frames;
        (void)project->linkedInputsKey(true, &frames);
        edi::Project written = project->savedModel();
        const QString stage = root.filePath(QStringLiteral("stage"));
        edi::save_project_as(written, stage.toStdString());
        QCOMPARE(project->freezeCarriedFrames(frames, stage, true), QString());
        QVERIFY(rewriteKeepingTime(alone));
        const QString refusal = project->freezeCarriedFrames(frames, stage, true);
        QVERIFY2(refusal.contains(QStringLiteral("a.xye changed")), qPrintable(refusal));
#endif
    }

    // The last look before the swap tells a frame that changed after the stage had it, its size and even its write time
    // the same: another file renamed to its name, as many programs write one, and a copied frame written again (edi
    // ADR-0069). The save's own links are no change.
    void theLastLookTellsAChangedFrame_data() {
        QTest::addColumn<bool>("copied");
        QTest::addColumn<bool>("replaced");
        QTest::newRow("one file, replaced") << false << true;
        QTest::newRow("copied, replaced") << true << true;
        QTest::newRow("copied, written again") << true << false;
    }

    // A virus scanner or a cloud client moves a frame's change time and leaves its bytes: the save goes on.
    void theLastLookKeepsATouchedFrame_data() {
        QTest::addColumn<bool>("copied");
        QTest::addColumn<bool>("replaced");
        QTest::newRow("one file, its mode set again") << false << false;
        QTest::newRow("copied, its mode set again") << true << false;
        QTest::newRow("one file, replaced by the same bytes") << false << true;
        QTest::newRow("copied, replaced by the same bytes") << true << true;
    }
    void theLastLookKeepsATouchedFrame() {
        QFETCH(const bool, copied);
        QFETCH(const bool, replaced);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString saved = root.filePath(QStringLiteral("saved"));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithFrames(session, root.filePath(QStringLiteral("frames")), saved, true), QString());
        QDirIterator it(saved, {QStringLiteral("a.xye")}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(it.hasNext());
        const std::string frame = it.next().toStdString(), next = root.filePath(QStringLiteral("next.xye")).toStdString();
        if (copied) std::filesystem::create_hard_link(frame, root.filePath(QStringLiteral("third")).toStdString());
        const auto* project = session.project();
        QJsonObject frames;
        const QString receipt = project->linkedInputsKey(true, &frames);
        edi::Project written = project->savedModel();
        const QString stage = root.filePath(QStringLiteral("stage"));
        edi::save_project_as(written, stage.toStdString());
        QJsonObject settled = frames;
        QCOMPARE(project->freezeCarriedFrames(frames, stage, true, &settled), QString());
        QTest::qWait(20);  // a file system's clock can stand still for a few milliseconds
        if (replaced) {
            std::filesystem::copy_file(frame, next);
            std::filesystem::last_write_time(next, std::filesystem::last_write_time(frame));
            std::filesystem::rename(next, frame);
        } else {
            std::filesystem::permissions(frame, std::filesystem::status(frame).permissions());
        }
        QCOMPARE(project->changedSincePlanned(receipt, saved, settled), QString());
    }

    void aFrameThatGivesNoAnswerIsNotChanged() {
        using edi_app::FrameChange;
        const auto state = [](const char* text) { return QJsonDocument::fromJson(text).object(); };
        const QJsonObject full = state(R"({"size":9,"written":"5","modified":"50","changed":"60","file":"1:2","settled":true})");
        const QJsonObject listed = state(R"({"size":9,"written":"5","modified":null,"changed":null,"file":null})");
        const auto none = QJsonObject{};
        const auto change = [](const QJsonObject& noted, const QJsonObject& now) { return edi_app::frame_change(noted, now); };
        QVERIFY(change(full, listed) == FrameChange::None);
        QVERIFY(change(listed, full) == FrameChange::None);
        QVERIFY(change(full, none) == FrameChange::None);
        // Named first: a raw text with quotes inside a test macro does not compile everywhere.
        const QJsonObject smaller = state(R"({"size":8,"written":"5"})");
        const QJsonObject later = state(R"({"size":9,"written":"6"})");
        const QJsonObject modified = state(R"({"size":9,"written":"5","modified":"51"})");
        const QJsonObject touched = state(R"({"size":9,"written":"5","modified":"50","changed":"61","file":"1:2"})");
        QVERIFY(change(full, smaller) == FrameChange::Replaced);
        QVERIFY(change(full, later) == FrameChange::Replaced);
        QVERIFY(change(full, modified) == FrameChange::Replaced);
        QVERIFY(change(full, touched) == FrameChange::Touched);
        QCOMPARE(edi_app::long_path(QStringLiteral(R"(C:\data\a.xye)")), QStringLiteral(R"(\\?\C:\data\a.xye)"));
        QCOMPARE(edi_app::long_path(QStringLiteral(R"(\\server\share\a.xye)")), QStringLiteral(R"(\\?\UNC\server\share\a.xye)"));
        QCOMPARE(edi_app::long_path(QStringLiteral(R"(\\?\C:\a.xye)")), QStringLiteral(R"(\\?\C:\a.xye)"));
    }

    void theLastLookTellsAChangedFrame() {
        QFETCH(const bool, copied);
        QFETCH(const bool, replaced);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString saved = root.filePath(QStringLiteral("saved"));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithFrames(session, root.filePath(QStringLiteral("frames")), saved, true), QString());
        QDirIterator it(saved, {QStringLiteral("a.xye")}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(it.hasNext());
        const QString frame = it.next(), next = root.filePath(QStringLiteral("next.xye"));
        if (copied) std::filesystem::create_hard_link(frame.toStdString(), root.filePath(QStringLiteral("third")).toStdString());
        const auto* project = session.project();
        QJsonObject frames;
        const QString receipt = project->linkedInputsKey(true, &frames);
        edi::Project written = project->savedModel();
        const QString stage = root.filePath(QStringLiteral("stage"));
        edi::save_project_as(written, stage.toStdString());
        QJsonObject settled = frames;
        QCOMPARE(project->freezeCarriedFrames(frames, stage, true, &settled), QString());
        QCOMPARE(project->changedSincePlanned(receipt, saved, settled), QString());
        if (replaced) {
            const auto time = std::filesystem::last_write_time(frame.toStdString());
            std::filesystem::copy_file(frame.toStdString(), next.toStdString());
            std::filesystem::last_write_time(next.toStdString(), time);
            QVERIFY(rewriteKeepingTime(next));
            std::filesystem::rename(next.toStdString(), frame.toStdString());
        } else {
            QVERIFY(rewriteKeepingTime(frame));
        }
        const QString refusal = project->changedSincePlanned(receipt, saved, settled);
        QVERIFY2(refusal.contains(QStringLiteral("a.xye changed")), qPrintable(refusal));
    }

    static QStringList manyFrames(int count) {
        QStringList names;
        for (int i = 0; i < count; ++i) names << QStringLiteral("f%1.xye").arg(i, 4, 10, QLatin1Char('0'));
        return names;
    }

    // A save that leaves a scan's files where they are opens none of them, however many there are; one that copies them
    // opens each once (edi ADR-0069).
    void aSaveOpensLinkedFramesOnlyToCopyThem_data() {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("elsewhere");
        QTest::addColumn<int>("each");
        QTest::newRow("save, linked") << QStringLiteral("linked") << false << 0;
        QTest::newRow("save as, linked") << QStringLiteral("linked") << true << 0;
        QTest::newRow("save, copied") << QStringLiteral("all") << false << 1;
        QTest::newRow("save as, copied") << QStringLiteral("all") << true << 1;
    }
    void aSaveOpensLinkedFramesOnlyToCopyThem() {
#if !defined(__linux__)
        QSKIP("counted with inotify, which only Linux has");
#else
        QFETCH(QString, mode);
        QFETCH(bool, elsewhere);
        QFETCH(int, each);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString frames = root.filePath(QStringLiteral("frames")), saved = root.filePath(QStringLiteral("saved"));
        const QStringList names = manyFrames(30);
        edi_app::Session session(nullptr);
        QCOMPARE(openWithFrames(session, frames, saved, false, names), QString());
        auto* project = session.project();
        project->setIncludeDataOnSave(mode);
        project->setTitle(QStringLiteral("Saved"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        // No view's read of a frame counts.
        QVERIFY(QThreadPool::globalInstance()->waitForDone(60000));
        const int watch = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        QVERIFY(watch >= 0);
        const auto closed = qScopeGuard([watch] { ::close(watch); });
        QVERIFY(::inotify_add_watch(watch, QFile::encodeName(frames).constData(), IN_OPEN) >= 0);
        QVERIFY2(elsewhere ? session.saveProjectAs(QUrl::fromLocalFile(root.filePath(QStringLiteral("copy"))), false, false)
                           : session.save(),
                 qPrintable(session.lastError()));
        std::map<QString, int> opened;
        alignas(inotify_event) std::array<char, 65536> events{};
        for (ssize_t got = 0; (got = ::read(watch, events.data(), events.size())) > 0;)
            for (ssize_t at = 0; at < got;) {
                inotify_event event{};
                std::memcpy(&event, events.data() + at, sizeof event);
                if ((event.mask & IN_ISDIR) == 0 && event.len > 0)
                    ++opened[QString::fromUtf8(events.data() + at + sizeof event)];
                at += static_cast<ssize_t>(sizeof event + event.len);
            }
        for (const QString& name : names) QCOMPARE(opened[name], each);
#endif
    }

    // A save keeps the values the extract rules read from a scan's files: it reads none of them again.
    void aSaveReadsNoExtractedValueAgain() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/scan_template/project", place.toStdString(),
                              std::filesystem::copy_options::recursive);
        edi_app::Session session(nullptr);
        const auto idle = [] {
            return QThreadPool::globalInstance()->waitForDone(60000) && (QTest::qWait(300), true) &&
                   QThreadPool::globalInstance()->waitForDone(60000);
        };
        const long long start = edi_app::listFileReads();
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QTRY_VERIFY_WITH_TIMEOUT(edi_app::listFileReads() > start, 60000);
        QVERIFY(idle());
        const long long before = edi_app::listFileReads();
        project->setTitle(QStringLiteral("Saved"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(idle());
        QCOMPARE(edi_app::listFileReads().load(), before);
    }

    // A save takes the list of results edi has when the result files are carried as they are, and it is the one a new
    // read of the saved files gives; files that changed on disk refuse the save as before. Of a scan inside the project
    // the list is read again: the save stages its files in another folder.
    void aSaveKeepsTheResultsListOfUnchangedFiles_data() {
        QTest::addColumn<bool>("linked");
        QTest::newRow("files beside the project") << true;
        QTest::newRow("files inside the project") << false;
    }
    void aSaveKeepsTheResultsListOfUnchangedFiles() {
        QFETCH(const bool, linked);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(EDI_SOURCE_DIR "/tests/fixtures/report_context/long-scan", place.toStdString(),
                              std::filesystem::copy_options::recursive);
        if (linked) {
            QVERIFY(QDir().rename(place + QStringLiteral("/scan"), root.filePath(QStringLiteral("scan"))));
            const auto relink = [&place](const char* name, const QByteArray& before, const QByteArray& after) {
                QFile file(place + QLatin1String(name));
                if (!file.open(QIODevice::ReadOnly)) return false;
                QByteArray text = file.readAll();
                file.close();
                if (!text.contains(before) || !file.open(QIODevice::WriteOnly)) return false;
                text.replace(before, after);
                return file.write(text) == text.size();
            };
            QVERIFY(relink("/analysis/analysis.edi", "_sequential_fit.data_dir scan", "_sequential_fit.data_dir ../scan"));
            QVERIFY(relink("/analysis/results.csv", "\nscan/", "\n../scan/"));
        }
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(project->scanSession()->index().fitted > 0);
        const auto sameAsRead = [&](const QString& folder) {
            const edi::Project saved = edi::load_project(folder.toStdString());
            const edi::ScanDatasets datasets = edi::scan_datasets(saved);
            const edi::ScanResultIndex read = edi::index_scan_results(saved, datasets);
            const edi::ScanResultIndex& held = project->scanSession()->index();
            QCOMPARE(held.error, read.error);
            QCOMPARE(held.header, read.header);
            QCOMPARE(held.directory, read.directory);
            QCOMPARE(held.extract, read.extract);
            QCOMPARE(held.end, read.end);
            QCOMPARE(held.notes_end, read.notes_end);
            QCOMPARE(held.fitted, read.fitted);
            QCOMPARE(held.rows.size(), read.rows.size());
            for (std::size_t i = 0; i < read.rows.size(); ++i) {
                QCOMPARE(held.rows[i].offset, read.rows[i].offset);
                QCOMPARE(held.rows[i].digest, read.rows[i].digest);
                QCOMPARE(held.rows[i].extracted, read.rows[i].extracted);
            }
        };
        project->setIncludeDataOnSave(QStringLiteral("linked"));
        // The first save writes the project in today's form, and so reads its results again.
        project->setTitle(QStringLiteral("In the present form"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        sameAsRead(place);
        if (QTest::currentTestFailed()) return;
        const auto before = project->scanSession()->indexSnapshot();
        project->setTitle(QStringLiteral("Saved"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QCOMPARE(project->scanSession()->indexSnapshot().get() == before.get(), linked);
        sameAsRead(place);
        if (QTest::currentTestFailed()) return;
        const QString copy = root.filePath(QStringLiteral("elsewhere/copy"));
        QVERIFY(QDir().mkpath(root.filePath(QStringLiteral("elsewhere"))));
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(copy), false, false), qPrintable(session.lastError()));
        sameAsRead(copy);
        if (QTest::currentTestFailed()) return;
        QFile results(copy + QStringLiteral("/analysis/results.csv"));
        QVERIFY(results.open(QIODevice::ReadOnly));
        const QByteArray rows = results.readAll();
        results.close();
        QVERIFY(results.open(QIODevice::WriteOnly) && results.write(rows.left(rows.lastIndexOf('\n', -2) + 1)) > 0);
        results.close();
        project->setTitle(QStringLiteral("Changed"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY(!session.save());
        QVERIFY2(session.lastError().startsWith(QStringLiteral("analysis/results.csv changed on disk")),
                 qPrintable(session.lastError()));
    }

    // The first value of the results list `held` that a new read of the project at `place` gives otherwise, or empty.
    static QString differsFromARead(const edi::ScanResultIndex& held, const QString& place) {
        const edi::Project saved = edi::load_project(place.toStdString());
        const edi::ScanResultIndex read = edi::index_scan_results(saved, edi::scan_datasets(saved));
        if (held.error != read.error || held.other_folder != read.other_folder || held.cut_row != read.cut_row)
            return QStringLiteral("error, other folder or cut row");
        if (held.header != read.header || held.extract != read.extract) return QStringLiteral("header");
        if (QFileInfo(QString::fromStdString(held.directory)).fileName() !=
            QFileInfo(QString::fromStdString(read.directory)).fileName())
            return QStringLiteral("directory");
        if (held.end != read.end || held.notes_end != read.notes_end) return QStringLiteral("end");
        if (held.fitted != read.fitted || held.unlisted != read.unlisted || held.skipped != read.skipped)
            return QStringLiteral("counts");
        if (held.rows.size() != read.rows.size()) return QStringLiteral("rows");
        for (std::size_t i = 0; i < read.rows.size(); ++i) {
            const auto &a = held.rows[i], &b = read.rows[i];
            if (a.offset != b.offset || a.digest != b.digest || a.extracted != b.extracted || a.converged != b.converged ||
                a.iterations != b.iterations || a.reduced_chi_square != b.reduced_chi_square ||
                a.termination != b.termination || a.refusal != b.refusal || a.skipped != b.skipped || a.noted != b.noted ||
                a.negative_points != b.negative_points ||
                !std::ranges::equal(a.agreement, b.agreement, [](const auto& x, const auto& y) {
                    return x.experiment == y.experiment && x.rp == y.rp && x.rwp == y.rwp;
                }))
                return QStringLiteral("row %1").arg(i);
        }
        return {};
    }

    static QByteArray bytesOf(const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    static bool writeBytes(const QString& path, const QByteArray& bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    }

    // Another program's change to a results file: its last row `cut` off, its last χ² written anew with the same size
    // (`rewritten`), or a file of the same size put in its place (`replaced`).
    static bool changeResults(const QString& path, const QString& how) {
        QByteArray bytes = bytesOf(path);
        const qsizetype last = bytes.lastIndexOf('\n', -2) + 1, chi = bytes.indexOf(",1,True,", last);
        if (last <= 0 || chi < 0) return false;
        if (how == u"cut") return writeBytes(path, bytes.left(last));
        bytes[chi + 1] = '2';
        if (how == u"rewritten") return writeBytes(path, bytes);
        return how == u"replaced" && writeBytes(path + QStringLiteral(".new"), bytes) && QFile::remove(path) &&
               QFile::rename(path + QStringLiteral(".new"), path);
    }

    // The long-scan fixture at `place` with so many points that its results.csv is over 1 MiB, the size from which a save
    // remembers a file's hash; its data files in `frames`, outside the project, when given. Why not, or empty.
    static QString makeLargeScan(const QString& place, const QString& frames = {}) {
        constexpr int points = 4200;
        const QString fixture = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/report_context/long-scan");
        const QString folder = frames.isEmpty() ? place + QStringLiteral("/scan") : frames;
        if (!QDir().mkpath(place + QStringLiteral("/analysis")) || !QDir().mkpath(place + QStringLiteral("/experiments")) ||
            !QDir().mkpath(folder))
            return QStringLiteral("no folders");
        QByteArray analysis = bytesOf(fixture + QStringLiteral("/analysis/analysis.edi"));
        if (!analysis.contains("data_dir scan\n") || !analysis.contains("template_file point12.dat"))
            return QStringLiteral("another fixture");
        analysis.replace("template_file point12.dat", "template_file point0012.dat");
        if (!frames.isEmpty()) analysis.replace("data_dir scan\n", "data_dir ../" + QFileInfo(frames).fileName().toUtf8() + "\n");
        if (!writeBytes(place + QStringLiteral("/analysis/analysis.edi"), analysis)) return QStringLiteral("no analysis");
        for (const QString& name : {QStringLiteral("/project.edi"), QStringLiteral("/experiments/bank.edi")})
            if (!QFile::copy(fixture + name, place + name)) return name;
        for (const QFileInfo& structure : QDir(fixture + QStringLiteral("/structures")).entryInfoList(QDir::Files))
            if (!QDir().mkpath(place + QStringLiteral("/structures")) ||
                !QFile::copy(structure.filePath(), place + QStringLiteral("/structures/") + structure.fileName()))
                return structure.fileName();
        const QByteArray point = bytesOf(fixture + QStringLiteral("/scan/point12.dat"));
        QByteArray results = bytesOf(fixture + QStringLiteral("/analysis/results.csv"));
        results.truncate(results.indexOf('\n') + 1);
        const QByteArray prefix = frames.isEmpty() ? QByteArray("scan/") : "../" + QFileInfo(frames).fileName().toUtf8() + "/";
        for (int i = 0; i < points; ++i) {
            const QByteArray name = "point" + QByteArray::number(i).rightJustified(4, '0') + ".dat";
            if (!writeBytes(folder + u'/' + QString::fromLatin1(name), point)) return QStringLiteral("no data file");
            results += prefix + name + ",1,True,1,311.75";
            for (int k = 0; k < 6; ++k)
                results += ',' + QByteArray::number(4.0 + k + (i + 1) / 7000.0, 'g', 17) + ',' +
                           QByteArray::number((k + 1) * 1e-3 + (i + 1) / 7e6, 'g', 17);
            results += '\n';
        }
        if (results.size() <= 1 << 20) return QStringLiteral("results.csv is not large");
        return writeBytes(place + QStringLiteral("/analysis/results.csv"), results) ? QString() : QStringLiteral("no results");
    }

    // What the other program's change is refused with, and that the results were read again.
    static QString changedOnDisk() {
        return QStringLiteral("analysis/results.csv changed on disk since edi read it, so the project was not saved.\n"
                              "Its results were read again: check them, then save again.");
    }

    // A results file of more than 1 MiB is saved as it is, in place, to another folder and to a .zip, with the scan's data
    // in the project or linked, and the list edi holds after it is the one a new read gives.
    void aLargeResultsFileIsCarriedByEverySave_data() {
        QTest::addColumn<QString>("way");
        QTest::addColumn<bool>("linked");
        for (const char* way : {"place", "folder", "zip"})
            for (const bool linked : {false, true})
                QTest::addRow("%s-%s", way, linked ? "linked" : "carried") << QString::fromLatin1(way) << linked;
    }
    void aLargeResultsFileIsCarriedByEverySave() {
        QFETCH(QString, way);
        QFETCH(bool, linked);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = root.filePath(QStringLiteral("project"));
        QCOMPARE(makeLargeScan(place, linked ? root.filePath(QStringLiteral("frames")) : QString()), QString());
        const QByteArray results = bytesOf(place + QStringLiteral("/analysis/results.csv"));
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(project->scanSession()->index().fitted, std::size_t{4200});
        project->setIncludeDataOnSave(QStringLiteral("linked"));
        project->setTitle(QStringLiteral("Saved"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const QString target = way == u"place" ? place : root.filePath(way == u"zip" ? QStringLiteral("copy.zip") : QStringLiteral("copy"));
        QVERIFY2(way == u"place" ? session.save() : session.saveProjectAs(QUrl::fromLocalFile(target), false, false),
                 qPrintable(session.lastError()));
        const edi::Project saved = edi::load_project(target.toStdString());
        const QString folder = QString::fromStdString(saved.path.empty() ? saved.scan_data_root : saved.path);
        QVERIFY(bytesOf(folder + QStringLiteral("/analysis/results.csv")) == results);
        QCOMPARE(differsFromARead(project->scanSession()->index(), target), QString());
    }

    // Another program changes a large results file after edi read it and before the save: the save is refused for that
    // reason and writes nothing, the results are read again, and the next save takes them as they are on disk.
    void aLargeResultsFileChangedBeforeASaveRefusesIt_data() {
        QTest::addColumn<QString>("way");
        QTest::addColumn<QString>("change");
        for (const char* way : {"place", "folder", "zip"})
            for (const char* change : {"rewritten", "cut", "replaced"})
                QTest::addRow("%s-%s", way, change) << QString::fromLatin1(way) << QString::fromLatin1(change);
    }
    void aLargeResultsFileChangedBeforeASaveRefusesIt() {
        QFETCH(QString, way);
        QFETCH(QString, change);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = root.filePath(QStringLiteral("project"));
        QCOMPARE(makeLargeScan(place), QString());
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        project->setTitle(QStringLiteral("Changed"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const QString file = place + QStringLiteral("/analysis/results.csv");
        const qint64 size = QFileInfo(file).size();
        QVERIFY(changeResults(file, change));
        QCOMPARE(QFileInfo(file).size() == size, change != u"cut");
        const QByteArray theirs = bytesOf(file), record = bytesOf(place + QStringLiteral("/project.edi"));
        const QString target = way == u"place" ? place : root.filePath(way == u"zip" ? QStringLiteral("copy.zip") : QStringLiteral("copy"));
        const auto save = [&] {
            return way == u"place" ? session.save() : session.saveProjectAs(QUrl::fromLocalFile(target), false, false);
        };
        QVERIFY(!save());
        QCOMPARE(session.lastError(), changedOnDisk());
        QVERIFY(bytesOf(file) == theirs);
        QCOMPARE(bytesOf(place + QStringLiteral("/project.edi")), record);
        if (way != u"place") QVERIFY(!QFileInfo::exists(target));
        QCOMPARE(project->scanSession()->index().fitted, std::size_t{change == u"cut" ? 4199U : 4200U});
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(save(), qPrintable(session.lastError()));
        QCOMPARE(differsFromARead(project->scanSession()->index(), target), QString());
    }

    // The same between the plan of a save, which notes each file, and the swap of the folders: a large file is read once
    // while nothing touched it, and one changed since is read again and named, in the project's folder and in the copy.
    // The change keeps the size and the modification time, so only the time of the change itself tells it.
    void aLargeResultsFileChangedDuringASaveIsNamed_data() {
        QTest::addColumn<bool>("staged");
        QTest::addColumn<QString>("change");
        for (const bool staged : {false, true})
            for (const char* change : {"none", "rewritten", "cut", "replaced"})
                QTest::addRow("%s-%s", staged ? "copy" : "project", change) << staged << QString::fromLatin1(change);
    }
    void aLargeResultsFileChangedDuringASaveIsNamed() {
        QFETCH(bool, staged);
        QFETCH(QString, change);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = root.filePath(QStringLiteral("project")), stage = root.filePath(QStringLiteral("stage"));
        QCOMPARE(makeLargeScan(place), QString());
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QJsonObject frames;
        const QString receipt = project->linkedInputsKey(true, &frames);
        QCOMPARE(project->copyFolderAs(place, stage), QString());
        QCOMPARE(project->carriedBytesDiffer(receipt, stage, {}, true), QString());
        // As the swap does: the project's folder is moved aside before its last look.
        const QString aside = root.filePath(QStringLiteral("aside"));
        QVERIFY(QDir().rename(place, aside));
        const QString file = (staged ? stage : aside) + QStringLiteral("/analysis/results.csv");
        const qint64 size = QFileInfo(file).size();
        const auto written = writeTime(file);
        if (change != u"none") {
            QVERIFY(changeResults(file, change));
            QVERIFY(putWriteTimeBack(file, written));
            QCOMPARE(QFileInfo(file).size() == size, change != u"cut");
        }
        const auto look = [&] {
            return staged ? project->carriedBytesDiffer(receipt, stage, {}, true)
                          : project->changedSincePlanned(receipt, aside, frames);
        };
        const QString refusal = QStringLiteral("analysis/results.csv changed while the project was being saved: save again");
#ifdef __linux__
        // What the process read, as the system counts it: the scan's data files are not read here.
        const auto read = [] {
            const QByteArray counts = bytesOf(QStringLiteral("/proc/self/io"));
            return counts.mid(7, counts.indexOf('\n') - 7).toLongLong();
        };
        const qint64 before = read();
        QCOMPARE(look(), change == u"none" ? QString() : refusal);
        const qint64 taken = read() - before;
        QVERIFY(before > 0);
        QVERIFY2(change == u"none" ? taken < size / 2 : taken >= QFileInfo(file).size(), qPrintable(QString::number(taken)));
#else
        QCOMPARE(look(), change == u"none" ? QString() : refusal);
#endif
    }

    // A large results file rewritten at the same size while a Save as asks about the scan's linked data: what was planned
    // is no longer there, so the answer saves nothing.
    void aLargeResultsFileChangedWhileASaveAsksRefusesIt_data() {
        QTest::addColumn<bool>("archive");
        QTest::addColumn<bool>("rewrite");
        for (const bool archive : {false, true})
            for (const bool rewrite : {false, true})
                QTest::addRow("%s-%s", archive ? "zip" : "folder", rewrite ? "rewritten" : "unchanged") << archive << rewrite;
    }
    void aLargeResultsFileChangedWhileASaveAsksRefusesIt() {
        QFETCH(bool, archive);
        QFETCH(bool, rewrite);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString place = root.filePath(QStringLiteral("project"));
        QCOMPARE(makeLargeScan(place, root.filePath(QStringLiteral("frames"))), QString());
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        project->setIncludeDataOnSave(QStringLiteral("ask"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QSignalSpy asked(&session, &edi_app::Session::saveDataChoiceNeeded);
        const QString copy = root.filePath(archive ? QStringLiteral("copy.zip") : QStringLiteral("copy"));
        QVERIFY(!session.saveProjectAs(QUrl::fromLocalFile(copy), false, false));
        QCOMPARE(asked.size(), 1);
        const QString file = place + QStringLiteral("/analysis/results.csv");
        const qint64 size = QFileInfo(file).size();
        const auto written = writeTime(file);
        if (rewrite) {
            QVERIFY(changeResults(file, QStringLiteral("rewritten")));
            QCOMPARE(QFileInfo(file).size(), size);
            QVERIFY(writeTime(file) != written);
        }
        session.answerSaveData(asked.constFirst().at(0).toInt(), QStringLiteral("linked"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        if (rewrite) {
            // The save is planned again once the answer's own call has ended (ADR-0069), and that plan refuses it.
            QTRY_COMPARE_WITH_TIMEOUT(session.lastError(), changedOnDisk(), 60000);
            QCOMPARE(asked.size(), 1);
            QVERIFY(!QFileInfo::exists(copy));
            return;
        }
        QVERIFY2(QFileInfo::exists(copy), qPrintable(session.lastError()));
        QCOMPARE(differsFromARead(project->scanSession()->index(), copy), QString());
    }

    // A file refused for a quoted question mark or dot, which CIF reads as text, leaves the open project as it was: its
    // blocks, what Undo takes back and the files Save writes.
    void aFileRefusedForAQuotedMarkLeavesNothing_data() {
        QTest::addColumn<bool>("structure");
        QTest::addColumn<QByteArray>("item");
        QTest::addColumn<QByteArray>("given");
        QTest::newRow("number") << true << QByteArray("_cell.length_a") << QByteArray("'?'");
        QTest::newRow("unknown number") << false << QByteArray("_instrument.setup_wavelength") << QByteArray("\n;?\n;");
        QTest::newRow("choice") << false << QByteArray("_background_estimate.method") << QByteArray("'.'");
    }
    void aFileRefusedForAQuotedMarkLeavesNothing() {
        QFETCH(bool, structure);
        QFETCH(QByteArray, item);
        QFETCH(QByteArray, given);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString source = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project");
        const QString place = root.filePath(QStringLiteral("project"));
        std::filesystem::copy(source.toStdString(), place.toStdString(), std::filesystem::copy_options::recursive);

        const QDir blocks(source + (structure ? QStringLiteral("/structures") : QStringLiteral("/experiments")));
        QFile own(blocks.filePath(blocks.entryList({QStringLiteral("*.edi")}).value(0)));
        QVERIFY(own.open(QIODevice::ReadOnly));
        QByteArray text = own.readAll();
        text.replace(text.indexOf("data_"), text.indexOf('\n', text.indexOf("data_")) - text.indexOf("data_"), "data_another");
        const auto at = text.indexOf("\n" + item + " ");
        if (at < 0) {
            text += "\n" + item + " " + given + "\n";
        } else {
            const auto value = at + 1 + item.size();
            text.replace(value, text.indexOf('\n', value) - value, " " + given);
        }
        const QString refused = root.filePath(QStringLiteral("another.edi"));
        QFile file(refused);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(text) == text.size());
        file.close();

        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const QString title = project->title();
        project->setTitle(QStringLiteral("Edited"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        const auto saved = [&place] {
            std::map<std::string, std::string> files;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(place.toStdString())) {
                if (!entry.is_regular_file()) continue;
                std::ifstream in(entry.path(), std::ios::binary);
                std::string line, kept;
                while (std::getline(in, line))
                    if (!line.starts_with("_metadata.last_modified")) kept += line + '\n';
                files[entry.path().lexically_relative(place.toStdString()).string()] = kept;
            }
            return files;
        };
        const auto before = saved();
        QVERIFY2(project->canUndo(), "The edit of the title can be taken back");

        const QUrl url = QUrl::fromLocalFile(refused);
        QVERIFY2(!(structure ? project->loadStructure(url) : project->loadExperiments({url})),
                 "A quoted mark is text and no value of this item");
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QVERIFY2(saved() == before, "A save after the refused file writes what it wrote before");
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QCOMPARE(project->title(), title);
    }

    // Stop, while a save copies a scan's files: nothing is written and the project stays as it was.
    void stopEndsASaveThatCopiesFrames() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString copy = root.filePath(QStringLiteral("copy"));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithFrames(session, root.filePath(QStringLiteral("frames")), root.filePath(QStringLiteral("saved")), false,
                                manyFrames(30)),
                 QString());
        auto* project = session.project();
        project->setIncludeDataOnSave(QStringLiteral("all"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        // As if the window closed for good or Stop was pressed while the first files are copied.
        const auto shown = [&] { return project->showSaveCopy(0, 30); };
        QVERIFY(shown());
        project->cancelDataLoad();
        QVERIFY(!shown());
        QVERIFY(!session.saveProjectAs(QUrl::fromLocalFile(copy), false, false));
        QVERIFY2(session.lastError().contains(QStringLiteral("stopped")), qPrintable(session.lastError()));
        QVERIFY(!QFileInfo::exists(copy));
        QCOMPARE(QDir(root.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size(), 2);
        // The next save is a new one.
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(copy), false, false), qPrintable(session.lastError()));
        QVERIFY(!project->copyingForSave() && project->readingData().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
    }

    // Results set aside belong to the project they were taken from: a copy elsewhere is made without them, and a Save in
    // place keeps those that may be the only ones.
    void saveAsLeavesOutWhatIsSetAside() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString saved = root.filePath(QStringLiteral("saved")), copy = root.filePath(QStringLiteral("copy"));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithFrames(session, root.filePath(QStringLiteral("frames")), saved, false), QString());
        auto* project = session.project();
        const QString aside = QStringLiteral("/analysis/.edi-set-aside/taken-1763000000000-1");
        QVERIFY(QDir().mkpath(saved + aside));
        QFile results(saved + aside + QStringLiteral("/results.csv"));
        QVERIFY(results.open(QIODevice::WriteOnly) && results.write("file_path,x\na,1\n") > 0);
        results.close();
        project->setTitle(QStringLiteral("Saved"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QVERIFY(QFileInfo::exists(results.fileName()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(copy), false, false), qPrintable(session.lastError()));
        QVERIFY(QFileInfo::exists(copy + QStringLiteral("/project.edi")));
        QVERIFY(!QFileInfo::exists(copy + QStringLiteral("/analysis/.edi-set-aside")));
        QVERIFY(QFileInfo::exists(results.fileName()));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        // A link in its place is left out too, so a .zip does not refuse the project for it.
        const QString elsewhere = root.filePath(QStringLiteral("elsewhere")), archive = root.filePath(QStringLiteral("copy.zip"));
        QVERIFY(QDir().mkpath(elsewhere));
        std::error_code none;
        std::filesystem::create_directory_symlink(elsewhere.toStdString(),
                                                  (copy + QStringLiteral("/analysis/.edi-set-aside")).toStdString(), none);
        if (none) QSKIP("this system makes no links for this user");
        QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(archive), false, false), qPrintable(session.lastError()));
        QVERIFY(QFileInfo::exists(archive) && QFileInfo::exists(elsewhere));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
    }

    // A project opened from a .zip, or saved as one, works in a temporary folder that a Save as gives up: what is set
    // aside there goes along, and only a copy is made without it.
    void saveAsFromATemporaryFolderTakesWhatIsSetAside() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString archive = root.filePath(QStringLiteral("saved.zip"));
        const QString kept = QStringLiteral("/analysis/.edi-set-aside/kept-1/results.csv");
        {
            edi_app::Session session(nullptr);
            QCOMPARE(openWithFrames(session, root.filePath(QStringLiteral("frames")), root.filePath(QStringLiteral("saved")), false), QString());
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(archive), true, false), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 60000);
        }
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(archive)), qPrintable(session.lastError()));
        for (const bool first : {true, false}) {
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 60000);
            const edi::Project& open = session.project()->project();
            const QString place = QString::fromStdString(open.path.empty() ? open.scan_data_root : open.path);
            if (first) {
                QVERIFY(QDir().mkpath(QFileInfo(place + kept).path()));
                QFile results(place + kept);
                QVERIFY(results.open(QIODevice::WriteOnly) && results.write("file_path,x\na,1\n") > 0);
            }
            const QString copy = root.filePath(first ? QStringLiteral("copy-1") : QStringLiteral("copy-2"));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(copy), false, true), qPrintable(session.lastError()));
            QVERIFY(QFileInfo::exists(copy + QStringLiteral("/project.edi")) && !QFileInfo::exists(copy + kept));
            QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit(), 60000);
            // First to another .zip, whose folder is temporary too, then to a folder.
            const QString to = root.filePath(first ? QStringLiteral("other.zip") : QStringLiteral("folder"));
            QVERIFY2(session.saveProjectAs(QUrl::fromLocalFile(to), first, false), qPrintable(session.lastError()));
        }
        QFile results(root.filePath(QStringLiteral("folder")) + kept);
        QVERIFY(results.open(QIODevice::ReadOnly));
        QCOMPARE(results.readAll(), QByteArray("file_path,x\na,1\n"));
    }

    // Another program's change to the project's files, or a file beside the project in its .zip, stops a Save until the
    // user answers (edi ADR-0137). A file only touched, edi's own writes and an Undo never ask.
    void aSaveAsksBeforeItGoesOverOtherFiles_data() {
        QTest::addColumn<bool>("archive");
        QTest::newRow("folder") << false;
        QTest::newRow("archive") << true;
    }
    void aSaveAsksBeforeItGoesOverOtherFiles() {
        QFETCH(bool, archive);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString example = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco_simulation/project");
        const auto bytes = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto write = [](const QString& path, const QByteArray& text) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
        };
        QString place = root.filePath(QStringLiteral("lbco"));
        std::filesystem::copy(example.toStdString(), place.toStdString(), std::filesystem::copy_options::recursive);
        const QString changed = archive ? root.filePath(QStringLiteral("lbco.zip")) : place + QStringLiteral("/structures/lbco.edi");
        if (archive) {
            edi::write_project_archive(place.toStdString(), changed.toStdString(), edi::load_project(place.toStdString()));
            place = changed;
        }
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        const auto settled = [project] { return project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QSignalSpy asked(&session, &edi_app::Session::saveOverwriteNeeded);
        QSignalSpy ended(&session, &edi_app::Session::deferredSaveSettled);

        // Touched, saved by edi, saved again after an Undo: no question.
        const QByteArray opened = bytes(changed);
        QVERIFY(QFile::remove(changed) && write(changed, opened));
        project->setTitle(QStringLiteral("First"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        project->setTitle(QStringLiteral("Second"));
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(asked.size(), 0);

        // Another program writes: Cancel leaves its file and the unsaved project as they are.
        const auto other = [&](const QString& title) {
            if (!archive) return write(changed, bytes(changed) + "\n# " + title.toUtf8() + "\n");
            const edi::Project theirs = edi::load_project(changed.toStdString());
            const QString notes = QString::fromStdString(theirs.scan_data_root) + QStringLiteral("/notes.txt");
            if (!write(notes, title.toUtf8())) return false;
            edi::write_project_archive(theirs.scan_data_root, changed.toStdString(), theirs);
            return true;
        };
        project->setTitle(QStringLiteral("Mine"));
        QVERIFY(other(QStringLiteral("theirs")));
        const QByteArray theirs = bytes(changed);
        QVERIFY(!session.save());
        QCOMPARE(session.lastError(), QString());
        QTRY_COMPARE(asked.size(), 1);
        const QString named = archive ? QStringLiteral("lbco.zip") : QStringLiteral("structures/lbco.edi");
        QVERIFY2(asked.at(0).at(1).toString().contains(named), qPrintable(asked.at(0).at(1).toString()));
        session.answerSaveOverwrite(asked.at(0).at(0).toInt(), false);
        QTRY_COMPARE(ended.size(), 1);
        QVERIFY(!ended.at(0).at(0).toBool());
        QCOMPARE(bytes(changed), theirs);
        QVERIFY(project->modified());

        // Overwrite is for the files as they were when it asked: changed again since, the save asks again.
        QVERIFY(!session.save());
        QTRY_COMPARE(asked.size(), 2);
        QVERIFY(other(QStringLiteral("later")));
        const QByteArray later = bytes(changed);
        session.answerSaveOverwrite(asked.at(1).at(0).toInt(), true);
        QTRY_COMPARE(asked.size(), 3);
        QCOMPARE(bytes(changed), later);
        QVERIFY(QDir(trash_.path()).isEmpty());
        session.answerSaveOverwrite(asked.at(2).at(0).toInt(), true);
        QTRY_COMPARE(ended.size(), 2);
        QVERIFY2(ended.at(1).at(0).toBool(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(!project->modified());
        QCOMPARE(edi::load_project(place.toStdString()).metadata.title, std::string("Mine"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QCOMPARE(asked.size(), 3);
        // The file that was found in the archive's place is in the trash, once: edi's own is not.
        const QStringList trashed = QDir(trash_.path()).entryList(QDir::Files);
        QCOMPARE(trashed.size(), archive ? 1 : 0);
        if (archive) QCOMPARE(bytes(trash_.filePath(trashed.first())), later);
    }

    // A file where the project's folder was, or a folder where its archive was: the save says so and ends, without a
    // question whose answer could change nothing. What is there stays.
    void aPlaceOfTheOtherKindEndsTheSave_data() {
        QTest::addColumn<bool>("archive");
        QTest::newRow("folder") << false;
        QTest::newRow("archive") << true;
    }
    void aPlaceOfTheOtherKindEndsTheSave() {
        QFETCH(bool, archive);
        QTemporaryDir root;
        const QString example = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        QString place = root.filePath(QStringLiteral("lbco"));
        std::filesystem::copy(example.toStdString(), place.toStdString(), std::filesystem::copy_options::recursive);
        if (archive) {
            const QString zip = root.filePath(QStringLiteral("lbco.zip"));
            edi::write_project_archive(place.toStdString(), zip.toStdString(), edi::load_project(place.toStdString()));
            place = zip;
        }
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QSignalSpy asked(&session, &edi_app::Session::saveOverwriteNeeded);
        project->setTitle(QStringLiteral("Mine"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const QString inside = place + QStringLiteral("/project.edi");
        if (archive) {
            QVERIFY(QFile::remove(place) && QDir().mkpath(place));
        } else {
            QVERIFY(QDir(place).removeRecursively());
        }
        QFile other(archive ? inside : place);
        QVERIFY(other.open(QIODevice::WriteOnly) && other.write("taken") == 5);
        other.close();

        QVERIFY(!session.save());
        QVERIFY(!session.saveGoesOn());
        QVERIFY2(session.lastError().contains(QFileInfo(place).fileName()), qPrintable(session.lastError()));
        QCoreApplication::processEvents();
        QCOMPARE(asked.size(), 0);
        QVERIFY(project->modified());
        QCOMPARE(QFileInfo(place).isDir(), archive);
        QCOMPARE(QFileInfo(other.fileName()).size(), 5);
    }

    // Two files of one name in two folders, and one file that grew, each list their own datasets.
    void anotherSeriesFileOfTheSameNameIsListedAnew() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString first = root.filePath(QStringLiteral("first/run.h5"));
        const QString second = root.filePath(QStringLiteral("second/run.h5"));
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("first")) && QDir(root.path()).mkpath(QStringLiteral("second")));
        const QString three = QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_3_patterns.h5");
        QVERIFY(QFile::copy(three, first));
        QVERIFY(QFile::copy(QStringLiteral(EDI_SOURCE_DIR "/app/tests/fixtures/series_2_patterns.h5"), second));
        edi_app::Session session(nullptr);
        QCOMPARE(openWithSeries(session, first, false), QString());
        auto* project = session.project();
        QCOMPARE(project->datasets()->rowCount(), 3);
        QCOMPARE(openWithSeries(session, second, false), QString());
        QCOMPARE(project->datasets()->rowCount(), 2);
        QVERIFY(!project->canUndo());  // the second series replaced the first (edi ADR-0149)
        QCOMPARE(openWithSeries(session, first, false), QString());
        QCOMPARE(project->datasets()->rowCount(), 3);
        QCOMPARE(openWithSeries(session, second, false), QString());
        QCOMPARE(project->datasets()->rowCount(), 2);
        QVERIFY(QFile::remove(second) && QFile::copy(three, second));
        QCOMPARE(openWithSeries(session, second, false), QString());
        QCOMPARE(project->datasets()->rowCount(), 3);
    }

    // The supplied Pawley intensities remain held, and the fit requires a free parameter.
    void heldPawleyIntensitiesDoNotStartAFit() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_pbso4-lab_pawley/project"));
        const QDir destination(root.path());
        for (const auto& relative : {"project.edi", "structures/pbso4.edi", "experiments/lab.edi", "analysis/analysis.edi"}) {
            QFile from(source.filePath(QString::fromUtf8(relative)));
            QVERIFY(from.open(QIODevice::ReadOnly));
            QString text = QString::fromUtf8(from.readAll());
            // Every free mark dropped: the cell, profile and background are fixed.
            text.replace(QRegularExpression(QStringLiteral("(?<=[0-9.])\\([0-9]*\\)")), QString());
            if (QString::fromUtf8(relative) == QStringLiteral("experiments/lab.edi")) {
                // The example ships fitted, with intensities of its own: these three take their place.
                const QRegularExpression shipped(
                    QStringLiteral("loop_\n(?:_extracted_intensity\\.\\w+\n)+(?:pbso4 [^\n]*\n?)*"));
                QVERIFY(text.contains(shipped));
                text.remove(shipped);
                text += QStringLiteral("\nloop_\n_extracted_intensity.structure_id\n_extracted_intensity.index_h\n"
                                       "_extracted_intensity.index_k\n_extracted_intensity.index_l\n"
                                       "_extracted_intensity.f_squared\npbso4 1 0 1 100\npbso4 0 1 1 100\n"
                                       "pbso4 1 1 1 100\n");
            }
            const auto target = destination.filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QFile to(target);
            QVERIFY(to.open(QIODevice::WriteOnly));
            to.write(text.toUtf8());
        }
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        auto* project = session->project();
        QVERIFY(project);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 20000);
        const auto held = [project] {
            const auto& rows = project->project().experiments[0]->extracted_intensities;
            if (rows.size() != 3) return false;
            return std::all_of(rows.begin(), rows.end(), [](const auto& row) {
                return !row->f_squared.free.get() && row->f_squared.value.get() == 100.0;
            });
        };
        QVERIFY2(held(), "The three declared Pawley intensities start held at their supplied values");
        auto* fit = project->fit();
        QVERIFY(!fit->available());
        const auto reason = QStringLiteral("Select at least one free parameter");
        QCOMPARE(fit->unavailableReason(), reason);
        QSignalSpy refused(fit, &edi_app::FitViewModel::refused);
        QSignalSpy finished(fit, &edi_app::FitViewModel::finished);
        fit->start();
        QCOMPARE(refused.size(), 1);
        QCOMPARE(refused.constFirst().constFirst().toString(), reason);
        QVERIFY(!fit->running());
        QCOMPARE(finished.size(), 0);
        QVERIFY2(held(), "Refusing a fit with no free parameters leaves every Pawley intensity held");
    }
    // A Le Bail scan shows each dataset with its own extracted intensities, read from results_intensities.csv and
    // counted in results_intensity_counts.csv, on opening and on every choice of a dataset (edi ADR-0114 §6). A
    // damaged record is an unreadable dataset, never a fitted one with the template's or part of its rows.
    void leBailScanShowsEachDatasetsIntensities() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir source(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential"));
        const QDir destination(root.path());
        for (const auto& relative : {"project.edi", "structures/phase.edi", "experiments/bank.edi",
                                     "experiments/scan/01.xy", "experiments/scan/02.xy", "analysis/analysis.edi"}) {
            const auto target = destination.filePath(QString::fromUtf8(relative));
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QVERIFY(QFile::copy(source.filePath(QString::fromUtf8(relative)), target));
        }
        QFile structure(destination.filePath("structures/phase.edi"));
        QVERIFY(structure.setPermissions(structure.permissions() | QFileDevice::WriteOwner));
        QVERIFY(structure.open(QIODevice::Append));
        structure.write("_structure.calc_method le_bail\n");
        structure.close();
        // The template's own row, which a fitted point never shows.
        QFile bank(destination.filePath("experiments/bank.edi"));
        QVERIFY(bank.setPermissions(bank.permissions() | QFileDevice::WriteOwner));
        QVERIFY(bank.open(QIODevice::Append));
        bank.write("\nloop_\n_extracted_intensity.structure_id\n_extracted_intensity.index_h\n"
                   "_extracted_intensity.index_k\n_extracted_intensity.index_l\n_extracted_intensity.f_squared\n"
                   "phase 2 0 0 7\n");
        bank.close();
        QFile rows(destination.filePath("analysis/results.csv"));
        QVERIFY(rows.open(QIODevice::WriteOnly));
        rows.write("file_path,fit_result.reduced_chi_square,fit_result.success,fit_result.iterations,bank.background.base.coef,bank.background.base.coef.uncertainty,bank.background.ramp.coef,bank.background.ramp.coef.uncertainty,bank.background.curve.coef,bank.background.curve.coef.uncertainty,fit_result.descent,fit_result.chi_square_tolerance,fit_result.max_iterations,fit_result.termination\n"
                   "experiments/scan/01.xy,0.12,True,6,4.98151,0.00013,2.00,0.56,3.00,0.68,fast,0.000001,80,chi_converged\n"
                   "experiments/scan/02.xy,0.016,True,6,5.300,0.065,0.800,0.096,1.70,0.14,fast,0.000001,80,chi_converged\n");
        rows.close();
        const auto write = [&destination](const char* name, const QByteArray& text) {
            QFile file(destination.filePath(QString::fromUtf8(name)));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(text), text.size());
        };
        const QByteArray intact = "point,experiment,structure,h,k,l,f_squared,f_squared_su\n"
                                  "experiments/scan/01.xy,bank,phase,1,0,0,100,\n"
                                  "experiments/scan/01.xy,bank,phase,1,1,0,50,\n"
                                  "experiments/scan/02.xy,bank,phase,1,0,0,200,\n";
        const QByteArray counted = "point,experiment,structure,rows\n"
                                   "experiments/scan/01.xy,bank,phase,2\n"
                                   "experiments/scan/02.xy,bank,phase,1\n";
        write("analysis/results_intensities.csv", intact);
        write("analysis/results_intensity_counts.csv", counted);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
        auto* project = session->project();
        QVERIFY(project);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 10000);
        const auto held = [project] {
            QStringList out;
            for (const auto& row : project->project().experiments[0]->extracted_intensities) {
                out.append(QStringLiteral("%1 %2 %3 %4")
                               .arg(row->index_h.get())
                               .arg(row->index_k.get())
                               .arg(row->index_l.get())
                               .arg(row->f_squared.value.get()));
            }
            return out.join(QStringLiteral(", "));
        };
        const QString first = QStringLiteral("1 0 0 100, 1 1 0 50");
        const QString second = QStringLiteral("1 0 0 200");
        QVERIFY2(project->currentExperimentIndex() >= 0, "the scan opens on a dataset");
        QCOMPARE(held(), project->currentExperimentIndex() == 0 ? first : second);
        for (const int index : {1, 0, 1}) {
            project->setCurrentExperimentIndex(index);
            QTRY_COMPARE_WITH_TIMEOUT(held(), index == 0 ? first : second, 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 10000);
        }
        // Each damaged record of dataset 0, chosen after dataset 1: crysta's resume refuses the same files.
        const QByteArray cut = "point,experiment,structure,h,k,l,f_squared,f_squared_su\n"
                               "experiments/scan/01.xy,bank,phase,1,0,0,100,\n"
                               "experiments/scan/02.xy,bank,phase,1,0,0,200,\n";
        struct Damage {
            QByteArray intensities, counts;
            QString reason;
        };
        const QList<Damage> damages = {
            {cut, counted, QStringLiteral("has 1 of its 2 extracted intensities")},
            {intact, "point,experiment,structure,rows\nexperiments/scan/02.xy,bank,phase,1\n",
             QStringLiteral("holds no count of its extracted intensities for structure 'phase' in experiment 'bank'")},
            {intact + "experiments/scan/01.xy,bank,phase,1,0,0,100,\n",
             "point,experiment,structure,rows\nexperiments/scan/01.xy,bank,phase,3\nexperiments/scan/02.xy,bank,phase,1\n",
             QStringLiteral("records (1 0 0) twice")},
            {intact + "experiments/scan/01.xy,other,phase,2,0,0,9,\n", counted,
             QStringLiteral("naming experiment 'other'")},
            {intact, QByteArray(), QStringLiteral("results_intensity_counts.csv, which counts its extracted intensities, is missing")},
        };
        for (const Damage& damage : damages) {
            write("analysis/results_intensities.csv", damage.intensities);
            if (damage.counts.isEmpty()) {
                QVERIFY(QFile::remove(destination.filePath("analysis/results_intensity_counts.csv")));
            } else {
                write("analysis/results_intensity_counts.csv", damage.counts);
            }
            project->setCurrentExperimentIndex(0);
            QTRY_VERIFY2_WITH_TIMEOUT(project->lastError().contains(damage.reason), qPrintable(project->lastError()), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 10000);
            QCOMPARE(held(), second);  // dataset 1's rows stay: none of dataset 0's are shown
            write("analysis/results_intensities.csv", intact);
            write("analysis/results_intensity_counts.csv", counted);
            project->setCurrentExperimentIndex(1);
            QTRY_COMPARE_WITH_TIMEOUT(held(), second, 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 10000);
        }
        // A point whose structure has no orbit in range records the group with no rows: it shows none, not the
        // template's.
        write("analysis/results_intensities.csv", "point,experiment,structure,h,k,l,f_squared,f_squared_su\n"
                                                  "experiments/scan/02.xy,bank,phase,1,0,0,200,\n");
        write("analysis/results_intensity_counts.csv", "point,experiment,structure,rows\n"
                                                       "experiments/scan/01.xy,bank,phase,0\n"
                                                       "experiments/scan/02.xy,bank,phase,1\n");
        project->setCurrentExperimentIndex(0);
        QTRY_COMPARE_WITH_TIMEOUT(held(), QString(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating(), 10000);
    }
    // A target read from a file may hold what the editor refuses (the fit's reserved prefix, a comma); Duplicate still
    // gives the copy a target the editor accepts.
    void duplicateGivesALoadedRuleAnAcceptedTarget() {
        for (const QByteArray& loaded : {QByteArrayLiteral("fit_result.user_reading"), QByteArrayLiteral("user,reading")}) {
            QQmlApplicationEngine engine;
            edi_app::configure_engine(engine);
            auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
            QVERIFY(session);
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const QDir source(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_scan-3f/project"));
            QDirIterator files(source.path(), QDir::Files, QDirIterator::Subdirectories);
            while (files.hasNext()) {
                const QString path = files.next();
                const QString target = QDir(root.path()).filePath(source.relativeFilePath(path));
                QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
                QFile input(path);
                QVERIFY(input.open(QIODevice::ReadOnly));
                QByteArray text = input.readAll();
                if (path.endsWith("analysis/analysis.edi"))
                    text.replace("temperature diffrn.ambient_temperature ", "temperature " + loaded + " ");
                QFile output(target);
                QVERIFY(output.open(QIODevice::WriteOnly));
                QCOMPARE(output.write(text), text.size());
            }
            QVERIFY2(session->openProject(QUrl::fromLocalFile(root.path())), qPrintable(session->lastError()));
            auto* rules = session->project()->analysis()->sequentialExtract();
            QTRY_COMPARE_WITH_TIMEOUT(rules->count(), 1, 10000);
            QCOMPARE(rules->text(0, "target"), QString::fromUtf8(loaded));
            rules->duplicate(0);
            QTRY_COMPARE_WITH_TIMEOUT(rules->count(), 2, 10000);
            const std::string copied = rules->text(1, "target").toStdString();
            QVERIFY2(!copied.empty() && copied != loaded.toStdString(), copied.c_str());
            // The editor accepts the copy's target as the copy's own (written again through the model, which checks it
            // against every other rule).
            QVERIFY2(rules->setText(1, "target", QString::fromStdString(copied)), copied.c_str());
        }
    }

    // The WISH example links its scan's files from the online collection: before any of them is downloaded the project
    // opens, its Evolution lists the planned parameters, and nothing refuses (the column list waits for the files).
    void linkedScanOpensBeforeItsFilesAreDownloaded() {
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QDir example(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project"));
        const QDir source(root.filePath(QStringLiteral("project")));
        for (const QString& relative : {QStringLiteral("project.edi"), QStringLiteral("analysis/analysis.edi"),
                                        QStringLiteral("structures/y2cugamn4o12_137_513.edi"),
                                        QStringLiteral("experiments/wish.edi")}) {
            QVERIFY(QDir().mkpath(QFileInfo(source.filePath(relative)).absolutePath()));
            QVERIFY(QFile::copy(example.filePath(relative), source.filePath(relative)));
        }
        edi_app::Session session(nullptr);
        // The download's listing never answers here, as on a machine that has not fetched it yet.
        connect(&session, &edi_app::Session::projectChanged, &session, [&] {
            auto* project = session.project();
            if (!project || project->path() != source.path()) return;
            project->setScanListFetcher([](const QString&, const auto&) {});
        });
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
        edi_app::ProjectViewModel* project = session.project();
        QVERIFY(project != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
        QCOMPARE(session.lastError(), QString());
        auto* evolution = project->evolution();
        evolution->setPerExperiment(true);
        evolution->setPerExperiment(false);
        QVERIFY(evolution->parameters()->rowCount() > 0);
    }

    // The first fit of a linked scan reads its files as they download, the next one once all are here: both must
    // read them from one folder, which the results rows name, and a shown point keeps its tied cell lengths.
    void savedRowsOfAnOlderViewFolderStillRead_data() {
        QTest::addColumn<QString>("example");
        QTest::addColumn<QString>("experiment");
        QTest::addColumn<QStringList>("structures");
        QTest::addColumn<QStringList>("points");
        QTest::addColumn<QString>("form");
        const QStringList y2{QStringLiteral("y2cugamn4o12_137_513")};
        const QStringList y2Points{QStringLiteral("45350"), QStringLiteral("45351"), QStringLiteral("45352")};
        const QStringList latp{QStringLiteral("latp"), QStringLiteral("alpo4_c2221"), QStringLiteral("alpo4_p63mc")};
        const QStringList latpPoints{QStringLiteral("latp_310.dat"), QStringLiteral("latp_311.dat"),
                                     QStringLiteral("latp_312.dat")};
        const QString wish = QStringLiteral("pd-neut-tof_y2cugamn4o12-wish_scan-32p");
        const QString bm01 = QStringLiteral("pd-xray-cwl_latp-bm01_scan");
        QTest::newRow("joint, a folder per process") << wish << QStringLiteral("wish") << y2 << y2Points
                                                     << QStringLiteral("31337/%1");
        QTest::newRow("joint, as saved") << wish << QStringLiteral("wish") << y2 << y2Points << QStringLiteral("%1");
        QTest::newRow("joint, read on demand") << wish << QStringLiteral("wish") << y2 << y2Points
                                               << QStringLiteral("%1.demand");
        QTest::newRow("joint, a new cache") << wish << QStringLiteral("wish") << y2 << y2Points << QString();
        QTest::newRow("single, a folder per process") << bm01 << QStringLiteral("bm01") << latp << latpPoints
                                                      << QStringLiteral("31337/%1");
        QTest::newRow("single, read on demand") << bm01 << QStringLiteral("bm01") << latp << latpPoints
                                                << QStringLiteral("%1.demand");
        QTest::newRow("single, a new cache") << bm01 << QStringLiteral("bm01") << latp << latpPoints << QString();
    }

    // Rows saved while a linked scan's folder had another name (a folder per process, `.demand` while its files were
    // downloading) or lay in another cache still name its files: a shown point has its fitted values and the scan fits
    // again. From a new cache the files are read on demand, the first point checked from its saved row.
    void savedRowsOfAnOlderViewFolderStillRead() {
        QFETCH(QString, example);
        QFETCH(QString, experiment);
        QFETCH(QStringList, structures);
        QFETCH(QStringList, points);
        QFETCH(QString, form);
        QTemporaryDir cache;
        QTemporaryDir cache2;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && cache2.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QDir from(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/") + example);
        const auto bytes = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto sha256 = [](const QByteArray& data) {
            return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
        };
        const auto listing = std::make_shared<edi_app::ScanFiles>();
        std::map<QString, QByteArray> files;
        QByteArray encodedList;
        qint64 total = 0;
        QStringList names = QDir(from.filePath(QStringLiteral("scan"))).entryList(QDir::Files, QDir::Name);
        names.removeIf([&points](const QString& name) {
            return !points.contains(name) && !points.contains(name.section('-', 0, 0));
        });
        for (const QString& name : names) {
            const QByteArray content = bytes(from.filePath(QStringLiteral("scan/") + name));
            QVERIFY(!content.isEmpty());
            const QByteArray digest = sha256(content);
            files[name] = content;
            listing->members.push_back({name.toStdString(), digest.toStdString(), content.size()});
            encodedList += name.toUtf8() + '\t' + digest + '\n';
            total += content.size();
        }
        QVERIFY(names.size() >= points.size());
        const QByteArray listDigest = sha256(encodedList);

        const QDir source(root.filePath(QStringLiteral("project")));
        const auto write = [&source](const QString& relative, const QByteArray& content) {
            const QString path = source.filePath(relative);
            QFile out(path);
            return !content.isEmpty() && QDir().mkpath(QFileInfo(path).absolutePath()) &&
                   out.open(QIODevice::WriteOnly) && out.write(content) == content.size();
        };
        QStringList relatives{QStringLiteral("project.edi"), QStringLiteral("analysis/analysis.edi")};
        for (const QString& structure : structures) relatives << QStringLiteral("structures/") + structure + ".edi";
        for (const QString& relative : relatives)
            QVERIFY(write(relative, bytes(from.filePath(QStringLiteral("project/") + relative))));
        const QString experimentFile = QStringLiteral("experiments/") + experiment + ".edi";
        QByteArray model = bytes(from.filePath(QStringLiteral("project/") + experimentFile));
        const auto replaceField = [&model](const QByteArray& field, const QByteArray& value) {
            const qsizetype start = model.indexOf('\n' + field + ' ') + field.size() + 2;
            model.replace(start, model.indexOf('\n', start) - start, value);
        };
        replaceField("_data_source.digest", listDigest);
        replaceField("_data_source.bytes", QByteArray::number(total));
        replaceField("_data_source.file_count", QByteArray::number(names.size()));
        QVERIFY(write(experimentFile, model));

        edi_app::Session session(nullptr);
        connect(&session, &edi_app::Session::projectChanged, &session, [&] {
            auto* project = session.project();
            if (!project || project->path() != source.path()) return;
            project->setScanListFetcher([listing](const QString&, const auto& done) { done(listing, {}); });
            project->setScanMemberFetcher([&files](const QString&, const QString& name, const QString&,
                                                   const auto& done) {
                const auto found = files.find(name);
                if (found == files.end()) done({}, QStringLiteral("no such file"), false);
                else done(found->second, {}, false);
            });
        });
        const auto ready = [&session] {
            return QTest::qWaitFor([&session] {
                return session.project()->readyForEdit() && !session.project()->calculating();
            }, 60000);
        };
        const auto runFit = [&]() -> QString {
            auto* fit = session.project()->fit();
            fit->start();
            if (!QTest::qWaitFor([fit] { return fit->running() || fit->scanning(); }, 60000))
                return QStringLiteral("no start: %1, %2").arg(fit->status(), fit->unavailableReason());
            if (!QTest::qWaitFor([&session, fit] {
                    return !fit->running() && !fit->scanning() && session.project()->readyForEdit() &&
                           !session.project()->calculating();
                }, 900000))
                return QStringLiteral("no end: %1").arg(fit->status());
            return fit->outcome() == QStringLiteral("success") ? QString() : fit->outcome();
        };
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
        QVERIFY(ready());
        QCOMPARE(runFit(), QString());
        session.setNextSaveData(QStringLiteral("linked"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QVERIFY(ready());
        session.closeProject();

        // The rows as the earlier writer left them: the same files under the older folder name.
        const QString now = QStringLiteral("/views/") + QString::fromLatin1(listDigest) + '/';
        const QString before = QStringLiteral("/views/") + form.arg(QString::fromLatin1(listDigest)) + '/';
        int rewritten = form.isEmpty() ? 1 : 0;
        if (form.isEmpty()) edi::online::set_cache_root(cache2.path().toStdString());
        for (const QFileInfo& csv : QDir(source.filePath(QStringLiteral("analysis"))).entryInfoList({"*.csv"})) {
            QString text = QString::fromUtf8(bytes(csv.filePath()));
            if (form.isEmpty() || !text.contains(now)) continue;
            text.replace(now, before);
            QFile out(csv.filePath());
            QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
            out.write(text.toUtf8());
            ++rewritten;
        }
        QVERIFY2(rewritten > 0, "the saved rows name the view folder");

        QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
        QVERIFY(ready());
        auto* project = session.project();
        // The app's session prepares the scan as it opens, from the collections the test has not; here the scan's
        // files come from the test's own fetchers.
        project->downloadCollectionData();
        // A series lists its points; a scan of one experiment lists its datasets as the experiments.
        const auto datasets = [&project] {
            return project->seriesPointCount() > 0 ? project->seriesPointCount() : project->experiments()->rowCount();
        };
        QTRY_VERIFY_WITH_TIMEOUT(datasets() == points.size() && project->readyForEdit() && !project->calculating(),
                                 120000);
        const auto a_of = [&structures](const edi::Project& shown) {
            for (const auto& structure : shown.structures)
                if (structure->name.value() == structures.front().toStdString())
                    return structure->cell.length_a.value.get();
            return std::numeric_limits<double>::quiet_NaN();
        };
        const auto fitted_a = [&project, &a_of] { return a_of(project->project()); };
        // The shown point's value is its row's, not the template's.
        QFile results(source.filePath(QStringLiteral("analysis/results.csv")));
        QVERIFY(results.open(QIODevice::ReadOnly));
        const QStringList header = QString::fromUtf8(results.readLine()).trimmed().split(',');
        QList<QStringList> rows;
        while (!results.atEnd()) rows << QString::fromUtf8(results.readLine()).trimmed().split(',');
        const qsizetype column = header.indexOf(structures.front() + QStringLiteral(".cell.length_a"));
        QVERIFY2(column >= 0, "the scan fits the cell");
        const auto pointOf = [&points](const QString& cell) {
            for (int at = 0; at < points.size(); ++at)
                if (cell.contains(points.at(at))) return at;
            return -1;
        };
        int shown = -1;
        double saved = 0.0;
        for (const QStringList& row : rows) {
            const int at = pointOf(row.front());
            QVERIFY(project->scanTemplate() != nullptr);
            const double template_a = a_of(*project->scanTemplate());
            if (at >= 0 && std::abs(row.at(column).toDouble() - template_a) > 1e-6) {
                shown = at;
                saved = row.at(column).toDouble();
                break;
            }
        }
        QVERIFY2(shown >= 0, "a point fitted away from the template");
        // The datasets follow the scan's order, which may run backwards.
        int index = -1;
        for (int at = 0; at < datasets() && index < 0; ++at) {
            project->setCurrentExperimentIndex(at);
            QVERIFY(ready());
            const double a = fitted_a();
            qInfo("dataset %d: a=%.9f, saved %.9f", at, a, saved);
            if (std::abs(a - saved) < 1e-9) index = at;
        }
        QVERIFY2(index >= 0, qPrintable(QStringLiteral("no shown point has its saved a %1").arg(saved, 0, 'f', 6)));
        QCOMPARE(runFit(), QString());
    }

    // The patterns of a linked HDF5 series, whose last one lies in a block of its own that the server never sends, or that
    // it offers only as the whole file and then never sends. The project closes and the app quits within seconds, and no
    // folder is left. Cancel ends the save as soon, and the project reads on: the next save has every pattern, also when
    // the server answers the cancelled request with an outage at the last moment.
    void aPatternSaveWaitsForNoSilentServer_data() {
        QTest::addColumn<QString>("way");
        QTest::addColumn<bool>("whole");
        for (const char* way : {"close", "quit", "cancel"}) {
            QTest::addRow("%s, a block", way) << QString::fromLatin1(way) << false;
            QTest::addRow("%s, the whole file", way) << QString::fromLatin1(way) << true;
        }
        QTest::newRow("cancel, an outage for a block") << QStringLiteral("outage") << false;
        QTest::newRow("cancel, an outage for the whole file") << QStringLiteral("outage") << true;
    }
    void aPatternSaveWaitsForNoSilentServer() {
        QFETCH(QString, way);
        QFETCH(bool, whole);
        if (const auto wrong = inItsOwnProcess()) {
            QVERIFY2(wrong->isEmpty(), qPrintable(*wrong));
            return;
        }
        QTemporaryDir root;
        QVERIFY(root.isValid());
        edi::online::set_cache_root(root.filePath(QStringLiteral("cache")).toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });

        // The committed series of three patterns, moved so that the third begins the file's third block.
        const QString committed = QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5");
        QFile file(committed);
        QVERIFY(file.open(QIODevice::ReadOnly));
        std::string bytes = file.readAll().toStdString();
        const auto number = [](std::uint64_t value) {
            std::string text;
            for (int i = 0; i < 8; ++i) text += static_cast<char>(value >> (8 * i) & 0xff);
            return text;
        };
        constexpr std::size_t kPatterns = 8224;  // where they are in the file
        constexpr std::size_t kPattern = std::size_t{4} * 8;
        constexpr std::size_t kFileEnd = 40;  // the superblock's field
        constexpr auto kLastBlock = static_cast<std::size_t>(2 * edi::online::block_size);
        const std::string three = bytes.substr(kPatterns, 3 * kPattern);
        const std::size_t address = bytes.find(number(kPatterns));
        QVERIFY(address != std::string::npos);
        bytes.replace(address, 8, number(kLastBlock - 2 * kPattern));
        bytes.replace(kFileEnd, 8, number(kLastBlock + kPattern));
        bytes.resize(kLastBlock - 2 * kPattern);
        bytes += three;

        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        bool silent = true;
        int held = 0;
        QPointer<QTcpSocket> asking;  // the one held last
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket* const socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                const auto range = QRegularExpression(QStringLiteral("bytes=(\\d+)-(\\d+)")).match(QString::fromLatin1(socket->readAll()));
                const std::size_t first = range.hasMatch() ? range.captured(1).toULongLong() : 0;
                const std::size_t count = range.hasMatch() ? range.captured(2).toULongLong() - first + 1 : bytes.size();
                const bool last = first == kLastBlock;
                if (silent && (whole ? !range.hasMatch() : last)) {
                    ++held;
                    asking = socket;
                    return;
                }
                const bool part = range.hasMatch() && !(whole && last);
                const std::string body = part ? bytes.substr(first, count) : bytes;
                socket->write(part ? QByteArray("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes ") + QByteArray::number(qulonglong(first)) + '-' +
                                         QByteArray::number(qulonglong(first + count - 1)) + '/' + QByteArray::number(qulonglong(bytes.size())) + "\r\n"
                                   : QByteArray("HTTP/1.1 200 OK\r\n"));
                socket->write("Content-Length: " + QByteArray::number(qulonglong(body.size())) + "\r\n\r\n");
                socket->write(body.data(), static_cast<qint64>(body.size()));
            });
        });

        const QString path = root.filePath(QStringLiteral("project"));
        {
            edi::Project project = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential");
            edi::BraggPdExperiment& experiment = project.experiment();
            const std::string table = edi::online::block_table_text(edi::online::block_table_of(bytes));
            experiment.data_file = "series.h5";
            experiment.data_path.clear();
            experiment.data_url = "http://127.0.0.1:" + std::to_string(server.serverPort()) + "/series.h5";
            experiment.data_digest = edi::online::sha256_hex(bytes);
            experiment.data_bytes = bytes.size();
            experiment.data_blocks = table;
            experiment.data_blocks_digest = edi::online::sha256_hex(table);
            experiment.data_member = edi::nexus::layout(committed.toStdString()).signal;
            project.sequential_fit.file_pattern = "*";
            edi::save_project(project, path.toStdString());
        }
        auto session = std::make_unique<edi_app::Session>(nullptr);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(path)), qPrintable(session->lastError()));
        auto* project = session->project();
        project->downloadCollectionData();
        QTRY_VERIFY2_WITH_TIMEOUT(project->experiments()->rowCount() == 3 && project->readyForEdit() && !project->calculating(),
                                  qPrintable(project->lastError()), 30000);
        QCOMPARE(held, 0);
        auto* writer = project->patternExport();
        QSignalSpy saved(writer, &edi_app::PatternExport::saved);
        QSignalSpy failed(writer, &edi_app::PatternExport::failed);
        const QDir place(root.filePath(QStringLiteral("saved")));
        QVERIFY(place.mkpath(QStringLiteral(".")));
        const auto made = [&place] { return place.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot); };
        writer->saveAll(QUrl::fromLocalFile(place.path()));
        QTRY_VERIFY2_WITH_TIMEOUT(writer->done() == 2 && held == 1,
                                  qPrintable(QStringLiteral("%1 done, %2 held: %3").arg(writer->done()).arg(held).arg(project->lastError())), 30000);
        if (way == QLatin1String("close") || way == QLatin1String("quit")) {
            const qint64 took = leave(session, way == QLatin1String("quit"));
            QVERIFY2(took < 5000, qPrintable(QStringLiteral("%1 ms").arg(took)));
            QVERIFY2(made().isEmpty(), qPrintable(made().join(u',')));
            return;
        }
        QVERIFY(writer->cancel());
        if (way == QLatin1String("outage")) {
            QVERIFY(asking);
            asking->write("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\n\r\n");
            asking->flush();
        }
        QTRY_VERIFY_WITH_TIMEOUT(!writer->saving(), 5000);
        QVERIFY2(made().isEmpty(), qPrintable(made().join(u',')));
        QCOMPARE(saved.count() + failed.count(), 0);
        silent = false;
        writer->saveAll(QUrl::fromLocalFile(place.path()));
        QTRY_COMPARE_WITH_TIMEOUT(saved.count() + failed.count(), 1, 30000);
        QVERIFY2(failed.isEmpty(), qPrintable(failed.value(0).value(0).toString()));
        QCOMPARE(QDir(place.filePath(made().value(0))).entryList(QDir::Files).size(), 3);
    }

    // A scan linked online whose files are still downloading when a Save as with Copy data begins: the save fetches
    // the rest and checks each against the file list the project saved, so unchanged files are copied and the copy opens
    // without the cache, and a file whose bytes differ from that list is not saved.
    // The same scan's patterns saved while its last file downloads. A server that never answers holds up no close and no
    // quit: before, during and after that last read, asked for by the save itself or by the read ahead, they end within
    // seconds and leave a folder with every pattern or none, the whole one once it takes its name. A file that is refused
    // is told beside the others' patterns. Nor does a chart that reads the scan's files hold up either.
    void onlineScanCopiedWhileItsFilesDownload_data() {
        QTest::addColumn<bool>("differs");
        QTest::addColumn<bool>("fitted");
        QTest::addColumn<QString>("patterns");
        QTest::newRow("unchanged") << false << false << QString();
        QTest::newRow("differs from the list") << true << false << QString();
        QTest::newRow("fitted before the save") << false << true << QString();
        QTest::newRow("patterns, one refused") << true << false << QStringLiteral("refused");
        for (const char* way : {"close", "quit"})
            for (const char* moment : {"before the last read", "during the last read", "during the read ahead", "after the last read",
                                       "as the folder is named"})
                QTest::addRow("patterns, %s %s", way, moment)
                    << false << false << QStringLiteral("%1 %2").arg(QLatin1String(way), QLatin1String(moment));
        for (const char* way : {"close", "quit"}) QTest::addRow("chart, %s while it reads", way) << false << false << QStringLiteral("%1 chart").arg(QLatin1String(way));
    }
    void onlineScanCopiedWhileItsFilesDownload() {
        QFETCH(bool, differs);
        QFETCH(bool, fitted);
        QFETCH(QString, patterns);
        const bool leaves = !patterns.isEmpty() && patterns != QLatin1String("refused");
        const bool chart = patterns.endsWith(QLatin1String("chart"));  // only the newest file comes, and a chart wants them all
        if (const auto wrong = leaves ? inItsOwnProcess() : std::nullopt) {
            QVERIFY2(wrong->isEmpty(), qPrintable(*wrong));
            return;
        }
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QDir from(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_latp-bm01_scan"));
        const QStringList points{QStringLiteral("latp_310.dat"), QStringLiteral("latp_311.dat"),
                                 QStringLiteral("latp_312.dat")};
        const auto bytes = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto sha256 = [](const QByteArray& data) {
            return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
        };
        const auto listing = std::make_shared<edi_app::ScanFiles>();
        std::map<QString, QByteArray> files;
        QByteArray encodedList;
        qint64 total = 0;
        for (const QString& name : points) {
            const QByteArray content = bytes(from.filePath(QStringLiteral("scan/") + name));
            QVERIFY(!content.isEmpty());
            const QByteArray digest = sha256(content);
            files[name] = content;
            listing->members.push_back({name.toStdString(), digest.toStdString(), content.size()});
            encodedList += name.toUtf8() + '\t' + digest + '\n';
            total += content.size();
        }
        const QByteArray listDigest = sha256(encodedList);
        const QDir source(root.filePath(QStringLiteral("project")));
        const auto write = [&source](const QString& relative, const QByteArray& content) {
            const QString path = source.filePath(relative);
            QFile out(path);
            return !content.isEmpty() && QDir().mkpath(QFileInfo(path).absolutePath()) &&
                   out.open(QIODevice::WriteOnly) && out.write(content) == content.size();
        };
        for (const QString& relative :
             {QStringLiteral("project.edi"), QStringLiteral("analysis/analysis.edi"), QStringLiteral("structures/latp.edi"),
              QStringLiteral("structures/alpo4_c2221.edi"), QStringLiteral("structures/alpo4_p63mc.edi")})
            QVERIFY(write(relative, bytes(from.filePath(QStringLiteral("project/") + relative))));
        QByteArray model = bytes(from.filePath(QStringLiteral("project/experiments/bm01.edi")));
        const auto replaceField = [&model](const QByteArray& field, const QByteArray& value) {
            const qsizetype start = model.indexOf('\n' + field + ' ') + field.size() + 2;
            model.replace(start, model.indexOf('\n', start) - start, value);
        };
        replaceField("_data_source.digest", listDigest);
        replaceField("_data_source.bytes", QByteArray::number(total));
        replaceField("_data_source.file_count", QByteArray::number(points.size()));
        QVERIFY(write(QStringLiteral("experiments/bm01.edi"), model));

        // The scan fetches its files newest first. The oldest one's request waits unanswered until the save has
        // begun, as a slow download would; in the second row it then brings other bytes than the list names.
        const QString& late = points.front();
        QStringList served;
        std::vector<std::function<void()>> waiting;
        bool holding = !fitted;
        bool writing = false;  // the patterns are being saved
        auto owned = std::make_unique<edi_app::Session>(nullptr);
        edi_app::Session& session = *owned;
        connect(&session, &edi_app::Session::projectChanged, &session, [&] {
            auto* project = session.project();
            if (!project || project->path() != source.path()) return;
            project->setScanListFetcher([listing](const QString&, const auto& done) { done(listing, {}); });
            project->setScanMemberFetcher([&](const QString&, const QString& name, const QString&, const auto& done) {
                const auto found = files.find(name);
                if (found == files.end()) return done({}, QStringLiteral("no such file"), false);
                // The last file is not to be had until its patterns are read, so the save is the one that asks for it.
                if (!patterns.isEmpty() && !chart && !patterns.endsWith(QLatin1String("read ahead")) && name == late && !writing) return done({}, QStringLiteral("not yet"), true);
                QByteArray content = found->second;
                if (differs && name == late) content.replace(content.indexOf('1'), 1, "2");
                const auto answer = [&served, name, content, done] {
                    served << name;
                    done(content, {}, false);
                };
                if (holding && (chart ? name != points.back() : name == late)) waiting.emplace_back(answer);
                else answer();
            });
        });
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
        auto* project = session.project();
        // As the app's session does when a scan opens: its files are read as they are needed, the shown one first.
        project->downloadCollectionData();
        QTRY_VERIFY_WITH_TIMEOUT(project->experiments()->rowCount() == points.size() && !served.isEmpty() &&
                                     project->readyForEdit() && !project->calculating(),
                                 60000);
        QVERIFY2(fitted || !served.contains(late), qPrintable(served.join(u',')));
        const int rows = fitted ? static_cast<int>(points.size()) : 0;
        if (fitted) {
            QTRY_VERIFY_WITH_TIMEOUT(project->fit()->available(), 60000);
            project->fit()->start();
            QTRY_VERIFY_WITH_TIMEOUT(!project->fit()->running() && project->fit()->scanFitted() == rows, 200000);
        }
        if (chart) {
            const int view = 0;
            auto* rowsRead = project->scanViews();
            rowsRead->setWanted(true);
            rowsRead->setShown(&view, true);
            rowsRead->request(&view, {0, 1, 2});
            // One file's request is out, and the chart's reader waits for that file or asks for the other.
            QTRY_VERIFY_WITH_TIMEOUT(!waiting.empty() && rowsRead->pending() > 0 && !project->calculating(), 60000);
            QTest::qWait(500);
            QVERIFY(rowsRead->pending() > 0 && QThreadPool::globalInstance()->activeThreadCount() > 0);
            const qint64 took = leave(owned, patterns.startsWith(QLatin1String("quit")));
            QVERIFY2(took < 5000, qPrintable(QStringLiteral("%1 ms").arg(took)));
            return;
        }
        project->setIncludeDataOnSave(QStringLiteral("all"));
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        const QString copy = root.filePath(QStringLiteral("copy"));
        if (!patterns.isEmpty()) {
            auto* writer = project->patternExport();
            QSignalSpy saved(writer, &edi_app::PatternExport::saved);
            QSignalSpy failed(writer, &edi_app::PatternExport::failed);
            const QDir place(copy);
            QVERIFY(place.mkpath(QStringLiteral(".")));
            const auto made = [&place] { return place.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot); };
            const auto written = [&] { return QDir(place.filePath(made().value(0))).entryList(QDir::Files).size(); };
            const auto demand = project->project().linked_scan_demand;
            QTRY_COMPARE_WITH_TIMEOUT(demand->local_count(), demand->size() - 1, 60000);
            const auto last = static_cast<int>(points.size()) - 1;
            const auto answer = [](std::vector<std::function<void()>>& replies) {
                for (const auto& reply : std::exchange(replies, {})) reply();
            };
            QVERIFY(!patterns.endsWith(QLatin1String("read ahead")) || !waiting.empty());
            writing = true;
            writer->saveAll(QUrl::fromLocalFile(copy));
            if (!leaves) {
                QTRY_VERIFY_WITH_TIMEOUT(writer->done() == last && !waiting.empty(), 60000);
                answer(waiting);
                QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 60000);
                QVERIFY2(failed.first().first().toString().contains(late), qPrintable(failed.first().first().toString()));
                QCOMPARE(made().size(), 1);
                QCOMPARE(written(), last);
                return;
            }
            const bool named = patterns.endsWith(QLatin1String("named"));
            const bool answered = named || patterns.endsWith(QLatin1String("after the last read"));
            const int done = patterns.endsWith(QLatin1String("before the last read")) ? last - 1 : last;
            QTRY_VERIFY_WITH_TIMEOUT(writer->done() >= done && (done < last || !waiting.empty()), 60000);
            if (answered) {
                answer(waiting);
                QTRY_VERIFY_WITH_TIMEOUT(named ? writer->finishing() || saved.count() > 0 : writer->done() > last, 60000);
            }
            const qint64 took = leave(owned, patterns.startsWith(QLatin1String("quit")));
            QVERIFY2(took < 5000, qPrintable(QStringLiteral("%1 ms").arg(took)));
            const auto folders = made();
            QVERIFY2(folders.size() == (named ? 1 : 0) || (answered && folders.size() == 1), qPrintable(folders.join(u',')));
            if (!folders.isEmpty()) QCOMPARE(written(), points.size());
            return;
        }
        // Answered once the save waits for it.
        holding = false;
        QTimer::singleShot(0, &session, [&waiting] {
            for (const auto& answer : std::exchange(waiting, {})) answer();
        });
        session.setNextSaveData(QStringLiteral("copy"));
        const bool saved = session.saveProjectAs(QUrl::fromLocalFile(copy), false, false);
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 60000);
        QVERIFY2(served.contains(late), qPrintable(QStringLiteral("saved %1: %2; served %3")
                                                       .arg(saved)
                                                       .arg(session.lastError(), served.join(u','))));
        if (differs) {
            QVERIFY(!saved);
            QVERIFY(!session.lastError().isEmpty());
            QVERIFY(!QFileInfo::exists(copy));
            return;
        }
        QVERIFY2(saved, qPrintable(session.lastError()));
        for (const QString& name : points) {
            QString copied;
            for (QDirIterator it(copy, {name}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) copied = it.next();
            QVERIFY2(!copied.isEmpty(), qPrintable(name));
            QCOMPARE(bytes(copied), files[name]);
        }
        // Opened with an empty cache and nothing to fetch: the copy holds its files.
        session.closeProject();
        QTemporaryDir empty;
        QVERIFY(empty.isValid());
        edi::online::set_cache_root(empty.path().toStdString());
        files.clear();
        QVERIFY2(session.openProject(QUrl::fromLocalFile(copy)), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session.project()->readyForEdit() && !session.project()->calculating(), 60000);
        QCOMPARE(session.project()->missingDataFolder(), QString());
        QCOMPARE(session.project()->experiments()->rowCount(), points.size());
        // The fitted rows name the copies.
        QCOMPARE(session.project()->fit()->scanFitted(), rows);
    }

    // A scan run and Reset fits have no way back: Undo takes the older edits back and leaves the result files as the
    // run or the reset made them (edi ADR-0149).
    void undoLeavesTheResultFilesOfAScan() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::filesystem::path copy = std::filesystem::path(root.path().toStdString()) / "scan";
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_scan-3f", copy, std::filesystem::copy_options::recursive);
        const QString place = QString::fromStdString((copy / "project").string());
        const auto results = [&place] {
            QMap<QString, QByteArray> all;
            for (const char* name : {"results.csv", "results-provenance.csv", "scan-run.json", "scan-notes.csv", "results_experiments.csv",
                                     "results_intensities.csv", "results_intensity_counts.csv"}) {
                QFile file(place + QStringLiteral("/analysis/") + QString::fromLatin1(name));
                if (file.open(QIODevice::ReadOnly)) all.insert(QString::fromLatin1(name), file.readAll());
            }
            return all;
        };
        edi_app::Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(place)), qPrintable(session.lastError()));
        auto* project = session.project();
        auto* fit = project->fit();
        const auto settled = [&] { return !fit->running() && !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (fit->canReset()) fit->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(results().isEmpty() && !project->canUndo() && !fit->replacesResults());
        const QString title = project->title();
        project->setTitle(QStringLiteral("First"));

        QSignalSpy refused(fit, &edi_app::FitViewModel::refused);
        fit->start();
        QVERIFY2(fit->running(), refused.isEmpty() ? qPrintable(fit->unavailableReason()) : qPrintable(refused.at(0).at(0).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        const auto fitted = results();
        QVERIFY(fitted.contains(QStringLiteral("results.csv")));
        QVERIFY(fit->replacesResults());  // a second run starts over them
        QVERIFY(project->canUndo());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(project->title(), title);
        QCOMPARE(results(), fitted);
        QVERIFY(!project->canUndo());

        project->setTitle(QStringLiteral("Second"));
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled() && !project->modified(), 60000);
        QVERIFY(fit->canReset());
        fit->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(results().isEmpty());
        QVERIFY(project->modified());
        QVERIFY(project->canUndo());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QCOMPARE(project->title(), title);
        QVERIFY(results().isEmpty());
        QVERIFY(project->modified());

        // A run stopped at once modifies the project only when it changed a result file.
        QVERIFY2(session.save(), qPrintable(session.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled() && !project->modified(), 60000);
        fit->start();
        fit->cancel();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        QCOMPARE(project->modified(), !results().isEmpty());
    }

    // A second run starts over the results and cannot be undone, but a step on the template made before it stays.
    void aTemplateStepOutlivesASecondScanRun_data() {
        QTest::addColumn<bool>("reset");
        QTest::newRow("over results") << false;
        QTest::newRow("after Reset") << true;
    }

    void aTemplateStepOutlivesASecondScanRun() {
        QFETCH(bool, reset);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const std::filesystem::path copy = std::filesystem::path(root.path().toStdString()) / "scan";
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_scan-3f", copy,
                              std::filesystem::copy_options::recursive);
        edi_app::Session session(nullptr);
        const QUrl place = QUrl::fromLocalFile(QString::fromStdString((copy / "project").string()));
        QVERIFY2(session.openProject(place), qPrintable(session.lastError()));
        auto* project = session.project();
        auto* fit = project->fit();
        const auto settled = [&] { return !fit->running() && !project->calculating() && project->readyForEdit(); };
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        if (fit->canReset()) fit->reset();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        const auto run = [&] {
            QSignalSpy refused(fit, &edi_app::FitViewModel::refused);
            fit->start();
            const QString why = refused.isEmpty() ? fit->unavailableReason() : refused.at(0).at(0).toString();
            QVERIFY2(fit->running(), qPrintable(why));
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 240000);
        };
        run();
        QVERIFY(fit->replacesResults());
        if (reset) {
            fit->reset();
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
            QVERIFY(!project->canUndo());
        }
        auto* parameters = project->parameters();
        QString path;
        const auto named = [&parameters](const QString& wanted) -> edi_app::ParameterItem* {
            for (int row = 0; row < parameters->rowCount(); ++row)
                if (parameters->text(row, QStringLiteral("path")) == wanted)
                    return qobject_cast<edi_app::ParameterItem*>(parameters->item(row, QStringLiteral("parameter")));
            return nullptr;
        };
        for (int row = 0; row < parameters->rowCount() && path.isEmpty(); ++row) {
            auto* each = qobject_cast<edi_app::ParameterItem*>(parameters->item(row, QStringLiteral("parameter")));
            if (each != nullptr && each->isFree()) path = parameters->text(row, QStringLiteral("path"));
        }
        QVERIFY(!path.isEmpty());
        QVERIFY(project->setParametersFree({named(path)}, false));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(!named(path)->isFree());
        QVERIFY(project->canUndo());

        run();
        QVERIFY(project->canUndo());
        project->undo();
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 60000);
        QVERIFY(named(path) != nullptr);
        QVERIFY(named(path)->isFree());
    }

    void linkedScanFitsAgainAfterAPointIsShown_data() {
        QTest::addColumn<bool>("cached");
        QTest::addColumn<bool>("edited");
        QTest::addColumn<QString>("step");
        QTest::newRow("read on demand") << false << false << QString();
        QTest::newRow("cached first") << true << false << QString();
        QTest::newRow("value edited") << false << true << QString();
        QTest::newRow("cell edited") << false << false << QStringLiteral("cell");
        QTest::newRow("undo between fits") << false << false << QStringLiteral("undo");
        QTest::newRow("saved and reopened") << false << false << QStringLiteral("reopen");
        QTest::newRow("joint twice") << false << false << QStringLiteral("joint");
        QTest::newRow("sequential, then joint twice") << false << false << QStringLiteral("sequential, joint");
        QTest::newRow("joint, cell edited on a shown point") << false << false << QStringLiteral("cell edited, joint");
        QTest::newRow("joint, reopened with a partial cache") << false << false << QStringLiteral("partial cache, joint");
        QTest::newRow("joint, a fitted point refused") << false << false << QStringLiteral("partial cache, refused, joint");
    }

    void linkedScanFitsAgainAfterAPointIsShown() {
        QFETCH(bool, cached);
        QFETCH(bool, edited);
        QFETCH(QString, step);
        QTemporaryDir cache;
        QTemporaryDir root;
        QVERIFY(cache.isValid() && root.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        const QDir example(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_y2cugamn4o12-wish_scan-32p"));
        const QStringList points{QStringLiteral("45350"), QStringLiteral("45351"), QStringLiteral("45352")};
        const auto bytes = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto sha256 = [](const QByteArray& data) {
            return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
        };
        const auto listing = std::make_shared<edi_app::ScanFiles>();
        std::map<QString, QByteArray> files;
        QByteArray encodedList;
        qint64 total = 0;
        QStringList names = QDir(example.filePath(QStringLiteral("scan"))).entryList(QDir::Files, QDir::Name);
        names.removeIf([&points](const QString& name) { return !points.contains(name.section('-', 0, 0)); });
        for (const QString& name : names) {
            const QByteArray content = bytes(example.filePath(QStringLiteral("scan/") + name));
            QVERIFY(!content.isEmpty());
            const QByteArray digest = sha256(content);
            files[name] = content;
            listing->members.push_back({name.toStdString(), digest.toStdString(), content.size()});
            encodedList += name.toUtf8() + '\t' + digest + '\n';
            total += content.size();
        }
        QCOMPARE(names.size(), 4 * points.size());

        const QDir source(root.filePath(QStringLiteral("project")));
        const auto write = [&source](const QString& relative, const QByteArray& content) {
            const QString path = source.filePath(relative);
            QFile out(path);
            return !content.isEmpty() && QDir().mkpath(QFileInfo(path).absolutePath()) &&
                   out.open(QIODevice::WriteOnly) && out.write(content) == content.size();
        };
        {
            for (const QString& relative : {QStringLiteral("project.edi"), QStringLiteral("analysis/analysis.edi"),
                                            QStringLiteral("structures/y2cugamn4o12_137_513.edi")}) {
                QVERIFY(write(relative, bytes(example.filePath(QStringLiteral("project/") + relative))));
            }
            const QString experiment = QStringLiteral("experiments/wish.edi");
            QByteArray model = bytes(example.filePath(QStringLiteral("project/") + experiment));
            const auto replaceField = [&model](const QByteArray& field, const QByteArray& value) {
                const qsizetype start = model.indexOf('\n' + field + ' ') + field.size() + 2;
                model.replace(start, model.indexOf('\n', start) - start, value);
            };
            replaceField("_data_source.digest", sha256(encodedList));
            replaceField("_data_source.bytes", QByteArray::number(total));
            replaceField("_data_source.file_count", QByteArray::number(names.size()));
            QVERIFY(write(experiment, model));
        }

        edi::online::DataLink link;
        link.collection_id = "pd-neut-tof_y2cugamn4o12-wish_scan-32p-scan-files";
        link.digest = sha256(encodedList).toStdString();
        link.bytes = total;
        link.file_count = names.size();
        if (cached) {
            // Every file in the cache before the project opens, through the one linked-data path.
            edi::Project linked = edi::load_project(source.path().toStdString());
            edi::online::CollectionReader reader;
            reader.members = [listing](const std::string&) { return listing->members; };
            reader.member = [&files](const std::string&, const edi::online::ListedFile& member) {
                edi::online::MemberReply reply;
                const QByteArray& content = files.at(QString::fromStdString(member.name));
                reply.ok = true;
                reply.bytes = content.toStdString();
                return reply;
            };
            const bool on_demand = edi::linked_scans_on_demand();
            edi::set_linked_scans_on_demand(false);
            const auto restore = qScopeGuard([on_demand] { edi::set_linked_scans_on_demand(on_demand); });
            const edi::online::PreparedData prepared = edi::online::prepare_linked_data(linked, reader, {});
            QVERIFY(!prepared.scan_folder.empty() && !prepared.scan_demand);
        }
        // While `holding`, the last point's files wait in `waiting` until the test lets them arrive; while `refusing`,
        // the first of them is refused as if the connection dropped.
        bool holding = false;
        bool refusing = false;
        std::vector<std::function<void()>> waiting;
        const QString refusedName = *std::ranges::find_if(names, [&points](const QString& name) {
            return name.startsWith(points.back());
        });
        edi_app::Session session(nullptr);
        connect(&session, &edi_app::Session::projectChanged, &session, [&] {
            auto* project = session.project();
            if (!project || project->path() != source.path()) return;
            project->setScanListFetcher([listing](const QString&, const auto& done) { done(listing, {}); });
            project->setScanMemberFetcher([&files, &holding, &refusing, &refusedName, &waiting, &points](
                                              const QString&, const QString& name, const QString&, const auto& done) {
                const auto found = files.find(name);
                if (found == files.end()) done({}, QStringLiteral("no such file"), false);
                else if (refusing && name == refusedName) done({}, QStringLiteral("no connection"), true);
                else if (holding && name.startsWith(points.back()))
                    waiting.push_back([done, content = found->second] { done(content, {}, false); });
                else done(found->second, {}, false);
            });
        });
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
        edi_app::ProjectViewModel* project = session.project();
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
        auto* fit = project->fit();
        const auto runFit = [&]() -> QString {
            fit->start();
            if (!QTest::qWaitFor([fit] { return fit->running() || fit->scanning(); }, 60000))
                return QStringLiteral("no start: %1, %2").arg(fit->status(), fit->unavailableReason());
            if (!QTest::qWaitFor([project, fit] {
                    return !fit->running() && !fit->scanning() && project->readyForEdit() && !project->calculating();
                }, 900000))
                return QStringLiteral("no end: running %1, scanning %2, calculating %3, refusal '%4', status '%5'")
                    .arg(fit->running()).arg(fit->scanning()).arg(project->calculating())
                    .arg(project->editRefusal(), fit->status());
            return QString();
        };
        const auto cell = [](const edi::Project& from) {
            const auto& c = from.structure().cell;
            return QStringLiteral("a=%1 b=%2")
                .arg(c.length_a.value.get(), 0, 'f', 9)
                .arg(c.length_b.value.get(), 0, 'f', 9);
        };
        const auto log = [&](const char* when) {
            const edi::Project* held = project->scanTemplate();
            qInfo("%s: model %s, template %s, %s", when, qPrintable(cell(project->project())),
                  held ? qPrintable(cell(*held)) : "(none)", qPrintable(fit->status()));
        };
        const auto parameter = [&project](const QString& suffix) -> edi_app::ParameterItem* {
            auto* parameters = project->parameters();
            for (int row = 0; row < parameters->rowCount(); ++row)
                if (parameters->text(row, QStringLiteral("path")).endsWith(suffix))
                    return qobject_cast<edi_app::ParameterItem*>(parameters->item(row, QStringLiteral("parameter")));
            return nullptr;
        };
        const auto saveLinked = [&]() -> bool {
            session.setNextSaveData(QStringLiteral("linked"));
            const bool saved = session.save();
            if (!saved) qInfo("save refused: %s", qPrintable(session.lastError()));
            return saved && QTest::qWaitFor([&] { return session.project()->readyForEdit(); }, 120000);
        };
        if (step.endsWith(QStringLiteral("joint"))) {
            const auto refusal = [&] {
                return QStringLiteral("status '%1', outcome '%2', message '%3', error '%4', unavailable '%5'")
                    .arg(fit->status(), fit->outcome(),
                         QString::fromStdString(project->project().fit_result.message), project->lastError(),
                         fit->unavailableReason());
            };
            QStringList refusals;
            QObject::connect(fit, &edi_app::FitViewModel::refused, fit,
                             [&refusals](const QString& text) { refusals << text; });
            if (step.startsWith(QStringLiteral("sequential"))) {
                QCOMPARE(runFit(), QString());
                log("after the sequential fit");
            }
            project->analysis()->setFittingMode(QStringLiteral("joint"));
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
            QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("joint"));
            log("joint mode");
            QTemporaryDir emptied;
            QVERIFY(emptied.isValid());
            QTimer release;
            const QStringList resultFiles{QStringLiteral("analysis/results.csv"),
                                          QStringLiteral("analysis/results_experiments.csv")};
            QList<QByteArray> saved;
            for (const char* when : {"after the first joint fit", "after the second joint fit"}) {
                if (step.startsWith(QStringLiteral("partial cache")) && QByteArray(when).contains("second")) {
                    // Reopened from its saved Joint rows under an empty cache, the last point still downloading:
                    // the fit waits for that point's files, which arrive once it runs.
                    QVERIFY(saveLinked());
                    for (const QString& file : resultFiles) saved << bytes(source.filePath(file));
                    QVERIFY(saved.back().contains(points.back().toUtf8()));
                    session.closeProject();
                    edi::online::set_cache_root(emptied.path().toStdString());
                    holding = true;
                    refusing = step.contains(QStringLiteral("refused"));
                    QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
                    project = session.project();
                    fit = project->fit();
                    QObject::connect(fit, &edi_app::FitViewModel::refused, fit,
                                     [&refusals](const QString& text) { refusals << text; });
                    QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
                    project->downloadCollectionData();
                    QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
                    QCOMPARE(project->analysis()->fittingMode(), QStringLiteral("joint"));
                    QVERIFY(!edi::online::cached_files(link));
                    log("reopened with a partial cache");
                    connect(&release, &QTimer::timeout, &release, [&] {
                        if (!fit->running() && !fit->scanning()) return;
                        holding = false;
                        for (const auto& arrive : std::exchange(waiting, {})) arrive();
                    });
                    release.start(50);
                }
                if (step.startsWith(QStringLiteral("cell edited")) && QByteArray(when).contains("second")) {
                    // A value edit on a shown point is pending until the fit publishes that point.
                    project->setCurrentExperimentIndex(1);
                    QTRY_VERIFY_WITH_TIMEOUT(project->currentExperimentIndex() == 1 && project->readyForEdit(), 60000);
                    edi_app::ParameterItem* length = parameter(QStringLiteral("cell.length_a"));
                    QVERIFY(length);
                    length->setValue(length->value() + 0.0005);
                    QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
                    log("cell a edited");
                }
                const QString problem = runFit();
                log(when);
                qInfo("%s: %s; refused '%s'", when, qPrintable(refusal()),
                      qPrintable(refusals.join(QStringLiteral(" | "))));
                QCOMPARE(problem, QString());
                if (refusing) {
                    // The point that could not be read keeps its saved rows, and so does every other point.
                    QVERIFY(fit->outcome() != QStringLiteral("success"));
                    QVERIFY2(refusals.join(' ').contains(QStringLiteral("saved results were kept")),
                             qPrintable(refusals.join(QStringLiteral(" | "))));
                    for (int file = 0; file < resultFiles.size(); ++file)
                        QCOMPARE(bytes(source.filePath(resultFiles[file])), saved[file]);
                    continue;
                }
                QCOMPARE(fit->outcome(), QStringLiteral("success"));
            }
            return;
        }
        QCOMPARE(runFit(), QString());
        log("after the first fit");
        QCOMPARE(fit->outcome(), QStringLiteral("success"));
        if (step == QStringLiteral("reopen")) {
            QVERIFY(saveLinked());
            session.closeProject();
            QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
            project = session.project();
            fit = project->fit();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
            log("reopened");
        }

        // The points follow their file names, so 45351 is the second.
        const int shown = 1;
        project->setCurrentExperimentIndex(shown);
        QTRY_VERIFY_WITH_TIMEOUT(project->currentExperimentIndex() == shown && project->readyForEdit(), 60000);
        log("point 45351 shown");
        if (step == QStringLiteral("cell")) {
            edi_app::ParameterItem* length = parameter(QStringLiteral("cell.length_a"));
            QVERIFY(length);
            length->setValue(length->value() + 0.0005);
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
            log("cell a edited");
        }
        if (step == QStringLiteral("undo")) {
            qInfo("can undo: %d", project->canUndo());
            project->undo();
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
            log("undone");
        }
        if (edited) {
            auto* parameters = project->parameters();
            edi_app::ParameterItem* scale = nullptr;
            for (int row = 0; row < parameters->rowCount() && !scale; ++row)
                if (parameters->text(row, QStringLiteral("path")).endsWith(QStringLiteral(".scale")))
                    scale = qobject_cast<edi_app::ParameterItem*>(parameters->item(row, QStringLiteral("parameter")));
            QVERIFY(scale);
            qInfo("editing %s from %g", qPrintable(scale->property("uniqueName").toString()), scale->value());
            scale->setValue(scale->value() * 1.01);
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 60000);
            log("scale edited");
        }
        const double shownA = project->project().structure().cell.length_a.value.get();
        const double shownB = project->project().structure().cell.length_b.value.get();

        QCOMPARE(runFit(), QString());
        log("after the second fit");
        QCOMPARE(fit->outcome(), QStringLiteral("success"));
        QCOMPARE(shownB, shownA);
    }
    // The Text tab applies its text by a button of the application bar's Save icon, as high as Show beside it.
    void textTabButtonIsTheSaveIcon() {
        QTemporaryDir folder;
        const QString project = folder.filePath("project");
        std::filesystem::copy(std::filesystem::path(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project"),
                              std::filesystem::path(project.toStdString()), std::filesystem::copy_options::recursive);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        engine.loadFromModule("edi.app", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        QVERIFY(window);
        window->resize(1300, 850);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto shown = [window](const QString& name) -> QQuickItem* {
            QQuickItem* found = nullptr;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* parent) {
                for (QQuickItem* child : parent->childItems()) {
                    const QPointF at = child->mapToScene(QPointF());
                    if (child->isVisible() && at.x() >= 0 && at.x() < window->width() && child->objectName() == name) found = child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            return found;
        };
        QVERIFY2(session->openProject(QUrl::fromLocalFile(project)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        QVERIFY(click_workflow_tab(*window, "appBar.tab.structure", shown));
        QVERIFY(click_workflow_tab(*window, "sideBar.tab.text", shown));
        QQuickItem* apply = nullptr;
        QQuickItem* show = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(apply, shown("text.apply")) && take(show, shown("text.show")) && show->height() > 0, 20000);
        // Square, and exactly as high as the selector it stands beside, on its line.
        QCOMPARE(apply->height(), show->height());
        QCOMPARE(apply->width(), apply->height());
        QCOMPARE(apply->mapToScene(QPointF()).y(), show->mapToScene(QPointF()).y());
        QCOMPARE(apply->property("fontIcon").toString(), QStringLiteral("ed:save"));
        QVERIFY(apply->property("toolTip").toString().contains(QStringLiteral("not saved to disk")));
        QVERIFY(!apply->isEnabled());
        // The icon's colour tells the two states apart, as Save's does.
        QQuickItem* icon = nullptr;
        for (QQuickItem* child : apply->childItems())
            if (child->property("resolvedIcon").isValid()) icon = child;
        QVERIFY(icon);
        const QColor unchanged = icon->property("color").value<QColor>();
        QQuickItem* view = shown("text.view");
        QVERIFY(view);
        view->forceActiveFocus(Qt::MouseFocusReason);
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(apply->isEnabled());
        QTRY_VERIFY(icon->property("color").value<QColor>() != unchanged);
    }

    // The relation of an import is written in its shortest form, and gives every parameter its value and its factor.
    void importedRelationsAreShort() {
        struct Case { double follower, leader, factor; const char* text; };
        const std::vector<Case> cases{
            {1.2171, 1.2171, 1., "a_1 = a_0"},
            {-0.3, 0.3, -1., "a_1 = -a_0"},
            {0.6, 0.3, 2., "a_1 = 2 * a_0"},
            {0.3, 0.1, 3., "a_1 = 3 * a_0"},  // 3 * 0.1 is not 0.3 in the last digit of a double
            {0.95, 0.05, -1., "a_1 = 1 - a_0"},
            {0.58, 0.24, 2., "a_1 = 2 * a_0 + 0.1"},
            {0.1, 0.25, 1., "a_1 = a_0 - 0.15"},
            {0.5, 0.1, 1. / 3., "a_1 = 0.5 + 0.3333333333333333 * (a_0 - 0.1)"},
            {0.25, 0., 0.5, "a_1 = 0.5 * a_0 + 0.25"},
            {0.1418400433, 0.14184, 1., "a_1 = a_0 + 4.33e-08"},
            {0., 0., 1., "a_1 = a_0"},
        };
        for (const Case& one : cases) {
            edi::Project project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project",
                                                     edi::WarningSink([](const std::string&) {}));
            project.aliases.clear();
            project.constraints.clear();
            edi::Parameter* leader = nullptr;
            edi::Parameter* follower = nullptr;
            for (const edi::NamedSlot& slot : edi::named_slots(project)) {
                if (slot.unique_name.ends_with(".background.1.intensity")) leader = slot.parameter;
                if (slot.unique_name.ends_with(".background.2.intensity")) follower = slot.parameter;
            }
            QVERIFY(leader != nullptr && follower != nullptr);
            leader->value = one.leader;
            follower->value = one.follower;
            edi::detail::add_shared_shift_relations(project, {{"a", {{leader, 1., "a"}, {follower, one.factor, "b"}}}},
                                                    [](const std::string& path) { throw std::invalid_argument(path); });
            QCOMPARE(project.constraints.size(), std::size_t(1));
            QCOMPARE(QString::fromStdString(project.constraints[0]->expression.value()), QString::fromLatin1(one.text));
            QVERIFY(edi::apply_relations(project));
            QVERIFY(std::abs(follower->value.get() - one.follower) <= std::nextafter(std::abs(one.follower), 1e9) - std::abs(one.follower));
            leader->value = one.leader + 0.125;
            QVERIFY(edi::apply_relations(project));
            QVERIFY(std::abs(follower->value.get() - one.follower - one.factor * 0.125) <= 1e-15);
        }
        QCOMPARE(edi::detail::relation_number(100000.), std::string("100000"));
        QCOMPARE(edi::detail::relation_number(-3774.98), std::string("-3774.98"));
        QCOMPARE(edi::detail::relation_number(1.5e-9), std::string("1.5e-09"));
    }
    // A short form stands only where its text gives the start within one unit in the last place, and it reads back the same.
    void importedRelationsKeepTheStartToTheLastPlace() {
        const auto stepped = [](double value, int steps) {
            for (; steps != 0; steps += steps > 0 ? -1 : 1) value = std::nextafter(value, steps > 0 ? 1e300 : -1e300);
            return value;
        };
        struct Case { double follower, first, first_factor, second, second_factor; const char* text; };
        const std::vector<Case> cases{
            {stepped(1.5, 1), -1.5, -1., 0., 0., "a_0 = -a_1"},
            {stepped(1.5, -1), -1.5, -1., 0., 0., "a_0 = -a_1"},
            {stepped(1.5, 2), -1.5, -1., 0., 0., "a_0 = 4e-16 - a_1"},
            {stepped(1.5, -2), -1.5, -1., 0., 0., "a_0 = -a_1 - 4e-16"},
            {stepped(1.5, 5), -1.5, -1., 0., 0., "a_0 = 1e-15 - a_1"},
            {100., 1000.3, 1., 900.3, -1., "a_0 = a_1 - a_2"},
            {0.1, 1000.3, 1., 1000.2, -1., nullptr},   // the terms nearly cancel: their sum is far from 0.1 in its last place
            {0.1, 1000.2, -1., 1000.3, 1., nullptr},
            {2.5e-7, 3123.7, -1. / 3., 1041.2333333333333, 1., nullptr},
        };
        for (const Case& one : cases) {
            edi::Project project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project",
                                                     edi::WarningSink([](const std::string&) {}));
            project.aliases.clear();
            project.constraints.clear();
            const auto of = [](edi::Project& in, const char* row) {
                for (const edi::NamedSlot& slot : edi::named_slots(in))
                    if (slot.unique_name.ends_with(std::string(".background.") + row + ".intensity")) return slot.parameter;
                throw std::invalid_argument("the example has no such background point");
            };
            edi::Parameter* follower = of(project, "1");
            edi::Parameter* first = of(project, "2");
            edi::Parameter* second = of(project, "3");
            follower->value = one.follower;
            first->value = one.first;
            second->value = one.second;
            std::vector<edi::detail::FollowedShift> shifts{{first, one.first_factor, "a_1", "b"}};
            if (one.second_factor != 0.) shifts.push_back({second, one.second_factor, "a_2", "c"});
            edi::detail::add_followed_shifts(project, follower, "a_0", "a", shifts,
                                             [](const std::string& path) { throw std::invalid_argument(path); });
            const std::string text = project.constraints[0]->expression.value();
            if (one.text != nullptr) QCOMPARE(text, std::string(one.text));
            const auto keeps_start = [&](const edi::Parameter& now) {
                return now.value.get() >= stepped(one.follower, -1) && now.value.get() <= stepped(one.follower, 1);
            };
            QVERIFY(edi::apply_relations(project));
            QVERIFY2(keeps_start(*follower), text.c_str());
            // Saved and opened, the text and what it gives are the same.
            QTemporaryDir folder;
            edi::save_project(project, folder.path().toStdString() + "/saved");
            edi::Project opened = edi::load_project(folder.path().toStdString() + "/saved", edi::WarningSink([](const std::string&) {}));
            QCOMPARE(opened.constraints[0]->expression.value(), text);
            of(opened, "2")->value = one.first;
            of(opened, "3")->value = one.second;
            QVERIFY(edi::apply_relations(opened));
            QVERIFY2(keeps_start(*of(opened, "1")), text.c_str());
            // Each leader alone moves the follower by its own factor, as far as numbers of this size tell.
            const double near = 1e-15 * (std::abs(one.first) + std::abs(one.second) + 1.);
            first->value = one.first + 0.125;
            QVERIFY(edi::apply_relations(project));
            QVERIFY2(std::abs(follower->value.get() - one.follower - one.first_factor * 0.125) <= near, text.c_str());
            first->value = one.first;
            second->value = one.second + 0.125;
            QVERIFY(edi::apply_relations(project));
            QVERIFY2(std::abs(follower->value.get() - one.follower - one.second_factor * 0.125) <= near, text.c_str());
        }
    }

    // The aliases' lists share the one set of parameters and texts the group makes, in one pass over the project: no row
    // goes through the project, when it is made, scrolled or used, so a long project's rows cost what a short one's do.
    void aliasRowsShareTheirOptions() {
        AliasPage page;
        page.open("pd-neut-tof_ho2bacuo5-wish");
        if (QTest::currentTestFailed()) return;
        edi_app::ProjectViewModel* project = page.session->project();
        const int before = project->name_lookups_for_test;
        QVERIFY(page.shown("group.alias")->setProperty("collapsed", false));
        QTRY_VERIFY_WITH_TIMEOUT(page.box(0) && page.box(1), 20000);
        QTRY_COMPARE(page.shown("aliases.list")->property("count").toInt(), 28);
        QCoreApplication::processEvents();
        QCOMPARE(project->name_lookups_for_test - before, 1);
        // Row 2 follows row 1 by a constraint: the list does not offer it, and its box names it all the same.
        const QStringList names = project->analysis()->aliases()->parameterNames();
        const QString leader = QStringLiteral("Ho2BaCuO5.atom_site.O3_1.adp_iso"), follower = QStringLiteral("Ho2BaCuO5.atom_site.O3_2.adp_iso");
        QVERIFY(names.contains(leader) && !names.contains(follower));
        QCOMPARE(project->analysis()->aliases()->listedNames().size(), names.size() + 16);  // the example's 16 constraints
        for (const auto& [row, name] : {std::pair{0, leader}, std::pair{1, follower}}) {
            QCOMPARE(page.box(row)->property("displayText").toString(), name);
            QVERIFY(page.parameter(row));
            QCOMPARE(page.parameter(row)->fullName(), name);
            QCOMPARE(page.box(row)->property("currentIndex").toInt(), row == 0 ? int(names.indexOf(leader)) : -1);
        }
        // Every row, by scrolling down and up.
        QQuickItem* moved = page.shown("aliases.list");
        while (moved && !(moved->property("contentHeight").toDouble() > moved->height() + 30)) moved = moved->parentItem();
        QVERIFY(moved);
        std::set<int> seen;
        const double most = moved->property("contentHeight").toDouble() - moved->height();
        for (int step = 0; step <= 40; ++step) {
            QVERIFY(moved->setProperty("contentY", most * (step <= 20 ? step : 40 - step) / 20));
            QTest::qWait(5);
            for (int row = 0; row < 28; ++row)
                if (page.box(row) && page.parameter(row)) seen.insert(row);
        }
        QCOMPARE(int(seen.size()), 28);
        QCOMPARE(project->name_lookups_for_test - before, 1);
        // The open list is as wide as its longest entry, which is not cut; closed again, the box keeps nothing of it.
        QTRY_VERIFY(page.box(1));
        QQuickItem* box = page.box(1);
        QVERIFY(box->property("searchField").value<QObject*>() == nullptr);
        const double closed = box->property("optionWidth").toDouble();
        QVERIFY(QMetaObject::invokeMethod(page.popup(box), "open"));
        QTRY_VERIFY(page.popup(box)->property("opened").toBool());
        QTRY_VERIFY(box->property("searchField").value<QQuickItem*>() && box->property("searchField").value<QQuickItem*>()->hasActiveFocus());
        QVERIFY(box->property("optionWidth").toDouble() > closed);
        const QString longest = QStringLiteral("wish_4_7.special_reflection.3.broad_gauss_sigma_0");
        QVERIFY(names.contains(longest));
        auto* list = page.popup(box)->property("contentItem").value<QQuickItem*>();
        QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, int(names.indexOf(longest))), Q_ARG(int, 1)));
        QQuickItem* entry = nullptr;
        QTRY_VERIFY(take(entry, page.entries(box)[int(names.indexOf(longest))]));
        QCOMPARE(entry->property("name").toString(), longest);
        QVERIFY(entry->property("text").toString().endsWith(" · " + longest));
        QQuickItem* line = entry->property("contentItem").value<QQuickItem*>()->childItems().constFirst();
        QVERIFY(line->property("fullWidth").toDouble() > 300);
        QVERIFY2(line->property("fullWidth").toDouble() <= line->property("maximumWidth").toDouble(),
                 qPrintable(QStringLiteral("%1 in %2").arg(line->property("fullWidth").toDouble()).arg(line->property("maximumWidth").toDouble())));
        QVERIFY(QMetaObject::invokeMethod(page.popup(box), "close"));
        QTRY_VERIFY(!page.popup(box)->property("visible").toBool());
        QTRY_COMPARE(box->property("optionWidth").toDouble(), closed);
        QCOMPARE(box->property("filter").toString(), QString());
        QCOMPARE(project->name_lookups_for_test - before, 1);
    }
    // A choice in the list is the entry clicked, and parameters replaced by others of the same names, as by estimating
    // the background again, are followed by the closed box, the search and an open list.
    void aliasListFollowsReplacedParameters() {
        AliasPage page;
        page.open("pd-neut-cwl_lbco-hrpt");
        if (QTest::currentTestFailed()) return;
        edi_app::ProjectViewModel* project = page.session->project();
        edi_app::AliasListModel* aliases = project->analysis()->aliases();
        QVERIFY(project->estimateBackground());
        QCOMPARE(aliases->append(), QString());
        QVERIFY(page.shown("group.alias")->setProperty("collapsed", false));
        QTRY_VERIFY_WITH_TIMEOUT(page.box(0) && page.box(2), 20000);
        const auto parameter = [aliases](int row) { return aliases->get(row, QStringLiteral("parameter")).toString(); };
        const QString point = QStringLiteral("hrpt.background.3.intensity"), oxygen = QStringLiteral("lbco.atom_site.O.adp_iso");
        // Opens the row's list with `typed` in its search; the entries left, by name.
        const auto search = [&page](int row, const QString& typed) {
            QQuickItem* box = page.box(row);
            QTest::mouseMove(page.window, QPoint(2, 2));  // an entry under the pointer takes the keyboard from the field
            if (!page.popup(box)->property("opened").toBool()) QMetaObject::invokeMethod(page.popup(box), "open");
            if (!QTest::qWaitFor([&] {
                    auto* field = box->property("searchField").value<QQuickItem*>();
                    return page.popup(box)->property("opened").toBool() && field && field->hasActiveFocus();
                }))
                return std::map<QString, QQuickItem*>();
            for (const QChar& key : typed) QTest::keyClick(page.window, key.toLatin1());
            QTest::qWait(100);
            std::map<QString, QQuickItem*> left;
            for (const auto& [index, entry] : page.entries(box)) left[entry->property("name").toString()] = entry;
            return left;
        };
        for (const QString& chosen : {oxygen, point}) {
            const auto left = search(2, chosen);
            QVERIFY2(left.size() == 1 && left.contains(chosen), qPrintable(QStringLiteral("%1 entries for %2").arg(left.size()).arg(chosen)));
            page.click(left.at(chosen));
            QTRY_COMPARE(parameter(2), chosen);
            QTRY_VERIFY(!page.popup(page.box(2))->property("visible").toBool());
            QCOMPARE(page.box(2)->property("displayText").toString(), chosen);
            QCOMPARE(page.parameter(2)->fullName(), chosen);
        }
        QCOMPARE(parameter(0), QStringLiteral("lbco.atom_site.La.adp_iso"));
        QCOMPARE(parameter(1), QStringLiteral("lbco.atom_site.Ba.adp_iso"));
        // Estimated again while the list is closed, then while it is open.
        // A closed box has the width of its own text: the list's measuring ends with the list.
        const auto own = [&page] {
            const QFont font = page.box(2)->property("font").value<QFont>();
            return std::ceil(QFontMetricsF(font).horizontalAdvance(page.box(2)->property("displayText").toString())) + font.pixelSize() * 3;
        };
        QTRY_COMPARE(page.box(2)->property("optionWidth").toDouble(), own());
        for (const bool open : {false, true}) {
            const QStringList names = aliases->parameterNames();
            const QPointer<edi_app::ParameterItem> old = page.parameter(2);
            QVERIFY(old);
            if (open) QCOMPARE(search(2, point).size(), std::size_t(1));
            const int before = project->name_lookups_for_test;
            QVERIFY(project->estimateBackground());
            QTRY_VERIFY(old.isNull());
            QCOMPARE(aliases->parameterNames(), names);
            QVERIFY2(project->name_lookups_for_test - before <= 1, qPrintable(QString::number(project->name_lookups_for_test - before)));
            if (!open) {
                QTest::qWait(50);
                QCOMPARE(page.box(2)->property("optionWidth").toDouble(), own());
            }
            edi_app::ParameterItem* present = project->parameterNamed(point);
            QVERIFY(present);
            QTRY_VERIFY(page.box(2));
            QCOMPARE(page.box(2)->property("displayText").toString(), point);
            QCOMPARE(page.parameter(2), present);
            QCOMPARE(page.box(2)->property("currentIndex").toInt(), int(names.indexOf(point)));
            const auto left = search(2, open ? QString() : point);
            QVERIFY(left.contains(point));
            if (!open) QCOMPARE(left.size(), std::size_t(1));
            QCOMPARE(left.at(point)->property("item").value<edi_app::ParameterItem*>(), present);
            QVERIFY2(left.at(point)->property("text").toString().endsWith(" · " + point), qPrintable(left.at(point)->property("text").toString()));
            QVERIFY(QMetaObject::invokeMethod(page.popup(page.box(2)), "close"));
            QTRY_VERIFY(!page.popup(page.box(2))->property("visible").toBool());
        }
    }
};
int set_aside_folder_tests(int argc, char** argv);  // set_aside_folder_tests.cpp
static int scan_save_tests(int argc, char** argv) {
    ScanSaveTests tests;
    return QTest::qExec(&tests, argc, argv);
}

int main(int argc, char** argv) {
#if defined(EDI_REFUSES_EXCLUSIVE_RENAME)
    if (qEnvironmentVariableIsSet(kNoExclusiveRename) && !refuse_exclusive_rename()) return 3;
#endif
    edi_app::finish_each_garbage_collection();
    edi_app::select_freetype_engine(argc, argv);
    QGuiApplication app(argc, argv);
    edi_app::use_neutral_formats();
    edi_app::use_fresh_settings();
    edi_app::use_design_font();
    const auto catalogue = edi_app::fresh_settings_dir() + "/catalogue";
    QDir().mkpath(catalogue);
    QFile index(catalogue + "/index.json");
    if (!index.open(QIODevice::WriteOnly)) return 2;
    index.write("{\"schema\":\"edi-data-index/1\",\"entries\":[]}");
    index.close();
    const auto url = QUrl::fromLocalFile(catalogue + "/").toString();
    qputenv("EDI_ONLINE_SOURCES", ("cod=" + url + ";easydiffraction=" + url).toUtf8());
    // A function named on the command line is one of this file's.
    if (argc > 1 && argv[1][0] != '-') return scan_save_tests(argc, argv);
    return run_suites(argc, argv, {scan_save_tests, set_aside_folder_tests});
}
#include "scan_save_tests.moc"

