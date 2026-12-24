// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl

import EasyApplication.Gui.Globals as EaGlobals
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
    // Why it has no s.u. where the data cannot give one: the popup then shows the warning icon in the s.u.'s place.
    property string uncertaintyReason: ""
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
    // Whether the page lets the value be typed into the popup; a cell that is not is read-only text, never disabled,
    // so its popup still opens (the owner, 2026-12-16).
    property bool active: true
    // Off for a value read from a file (a measured point's), which takes no square-root mark.
    property bool computed: true

    // A value wider than its column shows fewer digits, then two digits times a power of ten, never a smaller font
    // (NumberText.rowValue; ADR-0017 §21); the popup and the hover text keep the value whole.
    readonly property string fittedValue: NumberText.rowValue(NumberText.numberOf(shownValue), shownValue, width - leftPadding - rightPadding, cellMetrics)
    font.pixelSize: EaStyle.Sizes.fontPixelSize
    implicitWidth: Math.ceil(NumberText.renderedWidth(shownValue, cellMetrics)) + leftPadding + rightPadding
    // Computed from other values: the square-root mark after the digits (ValueBadge, drawn by ValueMark in the room
    // the right padding keeps for it), in the popup too.
    readonly property ValueBadge valueBadge: ValueBadge {
        givenKind: cell.computed && cell.shownValue !== "" && cell.shownValue !== "—" ? "computed" : ""
    }
    readonly property real badgeSpace: Math.ceil(mark.implicitWidth)
    rightPadding: padding + badgeSpace
    ValueMark {
        id: mark
        badge: cell.valueBadge
        color: cell.inkColor
        pixelSize: cell.font.pixelSize
        x: mark.textEnd(cell)
        y: mark.lineTop(cell)
    }
    // The whole value and whether the cell shows less than it: its one tooltip carries the whole while shortened.
    readonly property string fullText: fullValue !== "" ? fullValue : shownValue
    // The shortest form still wider than the cell: the hover carries the whole value then too (as ParameterCell).
    readonly property bool overflows: contentWidth > width - leftPadding - rightPadding
    // A value without an s.u. may also be written with fewer digits than it has (NumberText.sixDigits).
    readonly property bool rounded: uncertainty === "" && uncertaintyReason === "" && fullValue !== "" && NumberText.numberOf(shownValue) !== NumberText.numberOf(fullValue)
    readonly property bool shortened: fittedValue !== shownValue || overflows || rounded
    FontMetrics {
        id: cellMetrics
        font.family: cell.font.family
        font.bold: cell.font.bold
        font.pixelSize: cell.font.pixelSize
    }

    errorTitle: qsTr("s.u.")
    fitTitle: qsTr("Free")
    horizontalAlignment: columnAlignment
    parameter: ({
            "value": cell.fittedValue,
            "error": cell.uncertainty,
            "errorReason": cell.uncertaintyReason,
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
    readonly property color inkColor: !active || !editable ? EaStyle.Colors.textReadOnly : hovered || activeFocus ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.textEditable
    // As in ParameterCell: a text wider than the room its mark leaves is cut at the mark, which stands whole.
    readonly property bool cut: overflows && mark.visible
    color: cut ? "transparent" : inkColor
    Loader {
        anchors.fill: parent
        active: cell.cut
        sourceComponent: Component {
            CutValue {
                host: cell
                lineTop: mark.lineTop(cell)
                color: cell.inkColor
            }
        }
    }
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
    // The hover text: a caller's help, the mark's words, and the value whole while the cell shows it shorter.
    readonly property string helpText: cell.ToolTip.text !== "" ? cell.ToolTip.text + "\n" + cell.valueBadge.title : cell.valueBadge.title
    Loader {
        anchors.fill: parent
        active: cell.hovered && !cell.popupOpen && (cell.helpText !== "" || cell.shortened)
        sourceComponent: Component {
            EaElements.ToolTip {
                readonly property bool helpAllowed: EaGlobals.Vars.toolTipAllowed(selfExplanatory, !cell.enabled)
                // Where the level hides help, the value whole and the mark's words still show: data about the value.
                readonly property bool valueAlone: (cell.shortened || cell.valueBadge.shown) && !helpAllowed
                text: valueAlone ? (cell.valueBadge.title === "" ? cell.fullText : cell.fullText + "\n" + cell.valueBadge.title) : EaGlobals.Vars.toolTipComposed(cell.helpText, cell.fullText, cell.shortened)
                requested: cell.hovered && !cell.popupOpen
                data: valueAlone
            }
        }
    }
    editorComponent: Component {
        EaElements.TextField {
            id: field

            objectName: cell.objectName + ".popup.value"
            // The unit inside the field, and the mark before it, as in a parameter's own popup.
            rightPadding: unit.width + markSpace
            readonly property real markSpace: popupMark.implicitWidth > 0 ? Math.ceil(popupMark.implicitWidth) + popupMark.cursorWidth : 0
            ValueMark {
                id: popupMark
                badge: cell.valueBadge
                color: field.color
                pixelSize: field.font.pixelSize
                x: popupMark.textEnd(field) + popupMark.cursorWidth
                y: popupMark.lineTop(field)
            }
            ToolTip.text: cell.valueBadge.title
            dataNote: cell.valueBadge.title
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
