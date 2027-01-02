// Tests-owned real edi.app owner host. Services never replace the VM/controller/editor.
#include "fixture_services.hpp"
#include "project_folder_lock.hpp"
#include "session.hpp"
#include "../../../unit/app/e11_t5_a2a_phase_adapter.hpp"
#include "assistant_view_model.hpp"
#include "assistant_history.hpp"
#include "fit_view_model.hpp"
#include <map>
#include <QSet>
#include <QAbstractItemModel>
#include <QMap>
#include "assistant_markdown.hpp"
#include "experiment_view_model.hpp"
#include "parameter_table_model.hpp"
#include "parameter_item.hpp"
#include "report_view_model.hpp"
#include "edi/assistant_limits.hpp"
#include <vector>
#include <QAbstractTextDocumentLayout>
#include <QTextTable>
#include <QTextBlock>
#include <QTextFragment>
#include <QTextImageFormat>
#include <QImage>
#include <QFontMetricsF>
#include <QTextLayout>
#include "assistant_native_tools.hpp"
#include "assistant_outgoing.hpp"
#include <algorithm>
#include <functional>
#include <atomic>
#include <cmath>
#include <limits>
#include "codex_agent.hpp"
#include "assistant_guard_launch.hpp"
#include <chrono>
#include <cstdio>
#include <type_traits>
#include <optional>
#include <utility>
#include "engine_setup.hpp"
#include "edi/io.hpp"
#include "edi/version.hpp"
#include "edi/worker.hpp"
#include "example_list_model.hpp"
#include <condition_variable>
#include <mutex>
#include <filesystem>
#include "edi/background_estimate.hpp"
#include "edi/parameter_walk.hpp"
#include "../../../../core/src/assistant_skills.hpp"
#if defined(__linux__)
#pragma push_macro("slots")
#undef slots
#include "../../../../core/src/fit_policy.hpp"
#pragma pop_macro("slots")
#endif
#include <new>
#include <QDesktopServices>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QDirIterator>
#include <QGuiApplication>
#include <QSettings>
#include <QJSValue>
#include <QWheelEvent>
#include <QClipboard>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QSocketNotifier>
#include <cerrno>
#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif
#include <QFile>
#include <QDir>
#include <QJsonValue>
#include <QVariant>
#include <QMetaMethod>
#include <QMetaProperty>
#include <QPointer>
#include <QQmlError>
#include <QScopeGuard>
#include <cstdlib>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlComponent>
#include <set>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTimer>
#include <QTextDocument>
#include <QUuid>
#include <QtQml/qqmlextensionplugin.h>
#include <QtTest/QTest>
#include <QtTest/QSignalSpy>

namespace edi_app {
// One explicitly authorized friend, defined only in this tests-owned carrier.
struct CodexAgentTestAccess {
    static Object usageQueue(const CodexAgent& agent){
        Array usage,account,issued,turns;
        for(auto i=agent.pending_.constBegin();i!=agent.pending_.constEnd();++i){
            if(i.value()=="account/rateLimits/read")usage.append(i.key());
            if(i.value()=="account/read")account.append(i.key());
            if(i.value()=="turn/start")turns.append(i.key());
        }
        for(const auto& id:agent.optional_usage_ids_)issued.append(id);
        return {{"generation",QString::number(agent.generation_)},{"clock_ms",static_cast<double>(agent.clock_.elapsed())},
            {"pending_usage_ids",usage},{"pending_account_read_ids",account},{"pending_turn_start_ids",turns},{"issued_optional_ids",issued},
            {"deferred_required_bytes",agent.deferred_required_.size()},
            {"optional_queued_bytes",static_cast<double>(agent.optional_queued_bytes_)},
            {"failure_active",agent.failureActive()},{"original_optional_deadline_ms",static_cast<double>(edi::assistant::Limits::http_json_ms)}};
    }
    static bool expiredAt(const CodexAgent& agent,qint64 now){return agent.operationExpired(now);}
    static qint64 future(const CodexAgent& agent){return std::max(agent.operation_start_,agent.last_activity_)+std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::hours(24)).count();}
    static Object timing(const CodexAgent& agent){return {{"active",agent.operation_start_>=0},{"total_ms",static_cast<double>(agent.total_ms_)},{"idle_ms",static_cast<double>(agent.idle_ms_)},{"expired_after_day",expiredAt(agent,future(agent))}};}
    static void receive(CodexAgent& agent,const Object& value){agent.receive(QJsonDocument(value).toJson(QJsonDocument::Compact));}
    static bool expireIssuedControl(CodexAgent& agent,const QString& id){
        if(!agent.pending_.contains(id)||!agent.pending_deadlines_.contains(id))return false;
        agent.pending_deadlines_[id]=0;agent.checkDeadline();return agent.failureActive();
    }
};
}
static_assert(!std::is_default_constructible_v<edi_app::Session>, "E11 I5 QML must resolve the prepared per-engine Session factory");
Q_IMPORT_QML_PLUGIN(edi_appPlugin)
// Passively observe the original window's mouse input and its focused editor's
// actual key/IME delivery. InputMethod is sent directly to the editor, not the window.
class UiInputObserver final:public QObject {
public:
    QPointer<QQuickWindow> window;
    std::function<void(const QString&,QEvent*)> observe;
    bool eventFilter(QObject* receiver,QEvent* event) override {
        QString kind;
        const bool mouse=event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonRelease;
        const bool keyboard=event->type()==QEvent::KeyPress || event->type()==QEvent::InputMethod;
        if(!window || (!mouse && !keyboard))return false;
        if(mouse && receiver!=window)return false;
        if(keyboard) {
            auto* focus=QGuiApplication::focusObject();
            auto* item=qobject_cast<QQuickItem*>(focus);
            if(receiver!=focus || !item || item->window()!=window)return false;
        }
        if(event->type()==QEvent::MouseButtonPress)kind="mouse_press";
        else if(event->type()==QEvent::MouseButtonRelease)kind="mouse_release";
        else if(event->type()==QEvent::KeyPress)kind="key_press";
        else if(event->type()==QEvent::InputMethod)kind="input_method";
        if(!kind.isEmpty() && observe)observe(kind,event);
        return false;
    }
};
// Opt-in diagnostic receipts only; never send an input or settle the event loop.
class PassiveDispatchTrace final {
    QObject receiver_;
    QFile file_;
    QElapsedTimer clock_;
    QList<QPointer<edi_app::CodexAgent>> agents_;
    std::vector<QMetaObject::Connection> connections_;
    quint64 records_ = 0, clicks_ = 0, active_click_ = 0;
    bool failed_ = false, truncated_ = false;
    static constexpr quint64 record_limit = 4096;
    static constexpr int chain_limit = 32;
    static QString identity(QObject* object) {
        return object ? QString::number(reinterpret_cast<quintptr>(object), 16) : QString();
    }
    static Object object_info(QObject* object) {
        if (!object) return {{"alive", false}};
        return {{"alive", true}, {"identity", identity(object)},
                {"name", object->objectName().left(128)},
                {"class", QString::fromLatin1(object->metaObject()->className()).left(128)}};
    }
    static Array rect(const QRectF& value) { return {value.x(), value.y(), value.width(), value.height()}; }
    static Object item_info(QQuickItem* item, QQuickWindow* window) {
        auto out = object_info(item);
        if (!item) return out;
        out["visible"] = item->isVisible(); out["enabled"] = item->isEnabled();
        out["clip"] = item->clip(); out["opacity"] = item->opacity(); out["z"] = item->z();
        out["local_rect"] = rect(QRectF(0, 0, item->width(), item->height()));
        out["bounding_rect"] = rect(item->boundingRect());
        out["window_rect"] = rect(item->mapRectToScene(QRectF(0, 0, item->width(), item->height())));
        out["same_window"] = item->window() == window;
        out["active_focus"] = item->hasActiveFocus();
        out["containment_mask"] = item->containmentMask() != nullptr;
        return out;
    }
    static Object readiness(QObject* object) {
        // Declared public readiness only; no text, model, payload or arbitrary getter enumeration.
        const QPointer<QObject> original(object);
        Object out;
        for (const char* name : {"preparing", "pageWanted", "current", "assistantCovered",
                                 "moving", "movingHorizontally", "movingVertically",
                                 "flicking", "running", "transitionRunning", "status"}) {
            if (!original) break;
            const int index = original->metaObject()->indexOfProperty(name);
            if (index < 0) continue;
            const auto value = original->metaObject()->property(index).read(original);
            if (value.metaType().id() == QMetaType::Bool) out[name] = value.toBool();
            else if (value.metaType().id() == QMetaType::Int || value.metaType().flags().testFlag(QMetaType::IsEnumeration))
                out[name] = value.toInt();
        }
        return out;
    }
public:
    bool open(const QString& path) {
        if (!QFileInfo(path).isAbsolute()) return false;
        file_.setFileName(path);
        if (!file_.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
        if (!file_.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) { file_.close(); return false; }
        clock_.start();
        write("capture_started", {{"format", 1}, {"clock", "QElapsedTimer monotonic"},
                                  {"record_limit", static_cast<int>(record_limit)}, {"chain_limit", chain_limit}});
        return healthy();
    }
    ~PassiveDispatchTrace() {
        for (const auto& connection : connections_) QObject::disconnect(connection);
        if (file_.isOpen()) write("capture_finished", {{"io_failed", failed_}, {"truncated", truncated_}}, true);
    }
    bool healthy() const { return !failed_ && !truncated_; }
    void write(const char* event, Object row = {}, bool final = false) {
        if (!file_.isOpen() || failed_) return;
        if (!final && records_ >= record_limit) { truncated_ = true; return; }
        row["event"] = QString::fromLatin1(event);
        row["ordinal"] = QString::number(++records_);
        row["monotonic_ns"] = QString::number(clock_.nsecsElapsed());
        row["click"] = QString::number(active_click_);
        const auto bytes = QJsonDocument(row).toJson(QJsonDocument::Compact) + '\n';
        if (file_.write(bytes) != bytes.size() || !file_.flush()) failed_ = true;
    }
    void watch(edi_app::AssistantViewModel* owner) {
        if (!owner || !healthy()) return;
        agents_.erase(std::remove_if(agents_.begin(), agents_.end(), [](const auto& value) { return !value; }), agents_.end());
        for (auto* agent : owner->findChildren<edi_app::CodexAgent*>(QString(), Qt::FindDirectChildrenOnly)) {
            if (!healthy()) return;
            if (std::any_of(agents_.begin(), agents_.end(), [agent](const auto& value) { return value == agent; })) continue;
            if (agents_.size() >= 16) { truncated_ = true; return; }
            agents_.append(agent);
            const QString id = identity(agent);
            write("transport_watch_started", {{"agent_identity", id}});
            connections_.push_back(QObject::connect(agent, &edi_app::CodexAgent::event, &receiver_,
                [this, id](const QString& method, const QJsonObject&) {
                    if (method == "turn/completed") write("provider_turn_completed_receipt", {{"agent_identity", id}});
                    else if (method == "turn/started") write("provider_turn_started_receipt", {{"agent_identity", id}});
                    else if (method == "error") write("provider_error_receipt", {{"agent_identity", id}});
                }, Qt::DirectConnection));
            connections_.push_back(QObject::connect(agent, &edi_app::CodexAgent::failed, &receiver_,
                [this, id](const QString&) { write("transport_failed_receipt", {{"agent_identity", id}}); }, Qt::DirectConnection));
        }
    }
    void snapshot(const char* event, QQuickItem* target, QQuickWindow* window, const QPoint& point) {
        const QPointer<QQuickWindow> original_window(window);
        const QPointer<QQuickItem> original(target);
        Array chain;
        QPointer<QQuickItem> parent = original;
        for (int depth = 0; parent && depth < chain_limit; ++depth) {
            const QPointer<QQuickItem> current = parent;
            auto row = item_info(current, original_window);
            row["readiness"] = readiness(current);
            if (current) {
                const auto local = current->mapFromScene(QPointF(point));
                row["point_local"] = Array{local.x(), local.y()};
                row["clip_rect"] = rect(current->clipRect());
                parent = current->parentItem();
            } else parent.clear();
            chain.append(row);
        }
        auto target_row = item_info(original, original_window);
        if (original) {
            const auto local = original->mapFromScene(QPointF(point));
            target_row["intended_local"] = Array{local.x(), local.y()};
        }
        Object row{{"target", target_row}, {"ancestor_chain", chain}, {"chain_truncated", bool(parent)},
                   {"intended_window_point", Array{point.x(), point.y()}},
                   {"window", object_info(original_window)}, {"window_active", original_window && original_window->isActive()},
                   {"qt_focus_object", object_info(QGuiApplication::focusObject())},
                   {"active_focus_item", object_info(original_window ? original_window->activeFocusItem() : nullptr)},
                   {"mouse_grabber_item", object_info(original_window ? original_window->mouseGrabberItem() : nullptr)}};
        if (original_window) row["window_size"] = Array{original_window->width(), original_window->height()};
        write(event, row);
    }
    void mouse_receipt(QEvent* event, QQuickWindow* window) {
        if (!event || (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseButtonRelease)) return;
        const auto* mouse = static_cast<QMouseEvent*>(event);
        write(event->type() == QEvent::MouseButtonPress ? "window_press_receipt" : "window_release_receipt",
              {{"position", Array{mouse->position().x(), mouse->position().y()}},
               {"button", static_cast<int>(mouse->button())}, {"window_active", window && window->isActive()},
               {"active_focus_item", object_info(window ? window->activeFocusItem() : nullptr)},
               {"mouse_grabber_item", object_info(window ? window->mouseGrabberItem() : nullptr)}});
    }
    void begin_click() { active_click_ = ++clicks_; }
    void end_click() { active_click_ = 0; }
};

// Finite property-notice observers for same-owner restoration/consent reentry.
// Read the actual getters at their real notifiers; never emit/copy an app signal.
class NativePropertyNotice final : public QObject {
    Q_OBJECT
    QPointer<QObject> owner_;
    QMetaProperty property_;
    QVariant last_;

   public:
    QString name;
    Array events;
    bool duplicate = false;
    NativePropertyNotice(QObject* owner, const char* property, QObject* parent)
        : QObject(parent), owner_(owner), name(QString::fromUtf8(property)) {
        const int index = owner->metaObject()->indexOfProperty(property);
        if (index < 0) throw std::runtime_error("required actual AVM property missing");
        property_ = owner->metaObject()->property(index);
        if (!property_.hasNotifySignal())
            throw std::runtime_error("new dedicated AVM notifier precondition missing");
        if (property_.notifySignal().name() != name.toUtf8() + "Changed")
            throw std::runtime_error("declared dedicated AVM notifier name missing");
        last_ = property_.read(owner);
        const auto slot = metaObject()->method(metaObject()->indexOfSlot("announced()"));
        if (!QObject::connect(owner, property_.notifySignal(), this, slot, Qt::DirectConnection))
            throw std::runtime_error("actual AVM property observation did not connect");
    }
    int signalIndex() const { return property_.notifySignalIndex(); }
    Object snapshot() const {
        return {
            {"name", name},
            {"events", events},
            {"duplicate", duplicate},
            {"last_announced", QJsonValue::fromVariant(last_)},
            {"current", owner_ ? QJsonValue::fromVariant(property_.read(owner_)) : QJsonValue()},
            {"owner_alive", !owner_.isNull()}};
    }
   private slots:
    void announced() {
        if (!owner_) return;
        const auto current = property_.read(owner_);
        duplicate = duplicate || (!events.isEmpty() && current == last_);
        last_ = current;
        events.append(QJsonValue::fromVariant(current));
    }
};
class NativeNotificationReentry final : public QObject {
    Q_OBJECT
    QPointer<edi_app::AssistantViewModel> original_;
    std::vector<NativePropertyNotice*> properties_;
    std::function<bool()> current_;
    std::function<void()> destroy_;
    QString mode_, action_, replacement_;
    Object entered_;
    bool fired_ = false;

   public:
    NativeNotificationReentry(edi_app::AssistantViewModel* owner, QString mode, QString action,
                              QString replacement, std::function<bool()> current,
                              std::function<void()> destroy)
        : original_(owner),
          current_(std::move(current)),
          destroy_(std::move(destroy)),
          mode_(std::move(mode)),
          action_(std::move(action)),
          replacement_(std::move(replacement)) {
        QSet<int> seen;
        for (const auto* name : {"sessionDraft", "contextConsentRequired",
                                 "contextConsentIdentity", "contextApprovalBlocked"}) {
            auto* notice = new NativePropertyNotice(owner, name, this);
            if (seen.contains(notice->signalIndex()))
                throw std::runtime_error("unrelated actual AVM properties share a notifier");
            seen.insert(notice->signalIndex());
            properties_.push_back(notice);
        }
        if (mode_ == "draft") {
            QObject::connect(
                owner, &edi_app::AssistantViewModel::sessionDraftRestored, this,
                [this](const QString& thread, const QString& text) {
                    if (fired_) return;
                    fired_ = true;
                    entered_ = {
                        {"thread", thread},
                        {"restored_text", text},
                        {"getter_before", original_ ? original_->sessionDraft() : QString()},
                        {"same_owner_before", current_()}};
                    if (action_ == "delete")
                        destroy_();
                    else if (original_)
                        original_->setSessionDraft(replacement_);
                    entered_["same_owner_after"] = current_();
                },
                Qt::DirectConnection);
        } else {
            QObject::connect(
                owner, &edi_app::AssistantViewModel::contextPreviewChanged, this,
                [this] {
                    if (fired_ || !original_ || !original_->contextConsentRequired()) return;
                    fired_ = true;
                    entered_ = {{"required_before", original_->contextConsentRequired()},
                                {"connected_before", original_->connected()},
                                {"same_owner_before", current_()}};
                    if (action_ == "delete")
                        destroy_();
                    else
                        original_->signIn();  // existing public connected-owner consent entrance
                    entered_["same_owner_after"] = current_();
                },
                Qt::DirectConnection);
        }
    }
    Object snapshot() const {
        Array properties;
        for (const auto* notice : properties_) properties.append(notice->snapshot());
        return {{"mode", mode_},     {"action", action_},        {"fired", fired_},
                {"entry", entered_}, {"same_owner", current_()}, {"properties", properties}};
    }
};
class UrlObserver:public QObject {
    Q_OBJECT
public:
    QTcpServer images;
    int image_requests=0;
    Array activated;
    bool files_observed=false;
    UrlObserver() {
        if(!images.listen(QHostAddress::LocalHost,0)) throw std::runtime_error("isolated image observation listener unavailable");
        QObject::connect(&images,&QTcpServer::newConnection,this,[this]{
            while(auto* socket=images.nextPendingConnection()) {
                ++image_requests;
                QObject::connect(socket,&QTcpSocket::readyRead,socket,[socket]{
                    socket->readAll();socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                });
                QObject::connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            }
        });
        QDesktopServices::setUrlHandler("http",this,"activate");
        QDesktopServices::setUrlHandler("https",this,"activate");
    }
    ~UrlObserver() {QDesktopServices::unsetUrlHandler("http");QDesktopServices::unsetUrlHandler("https");if(files_observed)QDesktopServices::unsetUrlHandler("file");}
public slots:
    void activate(const QUrl& url) {activated.push_back(url.toString(QUrl::FullyEncoded));}
};
// Passive receiver for the original TextEdit signal, never an emitted input.
class OriginalLinkActivationObserver final:public QObject {
    Q_OBJECT
public:
    Array activations;
    QString original_row;
    std::function<bool()> original_current;
public slots:
    void activated(const QString& href) {
        activations.append(Object{{"href",href},{"row_id",original_row},
            {"original_owner_current",original_current && original_current()}});
    }
};
void drain(int milliseconds=30) {
    QElapsedTimer timer;timer.start();
    do {QCoreApplication::processEvents(QEventLoop::AllEvents,1);} while(timer.elapsed()<milliseconds);
}
std::vector<QObject*> objects(QObject* root) {
    std::vector<QObject*> result;
    std::set<QObject*> visited;
    std::function<void(QObject*)> visit=[&](QObject* object) {
        if(!object || !visited.insert(object).second) return;
        result.push_back(object);
        for(auto* child:object->children()) visit(child);
        if(auto* item=qobject_cast<QQuickItem*>(object)) for(auto* child:item->childItems()) visit(child);
    };
    visit(root);return result;
}
QVariantMap native_fit_values(edi::Project& project) {
    QVariantMap result;
    for (const auto& entry : edi::parameter_entries(project))
        result.insert(QString::fromStdString(entry.path), double(entry.parameter->value));
    for (const auto& entry : edi::model_descriptors(project))
        result.insert(QString::fromStdString(entry.path), entry.value);
    return result;
}

#if defined(__linux__)
#define EDI_SOLVER_SINGLE "_ZN3edi7Project3fitERKSt8functionIFvRKNS_15IterationRecordEEERKS1_IFvRKNS_11FitPreambleEEERKS1_IFbvEE"
#define EDI_SOLVER_JOINT "_ZN3edi7Project9fit_jointERKSt8functionIFvRKNS_15IterationRecordEEERKS1_IFvRKNS_11FitPreambleEEERKS1_IFbvEE"
#define EDI_SOLVER_INDEPENDENT "_ZN3edi6detail29fit_experiments_independentlyERNS_7ProjectERKSt8functionIFvRKNS_15IterationRecordEEERKS3_IFvRKNS_11FitPreambleEEERKS3_IFbvEESt8optionalImENS0_19IndependentProgressE"

namespace {
std::atomic<bool> trace_solver{false};
std::atomic<int> active_solvers{0};
std::mutex solver_mutex;
QVariantList solver_calls;
enum class SolverControl { None, Refuse, Error, ReturnedRefusal, Hold };
SolverControl next_solver = SolverControl::None;
bool solver_held = false;
thread_local bool observing_solver = false;
std::condition_variable solver_release;
using SolverEntry = edi::FitResultBase(edi::Project*, const edi::IterationCallback&,
                                       const edi::PreambleCallback&, const edi::CancelCallback&);
using IndependentSolverEntry = edi::FitResultBase(edi::Project&, const edi::IterationCallback&,
    const edi::PreambleCallback&, const edi::CancelCallback&, std::optional<std::size_t>, edi::detail::IndependentProgress);
}

extern "C" SolverEntry real_single asm("__real_" EDI_SOLVER_SINGLE);
extern "C" SolverEntry real_joint asm("__real_" EDI_SOLVER_JOINT);
extern "C" SolverEntry observe_single asm("__wrap_" EDI_SOLVER_SINGLE);
extern "C" SolverEntry observe_joint asm("__wrap_" EDI_SOLVER_JOINT);
extern "C" IndependentSolverEntry real_independent asm("__real_" EDI_SOLVER_INDEPENDENT);
extern "C" IndependentSolverEntry observe_independent asm("__wrap_" EDI_SOLVER_INDEPENDENT);

namespace {
// The adapter's own preamble runs after provider preparation, before descent.
template<class Solver>
edi::FitResultBase observe_solver(Solver&& solve, edi::Project* project,
                                  const edi::IterationCallback& iteration,
                                  const edi::PreambleCallback& preamble,
                                  const edi::CancelCallback& cancel) {
    if (!trace_solver.load() || observing_solver) return solve(project, iteration, preamble, cancel);
    observing_solver = true;
    ++active_solvers;
    const auto leaving = qScopeGuard([] { --active_solvers; observing_solver = false; });
    SolverControl control;
    {
        std::unique_lock lock(solver_mutex);
        control = std::exchange(next_solver, SolverControl::None);
        if (control == SolverControl::Hold) {
            solver_held = true;
            if (!solver_release.wait_for(lock, std::chrono::seconds(30), [] { return !solver_held; })) {
                solver_held = false;
                throw std::runtime_error("test did not release the phase solver");
            }
        }
        if (control == SolverControl::Refuse || control == SolverControl::Error) {
            const auto fault = control == SolverControl::Refuse ? QStringLiteral("refusal") : QStringLiteral("error");
            solver_calls.append(QVariantMap{
                {QStringLiteral("values"), native_fit_values(*project)},
                {QStringLiteral("provider"), QVariantMap{}},
                {QStringLiteral("result"), native_fit_values(*project)},
                {QStringLiteral("iterations"), 0},
                {QStringLiteral("fault"), fault},
                {QStringLiteral("descent"), false}});
            if (control == SolverControl::Refuse) throw std::runtime_error("test phase solver refusal");
            edi::FitResultBase error;
            error.status = edi::FitStatus::ERROR;
            error.stopping_rule = "test_phase_solver_error";
            return error;
        }
    }
    QVariantMap entry;
    auto outcome = solve(project, iteration, [&](const edi::FitPreamble& start) {
        entry = native_fit_values(*project);
        if (preamble) preamble(start);
    }, cancel);
    QVariantMap provider;
    for (const auto& [path, value] : outcome.start)
        provider.insert(QString::fromStdString(path), value);
    QStringList datasets;
    for (const auto& bank : outcome.banks) datasets.append(QString::fromStdString(bank.name));
    if (datasets.isEmpty() && !outcome.where.empty()) datasets.append(QString::fromStdString(outcome.where));
    const auto number = [](double value) { return std::isfinite(value) ? QVariant(value) : QVariant(); };
    QVariantMap observation{
        {QStringLiteral("chi_square"), number(outcome.reduced_chi_square)},
        {QStringLiteral("rwp"), number(outcome.rwp)},
        {QStringLiteral("values"), entry}, {QStringLiteral("provider"), provider},
        {QStringLiteral("result"), native_fit_values(*project)},
        {QStringLiteral("datasets"), datasets},
        {QStringLiteral("iterations"), outcome.iterations},
        {QStringLiteral("descent"), !entry.isEmpty() && outcome.status != edi::FitStatus::CANCELLED}};
    if (control == SolverControl::ReturnedRefusal) {
        observation.insert(QStringLiteral("fault"), QStringLiteral("returned-refusal"));
        observation.insert(QStringLiteral("wss"), number(project->fit_result.objective_value.value_or(
            std::numeric_limits<double>::quiet_NaN())));
        outcome.status = edi::FitStatus::ERROR;
    }
    std::lock_guard lock(solver_mutex);
    solver_calls.append(observation);
    return outcome;
}
}
extern "C" edi::FitResultBase observe_single(edi::Project* project, const edi::IterationCallback& iteration,
                                            const edi::PreambleCallback& preamble, const edi::CancelCallback& cancel) {
    return observe_solver(real_single, project, iteration, preamble, cancel);
}
extern "C" edi::FitResultBase observe_joint(edi::Project* project, const edi::IterationCallback& iteration,
                                           const edi::PreambleCallback& preamble, const edi::CancelCallback& cancel) {
    return observe_solver(real_joint, project, iteration, preamble, cancel);
}
extern "C" edi::FitResultBase observe_independent(edi::Project& project, const edi::IterationCallback& iteration,
    const edi::PreambleCallback& preamble, const edi::CancelCallback& cancel, std::optional<std::size_t> only,
    edi::detail::IndependentProgress progress) {
    if (progress != edi::detail::IndependentProgress::Pooled)
        return real_independent(project, iteration, preamble, cancel, only, progress);
    return observe_solver([only, progress](edi::Project* input, const auto& iter, const auto& start, const auto& stop) {
        return real_independent(*input, iter, start, stop, only, progress);
    }, &project, iteration, preamble, cancel);
}
#endif

QRectF exposed_rect(QQuickItem* item);

// Tests-only readonly view of the FIRST native QObject/visual traversal above.
// No app registry, state setter, retention cache or JavaScript equality set.
class ReadOnlyAppObjects final:public QObject {
    Q_OBJECT
    const QPointer<QQuickWindow> window_;
    const QPointer<edi_app::Session> session_;

public:
    explicit ReadOnlyAppObjects(QQuickWindow* window, edi_app::Session* session, QObject* parent)
        : QObject(parent), window_(window), session_(session) {}

