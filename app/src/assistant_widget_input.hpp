// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <QObject>
#include "assistant_action_refusal.hpp"
#include "shown_clock.hpp"
#include <QEvent>
#include <QEventPoint>
#include <QList>
#include <memory>
#include <QPointer>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QString>
#include <functional>
#include <optional>
#include <cstdint>

namespace edi_app {

/// The centre of a text field's editable box, in the field's coordinates.
bool editableBoxCenter(const QQuickItem& item, QPointF& center);
/// How fast a shown action plays: 1 is the designed pace. The assistant matrix alone sets
/// EDI_TEST_ASSISTANT_ACTION_PACE (above 0, up to 1) to play the same moves and clicks faster.
double assistant_action_pace();
// App-private real input sequencer. No Q_INVOKABLE, script commands, model
// setters or provider-selected QObject targets. The native adapter supplies an
// already validated exact current widget and original-call ownership checks.
class AssistantWidgetInput final : public QObject {
    Q_OBJECT
 public:
    enum class Kind { Value, Text, Free, Fit, Navigate, ParameterFilter, StagedText, Scroll, Choose, SearchChoice, ContextMenu, DismissMenu, FileLoadCue, FormText };
    struct Request {
        Kind kind{};
        QPointer<QQuickItem> target;
        int scrollDirection = 0; // One ordinary wheel detent (+1/-1), only at the sidebar gutter.
        int scrollAngle = 120; // That detent's angle; less where a full turn would go too far.
        bool visualOnlyDisabledTarget = false;
        bool opening = false; // In a menu just opened: the press waits until the menu shows it.
        int option = -1; // Actual finite ComboBox option.
        QString value; // Actual numeric spelling, declaration text or popup search; never executable input.
        std::function<bool()> current;
        std::function<bool()> restoreCurrent; // Same exact widget/owner; independent of retired mutation authority.
        // Set for a control that is off until its own press: called right before it, it turns the control on.
        std::function<bool()> arm;
        // These narrowly wrap the genuine final input event. The adapter must
        // own recorded edit/real FitReport delivery before this returns true.
        std::function<bool()> prepareCommit;
        std::function<void()> finishCommit;
        // Set where finishCommit alone does not undo prepareCommit: called after it when a prepared click is taken back.
        std::function<void()> dropCommit;
        std::function<void(bool delivered, const QString& diagnostic, ControlCause cause)> completed;
        ControlCause failure = ControlCause::None;
    };
    // Fixed original-identity guards and QString owners used by fail/stop.
    static constexpr quint64 failurePreparationBytes() noexcept {
        return 2*(sizeof(QPointer<AssistantWidgetInput>)+sizeof(std::shared_ptr<Request>)+2*sizeof(std::uint64_t))+2*sizeof(QString);
    }
    /// `gate` is asked before each act, with whether the act is a new press; `clock` is what the limits count on.
    /// Without them the input keeps a clock of its own and waits for the user's dialogs alone.
    using Gate = std::function<ShownGate(bool starts)>;
    explicit AssistantWidgetInput(QQuickWindow& window, ShownClock* clock = nullptr, Gate gate = {}, QObject* parent = nullptr);
    ~AssistantWidgetInput() override;
    std::uint64_t start(Request request); // Not exposed to QML/provider tools.
    void cancel();
    void leave() noexcept; // The shown pointer leaves the window, so nothing under it stays hovered.

