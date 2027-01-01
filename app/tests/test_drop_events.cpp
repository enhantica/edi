// SPDX-License-Identifier: BSD-3-Clause
// TestDrop (QML singleton, import edi.app.test): files dragged onto and dropped on an item as the system delivers
// them, with their URLs as text/uri-list, so a case can check a drop target without a real drag. TestPress: the two ends
// of a press that Qt Quick Test cannot play.
#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTouchEvent>
#include <QUrl>

namespace {

class TestDrop : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    // Drags `urls` over `item` at its local point (x, y); true when a target accepted them.
    Q_INVOKABLE bool enter(QQuickItem* item, qreal x, qreal y, const QList<QUrl>& urls) {
        if (!item || !item->window()) return false;
        mime_.setUrls(urls);
        QDragEnterEvent enter(item->mapToScene({x, y}).toPoint(), Qt::CopyAction, &mime_, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(item->window(), &enter);
        QDragMoveEvent move(item->mapToScene({x, y}).toPoint(), Qt::CopyAction, &mime_, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(item->window(), &move);
        return move.isAccepted();
    }
    // Drops what enter() dragged at the same kind of point; true when a target took it.
    Q_INVOKABLE bool drop(QQuickItem* item, qreal x, qreal y) {
        if (!item || !item->window()) return false;
        QDropEvent drop(item->mapToScene({x, y}), Qt::CopyAction, &mime_, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(item->window(), &drop);
        return drop.isAccepted();
    }

   private:
    QMimeData mime_;
};

class TestPress : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    // The release went to another window: here the pointer only comes back with no button down.
    Q_INVOKABLE void comeBackReleased(QQuickWindow* window, qreal x, qreal y) const {
        QMouseEvent move(QEvent::MouseMove, {x, y}, window->mapToGlobal(QPointF(x, y)), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &move);
    }
    // The system takes a touch away, as for a gesture of its own.
    Q_INVOKABLE bool cancelTouch(QQuickWindow* window) const {
        for (const QInputDevice* device : QInputDevice::devices()) {
            if (device->type() != QInputDevice::DeviceType::TouchScreen) continue;
            QTouchEvent cancel(QEvent::TouchCancel, static_cast<const QPointingDevice*>(device));
            QCoreApplication::sendEvent(window, &cancel);
            return true;
        }
        return false;
    }
};

void register_test_drop() {
    qmlRegisterSingletonType<TestDrop>("edi.app.test", 1, 0, "TestDrop",
                                       [](QQmlEngine*, QJSEngine*) -> QObject* { return new TestDrop; });
    qmlRegisterSingletonType<TestPress>("edi.app.test", 1, 0, "TestPress",
                                        [](QQmlEngine*, QJSEngine*) -> QObject* { return new TestPress; });
}
Q_COREAPP_STARTUP_FUNCTION(register_test_drop)

}  // namespace

#include "test_drop_events.moc"
