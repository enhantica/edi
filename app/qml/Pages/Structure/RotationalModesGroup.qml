// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import edi.app

ModeTable {
    property StructureViewModel structure: null

    tableName: "rotationalModes.list"
    cellPrefix: "rotationalMode"
    amplitudeCellName: "value"
    amplitudePopup: false
    uid: "iso_rotationalmode.value"
    units: "Å"
    modes: structure ? structure.rotationalModes : null
    defaultInfoText: qsTr("No rotational mode")
}
