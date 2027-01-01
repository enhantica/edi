// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// Create experiment and Type of <experiment> (the owner, 2026-12-07). Create has three sections: Type (the six type
// selectors), Instrument (a file, and the wavelength or the d-to-TOF conversion) and Data; created without data, the
// experiment simulates. It only collects: until Create nothing of the project changes, Create makes all of it one undo
// step, and Cancel forgets it (ProjectViewModel.createNewExperiment, edi ADR-0149). Type of <experiment> shows the same
// selectors for an experiment, locked where its data fix them; a choice applies at once, as one undoable step. App
// dialog buttons, short texts, no divider lines.
AppDialog {
    id: dialog
    objectName: creating ? "experiments.createDialog" : "experiments.typeDialog"

    property ProjectViewModel project: null
    property ExperimentViewModel experiment: null
    property int experimentIndex: -1
    // The experiment's row (RowTableModel.keptRow), whichever experiment is current: the dialog shows that row's
    // experiment and closes when the row is gone. A type choice makes the row anew, which is then held. A scan's rows
    // are its runs, all of one experiment, so none is held.
    property var experimentRow: null
    function holdRow() {
        experimentRow = project.scan ? null : project.experiments.keptRow(experimentIndex);
        if (experimentRow !== null)
            experiment = project.experiments.item(experimentIndex, "experiment");
    }
    function followRow() {
        if (typeGroup.choosing || experimentRow === null && project.scan)
            return;
        experimentIndex = experimentRow?.row ?? -1;
        if (experimentIndex < 0)
            close();
    }
    Connections {
        target: dialog.creating ? null : dialog.project?.experiments ?? null
        function onRowsRemoved() {
            dialog.followRow();
        }
        function onRowsInserted() {
            dialog.followRow();
        }
        function onRowsMoved() {
            dialog.followRow();
        }
    }
    property bool creating: true
    // Its files were chosen for this type.
    readonly property bool holdsFiles: creating && project !== null && project.newExperimentHoldsFiles
    // A menu, a chooser or a question about a file is open, or a file is being read: Create waits for it.
    property bool waiting: false
    readonly property bool busy: project !== null && (project.newExperimentWaiting || project.loadingData || project.listingDatasetFolder)
    // Create or Cancel has ended it; dismissed any other way, it is cancelled.
    property bool finished: false
    // The Experiments group's menus, to open under the button.
    signal loadDataRequested(Item anchor)
    signal loadInstrumentRequested(Item anchor)
    signal cancelled

    function openCreate() {
        creating = true;
        experiment = null;
        experimentIndex = -1;
        begin();  // it may be showing already, for a type
        open();
    }
    // A Create still showing is cancelled first; one that cannot be cancelled any more stays.
    function openType(experiment: ExperimentViewModel, index: int) {
        if (creating && visible && !settle()) {
            finished = false;
            return;
        }
        creating = false;
        experimentIndex = index;
        dialog.experiment = Qt.binding(() => dialog.project?.currentExperiment ?? experiment);
        holdRow();
        open();
    }

    // No item name in the title (the owner, 2026-12-08).
    title: creating ? qsTr("Create experiment") : Session.categoryTitle("experiment_type")
    // Modeless in a tutorial, whose card and Next are outside it.
    modal: !AppState.tutorialRunning
    enterAccepts: !creating
    // Create waits for a file, a refused value to be corrected and a refused file to be replaced.
    readonly property bool canCreate: !creating || !waiting && valueFields.acceptable && project !== null && project.newExperimentTarget !== null && project.newExperimentReady
    // A press outside would lose the files loaded: only Create, Cancel and Escape close it then.
    closePolicy: AppState.tutorialRunning || holdsFiles || waiting ? Popup.CloseOnEscape : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    // Type of <experiment> applies each choice at once and closes on OK (the approved design, 2026-12-07).
    // Create keeps the dialog open until the experiment is made, and Cancel cannot always end it, so neither has an
    // accept or reject role; one role keeps them in the order written.
    footer: EaElements.DialogButtonBox {
        EaElements.Button {
            objectName: "experiments.createDialog.cancel"
            visible: dialog.creating
            highlighted: true
            fontIcon: "ed:close"
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: dialog.close()
        }
        EaElements.Button {
            // Named so a lesson step can point at it.
            objectName: dialog.creating ? "experiments.createDialog.create" : "experiments.typeDialog.ok"
            highlighted: true
            fontIcon: "ed:confirm"
            text: dialog.creating ? qsTr("Create") : qsTr("OK")
            enabled: dialog.canCreate
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: dialog.creating ? dialog.create() : dialog.accept()
        }
    }
    Shortcut {
        sequences: ["Return", "Enter"]
        enabled: dialog.creating && dialog.opened && dialog.canCreate
        onActivated: dialog.create()
    }
    // A refusal leaves the dialog open with the reason and every choice.
    function create() {
        if (project)
            project.createNewExperiment(valueFields.answers(false), valueFields.answers(true));
    }
    // Dismissed while its experiment is still being made, it shows again.
    function reopen(asked: ExperimentViewModel) {
        if (creating && project && asked !== null && project.newExperimentTarget === asked)
            open();
    }
    // Once its step is in the project and only its calculation is awaited, it cannot be cancelled any more.
    // Whether its draft is gone.
    function settle(): bool {
        if (finished)
            return true;
        finished = true;
        if (!project || project.cancelNewExperiment())
            return true;
        Qt.callLater(dialog.reopen, project.newExperimentTarget);
        return false;
    }
    onProjectChanged: {
        finished = true;
        close();
    }
    onAboutToShow: begin()
    function begin() {
        // Shown again after Create was pressed, it keeps what it collected.
        if (creating && project && project.newExperimentTarget === null) {
            project.openNewExperiment();
            valueFields.fill(project.newExperimentValues, false);
        }
        finished = false;
    }
    // Another type or a file changes the fields; only an instrument file replaces a typed value, where it states one.
    Connections {
        target: dialog.creating && dialog.visible ? dialog.project : null
        function onNewExperimentValuesChanged() {
            valueFields.fill(dialog.project.newExperimentValues, true);
        }
        function onNewExperimentFilled(instrument: bool) {
            if (instrument)
                valueFields.forgetTyped(dialog.project.newExperimentStatedItems());
            valueFields.fill(dialog.project.newExperimentValues, true);
        }
    }
    // Made, cancelled, or its project is about to close: the choices still open go with it.
    Connections {
        target: dialog.creating ? dialog.project : null
        function onNewExperimentClosed(created: bool) {
            const dismissed = dialog.finished;
            dialog.finished = true;
            if (!created)
                dialog.cancelled();
            if (!dismissed)
                dialog.close();
        }
    }
    // As the fade starts: until it ends, the awaited calculation can finish and the dialog be opened again.
    onAboutToHide: if (creating)
        settle()
    // The files and refusals shown, kept while it fades out though the draft is gone.
    property var told: ({})
    Binding {
        target: dialog
        property: "told"
        when: dialog.project !== null && dialog.project.newExperimentTarget !== null
        restoreMode: Binding.RestoreNone
        value: dialog.project === null ? ({}) : ({
                instrument: dialog.project.newExperimentInstrumentFile,
                instrumentRefusal: dialog.project.newExperimentInstrumentRefusal,
                data: dialog.project.newExperimentDataFile,
                dataCount: dialog.project.newExperimentDataCount,
                dataRefusal: dialog.project.newExperimentDataRefusal,
                refusal: dialog.project.newExperimentRefusal
            })
    }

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
                title: qsTr("Type")
                topPadding: 0

                ExperimentTypeGroup {
                    id: typeGroup
                    availableWidth: column.width
                    columns: dialog.narrow ? 2 : 3
                    objectName: dialog.creating ? "experiments.createDialog.type" : "experiments.typeDialog.type"
                    project: dialog.project
                    creating: dialog.creating
                    drafting: dialog.holdsFiles || dialog.creating && dialog.waiting
                    experiment: dialog.experiment
                    experimentIndex: dialog.experimentIndex
                    experimentRow: dialog.experimentRow
                    onChoosingChanged: if (!choosing)
                        dialog.holdRow()
                }
            }
            Section {
                visible: dialog.creating
                title: qsTr("Instrument")
                note: valueFields.essentials.length === 0 ? "" : dialog.project && dialog.project.newExperimentBeamModeToken === "time-of-flight" ? qsTr("Load an instrument file, or set the d-to-TOF conversion here.") : qsTr("Load an instrument file, or set the wavelength here.")

                FileRow {
                    buttonName: "experiments.createDialog.loadResolution"
                    fieldName: "experiments.createDialog.instrumentPath"
                    // A single crystal has no instrument resolution (ADR-0129), and a scan's files take none.
                    readonly property bool scan: dialog.project !== null && dialog.project.scan && !dialog.project.series
                    enabled: dialog.project !== null && !dialog.busy && !scan && dialog.project.newExperimentSampleFormToken === "powder"
                    text: qsTr("Load instrument file")
                    disabledReason: dialog.busy ? qsTr("Wait for the last file to load") : scan ? qsTr("Load the instrument file before the files of a scan") : qsTr("Only a powder experiment has an instrument file")
                    path: dialog.told.instrument ?? ""
                    onClicked: anchor => dialog.loadInstrumentRequested(anchor)
                }
                Refusal {
                    objectName: "experiments.createDialog.instrumentRefusal"
                    text: dialog.told.instrumentRefusal ?? ""
                }
                EssentialFields {
                    id: valueFields
                    visible: dialog.creating && essentials.length > 0
                    enabled: !dialog.busy
                    columns: typeGroup.columns
                    fieldWidth: typeGroup.cellWidth
                    project: dialog.project
                    prefix: "experiments.createDialog.value"
                    numbered: true
                    check: answers => dialog.project !== null ? dialog.project.newExperimentRefusals(answers) : []
                }
                Refusal {
                    objectName: "experiments.createDialog.valueRefusal"
                    text: valueFields.refusal
                }
            }
            Section {
                visible: dialog.creating
                title: qsTr("Data")
                note: qsTr("Load measured data, or leave empty to simulate the pattern.")

                FileRow {
                    buttonName: "experiments.createDialog.loadData"
                    fieldName: "experiments.createDialog.dataPath"
                    enabled: !dialog.busy
                    disabledReason: qsTr("Wait for the last file to load")
                    text: qsTr("Load data")
                    path: dialog.told.data ?? ""
                    count: dialog.told.dataCount ?? 0
                    onClicked: anchor => dialog.loadDataRequested(anchor)
                }
                Refusal {
                    objectName: "experiments.createDialog.dataRefusal"
                    text: dialog.told.dataRefusal ?? ""
                }
                Refusal {
                    objectName: "experiments.createDialog.refusal"
                    text: dialog.told.refusal ?? ""
                }
            }
        }
    }

    // Its title with what it is for after a middle dot (the owner, 2026-12-29), and its rows close under it.
    component Section: Column {
        id: section
        property string title: ""
        property string note: ""
        width: column.width
        topPadding: column.spacing
        spacing: column.spacing / 2

        EaElements.Label {
            visible: dialog.creating
            width: parent.width
            wrapMode: Text.WordWrap
            textFormat: Text.RichText
            text: `<b>${section.title}</b>` + (section.note === "" ? "" : ` <span style="color: ${EaStyle.Colors.textSecondary}; font-size: ${EaStyle.Sizes.textMinorPixelSize}px">· ${section.note}</span>`)
        }
    }
    // Why a value, a file or Create was refused.
    component Refusal: EaElements.Label {
        visible: dialog.creating && text !== ""
        width: column.width
        wrapMode: Text.Wrap
        color: EaStyle.Colors.red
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
