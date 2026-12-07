// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The magnetic symmetry analysis of the current Crystal structure, on the Structure page's Tools tab (owner,
// 2026-11-28, sidebar tabs by role; edi ADR-0017 §2): a button that opens the symmetry popup for it, where the
// magnetic subgroups are found and chosen. A Magnetic structure is analysed from the Crystal structure it came from.
SideBarGroup {
    id: group

    property ProjectViewModel project: null
    property StructureViewModel structure: null
    // The popup this group opens (MagneticPopup), declared on the page.
    property Component popupComponent: null

    readonly property int parentIndex: {
        if (project === null || structure === null || project.structures.count === 0)
            return -1;
        return structure.magnetic ? project.magneticAnalysisInput(project.currentStructureIndex).parent : project.currentStructureIndex;
    }

    readonly property string openKey: "Tools:magnetic_analysis"
    pinKey: openKey
    objectName: "group.magnetic_analysis"
    collapsed: !SideBarGroups.isOpen(openKey, group)
    onCollapsedChanged: SideBarGroups.setOpen(openKey, !collapsed, group)
    last: SideBarGroups.isLast(group)
    title: qsTr("Magnetic symmetry analysis")
    icon: "ed:magnetic-form-factors"

    Column {
        width: parent ? parent.width : 0
        spacing: AppSizes.groupContentSpacing

        EaElements.Label {
            width: parent.width
            wrapMode: Text.Wrap
            color: EaStyle.Colors.themeForegroundMinor
            text: group.parentIndex >= 0 ? qsTr("Find magnetic space groups of the crystal for the selected propagation vectors.") : qsTr("Load the matching Crystal parent to analyse this magnetic structure.")
        }
        EaElements.SideBarButton {
            objectName: "spaceGroup.magneticAnalysis"
            wide: true  // the row to itself, as the sidebar's other single actions
            enabled: group.parentIndex >= 0 && group.popupComponent !== null
            fontIcon: "ed:magnetic-form-factors"
            text: qsTr("Magnetic symmetry analysis…")
            onClicked: {
                const input = group.project.magneticAnalysisInput(group.project.currentStructureIndex);
                if (input.parent < 0)
                    return;
                const popup = group.popupComponent.createObject(Overlay.overlay, {
                    project: group.project,
                    structureIndex: input.parent,
                    initialMembers: input.members,
                    structure: group.project.structureAt(input.parent)
                }) as MagneticPopup;
                popup.open();
            }
        }
    }
}
