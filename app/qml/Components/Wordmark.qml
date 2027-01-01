// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The easydiffraction wordmark as the official logo lays it out (easyscience/assets-branding,
// easydiffraction/source/EasyDiffraction-logo_lightmode_wfont.svg): the logo mark, and beside it "easy" over
// "diffraction" in Baloo 2. Every measure follows the mark's visible diameter by that SVG's proportions. The
// SVG asks "easy" for weight 300, which Baloo 2 does not have (its weights start at 400), so "easy" draws in
// Regular, as the SVG itself does, and "diffraction" in SemiBold. The version is not part of it: Home and
// About set it below, centred (WordmarkWithVersion). The name stays live text, which the Home page's intro moves into
// place (HomeIntro).
Item {
    id: wordmark

    required property real markDiameter
    property string link: ""  // opened by a click on the mark, when set
    property Component idleDecoration: null
    property Component backDecoration: null  // the part of it behind the mark and the name
    property real idleCycleElapsed: 0
    readonly property int idleCycleDuration: 2500

    readonly property real nameX: markDiameter * 1.1094  // the mark, then the gap before the name
    readonly property real namePixelSize: markDiameter * 0.4309
    // Where the intro lands its words and the mark.
    readonly property Item markItem: mark
    readonly property Item prefixItem: prefix
    readonly property Item suffixItem: suffix

    // The Home page's idle spin: the fast part of the web app's loading spin (app/web/make_logo.py), twice in a row and
    // no slow part after it: six turns anticlockwise in 2.5 s, Qt's OutElastic, amplitude 1, period 0.3 (the owner, 2026-11-15).
    function spin() {
        idleSpin.restart();
    }

    implicitWidth: nameX + Math.max(prefix.implicitWidth, suffix.implicitWidth)
    implicitHeight: markDiameter

    Loader {
        width: wordmark.markDiameter
        height: width
        active: wordmark.backDecoration !== null && wordmark.opacity > 0
        enabled: false
        sourceComponent: wordmark.backDecoration
    }

    Image {
        id: mark
        objectName: "wordmark.mark"
        // App.svg's circle spans 1020 of its 1024 units, so the image is that much larger than the mark.
        width: wordmark.markDiameter * 1024 / 1020
        height: width
        x: (wordmark.markDiameter - width) / 2
        y: x
        source: Qt.resolvedUrl("../../resources/logo/App.svg")
        sourceSize: Qt.size(width, height)
        fillMode: Image.PreserveAspectFit
        antialiasing: true

        MouseArea {
            anchors.fill: parent
            enabled: wordmark.link !== ""
            cursorShape: Qt.PointingHandCursor
            onClicked: Qt.openUrlExternally(wordmark.link)
        }
    }

    Loader {
        width: wordmark.markDiameter
        height: width
        // Created once the wordmark shows: a hat built under the intro's zero opacity is not drawn after Skip.
        active: wordmark.idleDecoration !== null && wordmark.opacity > 0
        enabled: false
        sourceComponent: wordmark.idleDecoration
    }

    EaElements.Label {
        id: prefix
        x: wordmark.nameX
        y: wordmark.markDiameter * 0.3859 - baselineOffset  // the baseline, as in the SVG
        // Each face by the family its own loader registered and by its style (ADR-0015 §10).
        font.family: EaStyle.Fonts.baloo2Regular.name
        font.styleName: "Regular"
        font.pixelSize: wordmark.namePixelSize
        text: ApplicationInfo.namePrefixForLogo
    }

    EaElements.Label {
        id: suffix
        x: wordmark.nameX
        y: wordmark.markDiameter * 0.8198 - baselineOffset
        font.family: EaStyle.Fonts.baloo2SemiBold.name
        font.styleName: "SemiBold"
        font.pixelSize: wordmark.namePixelSize
        text: ApplicationInfo.nameSuffixForLogo
    }

    ParallelAnimation {
        id: idleSpin

        loops: 2
        onRunningChanged: {
            if (!running)
                wordmark.idleCycleElapsed = 0;
        }

        RotationAnimator {
            target: mark
            from: 0
            to: -360 * 6
            duration: wordmark.idleCycleDuration
            easing.type: Easing.OutElastic
            easing.amplitude: 1
            easing.period: 0.3
        }
        NumberAnimation {
            target: wordmark
            property: "idleCycleElapsed"
            from: 0
            to: wordmark.idleCycleDuration
            duration: wordmark.idleDecoration ? wordmark.idleCycleDuration : 0
        }
    }
}
