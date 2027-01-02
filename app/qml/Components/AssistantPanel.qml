// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl as ControlsImpl
import QtQuick.Layouts
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents
import edi.app

Popup {
    id: panel
    objectName: "assistant.popup"
    required property AssistantViewModel assistant
    readonly property var usageData: ApplicationInfo.assistantUsageData(panel)
    readonly property var usageWindow: ApplicationInfo.assistantUsageWindow(panel)
    readonly property real remainingPercent: usageWindow ? Math.max(0, Math.min(100, 100 - usageWindow.usedPercent)) : -1
    readonly property var accountData: panel.assistant.account
    readonly property string accountPlan: ApplicationInfo.assistantAccountPlan(panel)
    function usageResetLabel(value, now) {
        return ApplicationInfo.assistantUsageResetLabel(value, now);
    }
    function usageCaption() {
        return ApplicationInfo.assistantUsageCaption(panel);
    }
    function allowanceColor(remaining) {
        return ApplicationInfo.assistantAllowanceColor(remaining, EaStyle.Colors);
    }
    function allowanceWindow(minutes) {
        return ApplicationInfo.assistantAllowanceWindow(panel, minutes);
    }
    readonly property string accountPlanLabel: ApplicationInfo.assistantAccountPlanLabel(panel)
    // One short line, only when the account does not use the provider's own sign-in.
    function credentialLine() {
        const kind = panel.accountData.credentialKind || "";
        const source = panel.accountData.credentialSource || "";
        if (kind === "cloudProvider")
            return qsTr("Using %1; usage is billed there").arg(source);
        if (kind === "token")
            return qsTr("Using your own token");
        if (kind === "apiKey" || kind.length > 0)
            return /^[A-Z][A-Z0-9_]*$/.test(source) ? qsTr("Using your %1").arg(source) : qsTr("Using your own API key");
        return "";
    }
    readonly property color actionBackground: EaStyle.Colors.sideBarButtonBackgroundHovered
    property var noticeState: null
    property var noticeProjection: ({})
    function captureNotice() {
        ApplicationInfo.panelCaptureNotice();
    }
    readonly property bool noticeAnchorPresent: ApplicationInfo.panelNoticeAnchorPresent()
    onAssistantChanged: ApplicationInfo.panelNoticeOwnerChanged(0)
    Component.onCompleted: ApplicationInfo.panelCompleted()
    component EdiNotice: Item {
        id: notice
        required property string noticeText
        objectName: noticeText.length > 0 ? "assistant.currentNotice" : ""
        visible: noticeText.length > 0
        implicitHeight: visible ? noticeContent.implicitHeight + AppSizes.unit * 0.5 : 0
        height: implicitHeight
        Column {
            id: noticeContent
            y: AppSizes.unit * 0.5
            width: parent.width
            spacing: AppSizes.unit * 0.25
            TextEdit {
                width: parent.width
                text: notice.noticeText
                textFormat: TextEdit.PlainText
                readOnly: true
                selectByMouse: true
                persistentSelection: true
                wrapMode: TextEdit.Wrap
                color: EaStyle.Colors.themeForeground
                selectionColor: EaStyle.Colors.themeAccent
                selectedTextColor: EaStyle.Colors.themeBackground
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Edi notice: %1").arg(text)
            }
        }
    }
    property var consentSend: null
    function retireConsentSend() {
        ApplicationInfo.panelRetireConsentSend();
    }
    function ownsConsentSend(intent) {
        return ApplicationInfo.panelOwnsConsentSend(intent);
    }
    function resumeConsentSend() {
        ApplicationInfo.panelResumeConsentSend();
    }
    function scheduleConsentSend() {
        ApplicationInfo.panelScheduleConsentSend();
    }
    Connections {
        target: panel.assistant
        function onConversationRetired() {
            ApplicationInfo.panelNoticeOwnerChanged(1);
        }
        function onConnectedChanged() {
            panel.scheduleConsentSend();
        }
        function onAccountChanged() {
            ApplicationInfo.panelNoticeOwnerChanged(2);
        }
        function onSelectedModelChanged() {
            panel.retireConsentSend();
        }
        function onSelectedEffortChanged() {
            panel.retireConsentSend();
        }
        function onStateChanged() {
            panel.scheduleConsentSend();
        }
        function onCanCancelChanged() {
            panel.scheduleConsentSend();
        }
        function onDraftAdmissionReadyChanged() {
            panel.scheduleConsentSend();
        }
        function onLastErrorChanged() {
            panel.captureNotice();
        }
    }
    // A changed context matters only to a send waiting for consent: without one nothing listens, and the context is
    // not serialised at every change (AssistantViewModel::State::sync).
    Connections {
        target: panel.consentSend ? panel.assistant : null
        function onContextPreviewChanged() {
            ApplicationInfo.panelConsentContextChanged();
        }
    }
    Connections {
        target: Session
        function onProjectChanged() {
            panel.retireConsentSend();
        }
    }
    Connections {
        target: composer
        function onTextRevisionChanged() {
            panel.retireConsentSend();
        }
        function onDraftOwnerRevisionChanged() {
            panel.retireConsentSend();
        }
    }
    Connections {
        target: panel.assistant.selectedFiles
        function onCountChanged() {
            panel.retireConsentSend();
        }
        function onDataChanged() {
            panel.retireConsentSend();
        }
    }
    Connections {
        target: panel.assistant
        function onSessionProjectRequested(threadId, location, intent) {
            ApplicationInfo.restoreSessionProject(threadId, location, intent);
        }
        function onSessionConsentRequested(threadId) {
            ApplicationInfo.panelSessionConsentRequested();
        }
    }
    Component.onDestruction: retireConsentSend()
    // A user navigation link always refers to the current project's normal
    // Report page. Other links retain their completed-row/file ownership checks.
    function openReportLink(sourceRowId, link) {
        return ApplicationInfo.panelOpenReportLink(sourceRowId, link);
    }
    required property Item toggleControl
    readonly property Item firstFocusItem: connectionButton
    property AssistantQuestion questionCard: null
    readonly property bool tutorialAllowsEmptyArea: true
    property bool shown: Preferences.assistantShown
    property bool userTypes: false  // in a text field outside the chat, which then keeps the keyboard
    onShownChanged: ApplicationInfo.panelShownChanged()
    // Out of the way while a tutorial's step or a link needs the side it covers.
    visible: ApplicationInfo.assistantAvailable && shown && !AppState.assistantAway
    x: 0
    y: 0
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    padding: 0
    margins: 0
    modal: false
    dim: false
    focus: true
    popupType: Popup.Item
    closePolicy: Popup.NoAutoClose
    // Clip the moving sheet at the fixed sidebar viewport, including intermediate frames.
    clip: true
    background: null
    readonly property int slideTime: AppState.contextChanges ? 0 : EaStyle.Times.translationChange
    Binding {
        target: AppState
        property: "sheetMoving"
        value: panel.visible && !panel.opened
    }
    Connections {
        target: AppState
        function onContextChanged() {
            PopupRetirement.finish(panel);
            assistantSheet.x = 0;
        }
    }
    enter: Transition {
        NumberAnimation {
            target: assistantSheet
            property: "x"
            from: Preferences.sideBarOnLeft ? -panel.width : panel.width
            to: 0
            duration: panel.slideTime
            easing.type: Easing.OutCirc
        }
    }
    exit: Transition {
        NumberAnimation {
            target: assistantSheet
            property: "x"
            to: Preferences.sideBarOnLeft ? -panel.width : panel.width
            duration: panel.slideTime
            easing.type: Easing.InCirc
        }
    }
    function focusComposer() {
        ApplicationInfo.panelFocusComposer();
    }

    contentItem: Item {
        objectName: "assistant.panel"
        clip: true
        Item {
            objectName: "tutorial.dialogOwner"
            visible: false
            readonly property QtObject owner: panel
        }
        // The complete fixed strip remains covered until Popup's actual exit finishes.
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            preventStealing: true
            onWheel: wheel => wheel.accepted = true
        }
        Item {
            id: assistantSheet
            width: parent.width
            height: parent.height
            enabled: panel.shown
            Rectangle {
                id: assistantChatBackground
                anchors.fill: parent
                color: EaStyle.Colors.appBarBackground
            }
            Rectangle {
                z: 3
                width: EaStyle.Sizes.borderThickness
                height: parent.height
                x: Preferences.sideBarOnLeft ? parent.width - width : 0
                color: EaStyle.Colors.appBorder
            }
            Item {
                id: header
                objectName: "assistant.header"
                readonly property bool tutorialKeepClear: true
                width: parent.width
                height: EaStyle.Sizes.tabBarHeight
                Rectangle {
                    anchors.fill: parent
                    color: EaStyle.Colors.contentBackground
                }
                // The app bar's robot before the title, sized and spaced like a sidebar tab's icon (the owner,
                // 2026-12-20).
                Row {
                    id: panelTitle
                    anchors.left: parent.left
                    anchors.leftMargin: EaStyle.Sizes.fontPixelSize * 0.5
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(0, parent.width - headerActions.implicitWidth - AppSizes.unit * 2)
                    spacing: EaStyle.Sizes.fontPixelSize * 0.5
                    EaElements.Label {
                        id: panelTitleIcon
                        objectName: "assistant.titleIcon"
                        anchors.verticalCenter: parent.verticalCenter
                        readonly property var resolvedIcon: EaStyle.Fonts.icon("ed:assistant")
                        font.family: resolvedIcon.family
                        font.styleName: resolvedIcon.style
                        font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                        text: resolvedIcon.text
                        color: EaStyle.Colors.themeForegroundHovered
                        Accessible.ignored: true
                    }
                    EaElements.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(0, panelTitle.width - panelTitleIcon.width - panelTitle.spacing)
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: qsTr("AI assistant")
                        font.bold: true
                        color: EaStyle.Colors.themeForegroundHovered
                    }
                }
                RowLayout {
                    id: headerActions
                    anchors.right: parent.right
                    anchors.rightMargin: EaStyle.Sizes.fontPixelSize * 0.5
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: AppSizes.unit * 0.5
                    EaElements.Button {
                        id: sessionsButton
                        objectName: "assistant.sessions"
                        fontIcon: "ed:outdated-fit-result"
                        visible: panel.assistant.connected
                        text: qsTr("Sessions")
                        leftPadding: AppSizes.unit * 0.75
                        rightPadding: leftPadding
                        enabled: !panel.assistant.canCancel && !panel.assistant.sessionsLoading
                        contentItem: RowLayout {
                            spacing: AppSizes.unit * 0.4
                            EaElements.Label {
                                readonly property var resolvedIcon: EaStyle.Fonts.icon(sessionsButton.fontIcon)
                                font.family: resolvedIcon.family
                                font.styleName: resolvedIcon.style
                                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                                text: resolvedIcon.text
                                color: sessionsButton.foregroundColor()
                                Accessible.ignored: true
                            }
                            EaElements.Label {
                                text: sessionsButton.text
                                color: sessionsButton.foregroundColor()
                            }
                        }
                        background: Rectangle {
                            border.width: 0
                            implicitHeight: EaStyle.Sizes.toolButtonHeight * 0.75
                            radius: height * 0.5
                            color: sessionsButton.visualFocus ? EaStyle.Colors.themeRowHovered : panel.actionBackground
                        }
                        ToolTip.text: qsTr("Browse this application's saved assistant sessions")
                        Accessible.name: text
                        onClicked: ApplicationInfo.openSessionBrowser(panel, sessionsDialog)
                    }
                    EaElements.Button {
                        id: clearButton
                        objectName: "assistant.clear"
                        fontIcon: "ed:add-an-item"
                        visible: panel.assistant.connected
                        text: qsTr("New session")
                        leftPadding: AppSizes.unit * 0.75
                        rightPadding: leftPadding
                        implicitHeight: usageButton.implicitHeight
                        contentItem: RowLayout {
                            spacing: AppSizes.unit * 0.4
                            EaElements.Label {
                                readonly property var resolvedIcon: EaStyle.Fonts.icon(clearButton.fontIcon)
                                font.family: resolvedIcon.family
                                font.styleName: resolvedIcon.style
                                text: resolvedIcon.text
                                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                                color: clearButton.foregroundColor()
                                Accessible.ignored: true
                            }
                            EaElements.Label {
                                text: clearButton.text
                                color: clearButton.foregroundColor()
                            }
                        }
                        background: Rectangle {
                            border.width: 0
                            implicitHeight: EaStyle.Sizes.toolButtonHeight * 0.75
                            radius: height * 0.5
                            color: clearButton.visualFocus ? EaStyle.Colors.themeRowHovered : panel.actionBackground
                        }
                        ToolTip.text: qsTr("Start a new session. Keep the previous session, project and sign-in.")
                        Accessible.name: clearButton.text
                        KeyNavigation.priority: KeyNavigation.BeforeItem
                        KeyNavigation.backtab: panel.toggleControl
                        KeyNavigation.tab: usageButton
                        onClicked: panel.assistant.clearHistory()
                    }
                    EaElements.Button {
                        id: usageButton
                        // A connection that reports no usage at all (Copilot over ACP, an API key) shows no Usage pill.
                        visible: panel.assistant.connected && (!!panel.usageWindow || panel.usageData.state !== "unsupported")
                        objectName: "assistant.usage"
                        fontIcon: "ed:performance"
                        text: panel.usageWindow ? qsTr("%1% used").arg(panel.usageWindow.usedPercent) : panel.usageData.caption || qsTr("Usage")
                        font.bold: false
                        leftPadding: AppSizes.unit * 0.75
                        rightPadding: AppSizes.unit * 0.75
                        background: Rectangle {
                            border.width: 0
                            implicitHeight: EaStyle.Sizes.toolButtonHeight * 0.75
                            radius: height * 0.5
                            color: usageButton.visualFocus ? EaStyle.Colors.themeRowHovered : panel.actionBackground
                        }
                        contentItem: RowLayout {
                            spacing: AppSizes.unit * 0.4
                            EaElements.Label {
                                readonly property var resolvedIcon: EaStyle.Fonts.icon(usageButton.fontIcon)
                                font.family: resolvedIcon.family
                                font.styleName: resolvedIcon.style
                                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                                text: resolvedIcon.text
                                color: usageLabel.color
                                Accessible.ignored: true
                            }
                            EaElements.Label {
                                id: usageLabel
                                text: usageButton.text
                                font: usageButton.font
                                color: !usageButton.enabled ? EaStyle.Colors.themeForegroundDisabled : usageButton.hovered || usageButton.down || usageButton.visualFocus ? EaStyle.Colors.themeAccent : panel.allowanceColor(panel.remainingPercent)
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                        ToolTip.text: panel.usageCaption()
                        Accessible.name: ToolTip.text
                        KeyNavigation.priority: KeyNavigation.BeforeItem
                        KeyNavigation.backtab: clearButton
                        KeyNavigation.tab: connectionButton
                        onClicked: usageDialog.open()
                    }
                    EaElements.Button {
                        id: connectionButton
                        objectName: "assistant.connection"
                        fontIcon: accountView ? "ed:account" : pendingConnection ? "ed:close" : "ed:connect-assistant"
                        readonly property bool pendingConnection: panel.assistant.state === "connecting"
                        readonly property bool accountView: !pendingConnection && panel.assistant.connected
                        // Not connected: Connect opens the account table, to pick an account or add one (Add account
                        // leads to the provider choice).
                        readonly property bool chooseAccount: !pendingConnection && !panel.assistant.connected
                        text: pendingConnection ? qsTr("Cancel connection") : accountView ? qsTr("%1 account").arg(panel.assistant.activeProvider.name) : qsTr("Connect")
                        enabled: !pendingConnection || panel.assistant.canCancel
                        leftPadding: AppSizes.unit * 0.75
                        rightPadding: leftPadding
                        // Signed in, it is a pill like Sessions and Usage that names the provider; otherwise the filled
                        // Connect button.
                        readonly property color labelColor: accountView ? foregroundColor() : !enabled ? EaStyle.Colors.themeForegroundDisabled : EaStyle.Colors.textOnAccent
                        // The filled Connect button takes the theme's accent, as edi's primary actions do; the dark
                        // theme's accent is too light under white text, so it keeps the light one there.
                        readonly property color fillColor: EaStyle.Colors.isDarkPalette ? "#00a3e3" : EaStyle.Colors.themeAccent
                        contentItem: RowLayout {
                            id: connectionText
                            spacing: AppSizes.unit * 0.4
                            EaElements.Label {
                                readonly property var resolvedIcon: EaStyle.Fonts.icon(connectionButton.fontIcon)
                                font.family: resolvedIcon.family
                                font.styleName: resolvedIcon.style
                                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                                text: resolvedIcon.text
                                color: connectionButton.labelColor
                                Accessible.ignored: true
                            }
                            EaElements.Label {
                                text: connectionButton.accountView ? panel.assistant.activeProvider.name : connectionButton.text
                                font: connectionButton.font
                                color: connectionButton.labelColor
                            }
                        }
                        Layout.preferredWidth: implicitWidth
                        Layout.maximumWidth: Math.max(0, header.width - AppSizes.unit)
                        Layout.preferredHeight: EaStyle.Sizes.toolButtonHeight
                        Layout.minimumHeight: EaStyle.Sizes.toolButtonHeight
                        Layout.maximumHeight: EaStyle.Sizes.toolButtonHeight
                        background: Item {
                            implicitWidth: EaStyle.Sizes.toolButtonHeight
                            implicitHeight: implicitWidth
                            Rectangle {
                                border.width: 0
                                objectName: "assistant.avatarCircle"
                                anchors.centerIn: parent
                                width: parent.width
                                height: EaStyle.Sizes.toolButtonHeight * 0.75
                                radius: height * 0.5
                                color: connectionButton.accountView ? (connectionButton.visualFocus ? EaStyle.Colors.themeRowHovered : panel.actionBackground) : !connectionButton.enabled ? panel.actionBackground : connectionButton.hovered || connectionButton.down || connectionButton.visualFocus ? Qt.darker(connectionButton.fillColor, 1.15) : connectionButton.fillColor
                            }
                        }
                        ToolTip.text: connectionButton.accountView ? qsTr("Account") : text
                        Accessible.name: ToolTip.text
                        KeyNavigation.priority: KeyNavigation.BeforeItem
                        KeyNavigation.backtab: connectionButton.accountView ? usageButton : panel.toggleControl
                        KeyNavigation.tab: connectionButton.accountView ? panel.questionCard?.firstFocusItem ?? composer.firstFocusItem : panel.toggleControl
                        onClicked: ApplicationInfo.panelConnectionActivated()
                    }
                }
                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: EaStyle.Sizes.borderThickness
                    color: EaStyle.Colors.appBorder
                }
            }
            ColumnLayout {
                id: chatBody
                readonly property bool tutorialKeepClear: true
                visible: panel.assistant.conversationAvailable
                enabled: visible
                z: 1
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: header.bottom
                anchors.bottom: parent.bottom
                anchors.margins: AppSizes.unit
                spacing: AppSizes.unit * 0.855
                EaElements.Label {
                    objectName: "assistant.workAccount"
                    visible: panel.assistant.workAccountHost.length > 0
                    Layout.fillWidth: true
                    text: visible ? qsTr("Work account · %1").arg(panel.assistant.workAccountHost) : ""
                    textFormat: Text.PlainText
                    font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.85
                    elide: Text.ElideRight
                }
                EdiNotice {
                    id: workAccountNotice
                    objectName: "assistant.workAccountNotice"
                    Layout.fillWidth: true
                    noticeText: ""
                    readonly property AssistantViewModel noticeOwner: panel.assistant
                    readonly property bool canPresent: panel.shown && panel.visible && chatBody.visible && noticeOwner.workAccountHost.length > 0
                    function showPending() {
                        if (!canPresent || !noticeOwner.workAccountNotice.length)
                            return;
                        noticeText = noticeOwner.workAccountNotice;
                        noticeOwner.markWorkAccountNoticeShown();
                    }
                    onCanPresentChanged: {
                        if (canPresent)
                            showPending();
                        else
                            noticeText = "";
                    }
                    onNoticeOwnerChanged: {
                        noticeText = "";
                        showPending();
                    }
                    Connections {
                        target: workAccountNotice.noticeOwner
                        function onWorkAccountNoticeChanged() {
                            workAccountNotice.showPending();
                        }
                    }
                    Component.onCompleted: showPending()
                }
                ListView {
                    id: conversation
                    objectName: "assistant.messages"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: AppSizes.unit * 0.5
                    model: panel.assistant.messages
                    reuseItems: true
                    footer: Column {
                        width: conversation.width
                        spacing: chatBody.spacing
                        onPositioningComplete: conversation.followOutput()
                        AssistantPlan {
                            width: parent.width
                            assistant: panel.assistant
                        }
                        AssistantQuestion {
                            width: parent.width
                            assistant: panel.assistant
                            userTypes: panel.userTypes
                            previousItem: connectionButton
                            nextItem: composer.firstFocusItem
                            Component.onCompleted: panel.questionCard = this
                        }
                        AssistantTrial {
                            width: parent.width
                            assistant: panel.assistant
                        }
                        Item {
                            width: parent.width
                            visible: workingCue.working && workingCue.presented
                            height: visible ? workingCue.height + chatBody.spacing : 0
                            AssistantWorking {
                                id: workingCue
                                objectName: "assistant.working"
                                y: chatBody.spacing
                                width: parent.width
                                height: Math.max(implicitHeight, iconExtent)
                                assistant: panel.assistant
                                presented: panel.shown && panel.visible
                            }
                        }
                    }
                    header: EdiNotice {
                        width: conversation.width
                        noticeText: panel.noticeState && panel.noticeState.owner === panel.assistant && !panel.noticeAnchorPresent ? panel.noticeState.text : ""
                    }
                    delegate: Column {
                        id: messageDelegate
                        required property var model
                        required property int index
                        readonly property string rowId: model.id
                        readonly property string kind: model.kind
                        readonly property string text: model.text
                        readonly property var payload: model.payload
                        readonly property string status: model.status
                        width: conversation.width
                        spacing: chatBody.spacing
                        onPositioningComplete: conversation.followOutput()
                        ListView.onPooled: ApplicationInfo.assistantMessageReset(messageItem)
                        ListView.onReused: ApplicationInfo.assistantMessageReset(messageItem)
                        AssistantSteps {
                            visible: messageDelegate.kind === "steps"
                            width: parent.width
                            payload: messageDelegate.payload
                            onToggled: (group, shown) => {
                                ApplicationInfo.conversationDetailsChanging();
                                panel.assistant.showSteps(group, shown);
                            }
                        }
                        AssistantMessage {
                            id: messageItem
                            visible: messageDelegate.kind !== "steps"
                            assistant: panel.assistant
                            chatBackgroundColor: assistantChatBackground.color
                            width: parent.width
                            kind: messageDelegate.kind
                            text: messageDelegate.text
                            payload: messageDelegate.payload
                            status: messageDelegate.status
                            rowId: messageDelegate.rowId
                            stepNumber: messageDelegate.model.number
                            onReportRequested: (sourceRowId, link) => panel.openReportLink(sourceRowId, link)
                            onDetailsChanging: ApplicationInfo.conversationDetailsChanging()
                            highlighted: kind === "user" && rowId === conversation.jumpedUserId
                        }
                        AssistantFitReport {
                            width: parent.width
                            assistant: panel.assistant
                            chatBackgroundColor: assistantChatBackground.color
                            payload: messageDelegate.payload
                            opened: messageItem.detailsOpen
                            onReportRequested: link => panel.openReportLink(messageDelegate.rowId, link)
                        }
                        EdiNotice {
                            width: parent.width
                            noticeText: panel.noticeState && panel.noticeState.owner === panel.assistant && panel.noticeAnchorPresent && panel.noticeState.anchor === messageDelegate.rowId ? panel.noticeState.text : ""
                        }
                    }
                    property bool followsTail: true
                    property string jumpedUserId: ""
                    readonly property int previousUserIndex: userTarget(-1)
                    readonly property int nextUserIndex: userTarget(1)
                    function userTarget(direction) {
                        return ApplicationInfo.conversationUserTarget(direction);
                    }
                    function jumpToUser(direction) {
                        ApplicationInfo.conversationJumpToUser(direction);
                    }
                    property string lastUserId: ""
                    function observeUserAdmission() {
                        ApplicationInfo.conversationObserveAdmission();
                    }
                    function revealCurrentNotice() {
                        ApplicationInfo.conversationRevealNotice();
                    }
                    function positionAtTail() {
                        ApplicationInfo.conversationPositionAtTail();
                    }
                    function followOutput() {
                        ApplicationInfo.conversationFollowOutput();
                    }
                    onCountChanged: ApplicationInfo.conversationUpdated(false)
                    onContentHeightChanged: followOutput()
                    onHeightChanged: followOutput()
                    onContentYChanged: ApplicationInfo.conversationContentYChanged()
                    onMovementStarted: ApplicationInfo.conversationMovementChanged(true)
                    onMovementEnded: ApplicationInfo.conversationMovementChanged(false)
                    Component.onCompleted: ApplicationInfo.conversationUpdated(false)
                    Connections {
                        target: panel.assistant.messages
                        function onDataChanged() {
                            ApplicationInfo.conversationUpdated(true);
                        }
                    }
                    ScrollBar.vertical: EaElements.ScrollBar {
                        id: historyScrollBar
                        parent: assistantSheet
                        x: assistantSheet.width - width
                        y: chatBody.y + conversation.y
                        height: conversation.height
                        policy: ScrollBar.AsNeeded
                        interactive: false
                        onPressedChanged: ApplicationInfo.conversationScrollChanged(false)
                        onPositionChanged: ApplicationInfo.conversationScrollChanged(true)
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.leftMargin: -AppSizes.unit
                    Layout.rightMargin: -AppSizes.unit
                    implicitHeight: EaStyle.Sizes.borderThickness
                    color: EaStyle.Colors.appBorder
                }
                AssistantComposer {
                    id: composer
                    Layout.fillWidth: true
                    assistant: panel.assistant
                    userTypes: panel.userTypes
                    toggleControl: panel.toggleControl
                    popupBoundary: panel.contentItem
                    previousFocusItem: panel.questionCard?.lastFocusItem ? panel.questionCard.lastFocusItem : composer.actionsControl.enabled ? composer.actionsControl : usageButton
                    hasPreviousUserMessage: conversation.previousUserIndex >= 0
                    hasNextUserMessage: conversation.nextUserIndex >= 0
                    onPreviousUserRequested: conversation.jumpToUser(-1)
                    onNextUserRequested: conversation.jumpToUser(1)
                    onSubmissionBlocked: ApplicationInfo.panelSubmissionBlocked()
                    onSubmissionRequested: draft => ApplicationInfo.panelSubmissionRequested(draft)
                    onContextApprovalRequested: draft => ApplicationInfo.panelContextApprovalRequested(draft)
                }
            }
            Rectangle {
                objectName: "assistant.signedOut"
                visible: !panel.assistant.conversationAvailable
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: header.bottom
                anchors.bottom: parent.bottom
                color: EaStyle.Colors.contentBackground
                Flickable {
                    id: signedOutNoticeViewport
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: AppSizes.unit
                    height: Math.min(contentHeight, Math.max(0, signInPrompt.y - AppSizes.unit * 2))
                    clip: true
                    contentWidth: width
                    contentHeight: signedOutControls.height
                    flickableDirection: Flickable.VerticalFlick
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: contentHeight > height
                    visible: signedOutNotice.noticeText.length > 0 || (panel.assistant.canCancel && panel.assistant.state !== "connecting") || signInSteps.visible || failureActions.visible
                    Column {
                        id: signedOutControls
                        width: parent.width
                        spacing: AppSizes.unit
                        EdiNotice {
                            id: signedOutNotice
                            width: parent.width
                            visible: noticeText.length > 0
                            noticeText: panel.noticeState && panel.noticeState.owner === panel.assistant ? panel.noticeState.text : ""
                        }
                        EaElements.Button {
                            id: authCancel
                            objectName: "assistant.authCancel"
                            fontIcon: panel.assistant.state === "connecting" ? "ed:close" : "ed:stop-assistant-work"
                            visible: panel.assistant.canCancel && panel.assistant.state !== "connecting"
                            anchors.horizontalCenter: parent.horizontalCenter
                            leftPadding: panel.assistant.state === "connecting" ? AppSizes.unit * 0.75 : 0
                            rightPadding: leftPadding
                            text: panel.assistant.state === "connecting" ? qsTr("Cancel connection") : qsTr("Stop")
                            background: Rectangle {
                                visible: panel.assistant.state === "connecting"
                                implicitHeight: panel.assistant.state === "connecting" ? EaStyle.Sizes.toolButtonHeight * 0.75 : 0
                                radius: height * 0.5
                                border.width: 0
                                color: !authCancel.enabled ? panel.actionBackground : authCancel.hovered || authCancel.down || authCancel.visualFocus ? EaStyle.Colors.themeAccent : (EaStyle.Colors.isDarkPalette ? "white" : "black")
                            }
                            contentItem: Row {
                                spacing: AppSizes.unit * 0.4
                                EaElements.Label {
                                    anchors.verticalCenter: parent.verticalCenter
                                    readonly property var resolvedIcon: EaStyle.Fonts.icon(authCancel.fontIcon)
                                    font.family: resolvedIcon.family
                                    font.styleName: resolvedIcon.style
                                    font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                                    text: resolvedIcon.text
                                    color: authCancelText.color
                                    Accessible.ignored: true
                                }
                                EaElements.Label {
                                    id: authCancelText
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: authCancel.text
                                    font: authCancel.font
                                    color: panel.assistant.state === "connecting" && authCancel.enabled ? EaStyle.Colors.textOnFill : authCancel.foregroundColor()
                                }
                            }
                            onClicked: panel.assistant.cancel()
                        }
                        // What the runtime's sign-in shows besides its page: the page's address when it may not have
                        // opened, a device code to type there, and its prompts (edi ADR-0108 §4, §5).
                        Column {
                            id: signInSteps
                            objectName: "assistant.signInSteps"
                            readonly property var details: panel.assistant.signInDetails
                            width: parent.width
                            spacing: AppSizes.unit * 0.5
                            visible: panel.assistant.state === "connecting" && (details.url.length > 0 || details.code.length > 0 || details.prompt.length > 0)
                            SignInButton {
                                objectName: "assistant.signInOpenPage"
                                visible: signInSteps.details.url.length > 0
                                fontIcon: "ed:external-link"
                                text: qsTr("Open sign-in page")
                                toolTipSelfExplanatory: true
                                ToolTip.text: qsTr("If the sign-in page did not open, open it here.")
                                onClicked: Qt.openUrlExternally(signInSteps.details.url)
                            }
                            Row {
                                visible: signInSteps.details.code.length > 0
                                spacing: AppSizes.unit * 0.5
                                EaElements.Label {
                                    objectName: "assistant.signInCode"
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr("Code: %1").arg(signInSteps.details.code)
                                    textFormat: Text.PlainText
                                    font.bold: true
                                }
                                SignInButton {
                                    objectName: "assistant.signInCopyCode"
                                    anchors.verticalCenter: parent.verticalCenter
                                    fontIcon: "ed:copy-to-clipboard"
                                    text: qsTr("Copy")
                                    onClicked: ApplicationInfo.copyText(signInSteps.details.code)
                                }
                            }
                            // Copilot asks whether to keep its token in a plain file; No is the default.
                            EaElements.Label {
                                objectName: "assistant.signInQuestion"
                                width: parent.width
                                visible: signInSteps.details.promptKind === "question"
                                text: signInSteps.details.prompt
                                textFormat: Text.PlainText
                                wrapMode: Text.WordWrap
                            }
                            Row {
                                visible: signInSteps.details.promptKind === "question"
                                spacing: AppSizes.unit * 0.5
                                SignInButton {
                                    objectName: "assistant.signInAnswerNo"
                                    fontIcon: "ed:close"
                                    text: qsTr("No")
                                    highlighted: true
                                    onClicked: panel.assistant.answerSignIn("no")
                                }
                                SignInButton {
                                    objectName: "assistant.signInAnswerYes"
                                    fontIcon: "ed:files-whose-fit-converged"
                                    text: qsTr("Yes")
                                    onClicked: panel.assistant.answerSignIn("yes")
                                }
                            }
                            // Claude asks for a code only when its page shows one; what is typed goes to the sign-in only.
                            Row {
                                visible: signInSteps.details.promptKind === "code"
                                width: parent.width
                                spacing: AppSizes.unit * 0.5
                                EaElements.TextField {
                                    id: signInCodeField
                                    objectName: "assistant.signInCodeField"
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: Math.max(0, parent.width - signInSubmit.width - parent.spacing)
                                    horizontalAlignment: TextInput.AlignLeft
                                    placeholderText: qsTr("Code (only if the page shows one)")
                                    onAccepted: signInSubmit.clicked()
                                }
                                SignInButton {
                                    id: signInSubmit
                                    objectName: "assistant.signInSubmitCode"
                                    anchors.verticalCenter: parent.verticalCenter
                                    fontIcon: "ed:sign-in"
                                    text: qsTr("Submit")
                                    enabled: signInCodeField.text.trim().length > 0
                                    onClicked: {
                                        const code = signInCodeField.text.trim();
                                        signInCodeField.clear();
                                        panel.assistant.answerSignIn(code);
                                    }
                                }
                            }
                        }
                        // After a failure: try again first; an account whose connection ended (another person signed
                        // in, for example) can still be signed out, as the Account dialog opens only while connected.
                        Row {
                            id: failureActions
                            visible: signedOutNotice.visible && !panel.assistant.connected && panel.assistant.state !== "connecting" && panel.assistant.accounts.some(entry => entry.active)
                            spacing: AppSizes.unit * 0.5
                            EaElements.Button {
                                objectName: "assistant.tryAgain"
                                padding: EaStyle.Sizes.fontPixelSize * 0.5
                                fontIcon: "ed:redo"
                                text: qsTr("Try again")
                                highlighted: true
                                Accessible.name: text
                                onClicked: {
                                    if (!panel.assistant.resumeConnection())
                                        ApplicationInfo.panelConnectionActivated();
                                }
                            }
                            EaElements.Button {
                                id: disconnectedSignOut
                                objectName: "assistant.signOutDisconnected"
                                readonly property var account: panel.assistant.accounts.find(entry => entry.active) ?? null
                                visible: account !== null
                                padding: EaStyle.Sizes.fontPixelSize * 0.5
                                fontIcon: "ed:sign-out"
                                // As the Account dialog's rows: a login shared with another tool is removed from edi.
                                text: account && (account.existingLogin || account.provider === "copilot") ? qsTr("Remove from edi") : qsTr("Sign out")
                                Accessible.name: text
                                onClicked: panel.assistant.signOutAccount(account.provider, account.id)
                            }
                        }
                    }
                    ScrollBar.vertical: ScrollBar {}
                }
                EmptyStateLabel {
                    id: signInPrompt
                    objectName: "assistant.signInPrompt"
                    // Centred on the whole panel, header included, so it sits on one line with the page's own empty
                    // state ("No project yet"), which is centred on the full page height.
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: -header.height / 2
                    width: Math.max(0, parent.width - AppSizes.unit * 2)
                    text: panel.assistant.state === "connecting" ? panel.assistant.connectionLabel : qsTr("No assistant connected")
                }
            }
            // One real file boundary covers transcript and composer, not ordinary text or the header.
            DropArea {
                id: chatFilesDrop
                anchors.fill: chatBody
                z: 2
                enabled: panel.visible && panel.shown && panel.assistant.connected && ApplicationInfo.assistantAvailable && !WebFiles.available
                onEntered: drag => ApplicationInfo.panelFilesEntered(drag)
                onDropped: drop => ApplicationInfo.panelFilesDropped(drop)
            }
        }
        AppDialog {
            id: usageDialog
            objectName: "assistant.usageDialog"
            title: qsTr("Usage")
            standardButtons: Dialog.Close
            property real resetClock: ApplicationInfo.assistantUsageNow()
            readonly property real viewportHeight: Math.max(0, parent.height - AppSizes.unit * 2)
            width: Math.min(AppSizes.unit * 30, Math.max(0, parent.width - AppSizes.unit * 2))
            height: Math.min(implicitHeight, viewportHeight)
            contentWidth: Math.max(0, width - leftPadding - rightPadding)
            contentHeight: Math.min(Math.max(usageContent.implicitHeight, usageStatus.implicitHeight), Math.max(0, viewportHeight - topPadding - bottomPadding - (implicitHeaderHeight > 0 ? implicitHeaderHeight + spacing : 0) - (implicitFooterHeight > 0 ? implicitFooterHeight + spacing : 0)))
            onAboutToShow: panel.assistant.refreshUsage()
            onOpened: ApplicationInfo.refreshAssistantUsageClock(usageDialog)
            Timer {
                interval: 60000
                repeat: true
                running: usageDialog.visible && panel.assistant.connected
                onTriggered: ApplicationInfo.refreshAssistantUsageClock(usageDialog)
            }
            ScrollView {
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                width: usageDialog.contentWidth
                height: usageDialog.contentHeight
                clip: true
                ScrollBar.vertical: EaElements.ScrollBar {
                    policy: ScrollBar.AsNeeded
                    interactive: false
                }
                Column {
                    id: usageContent
                    width: Math.max(0, usageDialog.contentWidth - AppSizes.unit)
                    spacing: AppSizes.unit * 1.5
                    EaElements.Label {
                        id: usageStatus
                        objectName: "assistant.usageUnavailable"
                        color: EaStyle.Colors.themeForegroundMinor
                        visible: panel.usageData.loading || panel.usageData.stale || panel.usageData.state !== "ready" || usageAllowances.count === 0
                        width: parent.width
                        text: panel.usageData.state === "ready" && usageAllowances.count === 0 ? qsTr("Session and weekly usage were not reported.") : panel.usageData.statusText || qsTr("Usage unavailable")
                        wrapMode: Text.WordWrap
                    }
                    Repeater {
                        id: usageAllowances
                        model: ApplicationInfo.assistantUsageAllowances(panel)
                        Column {
                            id: allowance
                            required property var modelData
                            readonly property var window: ApplicationInfo.assistantAllowanceWindow(panel, modelData.minutes)
                            objectName: "assistant.usage." + modelData.key
                            width: usageContent.width
                            spacing: AppSizes.unit * 0.35
                            RowLayout {
                                width: parent.width
                                EaElements.Label {
                                    text: allowance.modelData.title
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                }
                                EaElements.Label {
                                    objectName: allowance.objectName + ".percent"
                                    text: allowance.window ? qsTr("%1% used").arg(allowance.window.usedPercent) : qsTr("Unavailable")
                                }
                            }
                            Rectangle {
                                objectName: allowance.objectName + ".bar"
                                width: parent.width
                                height: AppSizes.unit * 0.5
                                radius: height * 0.5
                                color: EaStyle.Colors.themeBackground
                                border.width: EaStyle.Sizes.borderThickness
                                border.color: EaStyle.Colors.appBorder
                                Rectangle {
                                    objectName: allowance.objectName + ".fill"
                                    x: parent.border.width
                                    y: parent.border.width
                                    width: allowance.window ? Math.max(0, parent.width - parent.border.width * 2) * Math.max(0, Math.min(1, allowance.window.usedPercent / 100)) : 0
                                    height: Math.max(0, parent.height - parent.border.width * 2)
                                    radius: height * 0.5
                                    color: allowance.window && 100 - allowance.window.usedPercent < 5 ? EaStyle.Colors.red : allowance.window && 100 - allowance.window.usedPercent < 25 ? EaStyle.Colors.orange : EaStyle.Colors.themeAccent
                                }
                            }
                            EaElements.Label {
                                objectName: allowance.objectName + ".reset"
                                visible: allowance.window !== null
                                text: allowance.window ? panel.usageResetLabel(allowance.window.resetsAt, usageDialog.resetClock) : ""
                                color: EaStyle.Colors.themeForegroundMinor
                                textFormat: Text.PlainText
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                }
            }
        }
        AppDialog {
            id: reportPageUnavailable
            objectName: "assistant.reportPageUnavailable"
            title: qsTr("Report page unavailable")
            width: Math.min(AppSizes.unit * 28, Math.max(0, parent.width - AppSizes.unit * 2))
            standardButtons: Dialog.Close
            contentWidth: Math.max(0, width - leftPadding - rightPadding)
            contentHeight: reportPageUnavailableText.implicitHeight
            EaElements.Label {
                id: reportPageUnavailableText
                width: reportPageUnavailable.contentWidth
                text: qsTr("The current project's Report page is unavailable. Open a project with a structure and an experiment to use its report preview and export controls.")
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
            }
        }
        AppDialog {
            id: accountDialog
            objectName: "assistant.accountDialog"
            title: qsTr("Account")
            leftPadding: EaStyle.Sizes.fontPixelSize * 2
            rightPadding: leftPadding

            // The selected account's sentence under the Account table: whose login it uses and which company receives the
            // data, in the connect dialog's words.
            function accountDestination(entry) {
                if (!entry)
                    return "";
                const company = panel.assistant.activeProvider.company;
                if (entry.existingLogin)
                    return qsTr("Uses the ChatGPT login already on this computer, shared with the Codex tool. Messages and project data go to %1.").arg(company);
                if (entry.provider === "copilot")
                    return qsTr("Uses this GitHub account; its sign-in stays in your system keychain. Messages and project data go to %1.").arg(company);
                return qsTr("Uses this account, kept only in edi. Messages and project data go to %1.").arg(company);
            }
            // The selected row: the active account, when the table lists it.
            readonly property var selectedAccount: panel.assistant.accounts.find(entry => entry.active && entry.listed !== false) ?? null
            // Add account on the left; Close, then Connect (Disconnect for the connected account) ending at the
            // content's right edge, dismiss before the action as in every dialog (edi ADR-0108 §9).
            footer: Item {
                implicitHeight: closeAccounts.implicitHeight + EaStyle.Sizes.fontPixelSize + 2
                EaElements.Button {
                    id: addAccount
                    objectName: "assistant.addAccount"
                    x: EaStyle.Sizes.fontPixelSize * 1.5
                    y: 2
                    highlighted: true
                    padding: EaStyle.Sizes.fontPixelSize * 0.5
                    fontIcon: "ed:add-an-item"
                    text: qsTr("Add account")
                    Accessible.name: text
                    // A new account of the active provider, then the Connect dialog, where the provider can change.
                    onClicked: {
                        accountDialog.close();
                        connectionDialog.addMode = true;
                        panel.assistant.addAccount(panel.assistant.activeProvider.provider, "");
                        // In this handler, so the connect action reads the panel's controls from the panel's own scope.
                        ApplicationInfo.panelConnect();
                    }
                }
                // Connects the selected account within its remembered approval, else with this dialog's consent
                // (the sentence under the table says where the data goes); no second dialog. Disconnect ends the
                // connected account's connection without signing it out.
                EaElements.Button {
                    id: connectAccount
                    objectName: "assistant.connectAccount"
                    readonly property bool disconnects: panel.assistant.connected
                    x: parent.width - width - EaStyle.Sizes.fontPixelSize * 1.5
                    y: 2
                    highlighted: true
                    padding: EaStyle.Sizes.fontPixelSize * 0.5
                    fontIcon: disconnects ? "ed:disconnect-assistant" : "ed:connect-assistant"
                    text: disconnects ? qsTr("Disconnect") : qsTr("Connect")
                    enabled: panel.assistant.state !== "connecting" && (disconnects || (accountDialog.selectedAccount !== null && accountDialog.selectedAccount.installed))
                    Accessible.name: text
                    onClicked: {
                        if (disconnects) {
                            panel.assistant.disconnectAccount();
                            return;
                        }
                        accountDialog.close();
                        if (!panel.assistant.resumeConnection())
                            panel.assistant.acceptConnectionOffer(panel.assistant.contextConsentIdentity);
                    }
                }
                EaElements.Button {
                    id: closeAccounts
                    objectName: "assistant.closeAccounts"
                    x: connectAccount.x - width - EaStyle.Sizes.fontPixelSize
                    y: 2
                    highlighted: true
                    padding: EaStyle.Sizes.fontPixelSize * 0.5
                    fontIcon: "ed:close"
                    text: qsTr("Close")
                    Accessible.name: text
                    onClicked: accountDialog.close()
                }
            }
            readonly property real viewportHeight: Math.max(0, parent.height - AppSizes.unit * 2)
            // The Tutorials dialog's metrics: at least its width, as wide as the widest account row, at most about 80 %
            // of the window, read as the dialog opens (the dialog's size feeds the window's overlay).
            property real widthCap: AppSizes.messagesDialogContentWidth
            // As wide as the table, read as the dialog opens like the cap: bound, the table's width would feed back into
            // the dialog's own.
            property real tableWidth: AppSizes.messagesDialogContentWidth
            onAboutToShow: {
                accountDialog.widthCap = Math.max(AppSizes.messagesDialogContentWidth, (Overlay.overlay ? Overlay.overlay.width : 0) * 0.8);
                accountDialog.tableWidth = accountList.neededWidth;
            }
            // A row's caption can change while the dialog is open (its last use, a sign-in), and the width follows it.
            Connections {
                target: accountList
                // After the layout pass that changed it, so the write does not land inside the dialog's own width.
                function onNeededWidthChanged() {
                    Qt.callLater(() => accountDialog.tableWidth = accountList.neededWidth);
                }
            }
            height: Math.min(implicitHeight, viewportHeight)
            // As wide as the table, or as the footer's three buttons with their gaps if wider (the footer starts and ends at the
            // content's edges), no wider (the owner, 2026-12-21).
            contentWidth: Math.min(Math.max(accountDialog.tableWidth, addAccount.implicitWidth + closeAccounts.implicitWidth + connectAccount.implicitWidth + EaStyle.Sizes.fontPixelSize * 3), accountDialog.widthCap)
            contentHeight: Math.min(accountContent.implicitHeight, Math.max(0, viewportHeight - topPadding - bottomPadding - (implicitHeaderHeight > 0 ? implicitHeaderHeight + spacing : 0) - (implicitFooterHeight > 0 ? implicitFooterHeight + spacing : 0)))
            Connections {
                target: panel.assistant
                function onConnectedChanged() {
                    ApplicationInfo.assistantAccountConnectionChanged(panel, accountDialog);
                }
            }
            ScrollView {
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                width: accountDialog.contentWidth
                height: accountDialog.contentHeight
                clip: true
                Column {
                    id: accountContent
                    // Full width, so the panel's sign-out ends at the right edge of the footer's last button.
                    width: accountDialog.contentWidth
                    spacing: AppSizes.unit
                    EaElements.Label {
                        objectName: "assistant.managedSettingsNotice"
                        color: EaStyle.Colors.themeForegroundMinor
                        width: parent.width
                        visible: text.length > 0
                        text: panel.assistant.managedSettingsNotice
                        textFormat: Text.PlainText
                        wrapMode: Text.WordWrap
                    }
                    EaElements.Button {
                        objectName: "assistant.acknowledgeManagedSettings"
                        visible: panel.assistant.managedSettingsNotice.length > 0
                        padding: EaStyle.Sizes.fontPixelSize * 0.5
                        fontIcon: "ed:files-whose-fit-converged"
                        text: qsTr("I understand")
                        Accessible.name: text
                        onClicked: panel.assistant.acknowledgeManagedSettings()
                    }
                    AssistantAccountList {
                        id: accountList
                        objectName: "assistant.accountList"
                        width: parent.width
                        assistant: panel.assistant
                        activeEmail: panel.accountData.email || ""
                        activePlan: panel.accountPlanLabel
                        activeUsage: panel.usageWindow ? qsTr("%1% used").arg(panel.usageWindow.usedPercent) : ""
                        activeCredential: panel.credentialLine()
                        onSignOutRequested: (provider, id) => panel.assistant.signOutAccount(provider, id)
                    }
                    // Where the selected account's messages and project data go, as the connect dialog said it.
                    EaElements.Label {
                        objectName: "assistant.accountDestination"
                        width: parent.width
                        color: EaStyle.Colors.themeForegroundMinor
                        visible: text.length > 0
                        text: accountDialog.accountDestination(accountDialog.selectedAccount)
                        textFormat: Text.PlainText
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }
        AppDialog {
            id: sessionsDialog
            objectName: "assistant.sessionsDialog"
            parent: Overlay.overlay
            title: qsTr("Assistant sessions")
            width: Math.min(AppSizes.unit * 64, Math.max(0, parent.width - AppSizes.unit * 2))
            readonly property real viewportHeight: Math.max(0, parent.height - AppSizes.unit * 2)
            contentWidth: Math.max(0, width - leftPadding - rightPadding)
            contentHeight: Math.min(sessionsContent.implicitHeight, Math.max(0, viewportHeight - topPadding - bottomPadding - (implicitHeaderHeight > 0 ? implicitHeaderHeight + spacing : 0) - (implicitFooterHeight > 0 ? implicitFooterHeight + spacing : 0)))
            standardButtons: Dialog.Close
            Column {
                id: sessionsContent
                width: sessionsDialog.contentWidth
                spacing: AppSizes.unit * 0.5
                DataTable {
                    id: sessionsTable
                    objectName: "assistant.sessions.list"
                    // A click marks the row, as every dialog table's (edi ADR-0017 §11).
                    clickMarksRow: true
                    width: parent.width
                    maxRowCountShow: 8
                    onContentYChanged: ApplicationInfo.prefetchSessionBrowser(panel, sessionsDialog, sessionsTable)
                    onContentHeightChanged: ApplicationInfo.prefetchSessionBrowser(panel, sessionsDialog, sessionsTable)
                    onHeightChanged: ApplicationInfo.prefetchSessionBrowser(panel, sessionsDialog, sessionsTable)
                    sourceModel: panel.assistant.sessions
                    defaultInfoText: panel.assistant.sessionsLoading ? qsTr("Loading sessions…") : panel.assistant.sessionsError.length > 0 ? qsTr("Sessions could not be listed") : qsTr("No app-created sessions")
                    columns: [numberColumnWidth, -1, AppSizes.unit * 14, AppSizes.iconColumnWidth]
                    spreadColumns: [1]
                    // Widths from column types, not rows (ADR-0103 rule 4): the session's title, which
                    // the spread widens.
                    columnTypes: ["", "text"]
                    header: EaComponents.ListViewHeader {
                        EaComponents.ListViewLabel {}
                        EaComponents.ListViewLabel {
                            elide: Text.ElideRight
                            text: qsTr("Session")
                            horizontalAlignment: Text.AlignLeft
                        }
                        EaComponents.ListViewLabel {
                            elide: Text.ElideRight
                            text: qsTr("Last modified")
                            horizontalAlignment: Text.AlignLeft
                        }
                        EaComponents.ListViewLabel {}
                    }
                    delegate: TableRow {
                        id: sessionRow
                        required property var model
                        readonly property string threadId: model.id
                        required property string name
                        required property string modified
                        required property bool canArchive
                        MouseArea {
                            parent: sessionRow
                            height: sessionRow.height
                            width: Math.max(0, sessionRow.width - AppSizes.iconColumnWidth - sessionsTable.rowPadding - EaStyle.Sizes.tableColumnSpacing)
                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                            enabled: !panel.assistant.canCancel && !panel.assistant.sessionsLoading
                            onClicked: ApplicationInfo.activateSessionBrowserRow(panel, sessionRow)
                        }
                        EaComponents.ListViewLabel {
                            elide: Text.ElideRight
                            marksCurrentRow: true
                            text: sessionRow.index + 1
                            horizontalAlignment: Text.AlignHCenter
                        }
                        EaComponents.ListViewLabel {
                            elide: Text.ElideRight
                            text: sessionRow.name
                            horizontalAlignment: Text.AlignLeft
                            ToolTip.text: text
                        }
                        EaComponents.ListViewLabel {
                            elide: Text.ElideRight
                            text: sessionRow.modified
                            horizontalAlignment: Text.AlignLeft
                        }
                        EaComponents.ListViewButton {
                            id: archiveSessionButton
                            // No box in a table row, only the icon or text (the owner, 2026-12-08).
                            background: Item {}
                            objectName: "assistant.session.archive." + sessionRow.index
                            fontIcon: "ed:manage-an-archive"
                            horizontalAlignment: Text.AlignHCenter
                            enabled: sessionRow.canArchive && !panel.assistant.canCancel && !panel.assistant.sessionsLoading
                            ToolTip.text: qsTr("Archive session")
                            onClicked: panel.assistant.archiveSession(sessionRow.threadId)
                        }
                    }
                }
                EaElements.Label {
                    width: parent.width
                    text: panel.assistant.sessionsError
                    visible: text.length > 0
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: EaStyle.Colors.red
                }
            }
            Connections {
                target: panel.assistant
                function onSessionSelected(threadId) {
                    sessionsDialog.accept();
                }
            }
            footer: EaElements.DialogButtonBox {
                id: sessionButtons
                EaElements.Button {
                    fontIcon: "ed:redo"
                    text: qsTr("Refresh")
                    DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                    enabled: !panel.assistant.sessionsLoading && !panel.assistant.canCancel
                    onClicked: panel.assistant.refreshSessions()
                }
                readonly property real naturalButtonWidth: ApplicationInfo.sessionBrowserButtonsWidth(panel, sessionButtons)
                contentWidth: naturalButtonWidth
                contentItem: ListView {
                    implicitWidth: sessionButtons.naturalButtonWidth
                    model: sessionButtons.contentModel
                    spacing: sessionButtons.spacing
                    orientation: ListView.Horizontal
                    boundsBehavior: Flickable.StopAtBounds
                    snapMode: ListView.SnapToItem
                }
                standardButtons: Dialog.Close
                onRejected: sessionsDialog.reject()
            }
        }
        AssistantConnectionDialog {
            id: connectionDialog
            objectName: "assistant.contextApprovalDialog"
            assistant: panel.assistant
            onRejected: ApplicationInfo.panelConnectionRejected()
            onContextApproved: offer => ApplicationInfo.panelContextApproved(offer)
        }
        // A saved conversation of another account: switch to that account, connect, then open it (edi ADR-0108 §8).
        AppDialog {
            id: sessionAccountSwitch
            objectName: "assistant.sessionAccountSwitch"
            parent: Overlay.overlay
            property string threadId: ""
            property string provider: ""
            property string accountId: ""
            property string email: ""
            // Opened once the switched account is connected and its conversations are listed.
            property string pendingThread: ""
            readonly property string providerName: panel.assistant.providers.find(entry => entry.provider === sessionAccountSwitch.provider)?.name ?? ""
            title: qsTr("Switch account")
            contentWidth: AppSizes.fittedWidth([sessionAccountSwitchText])
            contentHeight: sessionAccountSwitchText.implicitHeight
            EaElements.Label {
                id: sessionAccountSwitchText
                width: sessionAccountSwitch.contentWidth
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: qsTr("This conversation belongs to %1 (%2).").arg(sessionAccountSwitch.email || qsTr("another account")).arg(sessionAccountSwitch.providerName)
            }
            // One role keeps the buttons in the order written, the switch last; an accept role would also take the focus.
            footer: EaElements.DialogButtonBox {
                EaElements.Button {
                    objectName: "assistant.sessionAccountSwitch.cancel"
                    fontIcon: "ed:close"
                    text: qsTr("Cancel")
                    DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                    onClicked: sessionAccountSwitch.reject()
                }
                EaElements.Button {
                    objectName: "assistant.sessionAccountSwitch.switch"
                    fontIcon: "ed:account"
                    text: qsTr("Switch account")
                    DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                    onClicked: {
                        const thread = sessionAccountSwitch.threadId;
                        const accountId = sessionAccountSwitch.accountId;
                        sessionAccountSwitch.close();
                        panel.assistant.switchAccount(sessionAccountSwitch.provider, accountId);
                        // A refused switch (a running turn) leaves the old account active and shows why.
                        if (!panel.assistant.accounts.some(entry => entry.active && entry.id === accountId))
                            return;
                        sessionAccountSwitch.pendingThread = thread;
                        ApplicationInfo.panelConnect();
                    }
                }
            }
            Connections {
                target: panel.assistant
                function onSessionAccountSwitchRequested(threadId, provider, accountId, email) {
                    sessionAccountSwitch.threadId = threadId;
                    sessionAccountSwitch.provider = provider;
                    sessionAccountSwitch.accountId = accountId;
                    sessionAccountSwitch.email = email;
                    sessionAccountSwitch.open();
                }
                function onConnectedChanged() {
                    if (panel.assistant.connected && sessionAccountSwitch.pendingThread.length > 0)
                        panel.assistant.refreshSessions();
                }
                function onSessionsLoadingChanged() {
                    if (panel.assistant.sessionsLoading || !panel.assistant.connected || sessionAccountSwitch.pendingThread.length === 0)
                        return;
                    const thread = sessionAccountSwitch.pendingThread;
                    sessionAccountSwitch.pendingThread = "";
                    panel.assistant.selectSession(thread);
                }
                function onStateChanged() {
                    // A connection that ended without connecting drops the wish to open the conversation.
                    if (panel.assistant.state !== "connecting" && !panel.assistant.connected)
                        sessionAccountSwitch.pendingThread = "";
                }
            }
        }
    }
    // The account dialog's icon button, for the sign-in steps below.
    component SignInButton: EaElements.Button {
        id: signInButton
        fontIcon: "ed:sign-in"
        contentItem: Row {
            spacing: AppSizes.unit * 0.5
            EaElements.Label {
                anchors.verticalCenter: parent.verticalCenter
                readonly property var resolvedIcon: EaStyle.Fonts.icon(signInButton.fontIcon)
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                text: resolvedIcon.text
                color: signInButton.foregroundColor()
                Accessible.ignored: true
            }
            EaElements.Label {
                anchors.verticalCenter: parent.verticalCenter
                text: signInButton.text
                color: signInButton.foregroundColor()
            }
        }
        Accessible.name: text
    }
}
