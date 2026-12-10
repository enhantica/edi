// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle

import edi.app

// A read-only table cell that shows a number (an s.u., a range end, a fit result). When the number's text does not
// fit the cell it is shown in scientific notation with the same significant digits, and hovering shows it in full
// (NumberText.fitted; the owner, 2026-10-22), so no number is cut short.
CellLabel {
    id: label
    // A number is fitted (fewer digits, then ×10ⁿ), never cut with an ellipsis (the owner, 2026-11-22).
    elide: Text.ElideNone

    // The number as written by its rule (NumberText), before it is fitted to the cell, and the shorter form the cell
    // shows when that does not fit (its scientific notation, unless the column gives another: an s.u.'s own).
    property string number: ""
    // Keep an exact token, such as a paired s.u., by scaling the font to fit it.
    property bool fitDigits: false
    property string narrow: fitDigits ? number : NumberText.compact(number)
    // What hovering shows when the cell shows the number shorter: the number in full (NumberText.plainFull) where the
    // column has it, else as written.
    property string full: number
    // What the cell shows: the number, or the shorter form where its column is narrower. Set from the changes it
    // follows rather than bound, and only once a table has sized the cell: until then the cell is as wide as its own
    // text, and following that width back to the text would loop (as ParameterCell does).
    property string shown: number
    // Once sized it stays so: the shorter form can be just as wide as the cell.
    property bool sized: false
    property real displayedPixelSize: EaStyle.Sizes.fontPixelSize
    function refit() {
        if (Math.abs(width - implicitWidth) >= 0.5)
            sized = true;
        const available = width - leftPadding - rightPadding;
        shown = sized && !fitDigits ? NumberText.fitted(number, available, metrics, narrow) : number;
        displayedPixelSize = sized && (fitDigits || shown.includes("×10")) ? NumberText.fittedPixelSize(shown, available, metrics) : EaStyle.Sizes.fontPixelSize;
    }
    onWidthChanged: refit()
    onLeftPaddingChanged: refit()
    onRightPaddingChanged: refit()
    onNumberChanged: refit()
    onNarrowChanged: refit()
    onFitDigitsChanged: refit()
    Component.onCompleted: refit()

    text: shown
    readonly property real measuredNumberWidth: Math.ceil(Math.max(NumberText.renderedWidth(number, metrics), NumberText.renderedWidth(narrow, metrics)))
    font.pixelSize: displayedPixelSize
    // The base's tooltip shows the number in full while the cell shows it shorter or elided.
    fullText: full
    shortened: shown !== number || displayedPixelSize < EaStyle.Sizes.fontPixelSize || truncated

    FontMetrics {
        id: metrics
        font.family: label.font.family
        font.bold: label.font.bold
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        onFontChanged: Qt.callLater(label.refit)
    }
}
