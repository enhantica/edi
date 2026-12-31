// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Banks (N), under Experiments (edi ADR-0135): the detector banks of the dataset shown, or of a series, each with its
// detector's 2θ, the file its data is in and its instrument file. A row's click shows that bank. Shown only with
// several banks.
SideBarGroup {
    id: group

    property ProjectViewModel project: null
    signal instrumentMenuRequested(ExperimentViewModel experiment, Item anchor, int block)

    objectName: "group.banks"
    visible: project !== null && project.banks.count > 1
    title: qsTr("Banks (%1)").arg(project ? project.banks.count : 0)
    icon: "ed:measured-data"

    Column {
        DataTable {
            id: table
            objectName: "banks.list"
            defaultInfoText: qsTr("No banks yet")
            // Columns that do not fit at their narrowest scroll (ADR-0103).
            scrollsInSidebar: true
            sourceModel: group.project ? group.project.banks : null
            marksCurrentRow: true
            currentRow: group.project ? group.project.currentBank : -1
            onRowActivated: row => group.project.currentBank = row
            // An instrument file's name whole, up to a limit, with its ▾ as LoadCellButton draws it.
            readonly property real instrumentWidth: {
                let widest = advance(qsTr("Instrument file"));
                for (let row = 0; group.project && modelRevision >= 0 && row < count; ++row) {
                    const experiment = group.project.banks.item(row, "experiment") as ExperimentViewModel;
                    if (experiment !== null && experiment.holdsInstrument)
                        widest = Math.max(widest, Math.min(advance(experiment.instrumentFile || qsTr("Load")), EaStyle.Sizes.fontPixelSize * 14) + EaStyle.Sizes.fontPixelSize * 1.6);
                }
                return Math.ceil(widest) + 2 * AppSizes.tableCellMargin;
            }
            // A name down to ten characters, as in Experiments; a file's name to its ends, and the angle whole.
            readonly property real nameLeast: {
                let widest = advance(qsTr("Name"));
                for (let row = 0; group.project && modelRevision >= 0 && row < count; ++row) {
                    const name = group.project.banks.text(row, "name");
                    widest = Math.max(widest, name.length > 12 ? Math.min(advance(name), advance(name.slice(0, 6) + "…" + name.slice(-6))) : advance(name));
                }
                return Math.ceil(widest) + 2 * AppSizes.tableCellMargin;
            }
            columnMinimums: [0, 0, nameLeast, width, 5 * EaStyle.Sizes.fontPixelSize, 0]
            columnKinds: ["index", "mark", "name", "number", "text", instrumentWidth]
            columnTexts: ["", "", "name", "angle", "file", ""]

            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Name")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("2θ")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Data file")
                }
                EaComponents.ListViewLabel {
                    objectName: "banks.header.instrument"
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Instrument file")
                }
            }

            delegate: TableRow {
                id: row

                required property string name
                required property ExperimentViewModel experiment
                required property int block
                required property string angle
                required property string file

                objectName: `banks.row.${index}`
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                IconCell {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `banks.color.${row.index}`
                    icon: "ed:experiment"
                    // A series' banks wear their own colours, as its bank selector draws them.
                    iconColor: String(group.project && group.project.series ? AppColors.block("bank", row.index, group.project) : AppColors.dataset(row.block, group.project))
                    toolTip: qsTr("Measured pattern color")
                }
                EaComponents.ListViewLabel {
                    objectName: `banks.name.${row.index}`
                    elide: Text.ElideMiddle
                    horizontalAlignment: Text.AlignLeft
                    text: row.name
                }
                EaComponents.ListViewLabel {
                    objectName: `banks.angle.${row.index}`
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    text: row.angle
                }
                EaComponents.ListViewLabel {
                    objectName: `banks.file.${row.index}`
                    elide: Text.ElideMiddle
                    horizontalAlignment: Text.AlignLeft
                    text: row.file
                }
                InstrumentFileCell {
                    prefix: "banks"
                    rowIndex: row.index
                    experiment: row.experiment
                    holds: row.experiment !== null && row.experiment.holdsInstrument
                    onMenuRequested: anchor => {
                        group.project.currentBank = row.index;
                        group.instrumentMenuRequested(row.experiment, anchor, row.block);
                    }
                }
            }
        }
    }
}
