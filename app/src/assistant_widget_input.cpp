// SPDX-License-Identifier: BSD-3-Clause
#include "assistant_widget_input.hpp"
#include "item_locator.hpp"
#include "edi/assistant_limits.hpp"
#include <QCoreApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPointingDevice>
#include <QtQuick/private/qquickdeliveryagent_p_p.h>
#include <QtQuick/private/qquickitem_p.h>
#include <QtQuick/private/qquickmousearea_p.h>
#include <QtQuick/private/qquickpointerdevicehandler_p.h>
#include <QtQuick/private/qquickpointerhandler_p.h>
#include <QtQuick/private/qquicktext_p.h>
#include <QtQuick/private/qquickwindow_p.h>
#include <QElapsedTimer>
#include <array>
#include <algorithm>
#include <QScopeGuard>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace edi_app {
namespace {
// Actual matched RemotePointer/RemoteController prior art, not blocking waits.
constexpr int move_ms = 500, press_ms = 100, click_relaxation_ms = 500, navigation_ms = 100,
              typing_ms = 8;

// The popup header may place the original editor inside a layout item.
QQuickItem* uniqueSearchEditor(const QQuickItem& header) {
    auto descendants = header.childItems();
    QQuickItem* editor = nullptr;
    while (!descendants.empty()) {
        auto* child = descendants.takeLast();
        if (child->objectName() == QStringLiteral("comboBox.search")) {
            if (editor) return nullptr;
            editor = child;
        }
        descendants.append(child->childItems());
    }
    return editor;
}
}
// One exact device/filter for the application lifetime, including old-window clones.
// Qt's delayed press clone retains device()/timestamp(); no event pointer map,
// clock grace period, private Qt API or platform-wide input exemption is used.
// A pressed button clicks on any release it gets, one outside it too, unless it lost the press before.
static void take_press_back(QMouseEvent& release) {
    release.setExclusivePointGrabber(nullptr);
    release.clearPassiveGrabbers(release.point(0));
}
struct AssistantWidgetInput::MouseOwnership final : QObject {
    static qint64 deviceId() {
        static qint64 next = -1; // Construction is confined to the GUI thread.
        if (next == std::numeric_limits<qint64>::min()) throw std::runtime_error("Visible mouse identity exhausted");
        return next--;
    }
    explicit MouseOwnership(QCoreApplication& application)
        : QObject(&application), device(QStringLiteral("EDI assistant input"), deviceId(),
          QInputDevice::DeviceType::Mouse, QPointingDevice::PointerType::Generic,
          QInputDevice::Capability::Position, 1, 3) { application.installEventFilter(this); }
    bool recognizes(const QEvent* event) const noexcept {
        switch (event->type()) {
        case QEvent::MouseMove: case QEvent::MouseButtonPress: case QEvent::MouseButtonRelease: case QEvent::MouseButtonDblClick:
            return static_cast<const QMouseEvent*>(event)->pointingDevice() == &device;
        case QEvent::Wheel: return static_cast<const QWheelEvent*>(event)->pointingDevice() == &device;
        default: return false;
        }
    }
    quint64 begin(AssistantWidgetInput& input) {
        if (cleanup_pending || held || (owner && owner != &input && owner->request_) || sequence == std::numeric_limits<quint64>::max())
            throw std::runtime_error("Visible mouse input owner is unavailable");
        owner = &input; window = input.window_; accepting = true; stamps.fill(0);
        return ++sequence;
    }
    static int eventIndex(QEvent::Type type) noexcept {
        switch (type) {
        case QEvent::MouseMove: return 0;
        case QEvent::MouseButtonPress: return 1;
        case QEvent::MouseButtonRelease: return 2;
        case QEvent::Wheel: return 3;
        default: return -1;
        }
    }
    quint64 eventStamp(QEvent::Type type) {
        const int index = eventIndex(type);
        if (index < 0 || last_event_stamp == std::numeric_limits<quint64>::max())
            throw std::runtime_error("Visible mouse event identity exhausted");
        QElapsedTimer clock; clock.start();
        const auto tick = clock.msecsSinceReference();
        last_event_stamp = std::max(last_event_stamp + 1, tick > 0 ? static_cast<quint64>(tick) : quint64(1));
        stamps[static_cast<std::size_t>(index)] = last_event_stamp;
        if (type == QEvent::MouseButtonPress) held = true;
        return last_event_stamp;
    }
    bool heldBy(AssistantWidgetInput& input, quint64 stamp) const noexcept {
        return owner == &input && sequence == stamp && held;
    }
    void releaseFinished(AssistantWidgetInput& input, quint64 stamp) noexcept {
        if (owner == &input && sequence == stamp) held = false;
    }
    void retire(AssistantWidgetInput& input, quint64 stamp) noexcept {
        if (owner == &input && sequence == stamp) accepting = false;
    }
    void deferHeldCleanup(quint64 stamp) noexcept {
        if (sequence != stamp || cleanup_pending) return;
        cleanup_pending = stamp; accepting = false;
        const auto original_button = held_button;
        try {
            QTimer::singleShot(0, this, [this, stamp, original_button] {
                if (cleanup_pending != stamp || sequence != stamp) return;
                const QPointer<MouseOwnership> self(this);
                const QPointer<QQuickWindow> target(window);
                bool released = false;
                try {
                    cleanup_delivery = eventStamp(QEvent::MouseButtonRelease);
                    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(-1, -1),
                        target ? target->mapToGlobal(QPointF(-1, -1)) : QPointF(-1, -1),
                        original_button, Qt::NoButton, Qt::NoModifier, &device);
                    release.setTimestamp(cleanup_delivery);
                    // Also clears a delayed Flickable grab if its item moved to another window.
                    take_press_back(release);
                    if (!self) return;
                    if (target) QCoreApplication::sendEvent(target, &release);
                    released = true;
                } catch (...) {} // Retain the authority fence; never send an old click.
                if (self && sequence == stamp && cleanup_pending == stamp) {
                    cleanup_delivery = 0;
                    if (released) { cleanup_pending = 0; held = false; }
                }
            });
        } catch (...) {} // No queued cleanup: begin remains fenced until window retirement.
    }
    bool rejectDelivery(QObject* watched, QEvent::Type type, quint64 timestamp, const QPointF& scene) const noexcept {
        const QPointer<QObject> receiver(watched);
        const auto receiverWindow = [&]() -> QQuickWindow* {
            if (auto* item = qobject_cast<QQuickItem*>(receiver.data())) return item->window();
            return qobject_cast<QQuickWindow*>(receiver.data());
        };
        auto* delivered_window = receiverWindow();
        if (!delivered_window || delivered_window != window) return true;
        const bool outside_release = type == QEvent::MouseButtonRelease && scene == QPointF(-1, -1);
        if (cleanup_delivery && timestamp == cleanup_delivery && outside_release) return false;
        const auto input = owner;
        const QPointer<const MouseOwnership> self(this);
        const auto stamp = sequence;
        const int index = eventIndex(type);
        if (!input || input->window_ != window || input->mouse_stamp_ != stamp || index < 0 ||
            !stamps[static_cast<std::size_t>(index)] || timestamp != stamps[static_cast<std::size_t>(index)]) return true;
        // Qt localizes item position; stable scene coordinates identify the
        // original balancing release throughout its real delivery chain.
        if (input->injecting_ && input->cleanup_release_ && outside_release) return false;
        if (!accepting || !input->request_) return true;
        const auto serial = input->serial_;
        bool current = false;
        try { current = input->current(serial); } catch (...) {}
        return !self || !input || !receiver || !current || owner != input || sequence != stamp || !accepting ||
            receiverWindow() != window || input->window_ != window || input->mouse_stamp_ != stamp || input->serial_ != serial || !input->request_;
    }
    bool reject(QObject* watched, const QEvent* event) const noexcept {
        if (!recognizes(event)) return false;
        // A window check cannot authorize a later item recipient after a
        // synchronous retirement/replacement. Recheck at every real receiver.
        const auto* input = static_cast<const QInputEvent*>(event);
        const auto scene = event->type() == QEvent::Wheel ? static_cast<const QWheelEvent*>(event)->position()
            : static_cast<const QMouseEvent*>(event)->scenePosition();
        return rejectDelivery(watched, event->type(), input->timestamp(), scene);
    }
    bool rejectPoint(QObject* receiver, const QEventPoint& point) const noexcept {
        // The actual handler supplies its grab/release point before action.
        // No event is fabricated/redelivered. Foreign devices never enter this
        // private predicate; unknown/late own points fail closed.
        const auto type = point.state() == QEventPoint::State::Pressed ? QEvent::MouseButtonPress
            : point.state() == QEventPoint::State::Released ? QEvent::MouseButtonRelease : QEvent::None;
        return type == QEvent::None || rejectDelivery(receiver, type, point.timestamp(), point.scenePosition());
    }
    bool eventFilter(QObject* watched, QEvent* event) override {
        return reject(watched, event); // Stale private input is consumed, never manual.
    }
    QPointer<QQuickWindow> window;
    QPointingDevice device;
    QPointer<AssistantWidgetInput> owner;
    quint64 sequence = 0, cleanup_pending = 0, cleanup_delivery = 0, last_event_stamp = 0;
    std::array<quint64, 4> stamps{};
    Qt::MouseButton held_button = Qt::LeftButton;
    bool accepting = false, held = false;
};
bool AssistantWidgetInput::ownMouseEvent(const QEvent* event) const noexcept {
    return mouse_owner_ && mouse_owner_->recognizes(event);
}
bool AssistantWidgetInput::rejectOwnEvent(QObject* receiver, QEvent* event) const noexcept {
    const QPointer<MouseOwnership> retained(mouse_owner_);
    return !retained || retained->reject(receiver, event);
}
std::optional<bool> AssistantWidgetInput::rejectOwnedPoint(QObject* receiver, const QEventPoint& point) noexcept {
    if (auto* application = QCoreApplication::instance()) {
        // Same application-lifetime owner discovery as helper construction.
        // It survives helper/window teardown to consume their late points.
        for (auto* child : application->children()) {
            if (auto* retained = dynamic_cast<MouseOwnership*>(child); retained && point.device() == &retained->device)
                return retained->rejectPoint(receiver, point);
        }
    }
    return std::nullopt;
}
AssistantWidgetInput::AssistantWidgetInput(QQuickWindow& window, ShownClock* clock, Gate gate, QObject* parent)
    : QObject(parent), window_(&window), clock_(clock != nullptr ? *clock : own_clock_), gate_(std::move(gate)) {
    auto* application = QCoreApplication::instance();
    if (!application) throw std::runtime_error("The application input owner is unavailable");
    for (auto* child : application->children())
        if (auto* retained = dynamic_cast<MouseOwnership*>(child)) { mouse_owner_ = retained; break; }
    if (!mouse_owner_) mouse_owner_ = new MouseOwnership(*application);
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &AssistantWidgetInput::advance);
    // Cocoa/IBus can send text events straight to the current focus object.
    // The existing filter observes application delivery, scoped below to this
    // exact owned window or its actual current text-event receiver.
    application->installEventFilter(this);
    if (!gate_) {
        gate_ = [this](bool) {
            const bool dialog = dialogToClose();
            clock_.stand(dialog || !window_->isActive());
            return dialog ? ShownGate::Wait : ShownGate::Go;
        };
        connect(this, &AssistantWidgetInput::holdChanged, this, [this] { clock_.stand(dialogToClose() || !window_->isActive()); });
    }
    connect(&window, &QWindow::activeChanged, this, &AssistantWidgetInput::lookForHold);
    connect(&window, &QQuickWindow::activeFocusItemChanged, this, &AssistantWidgetInput::watchDraft);
    watchDraft();
}
// Dialogs are told by the signals of what they are made of, so a hold begins and ends with them and not with the next
// look at the window.
void AssistantWidgetInput::watchDialogs() {
    const auto look = [this](QQuickItem* item, auto signal) {
        connect(item, signal, this, &AssistantWidgetInput::lookForHold, Qt::UniqueConnection);
    };
    look(window_->contentItem(), &QQuickItem::childrenChanged);
    for (QQuickItem* layer : window_->contentItem()->childItems()) {
        if (!layer->inherits("QQuickOverlay")) continue;
        look(layer, &QQuickItem::childrenChanged);
        for (QQuickItem* popup : layer->childItems())
            if (popup->inherits("QQuickPopupItem")) look(popup, &QQuickItem::visibleChanged);
    }
    if (window_->isActive()) return;
    // A file chooser of the system: the window is inactive while it is open.
    for (QObject* object : objectsBelow(*window_))
        if (object->inherits("QQuickAbstractDialog"))
            connect(object, SIGNAL(visibleChanged()), this, SLOT(lookForHold()), Qt::UniqueConnection);
}
void AssistantWidgetInput::lookForHold() {
    if (!window_ || !window_->contentItem()) return;  // a window being destroyed still tells its last focus change
    watchDialogs();
    if (!injecting_) {
        emit holdChanged();
        return;
    }
    // The input's own press: whether a dialog is its own is known once the press is over.
    QMetaObject::invokeMethod(this, &AssistantWidgetInput::lookForHold, Qt::QueuedConnection);
}
void AssistantWidgetInput::watchDraft() {
    disconnect(draft_watch_);
    for (auto* item = window_ ? window_->activeFocusItem() : nullptr; item; item = item->parentItem()) {
        const auto* type = item->metaObject();
        const int at = type->indexOfProperty("assistantManualDraft");
        if (at < 0) continue;
        if (const auto told = type->property(at); told.hasNotifySignal())
            draft_watch_ = connect(item, told.notifySignal(), this,
                                   staticMetaObject.method(staticMetaObject.indexOfSlot("lookForHold()")));
        break;
    }
    lookForHold();
}
double assistant_action_pace() {
    static const double pace = [] {
        bool read = false;
        const double value = qEnvironmentVariable("EDI_TEST_ASSISTANT_ACTION_PACE").toDouble(&read);
        return read && value > 0.0 && value <= 1.0 ? value : 1.0;
    }();
    return pace;
}
void AssistantWidgetInput::pace(int milliseconds) {
    // Original pointer/choice pacing; text has no character clock.
    timer_.start(static_cast<int>(std::lround(milliseconds * assistant_action_pace())));
}
AssistantWidgetInput::~AssistantWidgetInput() {
    unwatchChoicePopup();
    if (auto* application = QCoreApplication::instance()) application->removeEventFilter(this);
    timer_.stop();
    if (mouse_owner_) {
        mouse_owner_->retire(*this, mouse_stamp_);
        if (pressed_ || mouse_owner_->heldBy(*this, mouse_stamp_)) mouse_owner_->deferHeldCleanup(mouse_stamp_);
    }
    // Owning native adapter retires its original call/worker independently;
    // destruction never invokes callbacks into a partially destroyed owner.
}
bool AssistantWidgetInput::current(std::uint64_t id) const {
    const QPointer<const AssistantWidgetInput> self(this);
    const auto request = request_; // Keep callback ownership through reentrant retirement.
    if (serial_ != id || !request || !window_ || !request->target || !request->current) return false;
    const bool valid = request->current();
    if(!self || !valid || serial_!=id || request_!=request || !window_ || !request->target)return false;
    if((step_==Step::ChoicePress || step_==Step::ChoiceRelease) && !choice_releasing_ && !choiceRowOwned())return false;
    if((step_==Step::SearchPress || step_==Step::SearchRelease || (step_==Step::Select && request->kind==Kind::SearchChoice)) && !searchEditorOwned())return false;
    return self && (!draft_ || commit_prepared_ || request->target->property("assistantEditing").toBool());
}
bool editableBoxCenter(const QQuickItem& item, QPointF& center) {
    // FIRST TextField's editable background uses its actual insets. A
    // ParamTextField's title occupies topInset, not the editable box.
    // Read the final scalar properties, not the deferred background item.
    bool leftOk = false, topOk = false, rightOk = false, bottomOk = false;
    const auto left = item.property("leftInset").toDouble(&leftOk);
    const auto top = item.property("topInset").toDouble(&topOk);
    const auto right = item.property("rightInset").toDouble(&rightOk);
    const auto bottom = item.property("bottomInset").toDouble(&bottomOk);
    if (!leftOk || !topOk || !rightOk || !bottomOk || !std::isfinite(left) || !std::isfinite(top) ||
        !std::isfinite(right) || !std::isfinite(bottom)) return false;
    const QRectF box(left, top, item.width() - left - right, item.height() - top - bottom);
    if (!std::isfinite(box.width()) || !std::isfinite(box.height()) || box.width() <= 0 || box.height() <= 0) return false;
    center = box.center();
    return true;
}
namespace {
// The centre of the part of a text editor that the window and the items around it leave visible.
bool exposedTextCenter(QQuickItem& item, const QQuickWindow& window, QPointF& center) {
    // A multiline editor can grow beyond its unchanged ScrollView. Its
    // actual clipped editor area remains the genuine pointer target.
    auto exposed=item.mapRectToScene(QRectF(0,0,item.width(),item.height()));
    exposed=exposed.intersected(QRectF(0,0,window.width(),window.height()));
    for(auto* ancestor=&item;ancestor;ancestor=ancestor->parentItem())
        if(ancestor->clip())exposed=exposed.intersected(ancestor->mapRectToScene(shownArea(ancestor, &item)));
    if(exposed.isEmpty())return false;
    center=item.mapFromScene(exposed.center());
    return true;
}
// Whether the item and everything around it is visible and enabled, and no clip hides the scene point.
bool shownAt(QQuickItem& item, const QPointF& center, bool allowDisabledTarget) {
    for (auto* ancestor = &item; ancestor; ancestor = ancestor->parentItem()) {
        if (!ancestor->isVisible() || (!ancestor->isEnabled() && !(allowDisabledTarget && ancestor==&item)) || ancestor->opacity() <= 0) return false;
        if (ancestor->clip() && !shownArea(ancestor, &item).contains(ancestor->mapFromScene(center))) return false;
    }
    return true;
}
} // namespace
bool AssistantWidgetInput::visibleCenter(QQuickItem& item, QPointF& center, bool scrollGutter, bool allowDisabledTarget) const {
    if (!window_ || item.window() != window_ || !window_->isVisible() || item.width() <= 0 || item.height() <= 0) return false;
    QPointF localCenter(scrollGutter ? std::min(1.0, item.width() / 2) : item.width() / 2, item.height() / 2);
    if (!scrollGutter && item.inherits("QQuickTextField") && !editableBoxCenter(item, localCenter)) return false;
    if(item.inherits("QQuickTextEdit") && !exposedTextCenter(item, *window_, localCenter)) return false;
    center = item.mapToScene(localCenter);
    if (!std::isfinite(center.x()) || !std::isfinite(center.y()) || !QRectF(0, 0, window_->width(), window_->height()).contains(center)) return false;
    return shownAt(item, center, allowDisabledTarget);
}
// Whether a tooltip that is not part of the target lies over the press point. Popups live in the window's overlay,
// above the page, and a visible one takes a press inside it.
bool AssistantWidgetInput::coveredByToolTip() const {
    if (!window_ || !request_ || !request_->target) return false;
    for (QQuickItem* layer : window_->contentItem()->childItems()) {
        if (!layer->inherits("QQuickOverlay")) continue;
        for (QQuickItem* popup : layer->childItems()) {
            if (popup->isVisible() && popup->inherits("QQuickPopupItem") && popup->parent() &&
                popup->parent()->inherits("QQuickToolTip") && popup->contains(popup->mapFromScene(center_)) &&
                !popup->isAncestorOf(request_->target.data()))
                return true;
        }
    }
    return false;
}
// Whether a popup that takes the focus is still opening or closing, as the assistant's panel is when a shown action starts.
// The panel counts also when it leaves the focus to a field the user is in.
bool AssistantWidgetInput::popupMovesFocus() const {
    if (!window_) return false;
    for (QQuickItem* layer : window_->contentItem()->childItems()) {
        if (!layer->inherits("QQuickOverlay")) continue;
        for (QQuickItem* item : layer->childItems()) {
            const QObject* popup = item->parent();
            if (item->isVisible() && item->inherits("QQuickPopupItem") && popup &&
                (popup->property("focus").toBool() || popup->objectName() == QLatin1String("assistant.popup")) &&
                !popup->property("opened").toBool())
                return true;
        }
    }
    return false;
}
// A closing popup gives the focus back when it is gone, and what listens to it may move the focus once more after that.
// A button that loses the focus drops its press, so a press waits for both, within the step's own limits.
bool AssistantWidgetInput::waitForPopupFocus() {
    const bool moving = popupMovesFocus();
    if (!std::exchange(popup_moved_focus_, moving) && !moving) return false;
    timer_.start(50);
    return true;
}
QList<QObject*> AssistantWidgetInput::openDialogs() const {
    QList<QObject*> dialogs;
    if (!window_) return dialogs;
    for (QQuickItem* layer : window_->contentItem()->childItems()) {
        if (!layer->inherits("QQuickOverlay")) continue;
        for (QQuickItem* popup : layer->childItems()) {
            QObject* shown = popup->parent();
            // A dialog that is not modal counts too: a press beside it would close it unanswered.
            if (popup->isVisible() && popup->inherits("QQuickPopupItem") && shown &&
                (shown->property("modal").toBool() || shown->inherits("QQuickDialog")))
                dialogs.append(shown);
        }
    }
    return dialogs;
}
void AssistantWidgetInput::ownDialogClosed() { own_dialogs_.removeAll(sender()); }
QList<QObject*> AssistantWidgetInput::dialogsToClose() const {
    if (!window_) return {};
    const QQuickItem* target = request_ ? request_->target.data() : nullptr;
    // The list or menu of the shown control counts as its own from the moment it opens.
    const auto own = [&](const QObject* dialog) {
        if (dialog == choice_popup_ || own_dialogs_.contains(dialog)) return true;
        if (!target) return false;
        const auto* content = dialog->property("contentItem").value<QQuickItem*>();
        return target->property("popup").value<QObject*>() == dialog || target->property("contextMenu").value<QObject*>() == dialog ||
            (content && content->window() == target->window() && content->parentItem() && content->parentItem()->isAncestorOf(target));
    };
    auto dialogs = openDialogs();
    dialogs.removeIf(own);
    // A file chooser of the system is no item of the window, which is inactive while it is open.
    if (!window_->isActive())
        for (QObject* object : objectsBelow(*window_))
            if (object->inherits("QQuickAbstractDialog") && object->property("visible").toBool()) dialogs.append(object);
    return dialogs;
}
bool AssistantWidgetInput::waitToSettle() {
    // Five seconds in all: a slow computer lays a list out well after it opened, or a tooltip is still fading.
    if (!settling_) settling_ = clock_.now();
    if (clock_.now() - *settling_ >= 5000) return false;
    timer_.start(50);
    return true;
}
bool AssistantWidgetInput::usableTarget(QQuickItem& item, bool visualOnlySave) const {
    QPointF center;
    if(visualOnlySave && item.objectName()!=QStringLiteral("appBar.button.save"))return false;
    return visibleCenter(item, center, false, visualOnlySave);
}
bool AssistantWidgetInput::visibleTarget(QQuickItem& item) const {
    QPointF center;
    return visibleCenter(item, center, false, true);
}
bool AssistantWidgetInput::manualDraftPresent() const {
    if (!window_) return false;
    // TextInput may be a visual child of an app-owned editor. The common
    // value/text editors expose their exact pre-commit display comparison;
    // parameter editors retain their existing assistant-owned draft rules.
    for (auto* item = window_->activeFocusItem(); item; item = item->parentItem()) {
        const auto manual = item->property("assistantManualDraft");
        if (manual.isValid()) return manual.toBool();
        if (!item->property("assistantEditing").isValid()) continue;
        if (draft_ && request_ && request_->target == item && item->property("assistantEditing").toBool()) return false;
        const auto text = item->property("text").toString();
        return text != item->property("value").toString() && text != item->property("editText").toString();
    }
    return false;
}
void AssistantWidgetInput::checkRequestText(const Request& request) {
    if(!request.value.isValidUtf16())throw std::invalid_argument("The original control text has invalid Unicode");
    if (request.kind == Kind::Value || request.kind == Kind::Text)
        throw std::invalid_argument("Scientific text uses its ordinary app setter, not draft input");
    if ((request.kind == Kind::ParameterFilter || request.kind == Kind::StagedText || request.kind == Kind::FormText) &&
        (request.value.isEmpty() && request.kind != Kind::FormText))
        throw std::runtime_error("The numeric input spelling is unavailable");
    if(request.kind==Kind::ParameterFilter && request.value.size()>static_cast<qsizetype>(edi::assistant::Limits::id_bytes))
        throw std::invalid_argument("The parameter filter identifier is unavailable");
    if (request.kind == Kind::FormText &&
        (request.value.contains(QChar::Null) || ((request.value.contains('\n') || request.value.contains('\r') || request.value.contains('\t')) &&
            !(request.kind == Kind::FormText && request.target->inherits("QQuickTextEdit")))))
        throw std::invalid_argument("The original single-line field cannot accept control characters");
}
bool AssistantWidgetInput::readChoiceText(Request& request, std::uint64_t originalSerial, QString& optionText) {
    const QPointer<AssistantWidgetInput> self(this);
    // textAt, current() and each property read can run the control's own code: after each, this helper, its serial
    // and the target must still be the ones the request began with.
    const auto alive=[&]{ return self && serial_==originalSerial && !request_; };
    const auto still=[&]{ if(!request.target)throw ControlInputRefusal(ControlCause::Superseded,"The original offered choice changed"); };
    if(!QMetaObject::invokeMethod(request.target,"textAt",Qt::DirectConnection,Q_RETURN_ARG(QString,optionText),Q_ARG(int,request.option)))
        throw ControlInputRefusal(ControlCause::Unavailable,"The original offered choice text is unavailable");
    if(!alive())return false;
    still();
    const bool current=request.current();
    if(!alive())return false;
    if(!current)throw ControlInputRefusal(ControlCause::Superseded,"The original offered choice changed");
    still();
    const QVariant searchNames=request.target->property("searchNames");
    if(!alive())return false;
    still();
    const QVariant names=searchNames.isValid()?searchNames:request.target->property("names");
    if(!alive())return false;
    still();
    const QString searchText=names.isValid()?names.toStringList().value(request.option):optionText;
    if(request.kind==Kind::SearchChoice && searchText!=request.value)
        throw ControlInputRefusal(ControlCause::Unavailable,"The exact search text does not match the original offered option");
    return true;
}
std::uint64_t AssistantWidgetInput::start(Request request) {
    if (request_ || !window_ || !request.target || !request.current || !request.prepareCommit ||
        !request.finishCommit || !request.completed || serial_ == UINT64_MAX)
        throw ControlInputRefusal(ControlCause::Unavailable,"A visible input owner is unavailable");
    if(request.visualOnlyDisabledTarget && (request.kind!=Kind::FileLoadCue || request.target->objectName()!=QStringLiteral("appBar.button.save")))
        throw ControlInputRefusal(ControlCause::Unavailable,"Only the existing Save control supports a disabled visual cue");
    const QPointer<AssistantWidgetInput> self(this);
    const auto originalSerial=serial_;
    const bool admitted=request.current();
    if(!self || serial_!=originalSerial || request_)return 0;
    QPointF center;
    if (!admitted || !request.target || (!visibleCenter(*request.target, center, request.kind == Kind::Scroll, request.visualOnlyDisabledTarget || request.arm) && !request.opening))
        throw ControlInputRefusal(admitted ? ControlCause::Unavailable : ControlCause::Superseded,"The genuine input control is not visible and current");
    if(!self || serial_!=originalSerial || request_)return 0;
    checkRequestText(request);
    // Applies to navigation/free/fit too: their click can commit an unrelated
    // pre-existing manual draft through ordinary focus loss.
    if (manualDraftPresent()) throw ControlInputRefusal(ControlCause::ManualInput,"Finish the current manual input first");
    if (request.kind == Kind::Scroll && request.scrollDirection != 1 && request.scrollDirection != -1)
        throw std::runtime_error("The bounded viewport scroll is unavailable");
    original_text_ = request.kind == Kind::StagedText ? request.target->property("editText").toString() : QString{};
    if ((request.kind == Kind::Choose || request.kind == Kind::SearchChoice) && (request.option < 0 || request.option >= request.target->property("count").toInt() ||
        (request.kind == Kind::SearchChoice && (!request.target->property("searchable").toBool() || request.value.isEmpty() || request.value.size() > static_cast<qsizetype>(edi::assistant::Limits::id_bytes)))))
        throw std::runtime_error("The actual ComboBox option is unavailable");
    QString optionText;  // what the choice shows; its canonical search name is checked against request.value
    if(request.kind==Kind::Choose || request.kind==Kind::SearchChoice) {
        if(!readChoiceText(request, originalSerial, optionText))return 0;
    }
    if(!request.current())throw ControlInputRefusal(ControlCause::Superseded,"The original offered choice changed");
    if(!self || serial_!=originalSerial || request_)return 0;
    request.failure=ControlCause::None;
    auto prepared = std::make_shared<Request>(std::move(request)); // All job/callback allocation precedes visibility.
    if (!mouse_owner_) throw ControlInputRefusal(ControlCause::Unavailable,"The visible mouse window is unavailable");
    mouse_stamp_ = mouse_owner_->begin(*this);
    request_ = std::move(prepared);
    const auto original = request_;
    const auto id = ++serial_;
    choice_popup_.clear(); choice_content_.clear(); choice_row_.clear(); search_header_.clear(); search_editor_.clear(); choice_text_=std::move(optionText);
    center_ = center; step_ = Step::Move; draft_ = false; commit_prepared_ = false; armed_ = false; tooltip_waits_ = 0; settling_.reset(); breaks_ = clock_.changes(); choice_open_waits_ = 0;
    shown_moves_ = 0;
    announceStart(original, id);
    return id;
}
void AssistantWidgetInput::announceStart(const std::shared_ptr<Request>& original, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    emit activeChanged(true);
    if (!self) return;
    const bool ready = self->current(id);
    if (!self) return;
    if (!ready) { if (serial_ == id && request_ == original) self->fail(original,id,ControlCause::Superseded, QT_TR_NOOP("Visible input ownership changed"), false); return; }
    emit pointerShown();
    if (!self) return;
    const bool shown = self->current(id);
    if (!self) return;
    if (!shown) { if (serial_ == id && request_ == original) self->fail(original,id,ControlCause::Superseded, QT_TR_NOOP("Visible input ownership changed"), false); return; }
    timer_.start(0);
}
namespace {
QQuickItem* grabberItem(QObject* grabber) {
    auto* item = qobject_cast<QQuickItem*>(grabber);
    if (!item) if (auto* handler = qobject_cast<QQuickPointerHandler*>(grabber)) item = handler->parentItem();
    return item;
}
bool withinItem(const QQuickItem& owner, QObject* grabber) {
    auto* item = grabberItem(grabber);
    return item && (item == &owner || owner.isAncestorOf(item));
}
// The last item Qt Quick offers a press to is the one that accepted it, also when its handler gave the grab up again.
class PressWatch final : public QObject {
   public:
    explicit PressWatch(QEvent::Type type) : type_(type) { QCoreApplication::instance()->installEventFilter(this); }
    QQuickItem* last() const { return last_; }

