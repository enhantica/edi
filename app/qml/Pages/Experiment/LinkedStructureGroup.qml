// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `linked_structure` (easydiffractionbeta's Associated phases): the structures (phases) this experiment's
// pattern sums, each with its scale. A loop in `.edi`, so a table. As easydiffractionbeta's Associated phases,
// each row shows the structure's icon in that structure's colour before its name (edi ADR-0017 §8). The name
// is picked from the project's structures; a row can be added for a structure not yet linked, removed while
// another remains, and switched off: a disabled row is kept and saved but neither calculated nor fitted.
// The weight fraction beside the scale is derived from the scales (Hill-Howard) and cannot be edited; a single
// enabled structure shows 1. A Le Bail or Pawley structure (edi ADR-0114) has no fitted scale and no amount, so its
// scale cannot be freed and every weight fraction of the experiment shows "—".
Column {
    id: group

    property ExperimentViewModel experiment: null
    property ProjectViewModel project: null
    readonly property LinkedStructureListModel rows: experiment ? experiment.linkedStructures : null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        id: table

        objectName: "linkedStructure.list"
        defaultInfoText: qsTr("No linked structure yet")
        sourceModel: group.rows

        // Widths from column types, not rows (ADR-0103 rule 4): the structure is a short id in a combo box (its arrow
        // beside it), scale and weight fraction numbers; the rest of the row is left empty, so the remove button always
        // shows (the owner, 2026-11-21).
        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        columnKinds: ["index", "mark", "name", "value", fractionWidth, 1, "control", "control", "control"]
        pitchedButtons: true
        // Advances on every change to the rows, so the Solo radios follow each enable or disable.
        property int rowsRevision: 0
        Connections {
            target: group.rows
            function onDataChanged() {
                table.rowsRevision++;
            }
            function onRowsInserted() {
                table.rowsRevision++;
            }
            function onRowsRemoved() {
                table.rowsRevision++;
            }
        }
        // The one enabled row, or -1 while none or several are.
        readonly property int soloRow: {
            let only = -1;
            for (let row = 0; group.rows && rowsRevision >= 0 && row < group.rows.count; ++row) {
                if (group.rows.text(row, "enabled") === "true") {
                    if (only >= 0)
                        return -1;
                    only = row;
                }
            }
            return only;
        }
        // The fraction as wide as its values ("1", "0.734(5)") or its short title, whichever is wider (the owner,
        // 2026-12-09), not a general number's width.
        readonly property real fractionWidth: Math.ceil(Math.max(fractionMetrics.advanceWidth("0.000(00)"), fractionMetrics.advanceWidth(Session.labelForms("linked_structure.weight_fraction").shortText ?? ""))) + 2 * AppSizes.tableCellMargin
        FontMetrics {
            id: fractionMetrics
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
        }

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "linked_structure.structure_id"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "linked_structure.scale"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "linked_structure.weight_fraction"
                toolTipText: qsTr("Weight fraction of this phase")
            }
            // The spare width, so the weight fraction's column stays as wide as its header and values.
            EaComponents.ListViewLabel {}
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
                horizontalAlignment: Text.AlignHCenter
            }
        }

        delegate: TableRow {
            id: row

            required property string structureId
            required property int colorIndex
            // The Hill-Howard weight fraction: `value` and `uncertainty` (0 without one, `undefined` when it
            // is unknown), empty when there is none.
            required property var weightFraction
            // The structure is Le Bail or Pawley: its intensities are extracted, not calculated from its atoms.
            required property bool extracted
            // `scale` and `enabled` are Item properties, so these two roles are read through the model.
            required property var model

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            IconCell {
                horizontalAlignment: Text.AlignHCenter
                objectName: `linkedStructure.color.${row.index}`
                icon: ParameterNames.blockIcon("structure", row.colorIndex)
                iconColor: AppColors.structure(row.colorIndex)
                toolTip: qsTr("Calculated pattern color")
            }
            // The structure, picked from the project's structures as the aliases table picks a parameter. A link to a
            // structure the project does not hold (an experiment loaded from another project) shows that name in red
            // until another is picked; nothing is calculated for the experiment meanwhile. A structure crysta cannot
            // link here (a Le Bail or Pawley one on a single crystal) is greyed in the list, its reason on hover.
            ComboCell {
                SearchableComboBox {
                    id: structureBox

                    readonly property bool missing: group.rows !== null && group.rows.structureNames.indexOf(row.structureId) < 0

                    inTable: true
                    horizontalAlignment: Text.AlignLeft
                    anchors.verticalCenter: parent.verticalCenter
                    objectName: `linkedStructure.structureId.${row.index}`
                    enabled: row.model.enabled
                    model: group.rows ? group.rows.structureNames : []
                    currentIndex: group.rows ? group.rows.structureNames.indexOf(row.structureId) : -1
                    displayText: row.structureId
                    foregroundColor: missing ? EaStyle.Colors.red : _foregroundColor()
                    ToolTip.text: missing ? qsTr("The project holds no structure '%1'; pick one of its structures").arg(row.structureId) : row.structureId
                    onActivated: index => {
                        const refusal = group.rows ? (group.rows.structureRefusals[index] ?? "") : "";
                        if (refusal !== "") {
                            currentIndex = Qt.binding(() => group.rows ? group.rows.structureNames.indexOf(row.structureId) : -1);
                            Session.reportRefusal(refusal);
                            return;
                        }
                        ApplicationInfo.scientificSelectorChanged(index, 4, () => {
                            currentIndex = Qt.binding(() => group.rows ? group.rows.structureNames.indexOf(row.structureId) : -1);
                        });
                    }

                    delegate: EaElements.MenuItem {
                        id: entry

                        required property int index
                        required property var modelData
                        // By name: a typed search lists the entries in an order of its own.
                        readonly property string refusal: group.rows ? (group.rows.structureRefusals[group.rows.structureNames.indexOf(String(entry.modelData))] ?? "") : ""
                        // Whether the entry passes the search, read from the name alone (the text may carry colour).
                        readonly property bool matching: structureBox.matches(String(entry.modelData))

                        width: entry.parent !== null ? entry.parent.width : 0
                        height: matching ? EaStyle.Sizes.comboBoxHeight : 0
                        opacity: matching ? 1 : 0
                        font.family: structureBox.listFontFamily
                        textFormat: Text.RichText
                        elide: structureBox.elide
                        text: refusal === "" ? String(entry.modelData) : `<font color="${EaStyle.Colors.themeForegroundDisabled}">${entry.modelData}</font>`
                        enabled: refusal === ""
                        highlighted: structureBox.highlightedIndex === entry.index
                        hoverEnabled: structureBox.hoverEnabled
                        warned: entry.refusal !== ""
                        ToolTip.text: entry.refusal
                    }
                }
            }
            // Numbers right-aligned under their right-aligned headers (ADR-0029; the owner, 2026-11-21). A Le Bail or
            // Pawley structure's scale is kept but not fitted: crysta marks it not fittable, the cell draws it fixed with
            // its Free box disabled, free flag or not, and says why with crysta's reason (edi ADR-0053, ADR-0114).
            ParameterCell {
                columnAlignment: Text.AlignRight
                objectName: `linkedStructure.scale.${row.index}`
                active: row.model.enabled
                item: row.model.scale
                fitBlocked: row.extracted && item !== null && !item.fittable
                helpToolTip: fitBlocked
                ToolTip.text: helpToolTip ? qsTr("Cannot be fitted: %1").arg(item.fitReason) : ""
            }
            // Derived from the scales: the dictionary's weight fraction, rounded by its s.u. under the project's rule, else
            // by its display format; never edited or fitted. "—" for every link while a Le Bail or Pawley structure is
            // linked: its amount is unknown, so crysta gives no fraction.
            DerivedCell {
                readonly property bool known: row.weightFraction !== undefined && row.weightFraction.value !== undefined
                readonly property real fractionValue: known ? row.weightFraction.value : 0
                readonly property real fractionError: known ? row.weightFraction.uncertainty : 0

                objectName: `linkedStructure.weightFraction.${row.index}`
                active: row.model.enabled
                shownValue: known ? Session.valueText("linked_structure.weight_fraction", fractionValue, fractionError) : row.weightFraction?.extracted ? "—" : ""
                fullValue: known ? NumberText.plainFull(fractionValue) : ""
                uncertaintyReason: known && row.weightFraction.undefined ? NumberText.noDerivedUncertainty : ""
                uncertainty: uncertaintyReason !== "" ? "" : known ? Session.suText("linked_structure.weight_fraction", fractionValue, fractionError) : ""
                uid: "linked_structure.weight_fraction"
                shortName: Session.label(uid)
                sourceItem: row.model.scale ?? null
                derivedName: row.model.scale ? row.model.scale.fullName.slice(0, row.model.scale.fullName.lastIndexOf(".") + 1) + "weight_fraction" : ""
                color: EaStyle.Colors.themeForegroundMinor
                ToolTip.text: row.weightFraction?.extracted ? qsTr("No weight fraction: a linked structure's intensities are extracted (Le Bail or Pawley), so its amount is unknown") : Session.tooltip("linked_structure.weight_fraction")
            }
            Item {
                height: parent.height
            }
            // Solo: this structure alone enabled, every other linked one disabled, in one undoable click (the owner,
            // 2026-12-09: several magnetic space groups linked for testing, one picked before a fit).
            Item {
                property int horizontalAlignment: Text.AlignHCenter
                height: parent ? parent.height : 0
                EaElements.RadioButton {
                    objectName: `linkedStructure.solo.${row.index}`
                    anchors.centerIn: parent
                    checked: table.soloRow === row.index
                    ToolTip.text: qsTr("Use only this linked structure")
                    onClicked: {
                        if (!group.rows.solo(row.index))
                            checked = Qt.binding(() => table.soloRow === row.index);
                    }
                }
            }
            // Disabled as a constraint is: kept and saved, but neither calculated nor fitted.
            EnableToggle {
                // No box in a table row, only the icon or text (the owner, 2026-12-08).
                background: Item {}
                horizontalAlignment: Text.AlignHCenter
                objectName: `linkedStructure.enabled.${row.index}`
                on: row.model.enabled
                ToolTip.text: row.model.enabled ? qsTr("Disable this linked structure") : qsTr("Enable this linked structure")
                onClicked: group.rows.setEnabled(row.index, !row.model.enabled)
            }
            EaComponents.ListViewButton {
                horizontalAlignment: Text.AlignHCenter
                objectName: `linkedStructure.remove.${row.index}`
                enabled: group.rows !== null && group.rows.canRemove
                fontIcon: "ed:fit-skipped-or-superseded"
                background: Item {}
                ToolTip.text: qsTr("Remove this linked structure")
                onClicked: group.rows.remove(row.index)
            }
        }
    }

    // Add linked structure, and Estimate: the phase scales brought to the measured peak heights again, one undo step
    // (the owner, 2026-11-17), placed and styled as the Background group's. Two at equal widths.
    Row {
        id: linkButtons

        readonly property real buttonWidth: (EaStyle.Sizes.sideBarContentWidth - spacing) / 2
        readonly property bool measured: group.experiment !== null && !group.experiment.calculationOnly

        spacing: EaStyle.Sizes.fontPixelSize

        EaElements.SideBarButton {
            objectName: "linkedStructure.append"
            width: linkButtons.buttonWidth
            enabled: group.rows !== null && group.rows.canAppend
            fontIcon: "ed:add-an-item"
            text: qsTr("Add linked structure")
            ToolTip.text: enabled ? "" : qsTr("Every structure of the project is linked already: create or load another on the Structure page")
            onClicked: group.rows.append()
        }
        // A disabled button takes no hover, so its tooltip, which then says why, hangs on the item around it.
        Item {
            width: linkButtons.buttonWidth
            implicitHeight: estimateScale.implicitHeight

            EaElements.SideBarButton {
                id: estimateScale

                objectName: "linkedStructure.estimate"
                width: parent.width
                enabled: group.rows !== null && linkButtons.measured
                fontIcon: "ed:estimate-automatically"
                text: qsTr("Estimate")
                ToolTip.text: linkButtons.measured ? qsTr("Scale the linked structures to the measured peak heights") : qsTr("Estimate needs measured data: load data into this experiment first")
                onClicked: group.rows.estimateScale()
            }
        }
    }
}
