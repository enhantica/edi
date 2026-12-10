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
    readonly property bool canLoad: address.text.trim() !== "" && !dialog.search.busy && dialog.project !== null

    // A new address was asked for, which replaces the one before it.
    signal submitted
    signal datasetsReady(var files, var experiment, var origins, bool joining, bool copy)
    signal seriesReady(url file, var experiment, int patterns, bool copy)

    function openFor(kind, experiment, joining = false) {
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
        if (!dialog.canLoad)
            return;
        delivery.message = "";
        dialog.tried = address.text;
        dialog.submitted();
        dialog.search.kind = dialog.kind;
        dialog.search.loadAddress(address.text, dialog.project, dialog.targetExperiment);
    }

    objectName: "webAddress"
    modal: true
    title: kind === "structure" ? qsTr("Load structure from web address") : kind === "experiment" ? qsTr("Load experiment from web address") : qsTr("Load measured data from web address")
    contentWidth: AppSizes.messagesDialogContentWidth * 1.35
    contentHeight: column.implicitHeight
    // Closed, a download in flight ends: it neither writes nor reports.
    onClosed: {
        delivery.forget();
        dialog.search.cancelLoads();
    }

    OnlineDelivery {
        id: delivery
        search: dialog.search
        project: dialog.project
        active: dialog.visible
        joining: dialog.joining
        copyAsked: true
        copy: copyBox.checked
        onDelivered: dialog.close()
        onRefused: reason => dialog.showRefusal(reason)
        onCopyNeeded: reason => {
            copyBox.checked = true;
            dialog.showRefusal(reason);
        }
        onDatasetsReady: (files, experiment, origins) => dialog.datasetsReady(files, experiment, origins, dialog.joining, copyBox.checked)
        onSeriesReady: (file, experiment, patterns) => dialog.seriesReady(file, experiment, patterns, copyBox.checked)
    }

    Column {
        id: column
        width: dialog.contentWidth
        spacing: EaStyle.Sizes.fontPixelSize * 0.5

        EaElements.TextField {
            id: address
            objectName: "webAddress.address"
            width: parent.width
            horizontalAlignment: Text.AlignLeft
            placeholderText: "https://"
            onAccepted: dialog.load()
        }
        EaElements.Label {
            id: note
            objectName: "webAddress.note"
            width: parent.width
            wrapMode: Text.Wrap
            color: dialog.error !== "" ? EaStyle.Colors.red : EaStyle.Colors.themeForegroundDisabled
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
            leftPadding: 0
            text: qsTr("Copy data into the project")
            ToolTip.text: checked ? qsTr("The data is stored in the project.") : qsTr("The project keeps the address and the checksum, and downloads the data again when a fit needs it.")
        }
    }

    // OK keeps the window open until the download is there, so it is no accept button.
    footer: EaElements.DialogButtonBox {
        EaElements.Button {
            objectName: "webAddress.cancel"
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        EaElements.Button {
            objectName: "webAddress.ok"
            text: qsTr("OK")
            enabled: dialog.canLoad
            DialogButtonBox.buttonRole: DialogButtonBox.ApplyRole
            onClicked: dialog.load()
        }
    }
}
