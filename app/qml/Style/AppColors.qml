// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import EasyApplication.Gui.Style as EaStyle

import edi.app

// The colours edi gives datablocks and elements (edi ADR-0017 §8), all from the base's EaStyle tokens except
// the element colours, which are the core's element table (data/elements, Jmol or VESTA as the structure view
// shows them; edi ADR-0022 §4).
QtObject {
    id: colors

    // The hover highlight of a clickable status-bar item: the foreground at a tenth.
    readonly property color hoverHighlight: Qt.rgba(EaStyle.Colors.themeForeground.r, EaStyle.Colors.themeForeground.g, EaStyle.Colors.themeForeground.b, 0.1)

    // The status bar's buttons (the owner, 2026-10-26): the fit status, Reset and Follow white with a 1 px border in the
    // bar's border colour in light mode, black with a border just off the bar's background in dark mode; the Fit button
    // black in light mode and white in dark mode while it can act, the accent on hover.
    readonly property color statusButtonBackground: EaStyle.Colors.isDarkPalette ? "#000000" : "#ffffff"
    readonly property color statusButtonBorder: EaStyle.Colors.isDarkPalette ? "#3c3c3c" : EaStyle.Colors.appBarBorder
    readonly property color fitButtonBackground: EaStyle.Colors.isDarkPalette ? "#ffffff" : "#000000"
    readonly property color fitButtonForeground: EaStyle.Colors.isDarkPalette ? EaStyle.Colors.lightText.primary : EaStyle.Colors.darkText.primary
    // The tutorial callout, a soft amber in both themes, never the blue accent: its fill; its border, pointer and the
    // outline round the step's control; its muted header row (section and step).
    readonly property color calloutBackground: EaStyle.Colors.isDarkPalette ? "#5E4522" : "#FFF2DC"
    readonly property color calloutBorder: EaStyle.Colors.isDarkPalette ? "#E9A23B" : "#F0A030"
    readonly property color calloutHeader: EaStyle.Colors.isDarkPalette ? "#C9A46A" : "#9A6A20"
    readonly property color calloutButtonHover: EaStyle.Colors.isDarkPalette ? "#785830" : "#F6DEB8"

    // The Text tab's `.edi` colours, as easydiffraction's coloured CIF (the owner, 2026-10-25): datablock names
    // orange, item names blue, a loop's column names green and `loop_` grey, each at least 4.5:1 on the text view's
    // background in its theme.
    readonly property color textDatablock: EaStyle.Colors.isDarkPalette ? "#F2A65A" : "#B3540B"
    readonly property color textItem: EaStyle.Colors.isDarkPalette ? "#79AEF2" : "#1C5DB8"
    readonly property color textLoopColumn: EaStyle.Colors.isDarkPalette ? "#82C886" : "#2B7A30"
    readonly property color textLoop: EaStyle.Colors.isDarkPalette ? "#A6A6A6" : "#6E6E6E"

    // Shared (edi ADR-0116): its check boxes, its values and their badges on every page and popup, indigo.
    readonly property color shared: EaStyle.Colors.isDarkPalette ? "#9FA8DA" : "#3949AB"

    // A block's colour from the figure palette (edi ADR-0038): the palette's colour at the block's position, which the
    // open project holds (a block keeps its position; a new one takes the next free). `dark` picks the dark theme's
    // colour; without it, the app's theme decides (a PDF's figure asks for the light one).
    function positioned(positions, index, dark) {
        return ApplicationInfo.appColour(0, positions, index, dark);
    }
    function structure(index, dark) {
        return ApplicationInfo.appColour(1, index, dark, undefined);
    }
    function experiment(index, dark) {
        return ApplicationInfo.appColour(2, index, dark, undefined);
    }

    // An experiment of several datasets: a grey flask that still reads as shown, at least 3:1 on the selector and
    // table rows in both themes (the owner, 2026-12-12).
    readonly property color experimentGroupIcon: EaStyle.Colors.textTitle

    // Scan files share a colour. Other dataset icons follow their measured curves.
    function dataset(index: int, project: ProjectViewModel): color {
        if (project && !project.scan) {
            const own = project.experimentColourPositions;
            if (index >= 0 && index < own.length)
                return positioned(own, index, undefined);
        }
        return EaStyle.Colors.blue;
    }

    // An experiment's flask is grey for several patterns. A single pattern supplies its curve colour.
    function experimentFlask(patterns: int, firstBlock: int, project: ProjectViewModel): color {
        return patterns > 1 ? experimentGroupIcon : dataset(firstBlock, project);
    }

    // The flask represents an experiment group or an individual dataset.
    function block(kind, index) {
        if (kind === "experiment")
            return experimentGroupIcon;
        if (kind === "dataset" || kind === "run")
            return dataset(index, Session.project);
        return ApplicationInfo.appColour(3, kind, index, undefined);
    }
    // A parameter's block icon: an experiment's in the colour of its curve, a series' bank's in its bank's colour, as the
    // selectors draw them (the owner, 2026-12-09); a scan's one experiment keeps the group's grey.
    function parameterBlock(kind, index) {
        const project = Session.project;
        if (kind === "experiment" && project && project.series)
            return block("bank", index);
        if (kind === "experiment" && project && !project.scan)
            return dataset(index, project);
        return block(kind, index);
    }

    // The structure view's colour scheme ("jmol" or "vesta"), which every table's atom icons follow too.
    readonly property string elementScheme: Session.project && Session.project.structureViewOptions ? Session.project.structureViewOptions.colorScheme : "jmol"

    // An element's colour from a type symbol: the core's element table (edi ADR-0022 §4), the colour of the
    // symbol's element ("162Dy" is Dy, "Co2+" is Co, "2H" and "D" are deuterium, coloured as H) in the
    // structure view's scheme; the minor foreground colour for an element the table does not have. Drawn flat,
    // so made readable on `backgrounds`, by default every underlay of a table cell: both alternating rows, the
    // hover tint and the page behind the table (edi ADR-0047).
    function element(typeSymbol, backgrounds) {
        return ApplicationInfo.appColour(4, typeSymbol, backgrounds, undefined);
    }
    readonly property list<color> tableUnderlays: [EaStyle.Colors.themeBackgroundHovered1, EaStyle.Colors.themeBackgroundHovered2, EaStyle.Colors.themeRowHovered, EaStyle.Colors.mainContentBackground]

    // A colour drawn flat on any of `backgrounds`, moved to 2:1 contrast on each by its lightness (edi ADR-0047).
    function readable(colour, backgrounds) {
        return ApplicationInfo.readableColour(colour, backgrounds);
    }
}
