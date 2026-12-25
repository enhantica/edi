// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Elements as EaElements

import edi.app

// Asked before an edit Undo cannot take back (edi ADR-0149): what it removes; `answer` gets the choice. Made when it is
// asked, gone once closed.
AppDialog {
    id: dialog

    property var answer: null
    property string consequence: ""

    // In a tutorial the status bar's Next stays in reach, as beside the web address window: Next presses this OK.
    modal: !AppState.tutorialRunning
    standardButtons: Dialog.Ok | Dialog.Cancel
    contentWidth: AppSizes.messagesDialogContentWidth
    contentHeight: message.implicitHeight
    onClosed: destroy()
    onAboutToShow: {
        // A lesson's card points at it: "datasets.replaceData.ok" of the question "datasets.replaceData".
        const ok = dialog.standardButton(Dialog.Ok);
        if (ok && dialog.objectName !== "")
            ok.objectName = dialog.objectName + ".ok";
    }
    onAccepted: if (dialog.answer)
        dialog.answer(true)
    onRejected: if (dialog.answer)
        dialog.answer(false)

    EaElements.Label {
        id: message
        width: dialog.contentWidth
        wrapMode: Text.Wrap
        text: qsTr("%1 This cannot be undone.").arg(dialog.consequence)
    }
}
