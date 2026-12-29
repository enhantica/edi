// SPDX-License-Identifier: BSD-3-Clause
// Watches the main window of a released app from its start: writes one JSON line for each window event, each frame that
// shows a new state, and each change seen between them. Loaded by QT_QPA_GENERIC_PLUGINS=startsize; changes nothing in the
// app but what EDI_SIZE_ACT asks for after the measurement.
#include <QtGui/rhi/qrhi.h>

#include <atomic>

#include <QDateTime>
#include <QEvent>
#include <QFile>
#include <QGenericPlugin>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTimer>

#ifdef Q_OS_MACOS
QJsonObject native_state(QWindow* window);
#elif defined(Q_OS_WIN)
#include <windows.h>
static QJsonObject native_state(QWindow* window) {
    const auto handle = reinterpret_cast<HWND>(window->winId());
    RECT frame{}, client{};
    GetWindowRect(handle, &frame);
    GetClientRect(handle, &client);
    return {{"frame", QJsonArray{int(frame.left), int(frame.top), int(frame.right - frame.left), int(frame.bottom - frame.top)}},
            {"client", QJsonArray{int(client.right), int(client.bottom)}},
            {"zoomed", IsZoomed(handle) != 0}};
}
#else
static QJsonObject native_state(QWindow*) { return {}; }
#endif

namespace {

QJsonArray box(const QRectF& r) { return {r.x(), r.y(), r.width(), r.height()}; }
QJsonArray sides(const QMargins& m) { return {m.left(), m.top(), m.right(), m.bottom()}; }

QQuickItem* named(QQuickItem* from, const QString& name) {
    if (from == nullptr || from->objectName() == name) return from;
    for (auto* child : from->childItems())
        if (auto* found = named(child, name)) return found;
    return nullptr;
}

class Probe : public QObject {
    Q_OBJECT

