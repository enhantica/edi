// SPDX-License-Identifier: BSD-3-Clause
// TestPen (QML singleton, import edi.app.test): a pen on an item, as the system tells the window of it.
#include <QCoreApplication>
#include <QPointingDevice>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTabletEvent>
#include <QtTest/qtestspontaneevent.h>

namespace {

class TestPen : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    Q_INVOKABLE void press(QQuickItem* item, qreal x, qreal y) { send(QEvent::TabletPress, item, {x, y}); }
    Q_INVOKABLE void release(QQuickItem* item, qreal x, qreal y) { send(QEvent::TabletRelease, item, {x, y}); }

   private:
    void send(QEvent::Type type, QQuickItem* item, const QPointF& at) {
        const bool down = type == QEvent::TabletPress;
        const QPointF scene = item->mapToScene(at);
        QTabletEvent event(type, &pen_, scene, item->window()->mapToGlobal(scene), down ? 0.5 : 0.0, 0, 0, 0, 0, 0,
                           Qt::NoModifier, Qt::LeftButton, down ? Qt::LeftButton : Qt::NoButton);
        QSpontaneKeyEvent::setSpontaneous(&event);
        QCoreApplication::instance()->notify(item->window(), &event);
    }
    QPointingDevice pen_{"pen", 1, QInputDevice::DeviceType::Stylus, QPointingDevice::PointerType::Pen,
                         QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 1};
};

void register_test_pen() {
    qmlRegisterSingletonType<TestPen>("edi.app.test", 1, 0, "TestPen",
                                      [](QQmlEngine*, QJSEngine*) -> QObject* { return new TestPen; });
}
Q_COREAPP_STARTUP_FUNCTION(register_test_pen)

}  // namespace

#include "test_pen.moc"
