// SPDX-License-Identifier: BSD-3-Clause
#include "engine_setup.hpp"
#include "app_info.hpp"
#include "session.hpp"
#include "ui_probe.hpp"
#include <QThread>
#include <QJSEngine>
#include <stdexcept>

#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QRawFont>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQuickWindow>
#include <QFileInfo>
#include <QSettings>
#include <QVariant>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QList>
#include <QPointer>
#include <QTimer>
#include <QWheelEvent>
#include <QWindow>
#include <QUrl>
#include <private/qv4engine_p.h>
#include <private/qv4mm_p.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>
#if defined(Q_OS_MACOS)
#include <pwd.h>
#include <unistd.h>
#endif

#if defined(Q_OS_WASM)
#include <emscripten.h>
#include <cstdlib>

// ADR-0023: the browser's settings. The settings file lives in the page's memory, which a reload empties, so
// its text is kept in the browser's local storage under one key: read back before any QML loads, written
// again whenever the file changes. A storage the browser refuses (a private window, blocked site data) leaves
// the settings for the session only.
EM_JS_DEPS(edi_settings, "$stringToNewUTF8");
EM_JS(char*, edi_settings_load, (), {
    try {
        const text = globalThis.localStorage.getItem("edi.settings.ini");
        return text === null ? 0 : stringToNewUTF8(text);
    } catch (e) {
        return 0;
    }
});
EM_JS(void, edi_settings_store, (const char* text), {
    try {
        globalThis.localStorage.setItem("edi.settings.ini", UTF8ToString(text));
    } catch (e) {
    }
});

// ADR-0023: the browser's wheel events as the desktop's trackpad gestures. Qt's wasm platform hands every browser
// wheel event to Qt Quick as a mouse wheel's (no scroll phase, not synthesized, the pixel delta copied into the
// angle delta), so a Flickable reads a touchpad's few pixels as small fractions of a 120-unit wheel notch and
// scrolls a short, damped distance. A macOS desktop sends the same gesture with scroll phases, and the Flickable
// moves the content by the pixel deltas, the operating system's momentum included. The page records each wheel
// event's deltaMode: pixel-mode events are passed on as one gesture (ScrollBegin, then ScrollUpdate per event, the
// momentum events the browser forwards included, and ScrollEnd once they stop), with their own deltas and
// timestamps. Line- and page-mode events (a mouse wheel in some browsers) stay a wheel's.
EM_JS(void, edi_watch_wheel_mode, (), {
    if (!globalThis.__ediWheelWatch) {
        globalThis.__ediWheelWatch = true;
        globalThis.addEventListener("wheel", (e) => { globalThis.__ediWheelDeltaMode = e.deltaMode; },
                                    { capture: true, passive: true });
    }
});
EM_JS(int, edi_wheel_delta_mode, (), { return globalThis.__ediWheelDeltaMode ?? 0; });

namespace {
class WheelGestures final : public QObject {
   public:
    explicit WheelGestures(QObject* parent) : QObject(parent) {
        edi_watch_wheel_mode();
        end_.setSingleShot(true);
        end_.setInterval(kGestureGapMs);
        QObject::connect(&end_, &QTimer::timeout, this, [this] { finish(); });
    }

   protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::Wheel || forwarding_) {
            return false;
        }
        auto* window = qobject_cast<QWindow*>(watched);
        const auto* wheel = static_cast<const QWheelEvent*>(event);
        if (window == nullptr || wheel->phase() != Qt::NoScrollPhase || wheel->source() != Qt::MouseEventNotSynthesized
            || wheel->pixelDelta().isNull() || edi_wheel_delta_mode() != 0) {
            return false;
        }
        if (window_ != window) {
            finish();
            window_ = window;
            send(*wheel, Qt::ScrollBegin, QPoint(), wheel->timestamp() > 1 ? wheel->timestamp() - 1 : 1);
        }
        send(*wheel, Qt::ScrollUpdate, wheel->pixelDelta(), wheel->timestamp());
        last_position_ = wheel->position();
        last_global_ = wheel->globalPosition();
        last_timestamp_ = wheel->timestamp();
        device_ = wheel->pointingDevice();
        end_.start();
        return true;
    }

   private:
    // Longer than any gap between one gesture's events, its momentum included, also on a page busy drawing (a
    // software-rendered page handles a wheel event in up to 250 ms); a late end only delays the return to bounds.
    static constexpr int kGestureGapMs = 400;

    void send(const QWheelEvent& from, Qt::ScrollPhase phase, QPoint delta, quint64 timestamp) {
        QWheelEvent event(from.position(), from.globalPosition(), delta, delta, from.buttons(), from.modifiers(), phase,
                          from.inverted(), Qt::MouseEventSynthesizedByApplication, from.pointingDevice());
        event.setTimestamp(timestamp);
        forwarding_ = true;
        QCoreApplication::sendEvent(window_, &event);
        forwarding_ = false;
    }
    void finish() {
        end_.stop();
        if (window_.isNull()) {
            window_ = nullptr;
            return;
        }
        QWheelEvent event(last_position_, last_global_, QPoint(), QPoint(), Qt::NoButton, Qt::NoModifier,
                          Qt::ScrollEnd, false, Qt::MouseEventSynthesizedByApplication, device_);
        event.setTimestamp(last_timestamp_ + kGestureGapMs);
        forwarding_ = true;
        QCoreApplication::sendEvent(window_, &event);
        forwarding_ = false;
        window_ = nullptr;
    }

    QPointer<QWindow> window_;
    QPointF last_position_, last_global_;
    quint64 last_timestamp_ = 0;
    const QPointingDevice* device_ = nullptr;
    QTimer end_;
    bool forwarding_ = false;
};
}  // namespace
#endif

namespace edi_app {

namespace {

// The pages are built in the background after a project opens (edi ADR-0052): asynchronous loaders, incubated here in
// slices of about 50 ms per turn of the event loop while any is pending, so input and drawing go on between slices and
// an answer to the user never waits much longer than a tenth of a second. The window's own controller incubates only
// around frames it draws, which left an idle window building its pages for seconds; 12 ms slices took about half as
// long again as 50 ms ones. The timer waits 1 ms between slices: at 0 ms a slice was always due, so a caller processing
// events until a condition held (a test waiting for layout to settle) never got back control while pages were built.
// While the pages slide to a finished one nothing is built, so the slide stays even; one that is not there yet goes on in
// slices of 4 ms, which fit between two frames. Pages built ahead, before anyone opens them, take short slices with as
// long a pause between them.
//
// No QML garbage is collected while a workflow page is loading. Qt 6.11.2 collects in steps, which fall between the
// slices. With such steps forced on Linux, a Connections of a page had lost a handler's function when the page was
// completed, and the app crashed in the same call as at Start on macOS (as in QTBUG-148459; Qt 6.11.3 checks for it).
// Whatever else is built in slices, as a figure of the Report, holds nothing back. A hold ends with the last page,
// however that ends, or at a limit: 30 s, over three times the longest opening measured, or 512 MB, four times the
// most memory one took. It writes fields private to Qt, so it is there only for the version it was checked against.
#if QT_VERSION == QT_VERSION_CHECK(6, 11, 2)
constexpr bool kHoldsCollections = true;
#else
constexpr bool kHoldsCollections = false;
#endif
constexpr qint64 kLongestHoldMs = 30'000;
constexpr int kSliceMs = 50, kSlideSliceMs = 4, kAheadSliceMs = 8, kAheadPauseMs = 8;
constexpr qint64 kLongestSlideMs = 2'000;  // a slide takes 0.3 s; one that never ends does not stop the building
constexpr std::size_t kLargestHeldHeap = std::size_t{512} << 20U;

class PageIncubation : public QObject, public QQmlIncubationController {
   public:
    explicit PageIncubation(QObject* parent) : QObject(parent) {
        timer_.setInterval(1);
        QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] { tick(); });
    }
    void add_page(QObject* loader) {
        if (loader != nullptr && !pages_.contains(loader)) pages_.append(loader);
    }
    // A Loader inside a page that is built after it.
    void add_tab(QObject* loader) {
        tabs_.removeAll(nullptr);
        if (loader != nullptr && !tabs_.contains(loader)) tabs_.append(loader);
    }
    // What a page's Loader, or a Loader inside a page that stays, let go of before it was finished is deleted now, not
    // when the event loop is next idle: its bindings still run, and once its Loader builds something else they reach an
    // incubator that is freed. A finished page may have a click under way: it is no child any more and goes later.
    void delete_unfinished() const {
        QList<QPointer<QQuickItem>> left;  // all are found first: one can take another with it
        for (const auto& page : pages_) find_unfinished(qobject_cast<QQuickItem*>(page.data()), left);
        for (const auto& item : left)
            if (item) QCoreApplication::sendPostedEvents(item, QEvent::DeferredDelete);
    }
    // The next project's pages get a hold and limits of their own, also when no tick comes between. For a page that
    // stays and is still loading, as the Project page may be, collections are held back without a gap.
    void start_next_project() {
        given_up_ = false;
        since_.restart();
        if (!loading() || !hold_collections()) release_collections();
    }

