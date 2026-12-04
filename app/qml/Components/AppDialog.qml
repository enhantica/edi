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
    property real tutorialX: NaN
    property bool tutorialFooterAtEdge: false
    // A full-width form or a row that can align to the left when its leading control is targeted.
    property Item tutorialLeadingContent: null
    property bool tutorialLeadingContentAtEdge: false
    // A summary value can be brought closer to the trailing edge before the card is placed again.
    property bool tutorialTrailingContentAtEdge: false
    // A modeless tool can designate its empty interior as available for a tutorial card.
    property bool tutorialAllowsEmptyArea: false

    // Keep a modal dialog's contents above any running tutorial card.
    z: modal ? 2000 : 0

    // During a tutorial a press outside, such as the status bar's Next, keeps every dialog open: the tutorial's next
    // step may be inside it. Escape still closes it.
    closePolicy: AppState.tutorialRunning ? Popup.CloseOnEscape : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    x: Number.isFinite(tutorialX) ? tutorialX : parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0

    // Keep ownership discoverable without adding a child to the dialog's measured content.
    readonly property Item tutorialOwnerMarker: Item {
        parent: dialog.background
        objectName: "tutorial.dialogOwner"
        visible: false
        readonly property QtObject owner: dialog
    }

    // A fixed tutorial arrow can reach a footer button from outside the dialog when the footer has less inset.
    function makeTutorialFooterSpace(item) {
        if (tutorialFooterAtEdge || !(item instanceof T.AbstractButton) || !(footer instanceof T.DialogButtonBox))
            return false;
        for (let ancestor = item.parent; ancestor; ancestor = ancestor.parent) {
            if (ancestor === footer) {
                tutorialFooterAtEdge = true;
                return true;
            }
        }
        return false;
    }

    Binding {
        target: dialog.footer as T.DialogButtonBox
        property: "rightPadding"
        value: EaStyle.Sizes.fontPixelSize / 2
        when: dialog.tutorialFooterAtEdge && target !== null
    }

    function makeTutorialLeadingSpace(item: Item): bool {
        const content = dialog.tutorialLeadingContent;
        if (dialog.tutorialLeadingContentAtEdge || !content || !item)
            return false;
        // Moving the row only helps controls already aligned to its leading edge.
        if (Math.abs(ItemLocator.sceneRect(content).x - ItemLocator.sceneRect(item).x) > 1)
            return false;
        for (let ancestor = item.parent; ancestor; ancestor = ancestor.parent) {
            if (ancestor === content) {
                dialog.tutorialLeadingContentAtEdge = true;
                return true;
            }
        }
        return false;
    }

    Binding on leftPadding {
        value: EaStyle.Sizes.fontPixelSize / 2
        when: dialog.tutorialLeadingContentAtEdge
    }

    Shortcut {
        sequences: ["Return", "Enter"]
        enabled: dialog.enterAccepts && dialog.opened
        onActivated: dialog.accept()
    }
}
