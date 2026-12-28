// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `constraint`: each constraint as declared, `<alias> = <expression>`, editable as text; a disabled one
// stays in the project, is not applied, and shows its id and expression disabled. Enable or disable, then remove, at the row's end; append and
// duplicate below, as the aliases. A loop in `.edi`, so a table.
Column {
    id: group
    objectName: "relations.constraints"

    property AnalysisViewModel analysis: null
    readonly property ConstraintListModel constraints: analysis ? analysis.constraints : null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        id: table
        objectName: "constraints.list"
        defaultInfoText: qsTr("No constraints")
        sourceModel: group.constraints

        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        columnKinds: ["index", "name", "name", "control", "control"]
        pitchedButtons: true
        columnTexts: ["",
            {
                "role": "id",
                "edited": true
            },
            {
                "role": "expression",
                "edited": true
            }
        ]
        // Widths from column types, not rows (ADR-0103 rule 4): the constrained parameter, then its expression.

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "constraint.id"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "constraint.expression"
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
        }

        delegate: EntryRow {
            id: row

            // The roles by the model: `id` cannot be a property name.
            required property var model

            entries: group.constraints
            fields: [idCell, expressionCell]
            firstField: expressionCell

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            TextCell {
                id: idCell
                entryRow: row
                entryRole: "id"
                objectName: `constraint.id.${row.index}`
                horizontalAlignment: Text.AlignLeft
                // A disabled constraint's id and expression cells are both disabled.
                enabled: row.model.enabled
                color: row.model.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundMinor
                value: row.model.id
            }
            TextCell {
                id: expressionCell
                entryRow: row
                entryRole: "expression"
                objectName: `constraint.expression.${row.index}`
                horizontalAlignment: Text.AlignLeft
                enabled: row.model.enabled
                color: row.model.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundMinor
                value: row.model.expression
            }
            EnableToggle {
                // No box in a table row, only the icon or text (the owner, 2026-12-08).
                background: Item {}
                horizontalAlignment: Text.AlignHCenter
                objectName: `constraint.enabled.${row.index}`
                on: row.model.enabled
                ToolTip.text: row.model.enabled ? qsTr("Disable this constraint") : qsTr("Enable this constraint")
                enabled: !row.waiting
                onClicked: group.constraints.switchRow(row.index, !row.model.enabled)
            }
            EaComponents.ListViewButton {
                horizontalAlignment: Text.AlignHCenter
                objectName: `constraint.remove.${row.index}`
                fontIcon: "ed:fit-skipped-or-superseded"
                background: Item {}
                ToolTip.text: qsTr("Remove this constraint")
                onClicked: Session.reportRefusal(group.constraints.remove(row.index))
            }
        }
    }

    EntryNotes {
        id: notes
        objectName: "constraints.problem"
        page: AppState.Page.Analysis
        entries: group.constraints
        table: table
    }
    Connections {
        target: group.constraints
        function onRefused(reason) {
            Session.reportRefusal(reason);
        }
    }

    Row {
        id: buttons

        // Whole labels where the longer fits beside its icon, else the short ones, the same on both buttons (no label
        // runs out of its button).
        readonly property bool wholeLabels: labelMetrics.advanceWidth + EaStyle.Sizes.fontPixelSize * 4 <= appendButton.width
        TextMetrics {
            id: labelMetrics
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            text: qsTr("Duplicate selected constraint")
        }

        spacing: EaStyle.Sizes.fontPixelSize

        EaElements.SideBarButton {
            id: appendButton
            objectName: "constraints.append"
            fontIcon: "ed:add-an-item"
            text: buttons.wholeLabels ? qsTr("Add constraint") : qsTr("Add")
            enabled: group.constraints !== null && group.constraints.addBlocked === ""
            ToolTip.text: group.constraints && group.constraints.addBlocked !== "" ? group.constraints.addBlocked : buttons.wholeLabels ? "" : qsTr("Add a constraint")
            onClicked: notes.add()
        }
        EaElements.SideBarButton {
            objectName: "constraints.duplicate"
            enabled: table.currentIndex >= 0 || (group.constraints && group.constraints.count > 0)
            fontIcon: "ed:duplicate-an-item"
            text: buttons.wholeLabels ? qsTr("Duplicate selected constraint") : qsTr("Duplicate")
            ToolTip.text: enabled ? "" : qsTr("Nothing to duplicate: add a constraint first")
            onClicked: group.constraints.duplicateRow(table.chosenRow)
        }
    }
}
