// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtTest/QtTest>

namespace edi_app::test {

// While the sidebar or the chat slides, no press is taken (ADR-0103 W7): a user waits until it stands.
inline bool takes_presses(QQuickWindow& window) {
    auto* engine = qmlEngine(&window);
    auto* state = engine ? engine->singletonInstance<QObject*>("edi.app", "AppState") : nullptr;
    return state && !state->property("moving").toBool() && !state->property("sideMoving").toBool() && !state->property("sheetMoving").toBool();
}

// Click the middle of `item` in the app's window once nothing slides. At rest this waits for nothing. A test that must
// press during a slide, or at one exact moment, presses by itself.
inline void click_at_rest(QQuickWindow& window, const QQuickItem& item) {
    const QPointer<const QQuickItem> target(&item);
    if (!QTest::qWaitFor([&] { return takes_presses(window); }, 2000))
        QTest::qFail("The app still slides after 2 s, so it takes no press; none was sent", __FILE__, __LINE__);
    else if (!target)
        QTest::qFail("The control is gone since the slide ended; no press was sent", __FILE__, __LINE__);
    else
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint());
}

}  // namespace edi_app::test
