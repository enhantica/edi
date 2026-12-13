// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// Create experiment and Type of <experiment> (the owner, 2026-12-07). Create has three sections: Type (the six type
// selectors), Data (Load data, optional) and Instrument resolution (Load resolution, optional); created without data,
// the experiment simulates. Type of <experiment> shows the same selectors for an experiment, locked where its data fix
// them; a choice applies at once, as one undoable step. App dialog buttons, short texts, no divider lines.
AppDialog {
    id: dialog
    objectName: creating ? "experiments.createDialog" : "experiments.typeDialog"

    property ProjectViewModel project: null
    property ExperimentViewModel experiment: null
    property int experimentIndex: -1
    property bool creating: true
    // Load data in Create experiment: the Experiments group's menu, into a new experiment of the chosen type.
    signal loadDataRequested(Item anchor)
    // Load instrument file in Create experiment, the same way.
    signal loadInstrumentRequested

    function openCreate() {
        creating = true;
        experiment = null;
        experimentIndex = -1;
        open();
    }
    // Follows the experiment at its slot: a type choice replaces the slot's view model, and the next choice must read
    // and change the replacement, not the one the dialog opened with.
    function openType(experiment: ExperimentViewModel, index: int) {
        creating = false;
        experimentIndex = index;
        dialog.experiment = Qt.binding(() => dialog.project && dialog.project.currentExperimentIndex === dialog.experimentIndex && dialog.project.currentExperiment ? dialog.project.currentExperiment : experiment);
        open();
    }

    // No item name in the title (the owner, 2026-12-08).
    title: creating ? qsTr("Create experiment") : Session.categoryTitle("experiment_type")
    // Modeless in a tutorial, whose card and Next are outside it.
    modal: !AppState.tutorialRunning
    enterAccepts: true
    // Type of <experiment> applies each choice at once and closes on OK (the approved design, 2026-12-07).
    standardButtons: creating ? Dialog.Ok | Dialog.Cancel : Dialog.Ok
    onAboutToShow: {
        const ok = standardButton(Dialog.Ok);
        if (ok) {
            ok.text = creating ? qsTr("Create") : qsTr("OK");
            // Named so a lesson step can point at it.
            ok.objectName = creating ? "experiments.createDialog.create" : "experiments.typeDialog.ok";
        }
    }
    onAccepted: if (creating && project)
        project.createExperiment()

    Column {
        spacing: AppSizes.groupContentSpacing * 1.5
        width: EaStyle.Sizes.sideBarContentWidth

        Section {
            visible: dialog.creating
            text: qsTr("Type")
        }
        ExperimentTypeGroup {
            objectName: dialog.creating ? "experiments.createDialog.type" : "experiments.typeDialog.type"
            project: dialog.project
            creating: dialog.creating
            experiment: dialog.experiment
            experimentIndex: dialog.experimentIndex
        }
        Section {
            visible: dialog.creating
            text: qsTr("Data")
        }
        EaElements.Label {
            visible: dialog.creating
            width: parent.width
            wrapMode: Text.WordWrap
            color: EaStyle.Colors.textSecondary
            font.pixelSize: EaStyle.Sizes.textMinorPixelSize
            text: qsTr("Optional. Without data the experiment simulates its pattern.")
        }
        EaElements.SideBarButton {
            id: loadData
            objectName: "experiments.createDialog.loadData"
            visible: dialog.creating
            width: parent.width
            fontIcon: "ed:upload"
            text: qsTr("Load data")
            // The experiment is made first, of the chosen type, and the data menu then loads into it: every route (file,
            // folder, web, browser) has an experiment to load into.
            onClicked: {
                dialog.close();
                if (dialog.project && dialog.project.createExperiment())
                    dialog.loadDataRequested(loadData);
            }
        }
        Section {
            visible: dialog.creating
            text: qsTr("Instrument file")
        }
        EaElements.SideBarButton {
            objectName: "experiments.createDialog.loadResolution"
            visible: dialog.creating
            width: parent.width
            // A single crystal has no instrument resolution (ADR-0129).
            enabled: dialog.project !== null && dialog.project.newExperimentSampleFormToken === "powder"
            fontIcon: "ed:upload"
            text: qsTr("Load instrument file")
            ToolTip.text: enabled ? "" : qsTr("Only a powder experiment has an instrument file")
            onClicked: {
                dialog.close();
                if (dialog.project && dialog.project.createExperiment())
                    dialog.loadInstrumentRequested();
            }
        }
    }

    component Section: EaElements.Label {
        font.bold: true
    }
}