    // A finished page that nobody opened yet can go once the next project is drawn: its destruction takes 0.15 to 0.2 s.
    void retire_after_frame(QQuickItem* page);

    [[nodiscard]] int slices() const { return slices_; }

   protected:
    void incubatingObjectCountChanged(int count) override {
        if (count > 0 && !timer_.isActive()) timer_.start();
    }

   private:
    // The state is read anew each time. The tick after the last slice lets go: the calls that follow a page are done.
    void tick() {
        if (incubatingObjectCount() > 0 && loading()) {
            if (!hold_collections()) return;
        } else {
            release_collections();
            given_up_ = false;
        }
        if (incubatingObjectCount() == 0) {
            timer_.stop();
            return;
        }
        if (retired_) return;  // the next project is drawn first
        const bool slides = sliding();
        if (slides && !any_page("opened")) return;
        // Closed tabs come after the last page, while the user already works.
        const bool ahead = any_page("ahead") || (with(pages_, kLoading) == 0 && with(tabs_, kLoading) > 0);
        if (const int pause = ahead ? kAheadPauseMs : 1; timer_.interval() != pause) timer_.setInterval(pause);
        ++slices_;
        incubateFor(slides ? kSlideSliceMs : ahead ? kAheadSliceMs : kSliceMs);
    }
    [[nodiscard]] bool any_page(const char* property) const {
        return std::ranges::any_of(pages_, [property](const auto& page) { return page && page->property(property).toBool(); });
    }
    [[nodiscard]] bool sliding() {
        if (!any_page("sliding")) {
            slide_.invalidate();
            return false;
        }
        if (!slide_.isValid()) slide_.start();
        return !slide_.hasExpired(kLongestSlideMs);
    }
    // Children of a Loader that are not its item; one that is not let go has no deletion waiting.
    static void find_unfinished(const QQuickItem* item, QList<QPointer<QQuickItem>>& left) {
        if (item == nullptr) return;
        const bool loads = item->inherits("QQuickLoader");
        const auto* loaded = loads ? item->property("item").value<QObject*>() : nullptr;
        for (QQuickItem* const child : item->childItems()) {
            if (loads && child != loaded) left.append(child);
            find_unfinished(child, left);
        }
    }
    // Loader.Ready and Loader.Loading.
    static constexpr int kReady = 1, kLoading = 2;
    static qsizetype with(const QList<QPointer<QObject>>& loaders, int status) {
        return std::ranges::count_if(
            loaders, [status](const auto& loader) { return loader && loader->property("status").toInt() == status; });
    }
    [[nodiscard]] bool loading() const { return with(pages_, kLoading) + with(tabs_, kLoading) > 0; }

