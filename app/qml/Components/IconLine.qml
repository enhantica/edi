// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// One line of icons and text on one visual centre line (edi ADR-0017 §10): every place an icon precedes a name
// draws it through this, so icon and name cannot sit at different heights. The text pieces share the line's
// baseline; each icon is placed so the middle of its drawn glyph lies on the middle of a capital's height of
// the text — not on the icon font's own baseline or box, whose metrics differ from the text font's and draw
// the icon high. The line is one text line high whatever it holds, so an icon alone (a table's colour column)
// centred in a cell sits where the centred text of the next cell has its centre line.
Item {
    id: line

    // The pieces, in order: {icon: <icon reference>, color, slot, ring}, {text, color, bold, elides, rich, factors}
    // or {mark, color, width}, or {chip, fixed}: a tag chip (TagChip; chip holds label, glyph, light, dark, outlined)
    // `fixed` pixels wide; any piece with `fixed` takes that width; a piece without a colour takes `textColor`, an icon with `slot` is one icon wide, drawn or not
    // (a fit-outcome column), and one with `ring` is drawn as a hollow circle of the icons' size (FitOutcomes' "Not
    // fitted"). A mark is a drawn shape, never a character, so it looks the same on every platform (edi ADR-0033):
    // "line" a horizontal line `width` pixels thick, "dash" two dashes of one, "tick" a vertical one. A `rich`
    // piece's text is styled text (coloured spans in one label, spaced as the text itself).
    property var segments: []
    property bool iconsOnly: false
    property real pixelSize: EaStyle.Sizes.fontPixelSize
    readonly property int iconPixelSize: EaStyle.Sizes.mediumIconPixelSize
    property color textColor: EaStyle.Colors.themeForeground
    // False for a line whose pieces take another item's colours in place: they change at once.
    property bool colourFades: true
    property real spacing: pixelSize * 0.5
    // A width the line must not exceed (0: none): the piece marked `elides`, else the last, is then elided, by
    // `elide`.
    property real maximumWidth: 0
    property int elide: Text.ElideRight
    // The least the elided text keeps (0: no least): leading icons give way first, so a short room still shows the
    // start of the name and its ellipsis rather than icons alone.
    property real minimumTextWidth: 0
    // The leading icons that give way, and the width they leave: {count, width}.
    readonly property var dropped: {
        let count = 0;
        let width = 0;
        const shown = built >= 0 ? pieces.count : 0;
        // A short name that fits keeps every icon.
        const elidedPiece = elidedIndex >= 0 && elidedIndex < shown ? pieces.itemAt(elidedIndex) : null;
        const least = Math.min(minimumTextWidth, elidedPiece ? elidedPiece.implicitWidth : 0);
        for (let index = 0; maximumWidth > 0 && index < shown && index < elidedIndex && maximumWidth - otherWidth + width < least; ++index) {
            if (segments[index]?.icon === undefined)
                continue;
            const piece = pieces.itemAt(index);
            width += (piece ? piece.implicitWidth : 0) + spacing;
            count = index + 1;
        }
        return {
            "count": count,
            "width": width
        };
    }
    // The whole line uncut, which a table fits its column to.
    readonly property real fullWidth: built >= 0 && elidedIndex >= 0 && elidedIndex < pieces.count && pieces.itemAt(elidedIndex) ? otherWidth + pieces.itemAt(elidedIndex).implicitWidth : row.implicitWidth
    readonly property real leadingIconWidth: built >= 0 && segments[0]?.icon !== undefined ? pieces.itemAt(0)?.implicitWidth ?? 0 : 0
    // The piece that gives way when the line is too long.
    readonly property int elidedIndex: ApplicationInfo.iconElidedIndex()
    // A piece's width uncut. otherWidth sums these, never the pieces' `width`, so the elided piece's cut cannot feed
    // back into the room it is given while the segments change.
    function naturalWidth(segment, piece) {
        return ApplicationInfo.iconNaturalWidth(segment, piece);
    }
    // A slot's or a mark's set width; undefined for a text, which takes its own.
    function fixedWidth(segment) {
        return ApplicationInfo.iconFixedWidth(segment);
    }
    // The width of every other piece, with their spacing: what the elided piece leaves room for.
    // Pieces made so far: the widths read the pieces themselves, which do not exist yet when the line is first laid out.
    property int built: 0
    readonly property real otherWidth: built >= 0 ? ApplicationInfo.iconOtherWidth() : 0

    // The centre line, from the line's top: the text baseline, less half a capital's height.
    readonly property real centreY: textMetrics.ascent + capital.tightBoundingRect.y + capital.tightBoundingRect.height / 2

    implicitWidth: row.implicitWidth
    implicitHeight: textMetrics.height

    FontMetrics {
        id: textMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: line.pixelSize
    }
    TextMetrics {
        id: capital
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: line.pixelSize
        text: "H"
    }

    Row {
        id: row

        // Centred in a line given more height than one text line (a legend's row).
        y: Math.round((line.height - line.implicitHeight) / 2)
        spacing: line.spacing

        Repeater {
            id: pieces
            onItemAdded: line.built++
            // By count, so a change of a piece's text or colour updates the pieces in place; only a change of how many
            // there are makes them again.
            model: line.segments.length
            delegate: EaElements.Label {
                id: piece

                required property int index
                readonly property var modelData: line.segments[index] ?? ({})
                readonly property bool elided: line.maximumWidth > 0 && !isIcon && index === line.elidedIndex
                readonly property bool isIcon: modelData.icon !== undefined
                readonly property var resolvedIcon: EaStyle.Fonts.icon(modelData.icon ?? "")
                readonly property string fitMark: modelData.fitMark ?? ""
                readonly property string mark: modelData.mark ?? ""
                // The drawn glyph's middle, from the piece's top (none measured: its baseline).
                readonly property real inkMiddle: ink.tightBoundingRect.height > 0 ? baselineOffset + ink.tightBoundingRect.y + ink.tightBoundingRect.height / 2 : baselineOffset

                // Bold by its own loader's family and its style, never by a weight (ADR-0015 §10).
                font.family: isIcon ? resolvedIcon.family : modelData.bold ? EaStyle.Fonts.ptSansBold.name : EaStyle.Fonts.fontFamily
                font.styleName: isIcon ? resolvedIcon.style : modelData.bold ? "Bold" : ""
                font.pixelSize: isIcon ? line.iconPixelSize : line.pixelSize
                color: modelData.color ?? line.textColor
                colourFades: line.colourFades
                // A piece with `factors` writes its agreement factors with their subscripts (FactorText).
                readonly property bool factors: !isIcon && modelData.factors === true && FactorText.has(modelData.text)
                textFormat: factors ? Text.RichText : modelData.rich === true ? Text.StyledText : Text.AutoText
                // A piece past a shortened line's end reads no segment until its delegate goes: it shows nothing.
                text: isIcon ? (fitMark === "" ? resolvedIcon.text : "") : mark !== "" || modelData.chip !== undefined ? "" : factors ? FactorText.rich(modelData.text) : modelData.text ?? ""
                // A text not cut keeps its own width (undefined resets it to the implicit width), so a piece changed
                // in place never reads its own layout while it is laid out again.
                width: elided ? Math.max(0, Math.min(modelData.fixed ?? implicitWidth, line.maximumWidth - line.otherWidth + line.dropped.width)) : line.fixedWidth(modelData)
                visible: isIcon ? index >= line.dropped.count : !line.iconsOnly
                elide: elided ? line.elide : Text.ElideNone
                // Rich text (Rwp's subscript, a factor's superscript) is never elided by Qt: the cut piece is clipped
                // to its width, so it never draws over the pieces beside it (the owner, 2026-11-22).
                clip: elided
                y: isIcon ? line.centreY - inkMiddle : textMetrics.ascent - baselineOffset

                TagChip {
                    readonly property var chip: piece.modelData.chip ?? null
                    visible: chip !== null
                    y: line.centreY - piece.y - height / 2
                    ink: chip ? ((EaStyle.Colors.isDarkPalette ? chip.dark : chip.light) || EaStyle.Colors.themeForeground) : EaStyle.Colors.themeForeground
                    outlined: chip ? chip.outlined === true : false
                    icon: chip ? chip.glyph ?? "" : ""
                    label: chip ? chip.label ?? "" : ""
                }
                Rectangle {
                    readonly property real diameter: piece.fitMark === "" ? line.iconPixelSize * 0.8 : FitOutcomes.markDiameter

                    visible: piece.fitMark !== "" || piece.modelData.ring === true
                    x: (piece.width - diameter) / 2
                    y: line.centreY - piece.y - diameter / 2
                    width: diameter
                    height: diameter
                    radius: diameter / 2
                    color: "transparent"
                    border.color: piece.color
                    border.width: 1
                }

                Loader {
                    active: piece.fitMark === "partial" || piece.fitMark === "fitted"
                    width: FitOutcomes.markDiameter
                    height: width
                    x: (piece.width - width) / 2
                    y: line.centreY - piece.y - height / 2
                    sourceComponent: Canvas {
                        readonly property string shape: piece.fitMark
                        readonly property color inkColor: piece.color
                        onShapeChanged: requestPaint()
                        onInkColorChanged: requestPaint()

                        onPaint: {
                            const ctx = getContext("2d");
                            const center = width / 2;
                            const radius = center - 0.5;
                            ctx.clearRect(0, 0, width, height);
                            ctx.strokeStyle = inkColor;
                            ctx.fillStyle = inkColor;
                            ctx.lineWidth = 1;
                            if (shape === "partial") {
                                ctx.beginPath();
                                ctx.arc(center, center, radius, Math.PI / 2, Math.PI * 1.5);
                                ctx.fill();
                            } else if (shape === "fitted") {
                                ctx.beginPath();
                                ctx.moveTo(width * 0.28, height * 0.52);
                                ctx.lineTo(width * 0.45, height * 0.69);
                                ctx.lineTo(width * 0.73, height * 0.32);
                                ctx.stroke();
                            }
                        }
                    }
                }

                Rectangle {
                    readonly property real thickness: piece.modelData.width ?? 1

                    visible: piece.mark !== "" && piece.mark !== "dash"
                    width: piece.mark === "tick" ? thickness : piece.width
                    height: piece.mark === "line" ? thickness : line.pixelSize
                    x: (piece.width - width) / 2
                    y: line.centreY - piece.y - height / 2
                    color: piece.color
                }

                // A dashed series' sample: two dashes with a gap, as the series is drawn.
                Row {
                    id: dashes

                    readonly property real thickness: piece.modelData.width ?? 1

                    visible: piece.mark === "dash"
                    y: line.centreY - piece.y - thickness / 2
                    spacing: piece.width * 0.2

                    Repeater {
                        model: 2
                        delegate: Rectangle {
                            width: piece.width * 0.4
                            height: dashes.thickness
                            color: piece.color
                        }
                    }
                }

                TextMetrics {
                    id: ink
                    font: piece.font
                    text: piece.isIcon ? piece.text : ""
                }
            }
        }
    }
}
