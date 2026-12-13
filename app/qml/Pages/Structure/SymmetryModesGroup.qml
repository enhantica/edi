// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import edi.app

Column {
    id: group

    property StructureViewModel structure: null
    readonly property SymmetryModeListModel magneticModes: structure ? structure.symmetryModes : null

    spacing: AppSizes.groupContentSpacing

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