    // A collection that is running is finished first: it does not know what is built from here on. Then none is due, by
    // the two marks the engine starts one at; its flag gcBlocked does not serve, since it also says that one runs. The
    // marks are set at each tick, as a collection asked for directly writes both. False: nothing is built at this tick,
    // since the engine refused to finish a collection, inside a critical section of its own. The next asks again.
    [[nodiscard]] bool hold_collections() {
        if (given_up_ || !kHoldsCollections || std::strcmp(qVersion(), QT_VERSION_STR) != 0) return true;
        auto* memory = engine()->handle()->memoryManager;
        if ((held_ && since_.hasExpired(kLongestHoldMs)) ||
            memory->getAllocatedMem() + memory->unmanagedHeapSize > kLargestHeldHeap) {
            given_up_ = true;
            release_collections();
            return true;
        }
        if (!held_) {
            if (memory->gcStateMachine->inProgress() && !memory->tryForceGCCompletion()) return false;
            held_ = true;
            used_slots_ = memory->usedSlotsAfterLastFullSweep;
            unmanaged_limit_ = memory->unmanagedHeapSizeGCLimit;
            since_.start();
            trace_hold();
        }
        memory->usedSlotsAfterLastFullSweep = kSlotsNeverDue;
        memory->unmanagedHeapSizeGCLimit = kLimitNeverDue;
        return true;
    }
    void release_collections() {
        if (!held_) return;
        held_ = false;
        auto* memory = engine()->handle()->memoryManager;
        memory->usedSlotsAfterLastFullSweep = used_slots_;
        memory->unmanagedHeapSizeGCLimit = unmanaged_limit_;
        trace_hold();
    }
    void trace_hold() const {
        EDI_UI_TRACE("collections", {{"held", held_},
                                     {"given_up", given_up_},
                                     {"loading", with(pages_, kLoading)},
                                     {"ready", with(pages_, kReady)},
                                     {"tabs_loading", with(tabs_, kLoading)},
                                     {"tabs_ready", with(tabs_, kReady)}});
    }

    // As large as the engine's own arithmetic allows: it multiplies the first by 200 and the second by 3.
    static constexpr std::size_t kSlotsNeverDue = std::numeric_limits<std::size_t>::max() / 200;
    static constexpr std::size_t kLimitNeverDue = std::numeric_limits<std::size_t>::max() / 4;
    QTimer timer_;
    QList<QPointer<QObject>> pages_, tabs_;
    QPointer<QObject> retired_;
    QElapsedTimer since_, slide_;
    bool held_ = false, given_up_ = false;
    int slices_ = 0;
    std::size_t used_slots_ = 0, unmanaged_limit_ = 0;
};

// Keeps a page that its Loader lets go of until the window has drawn a frame without it. The Loader has hidden the page,
// taken it out of the window and ended its bindings and handlers by then; only its deletion waits. A window that draws
// nothing holds it for a second at most, and the page goes with the window, before the engine.
class RetiredPage final : public QObject {
   public:
    RetiredPage(QQuickWindow* window, QObject* page) : QObject(window), page_(page) {
        page->installEventFilter(this);
        connect(window, &QQuickWindow::afterAnimating, this, [this] { next_frame_ = true; });
        // Told by the thread that draws.
        connect(window, &QQuickWindow::frameSwapped, this, [this] { if (next_frame_) finish(); }, Qt::QueuedConnection);
        connect(qApp, &QCoreApplication::aboutToQuit, this, &RetiredPage::finish);
        QTimer::singleShot(kLongestWaitMs, this, &RetiredPage::finish);
        window->update();
    }
    ~RetiredPage() override {
        if (due_) delete page_.data();
    }
    Q_DISABLE_COPY_MOVE(RetiredPage)

   protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched != page_ || event->type() != QEvent::DeferredDelete) return false;
        due_ = true;  // no handler of the page is running any more
        return true;
    }

   private:
    void finish() {
        if (page_) page_->removeEventFilter(this);  // not due yet: Qt deletes it when it is
        deleteLater();
    }
    static constexpr int kLongestWaitMs = 1'000;
    QPointer<QObject> page_;
    bool next_frame_ = false, due_ = false;
};

void PageIncubation::retire_after_frame(QQuickItem* page) {
    if (page == nullptr || page->window() == nullptr || !page->window()->isExposed()) return;
    retired_ = new RetiredPage(page->window(), page);
}

