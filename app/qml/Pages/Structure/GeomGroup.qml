// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle

import edi.app

// `geom`, the bond settings: the minimum distance and the increment over the two sites' covalent radii, side by side
// as the Appearance fields. The bonds crysta finds with them are on Info (BondsGroup.qml).
Column {
    id: group

    property StructureViewModel structure: null

    spacing: AppSizes.groupContentSpacing

    Grid {
        id: grid

        readonly property real fieldWidth: (EaStyle.Sizes.sideBarContentWidth - grid.columnSpacing) / 2

        columns: 2
        columnSpacing: AppSizes.inputSpacing
        rowSpacing: AppSizes.groupContentSpacing

        // Plain editable values, as every other number field of a category (ValueField), so they look editable.
        ValueField {
            objectName: "geom.min_bond_distance_cutoff"
            width: grid.fieldWidth
            uid: "geom.min_bond_distance_cutoff"
            accepts: "number"
            admits: text => Number(text) >= 0
            admitsRule: qsTr("A distance is 0 or more")
            enabled: group.structure !== null
            fieldValue: group.structure ? group.structure.minBondDistance : 0
            onCommitted: text => group.structure.minBondDistance = Number(text)
        }
        ValueField {
            objectName: "geom.bond_distance_inc"
            width: grid.fieldWidth
            uid: "geom.bond_distance_inc"
            accepts: "number"
            enabled: group.structure !== null
            fieldValue: group.structure ? group.structure.bondDistanceIncrement : 0
            onCommitted: text => group.structure.bondDistanceIncrement = Number(text)
        }
    }
}
