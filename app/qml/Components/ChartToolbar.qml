// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle

import edi.app

// A chart's toolbar (easydiffractionbeta's QtCharts1dTab.qml; edi ADR-0017 §15): a row of square buttons above
// the plot's right edge — the legend, hover coordinates, the included range only (ADR-0044), a spacer, pan, box
// zoom, reset (Home, as the structure view's), Home last (owner, 2026-10-05). The y scale drop-down is at the chart's left (PatternChart). The legend
// and the hover coordinates are on at the start, as there; pan and box zoom exclude each other, and box zoom is on
// at the start.
Item {
    id: toolbar

    // One accessible part in the browser, where Qt reads a flat page again for each of its items.
    Accessible.role: Accessible.Grouping
    Accessible.ignored: Qt.platform.os !== "wasm"

    // ToolbarLines takes these buttons into its row, the spacer starting the pointer group.
    readonly property bool toolbarUnits: true

    property bool legendShown: true
    property bool hoverShown: true
    // Whether the chart has a calculated pattern, which each structure's curve needs; the curves' own switch is
    // Preferences.structureCurves, remembered between sessions.
    property bool structureCurvesAvailable: false
    property string pointerMode: "zoom"  // "zoom" or "pan"
    // Only the included range (edi ADR-0044), with the Excluded regions group's eraser icon.
    property bool includedOnly: false
    // Every curve with the background subtracted (edi ADR-0017 §15; one app setting with the scan views), offered when
    // the shown experiment has a background.
    property bool subtractBackground: false
    property bool backgroundAvailable: false
    // A chart without a legend or excluded regions (the single-crystal chart) leaves those buttons out.
    property bool legendAvailable: true
    // A chart without a hover read-out (Meas vs calc) leaves its button out.
    property bool hoverAvailable: true
    property bool includedRangeAvailable: true
    // A chart of several datasets: the selected one on top and the others faded, before the zoom group, where the scan
    // views have it.
    property bool highlightAvailable: false
    property bool highlightShown: false
    property string highlightName: "chart.toolbar.highlight"
    signal resetClicked
    signal includedOnlyToggled
    signal subtractBackgroundToggled
    signal highlightToggled

    ChartToolButton {
        objectName: "chart.toolbar.legend"
        visible: toolbar.legendAvailable
        fontIcon: toolbar.legendShown ? "ed:legend-shown" : "ed:legend-hidden"
        toolTip: toolbar.legendShown ? qsTr("Hide legend") : qsTr("Show legend")
        checked: toolbar.legendShown
        onClicked: ApplicationInfo.chartToolbarAction(0)
    }
    ChartToolButton {
        objectName: "chart.toolbar.hover"
        visible: toolbar.hoverAvailable
        fontIcon: toolbar.hoverShown ? "ed:hover-details-shown" : "ed:hover-details-hidden"
        toolTip: qsTr("Show coordinates tooltip on hover")
        checked: toolbar.hoverShown
        onClicked: ApplicationInfo.chartToolbarAction(1)
    }
    ChartToolButton {
        objectName: "chart.toolbar.structureCurves"
        visible: toolbar.structureCurvesAvailable
        fontIcon: Preferences.structureCurves ? "ed:structure" : "ed:structure-curves-hidden"
        toolTip: qsTr("Show each structure's curve")
        checked: Preferences.structureCurves
        onClicked: ApplicationInfo.chartToolbarAction(2)
    }
    ChartToolButton {
        objectName: "chart.toolbar.includedRange"
        visible: toolbar.includedRangeAvailable
        fontIcon: toolbar.includedOnly ? "ed:included-range" : "ed:full-range"
        toolTip: qsTr("Show only the included range")
        checked: toolbar.includedOnly
        onClicked: toolbar.includedOnlyToggled()
    }
    ChartToolButton {
        objectName: "chart.toolbar.subtractBackground"
        visible: toolbar.includedRangeAvailable
        available: toolbar.backgroundAvailable
        fontIcon: toolbar.subtractBackground ? "ed:background-subtracted" : "ed:background"
        toolTip: toolbar.backgroundAvailable ? qsTr("Subtract the background") : qsTr("Subtract the background: this pattern has no background set")
        checked: toolbar.subtractBackground && toolbar.backgroundAvailable
        onClicked: toolbar.subtractBackgroundToggled()
    }
    ChartToolButton {
        objectName: toolbar.highlightName
        visible: toolbar.highlightAvailable
        fontIcon: toolbar.highlightShown ? "ed:curve-highlight-on" : "ed:curve-highlight-off"
        toolTip: qsTr("Highlight the selected dataset")
        checked: toolbar.highlightShown
        onClicked: toolbar.highlightToggled()
    }
    Item {
        width: EaStyle.Sizes.fontPixelSize * 0.5
        height: 1
    }
    ChartToolButton {
        objectName: "chart.toolbar.pan"
        fontIcon: "ed:pan-chart"
        toolTip: qsTr("Enable pan")
        checked: toolbar.pointerMode === "pan"
        onClicked: ApplicationInfo.chartToolbarAction(3)
    }
    ChartToolButton {
        objectName: "chart.toolbar.zoom"
        fontIcon: "ed:expand-or-zoom"
        toolTip: qsTr("Enable box zoom")
        checked: toolbar.pointerMode === "zoom"
        onClicked: ApplicationInfo.chartToolbarAction(4)
    }
    ChartToolButton {
        objectName: "chart.toolbar.reset"
        fontIcon: "ed:home"
        toolTip: qsTr("Reset axes")
        onClicked: toolbar.resetClicked()
    }
}