// A bundled font file's family, registered from the base's font resources; empty when the file is missing.
QString registered_family(const char* file) {
    return QFontDatabase::applicationFontFamilies(
               QFontDatabase::addApplicationFont(
                   QStringLiteral(":/qt/qml/EasyApplication/Gui/Resources/Fonts/") + QString::fromUtf8(file)))
        .value(0);
}
#if defined(Q_OS_WASM)
// The browser's settings file and the text last written to the page's storage.
QString& browser_settings_file() {
    static QString path;
    return path;
}
QByteArray& browser_settings_stored() {
    static QByteArray text;
    return text;
}
#endif

// ADR-0031 §3, §6: today's settings.ini carried over into the one store. Only a key the store does not hold is copied,
// so a key is carried once and never overwritten, and the old file is left as it is. The keys that moved go to their new
// groups.
[[maybe_unused]] void carry_over_settings(const QString& old_file, const QString& store_file) {
    if (!QFile::exists(old_file)) {
        return;
    }
    QSettings store(store_file, QSettings::IniFormat);
    const QSettings old(old_file, QSettings::IniFormat);
    for (const QString& key : old.allKeys()) {
        QString to = key;
        QVariant value = old.value(key);
        if (key == QLatin1String("Edi.Preferences/newProjectSuRule")) {
            to = QStringLiteral("Projects/newProjectSuRule");
        } else if (key == QLatin1String("Edi.Preferences/newReportLibraries")) {
            to = QStringLiteral("Projects/newReportLibraries");
            if (value.toString() == QLatin1String("true") || value.toString() == QLatin1String("false")) {
                value = value.toBool() ? QStringLiteral("embedded") : QStringLiteral("online");
            }
        } else if (key == QLatin1String("Edi.RecentProjects/projectPaths")) {
            to = QStringLiteral("Projects/recent");
        } else if (key == QLatin1String("analysis/scanPatternUpdates")) {
            to = QStringLiteral("Analysis/scanPatternUpdates");
        }
        if (!store.contains(to)) {
            store.setValue(to, value);
        }
    }
    store.sync();
}

// The settings file configure_engine chose, which the app's own C++ settings read and write too.
QString& configured_settings_file() {
    static QString file;
    return file;
}

// Set by use_fresh_settings(): the process-lifetime directory a demo or a test run keeps its settings in.
QString& fresh_config_dir() {
    static QString dir;
    return dir;
}
// Set by select_freetype_engine(): the platform specification the QGuiApplication starts from.
QByteArray& platform_spec() {
    static QByteArray spec;
    return spec;
}
}  // namespace

// The engine's own, also while another controller builds its pages.
static PageIncubation* page_incubation(const QQmlEngine* engine) {
    if (engine == nullptr) return nullptr;
    for (QObject* const child : engine->children())
        if (auto* pages = dynamic_cast<PageIncubation*>(child)) return pages;
    return nullptr;
}
void add_workflow_page(QObject* loader) {
    if (auto* pages = page_incubation(qmlEngine(loader))) pages->add_page(loader);
}
void add_later_tab(QObject* loader) {
    if (auto* pages = page_incubation(qmlEngine(loader))) pages->add_tab(loader);
}
void retire_page_after_frame(QObject* page) {
    if (page == nullptr) return;  // not built yet
    if (auto* pages = page_incubation(qmlEngine(page))) pages->retire_after_frame(qobject_cast<QQuickItem*>(page));
}
int page_slices(const QQmlEngine* engine) {
    const auto* pages = page_incubation(engine);
    return pages != nullptr ? pages->slices() : 0;
}
void leave_unfinished_pages(QObject* engine) {
    const auto* qml = qobject_cast<QQmlEngine*>(engine);
    auto* pages = page_incubation(qml);
    if (pages == nullptr) return;
    pages->delete_unfinished();
    // Nothing is held back where another controller builds the pages.
    if (qml->incubationController() == pages) pages->start_next_project();
}

