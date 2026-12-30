// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Components as EaComponents

import edi.app

// The one row type of every edi table (edi ADR-0017 §11): the base's ListViewDelegate, whose rows keep their
// alternating background, the current one too, with the list's accent marker on the current row and its number,
// a ListViewLabel with marksCurrentRow, bold in the accent colour.
EaComponents.ListViewDelegate {
    id: row

    required property int index
    // False for a read-only list (the About window's third-party licences): the row shows no hover tint and keeps the
    // arrow pointer, as nothing in it can be chosen.
    property bool highlightsHover: !readOnly
    // The row of a read-only table (DataTable.readOnly): its value cells (CellLabel) show the read-only grey.
    readonly property bool readOnly: (ListView.view as DataTable)?.readOnly ?? false
    // Its value cells in the read-only role: a read-only row, and every row on the Info tab (the owner, 2026-12-12).
    readonly property bool greyed: readOnly || ((ListView.view as DataTable)?.infoValues ?? false)
    // As wide as its columns when they are wider than the table, which then scrolls sideways (DataTable.rowsWidth).
    implicitWidth: ListView.view ? Math.max(ListView.view.width, (ListView.view as DataTable)?.rowsWidth ?? 0) : 0

    // The table that styled this row's cells, which forgets them when the row goes.
    property DataTable styledBy: null
    property Item styledCells: null
    // The base's hover tint, which the fill behind the kept columns repeats (DataTable.pinColumns).
    property Rectangle tint: null
    Component.onDestruction: ApplicationInfo.tableRowDestroyed()

    // The row becomes current as soon as one of its editors takes focus, by a click or by Tab.
    onEditingChanged: ApplicationInfo.tableRowEditing()
    // A row's own click handler (one that opens what the row names) calls this too, so its click makes the row current
    // as any other does: selected in a selectable table, and reported to a page that holds its current row.
    function activated() {
        ApplicationInfo.tableRowActivated();
    }

    // A press on any cell, a label's too, makes the row current in a table that marks the row last clicked, from an
    // area over the cells that takes no left press for itself (as the k-vector dialog's rows). On the Info tab a right
    // click offers the cell's value or the row as text to copy (edi ADR-0118 point 4).
    MouseArea {
        readonly property DataTable table: row.ListView.view as DataTable
        parent: row
        anchors.fill: parent
        z: 100
        enabled: table !== null && (table.clickMarksRow || table.infoValues)
        acceptedButtons: table !== null && table.infoValues ? Qt.LeftButton | Qt.RightButton : Qt.LeftButton
        hoverEnabled: false
        onPressed: mouse => {
            if (mouse.button === Qt.RightButton) {
                table.currentIndex = row.index;
                table.openCopyMenu(row, mapToItem(row, mouse.x, mouse.y));
                return;
            }
            if (table.clickMarksRow)
                table.currentIndex = row.index;
            mouse.accepted = false;
        }
    }

    Component.onCompleted: {
        ApplicationInfo.tableRowCompleted((child, hover) => {
            row.tint = child;
            child.opacity = Qt.binding(() => hover !== null && hover.enabled && hover.hovered ? 1 : 0);
        });
        anchorContentLeft();
        const table = ListView.view as DataTable;
        if (table !== null && table.scrollsInSidebar)
            for (const scope of row.children)
                for (const item of scope.children)
                    if (item instanceof Row)
                        table.pinColumns(item, () => row.color, row);
    }
    // The base centres a row's cells; a table whose columns leave spare width then showed an empty margin before its
    // first column (the owner, 2026-11-21): the cells start at the left, as the header's do (DataTable).
    function anchorContentLeft() {
        for (const scope of row.children)
            for (const item of scope.children)
                if (item instanceof Row) {
                    item.anchors.horizontalCenter = undefined;
                    item.anchors.left = scope.left;
                }
    }
}
