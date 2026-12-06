// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `absorption`: the family selector over the beam mode's families and the family's one field beside it, CW μR or TOF
// ABSCOR1, none nothing. One selector and one field share a row, each half of it, as Background's Type and
// Estimation mode do (the owner, 2026-11-30).
EaElements.GroupRow {
    id: group

    property ExperimentViewModel experiment: null
    readonly property real halfWidth: (EaStyle.Sizes.sideBarContentWidth - AppSizes.inputSpacing) / 2

    spacing: AppSizes.inputSpacing

    SelectorField {
        objectName: "absorption.type"
        width: group.halfWidth
        uid: "absorption.type"
        options: group.experiment ? group.experiment.absorptionTypeOptions : null
        token: group.experiment ? group.experiment.absorptionType : ""
        onSelected: token => group.experiment.absorptionType = token
    }
    ParameterGrid {
        fields: group.experiment ? group.experiment.absorption : null
        prefix: "absorption"
        rowWidth: group.halfWidth
        sharedColumns: 1
    }
}
