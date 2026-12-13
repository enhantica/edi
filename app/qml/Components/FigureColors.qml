// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle

// The theme colours a figure (a pattern chart, a structure view, their legends) draws with: EasyApp's, or with
// `light` set their light-theme values whatever the app's theme, as a PDF's figures are drawn for print.
QtObject {
    property bool light: false

    readonly property bool isDarkPalette: !light && EaStyle.Colors.isDarkPalette
    // Text from the app's text roles, their light values for print (ADR-0140).
    readonly property color themeForeground: light ? EaStyle.Colors.lightText.primary : EaStyle.Colors.textPrimary
    readonly property color themeForegroundMinor: light ? EaStyle.Colors.lightText.secondary : EaStyle.Colors.textSecondary
    readonly property color themeForegroundDisabled: light ? EaStyle.Colors.lightText.disabled : EaStyle.Colors.textDisabled
    readonly property color appBorder: light ? "#ddd" : EaStyle.Colors.appBorder
    readonly property color mainContentBackgroundHalfTransparent: light ? "#E6ffffff" : EaStyle.Colors.mainContentBackgroundHalfTransparent
    readonly property color chartBackground: light ? "#fff" : EaStyle.Colors.chartBackground
    readonly property color chartAxis: light ? "#ddd" : EaStyle.Colors.chartAxis
    readonly property color chartGridLine: light ? "#eee" : EaStyle.Colors.chartGridLine
    readonly property color chartLabels: light ? "#333" : EaStyle.Colors.chartLabels
    readonly property color blue: light ? "#39abdf" : EaStyle.Colors.blue
    readonly property color red: light ? "#FF5722" : EaStyle.Colors.red
    readonly property color green: light ? EaStyle.Colors.lightText.fitted : EaStyle.Colors.green
    readonly property color grey: light ? "#666" : EaStyle.Colors.grey
    // a, b and c in red, green and blue, as crystallography draws them (the owner, 2026-11-16), lighter on dark: the
    // structure view's axes.
    readonly property color axisA: isDarkPalette ? "#ef5350" : "#d32f2f"
    readonly property color axisB: isDarkPalette ? "#66bb6a" : "#2e7d32"
    readonly property color axisC: isDarkPalette ? "#42a5f5" : "#1565c0"
}