    Q_INVOKABLE QString buildRevision() const {
        return QString::fromLatin1(edi::build_commit());
    }

    Q_INVOKABLE bool itemCenterExposed(QQuickItem* item) const {
        return item && window_ && item->window() == window_ && item->isEnabled() &&
               exposed_rect(item).contains(item->boundingRect().center());
    }

    Q_INVOKABLE QVariantMap fitValues() const {
        auto* model = session_ ? session_->project() : nullptr;
        if (!model || !model->assistantProject()) return {};
        auto& project = *model->assistantProject();
        return native_fit_values(project);
    }

    Q_INVOKABLE QStringList fitParameterPaths() const {
        auto* model = session_ ? session_->project() : nullptr;
        if (!model || !model->assistantProject()) return {};
        QStringList paths;
        for (const auto& entry : edi::parameter_entries(*model->assistantProject()))
            if (entry.parameter) paths.append(QString::fromStdString(entry.path));
        return paths;
    }

    Q_INVOKABLE QVariantMap pendingFit() const {
        auto* model = session_ ? session_->project() : nullptr;
        if (!model) return {};
        const auto inputs = model->fit()->stagedInputs();
        if (!inputs || !inputs->project) return {};
        QStringList free, held;
        for (const auto& path : inputs->held) held.append(QString::fromStdString(path));
        for (const auto& path : inputs->free)
            free.append(QString::fromStdString(path));
        return {{QStringLiteral("values"), native_fit_values(*inputs->project)},
                {QStringLiteral("free"), free}, {QStringLiteral("held"), held},
                {QStringLiteral("stage"), QString::fromStdString(inputs->name)},
                {QStringLiteral("kind"), QString::fromStdString(inputs->kind)},
                {QStringLiteral("part"), inputs->part}};
    }

    Q_INVOKABLE bool beginSolverTrace() const {
#if defined(__linux__)
        std::lock_guard lock(solver_mutex);
        solver_calls.clear();
        next_solver = SolverControl::None;
        trace_solver.store(true);
        return true;
#else
        return false;
#endif
    }

    Q_INVOKABLE QVariantList solverCalls() const {
#if defined(__linux__)
        std::lock_guard lock(solver_mutex);
        return solver_calls;
#else
        return {};
#endif
    }

    Q_INVOKABLE bool nextSolverControl(const QString& mode) const {
#if defined(__linux__)
        std::lock_guard lock(solver_mutex);
        if (!trace_solver.load() || next_solver != SolverControl::None || solver_held) return false;
        if (mode == "refusal") next_solver = SolverControl::Refuse;
        else if (mode == "error") next_solver = SolverControl::Error;
        else if (mode == "returned-refusal") next_solver = SolverControl::ReturnedRefusal;
        else if (mode == "hold") next_solver = SolverControl::Hold;
        else return false;
        return true;
#else
        Q_UNUSED(mode);
        return false;
#endif
    }

    Q_INVOKABLE bool solverHeld() const {
#if defined(__linux__)
        std::lock_guard lock(solver_mutex);
        return solver_held;
#else
        return false;
#endif
    }

    Q_INVOKABLE bool solverActive() const {
#if defined(__linux__)
        return active_solvers.load() != 0;
#else
        return false;
#endif
    }

    Q_INVOKABLE void releaseSolver() const {
#if defined(__linux__)
        std::lock_guard lock(solver_mutex);
        solver_held = false;
        solver_release.notify_all();
#endif
    }

    Q_INVOKABLE QVariantList shownFitChat() const {
        auto* assistant = session_ ? session_->assistant() : nullptr;
        QVariantList rows;
        if (assistant == nullptr) return rows;
        auto* model = assistant->messages();
        for (int i = 0; i < model->rowCount(); ++i) {
            if (model->text(i, "kind") == "user") rows.clear();
            const auto payload = model->get(i, "payload").toJsonObject();
            const auto type = payload.value("type").toString();
            if (type == "fitSequenceStage" || type == "fitSequenceReport")
                rows.append(payload.toVariantMap());
        }
        return rows;
    }

    Q_INVOKABLE QVariantList snapshot() const {
        QVariantList result;
        if(!window_)return result;
        for(auto* object:objects(window_))result.push_back(QVariant::fromValue(object));
        return result;
    }
};
Object text_observation(QObject* object) {
    auto* item=qobject_cast<QQuickItem*>(object);
    const auto text=object->property("text").toString();
    const auto format=object->property("textFormat");
    QString shown=text;
    if(format.isValid() && format.toInt()!=Qt::PlainText &&
       (format.toInt()!=Qt::AutoText || Qt::mightBeRichText(text))) {
        QTextDocument document;
        if(format.toInt()==Qt::MarkdownText) document.setMarkdown(text);
        else document.setHtml(text);
        shown=document.toPlainText();
    }
    QStringList ancestry;
    for(auto* parent=object;parent;parent=parent->parent()) if(!parent->objectName().isEmpty()) ancestry.push_back(parent->objectName());
    return {{"text",text},{"display",shown},{"format",format.isValid()?format.toInt():-1},
            {"visible",item&&item->isVisible()},{"name",object->objectName()},
            {"ancestry",QJsonArray::fromStringList(ancestry)},
            {"width",item?item->width():0},{"height",item?item->height():0}};
}
QRectF exposed_rect(QQuickItem* item) {
    if(!item || !item->isVisible())return {};
    QRectF rect=item->boundingRect();
    for(auto* parent=item->parentItem();parent;parent=parent->parentItem())
        if(parent->clip())rect=rect.intersected(item->mapRectFromItem(parent,parent->boundingRect()));
    if(item->window())rect=rect.intersected(item->mapRectFromScene(QRectF(QPointF(),item->window()->size())));
    return rect;
}
// Property editing owns a current visible layout object, not an ink rectangle
// or a physical click-center. No input coordinate is invented by this helper.
QRectF exposed_layout_rect(QQuickItem* item) {
    if(!item || !item->isVisible())return {};
    QRectF rect(0,0,item->width(),item->height());
    for(auto* parent=item->parentItem();parent;parent=parent->parentItem())
        if(parent->clip())rect=rect.intersected(item->mapRectFromItem(parent,parent->clipRect()));
    if(item->window())rect=rect.intersected(item->mapRectFromScene(QRectF(QPointF(),item->window()->size())));
    return rect;
}
// Test-owned layout observation; the original ink exposure fields remain separate.
// No native reveal/target helper, layout setter, hit point or event turn is used.
Object parameter_interaction_row(QQuickItem* field, QQuickWindow* window) {
    if (!field || !field->objectName().startsWith("parameters.value.")) return {};
    const QPointer<QQuickItem> original_field(field);
    const QPointer<QQuickWindow> original_window(window);
    QPointer<QQuickItem> row, table;
    for (auto* parent = field->parentItem(); parent; parent = parent->parentItem()) {
        if (!row && parent->objectName().startsWith("parameters.row.")) row = parent;
        if (row && parent->objectName() == "parameters.list") {
            table = parent;
            break;
        }
    }
    Object out{{"valid", false}};
    if (!window || !row || !table || field->window() != window || row->window() != window ||
        table->window() != window)
        return out;
    const QPointer<QObject> parameter(field->property("item").value<QObject*>());
    if (!original_field || !row || !table || !parameter ||
        row->property("parameter").value<QObject*>() != parameter)
        return out;
    const QString path = parameter->property("path").toString();
    const QPointer<QQuickItem> header(table->property("headerItem").value<QQuickItem*>());
    if (!original_field || !row || !table || !parameter || !header || path.isEmpty() ||
        header->window() != window)
        return out;
    const auto rect = [](const QRectF& value) -> Array {
        return {value.x(), value.y(), value.width(), value.height()};
    };
    const auto identity = [](QObject* object) {
        return QString::number(reinterpret_cast<quintptr>(object), 16);
    };
    const auto finite = [](const QRectF& value) {
        return std::isfinite(value.x()) && std::isfinite(value.y()) &&
               std::isfinite(value.width()) && std::isfinite(value.height());
    };
    const QRectF row_rect = row->mapRectToScene(QRectF(0, 0, row->width(), row->height()));
    const QRectF field_rect = field->mapRectToScene(QRectF(0, 0, field->width(), field->height()));
    const QRectF window_rect(QPointF(), window->size());
    if (!finite(row_rect) || !finite(field_rect) || !finite(window_rect) || row_rect.isEmpty() ||
        field_rect.isEmpty())
        return out;
    QRectF visible = row_rect.intersected(window_rect);
    Array clips;
    for (auto* parent = field->parentItem(); parent; parent = parent->parentItem()) {
        if (!parent->clip()) continue;
        const auto clip = parent->mapRectToScene(parent->clipRect());
        if (!finite(clip)) return out;
        clips.append(Object{
            {"name", parent->objectName()}, {"identity", identity(parent)}, {"rect", rect(clip)}});
        visible = visible.intersected(clip);
    }
    const auto header_rect =
        header->mapRectToScene(QRectF(0, 0, header->width(), header->height()));
    const auto header_visible = header->mapRectToScene(exposed_layout_rect(header));
    const auto field_visible = field->mapRectToScene(exposed_layout_rect(field));
    if (!finite(header_rect) || !finite(header_visible) || !finite(field_visible)) return out;
    const auto header_overlap = visible.intersected(header_visible);
    const bool exposed = field->isVisible() && row->isVisible() && table->isVisible() &&
                         !visible.isEmpty() && !header_visible.contains(visible);
    const bool fully_exposed = exposed && visible == row_rect && header_overlap.isEmpty();
    const bool field_fully_exposed = field->isVisible() && field_visible == field_rect &&
                                     !field_rect.intersects(header_visible);
    if (!original_field || !original_window || !row || !table || !header || !parameter ||
        original_field->window() != original_window || !row->isAncestorOf(original_field) ||
        !table->isAncestorOf(row) ||
        original_field->property("item").value<QObject*>() != parameter ||
        row->property("parameter").value<QObject*>() != parameter)
        return out;
    out = {{"valid", true},
           {"parameter_path", path},
           {"parameter_identity", identity(parameter)},
           {"field_name", field->objectName()},
           {"field_identity", identity(field)},
           {"row_name", row->objectName()},
           {"row_identity", identity(row)},
           {"table_name", table->objectName()},
           {"table_identity", identity(table)},
           {"window_identity", identity(window)},
           {"content_y", table->property("contentY").toDouble()},
           {"row_rect", rect(row_rect)},
           {"field_rect", rect(field_rect)},
           {"window_rect", rect(window_rect)},
           {"visible_rect", rect(visible)},
           {"ancestor_clips", clips},
           {"header_rect", rect(header_rect)},
           {"header_visible_rect", rect(header_visible)},
           {"header_overlap", rect(header_overlap)},
           {"row_exposed", exposed},
           {"row_fully_exposed", fully_exposed},
           {"field_fully_exposed", field_fully_exposed}};
    return out;
}
Array model_rows(edi_app::RowTableModel* model) {
    Array result;
    for(int row=0;row<model->count();++row) {
        Object value;
        for(const auto& role:model->roleNames()) value[QString::fromUtf8(role)]=QJsonValue::fromVariant(model->get(row,QString::fromUtf8(role)));
        result.push_back(value);
    }
    return result;
}
Object pattern_inputs(const edi::PatternSource& source,const QString& id) {
    const auto column=[](const edi::PatternSource::Column& values) {
        QJsonArray result;
        if(values)for(const auto value:*values)
            result.append(std::isfinite(value)?QJsonValue(value):QJsonValue());
        return result;
    };
    Array excluded,phases;
    for(const auto& band:source.excluded)excluded.append(Array{band.x_min,band.x_max});
    for(const auto& phase:source.phases)phases.append(Object{
        {"phase_id",QString::fromStdString(phase.structure_id)},{"positions",column(phase.position)}});
    return {{"dataset_id",id},{"axis_kind",QString::fromStdString(source.x_item)},
        {"current",source.current},{"x",column(source.x)},{"measured",column(source.meas)},
        {"calculated",column(source.calc.samples())},{"calculated_not_physical",source.calc.negative_roughness()},
        {"sigma",column(source.su)},{"background",column(source.bkg)},
        {"excluded",excluded},{"phases",phases}};
}

Object pending_plan_snapshot(const edi_app::AssistantPendingPlan& plan) {
    if (plan.plan_id.isEmpty()) return {};
    Array groups;
    for (const auto& group : plan.groups)
        groups.push_back(Object{{"id",group.id},{"paths",QJsonArray::fromStringList(group.paths)}});
    QJsonValue budget;
    if (plan.budget.defined) budget=Object{{"max_trials",plan.budget.max_trials},
        {"max_iterations",plan.budget.max_iterations},{"max_elapsed_ms",plan.budget.max_elapsed_ms}};
    return {{"plan_id",plan.plan_id},{"summary",plan.summary},{"groups",groups},{"budget",budget},
        {"objective",Object{{"absolute_tolerance",plan.objective.absolute_tolerance},
                            {"relative_tolerance",plan.objective.relative_tolerance}}}};
}
Object pending_question_snapshot(const edi_app::AssistantPendingQuestion& question) {
    if (question.question_id.isEmpty()) return {};
    Array options;
    for (const auto& option : question.options)
        options.push_back(Object{{"id",option.id},{"label",option.label},{"description",option.description}});
    return {{"question_id",question.question_id},{"text",question.text},{"options",options},
        {"recommended",question.recommended.isEmpty()?QJsonValue():QJsonValue(question.recommended)},
        {"allow_free_text",question.allow_free_text},{"draftText",question.draftText}};
}

class FixtureFitPresentationFailure final : public std::runtime_error {
public:
    FixtureFitPresentationFailure() : std::runtime_error("fixture fit presentation failure") {}
};

class FixtureApplication final : public QGuiApplication {
public:
    using QGuiApplication::QGuiApplication;

