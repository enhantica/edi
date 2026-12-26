// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// `sequential_fit`: the scan's declaration, every item of it editable. The data directory, typed or chosen with the
// button inside it as Create project's Location, and the file pattern share a row in equal halves; the order and Save
// patterns stand under them in two boxes of the same halves.
Column {
    id: group

    property ProjectViewModel project: null
    property AnalysisViewModel analysis: null
    readonly property SequentialFitViewModel fit: analysis ? analysis.sequentialFit : null
    readonly property real half: (EaStyle.Sizes.sideBarContentWidth - AppSizes.inputSpacing) / 2
    readonly property bool joint: fit !== null && fit.bankExperiments.length > 0

    spacing: AppSizes.groupContentSpacing

    Row {
        spacing: AppSizes.inputSpacing

        ValueField {
            id: folderField

            objectName: "sequentialFit.dataDir"
            width: group.half
            rightPadding: browseButton.visible ? browseButton.width : padding
            horizontalAlignment: TextInput.AlignLeft
            uid: "sequential_fit.data_dir"
            fieldValue: group.fit ? group.fit.dataDir : ""
            shortened: contentWidth > width - leftPadding - rightPadding
            onCommitted: text => group.project.setDataFolder(text)

            EaElements.ToolButton {
                id: browseButton

                objectName: "sequentialFit.dataDir.browse"
                // A browser gives the app no folder to name: there the folder is typed, a place inside the project.
                visible: !WebFiles.available
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                width: height
                height: folderField.height - folderField.topInset
                fontIcon: "ed:open-folder"
                ToolTip.text: qsTr("Choose the folder of the scan's data files")
                showBackground: false
                onClicked: {
                    if (!group.project.takesChanges())
                        return;
                    // The chooser belongs to the project it was opened for: an answer after a change does nothing.
                    folderDialog.project = group.project;
                    folderDialog.open();
                }
            }
        }
        ValueField {
            objectName: "sequentialFit.filePattern"
            // A series of joint fits reads its experiments' patterns, below, and never this one.
            visible: !group.joint
            width: group.half
            horizontalAlignment: TextInput.AlignLeft
            uid: "sequential_fit.file_pattern"
            fieldValue: group.fit ? group.fit.filePattern : ""
            shortened: contentWidth > width - leftPadding - rightPadding
            onCommitted: text => group.project.setScanFilePattern(text)
        }
    }
    // One pattern per experiment of a series of joint fits, each selecting that experiment's files.
    Repeater {
        model: group.joint ? group.fit.bankExperiments : []

        ValueField {
            required property int index
            required property string modelData

            objectName: "sequentialFit.bankPattern." + modelData
            width: EaStyle.Sizes.sideBarContentWidth
            horizontalAlignment: TextInput.AlignLeft
            label: qsTr("Files of %1").arg(modelData)
            uid: "sequential_fit_experiment.file_pattern"
            fieldValue: group.fit && index < group.fit.bankPatterns.length ? group.fit.bankPatterns[index] : ""
            shortened: contentWidth > width - leftPadding - rightPadding
            onCommitted: text => group.project.setScanBankPattern(modelData, text)
        }
    }
    Row {
        spacing: AppSizes.inputSpacing

        CheckRowBox {
            objectName: "sequentialFit.reverse"
            width: group.half
            label: qsTr("Reverse order")
            toolTip: Session.tooltip("sequential_fit.reverse")
            hint: qsTr("last file first")
            checked: group.fit ? group.fit.reverse : false
            onToggled: checked => {
                if (!group.project.setScanReverse(checked))
                    Session.reportRefusal(group.project.lastError);
            }
        }
        CheckRowBox {
            objectName: "sequentialFit.savePatterns"
            width: group.half
            label: qsTr("Save patterns")
            toolTip: qsTr("After each dataset's fit, save its measured and calculated pattern as a CSV file in the project's analysis/patterns folder. A joint fit saves none: after it, use Save data as CSV, All datasets, on the pattern chart")
            hint: qsTr("CSV in analysis/patterns")
            checked: group.fit ? group.fit.savePatterns : false
            onToggled: checked => {
                group.fit.savePatterns = checked;
                Session.reportRefusal(group.project.lastError);
            }
        }
    }
    FolderDialog {
        id: folderDialog

        property ProjectViewModel project: null

        title: qsTr("Choose the folder of the scan's data files")
        currentFolder: DialogFolders.folder("loadData", "")
        onAccepted: {
            DialogFolders.remember("loadData", selectedFolder);
            if (project !== null && project === group.project)
                project.locateDataFolder(selectedFolder);
        }
    }
}
