// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The phases and their microstructure models as a table, like every other loop of edi (owner, 2026-12-06): one row per
// phase with its structure's coloured icon as Linked structures has it, then Size model · Form · Shape axis · Strain
// model. Form and Shape axis are always there: a shape, a platelet, needle or spheroid, or the frame an import set
// (read-only); an orthorhombic cylinder's axis; else edi's not-applicable "—". The
// row last clicked is the phase whose fields show below the table, the first one at the start.
DataTable {
    id: table

    property ExperimentViewModel experiment: null
    property MicrostructureTableModel rows: null
    // The `.edi` category of the columns, for their headers and the cells' names.
    property string prefix: ""
    // A selector's options by item name.
    property var choiceOptions: ({})

    readonly property var choiceNames: rows ? rows.choiceColumns : []
    readonly property var fieldNames: rows ? rows.columns : []
    // The current row's phase, whose fields show below the table.
    readonly property string currentPhase: rows && count > 0 ? rows.text(Math.max(0, Math.min(currentIndex, count - 1)), "structureId") : ""

    objectName: `${prefix}.list`
    defaultInfoText: qsTr("No phase")
    sourceModel: rows
    clickMarksRow: true
    columnKinds: ["index", "mark", "name"].concat(choiceNames.map(() => "text")).concat(fieldNames.map(() => "value"))

    header: EaComponents.ListViewHeader {
        EaComponents.ListViewLabel {
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
        }
        EaComponents.ListViewLabel {
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
        }
        HeaderLabel {
            horizontalAlignment: Text.AlignLeft
            uid: "microstructure.structure_id"
        }
        Repeater {
            model: table.choiceNames
            // Form is no dictionary item, so its header reads its label by key.
            delegate: HeaderLabel {
                required property string modelData
                horizontalAlignment: Text.AlignLeft
                uid: modelData === "form" ? "" : `${modelData === "shape_axis" ? "microstructure_shape" : "microstructure"}.${modelData}`
                key: modelData === "form" ? "microstructure.form" : uid
                toolTipText: modelData === "form" ? qsTr("A crystallite shape's shape, a uniaxial size's platelet, needle or spheroid, or the frame an import set") : ""
            }
        }
        Repeater {
            model: table.fieldNames
            delegate: HeaderLabel {
                required property string modelData
                horizontalAlignment: Text.AlignRight
                uid: `${table.prefix}.${modelData}`
                withUnits: true
                variant: table.experiment ? table.experiment.beamModeToken : ""
            }
        }
    }

    delegate: TableRow {
        id: row

        required property string structureId
        required property int colorIndex
        required property var choices
        required property var cells

        EaComponents.ListViewLabel {
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            marksCurrentRow: true
            text: row.index + 1
        }
        IconCell {
            horizontalAlignment: Text.AlignHCenter
            objectName: `${table.prefix}.color.${row.index}`
            icon: ParameterNames.categoryIcon("linked_structure", "")
            iconColor: AppColors.structure(row.colorIndex)
            toolTip: qsTr("Calculated pattern color")
        }
        EaComponents.ListViewLabel {
            objectName: `${table.prefix}.structureId.${row.index}`
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignLeft
            text: row.structureId
        }
        // A refused choice keeps the old one and says why, as the other selectors do.
        Repeater {
            model: table.choiceNames
            delegate: ComboCell {
                id: choice

                required property string modelData
                // The item the cell sets: the column's, or for Form the one this row's model has.
                readonly property string itemName: modelData === "form" ? (row.choices.form_item ?? "") : modelData
                readonly property OptionListModel options: table.choiceOptions[itemName] ?? null
                // The tokens this row may take, when the row lists them (a phase's shapes), else every option.
                readonly property var allowed: row.choices[`${modelData}_options`] ?? null
                readonly property string token: row.choices[modelData] ?? ""
                readonly property string category: itemName === "shape" || itemName === "shape_axis" ? "microstructure_shape" : "microstructure"

                // An option's words: the selector's own list, else the dictionary's label of the token.
                function labelOf(value: string): string {
                    if (itemName === "" || value === "")
                        return "";  // no form or axis: the cell shows "—"
                    return options ? options.labelOf(value) : Session.optionLabel(`${category}.${itemName}`, value);
                }

                // A size model with no form or axis: edi's not-applicable sign, as Linked structures' weight fraction.
                EaElements.Label {
                    objectName: `${table.prefix}.${choice.modelData}.none.${row.index}`
                    visible: choice.token === "" && (choice.modelData === "form" || choice.modelData === "shape_axis")
                    anchors.verticalCenter: parent.verticalCenter
                    text: "—"
                    color: EaStyle.Colors.themeForegroundMinor
                    HoverHandler {
                        id: noFormHover
                    }
                    ToolTip.visible: noFormHover.hovered
                    ToolTip.text: choice.modelData === "form" ? qsTr("This size model has no form") : qsTr("This size model has no axis")
                }

                // A Uniaxial's axis, typed as [hkl] (owner, 2026-12-06).
                EaElements.TextField {
                    objectName: `${table.prefix}.${choice.modelData}.axis.${row.index}`
                    readonly property bool typed: row.choices[`${choice.modelData}_typed`] ?? false
                    visible: typed
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    text: choice.token
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("The axis of the uniaxial size, as [001] or [1 -1 0]")
                    onEditingFinished: {
                        if (text === choice.token)
                            return;
                        const refusal = table.experiment.selectMicrostructure(row.structureId, "axis", text);
                        if (refusal !== "") {
                            text = Qt.binding(() => choice.token);
                            Session.reportRefusal(refusal);
                        }
                    }
                }

                SearchableComboBox {
                    id: box

                    objectName: `${table.prefix}.${choice.modelData}.${row.index}`
                    inTable: true
                    visible: choice.token !== "" && !(row.choices[`${choice.modelData}_typed`] ?? false)
                    // An import's law shows what it is, never a choice (owner, 2026-12-06).
                    enabled: !(row.choices[`${choice.modelData}_readonly`] ?? false)
                    indicator.visible: enabled
                    horizontalAlignment: Text.AlignLeft
                    anchors.verticalCenter: parent.verticalCenter
                    model: choice.allowed !== null ? choice.allowed.map(token => ({
                                "token": token,
                                "label": choice.labelOf(token)
                            })) : choice.options
                    textRole: "label"
                    valueRole: "token"
                    currentIndex: choice.allowed !== null ? choice.allowed.indexOf(choice.token) : choice.options ? choice.options.indexOf(choice.token) : -1
                    displayText: choice.labelOf(choice.token)
                    onActivated: index => {
                        const refusal = table.experiment.selectMicrostructure(row.structureId, choice.itemName, currentValue);
                        if (refusal !== "") {
                            currentIndex = Qt.binding(() => choice.allowed !== null ? choice.allowed.indexOf(choice.token) : choice.options ? choice.options.indexOf(choice.token) : -1);
                            Session.reportRefusal(refusal);
                        }
                    }
                }
            }
        }
        Repeater {
            model: table.fieldNames
            delegate: ParameterCell {
                required property int index
                required property string modelData

                columnAlignment: Text.AlignRight
                objectName: `${table.prefix}.${modelData}.${row.index}`
                item: row.cells[index] ?? null
                enabled: item !== null
            }
        }
    }
}
