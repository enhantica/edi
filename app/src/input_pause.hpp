// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QJSValue>
#include <QPointer>
#include <QPointerEvent>
#include <QQuickItem>
#include <QSet>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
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
    // A function that returns milliseconds, for a test; unset, the real time.
    Q_PROPERTY(QJSValue clock READ clock WRITE setClock NOTIFY clockChanged)

   public:
    explicit InputPause(QObject* parent = nullptr) : QObject(parent) {
        limit_.setSingleShot(true);
        connect(&limit_, &QTimer::timeout, this, [this] {
            if (over())
                stop();
            else
                limit_.start(1);
        });
    }
    bool active() const { return active_; }
    QJSValue clock() const { return clock_; }
    void setClock(const QJSValue& clock) {
        if (clock_.strictlyEquals(clock)) return;
        clock_ = clock;
        emit clockChanged();
    }
    // A pause under way is not made longer. `mover`, the button that started the move, goes on answering. Without
    // `keys` what the user types goes on to its text field.
    Q_INVOKABLE void start(int milliseconds, QQuickItem* mover, bool keys) {
        if (active_) return;
        mover_ = mover;
        keys_ = keys;
        until_ = now() + milliseconds;
        limit_.start(milliseconds);
        QCoreApplication::instance()->installEventFilter(this);  // before every other filter
        active_ = true;
        emit activeChanged();
    }
    Q_INVOKABLE void stop() {
        limit_.stop();
        if (std::exchange(active_, false)) emit activeChanged();
    }
    // `action`, a button or a Shortcut, answers in every pause.
    Q_INVOKABLE void letThrough(QObject* action) { passing_.append(action); }

   signals:
    void activeChanged();
    void clockChanged();

   protected:
    bool eventFilter(QObject* receiver, QEvent* event) override {
        const bool paused = active_ && !over();
        if (event->type() == QEvent::Shortcut) return paused && !passing_.contains(receiver);
        if (!event->spontaneous()) return false;
        switch (event->type()) {
        case QEvent::KeyPress: return paused && keys_;
        case QEvent::ContextMenu: return paused;
        case QEvent::Wheel:
        case QEvent::NativeGesture: return paused && !passes(static_cast<QPointerEvent*>(event)->points().first());
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:  // comes after its press
        case QEvent::MouseButtonRelease:
        case QEvent::TabletPress:
        case QEvent::TabletRelease: {
            const auto* press = static_cast<QSinglePointEvent*>(event);
            const Press key{press->device(), press->button()};
            if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TabletPress)
                begin(key, paused && !passes(press->points().first()));
            const bool taken = taken_.contains(key);
            if (press->isEndEvent()) taken_.remove(key);
            if (taken) event->accept();  // else a pen's comes again as the mouse's
            return taken;
        }
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd: return touch(receiver, static_cast<QTouchEvent*>(event), paused);
        case QEvent::TouchCancel:
            taken_.removeIf([device = static_cast<QTouchEvent*>(event)->device()](const Press& key) { return key.first == device; });
            return false;
        default: return false;
        }
    }

   private:
    double now() const {
        return clock_.isCallable() ? clock_.call().toNumber() : static_cast<double>(QDeadlineTimer::current().deadline());
    }
    bool over() const { return now() >= until_; }

    // A press on its way: its device and its button, or its touch point as a negative number.
    using Press = std::pair<const QInputDevice*, int>;

    void begin(const Press& key, bool take) {
        if (take)
            taken_.insert(key);
        else
            taken_.remove(key);
    }
    // One event tells of all fingers: those taken are left out of it.
    bool touch(QObject* receiver, QTouchEvent* event, bool paused) {
        QList<QEventPoint> rest;
        QEventPoint::States states;
        for (const QEventPoint& point : event->points()) {
            const Press key{event->device(), ~point.id()};
            if (point.state() == QEventPoint::Pressed) begin(key, paused && !passes(point));
            if (!taken_.contains(key)) {
                rest.append(point);
                states |= point.state();
            } else if (point.state() == QEventPoint::Released) {
                taken_.remove(key);
            }
        }
        if (rest.size() == event->points().size()) return false;
        event->accept();
        if (!rest.isEmpty()) {
            const auto type = states == QEventPoint::Pressed ? QEvent::TouchBegin
                              : states == QEventPoint::Released ? QEvent::TouchEnd : QEvent::TouchUpdate;
            QTouchEvent others(type, event->pointingDevice(), event->modifiers(), rest);
            others.setTimestamp(event->timestamp());
            QCoreApplication::sendEvent(receiver, &others);
        }
        return true;
    }
    bool passes(const QEventPoint& point) const {
        const auto under = [at = point.globalPosition()](const QPointer<QObject>& action) {
            const auto* button = qobject_cast<QQuickItem*>(action);
            return button && button->isVisible() && button->contains(button->mapFromGlobal(at));
        };
        return under(mover_) || std::any_of(passing_.begin(), passing_.end(), under);
    }

    bool active_ = false;
    bool keys_ = true;
    QJSValue clock_;
    double until_ = 0.0;
    QTimer limit_;
    QSet<Press> taken_;  // each until its release, also once the pause is over
    QPointer<QObject> mover_;
    QList<QPointer<QObject>> passing_;
};

}  // namespace edi_app
