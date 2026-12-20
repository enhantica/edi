// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Elements as EaElements

import edi.app

// Asked before an edit Undo cannot take back (edi ADR-0147): what it removes, then `proceed` on OK. Made when it is
// asked, gone once closed.
AppDialog {
    id: dialog

    property var proceed: null
    property string consequence: ""

    modal: true
    standardButtons: Dialog.Ok | Dialog.Cancel
    contentWidth: AppSizes.messagesDialogContentWidth
    contentHeight: message.implicitHeight
    onClosed: destroy()
    onAccepted: if (dialog.proceed)
        dialog.proceed()

    EaElements.Label {
        id: message
        width: dialog.contentWidth
        wrapMode: Text.Wrap
        text: qsTr("%1 This cannot be undone.").arg(dialog.consequence)
    }
}