static void configure_engine_settings(QQmlEngine& engine) {
    // A controller drives one engine; QObject parenting owns it until this engine retires.
    engine.setIncubationController(new PageIncubation(&engine));
    // The base's Settings objects write here (Globals/Vars.qml `pySettingsPath`); without it they would
    // point inside the read-only module resources. A demo or a test run uses its fresh directory.
    const QString config_dir = fresh_config_dir().isEmpty()
                                   ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                                   : fresh_config_dir();
    QDir().mkpath(config_dir);
    // ADR-0031 §3: the one store, QSettings' ini file of the user scope (organisation and application
    // EasyDiffraction), with today's settings.ini carried over once; a demo or a test run's user scope is its fresh
    // folder (use_fresh_settings), and the browser keeps its storage.
    QString settings_file = QDir(config_dir).filePath(QStringLiteral("settings.ini"));
#if !defined(Q_OS_WASM)
    const QString legacy = settings_file;
    settings_file = settings_store_path();
    QDir().mkpath(QFileInfo(settings_file).absolutePath());
    carry_over_settings(legacy, settings_file);
#endif
#if defined(Q_OS_WASM)
    // Once per process: touchpad scrolling as the desktop's (WheelGestures above).
    static WheelGestures* const gestures = [] {
        auto* filter = new WheelGestures(QCoreApplication::instance());
        QCoreApplication::instance()->installEventFilter(filter);
        return filter;
    }();
    static_cast<void>(gestures);
    if (fresh_config_dir().isEmpty()) {
        if (char* stored = edi_settings_load()) {
            QFile file(settings_file);
            if (file.open(QIODevice::WriteOnly)) {
                file.write(stored);
            }
            std::free(stored);
        }
        // The base's Settings write the file on their own schedule; a check per second keeps the stored copy
        // at most a second behind it, and a preference that must survive a reload stores it at once
        // (store_settings_now).
        browser_settings_file() = settings_file;
        auto* timer = new QTimer(&engine);
        timer->setInterval(1000);
        QObject::connect(timer, &QTimer::timeout, timer, [] { store_settings_now(); });
        timer->start();
    }
#endif
    configured_settings_file() = settings_file;
    engine.rootContext()->setContextProperty(QStringLiteral("pySettingsPath"),
                                             QUrl::fromLocalFile(settings_file).toString());
    engine.rootContext()->setContextProperty(QStringLiteral("pyIsTestMode"), false);
}

QString settings_file_path() { return configured_settings_file(); }

QString settings_organisation() { return QStringLiteral("EasyDiffraction"); }

QString legacy_settings_organisation() { return QStringLiteral("EasyScience"); }

QString settings_store_path() {
    const QSettings store(QSettings::IniFormat, QSettings::UserScope, settings_organisation(),
                          QStringLiteral("EasyDiffraction"));
    return store.fileName();
}

void migrate_legacy_settings() {
#if !defined(Q_OS_WASM)
    if (!fresh_config_dir().isEmpty()) {
        return;
    }
    const QString store = settings_store_path();
    const QString legacy = QSettings(QSettings::IniFormat, QSettings::UserScope, legacy_settings_organisation(),
                                     QStringLiteral("EasyDiffraction"))
                               .fileName();
    if (QFileInfo(store).size() == 0 && QFileInfo(legacy).size() > 0) {
        QDir().mkpath(QFileInfo(store).absolutePath());
        QFile::remove(store);
        if (!QFile::copy(legacy, store)) {
            qWarning("cannot carry the settings over from %s", qPrintable(legacy));
        }
    }
    // The folders QStandardPaths names after the organisation: assistant data, logs and the older settings.ini.
    const QList<QStandardPaths::StandardLocation> locations = {
        QStandardPaths::AppLocalDataLocation, QStandardPaths::AppDataLocation, QStandardPaths::AppConfigLocation};
    QStringList current;
    for (const auto location : locations) {
        current.append(QStandardPaths::writableLocation(location));
    }
    const QString organisation = QCoreApplication::organizationName();
    QCoreApplication::setOrganizationName(legacy_settings_organisation());
    QStringList old;
    for (const auto location : locations) {
        old.append(QStandardPaths::writableLocation(location));
    }
    QCoreApplication::setOrganizationName(organisation);
    for (qsizetype i = 0; i < current.size(); ++i) {
        if (old[i].isEmpty() || current[i].isEmpty() || old[i] == current[i] || QFileInfo::exists(current[i]) ||
            !QFileInfo(old[i]).isDir()) {
            continue;
        }
        QDir().mkpath(QFileInfo(current[i]).absolutePath());
        if (!QDir().rename(old[i], current[i])) {
            qWarning("cannot move %s to %s", qPrintable(old[i]), qPrintable(current[i]));
        }
    }
#endif
}

