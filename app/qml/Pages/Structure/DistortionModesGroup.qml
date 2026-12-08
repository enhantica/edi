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
    // A refusal is reported as the Structures table reports its own (Session.reportRefusal), never as a line here.
    function report(refusal: string) {
        if (refusal !== "")
            Session.reportRefusal(refusal);
    }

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
            required property string fullName
            required property string displayLabel
            required property string sites
            required property double amplitude
            required property double uncertainty
            required property int modeIndex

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
            // ISODISTORT's As: editing it moves the atoms (or the cell) through the mode; an irrep's total is read-only.
            DerivedCell {
                objectName: `distortionMode.${group.modeType}.amplitude.${row.index}`
                shownValue: NumberText.parameter(row.amplitude, row.uncertainty, 5)
                fullValue: NumberText.plainFull(row.amplitude)
                editText: NumberText.full(row.amplitude)
                uncertainty: row.uncertainty > 0 ? NumberText.error(row.uncertainty, 0, row.amplitude) : ""
                fittable: false
                uid: group.uid
                shortName: row.irrepRow ? "" : row.mode
                derivedName: row.irrepRow ? qsTr("total amplitude") : Session.label(group.uid)
                derivedUnits: group.units
                editable: !row.irrepRow
                ToolTip.text: row.irrepRow ? qsTr("The root of the sum of the squared amplitudes of this irrep's modes") : qsTr("ISODISTORT's As%1: editing it moves the structure through the mode").arg(group.units !== "" ? qsTr(", in %1").arg(group.units) : "")
                onCommitted: number => group.report(group.modes.setAmplitude(row.modeIndex, number))
            }
        }
    }
}
