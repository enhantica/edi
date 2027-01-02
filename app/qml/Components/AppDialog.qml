// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T

import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Style as EaStyle

import edi.app

// The base's Dialog, centred on whole pixels (edi ADR-0017 §14). The base centres with a half, so a dialog of
// odd height sat on a half pixel and each platform drew its edges and its table's lines differently (edi PR
// 97: the three-row Messages dialog, 239 high, at y 264.5). Every dialog of edi's is one of these.
EaElements.Dialog {
    id: dialog

    // Enter presses the dialog's OK, as a standard dialog's default button. Opted into by dialogs with no text field
    // of their own, where Enter has nothing else to do.
    property bool enterAccepts: false
    // A modeless tool can designate its empty interior as available for a tutorial card.
    property bool tutorialAllowsEmptyArea: false

    // Keep a modal dialog's contents above any running tutorial card, and every dialog above those already open: what
    // a dialog asks next, modal or not, would else open behind it (edi ADR-0017 §14).
    property real openLevel: 0
    z: Math.max(modal ? 2000 : 0, openLevel)
    onAboutToShow: {
        closing = false;
        openLevel = AppState.dialogOpening(dialog);
    }
    // From the moment it closes until it is gone: its controls shrink with it, and nothing should follow them.
    property bool closing: false
    onAboutToHide: closing = true
    onClosed: closing = false
    Connections {
        target: dialog.parent?.Window.window ?? null
        enabled: dialog.closing
        function onActiveFocusItemChanged(): void {
            PopupRetirement.followFocus(dialog);
        }
    }
    // Its buttons have done their work once it closes: a second quick press on OK would do it again.
    readonly property Item closingCover: MouseArea {
        // Only meanwhile: with an item that fills it, Qt gives an opening window no press on what its height does not
        // cover yet, and takes it for one outside.
        parent: dialog.closing ? dialog.background?.parent ?? null : null
        anchors.fill: parent
        z: 1e6
        visible: dialog.closing
        acceptedButtons: Qt.AllButtons
    }
    Shortcut {
        sequences: ["Return", "Enter", "Space"]
        enabled: dialog.closing && dialog.activeFocus
    }
    // Modal without the base's veil: the window behind stays as it is (the owner, 2026-12-08).
    T.Overlay.modal: Item {}

    // During a tutorial a press outside, such as the status bar's Next, keeps every dialog open: the tutorial's next
    // step may be inside it. Escape still closes it.
    closePolicy: AppState.tutorialRunning ? Popup.CloseOnEscape : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0

    // Keep ownership discoverable without adding a child to the dialog's measured content.
    readonly property Item tutorialOwnerMarker: Item {
        parent: dialog.background
        objectName: "tutorial.dialogOwner"
        visible: false
        readonly property QtObject owner: dialog
    }

    Shortcut {
        sequences: ["Return", "Enter"]
        enabled: dialog.enterAccepts && dialog.opened
        onActivated: dialog.accept()
    }
}
