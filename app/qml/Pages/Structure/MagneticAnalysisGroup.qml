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

    property var analysisInput: ({
            parent: -1,
            ambiguousParent: false,
            parentChoices: []
        })

    function refreshAnalysisInput() {
        const index = project === null ? -1 : project.currentStructureIndex;
        if (index >= 0 && structure !== null && structure.magnetic) {
            analysisInput = project.magneticAnalysisInput(index);
        } else {
            analysisInput = {
                parent: structure === null ? -1 : index,
                ambiguousParent: false,
                parentChoices: []
            };
        }
    }

    onProjectChanged: refreshAnalysisInput()
    onStructureChanged: refreshAnalysisInput()
    Connections {
        target: group.project
        function onProjectEdited() {
            group.refreshAnalysisInput();
        }
        function onCurrentStructureIndexChanged() {
            group.refreshAnalysisInput();
        }
    }

    readonly property string openKey: "Tools:magnetic_analysis"
    pinKey: openKey
    objectName: "group.magnetic_analysis"
    collapsed: !SideBarGroups.isOpen(openKey, group)
    onCollapsedChanged: SideBarGroups.setOpen(openKey, !collapsed, group)
    title: qsTr("Magnetic symmetry analysis")
    icon: "ed:magnetic-form-factors"

    Column {
        width: parent ? parent.width : 0
        spacing: AppSizes.groupContentSpacing

        EaElements.Label {
            width: parent.width
            wrapMode: Text.Wrap
            color: EaStyle.Colors.textSecondary
            font.pixelSize: EaStyle.Sizes.textMinorPixelSize
            text: {
                if (group.analysisInput.ambiguousParent)
                    return qsTr("Several Crystal rows match. Choose the parent you want to analyse.");
                if (group.analysisInput.parentChoices.length > 0)
                    return qsTr("Choose the Crystal parent to analyse this structure's propagation vectors.");
                return group.analysisInput.parent >= 0 ? qsTr("Find magnetic space groups of the crystal for the selected propagation vectors.") : qsTr("Load the matching Crystal parent to analyse this magnetic structure.");
            }
        }
        EaElements.SideBarButton {
            objectName: "spaceGroup.magneticAnalysis"
            wide: true  // the row to itself, as the sidebar's other single actions
            enabled: group.popupComponent !== null && (group.analysisInput.parent >= 0 || group.analysisInput.parentChoices.length > 0)
            fontIcon: "ed:magnetic-form-factors"
            text: group.analysisInput.parentChoices.length > 0 ? qsTr("Choose Crystal parent…") : qsTr("Magnetic symmetry analysis…")
            onClicked: {
                if (!group.project.takesChanges())
                    return;
                const input = group.project.magneticAnalysisInput(group.project.currentStructureIndex);
                if (input.parentChoices.length > 0) {
                    const dialog = magneticParentComponent.createObject(Overlay.overlay, {
                        project: group.project,
                        analysisComponent: group.popupComponent,
                        childIndex: input.child,
                        parentIndexes: input.parentChoices
                    }) as AppDialog;
                    dialog.open();
                    return;
                }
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

    Component {
        id: magneticParentComponent
        MagneticParentDialog {}
    }
}
