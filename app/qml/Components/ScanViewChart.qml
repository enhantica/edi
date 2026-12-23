// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtGraphs

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// A scan's two pattern views (edi ADR-0041), each a tab of the Analysis page, and a joint fit's: "stacked" draws every
// dataset's measured pattern above its row, "map" colours the plot by intensity, smoothly from one dataset's row to the
// next, with a colour bar at the right. x is the pattern's axis across; up is the scan value (the first extract
// rule's) or, without one, the file index; a joint fit's experiments are rows in the project's order, each named. A toolbar line above, as the Pattern tab's, chooses the y scale and the map's colour map. The datasets are read in the background the first
// time either view shows; a dataset that cannot be read is named above the plot. The shown dataset is highlighted (on
// top, the others faded) or, with highlighting off, marked by its bold label, and follows a running scan as it moves
// on; the pointer names the dataset it is over, and a click shows that dataset, here and on the Pattern tab.
Item {
    id: chart

    // One accessible part in the browser, where Qt reads a flat page again for each of its items.
    Accessible.role: Accessible.Grouping
    Accessible.ignored: Qt.platform.os !== "wasm"

    // What the main view's Save image takes when this is the shown tab: the item, its toolbar (hidden while the image
    // is taken), the file name, and whether the toolbar's band is cut off.
    readonly property Item imageItem: chart
    readonly property Item imageToolbar: scanToolbar
    readonly property string imageName: chart.mode
    readonly property bool imageCropsToolbar: true

    property ProjectViewModel project: null
    // "stacked" or "map".
    property string mode: "stacked"
    property bool shown: true
    readonly property ScanViewModel scan: project ? project.scanViews : null
    // The row marked current: a series by bank marks the shown bank, every other view the shown dataset or point.
    readonly property int currentRow: project === null ? -1 : scan !== null && scan.series && scan.rowsByBank ? project.currentBank : project.currentExperimentIndex
    readonly property bool scanProject: project !== null && (project.scan || (scan !== null && scan.joint))
    readonly property bool joint: scan !== null && scan.joint
    // Rows labelled left of the plot instead of a numeric scale: always on the Stacked view, and on the Map when the
    // rows are in order by file or datablock, one band each; by scan value the Map keeps its scale, a position on it
    // being a real value its colour is interpolated at, with a tick at each dataset's row (the owner, 2026-10-22).
    readonly property bool rowLabels: mode === "stacked" || (scan !== null && !scan.rowsByValue)
    // Experiments on different native axes show on d only, so not before a calculation gives it.
    readonly property bool hasData: scan !== null && scan.hasPatterns && (scan.nativeShared || scan.dAvailable)
    property FigureColors colors: FigureColors {}
    readonly property real em: EaStyle.Sizes.fontPixelSize
    readonly property real sideMargin: AppSizes.mainAreaMargin
    // Where the toolbar and the block selector row above it end, from the chart's right edge.
    readonly property real toolbarRightInset: sideMargin
    readonly property real titleGutter: Math.round(em * 1.6)
    // The toolbar line at the top, as the pattern chart's, and the room under it: enough for the notes above the plot
    // and for the colour bar's top label, centred on the bar's end.
    readonly property real toolbarTop: em
    // With the curve count shown, it takes the standard gap under the toolbar and the plot follows a small gap below it
    // (the owner, 2026-11-17); without it the plot is where the pattern chart's is.
    readonly property real captionGap: Math.round(em * 0.3)
    // The caption's line is kept whether it shows or not (ADR-0102 rule 5, layout before data): the views read only what
    // they show, so the caption comes and goes with each read, and a plot moving with it asked for other rows each time.
    readonly property real plotTop: toolbarTop + scanToolbar.height + AppSizes.mainAreaMargin + (scan !== null ? curveCount.height + captionGap : 0)
    // The colours: the Stacked lines take the app's palette (edi ADR-0084), and the Map a colour map, Blue-Red by
    // default, an app setting. The Map's direction is the project's (Auto by default), resolved in the theme the view
    // is drawn in.
    readonly property var mapChoices: ApplicationInfo.scanColourMaps
    readonly property string stackedPalette: ApplicationInfo.colourSchemeOrDefault(Preferences.colourScheme)
    readonly property string mapColours: mapChoices.indexOf(Preferences.scanMapColours) >= 0 ? Preferences.scanMapColours : "blue-red"
    readonly property string mapDirection: chart.project ? chart.project.mapDirection : "auto"
    // A chart selector's value as its box shows it: a capital first, after the lower-case prefix ("y: Datablock"); the
    // x box's symbols keep their case (the owner, 2026-10-27).
    function capitalised(text: string): string {
        return ApplicationInfo.chartCapitalised(text);
    }
    // The plot area's colour: the chart's background, but black for the Map in the dark theme, so its low values (from
    // #181818 in Blue-Red) stand apart from empty areas as they do on white in the light theme (the owner, 2026-10-27).
    readonly property color plotBackground: mode === "map" && chart.colors.isDarkPalette ? "#000000" : chart.colors.chartBackground
    readonly property bool mapInverted: ApplicationInfo.scanMapInverted(mapColours, mapDirection, chart.plotBackground, chart.colors.isDarkPalette)
    // The Stacked legend shown: its toolbar button, an app setting, off by default as the pattern chart's.
    readonly property bool stackedLegend: mode === "stacked" && Preferences.scanStackedLegendShown
    // The view's zoom, always on in these views (the owner, 2026-10-22): [min, max] on x and on y, or empty for the
    // whole range. A drag on the plot sets it; the reset button, another scan, another x axis or another row placing
    // clears it.
    property var zoomX: []
    property var zoomY: []
    // The x and y ranges change together and are published once, so another page never takes up a new x with the
    // old y.
    property bool settingZoom: false
    function setZoom(x, y) {
        ApplicationInfo.scanSetZoom(x, y);
    }
    function resetZoom() {
        ApplicationInfo.scanResetZoom();
    }
    // The zoom is one per view across the pages (the owner, 2026-10-22): the shown chart writes it, and a chart
    // takes it up when it is shown.
    readonly property var sharedZoom: AppState.scanZoom[mode] ?? ({
            "x": [],
            "y": []
        })
    function publishZoom() {
        ApplicationInfo.scanPublishZoom();
    }
    onZoomXChanged: publishZoom()
    onZoomYChanged: publishZoom()
    readonly property real xTitleHeight: Math.round(em * 1.7)
    // The bar, its gap and its wider end label, so a label never runs past the chart's right edge.
    readonly property real barWidth: mode === "map" ? Math.max(em * 6, em * 2.8 + Math.max(tickMetrics.advanceWidth(intensityText(layer.displayMax)), tickMetrics.advanceWidth(intensityText(layer.displayMin)))) : 0
    // As many x ticks as their labels leave room for, the widest label (the larger end, with room for a decimal or
    // two) and three em between labels, room for the round steps niceStep may take, so long TOF values never run into
    // each other (the owner, 2026-10-22).
    readonly property real xLabelWidth: tickMetrics.advanceWidth(Math.round(Math.max(Math.abs(scan ? scan.xMin : 0), Math.abs(scan ? scan.xMax : 1))).toString() + ".00")
    readonly property int xTicks: Math.max(2, Math.min(8, Math.floor(Math.max(1, view.plotArea.width) / (xLabelWidth + em * 3))))
    FontMetrics {
        id: tickMetrics

        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    readonly property int yTicks: Math.max(2, Math.min(8, Math.floor((height - em * 6) / (em * 2.5))))
    // The stacked view's vertical axis is the plot's height, 0 to 1, which the patterns are placed on (edi ADR-0041 §4);
    // the map's is the rows'.
    readonly property real yMin: viewRanges.ranges[2]
    readonly property real yMax: viewRanges.ranges[3]
    // The ranges shown move to a zoom, a scroll or a reset as the Pattern chart's do (the owner, 2026-11-21): one shared
    // animation. Each frame is drawn from the patterns read for it (the views read only what they show).
    RangeAnimation {
        id: viewRanges
        zoom: [chart.zoomX.length === 2 ? chart.zoomX[0] : NaN, chart.zoomX.length === 2 ? chart.zoomX[1] : NaN, chart.zoomY.length === 2 ? chart.zoomY[0] : NaN, chart.zoomY.length === 2 ? chart.zoomY[1] : NaN]
        fitted: [chart.scan ? chart.scan.xMin : 0, chart.scan ? chart.scan.xMax : 1, chart.mode === "stacked" ? 0 : chart.scan ? chart.scan.rowMin : 0, chart.mode === "stacked" ? 1 : chart.scan ? chart.scan.rowMax : 1]
        duration: EaStyle.Times.chartAnimation
        active: chart.shown
    }

    objectName: "scanView." + mode

    // Shown once: the datasets are read from then on, for either view.
    onShownChanged: ApplicationInfo.scanViewLifecycle(0)
    Component.onCompleted: ApplicationInfo.scanViewLifecycle(1)
    Component.onDestruction: ApplicationInfo.scanViewLifecycle(3)
    // On screen, the view is where a scan whose every pattern is waited for shows each file, as the current dataset
    // (edi ADR-0029, 8): the project it told so.
    property ProjectViewModel presentedTo: null
    readonly property bool presenting: shown && project !== null
    function reportShown() {
        ApplicationInfo.scanReportShown();
    }
    onPresentingChanged: reportShown()
    onProjectChanged: reportShown()
    onScanChanged: ApplicationInfo.scanViewLifecycle(2)
    Connections {
        target: chart.scan
        function onXTitleChanged() {
            chart.resetZoom();
        }
        function onRowTitleChanged() {
            chart.resetZoom();
        }
        function onCountChanged() {
            chart.resetZoom();
        }
        // The range changed to or from the included one: the view starts over on it.
        function onIncludedOnlyChanged() {
            chart.resetZoom();
        }
    }
    // Each axis type is one setting with every other selector for the same quantity (the owner, 2026-10-22): x is the
    // project's own, as the pattern chart's (edi ADR-0017 §15), its native quantity or d-spacing; the rows' places
    // follow the Evolution tab's x, the scan value or the file index.
    Binding {
        target: chart.scan
        property: "xAxis"
        value: chart.project !== null ? chart.project.patternXAxis : "native"
        when: chart.scan !== null
    }
    // Only the included range, the pattern charts' one setting.
    Binding {
        target: chart.scan
        property: "includedOnly"
        value: Preferences.chartIncludedOnly
        when: chart.scan !== null
    }
    Binding {
        target: chart.scan
        property: "rowsByIndex"
        value: chart.project !== null && chart.project.evolution !== null && chart.project.evolution.xMode === 1
        when: chart.scan !== null
    }

    // An x tick's label in the app's label font and size, as the pattern chart's axes (the owner, 2026-10-22).
    Component {
        id: xLabel

        Item {
            id: xTick

            property string text: ""

            implicitWidth: xTickText.implicitWidth
            implicitHeight: xTickText.implicitHeight

            EaElements.Label {
                id: xTickText

                anchors.fill: parent
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                color: chart.colors.chartLabels
                text: chart.xFormat !== null ? NumberText.axisTick(parseFloat(xTick.text), chart.xFormat) : NumberText.compact(xTick.text)
            }
        }
    }

    // A y tick's label. On the Stacked view only the scan values the rows cover are labelled (the owner, 2026-10-22):
    // above the top row the patterns rise into height that stands for no scan value.
    Component {
        id: yLabel

        Item {
            id: tick

            property string text: ""
            readonly property real value: parseFloat(text.replace(/[^0-9eE+\-.]/g, ""))
            readonly property real slack: chart.scan ? 1e-9 * Math.max(1, Math.abs(chart.scan.rowHighest - chart.scan.rowLowest)) : 0

            implicitWidth: tickText.implicitWidth
            implicitHeight: tickText.implicitHeight

            EaElements.Label {
                id: tickText

                anchors.fill: parent
                visible: chart.mode !== "stacked" || chart.scan === null || (tick.value >= chart.scan.rowLowest - tick.slack && tick.value <= chart.scan.rowHighest + tick.slack)
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
                color: chart.colors.chartLabels
                text: chart.yFormat !== null ? NumberText.axisTick(tick.value, chart.yFormat) : NumberText.compact(tick.text)
            }
        }
    }

    // A round step giving about `count` ticks over a span: 1, 2 or 5 times a power of ten.
    function niceStep(span, count) {
        return ApplicationInfo.chartNiceStep(span, count);
    }

    // Save image's background (SaveImageButton): none while a transparent image is taken.
    property bool transparentImage: false
    Rectangle {
        anchors.fill: parent
        color: chart.transparentImage ? "transparent" : chart.colors.chartBackground
    }

    // The curve count, just above the plot frame at its right edge, in the axis labels' font (the owner, 2026-11-16).
    EaElements.Label {
        id: curveCount

        objectName: "scanView." + chart.mode + ".progress"
        visible: chart.scan !== null && ((chart.scan.wanted && chart.scan.pending > 0) || (chart.mode === "stacked" && layer.drawnDatasetCount < chart.scan.count))
        x: view.x + view.plotArea.x + view.plotArea.width - width
        y: chart.toolbarTop + scanToolbar.height + AppSizes.mainAreaMargin
        color: chart.colors.chartLabels
        font.pixelSize: chart.em
        // The patterns the view shows still being read, counted against all it has asked for (the views read only what
        // they show, the owner, 2026-11-21).
        readonly property bool reading: chart.scan !== null && chart.scan.wanted && chart.scan.pending > 0
        text: chart.scan ? ((curveCount.reading ? qsTr("Reading patterns: %1 of %2").arg(chart.scan.loaded).arg(chart.scan.loaded + chart.scan.pending) : "") + (chart.mode === "stacked" && layer.drawnDatasetCount < chart.scan.count ? (curveCount.reading ? " · " : "") + qsTr("Showing %1 of %2 curves").arg(layer.drawnDatasetCount).arg(chart.scan.count) : "")) : ""
    }

    ChartView {
        id: view

        objectName: "scanView." + chart.mode + ".axes"
        visible: chart.hasData
        y: chart.plotTop
        width: parent.width - chart.barWidth
        height: parent.height - y - chart.xTitleHeight - chart.em
        // A joint fit's row labels stand left of the plot, where a scan's tick labels are.
        marginLeft: chart.sideMargin + chart.titleGutter + (chart.rowLabels ? chart.rowLabelsRoom + chart.rowLabelGap : 0)
        marginRight: chart.sideMargin
        marginTop: 0
        marginBottom: 0
        theme: ChartTheme {
            labelTextColor: chart.colors.chartLabels
        }
        axisX: ValueAxis {
            id: axisX
            min: viewRanges.ranges[0]
            max: viewRanges.ranges[1]
            // The Pattern chart's rule (NumberText.axisStep, about five ticks as its kTicks): round steps whose labels,
            // in their font, leave a gap between neighbours across the plot's width; one rule for every chart (the
            // owner, 2026-11-21).
            // Over the plot's own width: Map's is narrower by its colour bar, so its step can be one coarser than
            // Stacked's; counting the bar's pixels let labels crowd closer than the rule's gap.
            tickInterval: NumberText.axisStep(min, max, 5, view.plotArea.width, tickMetrics.font, true)
            tickAnchor: 0
            labelDelegate: xLabel
            lineVisible: false
            gridVisible: false
            subGridVisible: false
        }
        axisY: ValueAxis {
            id: axisY
            min: chart.yMin
            max: chart.yMax
            tickInterval: chart.niceStep(chart.zoomY.length === 2 ? max - min : chart.scan ? chart.scan.rowMax - chart.scan.rowMin : 1, chart.yTicks)
            tickAnchor: 0
            // Rows labelled left of the plot have no scale: the axis itself is hidden, since a hidden axis keeps no
            // room, where one with hidden labels still keeps 60 px left of the plot (measured, Qt Graphs 6.11).
            visible: !chart.rowLabels
            labelDelegate: yLabel
            lineVisible: false
            gridVisible: false
            subGridVisible: false
        }
        // Qt Graphs draws nothing without a series.
        LineSeries {
            visible: false
        }
    }

    // The plot area: the grid at the ticks, the patterns or the map, the shown dataset's line, and the border.
    Item {
        id: plot

        function ticks(axis: ValueAxis): list<real> {
            return ApplicationInfo.chartGridShares(axis);
        }

        visible: chart.hasData
        x: view.x + view.plotArea.x
        y: view.y + view.plotArea.y
        width: view.plotArea.width
        height: view.plotArea.height
        clip: true

        Rectangle {
            anchors.fill: parent
            color: chart.plotBackground
        }
        Repeater {
            model: chart.mode === "stacked" ? plot.ticks(axisX) : []
            delegate: Rectangle {
                required property real modelData
                x: Math.round(modelData * plot.width)
                width: 1
                height: plot.height
                color: chart.colors.chartGridLine
            }
        }
        ScanLayer {
            id: layer

            objectName: "scanView." + chart.mode + ".layer"
            anchors.fill: parent
            model: chart.scan
            mode: chart.mode
            xMin: axisX.min
            xMax: axisX.max
            yMin: axisY.min
            yMax: axisY.max
            scale: Preferences.patternYScale
            colourScheme: chart.stackedPalette
            // A joint fit's experiments at their positions; a scan's datasets at those the structures leave free.
            positions: chart.scan !== null && chart.scan.joint && chart.project ? chart.project.experimentColourPositions : []
            takenPositions: chart.project ? chart.project.structureColourPositions : []
            colourMap: chart.mapColours
            background: chart.plotBackground
            smoothRows: Preferences.scanMapSmooth
            reversed: chart.mode === "map" && chart.mapInverted
            stackedReversed: false  // the reverse button is gone (the owner, 2026-11-16): a saved preference no longer applies
            includedOnly: Preferences.chartIncludedOnly
            subtractBackground: Preferences.chartSubtractBackground
            dark: chart.colors.isDarkPalette
            current: chart.currentRow
            // A view on a page or tab not shown draws again only once it is shown.
            active: chart.shown && chart.visible
            // The row labels' choice (shownLabels): only while the view is shown and labels its rows; a label's text item is
            // its font's line tall, rounded up to a whole pixel, which can be more than the row height it is given.
            labelled: chart.shown && chart.rowLabels && chart.scan !== null && chart.scan.rowTextsRevision >= 0 && chart.scan.count > 0
            labelGap: Math.max(AppSizes.legendRowHeight, Math.ceil(tickMetrics.height))
            // The shown dataset on top and the others faded, or all alike: one app setting for every chart of several
            // datasets (the owner, 2026-10-24).
            highlight: Preferences.chartHighlightSelected
            faded: Preferences.chartFadedOpacity
            disabledColour: chart.colors.themeForegroundDisabled
            // A series shows one bank of every run: the highlighted run in that bank's colour (the owner, 2026-12-09).
            currentColour: chart.project !== null && chart.project.series && chart.project.currentBank >= 0 ? AppColors.block("bank", chart.project.currentBank) : "transparent"
            busy: chart.project !== null && chart.project.fit !== null && chart.project.fit.running
            // The stacked patterns' spacing, the project's step (edi::stacked_spacing_share).
            spacing: ApplicationInfo.stackedSpacingShare(chart.project ? chart.project.stackedSpacing : "wide")
            // On the GPU as detected or chosen (edi ADR-0041); never on Qt Quick's software backend, which cannot draw
            // the lines' shader.
            gpu: RenderingInfo.api !== "Software" && (Preferences.scanRenderer === "gpu" || (Preferences.scanRenderer === "auto" && RenderingInfo.detected && !RenderingInfo.software))
            Component.onCompleted: RenderingInfo.observe(Window.window)
        }
        // The plot's border, under the shown dataset's rectangle, so that rectangle's outer line shows at the plot's
        // edges too.
        Rectangle {
            anchors.fill: parent
            color: "transparent"
            border.color: chart.colors.chartAxis
            border.width: 1
        }
        // The box a drag draws, which the view zooms to on release.
        Rectangle {
            id: zoomBox

            objectName: "scanView." + chart.mode + ".zoomBox"
            visible: false
            color: Qt.alpha(EaStyle.Colors.themeAccent, 0.15)
            border.color: EaStyle.Colors.themeAccent
            border.width: 1
        }
        // A drag zooms to the box it draws; a click shows the dataset whose row it falls in; a secondary click (a
        // touchpad's two-finger click) resets the axes, as on the pattern chart.
        MouseArea {
            id: pointer

            property point start

            // The dataset under the pointer, named while it hovers (the owner, 2026-10-24); -1 for none. A move
            // names it. A change of the drawing names it again for a pointer that stays, but only after a move did. While
            // the left button draws a box the name stays, and a change of the drawing waits for the button's release.
            property int hovered: -1
            property bool named: false
            property bool outdated: false
            readonly property var drawing: [layer.drawnRevision, layer.xMin, layer.xMax, layer.yMin, layer.yMax, width, height]
            readonly property real atX: layer.xMin + mouseX / width * (layer.xMax - layer.xMin)
            readonly property real atY: layer.yMax - mouseY / height * (layer.yMax - layer.yMin)

            function nameAgain() {
                if (!named)
                    return;
                outdated = (pressedButtons & Qt.LeftButton) !== 0;
                if (!outdated)
                    hovered = layer.datasetNear(atX, atY);
            }

            objectName: "scanView." + chart.mode + ".pointer"
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            // On Stacked the wheel scrolls through a stack taller than the plot (a fixed height), the shown range keeping
            // its height so each pattern keeps its own: up to the highest pattern's top, down to the lowest baseline.
            onWheel: wheel => ApplicationInfo.scanPointer(wheel, 0)
            hoverEnabled: true
            cursorShape: Qt.CrossCursor
            onPressed: mouse => ApplicationInfo.scanPointer(mouse, 1)
            onExited: {
                named = false;
                hovered = -1;
            }
            onPositionChanged: mouse => {
                if (!(mouse.buttons & Qt.LeftButton)) {
                    hovered = layer.datasetNear(atX, atY);
                    named = hovered >= 0;
                    outdated = false;
                }
                ApplicationInfo.scanPointer(mouse, 2);
            }
            onReleased: mouse => ApplicationInfo.scanPointer(mouse, 3)
            onPressedButtonsChanged: {
                if (outdated)
                    nameAgain();
            }
            onDrawingChanged: nameAgain()

            // The hovered dataset's read-out (the owner, 2026-10-27), as the pattern chart's: its icon and name in its
            // colour, then the intensity there; on Stacked by its curve, on the Map at the pointer. Right of and above
            // that point, or on the other side where the plot ends. Shown while hover read-outs are on (the toolbar's
            // button, the pattern chart's one setting).
            Rectangle {
                id: hoverTip

                readonly property int dataset: pointer.hovered
                readonly property real value: dataset >= 0 && layer.drawnRevision >= 0 ? layer.valueAt(dataset, pointer.atX) : NaN
                readonly property real curve: chart.mode === "stacked" && layer.drawnRevision >= 0 && !isNaN(value) ? layer.curveAt(dataset, pointer.atX) : NaN
                readonly property real anchorY: isNaN(curve) ? pointer.mouseY : Math.max(0, Math.min(pointer.height, (axisY.max - curve) / (axisY.max - axisY.min) * pointer.height))

                objectName: "scanView." + chart.mode + ".hover"
                visible: Preferences.patternHoverShown && dataset >= 0 && pointer.containsMouse
                width: hoverLines.implicitWidth + chart.em
                height: hoverLines.implicitHeight + chart.em * 0.5
                x: pointer.mouseX + chart.em + width <= pointer.width ? pointer.mouseX + chart.em : Math.max(0, pointer.mouseX - chart.em - width)
                y: anchorY - height - chart.em * 0.5 >= 0 ? anchorY - height - chart.em * 0.5 : anchorY + chart.em
                color: chart.colors.mainContentBackgroundHalfTransparent
                border.color: chart.colors.chartGridLine
                border.width: EaStyle.Sizes.borderThickness

                Column {
                    id: hoverLines

                    anchors.centerIn: parent

                    IconLine {
                        objectName: "scanView." + chart.mode + ".hover.name"
                        height: AppSizes.legendRowHeight
                        textColor: hoverTip.dataset >= 0 && layer.coloursRevision >= 0 ? layer.colourOf(hoverTip.dataset) : chart.colors.themeForeground
                        segments: [
                            {
                                "icon": "ed:experiment",
                                "color": AppColors.dataset(hoverTip.dataset, Session.project)
                            },
                            {
                                "text": hoverTip.dataset >= 0 && chart.scan !== null && chart.scan.rowTextsRevision >= 0 ? chart.scan.rowText(hoverTip.dataset) : ""
                            }
                        ]
                    }
                    EaElements.Label {
                        objectName: "scanView." + chart.mode + ".hover.intensity"
                        visible: text !== ""
                        color: chart.colors.themeForeground
                        text: layer.intensityText(hoverTip.value)
                    }
                }
            }
        }
    }

    // The rows labelled left of the plot as the pattern chart labels a Bragg row (the owner, 2026-10-22): the
    // experiment's icon and the row's text (its scan value with unit, its file's name or its datablock's), in the
    // dataset's colour, at its row's height. The widest label sets the room left for them, worked out from the font
    // with the texts (an IconLine: the icon, its spacing, the text), so the plot takes its room in the frame that changed
    // the labels, never a frame later. Each text is measured bold, as the shown dataset's may be, so choosing another
    // dataset or turning the highlight off never moves the plot. A view not shown keeps the room it had: its labels are
    // blank until it shows.
    readonly property real rowLabelGap: Math.round(em * 0.4)
    property real rowLabelsRoom: 0
    Binding {
        target: chart
        property: "rowLabelsRoom"
        when: chart.shown
        restoreMode: Binding.RestoreNone
        // At most a tenth of the chart and about 100 px: a longer name is cut in its middle (the owner, 2026-11-17); but
        // never less than the icon and about seven characters, still under 100 px, so a cut name still reads ("wish_1_6"
        // read "wi…_6"; 2026-11-22). A value is never
        // cut: a number cut in its middle read as a range ("10…36").
        value: chart.scan !== null && chart.scan.rowTextsRevision >= 0 ? Math.min(Math.ceil(labelIcon.implicitWidth + chart.em * 0.5 + chart.scan.widestRowText(chart.shownLabelDatasets, labelBold.font)), chart.scan.rowsByValue ? Infinity : Math.max(Math.round(Math.min(chart.width * 0.1, chart.em * 7.5)), Math.ceil(labelIcon.implicitWidth + chart.em * 6))) : 0
    }
    // The row label's pieces as IconLine draws them: the icon a label of the icon font, measured by the width it takes
    // (an icon is measured in the font of an item drawing it, never one built from the family alone).
    EaElements.Label {
        id: labelIcon
        visible: false
        readonly property var resolvedIcon: EaStyle.Fonts.icon("ed:experiment")
        font.family: resolvedIcon.family
        font.styleName: resolvedIcon.style
        font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
        text: resolvedIcon.text
    }
    FontMetrics {
        id: labelBold
        font.family: EaStyle.Fonts.ptSansBold.name
        font.styleName: "Bold"
        font.pixelSize: chart.em
    }
    // Which labels show: a short list of dataset indices, evenly spread with the shown dataset
    // always among them. A view not shown chooses none: a followed scan moves the shown dataset with every file.
    readonly property var shownLabelDatasets: layer.labelledDatasets
    Repeater {
        id: rowLabelRepeater
        objectName: "scanView." + chart.mode + ".labels"

        // Instantiate only labels that fit in the visible plot, never one item per scan file.
        model: chart.shown ? chart.shownLabelDatasets.length : 0
        delegate: IconLine {
            id: rowLabel

            required property int index
            readonly property int dataset: chart.shownLabelDatasets[index] ?? -1
            // Only a label shown has its text: the others, hidden while the rows are too close, lay out nothing.
            readonly property string rowText: chart.shown && dataset >= 0 && chart.scan !== null && chart.scan.rowTextsRevision >= 0 ? chart.scan.rowText(dataset) : ""
            readonly property real at: chart.shown && chart.scan !== null && chart.scan.revision >= 0 && layer.patternHeight > 0 ? layer.rowOf(dataset) : NaN
            // The dataset's colour, its Stacked line's (a joint fit's experiment's own, a scan's dataset's position in the
            // palette). The colours' revision is read here, so the label follows the colour choice and the theme.
            readonly property color colour: layer.coloursRevision >= 0 ? layer.colourOf(dataset) : chart.colors.themeForegroundMinor

            objectName: "scanView." + chart.mode + ".rowLabel." + dataset
            visible: chart.hasData && dataset >= 0
            height: AppSizes.legendRowHeight
            // On Stacked (the owner, 2026-10-27): highlighting, the shown dataset's label keeps its colour and every
            // other is disabled-coloured; not highlighting, all keep their colours and the shown one is bold. On the
            // Map, not highlighting, the shown one is bold in the accent colour.
            readonly property bool current: chart.currentRow === dataset
            readonly property bool marked: !Preferences.chartHighlightSelected && current
            readonly property color stackedColour: Preferences.chartHighlightSelected && !current ? chart.colors.themeForegroundDisabled : colour
            textColor: chart.mode === "stacked" ? stackedColour : marked ? EaStyle.Colors.themeAccent : colour
            segments: [
                {
                    "icon": "ed:experiment",
                    "color": AppColors.dataset(dataset, Session.project)
                },
                {
                    "text": rowText,
                    "bold": marked,
                    "elides": true
                }
            ]
            // Within the labels' room, a long name cut in its middle so its distinguishing end (the number and the
            // extension) stays; the whole name in the tooltip (the owner, 2026-11-17).
            maximumWidth: chart.rowLabelsRoom
            elide: Text.ElideMiddle
            x: Math.max(0, plot.x - width - chart.rowLabelGap)
            HoverHandler {
                id: rowLabelHover
            }
            EaElements.ToolTip {
                text: rowLabel.rowText
                requested: rowLabelHover.hovered && rowLabel.rowText !== ""
            }
            // On Stacked a label stands on its curve's baseline, its bottom at the row (the owner, 2026-10-22); on the
            // Map it is centred on its band.
            y: plot.y + (axisY.max - at) / (axisY.max - axisY.min) * plot.height - (chart.mode === "stacked" ? height : height / 2)
        }
    }

    // The Stacked legend at the plot's top right: every dataset, or past fifteen the first, the shown and the last with how
    // many more, coloured as the row labels are (ScanLayer.legend).
    // A click on an entry hides its pattern or shows it again, as on the pattern chart; the pointer area passes clicks.
    ChartLegend {
        id: stackedLegend

        objectName: "scanView.stacked.legend"
        z: 1
        colors: chart.colors
        x: plot.x + plot.width - width - chart.em
        y: plot.y + chart.em
        visible: chart.stackedLegend && chart.hasData
        entries: layer.legend
        toggles: true
        // The "more" line has no key: it hides nothing.
        onToggled: key => ApplicationInfo.scanLegendToggle(key)
    }

    // A map whose rows stand at their scan values keeps its numeric scale and labels no row; the shown dataset is still
    // marked by its bold label inside the plot's left edge at its row, with highlighting on too (the owner, 2026-10-27).
    IconLine {
        readonly property int dataset: chart.currentRow
        readonly property real at: dataset >= 0 && chart.scan !== null && chart.scan.revision >= 0 ? layer.rowOf(dataset) : NaN

        objectName: "scanView." + chart.mode + ".rowLabel." + dataset
        visible: !chart.rowLabels && chart.hasData && !isNaN(at) && at >= axisY.min && at <= axisY.max
        height: AppSizes.legendRowHeight
        textColor: EaStyle.Colors.themeAccent
        segments: [
            {
                "icon": "ed:experiment",
                "color": AppColors.dataset(dataset, Session.project)
            },
            {
                "text": dataset >= 0 && chart.scan !== null && chart.scan.rowTextsRevision >= 0 ? chart.scan.rowText(dataset) : "",
                "bold": true
            }
        ]
        x: plot.x + chart.rowLabelGap
        // Kept inside the plot: the first or last row's label stood over the frame's edge (the owner, 2026-11-21).
        y: plot.y + Math.max(0, Math.min(plot.height - height, (axisY.max - at) / (axisY.max - axisY.min) * plot.height - height / 2))
    }

    // One short tick per dataset at its row, in every y mode, on both views (the owner, 2026-10-22): just right of the
    // plot's right edge, a pixel clear of it, in the dataset's Stacked colour, all drawn by one item (ScanRowTicks).
    ScanRowTicks {
        objectName: "scanView." + chart.mode + ".rowTicks"
        visible: chart.hasData
        scanLayer: layer
        x: plot.x + plot.width + 1
        y: plot.y
        width: tickWidth
        height: plot.height
        plotHeight: plot.height
        tickWidth: Math.round(chart.em * 0.4)
    }

    // The map's colour bar: the colour map from bottom to top, labelled at its ends with the intensities they stand for.
    Item {
        objectName: "scanView.map.colourBar"
        visible: chart.mode === "map" && chart.hasData
        x: view.x + view.width
        y: plot.y
        width: chart.barWidth
        height: plot.height

        // Drawn by the lookup the map's pixels take, so the key is the map's own.
        ScanColourBar {
            id: bar

            objectName: "scanView.map.colourBar.colours"
            x: chart.em
            width: chart.em
            height: parent.height
            colourMap: chart.mapColours
            background: chart.plotBackground
            dark: chart.colors.isDarkPalette
            reversed: chart.mapInverted
        }
        Rectangle {
            anchors.fill: bar
            color: "transparent"
            border.color: chart.colors.chartAxis
            border.width: 1
        }
        // Each end's label centred on it, as a tick label is.
        EaElements.Label {
            objectName: "scanView.map.colourBar.max"
            x: bar.x + bar.width + chart.em * 0.3
            y: -height / 2
            color: chart.colors.chartLabels
            text: chart.intensityText(layer.displayMax)
        }
        EaElements.Label {
            objectName: "scanView.map.colourBar.min"
            x: bar.x + bar.width + chart.em * 0.3
            y: parent.height - height / 2
            color: chart.colors.chartLabels
            text: chart.intensityText(layer.displayMin)
        }
    }

    // An end of the colour bar as an intensity: the y scale's value taken back to counts.
    function intensityCounts(value: real): real {
        return ApplicationInfo.scanIntensityCounts(value);
    }
    // Each axis' ticks in one form, the fewest digits that write them all, as the Pattern chart writes its own
    // (NumberText.axisFormat): one chart's 5×10⁴ was another's 5.00×10⁴ (the owner, 2026-11-21).
    // The ends and the step are passed so the binding follows them: the call itself reads the axis unseen.
    function axisFormatOf(axis: ValueAxis, low: real, high: real, step: real): var {
        return NumberText.axisFormat(ApplicationInfo.patternTickValues(axis), false);
    }
    readonly property var xFormat: axisFormatOf(axisX, axisX.min, axisX.max, axisX.tickInterval)
    readonly property var yFormat: axisFormatOf(axisY, axisY.min, axisY.max, axisY.tickInterval)
    // The ends with two significant digits (the owner, 2026-10-27), in the shorter form: 14000, 1.4×10⁷.
    function intensityText(value: real): string {
        return ApplicationInfo.scanIntensityText(value);
    }

    EaElements.Label {
        objectName: "scanView." + chart.mode + ".title.y"
        visible: chart.hasData
        rotation: -90
        color: chart.colors.chartLabels
        x: (chart.sideMargin - width) / 2
        y: plot.y + (plot.height - height) / 2
        text: chart.scan ? chart.scan.rowTitle : ""
    }
    EaElements.Label {
        objectName: "scanView." + chart.mode + ".title.x"
        visible: chart.hasData
        x: plot.x + (plot.width - width) / 2
        y: chart.height - chart.em - chart.xTitleHeight + (chart.xTitleHeight - height) / 2
        color: chart.colors.chartLabels
        text: chart.scan ? chart.scan.xTitle : ""
    }
    // The toolbar, the one rule of every chart's (ToolbarLines; the owner, 2026-10-24): every control on one line,
    // centred under the block selector row, when they fit; else the comboboxes above and the buttons below. The
    // comboboxes: the axes' types (x is the project's axis, shared with the pattern chart; y places the rows by the
    // extracted value or by file index, shared with the Evolution tab's x; z, the intensity scale, is the pattern
    // chart's y scale), the Stacked offset and height, and the Map's colours. The buttons: the colours' reversal, the
    // Map's smooth edges, the included range, the highlight, the zoom, always on here, and the reset.
    ToolbarLines {
        id: scanToolbar

        objectName: "scanView." + chart.mode + ".toolbar"
        // Across the chart, each line centred between its side margins, where the block selector row is.
        x: 0
        width: chart.width
        y: chart.toolbarTop
        height: implicitHeight
        leftEdge: chart.sideMargin
        rightEdge: chart.width - chart.sideMargin

        ToolbarComboBox {
            // As wide as it reads, so the controls keep to one row (the owner, 2026-11-16).
            fitShown: true
            objectName: "scanView." + chart.mode + ".toolbar.xaxis"
            toolbarGroup: "axes"
            // As the pattern chart's: d, Q and sinθ/λ once a calculation has given d, and the closed box names the
            // list's entry.
            enabled: chart.scan !== null && chart.scan.dAvailable
            toolTip: chart.scan !== null && chart.scan.dAvailable ? qsTr("X axis") : qsTr("X axis: d-spacing, Q and sinθ/λ can be chosen after a calculation")
            // A joint fit whose experiments share no native axis has no native entry.
            readonly property bool nativeOffered: chart.scan === null || chart.scan.nativeShared
            readonly property var fromD: [qsTr("x: %1").arg(Session.optionLabel("pattern_chart.x_axis", "d_spacing")), qsTr("x: Q"), qsTr("x: %1").arg(Session.label("refln.sin_theta_over_lambda"))]
            readonly property var tokens: nativeOffered ? ["native", "d_spacing", "q", "sin_theta_over_lambda"] : ["d_spacing", "q", "sin_theta_over_lambda"]
            readonly property var entries: nativeOffered ? [Session.label(chart.scan !== null && chart.scan.timeOfFlight ? "data.time_of_flight" : "data.two_theta")].concat(fromD) : fromD
            model: entries
            closedTexts: ApplicationInfo.scanClosedTexts(0)
            // Without the native axis, d stands for it until another is chosen.
            shownIndex: chart.scan === null || !chart.scan.dShown ? 0 : Math.max(0, tokens.indexOf(chart.scan.xAxis === "native" ? "d_spacing" : chart.scan.xAxis))
            onActivated: index => ApplicationInfo.scanChoice(index, 0)
        }
        ToolbarComboBox {
            // As wide as it reads, so the controls keep to one row (the owner, 2026-11-16).
            fitShown: true
            objectName: "scanView." + chart.mode + ".toolbar.rows"
            toolbarGroup: "axes"
            // The rows by the scan value, where the scan extracts one, or in order by file (a scan's datasets share a
            // datablock) or by datablock (a joint fit's experiments), the owner, 2026-10-22.
            readonly property bool hasValue: chart.scan !== null && chart.scan.valueTitle !== ""
            readonly property string order: chart.scan !== null ? chart.scan.orderName : qsTr("file")
            // Open with one entry too, so it shows how the rows are placed. A series of several banks adds Bank: one row
            // per bank at the chosen run, in place of the separate rows switch (the owner, 2026-11-17).
            toolTip: qsTr("Y axis: the rows' places")
            readonly property var runEntries: ApplicationInfo.scanRowEntries()
            readonly property bool offersBanks: chart.scan !== null && chart.scan.series && chart.project !== null && chart.project.bankLabels.length > 1
            readonly property var entries: offersBanks ? runEntries.concat([qsTr("Bank")]) : runEntries
            model: entries
            closedTexts: offersBanks ? ApplicationInfo.scanClosedTexts(1).concat([qsTr("y: Bank")]) : ApplicationInfo.scanClosedTexts(1)
            shownIndex: offersBanks && chart.scan.rowsByBank ? entries.length - 1 : hasValue && !chart.scan.rowsByIndex ? 0 : runEntries.length - 1
            onActivated: index => {
                if (offersBanks && index === entries.length - 1) {
                    chart.scan.rowsByBank = true;
                    return;
                }
                if (chart.scan !== null && chart.scan.series)
                    chart.scan.rowsByBank = false;
                ApplicationInfo.scanChoice(index, 1);
            }
        }
        ToolbarComboBox {
            // As wide as it reads, so the controls keep to one row (the owner, 2026-11-16).
            fitShown: true
            objectName: "scanView." + chart.mode + ".toolbar.yscale"
            toolbarGroup: "axes"
            readonly property var tokens: ["linear", "sqrt", "log"]
            readonly property string axis: "z"
            toolTip: qsTr("Z axis: the intensity scale, the pattern chart's y scale")
            readonly property var entries: [qsTr("Linear"), qsTr("Square root"), qsTr("Log")]
            model: entries
            closedTexts: ApplicationInfo.scanClosedTexts(2)
            shownIndex: Math.max(0, tokens.indexOf(Preferences.patternYScale))
            onActivated: index => ApplicationInfo.scanChoice(index, 2)
        }
        // The Stacked patterns' spacing, from overlaid to fully separated, a group of its own after the axes; the
        // project keeps it (the owner, 2026-10-26).
        ToolbarComboBox {
            // As wide as it reads, so the controls keep to one row (the owner, 2026-11-16).
            fitShown: true
            readonly property var steps: ApplicationInfo.stackedSpacings

            objectName: "scanView.stacked.toolbar.spacing"
            toolbarGroup: "spacing"
            visible: chart.mode === "stacked"
            toolTip: qsTr("Spacing: from every pattern on one baseline to each in its own band")
            model: ApplicationInfo.stackedSpacingTitles
            closedTexts: ApplicationInfo.scanClosedTexts(3)
            shownIndex: Math.max(0, steps.indexOf(chart.project ? chart.project.stackedSpacing : "wide"))
            onActivated: index => ApplicationInfo.scanChoice(index, 3)
        }
        // The Map's colour map, each with its colour bar, and its direction, a group of their own after the axes (the
        // owner, 2026-10-26).
        ColourMapComboBox {
            objectName: "scanView.map.toolbar.colourMap"
            toolbarGroup: "colours"
            // The colours and their direction live in the More popup (the owner, 2026-11-17).
            toolbarInMore: true
            visible: chart.mode === "map"
            toolTip: qsTr("The map's colours")
            maps: chart.mapChoices
            direction: chart.mapDirection
            chartBackground: chart.plotBackground
            dark: chart.colors.isDarkPalette
            shownIndex: Math.max(0, chart.mapChoices.indexOf(chart.mapColours))
            onActivated: index => ApplicationInfo.scanChoice(index, 4)
        }
        ToolbarComboBox {
            // As wide as it reads, so the controls keep to one row (the owner, 2026-11-16).
            fitShown: true
            readonly property var directions: ApplicationInfo.scanMapDirections

            objectName: "scanView.map.toolbar.direction"
            toolbarGroup: "colours"
            toolbarInMore: true
            visible: chart.mode === "map"
            toolTip: qsTr("Direction: Auto starts the map at the chart's background in either theme")
            model: ApplicationInfo.scanMapDirectionTitles
            closedTexts: ApplicationInfo.scanClosedTexts(4)
            shownIndex: Math.max(0, directions.indexOf(chart.mapDirection))
            onActivated: index => ApplicationInfo.scanChoice(index, 5)
        }
        // The buttons, as the shared row takes them (ToolbarLines, toolbarUnits): the display toggles, then after a gap
        // the zoom and the reset; each can move into the More popup by the row's one priority.
        Row {
            id: buttons

            readonly property bool toolbarUnits: true
            spacing: AppSizes.toolbarSpacing

            // The Stacked legend, as the pattern chart's button.
            ChartToolButton {
                objectName: "scanView.stacked.toolbar.legend"
                visible: chart.mode === "stacked"
                fontIcon: checked ? "ed:legend-shown" : "ed:legend-hidden"
                toolTip: Preferences.scanStackedLegendShown ? qsTr("Hide legend") : qsTr("Show legend")
                checked: Preferences.scanStackedLegendShown
                onClicked: ApplicationInfo.scanToggle(0)
            }
            // Hover read-outs on or off: the pattern chart's button, in its place after the legend, and its one setting
            // (the owner, 2026-10-27).
            ChartToolButton {
                objectName: "scanView." + chart.mode + ".toolbar.hover"
                // On Map in the More popup; band edges, the included range and the highlight in the row (the owner,
                // 2026-11-17).
                toolbarInMore: chart.mode === "map"
                fontIcon: checked ? "ed:hover-details-shown" : "ed:hover-details-hidden"
                toolTip: qsTr("Show coordinates tooltip on hover")
                checked: Preferences.patternHoverShown
                onClicked: ApplicationInfo.scanToggle(1)
            }
            ChartToolButton {
                objectName: "scanView.map.toolbar.smooth"
                visible: chart.mode === "map"
                fontIcon: checked ? "ed:map" : "ed:map-unsmoothed"
                toolTip: Preferences.scanMapSmooth ? qsTr("Bands blend into each other at their edges: click for hard edges") : qsTr("Hard edges between the bands: click to blend them at their edges")
                checked: Preferences.scanMapSmooth
                onClicked: ApplicationInfo.scanToggle(3)
            }
            // Only the included range: the pattern chart's eraser button and its one app setting, so the three charts
            // switch together (the owner, 2026-10-22).
            ChartToolButton {
                objectName: "scanView." + chart.mode + ".toolbar.includedRange"
                fontIcon: checked ? "ed:included-range" : "ed:full-range"
                toolTip: qsTr("Show only the included range")
                checked: Preferences.chartIncludedOnly
                onClicked: ApplicationInfo.scanToggle(4)
            }
            // Every pattern less its background, the pattern chart's button and app setting (the owner, 2026-10-26):
            // offered when some dataset has a background set, fitted or not.
            ChartToolButton {
                objectName: "scanView." + chart.mode + ".toolbar.subtractBackground"
                available: chart.scan !== null && chart.scan.backgroundAvailable
                fontIcon: checked ? "ed:background-subtracted" : "ed:background"
                toolTip: available ? qsTr("Subtract each pattern's background") : qsTr("Subtract the background: no shown pattern has a background set")
                checked: Preferences.chartSubtractBackground && available
                onClicked: ApplicationInfo.scanToggle(5)
            }
            // The shown dataset on top and the others faded, or all alike with its row label in bold: the one app
            // setting single-crystal Stacked uses too.
            ChartToolButton {
                objectName: "scanView." + chart.mode + ".toolbar.highlight"
                fontIcon: checked ? "ed:curve-highlight-on" : "ed:curve-highlight-off"
                toolTip: qsTr("Highlight the selected dataset")
                checked: Preferences.chartHighlightSelected
                onClicked: ApplicationInfo.scanToggle(6)
            }
            // The gap before the zoom and the reset: a new group of the row.
            Item {
                width: 1
                height: 1
            }
            // No box zoom: the views zoom by the wheel and reset by Home (the owner, 2026-11-16).
            ChartToolButton {
                objectName: "scanView." + chart.mode + ".toolbar.reset"
                fontIcon: "ed:home"
                toolTip: qsTr("Reset axes")
                onClicked: chart.resetZoom()
            }
        }
    }

    // Above the plot, under the toolbar: how far reading has come, then what could not be read, and why the rows are
    // placed by file index when the scan extracts a value.
    Column {
        anchors.right: parent.right
        anchors.rightMargin: chart.sideMargin
        y: chart.toolbarTop + scanToolbar.height + chart.em * 0.2
        width: Math.min(implicitWidth, parent.width - 2 * chart.sideMargin)

        EaElements.Label {
            objectName: "scanView." + chart.mode + ".refused"
            visible: chart.scan !== null && chart.scan.failed > 0 && chart.hasData
            anchors.right: parent.right
            width: Math.min(implicitWidth, chart.width - 2 * chart.sideMargin)
            elide: Text.ElideMiddle
            color: EaStyle.Colors.red
            text: chart.scan ? qsTr("%1 of %2 patterns could not be read and are not shown. %3").arg(chart.scan.failed).arg(chart.scan.count).arg(chart.scan.error) : ""
            ToolTip.text: chart.scan ? chart.scan.error : ""
        }
        EaElements.Label {
            objectName: "scanView." + chart.mode + ".rowNote"
            visible: chart.scan !== null && chart.scan.rowNote !== "" && chart.hasData
            anchors.right: parent.right
            width: Math.min(implicitWidth, chart.width - 2 * chart.sideMargin)
            elide: Text.ElideMiddle
            color: chart.colors.chartLabels
            text: chart.scan ? chart.scan.rowNote : ""
        }
    }
    EmptyStateLabel {
        objectName: "scanView." + chart.mode + ".empty"
        anchors.centerIn: parent
        visible: !chart.hasData
        width: Math.min(implicitWidth, parent.width - 2 * chart.sideMargin)
        text: !chart.scanProject ? qsTr("A sequential or joint fit's patterns show here") : chart.scan !== null && !chart.scan.nativeShared && !chart.scan.dAvailable ? qsTr("These experiments have different x axes: they show on d-spacing after a calculation") : chart.scan !== null && chart.scan.count > 0 && chart.scan.failed === chart.scan.count ? qsTr("None of the scan's patterns could be read. %1").arg(chart.scan.error) : qsTr("Reading the scan's patterns")
    }
}
