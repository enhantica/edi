// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// One tag as the Examples and Tutorials lists draw it: its icon, if any, and its label in the tag's colour on a light
// tint of it, slightly rounded; outlined in that colour instead when it is not its family's default option (the owner,
// 2026-12-07). The online sources' kinds use it too.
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
    color: outlined ? base : Qt.tint(base, Qt.rgba(ink.r, ink.g, ink.b, 0.10))
    border.width: outlined ? 1 : 0
    border.color: ink
    // Whole pixels, so what follows a chip (a caret, the next chip) is drawn sharp, not between two pixels.
    width: Math.ceil(content.implicitWidth + 2 * AppSizes.fieldSpacing)
    height: EaStyle.Sizes.fontPixelSize * 1.65

    // The icon and the label side by side, each centred on the chip's middle by what it draws, not by its text box:
    // the icon by its glyph, the label by its x-height, which sat it lower than the icon (the owner, 2026-12-08).
    Item {
        id: content

        anchors.horizontalCenter: parent.horizontalCenter
        height: parent.height
        implicitWidth: (glyph.visible ? glyph.implicitWidth + AppSizes.fieldSpacing / 2 : 0) + word.implicitWidth

        EaElements.Label {
            id: glyph
            readonly property var resolvedIcon: EaStyle.Fonts.icon(chip.icon)
            visible: text !== ""
            y: Math.round(content.height / 2 - (glyphMetrics.ascent + glyphShape.tightBoundingRect.y + glyphShape.tightBoundingRect.height / 2))
            topPadding: 0
            bottomPadding: 0
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
            color: chip.ink
            text: resolvedIcon.text
            FontMetrics {
                id: glyphMetrics
                font: glyph.font
            }
            TextMetrics {
                id: glyphShape
                font: glyph.font
                text: glyph.text
            }
        }
        EaElements.Label {
            id: word
            x: glyph.visible ? glyph.implicitWidth + AppSizes.fieldSpacing / 2 : 0
            y: Math.round(content.height / 2 - (textMetrics.ascent - textMetrics.xHeight / 2))
            topPadding: 0
            bottomPadding: 0
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
            color: chip.ink
            text: chip.label
            FontMetrics {
                id: textMetrics
                font: word.font
            }
        }
    }
}
