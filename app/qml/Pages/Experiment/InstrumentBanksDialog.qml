// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// What a loaded instrument file fills (edi ADR-0135): one row per bank of the experiment, or the one bank asked for,
// with the file's bank proposed for it by detector angle. Each choice can be changed; OK loads them all as one undo
// step, and Cancel changes nothing. A bank left without one keeps its values.
AppDialog {
    id: dialog
    objectName: "instrumentBanks"

    property ProjectViewModel project: null
    // The project the file was read for: an answer for another one loads nothing.
    property ProjectViewModel asked: null
    property string path: ""
    property instrumentLoadPlan plan
    // Each row's choice: an index into the file's banks, or -1.
    property var choices: []
    // Each row's experiment (RowTableModel.keptRow); the dialog closes when one of them is gone. A new experiment's
    // and a scan's blocks do not move.
    property var rows: []
    function rowGone(): bool {
        return rows.some(row => row.valid === false);
    }
    Connections {
        target: dialog.project?.experiments ?? null
        function onRowsRemoved() {
            if (dialog.rowGone())
                dialog.close();
        }
    }
    readonly property list<instrumentLoadBank> banks: plan.banks
    readonly property list<instrumentLoadSource> sources: plan.sources
    readonly property var kept: banks.filter((bank, row) => (choices[row] ?? -1) < 0)
    readonly property bool acceptable: project !== null && project === asked && kept.length < banks.length
    // What the user should know before the load, the file's own notes last.
    readonly property var notes: {
        const said = [];
        const unclear = kept.filter(bank => bank.unclear).map(bank => bank.name);
        const unmatched = kept.filter(bank => !bank.unclear).map(bank => bank.name);
        if (unclear.length > 0)
            said.push(qsTr("%1: more than one match at this detector angle. Choose a bank, or the current values stay.").arg(unclear.join(", ")));
        if (unmatched.length > 0 && banks.length > 1)
            said.push(qsTr("%1: no bank chosen, so the current values stay.").arg(unmatched.join(", ")));
        return said.concat(Array.from(plan.notes));
    }

    function openFor(path, plan) {
        dialog.path = path;
        dialog.plan = plan;
        choices = plan.banks.map(bank => bank.source);
        rows = plan.banks.map(bank => bank.block < 0 || project.scan ? bank.block : project.experiments.keptRow(bank.block));
        asked = project;
        open();
    }
    function choose(row, source) {
        const changed = choices.slice();
        changed[row] = source;
        choices = changed;
    }
    function setOk() {
        const ok = dialog.standardButton(Dialog.Ok);
        if (ok) {
            ok.objectName = "instrumentBanks.ok";
            ok.enabled = dialog.acceptable;
        }
    }

    title: qsTr("Load instrument file")
    standardButtons: Dialog.Ok | Dialog.Cancel
    contentWidth: AppSizes.messagesDialogContentWidth
    contentHeight: column.implicitHeight
    onAcceptableChanged: setOk()
    onOpened: setOk()
    onAccepted: {
        if (!acceptable || rowGone())
            return;
        const blocks = [];
        const names = [];
        banks.forEach((bank, row) => {
            if (choices[row] >= 0) {
                blocks.push(rows[row].row ?? rows[row]);
                names.push(sources[choices[row]].bank);
            }
        });
        if (!project.loadInstrumentBanks(path, blocks, names))
            Session.reportRefusal(project.lastError);
    }

    Column {
        id: column
        width: dialog.contentWidth
        spacing: EaStyle.Sizes.fontPixelSize

        EaElements.Label {
            width: parent.width
            elide: Text.ElideMiddle
            text: qsTr("From %1").arg(dialog.plan.file)
            textFormat: Text.PlainText
        }
        DataTable {
            id: table
            objectName: "instrumentBanks.list"
            width: parent.width
            height: Math.min(8.5, Math.max(1, count) + 1) * EaStyle.Sizes.tableRowHeight
            clip: true
            defaultInfoText: ""
            sourceModel: dialog.banks
            columnKinds: ["index", "name", "number", EaStyle.Sizes.fontPixelSize * 18]

            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Bank")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("2θ")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Bank in the file")
                }
            }

            delegate: TableRow {
                id: row

                required property instrumentLoadBank modelData

                objectName: `instrumentBanks.row.${index}`
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideMiddle
                    horizontalAlignment: Text.AlignLeft
                    text: row.modelData.name
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    text: row.modelData.angle
                }
                ComboCell {
                    fills: true
                    SearchableComboBox {
                        objectName: `instrumentBanks.source.${row.index}`
                        inTable: true
                        horizontalAlignment: Text.AlignLeft
                        anchors.verticalCenter: parent.verticalCenter
                        model: [qsTr("Keep current values")].concat(dialog.sources.map(source => source.label))
                        currentIndex: (dialog.choices[row.index] ?? -1) + 1
                        onActivated: index => dialog.choose(row.index, index - 1)
                    }
                }
            }
        }
        Repeater {
            model: dialog.notes
            delegate: EaElements.Label {
                required property string modelData
                required property int index
                objectName: `instrumentBanks.note.${index}`
                width: column.width
                wrapMode: Text.Wrap
                text: modelData
                textFormat: Text.PlainText
            }
        }
    }
}
