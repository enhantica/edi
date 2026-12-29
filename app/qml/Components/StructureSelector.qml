// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The structure a table row names, picked from the list its table shares (`options`, ADR-0172). A name that is not in it is
// red until another is picked, and `missingText` says why. An entry with a refusal is greyed, the refusal on hover.
SearchableComboBox {
    id: structureBox

    required property string structureId
    // The entry the row itself names is never refused.
    property bool ownAllowed: false
    property string missingText: ""
    readonly property bool missing: optionPlace < 0
    // What the assistant picks by.
    readonly property var names: options !== null ? options.names : []

    function refusalOf(name: string, refusal: string): string {
        return ownAllowed && name === structureId ? "" : refusal;
    }

    signal picked(string name)

    inTable: true
    horizontalAlignment: Text.AlignLeft
    anchors.verticalCenter: parent?.verticalCenter
    optionName: structureId
    model: options
    textRole: "name"
    currentIndex: optionPlace
    displayText: structureId
    foregroundColor: missing ? EaStyle.Colors.red : _foregroundColor()
    ToolTip.text: missing ? missingText : structureId
    onActivated: index => {
        const name = options.nameAt(index);
        const refusal = refusalOf(name, options.refusalAt(index));
        if (refusal === "")
            picked(name);
        else
            Session.reportRefusal(refusal);
        currentIndex = Qt.binding(() => optionPlace);
    }

    delegate: EaElements.MenuItem {
        id: entry

        required property int index
        required property var model
        readonly property string name: entry.model.name
        // Whether the entry passes the search, read from the name alone (the text may carry colour).
        readonly property bool matching: structureBox.matches(name)
        // Asked for an entry that shows only.
        readonly property string refusal: matching && structureBox.options.refusalRevision >= 0 ? structureBox.refusalOf(name, structureBox.options.refusalAt(structureBox.options.place(name))) : ""

        width: entry.parent !== null ? entry.parent.width : 0
        height: matching ? EaStyle.Sizes.comboBoxHeight : 0
        opacity: matching ? 1 : 0
        font.family: structureBox.listFontFamily
        textFormat: Text.RichText
        elide: structureBox.elide
        text: refusal === "" ? name : `<font color="${EaStyle.Colors.themeForegroundDisabled}">${name}</font>`
        enabled: refusal === ""
        highlighted: structureBox.highlightedIndex === entry.index
        hoverEnabled: structureBox.hoverEnabled
        warned: entry.refusal !== ""
        ToolTip.text: entry.refusal
    }
}
