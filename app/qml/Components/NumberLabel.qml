// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle

import edi.app

// A read-only table cell that shows a number (an s.u., a range end, a fit result). In a narrower column the same text is
// drawn smaller, never with fewer digits or in another form, and hovering shows the number in full (ADR-0017 §21).
CellLabel {
    id: label
    // A number is never cut with an ellipsis (the owner, 2026-11-22).
    elide: Text.ElideNone

    // The number as written by its rule (NumberText).
    property string number: ""
    // What hovering shows while the cell shows the number smaller: the number in full (NumberText.plainFull) where the
    // column has it, else as written.
    property string full: number
    // Set from the changes it follows rather than bound, and only once a table has sized the cell: until then the cell is
    // as wide as its own text, and following that width back to the font would loop.
    property bool sized: false
    // The size the number is drawn at with room: the font's, or the hint size for an s.u. column (ADR-0140).
    property real basePixelSize: EaStyle.Sizes.fontPixelSize
    property real displayedPixelSize: basePixelSize
    function refit() {
        if (Math.abs(width - implicitWidth) >= 0.5)
            sized = true;
        displayedPixelSize = sized ? NumberText.fittedPixelSize(number, width - leftPadding - rightPadding, metrics) : metrics.font.pixelSize;
    }
    onWidthChanged: refit()
    onLeftPaddingChanged: refit()
    onRightPaddingChanged: refit()
    onNumberChanged: refit()
    Component.onCompleted: refit()

    text: number
    readonly property real measuredNumberWidth: Math.ceil(NumberText.renderedWidth(number, metrics))
    font.pixelSize: displayedPixelSize
    // The base's tooltip shows the number in full while the cell shows it smaller.
    fullText: full
    shortened: displayedPixelSize < metrics.font.pixelSize || truncated

    FontMetrics {
        id: metrics
        font.family: label.font.family
        font.bold: label.font.bold
        font.pixelSize: label.basePixelSize
        onFontChanged: Qt.callLater(label.refit)
    }
}
