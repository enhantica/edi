// SPDX-License-Identifier: BSD-3-Clause
#include <atomic>
#include <memory>
#include <QGuiApplication>
#include <QHoverEvent>
#include <QImage>
#include <QQmlComponent>
#include <QQmlIncubationController>
#include <QQmlIncubator>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QtGraphs/QAreaSeries>
#include <QtGraphs/QLineSeries>
#include <QtTest/QtTest>
#include <QtQml/qqmlextensionplugin.h>
#include "engine_setup.hpp"
#include "neutral_formats.hpp"
Q_IMPORT_QML_PLUGIN(edi_appPlugin)

class ChartHoverTests : public QObject {
    Q_OBJECT
private slots:
    void removedSeriesNeverReachNativeHover() {
        QQmlEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtGraphs
            import edi.app
            ChartView {
                width: 480; height: 320
                axisX: ValueAxis { min: 0; max: 10 }
                axisY: ValueAxis { min: 0; max: 10 }
            }
        )", QUrl());
        QQuickWindow window;
        window.resize(480, 320);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        for (int viewIndex = 0; viewIndex < 4; ++viewIndex) {
            QScopedPointer<QObject> object(component.create());
            QVERIFY2(object, qPrintable(component.errorString()));
            auto* view = qobject_cast<QQuickItem*>(object.data());
            QVERIFY(view);
            view->setParentItem(window.contentItem());
            QVERIFY(!view->acceptHoverEvents());
            // Held until the view takes it, so a failed add does not leak it.
            auto added = std::make_unique<QAreaSeries>(view);
            QVERIFY(QMetaObject::invokeMethod(view, "addSeries", Q_ARG(QObject*, added.get())));
            auto* area = added.release();
            for (int index = 0; index < 50; ++index) {
                auto* upper = new QLineSeries(area);
                auto* lower = new QLineSeries(area);
                upper->append(0, 4); upper->append(10, 8);
                lower->append(0, 1); lower->append(10, 2);
                upper->setHoverable(true);
                lower->setHoverable(true);
                area->setUpperSeries(upper);
                area->setLowerSeries(lower);
                auto* line = new QLineSeries(view);
                line->append(0, 0); line->append(10, 10);
                line->setHoverable(true);
                QVERIFY(QMetaObject::invokeMethod(view, "addSeries", Q_ARG(QObject*, line)));
                QVERIFY(QTest::qWaitForWindowActive(&window));
                view->ensurePolished();
                QTest::qWait(1);
                QVERIFY(QMetaObject::invokeMethod(view, "removeSeries", Q_ARG(QObject*, line)));
                delete line;
                area->setUpperSeries(nullptr);
                area->setLowerSeries(nullptr);
                delete upper;
                delete lower;
                // No event processing/polish between deletion and these events.
                for (auto type : {QEvent::HoverEnter, QEvent::HoverMove, QEvent::HoverLeave}) {
                    QHoverEvent event(type, QPointF(200, 150), QPointF(200, 150), QPointF(190, 150));
                    QCoreApplication::sendEvent(view, &event);
                    QVERIFY(!event.isAccepted());
                }
            }
            // Destroy the chart while its renderer has series, then deliver an ordinary mouse move.
            object.reset();
            QTest::mouseMove(&window, QPoint(205, 155));
            QCoreApplication::processEvents();
        }
    }
    // A Loader and a Repeater take their item out of the window, then destroy it: no message of Qt Graphs in between.
    void aChartLeavingItsWindowIsQuiet_data() {
        QTest::addColumn<bool>("resized");
        QTest::addColumn<bool>("returns");
        QTest::newRow("destroyed") << false << false;
        QTest::newRow("put back") << false << true;
        QTest::newRow("made smaller, destroyed") << true << false;
        QTest::newRow("made smaller, put back") << true << true;
    }
    void aChartLeavingItsWindowIsQuiet() {
        QFETCH(bool, resized);
        QFETCH(bool, returns);
        QQmlEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtGraphs
            import edi.app
            ChartView {
                width: 480; height: 320
                axisX: ValueAxis { min: 0; max: 10 }
                axisY: ValueAxis { min: 0; max: 10 }
            }
        )", QUrl());
        QQuickWindow window;
        window.resize(480, 320);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QScopedPointer<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto* view = qobject_cast<QQuickItem*>(object.data());
        QVERIFY(view);
        QTest::failOnWarning(QRegularExpression(QStringLiteral("window doesn't exist")));
        view->setParentItem(window.contentItem());
        view->ensurePolished();  // queues the axes' start
        view->setParentItem(nullptr);
        if (resized) view->setWidth(400);  // queues it once more
        QCoreApplication::processEvents();
        if (!returns) return;
        view->setParentItem(window.contentItem());
        view->ensurePolished();
        QCoreApplication::processEvents();
        const auto shows_more_than_one_shade = [&window] {
            const QImage image = window.grabWindow();
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (qGray(image.pixel(x, y)) != qGray(image.pixel(0, 0))) return true;
            return false;
        };
        // The axes are drawn again.
        QTRY_VERIFY(shows_more_than_one_shade());
    }
    // The report makes its figures in the background, and another project gives up those under way. Frames are drawn
    // meanwhile, also before the last binding is evaluated. A chart given up after any step is as quiet.
    void aChartGivenUpWhileItIsMadeIsQuiet() {
        class InWindow : public QQmlIncubator {
        public:
            explicit InWindow(QQuickItem* parent) : QQmlIncubator(Asynchronous), parent_(parent) {}
            QPointer<QQuickItem> root;

        protected:
            void setInitialState(QObject* object) override {
                root = qobject_cast<QQuickItem*>(object);
                if (root) root->setParentItem(parent_);
            }

        private:
            QQuickItem* parent_;
        };
        QQmlIncubationController steps;
        QQmlEngine engine;
        edi_app::configure_engine(engine);
        engine.setIncubationController(&steps);
        QByteArray others;  // as many bindings as a figure has, so the work stops between them
        for (int i = 0; i < 12; ++i)
            others += "Item { property real late: { let s = 0; for (let j = 0; j < 200; ++j) s += j * parent.width; return s; } }\n";
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport QtGraphs\nimport edi.app\nItem { width: 480; height: 320\n" + others +
                              "ChartView { width: 480; height: 320\n"
                              "axisX: ValueAxis { min: 0; max: 10 }\naxisY: ValueAxis { min: 0; max: 10 } }\n" + others + "}",
                          QUrl());
        QQuickWindow window;
        window.resize(480, 320);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::failOnWarning(QRegularExpression(QStringLiteral("window doesn't exist")));
        int given_up = 0;
        bool finished = false;
        for (int stop = 1; !finished && stop < 2000; ++stop) {
            InWindow making(window.contentItem());
            component.create(making);
            for (int step = 0; step < stop && !making.isReady(); ++step) {
                std::atomic<bool> go_on{false};
                steps.incubateWhile(&go_on);
            }
            QVERIFY2(!making.isError(), qPrintable(component.errorString()));
            finished = making.isReady();
            if (!making.root) continue;
            for (QQuickItem* item : making.root->childItems())
                if (item->inherits("QGraphsView")) item->ensurePolished();  // as a frame does; queues the axes' start
            making.root->setParentItem(nullptr);
            if (finished) delete making.object();
            else ++given_up;
            making.clear();
            QCoreApplication::processEvents();
        }
        QVERIFY(finished);
        QVERIFY2(given_up > 10, qPrintable(QString::number(given_up)));
    }
};
int main(int argc, char** argv) {
    edi_app::finish_each_garbage_collection();
    QGuiApplication app(argc, argv);
    edi_app::use_neutral_formats();
    ChartHoverTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "chart_hover_tests.moc"
