// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Components as EaComponents
import EasyApplication.Gui.Elements as EaElements

import edi.app

Column {
    id: group

    required property string tableName
    required property string cellPrefix
    required property string uid
    property string units: ""
    property string modeCellName: "label"
    property string amplitudeCellName: "amplitude"
    property bool amplitudePopup: true
    property var modes: null
    property string defaultInfoText: qsTr("No mode")
    property bool showsSites: true
    property string parentGroup: ""

    spacing: AppSizes.groupContentSpacing

    function readParentGroup(): void {
        parentGroup = modes && modes.count > 0 ? modes.text(0, "parentGroup") : "";
    }

    onModesChanged: readParentGroup()
    Connections {
        target: group.modes
        function onCountChanged() {
            group.readParentGroup();
        }
        function onDataChanged() {
            group.readParentGroup();
        }
    }

    EaElements.Label {
        visible: group.parentGroup !== ""
        text: qsTr("Parent: %1").arg(group.parentGroup)
    }

    DataTable {
        objectName: group.tableName
        defaultInfoText: group.defaultInfoText
        sourceModel: group.modes

        columnKinds: ["index", "name", "short", "short", group.showsSites ? "short" : 0.001, group.showsSites ? "code" : 0.001, "value"]
        // Narrowed to the shortest whole form of its amplitudes, it scrolls sideways, so the amplitude, its last column, is
        // always reached (edi ADR-0103, as Atom sites).
        scrollsInSidebar: true
        narrowsFirst: true
        columnNumbers: ({
                6: row => {
                    const item = group.modes.item(row, "amplitudeItem");
                    return item ? NumberText.shown(item, 5) : NumberText.parameter(Number(group.modes.text(row, "amplitude")), Number(group.modes.text(row, "uncertainty")), 5);
                }
            })
        columnTexts: ["", "irrep", "mode", "k", group.showsSites ? "site" : "", group.showsSites ? "wyckoff" : "", ""]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            AdaptiveLabel {
                horizontalAlignment: Text.AlignLeft
                key: "header.irrep"
            }
            AdaptiveLabel {
                horizontalAlignment: Text.AlignLeft
                key: "iso_magneticmode.label"
            }
            AdaptiveLabel {
                horizontalAlignment: Text.AlignLeft
                key: "parent_propagation_vector.kxkykz"
            }
            AdaptiveLabel {
                horizontalAlignment: Text.AlignLeft
                key: "expanded_atom_site.atom_site_id"
                visible: group.showsSites
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "atom_site.wyckoff_letter"
                visible: group.showsSites
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: group.uid
            }
        }

        delegate: TableRow {
            id: row

            required property string modeNumber
            required property string mode
            required property string fullName
            required property string irrep
            required property string k
            required property string site
            required property string wyckoff
            required property real irrepTotal
            required property real amplitude
            required property real uncertainty
            required property ParameterItem amplitudeItem

            CellLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.modeNumber || String(row.index + 1)
            }
            CellLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `${group.cellPrefix}.irrep.${row.index}`
                text: row.irrep
                ToolTip.text: isFinite(row.irrepTotal) ? qsTr("Total amplitude: %1").arg(NumberText.parameter(row.irrepTotal, 0, 5)) : ""
            }
            CellLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `${group.cellPrefix}.${group.modeCellName}.${row.index}`
                text: row.mode
                ToolTip.text: row.fullName
            }
            CellLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `${group.cellPrefix}.k.${row.index}`
                text: row.k
                ToolTip.text: text
            }
            CellLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                visible: group.showsSites
                text: row.site
            }
            CellLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignRight
                visible: group.showsSites
                text: row.wyckoff
            }
            ModeAmplitudeCell {
                cellName: `${group.cellPrefix}.${group.amplitudeCellName}.${row.index}`
                itemParameter: row.amplitudeItem
                popupAllowed: group.amplitudePopup
                amplitude: row.amplitude
                uncertainty: row.uncertainty
                shortName: row.mode
                uid: group.uid
                units: group.units
            }
        }
    }
}