void store_settings_now() {
#if defined(Q_OS_WASM)
    if (browser_settings_file().isEmpty()) {
        return;  // a demo or a test run, or the engine is not configured yet
    }
    QFile file(browser_settings_file());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QByteArray text = file.readAll();
    if (text != browser_settings_stored()) {
        edi_settings_store(text.constData());
        browser_settings_stored() = text;
    }
#endif
}

namespace {
struct SessionBinding final : QObject {
    explicit SessionBinding(QQmlEngine& engine, Session* object) : QObject(&engine), session(object) {}
    Session* session;
};
SessionBinding* session_binding(QQmlEngine& engine) {
    for (auto* child : engine.children()) if (auto* binding = dynamic_cast<SessionBinding*>(child)) return binding;
    return nullptr;
}
}
void configure_engine(QQmlEngine& engine, std::unique_ptr<Session> session) {
    if (!session || session->parent() || session->thread() != engine.thread() ||
        engine.thread() != QThread::currentThread() || session->engine_bound_ || session_binding(engine))
        throw std::invalid_argument("Invalid or repeated per-engine Session composition");
    auto* object = session.get();
    auto binding = std::make_unique<SessionBinding>(engine, object);
    object->setParent(&engine);
    object->engine_bound_ = true;
    QJSEngine::setObjectOwnership(object, QJSEngine::CppOwnership);
    // The engine owns both from here (the session as its child, the binding through its destroyed signal).
    (void)session.release();  // NOLINT(bugprone-unused-return-value)
    (void)binding.release();  // NOLINT(bugprone-unused-return-value)
    configure_engine_settings(engine);
}
void configure_engine(QQmlEngine& engine) { configure_engine(engine, AssistantWorkReportOptions{}); }
void configure_engine(QQmlEngine& engine, AssistantWorkReportOptions options) {
    if (session_binding(engine) || engine.thread() != QThread::currentThread())
        throw std::invalid_argument("Repeated or wrong-thread engine configuration");
    configure_engine(engine, std::make_unique<Session>(nullptr, options));
}
Session* Session::create(QQmlEngine* engine, QJSEngine* script_engine) {
    if (!engine || static_cast<QJSEngine*>(engine) != script_engine || engine->thread() != QThread::currentThread()) {
        if (script_engine) script_engine->throwError(QStringLiteral("Session requires its configured owner engine"));
        return nullptr;
    }
    const auto* binding = session_binding(*engine);
    if (!binding || !binding->session || binding->session->thread() != engine->thread()) {
        if (!binding) new SessionBinding(*engine, nullptr);
        script_engine->throwError(QStringLiteral("Configure this engine before resolving edi Session"));
        return nullptr;
    }
    return binding->session;
}

QFont bundled_text_font(QFont font) {
    font.setStyleStrategy(static_cast<QFont::StyleStrategy>(font.styleStrategy() | QFont::NoFontMerging));
    // With merging off, Qt uses its first resolved engine for every script of this font.
    (void)QFontMetricsF(font).height();
    return font;
}

void use_design_font() {
    QQuickWindow::setTextRenderType(QQuickWindow::QtTextRendering);
    const QString family = registered_family("PT_Sans/EdiSans-Regular.ttf");
    if (family.isEmpty()) {
        qWarning("edi_app: the design font Edi Sans is missing from the module resources");
        return;
    }
    registered_family("PT_Mono/EdiMono-Regular.ttf");
    // Both text families carry the fallback glyphs in the bundled faces (ADR-0015 §10).
    QFont font(family);
    font.setHintingPreference(QFont::PreferNoHinting);
    QGuiApplication::setFont(bundled_text_font(font));
}

QString fresh_settings_dir() { return fresh_config_dir(); }

QString app_local_data_location() {
    auto path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
#if defined(Q_OS_MACOS)
    if (const auto* account = getpwuid(getuid()); account != nullptr && account->pw_dir != nullptr) {
        const auto system = QDir::cleanPath(QString::fromLocal8Bit(account->pw_dir));
        const auto home = QDir::cleanPath(QDir::homePath());
        if (home != system && path.startsWith(system + QLatin1Char('/'))) return home + path.mid(system.size());
    }
#endif
    return path;
}

