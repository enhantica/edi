// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Magnetic reflections, on Extra while a structure with moments is linked to a powder pattern: one row per such
// structure, down to which d its reflections are calculated (the owner, 2026-12-10 and 2026-12-11): nothing magnetic
// is calculated below the d shown, in every mode. Auto derives the d from the magnetic form factors and shows it
// read-only; Manual takes a typed d, as FullProf's DLIM, and starts from the derived one, or the smallest measured d
// when nothing is derived; Full calculates every reflection and shows the smallest d of the measured range, read-only.
// Reflections counts the magnetic reflections each keeps in its reflection list, read-only (the owner, 2026-12-11).
Column {
    id: group

    property ExperimentViewModel experiment: null
    readonly property MagneticReflectionListModel rows: experiment ? experiment.magneticReflections : null
    readonly property var modes: ["auto", "manual", "full"]
    // Whether the group is open on the page and tab in front (CategoryGroup): the counts wait for that.
    property bool contentShown: false
    Binding {
        target: group.rows
        property: "contentShown"
        value: group.contentShown
    }

    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "magneticReflections.list"
        defaultInfoText: qsTr("No linked magnetic structure")
        sourceModel: group.rows

        columnKinds: ["index", "mark", "name", "short", "value", "number"]
        columnTexts: ["", "",
            {
                "role": "structureId"
            }
        ]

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
            AdaptiveLabel {
                horizontalAlignment: Text.AlignHCenter
                key: "magneticReflections.count"
                ToolTip.text: qsTr("The structure's magnetic reflections in the measured range, with the mode and Min d in use")
            }
        }

        delegate: TableRow {
            id: row

            required property string structureId
            required property int colorIndex
            required property string mode
            required property var minD
            required property bool limited
            required property var reflections
            required property var reflectionsAll
            required property bool extracted

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            // The structure's icon in its colour, as the Linked structures table on Main shows it.
            IconCell {
                horizontalAlignment: Text.AlignHCenter
                objectName: `magneticReflections.color.${row.index}`
                icon: ParameterNames.blockIcon("structure", row.colorIndex)
                iconColor: AppColors.structure(row.colorIndex)
                toolTip: qsTr("Calculated pattern color")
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
                        Qt.callLater(() => {
                            if (!rows.setMode(at, token))
                                Session.reportRefusal(Session.project.lastError);
                        });
                    }
                    ToolTip.text: Session.optionTooltip("linked_structure.magnetic_d_min_mode", row.mode)
                }
            }
            TextCell {
                horizontalAlignment: Text.AlignHCenter
                objectName: `magneticReflections.minD.${row.index}`
                uid: "linked_structure.magnetic_d_min"
                accepts: "number"
                // Shown by the dictionary's display rule (four places), in every mode.
                displayed: true
                value: row.minD === undefined || row.minD === null ? "" : Number(row.minD)
                // Auto shows the derived d, read-only; Manual takes a typed one.
                locked: row.mode !== "manual"
                ToolTip.text: row.mode === "manual" && row.extracted ? qsTr("Min d does not apply to Le Bail or Pawley intensities, which are stored and never cut") : row.mode === "manual" ? qsTr("The lowest d calculated for this structure's magnetic reflections, in Å") : row.mode === "full" ? qsTr("Every magnetic reflection is calculated, down to the smallest d of the measured range. Choose Manual to type a d") : !row.limited ? qsTr("Every reflection is calculated: a form factor with a higher term in use falls too slowly to cut, and Le Bail or Pawley intensities come from the pattern. Choose Manual to type a d") : qsTr("Derived from the magnetic form factors: below it every form factor stays under 1 % of its largest value, and nothing magnetic is calculated. Choose Manual to type a d")
                onCommitted: text => group.rows.setMinD(row.index, Number(text))
            }
            // Read-only: how many magnetic reflections the mode and d keep, recounted after each calculation.
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                objectName: `magneticReflections.count.${row.index}`
                text: row.reflections === undefined || row.reflections === null ? "" : row.reflections
                ToolTip.text: row.reflectionsAll === undefined || row.reflectionsAll === null ? "" : qsTr("%1 without a limit").arg(row.reflectionsAll)
            }
        }
    }
}
