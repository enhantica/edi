// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import edi.app

Loader {
    id: cell

    required property string cellName
    required property ParameterItem itemParameter
    required property real total
    required property real totalUncertainty
    required property string uid
    required property string units
    property int columnAlignment: Text.AlignRight

    height: parent ? parent.height : 0
    sourceComponent: itemParameter ? parameterEditor : groupTotal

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
        id: groupTotal

        DerivedCell {
            objectName: cell.cellName
            shownValue: NumberText.parameter(cell.total, cell.totalUncertainty, 5)
            fullValue: NumberText.plainFull(cell.total)
            uncertainty: cell.totalUncertainty > 0 ? NumberText.error(cell.totalUncertainty, 0, cell.total) : ""
            uid: cell.uid
            fittable: false
            derivedName: qsTr("total amplitude")
            derivedUnits: cell.units
            columnAlignment: cell.columnAlignment
            ToolTip.text: qsTr("The root of the sum of the squared amplitudes of this irrep's modes")
        }
    }
}
