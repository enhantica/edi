// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QDeadlineTimer>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QtTest/QtTest>
#include <memory>
#include <optional>
#include <utility>

namespace edi_app::test {

template <typename Ready>
bool click_drawn_control(QQuickWindow& view, QQuickItem* control, QDeadlineTimer deadline, Ready ready) {
    struct Bounds {
        std::optional<QRectF> synchronized, previous, stable;
    };
    const auto frames = std::make_shared<Bounds>();
    const QPointer<QQuickItem> target(control);
    const auto bounds = [](const QQuickItem* part) { return part->mapRectToScene(part->boundingRect()); };
    const auto in_view = [&view, target, bounds] {
        return target && target->isVisible() && target->isEnabled() && target->width() > 0 && target->height() > 0 &&
               QRectF(QPointF(), QSizeF(view.size())).contains(bounds(target).center());
    };
    // Read the layout at scene-graph sync, when the GUI thread is blocked, and count only swapped frames.
    const auto sync = QObject::connect(&view, &QQuickWindow::afterSynchronizing, &view, [frames, target, bounds, in_view] {
        frames->synchronized = in_view() ? std::optional{bounds(target)} : std::nullopt;
    }, Qt::DirectConnection);
    const auto swap = QObject::connect(&view, &QQuickWindow::frameSwapped, &view, [&view, frames] {
        const auto drawn = std::exchange(frames->synchronized, std::nullopt);
        QMetaObject::invokeMethod(&view, [frames, drawn] {
            frames->stable = drawn == frames->previous ? drawn : std::nullopt;
            frames->previous = drawn;
        }, Qt::QueuedConnection);
    }, Qt::DirectConnection);
    const auto disconnect_frames = qScopeGuard([&] { QObject::disconnect(sync); QObject::disconnect(swap); });
    if (!QTest::qWaitFor([&] {
            if (frames->stable && in_view() && ready() &&
                bounds(target) == *frames->stable) return true;
            view.update();
            return false;
        }, deadline)) return false;
    QTest::mouseClick(&view, Qt::LeftButton, {}, bounds(target).center().toPoint());
    return true;
}

} // namespace edi_app::test
