// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents
import EasyApplication.Gui.Elements as EaElements

import edi.app

// A workflow page's own main view (edi ADR-0017 §2; the owner, 2026-11-14 item 5): each of the Structure, Experiment
// and Analysis pages holds one, in its main area, and it moves with the page. Its tabs are the page's set (`tabKeys`)
// out of Structure, Pattern, Meas vs calc, Correlations, Stacked, Map and Evolution, in that order: a tab that will
// become available is shown disabled, one that is irrelevant (Stacked and Map with one dataset, Evolution without a
// scan) is hidden. A page opens on its default tab. The block selector
// above the views lists the structures on the Structure tab and the experiments on the others.
EaComponents.MainContent {
    id: view

    // Its page is shown.
    property bool shown: false
    // On screen: a small window can show the page's sidebar instead. What is drawn rests meanwhile and catches up when
    // the view is back; the tab stays, as only its page being shown sets that.
    readonly property bool drawn: shown && AppState.mainDrawn
    // The page's tabs, by key, in the page's order with its own first: the others are hidden.
    property var tabKeys: allKeys
    // Every tab, in the order the tabs and views below are declared: main's order, Structure first, with Meas vs calc
    // after Pattern (the owner, 2026-11-16). Each page's set keeps it.
    readonly property var allKeys: ["structure", "pattern", "meascalc", "correlations", "stacked", "map", "evolution"]
    function shows(key) {
        return tabKeys.indexOf(key) >= 0;
    }
    // Whether the tab is in the bar: in the page's set and relevant to the project (Stacked and Map with several
    // datasets, Map not for single crystals, Evolution for a scan). The buttons and the bar's width both read it.
    function listed(key) {
        if (key === "stacked")
            return shows(key) && (patternViews || singleCrystals);
        if (key === "map")
            return shows(key) && patternViews && !singleCrystals;
        if (key === "evolution")
            return shows(key) && project !== null && project.scan;
        return shows(key);
    }
    function tabOf(key) {
        return Math.max(0, allKeys.indexOf(key));
    }
    // The tab the page opens on, whatever the tab order (the owner, 2026-11-17: Pattern on Analysis and Experiment).
    property string defaultKey: tabKeys[0]
    readonly property int ownTab: tabOf(defaultKey)
    // The page's name, for the main-tab widths AppSizes keeps per page.
    property string pageKey: defaultKey
    function available(key) {
        const tab = bar && key !== "" && shows(key) ? bar.itemAt(tabOf(key)) : null;
        return tab !== null && tab.enabled && tab.visible;
    }
    readonly property string currentKey: allKeys[tabIndex] ?? ""
    readonly property SwipeView pagesView: view.children.length > 1 ? view.children[1] as SwipeView : null
    readonly property string displayedKey: pagesView ? allKeys[pagesView.currentIndex] ?? "" : ""
    readonly property Item displayedItem: pagesView && pagesView.currentIndex === tabIndex ? pagesView.currentItem : null

    readonly property ProjectViewModel project: Session.project
    readonly property bool hasStructures: project !== null && project.structures.count > 0
    // The shown experiment's data is linked online and not downloaded: its charts give way to the empty state below.
    readonly property bool dataPending: project !== null && project.pendingCollectionData !== ""
    readonly property bool hasExperiments: project !== null && project.experiments.count > 0
    // The Stacked and Map tabs: a scan, or a joint fit of several experiments.
    readonly property bool patternViews: project !== null && (project.scan || project.scanViews.joint)
    // A project of several single crystals: the Stacked tab draws all of them on one F²calc-against-F²meas chart, and
    // there is no Map.
    readonly property bool singleCrystals: project !== null && project.singleCrystalExperiments.length > 1
    readonly property bool scanMode: project !== null && project.fit.scanMode
    readonly property bool measured: project !== null && project.fit.measured
    // The Correlations tab: enabled once a fit has produced correlations to show, as Stacked and Map are only with
    // something to show (owner record 2026-11-11, item 4). Off again after Undo or in a new project, when the view
    // goes back to the pattern.
    readonly property bool correlationsShown: measured && correlationChart.available
    onCorrelationsShownChanged: {
        if (!correlationsShown && currentKey === "correlations")
            showMainTab(ownTab);
    }

    // A tab hidden or disabled while it is current (Stacked, Map or Evolution once the scan or the joint fit ends, Meas
    // vs calc for an experiment without both values) leaves the bar on the page's own tab rather than on a page with
    // nothing to show.
    readonly property bool currentHidden: {
        const tab = bar && currentKey !== "" ? bar.itemAt(tabIndex) : null;
        return tab !== null && (!tab.visible || !tab.enabled);
    }
    // Moved after the change has settled, never inside it: switching the tab from this handler re-evaluated
    // currentHidden while it was still notifying (a binding loop), and the bar and the pages moved under each other.
    onCurrentHiddenChanged: {
        if (currentHidden)
            Qt.callLater(leaveHiddenTab);
    }
    function leaveHiddenTab() {
        if (!currentHidden || tabIndex === ownTab || !available(defaultKey))
            return;
        showMainTab(ownTab);
    }

    // The tab bar, reached from its first tab (the base names it nowhere).
    readonly property var bar: structureTab.TabBar.tabBar
    readonly property int tabIndex: bar ? bar.currentIndex : 0
    // The tab bar on one line, its listed buttons' own widths summed, each as the button sizes itself (its list reports none
    // until laid out, and a button reads as hidden, of no width, while its page is), which the
    // width with both sides keeps room for (AppSizes.switchWidth; the owner, 2026-11-21).
    readonly property real tabsWidth: {
        if (!bar)
            return 0;
        let sum = 0, shown = 0;
        for (let i = 0; i < bar.count; ++i) {
            const button = bar.itemAt(i);
            if (button && view.listed(view.allKeys[i])) {
                sum += Math.max(button.implicitBackgroundWidth + button.leftInset + button.rightInset, button.implicitContentWidth + button.leftPadding + button.rightPadding);
                ++shown;
            }
        }
        return sum + bar.leftPadding + bar.rightPadding + bar.spacing * Math.max(0, shown - 1);
    }
    onTabsWidthChanged: view.noteTabs()
    Component.onCompleted: view.noteTabs()
    function noteTabs() {
        AppSizes.noteMainTabs(view.pageKey, view.tabsWidth, view.project === null ? "" : view.allKeys.filter(key => view.listed(key)).join(" "));
    }
    readonly property bool structureShown: currentKey === "structure"
    // The structure view's controller, for the Structure page's Appearance group.
    readonly property var structureController: structureView.controller

    function showMainTab(index) {
        if (!bar)
            return;
        bar.currentIndex = index;
    }
    function openDefaultTab() {
        if (shown)
            showMainTab(ownTab);
    }
    onProjectChanged: openDefaultTab()
    onShownChanged: {
        openDefaultTab();
        if (shown)
            showCurrentPage();
        Qt.callLater(showCurrentPage);
    }
    onBarChanged: openDefaultTab()
    // A shown view slides to the new tab as the sidebar does (the owner, 2026-11-17); only a hidden one is put on it
    // at once, and again when it shows (onShownChanged).
    onTabIndexChanged: {
        restingTab = -1;
        if (!view.shown)
            Qt.callLater(showCurrentPage);
        else
            settle.restart();
    }
    // A shown view's slide can end off its page: the pages of hidden tabs take no width, so the list's offsets and its
    // index part (the bottom-sidebar layout showed Pattern under the Stacked tab). Once the slide has had its time, the
    // list is put on the tab's page, as after a resize.
    Timer {
        id: settle
        interval: 400
        onTriggered: view.showCurrentPage()
    }
    // The pages' list keeps its old position when the tab changes while the view is hidden (a scan project opened
    // straight onto Analysis showed the previous project's structure under the Pattern tab): put it on the current
    // tab's page whenever the view shows, or the tab changes while it is hidden.
    // A resize keeps the pages' list at its old offset in pixels, another page at the new width, and a relayout through
    // a zero width can move the pages' own index: the tab bar holds the user's choice. The list may take its new layout later than this view, so its place is checked before each frame
    // is drawn, after all layout; never during a slide, which only a resize ends.
    property int restingTab: -1
    onWidthChanged: restingTab = tabIndex
    Connections {
        target: view.shown ? view.Window.window : null
        function onAfterAnimating() {
            const pages = view.restingTab === view.tabIndex ? view.pagesView : null;
            const page = pages ? pages.itemAt(view.tabIndex) : null;
            if (page && (pages.currentIndex !== view.tabIndex || Math.abs(page.x - (pages.contentItem as ListView).contentX) > 0.5))
                view.showCurrentPage();
        }
    }
    function showCurrentPage() {
        restingTab = tabIndex;
        const pages = view.pagesView;
        const list = pages ? pages.contentItem as ListView : null;
        if (list && view.tabIndex >= 0) {
            pages.setCurrentIndex(view.tabIndex);
            list.positionViewAtIndex(view.tabIndex, ListView.Beginning);
        }
    }

    // The tab Show evolution asked for, also by a view made or shown after it: once the tab is there, and after the
    // page has opened on its own tab.
    readonly property bool evolutionReady: AppState.evolutionWanted && shown && evolutionButton.visible && evolutionButton.enabled
    onEvolutionReadyChanged: Qt.callLater(showWantedEvolution)
    function showWantedEvolution() {
        if (!view.evolutionReady || !view.bar || !view.shows("evolution"))
            return;
        AppState.evolutionWanted = false;
        view.showMainTab(view.tabOf("evolution"));
    }
    Connections {
        target: AppState
        function onEvolutionRequested() {
            view.showWantedEvolution();
        }
    }

    // The tabs show their icons alone, their names as tooltips, once the shown ones with their names no longer fit
    // (ADR-0118).
    readonly property bool tabsIconOnly: {
        let needed = 0;
        for (let index = 0; index < tabs.length; ++index)
            needed += tabs[index].visible ? tabs[index].fullWidth ?? 0 : 0;
        return needed > width;
    }

    // A hidden tab takes no width, so the tab bar keeps no gap for it.
    tabs: [
        IconTabButton {
            id: structureTab

            objectName: "mainArea.tab.structure"
            fontIcon: "ed:structure"
            iconOnly: view.tabsIconOnly

            text: qsTr("Structure")
            visible: view.listed("structure")
            width: visible ? Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding) : 0
            enabled: view.hasStructures
        },
        IconTabButton {
            objectName: "mainArea.tab.pattern"
            fontIcon: "ed:pattern"
            iconOnly: view.tabsIconOnly
            text: qsTr("Pattern")
            visible: view.listed("pattern")
            width: visible ? Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding) : 0
            enabled: view.hasExperiments
        },
        // Measured against calculated values, with the y = x line, apart from Pattern and with its own settings (the
        // owner, 2026-11-16): enabled once the shown experiment has both.
        IconTabButton {
            objectName: "mainArea.tab.measCalc"
            fontIcon: "ed:meas-vs-calc"
            iconOnly: view.tabsIconOnly
            text: qsTr("Meas vs calc")
            visible: view.listed("meascalc")
            width: visible ? Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding) : 0
            enabled: measCalcTab.available
        },
        // The last fit's parameter correlations for the shown experiment.
        IconTabButton {
            objectName: "mainArea.tab.correlations"
            fontIcon: "ed:correlations-lower"
            iconOnly: view.tabsIconOnly
            text: qsTr("Correlations")
            visible: view.listed("correlations")
            width: visible ? Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding) : 0
            enabled: view.correlationsShown
        },
        // A scan's or a joint fit's patterns, stacked and as a map (edi ADR-0041): only with several datasets.
        IconTabButton {
            objectName: "mainArea.tab.stacked"
            fontIcon: "ed:stacked"
            iconOnly: view.tabsIconOnly
            text: qsTr("Stacked")
            visible: view.listed("stacked")
            width: visible ? Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding) : 0
        },
        IconTabButton {
            objectName: "mainArea.tab.map"
            fontIcon: "ed:map"
            iconOnly: view.tabsIconOnly
            text: qsTr("Map")
            visible: view.listed("map")
            width: visible ? Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding) : 0
        },
        // A fitted parameter across a scan's datasets (edi ADR-0017 §19), in a scan project (edi ADR-0046).
        IconTabButton {
            id: evolutionButton
            objectName: "mainArea.tab.evolution"
            fontIcon: "ed:evolution"
            iconOnly: view.tabsIconOnly
            text: qsTr("Evolution")
            visible: view.listed("evolution")
            width: visible ? Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding) : 0
        }
    ]
    // A page that is not the current one draws nothing (opacity 0, which the renderer skips): the pages stay loaded side
    // by side and visible for everything that reads them, but the render thread no longer draws the off-screen charts
    // (the scan's Stacked lines, the map) at every frame, which the GUI thread waited for at each sync.
    items: [
        Item {
            id: structureFirst
            opacity: SwipeView.isCurrentItem ? 1 : 0

            StructureView {
                id: structureView

                anchors.fill: parent
                structure: view.project ? view.project.currentStructure : null
                options: view.project ? view.project.structureViewOptions : null
                // With no structure the tab shows only its empty state, no view and no toolbar.
                visible: view.hasStructures
                shown: view.drawn && structureFirst.SwipeView.isCurrentItem
            }
        },
        ProjectPatternChart {
            id: chartView
            opacity: SwipeView.isCurrentItem ? 1 : 0

            experiment: view.project ? view.project.currentExperiment : null
            axisProject: view.project
            settingsPage: "pattern"
            findKPage: view.pageKey === "experiment"
            visible: view.hasExperiments && !view.dataPending
            shown: view.drawn && SwipeView.isCurrentItem
        },
        Item {
            id: measCalcTab
            opacity: SwipeView.isCurrentItem ? 1 : 0

            readonly property bool shown: view.drawn && SwipeView.isCurrentItem
            readonly property ExperimentViewModel experiment: view.project ? view.project.currentExperiment : null
            readonly property bool singleCrystal: experiment !== null && experiment.sampleForm === ExperimentViewModel.SingleCrystal
            readonly property var reflections: singleCrystal ? experiment.singleCrystalReflections : null
            readonly property bool available: experiment !== null && !view.dataPending && (singleCrystal ? reflections !== null && !reflections.simulated && reflections.calculated.length > 0 : !experiment.calculationOnly)
            readonly property real toolbarRightInset: singleCrystal ? measCalcCrystal.toolbarRightInset : measCalcPowder.toolbarRightInset

            SingleCrystalChart {
                id: measCalcCrystal

                objectName: "singleCrystal.measCalc"
                anchors.fill: parent
                // Nothing of an experiment without both values is drawn, not even the previous experiment's points.
                visible: measCalcTab.singleCrystal && measCalcTab.available
                comparison: true
                experiment: measCalcTab.singleCrystal ? measCalcTab.experiment : null
                project: view.project
                shown: measCalcTab.shown && measCalcTab.singleCrystal && measCalcTab.available
            }
            MeasCalcChart {
                id: measCalcPowder

                anchors.fill: parent
                visible: !measCalcTab.singleCrystal && measCalcTab.available
                experiment: measCalcTab.singleCrystal ? null : measCalcTab.experiment
                shown: measCalcTab.shown && !measCalcTab.singleCrystal && measCalcTab.available
            }
        },
        CorrelationChart {
            id: correlationChart
            opacity: SwipeView.isCurrentItem ? 1 : 0

            project: view.project
            shown: view.drawn && SwipeView.isCurrentItem
        },
        Item {
            id: stackedTab
            opacity: SwipeView.isCurrentItem ? 1 : 0

            readonly property bool shown: view.drawn && SwipeView.isCurrentItem

            ScanViewChart {
                id: stackedChart

                anchors.fill: parent
                visible: !view.singleCrystals
                project: view.project
                mode: "stacked"
                shown: stackedTab.shown && !view.singleCrystals
            }
            SingleCrystalChart {
                id: stackedCrystals

                objectName: "singleCrystal.stacked"
                anchors.fill: parent
                visible: view.singleCrystals
                stackedExperiments: view.singleCrystals ? view.project.singleCrystalExperiments : []
                project: view.project
                shown: stackedTab.shown && view.singleCrystals
            }
        },
        ScanViewChart {
            id: mapChart
            opacity: SwipeView.isCurrentItem ? 1 : 0

            project: view.project
            mode: "map"
            shown: view.drawn && SwipeView.isCurrentItem
        },
        EvolutionChart {
            id: evolutionChart
            opacity: SwipeView.isCurrentItem ? 1 : 0

            project: view.project
            shown: view.drawn && SwipeView.isCurrentItem
        }
    ]

    // The structures on the Structure tab, the experiments on the others (edi ADR-0017 §7).
    MainAreaBlockSelector {
        id: blockSelector

        readonly property bool experiments: !view.structureShown
        // Shown over the experiments, the rows it shows have their scan values read: the shown experiment's and the
        // open list's (ProjectViewModel.setExperimentListShown, watchExperimentRow).
        readonly property bool listShown: view.drawn && experiments && visible
        // The open list's rows under an owner of their own, shown only while the list is open; the shown experiment
        // under the selector's.
        // Every registration is bound to the project it was made with, released there (a delegate saves its watcher,
        // so a new project's watcher never releases the old one's rows), as the Experiments table's rows do.
        function watcherFor(project: ProjectViewModel): var {
            return (index, on) => project.watchExperimentRow(popupOwner, index, on);
        }
        rowWatcher: experiments && view.project ? watcherFor(view.project) : null
        readonly property bool popupShown: listShown && datasetPopup.opened
        QtObject {
            id: popupOwner
        }
        readonly property int watchedRow: experiments && view.project ? view.project.currentExperimentIndex : -1
        // The project the shown flags and the selected row's watch are registered with, and that row.
        property ProjectViewModel registered: null
        property int watching: -1
        function release(): void {
            if (registered === null)
                return;
            registered.setExperimentListShown(blockSelector, false);
            registered.setExperimentListShown(popupOwner, false);
            if (watching >= 0)
                registered.watchExperimentRow(blockSelector, watching, false);
            registered = null;
            watching = -1;
        }
        function register(): void {
            release();
            registered = view.project;
            if (registered === null)
                return;
            registered.setExperimentListShown(blockSelector, listShown);
            registered.setExperimentListShown(popupOwner, popupShown);
            watching = watchedRow;
            if (watching >= 0)
                registered.watchExperimentRow(blockSelector, watching, true);
        }
        onWatchedRowChanged: {
            if (registered === null || registered !== view.project)
                return register();
            if (watching >= 0)
                registered.watchExperimentRow(blockSelector, watching, false);
            watching = watchedRow;
            if (watching >= 0)
                registered.watchExperimentRow(blockSelector, watching, true);
        }
        onListShownChanged: if (registered)
            registered.setExperimentListShown(blockSelector, listShown)
        onPopupShownChanged: if (registered)
            registered.setExperimentListShown(popupOwner, popupShown)
        Connections {
            target: view
            function onProjectChanged() {
                blockSelector.register();
            }
        }
        Component.onCompleted: register()
        Component.onDestruction: release()

        visible: blocks !== null && blocks.count > 0
        areaWidth: view.width
        current: view.shown
        // The whole width with the standard padding on every view, the structure view's included; only the controls
        // row below is centred (the owner, 2026-11-17).
        // The experiments (edi ADR-0134), and beside them the current experiment's datasets when it has several.
        blocks: view.project ? (experiments ? view.project.experimentGroups : view.project.structures) : null
        blocksTextRole: experiments ? "name" : "label"
        blockKind: experiments ? "experiment" : "structure"
        // Each experiment's ×N chip after its name, as its Datasets cell shows it: none without measured data.
        project: view.project
        chipFor: experiments && view.project ? (index => !view.project.scan && (view.project.experimentGroups.item(index, "experiment") as ExperimentViewModel)?.calculationOnly ? null : view.project.experimentGroups.tagsAt(index, "datasetsTag")[0] ?? null) : null
        outcomeRole: experiments ? "fitOutcome" : ""
        currentOutcome: experiments && view.project && view.project.currentExperiment ? view.project.currentExperiment.fitOutcome : ""
        blockIndex: view.project ? (experiments ? view.project.currentExperimentGroup : view.project.currentStructureIndex) : -1
        onBlockActivated: index => {
            if (experiments)
                view.project.selectExperimentGroup(index);
            else
                view.project.currentStructureIndex = index;
        }
        datasets: experiments && view.project ? view.project.datasets : null
        datasetTemplateRole: experiments && view.project !== null && view.project.scan ? "isTemplate" : ""
        currentDatasetTemplate: experiments && view.project !== null && view.project.scan && view.project.currentExperimentIndex === view.project.templateIndex
        datasetIndex: experiments && view.project ? view.project.currentDatasetIndex : -1
        onDatasetActivated: index => {
            const project = view.project;
            project.currentExperimentIndex = project.scan ? index : Number(project.datasets.text(index, "block"));
        }
    }

    // The area a view fills: all below the tabs, down to the status bar, with the selector, the view's toolbar and the
    // buttons at the bottom left. A tutorial step on a view as a whole frames this.
    Item {
        id: viewPane
        objectName: "mainArea.viewPane"
        anchors.fill: parent
        anchors.topMargin: view.children.length > 1 ? view.children[1].y - blockSelector.reservedHeight : 0
    }
    readonly property Item pane: viewPane
    // The buttons at the bottom left, over the views: the frame around a part of a view keeps clear of them.
    readonly property list<Item> cornerButtons: [saveImage, saveData]
    // The tabs' view (the base's SwipeView, the main area's second child, anchored under the tab bar) starts below the
    // selector.
    Binding {
        target: view.children.length > 1 ? view.children[1].anchors : null
        property: "topMargin"
        value: blockSelector.reservedHeight
    }

    // Save image for the shown tab, in the main view's bottom-left corner, inset as the toolbar buttons are spaced (the
    // owner, 2026-11-16). Each tab's view names what it saves (imageItem, imageToolbar, imageName, imageCropsToolbar).
    SaveImageButton {
        id: saveImage

        readonly property var source: ({
                "structure": view.hasStructures ? structureView.imageItem : null,
                "pattern": view.hasExperiments && !view.dataPending ? chartView.imageItem : null,
                "meascalc": measCalcTab.available ? (measCalcTab.singleCrystal ? measCalcCrystal.imageItem : measCalcPowder.imageItem) : null,
                "evolution": evolutionChart.imageItem,
                "stacked": view.singleCrystals ? stackedCrystals.imageItem : stackedChart.imageItem,
                "map": mapChart.imageItem,
                "correlations": correlationChart.imageItem
            })[view.currentKey] ?? null

        objectName: "mainArea.saveImage"
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.leftMargin: AppSizes.toolbarSpacing
        anchors.bottomMargin: AppSizes.toolbarSpacing
        z: 2
        visible: source !== null
        target: source
        toolbar: source ? source.imageToolbar : null
        fileName: source ? source.imageName : "image"
        cropToolbar: source ? source.imageCropsToolbar : true
    }

    // The shown pattern's numbers or the shown structure, beside Save image (edi ADR-0145).
    SaveDataButton {
        id: saveData
        objectName: "mainArea.saveDataRow"
        anchors.left: saveImage.right
        anchors.bottom: saveImage.bottom
        anchors.leftMargin: AppSizes.toolbarSpacing
        z: 2
        project: view.project
        pattern: saveImage.source !== null && ["pattern", "meascalc", "stacked", "map"].includes(view.currentKey)
        structure: saveImage.source !== null && view.currentKey === "structure"
    }

    // The Structure and Pattern tabs' empty states, as the pages had them: on the shown tab, when it has nothing to draw.
    EmptyStateLabel {
        objectName: "mainArea.emptyState"
        anchors.centerIn: parent
        visible: (view.currentKey === "structure" && !view.hasStructures) || (view.currentKey === "pattern" && !view.hasExperiments)
        text: view.currentKey === "structure" ? qsTr("No structure yet") : qsTr("No pattern yet")
    }
    // The same look for a linked file that is not here yet, with the button that fetches it.
    Column {
        objectName: "mainArea.dataPending"
        // In the middle of the room below the tabs and the selector.
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: ((view.bar ? view.bar.height : 0) + blockSelector.reservedHeight) / 2
        width: parent.width - 2 * EaStyle.Sizes.fontPixelSize
        spacing: EaStyle.Sizes.fontPixelSize
        visible: view.currentKey === "pattern" && view.dataPending

        EmptyStateLabel {
            width: parent.width
            // One line, smaller in a narrow window, so the button below it stays in view.
            wrapMode: Text.NoWrap
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: EaStyle.Sizes.fontPixelSize
            text: qsTr("Data not downloaded yet")
        }
        // The bordered button of Create experiment and Load experiment, as wide, so it reads as a button.
        EaElements.SideBarButton {
            objectName: "mainArea.downloadData"
            anchors.horizontalCenter: parent.horizontalCenter
            width: (EaStyle.Sizes.sideBarContentWidth - 2 * EaStyle.Sizes.fontPixelSize) / 3
            fontIcon: "ed:updates"
            text: qsTr("Download")
            onClicked: view.project.downloadCollectionData()
        }
    }
}
