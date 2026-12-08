// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import edi.app

ModeTable {
    id: group

    property StructureViewModel structure: null
    property string modeType: "displacive"

    tableName: `distortionModes.${modeType}.list`
    cellPrefix: `distortionMode.${modeType}`
    uid: `iso_${modeType}mode.value`
    units: modeType === "displacive" ? "Å" : ""
    showsSites: modeType !== "strain"
    modes: !structure ? null : modeType === "occupancy" ? structure.occupancyModes : modeType === "strain" ? structure.strainModes : structure.displaciveModes
}
