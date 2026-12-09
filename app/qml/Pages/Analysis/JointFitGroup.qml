// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `joint_fit`: each experiment's weight in a joint fit, editable. The rows are the
// project's experiments, so a weight is written through the experiment's own `datasetWeight` setter; a
// refused weight returns the cell to the stored value and shows why. Shown in every mode: the loop is
// written in every mode, and a loop is a table; the weights act in joint mode.
DataTable {
    id: table

    property ProjectViewModel project: null
    // A series' joint fit fits its dataset's banks (the owner, 2026-12-09).
    readonly property bool banks: project !== null && project.series

    objectName: "jointFit.list"
    defaultInfoText: qsTr("No joint-fit weights")
    sourceModel: project ? project.experiments : null

    // The common table design (edi ADR-0017 §8): No., the experiment's icon in its colour, its name, then the
    // weight, a number centred at display precision as every table's numbers.
    // The experiment's name a text column and the weight a number beside it, the rest of the row left empty (the
    // owner, 2026-11-21: the weight was a gap away from its name).
    // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
    columnKinds: ["index", "mark", "name", "number"]
    columnTexts: ["", "", "name"]
    // Widths from column types, not rows (ADR-0103 rule 4): the experiment, then its weight.

    header: EaComponents.ListViewHeader {
        EaComponents.ListViewLabel {
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
        }
        EaComponents.ListViewLabel {
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
        }
        EaComponents.ListViewLabel {
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignLeft
            text: table.banks ? qsTr("Bank") : qsTr("Experiment")
        }
        HeaderLabel {
            horizontalAlignment: Text.AlignHCenter
            uid: "joint_fit.weight"
        }
    }

    delegate: TableRow {
        id: row

        required property string name
        required property ExperimentViewModel experiment

        EaComponents.ListViewLabel {
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            marksCurrentRow: true
            text: row.index + 1
        }
        IconCell {
            horizontalAlignment: Text.AlignHCenter
            objectName: `jointFit.color.${row.index}`
            icon: table.banks ? "ed:measured-data" : "ed:experiment"
            iconColor: String(AppColors.dataset(row.index, table.project))
            toolTip: qsTr("Measured pattern color")
        }
        EaComponents.ListViewLabel {
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignLeft
            text: row.name
        }
        TextCell {
            editMember: row
            editModel: table.project ? table.project.experiments : null
            editIndex: row.index
            horizontalAlignment: Text.AlignHCenter
            objectName: `jointFit.weight.${row.index}`
            uid: "joint_fit.weight"
            accepts: "number"
            value: row.experiment ? row.experiment.datasetWeight : ""
            onCommitted: text => row.experiment.datasetWeight = Number(text)
        }
    }
}
