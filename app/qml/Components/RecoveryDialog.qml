// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// At start, the last copy of each untitled project edi stopped before saving is offered, newest first, one question
// per copy (edi ADR-0052, "The recovery copy"). It copies the unsaved-changes dialog: the icon, one line, the buttons.
// Open opens the copy as an untitled project with changes; the copies after it stay for the next start. Discard
// deletes it, Not now keeps it for the next start. A copy that cannot be opened stays, and the message names its
// folder.
AppDialog {
    id: dialog

    // Asked once the start's intro is over.
    property bool waiting: false
    // The copy asked about, and whether it could not be opened.
    property string offerId: ""
    property string folder: ""
    property var written: null
    property bool failed: false
    // The copy could not be marked deleted: it stays where it is, and a later start may offer it again.
    property bool refused: false
    readonly property bool notice: failed || refused
    // Copies already answered in this session, and whether one was opened: no further question then.
    property var answered: []
    property bool done: false

    objectName: "recovery"
    modal: true
    closePolicy: Popup.CloseOnEscape
    title: failed ? qsTr("Copy not opened") : refused ? qsTr("Copy not deleted") : qsTr("Open the unsaved project?")
    standardButtons: notice ? Dialog.Ok : Dialog.Open | Dialog.Discard | Dialog.Cancel
    contentWidth: recoveryRow.implicitWidth
    contentHeight: recoveryRow.implicitHeight

    onWaitingChanged: Qt.callLater(dialog.offerNext)
    Component.onCompleted: Qt.callLater(dialog.offerNext)

    function stopTime(): string {
        const when = dialog.written as Date;
        if (!when || isNaN(when.getTime()))
            return "";
        const today = new Date();
        if (when.toDateString() === today.toDateString())
            return when.toLocaleTimeString(Qt.locale(), Locale.ShortFormat);
        return when.toLocaleString(Qt.locale(), Locale.ShortFormat);
    }
    // A folder name is shown as it is, never read as markup.
    function escaped(text: string): string {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
    }
    // The time shown is the copy's own: the last one kept before edi stopped.
    function message(): string {
        const folder = dialog.escaped(dialog.folder);
        if (dialog.failed)
            return qsTr("The copy could not be opened. It stays in<br><b>%1</b>").arg(folder);
        if (dialog.refused)
            return qsTr("The copy could not be deleted. It stays in<br><b>%1</b>").arg(folder);
        const line = qsTr("An untitled project was not saved when edi stopped.");
        return line + "<br>" + qsTr("Its last copy, from <b>%1</b>, can be opened.").arg(dialog.stopTime());
    }
    function offerNext() {
        if (dialog.waiting || dialog.done || dialog.opened)
            return;
        const offers = Session.recoveryOffers;
        for (let i = 0; i < offers.length; ++i) {
            const offer = offers[i];
            if (dialog.answered.indexOf(offer.id) >= 0)
                continue;
            dialog.offerId = offer.id;
            dialog.folder = offer.folder;
            dialog.written = offer.written;
            dialog.failed = false;
            dialog.refused = false;
            dialog.open();
            return;
        }
    }
    function answer() {
        dialog.answered = dialog.answered.concat([dialog.offerId]);
        dialog.close();
        Qt.callLater(dialog.offerNext);
    }
    function keepTheRest() {
        const offers = Session.recoveryOffers;
        for (let i = 0; i < offers.length; ++i)
            Session.keepRecoveryForLater(offers[i].id);
    }

    // A copy that is not opened is kept for the next start and its lock let go, whichever way the notice is closed.
    function settleNotice() {
        if (dialog.failed)
            Session.keepRecoveryForLater(dialog.offerId);
        dialog.answer();
    }
    onAccepted: {
        if (dialog.notice) {
            dialog.settleNotice();
            return;
        }
        if (Session.openRecovery(dialog.offerId)) {
            dialog.done = true;
            dialog.keepTheRest();
            return;
        }
        // Asked again, now to say the copy stays where it is.
        dialog.failed = true;
        Qt.callLater(dialog.open);
    }
    onDiscarded: {
        if (Session.discardRecovery(dialog.offerId)) {
            dialog.answer();
            return;
        }
        // Asked again, now to say the copy stays where it is.
        dialog.refused = true;
        dialog.close();
        Qt.callLater(dialog.open);
    }
    onRejected: {
        if (dialog.notice) {
            dialog.settleNotice();
            return;
        }
        Session.keepRecoveryForLater(dialog.offerId);
        dialog.answer();
    }
    onAboutToShow: {
        const open = standardButton(Dialog.Open) as EaElements.Button;
        if (open !== null) {
            open.fontIcon = "ed:open-folder";
            open.objectName = "recovery.open";
        }
        const discard = standardButton(Dialog.Discard) as EaElements.Button;
        if (discard !== null)
            discard.objectName = "recovery.discard";
        const later = standardButton(Dialog.Cancel) as EaElements.Button;
        if (later !== null) {
            later.text = qsTr("Not now");
            later.objectName = "recovery.later";
        }
        const ok = standardButton(Dialog.Ok) as EaElements.Button;
        if (ok !== null)
            ok.objectName = "recovery.ok";
    }

    Row {
        id: recoveryRow
        spacing: EaStyle.Sizes.fontPixelSize * 0.5

        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            readonly property var resolvedIcon: EaStyle.Fonts.icon("ed:messages")
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
            color: dialog.notice ? EaStyle.Colors.red : EaStyle.Colors.orange
            text: resolvedIcon.text
        }
        EaElements.Label {
            objectName: "recovery.text"
            anchors.verticalCenter: parent.verticalCenter
            // A long folder wraps within the window rather than widening the dialog past it.
            width: Math.min(implicitWidth, EaStyle.Sizes.fontPixelSize * 48)
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            textFormat: Text.StyledText
            text: dialog.message()
        }
    }
}
