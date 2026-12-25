// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `surface_roughness`: the model and its two parameters on one row. What a model states about the measurement is in the
// selector's tooltip, and how to read a and b in the parameters' own names.
EaElements.GroupRow {
    id: group

    property ExperimentViewModel experiment: null
    readonly property real halfWidth: (EaStyle.Sizes.sideBarContentWidth - AppSizes.inputSpacing) / 2

    spacing: AppSizes.inputSpacing

    SelectorField {
        objectName: "surface_roughness.type"
        width: group.halfWidth
        uid: "surface_roughness.type"
        options: group.experiment ? group.experiment.surfaceRoughnessTypeOptions : null
        token: group.experiment ? group.experiment.surfaceRoughnessType : ""
        helpText: Session.optionTooltip(uid, token) + "\n" + qsTr("A model states that the sample is flat and was measured in symmetric reflection (Bragg-Brentano).")
        onSelected: token => group.experiment.surfaceRoughnessType = token
    }
    ParameterGrid {
        fields: group.experiment ? group.experiment.surfaceRoughness : null
        prefix: "surface_roughness"
        rowWidth: group.halfWidth
        sharedColumns: 2
    }
}
