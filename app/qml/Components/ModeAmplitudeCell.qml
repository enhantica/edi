// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import edi.app

Loader {
    id: cell

    required property string cellName
    required property ParameterItem itemParameter
    required property real amplitude
    required property real uncertainty
    required property string shortName
    required property string uid
    required property string units
    property bool popupAllowed: true
    property int columnAlignment: Text.AlignRight

    height: parent ? parent.height : 0
    sourceComponent: itemParameter ? parameterEditor : heldValue

    Component {
        id: parameterEditor

        ParameterCell {
            objectName: cell.cellName
            item: cell.itemParameter
            significantDigits: 5
            columnAlignment: cell.columnAlignment
        }
    }

    Component {
        id: heldValue

        DerivedCell {
            objectName: cell.cellName
            shownValue: NumberText.parameter(cell.amplitude, cell.uncertainty, 5)
            clickOpensMenu: cell.popupAllowed && shownValue !== "" && shownValue !== "—"
            fullValue: NumberText.plainFull(cell.amplitude)
            uncertainty: cell.uncertainty > 0 ? NumberText.error(cell.uncertainty, 0, cell.amplitude) : ""
            uid: cell.uid
            fittable: false
            shortName: cell.shortName
            derivedName: Session.label(cell.uid)
            derivedUnits: cell.units
            columnAlignment: cell.columnAlignment
        }
    }
}
