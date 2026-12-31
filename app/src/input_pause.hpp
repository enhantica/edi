// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QPointer>
#include <QPointerEvent>
#include <QQuickItem>
#include <QTimer>
#include <algorithm>
#include <utility>

namespace edi_app {

// Takes what the user presses anywhere in the app while something in the window moves (AppState.moving), for a limited
// time. Events the app itself sends (the assistant, a demo) are not the user's and pass.
class InputPause : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

   public:
    explicit InputPause(QObject* parent = nullptr) : QObject(parent) {
        limit_.setSingleShot(true);
        connect(&limit_, &QTimer::timeout, this, &InputPause::stop);
    }
    bool active() const { return active_; }
    // A pause under way is not made longer. `mover`, the button that started the move, goes on answering.
    Q_INVOKABLE void start(int milliseconds, QQuickItem* mover) {
        if (active_) return;
        mover_ = mover;
        until_.setRemainingTime(milliseconds);
        limit_.start(milliseconds);
        QCoreApplication::instance()->installEventFilter(this);  // before every other filter
        active_ = true;
        emit activeChanged();
    }
    Q_INVOKABLE void stop() {
        limit_.stop();
        if (std::exchange(active_, false)) emit activeChanged();
    }
    // `button` answers in every pause.
    Q_INVOKABLE void letThrough(QQuickItem* button) { passing_.append(button); }

   signals:
    void activeChanged();

   protected:
    bool eventFilter(QObject*, QEvent* event) override {
        const bool paused = active_ && !until_.hasExpired();
        switch (event->type()) {
        case QEvent::Shortcut: return paused;
        case QEvent::KeyPress:
        case QEvent::Wheel:
        case QEvent::NativeGesture:
        case QEvent::ContextMenu: return paused && event->spontaneous() && !passes(event);
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::TouchBegin: return taken_ = paused && event->spontaneous() && !passes(event);
        // The rest of a press goes where the press went.
        case QEvent::TouchUpdate:
        case QEvent::TouchCancel: return taken_ && event->spontaneous();
        case QEvent::MouseButtonRelease:
        case QEvent::TouchEnd: return event->spontaneous() && std::exchange(taken_, false);
        default: return false;
        }
    }

   private:
    bool passes(const QEvent* event) const {
        if (!event->isPointerEvent()) return false;
        const QPointF at = static_cast<const QPointerEvent*>(event)->points().first().globalPosition();
        const auto under = [&at](const QPointer<QQuickItem>& button) {
            return button && button->isVisible() && button->contains(button->mapFromGlobal(at));
        };
        return under(mover_) || std::any_of(passing_.begin(), passing_.end(), under);
    }

    bool active_ = false;
    bool taken_ = false;
    QDeadlineTimer until_;
    QTimer limit_;
    QPointer<QQuickItem> mover_;
    QList<QPointer<QQuickItem>> passing_;
};

}  // namespace edi_app