   protected:
    bool eventFilter(QObject* receiver, QEvent* event) override {
        if (event->type() == type_) if (auto* item = qobject_cast<QQuickItem*>(receiver)) last_ = item;
        return false;
    }

   private:
    QEvent::Type type_;
    QPointer<QQuickItem> last_;
};
// After delivery: whether `owner` or an item inside it took the press. A Flickable around the owner may hold the press
// first and replay it to the item under it. A press anything else took loses its grab, so the release cannot click there.
bool pressTakenBy(QMouseEvent& event, const QQuickItem& owner, QQuickItem* last) {
    if (event.points().isEmpty()) return false;
    const auto& point = event.points().constFirst();
    QObject* const exclusive = event.exclusiveGrabber(point);
    const auto passive = event.passiveGrabbers(point);
    const auto* holder = grabberItem(exclusive);
    bool owned = false;
    if (exclusive) owned = withinItem(owner, exclusive) || (holder && holder->filtersChildMouseEvents() && holder->isAncestorOf(&owner));
    else {
        owned = event.isAccepted() && withinItem(owner, last);
        for (const auto& grabber : passive) owned = owned || (grabber && withinItem(owner, grabber.data()));
    }
    if (owned) return true;
    if (exclusive) event.setExclusiveGrabber(point, nullptr);
    for (const auto& grabber : passive) if (grabber) event.removePassiveGrabber(point, grabber.data());
    return false;
}
// Items Qt Quick offers a press to although they leave it to whatever is under them. Any other item counts as taking it.
bool passesPressOn(QQuickItem& item, QPointF scene, Qt::MouseButton button) {
    for (auto* handler : QQuickItemPrivate::get(&item)->extra.isAllocated() ? QQuickItemPrivate::get(&item)->extra->pointerHandlers
                                                                            : QVector<QQuickPointerHandler*>{}) {
        // A hover or point handler only watches.
        if (!handler->enabled() || handler->inherits("QQuickHoverHandler") || handler->inherits("QQuickPointHandler")) continue;
        const auto* device = qobject_cast<QQuickPointerDeviceHandler*>(handler);
        if (!device || device->acceptedButtons() == Qt::NoButton || device->acceptedButtons().testFlag(button)) return false;
    }
    if (!item.acceptedMouseButtons().testFlag(button)) return true;
    if (auto* text = qobject_cast<QQuickText*>(&item)) {
        const auto local = item.mapFromScene(scene);
        return text->linkAt(local.x(), local.y()).isEmpty();
    }
    if (const auto* area = qobject_cast<QQuickMouseArea*>(&item)) return !area->isEnabled();
    if (item.inherits("QQuickOverlay")) {
        // The overlay keeps a press outside a modal popup, and passes it on otherwise.
        for (const auto* child : item.childItems())
            if (child->isVisible() && child->inherits("QQuickPopupItem") && child->parent() && child->parent()->property("modal").toBool()) return false;
        return true;
    }
    // A handler makes Qt set every button on its item; one without a press handler of its own ignores the press.
    const auto* meta = item.metaObject();
    while (meta && !QByteArrayView(meta->className()).startsWith("QQuick")) meta = meta->superClass();
    while (meta && QByteArrayView(meta->className()).contains("_QML")) meta = meta->superClass();
    const auto name = meta ? QByteArrayView(meta->className()) : QByteArrayView();
    return name == "QQuickItem" || name == "QQuickRectangle";
}
} // namespace
// Whether a press at the shown point would reach the owner: walk the items Qt Quick would offer it to, in its own
// order, past those that leave it alone; the first that takes it must be the owner or inside it.
bool AssistantWidgetInput::ownsHit(QQuickItem& owner, Qt::MouseButton button) const {
    QPointF now;
    if (!window_ || !request_ || !mouse_owner_ || !visibleCenter(owner, now, false, request_->visualOnlyDisabledTarget) ||
        QLineF(now, center_).length() > 1.0) {
        return false;
    }
    auto* agent = QQuickWindowPrivate::get(window_)->deliveryAgentPrivate();
    if (!agent || !agent->rootItem) return false;
    // Only for the target list; never sent.
    QMouseEvent probe(QEvent::MouseButtonPress, center_, window_->mapToGlobal(center_), button, button, Qt::NoModifier,
                      &mouse_owner_->device);
    if (probe.points().isEmpty()) return false;
    const auto targets = agent->pointerTargets(agent->rootItem, &probe, probe.point(0), true, false);
    for (QQuickItem* item : targets) {
        if (!passesPressOn(*item, center_, button)) return item == &owner || owner.isAncestorOf(item);
    }
    return false;
}
bool AssistantWidgetInput::mouse(QEvent::Type type, Qt::MouseButton button, QQuickItem* receiver) {
    if (!window_ || !request_ || !mouse_owner_ || (!window_->isActive() && !cleanup_release_)) return false;
    const QPointer<AssistantWidgetInput> self(this);
    const QPointer<QQuickWindow> window(window_);
    const auto original = request_; const auto id = serial_;
    const auto original_stamp = mouse_stamp_;
    const bool old = injecting_; injecting_ = true;
    const auto release = qScopeGuard([self, old] { if (self) self->injecting_ = old; });
    const auto buttons = type == QEvent::MouseButtonRelease ? Qt::NoButton : button;
    QMouseEvent event(type, center_, window_->mapToGlobal(center_), button, buttons, Qt::NoModifier, &mouse_owner_->device);
    if (type == QEvent::MouseButtonPress) mouse_owner_->held_button = button;
    // cppcheck-suppress nullPointerRedundantCheck ; checked on entry; the later check is for re-entry
    event.setTimestamp(mouse_owner_->eventStamp(type));
    const QPointer<QQuickItem> expected(receiver);
    const PressWatch watch(type);
    if (cleanup_release_ && type == QEvent::MouseButtonRelease) take_press_back(event);
    if (!window) return false;
    if (type == QEvent::MouseMove) pointer_inside_ = true;
    const auto before = type == QEvent::MouseMove ? QList<QObject*>{} : openDialogs();
    QCoreApplication::sendEvent(window, &event);
    // A dialog this press or release opened is part of what is being shown: it is not waited for.
    if (self && type != QEvent::MouseMove) {
        for (QObject* dialog : openDialogs()) {
            if (before.contains(dialog) || own_dialogs_.contains(dialog)) continue;
            own_dialogs_.append(dialog);
            connect(dialog, SIGNAL(closed()), this, SLOT(ownDialogClosed()), Qt::UniqueConnection);
            connect(dialog, SIGNAL(destroyed()), this, SLOT(ownDialogClosed()), Qt::UniqueConnection);
        }
    }
    if (self && mouse_owner_ && type == QEvent::MouseButtonRelease) mouse_owner_->releaseFinished(*this, original_stamp);
    if (receiver && (!expected || !pressTakenBy(event, *expected, watch.last()))) return false;
    return self && window && serial_ == id && request_ == original;
}
bool AssistantWidgetInput::scroll() {
    if (!window_ || !window_->isActive() || !request_ || !mouse_owner_ || !request_->scrollDirection) return false;
    const QPointer<AssistantWidgetInput> self(this);
    const QPointer<QQuickWindow> window(window_);
    const auto original = request_; const auto id = serial_;
    const bool old = injecting_; injecting_ = true;
    const auto release = qScopeGuard([self, old] { if (self) self->injecting_ = old; });
    QWheelEvent event(center_, window->mapToGlobal(center_), QPoint(),
        QPoint(0, original->scrollAngle * original->scrollDirection), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false,
        Qt::MouseEventNotSynthesized, &mouse_owner_->device);
    event.setTimestamp(mouse_owner_->eventStamp(QEvent::Wheel));
    QCoreApplication::sendEvent(window, &event);
    return self && window && serial_ == id && request_ == original;
}
bool AssistantWidgetInput::conflictsWith(const QQuickItem* item) const noexcept {
    if (!request_ || !item || !window_ || item->window() != window_) return false;
    const auto* target = request_->target.data();
    return (target && (target == item || target->isAncestorOf(item))) ||
        (choice_content_ && (choice_content_ == item || choice_content_->isAncestorOf(item)));
}
bool AssistantWidgetInput::clicksButton(const QQuickItem* item) const noexcept {
    return request_ && (request_->kind == Kind::Fit || request_->arm) && conflictsWith(item);
}
void AssistantWidgetInput::noteUserInput(const QQuickItem* item) noexcept {
    if (request_ && request_->kind == Kind::SearchChoice && choice_content_ && item && choice_content_->isAncestorOf(item)) choice_taken_ = true;
}
bool AssistantWidgetInput::choiceTakenByUser() const {
    if (!request_ || request_->kind != Kind::SearchChoice || !choice_popup_ || !choice_popup_->property("visible").toBool()) return false;
    if (step_ == Step::ChoiceSettle) return false;
    if (choice_taken_) return true;
    // The list opens with an empty search, so any other text than the assistant's own is the user's.
    const auto* list = choice_popup_->property("contentItem").value<QQuickItem*>();
    const auto* header = list ? list->property("headerItem").value<QQuickItem*>() : nullptr;
    const auto* editor = header ? uniqueSearchEditor(*header) : nullptr;
    return editor && (editor->property("text").toString() != search_written_ || editor->property("inputMethodComposing").toBool());
}
void AssistantWidgetInput::unwatchChoicePopup() noexcept {
    for(const auto& connection:{choice_hiding_,choice_closed_connection_,choice_reopening_,choice_destroyed_})QObject::disconnect(connection);
    choice_hiding_={};choice_closed_connection_={};choice_reopening_={};choice_destroyed_={};
    choice_observation_=0;choice_closing_=false;choice_closed_=false;choice_taken_=false;search_written_.clear();
}
bool AssistantWidgetInput::watchChoicePopup() {
    unwatchChoicePopup();
    if(!request_ || !choice_popup_)return false;
    choice_observation_=serial_;
    choice_hiding_=QObject::connect(choice_popup_,SIGNAL(aboutToHide()),this,SLOT(choiceAboutToHide()),Qt::DirectConnection);
    choice_closed_connection_=QObject::connect(choice_popup_,SIGNAL(closed()),this,SLOT(choiceClosed()),Qt::DirectConnection);
    choice_reopening_=QObject::connect(choice_popup_,SIGNAL(aboutToShow()),this,SLOT(choiceReopened()),Qt::DirectConnection);
    const QPointer<AssistantWidgetInput> self(this);const auto original=request_;const auto id=serial_;
    choice_destroyed_=QObject::connect(choice_popup_,&QObject::destroyed,this,[self,original,id] {
        if(self && self->request_==original && self->serial_==id)
            self->fail(original,id,ControlCause::Unavailable,QT_TR_NOOP("The original popup was destroyed before its close was confirmed"),false);
    });
    if(!choice_hiding_ || !choice_closed_connection_ || !choice_reopening_ || !choice_destroyed_){unwatchChoicePopup();return false;}
    return true;
}
void AssistantWidgetInput::choiceAboutToHide() {
    if(request_ && choice_observation_==serial_ && sender()==choice_popup_)choice_closing_=true;
}
void AssistantWidgetInput::choiceClosed() {
    if(!request_ || choice_observation_!=serial_ || sender()!=choice_popup_)return;
    choice_closed_=true;
    if(step_==Step::ChoiceSettle)timer_.start(0);
}
void AssistantWidgetInput::choiceReopened() {
    if(request_ && choice_observation_==serial_ && sender()==choice_popup_)
        fail(request_,serial_,ControlCause::Superseded,QT_TR_NOOP("The original choice popup was reopened before settlement"),false);
}
void AssistantWidgetInput::settleChoice(const std::shared_ptr<Request>& original,std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    if(!original || request_!=original || serial_!=id)return;
    step_=Step::ChoiceSettle;
    // No further device event belongs to this completed press/release. Refuse
    // delayed private clones while the original native exit transition runs.
    if(mouse_owner_)mouse_owner_->retire(*this,mouse_stamp_);
    const bool owned=current(id);
    if(!self || request_!=original || serial_!=id)return;
    if(!owned || !choice_popup_ || !original->target ||
        original->target->property(original->kind==Kind::DismissMenu?"contextMenu":"popup").value<QObject*>()!=choice_popup_) {
        fail(original,id,ControlCause::Superseded,QT_TR_NOOP("The original popup owner changed during choice settlement"),false);return;
    }
    const bool selected=original->kind==Kind::DismissMenu || original->target->property("currentIndex").toInt()==original->option;
    if(!selected){fail(original,id,ControlCause::Commit,QT_TR_NOOP("The actual popup click did not select the original offered option"),false);return;}
    if(choice_closed_ || !choice_popup_->property("visible").toBool()) {stop(original,id,true,{},false);return;}
    if(choice_closing_)return; // Only this exact popup's closed signal continues.
    fail(original,id,ControlCause::Commit,QT_TR_NOOP("The actual popup choice did not begin closing its original popup"),false);
}
bool AssistantWidgetInput::choicePopupOwned() const {
    if(choice_closing_ || !request_ || !window_ || !request_->target || !choice_popup_ || !choice_content_ ||
        request_->option<0 || request_->option>=request_->target->property("count").toInt() ||
        request_->target->property("popup").value<QObject*>()!=choice_popup_ || !choice_popup_->property("visible").toBool() ||
        choice_popup_->property("contentItem").value<QQuickItem*>()!=choice_content_ || choice_content_->window()!=window_)return false;
    const QPointer<const AssistantWidgetInput> self(this);const auto request=request_;const auto serial=serial_;
    QString text;
    const bool read=QMetaObject::invokeMethod(request->target,"textAt",Qt::DirectConnection,Q_RETURN_ARG(QString,text),Q_ARG(int,request->option));
    return self && request_==request && serial_==serial && read && text==choice_text_;
}
bool AssistantWidgetInput::choiceRowOwned() const {
    if(!choicePopupOwned() || !choice_row_)return false;
    const QPointer<const AssistantWidgetInput> self(this);const auto request=request_;const auto serial=serial_;
    const QPointer<QQuickItem> list(choice_content_),row(choice_row_);QQuickItem* actual=nullptr;
    const bool read=QMetaObject::invokeMethod(list,"itemAtIndex",Qt::DirectConnection,Q_RETURN_ARG(QQuickItem*,actual),Q_ARG(int,request->option));
    if(!self || request_!=request || serial_!=serial || !list || !row || list!=choice_content_ || row!=choice_row_ ||
        !read || actual!=row || row->window()!=window_ || !list->isAncestorOf(row))return false;
    QPointF center;if(!visibleCenter(*row,center))return false;
    // The original searchable list uses an overlay header; an option behind
    // that real editor is not an exposed choice even when its delegate exists.
    const QPointer<QQuickItem> header(list->property("headerItem").value<QQuickItem*>());
    return !header || !header->isVisible() || header->opacity()<=0 ||
        !header->mapRectToScene(QRectF(0,0,header->width(),header->height())).contains(center);
}
bool AssistantWidgetInput::revealChoice() {
    if(!choicePopupOwned())return false;
    const QPointer<AssistantWidgetInput> self(this);const auto request=request_;const auto serial=serial_;
    const QPointer<QQuickItem> list(choice_content_);
    const auto owned=[&] {return self && request_==request && serial_==serial && current(serial) && list && list==choice_content_ && choicePopupOwned();};
    if(!owned())return false;
    list->ensurePolished();if(!owned())return false;
    if(!QMetaObject::invokeMethod(list,"forceLayout",Qt::DirectConnection) || !owned())return false;
    // Public ListView.Center (Qt's QML position mode), not a guessed row coordinate.
    if(!QMetaObject::invokeMethod(list,"positionViewAtIndex",Qt::DirectConnection,Q_ARG(int,request->option),Q_ARG(int,1)) || !owned())return false;
    if(!QMetaObject::invokeMethod(list,"forceLayout",Qt::DirectConnection) || !owned())return false;
    QQuickItem* row=nullptr;
    if(!QMetaObject::invokeMethod(list,"itemAtIndex",Qt::DirectConnection,Q_RETURN_ARG(QQuickItem*,row),Q_ARG(int,request->option)) || !owned() || !row)return false;
    const QPointer<QQuickItem> actual(row);choice_row_=actual;
    return choiceRowOwned() && actual && visibleCenter(*actual,center_);
}
bool AssistantWidgetInput::searchEditorOwned() const {
    if(!choicePopupOwned() || !request_ || request_->kind!=Kind::SearchChoice || !search_header_ || !search_editor_)return false;
    const QPointer<const AssistantWidgetInput> self(this);const auto request=request_;const auto serial=serial_;
    const QPointer<QQuickItem> list(choice_content_),header(search_header_),editor(search_editor_);
    if(list->property("headerItem").value<QQuickItem*>()!=header || !list->isAncestorOf(header) || !header->isAncestorOf(editor) ||
        editor->window()!=window_ || editor->objectName()!=QStringLiteral("comboBox.search") ||
        (!editor->inherits("QQuickTextInput") && !editor->inherits("QQuickTextEdit")))return false;
    const auto* actual = uniqueSearchEditor(*header);
    QPointF center;
    return self && request_==request && serial_==serial && actual==editor && visibleCenter(*editor,center);
}
bool AssistantWidgetInput::revealSearchEditor() {
    if(!choicePopupOwned() || !request_ || request_->kind!=Kind::SearchChoice)return false;
    const QPointer<AssistantWidgetInput> self(this);const auto request=request_;const auto serial=serial_;
    const QPointer<QQuickItem> list(choice_content_);
    const auto owned=[&]{return self && request_==request && serial_==serial && current(serial) && list && list==choice_content_ && choicePopupOwned();};
    list->ensurePolished();if(!owned())return false;
    if(!QMetaObject::invokeMethod(list,"forceLayout",Qt::DirectConnection) || !owned())return false;
    const QPointer<QQuickItem> header(list->property("headerItem").value<QQuickItem*>());
    if(!header || !list->isAncestorOf(header))return false;
    // cppcheck-suppress nullPointerRedundantCheck ; checked just above; the later check is for re-entry
    header->ensurePolished();if(!owned() || !header || list->property("headerItem").value<QQuickItem*>()!=header)return false;
    const QPointer<QQuickItem> editor(uniqueSearchEditor(*header));
    if(!editor)return false;
    editor->ensurePolished();
    // Polishing can run callbacks that destroy the editor.
    // cppcheck-suppress identicalConditionAfterEarlyExit
    if(!owned() || !header || !editor)return false;
    search_header_=header;search_editor_=editor;
    return searchEditorOwned() && visibleCenter(*editor,center_);
}
bool AssistantWidgetInput::choiceKeyboardOwned() const {
    if (!window_ || !request_ || !request_->target) return false;
    if (request_->kind != Kind::SearchChoice && request_->kind != Kind::DismissMenu && request_->target->hasActiveFocus()) return true;
    if ((request_->kind != Kind::Choose && request_->kind != Kind::SearchChoice && request_->kind != Kind::DismissMenu) || !choice_popup_ || !choice_popup_->property("visible").toBool() ||
        request_->target->property(request_->kind == Kind::DismissMenu ? "contextMenu" : "popup").value<QObject*>() != choice_popup_) return false;
    const auto* content = choice_popup_->property("contentItem").value<QQuickItem*>();
    const auto* focus = window_->activeFocusItem();
    if (request_->kind == Kind::SearchChoice && (!focus || focus->objectName() != "comboBox.search")) return false;
    for (auto* item = focus; item; item = item->parentItem()) if (item == content) return content->window() == window_;
    return false;
}
// Only a prepared original menu/filter/choice commit may drop focus.
// Its balancing release stays on the original surviving control.
bool AssistantWidgetInput::keyMayDropFocus(int code, Kind kind) const {
    return (code == Qt::Key_Escape && kind == Kind::DismissMenu && commit_prepared_) ||
        (code == Qt::Key_Return && commit_prepared_ &&
        ((step_ == Step::Commit && (kind == Kind::ParameterFilter || kind == Kind::SearchChoice)) ||
         (step_ == Step::ChooseCommit && kind == Kind::Choose)));
}
bool AssistantWidgetInput::key(int code, Qt::KeyboardModifiers modifiers, const QString& text) {
    const bool delivered = [&]() {
        if (!window_ || !window_->isActive() || !request_ || !request_->target || !choiceKeyboardOwned()) return false;
        const QPointer<AssistantWidgetInput> self(this);
        const QPointer<QQuickWindow> window(window_);
        const auto original = request_; const auto id = serial_;
        const bool old = injecting_; injecting_ = true;
        const auto release = qScopeGuard([self, old] { if (self) self->injecting_ = old; });
        const bool terminal = keyMayDropFocus(code, original->kind);
        const QPointer<QQuickItem> target(original->target);
        if (terminal && target->window() != window) return false;
        QKeyEvent press(QEvent::KeyPress, code, modifiers, text);
        QCoreApplication::sendEvent(window, &press);
        if (!self || !window || serial_ != id || request_ != original || !request_->target) return false;
        if (terminal) {
            if (!target || request_->target != target || window_ != window || target->window() != window) return false;
        } else if (!choiceKeyboardOwned()) return false;
        QKeyEvent release_event(QEvent::KeyRelease, code, modifiers, text);
        // Never route an accepted Return's release into a newly focused editor.
        // The same original surviving item receives its real balancing key event.
        QCoreApplication::sendEvent(terminal ? static_cast<QObject*>(target.data()) : static_cast<QObject*>(window.data()), &release_event);
        const bool retained = self && window && serial_ == id && request_ == original &&
            (!terminal || (target && request_->target == target && window_ == window && target->window() == window));
        return retained;
    }();
    return delivered;
}
void AssistantWidgetInput::advance() noexcept {
    const auto id = serial_;
    const auto request = request_; // Strong original callback/target scope for this tick.
    const QPointer<AssistantWidgetInput> self(this);
    try {
        // cppcheck-suppress identicalConditionAfterEarlyExit ; the gate looks at the window, whose items can delete this
        if (!mayAct(request, id, step_ == Step::Move || step_ == Step::Press) || !self) return;
        if (choiceTakenByUser()) {
            fail(request, id, ControlCause::ManualInput, QT_TR_NOOP("Finish the current manual input first"), false);
            return;
        }
        const bool valid = current(id);
        // cppcheck-suppress identicalConditionAfterEarlyExit ; what it calls can delete this object
        if (!self) return;
        const bool rowStep=step_==Step::ChoicePress || step_==Step::ChoiceRelease;
        const bool searchStep=step_==Step::SearchPress || step_==Step::SearchRelease;
        const auto geometryTarget=rowStep?choice_row_:searchStep?search_editor_:request?request->target:QPointer<QQuickItem>{};
        if (!valid || !request || !request->target || (rowStep && !choiceRowOwned()) || !geometryTarget || !visibleCenter(*geometryTarget, center_, request->kind == Kind::Scroll, request->visualOnlyDisabledTarget || (request->arm && !armed_))) {
            // An open list still being laid out makes its rows anew or moves them out of view, which also ends `valid`:
            // nothing is pressed yet, so it is looked at again while the request itself holds.
            if (self && serial_ == id && request_ == request && (step_ == Step::ChoicePress || step_ == Step::SearchPress) &&
                request->current && request->current() && self && serial_ == id && request_ == request &&
                choicePopupOwned() && waitToSettle()) {
                step_ = rowStep ? Step::ChoiceReveal : Step::SearchReveal;
                return;
            }
            if (self && serial_ == id && request_ == request && valid && request->opening && (step_ == Step::Move || step_ == Step::Press) && waitToSettle()) {
                step_ = Step::Move;
                return;
            }
            if (self && serial_ == id && request_ == request)
                self->fail(request,id,valid ? ControlCause::Unavailable : ControlCause::Superseded, QT_TR_NOOP("Visible action target changed or is unavailable"), true);
            return;
        }
        // Keep the same step and original authority while another application
        // is active. Never request activation or inject into an inactive window.
        if (!window_->isActive()) { timer_.start(navigation_ms); return; }
        if ((step_ == Step::Move || step_ == Step::Press) && manualDraftPresent()) {
            if(self)self->stop(request,id,false, interrupted_, false, ControlCause::ManualInput);
            return;
        }
        switch (step_) {
        case Step::Move: advanceMove(request, id); return;
        case Step::Press: advancePress(request, id, geometryTarget); return;
        case Step::Release: advanceRelease(request, id); return;
        case Step::ChoiceOpenWait: advanceChoiceOpenWait(request, id); return;
        case Step::SearchReveal: advanceSearchReveal(request, id); return;
        case Step::SearchPress: advanceSearchPress(request, id); return;
        case Step::SearchRelease: advanceSearchRelease(request, id); return;
        case Step::ChoiceReveal: advanceChoiceReveal(request, id); return;
        case Step::ChoicePress: advanceChoicePress(request, id); return;
        case Step::ChoiceRelease: advanceChoiceRelease(request, id); return;
        case Step::ChoiceSettle:
            settleChoice(request,id);return;
        case Step::ChooseCommit: advanceChooseCommit(request, id); return;
        case Step::Select: advanceSelect(request, id); return;
        case Step::Commit: advanceCommit(request, id); return;
        }
    } catch (...) { if (self && serial_ == id && request_ == request) self->stop(request,id,false, failed_, true); }
}
bool AssistantWidgetInput::mayAct(const std::shared_ptr<Request>& request, std::uint64_t id, bool starts) {
    const QPointer<AssistantWidgetInput> self(this);
    const auto ours = [&] { return self && serial_ == id && request_ == request; };
    const auto gate = gate_(starts);
    if (!ours()) return false;
    if (gate == ShownGate::Over) {
        fail(request, id, ControlCause::Superseded, QT_TR_NOOP("Visible action ownership changed"), true);
        return false;
    }
    const bool broken = std::exchange(breaks_, clock_.changes()) != clock_.changes();
    if (gate == ShownGate::Go && !broken) return true;
    takeBack(request, id);
    if (!ours()) return false;
    if (broken) {
        shown_moves_ = tooltip_waits_ = choice_open_waits_ = 0;
        settling_.reset();
        // A dialog, or leaving the window, can close the open list: the click begins again at its control.
        if (choice_popup_ && (step_ == Step::SearchReveal || step_ == Step::ChoiceReveal) && !choicePopupOwned() && ours()) {
            unwatchChoicePopup();
            choice_popup_.clear(); choice_content_.clear(); choice_row_.clear(); search_header_.clear(); search_editor_.clear();
            step_ = Step::Move;
        }
        if (!ours()) return false;
    }
    timer_.start(gate == ShownGate::Go ? 0 : navigation_ms);
    return false;
}
void AssistantWidgetInput::takeBack(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    const auto ours = [&] { return self && serial_ == id && request_ == request; };
    if (step_ == Step::ChoiceSettle) return;  // the row is chosen: only its list has yet to close
    if (step_ == Step::ChoicePress || step_ == Step::ChoiceRelease) step_ = Step::ChoiceReveal;
    else if (step_ == Step::SearchPress || step_ == Step::SearchRelease || (step_ == Step::Select && request->kind == Kind::SearchChoice)) step_ = Step::SearchReveal;
    else if (step_ == Step::Press || (step_ == Step::Release && pressed_)) step_ = Step::Move;
    if (pressed_) {
        pressed_ = false;
        center_ = QPointF(-1, -1);
        cleanup_release_ = true;
        const auto cleaned = qScopeGuard([self] { if (self) self->cleanup_release_ = false; });
        (void)mouse(QEvent::MouseButtonRelease, request->kind == Kind::ContextMenu ? Qt::RightButton : Qt::LeftButton);
    }
    if (!ours() || !std::exchange(commit_prepared_, false)) return;
    armed_ = false;
    request->finishCommit();
    if (request->dropCommit) request->dropCommit();
}
bool AssistantWidgetInput::ownershipKept(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    const bool stillValid = self->current(id); if (!self) return false;
    if (!stillValid) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Superseded, QT_TR_NOOP("Visible action ownership changed"), true); return false; }
    return true;
}
void AssistantWidgetInput::advanceMove(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    // The control the pointer sets off from is no longer hovered, or its tooltip stays up while the pointer
    // is on its way to another one.
    endHover();
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!self || serial_ != id || request_ != request) return;
    shown_ = center_;
    popup_moved_focus_ = popupMovesFocus();
    emit pointerMoved(center_);
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!self) return;
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!ownershipKept(request, id)) return;
    step_ = Step::Press; pace(move_ms); return;
}
void AssistantWidgetInput::advancePress(const std::shared_ptr<Request>& request, std::uint64_t id, const QPointer<QQuickItem>& geometryTarget) {
    const QPointer<AssistantWidgetInput> self(this);
    // The target moved after the pointer was shown on it (a table above it filled, edi #143): the pointer moves
    // to where the target is now before the press, so what the user sees is what is pressed.
    if (request->kind != Kind::Scroll && request->kind != Kind::DismissMenu &&
        QLineF(shown_, center_).length() > 1.0) {
        // Still moving after ten tries: nothing is pressed rather than a point the pointer is not on.
        if (shown_moves_ >= 10) { if(self)self->fail(request,id,ControlCause::Superseded, QT_TR_NOOP("The target kept moving, so nothing was pressed"), false); return; }
        ++shown_moves_;
        shown_ = center_;
        emit pointerMoved(center_);
        // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
        if (!self || serial_ != id || request_ != request) return;
        pace(move_ms); return;
    }
    if (request->kind == Kind::FileLoadCue) { advancePressFileCue(request, id); return; }
    if (request->kind == Kind::DismissMenu) { advancePressDismissMenu(request, id); return; }
    if (request->kind == Kind::Scroll) { advancePressScroll(request, id); return; }
    if (!mouse(QEvent::MouseMove, Qt::NoButton)) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Delivery, QT_TR_NOOP("The target did not receive pointer movement"), false); return; }
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!self) return;
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!ownershipKept(request, id)) return;
    // A tooltip left by the previous step (shown below the control it belongs to, and still fading out) can lie
    // over the target and would take the press. A person's press comes later; this one waits for it to go.
    if (tooltip_waits_ < 20 && coveredByToolTip()) { ++tooltip_waits_; timer_.start(50); return; }
    if (waitForPopupFocus()) return;
    if (request->arm && !armed_) {
        armed_ = true;
        if (!request->arm()) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Superseded, QT_TR_NOOP("Visible action ownership changed"), true); return; }
        // cppcheck-suppress identicalConditionAfterEarlyExit ; what it turns on can delete this object
        if (!self || serial_ != id || request_ != request) return;
    }
    // The hover above can move the layout: press only where the named control still takes the hit.
    if (!ownsHit(*geometryTarget, request->kind == Kind::ContextMenu ? Qt::RightButton : Qt::LeftButton)) {
        if (waitToSettle()) return;
        if (self && serial_ == id && request_ == request)
            self->fail(request,id,ControlCause::Superseded, QT_TR_NOOP("The target moved or is covered, so nothing was pressed"), false);
        return;
    }
    press_point_ = center_;
    pressed_ = true; // Own a balancing release even if the press reenters retirement.
    if (!mouse(QEvent::MouseButtonPress, request->kind == Kind::ContextMenu ? Qt::RightButton : Qt::LeftButton, geometryTarget.data())) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Delivery, QT_TR_NOOP("The real control did not receive its press"), true); return; }
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!self || serial_ != id || request_ != request) return;
    // The click is shown only once the control has it.
    emit pointerPressed();
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!self || serial_ != id || request_ != request) return;
    step_ = Step::Release; pace(press_ms); return;
}
void AssistantWidgetInput::advancePressFileCue(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    // Shown by the movement alone: there is no device event, focus change or button handler, so no click.
    const bool stillValid = current(id);
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!self || serial_ != id || request_ != request) return;
    if (!stillValid) { if(self)self->fail(request,id,ControlCause::Superseded, QT_TR_NOOP("Visible file cue ownership changed"), false); return; }
    step_ = Step::Release; pace(press_ms); return;
}
void AssistantWidgetInput::advancePressDismissMenu(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    choice_popup_ = request->target->property("contextMenu").value<QObject*>();
    choice_content_ = choice_popup_ ? choice_popup_->property("contentItem").value<QQuickItem*>() : nullptr;
    if (!choice_popup_ || !choice_popup_->property("visible").toBool() || !choiceKeyboardOwned() || !watchChoicePopup()) { if(self)self->fail(request,id,ControlCause::Delivery, QT_TR_NOOP("The original parameter menu lost keyboard ownership"), false); return; }
    step_ = Step::ChooseCommit; timer_.start(0); return;
}
void AssistantWidgetInput::advancePressScroll(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    // Wheel movement changes only the actual existing viewport; it
    // never focuses/blurs an editor or synthesizes a button click.
    if (!scroll()) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Delivery, QT_TR_NOOP("The viewport did not receive its wheel input"), false); return; }
    if (self && serial_ == id && request_ == request) self->stop(request,id,true, {}, false);
    return;
}
void AssistantWidgetInput::advanceRelease(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    if (request->kind == Kind::FileLoadCue) { if(self)self->stop(request,id,true, {}, false); return; }
    if (request->kind != Kind::ParameterFilter && request->kind != Kind::StagedText && request->kind != Kind::Choose && request->kind != Kind::SearchChoice && request->kind != Kind::FormText) {
        commit_prepared_ = true; // Exact finish is owed even if preparation reenters/cancels.
        if (!request->prepareCommit()) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Commit, QT_TR_NOOP("The native input could not be prepared"), false); return; }
        // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
        if (!self || !mayAct(request, id, false) || !self) return;
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!ownershipKept(request, id)) return;
    }
    pressed_ = false;
    center_ = press_point_;  // the release goes where the press went
    if (!mouse(QEvent::MouseButtonRelease, request->kind == Kind::ContextMenu ? Qt::RightButton : Qt::LeftButton)) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Delivery, QT_TR_NOOP("The real control did not receive its release"), true); return; }
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!self || serial_ != id || request_ != request) return;
    if (request_->kind == Kind::Choose || request_->kind == Kind::SearchChoice) {
        step_ = Step::ChoiceOpenWait; timer_.start(0); return;
    }
    if (request_->kind != Kind::ParameterFilter && request_->kind != Kind::StagedText && request_->kind != Kind::Choose && request_->kind != Kind::SearchChoice && request_->kind != Kind::FormText) { if(self)self->stop(request,id,true, {}, false); return; }
    typed_ = 0;
    step_ = Step::Select;
    pace(click_relaxation_ms);
    return;
}
void AssistantWidgetInput::advanceChoiceOpenWait(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    // The popup a click opens may show a frame or two later (a list rebuilt for it, a closing tooltip): wait for
    // it, then open it directly as the combo box's own click does, before calling the click failed.
    choice_popup_ = request->target->property("popup").value<QObject*>();
    const bool open = choice_popup_ && choice_popup_->property("visible").toBool();
    if (!open && choice_popup_ && choice_open_waits_ < 20) {
        if (++choice_open_waits_ == 20) QMetaObject::invokeMethod(choice_popup_, "open");
        timer_.start(50); return;
    }
    choice_content_ = choice_popup_ ? choice_popup_->property("contentItem").value<QQuickItem*>() : nullptr;
    if (!choice_popup_ || !choice_popup_->property("visible").toBool() || !watchChoicePopup()) { if(self)self->fail(request,id,ControlCause::Commit, QT_TR_NOOP("The genuine ComboBox popup did not open with its original completion owner"), false); return; }
    step_ = request->kind == Kind::SearchChoice ? Step::SearchReveal : Step::ChoiceReveal;
    pace(click_relaxation_ms); return;
}
void AssistantWidgetInput::advanceSearchReveal(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    if(!revealSearchEditor()) {if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Unavailable,QT_TR_NOOP("The original popup search editor could not be revealed"),false);return;}
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if(!self || serial_!=id || request_!=request)return;
    const bool composing=search_editor_->property("inputMethodComposing").toBool();
    const bool manual=manualDraftPresent();
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if(!self || serial_!=id || request_!=request)return;
    if(composing || manual) {
        self->fail(request,id,ControlCause::ManualInput,QT_TR_NOOP("Finish the current manual input before focusing the original popup search"),false);return;
    }
    if(window_->activeFocusItem()==search_editor_ && choiceKeyboardOwned()) {step_=Step::Select;timer_.start(0);return;}
    // An open popup may legitimately own focus at its scope item. Focus
    // this exact visible original editor by its ordinary physical click,
    // not forceActiveFocus or an assumption about onOpened timing.
    popup_moved_focus_ = popupMovesFocus();
    emit pointerMoved(center_);
    if(self && serial_==id && request_==request){step_=Step::SearchPress;pace(move_ms);}return;
}
void AssistantWidgetInput::advanceSearchPress(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    if(!searchEditorOwned()){
        if(self && serial_==id && request_==request && choicePopupOwned() && waitToSettle()){step_=Step::SearchReveal;return;}
        if(self && serial_==id && request_==request)
            self->fail(request,id,ControlCause::Unavailable,QT_TR_NOOP("The original popup search editor changed before pointer movement"),false);
        return;
    }
    const bool manual=manualDraftPresent();
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if(!self || serial_!=id || request_!=request)return;
    if(manual){self->fail(request,id,ControlCause::ManualInput,QT_TR_NOOP("Finish the current manual input before focusing the original popup search"),false);return;}
    if(!mouse(QEvent::MouseMove,Qt::NoButton)) {if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Delivery,QT_TR_NOOP("The original popup search editor did not receive pointer movement"),false);return;}
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if(!self || serial_!=id || request_!=request)return;
    if(!current(id) || !searchEditorOwned()){if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Superseded,QT_TR_NOOP("The original popup search editor changed before its press"),false);return;}
    if(waitForPopupFocus())return;
    if(!ownsHit(*search_editor_,Qt::LeftButton)){
        if(waitToSettle()){step_=Step::SearchReveal;return;}
        if(self && serial_==id && request_==request)
            self->fail(request,id,ControlCause::Superseded,QT_TR_NOOP("The popup search editor moved or is covered, so nothing was pressed"),false);
        return;
    }
    press_point_=center_;
    pressed_=true;
    if(!mouse(QEvent::MouseButtonPress,Qt::LeftButton,search_editor_.data())){if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Delivery,QT_TR_NOOP("The original popup search editor did not receive its press"),false);return;}
    if(!self || serial_!=id || request_!=request)return;
    emit pointerPressed();
    if(self && serial_==id && request_==request){step_=Step::SearchRelease;pace(press_ms);}return;
}
void AssistantWidgetInput::advanceSearchRelease(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    pressed_=false;
    center_=press_point_;
    if(!mouse(QEvent::MouseButtonRelease,Qt::LeftButton)){if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Delivery,QT_TR_NOOP("The original popup search editor did not receive its release"),false);return;}
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if(!self || serial_!=id || request_!=request)return;
    if(!searchEditorOwned() || window_->activeFocusItem()!=search_editor_ || !choiceKeyboardOwned()) {if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Delivery,QT_TR_NOOP("The original popup search editor did not receive keyboard focus"),false);return;}
    step_=Step::Select;timer_.start(0);return;
}
void AssistantWidgetInput::advanceChoiceReveal(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    if(!revealChoice()) {
        if(self && serial_==id && request_==request && choicePopupOwned() && waitToSettle())return;
        if(self && serial_==id && request_==request)
            self->fail(request,id,ControlCause::Unavailable,QT_TR_NOOP("The exact offered popup row could not be revealed"),false);
        return;
    }
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if(!self || serial_!=id || request_!=request)return;
    shown_=center_;
    popup_moved_focus_ = popupMovesFocus();
    emit pointerMoved(center_);
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if(!self || serial_!=id || request_!=request)return;
    step_=Step::ChoicePress;pace(move_ms);return;
}
void AssistantWidgetInput::advanceChoicePress(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    // The row moved after the pointer was shown on it: the pointer follows before the press.
    if(QLineF(shown_,center_).length()>1.0 && waitToSettle()){step_=Step::ChoiceReveal;return;}
    if(QLineF(shown_,center_).length()>1.0){self->fail(request,id,ControlCause::Superseded,QT_TR_NOOP("The offered row kept moving, so nothing was pressed"),false);return;}
    if(!choiceRowOwned() || !mouse(QEvent::MouseMove,Qt::NoButton)) {if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Delivery,QT_TR_NOOP("The offered popup row did not receive pointer movement"),false);return;}
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if(!self || serial_!=id || request_!=request)return;
    if(!current(id) || !choiceRowOwned()){if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Superseded,QT_TR_NOOP("The original offered row changed before its press"),false);return;}
    if(waitForPopupFocus())return;
    if(!ownsHit(*choice_row_,Qt::LeftButton)){
        if(waitToSettle()){step_=Step::ChoiceReveal;return;}
        if(self && serial_==id && request_==request)
            self->fail(request,id,ControlCause::Superseded,QT_TR_NOOP("The offered row moved or is covered, so nothing was pressed"),false);
        return;
    }
    press_point_=center_;
    pressed_=true;
    if(!mouse(QEvent::MouseButtonPress,Qt::LeftButton,choice_row_.data())) {if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Delivery,QT_TR_NOOP("The original popup choice did not receive its press"),false);return;}
    if(!self || serial_!=id || request_!=request)return;
    emit pointerPressed();
    if(self && serial_==id && request_==request){step_=Step::ChoiceRelease;pace(press_ms);}return;
}
void AssistantWidgetInput::advanceChoiceRelease(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    commit_prepared_=true;
    if(!request->prepareCommit()) {if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Commit,QT_TR_NOOP("The original popup choice could not admit its ordinary commit"),false);return;}
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if(!self || serial_!=id || request_!=request || !mayAct(request,id,false) || !self)return;
    if(!current(id) || !choiceRowOwned()) {if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Superseded,QT_TR_NOOP("The prepared original popup choice changed"),false);return;}
    pressed_=false;
    {
        choice_releasing_=true;
        const auto release=qScopeGuard([self]{if(self)self->choice_releasing_=false;});
        center_=press_point_;
        if(!mouse(QEvent::MouseButtonRelease,Qt::LeftButton)) {if(self && serial_==id && request_==request)self->fail(request,id,ControlCause::Delivery,QT_TR_NOOP("The original popup choice did not receive its release"),false);return;}
    }
    if(self && serial_==id && request_==request)settleChoice(request,id);
    return;
}
void AssistantWidgetInput::advanceChooseCommit(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    commit_prepared_ = true;
    if (!request->prepareCommit()) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Commit, QT_TR_NOOP("The original ComboBox choice was retired"), false); return; }
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!self || serial_ != id || request_ != request || !mayAct(request, id, false) || !self) return;
    { const bool owned=current(id);
    if (!owned || !key(request->kind == Kind::DismissMenu ? Qt::Key_Escape : Qt::Key_Return)) { if (self && serial_ == id && request_ == request) self->fail(request,id,owned ? ControlCause::Delivery : ControlCause::Superseded, QT_TR_NOOP("The actual menu key could not be delivered"), false); return; } }
    if (self && serial_ == id && request_ == request)settleChoice(request,id);
    return;
}
void AssistantWidgetInput::advanceSelect(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    if (request->kind == Kind::StagedText) {
        if (!QMetaObject::invokeMethod(request->target, "beginAssistantEdit", Qt::DirectConnection)) { if(self)self->fail(request,id,ControlCause::Commit, QT_TR_NOOP("The original staged draft has no safe owner"), false); return; }
        // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
        if (!self || serial_ != id || request_ != request) return;
        if (!request->target || !request->target->property("assistantEditing").toBool()) { if(self)self->fail(request,id,ControlCause::Commit, QT_TR_NOOP("The original staged draft was not admitted"), false); return; }
        draft_ = true;
    }
    // Only genuine form/filter/staged drafts are edited here. Scientific
    // declarations use the adapter's original ordinary model methods.
    // Search stays on the actual popup editor; the offered result is
    // revealed and clicked below without a second acceptance handler.
    const QPointer<QQuickItem> editor(request->kind == Kind::SearchChoice ? search_editor_.data() : request->target.data());
    if (!editor || (!editor->inherits("QQuickTextInput") && !editor->inherits("QQuickTextEdit")) ||
        !choiceKeyboardOwned() || (request->kind==Kind::SearchChoice && window_->activeFocusItem()!=editor) || editor->property("inputMethodComposing").toBool()) { if(self)self->fail(request,id,ControlCause::Delivery, QT_TR_NOOP("The original draft lost keyboard ownership"), true); return; }
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!self || serial_ != id || request_ != request || !editor) return;
    const auto old = injecting_; injecting_ = true;
    {
        const auto release = qScopeGuard([self,old] { if (self) self->injecting_ = old; });
        // A form field is typed into as a user types (owner record 2026-10-16): its text selected,
        // then each character a real key event. For at most a frame at a time: the window stays
        // alive while a long text is typed, and the limits of a shown step hold.
        if (request->kind == Kind::FormText &&
            (typed_ > 0 || editor->property("text").toString() != request->value)) {
            if (typed_ > 0 && editor->property("length").toInt() != typed_length_) {
                fail(request, id, ControlCause::Superseded,
                     QT_TR_NOOP("The original draft owner or text changed"), true);
                return;
            }
            QElapsedTimer frame;
            frame.start();
            bool typed = typed_ > 0 || key(Qt::Key_A, Qt::ControlModifier);
            if (typed && request->value.isEmpty()) typed = key(Qt::Key_Backspace);
            while (typed && typed_ < request->value.size() && frame.elapsed() < typing_ms)
                typed = key(0, Qt::NoModifier, QString(request->value.at(typed_++)));
            if (typed && typed_ < request->value.size()) {
                typed_length_ = editor->property("length").toInt();
                emit inputProgress();
                if (self && serial_ == id && request_ == request) timer_.start(0);
                return;
            }
            if (!typed) {
                if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Delivery, QT_TR_NOOP("The original form field did not receive its typing"), true);
                return;
            }
        }
        if (request->kind == Kind::SearchChoice) search_written_ = request->value;
        if (editor->property("text").toString() != request->value && !editor->setProperty("text", request->value)) {
            if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Commit, QT_TR_NOOP("The original draft refused its text"), true);
            return;
        }
    }
    if (!self || serial_ != id || request_ != request) return;
    const bool stillValid = current(id);
    if (!self || serial_ != id || request_ != request) return;
    if (!stillValid || !editor || !choiceKeyboardOwned() ||
        (request->kind == Kind::SearchChoice && window_->activeFocusItem() != editor) ||
        editor->property("text").toString() != request->value) {
        if(self)self->fail(request,id,ControlCause::Superseded, QT_TR_NOOP("The original draft owner or text changed"), true);
        return;
    }
    emit inputProgress();
    if (!self || serial_ != id || request_ != request) return;
    step_ = request->kind==Kind::SearchChoice?Step::ChoiceReveal:Step::Commit; timer_.start(0); return;
}
void AssistantWidgetInput::advanceCommit(const std::shared_ptr<Request>& request, std::uint64_t id) {
    const QPointer<AssistantWidgetInput> self(this);
    commit_prepared_ = true;
    if (!request->prepareCommit()) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Commit, QT_TR_NOOP("The recorded native input could not be prepared"), true); return; }
    if (!self || !mayAct(request, id, false) || !self) return;
    // cppcheck-suppress identicalConditionAfterEarlyExit ; a signal or event above can delete this object
    if (!ownershipKept(request, id)) return;
    if ((request->kind == Kind::StagedText) && !QMetaObject::invokeMethod(request->target, "allowAssistantCommit", Qt::DirectConnection)) { if(self)self->fail(request,id,ControlCause::Commit, QT_TR_NOOP("The numeric control could not admit its final key"), true); return; }
    if (!self || serial_ != id || request_ != request) return;
    // Staged/form drafts have no scientific blur/Return commit. Their
    // original Apply/Create/Save action remains the sole final commit.
    if (request->kind != Kind::StagedText && request->kind != Kind::FormText && !key(Qt::Key_Return)) { if (self && serial_ == id && request_ == request) self->fail(request,id,ControlCause::Delivery, QT_TR_NOOP("The numeric input commit was not confirmed"), true); return; }
    if (self && serial_ == id && request_ == request) {
        draft_ = false;
        const bool selected = request->kind != Kind::SearchChoice || (request->target && request->target->property("currentIndex").toInt() == request->option);
        if(self)self->stop(request,id,selected, {}, false, selected ? ControlCause::None : ControlCause::Commit);
    }
    return;
}
void AssistantWidgetInput::restoreDraft() noexcept {
    if (!draft_ || !request_ || !request_->target) return;
    const QPointer<AssistantWidgetInput> self(this);
    const auto request = request_;
    try {
        if (!request->restoreCurrent || !request->restoreCurrent() || !self || request_ != request || !request->target) return;
        // Real ParameterField/ParameterCell own this view-only cancel door. It
        // restores the CURRENT committed binding, without a scientific write,
        // stale-number rollback or partial text left for editingFinished.
        QMetaObject::invokeMethod(request->target, "cancelAssistantEdit", Qt::DirectConnection);
        if (self && request_ == request) draft_ = false;
    } catch (...) {}
}
void AssistantWidgetInput::fail(const std::shared_ptr<Request>& expected, std::uint64_t expectedId,
                                ControlCause cause, const char* diagnostic, bool restore) {
    // Translation is a virtual callback boundary. Capture the original before it.
    const QPointer<AssistantWidgetInput> self(this);
    const auto original=expected;  // NOLINT(performance-unnecessary-copy-initialization): owns the original across reentry
    if(!original || request_!=original || serial_!=expectedId)return;
    if(original->failure==ControlCause::None)original->failure=cause;
    const auto translated=tr(diagnostic);
    if(!self || self->request_!=original || self->serial_!=expectedId)return;
    self->stop(original,expectedId,false,translated,restore,cause);
}
// The release that a held press still owes. It can delete this object: only `self` tells.
void AssistantWidgetInput::releaseHeldButton(const QPointer<AssistantWidgetInput>& self, Kind kind, bool& delivered) noexcept {
    // Retire first; balancing release must not replay an old delayed press.
    pressed_ = false;
    center_ = QPointF(-1, -1);
    cleanup_release_ = true;
    const auto release_cleanup = qScopeGuard([self] { if (self) self->cleanup_release_ = false; });
    try { (void)mouse(QEvent::MouseButtonRelease, kind == Kind::ContextMenu ? Qt::RightButton : Qt::LeftButton); }
    catch (...) {
        delivered = false;
        if (self && mouse_owner_) mouse_owner_->deferHeldCleanup(mouse_stamp_);
    } // Still owe draft/editor/completion cleanup.
}
// Each signal can delete this object or start another request.
void AssistantWidgetInput::announceEnd(const QPointer<AssistantWidgetInput>& self, std::uint64_t id, bool& delivered) noexcept {
    if (serial_ == id && !request_) {
        try { emit pointerHidden(); } catch (...) { delivered = false; }
        if (!self) return;
        if (serial_ == id && !request_) try { emit activeChanged(false); } catch (...) { delivered = false; }
    }
}
void AssistantWidgetInput::stop(const std::shared_ptr<Request>& expected, std::uint64_t expectedId,
                                bool delivered, const QString& diagnostic, bool restore, ControlCause cause) noexcept {
    const QPointer<AssistantWidgetInput> self(this);
    if(!expected || request_!=expected || serial_!=expectedId)return;
    const auto id = expectedId;
    const auto original = expected;  // NOLINT(performance-unnecessary-copy-initialization): owns the original across reentry
    const auto settled_diagnostic = diagnostic;  // NOLINT(performance-unnecessary-copy-initialization): owns the original fallback across completion reentry
    if(!delivered){
        if(original->failure==ControlCause::None)original->failure=cause;
        cause=original->failure;
    }else cause=ControlCause::None;
    try { timer_.stop(); } catch (...) { delivered = false; }
    if (mouse_owner_) mouse_owner_->retire(*this, mouse_stamp_);
    if (pressed_ || (mouse_owner_ && mouse_owner_->heldBy(*this, mouse_stamp_))) {
        releaseHeldButton(self, original->kind, delivered);
    }
    if (!self || request_ != original || serial_ != id) return;
    if (restore) restoreDraft();
    if (!self || request_ != original || serial_ != id) return;
    unwatchChoicePopup();
    request_.reset();
    const bool prepared = commit_prepared_; commit_prepared_ = false; draft_ = false; original_text_.clear(); choice_popup_.clear(); choice_content_.clear(); choice_row_.clear(); search_header_.clear(); search_editor_.clear(); choice_text_.clear();
    if (prepared) try { original->finishCommit(); } catch (...) { delivered = false; }
    if (!self) return;
    announceEnd(self, id, delivered);
    if (!self) return;
    // Never alter a replacement's UI. The old completion still carries only
    // its original native record; its adapter must independently fence that ID.
    try { original->completed(delivered, settled_diagnostic, cause); } catch (...) {}
}
void AssistantWidgetInput::leave() noexcept {
    if (!request_) endHover();
}
void AssistantWidgetInput::endHover() noexcept {
    if (!pointer_inside_ || !window_) return;
    pointer_inside_ = false;
    try {
        QEvent left(QEvent::Leave);
        QCoreApplication::sendEvent(window_, &left);
    } catch (...) {}
}
void AssistantWidgetInput::cancel() {
    const QPointer<AssistantWidgetInput> self(this);
    const auto original=request_;
    const auto id=serial_;
    if(self)self->stop(original,id,false,interrupted_,true,ControlCause::Superseded);
}
bool AssistantWidgetInput::eventFilter(QObject* watched, QEvent* event) {
    // The retained application filter separately consumes stale own events, even
    // when this helper is inactive/replaced. Genuine devices remain manual.
    if (ownMouseEvent(event)) return rejectOwnEvent(watched, event);
    // The user's own pointer moved: what is hovered is its.
    if (watched == window_ && event->type() == QEvent::MouseMove) pointer_inside_ = false;
    // The owning VM classifies genuine project input at its actual receiver.
    // This helper must not convert ordinary hover/chat/navigation or Cmd-Tab
    // into a second blanket cancellation path.
    // A close is only asked for here: the user can still answer Cancel. A window that does close is hidden.
    if (watched == window_ && request_ && !injecting_ && event->type() == QEvent::Hide) {
        const QPointer<QObject> original_target(watched);
        cancel();
        return !original_target;
    }
    return false;
}
}
