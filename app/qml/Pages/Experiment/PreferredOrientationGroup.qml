// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `preferred_orientation` (March–Dollase, constant wavelength): the structure it corrects, with its icon and colour as in
// Linked structures and picked from the experiment's linked structures, the texture axis [h k l], r and the random
// fraction; at most one row for each structure.
Column {
    id: group

    property ExperimentViewModel experiment: null
    readonly property PrefOrientListModel rows: experiment ? experiment.preferredOrientation : null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "preferredOrientation.list"
        defaultInfoText: qsTr("No preferred orientation")
        sourceModel: group.rows

        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        columnKinds: ["index", "mark", "name", "short", "short", "short", "value", "value", "control"]
        // Widths from column types, not rows (ADR-0103 rule 4): an id or label, then values.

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
                uid: "preferred_orientation.structure_id"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "preferred_orientation.index_h"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "preferred_orientation.index_k"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "preferred_orientation.index_l"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "preferred_orientation.march_r"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "preferred_orientation.march_random_fract"
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
        }

        delegate: TableRow {
            id: row

            required property string structureId
            required property int colorIndex
            required property int indexH
            required property int indexK
            required property int indexL
            required property ParameterItem marchR
            required property ParameterItem marchRandomFract

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            IconCell {
                horizontalAlignment: Text.AlignHCenter
                objectName: `preferredOrientation.color.${row.index}`
                icon: ParameterNames.blockIcon("structure", row.colorIndex)
                iconColor: AppColors.structure(row.colorIndex)
                toolTip: qsTr("Calculated pattern color")
            }
            ComboCell {
                StructureSelector {
                    objectName: `preferredOrientation.structureId.${row.index}`
                    structureId: row.structureId
                    names: group.rows ? group.rows.structureNames : []
                    // Its own structure stays open to the row.
                    refusals: names.map((name, index) => name === row.structureId ? "" : group.rows.structureRefusals[index] ?? "")
                    missingText: qsTr("This experiment has no linked structure '%1'; pick one of its linked structures").arg(row.structureId)
                    onPicked: name => {
                        if (!group.rows.setStructureId(row.index, name))
                            Session.reportRefusal(Session.project.lastError);
                    }
                }
            }
            TextCell {
                horizontalAlignment: Text.AlignHCenter
                objectName: `preferredOrientation.indexH.${row.index}`
                value: row.indexH
                accepts: "integer"
                onCommitted: text => group.rows.setIndex(row.index, "h", Number(text))
            }
            TextCell {
                horizontalAlignment: Text.AlignHCenter
                objectName: `preferredOrientation.indexK.${row.index}`
                value: row.indexK
                accepts: "integer"
                onCommitted: text => group.rows.setIndex(row.index, "k", Number(text))
            }
            TextCell {
                horizontalAlignment: Text.AlignHCenter
                objectName: `preferredOrientation.indexL.${row.index}`
                value: row.indexL
                accepts: "integer"
                onCommitted: text => group.rows.setIndex(row.index, "l", Number(text))
            }
            ParameterCell {
                columnAlignment: Text.AlignHCenter
                objectName: `preferredOrientation.marchR.${row.index}`
                item: row.marchR
            }
            ParameterCell {
                columnAlignment: Text.AlignHCenter
                objectName: `preferredOrientation.marchRandomFract.${row.index}`
                item: row.marchRandomFract
            }
            EaComponents.ListViewButton {
                horizontalAlignment: Text.AlignHCenter
                objectName: `preferredOrientation.remove.${row.index}`
                fontIcon: "ed:fit-skipped-or-superseded"
                background: Item {}
                ToolTip.text: qsTr("Remove this row")
                onClicked: Session.reportRefusal(group.rows.remove(row.index))
            }
        }
    }

    EaElements.SideBarButton {
        objectName: "preferredOrientation.append"
        wide: true  // the row to itself, as the original's append actions fill theirs
        enabled: group.rows !== null && group.rows.canAppend
        fontIcon: "ed:add-an-item"
        text: qsTr("Add preferred orientation")
        ToolTip.text: enabled ? "" : qsTr("Every linked structure has its preferred orientation already: link another structure first")
        onClicked: Session.reportRefusal(group.rows.append())
    }
}
