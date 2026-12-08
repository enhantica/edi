// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `experiment_type` (easydiffractionbeta's Diffraction radiation group), in the Experiments explorer under its
// table: the selected experiment's type axes before its instrument or measurements are loaded, and its
// dimensionality and polarisation (ADR-0054). A choice makes the experiment anew with that type
// (ProjectViewModel.setExperimentType). The four axes show their values by the dictionary's names (edi ADR-0051).
// Each axis lists every option; one no type crysta computes allows with the other choices is greyed and cannot be
// picked (Time-of-flight greys X-ray, X-ray greys Time-of-flight and single crystal; the owner, 2026-11-16).
// A grid three wide, so each name fits (edi ADR-0017 §2): each box sets its own width, as the base's divides the
// row by its parent's children.
Grid {
    id: row

    property ProjectViewModel project: null
    property ExperimentViewModel experiment: null
    property int experimentIndex: -1
    readonly property bool calibrated: experiment !== null && (experiment.instrumentLock === "locked" || experiment.instrumentFile !== "" || experiment.resolutionTable)
    readonly property bool editable: experiment !== null && experiment.calculationOnly && !calibrated
    readonly property string fixedReason: experiment === null ? qsTr("Add an experiment first") : calibrated ? qsTr("Create a new experiment to keep the calibrated instrument of %1").arg(experiment.name) : qsTr("The measured data fixes the experiment type")
    readonly property string noAlternativeReason: qsTr("No other value is available for this experiment type")
    readonly property real cellWidth: (EaStyle.Sizes.sideBarContentWidth - (row.columns - 1) * row.columnSpacing) / row.columns

    function canChoose(options: OptionListModel, token: string): bool {
        // The revision changes when availability changes without a new row count.
        if (!row.editable || options === null || options.revision === 0)
            return false;
        for (let i = 0; i < options.count; ++i) {
            const candidate = options.tokenAt(i);
            if (candidate !== token && options.isEnabled(candidate))
                return true;
        }
        return false;
    }

    // A choice on one axis makes the experiment anew; the selector returns to the stored value otherwise.
    function choose(axis, token) {
        ApplicationInfo.chooseExperimentType(axis, token);
    }

    objectName: "experimentType"
    columns: 3
    columnSpacing: AppSizes.inputSpacing
    rowSpacing: AppSizes.groupContentSpacing

    SelectorField {
        id: sampleForm
        objectName: "experimentType.sampleForm"
        width: row.cellWidth
        uid: "experiment_type.sample_form"
        options: row.experiment ? row.experiment.sampleFormOptions : null
        token: row.experiment ? row.experiment.sampleFormToken : ""
        enabled: row.canChoose(options, token)
        disabledReason: row.editable ? row.noAlternativeReason : row.fixedReason
        onSelected: token => row.choose("sampleForm", token)
    }
    SelectorField {
        id: beamMode
        objectName: "experimentType.beamMode"
        width: row.cellWidth
        uid: "experiment_type.beam_mode"
        options: row.experiment ? row.experiment.beamModeOptions : null
        token: row.experiment ? row.experiment.beamModeToken : ""
        enabled: row.canChoose(options, token)
        disabledReason: row.editable ? row.noAlternativeReason : row.fixedReason
        onSelected: token => row.choose("beamMode", token)
    }
    SelectorField {
        id: radiationProbe
        objectName: "experimentType.radiationProbe"
        width: row.cellWidth
        uid: "experiment_type.radiation_probe"
        options: row.experiment ? row.experiment.radiationProbeOptions : null
        token: row.experiment ? row.experiment.radiationProbeToken : ""
        enabled: row.canChoose(options, token)
        disabledReason: row.editable ? row.noAlternativeReason : row.fixedReason
        onSelected: token => row.choose("radiationProbe", token)
    }
    SelectorField {
        id: scatteringType
        objectName: "experimentType.scatteringType"
        width: row.cellWidth
        uid: "experiment_type.scattering_type"
        options: row.experiment ? row.experiment.scatteringTypeOptions : null
        token: row.experiment ? row.experiment.scatteringTypeToken : ""
        enabled: row.canChoose(options, token)
        disabledReason: row.editable ? row.noAlternativeReason : row.fixedReason
        onSelected: token => row.choose("scatteringType", token)
    }
    // One admitted value each, so the boxes show it and take no choice: the dimensionality, and the polarisation of
    // the probe (ADR-0054).
    SelectorField {
        id: dimensionality
        objectName: "experimentType.dimensionality"
        width: row.cellWidth
        uid: "experiment_type.dimensionality"
        options: row.experiment ? row.experiment.dimensionalityOptions : null
        token: row.experiment ? row.experiment.dimensionalityToken : ""
        enabled: false
        disabledReason: qsTr("Only one value is supported for now")
    }
    // The neutron's polarisation, so hidden for X-rays (the owner, 2026-11-16).
    SelectorField {
        id: polarisation
        objectName: "experimentType.polarisation"
        visible: row.experiment !== null && row.experiment.radiationProbeToken !== "xray"
        width: row.cellWidth
        // "Polarisation" where the whole title does not fit beside its two neighbours (the owner, 2026-11-23).
        label: titleMetrics.advanceWidth + EaStyle.Sizes.fontPixelSize * 2 <= width ? qsTr("Neutron polarisation") : qsTr("Polarisation")
        TextMetrics {
            id: titleMetrics
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            text: qsTr("Neutron polarisation")
        }
        uid: "experiment_type.polarisation"
        options: row.experiment ? row.experiment.polarisationOptions : null
        token: row.experiment ? row.experiment.polarisationToken : ""
        enabled: false
        disabledReason: qsTr("Only one value is supported for now")
    }
}
