// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle

import EasyApplication.Gui.Elements as EaElements

import edi.app

// `peak`, "Peak profile · Instrument":
// the profile selector over the beam mode's profiles, then the profile's fields in a six-column grid, one row per
// family (owner, 2026-12-05; edi ADR-0017 §5): CW U V W X Y, then the asymmetry, then the mixing η; TOF σ, then
// γ, then α β. The peak window `cutoff_fwhm` is in Extras (PeakExtrasGroup).
Column {
    id: group

    property ExperimentViewModel experiment: null

    spacing: AppSizes.groupContentSpacing
    // One six-column grid for every field row of the group, as Peak profile · Microstructure; a shorter row leaves its last
    // cells empty.
    readonly property int gridColumns: AppSizes.fieldColumns(6, 6, EaStyle.Sizes.sideBarContentWidth, AppSizes.inputSpacing, "deg\u00b2")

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

    // The rows in order: the width (CW U V W X Y, or TOF σ), the TOF Lorentzian γ, the back-to-back exponentials
    // α β, the asymmetry, then the mixing η and any other field. Five rows whatever the experiment, so the next one
    // keeps them; each row's fields follow it (ParameterGrid), an empty one hidden.
    Repeater {
        model: group.experiment ? 5 : 0
        delegate: ParameterGrid {
            required property int index

            visible: fieldCount > 0
            fields: group.experiment ? [group.experiment.peakGaussian, group.experiment.peakLorentzian, group.experiment.peakBackToBack, group.experiment.peakAsymmetry, group.experiment.peakOther][index] : null
            prefix: "peak"
            sharedColumns: group.gridColumns
        }
    }
}
