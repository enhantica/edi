// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import edi.app

ModeTable {
    id: group

    property StructureViewModel structure: null
    readonly property SymmetryModeListModel magneticModes: structure ? structure.symmetryModes : null

    tableName: "symmetryModes.list"
    cellPrefix: "symmetryMode"
    modeCellName: "name"
    uid: "iso_magneticmode.value"
    units: "μB"
    modes: magneticModes
    defaultInfoText: magneticModes && magneticModes.refusal !== "" ? magneticModes.refusal : qsTr("No symmetry mode")
}
