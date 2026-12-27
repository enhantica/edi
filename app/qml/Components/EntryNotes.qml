// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// Below a table of EntryRow rows: why its red row was not applied. It also asks what a row has to ask first.
EaElements.Label {
    id: note

    property EntryTableModel entries: null
    // The table, to show and enter a new row.
    property DataTable table: null

    visible: text !== ""
    width: EaStyle.Sizes.sideBarContentWidth
    wrapMode: Text.Wrap
    textFormat: Text.PlainText
    color: EaStyle.Colors.red
    font.pixelSize: EaStyle.Sizes.textMinorPixelSize
    text: entries ? entries.problem : ""

    // Add: a new row with the cursor in its first field.
    function add() {
        const at = entries.addRow();
        if (at < 0)
            return;
        table.positionViewAtIndex(at, ListView.Contain);
        table.forceLayout();
        const row = table.itemAtIndex(at) as EntryRow;
        if (row !== null && row.firstField !== null) {
            row.firstField.forceActiveFocus();
            row.firstField.selectAll();
        }
    }

    Connections {
        target: note.entries
        function onAsked(title, text) {
            const dialog = question.createObject(note, {
                title: title,
                words: text
            }) as AppDialog;
            dialog.open();
        }
    }
    Component {
        id: question

        AppDialog {
            id: dialog

            property string words: ""

            objectName: "entry.question"
            modal: !AppState.tutorialRunning
            standardButtons: Dialog.Ok | Dialog.Cancel
            contentWidth: AppSizes.messagesDialogContentWidth
            contentHeight: message.implicitHeight
            onClosed: destroy()
            onAboutToShow: {
                const ok = dialog.standardButton(Dialog.Ok);
                if (ok)
                    ok.objectName = "entry.question.ok";
            }
            onAccepted: note.entries.answer(true)
            onRejected: note.entries.answer(false)

            EaElements.Label {
                id: message
                width: dialog.contentWidth
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: dialog.words
            }
        }
    }
}
