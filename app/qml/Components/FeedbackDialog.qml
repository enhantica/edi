// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

import "../../feedback/Payload.js" as Payload

// Help and feedback (ADR-0063): one form for feedback, a question, a problem or an idea. It posts to the feedback service
// at `endpoint`, the feedback service by default; with the address cleared in Preferences, Send is off and a note says
// why. "Show what will be sent" shows the exact message,
// with the home folder and user name already replaced by "~".
AppDialog {
    id: dialog

    // The feedback service's address; empty until one is set up.
    property string endpoint: Preferences.feedbackEndpoint
    // transport(url, payload, completed): tests inject one; null sends over HTTPS, natively on the desktop.
    property var transport: null
    readonly property var defaultTransport: Qt.platform.os === "wasm" ? Payload.httpTransport : (url, payload, completed) => ApplicationInfo.postFeedback(url, Payload.wireText(payload, false), completed)
    // What the service or the network said about the last failed send, shown with the status.
    property string lastDetail: ""
    // A log to send instead of this run's: the crashed run's, from the crash popup.
    property string attachedLog: ""
    // Files sent with the message (Payload.attachmentsFor): each `name`, `type`, `size`, base64 `data` and whether it
    // was `cut` to the limit for one file.
    property var attachedFiles: []
    // The AI assistant's work report as the form opened, sent as work-report.json while its box is checked (owner,
    // 2026-11-29); without a report in this run the box is unchecked and disabled.
    property var workReportFile: null
    readonly property bool workReportAvailable: workReportFile !== null && !!workReportFile.name
    readonly property var sentFiles: attachedFiles.concat(workReportBox.checked && workReportAvailable ? [workReportFile] : [])
    // The report as the form opens: checked when there is one, unchecked and disabled when there is none.
    function takeWorkReport(document) {
        workReportFile = document ? ApplicationInfo.textAttachment("work-report.json", document) : null;
        workReportBox.checked = workReportAvailable;
    }
    // Why the files cannot be sent, naming the limit; Send waits until a file is removed.
    readonly property string attachmentError: Payload.filesProblem(sentFiles)
    // Why the message cannot be sent, naming the limit; Send waits until it is shorter.
    readonly property string textError: Payload.textProblem(textArea.text)
    // This run's log as the form opened, so the message does not change while it is shown.
    property string logSnapshot: ""
    // Which showing of the form this is: each opening, another attached log and each close start another draft. The
    // answer to a request of an earlier draft comes late (answeredLate).
    property int draft: 0
    // This draft was sent and has no answer yet: its fields wait.
    property bool locked: false
    // Starts another draft, free to edit; a request on its way goes on (requests).
    function newDraft() {
        draft += 1;
        locked = false;
    }
    // The requests without an answer yet: closing the form does not stop them.
    property var requests: []
    // The message in the form is on its way, so it is not sent a second time; changed, it is another message.
    readonly property bool sending: locked || requests.some(request => holds(request))
    // Whether the form still holds what `request` sent: its text and files, and no other log.
    function holds(request) {
        return textArea.text === request.text && (attachedLog === "" || attachedLog === request.attachedLog) && holdsFiles(request);
    }
    function holdsFiles(request) {
        return attachedFiles.length === request.attached.length && attachedFiles.every((file, at) => ["name", "size", "data"].every(key => file[key] === request.attached[at][key]));
    }
    // The answers that came after their form was closed, said in the form until it is next closed: each its `status`,
    // its `detail` and, for a message not sent, that message as plain text (`report`).
    property var lateAnswers: []
    readonly property var lateFailures: lateAnswers.filter(answer => answer.status !== 201)
    function answeredLate(request, status, detail) {
        lateAnswers = lateAnswers.concat([
            {
                "status": status,
                "detail": detail,
                "report": status === 201 ? "" : Payload.reportText(request.payload)
            }
        ]);
        // Sent: the draft it came from is done, unless the user has changed it.
        if (status === 201 && holds(request)) {
            textArea.text = "";
            prefill = "";
            attachedFiles = [];
        }
    }
    function lateText(answer) {
        if (answer.status === 201)
            return qsTr("Your last message was sent. Thank you!") + (answer.detail !== "" ? " " + qsTr("But %1.").arg(answer.detail) : "");
        const reason = answer.detail !== "" ? answer.detail : answer.status === 0 ? qsTr("no connection to the feedback service") : answer.status === 429 ? qsTr("too many messages were sent from here recently") : answer.status;
        return qsTr("Your last message was not sent: %1.").arg(reason);
    }
    onAttachedLogChanged: newDraft()
    // Sent: the form gives way to one confirmation, and the window closes by itself (the owner, 2026-11-02).
    readonly property bool sent: lastStatus === 201
    // The app window's width, set by the window. Read from the popup's own parent, it made a binding loop.
    property real roomWidth: 1000
    property int lastStatus: -1

    // One kind of message: the form asks what it is about in its text (edi-feedback #102).
    readonly property string kind: "feedback"
    readonly property var payload: Payload.buildPayload(kind, textArea.text, includeBox.checked, appDetails(includeBox.checked), includeBox.checked ? (attachedLog !== "" ? attachedLog : logSnapshot) : "", RunLog.homePath, RunLog.userName, {
        "name": Preferences.feedbackName,
        "email": Preferences.feedbackEmail,
        "affiliation": Preferences.feedbackAffiliation
    }, "", attachmentError === "" ? sentFiles : [])
    readonly property string payloadText: Payload.wireText(payload, true)
    // The message as plain text, what Copy report copies after a failed send.
    readonly property string reportText: Payload.reportText(payload)

    // The app's lines as a plain object, in the order the form shows them: where the message comes from always, the
    // system's lines only with "Include system details and log" (`full`).
    function appDetails(full) {
        return Payload.appLines(RunLog.reportInfo(), Qt.platform.os, full !== false);
    }

    // Opens the form with `log` attached instead of this run's when it is not empty, `text` in the message (an error
    // popup's message) and `files` attached. `kind` is kept for its callers; the form has one kind.
    function openAs(kind, log, text, files) {
        newDraft();
        attachedLog = log ?? "";
        open();
        if (text) {
            prefill = text;
            textArea.text = text;
            includeBox.checked = true;  // an error's report goes with the log
        }
        // Files given replace the draft's, as a text given replaces its text; otherwise the draft keeps them.
        const given = (files ?? []).filter(file => file && file.name);
        if (given.length > 0)
            attachedFiles = given;
        if (opened)
            prefill = "";  // already open: nothing more to wait for
    }

    // Files chosen with Attach files or dropped on the form; the limits are checked as the list changes
    // (attachmentError), and a file that cannot be read is named.
    property string unreadableFiles: ""
    function attach(urls) {
        const read = Array.from(urls).map(url => ({
                    "url": url,
                    "file": ApplicationInfo.fileAttachment(ApplicationInfo.localPath(url))
                }));
        unreadableFiles = read.filter(item => !item.file || !item.file.name).map(item => ApplicationInfo.localPath(item.url)).join(", ");
        attachedFiles = attachedFiles.concat(read.filter(item => item.file && item.file.name).map(item => item.file));
    }
    // The browser's file chooser request of Attach files, answered by WebFiles.filesOpened.
    property int webRequest: 0
    Connections {
        target: WebFiles
        function onFilesOpened(request, files) {
            if (request === dialog.webRequest && request !== 0) {
                dialog.webRequest = 0;
                dialog.attach(files);
            }
        }
        function onFailed(request, message) {
            if (request === dialog.webRequest && request !== 0) {
                dialog.webRequest = 0;
                dialog.unreadableFiles = message;
            }
        }
        function onCancelled(request) {
            if (request === dialog.webRequest)
                dialog.webRequest = 0;
        }
    }
    // Whether a file is being dragged over the form, which then shows where it will go.
    readonly property bool dropping: fileDrop.containsDrag

    // The answer belongs to the request as it was sent: its kind and attachment, and the text and subject it carried.
    // The fields are locked while it is pending. The form can be closed meanwhile: the message still goes, and a success
    // then clears the draft if it is unchanged (answeredLate).
    function send() {
        const request = {
            "draft": dialog.draft,
            "kind": dialog.kind,
            "attachedLog": dialog.attachedLog,
            "text": textArea.text,
            "files": dialog.attachmentError === "" ? dialog.sentFiles.map(file => file.name) : [],
            "attached": dialog.attachedFiles,
            "payload": dialog.payload
        };
        dialog.locked = true;
        dialog.requests = dialog.requests.concat([request]);
        dialog.lastStatus = -1;
        const sent = Payload.submit(dialog.endpoint, request.payload, dialog.transport ?? dialog.defaultTransport, (status, detail, answer) => {
            dialog.requests = dialog.requests.filter(other => other !== request);
            // A 201 that does not confirm the files is no plain success: the service kept the text only.
            const missing = status === 201 ? Payload.unconfirmedFiles(request.files, answer) : [];
            if (status === 201 && Payload.logUnconfirmed(answer))
                missing.push(qsTr("the full log"));
            if (missing.length > 0)
                detail = missing.length === 1 ? qsTr("%1 was not attached").arg(missing[0]) : qsTr("%1 were not attached").arg(missing.join(", "));
            RunLog.note(status === 201 ? `feedback sent: ${request.kind}` : `feedback not sent: status ${status}${detail ? ", " + detail : ""}`);
            if (status === 201 && request.attachedLog !== "" && (dialog.attachedLog === "" || dialog.attachedLog === request.attachedLog))
                RunLog.dismissCrash();
            if (dialog.draft !== request.draft) {
                dialog.answeredLate(request, status, detail ?? "");
                return;
            }
            dialog.locked = false;
            dialog.lastDetail = detail ?? "";
            dialog.lastStatus = status;
            if (status === 201) {
                if (textArea.text === request.text)
                    textArea.text = "";
                if (request.files.length > 0 && dialog.holdsFiles(request))
                    dialog.attachedFiles = [];
            }
        });
        if (!sent) {
            dialog.locked = false;
            dialog.requests = dialog.requests.filter(other => other !== request);
        }
    }

    objectName: "feedback.form"
    title: qsTr("Help and feedback")
    // Wide enough for the privacy note to take two lines at the default font size; narrower in a narrower app window.
    // A bit wider than the first 40 units, so the contact fields and the two links fit (owner, 2026-11-19).
    // Once sent, only the thanks and the buttons are left: as wide as they are, at most a message dialog's line
    // (AppSizes.messagesDialogContentWidth), so it is no wider than the other message dialogs (the owner, 2026-11-23).
    contentWidth: dialog.sent ? Math.min(AppSizes.messagesDialogContentWidth, Math.max(Math.ceil(statusMetrics.advanceWidth), actions.implicitWidth), roomWidth - AppSizes.unit * 6) : Math.min(AppSizes.unit * 48, roomWidth - AppSizes.unit * 6)
    TextMetrics {
        id: statusMetrics
        font: status.font
        text: status.text
    }
    // As wide as its content and padding only: the default also asks the footer, whose width follows the dialog's, a
    // binding loop on a window resize.
    implicitWidth: contentWidth + leftPadding + rightPadding
    contentHeight: column.implicitHeight
    // The window never grows past the app's: what is left once the title, the status, the buttons and a margin around
    // the window are taken.
    readonly property real bodyRoom: Math.max(EaStyle.Sizes.fontPixelSize * 8, (parent ? parent.height : 600) - actions.height - EaStyle.Sizes.fontPixelSize * 12)
    // The body's height with the preview at its six lines. One scroll bar at most: when this fits, only the preview
    // scrolls; when it does not, the body scrolls and the preview shows all its lines.
    readonly property real compactBodyHeight: form.implicitHeight + (preview.visible ? body.spacing + preview.heightFor(6) : 0) + (unavailable.visible ? body.spacing + unavailable.implicitHeight : 0)
    readonly property bool bodyFits: compactBodyHeight <= bodyRoom + 1

    onAboutToShow: {
        newDraft();
        logSnapshot = RunLog.logText();
        // A report exists once the assistant has a conversation to report; before that the document holds settings only.
        takeWorkReport(ApplicationInfo.assistantBuilt && Session.assistant && Session.assistant.messages.count > 0 ? Session.assistant.workReportDocument() : "");
        lastStatus = -1;
        previewBox.shown = false;
        bodyView.contentY = 0;
    }
    // An error's message stays in the box through the opening: put back if anything emptied it meanwhile.
    property string prefill: ""
    onOpened: {
        if (prefill !== "" && textArea.text === "")
            textArea.text = prefill;
        prefill = "";
        textArea.focusText();
    }
    // Closing starts another draft as it begins (Cancel, Close, Escape or the confirmation's own close), not once the
    // exit transition has run.
    onAboutToHide: {
        newDraft();
        lateAnswers = [];
    }
    onClosed: {
        // The attached files stay with the unsent draft, as its text does.
        attachedLog = "";
        unreadableFiles = "";
        prefill = "";
    }

    // A file dropped on the open form is attached, with the same checks as Attach files; the window's project drop
    // stays off while the form is open (Main.qml).
    DropArea {
        id: fileDrop

        objectName: "feedback.drop"
        parent: dialog.background
        anchors.fill: parent
        enabled: !dialog.locked && !dialog.sent
        onEntered: drag => drag.accepted = drag.hasUrls
        onDropped: drop => {
            if (!drop.hasUrls)
                return;
            drop.accept(Qt.CopyAction);
            dialog.attach(drop.urls);
        }
    }
    Rectangle {
        objectName: "feedback.dropHighlight"
        parent: dialog.background
        anchors.fill: parent
        visible: dialog.dropping
        color: "transparent"
        border.width: 2
        border.color: EaStyle.Colors.themeAccent
    }

    Column {
        id: column

        width: dialog.contentWidth
        spacing: EaStyle.Sizes.fontPixelSize

        // The form's body, scrolling when the window is too short for it; the status and the buttons stay below it.
        Flickable {
            id: bodyView

            visible: !dialog.sent
            width: parent.width
            height: Math.min(body.implicitHeight, dialog.bodyRoom)
            contentHeight: body.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: !dialog.bodyFits
            // Shown only once the window has opened and laid out, so it never flashes while the window opens.
            ScrollBar.vertical: EaElements.ScrollBar {
                id: bodyBar

                objectName: "feedback.scrollBar"
                policy: dialog.bodyFits ? ScrollBar.AlwaysOff : dialog.opened ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
            }

            Column {
                id: body

                objectName: "feedback.body"
                // The scroll bar's room is kept right of the fields, shown or not, as in What's new: nothing ends
                // under the bar, and the form does not rewrap when it appears.
                width: bodyView.width - bodyBar.width - EaStyle.Sizes.fontPixelSize * 0.5
                spacing: EaStyle.Sizes.fontPixelSize

                Column {
                    id: form

                    width: parent.width
                    spacing: EaStyle.Sizes.fontPixelSize

                    EaElements.Label {
                        objectName: "feedback.intro"
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: qsTr("We'd love to hear from you to make EasyDiffraction better.")
                    }
                    // Who wrote, on one row, each optional and kept for the next message; sent only when filled in.
                    Row {
                        id: contactRow

                        readonly property real fieldWidth: (width - 2 * spacing) / 3

                        width: parent.width
                        spacing: EaStyle.Sizes.fontPixelSize

                        EaElements.TextField {
                            objectName: "feedback.name"
                            width: contactRow.fieldWidth
                            horizontalAlignment: TextInput.AlignLeft
                            placeholderText: qsTr("Name (optional)")
                            text: Preferences.feedbackName
                            onTextChanged: Preferences.feedbackName = text
                        }
                        EaElements.TextField {
                            objectName: "feedback.email"
                            width: contactRow.fieldWidth
                            horizontalAlignment: TextInput.AlignLeft
                            placeholderText: qsTr("E-mail (optional)")
                            text: Preferences.feedbackEmail
                            onTextChanged: Preferences.feedbackEmail = text
                        }
                        EaElements.TextField {
                            objectName: "feedback.affiliation"
                            width: contactRow.fieldWidth
                            horizontalAlignment: TextInput.AlignLeft
                            placeholderText: qsTr("Affiliation (optional)")
                            text: Preferences.feedbackAffiliation
                            onTextChanged: Preferences.feedbackAffiliation = text
                        }
                    }
                    // The app's text field of several lines, five lines tall and scrolling beyond.
                    MultiLineField {
                        id: textArea

                        areaObjectName: "feedback.text"
                        width: parent.width
                        enabled: !dialog.locked
                        minimumLines: 5
                        maximumLines: 5
                        // What the type list and the subject asked before (edi-feedback #102); the site's form says
                        // the same. Two lines: a placeholder does not wrap, and the field is at most 48 units wide.
                        placeholderText: qsTr("Feedback, a question, a problem or an idea: tell us what it is about.\nFor a problem, what did you do, what happened, and what did you expect?")
                    }
                    EaElements.Label {
                        objectName: "feedback.text.error"
                        visible: dialog.textError !== ""
                        width: parent.width
                        wrapMode: Text.WordWrap
                        color: EaStyle.Colors.red
                        text: qsTr("Not sent: %1. Shorten the message or attach it as a file.").arg(dialog.textError)
                    }
                    // The log box, and Attach files at the right of the same row (owner, 2026-11-17).
                    Item {
                        width: parent.width
                        height: Math.max(includeBox.implicitHeight, attachLink.implicitHeight)

                        EaElements.CheckBox {
                            id: includeBox

                            objectName: "feedback.include"
                            enabled: !dialog.locked
                            // Its box in line with the fields' left edges.
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            leftPadding: 0
                            checked: true
                            text: qsTr("Include system details and log")
                        }
                        IconLink {
                            id: attachLink

                            objectName: "feedback.files.add"
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            enabled: !dialog.locked
                            fontIcon: "ed:attach-files"
                            text: qsTr("Attach files")
                            ToolTip.text: qsTr("Any files: screenshots and videos show in the message, other files arrive as one zip; up to 5 files, 5 MB each, 10 MB in total. Files can also be dropped on the form.")
                            // In a browser the page's own file chooser copies the files into memory (WebFiles).
                            onClicked: {
                                if (WebFiles.available)
                                    dialog.webRequest = WebFiles.openFiles("", true);
                                else
                                    filePicker.open();
                            }
                        }
                    }
                    // The AI work report, below the log box in the same style (owner, 2026-11-29).
                    EaElements.CheckBox {
                        id: workReportBox

                        objectName: "feedback.workReport"
                        visible: ApplicationInfo.assistantBuilt
                        enabled: dialog.workReportAvailable && !dialog.locked
                        leftPadding: 0
                        text: qsTr("Attach AI work report")
                    }
                    // The attached files, each with its size and a way to remove it; past a limit, the limit named.
                    Column {
                        objectName: "feedback.files"
                        width: parent.width
                        spacing: EaStyle.Sizes.fontPixelSize / 2

                        Repeater {
                            model: dialog.attachedFiles

                            Row {
                                id: fileRow

                                required property var modelData
                                required property int index

                                spacing: EaStyle.Sizes.fontPixelSize / 2

                                EaElements.Label {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: fileRow.modelData.name + " · " + ApplicationInfo.fileSizeKilobytes(fileRow.modelData.size) + (fileRow.modelData.cut ? " " + qsTr("(cut to the 5 MB limit)") : "")
                                    textFormat: Text.PlainText
                                }
                                IconLink {
                                    objectName: "feedback.files.remove." + fileRow.index
                                    anchors.verticalCenter: parent.verticalCenter
                                    enabled: !dialog.locked
                                    fontIcon: "ed:close"
                                    text: qsTr("Remove")
                                    onClicked: dialog.attachedFiles = dialog.attachedFiles.filter((file, at) => at !== fileRow.index)
                                }
                            }
                        }
                        EaElements.Label {
                            objectName: "feedback.files.unreadable"
                            visible: dialog.unreadableFiles !== ""
                            width: parent.width
                            wrapMode: Text.WordWrap
                            color: EaStyle.Colors.red
                            text: qsTr("Not attached, could not be read: %1").arg(dialog.unreadableFiles)
                            textFormat: Text.PlainText
                        }
                        EaElements.Label {
                            objectName: "feedback.files.error"
                            visible: dialog.attachmentError !== ""
                            width: parent.width
                            wrapMode: Text.WordWrap
                            color: EaStyle.Colors.red
                            text: qsTr("Not sent: %1. Remove a file to send.").arg(dialog.attachmentError)
                        }
                    }
                    EaElements.Label {
                        objectName: "feedback.note"
                        width: parent.width
                        wrapMode: Text.WordWrap
                        color: EaStyle.Colors.textSecondary
                        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                        text: qsTr("Your message goes to the EasyDiffraction developers and is used only to improve the program.") + " " + (includeBox.checked ? (workReportBox.checked && dialog.workReportAvailable ? qsTr("Your text, the app version, your system, the log of this run and the AI work report are sent. Your home folder and user name are replaced by ~.") : qsTr("Your text, the app version, your system and the log of this run are sent. Your home folder and user name are replaced by ~.")) : (workReportBox.checked && dialog.workReportAvailable ? qsTr("Your text, the app version and platform, the AI work report and the files you attach are sent.") : qsTr("Your text, the app version and platform and the files you attach are sent."))) + " " + qsTr("Your name, e-mail and affiliation are sent only if you fill them in.")
                    }
                    IconLink {
                        id: previewBox

                        property bool shown: false

                        objectName: "feedback.preview"
                        fontIcon: shown ? "ed:assistant-activity-hidden" : "ed:assistant-activity-shown"
                        text: shown ? qsTr("Hide what will be sent") : qsTr("Show what will be sent")
                        onClicked: shown = !shown
                    }
                }
                // The message as it will be sent, in the message box's field: six lines scrolling, or all of them when
                // the body scrolls instead.
                MultiLineField {
                    id: preview

                    areaObjectName: "feedback.payload"
                    width: parent.width
                    visible: previewBox.shown
                    readOnly: true
                    dimsWhenReadOnly: false
                    fontFamily: EaStyle.Fonts.monoFontFamily
                    minimumLines: 6
                    maximumLines: dialog.bodyFits ? 6 : 100000
                    // Laid out only while shown: a hidden field still lays out its text at every keystroke.
                    text: previewBox.shown ? dialog.payloadText : ""

                    // Delayed until the form has laid out: a passing state while the preview opens left its bar
                    // fully shown for seconds.
                    Binding on scrollBarShown {
                        value: dialog.opened && dialog.bodyFits && previewBox.shown
                        delayed: true
                    }
                }
                EaElements.Label {
                    id: unavailable

                    objectName: "feedback.unavailable"
                    color: EaStyle.Colors.themeForegroundMinor
                    visible: dialog.endpoint === ""
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: qsTr("Sending is off: the feedback address in Preferences is empty.")
                }
            }
        }
        EaElements.Label {
            id: status

            objectName: "feedback.status"
            visible: dialog.sending || dialog.lastStatus >= 0
            width: parent.width
            wrapMode: Text.WordWrap
            // Sending and sent are status lines, in the secondary colour; a failure reads as the message it is.
            color: dialog.sending || dialog.sent ? EaStyle.Colors.themeForegroundMinor : EaStyle.Colors.themeForeground
            // A failed message keeps its text, to send again.
            // The service's or the network's own reason when one came; "no connection" only when nothing more is known.
            text: dialog.sending ? qsTr("Sending...") : dialog.sent ? qsTr("Your message was sent. Thank you!") + (dialog.lastDetail !== "" ? " " + qsTr("But %1.").arg(dialog.lastDetail) : "") : dialog.lastStatus === 429 ? qsTr("Too many messages were sent from here recently. Please try again later.") : dialog.lastStatus === 0 && dialog.lastDetail !== "" ? qsTr("The message was not sent: %1").arg(dialog.lastDetail) : dialog.lastStatus === 0 ? qsTr("No connection to the feedback service. Check your connection and try again.") : dialog.lastDetail !== "" ? qsTr("The feedback service did not take the message (%1): %2").arg(dialog.lastStatus).arg(dialog.lastDetail) : qsTr("Sending failed (%1). Please try again later.").arg(dialog.lastStatus)
        }
        // What became of a message whose form was closed before its answer.
        EaElements.Label {
            objectName: "feedback.late"
            visible: dialog.lateAnswers.length > 0
            width: parent.width
            wrapMode: Text.WordWrap
            color: dialog.lateFailures.length > 0 ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundMinor
            text: dialog.lateAnswers.map(answer => dialog.lateText(answer)).join("\n")
        }
        // After a failed send, the message as plain text to send another way (owner, 2026-11-17).
        IconLink {
            readonly property bool failed: !dialog.sending && dialog.lastStatus >= 0 && !dialog.sent

            objectName: "feedback.copyReport"
            visible: failed || dialog.lateFailures.length > 0
            fontIcon: "ed:copy-to-clipboard"
            text: qsTr("Copy report")
            onClicked: ApplicationInfo.copyText(dialog.lateFailures.map(answer => answer.report).concat(failed ? [dialog.reportText] : []).join("\n"))
        }
        Row {
            id: actions

            x: parent.width - width
            spacing: EaStyle.Sizes.fontPixelSize

            EaElements.Button {
                objectName: "feedback.cancel"
                fontIcon: "ed:close"
                // While sending too: closing cancels nothing.
                text: dialog.sent ? qsTr("Close") : dialog.sending ? qsTr("Close") : qsTr("Cancel")
                onClicked: dialog.close()
            }
            EaElements.Button {
                objectName: "feedback.send"
                fontIcon: "ed:send"
                visible: !dialog.sent
                enabled: dialog.endpoint !== "" && textArea.text.trim() !== "" && !dialog.sending && dialog.attachmentError === "" && dialog.textError === ""
                text: qsTr("Send")
                ToolTip.text: enabled ? "" : dialog.sending ? qsTr("Sending...") : dialog.endpoint === "" ? qsTr("No feedback address is set: add one in Preferences, Develop") : textArea.text.trim() === "" ? qsTr("Write your message first") : ""
                onClicked: dialog.send()
            }
        }
    }
    FileDialog {
        id: filePicker
        title: qsTr("Attach files")
        fileMode: FileDialog.OpenFiles
        onAccepted: dialog.attach(selectedFiles)
    }
    // A sent message's confirmation stays about two seconds; Close closes it at once. Reopened, the form is fresh, the
    // contact fields kept.
    Timer {
        interval: 1800
        running: dialog.sent && dialog.visible && dialog.lastDetail === "" && dialog.lateAnswers.length === 0
        onTriggered: dialog.close()
    }
}
