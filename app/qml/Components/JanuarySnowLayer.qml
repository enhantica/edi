// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle

// January's snow in front of the logo's mark, or behind it (ADR-0117); at the mark's resting place.
Item {
    id: bank

    required property real diameter
    required property var snow  // JanuarySnow.js
    required property bool front
    property real time: snow.atRest
    property real markShift: 0
    // The idle spin throws a few flakes up at the mark's foot; they rise from behind this layer's snow.
    property real turnElapsed: 0
    property int turnDuration: 0

    readonly property real unit: diameter / 100

    // The snow's colours are written as a page writes them.
    function colour(text) {
        const parts = text.startsWith("rgba") ? text.match(/[\d.]+/g).map(Number) : null;
        return parts === null ? text : Qt.rgba(parts[0] / 255, parts[1] / 255, parts[2] / 255, parts[3]);
    }

    enabled: false

    onTimeChanged: canvas.requestPaint()
    onMarkShiftChanged: canvas.requestPaint()

    Repeater {
        model: bank.turnDuration > 0 ? bank.snow.turnFlakes(bank.turnDuration, false) : []

        Rectangle {
            id: flake

            required property var modelData
            readonly property real age: bank.turnElapsed - modelData.start
            readonly property var place: visible ? modelData.place(age) : ({
                    x: 0,
                    y: 0
                })
            readonly property string edge: bank.snow.flakeEdge(modelData.size, canvas.dark)

            visible: bank.turnElapsed > 0 && age >= 0 && age <= modelData.life
            width: 2 * modelData.size * bank.unit
            height: width
            radius: width / 2
            x: place.x * bank.unit - radius
            y: place.y * bank.unit - radius
            color: bank.colour(bank.snow.flakeFill(modelData.size, canvas.dark))
            border.width: edge === "" ? 0 : 0.35 * bank.unit
            border.color: edge === "" ? "transparent" : bank.colour(edge)
            antialiasing: true
        }
    }

    Canvas {
        id: canvas

        readonly property bool dark: EaStyle.Colors.isDarkPalette

        x: bank.snow.bounds.left * bank.unit
        y: bank.snow.bounds.top * bank.unit
        width: Math.ceil(bank.snow.bounds.width * bank.unit)
        height: Math.ceil(bank.snow.bounds.height * bank.unit)
        onDarkChanged: requestPaint()
        onPaint: {
            const context = getContext("2d");
            context.reset();
            context.scale(bank.unit, bank.unit);
            context.translate(-bank.snow.bounds.left, -bank.snow.bounds.top);
            bank.snow.paint(context, bank.time, bank.front, dark, bank.markShift);
        }
    }
}
