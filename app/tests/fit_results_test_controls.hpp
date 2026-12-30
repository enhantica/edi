// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include "drawn_test_control.hpp"
#include "edi/display.hpp"

namespace edi_app::test {

inline bool click_status_when_still(QQuickWindow& view, QQuickItem* control) {
    return click_drawn_control(view, control, QDeadlineTimer{10000, Qt::PreciseTimer},
                               [control] { return control->property("clickable").toBool(); });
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
