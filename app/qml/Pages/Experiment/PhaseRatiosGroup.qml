// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Elements as EaElements

import edi.app

// Phase ratios on Extra (edi ADR-0087). The sharing scope uses its template experiment as the source,
// or the first experiment in the project when the selected experiment has no set.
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
        text: qsTr("Share phase ratios")
        checked: relations >= 0 && index >= 0 && group.project.phaseRatiosShared(index)
        ToolTip.text: qsTr("Experiments in the set use the template experiment's phase ratios. If the selected experiment has no set, all experiments use the first experiment's ratios. Each experiment keeps its own overall scale.")
        onToggled: {
            const wanted = checked;
            group.project.setPhaseRatiosShared(index, wanted);
            checked = Qt.binding(() => relations >= 0 && index >= 0 && group.project.phaseRatiosShared(index));
        }
    }
}
