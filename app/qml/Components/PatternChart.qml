// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtQml.Models
import QtGraphs

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Globals as EaGlobals

import edi.app

// The pattern chart (edi ADR-0017 §15, ADR-0021): three panes on one shared x range — the main pane
// (measured with uncertainty, calculated, background), one row of Bragg ticks per structure, the residual
// — under a toolbar. Its proportions, borders, tick counts, legend and toolbar are
// easydiffractionbeta's (its QtCharts1dTab.qml). It computes nothing: PatternChartController asks the core for
// the presentation and replaces the series below; this file only lays them out and passes the pointer on.
Item {
    id: chart

    // Whether the chart's plotted data are drawn under `rect` (window coordinates): a tutorial callout over the chart
    // sits only where they are not.
    function tutorialPlotted(rect: rect): bool {
        return ApplicationInfo.plottedUnder(chart, rect);
    }

    // Find k on the chart (owner, 2026-11-27): the peaks the parent's kept fit leaves unexplained, the strongest marked
    // to start with; a click marks or drops the one nearest it, and Find k ranks the propagation vectors the marked
    // ones allow.
    property bool findKPage: false
    // The current experiment's k search, held by the project: this chart draws its candidates and marks and
    // passes clicks on; the Experiment page's k search group shows and edits the same marks.
    readonly property var kState: chart.axisProject ? chart.axisProject.kSearch : ({})
    readonly property bool peakMode: chart.findKPage && kState.active === true
    // A marking session ends with its pending tap and its click state.
    onPeakModeChanged: {
        markClick.stop();
        pointer.lastClickAt = 0;
    }
    // The table keeps the current experiment's marks when marking stops.
    readonly property bool marksForExperiment: chart.findKPage && chart.axisProject !== null && kState.experiment === chart.axisProject.currentExperimentIndex
    readonly property var peakCandidates: marksForExperiment ? kState.candidates : []
    readonly property var peakMarks: marksForExperiment ? kState.marks : []
    readonly property string peakNote: peakMode ? kState.note : ""
    // Each marked peak's role under the best-ranked k of the last search on these marks, by candidate index.
    // A role per mark (peakMarks' order) once the k dialog selects a row; empty before a search.
    readonly property var peakRoles: marksForExperiment ? kState.roles : []
    property int selectedMark: -1
    // The marked peak under the pointer or under its table row in the k search group, by candidate index, else -1: its
    // line and pin turn grey, and its row is highlighted (owner, 2026-11-27).
    property int hoveredMark: -1
    // A few pixels on the chart's axis: how near a line a click drops its mark, and the pointer finds it.
    readonly property real markReach: 4 * (controller.xMax - controller.xMin) / Math.max(1, pointer.width)
    // A zoom, pan or resize moves the lines under a still pointer: the hover is found again at the next move, and the
    // grey line and hand do not stay on a line the pointer no longer covers.
    onMarkReachChanged: chart.hoveredMark = -1
    readonly property real viewStart: controller.xMin
    onViewStartChanged: chart.hoveredMark = -1
    // The mark under the pointer, decided where a click's removal is (kMarkAt), so hover and click agree.
    function markAt(x) {
        return chart.marksForExperiment ? chart.axisProject.kMarkAt(x, chart.markReach) : -1;
    }
    // The Experiment page's chart is the one the sidebar's k search group edits.
    Binding {
        target: AppState
        property: "kChart"
        value: chart
        when: chart.findKPage
        restoreMode: Binding.RestoreBindingOrValue
    }
    readonly property Component kVector: kVectorComponent
    readonly property Component analysis: analysisComponent
    // The open Find k dialog, also while it still searches; it destroys itself on closing.
    property KVectorPopup kVectorPopup: null

    readonly property bool wholeAxisShown: controller.viewRanges.every(end => isNaN(end))
    // Shows the axis from `low` to `high` as a box drawn over them would, or the whole pattern for NaN.
    function showAxisRange(low: real, high: real) {
        if (isNaN(low)) {
            controller.reset();
            return;
        }
        const area = mainView.plotArea;
        const pixel = value => (value - controller.xMin) / (controller.xMax - controller.xMin) * area.width;
        controller.zoomTo(pixel(low), pixel(high), 0, area.height);
    }

    function setPeakMode(on) {
        // Marks are placed and drawn on the pattern's own axis: marking shows it, and the axis box waits until
        // marking stops.
        if (on && controller.xAxis !== "native") {
            if (chart.axisProject) {
                chart.axisProject.forgetLastError();
                chart.axisProject.patternXAxis = "native";
                Session.reportRefusal(chart.axisProject.lastError);
                if (chart.axisProject.patternXAxis !== "native")
                    return;
            } else
                controller.xAxis = "native";
        }
        if (chart.axisProject)
            chart.axisProject.setKSearchActive(on);
    }
    // Find k: one snapshot of the parent, the experiment, its calculation and the marks, taken now and kept by the
    // project; the k dialog, the analysis and Add receive its identity and Add refuses it once anything in it
    // changed.
    function openKVectors() {
        if (chart.kVectorPopup)
            return;
        // Find k ends the plot gesture and includes its last tap in the snapshot.
        markClick.commitPending();
        pointer.lastClickAt = 0;
        const snapshot = chart.axisProject.kSnapshot();
        if (!snapshot.id)  // refused: nothing marked, or the parent no longer the experiment's one crystal
            return;
        const popup = chart.kVector.createObject(Overlay.overlay, {
            project: chart.axisProject,
            snapshot: snapshot
        }) as KVectorPopup;
        popup.chosen.connect((k, rank, members) => chart.openAnalysis(k, rank, snapshot, members));
        chart.kVectorPopup = popup;
        popup.open();
    }
    function openAnalysis(k, rank, snapshot, members) {
        if (!chart.axisProject.kSnapshotCurrent(snapshot.id) || !chart.axisProject.takesChanges())
            return;
        const analysis = chart.analysis.createObject(Overlay.overlay, {
            project: chart.axisProject,
            structureIndex: snapshot.parent,
            structure: chart.axisProject.structureAt(snapshot.parent),
            initialK: k,
            initialMembers: members ?? [],
            kSnapshotId: snapshot.id,
            kRow: rank
        }) as MagneticPopup;
        analysis.added.connect(count => {
            // Each added structure, in the order of its groups, with its BNS symbol (owner, 2026-11-28: no note).
            const added = chart.axisProject.lastMagneticAdded();
            const fullOrder = chart.axisProject.lastMagneticAddedFullOrder();
            const entries = added.map((name, i) => {
                const node = analysis.nodes[analysis.selected[i]];
                return {
                    "name": name,
                    "symbol": node ? `${node.name} ${node.bns}` : "",
                    "fullOrder": fullOrder[i] === true
                };
            });
            const dialog = addedComponent.createObject(Overlay.overlay, {
                entries: entries
            }) as MagneticAddedDialog;
            // The first added structure is already the Structure page's current one (Add selects it).
            dialog.openStructure.connect(() => EaGlobals.Vars.appBarCurrentIndex = 2);
            dialog.open();
        });
        analysis.open();
    }
    function togglePeakAt(x, reach) {
        chart.axisProject.toggleKMarkAt(x, reach);
    }

    // One accessible part in the browser, where Qt reads a flat page again for each of its items.
    Accessible.role: Accessible.Grouping
    Accessible.ignored: Qt.platform.os !== "wasm"

    // What the main view's Save image takes when this is the shown tab: the item, its toolbar (hidden while the image
    // is taken), the file name, and whether the toolbar's band is cut off.
    readonly property Item imageItem: chart
    readonly property Item imageToolbar: toolbarLines
    readonly property string imageName: "pattern"
    readonly property bool imageCropsToolbar: true

    objectName: "chart"

    property ExperimentViewModel experiment: null
    // The report's input (edi ADR-0036): set, the chart draws the report model's presentation of `reportExperiment`
    // as it is, with no toolbar and no pointer, so the wheel scrolls what holds it.
    property ReportViewModel report: null
    // The theme colours the chart draws with; a PDF's figure takes the light ones.
    property FigureColors colors: FigureColors {}
    property string reportExperiment: ""
    // Set on the Report page's preview figure: its toolbar with the buttons that act on this figure alone (hover, pan,
    // box zoom, reset); the PDF's copies leave it unset and draw no toolbar.
    property bool reportToolbar: false
    // The pointer, the hover read-outs and the toolbar: an app chart's, or a report preview figure's.
    readonly property bool interactive: !chart.report || chart.reportToolbar
    // Set: the x axis is this project's `_pattern_chart.x_axis` (the Analysis page's chart, which the report follows),
    // an undoable edit saved with the project; else the chart's own choice.
    property ProjectViewModel axisProject: null
    // "pattern" for the app's one pattern chart, whose y scale is an app setting (edi ADR-0031 §2); none for a report
    // figure, whose options are its own.
    property string settingsPage: ""
    // A single crystal's reflections on Q or sinθ/λ (SingleCrystalChart): the x box offers the single crystal's
    // views, a second box F² or F, and the measured styles add Bars (the owner, 2026-11-16).
    property bool singleCrystal: false
    // The single crystal's structure colour, its ticks' (the calculated colour until there are ticks).
    readonly property color structureColor: controller.braggColors.length > 0 ? controller.braggColors[0] : controller.calculatedColor
    // The y scale's tokens as the settings keep them, in PatternChartController.YScale's order.
    readonly property var scaleTokens: ["linear", "sqrt", "log"]
    // The chart is on the page and the tab the window shows: its page binds it (the owner's one-redraw
    // rule). A chart not shown keeps its last drawing and refreshes once, with the latest result, when it
    // is shown again; a chart no page hides is shown.
    property bool shown: true
    // Every curve hidden but the measured data, with the panes left empty (PatternChartController).
    function hideAllButMeasured() {
        controller.hideAllButMeasured();
    }

    readonly property real em: EaStyle.Sizes.fontPixelSize
    // A report figure has the same padding on all four sides as its control buttons have above its plot (the owner,
    // 2026-11-24): the main area's margin.
    // Less what the y title's line keeps beside its letters, so the letters stand at the margin.
    readonly property real sideMargin: chart.report ? AppSizes.mainAreaMargin - Math.round(em * 0.35) : em
    // The room round the chart, as in easydiffractionbeta: above the toolbar, and between the plot areas' right
    // border and the chart's edge.
    // Every length the panes are laid out by is a whole number of pixels, so the plot areas begin and end on
    // pixels: their 1 px borders and grid lines are sharp, and a pointer position is a position in the plot.
    // One gap (the owner, 2026-10-02): above the toolbar and below the x title.
    readonly property real toolbarGap: chart.report ? AppSizes.mainAreaMargin : em
    readonly property real topMargin: toolbarGap
    readonly property real bottomMargin: chart.report ? toolbarGap - Math.round(em * 0.3) : toolbarGap  // as at the side
    // The main area's margin (owner, 2026-10-05): right of the plot areas, left of the toolbar's drop-downs, and
    // from the toolbar down to the main plot area.
    readonly property real rightMargin: AppSizes.mainAreaMargin
    readonly property real toolbarLeft: AppSizes.mainAreaMargin
    readonly property real belowToolbar: AppSizes.mainAreaMargin
    // The x labels and the x title, under the bottom pane only; and the gutter the y titles are drawn in. The
    // titles are this file's own labels: Qt Graphs draws an axis title over the axis labels. A view keeps room
    // for its x axis under its plot area, labelled or not: `alignPanes` measures it, so the panes' heights
    // below are their plot areas' heights.
    property real xLabelsHeight: Math.round(em * 1.9)
    property real mainAxisHeight: 0
    readonly property real xTitleHeight: Math.round(em * 1.7)
    // Qt Graphs keeps 15 px between a plot area and its labels for the tick marks, which this chart does not
    // draw: the y labels are moved right by it, to end beside the plot area as easydiffractionbeta's do, and
    // the x labels and the x title up by `labelLift`.
    readonly property real tickRoom: 15
    readonly property real labelLift: tickRoom - Math.round(em * 0.4)
    readonly property real titleGutter: Math.round(em * 1.6)
    // The toolbar ends at the plot areas' right border, one em above the main one. A report figure has no toolbar; its
    // plot starts no closer to the frame's top than to its sides (the owner, 2026-10-13).
    readonly property real topHeight: chart.report && !chart.reportToolbar ? Math.max(sideMargin, rightMargin) + (chart.reliability !== "" ? Math.round(em * 1.5) : 0) : topMargin + toolbarLines.height + belowToolbar + (chart.reliability !== "" ? Math.round(em * 1.5) : 0)
    // A report figure's reliability text (edi::reliability_text), above its main plot at the left; the app's own
    // charts show it in the page's selector line.
    readonly property string reliability: chart.report && chart.report.modelRevision >= 0 ? chart.report.reliability(chart.reportExperiment) : ""
    // The panes' heights, as easydiffractionbeta divides them: of what the toolbar and the x axis leave, the
    // main pane takes 0.7 and the residual 0.3, each less half of what the tick rows take between them. A
    // structure's row is 1.5 em high, in a pane half an em higher.
    readonly property real paneGap: em
    readonly property real braggPaneHeight: controller.braggRows > 0 ? Math.round((0.5 + 1.5 * controller.braggRows) * em) : 0
    readonly property real between: controller.braggRows > 0 ? braggPaneHeight + 2 * paneGap : paneGap
    readonly property real shared: Math.max(0, height - topHeight - xLabelsHeight + labelLift - xTitleHeight - bottomMargin)
    // With no residual (nothing measured) the tick rows are directly under the main pane, which takes the rest.
    // In a low window both panes keep their least height where the room holds them.
    readonly property real panes: shared - between
    readonly property real residualShare: shared * 0.3 - between / 2
    readonly property real mainHeight: Math.round(controller.hasResidual ? (residualHeight === Math.round(residualShare) ? shared * 0.7 - between / 2 : panes - residualHeight) : controller.braggRows > 0 ? shared - paneGap - braggPaneHeight : shared)
    readonly property real residualHeight: !controller.hasResidual ? 0 : Math.round(!chart.report && panes >= AppSizes.paneMinimum + AppSizes.residualMinimum - em ? Math.min(Math.max(residualShare, AppSizes.residualMinimum), Math.max(AppSizes.residualMinimum - em, panes - AppSizes.paneMinimum)) : residualShare)
    // The pane the x labels and the x title are under: the lowest one shown — the residual, else the tick
    // rows, else the main pane.
    readonly property GraphsView bottomView: controller.hasResidual ? residualView : controller.braggRows > 0 ? braggView : mainView

    // The values at an axis' ticks: its anchor and every whole interval from it, within its range.
    function tickValues(axis: ValueAxis): list<real> {
        return ApplicationInfo.patternTickValues(axis);
    }
    // The y labels are NumberText's (the owner, 2026-10-11): `2.5e8` on an axis of large intensities, one
    // exponent for the axis. Each axis' ticks are written in one form, on the main pane in their original
    // values on its scale.
    function yValues(axis: ValueAxis, scale: int): list<real> {
        return ApplicationInfo.patternYValues(axis, scale);
    }
    // All ticks of an axis in one form (NumberText.axisFormat): 500, 1000, 1500. The controller picks
    // each step so the widest label, written in `labelFont`, leaves room between neighbours.
    readonly property var mainYFormat: NumberText.axisFormat(yValues(mainY, controller.yScale), false)
    readonly property var residualYFormat: NumberText.axisFormat(yValues(residualY, PatternChartController.Linear), false)
    // The x labels by the same rule, every pane's from the main pane's ticks (they share the x range). Qt Graphs prints
    // each tick with enough decimals for `yLabelText` to find it, so 2.5 is never read as 3.
    readonly property var xFormat: NumberText.axisFormat(tickValues(mainX), false)
    // A y label's text: Qt Graphs gives the label its own text of the tick's display value, which names the
    // nearest tick.
    function yLabelText(text: string, axis: ValueAxis, scale: int, format: var): string {
        return ApplicationInfo.patternYLabelText(text, axis, scale, format);
    }
    FontMetrics {
        id: labelMetrics
        font: titleProbe.font
    }
    EaElements.Label {
        id: titleProbe
        visible: false
    }
    // The room the widest y label takes beside the plot areas, so the y titles stay clear of the labels.
    readonly property real yLabelsRoom: ApplicationInfo.patternYLabelsRoom()
    onYLabelsRoomChanged: Qt.callLater(alignPanes)

    // The three plot areas share their left edge. Each view lays its own y labels out, and their widths
    // differ, so each view's left margin makes up the difference. Assigned, not bound: the plot area follows
    // the margin, and a binding on it would read as a loop.
    function alignPanes() {
        ApplicationInfo.patternAlignPanes();
    }

    // A pane's theme (ChartTheme): the labels themselves are `AxisLabel`s; the theme's font is the size the axis keeps
    // room for.
    component PaneTheme: ChartTheme {
        labelTextColor: chart.colors.chartLabels
    }

    // An axis label: the app's label, in the app's font and size (easydiffractionbeta's chart labels), placed
    // as Qt Graphs asks. With `original`, it shows the original value of the display value Qt Graphs printed
    // (edi ADR-0021 §5): the main y axis on the square-root and log scales.
    // The axes take their labels as literals: a delegate named by its id is bound only after Qt Graphs, in a chart made a
    // slice at a time, may have drawn its own labels, which it then keeps.
    component AxisLabel: Item {
        id: axisLabel

        property string text: ""
        property int horizontalAlignment: Text.AlignHCenter
        property int verticalAlignment: Text.AlignVCenter
        // A label is written by NumberText (`yLabelText`) from the tick Qt Graphs printed.
        property ValueAxis axis: null
        property var format: null
        // The scale the axis' values are read on: the label is printed again when it changes.
        property int valueScale: PatternChartController.Linear
        // Where the label is moved to, from where Qt Graphs put it.
        property real moveX: 0
        property real moveY: 0

        implicitWidth: axisText.implicitWidth
        implicitHeight: axisText.implicitHeight

        // As wide as its text at least: Qt Graphs sizes the box from its own text and font, narrower than the app's,
        // and the label then ran past it (N1). It keeps its aligned edge: a right-aligned y label grows to the left,
        // into the room the chart keeps for the widest one (yLabelsRoom); a centred one both ways.
        EaElements.Label {
            id: axisText
            readonly property real grown: Math.max(0, implicitWidth - axisLabel.width)
            x: axisLabel.moveX - (axisLabel.horizontalAlignment === Text.AlignRight ? grown : axisLabel.horizontalAlignment === Text.AlignHCenter ? grown / 2 : 0)
            y: axisLabel.moveY
            width: Math.max(axisLabel.width, implicitWidth)
            height: axisLabel.height
            horizontalAlignment: axisLabel.horizontalAlignment
            verticalAlignment: axisLabel.verticalAlignment
            color: chart.colors.chartLabels
            text: axisLabel.axis !== null && axisLabel.format !== null ? chart.yLabelText(axisLabel.text, axisLabel.axis, axisLabel.valueScale, axisLabel.format) : axisLabel.text
        }
    }

    // A pane's grid and border, behind everything the pane draws: a hairline at each tick of its two axes
    // in the chart's grid colour, and the plot area's rectangle, closed on all four sides, in the chart's axis
    // colour.
    component PaneGrid: Rectangle {
        id: grid

        required property GraphsView pane
        required property ValueAxis horizontal
        required property ValueAxis vertical
        // The grid lines across the pane, one at each y tick. The lines down it, one at each x tick, are in
        // every pane, so each is one column through all of them; the Bragg rows have those and no others.
        property bool rows: true

        // The ticks of one axis as shares of its range: the anchor and every whole interval from it.
        function ticks(axis: ValueAxis): list<real> {
            return ApplicationInfo.patternGridTicks(axis);
        }

        x: pane.x + pane.plotArea.x
        y: pane.y + pane.plotArea.y
        width: pane.plotArea.width
        height: pane.plotArea.height
        visible: pane.visible
        color: "transparent"
        clip: true

        // The excluded regions (edi ADR-0021 §4): one band in each pane's plot area, under its grid and border, so
        // no band crosses the gaps between the panes or covers a border (the owner, 2026-10-02).
        Repeater {
            model: controller.excludedBands
            delegate: Rectangle {
                required property real xMin
                required property real xMax
                readonly property real span: controller.xMax - controller.xMin

                objectName: "chart.band"
                x: (xMin - controller.xMin) / span * grid.width
                width: (xMax - xMin) / span * grid.width
                height: grid.height
                color: controller.excludedColor
            }
        }
        // A grid line on the pane's edge is the border's place: it is not drawn there, so every border keeps the
        // axis colour (a tick at a range's end had drawn its lighter grid line over the border; the owner,
        // 2026-10-02).
        Repeater {
            model: grid.ticks(grid.horizontal)
            delegate: Rectangle {
                required property real modelData

                x: Math.round(modelData * (grid.width - width))
                visible: x > 0 && x < grid.width - width
                width: EaStyle.Sizes.borderThickness
                height: grid.height
                color: chart.colors.chartGridLine
            }
        }
        Repeater {
            model: grid.rows ? grid.ticks(grid.vertical) : []
            delegate: Rectangle {
                required property real modelData

                y: Math.round((1 - modelData) * (grid.height - height))
                visible: y > 0 && y < grid.height - height
                width: grid.width
                height: EaStyle.Sizes.borderThickness
                color: chart.colors.chartGridLine
            }
        }
        // The border, over the grid: the four sides in the axis colour.
        Rectangle {
            anchors.fill: parent
            color: "transparent"
            border.color: chart.colors.chartAxis
            border.width: EaStyle.Sizes.borderThickness
        }
    }

    // The title slot follows the pane. Its label can change text as series arrive.
    component PaneTitle: Item {
        id: slot
        required property GraphsView pane
        required property string titleObjectName
        property alias fullText: label.fullText
        property alias shortText: label.shortText
        property alias shrinks: label.shrinks

        x: chart.sideMargin
        y: pane.y + pane.plotArea.y
        width: chart.titleGutter
        height: Math.max(0, pane.plotArea.height)

        EaElements.Label {
            id: label
            objectName: slot.titleObjectName
            property string fullText: ""
            property string shortText: ""
            property bool shrinks: false

            // Shorten the title when the full text does not fit. The residual keeps its full font size.
            readonly property bool fits: slot.height >= fullTitle.implicitWidth
            readonly property bool fitsSmall: slot.height >= fullTitle.implicitWidth * 0.75
            readonly property bool shortShown: (shrinks ? !fitsSmall : !fits) && shortText !== ""
            text: shortShown ? shortText : fullText

            anchors.centerIn: parent
            rotation: -90
            color: chart.colors.chartLabels
            font.pixelSize: shortText !== "" && !shrinks ? EaStyle.Sizes.fontPixelSize : Math.round(EaStyle.Sizes.fontPixelSize * Math.max(0.75, Math.min(1, slot.height / Math.max(1, shortShown ? shortTitle.implicitWidth : fullTitle.implicitWidth))))
            width: Math.min(implicitWidth, slot.height)
            elide: shortText !== "" && !shrinks ? Text.ElideNone : Text.ElideRight

            Text {
                id: fullTitle
                visible: false
                text: label.fullText
                textFormat: label.textFormat
                font.family: label.font.family
                font.pixelSize: EaStyle.Sizes.fontPixelSize
            }
            Text {
                id: shortTitle
                visible: false
                text: label.shortText
                textFormat: label.textFormat
                font.family: label.font.family
                font.pixelSize: EaStyle.Sizes.fontPixelSize
            }
        }
    }

    PatternChartController {
        id: controller

        // First, so a chart made where it is not shown draws nothing until it is. Qt Graphs cannot lay a view out
        // outside a window, so a chart leaving one (a report figure being replaced) draws nothing either.
        active: chart.shown && chart.visible && chart.Window.window !== null
        experiment: chart.experiment
        report: chart.report
        colourScheme: Preferences.colourScheme
        // Each structure's curve, a report figure never (edi ADR-0017 §15).
        structureCurves: !chart.report && Preferences.structureCurves
        // Hiding a curve from the legend keeps the y range, or fits it to the curves still shown (Preferences).
        hiddenFitsRange: Preferences.chartHiddenRange === "fit"
        // The app's one pattern chart follows the project's x axis (which the report follows too) and the app's y scale.
        xAxis: chart.singleCrystal ? (Preferences.singleCrystalXAxis === "sin_theta_over_lambda" ? "sin_theta_over_lambda" : "q") : chart.axisProject ? chart.axisProject.patternXAxis : "native"
        squared: Preferences.singleCrystalPatternQuantity !== "f"
        thinBars: Preferences.singleCrystalThinBars
        includedOnly: !chart.report && Preferences.chartIncludedOnly
        subtractBackground: !chart.report && Preferences.chartSubtractBackground
        yScale: chart.settingsPage === "pattern" ? Math.max(0, chart.scaleTokens.indexOf(Preferences.patternYScale)) : PatternChartController.Linear
        reportExperiment: chart.reportExperiment
        dark: chart.colors.isDarkPalette
        plotWidth: mainView.plotArea.width
        plotHeight: mainView.plotArea.height
        labelFont: titleProbe.font
        residualPlotHeight: residualView.visible ? residualView.plotArea.height : 0
        devicePixelRatio: Screen.devicePixelRatio
        // A box zoom, a wheel zoom and a reset move the ranges as easydiffractionbeta's charts did.
        animationDuration: EaStyle.Times.chartAnimation
        measuredSeries: measuredLine
        measuredLayer: measuredLayer
        calculatedSeries: calculatedLine
        backgroundSeries: backgroundLine
        residualSeries: residualLine
        // How the measured pattern is drawn, one app setting for every pattern chart; a report's chart keeps its own.
        // A single crystal without measured reflections draws its calculated ones as bars (the owner, 2026-11-16).
        measuredStyle: !chart.singleCrystal ? Preferences.patternMeasuredStyle : chart.experiment !== null && chart.experiment.singleCrystalReflections.simulated ? "bars" : Preferences.singleCrystalMeasuredStyle
    }

    // Save image's background (SaveImageButton): none while a transparent image is taken.
    property bool transparentImage: false
    Rectangle {
        anchors.fill: parent
        color: chart.transparentImage ? "transparent" : chart.colors.chartBackground
    }

    PaneGrid {
        objectName: "chart.frame.main"
        pane: mainView
        horizontal: mainX
        vertical: mainY
    }
    PaneGrid {
        objectName: "chart.frame.bragg"
        pane: braggView
        horizontal: braggX
        vertical: braggY
        rows: false
    }
    PaneGrid {
        objectName: "chart.frame.residual"
        pane: residualView
        horizontal: residualX
        vertical: residualY
    }

    // The measured points and their error bars, over the grid and behind every line: the measured line and
    // the calculated curve are drawn over them.
    MeasuredLayer {
        id: measuredLayer

        objectName: "chart.measured"
        x: mainView.x + mainView.plotArea.x
        y: mainView.y + mainView.plotArea.y
        width: mainView.plotArea.width
        height: mainView.plotArea.height
        color: controller.measuredColor
        // A single crystal's measured points are filled light, as the band is (the owner, 2026-11-16).
        fillColor: chart.singleCrystal ? Qt.alpha(controller.measuredColor, 0.3) : controller.measuredColor
        markerSize: 5
        xMin: controller.xMin
        xMax: controller.xMax
        yMin: controller.yMin
        yMax: controller.yMax
    }

    // Where the toolbar's span ends: with the block selector row above, or in a report preview, which has no such row, at
    // the plot areas' right border.
    readonly property real toolbarRightInset: chart.report ? width - (mainView.x + mainView.plotArea.x + mainView.plotArea.width) : AppSizes.selectorRowRightMargin

    // The toolbar, the one rule of every chart's (ToolbarLines; the owner, 2026-10-24): every control on one line,
    // centred under the block selector row, when they fit; else the comboboxes above and the buttons below. The
    // comboboxes: the y scale, linear, square root or log, the x axis, the experiment's own (2θ or time-of-flight) or
    // d-spacing (owner, 2026-10-05), and how the measured data are drawn; the buttons, the chart toolbar's.
    ToolbarLines {
        id: toolbarLines

        objectName: "chart.toolbar"
        x: 0
        y: chart.topMargin
        width: chart.width
        height: implicitHeight
        visible: chart.interactive
        leftEdge: chart.toolbarLeft
        rightEdge: chart.width - chart.toolbarRightInset

        ToolbarComboBox {
            objectName: "chart.toolbar.yscale"
            // An app setting: a report figure keeps the project's.
            visible: !chart.report
            toolTip: qsTr("Y scale")
            model: [qsTr("Linear"), qsTr("Square root"), qsTr("Log")]
            // The closed box names its axis (owner, 2026-10-05), its value capitalised (the owner, 2026-10-27).
            closedTexts: [qsTr("y: Linear"), qsTr("y: Square root"), qsTr("y: Log")]
            shownIndex: controller.yScale
            onActivated: index => ApplicationInfo.patternChoice(index, 0)
        }
        // A single crystal's views: calc against meas (SingleCrystalChart's own), or its reflections on Q or sinθ/λ.
        ToolbarComboBox {
            // The comparison of measured with calculated values is the Meas vs calc tab's (the owner, 2026-11-16).
            readonly property var tokens: ["q", "sin_theta_over_lambda"]

            objectName: "chart.toolbar.singleCrystalXAxis"
            visible: chart.singleCrystal && !chart.report
            toolTip: qsTr("X axis")
            model: [qsTr("x: Q"), qsTr("x: %1").arg(Session.label("refln.sin_theta_over_lambda"))]
            shownIndex: Math.max(0, tokens.indexOf(controller.xAxis))
            onActivated: index => Preferences.singleCrystalXAxis = tokens[index]
        }
        ToolbarComboBox {
            objectName: "chart.toolbar.singleCrystalQuantity"
            visible: chart.singleCrystal && !chart.report
            toolTip: qsTr("Plotted quantity")
            model: [qsTr("F²"), Session.optionLabel("reflns.threshold_basis", "amplitude")]
            closedTexts: [qsTr("y: F²"), qsTr("y: F")]
            shownIndex: controller.squared ? 0 : 1
            onActivated: index => Preferences.singleCrystalPatternQuantity = index === 0 ? "f_squared" : "f"
        }
        ToolbarComboBox {
            objectName: "chart.toolbar.xaxis"
            visible: !chart.singleCrystal && !chart.report
            // d, Q and sinθ/λ can be chosen once a calculation has given the experiment its d column (the owner,
            // 2026-10-22); the box shows the axis drawn, and names it as its list does; the d axis is "x: d-spacing"
            // in both (the owner, 2026-10-22). Q = 4π sinθ/λ and sinθ/λ come from d (the owner, 2026-11-14).
            enabled: chart.experiment !== null && controller.dAvailable && !chart.peakMode
            toolTip: chart.peakMode ? qsTr("X axis: the pattern's own axis while peaks are marked") : controller.dAvailable ? qsTr("X axis") : qsTr("X axis: d-spacing, Q and sinθ/λ can be chosen after a calculation")
            readonly property var tokens: ["native", "d_spacing", "q", "sin_theta_over_lambda"]
            readonly property var entries: [Session.label(chart.nativeAxis === "timeOfFlight" ? "data.time_of_flight" : "data.two_theta"), qsTr("x: %1").arg(Session.optionLabel("pattern_chart.x_axis", "d_spacing")), qsTr("x: Q"), qsTr("x: %1").arg(Session.label("refln.sin_theta_over_lambda"))]
            model: entries
            closedTexts: ApplicationInfo.patternClosedTexts(false)
            shownIndex: controller.dAvailable ? Math.max(0, tokens.indexOf(controller.xAxis)) : 0
            onActivated: index => ApplicationInfo.patternChoice(index, 1)
        }
        // How the measured pattern is drawn (the owner, 2026-10-22), one box of four choices named as the axis boxes
        // name theirs: the band of measured ± s.u., the default, with the residual drawn the same way; the line; the
        // points with their error bars; or both.
        // A single crystal's reflections may also be drawn as bars, one per reflection (the owner, 2026-11-16).
        ToolbarComboBox {
            readonly property var tokens: chart.singleCrystal ? ["band", "line", "points", "linePoints", "bars"] : ["band", "line", "points", "linePoints"]
            readonly property var entries: chart.singleCrystal ? [qsTr("Band"), qsTr("Line"), qsTr("Points"), qsTr("Line + points"), qsTr("Bars")] : [qsTr("Band"), qsTr("Line"), qsTr("Points"), qsTr("Line + points")]

            objectName: "chart.toolbar.measuredStyle"
            // Its own group, apart from the axes (the owner, 2026-11-01).
            toolbarGroup: "measured"
            visible: !chart.report
            toolTip: qsTr("How the measured data are drawn")
            model: entries
            closedTexts: ApplicationInfo.patternClosedTexts(true)
            fitShown: true
            shownIndex: Math.max(0, tokens.indexOf(controller.measuredStyle))
            onActivated: index => {
                if (chart.singleCrystal)
                    Preferences.singleCrystalMeasuredStyle = tokens[index];
                else
                    ApplicationInfo.patternChoice(index, 2);
            }
        }
        // Bars with a width on the axis, or thin lines that stay one pixel at any zoom (the owner, 2026-11-16).
        ChartToolButton {
            objectName: "chart.toolbar.thinBars"
            visible: chart.singleCrystal && controller.measuredStyle === "bars" && !chart.report
            fontIcon: checked ? "ed:thin-reflection-lines" : "ed:wide-reflection-bars"
            toolTip: Preferences.singleCrystalThinBars ? qsTr("Draw the reflections as bars") : qsTr("Draw the reflections as thin lines")
            checked: Preferences.singleCrystalThinBars
            onClicked: Preferences.singleCrystalThinBars = !Preferences.singleCrystalThinBars
        }
        ChartToolbar {
            id: toolbar

            // The y titles carry the series' colours, so the legend box waits behind its button.
            legendShown: false
            structureCurvesAvailable: !chart.report && controller.hasCalculated
            // A single crystal's reflections have no excluded regions or background, and leaving their buttons out keeps
            // its controls on one row (two rows above every chart, the owner, 2026-11-16).
            includedRangeAvailable: !chart.singleCrystal && !chart.report
            includedOnly: Preferences.chartIncludedOnly
            subtractBackground: Preferences.chartSubtractBackground
            backgroundAvailable: controller.backgroundAvailable
            onResetClicked: controller.reset()
            onIncludedOnlyToggled: ApplicationInfo.chartToolbarAction(5)
            onSubtractBackgroundToggled: ApplicationInfo.chartToolbarAction(6)
        }
    }

    // The full pattern below the toolbar, including its shared horizontal axis.
    Item {
        id: patternFrame
        y: chart.topHeight
        width: chart.width
        height: chart.height - y - chart.bottomMargin
    }

    ChartView {
        id: mainView

        objectName: "chart.view.main"
        readonly property Item tutorialFrame: patternFrame
        // A tutorial step on it is about the whole view (TutorialPanel.standsForAll).
        readonly property bool standsForView: true
        readonly property PatternChart tutorialChart: chart
        y: chart.topHeight
        width: parent.width
        height: chart.mainHeight + (chart.bottomView === mainView ? chart.xLabelsHeight : chart.mainAxisHeight)
        marginLeft: chart.sideMargin
        marginRight: chart.rightMargin
        marginTop: 0
        marginBottom: 0
        theme: PaneTheme {}
        onPlotAreaChanged: Qt.callLater(chart.alignPanes)
        axisX: ValueAxis {
            id: mainX
            labelDecimals: 6
            objectName: "chart.axis.x"
            min: controller.xMin
            max: controller.xMax
            tickInterval: controller.xTickInterval
            tickAnchor: controller.xTickAnchor
            lineVisible: false
            gridVisible: false
            subGridVisible: false
            // The x labels are under the lowest pane only.
            labelsVisible: chart.bottomView === mainView
            labelDelegate: AxisLabel {
                moveY: -chart.labelLift
                axis: mainX
                format: chart.xFormat
            }
        }
        axisY: ValueAxis {
            id: mainY
            objectName: "chart.axis.y"
            min: controller.yMin
            max: controller.yMax
            tickInterval: controller.yTickInterval
            tickAnchor: controller.yTickAnchor
            lineVisible: false
            gridVisible: false
            subGridVisible: false
            // One delegate on every scale: Qt Graphs keeps the labels it made when the delegate is replaced, so a delegate
            // per scale left the square-root axis printing its display values.
            labelDelegate: AxisLabel {
                horizontalAlignment: Text.AlignRight
                moveX: chart.tickRoom
                axis: mainY
                format: chart.mainYFormat
                valueScale: controller.yScale
            }
        }

        // The measured band: measured ± s.u., a soft fill between two thin lines (the band style).
        AreaSeries {
            id: measuredBand
            objectName: "chart.series.meas.band"
            color: Qt.alpha(controller.measuredColor, 0.3)
            borderWidth: 0
            upperSeries: LineSeries {}
            lowerSeries: LineSeries {}
            Component.onCompleted: controller.setBandSeries(0, measuredBand.upperSeries, measuredBand.lowerSeries, measuredBandTop, measuredBandBottom)
        }
        LineSeries {
            id: measuredBandTop
            objectName: "chart.series.meas.band.top"
            color: controller.measuredColor
            width: 1
        }
        LineSeries {
            id: measuredBandBottom
            objectName: "chart.series.meas.band.bottom"
            color: controller.measuredColor
            width: 1
        }
        LineSeries {
            id: measuredLine
            objectName: "chart.series.meas"
            color: controller.measuredColor
            width: 2
        }
        LineSeries {
            id: backgroundLine
            objectName: "chart.series.bkg"
            color: controller.backgroundColor
            width: 1
            // Dashed, as the style table's `line+dash` says (the owner, 2026-10-22).
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [4, 3]
        }
        LineSeries {
            id: calculatedLine
            objectName: "chart.series.calc"
            color: controller.calculatedColor
            width: 2
        }
        // The calculated bars (the Bars style of a single crystal's reflections): filled as the measured band is,
        // outlined in the calculated colour.
        // A single crystal's are filled in its structure's colour inside the calculated (total) red outline, and drawn in
        // that colour as thin lines (the owner, 2026-11-16).
        AreaSeries {
            id: calculatedBars
            objectName: "chart.series.calc.bars"
            color: Qt.alpha(chart.singleCrystal ? chart.structureColor : controller.calculatedColor, chart.singleCrystal ? 0.6 : 0.3)
            borderWidth: 0
            upperSeries: LineSeries {}
            lowerSeries: LineSeries {}
            Component.onCompleted: controller.setBandSeries(2, calculatedBars.upperSeries, calculatedBars.lowerSeries, calculatedBarsTop, calculatedBarsBottom)
        }
        // Each bar's fill, a line as wide as the bar, under its outline.
        LineSeries {
            id: calculatedBarsBottom
            objectName: "chart.series.calc.bars.fill"
            color: calculatedBars.color
            width: controller.barWidth
            capStyle: Qt.FlatCap
        }
        LineSeries {
            id: calculatedBarsTop
            objectName: "chart.series.calc.bars.top"
            color: controller.calculatedBarColor
            width: 1
        }
    }

    // A page's chart follows the app's one pattern view (edi ADR-0017 §15): its ranges and its toolbar's choices. Only
    // the shown chart writes them, so a chart being made or a hidden one never moves the others.
    readonly property bool followsSharedView: chart.settingsPage === "pattern"
    // A single crystal's reflections have a view of their own, but the legend is shown or hidden on every chart at once.
    readonly property bool followsLegend: chart.followsSharedView || chart.singleCrystal
    Binding {
        target: controller
        property: "viewRanges"
        value: AppState.patternViewRanges
        when: chart.followsSharedView
    }
    Binding {
        target: controller
        property: "viewRangesAxis"
        value: AppState.patternViewAxis
        when: chart.followsSharedView
    }
    Binding {
        target: toolbar
        property: "legendShown"
        value: Preferences.patternLegendShown
        when: chart.followsLegend
    }
    Binding {
        target: toolbar
        property: "hoverShown"
        value: Preferences.patternHoverShown
        when: chart.followsSharedView
    }
    Binding {
        target: toolbar
        property: "pointerMode"
        value: Preferences.patternPointerMode
        when: chart.followsSharedView
    }
    Connections {
        target: controller
        enabled: chart.followsSharedView && chart.shown
        // Only different ranges are written: the view this chart was just given comes straight back, and writing it
        // again inside that binding is a loop. The axis the ranges are on goes with them.
        function sameRanges(a, b) {
            return ApplicationInfo.patternSameRanges(a, b);
        }
        function onViewRangesChanged() {
            ApplicationInfo.patternViewChanged(0);
        }
    }
    Connections {
        target: toolbar
        enabled: chart.followsLegend && chart.shown
        function onLegendShownChanged() {
            ApplicationInfo.patternViewChanged(1);
        }
    }
    Connections {
        target: toolbar
        enabled: chart.followsSharedView && chart.shown
        function onHoverShownChanged() {
            ApplicationInfo.patternViewChanged(2);
        }
        function onPointerModeChanged() {
            ApplicationInfo.patternViewChanged(3);
        }
    }

    // Each structure's curve (edi ADR-0017 §15): a soft fill from the background up to the curve and an outline, in
    // its structure's colour, drawn under the other series and not stacked. The chart keeps one area per structure it
    // has drawn; one not drawn now holds no points and no colour. Qt Graphs kept the last drawing of an area it hid or
    // removed (the owner's Mac, 2026-10-21), so none is.
    // A chart made while the curves are on has its colours before this handler is connected: it counts them once made.
    property int structureCurveSlots: 0
    onStructureCurveSlotsChanged: {
        while (structureSlots.count < structureCurveSlots)
            structureSlots.append({
                "slot": structureSlots.count
            });
    }
    // A row each, not a number: a changed number makes every area again, and those before stay drawn for one layout,
    // out of the controller's hands.
    ListModel {
        id: structureSlots
    }
    Connections {
        target: controller
        function onStructureCurveColorsChanged() {
            ApplicationInfo.patternViewChanged(4);
        }
        Component.onCompleted: onStructureCurveColorsChanged()
    }
    Instantiator {
        model: structureSlots
        delegate: AreaSeries {
            id: area

            required property int index
            readonly property bool drawn: controller.structureCurves && area.index < controller.structureCurveColors.length
            readonly property color lineColour: controller.structureCurveColors[index] ?? "transparent"
            readonly property color fillColour: controller.structureCurveFills[index] ?? "transparent"
            // As bars (a single crystal's nuclear and magnetic parts), the line is each bar's fill, as wide as the bar and
            // opaque enough to tell the two parts apart, or a thin line in the part's colour.
            property LineSeries outline: LineSeries {
                objectName: "chart.series.structure.outline." + area.index
                color: !area.drawn ? "transparent" : controller.componentBars && !controller.thinBars ? Qt.alpha(area.lineColour, 0.6) : area.lineColour
                width: controller.componentBars ? controller.barWidth : 1.5
                capStyle: controller.componentBars ? Qt.FlatCap : Qt.SquareCap
            }

            objectName: "chart.series.structure." + area.index
            color: area.drawn ? area.fillColour : "transparent"
            borderWidth: 0
            upperSeries: LineSeries {}
            lowerSeries: LineSeries {}

            Component.onCompleted: ApplicationInfo.patternStructureReady()
        }
    }

    ChartView {
        id: braggView

        objectName: "chart.view.bragg"
        // With no room for it, a tutorial step on it frames its view (TutorialPanel.framesView).
        readonly property bool partOfView: controller.braggRows > 0
        y: mainView.y + chart.mainHeight + chart.paneGap
        width: parent.width
        height: chart.braggPaneHeight + (chart.bottomView === braggView ? chart.xLabelsHeight : 0)
        visible: controller.braggRows > 0
        marginLeft: chart.sideMargin
        marginRight: chart.rightMargin
        marginTop: 0
        marginBottom: 0
        theme: PaneTheme {}
        onPlotAreaChanged: Qt.callLater(chart.alignPanes)
        onVisibleChanged: Qt.callLater(chart.alignPanes)
        // The ticks, inside the pane's border and over the grid's columns, which PaneGrid draws as it does the
        // other panes' — and nothing else: no axis, no tick mark, no line across and no band behind them. The
        // rows are as high as the pane, on the main pane's x range and between its plot area's left and right
        // edges. With no residual pane under them the rows are the lowest pane, and the x labels are under them.
        axisX: ValueAxis {
            id: braggX
            labelDecimals: 6
            min: controller.xMin
            max: controller.xMax
            tickInterval: controller.xTickInterval
            tickAnchor: controller.xTickAnchor
            visible: chart.bottomView === braggView
            lineVisible: false
            gridVisible: false
            subGridVisible: false
            labelDelegate: AxisLabel {
                moveY: -chart.labelLift
                axis: mainX
                format: chart.xFormat
            }
        }
        axisY: ValueAxis {
            id: braggY
            min: 0
            max: Math.max(1, controller.braggRows)
            visible: false
            lineVisible: false
            gridVisible: false
            subGridVisible: false
        }
    }

    // One tick series per structure (edi::pattern_style_table's `bragg.<place>` rows, 1 px; ADR-0017 §15), each in
    // its structure's colour, made as structures are added and handed to the controller to fill. The chart keeps every
    // series it has made, as it keeps its structure curves: Qt Graphs forgets a removed series only at its next polish,
    // and a hover before that reached the deleted series (a crash on the owner's Mac, 2026-11-18). One past the
    // structures now shown holds no ticks and no colour.
    property int braggSlots: 0
    Connections {
        target: controller
        function onBraggColorsChanged() {
            chart.braggSlots = Math.max(chart.braggSlots, controller.braggColors.length);
        }
        Component.onCompleted: onBraggColorsChanged()
    }
    Instantiator {
        model: chart.braggSlots
        delegate: LineSeries {
            required property int index
            objectName: "chart.series.bragg." + index
            color: controller.braggColors[index] ?? "transparent"
            width: 1
        }
        onObjectAdded: (index, series) => ApplicationInfo.patternBraggSeries(index, series, true)
        // A series removed or emptied can keep its last drawing, so it holds one undrawable point first.
        onObjectRemoved: (index, series) => ApplicationInfo.patternBraggSeries(index, series, false)
    }

    ChartView {
        id: residualView

        objectName: "chart.view.residual"
        // With no room for it, a tutorial step on it frames its view (TutorialPanel.framesView).
        readonly property bool partOfView: controller.hasResidual
        // The same where its plot is too low to read, however much of that is in sight.
        readonly property bool standsForView: controller.hasResidual && chart.residualHeight < AppSizes.readablePlot
        y: mainView.y + chart.mainHeight + chart.between
        width: parent.width
        height: chart.residualHeight + chart.xLabelsHeight
        visible: controller.hasResidual
        marginLeft: chart.sideMargin
        marginRight: chart.rightMargin
        marginTop: 0
        marginBottom: 0
        theme: PaneTheme {}
        onPlotAreaChanged: Qt.callLater(chart.alignPanes)
        onVisibleChanged: Qt.callLater(chart.alignPanes)
        axisX: ValueAxis {
            id: residualX
            labelDecimals: 6
            objectName: "chart.axis.x.bottom"
            min: controller.xMin
            max: controller.xMax
            tickInterval: controller.xTickInterval
            tickAnchor: controller.xTickAnchor
            lineVisible: false
            gridVisible: false
            subGridVisible: false
            labelDelegate: AxisLabel {
                moveY: -chart.labelLift
                axis: mainX
                format: chart.xFormat
            }
        }
        axisY: ValueAxis {
            id: residualY
            objectName: "chart.axis.residual"
            min: controller.residualMin
            max: controller.residualMax
            // Three ticks: 0 and a round value on either side.
            tickInterval: controller.residualTickInterval
            tickAnchor: 0
            lineVisible: false
            gridVisible: false
            subGridVisible: false
            labelDelegate: AxisLabel {
                horizontalAlignment: Text.AlignRight
                moveX: chart.tickRoom
                axis: residualY
                format: chart.residualYFormat
            }
        }

        LineSeries {
            id: residualLine
            objectName: "chart.series.resid"
            color: controller.residualColor
            width: 1  // edi::pattern_style_table's `resid` (ADR-0017 §15)
        }
        // The residual's band in the band style: (meas − calc) ± s.u., as the measured band.
        AreaSeries {
            id: residualBand
            objectName: "chart.series.resid.band"
            color: Qt.alpha(controller.residualColor, 0.3)
            borderWidth: 0
            upperSeries: LineSeries {}
            lowerSeries: LineSeries {}
            Component.onCompleted: controller.setBandSeries(1, residualBand.upperSeries, residualBand.lowerSeries, residualBandTop, residualBandBottom)
        }
        LineSeries {
            id: residualBandTop
            objectName: "chart.series.resid.band.top"
            color: controller.residualColor
            width: 1
        }
        // The band's lower edge, or in the Bars style each residual bar's fill, a line as wide as the bar.
        LineSeries {
            id: residualBandBottom
            readonly property bool bars: controller.measuredStyle === "bars"
            objectName: "chart.series.resid.band.bottom"
            color: bars ? residualBand.color : controller.residualColor
            width: bars ? controller.barWidth : 1
            capStyle: bars ? Qt.FlatCap : Qt.SquareCap
        }
    }

    PaneTitle {
        objectName: "chart.titleSlot.y"
        titleObjectName: "chart.title.y"
        pane: mainView
        fullText: controller.yTitle
        // Its first two names, never "meas, calc, …".
        shrinks: true
        shortText: fullText.split("</font>").length > 3 ? fullText.split("</font>").slice(0, 2).join("</font>") + "</font>" : ""
        visible: controller.hasData
    }
    // Each Bragg row's label at its left (edi::BraggRowLabel): the structure's icon and name in its colour. The widest
    // label sets how far right the panes' shared left edge must be (alignPanes), so a long name never runs into them.
    readonly property real braggLabelGap: Math.round(chart.em * 0.4)
    readonly property real braggLabelsRoom: ApplicationInfo.patternBraggLabelsRoom()
    onBraggLabelsRoomChanged: Qt.callLater(alignPanes)
    Repeater {
        id: braggLabelRepeater
        model: controller.braggLabels
        delegate: IconLine {
            id: braggLabel

            required property var modelData

            // Disabled with its ticks hidden from the legend, as the legend's entry is.
            readonly property color ink: modelData.hidden ? chart.colors.themeForegroundDisabled : modelData.color

            objectName: "chart.bragg.label"
            visible: braggView.visible
            height: AppSizes.legendRowHeight
            textColor: ink
            // The coloured icon alone identifies the structure, as in the Analysis parameters table (the owner,
            // 2026-12-11): the magnet on a magnetic structure's magnetic row, the gem on the others (edi ADR-0084 §7).
            // The legend keeps the names; the full name shows on hover. The panes' left edge (alignPanes) follows it.
            segments: [
                {
                    "icon": modelData.icon,
                    "color": ink
                }
            ]
            HoverHandler {
                id: braggLabelHover
            }
            EaElements.ToolTip {
                text: braggLabel.modelData.text
                visible: braggLabelHover.hovered
            }
            x: Math.max(0, braggView.x + braggView.plotArea.x - width - chart.braggLabelGap)
            y: braggView.y + braggView.plotArea.y + (1 - modelData.centre / Math.max(1, controller.braggRows)) * braggView.plotArea.height - height / 2
        }
    }
    PaneTitle {
        objectName: "chart.titleSlot.residual"
        titleObjectName: "chart.title.residual"
        pane: residualView
        fullText: controller.residualTitle
        // "resid" when "meas − calc" does not fit the pane (the owner, 2026-11-23), in the residual's own colour.
        shortText: `<font color="${(controller.residualTitle.match(/color="([^"]+)"/) ?? [])[1] ?? chart.colors.chartLabels}">resid</font>`
        visible: controller.hasResidual
    }
    EaElements.Label {
        objectName: "chart.title.x"
        x: mainView.x + mainView.plotArea.x + (mainView.plotArea.width - width) / 2
        y: chart.height - chart.bottomMargin - chart.xTitleHeight + (chart.xTitleHeight - height) / 2
        color: chart.colors.chartLabels
        text: controller.xTitle
        visible: controller.hasData
    }

    // The legend, inside the main plot's top right corner.
    // The experiment's own x axis, "twoTheta" or "timeOfFlight", and the one the pattern is drawn on, that or
    // "dSpacing", "q" or "sinThetaOverLambda" (the toolbar's x box).
    readonly property string nativeAxis: chart.experiment && chart.experiment.beamMode === ExperimentViewModel.TimeOfFlight ? "timeOfFlight" : "twoTheta"
    readonly property string xAxis: ({
            "d_spacing": "dSpacing",
            "q": "q",
            "sin_theta_over_lambda": "sinThetaOverLambda"
        })[controller.xAxis] ?? nativeAxis

    EaElements.Label {
        objectName: "chart.reliability"
        visible: chart.reliability !== ""
        x: mainView.x + mainView.plotArea.x
        y: Math.max(0, mainView.y + mainView.plotArea.y - height - Math.round(chart.em * 0.25))
        color: chart.colors.chartLabels
        textFormat: Text.RichText
        text: FactorText.rich(chart.reliability)
    }

    // The legend starts at the top right on a 2θ, Q or sinθ/λ axis and at the top left on a time-of-flight or
    // d-spacing one, where the strong peaks are at the other end (owner, 2026-10-05).
    ChartLegend {
        id: chartLegend

        objectName: "chart.legend"
        // Over the pointer's area for its hover cue; a click reaches the pointer area, which passes it back.
        z: 1
        colors: chart.colors
        x: chart.xAxis === "twoTheta" || chart.xAxis === "q" || chart.xAxis === "sinThetaOverLambda" ? mainView.x + mainView.plotArea.x + mainView.plotArea.width - width - chart.em : mainView.x + mainView.plotArea.x + chart.em
        y: mainView.y + mainView.plotArea.y + chart.em
        visible: toolbar.legendShown && controller.hasData
        entries: controller.legend
        toggles: !chart.report
        onToggled: key => controller.toggleSeries(key)
    }

    // The pointer over the main plot area: a box zoom or a pan by dragging, a zoom about the pointer by the
    // wheel, a reset by a right click, and the nearest point's coordinates while hover coordinates are on.
    MouseArea {
        id: pointer

        property real pressX: 0
        property real pressY: 0
        property real lastX: 0
        property double lastClickAt: 0
        property real lastClickX: 0
        property real lastClickY: 0

        objectName: "chart.pointer"
        enabled: chart.interactive
        x: mainView.x + mainView.plotArea.x
        y: mainView.y + mainView.plotArea.y
        width: mainView.plotArea.width
        height: mainView.plotArea.height
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        hoverEnabled: toolbar.hoverShown || chart.peakMode
        // Over a marked line while marking: a pointing hand (owner, 2026-11-27: no tooltip).
        cursorShape: chart.peakMode && chart.hoveredMark >= 0 ? Qt.PointingHandCursor : Qt.ArrowCursor

        onPressed: mouse => ApplicationInfo.patternPointer(mouse, 0)
        onPositionChanged: mouse => {
            if (chart.peakMode && peakLayer.native_ && !pressed)
                chart.hoveredMark = chart.markAt(controller.xMin + mouse.x / Math.max(1, width) * (controller.xMax - controller.xMin));
            ApplicationInfo.patternPointer(mouse, 1);
        }
        // While marking peaks for k, a click that does not move marks or drops a peak; a drag still zooms or pans and
        // the wheel still zooms, through this one pointer, so no layer above it takes the gesture (owner, 2026-11-27).
        // The mark waits for the double-click interval, so a double click resets the view instead.
        onReleased: mouse => {
            const still = Math.abs(mouse.x - pressX) < chart.em * 0.3 && Math.abs(mouse.y - pressY) < chart.em * 0.3;
            // A second still left click within the double-click interval resets the view, marking or not; counted here
            // from the releases themselves, so it never depends on a double-click event reaching this area. Only a
            // second click on the same spot is a double click: one on another peak marks it too.
            if (mouse.button === Qt.LeftButton && still) {
                const now = Date.now();
                const samePlace = Math.abs(mouse.x - lastClickX) < chart.em * 0.5 && Math.abs(mouse.y - lastClickY) < chart.em * 0.5;
                if (samePlace && now - lastClickAt <= Qt.styleHints.mouseDoubleClickInterval) {
                    lastClickAt = 0;
                    markClick.stop();
                    controller.reset();
                    return;
                }
                lastClickAt = now;
                lastClickX = mouse.x;
                lastClickY = mouse.y;
            }
            if (chart.peakMode && peakLayer.native_ && mouse.button === Qt.LeftButton && still) {
                markClick.commitPending();  // the earlier tap, elsewhere, marks now
                markClick.at = controller.xMin + mouse.x / Math.max(1, width) * (controller.xMax - controller.xMin);
                markClick.reach = chart.markReach;  // the target shown at the tap, whatever zoom follows
                markClick.experiment = chart.axisProject ? chart.axisProject.currentExperimentIndex : -1;
                markClick.session = chart.kState.session ?? -1;
                markClick.restart();
                return;
            }
            ApplicationInfo.patternPointer(mouse, 2);
        }
        // A tap waiting out the double-click interval: it marks only in the context it was made in, so a change of the
        // shown experiment or the end of marking before it fires drops it.
        Timer {
            id: markClick
            property real at: 0
            property real reach: 0
            property int experiment: -1
            property real session: -1
            interval: Qt.styleHints.mouseDoubleClickInterval
            function commitPending() {
                if (!running)
                    return;
                stop();
                fire();
            }
            function fire() {
                if (!chart.peakMode || chart.axisProject === null || chart.axisProject.currentExperimentIndex !== experiment || chart.kState.session !== session)
                    return;
                chart.togglePeakAt(at, reach);
                chart.hoveredMark = -1;
            }
            onTriggered: fire()
        }
        // On the report's preview the wheel scrolls the page, not the chart.
        onWheel: wheel => {
            if (chart.report) {
                wheel.accepted = false;
                return;
            }
            controller.wheelAt(wheel.x, wheel.angleDelta.y);
        }
        onExited: {
            hoverLabel.show("", 0, 0);
            chart.hoveredMark = -1;
        }

        // The box being dragged, as the base's chart draws it (gui-components QtCharts1dBase.qml, easydiffractionbeta's
        // charts): a border in the theme's app-border colour, filled with the same colour half transparent (the
        // owner, 2026-10-02).
        Rectangle {
            objectName: "chart.zoom.box"
            visible: pointer.pressed && pointer.pressedButtons & Qt.LeftButton && toolbar.pointerMode === "zoom"
            x: Math.min(pointer.pressX, pointer.mouseX)
            y: Math.min(pointer.pressY, pointer.mouseY)
            width: Math.abs(pointer.mouseX - pointer.pressX)
            height: Math.abs(pointer.mouseY - pointer.pressY)
            color: "transparent"
            border.color: chart.colors.appBorder
            border.width: EaStyle.Sizes.borderThickness
            opacity: 0.9

            Rectangle {
                anchors.fill: parent
                opacity: 0.5
                color: chart.colors.appBorder
            }
        }
    }

    // The Bragg rows' hover: a tick's structure, position and Miller indices.
    MouseArea {
        id: braggPointer

        objectName: "chart.pointer.bragg"
        x: braggView.x + braggView.plotArea.x
        y: braggView.y + braggView.plotArea.y
        width: braggView.plotArea.width
        height: braggView.plotArea.height
        visible: braggView.visible && toolbar.hoverShown && chart.interactive
        acceptedButtons: Qt.NoButton
        hoverEnabled: true
        onPositionChanged: mouse => hoverLabel.read(1, braggPointer, mouse)
        onExited: hoverLabel.show("", 0, 0)
    }

    // The residual's hover: the same read-out as a data point's.
    MouseArea {
        id: residualPointer

        objectName: "chart.pointer.residual"
        x: residualView.x + residualView.plotArea.x
        y: residualView.y + residualView.plotArea.y
        width: residualView.plotArea.width
        height: residualView.plotArea.height
        visible: residualView.visible && toolbar.hoverShown && chart.interactive
        acceptedButtons: Qt.NoButton
        hoverEnabled: true
        onPositionChanged: mouse => hoverLabel.read(2, residualPointer, mouse)
        onExited: hoverLabel.show("", 0, 0)
    }

    // Only the table's selected mark can show outside marking mode.
    Item {
        id: peakLayer
        objectName: "chart.peaks"
        visible: chart.shown && chart.marksForExperiment && (chart.peakMode || chart.selectedMark >= 0)
        x: mainView.x + mainView.plotArea.x
        y: mainView.y + mainView.plotArea.y
        width: mainView.plotArea.width
        height: mainView.plotArea.height
        readonly property bool native_: controller.xAxis === "native"
        function px(value) {
            return (value - controller.xMin) / Math.max(1e-12, controller.xMax - controller.xMin) * width;
        }

        Repeater {
            model: chart.peakCandidates
            delegate: Item {
                id: mark
                required property var modelData
                required property int index
                readonly property bool marked: chart.peakMarks.indexOf(index) >= 0
                readonly property bool hovered: marked && chart.hoveredMark === index
                objectName: `chart.peak.${index}`
                readonly property real position: controller.xAxis === "native" ? modelData.x : controller.dOnAxis(modelData.d)
                x: Math.round(peakLayer.px(position))
                visible: x >= 0 && x <= peakLayer.width && (chart.peakMode ? marked || !modelData.onAllowed || modelData.suggested : marked && chart.selectedMark === index)
                // A marked peak: a short tick at the top of the plot and a faint line through it; a candidate not
                // marked: the tick alone, grey.
                Rectangle {
                    width: EaStyle.Sizes.borderThickness
                    height: peakLayer.height
                    visible: mark.marked
                    // Hovered, the line and its pin turn grey (owner, 2026-11-27), at once, as the pointer reads them.
                    color: mark.hovered ? chart.colors.themeForegroundMinor : EaStyle.Colors.themeAccent
                    opacity: mark.hovered ? 1 : 0.35
                }
                Rectangle {
                    // Centred on the line on whole pixels: four or two of the border's widths.
                    width: (mark.marked ? 4 : 2) * EaStyle.Sizes.borderThickness
                    x: -Math.round((width - EaStyle.Sizes.borderThickness) / 2)
                    height: Math.round(chart.em * 0.8)
                    radius: EaStyle.Sizes.borderThickness
                    color: mark.hovered ? chart.colors.themeForegroundMinor : mark.marked ? EaStyle.Colors.themeAccent : chart.colors.themeForegroundDisabled
                }
            }
        }
    }

    Component {
        id: kVectorComponent
        KVectorPopup {}
    }
    Component {
        id: analysisComponent
        MagneticPopup {}
    }
    Component {
        id: addedComponent
        MagneticAddedDialog {}
    }

    // The hover read-out, beside the pointer: diffraction-lib's lines, each value in its series' colour
    // (PatternChartController.hoverReadout).
    Rectangle {
        id: hoverLabel

        // The point near the pointer in `pane` (over `area`), if any: its read-out, by the point.
        function read(pane, area, mouse) {
            ApplicationInfo.patternHoverRead(pane, area, mouse);
        }
        // Right of and above the point, or on the other side where the chart ends.
        function show(text, atX, atY) {
            ApplicationInfo.patternHoverShow(text, atX, atY);
            // Below the point where it would lie over the toolbar, whose controls show through it.
            if (toolbarLines.visible && y < toolbarLines.y + toolbarLines.height)
                y = atY + chart.em;
        }

        objectName: "chart.hover"
        visible: hoverText.text !== ""
        width: hoverText.implicitWidth + chart.em
        height: hoverText.implicitHeight + chart.em * 0.5
        color: chart.colors.mainContentBackgroundHalfTransparent
        border.color: chart.colors.chartGridLine
        border.width: EaStyle.Sizes.borderThickness

        EaElements.Label {
            id: hoverText
            objectName: "chart.hover.text"
            anchors.centerIn: parent
            textFormat: Text.RichText
            color: chart.colors.themeForeground
        }
    }
    // A calculation that failed says why over the plot, so a blank calculated curve is never read as a result.
    EaElements.Label {
        objectName: "chart.calculationError"
        readonly property string error: chart.experiment !== null && chart.experiment.pattern !== null ? chart.experiment.pattern.calculationError : ""
        visible: error !== "" && chart.report === null
        x: patternFrame.x + (patternFrame.width - width) / 2
        y: patternFrame.y + EaStyle.Sizes.fontPixelSize * 2
        z: 10
        width: Math.min(patternFrame.width - EaStyle.Sizes.fontPixelSize * 4, implicitWidth)
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
        color: EaStyle.Colors.red
        text: qsTr("No calculated pattern: %1").arg(error)
    }
}