    bool injecting() const noexcept { return injecting_; }
    /// Whether a dialog the user has to close first is open: one that the shown input did not open and the shown
    /// control is not part of, or a file chooser.
    bool dialogToClose() const { return !dialogsToClose().isEmpty(); }
    QList<QObject*> dialogsToClose() const;
    /// Whether `item` is a button that is on only for the click now being shown on it: Fit, or Undo.
    bool clicksButton(const QQuickItem* item) const noexcept;
    // Genuine input at this exact paced control/popup supersedes only its operation.
    bool conflictsWith(const QQuickItem* item) const noexcept;
    // Exact private mouse device, including Qt clones; not a synthetic-event heuristic.
    bool ownMouseEvent(const QEvent* event) const noexcept;
    // Recognition is not admission: every window/item delivery rechecks the
    // retained original device/window/sequence/stamp, including direct clones.
    bool rejectOwnEvent(QObject* receiver, QEvent* event) const noexcept;
    // Actual QML handler pre-action boundary, also after helper destruction.
    // nullopt means genuine other-device input; true consumes stale own input.
    static std::optional<bool> rejectOwnedPoint(QObject* receiver, const QEventPoint& point) noexcept;
    bool active() const noexcept { return static_cast<bool>(request_); }
    std::uint64_t serial() const noexcept { return serial_; }  // of the last request
    bool usableTarget(QQuickItem& item, bool visualOnlySave = false) const; // Same actual window/clip check used immediately before input.
    bool visibleTarget(QQuickItem& item) const;  // The same for a control that may be off still.
    // The user pressed or typed in the open list of this search, or its text is no longer the one written there for it.
    bool choiceTakenByUser() const;
    void noteUserInput(const QQuickItem* item) noexcept;
    bool manualDraftPresent() const; // App-private current-focus preflight, never a provider selector.
 signals:
    void holdChanged();  // a dialog opened or closed, or a text was begun or left: dialogToClose, manualDraftPresent
    void activeChanged(bool active);
    void inputProgress(); // One actual complete draft replacement; no text/payload.
    void pointerShown();
    void pointerMoved(const QPointF& position);
    void pointerPressed();
    void pointerHidden();
 protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
 private:
    struct MouseOwnership;
    enum class Step { Move, Press, Release, ChoiceOpenWait, SearchReveal, SearchPress, SearchRelease, Select, Commit, ChoiceReveal, ChoicePress, ChoiceRelease, ChoiceSettle, ChooseCommit };
    void endHover() noexcept;
    void advance() noexcept;
    void announceStart(const std::shared_ptr<Request>& original, std::uint64_t id);
    bool readChoiceText(Request& request, std::uint64_t originalSerial, QString& optionText);
    static void checkRequestText(const Request& request);
    bool ownershipKept(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceMove(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advancePress(const std::shared_ptr<Request>& request, std::uint64_t id, const QPointer<QQuickItem>& geometryTarget);
    void advancePressFileCue(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advancePressDismissMenu(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advancePressScroll(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceRelease(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceChoiceOpenWait(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceSearchReveal(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceSearchPress(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceSearchRelease(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceChoiceReveal(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceChoicePress(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceChoiceRelease(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceChooseCommit(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceSelect(const std::shared_ptr<Request>& request, std::uint64_t id);
    void advanceCommit(const std::shared_ptr<Request>& request, std::uint64_t id);
    void settleChoice(const std::shared_ptr<Request>&,std::uint64_t);
    bool watchChoicePopup();
    void unwatchChoicePopup() noexcept;
 private slots:
    void choiceAboutToHide();
    void choiceClosed();
    void choiceReopened();
    void ownDialogClosed();
    void lookForHold();
    void watchDraft();
 private:
    void watchDialogs();
    /// The one gate before each act of a request, and again once its commit is prepared. False: not now. A break since
    /// the last look, one that is over too, takes the press back and the act begins again with its tries.
    bool mayAct(const std::shared_ptr<Request>& request, std::uint64_t id, bool starts);
    /// Goes back to the pointer's way to its target. A press loses its control without a click, and a prepared commit is
    /// dropped.
    void takeBack(const std::shared_ptr<Request>& request, std::uint64_t id);
    QList<QObject*> openDialogs() const;
    QList<const QObject*> own_dialogs_;  // open now, opened by a press of this input
    void pace(int milliseconds);

    bool current(std::uint64_t id) const;
    bool visibleCenter(QQuickItem& item, QPointF& center, bool scrollGutter = false, bool allowDisabledTarget = false) const;
    // A press names the item that must receive it; anything else that took it loses its grab again.
    bool mouse(QEvent::Type type, Qt::MouseButton button, QQuickItem* receiver = nullptr);
    bool scroll();
    bool keyMayDropFocus(int code, Kind kind) const;
    bool key(int code, Qt::KeyboardModifiers modifiers = Qt::NoModifier, const QString& text = {});
    void fail(const std::shared_ptr<Request>& expected, std::uint64_t expectedId, ControlCause cause, const char* diagnostic, bool restoreDraft);
    void releaseHeldButton(const QPointer<AssistantWidgetInput>& self, Kind kind, bool& delivered) noexcept;
    void announceEnd(const QPointer<AssistantWidgetInput>& self, std::uint64_t id, bool& delivered) noexcept;
    void stop(const std::shared_ptr<Request>& expected, std::uint64_t expectedId, bool delivered, const QString& diagnostic,
              bool restoreDraft, ControlCause cause = ControlCause::None) noexcept;
    void restoreDraft() noexcept;
    QPointer<QQuickWindow> window_;
    QPointer<MouseOwnership> mouse_owner_; // Application-owned: rejects old replays across helper/window teardown.
    quint64 mouse_stamp_ = 0;
    QTimer timer_;

    std::shared_ptr<Request> request_;
    std::uint64_t serial_ = 0;
    Step step_ = Step::Move;
    int tooltip_waits_ = 0;
    ShownClock own_clock_;
    ShownClock& clock_;
    Gate gate_;
    QMetaObject::Connection draft_watch_;  // the focused editor's own notice of an unfinished text
    std::optional<qint64> settling_;  // when a press first had to wait for its target
    bool popup_moved_focus_ = false;  // popupMovesFocus() at the last look
    quint64 breaks_ = 0;  // clock_.changes() at the last look: what was pressed or tried before another one is void
    // Frames waited for a ComboBox popup to open after its release, before it is opened directly.
    int choice_open_waits_ = 0;
    QString original_text_;
    qsizetype typed_ = 0;   // characters of a form field's text typed so far
    int typed_length_ = 0;  // how long the field's text was then
    QPointer<QObject> choice_popup_;
    QPointer<QQuickItem> choice_content_, choice_row_, search_header_, search_editor_;
    QString choice_text_, search_written_;  // the search text the assistant wrote into the open list, empty until then
    QMetaObject::Connection choice_hiding_,choice_closed_connection_,choice_reopening_,choice_destroyed_;
    std::uint64_t choice_observation_=0;
    bool choice_closing_=false,choice_closed_=false,choice_taken_=false;
    bool choicePopupOwned() const;
    bool coveredByToolTip() const;
    /// Waits a little for a target that is still moving or covered; false once it has waited long enough.
    bool waitToSettle();
    /// Whether a press at center_ now reaches `owner`: the target has not moved since the pointer was shown on it, and
    /// the topmost item under that point is `owner` or inside it (not a sibling, popup or overlay above it).
    bool ownsHit(QQuickItem& owner, Qt::MouseButton button) const;
    bool choiceRowOwned() const;
    bool revealChoice();
    bool revealSearchEditor();
    bool searchEditorOwned() const;
    bool popupMovesFocus() const;
    bool waitForPopupFocus();
    bool choiceKeyboardOwned() const;
    const QString failed_ = QStringLiteral("The visible action could not be completed; inspect the current project");
    const QString interrupted_ = QStringLiteral("Visible action interrupted");
    QPointF center_;
    QPointF shown_;      // where the visible pointer was last moved
    int shown_moves_ = 0;  // pointer moves repeated because the target moved before its press
    QPointF press_point_;  // where the press went, so its release goes to the same place
    bool cleanup_release_ = false;
    bool pointer_inside_ = false;  // the last pointer movement in the window was this helper's
    bool injecting_ = false, draft_ = false, commit_prepared_ = false, armed_ = false, pressed_ = false, choice_releasing_ = false;
};
}
