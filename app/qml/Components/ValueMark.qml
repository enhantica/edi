// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The drawn mark of a ValueBadge (edi ADR-0116 §8): its motif glyph at the small icon size (ADR-0127: dense inline
// indicators), in the value's colour. One text line high, as IconLine, with the glyph's drawn middle on the middle of
// a capital of the text font (edi ADR-0017 §10), so a host places it as a line of text: its top on the text line's
// top, its left where the digits end. Without a badge to show it is empty and takes no width.
Item {
    id: mark

    property ValueBadge badge: null
    property color color: EaStyle.Colors.themeForeground
    // The size of the text the mark follows.
    property real pixelSize: EaStyle.Sizes.fontPixelSize
    readonly property string icon: badge !== null ? badge.icon : ""
    // Named after its badge (`valueBadge.<kind>.glyph`): the demo run's badge check reads the drawn mark's rectangle.
    objectName: badge !== null && badge.shown ? badge.objectName + ".glyph" : ""

    visible: icon !== ""
    // Its room, hidden or not: a host hides the mark beside the text being edited without moving the digits.
    implicitWidth: icon !== "" ? glyph.implicitWidth : 0
    implicitHeight: textMetrics.height
    // The centre line, from the top: the text baseline, less half a capital's height.
    readonly property real centreY: textMetrics.ascent + capital.tightBoundingRect.y + capital.tightBoundingRect.height / 2

    // What a host that keeps the mark while its text is edited leaves between the two, so the cursor at the text's end
    // never covers the mark.
    readonly property int cursorWidth: 2

    // Where a text input's one line begins, from its top, by its vertical alignment: the mark's `y` in such a host.
    function lineTop(host: TextInput): real {
        const free = host.height - host.topPadding - host.bottomPadding - host.contentHeight;
        return host.topPadding + (host.verticalAlignment === TextInput.AlignTop ? 0 : host.verticalAlignment === TextInput.AlignBottom ? free : free / 2);
    }
    // Where its text ends, by its horizontal alignment: the mark's `x`. The host keeps the mark's width in its right
    // padding, so its text is laid out in the room the mark leaves and the two together sit where the text alone did. A text
    // wider than that room is cut there, and the mark still stands whole.
    function textEnd(host: TextInput): real {
        const room = host.width - host.leftPadding - host.rightPadding;
        const start = host.effectiveHorizontalAlignment === TextInput.AlignLeft ? 0 : host.effectiveHorizontalAlignment === TextInput.AlignRight ? room - host.contentWidth : (room - host.contentWidth) / 2;
        return host.leftPadding + Math.min(room, start + host.contentWidth);
    }

    FontMetrics {
        id: textMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: mark.pixelSize
    }
    TextMetrics {
        id: capital
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: mark.pixelSize
        text: "H"
    }

    EaElements.Label {
        id: glyph

        // The drawn glyph's middle, from the label's top (none measured: its baseline).
        readonly property real inkMiddle: ink.tightBoundingRect.height > 0 ? baselineOffset + ink.tightBoundingRect.y + ink.tightBoundingRect.height / 2 : baselineOffset

        // Asked for where it is drawn, not kept in a property: a kept one was seen to be undefined here.
        font.family: EaStyle.Fonts.icon(mark.icon).family
        font.styleName: EaStyle.Fonts.icon(mark.icon).style
        font.pixelSize: EaStyle.Sizes.smallIconPixelSize
        color: mark.color
        text: mark.icon === "" ? "" : EaStyle.Fonts.icon(mark.icon).text
        y: mark.centreY - inkMiddle

        TextMetrics {
            id: ink
            font: glyph.font
            text: glyph.text
        }
    }
}
