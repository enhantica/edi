// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Magnetic reflections, on Extra while a structure with moments is linked: one row per such structure, down to which d
// its reflections are calculated (the owner, 2026-12-10 and 2026-12-11). Auto derives the d from the magnetic form
// factors, below which the magnetic scattering is under the counting noise, and shows it read-only; Manual takes a
// typed d, as FullProf's DLIM, and starts from the derived one; Full calculates every reflection and shows the smallest
// d of the measured range, read-only.
Column {
    id: group

    property ExperimentViewModel experiment: null
    readonly property MagneticReflectionListModel rows: experiment ? experiment.magneticReflections : null
    readonly property var modes: ["auto", "manual", "full"]

    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "magneticReflections.list"
        defaultInfoText: qsTr("No linked magnetic structure")
        sourceModel: group.rows

        columnKinds: ["index", "name", "short", "value"]
        columnTexts: ["",
            {
                "role": "structureId"
            }
        ]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "linked_structure.structure_id"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "linked_structure.magnetic_d_min_mode"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "linked_structure.magnetic_d_min"
                withUnits: true
            }
        }

        delegate: TableRow {
            id: row

            required property string structureId
            required property string mode
            required property var minD
            required property bool limited

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `magneticReflections.structureId.${row.index}`
                text: row.structureId
            }
            ComboCell {
                SearchableComboBox {
                    horizontalAlignment: Text.AlignLeft
                    objectName: `magneticReflections.mode.${row.index}`
                    inTable: true
                    anchors.verticalCenter: parent.verticalCenter
                    model: group.modes.map(token => Session.optionLabel("linked_structure.magnetic_d_min_mode", token))
                    currentIndex: group.modes.indexOf(row.mode)
                    onActivated: index => {
                        const at = row.index;
                        const token = group.modes[index];
                        const rows = group.rows;
                        currentIndex = Qt.binding(() => group.modes.indexOf(row.mode));
                        Qt.callLater(() => rows.setMode(at, token));
                    }
                    ToolTip.text: Session.optionTooltip("linked_structure.magnetic_d_min_mode", row.mode)
                }
            }
            TextCell {
                horizontalAlignment: Text.AlignHCenter
                objectName: `magneticReflections.minD.${row.index}`
                uid: "linked_structure.magnetic_d_min"
                accepts: "number"
                // A derived d to the dictionary's four places; a typed one as typed.
                value: row.minD === undefined || row.minD === null ? "" : row.mode === "manual" ? row.minD : Number(row.minD).toFixed(4)
                // Auto shows the derived d, read-only; Manual takes a typed one.
                locked: row.mode !== "manual"
                ToolTip.text: row.mode === "manual" ? qsTr("The lowest d calculated for this structure's magnetic reflections, in Å") : row.mode === "full" ? qsTr("Every magnetic reflection is calculated, down to the smallest d of the measured range. Choose Manual to type a d") : !row.limited ? qsTr("Every reflection is calculated: a form factor with a higher term in use falls too slowly to cut") : qsTr("Derived from the magnetic form factors: below it the magnetic scattering is under the counting noise. Choose Manual to type a d")
                onCommitted: text => group.rows.setMinD(row.index, Number(text))
            }
        }
    }
}
