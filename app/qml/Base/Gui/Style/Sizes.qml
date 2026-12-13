// SPDX-License-Identifier: BSD-3-Clause
// The pinned base's Style/Sizes.qml, built in its place (cmake/EdiGuiBase.cmake; ADR-0015 §10) with one change: the
// sidebar width is a plain property the app window sets, not a fixed value (and the root's id, which edi's QML lint
// asks for where a nested object calls scalePx).
pragma Singleton

import QtQuick
import edi.app
import QtQuick.Window

QtObject {
    id: sizes

    // Application window
    property int appWindowWidthVGA: scalePx(640)
    property int appWindowWidthSVGA: scalePx(800)
    property int appWindowWidthXGA: scalePx(1024)
    property int appWindowWidthWXGA: scalePx(1280)

    property int appWindowHeightVGA: scalePx(480)
    property int appWindowHeightSVGA: scalePx(600)
    property int appWindowHeightXGA: scalePx(768)
    property int appWindowHeightWXGA: scalePx(800)

    property int appWindowMinimumWidth: appWindowWidthWXGA
    property int appWindowMinimumHeight: appWindowHeightXGA

    property int appWindowWidth: Qt.platform.pluginName === "wasm" ? Screen.width : Math.min(appWindowMinimumWidth, Screen.width)
    property int appWindowHeight: Qt.platform.pluginName === "wasm" ? Screen.height : Math.min(appWindowMinimumHeight, Screen.height)

    property int appWindowX: Qt.platform.pluginName === "wasm" ? 0 : (Screen.width - appWindowWidth) * 0.5
    property int appWindowY: Qt.platform.pluginName === "wasm" ? 0 : (Screen.height - appWindowHeight) * 0.5

    // Application bar
    property int appBarHeight: Math.round(fontPixelSize * 5.5)
    property int appBarSpacing: fontPixelSize

    // Sidebar. Writable here, unlike the base's: the app window binds it so the sidebar's edge meets the Experiment
    // button's centre in the top bar (Main.qml; edi ADR-0017 §12).
    property int sideBarWidth: Math.round(fontPixelSize * 41.7)
    // Whether the sidebar sits under the main view (a narrow window; Main.qml, WorkflowPage).
    property bool sideBarBelow: false
    property int groupBoxSpacing: fontPixelSize
    property int sideBarPadding: fontPixelSize
    property int sideBarContentWidth: sideBarWidth - groupBoxSpacing - sideBarPadding
    property int sideBarButtonHeight: Math.round(fontPixelSize * 2.75)

    // Sidebar Table
    property int tableColumnSpacing: Math.round(fontPixelSize * 0.25)  // Math.round(fontPixelSize * 0.5)
    property int tableRowHeight: Math.round(fontPixelSize * 2.75)
    property int tableMaxRowCountShow: 5
    property int tableHighlightMoveDuration: 100

    // ListView columnWidths sentinels.
    // Use as entries in ListView.columnWidths instead of literal magic numbers.
    //   tableColumnAuto (0) — fit header label's text width plus autoColumnPadding.
    //                         Resolved by ListView from ListViewHeader child implicitWidth.
    //                         Falls back to tableColumnFlex behaviour if no header is set.
    //   tableColumnFlex (-1) — fill remaining row width. Multiple flex columns split evenly.
    // Positive values are taken as fixed pixel widths.
    readonly property int tableColumnAuto: 0
    readonly property int tableColumnFlex: -1

    // Status bar
    property int statusBarHeight: tabBarHeight
    property int statusBarSpacing: fontPixelSize

    // Tabbar
    property int tabBarHeight: Math.round(fontPixelSize * 3)

    // Dialogs
    property int dialogElevation: Math.round(fontPixelSize * 2)

    // ComboBox
    property int comboBoxHeight: Math.round(fontPixelSize * 2.5)

    // Buttons
    property int buttonHeight: Math.round(fontPixelSize * 2.0)
    property int toolButtonHeight: Math.round(fontPixelSize * 2.5)

    // Touch
    property int touchSize: Math.round(fontPixelSize * 2.0)

    // Fonts
    //property int fontPixelSize: scalePx(14) //scalePx(Qt.application.font.pixelSize)
    property Text _text: Text {
        font.pixelSize: sizes.scalePx(14)
    }
    property int fontPointSize: _text.font.pointSize
    property int fontPixelSize: _text.font.pixelSize
    // The text roles' sizes (ADR-0140, beside their colours in Colors): primary, editable, read-only and status text at
    // the font's size (14 px); titles, units, placeholders, s.u. and hints one size smaller (13 px).
    readonly property int textPixelSize: fontPixelSize
    readonly property int textMinorPixelSize: Math.round(fontPixelSize * 0.9)
    readonly property int smallIconPixelSize: Math.round(fontPixelSize * 0.85)
    readonly property int mediumIconPixelSize: Math.round(fontPixelSize * 1.375)
    readonly property int largeIconPixelSize: Math.round(fontPixelSize * 1.8)

    // Border
    readonly property int borderThickness: 1

    // Tooltips
    property int tooltipHeight: Math.round(fontPixelSize * 2)

    // Scales
    property int defaultScale: 100

    // Charts
    property int measuredLineWidth: 1
    property int calculatedLineWidth: 2
    property int measuredScatterSize: 5

    // Functions
    function scalePx(size) {
        return ApplicationInfo.styleScalePx(size);
    }
}
