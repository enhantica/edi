// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle

import EasyApplication.Gui.Elements as EaElements

import edi.app

// `peak` with `microstructure`, the one Peak profile group (owner, 2026-12-06): untitled at its top the profile, its
// cutoff and its mixing (η, when the profile has it); then Instrument, the instrument's widths and asymmetry in a
// six-column grid, one row per family (CW U V W X Y, then the asymmetry; TOF σ, then γ, then α β); then Microstructure,
// a table of the phases and their models, and below it the selected phase's size and strain fields.
Column {
    id: group

    property ExperimentViewModel experiment: null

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
            onSelected: token => group.experiment.peakType = token
        }
        ValueField {
            objectName: "peak_profile.cutoff_widths"
            uid: "peak_profile.cutoff_widths"
            fieldValue: group.experiment ? group.experiment.cutoffFwhm : ""
            accepts: "number"
            onCommitted: text => group.experiment.cutoffFwhm = Number(text)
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

            visible: fieldCount > 0
            fields: group.experiment ? [group.experiment.peakGaussian, group.experiment.peakLorentzian, group.experiment.peakBackToBack, group.experiment.peakAsymmetry][index] : null
            prefix: "instrument_profile"
            sharedColumns: group.gridColumns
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
