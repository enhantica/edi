// SPDX-License-Identifier: BSD-3-Clause
#include "popup_retirement.hpp"

#include <QtQuickTemplates2/private/qquickoverlay_p.h>
#include <QtQuickTemplates2/private/qquickoverlay_p_p.h>
#include <QtQuickTemplates2/private/qquickpopup_p.h>
#include <QtQuickTemplates2/private/qquickpopup_p_p.h>
#include <QtQuickTemplates2/private/qquickpopupitem_p_p.h>

namespace edi_app {

void PopupRetirement::retire(QObject* object) const {
    auto* popup = qobject_cast<QQuickPopup*>(object);
    if (popup == nullptr) {
        return;
    }
    QQuickPopupPrivate* d = QQuickPopupPrivate::get(popup);
    if (d->transitionState == QQuickPopupPrivate::ExitTransition) finish(popup);
    // Qt's close above already lets the overlay pass the target on or forget it; this makes sure no later popup returns
    // the focus to what this one saved.
    if (QQuickOverlay* overlay = QQuickOverlay::overlay(d->window, d->parentItem)) {
        QQuickOverlayPrivate* od = QQuickOverlayPrivate::get(overlay);
        if (od->lastActiveFocusItemPopup == popup) {
            od->lastActiveFocusItem = nullptr;
            od->lastActiveFocusItemPopup = nullptr;
        }
    }
    d->lastActiveFocusItem = nullptr;
}

void PopupRetirement::leaveFocus(QObject* object) const {
    auto* popup = qobject_cast<QQuickPopup*>(object);
    if (popup == nullptr) return;
    QQuickPopupPrivate* d = QQuickPopupPrivate::get(popup);
    if (d->transitionState == QQuickPopupPrivate::ExitTransition) d->hadActiveFocusBeforeExitTransition = false;
}

void PopupRetirement::followFocus(QObject* object) const {
    auto* popup = qobject_cast<QQuickPopup*>(object);
    if (popup == nullptr || popup->window() == nullptr) return;
    // The window's root has it once the popup lets it go, and it goes back from there.
    const QQuickItem* went = popup->window()->activeFocusItem();
    if (went == nullptr || went->parentItem() == nullptr) return;
    // The second press of a double click is on a button that goes with the popup.
    if (static_cast<const QQuickItem*>(popup->popupItem())->isAncestorOf(went)) return;
    const int reason = went->property("focusReason").toInt();
    if (reason != Qt::TabFocusReason && reason != Qt::BacktabFocusReason) leaveFocus(popup);
}

void PopupRetirement::finish(QObject* object) const {
    auto* popup = qobject_cast<QQuickPopup*>(object);
    if (popup == nullptr) return;
    QQuickPopupPrivate* d = QQuickPopupPrivate::get(popup);
    const auto state = d->transitionState;
    if (state == QQuickPopupPrivate::NoTransition) return;
    // Stopped before its end, the animation finishes nothing itself; the check guards against a second finish.
    d->transitionManager.cancel();
    if (d->transitionState != state) return;
    if (state == QQuickPopupPrivate::ExitTransition)
        d->finalizeExitTransition();
    else
        d->finalizeEnterTransition();
}

}  // namespace edi_app
