// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Globals as EaGlobals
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
    // A button, a tab or the chart takes no cursor, so a press outside the row and a change of its tab or page take the
    // cursor out of it here.
    property bool pressedAway: false
    // A tutorial's question leaves the page tabs usable, so it waits for the release: the press may be on another page's.
    property bool pressing: false
    function leave() {
        const cell = fields.find(field => field.activeFocus);
        if (!cell)
            return;
        cell.focus = false;
        pressedAway = true;
        Qt.callLater(row.settle);
    }
    Loader {
        parent: row.Window.contentItem
        anchors.fill: parent
        z: 1000
        active: row.editing || row.pressing
        sourceComponent: Item {
            id: outside
            PointHandler {
                id: press
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onActiveChanged: {
                    if (press.active && !row.contains(row.mapFromItem(outside, press.point.position))) {
                        row.pressing = AppState.tutorialRunning;
                        row.leave();
                    } else if (!press.active && row.pressing) {
                        row.pressing = false;
                        row.pressedAway = true;
                        Qt.callLater(row.settle);
                    }
                }
            }
        }
    }
    readonly property bool onScreen: {
        const chain = [];
        for (let item = row; item !== null; item = item.parent) {
            if (item instanceof SwipeView && !chain.includes((item as SwipeView).currentItem))
                return false;
            chain.push(item);
        }
        return true;
    }
    onOnScreenChanged: if (!onScreen)
        leave()
    // The page its cells were typed on: left for another one, the row waits, as its question would open over that one.
    property int page: -1
    // Left: no cell of it has the cursor any more. Another window in front is no leaving.
    onEditingChanged: {
        if (editing)
            page = EaGlobals.Vars.appBarCurrentIndex;
        Qt.callLater(row.settle);
    }
    function settle() {
        // The row's focus scope keeps the focus its cell gave up.
        const gone = pressedAway ? !fields.some(field => field.activeFocus) : !editing && Window.active;
        pressedAway = false;
        if (gone && waiting && !refused)
            entries.leaveRow(index, !pressing && page === EaGlobals.Vars.appBarCurrentIndex);
    }
}
