// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `geom_bond`, the bonds crysta finds by Bond settings (the cutoffs and the pair rules), the same the structure view
// draws: calculated, so on Info (edi ADR-0118).
Column {
    id: group

    property StructureViewModel structure: null

    spacing: AppSizes.groupContentSpacing

    // Each site's label and its symmetry code in CIF form (1_555), as Atoms in the cell
    // shows them, so the bonds of one pair of sites to different images are told apart.
    DataTable {
        objectName: "geom.bonds"
        width: EaStyle.Sizes.sideBarContentWidth
        readOnly: true
        defaultInfoText: qsTr("No bonds by the bond settings, or the structure is not calculated yet.")
        sourceModel: group.structure ? group.structure.bonds : []
        // Columns that do not fit scroll, the first site kept in view (ADR-0103).
        scrollsInSidebar: true
        pinnedColumns: 2

        columns: [numberColumnWidth, -1, -1, -1, -1, -1]
        // Widths from column types, not rows (ADR-0103 rule 4): each end's site label and symmetry code, then the
        // distance.
        columnTypes: ["", "text", "short", "text", "short", "number"]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "geom_bond.atom_site_label_1"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "geom_bond.site_symmetry_1"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "geom_bond.atom_site_label_2"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "geom_bond.site_symmetry_2"
            }
            HeaderLabel {
                uid: "geom_bond.distance"
                withUnits: true
            }
        }

        delegate: TableRow {
            id: row

            required property var modelData

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            CellLabel {
                objectName: `geom.bonds.site1.${row.index}`
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.modelData.site1
            }
            CellLabel {
                objectName: `geom.bonds.symmetry1.${row.index}`
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.modelData.symmetry1
            }
            CellLabel {
                objectName: `geom.bonds.site2.${row.index}`
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.modelData.site2
            }
            CellLabel {
                objectName: `geom.bonds.symmetry2.${row.index}`
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.modelData.symmetry2
            }
            // A number fitted to its typed column, in full on hover (NumberLabel).
            NumberLabel {
                objectName: `geom.bonds.distance.${row.index}`
                horizontalAlignment: Text.AlignHCenter
                number: Session.display("geom_bond.distance", row.modelData.distance)
            }
        }
    }
}
