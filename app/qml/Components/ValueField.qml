// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Style as EaStyle

import edi.app

// A plain value of a category as a field (the base's ParamTextField without a parameter's vary
// toggle): a name, a token, a number. `committed` carries what the user typed; the owner writes it
// through the view-model, whose value then comes back through `value`. A refused commit (text that
// is not of the kind the field `accepts`, or a value the core refuses) returns the field to the
// model's value and shows why, as ParameterField does. A field of a `.edi` item names it by `uid` (and `variant`):
// its label and units then come from crysta's dictionary, a number shows as the project file spells it, and its
// tooltip names the item it shows (edi ADR-0051).
EaElements.ParamTextField {
    id: field

    property string uid: ""
    property string variant: ""
    property string label: uid !== "" ? Session.label(uid, variant) : ""
    property var fieldValue: ""
    property string unit: uid !== "" ? Session.units(uid, variant) : ""
    property bool editable: true
    // Whether a number shows all the digits its file holds, not six: a computed one would show its last bits.
    property bool allDigits: false
    // Same displayed-value comparison as commit(), before navigation can blur.
    // Invalid/partial text is still a draft; this property never submits it.
    readonly property bool assistantManualDraft: editable && text !== field.value
    // "text", "number" or "integer": what the field accepts before anything reaches the model.
    property string accepts: "text"
    // An empty text is committed as it is (the owner reads it as "no value") rather than refused.
    property bool clearable: false
    // A narrower rule than `accepts`, as a function of the text (true when admitted), and why it refuses: the
    // text is red while typed against it, as a filterable combo box's is, and a commit of it is refused.
    property var admits: null
    property string admitsRule: ""
    readonly property bool typedAdmitted: admits === null || text === "" || text === field.value || admits(accepts === "text" ? text : NumberText.typed(text))
    // Why the last commit was refused; empty once a commit takes or the value changes.
    property string refusal: ""
    signal committed(string text)

    // A number is edited and copied with every digit it has; while not edited it shows as every number does
    // (NumberText.resting), one of an item from the digits its file form has. Display only: the model keeps the full
    // value, and an unedited field commits nothing. Anything else (a name, a token, a whole number) is shown as it is.
    readonly property string writtenValue: accepts !== "number" || typeof fieldValue !== "number" ? String(fieldValue) : uid !== "" ? Session.written(uid, fieldValue, allDigits) : NumberText.plainFull(fieldValue)
    readonly property string fullValue: accepts === "number" && typeof fieldValue === "number" && isFinite(fieldValue) ? NumberText.plainFull(fieldValue) : writtenValue
    // A text given as it is to be shown: a number in its item's display format, or an ID that reads as a number.
    property bool asGiven: false
    // Also while its side is hidden with something half typed: the shorter number would replace it.
    readonly property bool editing: editable && (activeFocus || AppState.keeps(field))
    parameter: ({
            "value": field.accepts === "number" && !field.asGiven && !field.editing && !field.allDigits ? NumberText.resting(field.writtenValue) : field.asGiven || field.allDigits && !field.editing ? field.writtenValue : field.fullValue,
            "error": 0,
            "enabled": field.editable,
            "fittable": false,
            "shortPrettyName": field.label,
            "units": field.unit
        })
    readOnly: !editable
    // A read-only number shown with fewer digits than it has is whole on hover, below the field's help; a click into any
    // other shows them (edi ADR-0076 point 6).
    fullText: fullValue
    shortened: accepts === "number" && typeof fieldValue === "number" && !editable && NumberText.numberOf(text) !== fieldValue
    // A read-only number is copied whole, as a table's cell is.
    Keys.onPressed: event => {
        if (readOnly && accepts === "number" && selectedText !== "" && text !== fullValue && event.matches(StandardKey.Copy)) {
            ApplicationInfo.copyText(fullValue);
            event.accepted = true;
        }
    }
    warned: refusal !== "" || !typedAdmitted
    // Why the field is disabled and what enables it, shown instead of its help while it is.
    property string disabledReason: ""
    // The base text field shows it (one popup); while warned, the warning below shows instead.
    ToolTip.text: !enabled && disabledReason !== "" ? disabledReason : uid !== "" ? Session.tooltip(uid, variant) : cutShown ? text : ""
    // The refusal, else the rule a typed text breaks.
    WarningToolTip {
        text: field.refusal !== "" ? field.refusal : !field.typedAdmitted ? field.admitsRule : ""
        requested: toolTipHover.hovered || field.activeFocus
    }
    // Reports hover while the field is disabled too.
    HoverHandler {
        id: toolTipHover
    }

    // On Info a read-only value is text in the read-only role, selectable and copyable, in the same box as an editable value,
    // without a cursor (edi ADR-0118; the owner, 2026-12-08). Read after the field is placed (its group's tab is parented
    // last), and again if it moves.
    property bool infoValue: false
    function placeInfo() {
        infoValue = !editable && ApplicationInfo.sidebarInInfoTab(field);
    }
    onParentChanged: Qt.callLater(placeInfo)
    onEditableChanged: Qt.callLater(placeInfo)
    // A value the program derived, not one the file states (a table's symbol for one the file leaves out): read-only, and
    // still text to select and copy.
    property bool derived: false
    readonly property color valueColor: derived || infoValue ? EaStyle.Colors.textReadOnly : EaStyle.Colors.textEditable
    Binding {
        target: field
        property: "color"
        value: field.richShown || field.cutShown ? "transparent" : field.valueColor
        // A disabled field keeps the base disabled ink, wherever its Info or derived state.
        when: (field.infoValue || field.derived || field.richShown || field.cutShown) && !field.warned && field.enabled
    }
    // A read-only value drawn as rich text (a magnetic group's symbol with its subscripts and primes); the field's own
    // text stays under it, unseen, to select and copy.
    property string richValue: ""
    readonly property bool richShown: richValue !== "" && !editable && !activeFocus && enabled
    // A read-only text longer than its field shows its start and an ellipsis, and the whole text on hover.
    readonly property bool cutShown: accepts === "text" && !editable && !activeFocus && enabled && !warned && !richShown && contentWidth > width - leftPadding - rightPadding + 0.5
    Text {
        objectName: field.objectName !== "" ? `${field.objectName}.rich` : ""
        visible: field.richShown || field.cutShown
        x: field.leftPadding
        y: field.topPadding
        width: field.width - field.leftPadding - field.rightPadding
        height: field.height - field.topPadding - field.bottomPadding
        clip: true
        textFormat: field.richShown ? Text.RichText : Text.PlainText
        text: field.richShown ? field.richValue : field.text
        elide: field.richShown ? Text.ElideNone : Text.ElideRight
        font: field.font
        color: field.valueColor
        horizontalAlignment: field.horizontalAlignment
        verticalAlignment: field.verticalAlignment
    }

    onFieldValueChanged: refusal = ""
    // Its title as every field's: left, inset as a combo box's, ending in "…" (edi ADR-0017 §5).
    Component.onCompleted: {
        FieldTitles.align(field);
        Qt.callLater(placeInfo);
    }
    onAccepted: commit()
    onEditingFinished: commit()

    // Return and leaving the field both commit; the second of the two finds nothing new.
    function commit() {
        if (AppState.holds(field))
            return;
        // Typed back to what it was: nothing to commit, and the field shows its value again.
        if (text === fullValue) {
            text = Qt.binding(() => field.value);
            return;
        }
        ApplicationInfo.commitValueField(() => {
            text = Qt.binding(() => field.value);
        });
    }
}
