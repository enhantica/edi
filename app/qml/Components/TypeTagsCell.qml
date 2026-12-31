// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// A table cell of tag chips, as the Examples list draws them (TagChip in a row, fieldSpacing / 2 apart), from the cell's
// left margin. `tags` holds the chips as the models give them: label, glyph, light, dark, outlined. An editable cell
// ends with the app's caret, as a file cell does, shows the row hover with its tooltip and emits `clicked` (the owner,
// 2026-12-07).
T.AbstractButton {
    id: cell

    property var tags: []
    // How many chips show when the column is narrower than all of them, followed by a "+N" chip for the rest; -1
    // shows every chip (the owner, 2026-12-09). The cell's menu still lists them all.
    property int shownCount: -1
    readonly property var shownTags: shownCount < 0 || shownCount >= (tags ?? []).length ? (tags ?? []) : tags.slice(0, shownCount).concat([
        {
            "label": `+${tags.length - shownCount}`,
            "outlined": true
        }
    ])
    property bool editable: true
    // Its caret, left out where the column has no room for it.
    property bool caretVisible: editable
    property string toolTip: ""
    property int horizontalAlignment: Text.AlignLeft

    // A button, so a click is the app's ordinary click (the action log, keyboard focus).
    enabled: editable
    hoverEnabled: editable
    focusPolicy: Qt.NoFocus
    padding: 0
    implicitWidth: row.implicitWidth + 2 * AppSizes.tableCellMargin
    implicitHeight: EaStyle.Sizes.tableRowHeight
    height: parent ? parent.height : EaStyle.Sizes.tableRowHeight

    // Drawn under the pointer only, so not a box of its own.
    readonly property bool backgroundAtRest: false
    background: Rectangle {
        visible: cell.hovered
        anchors.fill: parent
        anchors.topMargin: 2
        anchors.bottomMargin: 2
        radius: 3
        color: EaStyle.Colors.themeRowHovered
    }
    contentItem: Item {}
    Row {
        id: row
        x: AppSizes.tableCellMargin
        anchors.verticalCenter: parent.verticalCenter
        spacing: Math.round(AppSizes.fieldSpacing / 2)
        Repeater {
            model: cell.shownTags
            delegate: TagChip {
                required property var modelData
                anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                ink: (EaStyle.Colors.isDarkPalette ? modelData.dark : modelData.light) || EaStyle.Colors.themeForeground
                outlined: modelData.outlined === true
                icon: modelData.glyph ?? ""
                label: modelData.label ?? ""
            }
        }
        EaElements.Label {
            visible: cell.caretVisible
            anchors.verticalCenter: parent.verticalCenter
            leftPadding: Math.round(EaStyle.Sizes.fontPixelSize * 0.5 - AppSizes.fieldSpacing / 2)
            // The combo box's caret: its glyph, size and colours (the owner, 2026-12-08).
            readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
            color: !cell.enabled ? EaStyle.Colors.themeForegroundDisabled : cell.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
            text: resolvedIcon.text
        }
    }
    HoverHandler {
        cursorShape: cell.editable ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
    EaElements.ToolTip {
        text: cell.toolTip
        requested: cell.hovered && cell.toolTip !== ""
    }
}
