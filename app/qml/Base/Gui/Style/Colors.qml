// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy with edi's text roles (ADR-0015, ADR-0140): every text takes its colour and size from
// the roles below, one value per theme.
pragma Singleton

import QtQuick
import QtQuick.Controls.Material
import QtCore

import EasyApplication.Gui.Globals as EaGlobals

QtObject {
    id: object

    // Theme
    enum Themes {
        LightTheme = 0,
        DarkTheme,
        SystemTheme
    }
    property int theme: Colors.Themes.SystemTheme
    onThemeChanged: console.debug(`App color theme: ${theme} (0 - light, 1 - dark, 2 - system)`)

    property int systemColorScheme: -1
    onSystemColorSchemeChanged: console.debug(`System color scheme: ${systemColorScheme} (0 - unknown, 1 - light, 2 - dark)`)

    property bool isDarkPalette: {
        if (theme === Colors.Themes.DarkTheme) {
            return true;
        } else if (theme === Colors.Themes.LightTheme) {
            return false;
        } else if (theme === Colors.Themes.SystemTheme) {
            if (systemColorScheme === Qt.ColorScheme.Dark) {
                return true;
            } else if (systemColorScheme === Qt.ColorScheme.Light) {
                return false;
            } else if (systemColorScheme === Qt.ColorScheme.Unknown) {
                return false;
            } else {
                return false;
            }
        } else {
            return false;
        }
    }
    onIsDarkPaletteChanged: console.debug(`Is dark palette: ${isDarkPalette}`)

    // Text roles (edi ADR-0140, the owner's option D): primary and editable values; read-only values (a field that
    // cannot be written, a selector such as Facility, Min and Max); field titles, units and placeholders; s.u. and hints;
    // status bar labels; disabled text; a fitted value; a link; text drawn on a strong colour (a correlation square), on
    // the accent (a check mark, an alert) and on a filled button in the theme's opposite shade (Send, Stop); a highlight.
    // Light and dark values side by side, so a figure drawn for print can take the light ones in any theme.
    readonly property var lightText: ({
            "primary": "#1a1a1a",
            "readOnly": "#555555",
            "title": "#858585",
            "secondary": "#696969",
            "status": "#696969",
            "disabled": "#c4c4c4",
            "fitted": "#4a7a1c",
            "link": "#0073ad",
            "onColour": "#f5f5f5",
            "onAccent": "#ffffff",
            "onFill": "#ffffff",
            "onProgress": "#000000",
            "alert": "#b52a2a",
            "highlight": "#FF5722"
        })
    readonly property var darkText: ({
            "primary": "#f2f2f2",
            "readOnly": "#cccccc",
            "title": "#8f8f8f",
            "secondary": "#b1b1b1",
            "status": "#b1b1b1",
            "disabled": "#5a5a5a",
            "fitted": "#c5e1a5",
            "link": "#4ec1ef",
            "onColour": "#f5f5f5",
            "onAccent": "#ffffff",
            "onFill": "#000000",
            "onProgress": "#000000",
            "alert": "#ff9b9b",
            "highlight": "#FFAB91"
        })
    readonly property var textRoles: isDarkPalette ? darkText : lightText
    property color textPrimary: textRoles.primary
    property color textEditable: textRoles.primary
    property color textReadOnly: textRoles.readOnly
    property color textTitle: textRoles.title
    // Units read as secondary text, with notes and status lines (the owner, 2026-12-21).
    property color textUnits: textRoles.secondary
    property color textPlaceholder: textRoles.title
    property color textSecondary: textRoles.secondary
    property color textStatus: textRoles.status
    property color textDisabled: textRoles.disabled
    property color textFitted: textRoles.fitted
    property color textLink: textRoles.link
    property color textOnColour: textRoles.onColour
    property color textOnAccent: textRoles.onAccent
    property color textOnFill: textRoles.onFill
    property color textOnProgress: textRoles.onProgress
    property color textAlert: textRoles.alert
    // The roles' sizes are EaStyle.Sizes.textPixelSize and textMinorPixelSize.

    property color themeAccent: isDarkPalette ? "#4ec1ef" : "#00a3e3"
    property color themeAccentMinor: isDarkPalette ? "#4d9dbd" : "#8ad6ed"
    property color themePrimary: isDarkPalette ? "#111" : "#bbb"

    property color themeBackground: isDarkPalette ? "#303030" : "#e9e9e9"
    property color themeBackgroundDisabled: isDarkPalette ? "#333" : "#e9e9e9"
    property color themeBackgroundHovered1: isDarkPalette ? "#353535" : "#fefefe"
    property color themeBackgroundHovered2: isDarkPalette ? "#3a3a3a" : "#f7f7f7"

    property color themeForeground: textPrimary
    property color themeForegroundMinor: textSecondary
    property color themeForegroundDisabled: textDisabled
    property color themeForegroundHovered: themeAccent
    property color themeForegroundHighlight: textRoles.highlight

    property color themeRowWaiting: isDarkPalette ? "#46402f" : "#FFF7E5"  // typed, not applied yet
    property color themeRowRefused: isDarkPalette ? "#4a3431" : "#FDECEB"  // could not be applied
    property color themeRowHovered: isDarkPalette ? "#394247" : "#E6F5FC"
    property color themeRowHighlight: isDarkPalette ? "#3A484F" : "#DCF0FA"
    property color themeRowHighlightHovered: isDarkPalette ? "#3E5059" : "#C9E6F5"

    // Application window
    property color appBorder: isDarkPalette ? "#292929" : "#ddd"

    // Application bar (on top of the application window)
    property color appBarBackground: themeBackground
    property color appBarForeground: textPrimary
    property color appBarBorder: isDarkPalette ? "#2e2e2e" : "#d6d6d6"

    property color appBarButtonBackground: "transparent"
    property color appBarButtonBackgroundDisabled: "transparent"
    property color appBarButtonBackgroundHovered: isDarkPalette ? "#20666666" : "#15666666" // temporary disable because of problems with RemoteController if parent: Overlay.overlay !?
    property color appBarButtonBackgroundPressed: isDarkPalette ? "#50666666" : "#25666666"
    property color appBarButtonForeground: textReadOnly

    property color appBarComboBoxBackground: isDarkPalette ? "#10666666" : "#70ffffff"
    property color appBarComboBoxBackgroundHovered: isDarkPalette ? "#50666666" : "#bbffffff"
    property color appBarComboBoxBackgroundPressed: isDarkPalette ? "#90666666" : "#ffffffff"
    property color appBarComboBoxBorder: isDarkPalette ? Qt.darker(appBarBackground, 1.1) : Qt.darker(appBarBackground, 1.05)

    // Check box: an enabled box has the app's border; a disabled one a translucent black border and mark, fainter
    // than that on both shades of a table's alternating rows
    property color checkBoxBorder: appBarComboBoxBorder
    property color checkBoxBorderDisabled: isDarkPalette ? Qt.rgba(0, 0, 0, 0.12) : Qt.rgba(0, 0, 0, 0.08)

    // Content
    property color contentBackground: isDarkPalette ? "#3a3a3a" : "#f4f4f4"
    property color mainContentBackground: isDarkPalette ? "#444" : "#fff"
    property color mainContentBackgroundHalfTransparent: isDarkPalette ? "#E6444444" : "#E6ffffff"

    // SideBar
    property color sideBarButtonBackground: appBarBackground
    property color sideBarButtonBackgroundHovered: isDarkPalette ? "#50666666" : "#e0e0e0"
    property color sideBarButtonBackgroundPressed: isDarkPalette ? "#50666666" : "#ccc"
    property color sideBarButtonForeground: textReadOnly

    // Status bar
    property color statusBarBackground: appBarBackground
    property color statusBarTextForeground: textStatus
    property color statusBarIconForeground: isDarkPalette ? "#666" : "#999"

    // Dialogs
    property color dialogBackground: contentBackground//themeBackground
    property color dialogOutsideBackground: isDarkPalette ? "#80000000" : "#80ffffff"
    property color dialogForeground: themeForeground

    // TextView
    property color textViewForeground: themeForeground
    property color textViewForegroundDisabled: themeForegroundDisabled
    property color textViewBackground: themeBackgroundHovered1
    property color textViewBackgroundDisabled: themeBackgroundHovered2

    // Text
    property color link: textLink
    property color linkHovered: isDarkPalette ? Qt.darker(textLink, 1.1) : Qt.lighter(textLink, 1.15)

    // Charts
    //property var chartForegrounds: ['#00a3e3', '#ff7f50', '#6b8e23']
    property var chartForegrounds: isDarkPalette ? ['#EF9A9A', '#B0BEC5', '#C5E1A5'] : ['#F44336', '#607D8B', '#8BC34A']  // red (M), blue grey (M), light green (M)
    property var chartForegroundsExtra: isDarkPalette ? ['#FFCC80', '#A5D6A7', '#81D4FA', '#BCAAA4'] : ['#FF9800', '#4CAF50', '#03A9F4', '#795548']  // orange (M), green (M), light blue (M), brown
    property var models: isDarkPalette ? ['#FFCC80', '#80CBC4', '#F48FB1'] : ['#FF9800', '#009688', '#E91E63']  // orange (M), teal (M), pink (M)
    property color chartForeground: themeForeground
    property color chartBackground: mainContentBackground
    property color chartPlotAreaBackground: mainContentBackground
    property color chartAxis: isDarkPalette ? "#2a2a2a" : "#ddd"
    property color chartGridLine: isDarkPalette ? "#3a3a3a" : "#eee"
    property color chartMinorGridLine: themeBackground
    property color chartLabels: chartForeground
    property color chartLine: "coral"

    // Table
    property color tableHighlight: isDarkPalette ? "#204ec1ef" : "#2000a3e3"

    // ToolTip
    property color toolTipBackground: mainContentBackground
    property color toolTipBorder: appBarBorder

    // Colors
    property color blue: isDarkPalette ? '#81D4FA' : '#39abdf'
    property color red: isDarkPalette ? '#FFAB91' : '#FF5722'
    property color green: textFitted  // the one green (the owner, 2026-10-22), the fitted text role
    property color grey: isDarkPalette ? "#222" : "#666"
    property color orange: isDarkPalette ? '#FFCC80' : '#FF9800'

    // Persistent settings

    property var settings: Settings {
        location: EaGlobals.Vars.settingsFile // Gives WASM error on run
        category: 'Preferences.Appearance'
        property alias theme: object.theme
    }
}
