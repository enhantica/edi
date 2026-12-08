// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Components as EaComponents

import edi.app

// One distortion family grouped by irrep and direction. Editing an amplitude updates the structure (ADR-0078).
Column {
    id: group

    property StructureViewModel structure: null
    property string modeType: "displacive"
    readonly property DistortionModeListModel modes: !structure ? null : modeType === "occupancy" ? structure.occupancyModes : modeType === "strain" ? structure.strainModes : structure.displaciveModes
    readonly property string uid: `iso_${modeType}mode.value`
    readonly property string units: modeType === "displacive" ? "Å" : ""
    readonly property bool showsSites: modeType !== "strain"
    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: `distortionModes.${group.modeType}.list`
        defaultInfoText: qsTr("No mode")
        sourceModel: group.modes

        columnKinds: ["index", "name", group.showsSites ? "short" : 0.001, "value"]
        columnTexts: ["",
            {
                role: "displayLabel",
                bold: true
            },
            group.showsSites ? "sites" : "", ""]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Mode")
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignLeft
                visible: group.showsSites
                text: qsTr("Sites")
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: group.uid
            }
        }

        delegate: TableRow {
            id: row

            required property string kind
            required property string mode
            required property ParameterItem amplitudeItem
            required property string fullName
            required property string displayLabel
            required property string sites
            required property double amplitude
            required property double uncertainty

            readonly property bool irrepRow: kind === "irrep"

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `distortionMode.${group.modeType}.label.${row.index}`
                text: row.displayLabel
                font.bold: row.irrepRow
                ToolTip.text: row.irrepRow ? qsTr("The irrep and its order-parameter direction; the amplitude is the total over its modes") : row.fullName
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                visible: group.showsSites
                text: row.sites
            }
            ModeAmplitudeCell {
                cellName: `distortionMode.${group.modeType}.amplitude.${row.index}`
                itemParameter: row.amplitudeItem
                amplitude: row.amplitude
                uncertainty: row.uncertainty
                shortName: row.irrepRow ? "" : row.mode
                uid: group.uid
                units: group.units
            }
        }
    }
}
