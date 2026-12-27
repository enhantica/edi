// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle

import edi.app

// A table row that is checked and applied when it is complete and left, not while it is typed (the owner, 2026-12-26;
// edi ADR-0024): shaded while it waits, red when it could not be applied. Its cells name it (TextCell.entryRow). Enter
// applies a complete row and moves on to the first empty cell of another; Escape takes a new row away, or gives a
// changed one its applied values again.
TableRow {
    id: row

    required property EntryTableModel entries
    required property bool waiting
    required property bool refused
    // The cells in their order, and the one a new row starts in.
    property list<TextCell> fields
    property TextCell firstField: fields.length > 0 ? fields[0] : null

    color: refused ? EaStyle.Colors.themeRowRefused : waiting ? EaStyle.Colors.themeRowWaiting : index % 2 ? EaStyle.Colors.themeBackgroundHovered2 : EaStyle.Colors.themeBackgroundHovered1

    function enter(role: string, text: string) {
        entries.enter(index, role, text);
    }
    function finish(cell: TextCell) {
        if (!waiting)
            return;
        // A suggested row is complete from the start: Enter in its ID goes on to what it suggests.
        const next = fields.indexOf(cell) + 1;
        if (next > 0 && next < fields.length && entries.suggested(index)) {
            fields[next].forceActiveFocus();
            return;
        }
        if (entries.complete(index)) {
            entries.leaveRow(index);
            return;
        }
        const empty = fields.find(cell => cell.text === "");
        if (empty)
            empty.forceActiveFocus();
    }
    function drop() {
        entries.dropRow(index);
    }
    // Left: no cell of it has the cursor any more. Another window in front is no leaving.
    onEditingChanged: Qt.callLater(row.settle)
    function settle() {
        if (!editing && waiting && !refused && Window.active)
            entries.leaveRow(index);
    }
}
