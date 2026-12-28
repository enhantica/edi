// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Below a table of EntryRow rows: why its red row was not applied. It also asks what a row has to ask first.
EaElements.Label {
    id: note

    property EntryTableModel entries: null
    // The table, to show and enter a new row.
    property DataTable table: null
    // The workflow page whose Extra tab holds the table. A question from anywhere else shows its row there first.
    property int page: -1
    function showRow() {
        if (note.page < 0)
            return;
        AppState.open(note.page);
        let column = null;
        for (let item = note.parent; item !== null; item = item.parent) {
            if (item instanceof SideBarGroup)
                (item as SideBarGroup).collapsed = false;
            else if (item instanceof EaComponents.SideBarColumn)
                column = item as EaComponents.SideBarColumn;
            else if (item instanceof WorkflowPage)
                (item as WorkflowPage).showSidebarTab(true);
        }
        const at = note.entries.askingRow();
        note.table.positionViewAtIndex(at, ListView.Contain);
        note.table.forceLayout();
        const row = note.table.itemAtIndex(at);
        if (column === null || row === null)
            return;
        column.settle();
        const top = row.mapToItem(column.contentItem, 0, 0).y;
        const highest = top + row.height + column.coveredBelow - column.height;
        column.contentY = Math.max(highest, Math.min(column.contentY, top - column.coveredAbove));
    }
    // How the table's cells are named, "excludedRegion" of "excludedRegion.start.0". An empty new row stays while a
    // tutorial's cards still point at its cells: they fill it one after another, and Next is a press outside it.
    property string cells: ""
    readonly property list<int> cardRows: {
        const rows = [];
        for (const name of AppState.tutorialFields) {
            const parts = name.split(".");
            const row = Number(parts[2]);
            if (note.cells !== "" && parts.length === 3 && parts[0] === note.cells && Number.isInteger(row) && !rows.includes(row))
                rows.push(row);
        }
        return rows;
    }
    // The table of another experiment holds nothing for the one before it.
    property EntryTableModel holding: null
    function hold() {
        if (note.holding !== null && note.holding !== note.entries)
            note.holding.heldRows = [];
        note.holding = note.entries;
        if (note.entries !== null)
            note.entries.heldRows = note.cardRows;
    }
    onCardRowsChanged: Qt.callLater(note.hold)
    onEntriesChanged: {
        note.attend(note.entries);
        Qt.callLater(note.hold);
    }
    Component.onDestruction: {
        note.attend(null);
        if (note.holding !== null)
            note.holding.heldRows = [];
    }
    property AppDialog dialog: null
    property EntryTableModel asker: null
    // A question's window goes with the page or the table it is on, and nothing else could answer it.
    function attend(table: EntryTableModel) {
        if (note.asker !== null)
            note.asker.attend(false);
        note.asker = table;
        if (table !== null)
            table.attend(true);
        if (note.dialog !== null)
            note.dialog.close();
    }

    // A tutorial's question does not block the page tabs: leaving its page cancels it, and the row waits.
    Connections {
        target: EaGlobals.Vars
        function onAppBarCurrentIndexChanged() {
            if (note.dialog !== null)
                note.dialog.reject();
        }
    }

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
            note.dialog = null;
            note.showRow();
            // Another field left with its page may have changed the row.
            if (note.entries.question === "")
                return;
            const dialog = question.createObject(note, {
                title: title,
                words: text
            }) as AppDialog;
            note.dialog = dialog;
            dialog.open();
        }
        // The row it was about has changed or is gone.
        function onQuestionChanged() {
            if (note.entries.question === "" && note.dialog !== null)
                note.dialog.close();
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
