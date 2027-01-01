// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle

// January's snow in front of the logo's mark, or behind it (ADR-0117); at the mark's resting place.
Item {
    id: layer

    required property real diameter
    required property var snow  // JanuarySnow.js
    required property bool front
    property real time: snow.atRest
    property real markShift: 0

    readonly property real unit: diameter / 100

    enabled: false

    onTimeChanged: canvas.requestPaint()
    onMarkShiftChanged: canvas.requestPaint()

    Canvas {
        id: canvas

        readonly property bool dark: EaStyle.Colors.isDarkPalette

        x: layer.snow.bounds.left * layer.unit
        y: layer.snow.bounds.top * layer.unit
        width: Math.ceil(layer.snow.bounds.width * layer.unit)
        height: Math.ceil(layer.snow.bounds.height * layer.unit)
        onDarkChanged: requestPaint()
        onPaint: {
            const context = getContext("2d");
            context.reset();
            context.scale(layer.unit, layer.unit);
            context.translate(-layer.snow.bounds.left, -layer.snow.bounds.top);
            layer.snow.paint(context, layer.time, layer.front, dark, layer.markShift);
        }
    }
}
