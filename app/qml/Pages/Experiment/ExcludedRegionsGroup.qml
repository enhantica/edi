// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `excluded_region`: the axis ranges left out of a fit, editable, with append and remove. A single crystal's ranges are
// in d or sin(θ)/λ, named in each row's axis column; a powder's are on its pattern's axis.
Column {
    id: group

    property ExperimentViewModel experiment: null
    readonly property ExcludedRegionListModel regions: experiment ? experiment.excludedRegions : null
    readonly property bool singleCrystal: experiment !== null && experiment.sampleForm === ExperimentViewModel.SingleCrystal
    readonly property OptionListModel axisOptions: experiment ? experiment.excludedRegionAxisOptions : null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        id: table
        objectName: "excludedRegions.list"
        defaultInfoText: qsTr("No excluded regions yet")
        sourceModel: group.regions

        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        // The axis column is always there, empty for a powder, where it holds the spare width so End stays as wide as its
        // header and values (a hidden middle column left the header a cell short of its rows).
        columnTexts: ["",
            {
                "role": "id",
                "edited": true
            }
        ]
        columnKinds: ["index", "name", "number", "number", group.singleCrystal ? "short" : 1, "control"]
        // Widths from column types, not rows (ADR-0103 rule 4): an id or label, then values.
        // The ID is short: every column minimal from the left, the spare width before the row's button (the owner,
        // 2026-11-22: a table without a name keeps its columns minimal).

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "excluded_region.id"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "excluded_region.start"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "excluded_region.end"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: group.singleCrystal ? "excluded_region.axis" : ""
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
        }

        delegate: EntryRow {
            id: row

            required property var model
            // Numbers, or the text typed so far.
            required property var start
            required property var end
            required property string axis

            entries: group.regions
            fields: [idCell, startCell, endCell]
            firstField: startCell

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            TextCell {
                id: idCell
                entryRow: row
                entryRole: "id"
                editMember: row
                editModel: group.regions
                editIndex: row.index
                horizontalAlignment: Text.AlignLeft
                objectName: `excludedRegion.id.${row.index}`
                value: row.model.id
            }
            TextCell {
                id: startCell
                entryRow: row
                entryRole: "start"
                prompt: Session.label("excluded_region.start").toLowerCase()
                numberCell: true
                horizontalAlignment: Text.AlignHCenter
                objectName: `excludedRegion.start.${row.index}`
                uid: "excluded_region.start"
                whole: true
                value: row.start
            }
            TextCell {
                id: endCell
                entryRow: row
                entryRole: "end"
                prompt: Session.label("excluded_region.end").toLowerCase()
                numberCell: true
                horizontalAlignment: Text.AlignHCenter
                objectName: `excludedRegion.end.${row.index}`
                uid: "excluded_region.end"
                whole: true
                value: row.end
            }
            ComboCell {
                SearchableComboBox {
                    visible: group.singleCrystal
                    horizontalAlignment: Text.AlignLeft
                    objectName: `excludedRegion.axis.${row.index}`
                    inTable: true
                    anchors.verticalCenter: parent.verticalCenter
                    model: group.axisOptions
                    textRole: "label"
                    currentIndex: group.axisOptions ? group.axisOptions.indexOf(row.axis) : -1
                    // The change rebuilds this table: it runs after the popup has closed.
                    onActivated: index => {
                        const at = row.index;
                        const token = group.axisOptions.tokenAt(index);
                        currentIndex = Qt.binding(() => group.axisOptions ? group.axisOptions.indexOf(row.axis) : -1);
                        Qt.callLater(() => {
                            if (row.waiting)
                                group.regions.enter(at, "axis", token);
                            else if (!group.regions.setAxis(at, token))
                                Session.reportRefusal(Session.project.lastError);
                        });
                    }
                }
            }
            EaComponents.ListViewButton {
                horizontalAlignment: Text.AlignHCenter
                objectName: `excludedRegion.remove.${row.index}`
                fontIcon: "ed:fit-skipped-or-superseded"
                background: Item {}
                ToolTip.text: qsTr("Remove this region")
                onClicked: Session.reportRefusal(group.regions.remove(row.index))
            }
        }
    }

    EntryNotes {
        id: notes
        objectName: "excludedRegions.problem"
        entries: group.regions
        table: table
        cells: "excludedRegion"
    }

    // Add region, and Estimate: the regions the detector finds in the measured data added (edi ADR-0126), placed
    // and styled as the Linked structures group's two. Two at equal widths.
    Row {
        id: regionButtons

        readonly property real buttonWidth: (EaStyle.Sizes.sideBarContentWidth - spacing) / 2
        readonly property bool measured: group.experiment !== null && !group.experiment.calculationOnly
        // The detector reads a powder pattern: a constant-wavelength one's direct beam, a time-of-flight one's ends.
        readonly property bool detectable: group.experiment !== null && !group.singleCrystal
        readonly property bool timeOfFlight: group.experiment !== null && group.experiment.beamMode !== ExperimentViewModel.ConstantWavelength

        spacing: EaStyle.Sizes.fontPixelSize

        EaElements.SideBarButton {
            objectName: "excludedRegions.append"
            width: regionButtons.buttonWidth
            fontIcon: "ed:add-an-item"
            text: qsTr("Add region")
            onClicked: notes.add()
        }
        // A disabled button takes no hover, so its tooltip, which then says why, hangs on the item around it.
        Item {
            width: regionButtons.buttonWidth
            implicitHeight: estimateRegions.implicitHeight

            EaElements.SideBarButton {
                id: estimateRegions

                objectName: "excludedRegions.estimate"
                width: parent.width
                enabled: group.regions !== null && regionButtons.measured && regionButtons.detectable
                fontIcon: "ed:estimate-automatically"
                text: qsTr("Estimate")
                ToolTip.text: !regionButtons.detectable ? qsTr("Estimate finds regions in powder data only") : !regionButtons.measured ? qsTr("Estimate needs measured data: load data into this experiment first") : regionButtons.timeOfFlight ? qsTr("Exclude the noisy ends and the unmeasured points found in the time-of-flight data") : qsTr("Exclude the direct beam at the lowest angles and the unmeasured points")
                onClicked: estimateNote.text = group.regions.estimate()
            }
        }
    }
    // Why Estimate added nothing, until the regions change.
    EaElements.Label {
        id: estimateNote

        objectName: "excludedRegions.estimateNote"
        visible: text !== ""
        width: EaStyle.Sizes.sideBarContentWidth
        wrapMode: Text.Wrap
        color: EaStyle.Colors.textSecondary
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize

        Connections {
            target: group.regions
            function onCountChanged() {
                estimateNote.text = "";
            }
        }
    }
}
