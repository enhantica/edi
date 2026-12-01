// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_LOAD_WAIT_HPP
#define EDI_APP_LOAD_WAIT_HPP

#include <QEventLoop>
#include <QTimer>

#include "project_view_model.hpp"

namespace edi_app {

// For a caller that needs the data before it goes on (the documentation capture, the demo, tests): a Load data route
// reads its files off the GUI thread (edi ADR-0110), so `started` is only its first answer. Call it with the route's
// result straight away, `wait_for_load(project, project.loadData(...))`, so the load it names is the one that call
// started. False when the route refused in the call; otherwise whether that load, and no other, ended with the data
// in the project, waiting at most `timeout_ms`. The refusal, if any, is the project's lastError. A load that stops to
// ask its options in the popup (edi ADR-0117) settles only once the popup is answered: a caller that needs the data
// answers it as a user would, or uses wait_for_load_question below to show it first.
inline bool wait_for_load(ProjectViewModel& project, bool started, int timeout_ms = 120000) {
    const int load = project.startedDataLoad();
    if (!started || load == 0) return started;
    bool settled = false;
    bool loaded = false;
    QEventLoop loop;
    const QMetaObject::Connection end =
        QObject::connect(&project, &ProjectViewModel::dataLoadSettled, &loop, [&](int which, bool applied) {
            if (which != load) return;  // another load's end
            settled = true;
            loaded = applied;
            loop.quit();
        });
    const QMetaObject::Connection gone = QObject::connect(&project, &QObject::destroyed, &loop, &QEventLoop::quit);
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    guard.start(timeout_ms);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    QObject::disconnect(end);
    QObject::disconnect(gone);
    return settled && loaded;
}

// The same wait, ending also when the load stops to ask its options (edi ADR-0117): for a walkthrough that shows the
// popup and answers it in a later step. Returns `settled` with the data in, `asking` with the popup open, or
// `refused`; the caller settles an `asking` load itself (the popup's OK, or applyDataLoadDefaults).
// Waits for load `load`'s settle alone (after a popup was answered), as wait_for_load does for a fresh call.
inline bool wait_for_settled(ProjectViewModel& project, int load, int timeout_ms = 120000) {
    if (load == 0) return false;
    bool loaded = false;
    QEventLoop loop;
    const QMetaObject::Connection end =
        QObject::connect(&project, &ProjectViewModel::dataLoadSettled, &loop, [&](int which, bool applied) {
            if (which != load) return;
            loaded = applied;
            loop.quit();
        });
    const QMetaObject::Connection gone = QObject::connect(&project, &QObject::destroyed, &loop, &QEventLoop::quit);
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    guard.start(timeout_ms);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    QObject::disconnect(end);
    QObject::disconnect(gone);
    return loaded;
}

enum class LoadWait { refused, settled, asking };

// A load answered as a user would with the popup's defaults, `overrides` changing any of its keys (a test that
// declines one step passes {{"background", false}}): the data is in once this returns true. For callers that need
// the data and would otherwise wait at the popup.
inline bool wait_for_load_answered(ProjectViewModel& project, bool started, const QVariantMap& overrides = {},
                                   int timeout_ms = 120000);
inline LoadWait wait_for_load_question(ProjectViewModel& project, bool started, int timeout_ms = 120000) {
    const int load = project.startedDataLoad();
    if (!started) return LoadWait::refused;
    if (load == 0) return LoadWait::settled;
    LoadWait outcome = LoadWait::refused;
    QEventLoop loop;
    const QMetaObject::Connection end =
        QObject::connect(&project, &ProjectViewModel::dataLoadSettled, &loop, [&](int which, bool applied) {
            if (which != load) return;
            outcome = applied ? LoadWait::settled : LoadWait::refused;
            loop.quit();
        });
    const QMetaObject::Connection asked =
        QObject::connect(&project, &ProjectViewModel::dataLoadQuestionChanged, &loop, [&] {
            if (project.dataLoadQuestion().isEmpty()) return;
            outcome = LoadWait::asking;
            loop.quit();
        });
    const QMetaObject::Connection gone = QObject::connect(&project, &QObject::destroyed, &loop, &QEventLoop::quit);
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    guard.start(timeout_ms);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    QObject::disconnect(end);
    QObject::disconnect(asked);
    QObject::disconnect(gone);
    return outcome;
}

inline bool wait_for_load_answered(ProjectViewModel& project, bool started, const QVariantMap& overrides, int timeout_ms) {
    const int load = project.startedDataLoad();
    const LoadWait waited = wait_for_load_question(project, started, timeout_ms);
    if (waited != LoadWait::asking) return waited == LoadWait::settled;
    QVariantMap choices = project.dataLoadDefaults();
    for (auto it = overrides.cbegin(); it != overrides.cend(); ++it) choices[it.key()] = it.value();
    return project.applyDataLoad(choices) && wait_for_settled(project, load, timeout_ms);
}

}  // namespace edi_app

#endif
