// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle

import edi.app

// A read-only table cell that shows a number (an s.u., a range end, a fit result). In a narrower column the number shows
// fewer digits, then two digits times a power of ten, never a smaller font (NumberText.rowValue), and hovering shows the
// number in full (ADR-0017 §21).
CellLabel {
    id: label
    // A number is never cut with an ellipsis (the owner, 2026-11-22). Any other text a file gave has no digits to lose:
    // it is cut in its middle (ADR-0103 T10), never painted over the next column.
    elide: number !== "" && wrapMode === Text.NoWrap && !NumberText.isNumber(number) ? Text.ElideMiddle : Text.ElideNone

    // The number as written by its rule (NumberText).
    property string number: ""
    readonly property string written: NumberText.clean(number)
    // What hovering shows while the cell shows the number shorter: the number in full (NumberText.plainFull) where the
    // column has it, else as written.
    property string full: number
    // A measured point's position: never fitted, as its column holds the longest one (DataTable.columnSamples).
    property bool position: false
    // Set from the changes it follows rather than bound, and only once a table has sized the cell: until then the cell is
    // as wide as its own text, and following that width back to the text would loop.
    property bool sized: false
    // The size the number is drawn at: the font's, or the hint size for an s.u. column (ADR-0140).
    property real basePixelSize: EaStyle.Sizes.fontPixelSize
    property string shownNumber: written
    function refit() {
        if (Math.abs(width - implicitWidth) >= 0.5)
            sized = true;
        shownNumber = sized && !position ? NumberText.rowValue(NumberText.numberOf(number), written, width - leftPadding - rightPadding, metrics) : written;
    }
    onWidthChanged: refit()
    onLeftPaddingChanged: refit()
    onRightPaddingChanged: refit()
    onWrittenChanged: refit()
    Component.onCompleted: refit()

    text: shownNumber
    readonly property real measuredNumberWidth: Math.ceil(NumberText.renderedWidth(written, metrics))
    font.pixelSize: basePixelSize
    // The base's tooltip shows the number in full while the cell shows it shorter: fitted to the column, or already
    // rounded by the rule that wrote it.
    fullText: full
    shortened: shownNumber !== written || truncated || rounded
    readonly property bool rounded: {
        const whole = NumberText.numberOf(full);
        return number !== "" && full !== number && isFinite(whole) && NumberText.numberOf(number) !== whole;
    }

    FontMetrics {
        id: metrics
        font.family: label.font.family
        font.bold: label.font.bold
        font.pixelSize: label.basePixelSize
        onFontChanged: Qt.callLater(label.refit)
    }
}
