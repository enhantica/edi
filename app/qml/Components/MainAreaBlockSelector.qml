// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle

import edi.app

// The page's block selector as a row of its own at the top of the main area, under the tab bar (edi ADR-0017 §7):
// the combo box filling the width, then the previous and next buttons, ending where the chart toolbar below ends
// (`rightInset`), on the chart background, with the chart toolbar's margin above it and no line under it: the chart
// keeps its own margin above its toolbar, so one margin separates the two (owner, 2026-10-05). Placed by the main
// area (WorkflowPage), whose tabs' view starts `reservedHeight` lower so the charts give up that height.
Item {
    id: placement
    objectName: "mainArea.blockSelectorRow"

    property alias blocks: selector.blocks
    property alias blocksTextRole: selector.blocksTextRole
    property alias blockKind: selector.blockKind
    property alias chipFor: selector.chipFor
    // edi ADR-0134: an experiment with several datasets has a second selector, of its datasets, beside the experiment's
    // (the owner, 2026-12-07). Its rows are told to `rowWatcher` (a scan's values are read for the rows its list draws).
    property ProjectViewModel project: null
    property var datasets: null
    property int datasetIndex: -1
    property alias rowWatcher: datasetSelector.rowWatcher
    property alias datasetTemplateRole: datasetSelector.templateRole
    property alias currentDatasetTemplate: datasetSelector.currentTemplate
    signal datasetActivated(int index)
    readonly property bool showsDatasets: blockKind === "experiment" && datasets !== null && datasets.count > 1
    readonly property alias popup: selector.popup
    readonly property alias datasetPopup: datasetSelector.popup
    property alias blockIndex: selector.blockIndex
    property alias outcomeRole: selector.outcomeRole
    property alias currentOutcome: selector.currentOutcome
    property alias templateRole: selector.templateRole
    property alias currentTemplate: selector.currentTemplate
    signal blockActivated(int index)

    // The main area's width and its tab bar's height.
    property real areaWidth: 0
    property real tabBarHeight: EaStyle.Sizes.tabBarHeight
    property real rightInset: AppSizes.selectorRowRightMargin
    // Its page is shown: only then does it tell the chart toolbars where it ends.
    property bool current: false
    // In the bottom-sidebar layout the selector and the chart toolbar share one row (the owner, 2026-11-22): the
    // toolbar keeps its whole width and the selector takes the rest, its text cut; when that leaves the selector too
    // little (under 30 em, about ten characters of a file name beside its number, icons and temperature), the toolbar
    // goes back to a row of its own.
    readonly property real rowRoom: areaWidth - leftMargin - rightInset
    readonly property real sharedWidth: Math.floor(rowRoom - AppSizes.toolbarNaturalWidth - margin)
    readonly property bool sharesRow: EaStyle.Sizes.sideBarBelow && AppSizes.toolbarNaturalWidth > 0 && sharedWidth >= EaStyle.Sizes.fontPixelSize * 30

    // The chart's own margin above its toolbar, here also above the row (PatternChart.topMargin); on the left the
    // main area's margin (owner, 2026-10-05).
    readonly property real margin: EaStyle.Sizes.fontPixelSize
    readonly property real leftMargin: AppSizes.mainAreaMargin
    // The margin above the row and the row; the chart's own margin above its toolbar is the one below it.
    readonly property real reservedHeight: visible && !sharesRow ? margin + height : 0

    x: leftMargin
    y: tabBarHeight + margin
    width: sharesRow ? sharedWidth : rowRoom
    Binding {
        target: AppSizes
        property: "selectorRowReserve"
        // Measured from the selector's left edge, which the toolbar below knows as its leftEdge.
        value: placement.visible && placement.sharesRow ? placement.width + placement.margin : 0
        when: placement.current
        restoreMode: Binding.RestoreNone
    }
    // Every selector's height, from the start: a selector made visible has none until its row is laid out, and the
    // charts below would be laid out and drawn twice.
    height: EaStyle.Sizes.comboBoxHeight

    // The row's band, across the main area, in the chart's background.
    Rectangle {
        x: -placement.leftMargin
        y: -placement.margin
        // Only its own part of the row when the chart toolbar shares it, so the band never covers the toolbar.
        width: placement.sharesRow ? placement.leftMargin + placement.width + placement.margin : placement.areaWidth
        height: placement.height + 2 * placement.margin
        color: EaStyle.Colors.chartBackground
    }

    readonly property bool showsBanks: blockKind === "experiment" && project !== null && project.bankLabels.length > 1
    // With one experiment and one measured dataset, choosing the bank is enough.
    readonly property bool showsExperiment: !showsBanks || showsDatasets || (blocks !== null && blocks.count > 1)
    // The selectors share the row, a toolbar group's gap apart.
    readonly property real groupGap: AppSizes.toolbarSpacing * 4
    readonly property int parts: (showsExperiment ? 1 : 0) + (showsDatasets ? 1 : 0) + (showsBanks ? 1 : 0)
    readonly property real selectorWidth: Math.floor((width - (parts - 1) * groupGap) / parts)

    BlockSelector {
        id: selector
        objectName: "mainArea.blocks"
        visible: placement.showsExperiment
        width: placement.selectorWidth
        project: placement.project
        backgroundColor: EaStyle.Colors.chartBackground
        onBlockActivated: index => placement.blockActivated(index)
    }
    BlockSelector {
        id: datasetSelector
        objectName: "mainArea.datasets"
        visible: placement.showsDatasets
        x: placement.showsExperiment ? placement.selectorWidth + placement.groupGap : 0
        width: placement.selectorWidth
        project: placement.project
        backgroundColor: EaStyle.Colors.chartBackground
        blocks: placement.showsDatasets ? placement.datasets : null
        blocksTextRole: "name"
        blockKind: "dataset"
        outcomeRole: "fitOutcome"
        currentOutcome: Session.project && Session.project.currentExperiment ? Session.project.currentExperiment.fitOutcome : ""
        blockIndex: placement.datasetIndex
        onBlockActivated: index => placement.datasetActivated(index)
    }
    SeriesSelectors {
        id: bankSelector
        objectName: "mainArea.series"
        visible: placement.showsBanks
        pointShown: false
        x: (placement.parts - 1) * (placement.selectorWidth + placement.groupGap)
        width: placement.selectorWidth
        project: placement.showsBanks ? placement.project : null
        viewKey: AppState.mainView?.currentKey ?? ""
    }
}
