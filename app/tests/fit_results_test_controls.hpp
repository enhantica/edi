// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include "edi/display.hpp"
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QtTest/QtTest>
#include <memory>
#include <optional>
#include <utility>

namespace edi_app::test {

inline bool click_status_when_still(QQuickWindow& view, QQuickItem* control) {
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
            if (frames->stable && in_view() && target->property("clickable").toBool() &&
                bounds(target) == *frames->stable) return true;
            view.update();
            return false;
        }, 10000)) return false;
    QTest::mouseClick(&view, Qt::LeftButton, {}, bounds(target).center().toPoint());
    return true;
}

inline const QQuickItem* visible_result_item(const QObject& dialog, const QString& name) {
    const auto* content = dialog.property("contentItem").value<QQuickItem*>();
    if (!content) return nullptr;
    // A popup can reparent its items visually without also changing their QObject parents.
    auto pending = content->childItems();
    while (!pending.isEmpty()) {
        const auto* child = pending.takeLast();
        if (child->objectName() == name && child->isVisible()) return child;
        pending.append(child->childItems());
    }
    return nullptr;
}

inline QQuickItem* status_chi_readout(const QQuickWindow& view) {
    const auto* values = view.findChild<QQuickItem*>(QStringLiteral("statusBar.fit.values"));
    if (!values) return nullptr;
    for (const auto* value : values->childItems())
        if (value->property("keyIcon").toString() == QStringLiteral("ed:fit-agreement-2"))
            return value->findChild<QQuickItem*>(QStringLiteral("statusBar.fit.value"));
    return nullptr;
}

inline const QQuickItem* result_chi_cell(const QObject& dialog, qsizetype count) {
    const auto metric = QStringLiteral("Goodness-of-fit (%1)")
                            .arg(QString::fromStdString(edi::label("fit_result.reduced_chi_square")));
    for (qsizetype row = 0; row < count; ++row) {
        const auto* label = visible_result_item(dialog, QStringLiteral("fit.results.metric.%1").arg(row));
        if (label && label->property("text").toString() == metric)
            return visible_result_item(dialog, QStringLiteral("fit.results.value.%1").arg(row));
    }
    return nullptr;
}

} // namespace edi_app::test
