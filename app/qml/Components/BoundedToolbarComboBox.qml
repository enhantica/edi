// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// A toolbar box no wider than the width its row gives it (the symmetry dialog's toolbar), closed
// and open: as wide as its label while that fits, else that width with the label cut in the middle; its list as wide
// as its widest entry while that fits, else that width with each longer entry cut in the middle. Labels and entries
// are plain text, where the cut takes effect (rich text does not elide). The tooltip always gives the whole label, and
// an entry that is cut gives itself whole on hover.
ToolbarComboBox {
    id: box

    // The width the row gives this box; a row that wraps gives each box at most its own width.
    property real allocatedWidth: Number.MAX_VALUE
    // The tooltip's own text; the label shown is added to it.
    property string baseToolTip: ""
    // The room the widest entry needs in the list, beside the list item's own padding; a box that draws its entries
    // itself sets it.
    property real widestEntryRoom: widestOf(box.model || [])
    // Entries shown but not choosable now, by index; the box's tooltip says why, since a disabled entry takes no hover.
    property var disabledEntries: []

    textFormat: Text.PlainText
    // The width the label needs, uncut: the label's own implicit width as it lays its plain text out (an estimate cut a
    // label that had room); the row's width counts this, so the cap cannot feed back. On whole pixels, so a row that
    // sums these widths gets the widths the boxes take.
    readonly property real naturalWidth: Math.ceil(Math.ceil(contentItemLabel.implicitWidth) + leftPadding + rightPadding)
    // Cut when its label is actually elided, as the label lays it out.
    readonly property bool cut: contentItemLabel.truncated
    width: Math.min(naturalWidth, Math.floor(allocatedWidth))
    toolTip: baseToolTip !== "" ? qsTr("%1: %2").arg(baseToolTip).arg(displayText) : displayText

    // The list's own entries, never the closed label (a typed k's summary is not an entry), within the same width.
    readonly property real entryPadding: 32  // EaElements.MenuItem's padding on both sides
    popup.width: Math.min(Math.max(width, Math.ceil(widestEntryRoom) + entryPadding + popup.leftPadding + popup.rightPadding), Math.floor(allocatedWidth))
    // Opened under the box, but moved left as far as it needs to end within the row the box is in (the dialog's
    // content), so a box far along the row never opens its list past the dialog's edge.
    popup.x: Math.max(-x, Math.min(0, Math.floor(allocatedWidth) - x - popup.width))

    delegate: EaElements.MenuItem {
        id: entry

        required property int index

        width: parent !== null ? parent.width : 0
        height: EaStyle.Sizes.comboBoxHeight
        font.family: box.font.family
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        text: box.textAt(index)
        enabled: box.disabledEntries.indexOf(index) < 0
        highlighted: box.highlightedIndex === index
        hoverEnabled: box.hoverEnabled

        ToolTip.text: text
        ToolTip.visible: hovered && (entry.contentItem as Label).truncated
    }
}
