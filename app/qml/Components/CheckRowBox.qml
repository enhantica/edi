// SPDX-License-Identifier: BSD-3-Clause
// A flag in a field's box without a title: the check box with its name, then a middle dot and a few words in the hint
// colour saying what it does (the owner, 2026-12-17). A row of these is a field box high.
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

EaElements.TextField {
    id: box

    property string label: ""
    property string toolTip: ""
    property string hint: ""
    property bool checked: false
    property bool editable: true

    signal toggled(bool checked)

    readOnly: !editable
    // The box holds no text: it is never focused or typed into.
    focusPolicy: Qt.NoFocus
    maximumLength: 0
    ToolTip.text: toolTip
    Accessible.ignored: true

    Row {
        x: EaStyle.Sizes.fontPixelSize * 0.5
        anchors.verticalCenter: parent.verticalCenter

        EaElements.CheckBox {
            objectName: box.objectName !== "" ? `${box.objectName}.box` : ""
            anchors.verticalCenter: parent.verticalCenter
            leftPadding: 0
            // The label ends where its text does, so the dot is one space after it.
            rightPadding: 0
            text: box.label
            checked: box.checked
            enabled: box.editable
            Accessible.description: box.hint
            onToggled: {
                box.toggled(checked);
                // A refused change leaves the model as it was: the box shows the model's value again.
                checked = Qt.binding(() => box.checked);
            }
        }
        EaElements.Label {
            objectName: box.objectName !== "" ? `${box.objectName}.hint` : ""
            visible: box.hint !== ""
            anchors.verticalCenter: parent.verticalCenter
            leftPadding: space.advanceWidth
            width: Math.min(implicitWidth, Math.max(0, box.width - x - EaStyle.Sizes.fontPixelSize))
            elide: Text.ElideRight
            Accessible.ignored: true
            font.pixelSize: EaStyle.Sizes.textMinorPixelSize
            color: EaStyle.Colors.textSecondary
            text: "· " + box.hint

            TextMetrics {
                id: space
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
                text: " "
            }
        }
    }
}
