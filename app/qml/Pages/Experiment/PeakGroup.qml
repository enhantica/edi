// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle

import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `peak`, "Peak profile · Instrument":
// the profile selector over the beam mode's profiles, then the profile's fields in a six-column grid, one row per
// family (owner, 2026-12-05; edi ADR-0017 §5): CW U V W X Y, then the asymmetry, then the mixing η; TOF σ, then
// γ, then α β. The peak window `cutoff_fwhm` is in Extras (PeakExtrasGroup).
Column {
    id: group

    property ExperimentViewModel experiment: null
    // A resolution table replaces the width laws (ADR-0129): the table shows, and the law rows do not.
    readonly property bool table: experiment !== null && experiment.resolutionTable

    spacing: AppSizes.groupContentSpacing
    // One six-column grid for every field row of the group, as Peak profile · Sample; a shorter row leaves its last
    // cells empty.
    readonly property int gridColumns: AppSizes.fieldColumns(6, 6, EaStyle.Sizes.sideBarContentWidth, AppSizes.inputSpacing, "deg\u00b2")

    EaElements.GroupRow {
        spacing: AppSizes.inputSpacing
        SelectorField {
            objectName: "peak.type"
            uid: "peak.type"
            options: group.experiment ? group.experiment.peakTypeOptions : null
            token: group.experiment ? group.experiment.peakType : ""
            reselect: true
            onSelected: token => group.experiment.peakType = token
            writable: group.experiment === null || (group.experiment.instrumentLock !== "locked" && group.experiment.instrumentFile === "" && !group.table)
            disabledReason: qsTr("The calibrated instrument fixes the peak profile")
        }
    }
    // The instrument lock and, when the resolution came from one, the instrument file, each half the row as the Instrument
    // group's paired selectors (ADR-0129): Locked fixes every instrument parameter, Unlocked lets a calibration fit vary
    // them again.
    EaElements.GroupRow {
        id: lockRow

        readonly property real fieldWidth: (EaStyle.Sizes.sideBarContentWidth - spacing) / 2

        visible: group.experiment !== null && group.experiment.holdsInstrument
        spacing: AppSizes.inputSpacing
        SelectorField {
            width: lockRow.fieldWidth
            objectName: "peak.instrumentLock"
            uid: "instrument_file.locked"
            dictionaryOptions: false
            options: group.experiment ? group.experiment.instrumentLockOptions : null
            token: group.experiment ? group.experiment.instrumentLock : ""
            onSelected: token => group.experiment.instrumentLock = token
            helpText: qsTr("Locked: every instrument parameter is fixed and a fit refines only the sample. Unlocked: the instrument parameters can be fitted, as on a standard.")
        }
        ValueField {
            width: lockRow.fieldWidth
            objectName: "peak.instrumentFile"
            visible: group.experiment !== null && group.experiment.instrumentFile !== ""
            uid: "instrument_file.name"
            editable: false
            fieldValue: group.experiment ? group.experiment.instrumentFile : ""
        }
    }

    // The rows in order: the width (CW U V W X Y Z, or TOF σ), the TOF Lorentzian γ, the back-to-back exponentials
    // α β, the asymmetry, then the mixing η and any other field. Five rows whatever the experiment, so the next one
    // keeps them; each row's fields follow it (ParameterGrid), an empty one hidden.
    Repeater {
        model: group.experiment ? 5 : 0
        delegate: ParameterGrid {
            required property int index

            visible: fieldCount > 0 && !(group.table && index < 3)
            fields: group.experiment ? [group.experiment.peakGaussian, group.experiment.peakLorentzian, group.experiment.peakBackToBack, group.experiment.peakAsymmetry, group.experiment.peakOther][index] : null
            prefix: "peak"
            sharedColumns: index === 2 && fieldCount > 6 ? 4 : group.gridColumns
        }
    }

    // The file's resolution table, read only: the position, then each column the file gives (ADR-0129).
    DataTable {
        id: resolutionTable

        readonly property PeakTableListModel knots: group.table ? group.experiment.peakTableRows : null
        readonly property list<string> given: knots ? knots.columns : []
        readonly property list<string> items: [group.experiment && group.experiment.beamMode === ExperimentViewModel.TimeOfFlight ? "peak_table.d_spacing" : "peak_table.two_theta", "peak_table.broad_gauss_fwhm", "peak_table.broad_gauss_variance", "peak_table.broad_lorentz_fwhm", "peak_table.rise_alpha", "peak_table.decay_beta", "peak_table.centre_shift"]
        function shown(uid, value) {
            return ApplicationInfo.formShownValue(uid, value, true);
        }

        objectName: "peak.resolutionTable"
        visible: group.table
        width: EaStyle.Sizes.sideBarContentWidth
        readOnly: true
        sourceModel: knots
        columnKinds: ["index"].concat(items.map(item => given.includes(item) ? "number" : 0.001))

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: resolutionTable.items[0]
                withUnits: true
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[1])
                uid: resolutionTable.items[1]
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[2])
                uid: resolutionTable.items[2]
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[3])
                uid: resolutionTable.items[3]
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[4])
                uid: resolutionTable.items[4]
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[5])
                uid: resolutionTable.items[5]
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[6])
                uid: resolutionTable.items[6]
            }
        }
        delegate: TableRow {
            id: tableRow

            required property real position
            required property real gaussianFwhm
            required property real gaussianVariance
            required property real lorentzianFwhm
            required property real riseAlpha
            required property real decayBeta
            required property real centreShift

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                text: tableRow.index + 1
            }
            NumberLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[0])
                number: resolutionTable.shown(resolutionTable.items[0], tableRow.position)
                full: NumberText.plainFull(tableRow.position)
            }
            NumberLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[1])
                number: resolutionTable.shown(resolutionTable.items[1], tableRow.gaussianFwhm)
                full: NumberText.plainFull(tableRow.gaussianFwhm)
            }
            NumberLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[2])
                number: resolutionTable.shown(resolutionTable.items[2], tableRow.gaussianVariance)
                full: NumberText.plainFull(tableRow.gaussianVariance)
            }
            NumberLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[3])
                number: resolutionTable.shown(resolutionTable.items[3], tableRow.lorentzianFwhm)
                full: NumberText.plainFull(tableRow.lorentzianFwhm)
            }
            NumberLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[4])
                number: resolutionTable.shown(resolutionTable.items[4], tableRow.riseAlpha)
                full: NumberText.plainFull(tableRow.riseAlpha)
            }
            NumberLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[5])
                number: resolutionTable.shown(resolutionTable.items[5], tableRow.decayBeta)
                full: NumberText.plainFull(tableRow.decayBeta)
            }
            NumberLabel {
                horizontalAlignment: Text.AlignRight
                visible: resolutionTable.given.includes(resolutionTable.items[6])
                number: resolutionTable.shown(resolutionTable.items[6], tableRow.centreShift)
                full: NumberText.plainFull(tableRow.centreShift)
            }
        }
    }
}
