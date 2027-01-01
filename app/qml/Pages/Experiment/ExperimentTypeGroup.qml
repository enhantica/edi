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
// A grid three wide, or two in a narrow dialog, so each name fits (edi ADR-0017 §2): each box sets its own width, as the base's divides the
// row by its parent's children.
Grid {
    id: row

    property ProjectViewModel project: null
    property ExperimentViewModel experiment: null
    property int experimentIndex: -1
    // The row the dialog was opened for (RowTableModel.keptRow): no choice is written once it is gone.
    property var experimentRow: null
    // Create experiment's selectors: the type the new experiment will take (ProjectViewModel.setNewExperimentType).
    property bool creating: false
    // While a choice is applied, which makes the experiment's row anew.
    property bool choosing: false
    // Create experiment holds files, which were read for this type.
    property bool drafting: false
    // A loaded instrument belongs to its experiment type.
    readonly property bool calibrated: !creating && experiment !== null && (experiment.instrumentFile !== "" || experiment.resolutionTable)
    // The type axes may change while nothing measured is held: a calculation grid, or a single crystal with no
    // reflections loaded yet.
    readonly property bool editable: creating ? project !== null && !drafting : experiment !== null && experiment.calculationOnly && !calibrated
    readonly property string fixedReason: experiment === null && !creating ? qsTr("Add an experiment first") : drafting ? qsTr("Fixed by the loaded files: cancel to start again") : calibrated ? qsTr("Create a new experiment to keep the calibrated instrument of %1").arg(experiment.name) : qsTr("Fixed by the measured data: an experiment without data can change its type")
    readonly property string noAlternativeReason: qsTr("No other value is available for this experiment type")
    property real availableWidth: EaStyle.Sizes.sideBarContentWidth
    readonly property real cellWidth: (availableWidth - (row.columns - 1) * row.columnSpacing) / row.columns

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
        if (creating) {
            project.setNewExperimentType(axis, token);
        } else if (experimentRow?.valid !== false) {
            choosing = true;
            ApplicationInfo.chooseExperimentType(axis, token);
            choosing = false;
        }
    }

    objectName: "experimentType"
    columns: 3
    columnSpacing: AppSizes.inputSpacing
    rowSpacing: AppSizes.groupContentSpacing

    SelectorField {
        id: sampleForm
        objectName: `${row.objectName}.sampleForm`
        tagFamily: "sampleForm"
        width: row.cellWidth
        uid: "experiment_type.sample_form"
        options: row.creating ? (row.project ? row.project.newExperimentSampleFormOptions : null) : row.experiment ? row.experiment.sampleFormOptions : null
        token: row.creating ? (row.project ? row.project.newExperimentSampleFormToken : "") : row.experiment ? row.experiment.sampleFormToken : ""
        enabled: row.canChoose(options, token)
        disabledReason: row.editable ? row.noAlternativeReason : row.fixedReason
        onSelected: token => row.choose("sampleForm", token)
    }
    SelectorField {
        id: beamMode
        objectName: `${row.objectName}.beamMode`
        tagFamily: "beamMode"
        width: row.cellWidth
        uid: "experiment_type.beam_mode"
        options: row.creating ? (row.project ? row.project.newExperimentBeamModeOptions : null) : row.experiment ? row.experiment.beamModeOptions : null
        token: row.creating ? (row.project ? row.project.newExperimentBeamModeToken : "") : row.experiment ? row.experiment.beamModeToken : ""
        enabled: row.canChoose(options, token)
        disabledReason: row.editable ? row.noAlternativeReason : row.fixedReason
        onSelected: token => row.choose("beamMode", token)
    }
    SelectorField {
        id: radiationProbe
        objectName: `${row.objectName}.radiationProbe`
        tagFamily: "probe"
        width: row.cellWidth
        uid: "experiment_type.radiation_probe"
        options: row.creating ? (row.project ? row.project.newExperimentRadiationProbeOptions : null) : row.experiment ? row.experiment.radiationProbeOptions : null
        token: row.creating ? (row.project ? row.project.newExperimentRadiationProbeToken : "") : row.experiment ? row.experiment.radiationProbeToken : ""
        enabled: row.canChoose(options, token)
        disabledReason: row.editable ? row.noAlternativeReason : row.fixedReason
        onSelected: token => row.choose("radiationProbe", token)
    }
    SelectorField {
        id: scatteringType
        objectName: `${row.objectName}.scatteringType`
        tagFamily: "scatteringType"
        width: row.cellWidth
        uid: "experiment_type.scattering_type"
        options: row.creating ? (row.project ? row.project.newExperimentScatteringTypeOptions : null) : row.experiment ? row.experiment.scatteringTypeOptions : null
        token: row.creating ? (row.project ? row.project.newExperimentScatteringTypeToken : "") : row.experiment ? row.experiment.scatteringTypeToken : ""
        enabled: row.canChoose(options, token)
        disabledReason: row.editable ? row.noAlternativeReason : row.fixedReason
        onSelected: token => row.choose("scatteringType", token)
    }
    // One admitted value each, so the boxes show it and take no choice: the dimensionality, and the polarisation of
    // the probe (ADR-0054).
    SelectorField {
        id: dimensionality
        objectName: `${row.objectName}.dimensionality`
        tagFamily: "dimensionality"
        width: row.cellWidth
        uid: "experiment_type.dimensionality"
        options: row.creating ? (row.project ? row.project.newExperimentDimensionalityOptions : null) : row.experiment ? row.experiment.dimensionalityOptions : null
        token: row.creating ? (row.project ? row.project.newExperimentDimensionalityToken : "") : row.experiment ? row.experiment.dimensionalityToken : ""
        enabled: false
        disabledReason: qsTr("Only one value is supported for now")
    }
    // The neutron's polarisation, so hidden for X-rays (the owner, 2026-11-16).
    SelectorField {
        id: polarisation
        objectName: `${row.objectName}.polarisation`
        tagFamily: "polarisation"
        visible: row.creating ? row.project !== null && row.project.newExperimentRadiationProbeToken !== "xray" : row.experiment !== null && row.experiment.radiationProbeToken !== "xray"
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
        options: row.creating ? (row.project ? row.project.newExperimentPolarisationOptions : null) : row.experiment ? row.experiment.polarisationOptions : null
        token: row.creating ? (row.project ? row.project.newExperimentPolarisationToken : "") : row.experiment ? row.experiment.polarisationToken : ""
        enabled: false
        disabledReason: qsTr("Only one value is supported for now")
    }
}
