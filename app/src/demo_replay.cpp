// SPDX-License-Identifier: BSD-3-Clause
// The fast replay of a documentation walkthrough (edi ADR-0060, "Fast replay"): the same actions with real input, no
// image, no frame comparison and no animation time, and one receipt per step, which the lesson timing model reads
// (tools/docs/lesson_timing.py).
#include "demo_driver.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSaveFile>
#include <QThreadPool>
#include <QTimer>
#include <QtCore/private/qabstractanimation_p.h>
#include <algorithm>

#include "parameter_table_model.hpp"
#include "project_view_model.hpp"
#include "session.hpp"

namespace edi_app {
namespace {
constexpr int kReplayPollMs = 5;
// A minute of quiet waiting at most after an action, as the capture's settle allows a documentation step.
constexpr int kReplayMaxPolls = 60000 / kReplayPollMs;
// Quiet for 100 ms: work an action starts a little later (a project's pages preparing after it opens) has begun by then.
constexpr int kReplayQuietPolls = 100 / kReplayPollMs;
// Qt's speed modifier for the GUI thread's animations, the hook Qt keeps for speeding up tests: every edi animation
// (at most a second long) ends within a millisecond.
constexpr qreal kReplayAnimationSpeed = 1000.0;
}  // namespace

void DemoDriver::setReplay(bool on) {
    replay_ = on;
    if (on) {
        QUnifiedTimer::instance(true)->setSpeedModifier(kReplayAnimationSpeed);
        replay_clock_.start();
    }
}

// An action starts: the one before it ends, its time from its start to now (its waits included).
void DemoDriver::replay_begin_action(const QString& action) {
    replay_end_action();
    replay_current_ = QJsonObject{{"action", action}};
    replay_action_started_ = replay_clock_.elapsed();
    if (replay_step_started_ < 0) replay_step_started_ = replay_action_started_;
    // A group opened or folded is a click on its title bar, a hover a pointer move: their targets, as a click's.
    for (const QLatin1String prefix : {QLatin1String("expand:"), QLatin1String("unfold:"), QLatin1String("fold:"), QLatin1String("hover:")}) {
        if (!action.startsWith(prefix)) continue;
        QQuickItem* item = find(action.mid(prefix.size()), false);
        auto* title = item != nullptr ? qvariant_cast<QQuickItem*>(item->property("titleArea")) : nullptr;
        replay_target(title != nullptr ? title : item);
    }
}

void DemoDriver::replay_end_action() {
    if (replay_action_started_ < 0) return;
    replay_current_.insert("elapsed_ms", replay_clock_.elapsed() - replay_action_started_);
    replay_events_.append(replay_current_);
    replay_current_ = {};
    replay_action_started_ = -1;
}

// What the action pointed at: its visible rectangle in the window and where the learner's pointer came from, for the
// pointing time (Fitts's law in the timing model). The learner's pointer starts at the window's centre.
void DemoDriver::replay_target(QQuickItem* target) {
    if (!replay_ || target == nullptr || replay_action_started_ < 0) return;
    const QRectF window(QPointF(0, 0), QSizeF(window_.width(), window_.height()));
    const QRectF shown = target->mapRectToScene(QRectF(0, 0, target->width(), target->height())).intersected(window);
    // Nothing of it shows (a group the page does not list): no target a learner could point at.
    if (shown.isEmpty()) return;
    if (replay_pointer_.x() < 0) replay_pointer_ = window.center();
    replay_current_.insert("target", target->objectName());
    replay_current_.insert("rect", QJsonArray{shown.x(), shown.y(), shown.width(), shown.height()});
    replay_current_.insert("from", QJsonArray{replay_pointer_.x(), replay_pointer_.y()});
    replay_pointer_ = shown.center();
}

void DemoDriver::replay_end_step() {
    replay_end_action();
    const Step& step = steps_[current_];
    replay_steps_.append(QJsonObject{{"id", step.image}, {"page", step.page}, {"sidebar", step.sidebar},
                                     {"description", step.description}, {"events", replay_events_},
                                     {"elapsed_ms", replay_step_started_ < 0 ? 0 : replay_clock_.elapsed() - replay_step_started_}});
    replay_events_ = {};
    replay_step_started_ = -1;
}

// After an action: on, once nothing it started is still being done (no calculation in flight, no example being
// fetched, no page being prepared, no work on the shared thread pool or the magnetic searches' worker) for 100 ms,
// with no frame comparison.
void DemoDriver::replay_settle_then(const std::function<void()>& next, int polls, int idle) {
    QQmlEngine* engine = qmlEngine(window_.contentItem());
    auto* session = engine ? engine->singletonInstance<Session*>("edi.app", "Session") : nullptr;
    bool busy = session != nullptr && ((session->project() != nullptr && session->project()->calculating()) || session->openingExample());
    busy = busy || QThreadPool::globalInstance()->activeThreadCount() > 0;
    busy = busy || (session != nullptr && session->project() != nullptr && session->project()->magneticSearchRunning());
    // The name field debounces edits. The Free menu acts on the filtered rows, so wait for the model to catch up.
    constexpr QLatin1StringView kNameFilterFill("fill:parameters.nameFilter=");
    const auto action = replay_current_.value("action").toString();
    if (action.startsWith(kNameFilterFill)) {
        const auto* table = find(QStringLiteral("parameters.list"), false);
        const auto* filter = table ? qobject_cast<ParameterFilterModel*>(table->property("sourceModel").value<QObject*>())
                                   : nullptr;
        busy = busy || !filter || filter->nameFilter() != action.sliced(kNameFilterFill.size());
    }
    static const QString kTabs[] = {QStringLiteral("appBar.tab.structure"), QStringLiteral("appBar.tab.experiment"),
                                    QStringLiteral("appBar.tab.analysis"), QStringLiteral("appBar.tab.report")};
    for (const QString& tab : kTabs) {
        QPointer<QQuickItem>& item = app_bar_tabs_[tab];
        if (!item) item = find(tab, false);
        busy = busy || (item && item->property("preparing").toBool());
    }
    idle = busy ? 0 : idle + 1;
    if (idle >= kReplayQuietPolls) {
        next();
        return;
    }
    if (polls >= kReplayMaxPolls) {
        fail(QStringLiteral("step %1 did not settle within %2 ms in the fast replay").arg(steps_[current_].image).arg(kReplayMaxPolls * kReplayPollMs));
        return;
    }
    QTimer::singleShot(kReplayPollMs, this, [this, next, polls, idle] { replay_settle_then(next, polls + 1, idle); });
}

bool DemoDriver::save_replay() {
    const QJsonObject receipt{{"schema", 1},
                              {"script_sha256", documentation_script_},
                              {"example", documentation_example_},
                              {"workflow", documentation_workflow_},
                              {"window", QJsonArray{window_.width(), window_.height()}},
                              // The separate inputs the plan started from, each with its hash, as a capture's manifest.
                              {"inputs", documentation_inputs_},
                              {"elapsed_ms", replay_clock_.elapsed()},
                              {"steps", replay_steps_}};
    QSaveFile file(output_dir_.filePath(QStringLiteral("replay.json")));
    const QByteArray bytes = QJsonDocument(receipt).toJson(QJsonDocument::Indented);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

}  // namespace edi_app
