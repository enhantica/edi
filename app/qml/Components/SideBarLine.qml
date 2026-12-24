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
    // The groups it stands for.
    property int count: 0
    property bool atBottom: false

    // Where it stands in the column.
    property real place: 0

    visible: count > 0
    width: fullWidth
    height: 1e-9
    z: 2
    transform: Translate {
        y: line.place - line.y
    }

    readonly property real fullWidth: EaStyle.Sizes.sideBarWidth
    // The middle of a title's icon, after its chevron and a gap (GroupBox).
    readonly property real firstIcon: chevron.x + chevronIcon.width + EaStyle.Sizes.fontPixelSize * 0.5 + EaStyle.Sizes.mediumIconPixelSize / 2
    readonly property real wideStep: Math.round(EaStyle.Sizes.fontPixelSize * 2.57)
    readonly property real closeStep: EaStyle.Sizes.fontPixelSize * 2
    // The icons close up before any is left out; the last place then says how many more there are.
    readonly property real iconRoom: fullWidth - EaStyle.Sizes.fontPixelSize * 0.5 - firstIcon
    readonly property real iconStep: Math.max(closeStep, Math.min(wideStep, iconRoom / (count - 0.5)))
    readonly property int places: Math.floor(iconRoom / iconStep + 0.5)
    readonly property int shown: count <= places ? count : places - 1

    function iconX(index: int): real {
        return firstIcon + (Math.min(index, shown) - 0.5) * iconStep;
    }
    function shows(x: real): bool {
        return x < iconX(shown) - 0.5;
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
            focusPolicy: Qt.TabFocus
            Accessible.name: qsTr("Show all groups")
            Keys.onReturnPressed: click()
            Keys.onEnterPressed: click()
            onClicked: line.fold()

            EaElements.Label {
                id: chevronIcon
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
            objectName: `${line.objectName}.more`
            visible: line.shown < line.count
            x: line.iconX(line.shown)
            width: line.iconStep
            height: parent.height
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: chevronIcon.color
            text: `+${line.count - line.shown}`
        }
    }
}
