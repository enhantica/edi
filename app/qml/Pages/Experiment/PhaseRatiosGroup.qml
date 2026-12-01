// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Elements as EaElements

import edi.app

// Linked structures' part on Extra: whether the experiment set shares this experiment's phase ratios (edi ADR-0087).
// The other experiments of the set keep their own overall scale and follow this one's ratios between the phases,
// through alias and constraint rows. A set-wide setting changed rarely, so it sits on Extra, not beside the scales
// on Main. Shown with several experiments and several linked structures; a refusal (every scale zero, members
// linking other structures) says why.
Column {
    id: group

    property ExperimentViewModel experiment: null
    property ProjectViewModel project: null

    spacing: AppSizes.groupContentSpacing

    EaElements.CheckBox {
        id: phaseRatios

        // Read again whenever the relation rows change.
        readonly property int relations: group.project && group.project.analysis ? group.project.analysis.constraints.count + group.project.analysis.aliases.count : 0
        readonly property int index: group.project ? group.project.currentExperimentIndex : -1

        objectName: "linkedStructure.phaseRatiosShared"
        text: qsTr("Share these phase ratios with the set")
        checked: relations >= 0 && index >= 0 && group.project.phaseRatiosShared(index)
        ToolTip.text: qsTr("The other experiments of the set keep their own overall scale and take this experiment's ratios between the phases")
        onToggled: {
            const wanted = checked;
            group.project.setPhaseRatiosShared(index, wanted);
            checked = Qt.binding(() => relations >= 0 && index >= 0 && group.project.phaseRatiosShared(index));
        }
    }
}
