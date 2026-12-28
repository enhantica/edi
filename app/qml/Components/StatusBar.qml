// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The status bar of the workflow pages (easydiffractionbeta Components/StatusBar.qml); on Home it shows only a running
// tutorial's controls and the Update button, and is hidden when it has neither (the owner, 2026-12-02). The first item, always
// present, counts the messages (warnings and errors) and opens them (edi ADR-0017 §14).
// The fit area on the right, before the assistant's group, follows the running fit and then summarises the last one
// (§17), as status items like the ones on the left: the live values with the progress bar at its right end, then the
// outcome and the values.
EaElements.StatusBar {
    id: bar
    objectName: "statusBar"

    readonly property ProjectViewModel project: Session.project
    // The assistant, in a build that carries it (ADR-0023 §6); null on the web, where its group never shows.
    readonly property var assistant: ApplicationInfo.assistantBuilt ? Session.assistant : null
    // Whether the assistant's working indicator is active; false without the assistant.
    readonly property bool assistantWorking: assistantGroup.area ? assistantGroup.area.working : false
    property bool assistantChatShown: false
    property bool assistantManualTakeover: false
    readonly property bool assistantStatusNeeded: bar.assistantWorking || (bar.assistant ? bar.assistant.showingActions : false) || assistantManualTakeover && (bar.assistant ? bar.assistant.canCancel : false) || visibleStop.pressed || visibleMode.pressed
    // The pages built after a project opened, of those it shows (edi ADR-0052): while they build, the bar shows the
    // opening's progress in the fit area's place.
    property int pagesBuilt: 0
    property int pagesWanted: 0
    readonly property bool opening: Session.openingExample || pagesWanted > 0 && pagesBuilt < pagesWanted
    // The running tutorial (edi ADR-0064), whose strip sits at the bar's right end.
    property TutorialPanel tutorial: null
    // Not over the introduction, which has its own Start and Close.
    readonly property bool tutorialShown: tutorial !== null && tutorial.underway
    readonly property real stripRoom: tutorialStrip.visible ? tutorialStrip.width + EaStyle.Sizes.fontPixelSize * 1.2 : 0

    signal updateRequested
    readonly property real updateRoom: updateGroup.visible ? updateGroup.width + EaStyle.Sizes.fontPixelSize * 1.2 : 0

    // On Home only when it has something to show (owner, 2026-12-02): the running tutorial's controls, the Update
    // button and a data load's progress, nothing else.
    readonly property bool onHome: EaGlobals.Vars.appBarCurrentIndex === 0
    readonly property bool homeContentsShown: tutorialShown || DesktopUpdates.available || fitArea.loading
    visible: !onHome || homeContentsShown
    // Appearing on Home, it comes in as the likes bar does (owner, 2026-12-02); moving to Home with it shown does not.
    onVisibleChanged: {
        if (visible && onHome)
            homeEntrance.play();
    }
    transform: Translate {
        id: homeLift
    }

    AttentionEntrance {
        id: homeEntrance
        target: bar
        lift: homeLift
    }

    // The items show their keys only when all of them fit with their keys in the bar's width; otherwise each
    // shows its icon and value (the owner, 2026-10-03). Measured from the items' own widths, so it holds for
    // any window size, font and value; the base's row margins and spacing are its own.
    readonly property list<StatusBarItem> items: [warningsItem, projectItem, structuresItem, experimentsItem, calculatorItem, minimizerItem, parametersItem]
    readonly property FitViewModel fit: project ? project.fit : null
    readonly property bool keysFit: ApplicationInfo.statusKeysFit()
    // How many of the items, in their order, fit beside the fit area with their icons and values only: the
    // rest give way, the last first (owner, 2026-10-05: the items never run into the fit area).
    readonly property int roomFor: ApplicationInfo.statusRoomFor()

    Row {
        id: updateGroup
        visible: DesktopUpdates.available
        height: bar.height
        spacing: fitArea.spacing

        UpdateButton {
            onClicked: bar.updateRequested()
        }
        Rectangle {
            width: rule.width
            height: rule.height
            color: rule.color
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    // The base bar's row lays out the items on the left; its gap between them is the fit area's too.
    Binding {
        target: warningsItem.parent
        property: "spacing"
        value: AppSizes.statusItemSpacing
        when: warningsItem.parent !== null
    }
    StatusBarItem {
        id: warningsItem
        objectName: "statusBar.warnings"
        showKey: bar.keysFit
        room: !bar.onHome && bar.items.indexOf(warningsItem) < bar.roomFor
        keyIcon: "ed:messages"
        keyText: qsTr("Messages")
        // Every message the dialog lists, so the two always agree (owner record 2026-11-29); the alert still marks
        // ones not yet viewed.
        valueText: String(Session.loadWarnings ? Session.loadWarnings.count : 0)
        alert: Session.loadWarnings !== null && Session.loadWarnings.unviewedCount > 0
        clickable: true
        ToolTip.text: qsTr("Warnings and errors: click to see them")
        onClicked: warningsDialog.open()
    }
    StatusBarItem {
        id: projectItem
        objectName: "statusBar.project"
        showKey: bar.keysFit
        room: !bar.onHome && bar.items.indexOf(projectItem) < bar.roomFor
        keyIcon: "ed:project"
        keyText: Session.categoryTitle("metadata")
        // Hidden until the project has a name.
        valueText: bar.project && !Session.untitled ? bar.project.name : ""
        ToolTip.text: qsTr("Current project")
    }
    StatusBarItem {
        id: structuresItem
        objectName: "statusBar.structures"
        showKey: bar.keysFit
        room: !bar.onHome && bar.items.indexOf(structuresItem) < bar.roomFor
        shown: bar.project !== null && valueText !== ""
        keyIcon: "ed:structure"
        keyText: qsTr("Structures")
        valueText: bar.project ? bar.project.structures.count : ""
        ToolTip.text: qsTr("Number of structures")
    }
    StatusBarItem {
        id: experimentsItem
        objectName: "statusBar.experiments"
        showKey: bar.keysFit
        room: !bar.onHome && bar.items.indexOf(experimentsItem) < bar.roomFor
        shown: bar.project !== null && valueText !== ""
        keyIcon: "ed:experiment"
        keyIconColor: AppColors.experimentGroupIcon
        keyText: qsTr("Experiments")
        // Experiments, as the Project page and the Experiments table count them: a scan's datasets are one experiment's.
        valueText: bar.project ? bar.project.experimentGroups.count : ""
        ToolTip.text: bar.project && bar.project.scan ? qsTr("1 template experiment, %1 datasets").arg(bar.project.experiments.count) : qsTr("Number of experiments")
    }
    StatusBarItem {
        id: calculatorItem
        objectName: "statusBar.calculator"
        showKey: bar.keysFit
        room: !bar.onHome && bar.items.indexOf(calculatorItem) < bar.roomFor
        keyIcon: "ed:calculate"
        keyText: Session.categoryTitle("calculator")
        valueText: Session.optionLabel("calculator.type", "crysta")
        ToolTip.text: qsTr("Calculation engine")
    }
    StatusBarItem {
        id: minimizerItem
        objectName: "statusBar.minimizer"
        showKey: bar.keysFit
        room: !bar.onHome && bar.items.indexOf(minimizerItem) < bar.roomFor
        shown: bar.project !== null && valueText !== ""
        keyIcon: "ed:minimizer"
        keyText: Session.categoryTitle("minimizer")
        valueText: bar.project ? Session.optionLabel("minimizer.type", bar.project.analysis.minimizerType) : ""
        ToolTip.text: qsTr("Minimization engine")
    }
    StatusBarItem {
        id: parametersItem
        objectName: "statusBar.parameters"
        showKey: bar.keysFit
        room: !bar.onHome && bar.items.indexOf(parametersItem) < bar.roomFor
        shown: bar.project !== null && valueText !== ""
        keyIcon: "ed:parameters-in-this-fit"
        keyText: qsTr("Parameters")
        // What a fit can vary: the free and the fixed; the rows no fit can vary are not counted (edi ADR-0053), so it says
        // "in this fit" beside the parameter table's own count of every row (the owner's sweep, 2026-11-22).
        // Free and fixed only mean something with measured data to fit (the owner, 2026-11-02); a simulation shows the count.
        // The extracted intensities follow, named apart: the counts are the Analysis table's rows (edi ADR-0114 §5).
        readonly property int pawleyCount: bar.project ? bar.project.parameters.pawleyCount : 0
        readonly property int leBailCount: bar.project ? bar.project.parameters.leBailCount : 0
        readonly property string intensitiesText: (pawleyCount > 0 ? qsTr(" + %1 intensities").arg(pawleyCount) : "") + (leBailCount > 0 ? qsTr(" + %1 intensities (extracted)").arg(leBailCount) : "")
        valueText: !bar.project ? "" : (!bar.project.fit.measured ? String(bar.project.parameters.freeCount + bar.project.parameters.fixedCount) : qsTr("%1 in this fit (%2 free, %3 fixed)").arg(bar.project.parameters.freeCount + bar.project.parameters.fixedCount).arg(bar.project.parameters.freeCount).arg(bar.project.parameters.fixedCount)) + intensitiesText
        ToolTip.text: (bar.project && !bar.project.fit.measured ? qsTr("Number of parameters") : qsTr("Number of parameters: total, free and fixed")) + (pawleyCount > 0 ? qsTr("; the Pawley intensities are fitted too") : "") + (leBailCount > 0 ? qsTr("; the Le Bail intensities are shared out from the data") : "")
    }
    Item {
        id: assistantGroup
        parent: bar
        readonly property bool stopShown: bar.assistantWorking || (bar.assistant ? bar.assistant.showingActions : false) || bar.assistantManualTakeover && (bar.assistant ? bar.assistant.canCancel : false) || visibleMode.pressed
        readonly property real gap: EaStyle.Sizes.fontPixelSize * 0.5
        readonly property real buttonExtent: AppSizes.assistantIconExtent
        readonly property real contentSpacing: Math.max(0, (assistantAreaLoader.visible ? 1 : 0) + (visibleMode.visible ? 1 : 0) + (visibleStop.visible ? 1 : 0) - 1) * gap
        // Keep the original Stop receiver and its text slot in place through
        // manual takeover and the native press/release which caused it.
        visible: bar.assistantStatusNeeded && !bar.onHome
        implicitWidth: (assistantRule.visible ? assistantRule.width + fitArea.spacing : 0) + (assistantAreaLoader.visible ? (assistantGroup.area ? assistantGroup.area.implicitWidth : 0) : 0) + (visibleMode.visible ? visibleMode.implicitWidth : 0) + (visibleStop.visible ? visibleStop.implicitWidth : 0) + contentSpacing
        width: Math.min(implicitWidth, Math.max(0, bar.width - 2 * EaStyle.Sizes.fontPixelSize))
        height: Math.max((assistantGroup.area ? assistantGroup.area.lineExtent : 0), (assistantGroup.area ? assistantGroup.area.iconExtent : 0), visibleStop.implicitHeight)
        // After the fit area and before the tutorial strip (the owner, 2026-11-02).
        // A sibling is anchored to only once both are the bar's: the items are moved there as they are made.
        readonly property bool besideOpening: openingProgress.visible && openingProgress.parent === parent
        readonly property bool besideTutorial: tutorialStrip.visible && tutorialStrip.parent === parent
        anchors.right: besideOpening ? openingProgress.left : besideTutorial ? tutorialStrip.left : parent.right
        anchors.rightMargin: besideOpening || besideTutorial ? fitArea.spacing : EaStyle.Sizes.fontPixelSize
        anchors.verticalCenter: parent.verticalCenter
        Rectangle {
            id: assistantRule
            objectName: "statusBar.assistant.separator"
            visible: fitArea.visible
            width: rule.width
            height: rule.height
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            color: rule.color
            opacity: rule.opacity
        }
        // The working indicator, loaded by file name with its required property: a build without the assistant has no
        // such component. `area` is the loaded item as a var, null without it.
        readonly property var area: assistantAreaLoader.item
        Loader {
            id: assistantAreaLoader
            Component.onCompleted: {
                if (ApplicationInfo.assistantBuilt)
                    setSource("AssistantWorking.qml", {
                        assistant: Session.assistant
                    });
            }
            onLoaded: {
                const area = assistantGroup.area;
                area.objectName = "statusBar.assistant.working";
                area.presented = Qt.binding(() => ApplicationInfo.assistantAvailable && ((bar.assistant && bar.assistant.showActions) || !bar.assistantChatShown));
                assistantAreaLoader.visible = Qt.binding(() => area.presented && area.working);
            }
            width: visible ? Math.max(0, parent.width - (assistantRule.visible ? assistantRule.width + fitArea.spacing : 0) - (visibleStop.visible ? visibleStop.width : 0) - (visibleMode.visible ? visibleMode.width : 0) - assistantGroup.contentSpacing) : 0
            height: assistantGroup.area ? Math.max(assistantGroup.area.lineExtent, assistantGroup.area.iconExtent) : 0
            anchors.left: parent.left
            anchors.leftMargin: assistantRule.visible ? assistantRule.width + fitArea.spacing : 0
            anchors.verticalCenter: parent.verticalCenter
        }
        EaElements.ToolButton {
            id: visibleMode
            objectName: "assistant.statusShowActions"
            visible: bar.assistantWorking || pressed
            enabled: (bar.assistant ? bar.assistant.connected : false)
            checkable: true
            checked: (bar.assistant ? bar.assistant.showActions : false)
            implicitWidth: assistantGroup.buttonExtent
            implicitHeight: implicitWidth
            anchors.right: visibleStop.left
            anchors.rightMargin: assistantGroup.gap
            anchors.verticalCenter: parent.verticalCenter
            fontIcon: checked ? "ed:assistant-activity-shown" : "ed:assistant-activity-hidden"
            background: Rectangle {
                implicitWidth: assistantGroup.buttonExtent
                implicitHeight: implicitWidth
                radius: height / 2
                // On, it looks like the composer's button and its listening microphone (the owner, 2026-11-28).
                color: visibleMode.checked ? EaStyle.Colors.themeAccent : AppColors.statusButtonBackground
                border.width: AppSizes.assistantControlBorderWidth // The original Success badge's outline thickness.
                border.color: visibleMode.checked ? EaStyle.Colors.themeAccent : AppColors.statusButtonBorder
            }
            contentItem: EaElements.Label {
                readonly property var resolvedIcon: EaStyle.Fonts.icon(visibleMode.fontIcon)
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                text: resolvedIcon.text
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                color: visibleMode.checked ? EaStyle.Colors.textOnFill : visibleMode.foregroundColor()
            }
            ToolTip.text: qsTr("Show actions")
            Accessible.name: ToolTip.text
            Accessible.checkable: true
            Accessible.checked: checked
            onToggled: if (bar.assistant)
                bar.assistant.showActions = checked
        }
        EaElements.ToolButton {
            id: visibleStop
            objectName: "assistant.stopVisibleAction"
            visible: assistantGroup.stopShown || pressed
            enabled: (bar.assistant ? bar.assistant.canCancel : false)
            implicitWidth: assistantGroup.buttonExtent
            implicitHeight: implicitWidth
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            fontIcon: "ed:stop-assistant-work"
            background: Rectangle {
                implicitWidth: assistantGroup.buttonExtent
                implicitHeight: implicitWidth
                width: AppSizes.assistantIndicatorExtent
                height: width
                anchors.centerIn: parent
                radius: width / 2
                color: !visibleStop.enabled ? EaStyle.Colors.sideBarButtonBackgroundHovered : visibleStop.hovered || visibleStop.down || visibleStop.visualFocus ? EaStyle.Colors.themeAccent : (EaStyle.Colors.isDarkPalette ? "white" : "black")
                border.width: 0
            }
            contentItem: EaElements.Label {
                readonly property var resolvedIcon: EaStyle.Fonts.icon(visibleStop.fontIcon)
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                text: resolvedIcon.text
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                color: visibleStop.enabled ? EaStyle.Colors.textOnFill : visibleStop.foregroundColor()
            }
            ToolTip.text: bar.assistantManualTakeover && !enabled ? qsTr("Manual control; open assistant to return") : qsTr("Stop assistant action")
            Accessible.name: ToolTip.text
            onClicked: if (bar.assistant)
                bar.assistant.cancel()
        }
    }
    // The fit area, right-aligned outside the base's row of items and before the assistant's group: the last fit's
    // status and values as status items like the ones on the left (the owner, 2026-10-13), and while a fit runs its live
    // values with the progress bar at its right end, which stays put while their width changes. The status opens the
    // last fit's results.
    Row {
        id: fitArea

        objectName: "statusBar.fit"
        parent: bar
        // Left of the assistant's group when it shows, else of the tutorial strip, else at the bar's right end.
        readonly property bool besideAssistant: assistantGroup.visible && assistantGroup.parent === parent
        readonly property bool besideTutorial: tutorialStrip.visible && tutorialStrip.parent === parent
        anchors.right: besideAssistant ? assistantGroup.left : besideTutorial ? tutorialStrip.left : parent.right
        anchors.rightMargin: besideAssistant || besideTutorial ? spacing : EaStyle.Sizes.fontPixelSize
        anchors.verticalCenter: parent.verticalCenter
        spacing: AppSizes.statusItemSpacing
        // Shown whenever the Analysis page is, for its Fit button, and while a fit runs or after one; hidden while a
        // project opens. The download buffer can show before Analysis is available.
        visible: !bar.opening && (loading || !bar.onHome && (progress.buffering || (bar.fit !== null && (AppState.analysisPageEnabled || running || bar.fit.outcome !== ""))))

        readonly property bool running: bar.fit !== null && bar.fit.running
        // A data load that takes over a second stands where a fit's progress does, with the fit's Stop. It comes first:
        // the bar names it and the button stops it, also while a fit runs or waits.
        readonly property bool loading: bar.project !== null && bar.project.readingData !== ""
        // A Joint fit of a scan runs as one fit of every pattern, so it shows iterations and χ² as a joint fit does.
        readonly property bool scanning: bar.fit !== null && bar.fit.scanning && !bar.fit.parametric
        readonly property bool summary: bar.fit !== null && !running
        // A Joint fit of a scan has one outcome, shown once: never files fitted, converged or failed (ADR-0116).
        readonly property bool scanSummary: summary && bar.fit.scanSummary && !bar.fit.parametric
        // The pattern-update mode, the patterns a scan has drawn and the file drawn last (the browser checks read
        // them).
        readonly property int patternUpdates: bar.fit !== null ? bar.fit.patternUpdates : -1
        readonly property int scanPatternUpdates: bar.fit !== null ? bar.fit.scanPatternUpdates : 0
        readonly property string scanShownFile: bar.fit !== null ? bar.fit.scanShownFile : ""
        readonly property list<FitStatusItem> items: [statusItem, chiItem, filesItem, okItem, failedItem, iterationsItem, timeItem, etaItem]
        // Each fit that starts gives the values their own widths again; while it runs and after, they only widen.
        property int runs: 0
        onRunningChanged: if (running)
            ++runs
        // The area's width with every key shown and with none: what the bar measures, whatever it shows now.
        readonly property real labelledWidth: ApplicationInfo.statusMeasuredWidth(false)
        readonly property real compactWidth: ApplicationInfo.statusMeasuredWidth(true)

        function widthWith(itemWidth) {
            return ApplicationInfo.statusWidthWith(itemWidth, false);
        }

        Rectangle {
            id: rule
            width: EaStyle.Sizes.borderThickness
            height: Math.round(EaStyle.Sizes.fontPixelSize * 6 / 7) // 12 at the original 14-pixel font.
            anchors.verticalCenter: parent.verticalCenter
            color: EaStyle.Colors.appBarBorder
            opacity: 1
        }
        // The last fit's outcome, in its colour, framed as a button that opens its results. Scan results the template
        // has changed since read Outdated, in amber with the history icon, until the next run replaces them (the
        // owner, 2026-10-26); the results window then says so above the old results.
        FitStatusItem {
            id: statusItem
            objectName: "statusBar.fit.outcome"
            readonly property string outcome: bar.fit ? bar.fit.outcome : ""
            // So does a result of fitted values that were changed since (edi ADR-0152).
            readonly property bool outdated: bar.fit !== null && (bar.fit.outOfDate || (bar.fit.changedSinceFit || []).length > 0)
            // The dataset of a fit the project does not hold the data of, and that its numbers are not checked.
            readonly property string note: bar.fit ? bar.fit.recordNote : ""
            shown: !bar.onHome && fitArea.summary && outcome !== ""
            // The state alone with its icon, never a "Status" key (the owner, 2026-11-16).
            showKey: false
            keyIcon: outdated ? "ed:outdated-fit-result" : FitOutcomes.icon(outcome)
            keyText: ""
            valueText: outdated ? qsTr("Outdated") : note !== "" ? qsTr("%1, not checked").arg(FitOutcomes.word(outcome)) : FitOutcomes.word(outcome)
            iconColor: outdated ? EaStyle.Colors.orange : FitOutcomes.color(outcome, EaStyle.Colors.statusBarIconForeground)
            valueColor: outdated ? EaStyle.Colors.orange : FitOutcomes.textColor(outcome)
            // The last fit's results table, also for a project opened with one.
            clickable: bar.fit !== null && (bar.fit.results.count > 0 || outcome === "notApplied")
            framed: clickable
            // A hand-back names its stage here; the word above stays short.
            readonly property string meaning: outcome === "handedBack" && bar.fit.status !== "" ? qsTr("%1; the steps before it are kept").arg(bar.fit.status) : outcome === "failed" && bar.fit.status !== "" && bar.fit.status !== FitOutcomes.word(outcome) ? qsTr("%1; nothing of the fit was kept").arg(bar.fit.status) : FitOutcomes.meaning(outcome) + note
            ToolTip.text: outdated ? (bar.fit.changedSinceFit || []).length > 0 ? qsTr("Changed since the fit: %1. Click to see its results").arg(bar.fit.changedSinceFit.join(", ")) : qsTr("These results are from before your parameter changes: click to see them") : outcome === "notApplied" ? qsTr("%1: click to try again").arg(meaning) : clickable ? qsTr("%1: click to see the results").arg(meaning) : meaning
            onClicked: outcome === "notApplied" ? unappliedFitDialog.open() : fitResultsDialog.open()
        }
        Row {
            objectName: "statusBar.fit.values"
            // Below 600 px the fit area keeps its outcome and Fit (ADR-0103 decision 2).
            visible: !AppSizes.compact && !bar.onHome
            anchors.verticalCenter: parent.verticalCenter
            spacing: fitArea.spacing
            // The values shown, for what reads them. χ² comes first: it changes width with every pattern of a scan, and
            // the values right of it keep their widths, so nothing to its left moves (the owner, 2026-12-10).
            readonly property string text: ApplicationInfo.statusFitValues()

            FitStatusItem {
                id: chiItem
                shown: bar.fit !== null && valueText !== ""
                showKey: bar.keysFit
                keyIcon: "ed:fit-agreement-2"
                keyText: qsTr("χ²")
                holdKey: fitArea.runs
                holding: fitArea.running
                reservedText: fitArea.scanning ? "000.00" : ""
                // The values before and after the fit with no spaces round the arrow (the owner, 2026-10-13).
                valueText: bar.fit ? bar.fit.goodnessOfFit.replace(/\s*→\s*/g, "→") : ""
                // Its degrees of freedom count the Pawley intensities, which the fit varies (edi ADR-0114 §5).
                ToolTip.text: (fitArea.scanSummary ? qsTr("Reduced χ² over the scan's files, least to greatest") : qsTr("Reduced χ², before and after the fit")) + (bar.project && bar.project.parameters.pawleyCount > 0 ? qsTr("; its degrees of freedom count the Pawley intensities") : "")
            }
            FitStatusItem {
                id: filesItem
                holdKey: fitArea.runs
                holding: fitArea.running
                shown: fitArea.scanSummary
                showKey: bar.keysFit
                keyIcon: "ed:files-fitted"
                keyText: qsTr("Files")
                valueText: bar.fit ? bar.fit.scanFiles : ""
                ToolTip.text: qsTr("Files fitted out of the scan's files")
            }
            FitStatusItem {
                id: okItem
                shown: fitArea.scanning || fitArea.scanSummary
                showKey: bar.keysFit
                keyIcon: "ed:files-whose-fit-converged"
                keyText: qsTr("OK")
                holdKey: fitArea.runs
                holding: fitArea.running
                reservedText: bar.fit ? "0".repeat(String(bar.fit.scanTotal).length) : ""
                valueText: bar.fit ? String(bar.fit.scanOk) : ""
                iconColor: bar.fit && bar.fit.scanOk > 0 ? EaStyle.Colors.green : EaStyle.Colors.statusBarIconForeground
                valueColor: bar.fit && bar.fit.scanOk > 0 ? EaStyle.Colors.green : EaStyle.Colors.themeForeground
                ToolTip.text: qsTr("Files whose fit converged")
            }
            FitStatusItem {
                id: failedItem
                shown: fitArea.scanning || fitArea.scanSummary
                showKey: bar.keysFit
                keyIcon: "ed:close"
                keyText: qsTr("Failed")
                holdKey: fitArea.runs
                holding: fitArea.running
                reservedText: okItem.reservedText
                valueText: bar.fit ? String(bar.fit.scanFailed) : ""
                iconColor: bar.fit && bar.fit.scanFailed > 0 ? EaStyle.Colors.red : EaStyle.Colors.statusBarIconForeground
                valueColor: bar.fit && bar.fit.scanFailed > 0 ? EaStyle.Colors.red : EaStyle.Colors.themeForeground
                ToolTip.text: qsTr("Files whose fit did not converge")
            }
            FitStatusItem {
                id: iterationsItem
                holdKey: fitArea.runs
                holding: fitArea.running
                shown: fitArea.summary && !fitArea.scanSummary && valueText !== ""
                showKey: bar.keysFit
                keyIcon: "ed:fit-iterations"
                keyText: qsTr("Iterations")
                valueText: bar.fit ? bar.fit.iterations : ""
                ToolTip.text: qsTr("Iterations of the last fit")
            }
            FitStatusItem {
                id: timeItem
                shown: bar.fit !== null && valueText !== ""
                showKey: bar.keysFit
                keyIcon: "ed:fit-time"
                keyText: qsTr("Time")
                holdKey: fitArea.runs
                holding: fitArea.running
                reservedText: fitArea.running ? "000s" : ""
                valueText: bar.fit ? bar.fit.elapsed : ""
                ToolTip.text: fitArea.running ? qsTr("Time since the fit started") : qsTr("Time the fit took")
            }
            FitStatusItem {
                id: etaItem
                // From the scan's start, empty until the first estimate, so its arrival moves nothing.
                shown: fitArea.scanning
                showKey: bar.keysFit
                keyIcon: "ed:time-remaining"
                keyText: qsTr("ETA")
                holdKey: fitArea.runs
                holding: fitArea.running
                reservedText: "000s"
                valueText: bar.fit ? bar.fit.eta : ""
                ToolTip.text: qsTr("Time the scan's remaining files will take")
            }
        }
        // Every pattern, display catches up: the patterns drawn of those the scan has sent, while some wait.
        Text {
            id: showing
            width: Math.ceil(implicitWidth)
            objectName: "statusBar.fit.showing"
            anchors.verticalCenter: parent.verticalCenter
            visible: !bar.onHome && bar.fit !== null && bar.fit.scanBehind
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            color: EaStyle.Colors.themeForeground
            text: bar.fit !== null ? qsTr("Showing %1 of %2").arg(bar.fit.scanPatternUpdates).arg(bar.fit.scanReceived) : ""
        }
        // Before the fit buttons, at the right: the live values before it change width, and the bar stays where it is.
        FitProgressBar {
            id: progress
            objectName: "statusBar.fit.progress"
            // A Fit that waits for the scan's list counts as fitting; fitted counts only the files that were fitted, never
            // ones skipped.
            fitting: fitArea.running || fitArea.loading || (bar.fit !== null && (bar.fit.waitingForData || !!bar.fit.stagedText))
            fittedCount: !fitArea.running || bar.fit.parametric ? 0 : fitArea.scanning ? bar.fit.scanFitted : 0
            // A download's count, for a fit that waits for it or a scan that fits its files meanwhile, or on its own.
            readonly property bool downloadShown: bar.project !== null && !fitArea.loading && (!bar.fit.running || fitArea.scanning)
            downloadLocal: downloadShown ? bar.project.downloadLocal : 0
            downloadTotal: downloadShown ? bar.project.downloadTotal : 0
            // A shown staged fit's stage is never cut: the bar grows for it, and its note gives way.
            leadingText: !fitArea.loading && bar.fit !== null && bar.fit.stagedText !== "" ? bar.fit.shownStageName : ""
            width: Math.max(EaStyle.Sizes.fontPixelSize * 20, leadingWidth)
            // As tall as the status item's hover frame (the owner, 2026-10-13).
            height: statusItem.frameHeight
            anchors.verticalCenter: parent.verticalCenter
            // Filled only by a scan's files or the count of one long stage; else it works steadily.
            readonly property bool counted: !fitArea.loading && fitArea.running && bar.fit.longStage && bar.fit.workTotal > 0
            readonly property bool scanned: !fitArea.loading && fitArea.scanning
            indeterminate: !scanned && !counted
            fraction: scanned ? (bar.fit.scanTotal > 0 ? bar.fit.scanProcessed / bar.fit.scanTotal : 0) : counted ? bar.fit.workDone / bar.fit.workTotal : 0
            fontFamily: EaStyle.Fonts.ptMono.name
            text: fitArea.loading ? bar.project.readingData : ApplicationInfo.statusProgressText()

            // A Joint fit's first round in full; the bar says it short.
            readonly property bool firstRound: !fitArea.loading && fitArea.running && bar.fit.parametric && bar.fit.iterations === ""
            toolTipHelp: firstRound ? qsTr("Fitting each pattern's own parameters, shared values held") : ""
        }
        // Last, at the bar's right end whatever the area's width (the owner, 2026-10-26): Reset and Follow in a scan
        // project, then the Fit button in the corner. Fitting is run from here only; Reset and Follow give up their words
        // first when the bar runs short of room.
        Row {
            id: fitButtons

            readonly property bool scanMode: bar.fit !== null && bar.fit.scanMode
            readonly property list<FitStatusItem> buttons: [resetButton, followButton, fitButton]

            function widthWith(itemWidth) {
                return ApplicationInfo.statusWidthWith(itemWidth, true);
            }
            // A button that can do nothing any more gives its focus to the row, where Space and Return start nothing.
            function takeFocus(button) {
                if (button.activeFocus && !button.clickable)
                    forceActiveFocus();
            }

            // Tab goes on from the row while it has the focus, and never stops at it otherwise.
            activeFocusOnTab: activeFocus
            Accessible.role: Accessible.Grouping
            Accessible.name: qsTr("Fit buttons")
            Accessible.focusable: activeFocus
            Accessible.focused: activeFocus
            Accessible.ignored: !activeFocus
            objectName: "statusBar.fit.buttons"
            visible: AppState.analysisPageEnabled || fitArea.loading
            anchors.verticalCenter: parent.verticalCenter
            spacing: Math.round(EaStyle.Sizes.fontPixelSize * 0.5)

            StatusBarButton {
                id: resetButton
                objectName: "statusBar.fit.reset"
                shown: !bar.onHome && fitButtons.scanMode
                dropsWord: true
                showWord: bar.keysFit
                clickable: bar.fit !== null && bar.fit.canReset
                keyIcon: "ed:eraser"
                valueText: qsTr("Reset")
                ToolTip.text: qsTr("Clear every dataset's fit result")
                // The question it asks gives the focus back when nothing is left to clear.
                onActiveFocusChanged: Qt.callLater(fitButtons.takeFocus, resetButton)
                onClickableChanged: Qt.callLater(fitButtons.takeFocus, resetButton)
                onClicked: bar.fit.reset()
            }
            StatusBarButton {
                id: followButton
                objectName: "statusBar.fit.follow"
                shown: !bar.onHome && fitButtons.scanMode
                dropsWord: true
                showWord: bar.keysFit
                // Enabled while a scan runs; on, the pattern tab shows the dataset being fitted.
                clickable: bar.fit !== null && bar.fit.scanning
                checked: bar.fit !== null && bar.fit.scanning && bar.fit.following
                Accessible.checkable: true
                Accessible.checked: checked
                keyIcon: checked ? "ed:follow-active-dataset-on" : "ed:follow-active-dataset-off"
                valueText: qsTr("Follow")
                ToolTip.text: qsTr("Show the dataset being fitted")
                onClickableChanged: Qt.callLater(fitButtons.takeFocus, followButton)
                onClicked: bar.fit.following = !bar.fit.following
            }
            StatusBarFitButton {
                id: fitButton
                objectName: "statusBar.fit.button"
                shown: AppState.analysisPageEnabled || fitArea.loading
                fit: bar.fit
                loading: fitArea.loading
                onStopLoad: bar.project.cancelDataLoad()
                onAutoFitAsked: autoFitDialog.open()
            }
        }
    }

    // The opening's progress, right-aligned where the fit area is, until every page is built: in the app's font and
    // only as wide as its text, so the items beside it keep their keys wherever they can.
    FitProgressBar {
        id: openingProgress
        objectName: "statusBar.opening"
        parent: bar
        readonly property bool besideTutorial: tutorialStrip.visible && tutorialStrip.parent === parent
        anchors.right: besideTutorial ? tutorialStrip.left : parent.right
        anchors.rightMargin: besideTutorial ? fitArea.spacing : EaStyle.Sizes.fontPixelSize
        anchors.verticalCenter: parent.verticalCenter
        visible: bar.opening && !bar.onHome
        width: Math.max(EaStyle.Sizes.fontPixelSize * 20, Math.ceil(openingProgress.textWidth + 2 * openingProgress.height))
        height: statusItem.frameHeight
        indeterminate: Session.openingExample && Session.exampleDownloadTotal <= 0
        fraction: Session.openingExample ? (Session.exampleDownloadTotal > 0 ? Math.min(1, Session.exampleDownloadReceived / Session.exampleDownloadTotal) / 3 : 0) : (Session.openedExample !== "" ? 1 / 3 : 0) + (Session.openedExample !== "" ? 2 / 3 : 1) * (bar.pagesWanted > 0 ? bar.pagesBuilt / bar.pagesWanted : 0)
        text: Session.openingExample ? (Session.exampleDownloadTotal <= 0 ? qsTr("Loading project…") : Session.exampleDownloadReceived < Session.exampleDownloadTotal ? qsTr("Downloading… %1 of %2 KB").arg((Session.exampleDownloadReceived / 1024).toFixed(1)).arg((Session.exampleDownloadTotal / 1024).toFixed(1)) : qsTr("Opening project…")) : qsTr("Opening project… %1 of %2 pages").arg(bar.pagesBuilt).arg(bar.pagesWanted)
    }

    WarningsDialog {
        id: warningsDialog
    }
    // Fit with nothing free (the owner, 2026-12-14): nothing is freed silently. Auto fit runs the standard fit sequence,
    // which frees its own stages, with the usual fit progress; it is offered only where the sequence can fit the
    // project's fitting mode. Cancel leaves the project as it is.
    AppDialog {
        id: autoFitDialog
        objectName: "statusBar.fit.autoDialog"
        parent: Overlay.overlay
        modal: true
        title: qsTr("Nothing is selected")
        contentWidth: Math.min(AppSizes.unit * 28, AppSizes.fittedWidth([autoFitText]))
        contentHeight: autoFitText.implicitHeight
        EaElements.Label {
            id: autoFitText
            objectName: "statusBar.fit.autoDialog.text"
            width: autoFitDialog.contentWidth
            wrapMode: Text.WordWrap
            text: bar.fit !== null && bar.fit.autoFitOffered ? qsTr("Select the parameters to fit, or let Auto fit choose them.") : qsTr("Select the parameters to fit.")
        }
        footer: EaElements.DialogButtonBox {
            EaElements.Button {
                objectName: "statusBar.fit.autoDialog.cancel"
                fontIcon: "ed:close"
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            EaElements.Button {
                objectName: "statusBar.fit.autoDialog.auto"
                visible: bar.fit !== null && bar.fit.autoFitOffered
                fontIcon: "ed:estimate-automatically"
                text: qsTr("Auto fit")
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                onClicked: {
                    autoFitDialog.close();
                    if (bar.fit !== null)
                        bar.fit.startAuto();
                }
            }
        }
    }
    // A scan's fit that would save many pattern files asks first (edi ADR-0145).
    Connections {
        target: bar.fit
        function onPatternOutputAsked(files, size) {
            patternOutputDialog.fit = bar.fit;
            patternOutputDialog.files = files;
            patternOutputDialog.size = size;
            patternOutputDialog.open();
        }
    }
    // Every edit Undo cannot take back asks here first (edi ADR-0149). The window's overlay is read on the bar: a
    // Connections has no window, and a question made without a parent never showed.
    readonly property Item questionLayer: Overlay.overlay
    Connections {
        target: bar.project
        function onOneWayAsked(question, name, title, consequence) {
            const project = bar.project;
            const dialog = noWayBackComponent.createObject(bar.questionLayer, {
                objectName: name,
                title: title,
                consequence: consequence,
                answer: yes => {
                    if (project === bar.project)
                        project.answerOneWay(question, yes);
                }
            }) as NoWayBackDialog;
            dialog.open();
        }
    }
    Component {
        id: noWayBackComponent
        NoWayBackDialog {}
    }
    // A fit whose run record could not be written waits here (edi ADR-0149). Closed, it opens again from the status.
    Connections {
        target: bar.project
        function onUnappliedFitChanged() {
            if (bar.project.unappliedFit !== "")
                unappliedFitDialog.open();
            else
                unappliedFitDialog.close();
        }
    }
    AppDialog {
        id: unappliedFitDialog

        objectName: "statusBar.fit.unappliedDialog"
        parent: Overlay.overlay
        modal: true
        title: qsTr("The fit is not applied")
        standardButtons: Dialog.Retry | Dialog.Discard
        contentWidth: AppSizes.messagesDialogContentWidth
        contentHeight: unappliedFitText.implicitHeight
        onAboutToShow: standardButton(Dialog.Retry).text = qsTr("Try again")
        onAccepted: if (bar.project !== null)
            bar.project.applyUnappliedFit()
        onDiscarded: {
            close();
            if (bar.project !== null)
                bar.project.discardUnappliedFit();
        }
        EaElements.Label {
            id: unappliedFitText
            objectName: "statusBar.fit.unappliedDialog.text"
            width: unappliedFitDialog.contentWidth
            wrapMode: Text.Wrap
            text: qsTr("The scan's run record, analysis/scan-run.json, could not be written: %1\n\nThe project is as it was before the fit, and the result is kept. Try again once the file can be written, or save the project to another folder first.").arg(bar.project !== null ? bar.project.unappliedFit : "")
        }
    }
    AppDialog {
        id: patternOutputDialog

        property FitViewModel fit: null
        property int files: 0
        property string size: ""

        // The project the question was about, or none once another is open.
        function answer(savePatterns: bool): void {
            if (fit !== null && fit === bar.fit)
                fit.startAnswered(savePatterns);
        }

        objectName: "statusBar.fit.patternsDialog"
        parent: Overlay.overlay
        modal: true
        // -1 files: a linked scan whose datasets are counted only as its fit reads them.
        title: files < 0 ? qsTr("Save the pattern files?") : qsTr("Save %1 pattern files?").arg(files)
        standardButtons: Dialog.Yes | Dialog.No | Dialog.Cancel
        contentWidth: AppSizes.fittedWidth([patternOutputText])
        contentHeight: patternOutputText.implicitHeight
        onAboutToShow: {
            standardButton(Dialog.Yes).text = qsTr("Continue");
            // The base's No icon, a cross, reads as Cancel.
            const no = standardButton(Dialog.No) as EaElements.Button;
            no.text = qsTr("Fit without saving");
            no.fontIcon = "ed:fit";
        }
        onAccepted: answer(true)
        Component.onCompleted: standardButton(Dialog.No).clicked.connect(() => {
            patternOutputDialog.close();
            patternOutputDialog.answer(false);
        })
        EaElements.Label {
            id: patternOutputText
            objectName: "statusBar.fit.patternsDialog.text"
            width: patternOutputDialog.contentWidth
            wrapMode: Text.Wrap
            text: patternOutputDialog.files < 0 ? qsTr("This fit will write a CSV file for each dataset it fits to analysis/patterns/.") : qsTr("This fit will write %1 CSV files, %2, to analysis/patterns/.").arg(patternOutputDialog.files).arg(patternOutputDialog.size)
        }
    }
    FitResultsDialog {
        id: fitResultsDialog
        objectName: "statusBar.fitResults"
    }

    // While a tutorial runs, its strip (the owner, 2026-11-02): a group of its own at the bar's far right, after the fit
    // area with a separator between, so the fit status appearing never moves its buttons; Step N of M and the callout's
    // Stop, Back and Next (TutorialControls) acting on the same tutorial. It goes when the tutorial ends.
    Row {
        id: tutorialStrip

        objectName: "statusBar.tutorial"
        parent: bar
        anchors.right: parent.right
        anchors.rightMargin: EaStyle.Sizes.fontPixelSize
        anchors.verticalCenter: parent.verticalCenter
        spacing: fitArea.spacing
        visible: bar.tutorialShown

        Rectangle {
            width: EaStyle.Sizes.borderThickness
            height: EaStyle.Sizes.fontPixelSize * 1.5
            anchors.verticalCenter: parent.verticalCenter
            color: EaStyle.Colors.appBarBorder
        }
        EaElements.Label {
            objectName: "statusBar.tutorial.progress"
            anchors.verticalCenter: parent.verticalCenter
            HoverHandler {
                id: progressHover
            }
            // The tutorial's name, on hover.
            EaElements.ToolTip {
                text: bar.tutorial && bar.tutorial.tutorial ? bar.tutorial.tutorial.title : ""
                requested: progressHover.hovered
            }
            color: EaStyle.Colors.themeForegroundHovered
            text: bar.tutorial ? bar.tutorial.progressText : ""
        }
        TutorialControls {
            anchors.verticalCenter: parent.verticalCenter
            tutorial: bar.tutorial
            namePrefix: "statusBar.tutorial"
            round: true
        }
    }
}
