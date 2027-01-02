// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Window

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// One tag as every list and table draws it: its icon, if any, and its label in the tag's colour, slightly rounded, with
// a soft border in that colour. A family's default option is tinted with it, any other option is plain (the owner,
// 2026-12-08). The online sources' kinds use it too.
Rectangle {
    id: chip

    property string label: ""
    property string icon: ""
    property color ink: EaStyle.Colors.themeForeground
    property bool outlined: false

    radius: 3
    // Opaque, so a hovered or current row under the chip keeps its text's contrast: white in light, a dark grey in dark,
    // each tone then at least 4.9:1 against its text.
    readonly property color base: EaStyle.Colors.isDarkPalette ? "#262626" : "#ffffff"
    color: outlined ? base : Qt.tint(base, Qt.rgba(ink.r, ink.g, ink.b, 0.13))
    border.width: 1
    border.color: Qt.rgba(ink.r, ink.g, ink.b, 0.35)
    // Whole pixels, so what follows a chip (a caret, the next chip) is drawn sharp, not between two pixels.
    width: Math.ceil(content.implicitWidth + 2 * AppSizes.fieldSpacing)
    height: Math.round(EaStyle.Sizes.fontPixelSize * 1.65)

    // A tie goes up the screen: the renderer draws a glyph about half a pixel lower than its metrics say. The label snaps
    // to whole pixels, the icon to device pixels; measured, that centres both at 1x and 2x.
    function snap(value, ratio) {
        return Math.ceil(value * ratio - 0.5) / ratio;
    }

    // The icon and the label side by side, each centred on the chip's middle by what it draws, not by its text box:
    // the icon by its glyph, the label by its capital height. Centred by its x-height it looked too high, since most
    // labels have tall letters (the owner, 2026-12-08). Both sit on the label's real baseline.
    Item {
        id: content

        anchors.horizontalCenter: parent.horizontalCenter
        height: parent.height
        // By the icon's text, not its visibility: a chip measured out of sight (TagRowsWidth) is as wide as one drawn.
        readonly property real iconRoom: glyph.text !== "" ? glyph.implicitWidth + AppSizes.fieldSpacing / 2 : 0
        implicitWidth: iconRoom + word.implicitWidth

        EaElements.Label {
            id: glyph
            readonly property var resolvedIcon: EaStyle.Fonts.icon(chip.icon)
            visible: text !== ""
            y: chip.snap(content.height / 2 - (baselineOffset + glyphShape.tightBoundingRect.y + glyphShape.tightBoundingRect.height / 2), Screen.devicePixelRatio || 1)
            topPadding: 0
            bottomPadding: 0
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
            color: chip.ink
            text: resolvedIcon.text
            TextMetrics {
                id: glyphShape
                font: glyph.font
                text: glyph.text
            }
        }
        EaElements.Label {
            id: word
            x: content.iconRoom
            y: chip.snap(content.height / 2 - (baselineOffset - capital.tightBoundingRect.height / 2), 1)
            topPadding: 0
            bottomPadding: 0
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
            color: chip.ink
            text: chip.label
            textFormat: Text.PlainText
            TextMetrics {
                id: capital
                font: word.font
                text: "H"
            }
        }
    }
}
