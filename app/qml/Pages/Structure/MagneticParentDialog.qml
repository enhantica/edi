// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Elements as EaElements

import edi.app

AppDialog {
    id: dialog

    required property ProjectViewModel project
    required property Component analysisComponent
    required property int childIndex
    required property var parentIndexes

    property StructureViewModel child: null
    property var choices: []
    readonly property var selected: choices[parentChoice.currentIndex] ?? null

    objectName: "magneticParent.confirm"
    title: qsTr("Choose Crystal parent")
    modal: true
    standardButtons: Dialog.Ok | Dialog.Cancel
    contentWidth: AppSizes.fittedWidth(fields.children)
    contentHeight: fields.implicitHeight

    Component.onCompleted: {
        child = project.structureAt(childIndex);
        const options = parentIndexes.map(index => {
            const structure = project.structureAt(index);
            return {
                index: index,
                structure: structure,
                name: structure?.name ?? ""
            };
        }).filter(choice => choice.structure !== null);
        if (options.length > 1)
            options.unshift({
                index: -1,
                name: qsTr("Select a Crystal structure")
            });
        choices = options;
        const ok = standardButton(Dialog.Ok);
        if (ok) {
            ok.objectName = "magneticParent.accept";
            ok.enabled = Qt.binding(() => dialog.selected?.index >= 0);
        }
    }

    onAccepted: {
        const choice = selected;
        if (!choice || choice.index < 0 || project === null || !project.takesChanges())
            return;
        if (project.structureAt(childIndex) !== child || project.structureAt(choice.index) !== choice.structure) {
            Session.reportRefusal(qsTr("The structures changed. Choose the Crystal parent again."));
            return;
        }
        const input = project.confirmedMagneticAnalysisInput(childIndex, choice.index);
        if (input.parent < 0) {
            Session.reportRefusal(qsTr("The chosen Crystal no longer matches the magnetic structure's parent."));
            return;
        }
        const popup = analysisComponent.createObject(dialog.parent, {
            project: dialog.project,
            structureIndex: input.parent,
            initialMembers: input.members,
            structure: choice.structure
        }) as MagneticPopup;
        popup.open();
    }
    onClosed: destroy()

    Column {
        id: fields
        width: dialog.contentWidth
        spacing: AppSizes.groupContentSpacing

        EaElements.Label {
            width: parent.width
            wrapMode: Text.Wrap
            text: qsTr("Choose the Crystal parent of %1 to analyse its magnetic propagation vectors.").arg(dialog.child?.name ?? "")
        }

        SearchableComboBox {
            id: parentChoice
            objectName: "magneticParent.parent"
            width: parent.width
            model: dialog.choices
            textRole: "name"
            displayText: currentIndex < 0 ? qsTr("Select a Crystal structure") : currentText
        }
    }
}
