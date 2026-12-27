// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The structure a table row names, picked from `names`. A name that is not among them is red until another is picked, and
// `missingText` says why. An entry with a text in `refusals` (in the order of `names`) is greyed, the text on hover.
SearchableComboBox {
    id: structureBox

    required property string structureId
    property list<string> names: []
    property list<string> refusals: []
    property string missingText: ""
    readonly property bool missing: names.indexOf(structureId) < 0

    signal picked(string name)

    inTable: true
    horizontalAlignment: Text.AlignLeft
    anchors.verticalCenter: parent?.verticalCenter
    model: names
    currentIndex: names.indexOf(structureId)
    displayText: structureId
    foregroundColor: missing ? EaStyle.Colors.red : _foregroundColor()
    ToolTip.text: missing ? missingText : structureId
    onActivated: index => {
        const refusal = refusals[index] ?? "";
        if (refusal === "")
            picked(names[index]);
        else
            Session.reportRefusal(refusal);
        currentIndex = Qt.binding(() => names.indexOf(structureId));
    }

    delegate: EaElements.MenuItem {
        id: entry

        required property int index
        required property var modelData
        // By name: a typed search lists the entries in an order of its own.
        readonly property string refusal: structureBox.refusals[structureBox.names.indexOf(String(entry.modelData))] ?? ""
        // Whether the entry passes the search, read from the name alone (the text may carry colour).
        readonly property bool matching: structureBox.matches(String(entry.modelData))

        width: entry.parent !== null ? entry.parent.width : 0
        height: matching ? EaStyle.Sizes.comboBoxHeight : 0
        opacity: matching ? 1 : 0
        font.family: structureBox.listFontFamily
        textFormat: Text.RichText
        elide: structureBox.elide
        text: refusal === "" ? String(entry.modelData) : `<font color="${EaStyle.Colors.themeForegroundDisabled}">${entry.modelData}</font>`
        enabled: refusal === ""
        highlighted: structureBox.highlightedIndex === entry.index
        hoverEnabled: structureBox.hoverEnabled
        warned: entry.refusal !== ""
        ToolTip.text: entry.refusal
    }
}
