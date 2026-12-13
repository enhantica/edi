// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// A value derived from fitted ones (|M|, θ, ϕ, a weight fraction), as a table cell: its value alone, never
// "value(s.u.)"; a click opens the parameter popup with the full value and its s.u., the Free box disabled, as it cannot
// be fitted (the owner, 2026-11-23; ADR-0103 F3a). A value the app converts back (a moment's component in another form)
// is typed into the popup and committed.
EaComponents.ListViewParameter {
    id: cell

    property string shownValue: ""
    property string fullValue: ""
    property string uncertainty: ""
    // The name the popup shows: its `.edi` full name, where it is an item.
    property string derivedName: ""
    property string shortName: ""
    // A fitted parameter the value is derived from: the popup's first line takes its icons and row label.
    property ParameterItem sourceItem: null
    readonly property string categoryIcon: uid === "" ? "" : ParameterNames.categoryIcon(uid.split(".")[0], Session.categoryIcon(uid.split(".")[0]))
    readonly property var nameIcons: sourceItem ? ParameterNames.segments(sourceItem).slice(0, -1) : categoryIcon === "" ? [] : [
        {
            icon: categoryIcon,
            color: String(EaStyle.Colors.themeForegroundMinor)
        }
    ]
    nameSegments: shortName === "" ? [] : nameIcons.concat([
        {
            text: shortName
        }
    ])
    // The item's `.edi` identity, `category.name`, for its documentation link.
    property string uid: ""
    property string derivedUnits: ""
    // Typed into the popup, starting from `editText`, a number.
    property bool editable: false
    property string editText: menuValue
    signal committed(real number)
    property int columnAlignment: Text.AlignRight

    // A value wider than its column is drawn smaller, its text unchanged (ADR-0017 §21).
    font.pixelSize: NumberText.fittedPixelSize(shownValue, width - leftPadding - rightPadding, cellMetrics)
    implicitWidth: Math.ceil(NumberText.renderedWidth(shownValue, cellMetrics)) + leftPadding + rightPadding
    FontMetrics {
        id: cellMetrics
        font.family: cell.font.family
        font.bold: cell.font.bold
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }

    errorTitle: qsTr("s.u.")
    fitTitle: qsTr("Free")
    horizontalAlignment: columnAlignment
    parameter: ({
            "value": cell.shownValue,
            "error": cell.uncertainty,
            "fittable": true,
            "fit": false,
            "enabled": true,
            "fullName": cell.derivedName,
            "units": cell.derivedUnits,
            "url": cell.uid !== "" ? Session.documentationUrl(cell.uid).toString() : ""
        })
    menuValue: fullValue !== "" ? fullValue : shownValue
    clickOpensMenu: shownValue !== "" && (editable || shownValue !== "—")
    // Nothing is typed into the cell itself.
    readOnly: true
    // A value the popup cannot change is read-only text, as in every other read-only cell (ADR-0140).
    color: !enabled || !editable ? EaStyle.Colors.textReadOnly : hovered || activeFocus ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.textEditable
    activeFocusOnPress: false
    activeFocusOnTab: editable
    Keys.onReturnPressed: if (clickOpensMenu)
        openContextMenu(cell)
    Binding {
        target: cell.fitCheckBox
        when: cell.fitCheckBox !== null
        property: "enabled"
        value: false
    }
    // The menu opens under the cell, where the tooltip would cover it.
    readonly property bool popupOpen: contextMenu?.visible ?? false
    Loader {
        anchors.fill: parent
        active: cell.hovered && !cell.popupOpen && cell.ToolTip.text !== ""
        sourceComponent: Component {
            EaElements.ToolTip {
                text: cell.ToolTip.text
                requested: cell.hovered && !cell.popupOpen
            }
        }
    }
    editorComponent: Component {
        EaElements.TextField {
            id: field

            objectName: cell.objectName + ".popup.value"
            // The unit inside the field, as in a parameter's own popup.
            rightPadding: unit.width
            readOnly: !cell.editable
            horizontalAlignment: TextInput.AlignRight
            // The popup widens the field to the whole value, so it is never drawn smaller.
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            fullText: cell.menuValue
            shortened: !activeFocus && text !== fullText
            property string refusal: ""
            warned: refusal !== ""
            property bool edited: false
            onTextEdited: {
                edited = true;
                refusal = "";
            }
            onAccepted: focus = false
            // Escape drops the draft before the menu closes, which would otherwise commit it.
            Keys.onShortcutOverride: event => {
                if (event.key === Qt.Key_Escape && cell.editable) {
                    edited = false;
                    text = cell.editText;
                }
            }
            Binding {
                target: field
                property: "text"
                value: cell.editable ? cell.editText : cell.menuValue
            }
            onEditingFinished: {
                if (!cell.editable || !edited)
                    return;
                edited = false;
                if (text === cell.editText)
                    return;
                refusal = TypedInput.refusal(text, "number");
                if (refusal === "")
                    cell.committed(Number(text));
                text = cell.editText;
            }
            // The unit one size smaller, on the value's baseline, as in a parameter's own field.
            PlaceholderText {
                id: unit
                x: field.width - width
                y: field.baselineOffset - baselineOffset
                leftPadding: text !== "" ? EaStyle.Sizes.fontPixelSize * 0.5 : 0
                rightPadding: EaStyle.Sizes.fontPixelSize * 0.75
                font.family: field.font.family
                font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                color: EaStyle.Colors.textUnits
                text: cell.units
                textFormat: Text.RichText
            }
            WarningToolTip {
                text: field.refusal
                requested: field.warned && (field.hovered || field.activeFocus)
            }
        }
    }
}
