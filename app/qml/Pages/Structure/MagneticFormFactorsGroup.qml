// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `magnetic_form_factor` (the owner, 2026-11-03): one row per magnetic atom type. The type and its ion are read only;
// the ion is chosen in the Magnetic moments table. The approximation picks which radial integrals the form factor
// sums, and the coefficients it uses are edited and fitted like any other value: C2 in the dipole approximation, C2,
// C4 and C6 beyond it. A coefficient the approximation does not use, or whose term the ion's table lacks, is greyed
// out. C2's tooltip gives the Landé g it stands for, C2 = 2/g - 1.
Column {
    id: group

    property StructureViewModel structure: null
    readonly property MagneticFormFactorListModel formFactors: structure ? structure.magneticFormFactors : null

    // The Landé g a C2 stands for, g = 2 / (1 + C2); a dash where it has none.
    function landeText(value) {
        if (typeof value !== "number" || !isFinite(value) || value === -1)
            return "—";
        return NumberText.compact(Number((2 / (1 + value)).toPrecision(4)).toString());
    }

    spacing: AppSizes.groupContentSpacing

    DataTable {
        id: table
        objectName: "magneticFormFactors.list"
        defaultInfoText: qsTr("No magnetic atom types yet")
        sourceModel: group.formFactors

        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        columnKinds: ["index", "short", "short", "text", "value", "value", "value"]
        // Widths from column types, not rows (ADR-0103 rule 4): the approximation is a text.

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "magnetic_form_factor.type_symbol"
                longText: qsTr("Type")
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "magnetic_form_factor.ion"
                longText: qsTr("Ion")
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "magnetic_form_factor.approximation"
                longText: qsTr("Approximation")
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "magnetic_form_factor.j2_coefficient"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "magnetic_form_factor.j4_coefficient"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignHCenter
                uid: "magnetic_form_factor.j6_coefficient"
            }
        }

        delegate: TableRow {
            id: row

            required property string type
            required property string ion
            required property string approximation
            required property var c2
            required property var c4
            required property var c6
            readonly property int used: row.approximation === "dipole" ? 1 : row.approximation === "beyond_dipole" ? 3 : 0

            // Whether coefficient n (0: C2, 1: C4, 2: C6) is one the row's approximation uses and its ion's table
            // carries.
            function takes(n) {
                return n < row.used && row.ion !== "" && !!group.formFactors && group.formFactors.hasTerm(row.index, n);
            }

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            TextCell {
                objectName: `magneticFormFactor.type.${row.index}`
                horizontalAlignment: Text.AlignLeft
                readOnly: true
                value: row.type
            }
            TextCell {
                objectName: `magneticFormFactor.ion.${row.index}`
                horizontalAlignment: Text.AlignLeft
                readOnly: true
                value: row.ion
            }
            ComboCell {
                SearchableComboBox {
                    readonly property var tokens: group.formFactors ? group.formFactors.approximations : []

                    horizontalAlignment: Text.AlignLeft
                    objectName: `magneticFormFactor.approximation.${row.index}`
                    inTable: true
                    anchors.verticalCenter: parent.verticalCenter
                    model: tokens.map(token => Session.optionLabel("magnetic_form_factor.approximation", token))
                    currentIndex: tokens.indexOf(row.approximation)
                    // A form-factor row may come or go, which rebuilds this table: it runs after the popup has closed.
                    onActivated: index => {
                        const at = row.index;
                        const token = tokens[index];
                        const formFactors = group.formFactors;
                        currentIndex = Qt.binding(() => tokens.indexOf(row.approximation));
                        Qt.callLater(() => Session.reportRefusal(formFactors.setApproximation(at, token)));
                    }
                    // The table shows the first word alone; the list has the sum after it.
                    displayText: currentText.split(":")[0]
                    ToolTip.text: row.approximation === "j0" ? qsTr("The spin alone, without an orbital moment") : row.approximation === "dipole" ? qsTr("Spin and orbital moment: C₂ = 2/g − 1") : qsTr("The usual sum with weights of its own for each term; it does not depend on the direction")
                }
            }
            ParameterCell {
                columnAlignment: Text.AlignHCenter
                significantDigits: 5
                objectName: `magneticFormFactor.c2.${row.index}`
                enabled: row.takes(0) && !!row.c2 && refinable
                item: row.c2 ? row.c2 : null
                text: item !== null ? value : ""
                ToolTip.text: item !== null ? qsTr("%1, Landé g = %2 (C₂ = 2/g − 1)").arg(item.toolTip).arg(group.landeText(item.value)) : ""
                helpToolTip: true
            }
            ParameterCell {
                columnAlignment: Text.AlignHCenter
                significantDigits: 5
                objectName: `magneticFormFactor.c4.${row.index}`
                enabled: row.takes(1) && !!row.c4 && refinable
                item: row.c4 ? row.c4 : null
                text: item !== null ? value : ""
                ToolTip.text: item !== null ? item.toolTip : ""
                helpToolTip: true
            }
            ParameterCell {
                columnAlignment: Text.AlignHCenter
                significantDigits: 5
                objectName: `magneticFormFactor.c6.${row.index}`
                enabled: row.takes(2) && !!row.c6 && refinable
                item: row.c6 ? row.c6 : null
                text: item !== null ? value : ""
                ToolTip.text: item !== null ? item.toolTip : ""
                helpToolTip: true
            }
        }
    }
}
