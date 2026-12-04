// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// A tab whose title is an icon and a name (edi ADR-0017 §2, ADR-0118): the base's TabButton, its content drawn
// as one IconLine so the icon sits on the name's centre line (§10). The icon takes
// `iconColor`, or the tab's own text colour when that is empty; the name is bold while the tab is checked, as
// the base's. Where its bar has no room for every name, the tab shows its icon alone and its name as the tooltip.
EaElements.TabButton {
    id: tab

    // The icon alone, set by the tab bar when its tabs' full widths do not fit.
    property bool iconOnly: false
    // The tab's width with its icon and its name in bold, whichever form it shows, for the bar to decide.
    readonly property real fullWidth: Math.ceil(iconGlyph.implicitWidth + (fontIcon !== "" ? spacing : 0) + nameMetrics.advanceWidth) + leftPadding + rightPadding

    function titleSegments() {
        return ApplicationInfo.tabTitleSegments();
    }

    ToolTip.text: iconOnly && fontIcon !== "" ? text : ""

    // Measure the icon without depending on which pieces the tab currently shows.
    Text {
        id: iconGlyph

        visible: false
        font.family: EaStyle.Fonts.iconsFamily
        font.pixelSize: title.pixelSize
        text: tab.fontIcon
    }

    TextMetrics {
        id: nameMetrics
        font.family: tab.font.family
        font.pixelSize: tab.font.pixelSize
        font.bold: true
        text: tab.text
    }

    contentItem: Item {
        implicitWidth: title.implicitWidth
        implicitHeight: title.implicitHeight

        IconLine {
            id: title
            anchors.centerIn: parent
            spacing: tab.spacing
            textColor: tab.foregroundColor()
            segments: tab.iconOnly && tab.fontIcon !== "" ? tab.titleSegments().slice(0, 1) : tab.titleSegments()
        }
    }
}
