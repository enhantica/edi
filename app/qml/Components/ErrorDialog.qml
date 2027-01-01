// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// An error, said in a popup with what went wrong, never a silent close (edi ADR-0062): a title and one sentence, the rest
// behind Details (the owner, 2026-12-19). Send to developers opens Help and feedback as a problem with the message, this
// run's log and, for a file edi could not read, the file attached; OK closes it. Both are in the button row.
AppDialog {
    id: dialog

    // What went wrong, in one sentence, and the rest, which whoever shows the error gives apart; empty when there is none.
    property string message: ""
    property string details: ""
    // The file a refused load was reading, attached when the user sends the problem; empty when there is none.
    property string file: ""

    // A message given alone is its sentence on the first line, and the details on the lines after it.
    readonly property int sentenceEnd: details === "" && message.includes("\n") ? message.indexOf("\n") : message.length
    readonly property string summary: message.slice(0, sentenceEnd)
    readonly property string rest: details === "" ? message.slice(sentenceEnd + 1) : details

    property bool detailed: false
    onAboutToShow: detailed = false

    // Shows one problem, its details closed, also when the dialog is open already or the same problem comes again.
    function present() {
        detailed = false;
        open();
    }

    // Shows `text` under `heading`; `path` is the unreadable file, or empty.
    function show(heading, text, path) {
        title = heading;
        message = text;
        details = "";
        file = path ?? "";
        present();
    }

    parent: Overlay.overlay
    modal: true
    title: qsTr("Something went wrong")
    contentWidth: AppSizes.fittedWidth(column.children)
    contentHeight: column.implicitHeight
    enterAccepts: true
    standardButtons: Dialog.Ok

    // Send to developers sits in the button row, left of OK, as Messages' Dismiss all does (the owner, 2026-11-19).
    footer: EaElements.DialogButtonBox {
        EaElements.Button {
            objectName: dialog.objectName + ".details"
            visible: dialog.rest !== ""
            fontIcon: "ed:info"
            text: dialog.detailed ? qsTr("Hide details") : qsTr("Details")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: dialog.detailed = !dialog.detailed
        }
        EaElements.Button {
            objectName: dialog.objectName + ".send"
            fontIcon: "ed:send"
            text: qsTr("Send to developers")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                AppState.problemReported(dialog.details === "" ? dialog.message : `${dialog.message}\n${dialog.details}`, dialog.file);
                dialog.close();
            }
        }
    }

    Column {
        id: column

        width: dialog.availableWidth
        spacing: EaStyle.Sizes.fontPixelSize

        EaElements.Label {
            objectName: dialog.objectName + ".message"
            width: parent.width
            wrapMode: Text.Wrap
            text: dialog.summary
            textFormat: Text.PlainText
        }
        EaElements.Label {
            objectName: dialog.objectName + ".detailsText"
            width: parent.width
            visible: dialog.detailed && dialog.rest !== ""
            wrapMode: Text.Wrap
            text: dialog.rest
            textFormat: Text.PlainText
        }
    }
}
