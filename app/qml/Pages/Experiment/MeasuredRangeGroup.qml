// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `data` / `data_range` (easydiffractionbeta's Measured range): the
// axis summary — minimum, maximum, the increment and the number of points — read-only for measured data and
// editable for an experiment without it (a simulation), whose grid it sets. The increment is one
// value when every step between neighbouring points reads the same at the field's display precision, and
// otherwise the smallest and largest step, "min–max" (TOF data, merged scans; ADR-0017 §6). `data` is a loop
// in `.edi`, so its points follow as a table ("loop in .edi — table in gui"): the axis, the measured intensity
// and its uncertainty, and the calculated intensity, read-only. The declared grid of a calculation-only
// experiment (`data_range`) is not a loop and has no table.
Column {
    id: group

    property ExperimentViewModel experiment: null
    readonly property RangeViewModel range: experiment ? experiment.measuredRange : null
    readonly property bool timeOfFlight: experiment !== null && experiment.beamMode === ExperimentViewModel.TimeOfFlight
    // The range's items: the `_data_range` of the experiment's beam mode.
    readonly property string rangeItem: timeOfFlight ? "data_range.time_of_flight" : "data_range.two_theta"
    readonly property string axisItem: timeOfFlight ? "data.time_of_flight" : "data.two_theta"
    readonly property bool editable: experiment !== null && experiment.calculationOnly

    // Each column, measured or calculated, in its item's display format; the table shows the data, it does not edit it.
    function shown(uid, value) {
        return NumberText.measured(ApplicationInfo.formShownValue(uid, value, true), value);
    }
    // The step, or the smallest and largest steps of an uneven pattern, in the step's display format.
    function increment(summary) {
        return ApplicationInfo.measuredRangeIncrement(summary);
    }

    spacing: AppSizes.groupContentSpacing

    // One row where the step, a range for uneven data, fits its field whole; else even rows (edi ADR-0103).
    Grid {
        id: summary

        readonly property bool hasUnmeasured: group.range !== null && group.range.unmeasured > 0
        readonly property real fieldWidth: (EaStyle.Sizes.sideBarContentWidth - (columns - 1) * columnSpacing) / columns

        columns: AppSizes.fieldColumnsOf(hasUnmeasured ? 5 : 4, 5, EaStyle.Sizes.sideBarContentWidth, columnSpacing, AppSizes.fieldWidthFor(step.value, step.unit))
        columnSpacing: AppSizes.inputSpacing
        rowSpacing: AppSizes.groupContentSpacing

        ValueField {
            width: summary.fieldWidth
            objectName: "range.minimum"
            editable: group.editable
            onCommitted: text => group.experiment.setRange(Number(text), group.range.maximum, group.range.step)
            accepts: "number"
            uid: group.rangeItem + "_min"
            fieldValue: group.range ? group.range.minimum : ""
        }
        ValueField {
            width: summary.fieldWidth
            objectName: "range.maximum"
            editable: group.editable
            onCommitted: text => group.experiment.setRange(group.range.minimum, Number(text), group.range.step)
            accepts: "number"
            uid: group.rangeItem + "_max"
            fieldValue: group.range ? group.range.maximum : ""
        }
        ValueField {
            id: step

            width: summary.fieldWidth
            objectName: "range.step"
            editable: group.editable
            onCommitted: text => group.experiment.setRange(group.range.minimum, group.range.maximum, Number(text))
            accepts: "number"
            uid: group.rangeItem + "_step"
            fieldValue: group.increment(group.range)
        }
        ValueField {
            width: summary.fieldWidth
            objectName: "range.points"
            editable: false
            accepts: "integer"
            label: qsTr("Points")
            fieldValue: group.range ? group.range.points : ""
        }
        // Points with an uncertainty of zero, which no fit takes; shown only where the data hold some. The load's message
        // counts them without the empty bins.
        ValueField {
            width: summary.fieldWidth
            objectName: "range.unmeasured"
            visible: summary.hasUnmeasured
            editable: false
            accepts: "integer"
            label: qsTr("Not measured")
            ToolTip.text: qsTr("Points with an uncertainty of zero, left out of the fit, with the empty bins (no counts, no uncertainty)")
            fieldValue: group.range ? group.range.unmeasured : ""
        }
    }

    DataTable {
        id: table
        objectName: "data.list"
        readOnly: true
        // Its columns keep their titles whole; past the panel's width it scrolls sideways, its row numbers kept in view.
        scrollsInSidebar: true
        visible: group.experiment !== null && !group.experiment.calculationOnly
        defaultInfoText: qsTr("No measured points yet")
        // Not by `visible`, which is false on a hidden page too: the rows would go and be made again at every visit.
        sourceModel: group.experiment !== null && !group.experiment.calculationOnly ? group.experiment.pattern : null

        // Each structure's curve, one column per structure at the end of the row. A Repeater places its cells before
        // itself, so the Repeater, declared last, takes the last width, kept narrow.
        readonly property var componentNames: group.experiment ? group.experiment.pattern.componentNames : []
        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4): the position, the
        // intensities, d, the background and the residual are numbers, the status a short text, then one number per
        // structure; each as wide as its content, the spare at the right end.
        // The status column is as wide as its header, never cut ("short", not a fixed icon width): its icons have no text.
        columnTexts: ["", "", "", "", "", "", "", "", () => ""]
        columnKinds: ["index", "number", "number", "number", "number", "number", "number", "number", "short"].concat(componentNames.map(() => "number"))
        // The position keeps every digit its file writes, so two neighbouring points never look alike, and a measured
        // intensity and its s.u. their six (ADR-0017).
        columnSamples: ({
                1: group.range ? group.range.longestPosition : "",
                2: group.range ? group.range.longestIntensity : "",
                3: group.range ? group.range.longestUncertainty : ""
            })

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                uid: group.axisItem
                withUnits: true
            }
            HeaderLabel {
                uid: "data.intensity_meas"
            }
            HeaderLabel {
                uid: "data.intensity_meas_su"
            }
            HeaderLabel {
                uid: "data.intensity_calc"
            }
            HeaderLabel {
                uid: "data.d_spacing"
                withUnits: true
            }
            HeaderLabel {
                uid: "data.intensity_bkg"
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Residual")
            }
            HeaderLabel {
                uid: "data.calc_status"
            }
            Repeater {
                model: table.componentNames
                delegate: EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    required property string modelData
                    objectName: "data.header.component." + modelData
                    horizontalAlignment: Text.AlignHCenter
                    text: modelData
                }
            }
        }

        delegate: TableRow {
            id: row

            // The roles by the model (its `x` role would shadow the delegate's own x).
            required property var model

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            NumberLabel {
                position: true
                horizontalAlignment: Text.AlignHCenter
                number: row.model.positionText ?? ""
            }
            MeasuredCell {
                objectName: `data.intensityMeas.${row.index}`
                uid: "data.intensity_meas"
                measured: row.model.intensityMeas
                color: row.greyed ? EaStyle.Colors.textReadOnly : EaStyle.Colors.themeForeground
            }
            MeasuredCell {
                objectName: `data.intensityMeasSu.${row.index}`
                uid: "data.intensity_meas_su"
                measured: row.model.intensityMeasSu
                color: EaStyle.Colors.textSecondary
                font.pixelSize: EaStyle.Sizes.textMinorPixelSize
            }
            NumberLabel {
                horizontalAlignment: Text.AlignHCenter
                number: group.shown("data.intensity_calc", row.model.intensityCalc)
                full: NumberText.plainFull(row.model.intensityCalc)
            }
            NumberLabel {
                horizontalAlignment: Text.AlignHCenter
                // By the intensities' rule for digits, as every other column of the table, not d's own fixed five
                // decimals (548.608 beside 4260, not 548.60809).
                number: group.shown("data.intensity_meas", row.model.dSpacing)
                full: NumberText.plainFull(row.model.dSpacing)
            }
            NumberLabel {
                horizontalAlignment: Text.AlignHCenter
                number: group.shown("data.intensity_bkg", row.model.intensityBkg)
                full: NumberText.plainFull(row.model.intensityBkg)
            }
            NumberLabel {
                horizontalAlignment: Text.AlignHCenter
                // The residual, meas − calc, on the measured intensity's scale and in its format.
                number: group.shown("data.intensity_meas", row.model.residual)
                full: NumberText.plainFull(row.model.residual)
            }
            // The point's calculation status as an icon, the word in its tooltip, as the experiments' fit column.
            IconCell {
                readonly property string status: !table.sourceModel ? "" : table.sourceModel.stale ? "pending" : table.sourceModel.calculationError ? "failed" : row.model.calcStatus ?? ""

                horizontalAlignment: Text.AlignHCenter
                objectName: `data.status.${row.index}`
                // An excluded point shows a struck-out eye, not a minus that reads as a remove button.
                icon: status === "incl" ? FitOutcomes.icon("success") : status === "excl" ? "ed:assistant-activity-hidden" : status === "failed" ? FitOutcomes.icon("failed") : ""
                iconColor: String(status === "incl" ? EaStyle.Colors.green : status === "failed" ? EaStyle.Colors.red : EaStyle.Colors.themeForegroundMinor)
                ring: status === "pending"
                toolTip: status === "incl" ? Session.optionLabel("data.calc_status", "incl") : status === "excl" ? (row.model.unmeasured ? qsTr("Not measured: left out of the calculation and the fit") : row.model.outsideAxis ? qsTr("Outside 0° to 180° with the 2θ offset applied: left out of the calculation and the fit") : qsTr("In an excluded region: left out of the calculation and the fit")) : status === "pending" ? qsTr("Pending") : status === "failed" ? qsTr("Failed") : ""
            }
            // One cell per structure on every row, an empty one where the point has no curve (an excluded point, or
            // before a calculation): the base centres a row's cells, so a row with fewer would sit apart from the
            // header.
            Repeater {
                model: ApplicationInfo.nativeListProjection(2)
                // A number fitted to its typed column, in full on hover (NumberLabel).
                delegate: NumberLabel {
                    required property var modelData
                    horizontalAlignment: Text.AlignHCenter
                    number: group.shown("pd_calc.component_intensities_net", modelData)
                }
            }
        }
    }

    // A measured intensity or its s.u.: six digits, and a click opens the popup with all of them (ADR-0017).
    component MeasuredCell: DerivedCell {
        required property real measured

        computed: false
        columnAlignment: Text.AlignHCenter
        shownValue: NumberText.sixDigits(measured)
        fullValue: NumberText.plainFull(measured)
        shortName: Session.label(uid)
        derivedName: group.experiment ? `${group.experiment.name}.${uid}` : uid
    }
}
