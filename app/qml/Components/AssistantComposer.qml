// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl as ControlsImpl
import QtQuick.Dialogs
import QtQuick.Layouts
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents
import edi.app

Rectangle {
    id: composer
    required property AssistantViewModel assistant
    required property Item toggleControl
    property Item popupBoundary: composer.parent
    property bool userTypes: false  // in a text field outside the chat
    property var sessionDraftIntent: null
    property Item previousFocusItem: toggleControl
    readonly property Item firstFocusItem: editor
    readonly property alias actionsControl: showActionsControl
    readonly property real actionSize: AppSizes.assistantIconExtent
    function closeChoices() {
        ApplicationInfo.assistantCloseChoices();
    }
    readonly property bool choicesEnabled: assistant.connected && !assistant.canCancel
    readonly property color actionBackground: EaStyle.Colors.sideBarButtonBackgroundHovered
    readonly property var effortChoices: ApplicationInfo.assistantEffortChoices()
    readonly property int selectedModelRow: ApplicationInfo.assistantSelectedModelRow()
    readonly property string modelLabel: selectedModelRow >= 0 ? assistant.models.text(selectedModelRow, "displayName") : qsTr("Model")
    readonly property string selectedEffortLabel: ApplicationInfo.assistantSelectedEffortLabel()
    // The effort shows only when the provider offers a choice and it says something the model does not ("Auto Auto").
    readonly property bool hasEfforts: assistant ? assistant.availableEfforts.length > 0 : false
    readonly property bool showsEffort: hasEfforts && selectedEffortLabel !== modelLabel
    function effortRank(value) {
        return ApplicationInfo.assistantEffortRank(value);
    }
    function effortLabel(value) {
        return ApplicationInfo.assistantEffortLabel(value);
    }
    function openChoices() {
        ApplicationInfo.assistantOpenChoices();
    }
    onAssistantChanged: {
        VoiceInput.release(composer);
        ApplicationInfo.composerOwnerChanged();
    }
    // A choice is sent to the open conversation, which takes none until it has answered: the dialog waits for it.
    onChoicesEnabledChanged: {
        if (!assistant.connected)
            ApplicationInfo.composerChoicesEnabledChanged();
        else if (choicesEnabled && choicePopup.opened)
            choicePopup.resume();
    }
    Connections {
        target: composer.assistant
        function onConversationRetired() {
            composer.closeChoices();
        }
        // "Connecting…" too while a choice is sent: the account is the same one then.
        function onConnectionLabelChanged() {
            if (!composer.assistant.connected || composer.assistant.state !== "connecting" && composer.assistant.connectionLabel !== choicePopup.accountLabel)
                composer.closeChoices();
        }
        function onConnectedChanged() {
            if (!composer.assistant.connected)
                VoiceInput.release(composer);
        }
    }
    FontMetrics {
        id: choiceMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    ButtonGroup {
        id: modelSelection
        exclusive: true
    }
    ButtonGroup {
        id: effortSelection
        exclusive: true
    }
    AppDialog {
        id: choicePopup
        objectName: "assistant.modelEffort.popup"
        title: qsTr("Model and reasoning effort")
        // A choice applies at once and the dialog stays open for the next one (owner, 2026-11-29).
        standardButtons: Dialog.Close
        property var intent: null
        property string accountLabel: ""  // of the account it was opened for
        readonly property real viewportHeight: Math.max(0, parent.height - AppSizes.unit * 2)
        readonly property real radioColumnWidth: AppSizes.iconColumnWidth
        readonly property real desiredLabelWidth: ApplicationInfo.assistantChoiceLabelWidth()
        readonly property real tableWidth: radioColumnWidth + desiredLabelWidth + EaStyle.Sizes.tableColumnSpacing + modelTable.rowPadding * 2 + EaStyle.Sizes.borderThickness * 2
        bottomPadding: leftPadding
        width: Math.min(choiceContent.implicitWidth + leftPadding + rightPadding, Math.max(0, parent.width - AppSizes.unit * 2))
        height: Math.min(implicitHeight, viewportHeight)
        contentWidth: Math.max(0, width - leftPadding - rightPadding)
        contentHeight: Math.min(choiceContent.implicitHeight, Math.max(0, viewportHeight - topPadding - bottomPadding - (implicitHeaderHeight > 0 ? implicitHeaderHeight + spacing : 0) - (implicitFooterHeight > 0 ? implicitFooterHeight + spacing : 0)))
        focus: true
        modal: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        function current(original) {
            return ApplicationInfo.assistantChoiceCurrent(original);
        }
        function focusRow(table, index, original) {
            ApplicationInfo.assistantChoiceFocusRow(table, index, original);
        }
        function modelAvailable(model, index) {
            return ApplicationInfo.assistantModelAvailable(model, index);
        }
        function reconcile(group, original) {
            ApplicationInfo.assistantChoiceReconcile(group, original);
        }
        function focusModel(start, step, original) {
            ApplicationInfo.assistantChoiceFocusModel(start, step, original);
        }
        function focusEffort(index, original) {
            ApplicationInfo.assistantChoiceFocusEffort(index, original);
        }
        function chooseModel(id) {
            ApplicationInfo.assistantChooseModel(id);
        }
        function chooseEffort(token) {
            ApplicationInfo.assistantChooseEffort(token);
        }
        // The next choice after one is the effort's, if there is any (assistantChooseModel).
        function resume() {
            reconcile(modelSelection, intent);
            reconcile(effortSelection, intent);
            if (composer.effortChoices.length > 0)
                focusEffort(Math.max(0, ApplicationInfo.assistantSelectedEffortRow()), intent);
            else
                focusModel(Math.max(0, composer.selectedModelRow), 1, intent);
        }
        onAboutToShow: accountLabel = composer.assistant.connectionLabel
        onOpened: ApplicationInfo.assistantChoicesOpened()
        onClosed: ApplicationInfo.assistantChoicesClosed()
        ScrollView {
            id: choiceScroll
            width: choicePopup.contentWidth
            height: choicePopup.contentHeight
            contentWidth: choiceContent.implicitWidth
            contentHeight: choiceContent.implicitHeight
            clip: false
            contentItem.clip: true
            ScrollBar.vertical: EaElements.ScrollBar {
                id: choiceVerticalScrollBar
                parent: choiceScroll
                x: choiceScroll.mirrored ? -(choicePopup.leftPadding + width) / 2 : choiceScroll.width + (choicePopup.rightPadding - width) / 2
                y: 0
                height: choiceScroll.availableHeight
                visible: choiceScroll.contentHeight > choiceScroll.availableHeight
                policy: ScrollBar.AsNeeded
            }
            ScrollBar.horizontal: EaElements.ScrollBar {
                id: choiceHorizontalScrollBar
                parent: choiceScroll
                x: 0
                y: choiceScroll.height + (choicePopup.bottomPadding - height) / 2
                width: choiceScroll.availableWidth
                visible: choiceScroll.contentWidth > choiceScroll.availableWidth
                policy: ScrollBar.AsNeeded
            }
            Row {
                id: choiceContent
                spacing: AppSizes.unit * 1.5
                Column {
                    width: choicePopup.tableWidth
                    spacing: AppSizes.unit * 0.5
                    EaElements.Label {
                        text: qsTr("Model")
                        font.bold: true
                        width: parent.width
                    }
                    DataTable {
                        id: modelTable
                        objectName: "assistant.choice.models"
                        width: choicePopup.tableWidth
                        sourceModel: composer.assistant.models
                        maxRowCountShow: Math.max(1, count)
                        topMargin: EaStyle.Sizes.borderThickness
                        bottomMargin: EaStyle.Sizes.borderThickness
                        height: (count === 0 ? tableRowHeight * 2 : tableRowHeight * visibleRowCount + _headerHeight) + topMargin + bottomMargin
                        interactive: false
                        scrollBarPolicy: ScrollBar.AlwaysOff
                        marksCurrentRow: true
                        currentRow: composer.selectedModelRow
                        columns: [choicePopup.radioColumnWidth, choicePopup.desiredLabelWidth]
                        delegate: TableRow {
                            id: modelRow
                            required property var model
                            readonly property string modelId: model.id
                            readonly property bool modelAvailable: model.available === true
                            readonly property alias selector: modelRadio
                            objectName: "assistant.choice.model.row." + modelId
                            Item {
                                property int horizontalAlignment: Text.AlignHCenter
                                height: parent.height
                                EaElements.RadioButton {
                                    id: modelRadio
                                    objectName: "assistant.choice.model." + modelRow.modelId
                                    anchors.centerIn: parent
                                    width: parent.width
                                    height: parent.height
                                    padding: 0
                                    ButtonGroup.group: modelSelection
                                    readonly property bool selectionCurrent: composer.assistant.selectedModel === modelRow.modelId
                                    checked: selectionCurrent
                                    enabled: composer.choicesEnabled && modelRow.modelAvailable
                                    Accessible.name: modelRow.model.displayName
                                    ToolTip.text: modelRow.model.displayName
                                    onClicked: choicePopup.chooseModel(modelRow.modelId)
                                    Keys.onReturnPressed: event => ApplicationInfo.assistantChoiceActivateKey(modelRow.modelId, event, true)
                                    Keys.onEnterPressed: event => ApplicationInfo.assistantChoiceActivateKey(modelRow.modelId, event, true)
                                    Keys.onTabPressed: event => ApplicationInfo.assistantChoiceModelNavigate(modelRow.index, 1, event)
                                    Keys.onBacktabPressed: event => ApplicationInfo.assistantChoiceModelNavigate(modelRow.index, -1, event)
                                    Keys.onDownPressed: event => ApplicationInfo.assistantChoiceModelNavigate(modelRow.index, 1, event)
                                    Keys.onUpPressed: event => ApplicationInfo.assistantChoiceModelNavigate(modelRow.index, -1, event)
                                }
                            }
                            EaComponents.ListViewLabel {
                                objectName: "assistant.choice.model.label." + modelRow.modelId
                                text: modelRow.model.displayName
                                textFormat: Text.PlainText
                                horizontalAlignment: Text.AlignLeft
                                elide: Text.ElideRight
                                color: modelRow.modelAvailable ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                                ToolTip.text: text
                                TapHandler {
                                    enabled: composer.choicesEnabled && modelRow.modelAvailable
                                    onTapped: choicePopup.chooseModel(modelRow.modelId)
                                }
                            }
                        }
                    }
                }
                Column {
                    // Always shown: the selected model's efforts, or only Auto for a model that takes none.
                    width: choicePopup.tableWidth
                    spacing: AppSizes.unit * 0.5
                    EaElements.Label {
                        text: qsTr("Reasoning effort")
                        font.bold: true
                        width: parent.width
                    }
                    DataTable {
                        id: effortTable
                        objectName: "assistant.choice.efforts"
                        width: choicePopup.tableWidth
                        sourceModel: composer.effortChoices
                        maxRowCountShow: Math.max(1, count)
                        topMargin: EaStyle.Sizes.borderThickness
                        bottomMargin: EaStyle.Sizes.borderThickness
                        height: (count === 0 ? tableRowHeight * 2 : tableRowHeight * visibleRowCount + _headerHeight) + topMargin + bottomMargin
                        interactive: false
                        scrollBarPolicy: ScrollBar.AlwaysOff
                        marksCurrentRow: true
                        currentRow: ApplicationInfo.assistantSelectedEffortRow()
                        columns: [choicePopup.radioColumnWidth, choicePopup.desiredLabelWidth]
                        delegate: TableRow {
                            id: effortRow
                            required property var modelData
                            readonly property string choiceId: modelData.token.length ? "assistant.choice.effort.value." + modelData.token : "assistant.choice.effort.default"
                            readonly property alias selector: effortRadio
                            objectName: choiceId + ".row"
                            Item {
                                property int horizontalAlignment: Text.AlignHCenter
                                height: parent.height
                                EaElements.RadioButton {
                                    id: effortRadio
                                    objectName: effortRow.choiceId
                                    anchors.centerIn: parent
                                    width: parent.width
                                    height: parent.height
                                    padding: 0
                                    ButtonGroup.group: effortSelection
                                    readonly property bool selectionCurrent: composer.assistant.selectedEffort === effortRow.modelData.token
                                    checked: selectionCurrent
                                    enabled: composer.choicesEnabled
                                    Accessible.name: effortRow.modelData.label
                                    ToolTip.text: effortRow.modelData.token.length ? effortRow.modelData.label : qsTr("Provider default reasoning effort")
                                    onClicked: choicePopup.chooseEffort(effortRow.modelData.token)
                                    Keys.onReturnPressed: event => ApplicationInfo.assistantChoiceActivateKey(effortRow.modelData.token, event, false)
                                    Keys.onEnterPressed: event => ApplicationInfo.assistantChoiceActivateKey(effortRow.modelData.token, event, false)
                                    Keys.onTabPressed: event => ApplicationInfo.assistantChoiceEffortNavigate(effortRow, true, true, event)
                                    Keys.onBacktabPressed: event => ApplicationInfo.assistantChoiceEffortNavigate(effortRow, false, true, event)
                                    Keys.onDownPressed: event => ApplicationInfo.assistantChoiceEffortNavigate(effortRow, true, false, event)
                                    Keys.onUpPressed: event => ApplicationInfo.assistantChoiceEffortNavigate(effortRow, false, false, event)
                                }
                            }
                            EaComponents.ListViewLabel {
                                objectName: effortRow.choiceId + ".label"
                                text: effortRow.modelData.label
                                textFormat: Text.PlainText
                                horizontalAlignment: Text.AlignLeft
                                elide: Text.ElideRight
                                ToolTip.text: text
                                TapHandler {
                                    enabled: composer.choicesEnabled
                                    onTapped: choicePopup.chooseEffort(effortRow.modelData.token)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    onWidthChanged: closeChoices()
    Connections {
        target: Preferences
        function onSideBarOnLeftChanged() {
            composer.closeChoices();
        }
    }
    property bool hasPreviousUserMessage: false
    property bool hasNextUserMessage: false
    signal previousUserRequested
    signal nextUserRequested
    signal contextApprovalRequested(string draft)
    signal submissionRequested(var draft)
    signal submissionBlocked
    property var clearDraft: null
    property int textRevision: 0
    property int selectionRevision: -1
    property int savedSelectionStart: 0
    property int savedSelectionEnd: 0
    property var submittedDrafts: []
    property var workReportDraft: null
    property var workReportBinding: ({})
    readonly property bool localWorkReport: ApplicationInfo.composerLocalWorkReport()
    function finishWorkReport(receipt) {
        ApplicationInfo.composerFinishWorkReport(receipt);
    }
    function submitWorkReport() {
        ApplicationInfo.composerSubmitWorkReport();
    }
    property int draftOwnerRevision: 0
    property int consentFileRevision: 0
    property int pendingFileCount: 0
    readonly property bool canSteer: assistant.state === "agent_active"
    // While a question card waits the message box does not send; the card's own field takes the answer.
    readonly property bool questionOpen: assistant.pendingQuestion.question_id !== ""
    readonly property bool hasDraft: ApplicationInfo.composerHasDraft()
    function chooseFiles() {
        ApplicationInfo.composerChooseFiles();
    }
    FileDialog {
        id: nativeFiles
        objectName: "assistant.files.dialog"
        property var selection: null
        readonly property string requestId: selection ? selection.id : ""
        readonly property var original: selection ? selection.owner : null
        title: qsTr("Add files to the assistant")
        fileMode: FileDialog.OpenFiles
        currentFolder: DialogFolders.folder("assistantFiles", "")
        onAccepted: {
            if (selectedFiles.length > 0)
                DialogFolders.remember("assistantFiles", selectedFiles[0]);
            ApplicationInfo.composerAcceptFiles();
        }
        onRejected: ApplicationInfo.composerCancelFiles()
        Component.onDestruction: ApplicationInfo.composerCancelFiles()
    }
    Connections {
        target: nativeFiles.original
        function onFileSelectionRetired(requestId) {
            ApplicationInfo.composerFileSelectionRetired(requestId);
        }
    }
    function acknowledgeVisiblePrompt() {
        ApplicationInfo.composerAcknowledgeVisiblePrompt();
    }
    Connections {
        target: composer.assistant.messages
        function onCountChanged() {
            composer.acknowledgeVisiblePrompt();
        }
        function onDataChanged() {
            composer.acknowledgeVisiblePrompt();
        }
    }
    Connections {
        target: composer.assistant.selectedFiles
        function onCountChanged() {
            ApplicationInfo.composerRefreshFilePresentation(composer, true);
        }
        function onDataChanged() {
            ApplicationInfo.composerRefreshFilePresentation(composer, true);
        }
    }
    Connections {
        target: composer.assistant
        function onSessionSelectionStarted(threadId) {
            VoiceInput.release(composer);
            ApplicationInfo.composerSessionSelectionStarted(composer, editor, threadId);
        }
        function onSessionDraftRestored(threadId, text) {
            ApplicationInfo.composerSessionDraftRestored(composer, editor, threadId, text);
            ApplicationInfo.composerTakeReturnedMessages(composer, editor);
        }
        function onConversationClearRequested(intent) {
            VoiceInput.release(composer);
            ApplicationInfo.composerConversationClearRequested(composer, editor, intent);
        }
        function onConversationClearCommitted(intent) {
            VoiceInput.release(composer);
            ApplicationInfo.composerConversationClearCommitted(composer, editor, intent);
        }
        function onConversationRetired() {
            VoiceInput.release(composer);
            ApplicationInfo.composerConversationRetired(composer);
        }
        function onWorkReportFinished(receipt) {
            composer.finishWorkReport(receipt);
        }
        function onQueuedMessageReturned() {
            ApplicationInfo.composerTakeReturnedMessages(composer, editor);
        }
    }
    Component.onCompleted: ApplicationInfo.composerRefreshFilePresentation(composer, false)
    implicitHeight: composerContent.implicitHeight + AppSizes.unit * 1.5
    color: EaStyle.Colors.contentBackground
    border.color: EaStyle.Colors.appBorder
    radius: AppSizes.unit
    function rememberSelection() {
        ApplicationInfo.composerRememberSelection();
    }
    function focusEditor() {
        ApplicationInfo.composerFocusEditor();
    }
    function captureConsentDraft() {
        return ApplicationInfo.composerCaptureConsentDraft();
    }
    function ownsConsentDraft(draft) {
        return ApplicationInfo.composerOwnsConsentDraft(draft);
    }
    function submitApprovedDraft(draft) {
        return ApplicationInfo.composerSubmitApprovedDraft(draft);
    }
    function explainBlockedSubmission() {
        return ApplicationInfo.composerExplainBlockedSubmission();
    }
    function submit(approvedDraft) {
        return ApplicationInfo.composerSubmit(approvedDraft);
    }
    // Voice input (edi ADR-0107): the recognised text goes in at the cursor and is never sent by itself.
    readonly property bool voiceBusy: VoiceInput.state === VoiceInput.Starting || VoiceInput.state === VoiceInput.Recognising
    readonly property bool voiceActive: VoiceInput.state !== VoiceInput.Idle
    readonly property bool voiceListening: VoiceInput.state === VoiceInput.Listening && VoiceInput.owner === composer
    readonly property bool voiceRecognising: VoiceInput.state === VoiceInput.Recognising && VoiceInput.owner === composer
    // The panel stays loaded while hidden: a recording must not go on without its controls or its conversation.
    onVisibleChanged: {
        if (!composer.visible)
            VoiceInput.release(composer);
    }
    Component.onDestruction: VoiceInput.release(composer)
    MissingComponentDialog {
        id: voiceMissingDialog
        objectName: "assistant.voiceMissing"
        title: qsTr("Voice input")
        // The route this installation has (voice_install_route, ADR-0107 §3): Maintenance Tool's Updates on a managed
        // stable installation, otherwise the offline installer's download page; a processor without AVX2 has neither.
        message: VoiceInput.unavailableReason
        updatesText: qsTr("Open Updates in Preferences to add voice input")
        updatesShown: VoiceInput.maintenanceRoute
        downloadShown: !VoiceInput.installed && !VoiceInput.maintenanceRoute
    }
    // Escape from anywhere in the composer stops voice input; otherwise it goes on to the usual Escape action.
    Keys.onEscapePressed: event => {
        event.accepted = composer.voiceActive && VoiceInput.owner === composer;
        if (event.accepted)
            VoiceInput.release(composer);
    }
    Binding {
        target: VoiceInput
        property: "language"
        value: Preferences.assistantSpeechLanguage
    }
    // An edit made here goes through the editor's own text change, so the draft is saved as typed text is.
    function insertRecognisedText(text) {
        // Without a selection both ends are the cursor.
        const position = Math.min(editor.selectionStart, editor.selectionEnd);
        const end = Math.max(editor.selectionStart, editor.selectionEnd);
        if (end > position)
            editor.remove(position, end);
        const before = position > 0 ? editor.getText(position - 1, position) : "";
        const after = editor.getText(position, position + 1);
        const spaced = (before.length && !/\s/.test(before) ? " " : "") + text + (after.length && !/\s/.test(after) ? " " : "");
        editor.insert(position, spaced);
        editor.cursorPosition = position + spaced.length;
        if (!composer.userTypes)
            editor.forceActiveFocus();
    }
    Connections {
        target: VoiceInput
        function onTextRecognised(text) {
            // Text from a recording this composer did not start, or one finishing after it was hidden, is dropped.
            if (VoiceInput.owner === composer && composer.visible)
                composer.insertRecognisedText(text);
            else
                console.info("Voice input text dropped: owner", VoiceInput.owner === composer, "visible", composer.visible);
        }
    }
    Connections {
        target: editor
        function onTextChanged() {
            if (VoiceInput.message.length > 0)
                VoiceInput.clearMessage();
        }
    }
    Column {
        id: composerContent
        x: AppSizes.unit * 0.75
        y: AppSizes.unit * 0.75
        width: parent.width - AppSizes.unit * 1.5
        spacing: AppSizes.unit * 0.25
        // Messages sent during a fit or another app action; each is sent when the action has finished.
        Column {
            id: queuedMessagesList
            objectName: "assistant.queued"
            width: parent.width
            visible: composer.assistant.queuedMessages.count > 0
            spacing: 0
            Repeater {
                model: composer.assistant.queuedMessages
                delegate: Row {
                    id: queuedMessageRow
                    required property string messageId
                    required property string text
                    objectName: "assistant.queued." + queuedMessageRow.messageId
                    width: queuedMessagesList.width
                    spacing: AppSizes.unit * 0.25
                    EaElements.Label {
                        id: queuedMessageLabel
                        width: Math.max(0, queuedMessagesList.width - cancelQueuedButton.implicitWidth - parent.spacing)
                        text: qsTr("Waiting: %1").arg(queuedMessageRow.text)
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        color: EaStyle.Colors.themeForegroundMinor
                        ToolTip.text: qsTr("Sent when the running fit or action has finished")
                        Accessible.name: qsTr("Waiting message: %1").arg(queuedMessageRow.text)
                    }
                    EaElements.ToolButton {
                        id: cancelQueuedButton
                        objectName: "assistant.queued.cancel." + queuedMessageRow.messageId
                        leftPadding: 0
                        rightPadding: 0
                        fontIcon: "ed:close"
                        implicitWidth: composer.actionSize
                        implicitHeight: queuedMessageLabel.implicitHeight
                        showBackground: false
                        contentItem: EaElements.Label {
                            readonly property var resolvedIcon: EaStyle.Fonts.icon(cancelQueuedButton.fontIcon)
                            font.family: resolvedIcon.family
                            font.styleName: resolvedIcon.style
                            text: resolvedIcon.text
                            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                            color: cancelQueuedButton.foregroundColor()
                            horizontalAlignment: Text.AlignLeft
                            verticalAlignment: Text.AlignVCenter
                        }
                        ToolTip.text: qsTr("Do not send; return it to the message box")
                        Accessible.name: ToolTip.text
                        onClicked: composer.assistant.cancelQueuedMessage(queuedMessageRow.messageId)
                    }
                }
            }
        }
        EaElements.Label {
            objectName: "assistant.composer.questionNote"
            width: parent.width
            visible: composer.questionOpen && composer.assistant.pendingQuestion.sending !== true
            wrapMode: Text.Wrap
            color: EaStyle.Colors.themeForegroundMinor
            text: qsTr("Answer the question above")
        }
        ScrollView {
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ScrollBar.vertical: EaElements.ScrollBar {
                policy: ScrollBar.AsNeeded
                interactive: false
            }
            width: parent.width
            height: Math.min(AppSizes.unit * 10, Math.max(editor.font.pixelSize * 2.5 + editor.topPadding + editor.bottomPadding, editor.implicitHeight))
            // The base's text area, so its placeholder is in the placeholder role at the hint size (ADR-0140).
            EaElements.TextArea {
                id: editor
                objectName: "assistant.composer"
                placeholderText: qsTr("Ask about your project or describe a fitting plan…")
                wrapMode: TextEdit.Wrap
                Component.onCompleted: ApplicationInfo.composerWrapsLongRuns(editor)
                selectByMouse: true
                persistentSelection: true
                selectionColor: EaStyle.Colors.themeAccent
                selectedTextColor: EaStyle.Colors.themeBackground
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.tab: addFilesButton
                KeyNavigation.backtab: composer.previousFocusItem
                onTextChanged: ApplicationInfo.composerDraftEdited(composer, editor, true)
                onPreeditTextChanged: ApplicationInfo.composerDraftEdited(composer, editor, false)
                onInputMethodComposingChanged: {
                    ApplicationInfo.composerDraftEdited(composer, editor, false);
                    ApplicationInfo.composerTakeReturnedMessages(composer, editor);
                }
                onSelectionStartChanged: composer.rememberSelection()
                onSelectionEndChanged: composer.rememberSelection()
                color: EaStyle.Colors.textEditable
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
                padding: AppSizes.unit * 0.4
                background: null
                Accessible.name: qsTr("Message to the assistant")
                Keys.onReturnPressed: event => ApplicationInfo.composerReturnPressed(event)
            }
        }
        // Why the last recording gave no text.
        EaElements.Label {
            objectName: "assistant.voiceMessage"
            width: parent.width
            leftPadding: editor.leftPadding
            rightPadding: editor.rightPadding
            text: VoiceInput.message
            visible: text.length > 0
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: EaStyle.Colors.red
        }
        ScrollView {
            id: selectedFilesScroll
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ScrollBar.vertical: EaElements.ScrollBar {
                policy: ScrollBar.AsNeeded
                interactive: false
            }
            width: parent.width
            height: visible ? Math.min(selectedChips.implicitHeight, AppSizes.unit * 5) : 0
            visible: composer.pendingFileCount > 0
            clip: true
            Column {
                id: selectedChips
                x: editor.leftPadding
                width: Math.max(0, selectedFilesScroll.availableWidth - editor.leftPadding - editor.rightPadding)
                spacing: 0
                topPadding: AppSizes.unit * 0.5
                Repeater {
                    model: composer.assistant.selectedFiles
                    delegate: Row {
                        id: selectedFileChip
                        required property var model
                        objectName: "assistant.file." + selectedFileChip.model.id
                        width: selectedChips.width
                        visible: selectedFileChip.model.pending !== false
                        spacing: attachmentMetrics.advanceWidth("  ")
                        FontMetrics {
                            id: attachmentMetrics
                            font: selectedFileLabel.font
                        }
                        EaElements.Label {
                            id: selectedFileLabel
                            width: Math.min(implicitWidth, Math.max(0, selectedChips.width - removeFileButton.implicitWidth - parent.spacing))
                            text: qsTr("%1 (%2)%3").arg(selectedFileChip.model.name).arg(ApplicationInfo.fileSizeKilobytes(selectedFileChip.model.bytes)).arg(selectedFileChip.model.textReadable ? "" : qsTr(" · text export required"))
                            textFormat: Text.PlainText
                            elide: Text.ElideMiddle
                            Accessible.name: qsTr("Selected file: %1, %2. %3").arg(selectedFileChip.model.name).arg(ApplicationInfo.fileSizeKilobytes(selectedFileChip.model.bytes)).arg(selectedFileChip.model.textReadable ? qsTr("Available for consented text reads") : qsTr("Unsupported binary; text export required"))
                        }
                        EaElements.ToolButton {
                            id: removeFileButton
                            leftPadding: 0
                            rightPadding: 0
                            fontIcon: "ed:close"
                            implicitWidth: composer.actionSize
                            implicitHeight: selectedFileLabel.implicitHeight
                            showBackground: false
                            contentItem: EaElements.Label {
                                readonly property var resolvedIcon: EaStyle.Fonts.icon(removeFileButton.fontIcon)
                                font.family: resolvedIcon.family
                                font.styleName: resolvedIcon.style
                                text: resolvedIcon.text
                                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                                color: removeFileButton.foregroundColor()
                                horizontalAlignment: Text.AlignLeft
                                verticalAlignment: Text.AlignVCenter
                            }
                            enabled: composer.assistant.connected && !composer.assistant.canCancel
                            ToolTip.text: qsTr("Remove %1").arg(selectedFileChip.model.name)
                            Accessible.name: ToolTip.text
                            onClicked: composer.assistant.removeSelectedFile(selectedFileChip.model.id)
                        }
                    }
                }
            }
        }
        Item {
            width: parent.width
            height: Math.max(0, composerContent.y - 2 * composerContent.spacing)
        }
        RowLayout {
            id: composerToolbar
            readonly property real choiceWidth: Math.max(0, width - addFilesButton.implicitWidth - showActionsControl.implicitWidth - (sendButton.visible ? sendButton.implicitWidth : 0) - (stopButton.visible ? stopButton.implicitWidth : 0) - (voiceButton.visible ? voiceButton.implicitWidth : 0) - (voiceIndicator.visible ? voiceIndicator.implicitWidth : 0) - previousUserButton.implicitWidth - nextUserButton.implicitWidth - spacing * (5 + (sendButton.visible ? 1 : 0) + (stopButton.visible ? 1 : 0) + (voiceButton.visible ? 1 : 0) + (voiceIndicator.visible ? 1 : 0)))
            width: parent.width
            spacing: AppSizes.unit * 0.5
            EaElements.ToolButton {
                id: addFilesButton
                objectName: "assistant.files.add"
                fontIcon: "fa-solid:plus"
                smallIcon: true
                Layout.minimumWidth: composer.actionSize
                Layout.maximumWidth: composer.actionSize
                Layout.minimumHeight: composer.actionSize
                Layout.maximumHeight: composer.actionSize
                implicitWidth: composer.actionSize
                implicitHeight: composer.actionSize
                showBackground: false
                background: Rectangle {
                    border.width: 0
                    implicitWidth: composer.actionSize
                    implicitHeight: implicitWidth
                    color: addFilesButton.pressed ? EaStyle.Colors.sideBarButtonBackgroundPressed : addFilesButton.visualFocus ? EaStyle.Colors.themeRowHovered : composer.actionBackground
                    radius: width * 0.5
                }
                enabled: composer.assistant.connected && !WebFiles.available && !composer.assistant.canCancel
                ToolTip.text: WebFiles.available ? qsTr("Browser file selection is not available yet") : qsTr("Add files")
                Accessible.name: qsTr("Add files")
                Accessible.description: ToolTip.text
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.backtab: editor
                KeyNavigation.tab: showActionsControl
                onClicked: composer.chooseFiles()
            }
            // On, it looks like the listening microphone below, on the accent colour (the owner, 2026-11-28).
            EaElements.ToolButton {
                id: showActionsControl
                objectName: "assistant.showActions"
                Layout.minimumWidth: implicitWidth
                Layout.minimumHeight: composer.actionSize
                Layout.maximumHeight: composer.actionSize
                leftPadding: AppSizes.unit * 0.75
                rightPadding: leftPadding
                fontIcon: "fa-solid:eye"
                text: qsTr("Show actions")
                checkable: true
                checked: composer.assistant.showActions
                highlighted: checked
                contentItem: RowLayout {
                    spacing: AppSizes.unit * 0.4
                    EaElements.Label {
                        readonly property var resolvedIcon: EaStyle.Fonts.icon(showActionsControl.fontIcon)
                        font.family: resolvedIcon.family
                        font.styleName: resolvedIcon.style
                        text: resolvedIcon.text
                        font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                        color: showActionsControl.checked ? EaStyle.Colors.textOnFill : showActionsControl.foregroundColor()
                        Accessible.ignored: true
                    }
                    EaElements.Label {
                        text: showActionsControl.text
                        color: showActionsControl.checked ? EaStyle.Colors.textOnFill : showActionsControl.foregroundColor()
                    }
                }
                background: Rectangle {
                    border.width: 0
                    implicitHeight: composer.actionSize
                    radius: height * 0.5
                    color: showActionsControl.checked ? EaStyle.Colors.themeAccent : showActionsControl.pressed ? EaStyle.Colors.sideBarButtonBackgroundPressed : showActionsControl.visualFocus ? EaStyle.Colors.themeRowHovered : composer.actionBackground
                }
                enabled: composer.assistant.connected
                ToolTip.text: qsTr("Show actions")
                Accessible.name: ToolTip.text
                Accessible.checkable: showActionsControl.checkable
                Accessible.checked: showActionsControl.checked
                Accessible.description: qsTr("Use real visible controls for supported actions")
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.backtab: addFilesButton
                KeyNavigation.tab: modelEffortButton
                onToggled: composer.assistant.showActions = checked
            }
            EaElements.Button {
                id: modelEffortButton
                objectName: "assistant.modelEffort"
                // The labels' own widths, so the effort is never cut; only the model name shortens when space runs out.
                Layout.preferredWidth: modelPillLabel.implicitWidth + (effortPillLabel.visible ? modelEffortText.spacing + effortPillLabel.implicitWidth : 0) + leftPadding + rightPadding
                Layout.maximumWidth: composerToolbar.choiceWidth
                implicitHeight: composer.actionSize
                leftPadding: AppSizes.unit * 0.75
                rightPadding: AppSizes.unit * 0.75
                enabled: composer.choicesEnabled
                background: Rectangle {
                    border.width: 0
                    implicitHeight: composer.actionSize
                    radius: height * 0.5
                    color: modelEffortButton.pressed ? EaStyle.Colors.sideBarButtonBackgroundPressed : modelEffortButton.visualFocus ? EaStyle.Colors.themeRowHovered : composer.actionBackground
                }
                contentItem: Row {
                    id: modelEffortText
                    spacing: choiceMetrics.advanceWidth(" ")
                    EaElements.Label {
                        id: modelPillLabel
                        height: parent.height
                        verticalAlignment: Text.AlignVCenter
                        text: composer.modelLabel
                        color: !modelEffortButton.enabled ? EaStyle.Colors.themeForegroundDisabled : modelEffortButton.hovered || modelEffortButton.down || modelEffortButton.visualFocus ? EaStyle.Colors.themeAccent : EaStyle.Colors.themeForeground
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        width: Math.max(0, Math.min(implicitWidth, modelEffortButton.availableWidth - (effortPillLabel.visible ? effortPillLabel.width + modelEffortText.spacing : 0)))
                    }
                    EaElements.Label {
                        id: effortPillLabel
                        visible: composer.showsEffort
                        height: parent.height
                        verticalAlignment: Text.AlignVCenter
                        text: composer.selectedEffortLabel
                        textFormat: Text.PlainText
                        color: !modelEffortButton.enabled ? EaStyle.Colors.themeForegroundDisabled : modelEffortButton.hovered || modelEffortButton.down || modelEffortButton.visualFocus ? EaStyle.Colors.themeAccent : EaStyle.Colors.themeForegroundMinor
                        elide: Text.ElideRight
                        width: Math.max(0, Math.min(implicitWidth, modelEffortButton.availableWidth))
                    }
                }
                ToolTip.text: composer.showsEffort ? qsTr("Model: %1 · Reasoning effort: %2").arg(composer.modelLabel).arg(composer.selectedEffortLabel) : qsTr("Model: %1").arg(composer.modelLabel)
                Accessible.name: ToolTip.text
                Accessible.description: qsTr("Choose model and reasoning effort")
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.backtab: showActionsControl
                KeyNavigation.tab: previousUserButton
                onClicked: composer.openChoices()
                Keys.priority: Keys.BeforeItem
                Keys.onPressed: event => ApplicationInfo.assistantChoicesKey(event, false)
                Keys.onReleased: event => ApplicationInfo.assistantChoicesKey(event, true)
            }
            Item {
                Layout.fillWidth: true
            }
            EaElements.ToolButton {
                id: previousUserButton
                Layout.minimumWidth: composer.actionSize
                Layout.maximumWidth: composer.actionSize
                Layout.minimumHeight: composer.actionSize
                Layout.maximumHeight: composer.actionSize
                implicitWidth: composer.actionSize
                implicitHeight: composer.actionSize
                objectName: "assistant.previousUserMessage"
                fontIcon: "ed:previous-message"
                smallIcon: true
                enabled: composer.hasPreviousUserMessage
                background: Rectangle {
                    border.width: 0
                    implicitWidth: composer.actionSize
                    implicitHeight: implicitWidth
                    radius: width * 0.5
                    color: previousUserButton.pressed ? EaStyle.Colors.sideBarButtonBackgroundPressed : previousUserButton.visualFocus ? EaStyle.Colors.themeRowHovered : composer.actionBackground
                }
                ToolTip.text: qsTr("Previous user message")
                Accessible.name: ToolTip.text
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.backtab: modelEffortButton
                KeyNavigation.tab: nextUserButton
                onClicked: composer.previousUserRequested()
            }
            EaElements.ToolButton {
                id: nextUserButton
                Layout.minimumWidth: composer.actionSize
                Layout.maximumWidth: composer.actionSize
                Layout.minimumHeight: composer.actionSize
                Layout.maximumHeight: composer.actionSize
                implicitWidth: composer.actionSize
                implicitHeight: composer.actionSize
                objectName: "assistant.nextUserMessage"
                fontIcon: "ed:next-message"
                smallIcon: true
                enabled: composer.hasNextUserMessage
                background: Rectangle {
                    border.width: 0
                    implicitWidth: composer.actionSize
                    implicitHeight: implicitWidth
                    radius: width * 0.5
                    color: nextUserButton.pressed ? EaStyle.Colors.sideBarButtonBackgroundPressed : nextUserButton.visualFocus ? EaStyle.Colors.themeRowHovered : composer.actionBackground
                }
                ToolTip.text: qsTr("Next user message")
                Accessible.name: ToolTip.text
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.backtab: previousUserButton
                KeyNavigation.tab: voiceButton.visible ? voiceButton : stopButton.visible ? stopButton : sendButton
                onClicked: composer.nextUserRequested()
            }
            // The dots say what the recording does, without words (the owner, 2026-11-28): they ripple while listening and
            // rise with the voice, then ripple slower until the text is in. The microphone button describes the state.
            Item {
                id: voiceIndicator
                objectName: "assistant.voiceIndicator"
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: voiceMeter.implicitWidth
                implicitHeight: voiceMeter.implicitHeight
                visible: composer.voiceListening || composer.voiceRecognising
                AssistantVoiceMeter {
                    id: voiceMeter
                    objectName: "assistant.voiceLevel"
                    anchors.centerIn: parent
                    running: voiceIndicator.visible
                    recognising: composer.voiceRecognising
                    level: composer.voiceListening ? VoiceInput.level : 0
                }
            }
            // One button starts and stops: listening takes the accent colour; while the microphone starts it shows
            // the assistant's spinner, and while the speech is recognised its microphone is dimmed and the dots show
            // the work (ADR-0107 §8). A press while it starts cancels; a press while it recognises does nothing, and
            // Escape cancels.
            EaElements.ToolButton {
                id: voiceButton
                Layout.minimumWidth: composer.actionSize
                Layout.maximumWidth: composer.actionSize
                Layout.minimumHeight: composer.actionSize
                Layout.maximumHeight: composer.actionSize
                implicitWidth: composer.actionSize
                implicitHeight: composer.actionSize
                readonly property bool listening: VoiceInput.state === VoiceInput.Listening
                readonly property bool starting: VoiceInput.state === VoiceInput.Starting
                readonly property bool recognising: VoiceInput.state === VoiceInput.Recognising
                background: Rectangle {
                    border.width: 0
                    implicitWidth: composer.actionSize
                    implicitHeight: implicitWidth
                    radius: width * 0.5
                    color: voiceButton.listening ? EaStyle.Colors.themeAccent : voiceButton.pressed ? EaStyle.Colors.sideBarButtonBackgroundPressed : voiceButton.visualFocus ? EaStyle.Colors.themeRowHovered : composer.actionBackground
                }
                contentItem: Item {
                    EaElements.Label {
                        anchors.fill: parent
                        visible: !voiceButton.starting
                        opacity: voiceButton.recognising ? 0.4 : 1
                        readonly property var resolvedIcon: EaStyle.Fonts.icon(voiceButton.fontIcon)
                        font.family: resolvedIcon.family
                        font.styleName: resolvedIcon.style
                        text: resolvedIcon.text
                        font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                        color: voiceButton.listening ? EaStyle.Colors.textOnFill : voiceButton.foregroundColor()
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        Accessible.ignored: true
                    }
                    ControlsImpl.IconImage {
                        id: voiceSpinner
                        objectName: "assistant.voiceSpinner"
                        anchors.centerIn: parent
                        width: EaStyle.Sizes.mediumIconPixelSize
                        height: width
                        visible: voiceButton.starting
                        source: "../../resources/logo/AssistantSpinner.svg"
                        sourceSize: Qt.size(width, height)
                        color: EaStyle.Colors.themeAccent
                        fillMode: Image.PreserveAspectFit
                        Accessible.ignored: true
                    }
                    AssistantSpin {
                        target: voiceSpinner
                        running: voiceSpinner.visible && EaStyle.Times.translationChange > 0
                    }
                }
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.tab: stopButton.visible ? stopButton : sendButton
                KeyNavigation.backtab: nextUserButton
                objectName: "assistant.voice"
                fontIcon: "ed:voice-input"
                // The state is never shown in words (the owner, 2026-11-28): only the accessible description names it.
                text: voiceButton.listening ? qsTr("Stop and insert the text") : voiceButton.starting ? qsTr("Starting the microphone. Press to cancel") : qsTr("Voice input")
                // Always shown: without the voice input component it opens the note on adding it, as the assistant's
                // button does (ADR-0107 §8).
                ToolTip.text: VoiceInput.available ? text : VoiceInput.unavailableReason
                Accessible.name: text
                Accessible.description: !VoiceInput.available ? VoiceInput.unavailableReason : composer.voiceListening ? qsTr("Listening") : composer.voiceRecognising ? qsTr("Recognising speech") : ""
                onClicked: VoiceInput.available ? VoiceInput.toggle(composer) : voiceMissingDialog.open()
            }
            EaElements.ToolButton {
                id: stopButton
                Layout.minimumWidth: composer.actionSize
                Layout.maximumWidth: composer.actionSize
                Layout.minimumHeight: composer.actionSize
                Layout.maximumHeight: composer.actionSize
                implicitWidth: composer.actionSize
                implicitHeight: composer.actionSize
                background: Rectangle {
                    border.width: 0
                    implicitWidth: composer.actionSize
                    implicitHeight: implicitWidth
                    width: AppSizes.assistantIndicatorExtent
                    height: width
                    anchors.centerIn: parent
                    radius: width * 0.5
                    color: !stopButton.enabled ? composer.actionBackground : stopButton.hovered || stopButton.down || stopButton.visualFocus ? EaStyle.Colors.themeAccent : (EaStyle.Colors.isDarkPalette ? "white" : "black")
                }
                contentItem: EaElements.Label {
                    readonly property var resolvedIcon: EaStyle.Fonts.icon(stopButton.fontIcon)
                    font.family: resolvedIcon.family
                    font.styleName: resolvedIcon.style
                    text: resolvedIcon.text
                    font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                    color: stopButton.enabled ? EaStyle.Colors.textOnFill : stopButton.foregroundColor()
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.tab: sendButton.visible ? sendButton : composer.toggleControl
                KeyNavigation.backtab: voiceButton.visible ? voiceButton : nextUserButton
                objectName: "assistant.stop"
                fontIcon: "ed:stop-assistant-work"
                text: qsTr("Stop")
                ToolTip.text: text
                visible: composer.assistant.canCancel
                enabled: visible
                Accessible.name: text
                onClicked: composer.assistant.cancel()
            }
            EaElements.ToolButton {
                id: sendButton
                Layout.minimumWidth: composer.actionSize
                Layout.maximumWidth: composer.actionSize
                Layout.minimumHeight: composer.actionSize
                Layout.maximumHeight: composer.actionSize
                implicitWidth: composer.actionSize
                implicitHeight: composer.actionSize
                background: Rectangle {
                    border.width: 0
                    implicitWidth: composer.actionSize
                    implicitHeight: implicitWidth
                    radius: width * 0.5
                    color: !sendButton.enabled ? composer.actionBackground : sendButton.hovered || sendButton.down || sendButton.visualFocus ? EaStyle.Colors.themeAccent : (EaStyle.Colors.isDarkPalette ? "white" : "black")
                }
                contentItem: EaElements.Label {
                    readonly property var resolvedIcon: EaStyle.Fonts.icon(sendButton.fontIcon)
                    font.family: resolvedIcon.family
                    font.styleName: resolvedIcon.style
                    text: resolvedIcon.text
                    font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                    color: sendButton.enabled ? EaStyle.Colors.textOnFill : sendButton.foregroundColor()
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.tab: composer.toggleControl
                KeyNavigation.backtab: stopButton.visible ? stopButton : voiceButton.visible ? voiceButton : nextUserButton
                objectName: "assistant.send"
                fontIcon: "fa-solid:arrow-up"
                text: qsTr("Send")
                ToolTip.text: text
                highlighted: true
                visible: composer.localWorkReport || !composer.assistant.canCancel || (composer.canSteer && composer.hasDraft)
                enabled: composer.localWorkReport ? !editor.inputMethodComposing && editor.preeditText.length === 0 : composer.assistant.connected && !composer.questionOpen && (!composer.assistant.canCancel || composer.canSteer) && composer.hasDraft
                Accessible.name: text
                onClicked: composer.submit()
            }
        }
    }
}
