// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements

import edi.app

// A table's colour column cell (easydiffractionbeta's): one icon in its colour, the icon-only column's width, on the
// centre line of the row's text (IconLine; edi ADR-0017 §8, §10), with a tooltip naming what the colour is; with
// `clickable` it also acts on a click.
Item {
    id: cell

    property string icon: ""
    property string iconColor: ""
    property string toolTip: ""
    // What a copy of the cell gives: the word its tooltip names (DataTable.cellText).
    property string copyText: toolTip
    // Drawn as a hollow circle instead of the icon (IconLine's `ring`).
    property bool ring: false
    property var segments: [
        {
            "icon": icon,
            "color": iconColor,
            "ring": ring,
            "slot": ring
        }
    ]
    // A cell that acts on a click (a status that can be switched) shows the pointing hand and emits `clicked`.
    property bool clickable: false
    signal clicked
    property int horizontalAlignment: Text.AlignHCenter

    width: AppSizes.iconOnlyColumnWidth
    height: parent ? parent.height : EaStyle.Sizes.tableRowHeight

    IconLine {
        id: iconLine
        anchors.verticalCenter: parent.verticalCenter
        x: cell.horizontalAlignment === Text.AlignRight ? cell.width - width : cell.horizontalAlignment === Text.AlignLeft ? 0 : (cell.width - width) / 2
        segments: cell.segments
    }
    HoverHandler {
        id: hover
        // A cell that its table does not show (DataTable.pinColumns) is not hovered, nor does it act on a tap: a handler
        // gets the press through the cover over it.
        enabled: cell.opacity > 0
        cursorShape: cell.clickable ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
    TapHandler {
        enabled: cell.clickable && cell.opacity > 0
        onTapped: cell.clicked()
    }
    EaElements.ToolTip {
        text: cell.toolTip
        requested: hover.hovered && cell.opacity > 0
    }
}
