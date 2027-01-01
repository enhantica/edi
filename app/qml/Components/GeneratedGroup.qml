// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import Qt.labs.qmlmodels

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The group the app makes for a category no designed group shows (edi ADR-0017 §3): from the dictionary and the
// block's text, with the shared components, a loop as the shared table and single items as labelled fields.
// Output categories are shown, never edited; an input value's edit is the block's text with it, applied as the Text
// tab applies an edit.
Column {
    id: group

    // The block's text, read while the group is open, and the categoryData.
    property BlockText source: null
    property string categoryId: ""
    // Why the last edit was refused.
    property string refusal: ""
    // What this group says of it: nothing when the project has shown it itself.
    readonly property string ownRefusal: Session.project !== null ? Session.project.notYetShown(refusal) : refusal

    // A calculated choice or flag as the words it means: the option's label, or Yes and No.
    function readoutText(column: int, token: string): string {
        const options = categoryData.options[column] ?? null;
        return options ? options.labelOf(token) : token === "true" ? qsTr("Yes") : token === "false" ? qsTr("No") : token;
    }
    // A calculated number in its item's format, an R factor in per cent; a count as it is.
    function outputText(column: int, name: string, kind: string, text: string): string {
        if (!categoryData.output || kind !== "number" || text === "" || categoryData.isCount(column) || !isFinite(Number(text)))
            return text;
        return Session.display(`${group.categoryId}.${name}`, Number(text));
    }
    // An ID or a label is a name, also where its item is a whole number.
    function showsNumber(name: string, kind: string): bool {
        return kind === "number" && !/(^|_)(id|label)$/.test(name);
    }
    function apply(row: int, name: string, value: string) {
        ApplicationInfo.applyGeneratedCategory(row, name, value);
    }

    spacing: AppSizes.groupContentSpacing
    width: EaStyle.Sizes.sideBarContentWidth

    GeneratedCategory {
        id: categoryData
        source: group.source
        categoryId: group.categoryId
    }

    // Single items: labelled fields, up to four a row; with programItemsOnly, only the items the program writes.
    property bool programItemsOnly: false
    function itemShown(name: string): bool {
        return !programItemsOnly || categoryData.setByProgram.includes(name);
    }
    Grid {
        id: fields

        readonly property int shownCount: categoryData.names.filter(name => group.itemShown(name)).length
        visible: !categoryData.loop
        columns: Math.min(4, Math.max(1, shownCount))
        columnSpacing: AppSizes.inputSpacing
        rowSpacing: AppSizes.groupContentSpacing

        // Each item in the control its dictionary type asks for: a selector, a check box, or a field taking a number
        // or a text.
        Repeater {
            model: categoryData.loop ? [] : categoryData.names
            delegate: Loader {
                id: field

                required property int index
                required property string modelData
                readonly property string kind: categoryData.kinds[index] ?? "text"
                // CIF's "?" (not known) shows as an empty field (the owner, 2026-12-08).
                readonly property string value: categoryData.rowCount > 0 && categoryData.value(0, index) !== "?" ? categoryData.value(0, index) : ""
                readonly property bool editable: !categoryData.output && !categoryData.setByProgram.includes(modelData) && group.source !== null && group.source.file !== ""

                visible: group.itemShown(modelData)
                active: visible
                width: (EaStyle.Sizes.sideBarContentWidth - (fields.columns - 1) * AppSizes.inputSpacing) / fields.columns
                sourceComponent: kind === "readout" ? readoutField : kind === "choice" ? choiceField : kind === "flag" ? flagField : valueField

                Component {
                    id: choiceField
                    SelectorField {
                        objectName: `generated.${group.categoryId}.${field.modelData}`
                        options: categoryData.options[field.index] ?? null
                        uid: `${group.categoryId}.${field.modelData}`
                        token: field.value
                        writable: field.editable
                        onSelected: token => group.apply(0, field.modelData, token)
                    }
                }
                Component {
                    id: flagField
                    FlagField {
                        objectName: `generated.${group.categoryId}.${field.modelData}`
                        label: categoryData.labels[field.index] ?? field.modelData
                        checked: field.value === "true"
                        editable: field.editable
                        ToolTip.text: field.editable ? "" : categoryData.output ? qsTr("Calculated by the program, so shown, not edited") : categoryData.setByProgram.includes(field.modelData) ? qsTr("Set by the program, so shown, not edited") : qsTr("Not saved in any project file, so shown, not edited")
                        onToggled: group.apply(0, field.modelData, checked ? "true" : "false")
                    }
                }
                Component {
                    id: readoutField
                    ValueField {
                        objectName: `generated.${group.categoryId}.${field.modelData}`
                        label: categoryData.labels[field.index] ?? field.modelData
                        fieldValue: group.readoutText(field.index, field.value)
                        editable: false
                    }
                }
                Component {
                    id: valueField
                    ValueField {
                        objectName: `generated.${group.categoryId}.${field.modelData}`
                        label: categoryData.labels[field.index] ?? field.modelData
                        unit: categoryData.units[field.index] ?? ""
                        accepts: field.kind === "number" ? "number" : "text"
                        asGiven: categoryData.output || !group.showsNumber(field.modelData, field.kind)
                        fieldValue: group.outputText(field.index, field.modelData, field.kind, field.value)
                        editable: field.editable
                        onCommitted: text => group.apply(0, field.modelData, text)
                    }
                }
            }
        }
    }

    // A loop: the shared table, made only for a loop, so no empty table stands for single items.
    Loader {
        active: categoryData.loop
        width: parent.width
        sourceComponent: Component {
            DataTable {
                id: table

                objectName: `generated.${group.categoryId}.list`
                defaultInfoText: qsTr("No rows")
                sourceModel: categoryData.loop ? categoryData.rows : null
                readOnly: categoryData.output
                // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4): a parameter's
                // value, which the file writes with its uncertainty, a bracketed number, any other a number, a calculated Uiso
                // a displacement as in the Atomic displacement table, a choice a
                // fixed text, a flag (true, false) a short one; a parameter's name and any other value (a symmetry
                // operation, a site's label, an ID) is a name: its own text's width, left, never cut while there is room.
                readonly property var dataKinds: categoryData.cells.map(cell => group.showsNumber(cell.name, cell.kind) ? (cell.parameter && !categoryData.output ? "bracketed" : atomsInCell && cell.name === "u_iso" ? "displacement" : "number") : cell.kind === "choice" || cell.kind === "readout" ? "text" : cell.kind === "flag" ? "short" : "name")
                columnKinds: ["index"].concat(dataKinds)
                // A name's text is its value as written. A selector, a flag and a parameter's name with its icon come with
                // more than their letters: a table with one is measured from its rows.
                columnTexts: [""].concat(categoryData.cells.map((cell, index) => dataKinds[index] !== "name" || cell.kind === "parameter" ? "" : ({
                            role: row => categoryData.value(row, cell.column),
                            edited: !readOnly && group.source !== null && group.source.file !== ""
                        })))
                readonly property bool atomsInCell: group.categoryId === "expanded_atom_site"
                // The atoms in the cell scroll sideways once their numbers are at their shortest, the row number, ID and site
                // kept in view (edi ADR-0103, as Atom sites); the magnetic form factor
                // coefficients keep the row number and the type.
                readonly property bool formFactors: group.categoryId === "atom_type_scat"
                scrollsInSidebar: atomsInCell || formFactors
                narrowsFirst: atomsInCell
                pinnedColumns: atomsInCell ? 3 : formFactors ? 2 : 1
                columnNumbers: {
                    const numbers = {};
                    for (const [index, cell] of categoryData.cells.entries())
                        if (atomsInCell && ["number", "displacement"].includes(dataKinds[index]))
                            numbers[index + 1] = row => {
                                const token = categoryData.value(row, cell.column);
                                return token === "" || !isFinite(Number(token)) ? token : NumberText.compact(Session.display(cell.uid, Number(token)), true);
                            };
                    return numbers;
                }

                header: EaComponents.ListViewHeader {
                    EaComponents.ListViewLabel {
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Repeater {
                        model: categoryData.labels
                        delegate: EaComponents.ListViewLabel {
                            elide: Text.ElideRight
                            required property int index
                            required property string modelData
                            readonly property string units: categoryData.units[index] ?? ""
                            readonly property string description: categoryData.descriptions[index] ?? ""
                            // Aligned as its column's content: numbers right, text left.
                            horizontalAlignment: ["number", "bracketed", "displacement"].includes(table.dataKinds[index]) ? Text.AlignRight : Text.AlignLeft
                            // The label alone, as every table header; its units and what it holds are its tooltip.
                            // A name with an index draws it below the line (FactorText).
                            readonly property string title: modelData
                            fullText: title
                            readonly property bool indexed: FactorText.has(title)
                            textFormat: indexed ? Text.RichText : Text.PlainText
                            text: indexed ? FactorText.rich(title) : title
                            ToolTip.text: [description, units !== "" ? qsTr("Units: %1").arg(units) : ""].filter(t => t !== "").join(" ")
                        }
                    }
                }

                delegate: TableRow {
                    id: row

                    required property list<string> values

                    // A calculated or unsaved table is shown, not edited: no hover tint, as nothing in it is chosen.
                    highlightsHover: !categoryData.output && group.source !== null && group.source.file !== ""

                    EaComponents.ListViewLabel {
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                        marksCurrentRow: true
                        text: row.index + 1
                    }
                    // Each item in the cell its dictionary type asks for: a selector with the dictionary's labels, or
                    // a text cell, a number of a dictionary item a number cell, aligned and written as the dictionary's.
                    Repeater {
                        model: categoryData.cells
                        delegate: DelegateChooser {
                            role: "kind"
                            // A calculated choice or flag, as text (edi ADR-0118).
                            DelegateChoice {
                                roleValue: "readout"
                                TextCell {
                                    required property var modelData
                                    objectName: `generated.${group.categoryId}.${modelData.name}.${row.index}`
                                    horizontalAlignment: Text.AlignHCenter
                                    value: group.readoutText(modelData.column, row.values[modelData.column] ?? "")
                                    readOnly: true
                                }
                            }
                            DelegateChoice {
                                roleValue: "choice"
                                ComboCell {
                                    id: choice

                                    required property var modelData
                                    readonly property bool editable: !categoryData.output && group.source !== null && group.source.file !== ""

                                    SearchableComboBox {
                                        readonly property OptionListModel options: categoryData.options[choice.modelData.column] ?? null

                                        objectName: `generated.${group.categoryId}.${choice.modelData.name}.${row.index}`
                                        inTable: true
                                        horizontalAlignment: Text.AlignLeft
                                        anchors.verticalCenter: parent.verticalCenter
                                        readOnly: !choice.editable
                                        ToolTip.text: choice.editable ? "" : categoryData.output ? qsTr("Calculated by the program, so shown, not edited") : qsTr("Not saved in any project file, so shown, not edited")
                                        model: options
                                        textRole: "label"
                                        valueRole: "token"
                                        currentIndex: options ? options.indexOf(row.values[choice.modelData.column] ?? "") : -1
                                        displayText: currentIndex >= 0 ? currentText : (row.values[choice.modelData.column] ?? "")
                                        onActivated: index => group.apply(row.index, choice.modelData.name, currentValue)
                                    }
                                }
                            }
                            // A calculated cell naming a parameter shows it as the Analysis parameter table does,
                            // with its `.edi` name in the tooltip, and the name itself if no parameter has it now.
                            DelegateChoice {
                                roleValue: "parameter"
                                Item {
                                    id: reference

                                    required property var modelData
                                    readonly property string name: row.values[modelData.column] ?? ""
                                    readonly property string copyText: name
                                    readonly property ParameterItem parameter: Session.project !== null && name !== "" ? Session.project.parameterNamed(name) : null
                                    property int horizontalAlignment: Text.AlignLeft

                                    objectName: `generated.${group.categoryId}.${modelData.name}.${row.index}`
                                    implicitWidth: referenceLine.fullWidth
                                    height: parent ? parent.height : EaStyle.Sizes.tableRowHeight
                                    clip: true

                                    IconLine {
                                        id: referenceLine
                                        anchors.verticalCenter: parent.verticalCenter
                                        maximumWidth: Math.max(1, parent.width)
                                        minimumTextWidth: EaStyle.Sizes.fontPixelSize * 3
                                        textColor: EaStyle.Colors.textReadOnly
                                        segments: reference.parameter !== null ? ParameterNames.segments(reference.parameter) : [
                                            {
                                                "text": reference.name
                                            }
                                        ]
                                    }
                                    HoverHandler {
                                        id: referenceHover
                                    }
                                    EaElements.ToolTip {
                                        text: reference.name
                                        requested: referenceHover.hovered
                                    }
                                }
                            }
                            DelegateChoice {
                                TextCell {
                                    id: generatedCell

                                    required property var modelData
                                    readonly property string token: row.values[modelData.column] ?? ""
                                    // A parameter's value as the file writes it: free, and without the mark that alone says so.
                                    readonly property bool free: modelData.parameter && !categoryData.output && categoryData.isFree(token)
                                    readonly property string cellText: free ? categoryData.withoutFreeMark(token) : token
                                    readonly property bool isNumber: !parameterValue && group.showsNumber(modelData.name, modelData.kind) && cellText !== "" && isFinite(Number(cellText)) && !(categoryData.output && categoryData.isCount(modelData.column))

                                    objectName: `generated.${group.categoryId}.${modelData.name}.${row.index}`
                                    horizontalAlignment: Text.AlignHCenter
                                    accepts: group.showsNumber(modelData.name, modelData.kind) ? "number" : "text"
                                    uid: isNumber ? modelData.uid : ""
                                    displayed: categoryData.output
                                    waitsForWidth: table.narrowsFirst
                                    value: isNumber ? Number(cellText) : cellText
                                    readOnly: categoryData.output || group.source === null || group.source.file === ""
                                    parameterValue: modelData.parameter && !categoryData.output && cellText !== ""
                                    // Bold and green, as in a parameter's own cell.
                                    font.bold: free
                                    Binding on color {
                                        when: generatedCell.free && !generatedCell.warned && !generatedCell.readOnly
                                        value: EaStyle.Colors.textFitted
                                    }
                                    onCommitted: text => group.apply(row.index, modelData.name, free ? categoryData.withFreeMark(text) : text)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    EaElements.Label {
        objectName: `generated.${group.categoryId}.refusal`
        width: parent.width
        visible: group.ownRefusal !== ""
        wrapMode: Text.Wrap
        color: EaStyle.Colors.red
        text: group.ownRefusal
    }
}
