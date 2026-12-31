// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// The line that stands for a run of folded sidebar groups (edi ADR-0017 §3): a folded title's row with its chevron,
// then the groups' icons. The icons are the groups' own titles, which the column puts over it (SideBarColumn). A press
// on the chevron, or on the row where no icon is, folds the open group, and every title is back.
// The column that lays out the groups draws nothing without a height and puts what has one after the item before: a
// line has next to none, takes no room there, and is moved to its place.
Item {
    id: line

    property var column: null
    // The groups it stands for, and those it stood for last while it goes.
    property var groups: []
    property var stood: []
    property var lead: null
    readonly property int count: stood.length
    property bool atBottom: false
    onGroupsChanged: if (groups.length > 0) {
        stood = groups;
        lead = groups[0];
    }

    // It comes and goes with the column's one movement, at its first group's title.
    property real startPresence: 0
    readonly property real presence: column.between(startPresence, groups.length > 0 ? 1 : 0)

    visible: presence > 0 && lead !== null
    opacity: presence
    width: fullWidth
    height: 1e-9
    z: 2
    transform: Translate {
        y: (line.lead?.shownY ?? 0) - line.y
    }

    readonly property real fullWidth: EaStyle.Sizes.sideBarWidth
    // The middle of a title's icon, after its chevron and a gap (GroupBox).
    readonly property real firstIcon: chevron.x + chevronIcon.width + EaStyle.Sizes.fontPixelSize * 0.5 + EaStyle.Sizes.mediumIconPixelSize / 2
    // An icon and the gap that parts a title's icon from its text (GroupBox).
    readonly property real iconStep: EaStyle.Sizes.mediumIconPixelSize + EaStyle.Sizes.fontPixelSize * 0.5
    // Where they are more than fit, the last place says how many more there are.
    readonly property real iconRoom: fullWidth - EaStyle.Sizes.fontPixelSize * 0.5 - firstIcon
    readonly property int places: Math.floor(iconRoom / iconStep + 0.5)
    readonly property int shown: count <= places ? count : places - 1

    readonly property Item foldButton: chevron
    readonly property Item moreLabel: more

    // How far a group's icon stands from the first, the place of a title's icon.
    function slideOf(index: int): real {
        return Math.min(index, shown) * iconStep;
    }
    function iconX(slide: real): real {
        return firstIcon - iconStep / 2 + slide;
    }
    function shows(index: int): bool {
        return index < shown;
    }
    function fold() {
        const keyboard = chevron.activeFocus;
        const folded = line.column.foldAll();
        if (keyboard && folded)
            folded.titleArea.forceActiveFocus(Qt.TabFocusReason);
    }

    Rectangle {
        width: line.fullWidth
        height: EaStyle.Sizes.tabBarHeight
        color: EaStyle.Colors.contentBackground

        Rectangle {
            y: line.atBottom ? 0 : parent.height - height
            width: parent.width
            height: EaStyle.Sizes.borderThickness
            color: EaStyle.Colors.appBorder
        }
        MouseArea {
            id: rest
            anchors.fill: parent
            enabled: line.groups.length > 0
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: line.fold()
        }
        T.AbstractButton {
            id: chevron
            objectName: `${line.objectName}.fold`
            x: EaStyle.Sizes.fontPixelSize * 0.5
            width: chevronIcon.width
            height: parent.height
            enabled: line.groups.length > 0
            focusPolicy: Qt.TabFocus
            Accessible.name: qsTr("Show all groups")
            Keys.onReturnPressed: click()
            Keys.onEnterPressed: click()
            onClicked: line.fold()

            EaElements.Label {
                id: chevronIcon
                // As wide as a title's chevron (GroupBox).
                width: font.pixelSize
                horizontalAlignment: Text.AlignHCenter
                anchors.verticalCenter: parent.verticalCenter
                readonly property var resolvedIcon: EaStyle.Fonts.icon("ed:disclosure")
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                color: rest.containsMouse || chevron.visualFocus ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
                text: resolvedIcon.text
            }
        }
        EaElements.Label {
            id: more
            objectName: `${line.objectName}.more`
            visible: line.shown < line.count
            x: line.iconX(line.slideOf(line.shown))
            width: line.iconStep
            height: parent.height
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: chevronIcon.color
            text: `+${line.count - line.shown}`
        }
    }
}
