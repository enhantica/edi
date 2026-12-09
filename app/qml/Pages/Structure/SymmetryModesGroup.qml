// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Elements as EaElements

import edi.app

Column {
    id: group

    property StructureViewModel structure: null
    readonly property SymmetryModeListModel magneticModes: structure ? structure.symmetryModes : null

    spacing: AppSizes.groupContentSpacing

    Row {
        visible: group.magneticModes !== null && group.magneticModes.species.length > 0
        spacing: AppSizes.groupContentSpacing

        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Fit modes moving")
        }
        Repeater {
            model: group.magneticModes ? group.magneticModes.species : []
            delegate: EaElements.CheckBox {
                required property string modelData
                required property int index

                objectName: `symmetryModes.species.${index}`
                text: modelData
                checkState: {
                    const species = group.magneticModes ? group.magneticModes.species : [];
                    const state = species.length > 0 ? group.magneticModes.speciesFree(modelData) : 0;
                    return state === 2 ? Qt.Checked : state === 1 ? Qt.PartiallyChecked : Qt.Unchecked;
                }
                onToggled: {
                    const refusal = group.magneticModes.setSpeciesFree(modelData, checkState !== Qt.Unchecked);
                    if (refusal !== "")
                        Session.reportRefusal(refusal);
                }
                ToolTip.text: qsTr("Free or fix the amplitude of every magnetic mode on %1").arg(modelData)
            }
        }
    }

    ModeTable {
        tableName: "symmetryModes.list"
        cellPrefix: "symmetryMode"
        modeCellName: "name"
        uid: "iso_magneticmode.value"
        units: "μB"
        modes: group.magneticModes
        defaultInfoText: group.magneticModes && group.magneticModes.refusal !== "" ? group.magneticModes.refusal : qsTr("No symmetry mode")
    }
}
