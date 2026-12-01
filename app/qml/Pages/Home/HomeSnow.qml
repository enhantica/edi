// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Shapes

import EasyApplication.Gui.Style as EaStyle

Item {
    id: snow

    required property Item homeContent
    required property bool falling

    readonly property color flakeColor: EaStyle.Colors.isDarkPalette ? "#d6eaf5" : "#60879d"
    readonly property var flakes: makeFlakes()
    property real elapsed: 0

    enabled: false
    clip: true

    function makeFlakes() {
        const count = 22;
        const result = [];
        for (let index = 0; index < count; ++index) {
            const spread = Math.random() * 0.45;
            result.push({
                lane: index % 2 ? 0.96 - spread : 0.04 + spread,
                phase: (index + Math.random()) / count,
                speed: 0.085 + Math.random() * 0.035,
                radius: 2.25 * (0.56 + Math.random() * 0.5),
                strength: 0.4 * (0.6 + Math.random() * 0.4),
                angle: Math.random() * Math.PI
            });
        }
        return result;
    }

    function fade(start, end, value) {
        const t = Math.max(0, Math.min(1, (value - start) / (end - start)));
        return t * t * (3 - 2 * t);
    }

    // Keep moving marks away from the links and wordmark even when Home is resized.
    function contentClearance(x, y) {
        const left = homeContent.x;
        const right = left + homeContent.width;
        const top = homeContent.y;
        const bottom = top + homeContent.height;
        const outsideX = Math.max(left - x, x - right);
        const outsideY = Math.max(top - y, y - bottom);
        return fade(3, 21, Math.max(outsideX, outsideY));
    }

    Timer {
        interval: 42
        repeat: true
        running: snow.falling
        onTriggered: snow.elapsed += interval / 1000
    }

    Repeater {
        model: snow.flakes

        Shape {
            id: flake

            required property var modelData
            readonly property real progress: (modelData.phase + snow.elapsed * modelData.speed) % 1
            readonly property real radius: modelData.radius

            x: snow.width * (modelData.lane + 0.009 * Math.sin(progress * Math.PI * 2 + modelData.angle))
            y: -4 + (snow.height + 8) * progress * 0.43
            opacity: modelData.strength * snow.contentClearance(x, y) * snow.fade(0, 0.13, progress) * (1 - snow.fade(0.55, 1, progress))
            visible: opacity > 0.01
            transformOrigin: Item.TopLeft
            scale: radius
            rotation: (modelData.angle + progress * 0.66) * 180 / Math.PI

            ShapePath {
                strokeColor: snow.flakeColor
                fillColor: "transparent"
                strokeWidth: 0.72 / flake.radius
                capStyle: ShapePath.RoundCap
                PathSvg {
                    path: "M-1 0 H1 M-.5 -.866 L.5 .866 M-.5 .866 L.5 -.866"
                }
            }
        }
    }
}