    bool notify(QObject* receiver, QEvent* event) override {
        try { return QGuiApplication::notify(receiver,event); }
        catch(const FixtureFitPresentationFailure&) { return false; }
    }
};

int main(int argc,char** argv) {
    const bool codex_mode=argc==2 && QByteArray(argv[1])=="--codex";
    QTemporaryDir storage;
    if(!storage.isValid()) return 97;
    qputenv("XDG_DATA_HOME",storage.path().toUtf8());
    qputenv("XDG_CONFIG_HOME",storage.path().toUtf8());
    // Isolate the normal OS Documents default; do not seed any project destination.
    const auto temporary_documents=storage.path()+"/Documents";
#ifdef Q_OS_LINUX
    if(!QDir().mkpath(temporary_documents))return 94;
    QFile user_dirs(storage.path()+"/user-dirs.dirs");
    if(!user_dirs.open(QIODevice::WriteOnly))return 93;
    const auto user_dirs_bytes=(QStringLiteral("XDG_DOCUMENTS_DIR=\"")+temporary_documents+"\"\n").toUtf8();
    if(user_dirs.write(user_dirs_bytes)!=user_dirs_bytes.size())return 92;
    user_dirs.close();
#endif
    FixtureApplication app(argc,argv);
    if (codex_mode)
        std::fprintf(stderr, "MainActor Qt platform: %s\n", qPrintable(QGuiApplication::platformName()));
    std::unique_ptr<PassiveDispatchTrace> dispatch_trace;
    const auto dispatch_trace_path = qEnvironmentVariable("EDI_TEST_UI_DISPATCH_TRACE");
    if (!dispatch_trace_path.isEmpty()) {
        dispatch_trace = std::make_unique<PassiveDispatchTrace>();
        if (!dispatch_trace->open(dispatch_trace_path)) return EXIT_FAILURE;
    }
    app.setQuitOnLastWindowClosed(false); // The owned stdin protocol, including EOF, owns this test host lifetime.
    QGuiApplication::setOrganizationName("EdiIndependentAcceptance");
    const auto test_application_name=qEnvironmentVariable("EDI_TEST_ASSISTANT_APPLICATION_NAME");
    if(!test_application_name.isEmpty() && qEnvironmentVariable("EDI_TEST_ASSISTANT_RESTORE_SETTINGS").isEmpty())return 78;
    QGuiApplication::setApplicationName(test_application_name.isEmpty()?"assistant-"+QUuid::createUuid().toString(QUuid::WithoutBraces):test_application_name);
    const auto isolated_home = qEnvironmentVariable("EDI_TEST_ASSISTANT_ISOLATED_HOME");
    if (!isolated_home.isEmpty()) {
        const auto root = QFileInfo(isolated_home).canonicalFilePath();
        const auto data = edi_app::app_local_data_location();
        // Qt can report /var while the isolated home resolves through /private/var.
        std::error_code path_error;
        const auto canonical_data = std::filesystem::weakly_canonical(
            QFileInfo(data).filesystemFilePath(), path_error);
        const auto relative = QDir(root).relativeFilePath(QFileInfo(canonical_data).filePath());
        if (path_error || !QDir::isAbsolutePath(data) || root.isEmpty() ||
            QFileInfo(QDir::homePath()).canonicalFilePath() != root ||
            relative == "." || relative == ".." || relative.startsWith("../") ||
            QDir::isAbsolutePath(relative)) {
            qCritical().noquote() << "Assistant fixture Qt data" << data << "is outside isolated home" << root;
            return 91;
        }
    }
    edi_app::use_design_font();
    edi_app::use_fresh_settings();
    const auto fixture_provider = qEnvironmentVariable("EDI_TEST_REPLAY_PROVIDER");
    if (!fixture_provider.isEmpty()) {
        if (!codex_mode || (fixture_provider != "claude" && fixture_provider != "copilot")) return 57;
        const auto id = QStringLiteral("74a19d00-ab57-4efb-9ec0-e7e0cf80ca01");
        const auto identity = fixture_provider == "claude" ? "offline@example.invalid" : "offline-replay";
        const auto home = edi_app::app_local_data_location() + "/assistant/accounts/" + fixture_provider + '/' + id;
        if (!QDir().mkpath(home) ||
            !QFile::setPermissions(home, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
            return 56;
        QFile login(home + "/fixture-account.txt");
        if (!login.open(QIODevice::WriteOnly | QIODevice::NewOnly) || login.write(identity) < 0) return 55;
        login.close();
        const Object account{{"id", id}, {"provider", fixture_provider}, {"email", identity},
                             {"plan", "pro"}, {"host", "github.com"}, {"home", home}};
        const Object account_set{{"version", 1}, {"accounts", Array{account}}};
        QSettings settings(edi_app::settings_store_path(), QSettings::IniFormat);
        settings.setValue("Assistant/Providers/" + fixture_provider + "/accounts", encode(account_set));
        if (fixture_provider == "copilot" && qEnvironmentVariableIsSet("EDI_TEST_COPILOT_HEADLESS_TRIAL"))
            settings.setValue("Assistant/Providers/copilot/conversationRoute", "headless");
        settings.sync();
        if (settings.status() != QSettings::NoError) return 54;
    }
    Object settings_restore_info;
    const auto settings_restore_source=qEnvironmentVariable("EDI_TEST_ASSISTANT_RESTORE_SETTINGS");
    if(!settings_restore_source.isEmpty()) {
        QFile original(settings_restore_source);
        if(!QFileInfo(settings_restore_source).isAbsolute() || !original.open(QIODevice::ReadOnly))return 83;
        const auto bytes=original.readAll();original.close();
        const auto destination=edi_app::settings_store_path();
        if(QFileInfo::exists(destination) || !QDir().mkpath(QFileInfo(destination).absolutePath()))return 82;
        QFile copy(destination);if(!copy.open(QIODevice::WriteOnly)||copy.write(bytes)!=bytes.size())return 81;copy.close();
        {QSettings reload(destination,QSettings::IniFormat);reload.sync();if(reload.status()!=QSettings::NoError)return 80;}
        QFile verify(destination);if(!verify.open(QIODevice::ReadOnly)||verify.readAll()!=bytes)return 79;
        settings_restore_info={{"source",settings_restore_source},{"destination",destination},
            {"source_settings_basename",QFileInfo(settings_restore_source).completeBaseName()},
            {"destination_application_name",QGuiApplication::applicationName()},
            {"bytes",static_cast<double>(bytes.size())},
            {"sha256",QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())},
            {"exact_copy",true},{"keys_rewritten",false}};
    }
    Object history_restore_info;
    const auto history_restore_source=qEnvironmentVariable("EDI_TEST_ASSISTANT_RESTORE_HISTORY");
    if(!history_restore_source.isEmpty()) {
        QFile original(history_restore_source);
        if(!QFileInfo(history_restore_source).isAbsolute() || !original.open(QIODevice::ReadOnly))return 87;
        const auto bytes=original.readAll();original.close();
        const auto destination=edi_app::app_local_data_location()+"/assistant/history.json";
        if(!QDir().mkpath(QFileInfo(destination).absolutePath()) || QFileInfo::exists(destination))return 86;
        QFile copy(destination);if(!copy.open(QIODevice::WriteOnly)||copy.write(bytes)!=bytes.size())return 85;copy.close();
        QFile verify(destination);if(!verify.open(QIODevice::ReadOnly)||verify.readAll()!=bytes)return 84;
        history_restore_info={{"source",history_restore_source},{"destination",destination},{"bytes",static_cast<double>(bytes.size())},{"sha256",QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())},{"exact_copy",true}};
    }
    Object cache_restore_info;
    const auto cache_manifest_source=qEnvironmentVariable("EDI_TEST_ASSISTANT_RESTORE_CACHE_MANIFEST");
    if(!cache_manifest_source.isEmpty()) {
        if(!codex_mode || qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT").isEmpty())return 77;
        QFile manifest(cache_manifest_source);if(!QFileInfo(cache_manifest_source).isAbsolute() || !manifest.open(QIODevice::ReadOnly))return 76;
        const auto manifest_bytes=manifest.readAll();QJsonParseError parse_error;
        const auto document=QJsonDocument::fromJson(manifest_bytes,&parse_error);
        if(parse_error.error!=QJsonParseError::NoError || !document.isObject() || !document.object()["files"].isArray())return 75;
        const auto capture_root=QFileInfo(cache_manifest_source).canonicalPath()+"/cache-files/";
        const auto app_root=edi_app::app_local_data_location();
        Array copied;QSet<QString> seen;
        for(const auto& row:document.object()["files"].toArray()) {
            if(!row.isObject())return 74;const auto entry=row.toObject();
            const auto relative=entry["relative"].toString();
            const auto source=QFileInfo(entry["source"].toString()).canonicalFilePath();
            const auto destination=QDir::cleanPath(app_root+"/"+relative);
            if(relative.isEmpty() || QDir::isAbsolutePath(relative) || relative.contains("..") || seen.contains(relative)
                || !(relative=="assistant/history.json" || relative.startsWith("assistant/history/") || (relative.startsWith("assistant/history-recovered-")&&relative.endsWith(".json")))
                || !source.startsWith(capture_root) || !destination.startsWith(app_root+"/assistant/") || QFileInfo::exists(destination))return 73;
            seen.insert(relative);QFile input(source);if(!input.open(QIODevice::ReadOnly))return 72;
            const auto bytes=input.readAll();const auto hash=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
            if(hash!=entry["sha256"].toString() || bytes.size()!=entry["bytes"].toInteger(-1))return 71;
            if(!QDir().mkpath(QFileInfo(destination).absolutePath()))return 70;
            QFile output(destination);if(!output.open(QIODevice::WriteOnly)||!output.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)||output.write(bytes)!=bytes.size())return 69;output.close();
            QFile verify(destination);if(!verify.open(QIODevice::ReadOnly)||verify.readAll()!=bytes)return 68;
            copied.append(Object{{"relative",relative},{"source",source},{"original_source",entry["original_source"]},{"destination",destination},{"sha256",hash},{"bytes",static_cast<double>(bytes.size())},{"exact_copy",true}});
        }
        cache_restore_info={{"manifest",cache_manifest_source},{"manifest_sha256",QString::fromLatin1(QCryptographicHash::hash(manifest_bytes,QCryptographicHash::Sha256).toHex())},{"files",copied},{"keys_or_rows_rewritten",false}};
    }
    Object initial_cache_read_binding;
    const auto initial_read_relative=qEnvironmentVariable("EDI_TEST_ASSISTANT_INITIAL_CACHE_READ");
    if(!initial_read_relative.isEmpty()) {
        if(!codex_mode || cache_manifest_source.isEmpty() || qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT").isEmpty())return 67;
        const auto app_root=edi_app::app_local_data_location();
        const auto target=QDir::cleanPath(app_root+"/"+initial_read_relative);
        const auto control=qEnvironmentVariable("EDI_TEST_HISTORY_CONTROL"),release=qEnvironmentVariable("EDI_TEST_HISTORY_RELEASE");
        const auto fixture_root=QFileInfo(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT")).dir().absolutePath();
        const auto fixture_parent=QFileInfo(fixture_root).dir().canonicalPath();
        const auto owned_parent=[&](const QString& file) {const auto parent=QFileInfo(file).dir().canonicalPath();return !fixture_parent.isEmpty() && (parent==fixture_parent || parent.startsWith(fixture_parent+"/"));};
        bool valid=false;const auto epoch=qEnvironmentVariable("EDI_TEST_HISTORY_EPOCH").toUInt(&valid);
        if(!valid || !epoch || !(initial_read_relative=="assistant/history.json" || initial_read_relative.startsWith("assistant/history/"))
            || initial_read_relative.contains("..") || !QFileInfo(target).isFile() || QFileInfo(target).isSymLink()
            || !target.startsWith(app_root+"/assistant/") || !QDir::isAbsolutePath(control) || !QDir::isAbsolutePath(release)
            || !owned_parent(control) || !owned_parent(release) || QFileInfo(control).isSymLink() || QFileInfo(release).isSymLink()
            || target.contains('\n') || release.contains('\n') || QFileInfo::exists(control) || QFileInfo::exists(release))return 66;
        QFile output(control);if(!output.open(QIODevice::WriteOnly|QIODevice::NewOnly))return 65;
        const auto bytes=("hold_read\n"+target+"\n"+release+"\n"+QString::number(epoch)+"\n").toUtf8();
        if(output.write(bytes)!=bytes.size())return 64;output.close();
        initial_cache_read_binding={{"target",target},{"control",control},{"release",release},{"epoch",static_cast<int>(epoch)},{"bytes_changed",false}};
    }
    FixtureServices fixture; // Outlives all engines, QML, Session, VM and operation teardown.
    UrlObserver urls;
    // Passive test-carrier receipt; never suppress Qt's original stderr warnings.
    QFile qml_warning_log;
    bool qml_warning_log_failed=false;
    quint64 qml_warning_command=0;
    QString qml_warning_operation, qml_warning_phase="startup";
    int qml_warning_count=0;
    QObject qml_warning_receiver;
    const auto record_qml_warning=[&](const Object& entry) {
        if(!codex_mode)return;
        const auto bytes=encode(entry)+'\n';
        if(!qml_warning_log.isOpen() || qml_warning_log.write(bytes)!=bytes.size() || !qml_warning_log.flush())
            qml_warning_log_failed=true;
    };
    if(codex_mode) {
        const QFileInfo config(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT"));
        if(!config.isAbsolute() || !config.isFile())return EXIT_FAILURE;
        qml_warning_log.setFileName(config.dir().filePath("qml-warning-events.jsonl"));
        if(!qml_warning_log.open(QIODevice::WriteOnly|QIODevice::NewOnly))return EXIT_FAILURE;
    }
    auto engine=std::make_unique<QQmlApplicationEngine>();
    record_qml_warning(Object{{"event","capture_started"},{"format",1},
        {"stderr_enabled",engine->outputWarningsToStandardError()}});
    QObject::connect(engine.get(),&QQmlEngine::warnings,&qml_warning_receiver,[&](const QList<QQmlError>& errors) {
        for(const auto& error:errors) {
            const QPointer<QObject> object=error.object();
            record_qml_warning(Object{{"event","warning"},{"ordinal",qml_warning_count++},
                {"phase",qml_warning_phase},{"command_sequence",QString::number(qml_warning_command)},
                {"operation",qml_warning_operation},{"url",error.url().toString()},
                {"line",error.line()},{"column",error.column()},{"description",error.description()},
                {"message_type",static_cast<int>(error.messageType())},{"rendered",error.toString()},
                {"object_available",bool(object)},{"object_name",object?object->objectName():QString()}});
        }
    });
    auto owned=codex_mode ? std::make_unique<edi_app::Session>(nullptr)
                          : std::make_unique<edi_app::Session>(fixture.dependencies,nullptr);
    QPointer<edi_app::Session> observed=owned.get();
    edi_app::configure_engine(*engine,std::move(owned));
    auto* singleton=engine->singletonInstance<edi_app::Session*>("edi.app","Session");
    QPointer<QProcess> previous_startup_peer;
    const auto resume_previous_guard=[&] {
#if defined(Q_OS_UNIX)
        if (previous_startup_peer && previous_startup_peer->state()==QProcess::Running) {
            const auto pid=static_cast<pid_t>(previous_startup_peer->processId());
            return pid>0 && ::kill(pid,SIGCONT)==0;
        }
#endif
        return false;
    };
    const auto previous_guard_cleanup=qScopeGuard([&] { resume_previous_guard(); });
    const auto previous_executable=qEnvironmentVariable("EDI_TEST_STARTUP_PREVIOUS_PEER");
    if(!previous_executable.isEmpty()) {
        const QFileInfo previous(previous_executable), config(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT"));
        const auto agents=observed->assistant()->findChildren<edi_app::CodexAgent*>(QString(),Qt::FindDirectChildrenOnly);
        if(!codex_mode || previous.canonicalPath()!=config.canonicalPath() || agents.size()!=1 ||
            !agents.front()->start(previous.canonicalFilePath(),storage.path()))return 63;
        QElapsedTimer timer;timer.start();
        while(!QFileInfo::exists(previous_executable+".ready") && timer.elapsed()<3000)drain(1);
        const auto children=agents.front()->findChildren<QProcess*>(QString(),Qt::FindDirectChildrenOnly);
        if(!QFileInfo::exists(previous_executable+".ready") || children.size()!=1)return 62;
#if defined(Q_OS_UNIX)
        // Retirement signals the guard, which can stop a runtime that ignores SIGTERM.
        const auto pid=static_cast<pid_t>(children.front()->processId());
        if(pid<=0 || ::kill(pid,SIGSTOP)!=0)return 61;
        previous_startup_peer=children.front();
        agents.front()->retire();
#else
        return 61;
#endif
    }
    engine->loadFromModule("edi.app","Main");
    if(engine->rootObjects().isEmpty()) return 96;
    QPointer<QQuickWindow> window=qobject_cast<QQuickWindow*>(engine->rootObjects().front());
    if(!window) return 95;
    auto* testAppObjects = new ReadOnlyAppObjects(window, observed, engine.get());
    engine->rootContext()->setContextProperty("testAppObjects", testAppObjects);
    QQmlExpression initial_owner(qmlContext(window),window,"Session.assistant");
    auto* actual_main_assistant=initial_owner.evaluate().value<QObject*>();
    if(initial_owner.hasError() || singleton!=observed || actual_main_assistant!=observed->assistant()
        || observed->parent()!=engine.get() || QJSEngine::objectOwnership(observed)!=QJSEngine::CppOwnership) {
        std::fputs("E11 I5 prepared Session, module singleton and actual Main owner differ; refuse before bootstrap\n",stderr);
        return 90;
    }
    window->resize(1280,768);window->show();drain();
    auto* preferences=engine->singletonInstance<QObject*>("edi.app","Preferences");
    preferences->setProperty("assistantShown",true);
    Array disclosures;
    Array action_transitions;
    // Tests-only public model observation. No production history setter/cache.
    Array message_model_events;
    QPointer<edi_app::RowTableModel> message_model_watched;
    std::vector<QMetaObject::Connection> message_model_connections;
    bool capture_message_cells=false;
    Array message_model_cells;
    // Hash the measured QVariant state as well as its JSON value: an absent
    // original QJsonObject field (invalid QVariant) differs from JSON null.
    auto message_cell_state=[](const QVariant& value) {
        const auto json=QJsonValue::fromVariant(value);
        return Object{{"valid",value.isValid()},{"null",value.isNull()},
            {"type",QString::fromUtf8(value.typeName()?value.typeName():"")},
            {"json_type",static_cast<int>(json.type())},{"value",json}};
    };
    auto message_cell_hash=[&](const QVariant& value) {
        return QString::fromLatin1(QCryptographicHash::hash(encode(message_cell_state(value)),QCryptographicHash::Sha256).toHex());
    };
    // Original Rows::assign compares newly appended announced_ objects with
    // QJsonObject{}.value(role), not with already-published visible_ values.
    const auto empty_message_variant=Object{}.value(QString{}).toVariant();
    const auto empty_message_cell=message_cell_hash(empty_message_variant);
    auto snapshot_message_cells=[&]() {
        Array rows;
        if(!message_model_watched)return rows;
        const auto roles=message_model_watched->roleNames();
        for(int row=0;row<message_model_watched->count();++row) {
            Object cells;
            for(auto it=roles.cbegin();it!=roles.cend();++it)
                cells[QString::fromUtf8(it.value())]=message_cell_hash(message_model_watched->data(message_model_watched->index(row),it.key()));
            rows.append(cells);
        }
        return rows;
    };
    QObject message_model_observer;
    auto stop_message_model_watch=[&] {
        for(const auto& connection:message_model_connections)QObject::disconnect(connection);
        message_model_connections.clear();message_model_watched.clear();
    };
    QMetaObject::Connection session_notification_fault;
    QMetaObject::Connection session_transport_failure_watch;
    QMetaObject::Connection pending_send_write_fault;
    Object session_fault_facts;
    unsigned session_notification_hits=0;
    QObject session_fault_observer;
    std::unique_ptr<NativeNotificationReentry> property_notification_reentry;
    // Test-owned handles of the original public archive owner; no application
    // rows, receipts, permissions or provider data are manufactured here.
    struct PublicArchiveProbe {
        QObject receiver;
        edi_app::AssistantHistoryArchive::View latest;
        unsigned notices=0;
        std::unique_ptr<edi_app::AssistantHistoryArchive> archive;
    };
    std::map<QString,std::unique_ptr<PublicArchiveProbe>> public_archives;
    QObject public_archive_clear_receiver;
    std::vector<edi_app::AssistantHistoryArchive::ClearBarrier> public_archive_barriers;
 // Disconnect before the retained facts leave scope.
    QMetaObject::Connection publication_fault;
    QMetaObject::Connection fit_running_fault, fit_finished_fault;
    Object fit_fault, reopen_fault;
    QMetaObject::Connection reopen_release_fault;

    int publication_fault_hits=0;
    bool publication_undo_seen=false;
    QObject::connect(observed->assistant(),&edi_app::AssistantViewModel::showingActionsChanged,
        [&] {action_transitions.push_back(observed->assistant()->showingActions());});
    // The same original full-center predicate owns named input selection,
    // its readonly readiness observation, and the final pre-delivery check.
    // Never choose a hidden first match or retarget the point into a viewport.
    auto capture_input_owner=[&] {
        const QPointer<edi_app::Session> session=observed;
        const QPointer<edi_app::ProjectViewModel> project=session?session->project():nullptr;
        const bool project_present=project!=nullptr;
        return [&,session,project,project_present] {
            return session && observed==session && (!project_present || project) && session->project()==project;
        };
    };
    // While its sidebar or the chat slides the app takes no press from the system (ADR-0103 W7), though the controls
    // that come with them can be reached already. A user's press comes after that, so each press here waits for it.
    const auto sliding = [&] {
        const auto* state = engine ? engine->singletonInstance<QObject*>("edi.app", "AppState") : nullptr;
        if (!state) throw std::runtime_error("the app's AppState is not found, so nothing says whether it takes a press; no input was sent");
        QStringList names;
        for (const char* name : {"moving", "sideMoving", "sheetMoving"})
            if (state->property(name).toBool()) names.append(name);
        return names;
    };
    constexpr int longest_slide = 2000;
    // What a press waited for: in milliseconds, and which of the three moved.
    Object press_wait;
    const auto await_rest = [&] {
        QStringList moved = sliding();
        QElapsedTimer waited;
        waited.start();
        for (auto now = moved; !now.isEmpty(); now = sliding()) {
            if (waited.elapsed() > longest_slide)
                throw std::runtime_error(("the app still slides after 2 s (" + now.join(", ") + "), so it takes no press; no input was sent").toStdString());
            QTest::qWait(1);
            moved += now;
        }
        moved.removeDuplicates();
        press_wait = {{"waited_ms", moved.isEmpty() ? 0 : std::max<qint64>(1, waited.elapsed())}, {"moved", Array::fromStringList(moved)}};
    };
    const auto refuse_in_slide = [&] {
        if (const auto now = sliding(); !now.isEmpty())
            throw std::runtime_error(("the app began to slide before the press (" + now.join(", ") + "); no input was sent").toStdString());
    };
    auto input_reachable=[&](QObject* object)->bool {
        const auto owner_current=capture_input_owner();
        const QPointer<QQuickItem> item=qobject_cast<QQuickItem*>(object);
        const QPointer<QQuickWindow> original_window=window;
        if(!original_window || !item || item->window()!=original_window || !item->isVisible() || !item->isEnabled() ||
            !std::isfinite(item->width()) || !std::isfinite(item->height()) || !(item->width()>0) || !(item->height()>0))return false;
        // Supported app controls use the native unmasked hit-test. A custom
        // mask can execute QML and change named membership while it is proved.
        if(item->containmentMask())return false;
        const QSizeF layout(item->width(),item->height());
        const QPointF center(layout.width()/2,layout.height()/2);
        const auto finite=[](const QPointF& point){return std::isfinite(point.x()) && std::isfinite(point.y());};
        const auto scene=item->mapToScene(center);
        if(!finite(scene) || !QRectF(QPointF(),original_window->size()).contains(scene))return false;
        // Prove the same rounded scene center that the original QTest click sends.
        const QPointF press=scene.toPoint();
        const auto local=item->mapFromScene(press);
        if(!finite(local) || !item->contains(local))return false;
        // Keep the captured owner/window/layout through the genuine native hit-test.
        if(!owner_current() || !item || !original_window || window!=original_window || item->window()!=original_window ||
            !item->isVisible() || !item->isEnabled() || QSizeF(item->width(),item->height())!=layout || item->mapToScene(center)!=scene)return false;
        if(!QRectF(QPointF(),original_window->size()).contains(press))return false;
        for(auto* parent=item->parentItem();parent;parent=parent->parentItem()) {
            const auto point=parent->mapFromScene(press);
            if(!finite(point))return false;
            if(parent->clip()) {
                const auto clip=parent->clipRect();
                if(!std::isfinite(clip.x()) || !std::isfinite(clip.y()) || !std::isfinite(clip.width()) || !std::isfinite(clip.height()) ||
                    !clip.contains(point))return false;
            }
        }
        return true;
    };
    auto find_control=[&](const QString& name)->QObject* {
        const auto owner_current=capture_input_owner();
        QList<QPointer<QObject>> candidates;
        for(auto* object:objects(window))candidates.push_back(object);
        QPointer<QObject> match;bool selected=false;
        for(const auto& object:candidates) {
            if(!object || object->objectName()!=name)continue;
            if(auto* item=qobject_cast<QQuickItem*>(object);item && item->window()==window && item->isVisible() && item->isEnabled() && item->containmentMask())
                throw std::runtime_error("custom containmentMask is unsupported by the original named input proof; no input was sent");
            const bool reachable=input_reachable(object);
            if(!owner_current())return nullptr; // Never continue under a successor owner.
            if(!reachable)continue;
            if(!object || object->objectName()!=name || selected)return nullptr;
            match=object;selected=true; // Ambiguity or retired/replaced selection refuses.
        }
        return owner_current()?match.data():nullptr;
    };
    auto property_owner_reachable=[&](QObject* object,const char* property)->bool {
        auto* item=qobject_cast<QQuickItem*>(object);
        if(!window || !item || item->window()!=window || !item->isVisible() || !item->isEnabled() ||
            !(item->width()>0) || !(item->height()>0) || exposed_layout_rect(item).isEmpty())return false;
        const auto index=object->metaObject()->indexOfProperty(property);
        return index>=0 && object->metaObject()->property(index).isWritable();
    };
    auto find_property_owner=[&](const QString& name,const char* property)->QObject* {
        QObject* match=nullptr;
        for(auto* object:objects(window)) {
            if(object->objectName()!=name || !property_owner_reachable(object,property))continue;
            if(match)return nullptr;
            match=object;
        }
        return match;
    };
    auto find_among=[&](const auto& candidates,const QString& name)->QObject* {
        // Readonly observers include nonvisual/zero-size objects and deliberate
        // hidden-state checks. They are NOT physical-input readiness proofs.
        QObject* sole=nullptr;QObject* current=nullptr;int count=0,current_count=0;
        for(QObject* object:candidates) {
            if(!object || object->objectName()!=name)continue;
            sole=object;++count;
            auto* item=qobject_cast<QQuickItem*>(object);
            if(item && item->window()==window && item->isVisible() && item->isEnabled()) {
                current=object;++current_count;
            }
        }
        if(current_count==1)return current;
        if(current_count>1)return nullptr;
        return count==1?sole:nullptr; // Exact unique observation only; never first-of-many.
    };
    auto find=[&](const QString& name)->QObject* {return find_among(objects(window),name);};
    auto dispatch_click = [&](QQuickItem* target, QQuickWindow* recipient, const QPoint& point) {
        refuse_in_slide();
        if (!dispatch_trace) {
            QTest::mouseClick(recipient, Qt::LeftButton, Qt::NoModifier, point);
            return;
        }
        dispatch_trace->watch(observed ? observed->assistant() : nullptr);
        const QPointer<QQuickItem> original_target(target);
        const QPointer<QQuickWindow> original_window(recipient);
        dispatch_trace->begin_click();
        const auto boundary = qScopeGuard([&] { dispatch_trace->end_click(); });
        dispatch_trace->snapshot("click_before_dispatch", original_target, original_window, point);
        if (!original_target || !original_window) {
            dispatch_trace->write("observation_owner_retired");
            throw std::runtime_error("passive dispatch observation owner retired before input");
        }
        QTest::mouseClick(recipient, Qt::LeftButton, Qt::NoModifier, point);
        dispatch_trace->snapshot("click_after_dispatch", original_target, original_window, point);
    };
    auto click=[&](QObject* object,const std::function<bool()>& original_owner={},bool settle=true) {
        const auto owner_current=capture_input_owner();
        auto* item=qobject_cast<QQuickItem*>(object);
        const QString original_name=item?item->objectName():QString();
        if(item && item->containmentMask())throw std::runtime_error("custom containmentMask is unsupported by the original physical input proof; no input was sent");
        if(!input_reachable(item)) throw std::runtime_error("requested real UI control is not reachable");
        const auto center=item->mapToScene(QPointF(item->width()/2,item->height()/2)).toPoint();
        if(item->objectName()!=original_name || (original_owner && !original_owner()) || !owner_current())throw std::runtime_error("original input owner retired before physical click; no input was sent");
        dispatch_click(item, window, center);
        if (settle) drain();
    };
    auto activate_item_link=[&](QObject* object)->bool {
        auto* item=qobject_cast<QQuickItem*>(object);
        if(!item || !item->isVisible()) return false;
        QMetaMethod link_at;
        for(int index=0;index<object->metaObject()->methodCount();++index) {
            auto method=object->metaObject()->method(index);
            if(method.name()=="linkAt" && method.parameterCount()==2) {link_at=method;break;}
        }
        if(!link_at.isValid()) return false;
        auto types=link_at.parameterTypes();
        for(int y=2;y<std::min(160.,item->height());y+=4) for(int x=2;x<std::min(512.,item->width());x+=4) {
            QString link;qreal px=x,py=y;
            if(!link_at.invoke(object,Qt::DirectConnection,QGenericReturnArgument("QString",&link),QGenericArgument(types[0].constData(),&px),QGenericArgument(types[1].constData(),&py)))
                throw std::runtime_error("public Qt text link hit-test invocation failed");
            if(link.isEmpty()) continue;
            dispatch_click(item, window, item->mapToScene(QPointF(x,y)).toPoint());
            drain();return true;
        }
        return false;
    };
    auto accept_dialog=[&] {
        for(auto* object:objects(window)) {
            if(!object->property("visible").toBool() || !object->property("title").isValid()) continue;
            if(object->metaObject()->indexOfMethod("accept()")<0) continue;
            Array texts;
            for(auto* child:objects(object)) if(child->property("text").isValid()) texts.push_back(text_observation(child));
            disclosures.push_back(Object{{"title",object->property("title").toString()},{"texts",texts}});
            QMetaObject::invokeMethod(object,"accept");drain();return true;
        }
        return false;
    };
    Array usage_transport_events;
    QPointer<edi_app::CodexAgent> usage_observed_agent;
    Array ui_sequence;
    UiInputObserver ui_inputs;
    // The app types a whole text at once, so its keys share one walk over the window's objects.
    QList<QPointer<QObject>> watched;
    QPointer<QObject> typed_into;
    auto ui_record=[&](const QString& kind,QEvent* event=nullptr) {
        if(!window || !observed)return;
        const QStringList names{"assistant.popup","assistant.toggle","createProject.dialog","project.create"};
        auto* focus=QGuiApplication::focusObject();
        const bool typing=event && event->type()==QEvent::KeyPress;
        if(!typing || !focus || typed_into!=focus) {
            watched.clear();
            for(auto* object:objects(window))if(names.contains(object->objectName()))watched.push_back(object);
        }
        typed_into=typing?focus:nullptr;
        auto* panel=find_among(watched,names[0]);auto* toggle=find_among(watched,names[1]);
        auto* dialog=find_among(watched,names[2]);auto* create=qobject_cast<QQuickItem*>(find_among(watched,names[3]));
        Object row{{"kind",kind},{"project_present",observed->project()!=nullptr},
            {"assistant_preference",preferences->property("assistantShown").toBool()},
            {"assistant_selected",toggle&&toggle->property("assistantSelected").toBool()},
            {"assistant_visible",panel&&panel->property("visible").toBool()},
            {"create_visible",create&&create->isVisible()},
            {"create_exposed",create&&!exposed_rect(create).isEmpty()},
            {"dialog_visible",dialog&&dialog->property("visible").toBool()},
            {"dialog_opened",dialog&&dialog->property("opened").toBool()},
            {"dialog_name",dialog?dialog->property("projectName").toString():QString()},
            {"dialog_title",dialog?dialog->property("projectTitle").toString():QString()},
            {"dialog_description",dialog?dialog->property("projectDescription").toString():QString()},
            {"focus",QGuiApplication::focusObject()?QGuiApplication::focusObject()->objectName():QString()}};
        if(event && (event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonRelease)) {
            const auto point=static_cast<QMouseEvent*>(event)->position();
            row["create_contains_press"]=create&&exposed_rect(create).contains(create->mapFromScene(point));
            if(dialog&&dialog->property("visible").toBool()) {
                QQmlExpression expression(qmlContext(dialog),dialog,"standardButton(Dialog.Ok)");
                auto* button=qobject_cast<QQuickItem*>(expression.evaluate().value<QObject*>());
                row["confirm_contains_press"]=button&&button->isVisible()&&button->isEnabled()&&exposed_rect(button).contains(button->mapFromScene(point));
                if(expression.hasError())row["confirm_lookup_error"]=expression.error().toString();
            }
        }
        ui_sequence.push_back(row);
    };
    ui_inputs.observe=[&](const QString& kind, QEvent* event) {
        if (dispatch_trace) dispatch_trace->mouse_receipt(event, window);
        ui_record(kind, event);
    };ui_inputs.window=window;QCoreApplication::instance()->installEventFilter(&ui_inputs);
    QObject::connect(observed->assistant(),&edi_app::AssistantViewModel::actionPointerShown,&ui_inputs,[&]{ui_record("pointer_shown");});
    QObject::connect(observed->assistant(),&edi_app::AssistantViewModel::actionPointerMoved,&ui_inputs,[&]{ui_record("pointer_moved");});
    QObject::connect(observed->assistant(),&edi_app::AssistantViewModel::actionPointerPressed,&ui_inputs,[&]{ui_record("pointer_pressed");});
    QObject::connect(observed->assistant(),&edi_app::AssistantViewModel::actionPointerHidden,&ui_inputs,[&]{ui_record("pointer_hidden");});
    QObject::connect(observed,&edi_app::Session::projectChanged,&ui_inputs,[&]{ui_record("project_changed");});
    int observed_fit_starts = 0;
    QMetaObject::Connection fit_start_observation;
    QObject::connect(observed, &edi_app::Session::projectChanged, &ui_inputs, [&] {
        QObject::disconnect(fit_start_observation);
        if (!observed->project()) return;
        auto* fit = observed->project()->fit();
        fit_start_observation = QObject::connect(fit, &edi_app::FitViewModel::runningChanged, &ui_inputs, [&, fit] {
            if (fit->running()) ++observed_fit_starts;
        });
    });
    auto ui_snapshot=[&]()->Object {
        if(!observed || !window) return {{"alive",false}};
        QQmlExpression expression(qmlContext(window),window,"Session.assistant");
        auto qml_assistant=expression.evaluate().value<QObject*>();
        const auto owner_current=capture_input_owner();
        const QPointer<QQuickWindow> original_window=window;
        Array texts,controls;QList<QPointer<QObject>> snapshot;
        for(auto* object:objects(window))snapshot.push_back(object);
        for(const auto& object:snapshot) {
            if(!object)continue;
            if(auto* item=qobject_cast<QQuickItem*>(object); item && item->isVisible() && object->property("text").isValid())
                texts.push_back(text_observation(object));
            if(auto* item=qobject_cast<QQuickItem*>(object);item&&!object->objectName().isEmpty()) {
                const QPointer<QQuickItem> original_item=item;
                const bool reachable=input_reachable(item);
                if(!owner_current() || !original_item || !original_window || window!=original_window)throw std::runtime_error("original snapshot owner retired during input hit-test");
                const auto interaction_row=parameter_interaction_row(item,original_window);
                if(!owner_current() || !original_item || !original_window || window!=original_window)throw std::runtime_error("original snapshot owner retired during row layout observation");
                // An empty text has no ink to look at, only its place in the layout.
                const bool inkless=item->boundingRect().isEmpty();
                const QRectF whole=inkless?QRectF(0,0,item->width(),item->height()):item->boundingRect();
                const QRectF shown=inkless?exposed_layout_rect(item):exposed_rect(item);
                controls.push_back(Object{{"name",object->objectName()},{"visible",item->isVisible()},
                    {"enabled",item->isEnabled()},{"same_window",item->window()==window},{"input_reachable",reachable},{"custom_containment_mask",item->containmentMask()!=nullptr},
                    {"text_property_owner",property_owner_reachable(item,"text")},{"layout_exposed",!exposed_layout_rect(item).isEmpty()},
                    {"bounding_rect",Array{item->boundingRect().x(),item->boundingRect().y(),item->boundingRect().width(),item->boundingRect().height()}},
                    {"width",item->width()},{"height",item->height()},
                    {"x",item->mapToScene(QPointF()).x()},{"y",item->mapToScene(QPointF()).y()},
                    {"exposed",!shown.isEmpty()},
                    {"fully_exposed",shown.contains(whole)},
                    {"parameter_path",object->property("item").value<QObject*>()?
                        object->property("item").value<QObject*>()->property("path").toString():QString()}});
                if(!interaction_row.isEmpty()) {
                    auto control=controls.last().toObject();
                    control["interaction_row"]=interaction_row;
                    controls[controls.size()-1]=control;
                }
            }
        }
        auto* assistant=observed->assistant();
        Object project;
        if(observed->project()) {
            const auto& model=observed->project()->project();
            Array backgrounds,structures,parameters,aliases,constraints;
            for(const auto& structure:model.structures) {
                Array sites;
                for(const auto& site:structure->atom_sites)
                    sites.push_back(Object{{"id",QString::fromStdString(site->id.value())},
                        {"type",QString::fromStdString(site->type_symbol.value())},
                        {"wyckoff",QString::fromStdString(site->wyckoff_letter.value())},
                        {"x",site->fract_x.value.get()},{"y",site->fract_y.value.get()},
                        {"z",site->fract_z.value.get()},{"occupancy",site->occupancy.value.get()}});
                structures.push_back(Object{{"id",QString::fromStdString(structure->name.value())},
                    {"length_a",structure->cell.length_a.value.get()},
                    {"length_b",structure->cell.length_b.value.get()},
                    {"length_c",structure->cell.length_c.value.get()},
                    {"gamma",structure->cell.angle_gamma.value.get()},
                    {"sites",static_cast<int>(structure->atom_sites.size())},{"atom_rows",sites}});
            }
            for(const auto& entry:edi::parameter_entries(const_cast<edi::Project&>(model))) {
                const auto& p=*entry.parameter;
                parameters.push_back(Object{{"path",QString::fromStdString(entry.path)},
                    {"category",QString::fromStdString(entry.category)},
                    {"field",QString::fromStdString(entry.name)},
                    {"row_label",QString::fromStdString(entry.row_label)},
                    {"value",p.value.get()},{"free",p.free.get()},{"refinable",entry.refinable},
                    {"fit_blocker",static_cast<int>(p.fit_blocker)},
                    {"fit_reason",QString::fromStdString(p.fit_reason)},
                    {"dependence",static_cast<int>(p.dependence)}});
            }
            for(const auto& alias:model.aliases)
                aliases.push_back(Object{{"id",QString::fromStdString(alias->id.value())},
                    {"parameter",QString::fromStdString(alias->parameter_unique_name.value())}});
            for(const auto& constraint:model.constraints)
                constraints.push_back(Object{{"id",QString::fromStdString(constraint->id.value())},
                    {"expression",QString::fromStdString(constraint->expression.value())},
                    {"enabled",constraint->enabled.get()}});
            for(const auto& bank:model.experiments) {
                Array points,input_rows;
                if(bank->data) {
                    const auto available=std::min({bank->data->axis().size(),bank->data->intensity_meas.size(),std::size_t{4}});
                    for(std::size_t i=0;i<available;++i)
                        input_rows.push_back(Array{bank->data->axis()[i],bank->data->intensity_meas[i],
                            i<bank->data->intensity_meas_su.size()?QJsonValue(bank->data->intensity_meas_su[i]):QJsonValue()});
                }
                for(const auto& point:bank->background)
                    points.push_back(Object{{"id",QString::fromStdString(point->id.value())},
                        {"position",point->position.get()},{"intensity",point->intensity.value.get()},
                        {"free",point->intensity.free.get()}});
                backgrounds.push_back(Object{{"id",QString::fromStdString(bank->name.value())},
                    {"type",QString::fromStdString(bank->background_type)},
                    {"mode",QString::fromStdString(edi::background_estimate_mode(*bank))},
                    {"reflection_count",bank->reflections?static_cast<double>(bank->reflections->size()):0.0},
                    {"reflection_sigma_count",bank->reflections?static_cast<double>(bank->reflections->intensity_meas_su.size()):0.0},
                    {"has_data",bank->data.has_value()},{"points",points}});
                auto row=backgrounds.last().toObject();
                row["input_count"]=bank->data?static_cast<double>(bank->data->axis().size()):0.0;
                row["calculation_only"]=bank->calculation_only;
                row["input_intensity_count"]=bank->data?static_cast<double>(bank->data->intensity_meas.size()):0.0;
                row["input_sigma_count"]=bank->data?static_cast<double>(bank->data->intensity_meas_su.size()):0.0;
                row["measured_columns_equal_length"]=bank->data?QJsonValue(bank->data->axis().size()==bank->data->intensity_meas.size() && bank->data->axis().size()==bank->data->intensity_meas_su.size()):QJsonValue();
                if(bank->reflections) {
                    const auto& data=*bank->reflections;
                    row["reflection_columns"]=Object{{"h",static_cast<double>(data.index_h.get().size())},{"k",static_cast<double>(data.index_k.get().size())},{"l",static_cast<double>(data.index_l.get().size())},
                        {"intensity",static_cast<double>(data.intensity_meas.get().size())},{"sigma",static_cast<double>(data.intensity_meas_su.get().size())},{"wavelength",static_cast<double>(data.wavelength.get().size())}};
                    row["reflection_columns_rectangular"]=data.rectangular();
                }
                Array terms;
                for(const auto& term:bank->background_terms) terms.push_back(Object{
                    {"id",QString::fromStdString(term->id.value())},{"order",term->order.get()},
                    {"coefficient",term->coef.value.get()},{"free",term->coef.free.get()},
                    {"uncertainty",term->coef.uncertainty.get().is_known()?QJsonValue(*term->coef.uncertainty.get().number()):QJsonValue()}});
                row["term_rows"]=terms;
                row["input_first"]=input_rows;backgrounds[backgrounds.size()-1]=row;
            }
            project={{"name",QString::fromStdString(model.metadata.name)},
                     {"path",observed->project()->path()},
                     {"structures",static_cast<int>(model.structures.size())},
                     {"structure_rows",structures},{"parameters",parameters},
                     {"aliases",aliases},{"constraints",constraints},
                     {"backgrounds",backgrounds},
                     {"calculating",observed->project()->calculating()},
                     {"cell_a",model.structures.size()!=1?QJsonValue():QJsonValue(model.structures.front()->cell.length_a.value.get())},
                     {"cell_a_free",model.structures.size()!=1?QJsonValue():QJsonValue(model.structures.front()->cell.length_a.free.get())},
                     {"report_embedded",observed->project()->report()->embedLibraries()},
                     {"can_undo",observed->project()->canUndo()},{"can_redo",observed->project()->canRedo()}};
        }
        return {{"alive",true},
                {"environment",Object{{"documents_root",QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)},
                    {"temporary_documents_root",temporary_documents},
                    {"policy","Temporary XDG user-dirs Documents parent; no project destination seeded; HOME/auth untouched"}}},
                {"singleton_identity",singleton==observed&&qml_assistant==observed->assistant()},
                {"engine_parent",observed->parent()==engine.get()},
                {"cpp_ownership",QJSEngine::objectOwnership(observed)==QJSEngine::CppOwnership},
                {"connected",assistant->connected()},{"state",assistant->state()},
                {"available_efforts",QJsonArray::fromStringList(assistant->availableEfforts())},
                {"selected_effort",assistant->selectedEffort()},
                {"last_error",assistant->lastError()},{"messages",model_rows(assistant->messages())},
                // Read the original current Session model without marking it viewed or dismissing history.
                {"app_messages",Object{{"rows",model_rows(observed->loadWarnings())},
                    {"count",observed->loadWarnings()->count()},
                    {"unviewed_count",observed->loadWarnings()->unviewedCount()}}},
                {"show_actions",assistant->showActions()},
                {"action_transitions",action_transitions},{"ui_sequence",ui_sequence},
                {"work_report",QJsonObject::fromVariantMap(assistant->workReportReceipt())},
                {"context",assistant->contextPreview()},
                {"context_consent_required",assistant->contextConsentRequired()},
                {"selected_files",model_rows(assistant->selectedFiles())},
                {"models",model_rows(assistant->models())},{"pending_plan",pending_plan_snapshot(assistant->pendingPlan())},
                {"pending_question",pending_question_snapshot(assistant->pendingQuestion())},
                {"active_job",assistant->activeJobId()},{"can_cancel",assistant->canCancel()},
                {"project",project},{"texts",texts},{"controls",controls},{"fit_starts",observed_fit_starts},
                {"disclosures",disclosures},{"width",window->width()},{"height",window->height()}};
    };
    const auto runs_directly=[](const QProcess& process,const QString& runtime) {
        return QFileInfo(process.program()).canonicalFilePath()==runtime;
    };
    // The app starts a runtime through its guard (assistant_guard_launch.cpp): app pid, runtime, its arguments.
    const auto runs_guarded=[](const QProcess& process,const QString& runtime) {
        const auto guard=QFileInfo(edi_app::assistant_guard_executable()).canonicalFilePath();
        return !guard.isEmpty() && QFileInfo(process.program()).canonicalFilePath()==guard &&
            process.arguments().value(0)==QString::number(QCoreApplication::applicationPid()) &&
            process.arguments().value(1)==runtime;
    };
    auto close_owned_session_write=[&](QPointer<edi_app::FitViewModel> interrupted_fit={}) {
        if(!observed || !window || qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT").isEmpty())
            throw std::runtime_error("controlled write fault requires the original scripted-fixture Main owner");
        QPointer<edi_app::AssistantViewModel> vm=observed->assistant();
        QPointer<edi_app::CodexAgent> agent;QPointer<QProcess> child;
        const auto expected=QFileInfo(qEnvironmentVariable("EDI_CODEX_DEVELOPMENT_EXECUTABLE")).canonicalFilePath();
        const auto fixture=QFileInfo(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT")).canonicalPath();
        if(expected.isEmpty() || fixture.isEmpty() || QFileInfo(expected).canonicalPath()!=fixture)
            throw std::runtime_error("write fault refuses any process outside the exact owned fixture directory");
        for(auto* candidate:vm->findChildren<edi_app::CodexAgent*>()) {
            if(candidate->parent()!=vm || candidate->outputOwnerState()!=edi_app::CodexAgent::OutputOwnerState::Live)continue;
            for(auto* process:candidate->findChildren<QProcess*>(QString(),Qt::FindDirectChildrenOnly)) {
                if(process->state()!=QProcess::Running || (!runs_directly(*process,expected) && !runs_guarded(*process,expected)))continue;
                if(child)throw std::runtime_error("ambiguous owned scripted runtime child");
                child=process;agent=candidate;
            }
        }
        if(!child || !agent || child->parent()!=agent || !vm || observed->assistant()!=vm)
            throw std::runtime_error("the original current scripted runtime child was not proved");
        const auto pid=child->processId();qlonglong parent=-1;
#if defined(Q_OS_LINUX)
        QFile status(QStringLiteral("/proc/")+QString::number(pid)+"/status");
        if(status.open(QIODevice::ReadOnly))for(const auto& line:status.readAll().split('\n'))
            if(line.startsWith("PPid:"))parent=line.mid(5).trimmed().toLongLong();
        if(parent!=QCoreApplication::applicationPid())throw std::runtime_error("actual owned child OS parent was not proved on this platform");
#else
        if(!interrupted_fit)throw std::runtime_error("actual owned child OS parent was not proved on this platform");
#endif
        session_fault_facts["write_child_pid"]=QString::number(pid);
        session_fault_facts["write_child_parent"]=QString::number(parent);
        session_fault_facts["script_path"]=expected;
        session_fault_facts["original_vm_child"]=true;
        QObject::disconnect(session_transport_failure_watch);
        session_transport_failure_watch=QObject::connect(agent.data(),&edi_app::CodexAgent::failed,
            &session_fault_observer,[&,interrupted_fit](const QString& error){
                session_fault_facts["actual_transport_error"]=error;
                session_fault_facts["actual_transport_failed_signal"]=true;
                if(interrupted_fit) {
                    fit_fault["transport_failure"]=true;
                    fit_fault["running_after_transport_fault"]=interrupted_fit->running();
                }
            },Qt::DirectConnection);
        if(interrupted_fit) {
#ifdef Q_OS_WIN
            child->kill();
#else
            child->terminate();
#endif
            fit_fault["transport_stopped"]=child->waitForFinished(3000);
        } else {
            child->closeWriteChannel();
            session_fault_facts["public_close_write_channel_invoked"]=true;
        }
    };
    // Arm before the ordinary request. Sample the qualifying state and dispatch once
    // in the same GUI callback, without a snapshot or client round trip between them.
    std::unique_lock<std::recursive_timed_mutex> report_mirror_hold;
    QTimer guarded_input_timer;
    guarded_input_timer.setInterval(10);
    Object guarded_input;
    Object guarded_input_receipt;
    QElapsedTimer guarded_slide;
    QObject::connect(&guarded_input_timer, &QTimer::timeout, &guarded_input_timer, [&] {
        try {
            if (!observed || !window) throw std::runtime_error("original input owner retired");
            QQmlExpression guard(qmlContext(window), window, guarded_input["guard"].toString());
            const auto value = guard.evaluate();
            if (guard.hasError()) throw std::runtime_error(guard.error().toString().toStdString());
            if (value.toString() == "null") {
                guarded_slide.invalidate();
                return;
            }
            const auto before = decode(value.toString().toUtf8()).toObject();
            if (before.isEmpty()) throw std::runtime_error("guard must return an original boundary or null");
            const auto action = guarded_input["action"].toString();
            if (const auto now = action == "stop" ? QStringList() : sliding(); !now.isEmpty()) {
                // The app would take the press, so sample again.
                if (!guarded_slide.isValid()) guarded_slide.start();
                if (guarded_slide.elapsed() <= longest_slide) return;
                throw std::runtime_error(("the app still slides 2 s after the timed press was due (" + now.join(", ") + "); no input was sent").toStdString());
            }
            guarded_input_timer.stop();
            if (action == "click") click(find_control(guarded_input["name"].toString()), {}, false);
            else if (action == "key") {
                auto* focus = window->activeFocusItem();
                if (!focus || focus->objectName() != before["fieldName"].toString())
                    throw std::runtime_error("original search field is no longer the real input recipient");
                QTest::keyClick(window, guarded_input["key"].toString().at(0).toLatin1());
            } else observed->assistant()->cancel();
            guarded_input_receipt = {{"delivered", true}, {"before", before}, {"waited_ms", guarded_slide.isValid() ? guarded_slide.elapsed() : 0}};
        } catch (const std::exception& error) {
            guarded_input_timer.stop();
            guarded_input_receipt = {{"delivered", false}, {"error", QString::fromUtf8(error.what())}};
        }
    });
    const auto execute_command=[&](const QByteArray& line) {
        ++qml_warning_command;qml_warning_phase="command";qml_warning_operation="decode";
        const auto qml_warning_boundary=qScopeGuard([&] {qml_warning_phase="between_commands";qml_warning_operation.clear();});
        if (dispatch_trace) dispatch_trace->write("command_started", {{"command", QString::number(qml_warning_command)}});
        const auto dispatch_trace_boundary = qScopeGuard([&] {
            if (dispatch_trace) dispatch_trace->write("command_finished",
                {{"command", QString::number(qml_warning_command)}, {"operation", qml_warning_operation.left(64)}});
        });
        try {
            auto input=decode(line).toObject();
            auto op=input["op"].toString();Object result;
            qml_warning_operation=op;
            if (dispatch_trace) dispatch_trace->watch(observed ? observed->assistant() : nullptr);
            if((!observed || !window) && op!="inspect" && op!="destroy" && op!="session_fault_facts" && op!="property_notification_read")throw std::runtime_error("the original Main owner has retired");
            static const QSet<QString> presses{"calibrate_observer","click","click_link","dialog_ok","file_answer","manual_key",
                "markdown_copy","message_input","message_link_click","send_text","session_row_click","sign_in"};
            press_wait = {};
            if (presses.contains(op)) await_rest();
            if(op=="message_snapshot") {
                e11_a2a_phase::requireDeclaredPhase();
                const auto identity=input["row_id"].toString();
                if(identity.isEmpty())throw std::invalid_argument("An exact current snapshot row identity is required");
                QPointer<QObject> original;
                for(auto* object:objects(window)) {
                    auto* item=qobject_cast<QQuickItem*>(object);
                    if(!item || item->window()!=window || object->property("rowId").toString()!=identity ||
                        object->metaObject()->indexOfProperty("humanDetailsSnapshot")<0)continue;
                    if(original && original!=object)throw std::runtime_error("The actual snapshot row is ambiguous");
                    original=object;
                }
                if(!original)throw std::runtime_error("The actual snapshot row is not realized");
                e11_a2a_phase::requirePhaseConsumer(original);
                result=QJsonObject::fromVariantMap(e11_a2a_phase::snapshot(original));
                result["row_id"]=original->property("rowId").toString();
                result["kind"]=original->property("kind").toString();
                result["status"]=original->property("status").toString();
                result["current_owner"]=original->property("assistant").value<QObject*>()==observed->assistant();
            } else
            if(op=="message_input") {
                const auto identity=input["row_id"].toString(),name=input["name"].toString();
                const auto action=input["action"].toString("click");
                if(identity.isEmpty() || (name!="assistant.activity.toggle" && name!="assistant.command.toggle" && name!="assistant.activity.copy"))
                    throw std::invalid_argument("exact original row identity and declared activity control required");
                QPointer<QQuickItem> target,original_row;
                for(auto* object:objects(window)) {
                    auto* item=qobject_cast<QQuickItem*>(object);
                    if(!item || item->objectName()!=name)continue;
                    for(auto* ancestor=item->parentItem();ancestor;ancestor=ancestor->parentItem())
                        if(ancestor->property("rowId").toString()==identity) {
                            if(target && target!=item)throw std::runtime_error("ambiguous realized original row control");
                            target=item;original_row=ancestor;break;
                        }
                }
                if(!target || !original_row) {
                    result={{"reached",false},{"reason","original row/control is not realized"},{"row_id",identity}};
                } else {
                    const auto scene=target->mapToScene(QPointF(target->width()/2,target->height()/2));
                    bool exposed=target->window()==window && target->isVisible() && target->isEnabled()
                        && target->width()>0 && target->height()>0 && QRectF(0,0,window->width(),window->height()).contains(scene);
                    for(auto* ancestor=target->parentItem();ancestor;ancestor=ancestor->parentItem())
                        if(!ancestor->isVisible() || !ancestor->isEnabled() || (ancestor->clip()
                            && !QRectF(0,0,ancestor->width(),ancestor->height()).contains(ancestor->mapFromScene(scene))))exposed=false;
                    if(!exposed)result={{"reached",false},{"reason","original control center is not exposed in its original window/clipping ancestors"},{"row_id",identity}};
                    else {
                        if(action=="hover") {QTest::mouseMove(window,scene.toPoint());drain();}
                        else if(action=="click")click(target);
                        else throw std::invalid_argument("only genuine mouse click/hover is supported");
                        result={{"reached",true},{"row_id",identity},{"name",name},{"action",action},
                            {"same_row_after",bool(original_row)&&original_row->property("rowId").toString()==identity},
                            {"same_window_after",bool(target)&&target->window()==window},
                            {"clipboard",QGuiApplication::clipboard()->text()}};
                    }
                }
            } else
            if(op=="messages_probe") {
                const auto model_name=input["model"].toString("messages");
                const auto property=observed->assistant()->property(model_name.toUtf8().constData());
                auto* model=qobject_cast<edi_app::RowTableModel*>(property.value<QObject*>());
                if(!model)throw std::invalid_argument("an actual public Assistant RowTableModel property is required");
                const auto mode=input["mode"].toString("snapshot");
                const auto role_names=model->roleNames();
                auto role_number=[&](const QString& name) {for(auto it=role_names.cbegin();it!=role_names.cend();++it)if(it.value()==name.toUtf8())return it.key();return -1;};
                if(mode=="watch") {
                    stop_message_model_watch();message_model_events=Array{};message_model_watched=model;capture_message_cells=input["capture_cells"].toBool();message_model_cells=capture_message_cells?snapshot_message_cells():Array{};
                    if(capture_message_cells) {
                        result["initial_cells"]=message_model_cells;
                        result["empty_cell"]=empty_message_cell;
                        result["empty_cell_state"]=message_cell_state(empty_message_variant);
                    }
                    message_model_connections.push_back(QObject::connect(model,&QAbstractItemModel::dataChanged,&message_model_observer,
                        [&](const QModelIndex& first,const QModelIndex& last,const QList<int>& roles){
                            Array names,all;
                            const auto live=message_model_watched?message_model_watched->roleNames():QHash<int,QByteArray>{};
                            for(const auto role:roles)names.append(QString::fromUtf8(live.value(role,QByteArray::number(role))));
                            for(auto it=live.cbegin();it!=live.cend();++it)all.append(QString::fromUtf8(it.value()));
                            Object event{{"kind","dataChanged"},{"first",first.row()},{"last",last.row()},{"roles",names},{"all_role_names",all}};
                            if(capture_message_cells) {
                                const auto after=snapshot_message_cells();Array changed;
                                event["cells"]=after;event["announced_before"]=message_model_cells;
                                for(qsizetype row=0;row<after.size();++row) {
                                    const auto next=after[row].toObject();
                                    const auto before=row<message_model_cells.size()?message_model_cells[row].toObject():Object{};
                                    for(auto it=next.begin();it!=next.end();++it)
                                        if(before.value(it.key()).toString(empty_message_cell)!=it.value().toString())
                                            changed.append(Object{{"row",static_cast<int>(row)},{"role",it.key()}});
                                }
                                event["changed_cells"]=changed;
                                // Public visible_ already contains all spans. Advance only
                                // the cells this signal actually announces.
                                if(first.row()>=0 && last.row()>=first.row() && last.row()<message_model_cells.size() && after.size()==message_model_cells.size()) {
                                    for(int row=first.row();row<=last.row();++row) {
                                        auto announced=message_model_cells[row].toObject();
                                        const auto current=after[row].toObject();
                                        if(roles.isEmpty())announced=current;
                                        else for(const auto role:roles) {
                                            const auto name=QString::fromUtf8(live.value(role,QByteArray::number(role)));
                                            announced[name]=current.value(name);
                                        }
                                        message_model_cells[row]=announced;
                                    }
                                } else event["observer_error"]="invalid dataChanged population";
                                event["announced_after"]=message_model_cells;
                            }
                            message_model_events.append(event);
                        }));
                    message_model_connections.push_back(QObject::connect(model,&QAbstractItemModel::rowsInserted,&message_model_observer,[&](const QModelIndex&,int first,int last){
                        Object event{{"kind","insert"},{"first",first},{"last",last}};
                        if(capture_message_cells) {
                            event["cells"]=snapshot_message_cells();event["announced_before"]=message_model_cells;
                            if(first>=0 && last>=first && first<=message_model_cells.size())
                                for(int row=first;row<=last;++row)message_model_cells.insert(row,Object{});
                            else event["observer_error"]="invalid insertion population";
                            event["announced_after"]=message_model_cells;
                        }
                        message_model_events.append(event);
                    }));
                    message_model_connections.push_back(QObject::connect(model,&QAbstractItemModel::rowsRemoved,&message_model_observer,[&](const QModelIndex&,int first,int last){
                        Object event{{"kind","remove"},{"first",first},{"last",last}};
                        if(capture_message_cells) {
                            event["cells"]=snapshot_message_cells();event["announced_before"]=message_model_cells;
                            if(first>=0 && last>=first && last<message_model_cells.size())
                                for(int row=last;row>=first;--row)message_model_cells.removeAt(row);
                            else event["observer_error"]="invalid removal population";
                            event["announced_after"]=message_model_cells;
                        }
                        message_model_events.append(event);
                    }));
                    message_model_connections.push_back(QObject::connect(model,&QAbstractItemModel::rowsMoved,&message_model_observer,[&](const QModelIndex&,int first,int last,const QModelIndex&,int destination){
                        Object event{{"kind","move"},{"first",first},{"last",last},{"destination",destination}};
                        if(capture_message_cells) {event["cells"]=snapshot_message_cells();event["observer_error"]="unexpected move in original indexed Rows";}
                        message_model_events.append(event);
                    }));
                    message_model_connections.push_back(QObject::connect(model,&QAbstractItemModel::modelReset,&message_model_observer,[&]{
                        Object event{{"kind","reset"}};
                        if(capture_message_cells) {event["cells"]=snapshot_message_cells();event["observer_error"]="unexpected reset in original indexed Rows";}
                        message_model_events.append(event);
                    }));
                } else if(mode=="events") {
                    result["events"]=message_model_events;
                    if(input["clear"].toBool())message_model_events=Array{};
                } else if(mode=="stop") {
                    result["events"]=message_model_events;stop_message_model_watch();
                } else if(mode=="send") {
                    observed->assistant()->send(input["text"].toString());
                } else if(mode=="read" || mode=="roles") {
                    const int row=input["row"].toInt(-1);
                    if(row<0 || row>=model->count())throw std::invalid_argument("an existing public model row is required");
                    if(mode=="read") {
                        const auto role=input["role"].toString();const auto number=role_number(role);const auto api=input["api"].toString("data");
                        const int repetitions=input["repetitions"].toInt(1);
                        if((model_name=="messages" && !QStringList{"id","kind","text","status"}.contains(role)) || number<0 || (api!="data" && api!="get") || repetitions<1 || repetitions>4096)throw std::invalid_argument("finite public role read required");
                        const auto index=model->index(row);QVariant value;QElapsedTimer timer;timer.start();
                        for(int n=0;n<repetitions;++n)value=api=="data"?model->data(index,number):model->get(row,role);
                        const auto elapsed=timer.nsecsElapsed();
                        result["read"]=Object{{"api",api},{"role",role},{"repetitions",repetitions},{"elapsed_ns",static_cast<double>(elapsed)},{"type",QString::fromUtf8(value.typeName()?value.typeName():"")},{"scalar",QJsonValue::fromVariant(value)}};
                    } else {
                        Array roles;const auto marker=input["marker"].toString().toUtf8();
                        for(auto it=role_names.cbegin();it!=role_names.cend();++it) {
                            const auto value=model->data(model->index(row),it.key());
                            const auto encoded=encode(Object{{"value",QJsonValue::fromVariant(value)}});
                            roles.append(Object{{"name",QString::fromUtf8(it.value())},{"type",QString::fromUtf8(value.typeName()?value.typeName():"")},
                                {"encoded_bytes",static_cast<double>(encoded.size())},{"sha256",QString::fromLatin1(QCryptographicHash::hash(encoded,QCryptographicHash::Sha256).toHex())},
                                {"marker_present",!marker.isEmpty()&&encoded.contains(marker)}});
                        }
                        result["roles"]=roles;
                    }
                } else if(mode!="snapshot")throw std::invalid_argument("unknown finite messages probe mode");
                result["model"]=model_name;result["count"]=model->count();result["state"]=observed->assistant()->state();
                Array names;for(auto it=role_names.cbegin();it!=role_names.cend();++it)names.append(QString::fromUtf8(it.value()));result["role_names"]=names;
            } else
            if(op=="missing_constructor") {
                auto incomplete=fixture.dependencies;
                switch(input["index"].toInt()) {
                    case 0: incomplete.request={};break;
                    case 1: incomplete.open_browser={};break;
                    case 2: incomplete.read_record={};break;
                    case 3: incomplete.write_record={};break;
                    case 4: incomplete.erase_record={};break;
                    case 5: incomplete.list_registrations={};break;
                    case 6: incomplete.unix_seconds={};break;
                    case 7: incomplete.monotonic_ms={};break;
                }
                auto count=fixture.services.size();bool rejected=false;
                try {
                    if(input["owner"].toString()=="session") {edi_app::Session invalid(std::move(incomplete),nullptr);}
                    else {edi_app::AssistantViewModel invalid(std::move(incomplete),nullptr);}
                } catch(const std::invalid_argument&) {rejected=true;}
                result={{"rejected",rejected},{"service_calls",static_cast<double>(fixture.services.size()-count)}};
            } else if(op=="configure_refusal") {
                auto candidate=std::make_unique<edi_app::Session>(fixture.dependencies,nullptr);
                if(input["kind"].toString()=="null") candidate.reset();
                if(input["kind"].toString()=="parented") candidate->setParent(engine.get());
                bool rejected=false;
                try {edi_app::configure_engine(*engine,std::move(candidate));}
                catch(const std::invalid_argument&) {rejected=true;}
                result={{"rejected",rejected},{"original_preserved",engine->singletonInstance<edi_app::Session*>("edi.app","Session")==observed}};
            } else if(op=="sign_in") {click(find_control("assistant.connection"));if(!accept_dialog()) throw std::runtime_error("real connection disclosure dialog not available");}
            else if(op=="accept_context") observed->assistant()->signIn();
            else if(op=="refresh_usage") observed->assistant()->refreshUsage();
            else if(op=="tool_specs") result={{"tools",edi_app::assistant_native_tool_specs()}};
            else if(op=="embedded_skills") {
                Array resources;
                for(const auto& skill:edi::assistant::detail::skill_resource_data())
                    resources.push_back(Object{{"id",QString::fromUtf8(skill.id.data(),skill.id.size())},
                        {"sha256",QString::fromUtf8(skill.sha256.data(),skill.sha256.size())},
                        {"content",QString::fromUtf8(skill.content.data(),skill.content.size())}});
                const auto index=edi::assistant::detail::skill_index_data();
                result={{"index",QJsonDocument::fromJson(QByteArray(index.data(),index.size())).object()},
                    {"resources",resources}};
            }
            else if(op=="capture_frame") {
                const auto path=input["path"].toString();
                if(path.isEmpty()||!window->isExposed())throw std::runtime_error("current Main frame is not exposed");
                const auto image=window->grabWindow();
                result={{"saved",!image.isNull()&&image.save(path)},{"width",image.width()},{"height",image.height()}};
            }
            else if(op=="activity_description") {
                const auto id=input["row_id"].toString();Object original;
                for(const auto& entry:model_rows(observed->assistant()->messages())) {
                    const auto row=entry.toObject();if(row.value("id")==id)original=row;
                }
                if(original.isEmpty())throw std::runtime_error("current original message identity required");
                QQmlComponent component(engine.get(),QUrl("qrc:/qt/qml/edi/app/qml/Components/AssistantMessage.qml"));
                std::unique_ptr<QObject> row(component.createWithInitialProperties({
                    {"kind",original.value("kind").toString()},{"status",original.value("status").toString()},
                    {"text",original.value("text").toString()},{"rowId",id},
                    {"payload",original.value("payload").toObject().toVariantMap()},
                    {"assistant",QVariant::fromValue(observed->assistant())}},engine->rootContext()));
                if(!row)throw std::runtime_error(component.errorString().toStdString());
                row->setParent(window);auto* item=qobject_cast<QQuickItem*>(row.get());
                if(!item)throw std::runtime_error("original message must be a visual item");
                item->setParentItem(window->contentItem());item->setWidth(440);
                auto* disclosure=row->property("detailsDisclosure").value<QObject*>();
                if(!disclosure || !disclosure->setProperty("checked",true))throw std::runtime_error("original disclosure unavailable");
                drain();
                auto* editor=row->property("detailsEditor").value<QObject*>();
                if(!editor)throw std::runtime_error("original description editor unavailable");
                result={{"description",editor->property("text").toString()}};
            }
            else if(op=="pattern_inputs") {
                if(!observed->project())throw std::runtime_error("pattern input capture requires current project");
                const auto& model=*observed->project()->assistantProject();Array patterns;
                for(std::size_t i=0;i<model.experiments.size();++i) {
                    const auto& member=model.experiments[i];
                    if(member->experiment_type.effective_sample_form()==edi::SampleFormEnum::SINGLE_CRYSTAL)continue;
                    patterns.append(pattern_inputs(edi::capture_pattern(model,i),QString::fromStdString(
                        edi::KeyTraits<edi::BraggPdExperiment>::canonical(member->name.value()))));
                }
                result={{"patterns",patterns}};
            }
            else if(op=="scientific_receipt") {
                if(!observed->project())throw std::runtime_error("scientific receipt requires current project");
                Array files;
                for(const auto& [path,text]:observed->project()->savedFiles())
                    files.append(Object{{"relative",QString::fromStdString(path)},{"text",QString::fromStdString(text)}});
                result={{"files",files}};
            }
            else if(op=="open_first_example") {
                const auto ids=edi_app::ExampleListModel::bundledIds();
                if(ids.empty())throw std::runtime_error("no actual bundled example available");
                result={{"id",ids.front()},{"opened",observed->openExample(ids.front())}};
            }
            else if(op=="pending_open_save_as") {
                const auto source=input["source"].toString(),destination=input["destination"].toString();
                auto read=[&]{QFile f(source);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();};
                const auto original=read();
                if(original.isEmpty())throw std::runtime_error("pending Open source is absent before its native action");
                bool armed=true,hooked=false,saved=false,source_during=false;QString hook_error;
                QMetaObject::Connection path_connection;
                const auto changed=QObject::connect(observed,&edi_app::Session::projectChanged,observed,[&]{
                    if(!armed||!observed->project())return;
                    auto* owner=observed->project();
                    path_connection=QObject::connect(owner,&edi_app::ProjectViewModel::pathChanged,observed,[&,owner]{
                        if(!armed||observed->project()!=owner)return;
                        armed=false;hooked=true;
                        try {saved=observed->saveAs(QUrl::fromLocalFile(destination));source_during=read()==original;}
                        catch(const std::exception& e){hook_error=QString::fromUtf8(e.what());}
                    });
                });
                bool opened=false;
                try{opened=observed->openProject(QUrl::fromLocalFile(source));}
                catch(...){QObject::disconnect(changed);QObject::disconnect(path_connection);throw;}
                QObject::disconnect(changed);QObject::disconnect(path_connection);
                result={{"opened",opened},{"hooked",hooked},{"saved",saved},{"source_preserved_during_pending_save",source_during},
                    {"hook_error",hook_error},{"location",observed->locationText()},
                    {"current_path",observed->project()?observed->project()->path():QString()}};
            }
            else if(op=="live_worker_root_boundary") {
                const QPointer<edi_app::ProjectViewModel> original=observed->project();
                if(!original)throw std::runtime_error("live root witness requires original native owner");
                const auto root=original->project().scan_data_root.empty()?original->path():QString::fromStdString(original->project().scan_data_root);
                const auto files=QDir(root+"/experiments").entryList({"*.edi"},QDir::Files,QDir::Name);
                if(files.empty())throw std::runtime_error("live root witness requires real native experiment file");
                const auto file=root+"/experiments/"+files.front();
                QTemporaryDir links(QDir::tempPath()+"/edi-root-identity-XXXXXX");
                if(!links.isValid())throw std::runtime_error("root identity link directory unavailable");
                const auto link=links.filePath("original-native-inode");
                std::filesystem::create_hard_link(file.toStdString(),link.toStdString());
                struct Reader {std::mutex mutex;std::condition_variable cv;std::atomic<bool> entered{false},done{false},release{false};bool before=false,after=false;};
                const auto reader=std::make_shared<Reader>();
                original->assistantWorker().submit("tests.actual-root-reader",[reader,file,link](const edi::work::CancelToken& cancel,const edi::work::Emit&)->edi::work::Delivery{
                    auto read=[&]{QFile f(file);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();};
                    const auto bytes=read();reader->before=!bytes.isEmpty();reader->entered=true;reader->cv.notify_all();
                    {std::unique_lock lock(reader->mutex);while(!cancel.cancelled()&&!reader->release)reader->cv.wait_for(lock,std::chrono::milliseconds(1));}
                    std::error_code error;
                    reader->after=read()==bytes&&std::filesystem::equivalent(file.toStdString(),link.toStdString(),error)&&!error;
                    reader->done=true;reader->cv.notify_all();return {};
                });
                {std::unique_lock lock(reader->mutex);if(!reader->cv.wait_for(lock,std::chrono::seconds(2),[&]{return reader->entered.load();})){reader->release=true;reader->cv.notify_all();throw std::runtime_error("actual model Worker did not enter native file read");}}
                auto preserved=[&]{std::error_code error;return std::filesystem::equivalent(file.toStdString(),link.toStdString(),error)&&!error;};
                const auto kind=input["kind"].toString();bool nested=false,nested_opened=false,about=false,protected_about=false,protected_nested=false;
                const auto about_connection=QObject::connect(observed,&edi_app::Session::projectAboutToChange,observed,[&]{
                    if(observed->project()==original){about=true;protected_about=preserved();}
                });
                QMetaObject::Connection changed;
                if(kind=="nested")changed=QObject::connect(observed,&edi_app::Session::projectChanged,observed,[&]{
                    if(nested)return;nested=true;
                    nested_opened=observed->openProject(QUrl::fromLocalFile(input["successor"].toString()));
                    protected_nested=reader->done.load()?reader->after:preserved();
                });
                bool opened=false;QString operation_error;
                try {
                    opened=kind=="example"?observed->openExample(input["target"].toString()):observed->openProject(QUrl::fromLocalFile(input["target"].toString()));
                }catch(const std::exception& e){operation_error=QString::fromUtf8(e.what());}
                // Opening an example only asks for it: the project changes once its copy has been read.
                QElapsedTimer wait;wait.start();
                while(kind=="example" && opened && original && observed->project()==original && wait.elapsed()<5000)drain(1);
                QObject::disconnect(changed);QObject::disconnect(about_connection);drain(40);
                // Its deletion waits for the event loop below this command, so it gets its turn here.
                while(original && wait.elapsed()<5000) {
                    QCoreApplication::sendPostedEvents(original,QEvent::DeferredDelete);
                    drain(1);
                }
                const bool retired_destroyed=original.isNull();
                const bool protected_while_live=reader->done.load()?reader->after:preserved();
                reader->release=true;reader->cv.notify_all();
                bool done=false;{std::unique_lock lock(reader->mutex);done=reader->cv.wait_for(lock,std::chrono::seconds(2),[&]{return reader->done.load();});}
                result={{"opened",opened},{"operation_error",operation_error},{"about_reached",about},{"file_identity_at_about",protected_about},
                    {"nested_reached",nested},{"nested_opened",nested_opened},{"file_preserved_after_nested",protected_nested},
                    {"original_destroyed",retired_destroyed},{"file_preserved_while_worker_live",protected_while_live},
                    {"actual_worker_entered",reader->entered.load()},{"actual_worker_finished",done},{"native_file_read_before",reader->before},{"native_file_read_after",reader->after},
                    {"native_fit_exercised",false},{"original_root",root}};
            }
            else if(op=="object_names") {
                Array names;
                for (auto* object : objects(window))
                    if (!object->objectName().isEmpty()) names.append(object->objectName());
                result={{"names", names}};
            }
            else if(op=="evaluate") {
                QQmlExpression expression(qmlContext(window),window,input["expression"].toString());
                const auto value=expression.evaluate();
                if(expression.hasError())throw std::runtime_error(expression.error().toString().toStdString());
                result={{"value",QJsonValue::fromVariant(value)}};
            } else if(op=="session_wheel") {
                QPointer<QQuickItem> target=qobject_cast<QQuickItem*>(find_control("assistant.sessions.list"));
                const int delta=input["angle_y"].toInt(-120);
                if(!target || target->window()!=window || !target->isVisible() || !target->isEnabled()
                    || target->width()<=0 || target->height()<=0 || (delta!=-120 && delta!=120))
                    throw std::runtime_error("original current sessions viewport is not exposed for one real wheel step");
                const auto scene=target->mapToScene(QPointF(target->width()/2,target->height()/2));
                bool clipped=!QRectF(0,0,window->width(),window->height()).contains(scene);
                for(auto* parent=target->parentItem();parent;parent=parent->parentItem())
                    if(!parent->isVisible() || !parent->isEnabled() || (parent->clip()
                        && !QRectF(0,0,parent->width(),parent->height()).contains(parent->mapFromScene(scene))))clipped=true;
                if(clipped)throw std::runtime_error("original sessions wheel center is clipped");
                const auto before=target->property("contentY").toDouble();
                auto current_source=[&]() -> QObject* {if(!target)return nullptr;const auto value=target->property("sourceModel");return value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toQObject():value.value<QObject*>();};
                QPointer<QObject> source=current_source();
                const auto count=target->property("count").toInt();
                QWheelEvent wheel(scene,window->mapToGlobal(scene.toPoint()),QPoint{},QPoint(0,delta),
                    Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                wheel.setAccepted(false);QCoreApplication::sendEvent(window,&wheel);drain();
                result={{"name","assistant.sessions.list"},{"accepted",wheel.isAccepted()},
                    {"content_y_before",before},{"content_y_after",target?target->property("contentY").toDouble():before},
                    {"count_before",count},{"count_after",target?target->property("count").toInt():0},
                    {"same_window",bool(target)&&target->window()==window},
                    {"same_source_model",bool(target)&&source&&current_source()==source.data()}};
            }
            else if(op=="manual_key") {
                const auto key=input["key"].toString();
                if(key=="select_all")QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);
                else if(key=="return")QTest::keyClick(window,Qt::Key_Return);
                else if(key=="escape")QTest::keyClick(window,Qt::Key_Escape);
                else if(key=="tab")QTest::keyClick(window,Qt::Key_Tab);
                else if(key=="down")QTest::keyClick(window,Qt::Key_Down);
                else throw std::invalid_argument("unsupported finite manual key");
            } else if(op=="arm_guarded_input") {
                const auto action = input["action"].toString();
                const auto key = input["key"].toString();
                const bool printable_key = key.size()==1 && key.at(0).unicode()>=0x20 && key.at(0).unicode()<=0x7e;
                if (guarded_input_timer.isActive() || input["guard"].toString().isEmpty() ||
                    ((action != "click" || input["name"].toString().isEmpty()) &&
                     (action != "key" || !printable_key) && action != "stop"))
                    throw std::invalid_argument("one guarded click, single search key, or Stop is required");
                guarded_input = input;
                guarded_input_receipt = {{"delivered", false}};
                guarded_slide.invalidate();
                guarded_input_timer.start();
            } else if(op=="guarded_input_receipt") {
                if (!input["keep_armed"].toBool()) guarded_input_timer.stop();
                result = guarded_input_receipt;
            } else if(op=="manual_text") {
                for(const QChar character:input["text"].toString()) {
                    QKeyEvent press(QEvent::KeyPress,0,Qt::NoModifier,QString(character));
                    QKeyEvent release(QEvent::KeyRelease,0,Qt::NoModifier,QString(character));
                    QCoreApplication::sendEvent(window,&press);QCoreApplication::sendEvent(window,&release);
                }
            } else if(op=="manual_ime") {
                auto* focus=QGuiApplication::focusObject();
                if(!focus)throw std::runtime_error("actual focused input is missing");
                QInputMethodEvent event(input["preedit"].toString(),{});
                event.setCommitString(input["commit"].toString());
                QCoreApplication::sendEvent(focus,&event);
            } else if(op=="focused_input") {
                auto* focus=QGuiApplication::focusObject();
                result={{"name",focus?focus->objectName():QString()},
                    {"text",focus?focus->property("text").toString():QString()},
                    {"preedit",focus?focus->property("preeditText").toString():QString()}};
            } else if(op=="ui_property") {
                auto* object=find(input["name"].toString());
                if(!object)throw std::runtime_error("actual requested control is absent");
                if(input.contains("value") && !object->setProperty(input["property"].toString().toUtf8().constData(),input["value"].toVariant()))
                    throw std::runtime_error("actual control property is not writable");
                result={{"value",QJsonValue::fromVariant(object->property(input["property"].toString().toUtf8().constData()))}};
            } else if(op=="file_answer") {
                bool found=false;
                for(auto* object:objects(window)) {
                    if(!object->property("visible").toBool() || !object->property("selectedFile").isValid())continue;
                    if(input["physical"].toBool()) {
                        const QUrl requested=QUrl::fromLocalFile(input["path"].toString());
                        const QPointer<QObject> original(object);
                        if(!object->setProperty("currentFolder",QUrl::fromLocalFile(QFileInfo(requested.toLocalFile()).absolutePath())))
                            throw std::runtime_error("the actual file chooser folder is not writable");
                        QPointer<QQuickItem> entry;
                        QElapsedTimer wait;wait.start();
                        while(!entry && wait.elapsed()<3000) {
                            drain(1);
                            for(auto* candidate:objects(window)) {
                                auto* item=qobject_cast<QQuickItem*>(candidate);
                                if(item && item->objectName().startsWith("fileDialogDelegate") && item->isVisible()
                                    && item->isEnabled() && item->property("file").toUrl()==requested) {
                                    if(entry && entry!=item)throw std::runtime_error("the actual chooser file entry is ambiguous");
                                    entry=item;
                                }
                            }
                        }
                        if(!entry || !entry->window())throw std::runtime_error("the actual chooser file entry is not realized");
                        const QPointer<QQuickWindow> chooser(entry->window());
                        const QPoint center=entry->mapToScene(QPointF(entry->width()/2,entry->height()/2)).toPoint();
                        if(!QRect(QPoint(),chooser->size()).contains(center) || !entry->isVisible() || !entry->isEnabled())
                            throw std::runtime_error("the actual chooser file entry is not reachable");
                        chooser->requestActivate();drain();
                        refuse_in_slide();
                        QTest::mouseDClick(chooser,Qt::LeftButton,Qt::NoModifier,center);drain();
                        result={{"answered",bool(original)&&!original->property("visible").toBool()},
                            {"physical",true},{"selected_file",original?original->property("selectedFile").toUrl().toString():QString()}};
                        found=true;break;
                    } else if(input["reject"].toBool()) {
                        if(!QMetaObject::invokeMethod(object,"reject"))throw std::runtime_error("ordinary file dialog rejection unavailable");
                    } else {
                        if(!object->setProperty("selectedFile",QUrl::fromLocalFile(input["path"].toString())) ||
                           !QMetaObject::invokeMethod(object,"accept"))throw std::runtime_error("ordinary file dialog selection/acceptance unavailable");
                    }
                    found=true;break;
                }
                if(!input["physical"].toBool())result={{"answered",found}};
            } else if(op=="arm_estimate_publication") {
                QObject::disconnect(publication_fault);publication_fault_hits=0;publication_undo_seen=false;
                auto* owner=observed->project();
                if(!owner)throw std::runtime_error("publication fixture requires current actual project");
                const auto mode=input["mode"].toString();
                const auto minimum=input["minimum_points"].toInt();
                const auto replacement=input["replacement"].toString();
                publication_fault=QObject::connect(owner,&edi_app::ProjectViewModel::projectEdited,owner,[&,mode,owner,minimum,replacement] {
                    if(minimum && (owner->project().experiments.empty() || owner->project().experiment().background.size()<static_cast<std::size_t>(minimum)))return;
                    if(publication_fault_hits++)return;
                    publication_undo_seen=owner->canUndo();
                    if(mode=="retire")observed->closeProject();
                    else if(mode=="replace")observed->openProject(QUrl::fromLocalFile(replacement));
                    else if(mode=="bad_alloc")throw std::bad_alloc();
                    else throw std::runtime_error("independent actual postwrite publication failure");
                },Qt::DirectConnection);
            } else if(op=="publication_fault") {
                const auto* project=observed->project();
                result={{"hits",publication_fault_hits},{"undo_seen",publication_undo_seen},
                        {"edit_refusal_persistent",project && project->editRefusalPersistent()}};
            } else if(op=="arm_fit_boundary_fault") {
                auto* fit=observed->project()?observed->project()->fit():nullptr;
                if(!fit || fit->running())throw std::runtime_error("the actual idle Fit owner is required");
                const auto mode=input["mode"].toString();
                if(mode!="disconnect" && mode!="presentation")
                    throw std::invalid_argument("declared fit boundary fault required");
                QObject::disconnect(fit_running_fault);QObject::disconnect(fit_finished_fault);
                fit_fault={{"started",0},{"ended",0},{"finished",0}};
                fit_running_fault=QObject::connect(fit,&edi_app::FitViewModel::runningChanged,fit,[&,fit,mode] {
                    const auto key=fit->running()?"started":"ended";
                    const auto count=fit_fault.value(key).toInt();
                    fit_fault[key]=count+1;
                    if(fit->running() && !count && mode=="disconnect") {
                        const QPointer<edi_app::FitViewModel> original(fit);
                        QTimer::singleShot(0,fit,[&,original] {
                            if(!original || !original->running())return;
                            try {close_owned_session_write(original);}
                            catch(const std::exception& failure) {fit_fault["witness_error"]=QString::fromUtf8(failure.what());}
                        });
                    }
                },Qt::DirectConnection);
                fit_finished_fault=QObject::connect(fit,&edi_app::FitViewModel::finished,fit,[&,mode] {
                    const auto count=fit_fault.value("finished").toInt();
                    fit_fault["finished"]=count+1;
                    if(!count && mode=="presentation")throw FixtureFitPresentationFailure();
                },Qt::DirectConnection);
            } else if(op=="fit_boundary_fault") {
                result=fit_fault;
            } else if(op=="release_previous_startup_peer") {
                if(!resume_previous_guard())
                    throw std::runtime_error("the original retiring startup fixture peer is absent");
                result={{"resumed",true}};
            } else if(op=="startup_account_transport") {
                const auto request=input["request_id"].toString();
                const auto runtime=QFileInfo(qEnvironmentVariable("EDI_CODEX_DEVELOPMENT_EXECUTABLE")).canonicalFilePath();
                const auto fixture=QFileInfo(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT")).canonicalPath();
                const auto guard=QFileInfo(edi_app::assistant_guard_executable()).canonicalFilePath();
                if(request.isEmpty() || runtime.isEmpty() || fixture.isEmpty() || guard.isEmpty() ||
                    QFileInfo(runtime).canonicalPath()!=fixture)
                    throw std::runtime_error("startup transport observation requires the exact offline fixture");
                const auto agents=observed->assistant()->findChildren<edi_app::CodexAgent*>(QString(),Qt::FindDirectChildrenOnly);
                QProcess* child=nullptr;
                for(auto* agent:agents) {
                    if(agent->outputOwnerState()!=edi_app::CodexAgent::OutputOwnerState::Live ||
                        !edi_app::CodexAgentTestAccess::usageQueue(*agent).value("pending_account_read_ids").toArray().contains(request))continue;
                    for(auto* process:agent->findChildren<QProcess*>(QString(),Qt::FindDirectChildrenOnly)) {
                        if(process->state()!=QProcess::Running || QFileInfo(process->program()).canonicalFilePath()!=guard ||
                            process->arguments().value(1)!=runtime)continue;
                        if(child)throw std::runtime_error("ambiguous startup account transport");
                        child=process;
                    }
                }
                if(!child)throw std::runtime_error("the current guarded transport does not own this startup account request");
                result={{"guard_pid",static_cast<double>(child->processId())}};
            } else if(op=="arm_reopen_release_fault") {
                const auto mode=input["mode"].toString();
                if(mode!="stale-proof" && mode!="reconnect-start")
                    throw std::invalid_argument("declared saved reopen fault required");
                QPointer<edi_app::AssistantViewModel> vm=observed->assistant();
                const auto agents=vm->findChildren<edi_app::CodexAgent*>(QString(),Qt::FindDirectChildrenOnly);
                if(agents.size()!=1 || agents.front()->outputOwnerState()!=edi_app::CodexAgent::OutputOwnerState::Live)
                    throw std::runtime_error("the original active account preflight transport is required");
                const auto location=input["path"].toString();
                QObject::disconnect(reopen_release_fault);
                reopen_fault={{"hits",0}};
                reopen_release_fault=QObject::connect(agents.front(),&edi_app::CodexAgent::outputOwnersReleased,
                    &session_fault_observer,[&,vm,mode,location] {
                        if(!vm || !observed || observed->assistant()!=vm || !observed->project() ||
                            reopen_fault.value("hits").toInt())return;
                        reopen_fault["hits"]=1;
                        if(mode=="stale-proof") {
                            const auto token=vm->beginSkillSourceSelection();
                            reopen_fault["changed"]=!token.isEmpty() && vm->addSkillSource(token,QUrl::fromLocalFile(location));
                        } else {
                            QDir root(location);
                            const auto local=QDir(edi_app::app_local_data_location());
                            if(!root.canonicalPath().startsWith(local.canonicalPath()+'/'))return;
                            QStringList workspaces;
                            for(const auto& child:root.entryList(QDir::Dirs|QDir::NoDotAndDotDot))
                                if(QFileInfo(root.filePath(child+"/workspace")).isDir())workspaces.push_back(child+"/workspace");
                            if(workspaces.size()==1)reopen_fault["changed"]=root.rename(workspaces.front(),workspaces.front()+".held");
                        }
                    },Qt::DirectConnection);
            } else if(op=="reopen_release_fault") {
                result=reopen_fault;
            } else if(op=="estimate_outcome") {
                const auto receipt=observed->project()->estimateBackgroundOutcome();
                result={{"applied",receipt.applied},{"published",receipt.published},{"message",receipt.message}};
            } else if(op=="capture_sequence") {
                if (report_mirror_hold.owns_lock() || !input["successor"].isString())
                    throw std::invalid_argument("one real report writer and its successor folder are required");
                // The real save/mirror mutex keeps the old background writer from
                // completing while the successor reaches its own terminal capture.
                report_mirror_hold = std::unique_lock(edi_app::project_folder_mutex());
                Array receipts;
                receipts.push_back(QJsonObject::fromVariantMap(observed->assistant()->captureWorkReport()));
                result["opened"]=observed->openProject(QUrl::fromLocalFile(input["successor"].toString()));
                observed->assistant()->signIn();
                receipts.push_back(QJsonObject::fromVariantMap(observed->assistant()->captureWorkReport()));
                result["receipts"]=receipts;
            } else if(op=="release_report_mirror") {
                result["released"] = report_mirror_hold.owns_lock();
                report_mirror_hold = {};
            }
            else if(op=="show_actions") observed->assistant()->setShowActions(input["enabled"].toBool());
            else if(op=="selected_begin") result={{"token",observed->assistant()->beginFileSelection()}};
            else if(op=="selected_add") {
                QList<QUrl> files;
                for(const auto& path:input["paths"].toArray())files.push_back(QUrl::fromLocalFile(path.toString()));
                result={{"added",observed->assistant()->addSelectedFiles(input["token"].toString(),files)}};
            }
            else if(op=="send_text") {
                QPointer<QObject> composer=find_property_owner("assistant.composer","text");
                const QPointer<edi_app::Session> original_session=observed;
                const QPointer<edi_app::ProjectViewModel> original_project=observed?observed->project():nullptr;
                const bool original_project_present=original_project!=nullptr;
                if(!composer)throw std::runtime_error("original current composer text property owner is absent or ambiguous");
                if(!composer->setProperty("text",input["text"].toString()))throw std::runtime_error("original composer text property write was refused");
                const auto original_owner=[&] {
                    return composer && observed==original_session && observed && (!original_project_present || original_project) && observed->project()==original_project &&
                        find_property_owner("assistant.composer","text")==composer;
                };
                if(!original_owner())throw std::runtime_error("original composer owner retired before Send; no input was sent");
                click(find_control("assistant.send"),original_owner);
            } else if(op=="accept_dialog") result={{"accepted",accept_dialog()}};
            else if(op=="sc_input") {
                if(!observed->project())throw std::runtime_error("SC input witness requires actual current native project");
                auto& model=*observed->project()->assistantProject();
                if(model.experiments.empty()||!model.experiments.front()->reflections)throw std::runtime_error("published SC reflections unavailable");
                auto& bank=*model.experiments.front();auto& data=*bank.reflections;
                const auto mode=input["mode"].toString("snapshot"),field=input["field"].toString();
                if(mode!="snapshot"&&mode!="column"&&mode!="equal"&&mode!="replace"&&mode!="truncate")throw std::invalid_argument("finite SC witness mode required");
                if(mode!="snapshot") {
                    if(field=="sample_form") {
                        if(input["value"]!="powder"&&input["value"]!="single crystal")throw std::invalid_argument("finite declared sample form required");
                        bank.experiment_type.sample_form=input["value"]=="powder"?edi::SampleFormEnum::POWDER:edi::SampleFormEnum::SINGLE_CRYSTAL;
                    } else if(field=="computed") {
                        auto values=data.intensity_calc.values();if(values.empty())throw std::runtime_error("published calculated control unavailable");
                        values.front()+=input["value"].toDouble();data.intensity_calc=edi::ComputedColumn<double>(std::make_shared<const std::vector<double>>(std::move(values)));
                    } else {
                        const auto change=[&](auto& column) {
                            auto values=column.get();using Value=typename std::remove_cvref_t<decltype(values)>::value_type;
                            if(mode=="truncate") {
                                const auto count=input["count"].toInt(-1);
                                if(count<0 || static_cast<std::size_t>(count)>values.size())throw std::invalid_argument("an existing measured-column prefix is required");
                                values.resize(static_cast<std::size_t>(count));
                            } else if(values.empty())throw std::runtime_error("genuine measured column required");
                            else if(mode!="equal") {
                                const auto value=input["value"].toDouble(std::numeric_limits<double>::quiet_NaN());
                                if(!std::isfinite(value))throw std::invalid_argument("finite measured replacement required");
                                if constexpr(std::is_integral_v<Value>)if(value!=std::trunc(value)||value<std::numeric_limits<Value>::min()||value>std::numeric_limits<Value>::max())throw std::invalid_argument("int32 measured index required");
                                values.front()=static_cast<Value>(value);
                            }
                            column=std::move(values);
                        };
                        if(field=="h")change(data.index_h);else if(field=="k")change(data.index_k);else if(field=="l")change(data.index_l);
                        else if(field=="intensity")change(data.intensity_meas);else if(field=="sigma")change(data.intensity_meas_su);else if(field=="wavelength")change(data.wavelength);
                        else throw std::invalid_argument("unknown measured SC column");
                        if(mode=="replace") {auto replacement=data;bank.reflections.reset();bank.reflections.emplace(std::move(replacement));}
                    }
                }
                const auto facts=[](const auto& column) {
                    const auto& values=column.get();using Value=typename std::remove_cvref_t<decltype(values)>::value_type;
                    return Object{{"count",static_cast<double>(values.size())},{"element_bytes",static_cast<int>(sizeof(Value))},
                        {"first",values.empty()?QJsonValue():QJsonValue(static_cast<double>(values.front()))},
                        {"last",values.empty()?QJsonValue():QJsonValue(static_cast<double>(values.back()))}};
                };
                const auto& now=*bank.reflections;
                result={{"rectangular",now.rectangular()},{"sample_form",bank.experiment_type.effective_sample_form()==edi::SampleFormEnum::POWDER?"powder":"single crystal"},
                    {"columns",Object{{"h",facts(now.index_h)},{"k",facts(now.index_k)},{"l",facts(now.index_l)},
                        {"intensity",facts(now.intensity_meas)},{"sigma",facts(now.intensity_meas_su)},{"wavelength",facts(now.wavelength)}}}};
                // Deliberately no projectEdited/revision/selected-file mutation: isolate borrowed raw identity.
            }
            else if(op=="outgoing_projection_cases") {
                Array rows;
                for(const auto& value:input["cases"].toArray()) {
                    const auto entry=value.toObject();const auto source=entry.value("source").toObject();
                    const auto role=entry.value("role")=="diagnostic"?edi_app::outgoing::Role::Diagnostic:edi_app::outgoing::Role::Result;
                    try {
                        const auto admitted=edi_app::outgoing::size(source,role);
                        const auto projected=edi_app::outgoing::project(source,role,admitted);
                        const auto bytes=QJsonDocument(projected).toJson(QJsonDocument::Compact);
                        rows.append(Object{{"rejected",false},{"size",static_cast<double>(admitted)},
                            {"wire_bytes",bytes.size()},{"wire",QString::fromUtf8(bytes)},{"projected",projected}});
                    }catch(const std::exception&){rows.append(Object{{"rejected",true}});}
                }
                result={{"cases",rows}};
            }
            else if(op=="transport_timing") {
                auto* agent=observed->assistant()->findChild<edi_app::CodexAgent*>();
                result=agent?edi_app::CodexAgentTestAccess::timing(*agent):Object{{"active",false},{"agent_present",false}};
            }
            else if(op=="transport_clock") {
                if(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT").isEmpty())throw std::runtime_error("internal clock check requires the owned offline peer");
                Object checks;auto require=[&](bool ok,const char* label){checks[label]=ok;if(!ok)throw std::runtime_error(label);};
                const auto executable=edi_app::CodexAgent::executable();
                const auto workspace=QFileInfo(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT")).absolutePath();
                edi_app::CodexAgent agent;int failures=0;bool started=false;
                QObject::connect(&agent,&edi_app::CodexAgent::started,&agent,[&]{started=true;});
                QObject::connect(&agent,&edi_app::CodexAgent::failed,&agent,[&]{++failures;});
                require(agent.start(executable,workspace),"clock_peer_started");
                QElapsedTimer wait;wait.start();while(!started&&wait.elapsed()<1000)drain(1);
                require(started&&failures==0,"clock_transport_ready");
                // start() owns a bounded bootstrap operation; end that role before the inactive control.
                agent.settleOperation();
                const auto generation=agent.outputGeneration();
                const QJsonValue native("clock-native"),human("clock-human"),foreign("clock-foreign");
                edi_app::CodexAgentTestAccess::receive(agent,{{"id",native},{"method","item/tool/call"},{"params",Object{{"tool","inspect_project"},{"arguments",Object{{"purpose","finite clock role"}}}}}});
                edi_app::CodexAgentTestAccess::receive(agent,{{"id",human},{"method","item/tool/requestUserInput"},{"params",Object{}}});
                require(!agent.beginNativeWork(native,generation)&&!agent.beginHumanWait(human,generation),"inactive_operation_cannot_wait");
                agent.beginOperation(0,0);
                require(!edi_app::CodexAgentTestAccess::expiredAt(agent,edi_app::CodexAgentTestAccess::future(agent)),"active_task_has_no_day_expiry");
                require(!agent.beginNativeWork(foreign,generation)&&!agent.beginNativeWork(native,generation+1),"native_identity_guard_retained");
                require(agent.beginNativeWork(native,generation),"unlimited_native_work_accepted");
                require(!agent.setNativeWorkWaiting(foreign,generation,true)&&!agent.setNativeWorkWaiting(native,generation+1,true),"native_wait_identity_guard_retained");
                require(agent.setNativeWorkWaiting(native,generation,true),"unlimited_native_presentation_wait_accepted");
                require(!agent.beginHumanWait(foreign,generation)&&!agent.beginHumanWait(human,generation+1),"human_identity_guard_retained");
                require(agent.beginHumanWait(human,generation),"unlimited_human_wait_accepted");
                require(!edi_app::CodexAgentTestAccess::expiredAt(agent,edi_app::CodexAgentTestAccess::future(agent))&&failures==0,"overlapping_unlimited_waits_do_not_expire");
                require(agent.endHumanWait(human,generation)&&agent.setNativeWorkWaiting(native,generation,false)&&agent.endNativeWork(native,generation),"original_waits_end_normally");
                agent.settleOperation();require(!agent.beginNativeWork(native,generation),"settled_operation_cannot_restart_wait");
                agent.beginOperation(0,0);require(agent.beginNativeWork(native,generation),"later_unlimited_operation_usable");
                agent.retire();require(!agent.beginNativeWork(native,generation)&&!agent.endHumanWait(human,generation),"retired_generation_cannot_resume_wait");
                edi_app::CodexAgent control;bool control_started=false;int control_failures=0;
                QObject::connect(&control,&edi_app::CodexAgent::started,&control,[&]{control_started=true;});
                QObject::connect(&control,&edi_app::CodexAgent::failed,&control,[&]{++control_failures;});
                require(control.start(executable,workspace),"control_peer_started");wait.restart();while(!control_started&&wait.elapsed()<1000)drain(1);
                require(control_started,"control_transport_ready");
                control.beginOperation(0,0);const auto id=control.request("initialize",Object{{"clientInfo",Object{{"name","finite-clock-control"}}}});
                require(!id.isEmpty()&&edi_app::CodexAgentTestAccess::expireIssuedControl(control,id)&&control_failures==1&&control.failureKind()!=edi_app::CodexAgent::FailureKind::OperationDeadline,"individual_protocol_deadline_remains_bounded");
                edi_app::CodexAgent short_clock;int short_failures=0;bool short_started=false;
                QObject::connect(&short_clock,&edi_app::CodexAgent::failed,&short_clock,[&]{++short_failures;});
                QObject::connect(&short_clock,&edi_app::CodexAgent::started,&short_clock,[&]{short_started=true;});
                require(short_clock.start(executable,workspace),"short_clock_peer_started");wait.restart();while(!short_started&&wait.elapsed()<1000)drain(1);
                require(short_started,"short_clock_transport_ready");
                short_clock.beginOperation(5,5);drain(150);
                require(short_failures==1&&short_clock.failureKind()==edi_app::CodexAgent::FailureKind::OperationDeadline,"explicit_short_deadline_positive_control");
                result={{"checks",checks}};
            }
            else if(op=="clear_ui_sequence") ui_sequence=Array{};
            else if(op=="dialog_ok") {
                auto* dialog=find(input["name"].toString());
                if(!dialog || !dialog->property("visible").toBool())throw std::runtime_error("actual original visible dialog is absent");
                const auto role=input["role"].toString("ok");
                const QMap<QString,QString> expressions{{"ok","standardButton(Dialog.Ok)"},{"save","standardButton(Dialog.Save)"},
                    {"discard","standardButton(Dialog.Discard)"},{"cancel","standardButton(Dialog.Cancel)"},
                    {"close","standardButton(Dialog.Close)"}};
                if(!expressions.contains(role))throw std::invalid_argument("closed original standard dialog role required");
                QQmlExpression expression(qmlContext(dialog),dialog,expressions.value(role));
                const auto button=expression.evaluate().value<QObject*>();
                if(expression.hasError())throw std::runtime_error(expression.error().toString().toStdString());
                if(!button)throw std::runtime_error("actual original standard dialog button is absent");
                QPointer<QObject> original_dialog=dialog,original_button=button;
                std::unique_ptr<QSignalSpy> pressed;
                if(input.contains("role"))pressed=std::make_unique<QSignalSpy>(button,SIGNAL(pressedChanged()));
                click(button);
                if(input.contains("role"))result={{"role",role},{"actual_dialog_name",input["name"]},
                    {"pressed_changes",pressed?pressed->count():0},{"original_dialog_after",bool(original_dialog)},
                    {"original_button_after",bool(original_button)}};
            }
            else if(op=="click") click(find_control(input["name"].toString()));
            else if(op=="open") result={{"opened",observed->openProject(QUrl::fromLocalFile(input["path"].toString()))}};
            else if(op=="create") result={{"created",observed->createProject(input["name"].toString(),"independent fixture")}};
            else if(op=="close_project") observed->closeProject();
            else if(op=="save_as") result={{"saved",observed->saveAs(QUrl::fromLocalFile(input["path"].toString()))}};
            else if(op=="save_project_as") result={{"saved",observed->saveProjectAs(
                QUrl::fromLocalFile(input["path"].toString()),input["zip"].toBool(),input["copy"].toBool())}};
            else if(op=="save") result={{"saved",observed->save()}};
            else if(op=="session_association_snapshot") {
                const auto target=input["thread_id"].toString();
                if(target.isEmpty() || target.toUtf8().size()>static_cast<qsizetype>(edi::assistant::Limits::id_bytes))
                    throw std::invalid_argument("exact fixture-created original session ID required");
                const auto settingsPath=edi_app::settings_file_path();
                if(settingsPath.isEmpty())throw std::runtime_error("original fresh host settings path unavailable");
                const QFileInfo info(settingsPath);
                result={{"target",target},{"settings_path",settingsPath},{"settings_exists",info.exists()},
                    {"settings_canonical",info.canonicalFilePath()},{"settings_is_symlink",info.isSymLink()},
                    {"settings_owner_id",static_cast<double>(info.ownerId())},{"settings_bytes",static_cast<double>(info.size())},
                    {"record_found",false},{"read_only",true},{"store_sync_or_write",false}};
                QFile originalFile(settingsPath);
                if(originalFile.open(QIODevice::ReadOnly)) {
                    result["settings_sha256"]=QString::fromLatin1(QCryptographicHash::hash(originalFile.readAll(),QCryptographicHash::Sha256).toHex());
                } else result["settings_read_error"]=originalFile.errorString();
                // The FIRST exact key/IniFormat reader; never materialize other
                // records, account email, credentials or raw settings in output.
                QSettings settings(settingsPath,QSettings::IniFormat);
                const auto bytes=settings.value(QStringLiteral("Assistant/Providers/chatgpt/sessions")).toByteArray();
                result["settings_status"]=static_cast<int>(settings.status());
                result["association_bytes"]=bytes.size();
                result["association_sha256"]=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
                QJsonParseError error;
                const auto document=QJsonDocument::fromJson(bytes,&error);
                result["association_parse_error"]=error.errorString();
                result["association_json_valid"]=error.error==QJsonParseError::NoError && document.isObject();
                if(error.error==QJsonParseError::NoError && document.isObject()) {
                    const auto index=document.object();result["version"]=index.value("version");
                    const auto record=index.value("threads").toObject().value(target).toObject();
                    const bool found=record.value("thread")==target && record.value("originator")=="edi";
                    result["record_found"]=found;
                    if(found) {
                        Object retained;
                        for(const auto* key:{"thread","originator","approved","inputs","metadata","selected","skills","skillConfiguration","capabilities","cacheCleared"})
                            if(record.contains(QLatin1StringView(key)))retained[QLatin1StringView(key)]=record.value(QLatin1StringView(key));
                        retained["draft_sha256"]=QString::fromLatin1(QCryptographicHash::hash(record.value("draft").toString().toUtf8(),QCryptographicHash::Sha256).toHex());
                        retained["draft_characters"]=record.value("draft").toString().size();
                        Array files;
                        for(const auto& value:record.value("files").toArray()) {
                            const auto file=value.toObject();Object retainedFile;
                            for(const auto* key:{"id","name","bytes","consumed","source","canonical","identity","sha256"})
                                if(file.contains(QLatin1StringView(key)))retainedFile[QLatin1StringView(key)]=file.value(QLatin1StringView(key));
                            files.append(retainedFile);
                        }
                        retained["files"]=files;result["record"]=retained;
                    }
                }
            }
            else if(op=="save_readback_snapshot") {
                QPointer<edi_app::ProjectViewModel> original=observed?observed->project():nullptr;
                if(!original || original->path().isEmpty())throw std::runtime_error("original current owned project required for read-only Save facts");
                const auto path=original->path();auto& model=*original->assistantProject();
                auto parameters=[](edi::Project& source) {
                    Array rows;
                    for(const auto& entry:edi::parameter_entries(source)) {
                        const auto& item=*entry.parameter;const auto uncertainty=item.uncertainty.get();
                        rows.append(Object{{"path",QString::fromStdString(entry.path)},{"value",item.value.get()},
                            {"uncertainty",uncertainty.is_known()?QJsonValue(*uncertainty.number()):QJsonValue()},
                            {"free",item.free.get()},{"dependence",static_cast<int>(item.dependence)}});
                    }
                    return rows;
                };
                auto digest=[](const std::vector<double>& values) {
                    Array data;for(const auto value:values)data.append(std::isfinite(value)?QJsonValue(value):QJsonValue());
                    return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(data).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex());
                };
                Array banks;
                for(const auto& bank:model.experiments) {
                    Object row{{"id",QString::fromStdString(bank->name.value())},{"native_current",bank->computed_current()},{"has_data",bool(bank->data)}};
                    const edi_app::ExperimentViewModel* view=nullptr;
                    for(auto* candidate:original->experimentModels())if(candidate && candidate->experiment()==bank.get())view=candidate;
                    row["original_view_found"]=view!=nullptr;
                    if(bank->data && view) {
                        const auto& raw=bank->data->intensity_calc.values();const auto& status=bank->data->calc_status.values();
                        const auto& graph=view->patternSource();const auto& axis=bank->data->axis();
                        if(input["inspection_reference"].toBool()) {
                            // Opt-in original-engine scalar CLASS evidence, not
                            // summary arithmetic or inclusion policy. Defaults unchanged.
                            Object classes;
                            const auto classify=[&](const char* name,const auto& values) {
                                Array cells;
                                for(std::size_t i=0;i<axis.size();++i) {
                                    if(i>=values.size())cells.append("missing");
                                    else if(std::isnan(values[i]))cells.append("nan");
                                    else if(std::isinf(values[i]))cells.append(values[i]>0?"positive_infinity":"negative_infinity");
                                    else cells.append("finite");
                                }
                                classes[name]=cells;
                            };
                            classify("x",axis);classify("measured",bank->data->intensity_meas);classify("sigma",bank->data->intensity_meas_su);
                            classify("calculated",raw);classify("background",bank->data->intensity_bkg.values());classify("residual",bank->data->residual.values());
                            Array originalStatus;for(const auto& value:status)originalStatus.append(QString::fromStdString(value));
                            row["original_inspection_cell_classes"]=classes;row["original_native_status_rows"]=originalStatus;
                            row["original_pattern_generation"]=QString::number(view->patternGeneration());
                        }
                        const std::vector<double> empty;const auto& chart=graph.calc?*graph.calc:empty;
                        bool equal=raw.size()==chart.size();qsizetype included=0,available=0,chartAvailable=0;
                        for(std::size_t i=0;i<raw.size();++i) {
                            if(i<status.size() && status[i]=="incl") {++included;if(std::isfinite(raw[i]))++available;}
                            if(i<chart.size() && !(raw[i]==chart[i] || (std::isnan(raw[i])&&std::isnan(chart[i]))))equal=false;
                        }
                        for(const auto value:chart)if(std::isfinite(value))++chartAvailable;
                        row["axis_rows"]=static_cast<qint64>(axis.size());row["native_calc_rows"]=static_cast<qint64>(raw.size());
                        row["included_rows"]=included;row["included_native_finite"]=available;row["graph_finite"]=chartAvailable;
                        row["graph_current"]=graph.current;row["graph_rows"]=static_cast<qint64>(chart.size());
                        row["graph_axis_matches_native"]=graph.x && *graph.x==axis;
                        row["graph_equals_native_calc"]=equal;row["native_calc_sha256"]=digest(raw);row["graph_calc_sha256"]=digest(chart);
                    }
                    banks.append(row);
                }
                Array descriptors;
                for(const auto& entry:edi::model_descriptors(model)) {
                    descriptors.append(Object{{"path",QString::fromStdString(entry.path)},
                        {"uid",QString::fromStdString(entry.uid)},{"value",entry.value},
                        {"block_kind",QString::fromStdString(entry.block_kind)},
                        {"block_name",QString::fromStdString(entry.block_name)},
                        {"category",QString::fromStdString(entry.category)},
                        {"row_label",QString::fromStdString(entry.row_label)},
                        {"name",QString::fromStdString(entry.name)}});
                }
                result={{"path",path},{"session_last_error",observed->lastError()},{"modified",original->modified()},
                    {"calculating",original->calculating()},{"current_parameters",parameters(model)},
                    {"current_descriptors",descriptors},{"banks",banks},
                    {"readback_recalculates_or_adopts",false}};
                try {
                    Array warnings;
                    auto disk=edi::load_project(path.toStdString(),[&](const std::string& message){warnings.append(QString::fromStdString(message));});
                    result["disk_literal_parameters"]=parameters(disk);
                    edi::complete_relations(disk); // FIRST normal dependent-value reader, on the local disk model ONLY.
                    result["disk_relations_completed"]=true;
                    result["disk_decoded_parameters"]=parameters(disk);result["disk_read_warnings"]=warnings;result["disk_decoded"]=true;
                } catch(const std::exception& error) {result["disk_decoded"]=false;result["disk_read_error"]=QString::fromUtf8(error.what());}
                result["project_last_error"]=original->lastError();
                result["metadata_last_modified"]=QString::fromStdString(model.metadata.last_modified);
                Array registry;
                auto* table=original->parameters();
                const auto nativeEntries=edi::parameter_entries(model);
                for(int index=0;index<table->count();++index) {
                    auto* item=qobject_cast<edi_app::ParameterItem*>(table->item(index,QStringLiteral("parameter")));
                    if(!item || !item->parameter())throw std::runtime_error("actual original typed Registry parameter owner unavailable");
                    const auto rowPath=table->text(index,QStringLiteral("path"));
                    const auto native=std::find_if(nativeEntries.begin(),nativeEntries.end(),[&](const auto& entry){
                        return QString::fromStdString(entry.path)==rowPath;
                    });
                    registry.append(Object{{"path",rowPath},{"item_path",item->path()},
                        {"value",item->value()},{"uncertainty",item->uncertainty()},
                        {"has_uncertainty",item->hasUncertainty()},{"free",item->isFree()},
                        {"dependence",static_cast<int>(item->parameter()->dependence)},
                        {"descriptor",item->isDescriptorValue()},
                        {"native_parameter_identity_matches",!item->isDescriptorValue() && native!=nativeEntries.end() && native->parameter==item->parameter()},
                        {"refinable",item->isRefinable()},{"fittable",item->isFittable()},
                        {"uid",item->uid()},{"block_kind",item->blockKind()},{"block_name",item->blockName()},
                        {"category",item->category()},{"row_label",item->rowLabel()},{"name",item->name()}});
                }
                result["registry_parameters"]=registry;
                Array textSemantics;
                try {
                    const auto fresh=edi::project_edi_files(model); // FIRST projection, used only to detect stale app cache, NOT a numerical formatting oracle.
                    for(const auto& [relative,text]:original->savedFiles()) {
                        const auto expected=std::find_if(fresh.begin(),fresh.end(),[&](const auto& row){return row.first==relative;});
                        auto local=edi::project_with_file_text(model,relative,text);
                        edi::complete_relations(local);
                        textSemantics.append(Object{{"file",QString::fromStdString(relative)},
                            {"sha256",QString::fromLatin1(QCryptographicHash::hash(QByteArray::fromStdString(text),QCryptographicHash::Sha256).toHex())},
                            {"fresh_sha256",expected==fresh.end()?QString():QString::fromLatin1(QCryptographicHash::hash(QByteArray::fromStdString(expected->second),QCryptographicHash::Sha256).toHex())},
                            {"matches_fresh_projection",expected!=fresh.end() && expected->second==text},
                            {"parameters",parameters(local)}});
                    }
                    result["text_semantics"]=textSemantics;
                } catch(const std::exception& error) {result["text_error"]=QString::fromUtf8(error.what());result["text_semantics"]=textSemantics;}
                auto reportParameters=[](const edi::ReportModel& report) {
                    Array values;
                    for(const auto& item:report.parameters)values.append(Object{{"id",QString::fromStdString(item.unique_name)},
                        {"value",item.value},{"uncertainty",item.su?QJsonValue(*item.su):QJsonValue()},{"free",item.free}});
                    return values;
                };
                result["report_parameters"]=reportParameters(original->report()->reportModel());
                try {result["native_report_parameters"]=reportParameters(edi::build_report(model,edi::effective_report_options(model)));}
                catch(const std::exception& error) {result["native_report_error"]=QString::fromUtf8(error.what());}
                result["original_owner_current"]=original && observed && observed->project()==original && original->path()==path;
            }
            else if(op=="report_toggle") observed->project()->report()->setEmbedLibraries(!observed->project()->report()->embedLibraries());
            else if(op=="undo") observed->project()->undo();
            else if(op=="session_row_click") {
                const auto id=input["thread_id"].toString();QPointer<QQuickItem> row,area;
                if(id.isEmpty())throw std::invalid_argument("exact original public session row ID required");
                for(auto* object:objects(window)) {
                    auto* item=qobject_cast<QQuickItem*>(object);
                    if(!item || item->property("threadId").toString()!=id || !item->isVisible())continue;
                    if(row && row!=item)throw std::runtime_error("ambiguous original realized session row");row=item;
                }
                if(row)for(auto* item:row->childItems()) {
                    if(!item->property("acceptedButtons").isValid() || !(item->property("acceptedButtons").toInt()&Qt::LeftButton)
                        || item->parentItem()!=row || item->width()<=0 || item->width()>=row->width()-1 || std::abs(item->height()-row->height())>1)continue;
                    if(area)throw std::runtime_error("ambiguous original row-owned session input area");area=item;
                }
                if(!row || !area)result={{"reached",false},{"reason","original session row/declared input area is not realized"},{"thread_id",id}};
                else {
                    const auto scene=area->mapToScene(QPointF(area->width()/2,area->height()/2));
                    bool exposed=area->window()==window && area->isVisible() && area->isEnabled()
                        && QRectF(0,0,window->width(),window->height()).contains(scene);
                    for(auto* parent=area->parentItem();parent;parent=parent->parentItem())
                        if(!parent->isVisible() || !parent->isEnabled() || (parent->clip()
                            && !QRectF(0,0,parent->width(),parent->height()).contains(parent->mapFromScene(scene))))exposed=false;
                    if(!exposed)result={{"reached",false},{"reason","original session row input center is clipped/inactive"},{"thread_id",id}};
                    else {
                        QSignalSpy pressed(area.data(),SIGNAL(pressedChanged()));
                        dispatch_click(area, window, scene.toPoint());drain();
                        result={{"reached",true},{"thread_id",id},{"actual_pressed_changes",pressed.count()},
                            {"same_row_after",bool(row)&&row->property("threadId").toString()==id},
                            {"same_window_after",bool(area)&&area->window()==window}};
                    }
                }
            }
            else if(op=="archive_probe_open") {
                const auto key=input["key"].toString(),relative=input["relative"].toString();
                const auto root=edi_app::app_local_data_location();
                const auto path=QDir::cleanPath(root+"/"+relative);
                if(key.isEmpty() || public_archives.count(key) || relative.isEmpty() || QDir::isAbsolutePath(relative)
                    || !(relative=="assistant/history.json" || relative.startsWith("assistant/history/"))
                    || !path.startsWith(root+"/assistant/") || relative.contains(".."))
                    throw std::invalid_argument("unique test archive and original run-owned history namespace required");
                Object copied;
                const auto source=input["source"].toString();
                if(!source.isEmpty()) {
                    const auto owned=QFileInfo(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT")).canonicalPath();
                    const auto actual=QFileInfo(source).canonicalFilePath();
                    if(actual.isEmpty() || owned.isEmpty() || !actual.startsWith(owned+"/") || QFileInfo::exists(path))
                        throw std::runtime_error("archive preload requires an unchanged captured snapshot inside this exact fixture and an absent target");
                    QFile original(actual);if(!original.open(QIODevice::ReadOnly))throw std::runtime_error("captured archive snapshot unavailable");
                    const auto bytes=original.readAll();original.close();
                    if(!QDir().mkpath(QFileInfo(path).absolutePath()))throw std::runtime_error("run-owned archive parent unavailable");
                    QFile output(path);if(!output.open(QIODevice::WriteOnly)||!output.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)||output.write(bytes)!=bytes.size())throw std::runtime_error("exact archive snapshot copy failed");output.close();
                    copied={{"source",actual},{"bytes",static_cast<double>(bytes.size())},{"sha256",QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())},{"exact_copy",true}};
                }
                auto handle=std::make_unique<PublicArchiveProbe>();auto* captured=handle.get();
                handle->archive=std::make_unique<edi_app::AssistantHistoryArchive>(&handle->receiver,path,
                    [captured](const edi_app::AssistantHistoryArchive::View& view){captured->latest=view;++captured->notices;},true);
                if(input["activate"].toBool(true))handle->archive->activate();
                public_archives.emplace(key,std::move(handle));
                result={{"opened",true},{"key",key},{"requested_path",path},{"copied",copied}};
            }
            else if(op=="archive_probe_retain") {
                const auto key=input["key"].toString();auto found=public_archives.find(key);
                if(found==public_archives.end())throw std::invalid_argument("original test archive handle required");
                const bool clear=input["logical_clear"].toBool();Array rows;Object captured;
                if(!clear) {
                    const auto source=input["source"].toString();const auto actual=QFileInfo(source).canonicalFilePath();
                    const auto owned=QFileInfo(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT")).canonicalPath();
                    if(actual.isEmpty() || owned.isEmpty() || !actual.startsWith(owned+"/"))throw std::runtime_error("retain requires a genuine byte-captured snapshot in this exact fixture");
                    QFile original(actual);if(!original.open(QIODevice::ReadOnly))throw std::runtime_error("genuine retained snapshot unavailable");
                    const auto bytes=original.readAll();QJsonParseError error;const auto parsed=QJsonDocument::fromJson(bytes,&error);
                    if(error.error!=QJsonParseError::NoError || !parsed.isArray())throw std::runtime_error("genuine archive source is not its original JSON array");
                    rows=parsed.array();captured={{"source",actual},{"bytes",static_cast<double>(bytes.size())},{"sha256",QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())}};
                }
                const bool accepted=found->second->archive->retain(rows,input["includes_initial"].toBool(),clear);
                result={{"accepted",accepted},{"logical_clear",clear},{"captured",captured}};
            }
            else if(op=="archive_probe_view") {
                const auto key=input["key"].toString();auto found=public_archives.find(key);
                if(found==public_archives.end())throw std::invalid_argument("original test archive handle required");
                const auto view=found->second->archive->view();
                result={{"path",view.path},{"initial_rows",view.initial_rows},{"latest_rows",view.latest_rows},
                    {"accepted",static_cast<double>(view.accepted)},{"durable",static_cast<double>(view.durable)},
                    {"clear",static_cast<double>(view.clear)},{"failure_revision",static_cast<double>(view.failure_revision)},
                    {"failure_stage",view.failure_stage?QString::fromUtf8(view.failure_stage):QString()},
                    {"loaded",view.loaded},{"includes_initial",view.includes_initial},{"pending",view.pending},
                    {"recovered",view.recovered},{"working",view.working},{"notices",static_cast<int>(found->second->notices)}};
            }
            else if(op=="archive_probe_close") {
                const auto key=input["key"].toString();auto found=public_archives.find(key);
                if(found==public_archives.end())throw std::invalid_argument("original test archive handle required");
                found->second->archive->closeOwner();result={{"closed",true}};
            }
            else if(op=="archive_probe_clear") {
                public_archive_barriers=edi_app::AssistantHistoryArchive::clearCaches(&public_archive_clear_receiver,[](const edi_app::AssistantHistoryArchive::View&) {});
                result={{"barriers",static_cast<int>(public_archive_barriers.size())}};
            }
            else if(op=="archive_probe_clear_view") {
                Array barriers;for(const auto& barrier:public_archive_barriers) {
                    const auto view=barrier.view();
                    barriers.append(Object{{"path",view.path},{"revision",static_cast<double>(barrier.revision())},
                        {"accepted",static_cast<double>(view.accepted)},{"durable",static_cast<double>(view.durable)},
                        {"failure_revision",static_cast<double>(view.failure_revision)},
                        {"failure_stage",view.failure_stage?QString::fromUtf8(view.failure_stage):QString()},
                        {"pending",view.pending},{"working",view.working},{"recovered",view.recovered}});
                }
                result={{"barriers",barriers}};
            }
            else if(op=="archive_probe_clear_retry") {
                const auto index=input["index"].toInt(-1);
                if(index<0 || static_cast<std::size_t>(index)>=public_archive_barriers.size())throw std::invalid_argument("original clear-barrier receipt required");
                const auto revision=public_archive_barriers[index].revision();
                result={{"accepted",public_archive_barriers[index].retry()},{"original_revision",static_cast<double>(revision)}};
            }
            else if(op=="archive_probe_merge") {
                auto read=[&](const char* field) {
                    const auto actual=QFileInfo(input[field].toString()).canonicalFilePath();
                    const auto owned=QFileInfo(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT")).canonicalPath();
                    if(actual.isEmpty() || owned.isEmpty() || !actual.startsWith(owned+"/"))throw std::runtime_error("merge requires actual byte-captured snapshots in this fixture");
                    QFile file(actual);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("captured merge source unavailable");
                    QJsonParseError error;const auto value=QJsonDocument::fromJson(file.readAll(),&error);
                    if(error.error!=QJsonParseError::NoError || !value.isArray())throw std::runtime_error("original captured history array required");return value.array();
                };
                const auto initial=read("initial_source"),current=read("current_source");
                result={{"rows",edi_app::merge_assistant_history(initial,current)}};
            }
            else if(op=="archive_probe_drop") {
                const auto key=input["key"].toString();auto found=public_archives.find(key);
                if(found==public_archives.end())throw std::invalid_argument("original test archive handle required");
                public_archives.erase(found);result={{"dropped",true}};
            }
            else if(op=="observe_file_urls") {
                // Opt-in same QDesktopServices observer; no application is launched.
                if(!urls.files_observed) {
                    QDesktopServices::setUrlHandler("file",&urls,"activate");
                    urls.files_observed=true;
                }
                result={{"installed",urls.files_observed},{"prior_activations",urls.activated}};
            }
            else if(op=="message_link_click") {
                const auto identity=input["row_id"].toString(),href=input["href"].toString();
                if(!urls.files_observed || identity.isEmpty() || href.isEmpty())
                    throw std::invalid_argument("exact row/link and explicit file handler observation required before input");
                const auto owner_current=capture_input_owner();
                QPointer<edi_app::AssistantMarkdown> presentation;
                QPointer<QQuickItem> body,original_row;
                for(auto* object:objects(window)) {
                    auto* candidate=qobject_cast<edi_app::AssistantMarkdown*>(object);if(!candidate)continue;
                    for(auto* parent=candidate->parentItem();parent;parent=parent->parentItem())
                        if(parent->property("rowId").toString()==identity) {
                            if(presentation && presentation!=candidate)throw std::runtime_error("ambiguous original message document");
                            presentation=candidate;body=candidate->parentItem();original_row=parent;break;
                        }
                }
                if(!presentation || !body || !original_row || !presentation->document() || !presentation->document()->textDocument())
                    throw std::runtime_error("original message/document is not realized; no link input sent");
                const auto source=presentation->source();
                QPointer<QQuickTextDocument> original_document=presentation->document();
                const QPointer<QTextDocument> original_text_document=original_document->textDocument();
                const int original_revision=original_text_document->revision();
                int position=-1,matches=0;
                for(auto block=original_document->textDocument()->begin();block.isValid();block=block.next())
                    for(auto it=block.begin();!it.atEnd();++it) {
                        const auto fragment=it.fragment();if(!fragment.isValid() || !fragment.charFormat().isAnchor())continue;
                        if(fragment.charFormat().anchorHref()!=href)continue;
                        ++matches;position=fragment.position();
                    }
                if(matches!=1)throw std::runtime_error("requested exact original anchor is absent or ambiguous; no input sent");
                QRectF first,next;
                if(!QMetaObject::invokeMethod(body,"positionToRectangle",Qt::DirectConnection,Q_RETURN_ARG(QRectF,first),Q_ARG(int,position))
                    || !QMetaObject::invokeMethod(body,"positionToRectangle",Qt::DirectConnection,Q_RETURN_ARG(QRectF,next),Q_ARG(int,position+1)))
                    throw std::runtime_error("original anchor position geometry is unavailable");
                const QPointF local((first.left()+next.left())/2,first.center().y());
                const QSizeF original_layout(body->width(),body->height());
                const QPointer<QQuickWindow> original_window=window;
                const auto scene=body->mapToScene(local);
                // This exact integer point, not the fractional discovery point,
                // owns both the native hit proof and the one delivered click.
                const auto finite=[](const QPointF& p){return std::isfinite(p.x()) && std::isfinite(p.y());};
                if(!original_window || !finite(scene) || !QRectF(QPointF(),original_window->size()).contains(scene))
                    throw std::runtime_error("original anchor geometry is nonfinite or outside its window; no input sent");
                const QPoint press=scene.toPoint();
                const auto current=[&] {
                    if(!owner_current() || !presentation || !body || !original_row || !original_document || !original_text_document
                        || !original_window || window!=original_window || presentation->source()!=source
                        || presentation->document()!=original_document || original_document->textDocument()!=original_text_document
                        || original_text_document->revision()!=original_revision || presentation->parentItem()!=body
                        || original_row->property("rowId").toString()!=identity || body->window()!=original_window
                        || presentation->window()!=original_window || original_row->window()!=original_window
                        || !body->isVisible() || !body->isEnabled() || body->containmentMask()
                        || QSizeF(body->width(),body->height())!=original_layout
                        || !std::isfinite(original_layout.width()) || !std::isfinite(original_layout.height())
                        || original_layout.width()<=0 || original_layout.height()<=0 || !finite(scene)
                        || body->mapToScene(local)!=scene || !QRectF(QPointF(),original_window->size()).contains(QPointF(press)))return false;
                    bool below_original_row=false;
                    for(auto* parent=body->parentItem();parent;parent=parent->parentItem()) {
                        if(parent==original_row)below_original_row=true;
                        if(!parent->isVisible() || !parent->isEnabled())return false;
                    }
                    return below_original_row;
                };
                const auto reachable=[&] {
                    if(!current())return false;
                    const auto hit=body->mapFromScene(QPointF(press));
                    if(!finite(hit) || !body->contains(hit) || !current())return false;
                    for(auto* parent=body->parentItem();parent;parent=parent->parentItem()) {
                        const auto point=parent->mapFromScene(QPointF(press));if(!finite(point))return false;
                        if(parent->clip()) {
                            const auto clip=parent->clipRect();
                            if(!std::isfinite(clip.x()) || !std::isfinite(clip.y()) || !std::isfinite(clip.width())
                                || !std::isfinite(clip.height()) || !clip.contains(point) || !current())return false;
                        }
                    }
                    return current();
                };
                if(!reachable())throw std::runtime_error("original rounded anchor point is clipped, outside native contains, or retired; no input sent");
                QString actual;
                QMetaMethod link_at;
                for(int i=0;i<body->metaObject()->methodCount();++i) {
                    const auto method=body->metaObject()->method(i);
                    if(method.name()=="linkAt" && method.parameterCount()==2){link_at=method;break;}
                }
                if(!link_at.isValid())throw std::runtime_error("original public linkAt is unavailable");
                const auto types=link_at.parameterTypes();const auto exact_local=body->mapFromScene(QPointF(press));
                const qreal x=exact_local.x(),y=exact_local.y();
                if(!link_at.invoke(body,Qt::DirectConnection,QGenericReturnArgument("QString",&actual),
                    QGenericArgument(types[0].constData(),&x),QGenericArgument(types[1].constData(),&y))
                    || actual!=href || !reachable())throw std::runtime_error("exact rounded original link hit-test/owner no longer proves this target; no input sent");
                OriginalLinkActivationObserver delivery;
                delivery.original_row=identity;delivery.original_current=reachable;
                const auto connection=QObject::connect(body,SIGNAL(linkActivated(QString)),&delivery,SLOT(activated(QString)),Qt::DirectConnection);
                if(!connection)throw std::runtime_error("the original TextEdit linkActivated signal could not be observed; no input sent");
                const auto prior=urls.activated.size();
                if(!reachable())throw std::runtime_error("original link receiver retired before physical delivery; no input sent");
                dispatch_click(body, original_window, press);drain();
                QObject::disconnect(connection);
                const bool delivered=delivery.activations.size()==1 && delivery.activations[0].toObject()["href"]==href
                    && delivery.activations[0].toObject()["row_id"]==identity
                    && delivery.activations[0].toObject()["original_owner_current"]==true;
                result={{"reached",delivered},{"row_id",identity},{"href",href},{"actual_link_at_press",actual},
                    {"link_activations",delivery.activations},{"document_revision",original_revision},
                    {"new_url_count",static_cast<double>(urls.activated.size()-prior)},
                    {"same_owner_after",reachable()},{"scene_x",press.x()},{"scene_y",press.y()}};
            }
            else if(op=="markdown_probe") {
                const auto identity=input["row_id"].toString();
                QPointer<edi_app::AssistantMarkdown> presentation;QPointer<QQuickItem> original_row;
                if(identity.isEmpty())throw std::invalid_argument("original realized message row ID required");
                for(auto* object:objects(window)) {
                    auto* candidate=qobject_cast<edi_app::AssistantMarkdown*>(object);if(!candidate)continue;
                    for(auto* parent=candidate->parentItem();parent;parent=parent->parentItem())
                        if(parent->property("rowId").toString()==identity) {
                            if(presentation && presentation!=candidate)throw std::runtime_error("ambiguous original message document");
                            presentation=candidate;original_row=parent;break;
                        }
                }
                if(!presentation || !original_row || !presentation->document() || !presentation->document()->textDocument())
                    result={{"reached",false},{"reason","original message/document is not realized"},{"row_id",identity}};
                else {
                    auto* document=presentation->document()->textDocument();const auto center=presentation->mapToScene(QPointF(presentation->width()/2,presentation->height()/2));
                    bool exposed=presentation->window()==window && presentation->isVisible() && presentation->width()>0 && presentation->height()>0
                        && QRectF(0,0,window->width(),window->height()).contains(center);
                    for(auto* parent=presentation->parentItem();parent;parent=parent->parentItem())
                        if(!parent->isVisible() || (parent->clip() && !QRectF(0,0,parent->width(),parent->height()).contains(parent->mapFromScene(center))))exposed=false;
                    Array images,tables,anchors,blocks,formats;quint64 generatedImageBytes=0;
                    for(auto block=document->begin();block.isValid();block=block.next())blocks.append(Object{{"position",block.position()},{"text",block.text()},
                        {"heading",block.blockFormat().headingLevel()},{"list_item",block.textList()!=nullptr},{"list_object",block.blockFormat().objectIndex()}});
                    for(auto block=document->begin();block.isValid();block=block.next())for(auto it=block.begin();!it.atEnd();++it) {
                        const auto fragment=it.fragment();if(!fragment.isValid())continue;
                        formats.append(Object{{"text",fragment.text()},{"bold",fragment.charFormat().font().bold()},{"image",fragment.charFormat().isImageFormat()}});
                        if(fragment.charFormat().isAnchor())anchors.append(Object{{"href",fragment.charFormat().anchorHref()},{"text",fragment.text()},{"tooltip",fragment.charFormat().toolTip()}});
                        if(!fragment.charFormat().isImageFormat())continue;
                        const auto format=fragment.charFormat().toImageFormat();const auto resource=document->resource(QTextDocument::ImageResource,QUrl(format.name()));
                        const auto image=qvariant_cast<QImage>(resource);bool nontransparent=false;QRect ink;
                        const auto area=static_cast<quint64>(image.width())*static_cast<quint64>(image.height());
                        const auto frame_area=static_cast<quint64>(window->width())*static_cast<quint64>(window->height());
                        // Only a diagnostic scan bound for these tiny formula fixtures;
                        // no product input/render/resource is refused or truncated here.
                        const bool fixture_sized=area<=frame_area*16;
                        if(fixture_sized)for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
                            if(image.pixelColor(x,y).alpha()){nontransparent=true;ink=ink.united(QRect(x,y,1,1));}
                        const auto font=format.font().resolve(document->defaultFont());const auto font_descent=QFontMetricsF(font).descent();
                        const auto line=block.layout()?block.layout()->lineForTextPosition(fragment.position()-block.position()):QTextLine();
                        const auto baseline=line.isValid()?block.layout()->position().y()+line.y()+line.ascent():0;
                        const auto logical_height=format.height()>0?format.height():(image.devicePixelRatio()>0?image.height()/image.devicePixelRatio():0);
                        generatedImageBytes+=static_cast<quint64>(image.sizeInBytes());
                        images.append(Object{{"position",fragment.position()},{"length",fragment.length()},{"name",format.name()},
                            {"resource_bytes",static_cast<qint64>(image.sizeInBytes())},
                            {"width",format.width()},{"height",format.height()},{"resource_width",image.width()},{"resource_height",image.height()},
                            {"resource_dpr",image.devicePixelRatio()},{"resource_null",image.isNull()},{"nontransparent",nontransparent},
                            {"fixture_sized",fixture_sized},{"format_font_descent",font_descent},{"format_baseline_offset",format.baselineOffset()},
                            {"line_baseline",baseline},{"quick_baseline_top_from_consumer",baseline-(logical_height-font_descent)},
                            {"ink_x",ink.x()},{"ink_y",ink.y()},{"ink_width",ink.width()},{"ink_height",ink.height()},
                            {"selected_source",presentation->selectedSource(fragment.position(),fragment.position()+fragment.length())}});
                    }
                    std::function<void(QTextFrame*)> visit=[&](QTextFrame* frame) {
                        if(auto* table=qobject_cast<QTextTable*>(frame)) {
                            const auto rect=document->documentLayout()->frameBoundingRect(table);Array rows;
                            for(int r=0;r<table->rows();++r) {
                                QRectF bounds;for(int c=0;c<table->columns();++c) {
                                    const auto cell=table->cellAt(r,c);const auto first=cell.firstCursorPosition().block(),last=cell.lastCursorPosition().block();
                                    bounds=bounds.united(document->documentLayout()->blockBoundingRect(first)).united(document->documentLayout()->blockBoundingRect(last));
                                }
                                rows.append(Object{{"row",r},{"x",bounds.x()},{"y",bounds.y()},{"width",bounds.width()},{"height",bounds.height()}});
                            }
                            tables.append(Object{{"rows",table->rows()},{"columns",table->columns()},{"x",rect.x()},{"y",rect.y()},
                                {"width",rect.width()},{"height",rect.height()},{"row_geometry",rows}});
                        }
                        for(auto* child:frame->childFrames())visit(child);
                    };visit(document->rootFrame());
                    Object literal_copy;
                    if(input["literal"].isString()) {
                        const auto literal=input["literal"].toString();const auto found=document->find(literal);
                        literal_copy={{"found",!found.isNull()},{"literal",literal}};
                        if(!found.isNull())literal_copy["selected_source"]=presentation->selectedSource(found.selectionStart(),found.selectionEnd());
                    }
                    auto color=[](const QColor& value){return Array{value.red(),value.green(),value.blue(),value.alpha()};};
                    result={{"reached",true},{"row_id",identity},{"same_window",presentation->window()==window},{"center_exposed",exposed},
                        {"source",presentation->source()},{"literal_copy",literal_copy},{"plain_text",document->toPlainText()},{"whole_source_copy",presentation->selectedSource(0,std::max(0,document->characterCount()-1))},
                        {"markdown",presentation->markdown()},{"images",images},{"tables",tables},{"anchors",anchors},{"blocks",blocks},
                        {"formats",formats},{"generated_image_bytes",static_cast<qint64>(generatedImageBytes)},
                        {"image_budget_bytes",static_cast<qint64>(edi::assistant::Limits::ui_history_bytes)},
                        {"chat_color",color(original_row->property("chatBackgroundColor").value<QColor>())},
                        {"base_color",color(presentation->tableBaseColor())},{"alternate_color",color(presentation->tableShadeColor())},
                        {"border_color",color(presentation->tableBorderColor())},{"document_scene_x",presentation->mapToScene(QPointF()).x()},{"document_scene_y",presentation->mapToScene(QPointF()).y()},{"body_font_family",presentation->bodyFont().family()},
                        {"mono_font_family",presentation->monoFontFamily()}};
                }
            }
            else if(op=="markdown_copy") {
                const auto identity=input["row_id"].toString(),mode=input["mode"].toString("public");
                if(mode!="public" && mode!="keyboard" && mode!="selection")throw std::invalid_argument("closed original TextEdit copy entrance required");
                QPointer<edi_app::AssistantMarkdown> presentation;QPointer<QQuickItem> body,original_row;
                for(auto* object:objects(window)) {
                    auto* candidate=qobject_cast<edi_app::AssistantMarkdown*>(object);if(!candidate)continue;
                    for(auto* parent=candidate->parentItem();parent;parent=parent->parentItem())
                        if(parent->property("rowId").toString()==identity) {
                            if(presentation && presentation!=candidate)throw std::runtime_error("ambiguous original math message");
                            presentation=candidate;body=candidate->parentItem();original_row=parent;break;
                        }
                }
                if(!presentation || !body || !presentation->document() || !presentation->document()->textDocument())throw std::runtime_error("original realized math TextEdit is unavailable");
                auto* document=presentation->document()->textDocument();int index=input["image_index"].toInt(),start=-1,end=-1;
                for(auto block=document->begin();block.isValid()&&start<0;block=block.next())for(auto it=block.begin();!it.atEnd();++it) {
                    const auto fragment=it.fragment();if(!fragment.isValid() || !fragment.charFormat().isImageFormat())continue;
                    if(index--==0){start=fragment.position();end=start+fragment.length();break;}
                }
                if(start<0)throw std::runtime_error("the requested original generated formula is not present");
                QRectF first,last;
                if(!QMetaObject::invokeMethod(body,"positionToRectangle",Qt::DirectConnection,Q_RETURN_ARG(QRectF,first),Q_ARG(int,start))
                    || !QMetaObject::invokeMethod(body,"positionToRectangle",Qt::DirectConnection,Q_RETURN_ARG(QRectF,last),Q_ARG(int,end)))
                    throw std::runtime_error("original TextEdit public position geometry is unavailable");
                const auto a=body->mapToScene(QPointF(first.left()+.25,first.center().y()));
                const auto b=body->mapToScene(QPointF(last.left()+.25,last.center().y()));
                auto exposed=[&](const QPointF& point) {
                    if(!body || body->window()!=window || !body->isVisible() || !body->isEnabled()
                        || !QRectF(0,0,window->width(),window->height()).contains(point))return false;
                    for(auto* parent=body->parentItem();parent;parent=parent->parentItem())
                        if(!parent->isVisible() || !parent->isEnabled() || (parent->clip() && !QRectF(0,0,parent->width(),parent->height()).contains(parent->mapFromScene(point))))return false;
                    return true;
                };
                if(!exposed(a)||!exposed(b))throw std::runtime_error("original formula selection endpoints are clipped in their current window");
                auto* clipboard = QGuiApplication::clipboard();
                const bool primary = mode == "selection";
                const auto channel = primary ? QClipboard::Selection : QClipboard::Clipboard;
                if (primary && !clipboard->supportsSelection())
                    throw std::runtime_error("the original drag requires a platform primary selection");
                const auto owns = [&] {
                    return primary ? clipboard->ownsSelection() : clipboard->ownsClipboard();
                };
                Object before;
                const auto clear = [&] {
                    clipboard->clear(channel);
                    drain();
                    const bool owned = owns();
                    const auto text = clipboard->text(channel);
                    before = {{"owned", owned}, {"text", text}};
                    if (owned || !text.isEmpty())
                        throw std::runtime_error("clipboard retained an earlier result before " + mode.toStdString());
                };
                const auto source=presentation->source();QPointer<QQuickTextDocument> original_document=presentation->document();
                if (primary)
                    clear();
                refuse_in_slide();
                QTest::mouseMove(window,a.toPoint());QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,a.toPoint());
                QTest::mouseMove(window,b.toPoint());QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,b.toPoint());drain();
                if (!primary)
                    clear();
                if(!body || !presentation || !original_row || original_row->property("rowId").toString()!=identity
                    || presentation->document()!=original_document || presentation->source()!=source || body->window()!=window)
                    throw std::runtime_error("original formula copy receiver changed during real selection input");
                const auto selected_start=body->property("selectionStart").toInt(),selected_end=body->property("selectionEnd").toInt();
                if(std::min(selected_start,selected_end)>start || std::max(selected_start,selected_end)<end || selected_start==selected_end)
                    throw std::runtime_error("the actual original mouse drag did not select the requested formula");
                if (mode == "public") {
                    if (!QMetaObject::invokeMethod(body, "copy", Qt::DirectConnection))
                        throw std::runtime_error("original TextEdit.copy entrance unavailable");
                    drain();
                } else if (mode == "keyboard") {
                    if (!body->hasActiveFocus())
                        throw std::runtime_error("real formula selection did not give the original TextEdit keyboard focus");
                    QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
                    drain();
                }
                const bool owned = owns();
                if (!owned)
                    throw std::runtime_error("the original " + mode.toStdString() + " entrance did not acquire its clipboard selection");
                result={{"reached",true},{"row_id",identity},{"mode",mode},{"clipboard",clipboard->text(channel)},
                    {"clipboard_before",before},{"clipboard_owned",owned},
                    {"selected_start",selected_start},{"selected_end",selected_end},{"formula_start",start},{"formula_end",end},
                    {"same_row",original_row->property("rowId").toString()==identity},{"same_window",body->window()==window}};
            }
            else if (op == "property_notification_arm") {
                if (!observed || !window || !observed->assistant())
                    throw std::runtime_error(
                        "current actual Main AVM required for notifier observation");
                const auto mode = input["mode"].toString(), action = input["action"].toString();
                if ((mode != "draft" && mode != "consent") ||
                    (action != "nested" && action != "delete"))
                    throw std::invalid_argument("closed notification reentry entrance/action");
                QPointer<edi_app::AssistantViewModel> original = observed->assistant();
                if (!original->connected())
                    throw std::runtime_error("genuine connected owner required");
                property_notification_reentry = std::make_unique<NativeNotificationReentry>(
                    original.data(), mode, action, input["replacement"].toString(),
                    [&, original] {
                        return original && observed && observed->assistant() == original;
                    },
                    [&] {
                        engine.reset();
                        singleton = nullptr;
                    });
                result = {{"armed", true}, {"facts", property_notification_reentry->snapshot()}};
            } else if (op == "property_notification_read") {
                if (!property_notification_reentry)
                    throw std::runtime_error("actual notifier observation not armed");
                result = property_notification_reentry->snapshot();
            }
            else if(op=="arm_session_notification") {
                if(!observed || !window)throw std::runtime_error("actual original session notification owner required");
                QObject::disconnect(session_notification_fault);session_notification_hits=0;session_fault_facts=Object{};
                const auto signal=input["signal"].toString(),action=input["action"].toString();
                if((signal!="usage" && signal!="sessions") || (action!="close_project" && action!="destroy_engine"))
                    throw std::invalid_argument("declared public session notification/action required");
                QPointer<edi_app::AssistantViewModel> original=observed->assistant();
                const auto callback=[&,original,action,signal] {
                    if(session_notification_hits++)return;
                    session_fault_facts["notification"]=signal;session_fault_facts["action"]=action;
                    session_fault_facts["original_vm_before"]=bool(original)&&observed&&observed->assistant()==original;
                    if(action=="close_project")observed->closeProject();
                    else {engine.reset();singleton=nullptr;}
                    session_fault_facts["original_vm_after"]=bool(original)&&observed&&observed->assistant()==original;
                    session_fault_facts["project_present_after"]=bool(observed)&&bool(observed->project());
                };
                if(signal=="usage")session_notification_fault=QObject::connect(original.data(),&edi_app::AssistantViewModel::usageChanged,&session_fault_observer,callback,Qt::DirectConnection);
                else session_notification_fault=QObject::connect(original.data(),&edi_app::AssistantViewModel::sessionsChanged,&session_fault_observer,callback,Qt::DirectConnection);
                result={{"armed",true}};
            }
            else if(op=="session_operation") {
                if(!observed || !window)throw std::runtime_error("actual original session operation owner required");
                const auto operation=input["operation"].toString();QPointer<edi_app::AssistantViewModel> original=observed->assistant();
                if(operation=="refresh")original->refreshSessions(input["next_page"].toBool());
                else if(operation=="archive")original->archiveSession(input["thread_id"].toString());
                else throw std::invalid_argument("original public Refresh/Archive operation required");
                result={{"called",true},{"original_vm_after",bool(original)&&observed&&observed->assistant()==original}};
            }
            else if(op=="arm_pending_send_write_fault") {
                if(!observed || !window)throw std::runtime_error("original Main owner required for pending Send fault");
                QPointer<edi_app::AssistantViewModel> original=observed->assistant();
                QPointer<edi_app::ProjectViewModel> original_project=observed->project();
                if(!original || !original->connected() || !original->draftAdmissionReady())
                    throw std::runtime_error("pending Send fault requires the original connected ready owner");
                QPointer<edi_app::RowTableModel> rows=original->messages();
                const auto expected_text=input["text"].toString();
                if(!rows || expected_text.isEmpty())throw std::invalid_argument("exact original pending user text required");
                for(int at=0;at<rows->count();++at)
                    if(rows->text(at,"kind")=="user" && rows->text(at,"status")=="pending")
                        throw std::runtime_error("an existing pending user row cannot be used as a future Send fault");
                QObject::disconnect(pending_send_write_fault);session_fault_facts=Object{};
                pending_send_write_fault=QObject::connect(rows.data(),&QAbstractItemModel::rowsInserted,&session_fault_observer,
                    [&,original,original_project,rows,expected_text](const QModelIndex& parent,int first,int last) {
                        if(parent.isValid() || !observed || !window || !original || !rows ||
                           observed->assistant()!=original || observed->project()!=original_project || original->messages()!=rows)return;
                        for(int at=first;at<=last && at<rows->count();++at) {
                            if(rows->text(at,"kind")!="user" || rows->text(at,"status")!="pending" || rows->text(at,"text")!=expected_text)continue;
                            // Close only the proved owned child at the REAL original
                            // row publication. Never propagate an exception through Qt.
                            const auto row_id=rows->text(at,"id");
                            QObject::disconnect(pending_send_write_fault);
                            session_fault_facts["pending_user_row_inserted"]=true;
                            session_fault_facts["pending_user_row_id"]=row_id;
                            session_fault_facts["original_vm_before"]=true;
                            session_fault_facts["original_message_model_before"]=true;
                            session_fault_facts["original_project_before"]=true;
                            try {close_owned_session_write();}
                            catch(const std::exception& failure) {
                                session_fault_facts["pending_send_fault_error"]=QString::fromUtf8(failure.what());
                            } catch(...) {session_fault_facts["pending_send_fault_error"]="unclassified test-owned fault preparation error";}
                            session_fault_facts["original_vm_after"]=bool(original)&&observed&&observed->assistant()==original;
                            return;
                        }
                    },Qt::DirectConnection);
                result={{"armed",true},{"boundary","original messages.rowsInserted pending user"},
                    {"original_vm",true},{"original_message_model",true}};
            }
            else if(op=="usage_transport_snapshot" || op=="usage_expire_issued") {
                QPointer<edi_app::AssistantViewModel> vm=observed->assistant();
                QPointer<edi_app::CodexAgent> agent;QPointer<QProcess> child;
                const auto expected=QFileInfo(qEnvironmentVariable("EDI_CODEX_DEVELOPMENT_EXECUTABLE")).canonicalFilePath();
                const auto fixture=QFileInfo(qEnvironmentVariable("EDI_TEST_CODEX_PEER_INPUT")).canonicalPath();
                if(expected.isEmpty() || fixture.isEmpty() || QFileInfo(expected).canonicalPath()!=fixture)
                    throw std::runtime_error("usage observation refuses a process outside the exact owned fixture directory");
                for(auto* candidate:vm->findChildren<edi_app::CodexAgent*>()) {
                    if(candidate->parent()!=vm || candidate->outputOwnerState()!=edi_app::CodexAgent::OutputOwnerState::Live)continue;
                    for(auto* process:candidate->findChildren<QProcess*>(QString(),Qt::FindDirectChildrenOnly)) {
                        if(process->state()!=QProcess::Running || (!runs_directly(*process,expected) && !runs_guarded(*process,expected)))continue;
                        if(child)throw std::runtime_error("ambiguous owned scripted usage child");
                        child=process;agent=candidate;
                    }
                }
                if(!child || !agent || child->parent()!=agent || !vm || observed->assistant()!=vm)
                    throw std::runtime_error("original current owned usage transport was not proved");
                const auto pid=child->processId();qlonglong parent=-1;
#if defined(Q_OS_LINUX)
                QFile status(QStringLiteral("/proc/")+QString::number(pid)+"/status");
                if(status.open(QIODevice::ReadOnly))for(const auto& line:status.readAll().split('\n'))
                    if(line.startsWith("PPid:"))parent=line.mid(5).trimmed().toLongLong();
#endif
                if(parent!=QCoreApplication::applicationPid())throw std::runtime_error("actual original usage child OS parent unproved on this platform");
                // Behind the guard, the scripted peer is the guard's only child.
                auto peer=pid;
#if defined(Q_OS_LINUX)
                if(runs_guarded(*child,expected)) {
                    QFile children(QStringLiteral("/proc/%1/task/%1/children").arg(pid));
                    const auto started=children.open(QIODevice::ReadOnly)?children.readAll().simplified().split(' '):QList<QByteArray>();
                    if(started.size()!=1 || started.front().isEmpty())
                        throw std::runtime_error("the guard's one scripted usage peer was not proved");
                    peer=started.front().toLongLong();parent=pid;
                }
#endif
                if(usage_observed_agent!=agent) {
                    usage_observed_agent=agent;
                    const QPointer<edi_app::CodexAgent> originalAgent(agent);
                    const QPointer<edi_app::AssistantViewModel> originalVm(vm);
                    const QPointer<QProcess> originalChild(child);
                    auto record=[&,originalAgent,originalVm,originalChild](const QString& kind,const QString& id) {
                        if(!originalAgent || !originalChild)return;
                        auto event=edi_app::CodexAgentTestAccess::usageQueue(*originalAgent);
                        event["kind"]=kind;event["request_id"]=id;
                        event["current_owner"]=originalVm && observed && observed->assistant()==originalVm && originalAgent->parent()==originalVm;
                        event["backpressured"]=originalAgent->optionalUsageBackpressured();
                        event["actual_bytes_to_write"]=static_cast<double>(originalChild->bytesToWrite());
                        if(originalVm)event["usage"]=QJsonObject::fromVariantMap(originalVm->usage());
                        usage_transport_events.append(event);
                    };
                    QObject::connect(agent,&edi_app::CodexAgent::optionalUsageReady,&ui_inputs,[record]{record(QStringLiteral("optional_usage_ready"),{});});
                    QObject::connect(agent,&edi_app::CodexAgent::optionalUsageUnavailable,&ui_inputs,[record](const QString& id){record(QStringLiteral("optional_usage_unavailable"),id);});
                }
                result=edi_app::CodexAgentTestAccess::usageQueue(*agent);
                result["events"]=usage_transport_events;
                const Object ownership{{"host_pid",QCoreApplication::applicationPid()},{"peer_pid",static_cast<double>(peer)},
                    {"peer_parent",static_cast<double>(parent)},{"original_vm_child",true},{"program",expected},
                    {"actual_bytes_to_write",static_cast<double>(child->bytesToWrite())},
                    {"optional_usage_backpressured",agent->optionalUsageBackpressured()}};
                for(auto i=ownership.constBegin();i!=ownership.constEnd();++i)result[i.key()]=i.value();
                if(op=="usage_expire_issued") {
                    const auto id=input["request_id"].toString();
                    if(id.isEmpty() || !result.value("pending_usage_ids").toArray().contains(id))
                        throw std::runtime_error("deadline fault requires this exact current actually issued optional usage ID");
                    const auto before=edi_app::CodexAgentTestAccess::usageQueue(*agent);
                    edi_app::CodexAgentTestAccess::expireIssuedControl(*agent,id);
                    result["deadline_fault_before"]=before;
                    result["deadline_fault_after"]=edi_app::CodexAgentTestAccess::usageQueue(*agent);
                    result["deadline_fault_id"]=id;
                    result["events"]=usage_transport_events;
                    result["qualification"]=QStringLiteral("Existing exact-issued deadline fault; not evidence that thirty seconds elapsed");
                }
            }
            else if(op=="close_owned_transport_write") {close_owned_session_write();result=session_fault_facts;}
            else if(op=="session_fault_facts") {result=session_fault_facts;result["notification_hits"]=static_cast<int>(session_notification_hits);}
            else if(op=="clear_history") observed->assistant()->clearHistory();
            else if(op=="cancel") observed->assistant()->cancel();
            else if(op=="sign_out") observed->assistant()->signOut();
            else if(op=="select_model") observed->assistant()->setSelectedModel(input["id"].toString());
            else if(op=="select_effort") observed->assistant()->setSelectedEffort(input["id"].toString());
            else if(op=="owner_queue_escape") {
                const auto callbacks=input["callbacks"].toArray();
                Array phases;
                if(input["schedule"].toString()=="queued-transport") {
                    if(!QMetaObject::invokeMethod(observed,[&fixture,callbacks] {
                        for(const auto& value:callbacks) fixture.dispatch(value.toObject());
                    },Qt::QueuedConnection)) throw std::runtime_error("old transport callback not queued");
                    phases.push_back("old HTTP callbacks queued on actual owner");
                } else if(input["schedule"].toString()=="direct-native") {
                    for(const auto& value:callbacks) fixture.dispatch(value.toObject());
                    phases.push_back("old callbacks invoked and returned");
                } else throw std::invalid_argument("unknown independent callback schedule");
                const auto before_retire=model_rows(observed->assistant()->messages());
                if(input["retirement"].toString()=="project") {
                    if(!observed->openProject(QUrl::fromLocalFile(input["path"].toString())))
                        throw std::runtime_error("actual new project open failed");
                } else if(input["retirement"].toString()=="history") {
                    observed->assistant()->clearHistory();
                } else throw std::invalid_argument("unknown independent retirement");
                phases.push_back("actual scope retired");
                const auto old_operations=fixture.operations.size();
                observed->assistant()->send(input["text"].toString());
                bool accepted=false;
                if(observed->assistant()->contextConsentRequired()) {
                    auto* button=find_control("assistant.connection");
                    auto* item=qobject_cast<QQuickItem*>(button);
                    if(!item || !item->isVisible() || !item->isEnabled() ||
                       !QMetaObject::invokeMethod(button,"clicked",Qt::DirectConnection))
                        throw std::runtime_error("actual context inspection control unavailable");
                }
                for(auto* object:objects(window)) {
                    if(!object->property("visible").toBool() || !object->property("title").isValid()) continue;
                    if(object->metaObject()->indexOfMethod("accept()")<0) continue;
                    Array texts;
                    for(auto* child:objects(object)) if(child->property("text").isValid()) texts.push_back(text_observation(child));
                    disclosures.push_back(Object{{"title",object->property("title").toString()},{"texts",texts}});
                    if(!QMetaObject::invokeMethod(object,"accept",Qt::DirectConnection))
                        throw std::runtime_error("real disclosure acceptance did not execute");
                    accepted=true;break;
                }
                if(accepted) observed->assistant()->send(input["text"].toString());
                Array sent_before_drain;
                for(std::size_t index=old_operations;index<fixture.operations.size();++index)
                    if(fixture.operations[index]->request.url.path()=="/v1/responses")
                        sent_before_drain.push_back(static_cast<double>(index));
                phases.push_back("new actual public send before queue drain");
                bool admitted_before_drain=false;
                for(const auto& value:model_rows(observed->assistant()->messages())) {
                    const auto row=value.toObject();
                    if(row.value("kind")=="user" && row.value("text")==input.value("text"))
                        admitted_before_drain=observed->assistant()->canCancel();
                }
                result={{"phases",phases},{"before_retire",before_retire},
                        {"admitted_before_drain",admitted_before_drain},
                        {"sent_before_drain",sent_before_drain},{"accepted_dialog",accepted}};
            }
            else if(op=="callback_batch") {
                // Fixture scheduling bound, not a provider or production resource policy.
                const auto callbacks=input["callbacks"].toArray();
                if(callbacks.isEmpty() || callbacks.size()>16)
                    throw std::invalid_argument("fixture callback batch must contain one to sixteen callbacks");
                for(const auto& callback:callbacks) {
                    const auto name=callback.toObject()["op"].toString();
                    if(name!="headers" && name!="data" && name!="finish")
                        throw std::invalid_argument("fixture batch contains a non-transport command");
                }
                for(const auto& callback:callbacks) {
                    fixture.dispatch(callback.toObject());
                    QCoreApplication::processEvents(QEventLoop::AllEvents,1);
                }
            } else if(op=="callback_then_open") {
                fixture.dispatch(input["callback"].toObject());
                result={{"opened",observed->openProject(QUrl::fromLocalFile(input["path"].toString()))}};
            } else if(op=="resize") {window->setMinimumWidth(400);window->resize(input["width"].toInt(),768);}
            else if(op=="popup") {
                auto* control=find_control(input["name"].toString());
                auto* popup=control?control->property("popup").value<QObject*>():nullptr;
                if(!popup || !QMetaObject::invokeMethod(popup,"open")) throw std::runtime_error("real combo popup unavailable");
            } else if(op=="click_link") {
                bool found=false;
                for(auto* object:objects(window)) {
                    if(!object->property("text").toString().contains(input["marker"].toString())) continue;
                    if(activate_item_link(object)) {found=true;break;}
                }
                result={{"found",found}};
            } else if(op=="calibrate_observer") {
                QQmlComponent calibration(engine.get());
                calibration.setData("import QtQuick; import EasyApplication.Gui.Elements as EaElements; EaElements.Label { textFormat: Text.RichText; z: 10000; width: 200 }",QUrl());
                std::unique_ptr<QObject> text(calibration.createWithInitialProperties({{"text",QString("<a href='https://independent-fixture.invalid/calibration'>CALIBRATION</a><img src='http://127.0.0.1:%1/calibration.png'>").arg(urls.images.serverPort())}}));
                if(!text) throw std::runtime_error("independent renderer observation calibration unavailable");
                qobject_cast<QQuickItem*>(text.get())->setParentItem(window->contentItem());
                drain(100);
                bool reached_link=activate_item_link(text.get());
                drain();
                result={{"image_requests",urls.image_requests},{"url_activations",urls.activated.size()},{"link_hit",reached_link}};
                text.reset();drain(100);urls.image_requests=0;urls.activated=Array{};
            } else if(op=="destroy") {report_mirror_hold={};engine.reset();singleton=nullptr;}
            else result=fixture.dispatch(input);
            if (dispatch_trace) dispatch_trace->watch(observed ? observed->assistant() : nullptr);
            drain();
            if (dispatch_trace && !dispatch_trace->healthy()) throw std::runtime_error("passive dispatch trace is incomplete");
            auto output=fixture.snapshot();output["reply"]=result;
            if (!press_wait.isEmpty()) output["press_wait"]=press_wait;
            output["ui"]=(op=="messages_probe" || op=="message_input") ? Object{{"alive",bool(observed)&&bool(window)},{"state",observed?observed->assistant()->state():QString()},{"connected",observed&&observed->assistant()->connected()},{"can_cancel",observed&&observed->assistant()->canCancel()}} : ui_snapshot();
            output["test_storage"]=storage.path();output["history_restore"]=history_restore_info;output["settings_restore"]=settings_restore_info;output["cache_restore"]=cache_restore_info;output["initial_cache_read_binding"]=initial_cache_read_binding;output["test_settings"]=Object{{"path",edi_app::settings_file_path()},{"native_store_path",edi_app::settings_store_path()},{"default_qsettings_path",QSettings().fileName()},{"application_name",QGuiApplication::applicationName()},{"organization_name",QGuiApplication::organizationName()},{"application_name_override",test_application_name},{"app_local_data",edi_app::app_local_data_location()}};
            output["state"]=observed ? Object{{"last_error",observed->assistant()->lastError()}} : QJsonValue();
            output["image_requests"]=urls.image_requests;output["activated_urls"]=urls.activated;
            output["image_url"]=QString("http://127.0.0.1:%1/untrusted.png").arg(urls.images.serverPort());
            std::cout<<encode(output).toStdString()<<'\n'<<std::flush;
        } catch(const std::exception& error) {
            std::cout<<encode(Object{{"host_error",QString::fromUtf8(error.what())}}).toStdString()<<'\n'<<std::flush;
        }
    };
#if defined(Q_OS_UNIX)
    // stdin is this existing line protocol, not a second IPC server. Readiness
    // runs on the actual GUI owner event loop; a quiet driver cannot starve Qt.
    const int original_flags=::fcntl(STDIN_FILENO,F_GETFL);
    if(original_flags<0 || ::fcntl(STDIN_FILENO,F_SETFL,original_flags|O_NONBLOCK)<0)return 89;
    QByteArray input_buffer;
    QSocketNotifier input_ready(STDIN_FILENO,QSocketNotifier::Read,&app);
    QObject::connect(&input_ready,&QSocketNotifier::activated,&app,[&] {
        // Commands may drain events to settle real controls. Keep stdin delivery
        // nonreentrant so current receivers and FIFO command/reply remain exact.
        input_ready.setEnabled(false);
        bool eof=false,failed=false;
        char bytes[65536];
        for(;;) {
            const auto count=::read(STDIN_FILENO,bytes,sizeof(bytes));
            if(count>0) {input_buffer.append(bytes,count);continue;}
            if(count==0) {eof=true;break;}
            if(errno==EINTR)continue;
            if(errno==EAGAIN || errno==EWOULDBLOCK)break;
            failed=true;break;
        }
        for(;;) {
            const auto end=input_buffer.indexOf('\n');
            if(end<0)break;
            const auto command=input_buffer.first(end);input_buffer.remove(0,end+1);
            execute_command(command);
        }
        // Match the original getline behavior for a final line without LF.
        if(eof && !input_buffer.isEmpty()) {execute_command(input_buffer);input_buffer.clear();}
        // A command drains events inside this handler, where Qt puts a deleteLater() back in the
        // queue without waking the loop. One more event lets the idle app carry it out, as it does
        // after a handler that drains nothing.
        QTimer::singleShot(0,&app,[]{});
        if(failed) {std::fputs("Main test stdin readiness failed\n",stderr);app.exit(88);}
        else if(eof)app.quit();
        else input_ready.setEnabled(true);
    });
    const int result=app.exec();
    input_ready.setEnabled(false);
    (void)::fcntl(STDIN_FILENO,F_SETFL,original_flags);
    qml_warning_phase="teardown";qml_warning_operation.clear();
    report_mirror_hold = {};
    engine.reset();
    record_qml_warning(Object{{"event","capture_finished"},{"events",qml_warning_count},{"failed",qml_warning_log_failed}});
    return qml_warning_log_failed && result==0 ? EXIT_FAILURE : result;
#else
    std::fputs("Main test host requires POSIX stdin readiness; this platform is not qualified by this carrier\n",stderr);
    engine.reset();
    return 87;
#endif
}
#include "probe.moc"
