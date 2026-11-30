// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The structure's magnetic symmetry modes (edi ADR-0078, the owner's decision of 2026-11-29 on offline modes): one
// row per mode of its own group over every Fourier sector of its cell, the amplitude derived from the current moments
// and recomputed when a moment changes. Nothing here is edited; fitting by amplitude is a later task.
Column {
    id: group

    property StructureViewModel structure: null
    readonly property SymmetryModeListModel modes: structure ? structure.symmetryModes : null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "symmetryModes.list"
        defaultInfoText: group.modes && group.modes.refusal !== "" ? group.modes.refusal : qsTr("No symmetry mode")
        sourceModel: group.modes

        columnKinds: ["index", "name", "short", "short", "short"]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "iso_magneticmode.label"
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Irrep")
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Site")
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "iso_magneticmode.value"
            }
        }

        delegate: TableRow {
            id: row

            required property var model
            required property string mode
            required property string irrep
            required property string direction
            required property string site
            required property double amplitude
            required property double uncertainty

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `symmetryMode.name.${row.index}`
                // The short name (`m1(a)`, what follows the site in ISODISTORT's grammar); the full
                // name is the row's tooltip.
                text: IrrepLabels.shortMode(row.mode)
                ToolTip.text: row.mode
                ToolTip.visible: hovered
                ToolTip.delay: 300
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `symmetryMode.irrep.${row.index}`
                text: `${IrrepLabels.display(row.irrep)} ${row.direction}`
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.site
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignRight
                objectName: `symmetryMode.amplitude.${row.index}`
                // The amplitude by its item's display format, with the s.u. the moments carry (Session.valueText).
                text: Session.valueText("iso_magneticmode.value", row.amplitude, row.uncertainty)
            }
        }
    }
}
