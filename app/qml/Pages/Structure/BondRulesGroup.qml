// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `geom_bond_rule`: one row per element pair of the structure. A row starts at the automatic
// range, shown in the minor colour as a calculated value is; an edited row is the pair's own rule, in full ink, and its
// reset returns the pair to the automatic rule. Each edit is one Undo step.
Column {
    id: group

    property StructureViewModel structure: null
    readonly property var pairs: structure ? structure.bondPairs : []

    spacing: AppSizes.groupContentSpacing

    DataTable {
        id: table

        objectName: "geom.bondRules"
        defaultInfoText: qsTr("No atoms, so no element pairs.")
        sourceModel: group.pairs
        // Columns that do not fit scroll, the pair of elements kept in view (ADR-0103).
        scrollsInSidebar: true
        pinnedColumns: 3

        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        columnKinds: ["index", "short", "short", "number", "number", "control", "control"]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "geom_bond_rule.element_1"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "geom_bond_rule.element_2"
            }
            HeaderLabel {
                uid: "geom_bond_rule.min_distance"
                withUnits: true
            }
            HeaderLabel {
                uid: "geom_bond_rule.max_distance"
                withUnits: true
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

        delegate: TableRow {
            id: row

            required property var modelData

            function commit(minDistance: real, maxDistance: real, enabled: bool) {
                if (group.structure)
                    Session.reportRefusal(group.structure.setBondRule(row.modelData.element1, row.modelData.element2, minDistance, maxDistance, enabled));
            }

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            CellLabel {
                objectName: `geom.bondRules.element1.${row.index}`
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.modelData.element1
            }
            CellLabel {
                objectName: `geom.bondRules.element2.${row.index}`
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.modelData.element2
            }
            TextCell {
                objectName: `geom.bondRules.minDistance.${row.index}`
                horizontalAlignment: Text.AlignHCenter
                uid: "geom_bond_rule.min_distance"
                value: row.modelData.minDistance
                accepts: "number"
                minored: !row.modelData.overridden
                onCommitted: text => row.commit(Number(text), row.modelData.maxDistance, row.modelData.enabled)
            }
            TextCell {
                objectName: `geom.bondRules.maxDistance.${row.index}`
                horizontalAlignment: Text.AlignHCenter
                uid: "geom_bond_rule.max_distance"
                value: row.modelData.maxDistance
                accepts: "number"
                minored: !row.modelData.overridden
                onCommitted: text => row.commit(row.modelData.minDistance, Number(text), row.modelData.enabled)
            }
            // Off: the pair is not bonded at all.
            EnableToggle {
                // No box in a table row, only the icon or text (the owner, 2026-12-08).
                background: Item {}
                horizontalAlignment: Text.AlignHCenter
                objectName: `geom.bondRules.enabled.${row.index}`
                on: row.modelData.enabled
                ToolTip.text: row.modelData.enabled ? qsTr("Do not bond this pair") : qsTr("Bond this pair")
                onClicked: row.commit(row.modelData.minDistance, row.modelData.maxDistance, !row.modelData.enabled)
            }
            EaComponents.ListViewButton {
                horizontalAlignment: Text.AlignHCenter
                objectName: `geom.bondRules.reset.${row.index}`
                enabled: row.modelData.overridden
                fontIcon: "ed:undo"
                background: Item {}
                ToolTip.text: qsTr("Reset to the automatic rule (%1 to %2 Å)").arg(Session.display("geom_bond_rule.min_distance", row.modelData.automaticMin)).arg(Session.display("geom_bond_rule.max_distance", row.modelData.automaticMax))
                onClicked: Session.reportRefusal(group.structure.resetBondRule(row.modelData.element1, row.modelData.element2))
            }
        }
    }
}
