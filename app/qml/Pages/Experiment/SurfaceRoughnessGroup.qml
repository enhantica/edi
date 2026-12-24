// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `surface_roughness`: the model and its two parameters on one row, and below it what choosing a model states about the
// measurement. An experiment that cannot have the correction shows the reason in place of the choice.
Column {
    id: group

    property ExperimentViewModel experiment: null
    readonly property bool admitted: experiment !== null && experiment.surfaceRoughnessRefusal === ""
    readonly property bool neutron: experiment !== null && experiment.radiationProbeToken === "neutron"
    readonly property real halfWidth: (EaStyle.Sizes.sideBarContentWidth - AppSizes.inputSpacing) / 2

    spacing: AppSizes.groupContentSpacing

    component Note: EaElements.Label {
        width: EaStyle.Sizes.sideBarContentWidth
        wrapMode: Text.Wrap
        color: EaStyle.Colors.textSecondary
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
    }

    EaElements.GroupRow {
        // A model stays in reach when the experiment no longer admits it, so it can be set back to none.
        visible: group.admitted || (group.experiment !== null && group.experiment.surfaceRoughnessType !== "none")
        spacing: AppSizes.inputSpacing
        SelectorField {
            objectName: "surface_roughness.type"
            width: group.halfWidth
            uid: "surface_roughness.type"
            options: group.experiment ? group.experiment.surfaceRoughnessTypeOptions : null
            token: group.experiment ? group.experiment.surfaceRoughnessType : ""
            onSelected: token => group.experiment.surfaceRoughnessType = token
        }
        ParameterGrid {
            fields: group.experiment ? group.experiment.surfaceRoughness : null
            prefix: "surface_roughness"
            rowWidth: group.halfWidth
            sharedColumns: 2
        }
    }
    Note {
        objectName: "surface_roughness.refusal"
        visible: group.experiment !== null && !group.admitted
        text: group.experiment ? qsTr("Not available: %1.").arg(group.experiment.surfaceRoughnessRefusal) : ""
    }
    Note {
        objectName: "surface_roughness.geometry"
        visible: group.admitted
        text: qsTr("A model states that the sample is flat and was measured in symmetric reflection (Bragg-Brentano).")
    }
    Note {
        objectName: "surface_roughness.reading"
        visible: group.experiment !== null && group.experiment.surfaceRoughnessType !== "none"
        readonly property string pitschke: qsTr("At a = 0 there is no loss. Where a cannot be told from 0, b describes nothing.")
        readonly property string suortti: qsTr("At b = 0 or a = 1 there is no loss. At a = 0 there is a loss, and b is still measured.")
        text: group.experiment && group.experiment.surfaceRoughnessType === "pitschke" ? pitschke : suortti
    }
    Note {
        objectName: "surface_roughness.neutron"
        visible: group.admitted && group.neutron
        text: qsTr("The models were made for X-rays. For neutrons, a and b only describe how the intensity falls at low angles.")
    }
}
