// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Elements as EaElements

import edi.app

// Asked before an edit Undo cannot take back (edi ADR-0147): what it removes; `answer` gets the choice. Made when it is
// asked, gone once closed.
AppDialog {
    id: dialog

    property var answer: null
    property string consequence: ""

    modal: true
    standardButtons: Dialog.Ok | Dialog.Cancel
    contentWidth: AppSizes.messagesDialogContentWidth
    contentHeight: message.implicitHeight
    onClosed: destroy()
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
