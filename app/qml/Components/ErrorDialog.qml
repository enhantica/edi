// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// An error, said in a popup with what went wrong, never a silent close (edi ADR-0062): a title and one sentence, the rest
// behind Details (the owner, 2026-12-19). Send to developers opens Help and feedback as a problem with the message, this
// run's log and, for a file edi could not read, the file attached; OK closes it. Both are in the button row.
AppDialog {
    id: dialog

    property string message: ""
    // The file a refused load was reading, attached when the user sends the problem; empty when there is none.
    property string file: ""

    // The sentence shown for a reader's own reason, such as "project.edi: line 3: …", which goes behind Details. Empty
    // shows any message's first sentence.
    property string summary: ""

    // A reader's reason starts with a small letter or a path, a sentence with a capital.
    readonly property bool raw: summary !== "" && !/^["'“(]?[A-Z][^/\\:]*(\s|$)/.test(message)
    // The message's first sentence, and what follows it.
    readonly property int firstEnd: {
        if (raw)
            return 0;
        const end = message.search(/[.!?]\s+(?=["'“(]?[A-Z0-9])|\n/);
        return end < 0 ? message.length : message[end] === "\n" ? end : end + 1;
    }
    readonly property string rest: message.slice(firstEnd).trim()
    property bool detailed: false
    onMessageChanged: detailed = false
    onClosed: detailed = false

    // Shows `text` under `heading`; `path` is the unreadable file, or empty.
    function show(heading, text, path) {
        title = heading;
        message = text;
        summary = "";
        file = path ?? "";
        open();
    }

    parent: Overlay.overlay
    modal: true
    title: qsTr("Something went wrong")
    contentWidth: AppSizes.messagesDialogContentWidth
    contentHeight: column.implicitHeight
    enterAccepts: true
    standardButtons: Dialog.Ok

    // Send to developers sits in the button row, left of OK, as Messages' Dismiss all does (the owner, 2026-11-19).
    footer: EaElements.DialogButtonBox {
        EaElements.Button {
            objectName: dialog.objectName + ".details"
            visible: dialog.rest !== ""
            fontIcon: "ed:info"
            text: dialog.detailed ? qsTr("Hide details") : qsTr("Details")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: dialog.detailed = !dialog.detailed
        }
        EaElements.Button {
            objectName: dialog.objectName + ".send"
            fontIcon: "ed:send"
            text: qsTr("Send to developers")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                AppState.problemReported(dialog.message, dialog.file);
                dialog.close();
            }
        }
    }

    Column {
        id: column

        width: dialog.availableWidth
        spacing: EaStyle.Sizes.fontPixelSize

        EaElements.Label {
            objectName: dialog.objectName + ".message"
            width: parent.width
            wrapMode: Text.Wrap
            text: dialog.raw ? dialog.summary : dialog.message.slice(0, dialog.firstEnd)
        }
        EaElements.Label {
            objectName: dialog.objectName + ".detailsText"
            width: parent.width
            visible: dialog.detailed && dialog.rest !== ""
            wrapMode: Text.Wrap
            text: dialog.rest
        }
    }
}
