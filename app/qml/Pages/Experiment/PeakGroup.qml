// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle

import EasyApplication.Gui.Elements as EaElements

import edi.app

// `peak`:
// the profile selector over the beam mode's profiles, the profile's fields a row per family, then its
// asymmetry fields when the profile declares asymmetry, with no subheadings for now (owner, 2026-09-29;
// edi ADR-0017 §5). The peak window `cutoff_fwhm` is in Extras (PeakExtrasGroup).
Column {
    id: group

    property ExperimentViewModel experiment: null

    spacing: AppSizes.groupContentSpacing
    // One grid for every field row of the group: five columns where five fields fit, else the most even rows of the
    // widest family; every row takes it, a shorter one leaving its last cells empty.
    readonly property int gridColumns: AppSizes.fieldColumns(5, 5, EaStyle.Sizes.sideBarContentWidth, AppSizes.inputSpacing, "deg\u00b2")

    EaElements.GroupRow {
        spacing: AppSizes.inputSpacing
        SelectorField {
            objectName: "peak.type"
            uid: "peak.type"
            options: group.experiment ? group.experiment.peakTypeOptions : null
            token: group.experiment ? group.experiment.peakType : ""
            onSelected: token => group.experiment.peakType = token
        }
    }

    // One row per family, each five fields wide so the columns line up and a shorter row leaves its last
    // cells empty (edi ADR-0017 §5): the back-to-back exponentials (α, β), the width (σ, size, strain, or the
    // CW U V W with TCH's X Y or the pseudo-Voigt's η₀ η₁), the TOF Lorentzian (γ, size, strain), then any
    // other field.
    Repeater {
        // Four rows whatever the experiment, so the next one keeps them; each row's fields follow it (ParameterGrid).
        model: group.experiment ? 4 : 0
        delegate: ParameterGrid {
            required property int index

            visible: fieldCount > 0
            fields: group.experiment ? [group.experiment.peakBackToBack, group.experiment.peakGaussian, group.experiment.peakLorentzian, group.experiment.peakOther][index] : null
            prefix: "peak"
            sharedColumns: group.gridColumns
        }
    }

    ParameterGrid {
        visible: fieldCount > 0
        fields: group.experiment ? group.experiment.peakAsymmetry : null
        prefix: "peak"
        sharedColumns: group.gridColumns
    }

    // Sample broadening (crysta ADR-0144): the phase, when several are linked, then its size and strain models, the
    // crystallite shape when the size model is one, the fields its models read with its isotropic size and strain
    // terms, then the models' coefficients by basis label.
    // A selector shares its row with every child of it, shown or not, so each row holds only those shown together.
    EaElements.GroupRow {
        spacing: AppSizes.inputSpacing
        visible: group.experiment !== null && group.experiment.broadeningPhaseOptions.count > 1
        SelectorField {
            objectName: "sample_broadening.structure_id"
            uid: "sample_broadening.structure_id"
            options: group.experiment ? group.experiment.broadeningPhaseOptions : null
            token: group.experiment ? group.experiment.broadeningPhase : ""
            onSelected: token => group.experiment.broadeningPhase = token
        }
    }
    EaElements.GroupRow {
        spacing: AppSizes.inputSpacing
        visible: group.experiment !== null && group.experiment.broadeningPhase !== ""
        SelectorField {
            objectName: "sample_broadening.size_model"
            uid: "sample_broadening.size_model"
            options: group.experiment ? group.experiment.sizeModelOptions : null
            token: group.experiment ? group.experiment.sizeModel : ""
            onSelected: token => group.experiment.sizeModel = token
        }
        SelectorField {
            objectName: "sample_broadening.strain_model"
            uid: "sample_broadening.strain_model"
            options: group.experiment ? group.experiment.strainModelOptions : null
            token: group.experiment ? group.experiment.strainModel : ""
            onSelected: token => group.experiment.strainModel = token
        }
    }
    EaElements.GroupRow {
        spacing: AppSizes.inputSpacing
        visible: group.experiment !== null && group.experiment.sizeModel === "shape"
        SelectorField {
            objectName: "sample_broadening.shape"
            uid: "sample_broadening.shape"
            options: group.experiment ? group.experiment.crystalliteShapeOptions : null
            token: group.experiment ? group.experiment.crystalliteShape : ""
            onSelected: token => group.experiment.crystalliteShape = token
        }
    }

    CrystallitePicture {
        visible: group.experiment !== null && group.experiment.sizeModel === "shape"
                 && group.experiment.crystalliteLengths !== ""
        mesh: group.experiment ? group.experiment.crystalliteMesh : ({})
        lengths: group.experiment ? group.experiment.crystalliteLengths : ""
    }

    ParameterGrid {
        visible: fieldCount > 0
        fields: group.experiment ? group.experiment.broadeningFields : null
        prefix: "sample_broadening"
        sharedColumns: group.gridColumns
    }

    EaElements.Label {
        objectName: "sample_broadening.hint"
        width: EaStyle.Sizes.sideBarContentWidth
        visible: text !== ""
        wrapMode: Text.WordWrap
        text: group.experiment ? group.experiment.broadeningHint : ""
    }

    ParameterGrid {
        visible: fieldCount > 0
        fields: group.experiment ? group.experiment.sizeCoefficients : null
        prefix: "size_coefficient"
        namesAsLabels: true
        sharedColumns: group.gridColumns
    }

    ParameterGrid {
        visible: fieldCount > 0
        fields: group.experiment ? group.experiment.strainCoefficients : null
        prefix: "strain_coefficient"
        namesAsLabels: true
        sharedColumns: group.gridColumns
    }
}
