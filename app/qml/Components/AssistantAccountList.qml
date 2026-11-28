// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents
import edi.app

// The Account dialog's accounts (edi ADR-0108 §9) as the Tutorials list draws its rows: one row per signed-in account,
// all providers together. A radio circle marks the active account and switches to another; the cell names the account,
// its tags (provider, plan, usage) and a grey line saying how it is used; each row signs its own account out.
Item {
    id: list
    property AssistantViewModel assistant: null
    // What the connected account reports about itself, shown on the active row.
    property string activeEmail: ""
    property string activePlan: ""
    property string activeUsage: ""
    property string activeCredential: ""
    signal signOutRequested(string provider, string id)

    // The view model's accounts; a test gives its own list of the same fields.
    property var accounts: assistant ? assistant.accounts : []
    readonly property real signOutWidth: Math.ceil(Math.max(signOutMetrics.advanceWidth, removeMetrics.advanceWidth) + EaStyle.Sizes.fontPixelSize * 3)

    // Each provider's tag colour, light and dark.
    readonly property var providerInk: ({
            "chatgpt": ["#1a7f5a", "#4fc59a"],
            "claude": ["#b0561b", "#e8955f"],
            "copilot": ["#6b46b0", "#a98be0"]
        })
    // The Examples and Tutorials tags' tones (app/examples/tags.json): neutral for the plan, technique for the usage.
    readonly property var neutralInk: ["#424242", "#dedede"]
    readonly property var usageInk: ["#0084c7", "#4fc3f7"]
    // A turn is running ("agent_active"), as the panel shows with Stop.
    readonly property bool turnRunning: list.assistant ? list.assistant.state === "agent_active" : false

    // The plan as the provider names it, without the provider ("Ultra", "Pro", "Business").
    function planLabel(provider, plan) {
        if (!plan)
            return "";
        const brand = provider === "chatgpt" ? "chatgpt" : provider === "claude" ? "claude" : provider === "copilot" ? "copilot" : "";
        return plan.split(/[_ -]+/).filter(word => word.length > 0 && word.toLowerCase() !== brand).map(word => word.charAt(0).toUpperCase() + word.slice(1)).join(" ");
    }
    // The account's name: its e-mail, or login · host for Copilot. The pre-update ChatGPT sign-in is named by the e-mail
    // its saved conversations carry; without one, by what it is.
    function title(account) {
        const email = account.active && list.activeEmail ? list.activeEmail : account.email;
        if (account.provider === "copilot")
            return [email || qsTr("GitHub account"), account.host || "github.com"].join(" · ");
        return email || (account.provider === "chatgpt" ? qsTr("Earlier ChatGPT sign-in") : account.host || qsTr("Account email unavailable"));
    }
    function lastUsedText(seconds) {
        if (!(seconds > 0))
            return "";
        const day = new Date(seconds * 1000);
        const today = new Date();
        today.setHours(0, 0, 0, 0);
        const days = Math.round((today - new Date(day.getFullYear(), day.getMonth(), day.getDate())) / 86400000);
        if (days <= 0)
            return qsTr("last used today");
        if (days === 1)
            return qsTr("last used yesterday");
        return qsTr("last used %1").arg(day.toLocaleDateString(Qt.locale(), Locale.ShortFormat));
    }
    function detail(account) {
        if (account.active)
            return [list.activeCredential || qsTr("%1 subscription").arg(account.providerName), list.assistant && list.assistant.connected ? qsTr("in use") : qsTr("not connected")].join(" · ");
        return [qsTr("Signed in"), list.lastUsedText(account.lastUsed)].filter(part => part).join(" · ");
    }
    function tags(account) {
        const result = [];
        const ink = list.providerInk[account.provider] ?? [String(EaStyle.Colors.themeForeground), String(EaStyle.Colors.themeForeground)];
        result.push({
            "label": account.providerName,
            "light": ink[0],
            "dark": ink[1]
        });
        const plan = list.planLabel(account.provider, account.active ? list.activePlan || account.plan : account.plan);
        if (plan)
            result.push({
                "label": plan,
                "light": list.neutralInk[0],
                "dark": list.neutralInk[1]
            });
        // Usage is reported by the connected runtime only.
        if (account.active && list.activeUsage)
            result.push({
                "label": list.activeUsage,
                "light": list.usageInk[0],
                "dark": list.usageInk[1]
            });
        return result;
    }

    // Wide enough for the widest row on one line: radio column, the cell's margins, its longest line and Sign out.
    readonly property real neededWidth: {
        let widest = 0;
        for (const account of list.accounts) {
            const tagRow = list.tags(account).reduce((sum, tag) => sum + tagMetrics.advanceWidth(tag.label) + 2 * AppSizes.fieldSpacing + AppSizes.fieldSpacing / 2, 0);
            widest = Math.max(widest, textMetrics.advanceWidth(list.title(account)), textMetrics.advanceWidth(list.detail(account)), tagRow);
        }
        return Math.ceil(EaStyle.Sizes.fontPixelSize * 2.5 + widest + 2 * AppSizes.tableCellMargin + list.signOutWidth + EaStyle.Sizes.fontPixelSize);
    }

    implicitHeight: table.height

    FontMetrics {
        id: textMetrics
        font.family: "Noto Sans"
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    FontMetrics {
        id: tagMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
    }

    TextMetrics {
        id: signOutMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: qsTr("Sign out")
    }
    TextMetrics {
        id: removeMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: qsTr("Remove from edi")
    }

    // The Tutorials list's table and row height; no row is selected, the radio circle marks the active account.
    EaComponents.ListView {
        id: table

        objectName: "assistant.accounts.list"
        width: list.width
        tableRowHeight: Math.ceil(EaStyle.Sizes.fontPixelSize * 5.5)
        maxRowCountShow: 6
        height: table.tableRowHeight * Math.max(1, Math.min(list.accounts.length, 6) + (list.accounts.length > 6 ? 0.5 : 0))
        selectable: false
        multiSelection: false
        defaultInfoText: qsTr("No signed-in accounts")
        model: list.accounts
        columnWidths: [EaStyle.Sizes.fontPixelSize * 2.5, EaStyle.Sizes.tableColumnFlex, list.signOutWidth]
        delegate: TableRow {
            id: row

            required property var modelData
            readonly property var account: modelData

            objectName: "assistant.accountRow"
            highlightsHover: false
            Accessible.description: list.detail(row.account)

            // The radio circle: filled in the accent for the active account; a click on another switches to it.
            AbstractButton {
                id: radio
                objectName: "assistant.switchAccount"
                height: row.height
                checkable: false
                checked: row.account.active
                enabled: row.account.active || row.account.installed
                hoverEnabled: true
                Accessible.role: Accessible.RadioButton
                Accessible.checked: checked
                Accessible.name: qsTr("Use %1, %2").arg(row.account.providerName).arg(list.title(row.account))
                ToolTip.visible: hovered && !enabled
                ToolTip.text: qsTr("%1 is not installed.").arg(row.account.providerName)
                HoverHandler {
                    cursorShape: radio.checked || !radio.enabled ? Qt.ArrowCursor : Qt.PointingHandCursor
                }
                contentItem: Item {
                    Rectangle {
                        anchors.centerIn: parent
                        width: Math.round(EaStyle.Sizes.fontPixelSize * 1.1)
                        height: width
                        radius: width / 2
                        color: "transparent"
                        border.width: Math.max(2, Math.round(EaStyle.Sizes.fontPixelSize * 0.13))
                        border.color: radio.checked ? EaStyle.Colors.themeAccent : !radio.enabled ? EaStyle.Colors.themeForegroundDisabled : radio.hovered ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundMinor
                        Rectangle {
                            anchors.centerIn: parent
                            visible: radio.checked
                            width: Math.round(parent.width * 0.5)
                            height: width
                            radius: width / 2
                            color: EaStyle.Colors.themeAccent
                        }
                    }
                }
                background: null
                onClicked: {
                    if (!row.account.active && list.assistant)
                        list.assistant.switchAccount(row.account.provider, row.account.id);
                }
            }
            ExampleCell {
                height: row.height
                title: list.title(row.account)
                readonly property var accountTags: list.tags(row.account)
                tagLabels: accountTags.map(tag => tag.label)
                tagIcons: accountTags.map(() => "")
                tagColors: accountTags.map(tag => tag.light)
                tagDarkColors: accountTags.map(tag => tag.dark)
                detail: list.detail(row.account)
                detailName: row.account.active ? "assistant.accountCredential" : ""
                wrapDetail: false
            }
            // Every account signs out from its own row; Copilot's sign-out is not yet qualified, so its account is
            // removed from edi instead.
            AbstractButton {
                id: signOut
                objectName: "assistant.signOut"
                height: row.height
                padding: EaStyle.Sizes.fontPixelSize * 0.5
                // The active account signs out unless a turn is running; the user's own default ChatGPT login needs
                // its connection, since edi never touches the profile it lives in.
                readonly property bool connected: list.assistant ? list.assistant.connected : false
                enabled: row.account.active ? !list.turnRunning && (signOut.connected || row.account.signOutWhileInactive) : row.account.signOutWhileInactive
                hoverEnabled: true
                text: row.account.provider === "copilot" ? qsTr("Remove from edi") : qsTr("Sign out")
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("%1: %2").arg(text).arg(list.title(row.account))
                ToolTip.visible: hovered && !enabled
                ToolTip.text: !row.account.active ? qsTr("Switch to this account to sign it out.") : list.turnRunning ? qsTr("Stop the assistant before signing out.") : qsTr("Connect this account to sign it out.")
                HoverHandler {
                    cursorShape: signOut.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                }
                background: null
                contentItem: Row {
                    spacing: EaStyle.Sizes.fontPixelSize * 0.5
                    layoutDirection: Qt.RightToLeft
                    EaElements.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: signOut.text
                        color: !signOut.enabled ? EaStyle.Colors.themeForegroundDisabled : signOut.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
                        textFormat: Text.PlainText
                    }
                    EaElements.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "sign-out-alt"
                        font.family: EaStyle.Fonts.iconsFamily
                        color: !signOut.enabled ? EaStyle.Colors.themeForegroundDisabled : signOut.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
                        Accessible.ignored: true
                    }
                }
                onClicked: list.signOutRequested(row.account.provider, row.account.id)
            }
        }
    }
}
