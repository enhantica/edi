// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The Correlations tab's chart: the last fit's parameter correlations for the shown experiment, drawn as
// diffraction-lib's correlation heatmap (display/plotters/plotly.py plot_correlation_heatmap): the lower triangle of
// square cells with the diagonal left blank, coloured on a diverging scale from red at -1 through the chart's
// background at 0 to blue at 1, with lines between the cells, a frame, the parameters' names along both edges and a
// colour bar. A cell shows its value when there is room, and as a tool tip. The toolbar sets the smallest absolute
// correlation shown and the most parameters shown (CorrelationViewModel); two toggles after them show the names along
// the edges with the colour bar (both hidden at the start, the edges then numbered by the Analysis table's rows; the
// tool tip still names both parameters) and the full
// matrix instead of the lower triangle (the full matrix mirrors it, the diagonal still blank). Every toolbar control is
// disabled while there are no correlations, and the space below the matrix equals the space above it (owner,
// 2026-10-12 and 2026-10-13).
Item {
    id: chart

    // Whether the matrix is drawn under `rect` (window coordinates): every cell is coloured, so its whole square. A
    // tutorial callout over the chart sits beside it.
    function tutorialPlotted(rect: rect): bool {
        if (!grid.visible)
            return false;
        const at = grid.mapToItem(null, 0, 0);
        return rect.x < at.x + grid.width && at.x < rect.x + rect.width && rect.y < at.y + grid.height && at.y < rect.y + rect.height;
    }

    // One accessible part in the browser, where Qt reads a flat page again for each of its items.
    Accessible.role: Accessible.Grouping
    Accessible.ignored: Qt.platform.os !== "wasm"

    // What the main view's Save image takes when this is the shown tab: the item, its toolbar (hidden while the image
    // is taken), the file name, and whether the toolbar's band is cut off.
    readonly property Item imageItem: chart
    readonly property Item imageToolbar: toolbar
    readonly property string imageName: "correlations"
    readonly property bool imageCropsToolbar: true

    objectName: "correlations"

    property ProjectViewModel project: null
    readonly property CorrelationViewModel correlations: project ? project.correlations : null
    property bool shown: true
    // Whether the shown experiment has correlations to show; the toolbar is disabled without them (owner, 2026-10-11). A
    // level that hides every pair keeps it enabled, so the level can be lowered again.
    readonly property bool available: correlations !== null && correlations.available >= 2
    // The two toggles change only how shown correlations look: disabled whenever the filter shows none (owner,
    // 2026-10-13).
    readonly property bool showsAny: available && correlations.labels.length >= 2
    // Why the toolbar is off: the empty chart's own text, which says what to do.
    readonly property string offReason: correlations && correlations.emptyText !== "" ? correlations.emptyText : qsTr("No correlations to show: fit at least two free parameters first")
    // The toolbar's two toggles.
    property bool namesShown: false
    property bool fullMatrix: false

    readonly property real em: EaStyle.Sizes.fontPixelSize
    readonly property real sideMargin: AppSizes.mainAreaMargin
    readonly property real toolbarRightInset: AppSizes.selectorRowRightMargin

    // diffraction-lib's colour scale (plotly.py _correlation_colorscale_for_background).
    readonly property color negativeColor: "#d73027"
    readonly property color positiveColor: "#4575b4"

    // The cells drawn follow the model while the tab is shown. Hidden, the chart keeps what it drew and catches up
    // when shown again, so the end of a fit does not rebuild cells nobody sees; on the web each new cell is also a
    // new accessible element, and that rebuild held the window for most of a second.
    property var labels: []
    property var values: []
    // How many times the drawn cells took the model's values, for the UI checks.
    property int refreshes: 0
    onValuesChanged: ++refreshes
    Binding {
        target: chart
        property: "values"
        value: chart.correlations ? chart.correlations.values : []
        when: chart.shown
        restoreMode: Binding.RestoreNone
    }
    Binding {
        target: chart
        property: "labels"
        value: chart.correlations ? chart.correlations.labels : []
        when: chart.shown
        restoreMode: Binding.RestoreNone
    }
    readonly property int count: labels.length
    // With the names hidden, each parameter's number in the Analysis table labels its ticks (the owner, 2026-10-27).
    readonly property var numbers: {
        const project = Session.project;
        const rows = chart.rowModel;
        if (!rows)
            return ApplicationInfo.correlationNumbers();
        rows.shownGroups; // a Settings switch renumbers the rows
        chart.rowsRevision; // as does a table filter, or a row added or removed
        return labels.map(name => {
            const row = project ? rows.rowOf(project.parameterNamed(name)) : -1;
            return row >= 0 ? String(row + 1) : "";
        });
    }
    // The rows the Analysis table shows, its filters applied, so each number is the one the table prints beside that
    // parameter, and a parameter it hides has none. Before the table is made, its rows with the Settings groups only.
    property ParameterFilterModel rowModel: AppState.analysisRows ?? tableRows
    property int rowsRevision: 0
    Connections {
        target: chart.rowModel
        function onRowsInserted() {
            ++chart.rowsRevision;
        }
        function onRowsRemoved() {
            ++chart.rowsRevision;
        }
        function onModelReset() {
            ++chart.rowsRevision;
        }
        function onLayoutChanged() {
            ++chart.rowsRevision;
        }
    }
    ParameterFilterModel {
        id: tableRows
        sourceModel: Session.project ? Session.project.parameters : null
        readonly property var wanted: [Preferences.analysisShowNotMeasured, Preferences.analysisShowBySymmetry, Preferences.analysisShowByConstraint, Preferences.analysisShowFixedSettings]
        function follow() {
            wanted.forEach((shown, i) => tableRows.setShownGroup(i + 1, shown));
        }
        onWantedChanged: follow()
        Component.onCompleted: follow()
    }
    function edgeText(index: int): string {
        return ApplicationInfo.correlationEdgeText(index);
    }

    // A cell's value; NaN outside the values, which can trail the labels by one change. Above the diagonal, the full
    // matrix shows the cell mirrored below it.
    function valueAt(index: int): real {
        return ApplicationInfo.correlationValueAt(index);
    }

    // The colour of a coefficient: the background mixed towards red or blue by its size.
    function cellColor(value: real): color {
        return ApplicationInfo.reportCorrelationColor(value);
    }

    Rectangle {
        anchors.fill: parent
        color: EaStyle.Colors.chartBackground
    }

    // The toolbar: the correlation level and the number of parameters, each a box with its icon, name and an editable
    // number, set apart as the pattern chart's axis boxes are and centred under the block selector row, as every
    // chart's controls row is (ToolbarLines; owner, 2026-10-11).
    ToolbarLines {
        id: toolbar

        objectName: "correlations.toolbar"
        x: 0
        y: chart.em
        width: chart.width
        height: implicitHeight
        leftEdge: chart.sideMargin
        rightEdge: chart.width - chart.toolbarRightInset

        NumberBox {
            objectName: "correlations.toolbar.level"
            icon: "ed:observed-reflections"
            label: qsTr("Correlation level:")
            toolTip: qsTr("Shows the parameters with a correlation of at least this size, 0 to 1, and every pair among them")
            widestText: "0.00"
            shown: chart.correlations ? Session.display("correlation_chart.threshold", chart.correlations.level) : ""
            validator: DoubleValidator {
                bottom: 0
                top: 1
                decimals: 2
                notation: DoubleValidator.StandardNotation
                locale: "C"
            }
            onCommitted: text => ApplicationInfo.correlationCommit(text, false)
        }
        NumberBox {
            objectName: "correlations.toolbar.parameters"
            icon: "ed:parameters-in-this-fit"
            label: qsTr("Parameters:")
            toolTip: qsTr("The most parameters shown: those most correlated with another")
            widestText: "999"
            suffix: chart.correlations && chart.correlations.available > 0 ? qsTr("of %1").arg(chart.correlations.available) : ""
            shown: chart.correlations ? String(chart.correlations.maxParameters) : ""
            validator: IntValidator {
                bottom: 2
                top: 999
            }
            onCommitted: text => ApplicationInfo.correlationCommit(text, true)
        }
        // Set apart from the boxes as the pattern chart's button groups are.
        Item {
            width: EaStyle.Sizes.fontPixelSize * 0.5
            height: 1
        }
        ChartToolButton {
            objectName: "correlations.toolbar.names"
            enabled: chart.showsAny
            fontIcon: chart.namesShown ? "ed:aliases" : "ed:structure-labels-hidden"
            toolTip: !enabled ? chart.offReason : chart.namesShown ? qsTr("Hide the parameter names along the axes") : qsTr("Show the parameter names along the axes")
            checked: chart.namesShown
            onClicked: ApplicationInfo.correlationToggle(false)
        }
        ChartToolButton {
            objectName: "correlations.toolbar.fullMatrix"
            enabled: chart.showsAny
            fontIcon: chart.fullMatrix ? "ed:correlations-full" : "ed:correlations-lower"
            toolTip: !enabled ? chart.offReason : chart.fullMatrix ? qsTr("Show the lower triangle only") : qsTr("Show the full matrix")
            checked: chart.fullMatrix
            onClicked: ApplicationInfo.correlationToggle(true)
        }
    }

    // A toolbar box as the pattern chart's axis boxes look (ToolbarComboBox): its name, then its number, which alone
    // is edited; a hover colours the number and the border only.
    component NumberBox: Rectangle {
        id: box

        // A Font Awesome name, drawn before the label.
        property string icon: ""
        property string label: ""
        property string toolTip: ""
        // The widest number the box shows, for its width.
        property string widestText: ""
        // The model's number as text; an edit is committed on Return or on leaving the number.
        property string shown: ""
        // Grey text after the number ("of 16"); empty: none.
        property string suffix: ""
        property alias validator: number.validator
        readonly property bool hovered: hover.hovered
        signal committed(string text)

        width: content.implicitWidth + chart.em * 1.75
        height: AppSizes.toolbarControlSize
        radius: 2
        enabled: chart.available
        color: Qt.tint(EaStyle.Colors.contentBackground, EaStyle.Colors.appBarComboBoxBackground)
        border.color: !enabled ? EaStyle.Colors.themeBackgroundDisabled : box.hovered || number.activeFocus ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.appBarComboBoxBorder

        HoverHandler {
            id: hover
        }
        FontMetrics {
            id: numberMetrics

            font: number.font
        }
        Row {
            id: content

            x: chart.em * 0.75
            anchors.verticalCenter: parent.verticalCenter
            spacing: AppSizes.toolbarSpacing * 2

            // The name, the number and the count share the name's text baseline (owner, 2026-10-11).
            IconLine {
                id: name

                anchors.verticalCenter: parent.verticalCenter
                baselineOffset: numberMetrics.ascent
                textColor: box.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                segments: [
                    {
                        "icon": box.icon
                    },
                    {
                        "text": box.label
                    }
                ]
            }
            TextInput {
                id: number

                objectName: box.objectName + ".number"
                width: Math.ceil(numberMetrics.advanceWidth(box.widestText))
                anchors.baseline: name.baseline
                horizontalAlignment: TextInput.AlignRight
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
                selectByMouse: true
                selectionColor: EaStyle.Colors.themeAccent
                selectedTextColor: EaStyle.Colors.themeBackground
                color: !box.enabled ? EaStyle.Colors.themeForegroundDisabled : box.hovered || activeFocus ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
                text: box.shown
                onEditingFinished: if (!AppState.holds(number))
                    ApplicationInfo.correlationNumberDone(() => {
                        text = Qt.binding(() => box.shown);
                    })

                // The text cursor over the number, which is what is edited (owner, 2026-10-11).
                HoverHandler {
                    cursorShape: Qt.IBeamCursor
                }
            }
            EaElements.Label {
                anchors.baseline: name.baseline
                visible: box.suffix !== ""
                color: EaStyle.Colors.themeForegroundMinor
                text: box.suffix
            }
        }
        EaElements.ToolTip {
            text: box.toolTip
            requested: box.hovered
        }
    }

    FontMetrics {
        id: metrics

        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }

    // The matrix's place: the names on the left and below, the colour bar on the right, square cells as large as fit.
    Item {
        id: area

        readonly property real widestLabel: ApplicationInfo.correlationWidestLabel()
        readonly property real rowLabelWidth: Math.min(widestLabel, width * 0.4) + chart.em * 0.5
        readonly property real colourBarWidth: chart.namesShown ? chart.em * 4.5 : 0
        // The numbers' gap and line.
        readonly property real flatLabelHeight: chart.em * 0.5 + Math.ceil(metrics.height)
        readonly property real gridWidth: width - rowLabelWidth - colourBarWidth
        readonly property real flatCell: chart.count > 0 ? Math.floor(Math.min(gridWidth, height - labelRoom(flatLabelHeight)) / chart.count) : 0
        // The column names stand level when each fits its cell, else at 45 degrees, as long as the widest needs.
        readonly property bool slanted: widestLabel > flatCell * 0.95
        readonly property real columnLabelHeight: slanted ? Math.min(widestLabel, width * 0.4) * Math.SQRT1_2 + chart.em * 1.5 : flatLabelHeight
        readonly property real cell: chart.count > 0 ? Math.max(0, Math.floor(Math.min(gridWidth, height - labelRoom(columnLabelHeight)) / chart.count)) : 0
        readonly property real side: cell * chart.count
        // Every k-th name on each axis, k as small as keeps neighbours a line apart: a row's names stand a cell apart,
        // the slanted column names a cell times sin 45° apart (owner, 2026-10-11). The tool tip names every cell.
        readonly property int rowLabelStep: cell > 0 ? Math.max(1, Math.ceil(metrics.height / cell)) : 1
        readonly property int columnLabelStep: cell > 0 && slanted ? Math.max(1, Math.ceil(metrics.height / (cell * Math.SQRT1_2))) : 1

        // The height the column labels take from the matrix. The space below the matrix equals the space above it (ADR-0017
        // §20), so its numbers stand in the margin and only what passes it counts, on both sides. The names count with
        // the matrix, and the two together have equal space.
        function labelRoom(labels) {
            return chart.namesShown ? labels : 2 * Math.max(0, labels - chart.sideMargin);
        }

        x: chart.sideMargin
        y: Math.round(toolbar.y + toolbar.height + chart.sideMargin)
        width: parent.width - 2 * chart.sideMargin
        height: parent.height - y - chart.sideMargin
        visible: chart.count >= 2 && cell > 0

        Item {
            id: grid

            objectName: "correlations.grid"
            // A tutorial step on it is about the whole view (TutorialPanel.standsForAll).
            readonly property bool standsForView: true
            // No fit to show, however large the window (TutorialPanel.lacksRoom).
            readonly property bool drawsNothing: chart.count < 2
            x: Math.round(area.rowLabelWidth + (area.gridWidth - area.side) / 2)
            y: Math.round((area.height - area.side - (chart.namesShown ? area.columnLabelHeight : 0)) / 2)
            width: area.side
            height: area.side

            Repeater {
                objectName: "correlations.cells"
                model: chart.count * chart.count
                delegate: Rectangle {
                    // With no room for it, a tutorial step on it frames its view (TutorialPanel.framesView).
                    readonly property bool partOfView: true
                    required property int index
                    readonly property int row: Math.floor(index / chart.count)
                    readonly property int column: index % chart.count
                    readonly property real value: chart.valueAt(index)

                    objectName: `correlations.cell.${row}.${column}`
                    x: column * area.cell
                    y: row * area.cell
                    width: area.cell
                    height: area.cell
                    color: isNaN(value) ? "transparent" : chart.cellColor(value)

                    EaElements.Label {
                        anchors.centerIn: parent
                        visible: !isNaN(parent.value) && area.cell >= chart.em * 2.6
                        color: Math.abs(parent.value) >= 0.5 ? EaStyle.Colors.textOnColour : EaStyle.Colors.chartLabels
                        text: isNaN(parent.value) ? "" : Session.display("fit_parameter_correlation.correlation", parent.value)
                    }
                }
            }
            // The lines between the cells and the frame over them, as the pattern chart's grid and border (owner,
            // 2026-10-11).
            Repeater {
                model: Math.max(0, chart.count - 1)
                delegate: Item {
                    required property int index
                    Rectangle {
                        x: Math.round((parent.index + 1) * area.cell)
                        width: EaStyle.Sizes.borderThickness
                        height: grid.height
                        color: EaStyle.Colors.chartGridLine
                    }
                    Rectangle {
                        y: Math.round((parent.index + 1) * area.cell)
                        width: grid.width
                        height: EaStyle.Sizes.borderThickness
                        color: EaStyle.Colors.chartGridLine
                    }
                }
            }
            Rectangle {
                anchors.fill: parent
                color: "transparent"
                border.color: EaStyle.Colors.chartAxis
                border.width: EaStyle.Sizes.borderThickness
            }

            // The value of the cell under the pointer.
            MouseArea {
                id: pointer

                readonly property int row: containsMouse ? Math.min(chart.count - 1, Math.floor(mouseY / area.cell)) : -1
                readonly property int column: containsMouse ? Math.min(chart.count - 1, Math.floor(mouseX / area.cell)) : -1
                readonly property real value: row >= 0 && column >= 0 ? chart.valueAt(row * chart.count + column) : NaN

                objectName: "correlations.pointer"
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.NoButton

                Item {
                    x: (pointer.column + 0.5) * area.cell
                    y: pointer.row * area.cell

                    EaElements.ToolTip {
                        objectName: "correlations.toolTip"
                        reading: true
                        requested: pointer.containsMouse && !isNaN(pointer.value)
                        text: requested ? qsTr("%1\n%2\ncorrelation: %3").arg(chart.labels[pointer.column]).arg(chart.labels[pointer.row]).arg(Session.display("fit_parameter_correlation.correlation", pointer.value)) : ""
                    }
                }
            }
        }

        // The rows' names, right-aligned against the matrix.
        Repeater {
            model: chart.count
            delegate: EaElements.Label {
                required property int index
                visible: index % area.rowLabelStep === 0
                x: grid.x - width - chart.em * 0.5
                y: grid.y + (index + 0.5) * area.cell - height / 2
                width: Math.min(implicitWidth, area.rowLabelWidth - chart.em * 0.5)
                elide: Text.ElideLeft
                horizontalAlignment: Text.AlignRight
                color: EaStyle.Colors.chartLabels
                text: chart.edgeText(index)
            }
        }
        // The columns' names below the matrix, level or slanted down to the left from under their cell.
        Repeater {
            model: chart.count
            delegate: EaElements.Label {
                required property int index
                visible: index % area.columnLabelStep === 0
                width: Math.min(implicitWidth, area.width * 0.4)
                elide: Text.ElideLeft
                color: EaStyle.Colors.chartLabels
                text: chart.edgeText(index)
                transformOrigin: Item.TopRight
                rotation: area.slanted ? -45 : 0
                x: area.slanted ? grid.x + (index + 0.5) * area.cell - width : grid.x + (index + 0.5) * area.cell - width / 2
                y: grid.y + area.side + chart.em * 0.5
            }
        }

        // The colour bar: 1 at the top, -1 at the bottom, as high as the matrix and framed as it is, the frame drawn
        // over the gradient so it shows.
        Item {
            id: colourBar

            visible: chart.namesShown
            x: grid.x + area.side + Math.round(chart.em * 1.5)
            y: grid.y
            width: Math.round(chart.em)
            height: area.side

            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop {
                        position: 0
                        color: chart.positiveColor
                    }
                    GradientStop {
                        position: 0.5
                        color: EaStyle.Colors.chartBackground
                    }
                    GradientStop {
                        position: 1
                        color: chart.negativeColor
                    }
                }
            }
            Rectangle {
                anchors.fill: parent
                color: "transparent"
                border.color: EaStyle.Colors.chartAxis
                border.width: EaStyle.Sizes.borderThickness
            }
            Repeater {
                model: [1, 0.5, 0, -0.5, -1]
                delegate: EaElements.Label {
                    required property real modelData
                    x: colourBar.width + chart.em * 0.4
                    y: (1 - modelData) / 2 * colourBar.height - height / 2
                    color: EaStyle.Colors.chartLabels
                    text: modelData.toFixed(1)
                }
            }
        }
    }

    EmptyStateLabel {
        objectName: "correlations.empty"
        anchors.centerIn: parent
        visible: !area.visible
        width: Math.min(implicitWidth, parent.width - 2 * chart.sideMargin)
        text: chart.correlations ? chart.correlations.emptyText : ""
    }
}
