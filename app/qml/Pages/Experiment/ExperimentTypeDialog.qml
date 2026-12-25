// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// Create experiment and Type of <experiment> (the owner, 2026-12-07). Create has three sections: Type (the six type
// selectors), Instrument (a file, and the wavelength or the d-to-TOF conversion) and Data; created without data, the experiment simulates. It stays open
// while files load, the instrument file first as it gives the wavelength or the d-to-TOF conversion the data need. The
// first file chosen creates the experiment, Create keeps it with its files as one undo step, and Cancel takes it back
// (ProjectViewModel.beginExperimentDraft, edi ADR-0149). Type of <experiment> shows the same selectors for an experiment, locked where its data fix
// them; a choice applies at once, as one undoable step. App dialog buttons, short texts, no divider lines.
AppDialog {
    id: dialog
    objectName: creating ? "experiments.createDialog" : "experiments.typeDialog"

    property ProjectViewModel project: null
    property ExperimentViewModel experiment: null
    property int experimentIndex: -1
    property bool creating: true
    // The experiment its files load into, once one was chosen.
    readonly property ExperimentViewModel draft: creating && project ? project.draftExperiment : null
    // A menu, a chooser or a question about a file is open, or a file is still loading or being calculated: Create waits
    // for it.
    property bool waiting: false
    // One file at a time: a refused one goes back alone only while nothing was loaded after it.
    readonly property bool busy: project !== null && (project.draftWaiting || project.loadingData || project.listingDatasetFolder)
    // OK or Cancel has ended the draft; closed any other way, it is cancelled.
    property bool finished: false
    // The Experiments group's menus, to open under the button.
    signal loadDataRequested(Item anchor)
    signal loadInstrumentRequested(Item anchor)
    signal cancelled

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
    enterAccepts: !waiting && (!creating || valueFields.acceptable)
    // A press outside would lose the files loaded: only Create, Cancel and Escape close it then.
    closePolicy: AppState.tutorialRunning || draft !== null ? Popup.CloseOnEscape : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    // Type of <experiment> applies each choice at once and closes on OK (the approved design, 2026-12-07).
    standardButtons: creating ? Dialog.Ok | Dialog.Cancel : Dialog.Ok
    function setOk() {
        const ok = standardButton(Dialog.Ok);
        if (ok)
            ok.enabled = !creating || !waiting && valueFields.acceptable;
    }
    onWaitingChanged: setOk()
    // The values the user typed, for the experiment about to be made.
    function typedValues(): var {
        return valueFields.answers(true);
    }
    // The dialog stays open on a draft that could not be finished, with the choices still open for it: those go only
    // once the experiment is taken back.
    function finish(keep: bool) {
        finished = true;
        if (project && !project.finishExperimentDraft(keep))
            Qt.callLater(dialog.open);
        else if (!keep)
            cancelled();
    }
    onProjectChanged: {
        finished = true;
        close();
    }
    onAboutToShow: {
        finished = false;
        if (creating && project)
            valueFields.fill(project.newExperimentValues, false);
        const ok = standardButton(Dialog.Ok);
        if (ok) {
            ok.text = creating ? qsTr("Create") : qsTr("OK");
            // Named so a lesson step can point at it.
            ok.objectName = creating ? "experiments.createDialog.create" : "experiments.typeDialog.ok";
        }
        const cancel = standardButton(Dialog.Cancel);
        if (cancel)
            cancel.objectName = "experiments.createDialog.cancel";
        setOk();
    }
    onAccepted: {
        if (!creating || !project)
            return;
        if (draft)
            finish(true);
        else
            project.createExperiment(typedValues());
        finished = true;
    }
    onRejected: {
        if (creating)
            finish(false);
    }
    // Another type or a file changes the fields; only an instrument file replaces a typed value.
    Connections {
        target: dialog.creating && dialog.visible ? dialog.project : null
        function onNewExperimentValuesChanged() {
            valueFields.fill(dialog.project.newExperimentValues, dialog.project.draftInstrumentFile === "");
        }
    }
    // Taken back from elsewhere, as the project was about to close or be replaced: the choices still open go with it.
    Connections {
        target: dialog.creating ? dialog.project : null
        function onExperimentDraftDropped() {
            if (dialog.finished)
                return;
            dialog.finished = true;
            dialog.cancelled();
            dialog.close();
        }
    }
    onClosed: if (creating && !finished)
        finish(false)

    // As wide as the side bar's content where the window has the room, else as the window allows: then two selectors
    // to a row, and each file's path under its button. What is too high is scrolled.
    readonly property bool narrow: parent !== null && parent.width < EaStyle.Sizes.fontPixelSize * 36
    leftPadding: EaStyle.Sizes.fontPixelSize * (narrow ? 1 : 2)
    rightPadding: leftPadding
    readonly property real roomWidth: (parent ? parent.width * 0.95 : 1200) - leftPadding - rightPadding
    readonly property real roomHeight: (parent ? parent.height * 0.95 : 800) - topPadding - bottomPadding - implicitHeaderHeight - implicitFooterHeight
    contentWidth: area.fittedWidth
    // Not the base's, which reads the footer's width and so its own.
    implicitWidth: contentWidth + leftPadding + rightPadding
    contentHeight: area.fittedHeight

    DialogScrollArea {
        id: area
        objectName: "experiments.typeDialog.area"
        anchors.fill: parent
        contentWidth: column.width
        contentHeight: column.implicitHeight
        roomWidth: dialog.roomWidth
        roomHeight: dialog.roomHeight

        Column {
            id: column
            spacing: AppSizes.groupContentSpacing * 1.5
            width: Math.min(EaStyle.Sizes.sideBarContentWidth, dialog.roomWidth)

            Section {
                text: qsTr("Type")
                topPadding: 0
            }
            ExperimentTypeGroup {
                id: typeGroup
                availableWidth: column.width
                columns: dialog.narrow ? 2 : 3
                objectName: dialog.creating ? "experiments.createDialog.type" : "experiments.typeDialog.type"
                project: dialog.project
                creating: dialog.creating && dialog.draft === null
                drafting: dialog.draft !== null && (dialog.waiting || dialog.project.draftInstrumentFile !== "" || dialog.project.draftDataCount > 0)
                experiment: dialog.draft ?? dialog.experiment
                experimentIndex: dialog.draft === null ? dialog.experimentIndex : dialog.project.currentExperiment === dialog.draft ? dialog.project.currentExperimentIndex : -1
            }
            Section {
                text: qsTr("Instrument")
            }
            Note {
                visible: dialog.creating && valueFields.essentials.length > 0
                text: dialog.project && dialog.project.newExperimentBeamModeToken === "time-of-flight" ? qsTr("Load an instrument file, or set the d-to-TOF conversion here.") : qsTr("Load an instrument file, or set the wavelength here.")
            }
            FileRow {
                buttonName: "experiments.createDialog.loadResolution"
                fieldName: "experiments.createDialog.instrumentPath"
                // A single crystal has no instrument resolution (ADR-0129), and a scan's files take none.
                readonly property bool scan: dialog.project !== null && dialog.project.scan && !dialog.project.series
                enabled: dialog.project !== null && !dialog.busy && !scan && (dialog.draft ? dialog.draft.canLoadInstrument : dialog.project.newExperimentSampleFormToken === "powder")
                text: qsTr("Load instrument file")
                disabledReason: dialog.busy ? qsTr("Wait for the last file to load") : scan ? qsTr("Load the instrument file before the files of a scan") : qsTr("Only a powder experiment has an instrument file")
                path: dialog.project ? dialog.project.draftInstrumentFile : ""
                onClicked: anchor => dialog.loadInstrumentRequested(anchor)
            }
            EssentialFields {
                id: valueFields
                visible: dialog.creating && essentials.length > 0
                enabled: dialog.draft === null
                columns: typeGroup.columns
                fieldWidth: typeGroup.cellWidth
                project: dialog.project
                prefix: "experiments.createDialog.value"
                check: answers => dialog.project !== null && dialog.draft === null ? dialog.project.newExperimentRefusals(answers) : []
                onAcceptableChanged: dialog.setOk()
            }
            EaElements.Label {
                objectName: "experiments.createDialog.valueRefusal"
                visible: dialog.creating && text !== ""
                width: column.width
                wrapMode: Text.Wrap
                color: EaStyle.Colors.red
                text: valueFields.refusal
            }
            Section {
                text: qsTr("Data")
            }
            Note {
                text: qsTr("Optional. Without data the experiment simulates its pattern.")
            }
            FileRow {
                buttonName: "experiments.createDialog.loadData"
                fieldName: "experiments.createDialog.dataPath"
                enabled: !dialog.busy
                disabledReason: qsTr("Wait for the last file to load")
                text: qsTr("Load data")
                path: dialog.project ? dialog.project.draftDataFile : ""
                count: dialog.project ? dialog.project.draftDataCount : 0
                onClicked: anchor => dialog.loadDataRequested(anchor)
            }
        }
    }

    // Twice the gap above a section's title as below it, as Preferences' group titles.
    component Section: EaElements.Label {
        visible: dialog.creating
        topPadding: column.spacing
        font.bold: true
    }
    component Note: EaElements.Label {
        visible: dialog.creating
        width: column.width
        wrapMode: Text.WordWrap
        color: EaStyle.Colors.textSecondary
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
    }
    // The button that opens a load menu, as wide as the first type selector, and the file loaded beside it, or under it
    // where the dialog is narrow.
    component FileRow: Grid {
        id: fileRow
        property alias text: button.text
        property string disabledReason: ""
        property string buttonName: ""
        property string fieldName: ""
        // A local path or a web address; the folder of several files.
        property string path: ""
        property int count: 1
        readonly property string wholePath: count > 1 ? (path === "" ? qsTr("%1 files").arg(count) : qsTr("%1 files in %2").arg(count).arg(path)) : path
        signal clicked(Item anchor)

        visible: dialog.creating
        columns: dialog.narrow ? 1 : 2
        spacing: AppSizes.inputSpacing

        EaElements.SideBarButton {
            id: button
            objectName: fileRow.buttonName
            width: dialog.narrow ? column.width : typeGroup.cellWidth
            fontIcon: "ed:upload"
            ToolTip.text: enabled ? "" : fileRow.disabledReason
            onClicked: fileRow.clicked(button)

            // The menu's caret, as Load experiment draws it.
            EaElements.Label {
                anchors.right: parent.right
                anchors.rightMargin: EaStyle.Sizes.fontPixelSize * 0.75
                anchors.verticalCenter: parent.verticalCenter
                readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                color: button.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                text: resolvedIcon.text
            }
        }
        EaElements.TextField {
            id: field
            objectName: fileRow.fieldName
            // In a browser the file is a copy in memory, so only its name says anything.
            readonly property string shownPath: fileRow.path.includes("://") ? fileRow.path : WebFiles.available ? fileRow.path.split("/").pop() : ApplicationInfo.shownLocalPath(fileRow.path)
            width: dialog.narrow ? column.width : column.width - button.width - fileRow.spacing
            height: button.height
            readOnly: true
            horizontalAlignment: Text.AlignLeft
            placeholderText: qsTr("No file")
            // Cut in its middle, so that the start and the file's name show; the whole of it is the tooltip.
            text: pathMetrics.elidedText
            fullText: fileRow.wholePath
            shortened: fileRow.wholePath !== ""
            toolTipSelfExplanatory: true
            TextMetrics {
                id: pathMetrics
                font: field.font
                elide: Text.ElideMiddle
                elideWidth: field.width - field.leftPadding - field.rightPadding - 1
                text: fileRow.count > 1 ? (fileRow.path === "" ? fileRow.wholePath : qsTr("%1 files in %2").arg(fileRow.count).arg(field.shownPath)) : field.shownPath
            }
        }
    }
}