void use_fresh_settings() {
    static QTemporaryDir dir;  // removed at exit
    // A directory that could not be created has an empty path, which configure_engine() would read as
    // "the user's own settings": refuse instead, before any settings path is published or QML loads.
    if (!dir.isValid()) {
        qFatal("edi_app: cannot create a fresh settings directory for this demo or test run (%s); refusing "
               "to run on the user's own settings",
               qPrintable(dir.errorString()));
    }
    fresh_config_dir() = dir.path();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
}

void finish_each_garbage_collection() {
    if (qEnvironmentVariableIsEmpty("QV4_GC_TIMELIMIT")) qputenv("QV4_GC_TIMELIMIT", "0");
}

void select_freetype_engine(int argc, char** argv) {
    // A -platform argument outranks QT_QPA_PLATFORM, and Qt removes it from the arguments: it is kept as
    // given, for require_freetype_engine() to judge.
    for (int i = 1; i + 1 < argc; ++i) {
        if (qstrcmp(argv[i], "-platform") == 0 || qstrcmp(argv[i], "--platform") == 0) {
            platform_spec() = argv[i + 1];
        }
    }
    if (!platform_spec().isEmpty()) {
        return;
    }
    QByteArray platform = qgetenv("QT_QPA_PLATFORM");
#if defined(Q_OS_MACOS)
    if (platform.isEmpty()) {
        platform = "cocoa";
    }
#elif defined(Q_OS_WIN)
    // Dark window frames: Qt draws the title bar's buttons itself (main.cpp), and with them gives minimise and
    // maximise a subtle light-on-dark hover in dark mode instead of a light one. Not when a platform was chosen.
    if (platform.isEmpty()) {
        platform = "windows:darkmode=2";
    }
#endif
    if (platform.isEmpty()) {
        return;  // Linux (xcb, wayland): FreeType through fontconfig already
    }
    QList<QByteArray> parts = platform.split(':');  // "<name>[:<option>]..."
    const QByteArray& name = parts.constFirst();
    if ((name == "cocoa" || name == "windows") && !platform.contains("fontengine=")) {
        parts.append("fontengine=freetype");
    }
    platform_spec() = parts.join(':');
    qputenv("QT_QPA_PLATFORM", platform_spec());
}

void require_freetype_engine() {
    // Public means only, no Qt private API: the platform in use must have been started with the FreeType
    // engine. On Linux every platform draws with FreeType. On macOS and Windows only cocoa and windows take
    // fontengine=freetype, so another platform (macOS offscreen is CoreText-only), or a -platform argument
    // without the option, fails here. That FreeType then renders the glyphs is the UI test's to prove: it
    // compares them with the committed images (ADR-0015 §10).
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    const QString name = QGuiApplication::platformName();
    const QList<QByteArray> started = platform_spec().split(':');
    const bool freetype = (name == QLatin1String("cocoa") || name == QLatin1String("windows")) &&
                          started.constFirst() == name.toLatin1() && started.contains("fontengine=freetype");
    if (!freetype) {
        qFatal("edi_app: text must render with Qt's FreeType font engine (owner decision, ADR-0015), but the "
               "'%s' platform was started as '%s', without fontengine=freetype; run on cocoa or windows",
               qPrintable(name), platform_spec().constData());
    }
#endif
}

}  // namespace edi_app

QFont ApplicationInfo::bundledFont(const QString& family, int pixels, const QString& style, int weight) const {
    QFont font = QGuiApplication::font();
    if (!family.isEmpty()) font.setFamily(family);
    font.setPixelSize(pixels);
    font.setWeight(static_cast<QFont::Weight>(weight));
    font.setStyleName(style);
    return edi_app::bundled_text_font(font);
}

bool ApplicationInfo::hasUncoveredText(const QString& text, const QFont& font) const {
    const auto face = QRawFont::fromFont(font);
    for (const auto code : text.toUcs4()) {
        if (!face.supportsCharacter(code)) return true;
    }
    return false;
}
