// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import edi.app

// A table cell holding one combo box (edi ADR-0029). It takes the paddings and alignment the table gives a text cell,
// so the box's shown value starts where its header does; the box is as wide as its value and arrow, or the whole cell
// with `fills`.
Item {
    id: cell

    property int horizontalAlignment: Text.AlignLeft
    property real leftPadding: 0
    property real rightPadding: 0
    property bool fills: false
    // Its box holds its arrow, so the cell keeps no other room for it (DataTable.codeArrowRoom).
    readonly property bool holdsArrow: true
    property real leadingInset: 0
    readonly property real leadingRoom: Math.min(leftPadding, leadingInset)
    readonly property real room: Math.max(0, width - leftPadding - rightPadding)

    height: parent ? parent.height : 0

    Component.onCompleted: ApplicationInfo.comboCellCompleted(box => {
        box.width = Qt.binding(() => (cell.fills ? cell.room : Math.min(cell.room, box.fittedWidth)) + cell.leadingRoom);
        box.x = Qt.binding(() => {
            const spare = cell.room - (box.width - cell.leadingRoom);
            const alignment = cell.horizontalAlignment === Text.AlignRight ? spare : cell.horizontalAlignment === Text.AlignLeft ? 0 : spare / 2;
            return cell.leftPadding + alignment - cell.leadingRoom;
        });
    })
}
