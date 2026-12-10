// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle

import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `peak` with `microstructure`, the one Peak profile group (owner, 2026-12-06): untitled at its top the profile, its
// cutoff and its mixing (η, when the profile has it); then Instrument, the instrument's widths and asymmetry in a
// six-column grid, one row per family (CW U V W X Y, then the asymmetry; TOF σ, then γ, then α β); then Microstructure,
// a table of the phases and their models, and below it the selected phase's size and strain fields.
Column {
    id: group

    property ExperimentViewModel experiment: null
    // A resolution table replaces the width laws (ADR-0129): the table shows, and the law rows do not.
    readonly property bool table: experiment !== null && experiment.resolutionTable

    spacing: AppSizes.groupContentSpacing
    readonly property int gridColumns: AppSizes.fieldColumns(6, 6, EaStyle.Sizes.sideBarContentWidth, AppSizes.inputSpacing, "deg\u00b2")
    readonly property bool powder: experiment !== null && experiment.sampleForm === ExperimentViewModel.Powder

    // A section's title inside the group, in PT Sans Bold as the Project page's names (ADR-0015 §10).
    component SectionTitle: EaElements.Label {
        width: parent ? parent.width : 0
        font.family: EaStyle.Fonts.ptSansBold.name
        font.styleName: "Bold"
    }

    EaElements.GroupRow {
        spacing: AppSizes.inputSpacing
        SelectorField {
            objectName: "peak_profile.function"
            uid: "peak_profile.function"
            options: group.experiment ? group.experiment.peakTypeOptions : null
            token: group.experiment ? group.experiment.peakType : ""
            reselect: true
            onSelected: token => group.experiment.peakType = token
            writable: group.experiment === null || (group.experiment.instrumentLock !== "locked" && group.experiment.instrumentFile === "" && !group.table)
            disabledReason: qsTr("The calibrated instrument fixes the peak profile")
        }
        ValueField {
            objectName: "peak_profile.cutoff_widths"
            uid: "peak_profile.cutoff_widths"
            fieldValue: group.experiment ? group.experiment.cutoffFwhm : ""
            accepts: "number"
            onCommitted: text => group.experiment.cutoffFwhm = Number(text)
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
    ParameterGrid {
        visible: fieldCount > 0
        fields: group.experiment ? group.experiment.peakOther : null
        prefix: "peak_profile"
        sharedColumns: group.gridColumns
    }

    // Each section title stands one group spacing above its content's first visible line (owner, 2026-12-06): the
    // Microstructure table's border, or here the capitals of the first field title, whose label carries its font's
    // room above them; so this title gives that room back.
    EaElements.Label {
        id: fieldTitleProbe
        visible: false
        text: "U"
    }
    FontMetrics {
        id: fieldTitleMetrics
        font: fieldTitleProbe.font
    }
    SectionTitle {
        objectName: "peak_profile.section.instrument"
        height: implicitHeight - Math.max(0, Math.round(fieldTitleMetrics.ascent + fieldTitleMetrics.tightBoundingRect("U").y))
        text: Session.categoryTitle("instrument_profile")
    }
    // The width (CW U V W X Y, or TOF σ), the TOF Lorentzian γ, the back-to-back exponentials α β, then the
    // asymmetry; each row's fields follow it (ParameterGrid), an empty one hidden.
    Repeater {
        model: group.experiment ? 4 : 0
        delegate: ParameterGrid {
            required property int index

            visible: fieldCount > 0 && !(group.table && index < 3)
            fields: group.experiment ? [group.experiment.peakGaussian, group.experiment.peakLorentzian, group.experiment.peakBackToBack, group.experiment.peakAsymmetry][index] : null
            prefix: "instrument_profile"
            sharedColumns: index === 2 && fieldCount > 6 ? 4 : group.gridColumns
        }
    }

    // The file's resolution table, read only: the position, then each column the file gives (ADR-0129).
    DataTable {
        id: resolutionTable

        readonly property PeakTableListModel knots: group.table ? group.experiment.peakTableRows : null
        readonly property list<string> given: knots ? knots.columns : []
        readonly property list<string> items: [group.experiment && group.experiment.beamMode === ExperimentViewModel.TimeOfFlight ? "instrument_profile_table.d_spacing" : "instrument_profile_table.two_theta", "instrument_profile_table.broad_gauss_fwhm", "instrument_profile_table.broad_gauss_variance", "instrument_profile_table.broad_lorentz_fwhm", "instrument_profile_table.rise_alpha", "instrument_profile_table.decay_beta", "instrument_profile_table.centre_shift"]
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

    SectionTitle {
        objectName: "peak_profile.section.microstructure"
        visible: group.powder
        text: Session.categoryTitle("microstructure")
    }
    MicrostructureTable {
        id: microstructure

        visible: group.powder
        experiment: group.experiment
        rows: group.experiment ? group.experiment.microstructureTable : null
        prefix: "microstructure"
        choiceOptions: group.experiment ? {
            "size_model": group.experiment.sizeModelOptions,
            "strain_model": group.experiment.strainModelOptions,
            "shape": group.experiment.crystalliteShapeOptions  // the Form cell's options, by the item it sets
            ,
            "shape_axis": group.experiment.shapeAxisOptions,
            "size_axial_form": group.experiment.axialFormOptions
        } : ({})
    }
    // The selected phase's fields (owner, 2026-12-06): its size fields, then its strain fields from a new row, six to a
    // row, a little apart from the size fields so the two read as two sets; the table's selected row says whose they are.
    Repeater {
        model: group.powder && group.experiment ? group.experiment.microstructureLines.filter(line => line.phase === microstructure.currentPhase) : []
        delegate: ParameterGrid {
            required property microstructureLine modelData

            visible: fieldCount > 0
            topPadding: modelData.kind === "strain" ? EaStyle.Sizes.fontPixelSize * 0.5 : 0
            fields: modelData.fields
            prefix: `microstructure.${modelData.phase}.${modelData.kind}`
            sharedColumns: group.gridColumns
        }
    }
}
