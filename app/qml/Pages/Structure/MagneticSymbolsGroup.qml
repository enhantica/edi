// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// A Magnetic structure's derived symbols on Info (edi ADR-0078, ADR-0118): the UNI symbol, the OG number and name, the
// OG setting and the point group (UNI symbol, Litvin number), read only and saved as the dictionary's
// `_space_group_magn` items. A symbol the file does not state shows crysta's table value greyed, as derived; never
// blank where the table has one (the owner, 2026-11-30), and a dash where it has none: crysta's table gives no UNI
// symbol for about a third of the groups and no Litvin number at all (the owner, 2026-12-11).
Grid {
    id: group

    property StructureViewModel structure: null
    readonly property var magnetic: structure ? structure.magneticGroup : ({})
    readonly property real fieldWidth: (EaStyle.Sizes.sideBarContentWidth - 2 * AppSizes.inputSpacing) / 3
    // What the file states, else what the program derives from crysta's table, greyed (edi ADR-0118).
    function shown(stated: var, table: var): string {
        return (stated ?? "") !== "" ? stated : (table ?? "") !== "" ? table : "—";
    }
    function derivedOnly(stated: var, table: var): bool {
        return (stated ?? "") === "";
    }
    // A symbol with its subscripts and primes: right after the lattice letter a subscript names the lattice (P_2a,
    // P_I), elsewhere it is a screw axis's digit (2_1, so P4_2bc keeps its glides).
    function symbolText(symbol: string): string {
        if (symbol === "—")
            return "";
        const escaped = symbol.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
        return escaped.replace(/^([A-Z])_([0-9]?[A-Za-z])/, "$1<sub>$2</sub>").replace(/_([0-9])/g, "<sub>$1</sub>").replace(/'/g, "′");
    }

    columns: 3
    columnSpacing: AppSizes.inputSpacing
    rowSpacing: AppSizes.inputSpacing

    ValueField {
        objectName: "magneticSymbols.nameUni"
        width: group.fieldWidth
        uid: "space_group_magn.name_uni"
        editable: false
        fieldValue: group.shown(group.magnetic.name_uni, group.magnetic.table_name_uni)
        richValue: group.symbolText(fieldValue)
        derived: group.derivedOnly(group.magnetic.name_uni, group.magnetic.table_name_uni)
    }
    ValueField {
        objectName: "magneticSymbols.numberOg"
        width: group.fieldWidth
        uid: "space_group_magn.number_og"
        editable: false
        fieldValue: group.shown(group.magnetic.number_og, group.magnetic.table_number_og)
        derived: group.derivedOnly(group.magnetic.number_og, group.magnetic.table_number_og)
    }
    ValueField {
        objectName: "magneticSymbols.nameOg"
        width: group.fieldWidth
        uid: "space_group_magn.name_og"
        editable: false
        fieldValue: group.shown(group.magnetic.name_og, group.magnetic.table_name_og)
        richValue: group.symbolText(fieldValue)
        derived: group.derivedOnly(group.magnetic.name_og, group.magnetic.table_name_og)
    }
    ValueField {
        objectName: "magneticSymbols.pointGroupUni"
        width: group.fieldWidth
        uid: "space_group_magn.point_group_name_uni"
        editable: false
        fieldValue: group.shown(group.magnetic.point_group_name_uni, group.magnetic.table_point_group_name_uni)
        richValue: group.symbolText(fieldValue)
        derived: group.derivedOnly(group.magnetic.point_group_name_uni, group.magnetic.table_point_group_name_uni)
    }
    ValueField {
        objectName: "magneticSymbols.ogSetting"
        width: group.fieldWidth
        label: qsTr("OG setting")
        editable: false
        fieldValue: group.shown(group.magnetic.og_setting, group.magnetic.table_og_setting)
        derived: group.derivedOnly(group.magnetic.og_setting, group.magnetic.table_og_setting)
    }
    ValueField {
        objectName: "magneticSymbols.pointGroupLitvin"
        width: group.fieldWidth
        uid: "space_group_magn.point_group_number_litvin"
        editable: false
        fieldValue: group.shown(group.magnetic.point_group_number_litvin, "")
        derived: group.derivedOnly(group.magnetic.point_group_number_litvin, "")
    }
}
