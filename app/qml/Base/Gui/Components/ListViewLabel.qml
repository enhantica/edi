// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; upstream's cut-short cell text follows the tooltip level. Here a cell's full text,
// with no help text beside it, is a data tooltip, always shown (owner record 2026-11-11, items 5 and 11).
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

// A text cell of a ListViewHeader or ListViewDelegate row. Header and row cells
// are the same type, so their text has the same margins in every column.
EaElements.Label {
    id: control

    // A row-number cell: in the title role, and bold and in the accent colour
    // while its row is the list's current (marked) row, as the row's accent
    // marker is.
    property bool marksCurrentRow: false

    // The ListViewDelegate this cell is in; null in a header.
    // Found by the delegate's properties, so any item type can hold the cell.
    readonly property var row: {
        let item = parent;
        while (item && !("rowIndex" in item && "listView" in item))
            item = item.parent;
        return item;
    }
    readonly property bool currentRow: marksCurrentRow && row !== null && row.current === true
    // A ListViewHeader's cell (found by the header's column widths): a column's title.
    readonly property bool inHeader: {
        let item = parent;
        while (item && !("implicitColumnWidths" in item)) {
            if ("rowIndex" in item && "listView" in item)
                return false;
            item = item.parent;
        }
        return !!item;
    }
    // Column titles and row numbers are titles, in the title role and size (ADR-0140).
    readonly property bool titled: inHeader || marksCurrentRow

    readonly property alias hovered: mouseHoverHandler.hovered

    // What the cell would show with room, in its tooltip while `shortened` (by default while elided; a caller that
    // shows a value shorter than it is sets both), and the self-explanatory flag a caller sets on the cell.
    property string fullText: text
    property bool shortened: truncated
    property bool toolTipSelfExplanatory: false

    // The row's height; with no row yet, its own implicit height. Binding the height to
    // implicitHeight would make the text lay out in that height, which on macOS's
    // fractional line heights changed implicitHeight again: a binding loop.
    height: parent ? parent.height : undefined
    anchors.verticalCenter: parent ? parent.verticalCenter : undefined

    horizontalAlignment: Text.AlignHCenter
    verticalAlignment: Text.AlignVCenter
    elide: Text.ElideMiddle

    font.bold: currentRow
    font.pixelSize: titled ? EaStyle.Sizes.textMinorPixelSize : EaStyle.Sizes.fontPixelSize
    color: currentRow ? EaStyle.Colors.themeAccent : titled ? EaStyle.Colors.textTitle : !enabled ? EaStyle.Colors.textReadOnly : selected ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground

    // The tool tip exists only while it can show. A table has a cell for every
    // row in view, and making a tool tip for each of them took a large share
    // of the time a long table took to appear.
    // The cell's one tooltip: help (ToolTip.text), fitting or not, and the full text while shortened.
    Loader {
        readonly property bool showsHelp: control.ToolTip.text !== "" && EaGlobals.Vars.toolTipAllowed(control.toolTipSelfExplanatory, !control.enabled)
        active: mouseHoverHandler.hovered && control.opacity > 0 && (showsHelp || control.shortened)
        sourceComponent: showsHelp ? helpTip : dataTip
    }
    component CellToolTip: EaElements.ToolTip {
        parent: control
        requested: true
    }
    Component {
        id: helpTip
        CellToolTip {
            text: EaGlobals.Vars.toolTipComposed(control.ToolTip.text, control.fullText, control.shortened)
            selfExplanatory: control.toolTipSelfExplanatory
        }
    }
    Component {
        id: dataTip
        CellToolTip {
            text: control.fullText
            data: true
        }
    }

    HoverHandler {
        id: mouseHoverHandler
        // A cell concealed under kept columns (DataTable) is not hovered.
        enabled: control.opacity > 0
        acceptedDevices: PointerDevice.AllDevices
        blocking: false
    }
}
