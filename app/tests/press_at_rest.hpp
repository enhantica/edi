// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QElapsedTimer>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStringList>
#include <QtTest/QtTest>

namespace edi_app::test {

// What of the app moves now, by AppState's names.
inline QStringList moving_parts(QQuickWindow& window) {
    auto* engine = qmlEngine(&window);
    auto* state = engine ? engine->singletonInstance<QObject*>("edi.app", "AppState") : nullptr;
    if (!state) return {"no AppState"};
    QStringList parts;
    for (const char* name : {"moving", "sideMoving", "sheetMoving"})
        if (state->property(name).toBool()) parts.append(name);
    return parts;
}

// While the sidebar or the chat slides, no press is taken (ADR-0103 W7): a user waits until it stands.
inline bool takes_presses(QQuickWindow& window) { return moving_parts(window).isEmpty(); }

// Click the middle of `item` in the app's window once nothing slides. At rest this waits for nothing; a click that
// waited says so in one line. A test that must press during a slide, or at one exact moment, presses by itself.
inline void click_at_rest(QQuickWindow& window, const QQuickItem& item) {
    const QPointer<const QQuickItem> target(&item);
    const auto usable = [&] { return target && target->isVisible() && target->isEnabled(); };
    const bool usable_before = usable();
    QStringList moved = moving_parts(window);
    QElapsedTimer waited;
    waited.start();
    const bool still = QTest::qWaitFor(
        [&] {
            const QStringList parts = moving_parts(window);
            moved += parts;
            return parts.isEmpty();
        },
        2000);
    moved.removeDuplicates();
    if (!still) {
        const QString now = moving_parts(window).join(", ");
        QTest::qFail(qPrintable("Something still moves after 2 s (" + now + "); no press was sent"), __FILE__, __LINE__);
        return;
    }
    if (!moved.isEmpty()) qInfo("A press waited %lld ms, moved: %s", static_cast<long long>(waited.elapsed()), qPrintable(moved.join(", ")));
    if (!target || (usable_before && !usable()))
        QTest::qFail("The control was deleted, hidden or disabled while the press waited; none was sent", __FILE__, __LINE__);
    else
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint());
}

}  // namespace edi_app::test
