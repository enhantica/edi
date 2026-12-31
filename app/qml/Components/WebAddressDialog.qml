// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// From web address…: one address of a file or a folder, for structures, full experiments and measured data (the owner,
// 2026-12-10). OK downloads it and closes the window once it is there; what went wrong stands under the address, which
// stays to be corrected. Structures and experiments are always copied, measured data may stay linked (ADR-0130).
AppDialog {
    id: dialog

    // structure, experiment or data, and the experiment measured data goes into.
    property string kind: "structure"
    property ProjectViewModel project: null
    property ExperimentViewModel targetExperiment: null
    property bool joining: false
    readonly property OnlineSearch search: Session.onlineSearch
    // The address last tried: its error goes once the text is changed.
    property string tried: ""
    readonly property string error: dialog.tried === "" || dialog.tried !== address.text || dialog.search.busy ? "" : dialog.search.message !== "" ? dialog.search.message : delivery.message
    readonly property bool canLoad: address.text.trim() !== "" && !dialog.working && dialog.project !== null
    // A downloaded HDF5 file has its patterns counted, and a structure or experiment is read, before it goes on.
    readonly property bool reading: delivery.countedFile !== null || delivery.readFiles !== null
    // Downloading or reading: the address and the copy choice stay as they were until it ends.
    readonly property bool working: dialog.search.busy || dialog.reading
    // The work is shown only once it has lasted a moment, so a short download does not flicker.
    property bool showWork: false
    // The download ends before its file is read: the bar stays over that step.
    onWorkingChanged: {
        if (!dialog.working)
            Qt.callLater(() => {
                if (!dialog.working)
                    dialog.showWork = false;
            });
    }
    Timer {
        interval: 400
        running: dialog.working && !dialog.showWork
        onTriggered: dialog.showWork = true
    }
    // Cancel while it works stops the download or the reading; the window stays, ready for the next address.
    function stop() {
        delivery.forget();
        dialog.search.cancelLoads();
        dialog.tried = "";
    }

    // A new address was asked for, which replaces the one before it.
    signal submitted
    signal datasetsReady(var files, var experiment, var origins, bool joining, bool copy)
    signal seriesReady(url file, var experiment, int patterns, bool copy, bool joining)

    function openFor(kind, experiment, joining = false) {
        if (dialog.project === null || !dialog.project.takesChanges())
            return;
        dialog.kind = kind;
        dialog.targetExperiment = experiment ?? null;
        dialog.joining = joining;
        dialog.tried = "";
        delivery.message = "";
        address.clear();
        // As Load N patterns as presets it; the size that unticks it there is not known before the download.
        copyBox.checked = true;
        dialog.open();
        address.forceActiveFocus();
    }
    // A folder's files and a file's series are loaded by the dialog that asks how, after this window closed. Refused, at
    // once or later, the load brings it back.
    property int followed: 0
    function loadAsked(start, copy) {
        copyBox.checked = copy;
        dialog.followed = 0;
        const started = delivery.attempt(start);
        if (started)
            dialog.followed = dialog.project.refuseStartedLoadInWindow();
        return started;
    }
    // Back with the address and the choice as they were, and the reason under the address.
    function showRefusal(reason) {
        delivery.message = reason;
        dialog.open();
    }
    Connections {
        target: dialog.followed !== 0 ? dialog.project : null
        function onStoredLoadRefused(load: int, message: string) {
            if (load === dialog.followed)
                dialog.showRefusal(message);
        }
        function onDataLoadSettled(load: int, loaded: bool) {
            if (load === dialog.followed)
                dialog.followed = 0;
        }
    }
    function load() {
        if (!dialog.canLoad || !dialog.project.takesChanges())
            return;
        delivery.message = "";
        dialog.tried = address.text;
        dialog.submitted();
        dialog.search.kind = dialog.kind;
        dialog.search.loadAddress(address.text, dialog.project, dialog.targetExperiment);
    }

    objectName: "webAddress"
    // Modeless in a tutorial, whose card and Next are outside it.
    modal: !AppState.tutorialRunning
    title: kind === "structure" ? qsTr("Load structure from web address") : kind === "experiment" ? qsTr("Load experiment from web address") : qsTr("Load measured data from web address")
    // As wide as its note or check box; at least 30 units, so the address field shows a whole ordinary link, not its start.
    contentWidth: Math.max(AppSizes.unit * 30, AppSizes.fittedWidth([note, copyBox]))
    contentHeight: column.implicitHeight
    // Closed, a download in flight ends: it neither writes nor reports.
    onClosed: {
        delivery.forget();
        dialog.search.cancelLoads();
        // Closed without files, it takes the answer about replacing measured data with it.
        if (dialog.kind === "data" && !dialog.delivering)
            dialog.project?.forgetReplacing();
        dialog.delivering = false;
    }
    property bool delivering: false

    OnlineDelivery {
        id: delivery
        search: dialog.search
        project: dialog.project
        active: dialog.visible
        joining: dialog.joining
        copyAsked: true
        copy: copyBox.checked
        onDelivered: {
            dialog.delivering = true;
            dialog.close();
        }
        onRefused: reason => dialog.showRefusal(reason)
        onCopyNeeded: reason => {
            copyBox.checked = true;
            dialog.showRefusal(reason);
        }
        onDatasetsReady: (files, experiment, origins) => dialog.datasetsReady(files, experiment, origins, dialog.joining, copyBox.checked)
        onSeriesReady: (file, experiment, patterns) => dialog.seriesReady(file, experiment, patterns, copyBox.checked, dialog.joining)
    }

    Column {
        id: column
        width: dialog.availableWidth
        spacing: EaStyle.Sizes.fontPixelSize * 0.5

        EaElements.TextField {
            id: address
            objectName: "webAddress.address"
            width: parent.width
            horizontalAlignment: Text.AlignLeft
            placeholderText: "https://"
            readOnly: dialog.working
            onAccepted: dialog.load()
        }
        // Under the address, in place of the hint: the download with its file, megabytes and share, then the reading.
        FitProgressBar {
            objectName: "webAddress.progress"
            visible: dialog.showWork
            width: parent.width
            // As tall as the status bar's progress bar (FitStatusItem.frameHeight) and in its font.
            height: Math.round(EaStyle.Sizes.fontPixelSize * 2)
            fitting: true
            fontFamily: EaStyle.Fonts.ptMono.name
            indeterminate: dialog.reading || dialog.search.progressShare < 0
            fraction: Math.max(0, dialog.search.progressShare)
            text: dialog.reading ? qsTr("Reading the file") : dialog.search.progress !== "" ? dialog.search.progress : qsTr("Reading the address")
        }
        EaElements.Label {
            id: note
            objectName: "webAddress.note"
            visible: !dialog.showWork
            width: parent.width
            wrapMode: Text.Wrap
            color: dialog.error !== "" ? EaStyle.Colors.red : EaStyle.Colors.textSecondary
            font.pixelSize: EaStyle.Sizes.textMinorPixelSize
            text: dialog.error !== "" ? dialog.error : dialog.kind === "structure" ? qsTr("A link to a structure file, or to a folder with structure files") : dialog.kind === "experiment" ? qsTr("A link to an experiment file, or to a folder with experiment files") : qsTr("A link to a data file, or to a folder with data files")
            HoverHandler {
                id: noteHover
            }
            EaElements.ToolTip {
                text: dialog.search.detail
                requested: noteHover.hovered && dialog.error !== "" && dialog.search.detail !== ""
            }
        }
        Item {
            visible: copyBox.visible
            width: 1
            height: EaStyle.Sizes.fontPixelSize * 0.5
        }
        EaElements.CheckBox {
            id: copyBox
            objectName: "webAddress.copy"
            visible: dialog.kind === "data"
            checkable: !dialog.working
            enabled: !dialog.showWork
            leftPadding: 0
            text: qsTr("Copy data into the project")
            ToolTip.text: checked ? qsTr("The data is stored in the project.") : qsTr("The project keeps the address and the checksum, and downloads the data again when a fit needs it.")
        }
    }

    // OK keeps the window open until the download is there, and Cancel closes it only when nothing runs, so neither has
    // an accept or reject role; one role keeps them in the order written.
    footer: EaElements.DialogButtonBox {
        EaElements.Button {
            objectName: "webAddress.cancel"
            fontIcon: "ed:close"
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                if (dialog.working)
                    dialog.stop();
                else
                    dialog.close();
            }
        }
        EaElements.Button {
            objectName: "webAddress.ok"
            fontIcon: "ed:confirm"
            text: qsTr("OK")
            enabled: dialog.canLoad
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: dialog.load()
        }
    }
}