   public:
    Probe() : out_(qEnvironmentVariable("EDI_SIZE_OUT")), start_(qEnvironmentVariable("EDI_SIZE_T0").toLongLong()) {
        if (!out_.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
        write({{"what", "probe loaded"}});
        for (const auto* screen : QGuiApplication::screens())
            write({{"what", "screen"}, {"screen", box(screen->geometry())}, {"available", box(screen->availableGeometry())},
                   {"ratio", screen->devicePixelRatio()}});
        qApp->installEventFilter(this);
        // Between two frames and events the window can change as well; a held event loop shows as a gap in these ticks.
        tick_.setTimerType(Qt::PreciseTimer);
        connect(&tick_, &QTimer::timeout, this, [this] {
            if (last_tick_ > 0 && now() - last_tick_ > 60) write({{"what", "event loop held"}, {"ms", double(now() - last_tick_)}});
            last_tick_ = now();
            note("change", false);
        });
        tick_.start(5);
    }

    bool eventFilter(QObject* object, QEvent* event) override {
        if (window_ == nullptr) {
            auto* window = qobject_cast<QQuickWindow*>(object);
            if (window != nullptr && window->property("geometryRestored").isValid()) watch(window);
        }
        if (object != window_) return false;
        const char* what = nullptr;
        switch (event->type()) {
            case QEvent::Show: what = "show event"; break;
            case QEvent::Hide: what = "hide event"; break;
            case QEvent::Resize: what = "resize event"; break;
            case QEvent::Move: what = "move event"; break;
            case QEvent::Expose: what = "expose event"; break;
            case QEvent::WindowStateChange: what = "state event"; break;
            case QEvent::SafeAreaMarginsChange: what = "safe area event"; break;
            case QEvent::DevicePixelRatioChange: what = "pixel ratio event"; break;
            default: return false;
        }
        // The app's own handling comes after this filter, so its result is seen by the next line.
        note(what, true);
        return false;
    }

   private:
    [[nodiscard]] qint64 now() const { return QDateTime::currentMSecsSinceEpoch() - start_; }

    void write(QJsonObject line) {
        const QMutexLocker locked(&mutex_);
        line.insert("t", double(now()));
        out_.write(QJsonDocument(line).toJson(QJsonDocument::Compact) + '\n');
        out_.flush();
    }

    void watch(QQuickWindow* window) {
        window_ = window;
        // Drawing thread, with the GUI thread waiting: the state this frame draws.
        connect(window, &QQuickWindow::afterSynchronizing, this, [this] {
            ++frame_;
            auto now = state(false);
            if (auto* chain = window_->swapChain()) {
                const auto size = chain->currentPixelSize();
                now.insert("drawn pixels", QJsonArray{size.width(), size.height()});
            }
            if (now == framed_) return;
            framed_ = now;
            now.insert("what", "frame");
            now.insert("frame", frame_.load());
            shown_ = frame_.load();
            write(now);
        }, Qt::DirectConnection);
        connect(window, &QQuickWindow::frameSwapped, this, [this] {
            const int frame = frame_.load();
            if (frame == shown_) write({{"what", "frame on screen"}, {"frame", frame}});
        }, Qt::DirectConnection);
        connect(window, &QWindow::visibleChanged, this, [this](bool on) {
            if (!on || begun_) return;
            begun_ = true;
            QTimer::singleShot(4500, this, &Probe::act);
        });
        if (window->isVisible()) {
            begun_ = true;
            QTimer::singleShot(4500, this, &Probe::act);
        }
    }

    QJsonObject state(bool native) {
        auto* w = window_.get();
        QJsonObject s{{"window", box(w->geometry())},
                      {"frame margins", sides(w->frameMargins())},
                      {"safe area", sides(w->safeAreaMargins())},
                      {"root", QJsonArray{w->contentItem()->width(), w->contentItem()->height()}},
                      {"visibility", int(w->visibility())},
                      {"restored", w->property("geometryRestored").toBool()},
                      {"padding", QJsonArray{w->property("leftPadding").toDouble(), w->property("topPadding").toDouble(),
                                             w->property("rightPadding").toDouble(), w->property("bottomPadding").toDouble()}}};
        if (auto* content = qvariant_cast<QQuickItem*>(w->property("contentItem")))
            s.insert("content", box({content->x(), content->y(), content->width(), content->height()}));
        if (bar_ == nullptr) bar_ = named(w->contentItem(), QStringLiteral("appBar"));
        if (bar_ != nullptr) s.insert("app bar", QJsonArray{bar_->width(), bar_->height()});
        if (native && w->handle() != nullptr) s.insert("native", native_state(w));
        return s;
    }

    void note(const char* what, bool always) {
        if (window_ == nullptr) return;
        auto s = state(true);
        if (!always && s == noted_) return;
        noted_ = s;
        s.insert("what", what);
        write(s);
    }

    // After the measurement: put the window as a user would have left it, then close it, so the app keeps that.
    void act() {
        const auto act = qEnvironmentVariable("EDI_SIZE_ACT");
        write({{"what", "the probe acts"}});
        const auto room = window_->screen()->availableGeometry();
        const auto edge = window_->frameMargins();
        if (act == "small") window_->setGeometry(room.x() + 60, room.y() + 60, 1000, 700);
        if (act == "fill") window_->setGeometry(room.marginsRemoved(edge));
        if (act == "screen") window_->setGeometry(window_->screen()->geometry());
        if (act == "maximize") window_->showMaximized();
        if (act == "normal") window_->showNormal();
        if (act == "nearly") {
            window_->setGeometry(room.marginsRemoved(edge).adjusted(0, 0, -27, -24));
            QTimer::singleShot(1000, window_.get(), &QWindow::showMaximized);
        }
        if (act == "soon" || act == "full") {  // a move, and at once the enlarging
            window_->setGeometry(room.x() + 60, room.y() + 60, 1000, 700);
            QTimer::singleShot(200, window_.get(), act == "full" ? &QWindow::showFullScreen : &QWindow::showMaximized);
        }
        QTimer::singleShot(act.isEmpty() ? 0 : 4000, this, [this] {
            note("closing", true);
            window_->close();
            QTimer::singleShot(1500, qApp, [] { QCoreApplication::exit(0); });
        });
    }

    QFile out_;
    qint64 start_, last_tick_ = 0;
    QMutex mutex_;
    QTimer tick_;
    QPointer<QQuickWindow> window_;
    QPointer<QQuickItem> bar_;
    QJsonObject noted_, framed_;
    std::atomic<int> frame_ = 0, shown_ = -1;
    bool begun_ = false;
};

}  // namespace

class StartSizePlugin : public QGenericPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QGenericPluginFactoryInterface_iid FILE "probe.json")

   public:
    QObject* create(const QString& key, const QString&) override {
        return key.compare(QLatin1String("startsize"), Qt::CaseInsensitive) == 0 ? new Probe : nullptr;
    }
};

#include "probe.moc"
