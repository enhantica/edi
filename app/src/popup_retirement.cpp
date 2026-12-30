// SPDX-License-Identifier: BSD-3-Clause
#include "popup_retirement.hpp"

#include <QKeyEvent>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtQuickTemplates2/private/qquickcombobox_p.h>
#include <QtQuickTemplates2/private/qquickoverlay_p.h>
#include <QtQuickTemplates2/private/qquickoverlay_p_p.h>
#include <QtQuickTemplates2/private/qquickpopup_p.h>
#include <QtQuickTemplates2/private/qquickpopup_p_p.h>

namespace edi_app {

namespace {

// Over a closing popup's content, unseen. The content is not disabled: that would draw it grey.
class ClosingShield : public QQuickItem {
   public:
    explicit ClosingShield(QQuickPopup* popup) : QQuickItem(popup->popupItem()), popup_(popup) {
        setAcceptedMouseButtons(Qt::AllButtons);
        setZ(1000);
        setVisible(false);
        connect(popup, &QQuickPopup::aboutToShow, this, &ClosingShield::lower);
        connect(popup, &QQuickPopup::visibleChanged, this, [this] {
            if (!popup_->isVisible()) lower();
        });
    }
    void raise() {
        window_ = popup_->window();
        if (window_ == nullptr) return;
        setSize(parentItem()->size());
        setVisible(true);
        window_->installEventFilter(this);
        // A press held on an option is not a choice any more. Taken over, not dropped: Qt gives a menu a release no
        // item holds.
        QQuickItem* held = window_->mouseGrabberItem();
        if (held != nullptr && parentItem()->isAncestorOf(held)) grabMouse();
    }

   protected:
    void mousePressEvent(QMouseEvent* event) override { event->accept(); }
    void mouseDoubleClickEvent(QMouseEvent* event) override { event->accept(); }
    // Qt's combo box still chooses by these keys until its list is out of sight.
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched != window_ || (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)) return false;
        const int key = static_cast<QKeyEvent*>(event)->key();
        // Space chooses as it is let go, the others as they are pressed.
        const bool chooses = key == Qt::Key_Space || (event->type() == QEvent::KeyPress && (key == Qt::Key_Return || key == Qt::Key_Enter));
        if (!chooses) return false;
        QQuickItem* focus = window_->activeFocusItem();
        auto* box = qobject_cast<QQuickComboBox*>(popup_->parentItem());
        const bool on_box = focus != nullptr && box != nullptr && (focus == box || box->isAncestorOf(focus));
        if (!on_box && (focus == nullptr || !parentItem()->isAncestorOf(focus))) return false;
        if (on_box && event->type() == QEvent::KeyRelease) box->setPressed(false);
        event->accept();
        return true;
    }

   private:
    void lower() {
        setVisible(false);
        if (window_ != nullptr) window_->removeEventFilter(this);
        window_ = nullptr;
    }
    QQuickPopup* popup_;  // owns the item this one is in
    QPointer<QQuickWindow> window_;
};

}  // namespace

void PopupRetirement::blockInput(QObject* object) const {
    auto* popup = qobject_cast<QQuickPopup*>(object);
    if (popup == nullptr || popup->popupItem() == nullptr) return;
    for (QQuickItem* child : popup->popupItem()->childItems()) {
        if (auto* shield = dynamic_cast<ClosingShield*>(child)) return shield->raise();
    }
    (new ClosingShield(popup))->raise();
}

void PopupRetirement::retire(QObject* object) const {
    auto* popup = qobject_cast<QQuickPopup*>(object);
    if (popup == nullptr) {
        return;
    }
    QQuickPopupPrivate* d = QQuickPopupPrivate::get(popup);
    if (d->transitionState == QQuickPopupPrivate::ExitTransition) {
        // Stopped before its end, the animation finishes nothing itself; the check guards against a second finish.
        d->transitionManager.cancel();
        if (d->transitionState == QQuickPopupPrivate::ExitTransition) {
            d->finalizeExitTransition();
        }
    }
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

}  // namespace edi_app
