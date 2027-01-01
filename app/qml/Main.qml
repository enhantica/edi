// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtCore

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The application window (easydiffractionbeta Components/ApplicationWindow.qml, ported): the app bar
// with its tool buttons and the six workflow tabs, the pages, and the status bar. Pages load when
// their tab is enabled, as in the original; a loaded page stays in the window's page view while another
// is shown, so each is told whether it is the shown one (WorkflowPage.current).
EaComponents.ApplicationWindow {
    id: window
    appBar.objectName: "appBar"
    appBarCentralTabs.objectName: "appBar.workflow"

    // The app bar is drawn under the system title bar on macOS and Windows (Qt 6.9 expanded client
    // area). The system window buttons stay; the app bar's own buttons move clear of them by the safe-area margins.
    readonly property bool mergedTitleBar: ApplicationInfo.mergedTitleBar
    // The same flags main.cpp sets, here too so the window has them from creation, before its kept position is
    // restored (on Windows the merged strip changes what Qt counts as frame).
    readonly property int mergedFlags: Qt.Window | Qt.ExpandedClientAreaHint | Qt.NoTitleBarBackgroundHint
    // Windows: no title hint, so Qt draws no icon or title in the strip, only the three buttons.
    readonly property int windowsMergedFlags: mergedFlags | Qt.CustomizeWindowHint | Qt.WindowMinMaxButtonsHint | Qt.WindowCloseButtonHint
    flags: !mergedTitleBar ? Qt.Window : Qt.platform.os === "windows" ? windowsMergedFlags : mergedFlags
    // Let the app bar reach the top edge (Qt keeps the content inside the safe area by default); the system
    // buttons then sit in a strip at the top of the app bar, and every group of the app bar moves down below it.
    topPadding: mergedTitleBar ? 0 : undefined
    // macOS: the red traffic light's left edge, set from C++ (mac_titlebar.mm); the first app bar button lines up
    // with it, and the bar's gaps are worked out from there. The bar keeps its height.
    property real trafficLightsLeft: -1
    // Windows: the height of the strip of the window's own buttons, over the top of the bar, set from C++
    // (windows_title_bar.cpp). A press there is theirs.
    property real windowButtonsStrip: 0
    function setUpAppBar() {
        // In a small window, where the buttons are narrow, each takes the press over the whole height of the bar, on Windows
        // from below the window's own buttons; its icon and its hover circle stay as and where they always are (ADR-0103
        // decision 2).
        const strip = () => AppSizes.compact ? Math.max(0, Math.min(Math.ceil(windowButtonsStrip), window.appBar.height - 24)) : 0;
        const lower = () => window.mergedTitleBar ? 4 : 0;
        const around = () => (window.appBar.height - EaStyle.Sizes.toolButtonHeight) / 2;
        for (const row of [appBar.children[0], appBar.children[2]]) {
            row.anchors.verticalCenterOffset = Qt.binding(() => AppSizes.compact ? Math.floor(strip() / 2) : lower());
            for (const button of row.children) {
                button.width = Qt.binding(() => EaStyle.Sizes.mediumIconPixelSize + AppSizes.bar.button);
                button.height = Qt.binding(() => AppSizes.compact ? window.appBar.height - strip() : EaStyle.Sizes.toolButtonHeight);
                button.topInset = Qt.binding(() => AppSizes.compact ? around() + lower() - strip() : 0);
                button.bottomInset = Qt.binding(() => AppSizes.compact ? around() - lower() : 0);
                button.topPadding = Qt.binding(() => AppSizes.compact ? 2 * lower() - strip() : 0);
            }
        }
        // The tabs are in the middle of the window, or as near to it as the buttons at either side leave them.
        appBar.children[1].anchors.horizontalCenterOffset = Qt.binding(() => {
            const half = window.appBarCentralTabs.width / 2;
            const middle = Math.min(Math.max(appBar.width / 2, window.appBarRoomStart + half), window.appBarRoomStart + AppSizes.appBarRoom - half);
            return Math.round(middle - appBar.width / 2);
        });
        const margin = () => AppSizes.bar.margin - AppSizes.bar.button / 2;
        appBar.children[2].anchors.rightMargin = Qt.binding(margin);
        appBar.children[0].anchors.leftMargin = Qt.binding(() => AppSizes.barLeftInset >= 0 ? AppSizes.barLeftInset : margin());
    }
    Binding {
        target: AppSizes
        property: "barLeftInset"
        value: window.trafficLightsLeft
    }
    // The line under the current page slides when the page changes; where the window's width moves the page's icon, the line
    // goes with it at once.
    Connections {
        target: window.appBarCentralTabs.currentItem
        function onXChanged() {
            Qt.callLater(window.placeLine);
        }
        function onWidthChanged() {
            Qt.callLater(window.placeLine);
        }
    }
    function placeLine() {
        const list = appBarCentralTabs.contentItem;
        const slide = list.highlightMoveDuration;
        list.highlightMoveDuration = 0;
        list.forceLayout();
        list.highlightMoveDuration = slide;
    }
    // The room for the tabs, clear of the buttons at both sides.
    readonly property real appBarGap: AppSizes.bar.part - (AppSizes.bar.page + AppSizes.bar.button) / 2
    readonly property real appBarRoomStart: appBar.children[0].x + appBar.children[0].width + appBarGap
    Binding {
        target: AppSizes
        property: "appBarRoom"
        value: window.appBar.children[2].x - window.appBarGap - window.appBarRoomStart
    }
    Binding {
        target: AppSizes
        property: "appBarNames"
        value: homeTab.namedWidth + projectTab.namedWidth + structureTab.namedWidth + experimentTab.namedWidth + analysisTab.namedWidth + reportTab.namedWidth
    }
    // Dragging the empty app bar moves the window, and a double click maximizes or restores it, as a title bar does.
    // Starts on press, before any button or tab can take the press, so a drag works anywhere on the empty bar.
    // Windows reports the empty bar as the title bar instead (windows_title_bar.cpp), so the system does all of this.
    readonly property bool appBarMovesWindow: mergedTitleBar && Qt.platform.os !== "windows"
    PointHandler {
        parent: window.appBar
        enabled: window.appBarMovesWindow
        acceptedButtons: Qt.LeftButton
        grabPermissions: PointerHandler.TakeOverForbidden
        onActiveChanged: if (active && !window.appBarControlAt(point.position))
            window.startSystemMove()
    }
    function appBarControlAt(position) {
        for (const row of appBar.children) {
            const local = appBar.mapToItem(row, position.x, position.y);
            if (row.visible && row.contains(local) && row.childAt(local.x, local.y))
                return true;
        }
        return false;
    }
    TapHandler {
        parent: window.appBar
        enabled: window.appBarMovesWindow
        acceptedButtons: Qt.LeftButton
        onDoubleTapped: window.visibility === Window.Maximized ? window.showNormal() : window.showMaximized()
    }
    // Whether a point of the window is on the empty app bar: no button, tab or open popup there. Windows asks this
    // on every mouse move over the window (windows_title_bar.cpp).
    function appBarCaptionAt(x: real, y: real): bool {
        if (!mergedTitleBar || Overlay.overlay?.childAt(x, y))
            return false;
        const position = appBar.mapFromItem(null, x, y);
        return appBar.contains(position) && !appBarControlAt(position);
    }

    // Same Create API/preferences as the ordinary current-window form. Native
    // callers pass an original Session-bound intent, never another app/window.
    property var assistantCreateGuard: null
    // The assistant creates no project while a tutorial runs.
    readonly property bool tutorialRunning: AppState.tutorialRunning || Session.hasProjectSetAside
    function prepareNativeProjectCreate(intent) {
        return ApplicationInfo.prepareProjectCreation(intent);
    }
    function finishNativeProjectCreateGuard(intent) {
        ApplicationInfo.finishProjectCreationGuard(intent);
    }

    function createNativeProject(values, intent) {
        return ApplicationInfo.createProjectFromIntent(values, intent);
    }
    function showNativeReport(project) {
        return ApplicationInfo.showProjectReport(project);
    }

    readonly property WorkflowPage assistantWorkflowPage: ApplicationInfo.assistantBuilt ? ApplicationInfo.assistantWorkflowPage() : null
    readonly property Item activeAssistantHost: assistantWorkflowPage ? assistantWorkflowPage.assistantOverlayHost : assistantFallbackHost
    readonly property Item assistantCurrentPage: assistantWorkflowPage || homePage
    property Item assistantPreviousFocus: null
    property Item assistantPreviousPage: null
    property Item assistantPreviousHost: null
    property var assistantPreviousProject: null
    property int assistantFocusEpoch: 0
    property var assistantManualTakeoverProject: null
    property bool assistantEmptyManualTakeover: false
    property bool assistantManualPane: false
    readonly property bool assistantManualTakeover: assistantEmptyManualTakeover && Session.project === null || assistantManualTakeoverProject !== null && assistantManualTakeoverProject === Session.project

    // The web build carries no assistant (ADR-0023 §6): its procedures are not there to call.
    function containsAssistantItem(ancestor, item) {
        return ApplicationInfo.assistantBuilt ? ApplicationInfo.assistantContainsItem(ancestor, item) : false;
    }
    function rehostAssistant() {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.rehostAssistant();
    }
    function focusAssistantOpener() {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.focusAssistantOpener();
    }
    function retireAssistantFocus() {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.retireAssistantFocus();
    }
    function restoreAssistantFocus() {
        // A field that gets back what was typed into it takes the focus itself (AppState.giveBackTyping).
        if (AppState.heldInSide !== null || AppState.messageCut && assistantPreviousFocus !== null && "cursorPosition" in assistantPreviousFocus) {
            assistantPreviousFocus = null;
            assistantPreviousPage = null;
            assistantPreviousHost = null;
            assistantPreviousProject = null;
        } else if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.restoreAssistantFocus();
    }
    // This binding observes the complete target/ancestor and strip geometry, including movement
    // without a focus change. A partly exposed control remains usable in its uncovered portion.
    readonly property bool assistantHomeFocusCovered: ApplicationInfo.assistantBuilt ? ApplicationInfo.assistantHomeFocusCovered() : false
    function enforceAssistantHomeFocus() {
        if (!ApplicationInfo.assistantBuilt)
            return;
        if (typingOutsideChat && (!assistantHomeFocusCovered || fieldInUse === activeFocusItem)) {
            fieldInUse = activeFocusItem;
            return;
        }
        fieldInUse = null;
        ApplicationInfo.enforceAssistantHomeFocus();
    }
    onAssistantHomeFocusCoveredChanged: Qt.callLater(enforceAssistantHomeFocus)
    onActiveAssistantHostChanged: rehostAssistant()
    onActiveFocusItemChanged: Qt.callLater(enforceAssistantHomeFocus)

    // The supported minimum (AppSizes): the window cannot be made smaller than every page is made for.
    minimumWidth: AppSizes.minimumAppWidth
    minimumHeight: AppSizes.minimumAppHeight
    // Below 600 px the app bar keeps Save, Undo, the pages as icons, the assistant and Preferences (ADR-0103 decision 2).
    readonly property bool compactAppBar: AppSizes.compact

    // A leading "•" while the open project has unsaved changes (edi ADR-0017 §13).
    title: (Session.project && Session.project.modified ? "• " : "") + ApplicationInfo.name
    appName: ApplicationInfo.name
    appVersion: ApplicationInfo.version
    appDate: ApplicationInfo.releaseDate

    // The icon-only buttons name themselves by their tool tip, for screen readers and the browser checks.
    appBarLeftButtons: [
        // Save (edi ADR-0017 §13): enabled while the project has unsaved changes; a project with no directory
        // of its own (a bundled example's working copy) is saved as. Save as has no app-bar button (the owner,
        // 2026-09-29): Ctrl/Cmd+Shift+S, and the Project group's "Save project as…".
        EaElements.ToolButton {
            objectName: "appBar.button.save"
            // Not while a save is running: the project takes no change until it is done (edi ADR-0069).
            // A Text tab's unapplied edit is a change too: Save applies it first (edi ADR-0017 §7).
            enabled: Session.project !== null && (Session.project.modified || Session.project.rowsWaiting || AppState.textEdit !== null && AppState.textEdit.dirty) && !Session.project.saving
            highlighted: true
            fontIcon: "ed:save"
            // A disabled control's tooltip says why and how to enable it (the owner, 2026-11-02).
            ToolTip.text: enabled ? qsTr("Save the project") : Session.project === null ? qsTr("No project to save: open or create one first") : Session.project.saving ? qsTr("Saving the project: Save is available again when it finishes") : qsTr("Nothing to save: the project has no unsaved changes")
            Accessible.name: qsTr("Save the project")
            onClicked: window.saveProject()
        },
        // Undo and Redo: the newest change either way, named by what it changed (edi ADR-0149).
        EaElements.ToolButton {
            objectName: "appBar.button.undo"
            // Or for the assistant's own click, on the one step it prepared.
            enabled: Session.project !== null && (Session.project.undoPrepared || (window.undoBlocked === "" && Session.project.canUndo))
            fontIcon: "ed:undo"
            ToolTip.text: enabled ? qsTr("Undo: %1").arg(Session.project.undoLabel) : window.undoBlocked !== "" ? window.undoBlocked : qsTr("Nothing to undo: edit the project or run a fit first")
            Accessible.name: qsTr("Undo the last change")
            onClicked: Session.project.undo()
        },
        EaElements.ToolButton {
            objectName: "appBar.button.redo"
            visible: !window.compactAppBar
            enabled: window.undoBlocked === "" && Session.project !== null && Session.project.canRedo
            fontIcon: "ed:redo"
            ToolTip.text: enabled ? qsTr("Redo: %1").arg(Session.project.redoLabel) : window.undoBlocked !== "" ? window.undoBlocked : qsTr("Nothing to redo: undo a change first")
            Accessible.name: qsTr("Redo the last undone change")
            onClicked: Session.project.redo()
        },
        EaElements.ToolButton {
            objectName: "appBar.button.reset"
            visible: !window.compactAppBar
            fontIcon: "ed:eraser"
            ToolTip.text: qsTr("Clear: close the project and start again")
            Accessible.name: ToolTip.text
            onClicked: ApplicationInfo.resetProjectAfterChanges()
        }
    ]

    function updateApplication() {
        window.launchMaintenance(false);
    }

    function launchMaintenance(openMaintenanceTool: bool) {
        // The tool started before still runs: its buttons say so, and a second start would find its cache locked.
        if (DesktopUpdates.toolOpen)
            return;
        AppState.afterChanges(() => {
            if (openMaintenanceTool ? DesktopUpdates.startMaintenance() : DesktopUpdates.startUpdate()) {
                window.quitting = true;
                window.close();
            } else if (!DesktopUpdates.toolOpen) {
                updateLaunchFailed.maintenance = openMaintenanceTool;
                updateLaunchFailed.open();
            }
        });
    }
    AppDialog {
        id: updateLaunchFailed
        objectName: "update.launchFailed"
        property bool maintenance: false
        title: maintenance ? qsTr("The Maintenance Tool did not open") : qsTr("The updater did not open")
        contentWidth: AppSizes.fittedWidth([updateFailureText])
        contentHeight: updateFailureText.implicitHeight
        standardButtons: Dialog.Ok
        EaElements.Label {
            id: updateFailureText
            text: DesktopUpdates.status
            wrapMode: Text.Wrap
            width: updateLaunchFailed.contentWidth
        }
    }

    // Qt draws some things itself, such as the Windows title bar's buttons: its colour scheme follows edi's Theme.
    Connections {
        target: EaStyle.Colors
        function onThemeChanged() {
            ApplicationInfo.applyColorScheme(EaStyle.Colors.theme);
        }
    }

    // In the browser, System follows the page's prefers-color-scheme, which can change while the app runs.
    Timer {
        interval: 1000
        repeat: true
        running: Qt.platform.os === "wasm" && EaStyle.Colors.theme === 2
        onTriggered: ApplicationInfo.applyColorScheme(EaStyle.Colors.theme)
    }

    property string updateNotifiedVersion: ""
    Connections {
        target: DesktopUpdates
        function onCheckFinished(manual) {
            if (DesktopUpdates.available && (manual || Preferences.updateNotifications && window.updateNotifiedVersion !== DesktopUpdates.availableVersion)) {
                window.updateNotifiedVersion = DesktopUpdates.availableVersion;
                updateAvailableNotice.open();
            }
        }
    }
    WhatsNewDialog {
        id: updateAvailableNotice
        objectName: "update.availableNotice"
        updateMode: true
        onUpdateRequested: window.updateApplication()
    }

    // Blue is what is shown at the right: the sidebar or the assistant (the owner, 2026-12-30).
    appBarRightButtons: [
        EaElements.ToolButton {
            id: sideBarToggle
            objectName: "appBar.button.sideBar"
            readonly property bool shows: enabled && AppState.sideShown && !assistantToggle.checked
            fontIcon: "ed:sidebar-right"
            checked: shows
            enabled: EaGlobals.Vars.appBarCurrentIndex !== AppState.Page.Home
            // The assistant keeps the sidebar while it works with the controls there.
            readonly property bool lent: enabled && AppState.assistantActs
            readonly property string nextStep: !shows ? qsTr("Show the sidebar") : AppSizes.oneSide ? qsTr("Show the main view") : qsTr("Hide the sidebar")
            // The keyboard reaches it by Tab; a click leaves the focus in the field being typed into.
            focusPolicy: Qt.TabFocus
            ToolTip.text: !enabled ? qsTr("The sidebar is on the project's pages") : lent ? qsTr("The assistant is using the sidebar") : nextStep
            Accessible.name: nextStep
            onClicked: {
                if (lent)
                    return;
                const show = !shows;
                AppState.moveBy(sideBarToggle, () => {
                    if (assistantToggle.assistantSelected)
                        ApplicationInfo.assistantToolbarActivated(window, assistantToggle, window.assistantPanel, Session, Preferences, assistantDesktopOnlyDialog);
                    AppState.showSideBar(show);
                });
            }
        },
        EaElements.ToolButton {
            id: assistantToggle
            KeyNavigation.tab: window.assistantPanelVisible && window.assistantPanelShown ? window.assistantPanel.firstFocusItem : null
            objectName: "assistant.toggle"
            readonly property bool assistantSelected: ApplicationInfo.assistantAvailable && window.assistantPanelShown
            // Open, but out of sight for a tutorial's step or a link.
            readonly property bool waits: assistantSelected && AppState.assistantAway
            fontIcon: "ed:assistant"
            checked: assistantSelected && !waits
            focusPolicy: Qt.TabFocus
            // Without the assistant built in (the web, ADR-0023 §6) the button stays, and opens the note instead.
            enabled: !ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable || window.assistantWorkflowPage !== null
            ToolTip.text: !ApplicationInfo.assistantBuilt ? qsTr("AI assistant: available in the desktop app") : !ApplicationInfo.assistantAvailable ? ApplicationInfo.assistantUnavailableReason : window.assistantWorkflowPage === null ? qsTr("Assistant is available on project workflow pages") : assistantToggle.waits ? qsTr("Show assistant") : assistantToggle.assistantSelected ? qsTr("Close assistant") : qsTr("Open assistant")
            Accessible.name: !ApplicationInfo.assistantAvailable ? qsTr("AI assistant unavailable") : assistantToggle.waits ? qsTr("Show assistant") : assistantToggle.assistantSelected ? qsTr("Close assistant") : qsTr("Open assistant")
            Accessible.description: ApplicationInfo.assistantBuilt ? ApplicationInfo.assistantUnavailableReason : qsTr("The AI assistant is available in the desktop app")
            onClicked: {
                if (!ApplicationInfo.assistantBuilt && !waits) {
                    assistantDesktopOnlyDialog.open();
                    return;
                }
                window.chatAsked = true;
                if (waits)
                    AppState.moveBy(assistantToggle, AppState.bringAssistant);
                else
                    AppState.moveBy(assistantToggle, () => ApplicationInfo.assistantToolbarActivated(window, assistantToggle, window.assistantPanel, Session, Preferences, assistantDesktopOnlyDialog));
                // Opened over a step or a text in the sidebar it is seen at once; a step's main view gives way only to
                // a second click.
                if (waits && AppState.askedSide === "side")
                    AppState.bringAssistant();
                window.chatAsked = false;
            }
        },
        // The tooltip switch (the owner, 2026-11-01): a click turns tooltips off, or back on at the last level used; a right
        // click opens Preferences, where the level and the delay are.
        EaElements.ToolButton {
            id: toolTipsButton

            readonly property bool on: Preferences.toolTipLevel !== "Off"

            objectName: "appBar.button.toolTips"
            visible: !window.compactAppBar
            fontIcon: on ? "ed:tooltips-on" : "ed:tooltips-off"
            ToolTip.text: on ? qsTr("Turn tooltips off; right-click for their level and delay") : qsTr("Turn tooltips on; right-click for their level and delay")
            Accessible.name: on ? qsTr("Turn tooltips off") : qsTr("Turn tooltips on")
            onClicked: Preferences.toolTipLevel = on ? "Off" : Preferences.toolTipLastLevel

            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: Preferences.dialogShown = true
            }
        },
        EaElements.ToolButton {
            objectName: "appBar.button.preferences"
            fontIcon: "ed:preferences"
            ToolTip.text: qsTr("Application preferences")
            Accessible.name: ToolTip.text
            // edi's own preferences dialog (AppPreferencesDialog; edi ADR-0017 §12), not the base's.
            onClicked: Preferences.dialogShown = true
        }
    ]

    appBarCentralTabs.contentData: [
        WorkflowTabButton {
            id: homeTab
            objectName: "appBar.tab.home"
            fontIcon: "ed:home"
            text: qsTr("Home")
            ToolTip.text: qsTr("Home page")
        },
        WorkflowTabButton {
            id: projectTab
            objectName: "appBar.tab.project"
            page: projectLoader
            pageWanted: AppState.projectPageEnabled
            enabled: AppState.projectPageEnabled && !preparing
            fontIcon: "ed:project"
            text: qsTr("Project")
            ToolTip.text: qsTr("Project description page")
        },
        WorkflowTabButton {
            id: structureTab
            objectName: "appBar.tab.structure"
            page: structureLoader
            pageWanted: AppState.structurePageEnabled
            enabled: AppState.structurePageEnabled && !preparing
            fontIcon: "ed:structure"
            text: qsTr("Structure")
            ToolTip.text: qsTr("Crystal structure page")
        },
        WorkflowTabButton {
            id: experimentTab
            objectName: "appBar.tab.experiment"
            page: experimentLoader
            pageWanted: AppState.experimentPageReached
            enabled: AppState.experimentPageEnabled && !preparing
            fontIcon: "ed:experiment"
            text: qsTr("Experiment")
            ToolTip.text: qsTr("Experimental settings and measured data page")
        },
        WorkflowTabButton {
            id: analysisTab
            objectName: "appBar.tab.analysis"
            page: analysisLoader
            pageWanted: AppState.analysisPageReached
            enabled: AppState.analysisPageEnabled && !preparing
            fontIcon: "ed:calculate"
            text: qsTr("Analysis")
            ToolTip.text: qsTr("Simulation and fitting page")
        },
        WorkflowTabButton {
            id: reportTab
            objectName: "appBar.tab.report"
            page: reportLoader
            pageWanted: AppState.reportPageReached
            enabled: AppState.reportPageEnabled && !preparing
            fontIcon: "ed:report"
            text: qsTr("Report")
            ToolTip.text: qsTr("Report of the work done")
        }
    ]

    // edi ADR-0052: an opened project shows at once and its pages follow. Each page is built afresh for each project, in
    // the background (asynchronous loaders, in time slices between frames), one after another in the order Project,
    // Structure, Experiment, Analysis, Report; each tab is enabled once its page is ready. The pages let go of a project
    // before it is replaced, so opening another one meanwhile drops what was being built for the first.
    property bool pagesStarted: true
    // Project and Structure are built while the user is still on Home, once the intro is over, so that they are there at
    // the first click. The browser's start page fades over the window for a second more.
    property bool pagesAhead: false
    Timer {
        interval: Qt.platform.os === "wasm" ? 1500 : 300
        running: window.visible && !homeIntro.running && !homeIntro.pending && !window.pagesAhead
        onTriggered: window.pagesAhead = true
    }
    readonly property var pageLoaders: [projectLoader, structureLoader, experimentLoader, analysisLoader, reportLoader]
    // The pages move to another one: the list they lie in is not yet where its current page is.
    readonly property bool pagesSlide: {
        const list = projectLoader.SwipeView.view ? projectLoader.SwipeView.view.contentItem as ListView : null;
        return list !== null && list.currentItem !== null && Math.abs(list.contentX - list.currentItem.x) >= 1;
    }
    // The page being opened is not there yet: it loads, or waits for the one before it.
    readonly property bool pageOpened: pageLoaders.some(loader => loader.SwipeView.isCurrentItem && loader.status !== Loader.Ready)
    // The opening's progress, which the status bar shows until every page is built.
    readonly property int pagesWanted: ApplicationInfo.workflowPagesCount(false)
    readonly property int pagesBuilt: ApplicationInfo.workflowPagesCount(true)
    function pageTurn(loader) {
        return ApplicationInfo.workflowPageTurn(loader);
    }
    Connections {
        target: Session
        // The window's questions and Save As about the replaced project end before anything of the next one shows.
        function onProjectReplacing() {
            ApplicationInfo.retireProjectAsks();
        }
        function onProjectAboutToChange() {
            structureLoader.kept = AppState.startingUntitled && structureLoader.status === Loader.Ready;
            ApplicationInfo.workflowProjectChanging();
        }
        function onProjectChanged() {
            pagesStart.restart();
        }
    }
    Timer {
        id: pagesStart
        interval: 0
        onTriggered: {
            window.pagesStarted = true;
            structureLoader.kept = false;
        }
    }

    // A disabled tab takes no hover, so the preparing tabs' tooltip comes from here, over the whole tab bar.
    Item {
        id: tabBarOverlay

        parent: window.appBarCentralTabs
        anchors.fill: parent
        z: 10

        // Only while a tab is preparing: the handler takes the hover from the tabs under it, which then lose their
        // hover colours.
        HoverHandler {
            id: tabBarHover

            enabled: [projectTab, structureTab, experimentTab, analysisTab, reportTab].some(tab => tab.preparing)
        }
        readonly property WorkflowTabButton preparingTab: ApplicationInfo.workflowPreparingTab()

        // The app's own tooltip, as every other one (owner, 2026-10-25).
        EaElements.ToolTip {
            objectName: "appBar.preparingToolTip"
            parent: tabBarOverlay.preparingTab !== null ? tabBarOverlay.preparingTab : tabBarOverlay
            requested: tabBarOverlay.preparingTab !== null
            text: qsTr("Preparing this page…")
        }
    }

    // The Home page's intro at start, over the whole window (HomeIntro).
    HomeIntro {
        id: homeIntro
        parent: Overlay.overlay
        anchors.fill: parent
        wordmark: homePage.wordmark
        Component.onCompleted: if (Preferences.introAnimationOn) {
            homeIntro.pending = true;
            Qt.callLater(homeIntro.start);
        }
    }

    contentArea: [
        HomePage {
            id: homePage
            objectName: "workflow.home.mainContent"
            introRunning: homeIntro.running
            // The outgoing Home page keeps the layout it had before the workflow status bar appeared.
            statusBarShown: appStatusBar.homeContentsShown
        },
        Loader {
            id: projectLoader

            readonly property bool wanted: window.pagesAhead || AppState.projectPageEnabled
            // Built while no one waits for it, in shorter slices (engine_setup.cpp).
            readonly property bool ahead: window.pagesAhead && !AppState.projectPageEnabled
            readonly property bool sliding: window.pagesSlide  // little is built meanwhile (engine_setup.cpp)
            readonly property bool opened: window.pageOpened
            // Once started, the page stays while another project replaces the open one (edi ADR-0052): a press on it, or
            // its open Load menu, would go with a page let go. Started, not loaded: a page still building when a project
            // opened was thrown away and built again, with what the user had typed in it.
            property bool made: false
            active: wanted && !window.quitting && (made || window.pageTurn(projectLoader))
            // Set a moment later: `active` reads `made`, and a write while it is being worked out is a binding loop.
            function noteStarted() {
                Qt.callLater(() => made = active);
            }
            onActiveChanged: {
                if (active)
                    noteStarted();
                else
                    made = false;
            }
            Component.onCompleted: noteStarted()
            // In the browser finished at once when it is opened: a click on the page was lost while it was being built in
            // the background.
            asynchronous: ahead || Qt.platform.os !== "wasm"
            sourceComponent: Component {
                ProjectPage {
                    current: projectLoader.SwipeView.isCurrentItem
                    assistantCovered: window.assistantPanelVisible
                }
            }
        },
        Loader {
            id: structureLoader

            readonly property bool wanted: window.pagesAhead || AppState.structurePageEnabled
            readonly property bool ahead: window.pagesAhead && !AppState.structurePageEnabled
            // A finished page stays when opening it starts the untitled project: there was no project to let go.
            property bool kept: false
            active: wanted && !window.quitting && (kept || window.pageTurn(structureLoader))
            asynchronous: true
            sourceComponent: Component {
                StructurePage {
                    current: structureLoader.SwipeView.isCurrentItem
                    assistantCovered: window.assistantPanelVisible
                }
            }
        },
        Loader {
            id: experimentLoader

            readonly property bool wanted: AppState.experimentPageReached
            active: wanted && window.pageTurn(experimentLoader)
            asynchronous: true
            sourceComponent: Component {
                ExperimentPage {
                    current: experimentLoader.SwipeView.isCurrentItem
                    assistantCovered: window.assistantPanelVisible
                }
            }
        },
        Loader {
            id: analysisLoader

            readonly property bool wanted: AppState.analysisPageReached
            active: wanted && window.pageTurn(analysisLoader)
            asynchronous: true
            sourceComponent: Component {
                AnalysisPage {
                    current: analysisLoader.SwipeView.isCurrentItem
                    assistantCovered: window.assistantPanelVisible
                }
            }
        },
        Loader {
            id: reportLoader

            readonly property bool wanted: AppState.reportPageReached
            active: wanted && window.pageTurn(reportLoader)
            asynchronous: true
            sourceComponent: Component {
                ReportPage {
                    current: reportLoader.SwipeView.isCurrentItem
                }
            }
        }
    ]

    statusBar: StatusBar {
        id: appStatusBar

        assistantChatShown: window.assistantPanelVisible && window.assistantPanelShown
        assistantManualTakeover: window.assistantManualTakeover
        objectName: "statusBar"
        pagesBuilt: window.pagesBuilt
        pagesWanted: window.pagesWanted
        tutorial: tutorialPanel
        onUpdateRequested: updateAvailableNotice.open()
    }

    // Clip the Likes bar's slide at the status bar, or at the bottom of Home while the status bar is hidden.
    Item {
        parent: window.contentItem
        anchors.fill: parent
        anchors.bottomMargin: appStatusBar.visible ? EaStyle.Sizes.statusBarHeight : 0
        clip: true
        z: 50  // above the window's overlay hosts (the sidebar host is 20)

        LikesBar {
            id: likesBar

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            fit: Session.project ? Session.project.fit : null
            tutorialRunning: AppState.tutorialRunning
            survey: surveyBar
        }
    }
    // The survey invitation, in the same place; never in the same session as the likes bar.
    SurveyBar {
        id: surveyBar

        parent: window.contentItem
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.bottomMargin: appStatusBar.visible ? EaStyle.Sizes.statusBarHeight : 0
        z: 50
        likes: likesBar
        fit: Session.project ? Session.project.fit : null
        tutorialRunning: AppState.tutorialRunning
    }

    AppPreferencesDialog {
        onMaintenanceRequested: window.launchMaintenance(true)
    }

    Item {
        id: assistantFallbackHost
        objectName: "workflow.home.sidebarHost"
        parent: window.contentItem
        anchors.top: parent.top
        anchors.topMargin: EaStyle.Sizes.appBarHeight
        anchors.bottom: parent.bottom
        anchors.bottomMargin: EaStyle.Sizes.statusBarHeight
        width: EaStyle.Sizes.sideBarWidth
        x: Preferences.sideBarOnLeft ? 0 : parent.width - width
        clip: true
        z: 20
    }
    Binding {
        target: ApplicationInfo.assistantBuilt ? Session.assistant : null
        property: "actionWindow"
        value: window
    }
    EaElements.RemotePointer {
        id: assistantPointer
        objectName: "assistant.actionPointer"
        // The assistant matrix plays the same moves faster (actionPace); a person sees the designed pace.
        readonly property real pace: ApplicationInfo.assistantBuilt ? Session.assistant.actionPace : 1
        moveDuration: 500 * pace
        pressDuration: 100 * pace
        clickRelaxation: 500 * pace
        showHideDuration: 500 * pace
        parent: Overlay.overlay.parent
        z: Overlay.overlay.z + 1
        enabled: false
        color: EaStyle.Colors.themeForegroundHighlight
        Accessible.ignored: true
    }
    Connections {
        target: ApplicationInfo.assistantBuilt ? Session.assistant : null
        function onActionPageRequested(page, extra) {
            ApplicationInfo.windowAssistantAction(0, page, extra);
        }
        function onActionControlsRequested() {
            window.assistantManualPane = false;
        }
        function onShowingActionsChanged() {
            ApplicationInfo.windowAssistantAction(1, undefined, undefined);
        }
        function onActionPointerShown() {
            assistantPointer.show();
        }
        function onActionPointerMoved(position) {
            const local = assistantPointer.parent.mapFromItem(null, position.x, position.y);
            assistantPointer.move(local.x, local.y);
        }
        function onActionPointerPressed() {
            assistantPointer.click();
        }
        function onActionPointerHidden() {
            ApplicationInfo.windowAssistantAction(2, undefined, undefined);
        }
        function onStateChanged() {
            ApplicationInfo.windowAssistantAction(2, undefined, undefined);
        }
        function onActionManualTakeover() {
            ApplicationInfo.windowAssistantAction(3, undefined, undefined);
        }
    }
    MissingComponentDialog {
        id: assistantDesktopOnlyDialog
        objectName: "assistant.desktopOnly"
        title: qsTr("AI assistant")
        // The web build's note (the owner, 2026-11-04): what the desktop app offers. It names only the providers
        // public builds offer (the bundled distribution policy).
        readonly property var publicProviders: ApplicationInfo.assistantPublicProviders
        readonly property string providerNames: publicProviders.length > 1 ? qsTr("%1 or %2").arg(publicProviders.slice(0, -1).join(", ")).arg(publicProviders[publicProviders.length - 1]) : publicProviders.length === 1 ? publicProviders[0] : ""
        message: ApplicationInfo.assistantBuilt ? ApplicationInfo.assistantUnavailableReason : qsTr("The AI assistant is available in the desktop app with your %1 account. Your plan's usage limits apply.").arg(providerNames)
        updatesText: qsTr("Open Updates in Preferences to add the AI assistant")
        updatesShown: ApplicationInfo.assistantBuilt && DesktopUpdates.managed
        downloadShown: !ApplicationInfo.assistantBuilt
    }

    // The assistant's panel, only in a build that carries the assistant (ADR-0023 §6): loaded by file name with its
    // required properties, so a build without the component still loads this window. `assistantPanel` keeps the name
    // the procedures resolve, as a var: null without the assistant.
    readonly property var assistantPanel: assistantPanelLoader.item
    readonly property bool assistantPanelVisible: assistantPanel ? assistantPanel.visible : false
    readonly property bool assistantPanelShown: assistantPanel ? assistantPanel.shown : false
    // A text field outside the chat that has the keyboard: the chat leaves it there unless the user opens the chat
    // (ADR-0108 §3). A field the chat comes to cover keeps it too, until the focus moves on.
    readonly property var focusedItem: activeFocusItem
    readonly property bool typingOutsideChat: focusedItem !== null && "cursorPosition" in focusedItem && !focusedItem.readOnly && assistantPanel !== null && !containsAssistantItem(assistantPanel.contentItem, focusedItem)
    // The chat's field the user writes in; the focus that leaves it because the chat closes changes nothing.
    property var messageField: null
    onFocusedItemChanged: {
        // Asked of the chat itself: what is bound to it may not have followed yet.
        const item = window.activeFocusItem;
        if (item !== null && "cursorPosition" in item && !item.readOnly && assistantPanel !== null && containsAssistantItem(assistantPanel.contentItem, item))
            messageField = item;
        else if (assistantPanel?.shown && !AppState.assistantAway)
            messageField = null;
    }
    property bool chatAsked: false  // the user's click on the toggle is opening or closing the chat
    property bool chatOpenedByUser: false
    property Item fieldInUse: null  // had the keyboard before the chat covered it
    Loader {
        id: assistantPanelLoader
        Component.onCompleted: {
            if (ApplicationInfo.assistantBuilt)
                setSource("Components/AssistantPanel.qml", {
                    assistant: Session.assistant,
                    toggleControl: assistantToggle
                });
        }
        onLoaded: {
            const panel = window.assistantPanel;
            panel.parent = assistantFallbackHost;
            panel.shown = Qt.binding(() => (Session.assistant.chatRevealRequested || Preferences.assistantShown && (!Session.assistant.showingActions || window.assistantManualPane) && !window.assistantManualTakeover) && window.assistantWorkflowPage !== null);
            // Under the window's questions the user answers while the assistant works (Close project, Save as): they are
            // centred over the sidebar, where the panel lies, and a panel raised after them covered their buttons.
            panel.z = Qt.binding(() => unsavedChanges.visible || saveAsChoice.visible ? -1 : 0);
            panel.focus = Qt.binding(() => window.chatAsked || !window.typingOutsideChat);
            panel.userTypes = Qt.binding(() => window.typingOutsideChat);
            panel.aboutToShow.connect(() => window.chatOpenedByUser = window.chatAsked);
            panel.aboutToHide.connect(() => {
                AppState.messageCut = !window.chatAsked && AppState.mover === null && window.messageField !== null && window.messageField.text !== "";
                window.messageField = null;
                if (window.chatAsked || !window.typingOutsideChat)
                    window.retireAssistantFocus();
            });
            // `opened` is the popup's state as well as its signal: watch the state.
            panel.openedChanged.connect(() => {
                if (panel.opened && (window.chatOpenedByUser || !window.typingOutsideChat))
                    panel.focusComposer();
            });
            panel.closed.connect(() => {
                window.restoreAssistantFocus();
                if (window.typingOutsideChat)
                    window.assistantFocusEpoch += 1;  // the restore that waits for the next turn of the loop gives up
            });
        }
    }

    Repeater {
        model: [false, true]
        delegate: Rectangle {
            required property bool modelData
            parent: window.contentItem
            visible: window.assistantPanelVisible && window.assistantWorkflowPage !== null
            x: Preferences.sideBarOnLeft ? 0 : window.contentItem.width - width
            y: modelData ? window.contentItem.height - EaStyle.Sizes.statusBarHeight : EaStyle.Sizes.appBarHeight - height
            width: window.activeAssistantHost ? window.activeAssistantHost.width : 0
            height: EaStyle.Sizes.borderThickness
            z: 100
            color: EaStyle.Colors.appBorder
        }
    }
    // Help and feedback, opened from anywhere through AppState (edi ADR-0063), and the popup offering a crashed run's log
    // to it (edi ADR-0062).
    FeedbackDialog {
        id: feedbackDialog

        roomWidth: window.width
    }
    // Opening Structure by its tab starts untitled work (edi ADR-0017 §13), which takes a moment: once the page stands
    // still, so that it slides in evenly, and not while it is being built, so that it stays. A page left before that
    // starts none.
    property bool workWanted: false
    Timer {
        interval: 50  // the slide's last step is drawn by then
        running: window.workWanted && !window.pagesSlide && structureLoader.status !== Loader.Loading
        onTriggered: {
            window.workWanted = false;
            ApplicationInfo.startUntitledOnProjectPage(EaGlobals.Vars.appBarCurrentIndex);
        }
    }
    // The run log's line for each page opened (edi ADR-0062).
    Connections {
        target: EaGlobals.Vars
        function onAppBarCurrentIndexChanged() {
            window.workWanted = EaGlobals.Vars.appBarCurrentIndex >= AppState.Page.Structure && Session.project === null;
            RunLog.note(`page: ${["home", "project", "structure", "experiment", "analysis", "report"][EaGlobals.Vars.appBarCurrentIndex] ?? EaGlobals.Vars.appBarCurrentIndex}`);
        }
    }
    Connections {
        target: AppState
        function onFeedbackRequested(kind, log) {
            feedbackDialog.openAs(kind, log);
        }
        function onCrashReported(log, text) {
            feedbackDialog.openAs("problem", log, text, []);
        }
        function onProblemReported(message, file) {
            feedbackDialog.openAs("problem", "", message, file === "" ? [] : [ApplicationInfo.fileAttachment(file, true)]);
        }
        function onTutorialRequested(tutorial) {
            tutorialPanel.start(tutorial);
        }
        function onWhatsNewRequested() {
            whatsNewDialog.open();
        }
    }
    // What's new (edi ADR-0067), also opened once by itself at the first start after an update.
    WhatsNewDialog {
        id: whatsNewDialog
    }
    CrashDialog {}
    // A running tutorial's steps (edi ADR-0064).
    TutorialPanel {
        id: tutorialPanel
        objectName: "tutorialPanel"
    }

    // Below the supported minimum, which only the browser's page can reach (the owner, 2026-10-25): the empty view's
    // background and a request for more room, over everything, dialogs included. Nothing beneath is torn down, so
    // growing the page back shows the same page, tab, selection and scroll position.
    Rectangle {
        objectName: "app.tooSmall"
        parent: Overlay.overlay
        anchors.fill: parent
        z: 1000000
        visible: window.width < AppSizes.minimumAppWidth || window.height < AppSizes.minimumAppHeight
        color: EaStyle.Colors.contentBackground

        // The content beneath takes no pointer input while it is hidden.
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.AllButtons
            onWheel: wheel => wheel.accepted = true
        }
        EmptyStateLabel {
            objectName: "app.tooSmall.text"
            anchors.centerIn: parent
            width: parent.width - 2 * EaStyle.Sizes.fontPixelSize
            text: qsTr("Increase the window size")
        }
    }

    // Saving (edi ADR-0017 §13): the core writes (Session.save / saveAs -> edi::save_project_as); a refusal
    // shows the core's message.
    function saveProject() {
        window.finishTyping();
        ApplicationInfo.saveCurrentProject();
    }
    // Save project as asks first, on every surface (edi ADR-0052 §6, §9). A browser that cannot write the disk offers
    // only a copy as a .zip download (owner, 2026-10-25).
    property string assistantSaveIntent: ""
    function saveProjectAs(intent = "") {
        ApplicationInfo.saveCurrentProjectAs(intent);
    }
    function finishAssistantSaveAs(target, zip, copy) {
        return ApplicationInfo.finishProjectSaveAs(target, zip, copy);
    }
    function cancelAssistantSaveAs() {
        ApplicationInfo.cancelProjectSaveAs();
    }
    Connections {
        target: Session
        function onAssistantSaveAsRequested(intent) {
            window.saveProjectAs(intent);
        }
    }

    // The sidebar's width follows the window smoothly (AppSizes.sideBarWidthFor; ADR-0103 decision 3); below
    // AppSizes.switchWidth it has the window's full width, shown instead of the main view (WorkflowPage).
    Binding {
        target: AppSizes
        property: "appWidth"
        value: window.width
    }
    Binding {
        target: AppState
        property: "assistantActs"
        value: ApplicationInfo.assistantAvailable && window.assistantWorkflowPage !== null && Session.assistant.showingActions
    }
    Binding {
        target: AppState
        property: "assistantOpen"
        value: ApplicationInfo.assistantAvailable && window.assistantWorkflowPage !== null && window.assistantPanelShown
    }
    Binding {
        target: AppState
        property: "assistantLeaves"
        value: window.assistantPanelVisible && (!window.assistantPanelShown || AppState.assistantAway)
    }
    Binding {
        target: AppState
        property: "typedIn"
        value: window.textFocused && window.activeFocusItem.visible && !window.activeFocusItem.readOnly ? window.activeFocusItem : null
    }
    // A side that goes out of sight keeps what is typed there (AppState.holdTyping) and gives up the focus, which
    // would otherwise stay with a control nobody sees; Tab goes on from the button that shows the side again. Under an
    // assistant that opened by itself the field keeps the focus (ADR-0108 §3).
    function leaveHiddenSide(): void {
        if (!AppState.assistantInFront)
            AppState.covered = null;
        const item = window.activeFocusItem;
        if (item === null)
            return;
        const side = AppState.sideOf(item);
        if (side === "side" ? AppState.sideUsable : side !== "main" || AppState.mainShown)
            return;
        if (AppState.underAssistant(item) && !window.chatAsked && AppState.typedIn === item) {
            if (AppState.covered !== item)
                AppState.cover(item);
            return;
        }
        AppState.holdTyping(item);
        if (side === "main" || !AppState.sideShown)
            sideBarToggle.forceActiveFocus();
    }
    Connections {
        target: AppState
        function onSideUsableChanged() {
            window.leaveHiddenSide();
        }
        function onMainShownChanged() {
            window.leaveHiddenSide();
        }
        function onAssistantActsChanged() {
            window.leaveHiddenSide();
        }
        // A fit that starts makes the field read-only.
        function onTypedInChanged() {
            if (AppState.typedIn === null)
                window.leaveHiddenSide();
        }
    }
    onAssistantCurrentPageChanged: Qt.callLater(AppState.giveBackTyping)
    // Every press, before it closes the menu a value is typed into (ApplicationInfo). On one of the two buttons the text
    // is kept, and given back if the press hides nothing.
    function pressedAt(x: real, y: real): void {
        const over = button => button.visible && button.contains(button.mapFromItem(null, x, y));
        secondPress.stop();
        AppState.pressed = true;
        secondPress.holds = over(sideBarToggle) || over(assistantToggle);
        if (secondPress.holds)
            AppState.holdTyping(window.activeFocusItem);
    }
    function pressEnded(key: bool): void {
        if (!key)
            AppState.messageCut = false;
        // These two hold the text again at a second press.
        secondPress.interval = secondPress.holds ? 0 : key ? Qt.styleHints.keyboardInputInterval : Qt.styleHints.mouseDoubleClickInterval;
        secondPress.restart();
    }
    // The second press of a double click, or the next key, would enter a text that came back in between. The platform's
    // own times; only the text waits for them.
    Timer {
        id: secondPress
        property bool holds: false
        onTriggered: {
            AppState.pressed = false;
            AppState.giveBackTyping();
        }
    }
    // The width steps as last measured, so a chosen width mode holds before any project's table is laid out, and kept
    // whenever a table notes them again (the owner, 2026-11-22).
    function restoreSideBarSteps(): void {
        if (Preferences.sideBarStepBounds > 0 && AppSizes.sideBarSteps.bounds === undefined)
            AppSizes.sideBarSteps = {
                "bounds": Preferences.sideBarStepBounds,
                "values": Preferences.sideBarStepValues,
                "compact": Preferences.sideBarStepCompact
            };
    }
    Connections {
        target: AppSizes
        function onSideBarStepsChanged() {
            const steps = AppSizes.sideBarSteps;
            if (steps.bounds === undefined)
                return;
            Preferences.sideBarStepBounds = steps.bounds;
            Preferences.sideBarStepValues = steps.values;
            Preferences.sideBarStepCompact = steps.compact;
        }
    }
    // The Parameters table shows the Shared column in the Joint and Parametric modes (as ParametersGroup.sharedShown),
    // and the sidebar's Auto and Full widths make room for it.
    Binding {
        target: AppSizes
        property: "sharedColumnShown"
        value: Session.project !== null && Session.project.fit.measured && Session.project.analysis !== null && Session.project.analysis.fittingMode === "joint"
    }
    // Full's fixed width, edi main's rule: from the window's edge to the Experiment button's centre in the top bar.
    Binding {
        target: AppSizes
        property: "sideBarMainWidth"
        value: Math.round(window.width - (window.appBarCentralTabs.x + window.appBarCentralTabs.leftPadding + experimentTab.x + experimentTab.width / 2))
    }
    Binding {
        target: EaStyle.Sizes
        property: "sideBarWidth"
        value: AppSizes.oneSide ? Math.round(AppSizes.appWidth) : AppSizes.sideBarWidthChosen(AppSizes.appWidth, Preferences.sideBarWidthMode, Preferences.sideBarManualWidth)
    }

    Shortcut {
        sequences: [StandardKey.Save]
        onActivated: window.saveProject()
    }
    // Why Undo and Redo wait: a fit, a save or a dataset being read.
    readonly property string undoBlocked: Session.project !== null ? Session.project.undoBlocked : ""
    // Not while a text field has the focus: it keeps its own undo.
    readonly property bool textFocused: window.activeFocusItem !== null && "cursorPosition" in window.activeFocusItem
    // A field commits its text on Return or when the focus leaves it. A save and the unsaved-changes question need the
    // text now, so the focus leaves the field and comes back to it, for the typing to go on. Not during a save, when the
    // project would refuse the text.
    property Item typedField: null  // a property, as it turns null if the commit rebuilds the field's row
    function finishTyping(): void {
        AppState.takeHeldTyping();
        AppState.finishDescription();
        if (!window.textFocused || Session.project === null || Session.project.saving)
            return;
        // Under the assistant nobody sees the text or that its value changed meanwhile.
        const item = window.activeFocusItem;
        if (item === AppState.covered && AppState.underAssistant(item) && !Object.is(AppState.coveredValue, AppState.valueOf(item)))
            return;
        window.typedField = item;
        AppState.takingTyped = true;
        window.typedField.focus = false;
        AppState.takingTyped = false;
        window.typedField?.forceActiveFocus();
        window.typedField = null;
    }
    Shortcut {
        sequences: [StandardKey.Undo]
        enabled: !window.textFocused && window.undoBlocked === "" && Session.project !== null && Session.project.canUndo
        onActivated: Session.project.undo()
    }
    Shortcut {
        sequences: [StandardKey.Redo]
        enabled: !window.textFocused && window.undoBlocked === "" && Session.project !== null && Session.project.canRedo
        onActivated: Session.project.redo()
    }
    // A browser file chooser asked for after the user's click has passed waits for a click of its own
    // (WebStorage.onClick): this asks for it, and its OK opens the chooser inside that click.
    Connections {
        target: WebStorage
        function onClickNeeded(what) {
            clickNeededDialog.what = what;
            Qt.callLater(() => clickNeededDialog.open());
        }
    }
    AppDialog {
        id: clickNeededDialog
        objectName: "clickNeeded"
        property string what: ""
        parent: Overlay.overlay
        modal: true
        enterAccepts: true
        title: qsTr("Ready")
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentWidth: AppSizes.messagesDialogContentWidth
        onAccepted: WebStorage.clicked()
        onRejected: WebStorage.declineClick()
        EaElements.Label {
            width: clickNeededDialog.contentWidth
            wrapMode: Text.Wrap
            text: clickNeededDialog.what
        }
    }
    Shortcut {
        sequences: ["Ctrl+Shift+S"]
        // As the Save menu's EasyDiffraction folder entry, or a .zip copy where the browser writes no folder.
        onActivated: saveAsChoice.saveWith(false, false)
    }
    Connections {
        target: AppState
        function onSaveAsRequested() {
            saveAsChoice.saveWith(false, false);
        }
        function onSaveAsFormatRequested(zip, copy) {
            saveAsChoice.saveWith(zip, copy);
        }
        function onSaveAsNexusRequested(copy) {
            saveAsChoice.saveWith(true, copy, true);
        }
        // Once unsaved changes are dealt with (saved, discarded or none), the chooser: here, since a discard closes the
        // project and the page that asked is rebuilt. In the browser, its own chooser.
        function onOpenProjectRequested(zip) {
            const tutorialRun = tutorialPanel.ownsProjectChooser(zip) ? tutorialPanel.run : -1;
            const browserGuard = WebFiles.available ? tutorialPanel.browserChooserGuard(zip) : null;
            // In the browser the project is picked on this click, which its picker needs, and opens once the changes
            // are dealt with.
            if (WebFiles.available && browserGuard === null && tutorialRun < 0) {
                Session.pickWebProject(zip ? "file" : "folder", pick => AppState.afterChanges(() => Session.openPickedWebProject(pick), () => Session.dropPickedWebProject(pick)));
                return;
            }
            const choose = () => {
                if (WebFiles.available) {
                    const kind = zip ? "file" : "folder";
                    if (browserGuard !== null)
                        Session.openWebProject(kind, browserGuard);
                    else
                        Session.openWebProject(kind);
                } else {
                    const dialog = zip ? openZipDialog : openFolderDialog;
                    dialog.tutorialRun = tutorialRun;
                    Qt.callLater(() => dialog.open());
                }
            };
            if (tutorialRun >= 0)
                choose();
            else
                AppState.afterChanges(choose);
        }
        function onImportProjectRequested(importer) {
            AppState.afterChanges(() => {
                if (WebFiles.available) {
                    Session.expectImport(WebFiles.openFiles(importer.webAccept, importer.webSeveral), importer.program);
                    return;
                }
                importDialog.importer = importer;
                Qt.callLater(() => importDialog.open());
            });
        }
    }

    // Unsaved changes are saved or discarded before the project is replaced, closed or the app quits (edi ADR-0052): a
    // project's temporary folder goes with it.
    property bool quitting: false
    onClosing: close => {
        window.finishTyping();
        window.storeGeometry(true);
        ApplicationInfo.projectWindowClosing(close);
    }
    Connections {
        target: AppState
        function onBeforeChanges() {
            window.finishTyping();
        }
        function onChangesQuestion(action, abandoned) {
            ApplicationInfo.projectChangesQuestion(action, abandoned);
        }
        function onCloseQuestion(action, abandoned, closing) {
            ApplicationInfo.projectChangesQuestion(action, abandoned, false, closing);
        }
        // The same question about the user's own project while a tutorial holds it aside (edi ADR-0064).
        function onSetAsideChangesQuestion(action) {
            ApplicationInfo.projectChangesQuestion(action, null, true);
        }
    }
    AppDialog {
        id: unsavedChanges
        objectName: "unsavedChanges"
        property var action: null
        property var abandoned: null
        property var nativeCreation: null
        onOpened: ApplicationInfo.unsavedProjectOpened()
        function abandonAction() {
            ApplicationInfo.abandonUnsavedProjectAction();
        }
        onRejected: abandonAction()
        // The assistant closes a saved project: nothing to save, only Close project or Cancel.
        property bool saved: false
        property string closing: ""
        title: saved ? qsTr("Close the project?") : qsTr("Save the changes?")
        standardButtons: saved ? Dialog.Yes | Dialog.Cancel : Dialog.Save | Dialog.Discard | Dialog.Cancel
        // The project this question is about (Session.projectGeneration): its answers act only while it is the open one.
        property real ownerGeneration: -1
        // The tutorial is bringing its own project back to answer this question (ApplicationInfo.retireProjectAsks).
        property bool restoring: false
        onAboutToShow: {
            ownerGeneration = Session.projectGeneration();
            const yes = standardButton(Dialog.Yes) as EaElements.Button;
            if (yes !== null) {
                yes.text = qsTr("Close project");
                yes.objectName = "unsavedChanges.close";
                yes.fontIcon = "ed:close";
            }
            const save = standardButton(Dialog.Save) as EaElements.Button;
            if (save !== null)
                save.fontIcon = "ed:save";
        }
        // Name the existing visible controls, as Save as names its real native OK button.
        Binding {
            target: unsavedChanges.opened ? unsavedChanges.header : null
            when: target !== null
            property: "objectName"
            value: "unsavedChanges.title"
        }
        Binding {
            target: unsavedChanges.opened ? unsavedChanges.standardButton(Dialog.Discard) : null
            when: target !== null
            property: "objectName"
            value: "unsavedChanges.discard"
        }
        Binding {
            target: unsavedChanges.opened ? unsavedChanges.standardButton(Dialog.Save) : null
            when: target !== null
            property: "objectName"
            value: "unsavedChanges.save"
        }
        Binding {
            target: unsavedChanges.opened ? unsavedChanges.standardButton(Dialog.Cancel) : null
            when: target !== null
            property: "objectName"
            value: "unsavedChanges.cancel"
        }
        // As wide as its line (owner, 2026-10-25).
        contentWidth: unsavedRow.implicitWidth
        contentHeight: unsavedRow.implicitHeight
        // Save writes in place; a project with nowhere to write yet opens Save as, and the action waits for the user to
        // ask again. In the web app the place is written after Save returns: the action waits until it is, and is
        // dropped if it is not (the window says why).
        property var afterSave: null
        // The question is about the user's own project, which a tutorial holds aside: Save and Discard first bring it
        // back and end the tutorial, on the next turn; Cancel leaves the tutorial running.
        property bool setAside: false
        property var afterSaveAbandoned: null
        // A guard Save on untitled work (ADR-0100): the waiting action runs only when that operation is saved.
        property var untitledId: 0
        property var untitledAction: null
        property var untitledAbandoned: null
        // The project the guard asked about: the action runs only while it is still the open one.
        property var untitledProject: null
        onAccepted: ApplicationInfo.acceptUnsavedProject()

        Connections {
            target: Session
            function onWebSaveFinished(saved) {
                ApplicationInfo.projectWebSaveFinished(saved);
            }
            function onDeferredSaveSettled(saved) {
                ApplicationInfo.projectDeferredSaveSettled(saved);
            }
            function onUntitledSettled(id, state) {
                ApplicationInfo.projectUntitledSettled(id, state);
            }
        }
        onDiscarded: ApplicationInfo.discardUnsavedProject()

        // The app's warning icon, then the project's name in bold (owner, 2026-10-25).
        Row {
            id: unsavedRow
            spacing: EaStyle.Sizes.fontPixelSize * 0.5

            EaElements.Label {
                anchors.verticalCenter: parent.verticalCenter
                readonly property var resolvedIcon: EaStyle.Fonts.icon("ed:messages")
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                color: EaStyle.Colors.orange
                text: resolvedIcon.text
            }
            EaElements.Label {
                id: unsavedText
                anchors.verticalCenter: parent.verticalCenter
                textFormat: Text.StyledText
                text: ApplicationInfo.windowUnsavedText()
            }
        }
    }

    // The copies of untitled projects edi stopped before saving, offered once the window shows and the start's intro is
    // over.
    RecoveryDialog {
        waiting: !window.visible || homeIntro.running || homeIntro.pending
    }

    // Save as (edi ADR-0052): the format and whether to keep working where the project is (a copy) come from Get
    // started's Save menu (saveWith), then the system's dialog for the folder or the .zip. The dialog itself opens only
    // for the assistant's delegated save, which presses its OK.
    AppDialog {
        id: saveAsChoice
        objectName: "saveAs.choice"
        onRejected: {
            Session.setNextSaveData("");
            window.cancelAssistantSaveAs();
        }
        enterAccepts: true
        property bool zip: false
        // A NeXus file (.h5, edi ADR-0130): one file like the .zip, through the same chooser.
        property bool h5: false
        property bool copy: false
        // Measured data (edi ADR-0088 point 5): for a project that reads data from outside its folder, copied into the
        // project or kept linked, preset from Data on save.
        property bool linkedData: false
        property string dataChoice: "copy"
        readonly property Item nativeAcceptButton: opened ? standardButton(Dialog.Ok) : null
        onOpened: ApplicationInfo.windowSaveChoiceOpened()
        // A browser without the File System Access API writes no folder and moves no project onto the disk: a copy
        // as a .zip download is all it offers.
        readonly property bool diskWritable: !WebFiles.available || WebStorage.diskAccess
        title: qsTr("Save project as")
        standardButtons: Dialog.Ok | Dialog.Cancel
        // As wide as its content (the owner, 2026-12-21; it was at least half the usual width).
        contentWidth: saveAsChoiceColumn.implicitWidth
        contentHeight: saveAsChoiceColumn.implicitHeight
        onAboutToShow: {
            h5 = false;
            linkedData = Session.project !== null && Session.project.hasLinkedData();
            dataChoice = Session.project !== null ? Session.project.presetSaveData() : "copy";
            ApplicationInfo.prepareProjectSaveChoice();
        }
        onAccepted: {
            Session.setNextSaveData(linkedData ? dataChoice : "");
            const request = WebFiles.available ? tutorialPanel.browserSaveRequest() : null;
            ApplicationInfo.acceptProjectSaveChoice(request?.ownsSave, request?.downloadName ?? "");
        }
        // The format and copy chosen from the Project group's Save menu: the same save as this dialog's OK, without asking
        // again. Linked measured data follows Data on save's preset.
        function saveWith(asZip, asCopy, asH5 = false) {
            if (Session.project === null)
                return;
            window.finishTyping();
            window.assistantSaveIntent = "";
            linkedData = Session.project.hasLinkedData();
            dataChoice = Session.project.presetSaveData();
            zip = asZip || !diskWritable;
            h5 = asH5;
            copy = asCopy || !diskWritable;
            accept();
        }

        Column {
            id: saveAsChoiceColumn
            objectName: "project.saveChoice"

            // Folder, Zip archive and NeXus file: one group, rows closer than the usual spacing, no heading (owner, 2026-10-25).
            // A disabled button takes no hover, so its tooltip comes from the item around it.
            Item {
                implicitWidth: saveAsFolder.implicitWidth
                implicitHeight: saveAsFolder.implicitHeight

                ChoiceRadioButton {
                    id: saveAsFolder
                    objectName: "saveAs.folder"
                    enabled: saveAsChoice.diskWritable
                    text: qsTr("Folder")
                    checked: !saveAsChoice.zip
                    onClicked: {
                        saveAsChoice.zip = false;
                        saveAsChoice.h5 = false;
                    }
                }
                HoverHandler {
                    id: saveAsFolderHover
                }
                EaElements.ToolTip {
                    Component.onCompleted: contentItem.objectName = "saveAs.folderTooltip"
                    text: saveAsChoice.diskWritable ? "" : qsTr("This browser cannot write a folder on your disk; Chrome and Edge can")
                    requested: saveAsFolderHover.hovered
                }
            }
            ChoiceRadioButton {
                objectName: "saveAs.zip"
                text: qsTr("Zip archive")
                checked: saveAsChoice.zip && !saveAsChoice.h5
                onClicked: {
                    saveAsChoice.zip = true;
                    saveAsChoice.h5 = false;
                }
            }
            ChoiceRadioButton {
                objectName: "saveAs.h5"
                text: qsTr("NeXus file (.h5)")
                checked: saveAsChoice.h5
                onClicked: {
                    saveAsChoice.zip = true;
                    saveAsChoice.h5 = true;
                }
            }
            // Set apart from the format.
            Item {
                width: 1
                height: EaStyle.Sizes.fontPixelSize
            }
            Row {
                EaElements.CheckBox {
                    objectName: "saveAs.copy"
                    enabled: saveAsChoice.diskWritable
                    text: qsTr("Stay in this project")
                    checked: saveAsChoice.copy
                    onToggled: saveAsChoice.copy = checked
                    Accessible.description: saveAsCopyHint.text
                    // The check box draws the app's tooltip from this text itself.
                    ToolTip.text: qsTr("Write the project there and keep working where it is")
                }
                EaElements.Label {
                    id: saveAsCopyHint
                    objectName: "saveAs.copy.hint"
                    Accessible.ignored: true
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                    color: EaStyle.Colors.textSecondary
                    text: qsTr("save a copy")
                }
            }
            Item {
                width: 1
                height: EaStyle.Sizes.fontPixelSize
                visible: saveAsChoice.linkedData
            }
            EaElements.Label {
                visible: saveAsChoice.linkedData
                text: Session.categoryTitle("data")
            }
            ChoiceRadioButton {
                objectName: "saveAs.dataCopy"
                visible: saveAsChoice.linkedData
                text: qsTr("Copy into the project")
                checked: saveAsChoice.dataChoice === "copy"
                onClicked: saveAsChoice.dataChoice = "copy"
            }
            ChoiceRadioButton {
                objectName: "saveAs.dataLinked"
                visible: saveAsChoice.linkedData
                text: qsTr("Keep linked")
                checked: saveAsChoice.dataChoice === "linked"
                onClicked: saveAsChoice.dataChoice = "linked"
            }
        }
    }

    // Open project's and Import's choosers (the Project group's Load menu), both opening where one was last chosen. The
    // project read replaces the current one on the next turn.
    function openChosenProject(location, tutorialRun, zip) {
        if (tutorialRun < 0 || (tutorialPanel.run === tutorialRun && tutorialPanel.ownsProjectChooser(zip)))
            return Session.openProject(location);
        return false;
    }

    FolderDialog {
        id: openFolderDialog
        objectName: "project.openFolderChooser"
        property int tutorialRun: -1
        title: qsTr("Open an edi project folder")
        acceptLabel: qsTr("Open")
        currentFolder: DialogFolders.folder("openProject", "")
        onAccepted: {
            DialogFolders.remember("openProject", selectedFolder);
            Qt.callLater(window.openChosenProject, selectedFolder, tutorialRun, false);
        }
    }
    FileDialog {
        id: openZipDialog
        objectName: "project.openZipChooser"
        property int tutorialRun: -1
        title: qsTr("Open an edi project archive")
        nameFilters: [qsTr("edi project archives (*.zip *.h5)")]
        currentFolder: DialogFolders.folder("openProject", "")
        onAccepted: {
            DialogFolders.remember("openProject", selectedFile);
            Qt.callLater(window.openChosenProject, selectedFile, tutorialRun, true);
        }
    }
    // An import opens as a new, unsaved project, as Open does.
    FileDialog {
        id: importDialog
        property var importer: null
        title: importer !== null ? qsTr("Import a %1 project").arg(importer.program) : ""
        nameFilters: importer !== null ? [importer.nameFilter] : []
        currentFolder: DialogFolders.folder("importProject", "")
        onAccepted: {
            DialogFolders.remember("importProject", selectedFile);
            Qt.callLater(Session.openProject, selectedFile);
        }
    }

    // The project's folder by its name, as a file is named: the dialog is filled with the project's own name, in the
    // folder it is in (owner, 2026-10-25); the folder is made if it is new.
    FileDialog {
        id: saveFolder
        // Its Save as (Session.beginSaveAs): an answer after that one ended is ignored.
        property int request: 0
        onRejected: {
            if (Session.cancelSaveAs(request))
                window.cancelAssistantSaveAs();
        }
        // In the folder a project was last saved to, unless the assistant chose the place (the owner, 2026-11-17).
        function openAt(target) {
            ApplicationInfo.openProjectSavePicker(window.assistantSaveIntent === "" ? DialogFolders.retarget("saveProject", target) : target);
        }
        title: saveAsChoice.copy ? qsTr("Save a copy of the project as a folder") : qsTr("Save the project as a folder")
        fileMode: FileDialog.SaveFile
        // An existing folder is refused by edi, except the project's own, which is a Save (ADR-0052).
        options: FileDialog.DontConfirmOverwrite
        acceptLabel: qsTr("Save")
        onAccepted: {
            if (!Session.saveAsCurrent(request))
                return;
            DialogFolders.remember("saveProject", selectedFile);
            ApplicationInfo.acceptProjectSavePicker(false);
        }
    }

    FileDialog {
        id: saveZip
        objectName: "project.saveZipChooser"
        // Its Save as (Session.beginSaveAs): an answer after that one ended is ignored.
        property int request: 0
        onRejected: {
            if (Session.cancelSaveAs(request))
                window.cancelAssistantSaveAs();
        }
        // In the folder a project was last saved to, unless the assistant chose the place (the owner, 2026-11-17).
        function openAt(target) {
            let place = window.assistantSaveIntent === "" ? DialogFolders.retarget("saveProject", target) : target;
            if (saveAsChoice.h5)
                place = place.toString().replace(/\.zip$/, ".h5");
            selectedNameFilter.index = 0;  // the format asked for, not the one last looked through
            ApplicationInfo.openProjectSavePicker(place);
        }
        title: saveAsChoice.copy ? qsTr("Save a copy of the project as one file") : qsTr("Save the project as one file")
        fileMode: FileDialog.SaveFile
        // The system asks before a file is replaced. No defaultSuffix: some systems add it after asking, so the ending
        // is added in Session.answerSaveAs, and edi asks about the file it then names (ADR-0052).
        readonly property string ending: selectedNameFilter.extensions[0] ?? (saveAsChoice.h5 ? "h5" : "zip")
        nameFilters: saveAsChoice.h5 ? [qsTr("NeXus projects (*.h5)"), qsTr("Zip archives (*.zip)")] : [qsTr("Zip archives (*.zip)"), qsTr("NeXus projects (*.h5)")]
        acceptLabel: qsTr("Save")
        onAccepted: {
            if (!Session.saveAsCurrent(request))
                return;
            DialogFolders.remember("saveProject", selectedFile);
            ApplicationInfo.acceptProjectSavePicker(true);
        }
    }
    ReplaceProjectDialog {
        id: saveReplace
        objectName: "saveAs.replace"
        property int request: 0
        onAccepted: {
            if (Session.saveAsCurrent(request))
                ApplicationInfo.finishProjectSavePicker();
        }
        onRejected: {
            if (Session.cancelSaveAs(request))
                window.cancelAssistantSaveAs();
        }
    }

    // A folder, a project.edi or a .zip dropped on the window opens it (edi ADR-0052); a CIF or magnetic CIF is loaded
    // as a structure into the open project.
    // Not while Help and feedback is open: a file dropped there is an attachment (FeedbackDialog.qml).
    DropArea {
        objectName: "window.projectDrop"
        anchors.fill: parent
        enabled: !feedbackDialog.visible
        onDropped: drop => ApplicationInfo.dropProject(drop)
    }

    // The browser's file access: an archive that could not be opened or a project not packed.
    Connections {
        target: WebFiles
        function onFailed(request, message) {
            ApplicationInfo.windowFailure(0, message);
        }
        function onFilesOpened(request, files) {
            Session.importUploaded(request, files);
        }
    }
    // The web app's saves (edi ADR-0052 §9): where the project went, and what a failed write says.
    Connections {
        target: Session
        // The first save of a project into the browser's storage warns in a dialog, later ones in the short notice
        // (owner, 2026-10-25).
        function onWebSaved(kind) {
            ApplicationInfo.windowWebSaved(kind);
        }
        function onWebStorageUnavailable() {
            ApplicationInfo.windowStorageUnavailable();
        }
        // Handed to the browser, which may still ask whether to allow it: never "downloaded". Replacing the original
        // is said only for a project opened from a file (owner, 2026-10-25).
        function onWebDownloaded(name, fromFile) {
            ApplicationInfo.windowWebDownloaded(name, fromFile);
        }
        function onWebSaveFailed(message, details) {
            ApplicationInfo.windowFailure(5, message, details);
        }
    }
    // Where a save into the browser's storage leaves the project: kept there, which the browser may clear, or, where it
    // keeps nothing, only in this tab. Save project as… is the way onto the disk.
    AppDialog {
        id: browserSaved
        objectName: "webStorageWarning"
        enterAccepts: true
        property var warnedFor: null
        property bool kept: true
        parent: Overlay.overlay
        title: kept ? qsTr("Saved in this browser only") : qsTr("Not saved")
        standardButtons: Dialog.Apply | Dialog.Ok
        // The icon, the gap and the text's natural width.
        contentWidth: AppSizes.fittedWidth([browserSavedIcon.implicitWidth + browserSavedRow.spacing + browserSavedText.implicitWidth])
        contentHeight: browserSavedRow.implicitHeight
        Component.onCompleted: ApplicationInfo.windowBrowserWarningReady()
        onApplied: ApplicationInfo.windowBrowserWarningApplied()

        Row {
            id: browserSavedRow
            spacing: EaStyle.Sizes.fontPixelSize * 0.5

            // Centred on the text, however many lines it wraps to (owner, 2026-10-25).
            EaElements.Label {
                id: browserSavedIcon
                objectName: "webStorageWarning.icon"
                anchors.verticalCenter: parent.verticalCenter
                readonly property var resolvedIcon: EaStyle.Fonts.icon("ed:messages")
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                color: EaStyle.Colors.orange
                text: resolvedIcon.text
            }
            EaElements.Label {
                id: browserSavedText
                objectName: "webStorageWarning.text"
                width: browserSaved.contentWidth - x
                wrapMode: Text.Wrap
                // The way out in bold (owner, 2026-10-25).
                textFormat: Text.StyledText
                text: browserSaved.kept ? qsTr("Saved in this browser only. The browser may clear what it keeps; use <b>Save project as…</b> to keep a copy on your disk.") : qsTr("This browser keeps nothing for the app here (a private window, for example), so the project is only in this tab. Use <b>Save project as…</b> to keep it on your disk.")
            }
        }
    }

    // A saved report says so in the short notice below, with the files and their folder (the owner, 2026-11-10).
    Connections {
        target: Session.project ? Session.project.report : null
        function onSaved(location) {
            const files = location.split(", ");
            const names = files.map(file => file.substring(file.lastIndexOf("/") + 1)).join(", ");
            const folder = files[0].substring(0, files[0].lastIndexOf("/"));
            webNotice.show(WebFiles.available ? qsTr("Report saved: %1, handed to the browser to download.").arg(names) : qsTr("Report saved: %1, in %2").arg(names).arg(ApplicationInfo.shownLocalPath(folder)));
        }
    }
    // A short notice at the foot of the window, gone after a few seconds or on a click.
    Popup {
        id: webNotice
        objectName: "webNotice"
        property string text
        function show(message) {
            ApplicationInfo.windowNotice(message);
        }
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: parent.height - height - EaStyle.Sizes.fontPixelSize * 3
        width: Math.min(parent.width - EaStyle.Sizes.fontPixelSize * 4, EaStyle.Sizes.fontPixelSize * 40)
        padding: EaStyle.Sizes.fontPixelSize
        closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
        background: Rectangle {
            color: EaStyle.Colors.dialogBackground
            border.color: EaStyle.Colors.appBarBorder
            radius: 2
        }
        contentItem: EaElements.Label {
            objectName: "webNotice.text"
            wrapMode: Text.Wrap
            text: webNotice.text
        }
        Timer {
            id: webNoticeTimer
            interval: 8000
            onTriggered: webNotice.close()
        }
    }
    ErrorDialog {
        id: webFilesError
        objectName: "webFiles.error"
        title: qsTr("The browser could not use the file")
    }

    // A created project that could not be saved at its location stays open, unsaved; this says why. Here, not on the
    // Project page, which the new project replaces.
    Connections {
        target: AppState
        function onCreateFailed() {
            createError.present();
        }
    }
    ErrorDialog {
        id: createError
        objectName: "create.error"
        title: qsTr("The project was not saved")
        message: Session.lastError
    }

    // A change a page could not make, in plain words; the Messages center keeps it too (the owner, 2026-11-19).
    Connections {
        target: Session
        function onRefused(message) {
            refusalError.message = message;
            refusalError.present();
        }
    }
    ErrorDialog {
        id: refusalError
        objectName: "change.error"
        title: qsTr("The change was not made")
    }

    ErrorDialog {
        id: saveError
        objectName: "save.error"
        title: qsTr("The project was not saved")
        message: Session.lastError
    }

    // A save asks first (edi ADR-0069): above 100 MB, or with the project set to ask, the user chooses whether a scan's
    // linked files go with it (the owner, 2026-11-04). The answer names the question it answers.
    AppDialog {
        id: saveData
        objectName: "save.dataChoice"
        property int request: 0
        property real bytes: 0
        property int files: 0
        property bool large: false
        property bool linked: false
        title: saveData.linked ? qsTr("Linked data") : qsTr("Large save")
        contentWidth: AppSizes.fittedWidth([saveDataText])
        contentHeight: saveDataText.implicitHeight
        onRejected: Session.answerSaveData(saveData.request, "cancel")

        EaElements.Label {
            id: saveDataText
            width: saveData.contentWidth
            wrapMode: Text.Wrap
            text: !saveData.linked ? qsTr("This save writes %1 (%2 files).").arg(Qt.locale("C").formattedDataSize(saveData.bytes)).arg(saveData.files) : saveData.large ? qsTr("This save writes %1 (%2 files). Keep the data linked instead?").arg(Qt.locale("C").formattedDataSize(saveData.bytes)).arg(saveData.files) : qsTr("This save writes %1 (%2 files) with the linked data. Copy the data into the project?").arg(Qt.locale("C").formattedDataSize(saveData.bytes)).arg(saveData.files)
        }
        // One role keeps the buttons in the order written: Cancel first and the save last, as in every dialog; an accept
        // role would also take the focus.
        footer: EaElements.DialogButtonBox {
            EaElements.Button {
                objectName: "save.dataChoice.cancel"
                fontIcon: "ed:close"
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: saveData.reject()
            }
            EaElements.Button {
                objectName: "save.dataChoice.linked"
                visible: saveData.linked
                fontIcon: "ed:link-or-open-a-url"
                text: qsTr("Keep linked")
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: {
                    saveData.close();
                    Session.answerSaveData(saveData.request, "linked");
                }
            }
            EaElements.Button {
                objectName: "save.dataChoice.copy"
                fontIcon: !saveData.linked ? "ed:save" : "ed:data-on-save"
                text: !saveData.linked ? qsTr("Save") : saveData.large ? qsTr("Copy anyway") : qsTr("Copy")
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: {
                    saveData.close();
                    Session.answerSaveData(saveData.request, "copy");
                }
            }
        }
    }
    // Another program changed the project's files, or its archive holds files that are not the project's (edi ADR-0137):
    // only the user decides whether a save goes over them.
    AppDialog {
        id: saveOverwrite
        objectName: "save.overwrite"
        property int request: 0
        property string found: ""
        title: qsTr("Save over other files?")
        contentWidth: AppSizes.fittedWidth([saveOverwriteText])
        contentHeight: saveOverwriteText.implicitHeight
        onRejected: Session.answerSaveOverwrite(saveOverwrite.request, false)

        EaElements.Label {
            id: saveOverwriteText
            objectName: "save.overwrite.text"
            width: saveOverwrite.contentWidth
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: saveOverwrite.found + "\n" + qsTr("Save as… keeps both, under another name. Overwrite keeps only the project as you see it.")
        }
        footer: EaElements.DialogButtonBox {
            EaElements.Button {
                objectName: "save.overwrite.cancel"
                fontIcon: "ed:close"
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: saveOverwrite.reject()
            }
            EaElements.Button {
                objectName: "save.overwrite.saveAs"
                fontIcon: "ed:save-project-as"
                text: qsTr("Save as…")
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: {
                    saveOverwrite.reject();
                    Qt.callLater(() => window.saveProjectAs());
                }
            }
            EaElements.Button {
                objectName: "save.overwrite.overwrite"
                fontIcon: "ed:save"
                text: qsTr("Overwrite")
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: {
                    saveOverwrite.close();
                    Session.answerSaveOverwrite(saveOverwrite.request, true);
                }
            }
        }
    }
    Connections {
        target: Session
        function onSaveOverwriteNeeded(request, text) {
            saveOverwrite.request = request;
            saveOverwrite.found = text;
            saveOverwrite.open();
        }
        function onSaveDataChoiceNeeded(request, bytes, files, large, linked) {
            saveData.request = request;
            saveData.linked = linked;
            saveData.bytes = bytes;
            saveData.files = files;
            saveData.large = large;
            saveData.open();
        }
    }

    // A fit's end: its results in diffraction-lib's table, or why it was refused.
    FitResultsDialog {
        id: fitResults
    }
    // Loading measured data: the values the file cannot supply and the automatic starting steps (edi ADR-0126).
    DataLoadOptionsDialog {
        id: dataLoadOptions
    }
    ErrorDialog {
        id: fitError
        objectName: "fit.error"
        title: qsTr("The fit did not run")
    }
    // A refused open (a project, an example) or a refused change of the project (a load of experiments, a structure
    // or data, …) always says why: never a silent no-op (the owner, 2026-10-11).
    ErrorDialog {
        id: refusal
        objectName: "refusal.dialog"
    }
    // An error nothing else caught, from the application's event loop: said, never a silent close.
    Connections {
        target: RunLog
        function onErrorCaught(message) {
            refusal.show(qsTr("Something went wrong"), message, "");
        }
    }
    Connections {
        target: Session
        function onProjectChanged() {
            window.assistantEmptyManualTakeover = false;
        }
        function onLoadFailed(message, file) {
            // The project member edi could not read goes with the problem when the user sends it.
            refusal.file = file || "";
            ApplicationInfo.windowFailure(1, message);
        }
    }
    Connections {
        target: Session.project
        function onRefused(message) {
            // A file edi could not read goes with the problem when the user sends it.
            refusal.file = Session.project.takeRefusedFile(message);
            ApplicationInfo.windowFailure(2, message);
        }
    }
    // The fit owner requests automatic presentation only for ordinary manual fits/scans.
    // Native assistant fits retain their result; the status bar can still open it explicitly.
    Connections {
        target: Session.project ? Session.project.fit : null
        function onAutomaticResultsRequested() {
            ApplicationInfo.windowAutomaticResults();
        }
        function onRefused(message) {
            // A fit the tutorial's Next asked for says it on the tutorial's card.
            if (!tutorialPanel.takeFitRefusal(message))
                ApplicationInfo.windowFailure(3, message);
        }
        function onResultsUnreadable(message) {
            ApplicationInfo.windowFailure(4, message);
        }
    }

    // ADR-0031: the window's size, position and state, in logical pixels, in the store's Window group. The base keeps a size
    // of its own, the maximized one too; the window is shown only once this one has replaced it. A position on no screen
    // now comes back onto the primary screen's available area. The browser's page fills its window and keeps none.
    visible: false
    Settings {
        id: windowSettings
        location: EaGlobals.Vars.settingsFile
        category: "Window"
        property int x: 0
        property int y: 0
        property int width: 0
        property int height: 0
        property string state: ""
    }
    // Stored only once restored, so the window's first size at start never replaces the kept one.
    property bool geometryRestored: false
    function storeGeometry(closing = false) {
        ApplicationInfo.storeWindowGeometry(window, windowSettings, closing);
    }
    function restoreGeometry() {
        ApplicationInfo.restoreWindowGeometry(window, windowSettings);
    }
    onXChanged: storeGeometry()
    onYChanged: storeGeometry()
    onWidthChanged: storeGeometry()
    onHeightChanged: storeGeometry()
    onVisibilityChanged: storeGeometry()

    // The window takes its kept geometry as it is created, after the base's own settings have loaded; edi's
    // preferences go to the base once everything, the base's hidden dialog and its settings included, is complete
    // (Preferences.apply).
    Component.onCompleted: {
        restoreSideBarSteps();
        setUpAppBar();
        ApplicationInfo.applyColorScheme(EaStyle.Colors.theme);
        ApplicationInfo.windowCompleted();
        ApplicationInfo.finishUiEvent(16, window);
    }
}
