// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `space_group` (easydiffractionbeta Pages/Model/SideBarBasic/SpaceGroup.qml): the crystal system,
// derived through crysta, then the editable setting — IT number, Hermann–Mauguin name, coordinate
// system code — which always agree with one another.
EaElements.GroupRow {
    id: row
    spacing: AppSizes.inputSpacing

    property StructureViewModel structure: null
    readonly property SpaceGroupViewModel spaceGroup: structure ? structure.spaceGroup : null
    // Four fields side by side, as the base sizes a row's fields.
    readonly property real fieldWidth: (EaStyle.Sizes.sideBarContentWidth - 3 * AppSizes.inputSpacing) / 4

    ValueField {
        objectName: "spaceGroup.crystalSystem"
        // "System" where the whole title does not fit its field: a title is never cut (N1).
        label: crystalTitle.advanceWidth + EaStyle.Sizes.fontPixelSize <= width ? qsTr("Crystal system") : qsTr("System")
        TextMetrics {
            id: crystalTitle
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            text: qsTr("Crystal system")
        }
        editable: false
        // A word, aligned as the names in the boxes beside it.
        horizontalAlignment: TextInput.AlignLeft
        fieldValue: row.spaceGroup ? row.spaceGroup.crystalSystem : ""
    }
    ValueField {
        objectName: "spaceGroup.itNumber"
        uid: "space_group.it_number"
        fieldValue: row.spaceGroup && row.spaceGroup.hasItNumber ? row.spaceGroup.itNumber : ""
        accepts: "integer"
        // The 230 space-group types (the owner, 2026-10-06).
        admits: text => ApplicationInfo.spaceGroupNumberAdmitted(text)
        admitsRule: qsTr("A space-group number is a whole number from 1 to 230")
        clearable: true
        onCommitted: text => ApplicationInfo.spaceGroupNumberCommit(text)
    }
    // The name and the code are picked from crysta's table or typed into the list's search field (the owner,
    // 2026-10-06); a new name or number takes that group's default setting, a new code that setting's name.
    SearchableComboBox {
        objectName: "spaceGroup.nameHM"
        width: row.fieldWidth
        title: Session.label("space_group.name_h_m")
        searchThreshold: 0
        model: row.spaceGroup ? row.spaceGroup.names : []
        currentIndex: row.spaceGroup ? row.spaceGroup.names.indexOf(row.spaceGroup.nameHM) : -1
        displayText: row.spaceGroup ? row.spaceGroup.nameHM : ""
        // The choice goes to the model; the box then follows the model's name again.
        onActivated: index => ApplicationInfo.scientificSelectorChanged(index, 2, () => {
                currentIndex = Qt.binding(() => row.spaceGroup ? row.spaceGroup.names.indexOf(row.spaceGroup.nameHM) : -1);
            })
    }
    SearchableComboBox {
        objectName: "spaceGroup.coordSystemCode"
        width: row.fieldWidth
        title: Session.label("space_group.coord_system_code")
        searchThreshold: 0
        enabled: count > 0
        ToolTip.text: enabled ? "" : qsTr("This space group has no settings to choose from")
        model: row.spaceGroup ? row.spaceGroup.codes : []
        currentIndex: row.spaceGroup ? row.spaceGroup.codes.indexOf(row.spaceGroup.coordSystemCode) : -1
        displayText: row.spaceGroup ? row.spaceGroup.coordSystemCode : ""
        onActivated: index => ApplicationInfo.scientificSelectorChanged(index, 3, () => {
                currentIndex = Qt.binding(() => row.spaceGroup ? row.spaceGroup.codes.indexOf(row.spaceGroup.coordSystemCode) : -1);
            })
    }
}
