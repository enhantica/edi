// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `geom`, the bond settings: the minimum distance and the bond length margin over the two sites' covalent radii, side
// by side as the Appearance fields, then the rule of each element pair (BondRulesGroup.qml). The bonds crysta finds with
// them are on Info (BondsGroup.qml).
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

        EaElements.ParamTextField {
            id: minimum

            objectName: "geom.min_bond_distance_cutoff"
            width: grid.fieldWidth
            enabled: group.structure !== null
            parameter: ({
                    "value": group.structure ? group.structure.minBondDistance : 0,
                    "error": 0,
                    "enabled": true,
                    "fittable": false,
                    "fit": false,
                    "name": "min_bond_distance_cutoff",
                    "shortPrettyName": Session.label("geom.min_bond_distance_cutoff"),
                    "units": Session.units("geom.min_bond_distance_cutoff")
                })

            // A negative or unreadable distance leaves the cutoff as it was; the field shows the held value again.
            function commit() {
                // An unchanged distance asks for nothing, so an earlier refusal is not this one's.
                Session.project?.forgetLastError();
                if (group.structure)
                    group.structure.minBondDistance = Number(text);
                text = Qt.binding(() => minimum.value);
                Session.reportRefusal(Session.project?.lastError ?? "");
            }

            Component.onCompleted: FieldTitles.align(minimum)
            onAccepted: commit()
            onEditingFinished: commit()
        }
        EaElements.ParamTextField {
            id: increment

            objectName: "geom.bond_distance_inc"
            width: grid.fieldWidth
            enabled: group.structure !== null
            parameter: ({
                    "value": group.structure ? group.structure.bondDistanceIncrement : 0,
                    "error": 0,
                    "enabled": true,
                    "fittable": false,
                    "fit": false,
                    "name": "bond_distance_inc",
                    "shortPrettyName": Session.label("geom.bond_distance_inc"),
                    "units": Session.units("geom.bond_distance_inc")
                })

            ToolTip.text: Session.tooltip("geom.bond_distance_inc") + "\n" + Session.description("geom.bond_distance_inc")

            function commit() {
                // An unchanged distance asks for nothing, so an earlier refusal is not this one's.
                Session.project?.forgetLastError();
                if (group.structure)
                    group.structure.bondDistanceIncrement = Number(text);
                text = Qt.binding(() => increment.value);
                Session.reportRefusal(Session.project?.lastError ?? "");
            }

            Component.onCompleted: FieldTitles.align(increment)
            onAccepted: commit()
            onEditingFinished: commit()
        }
    }

    BondRulesGroup {
        structure: group.structure
    }
}
