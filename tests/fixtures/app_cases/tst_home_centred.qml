// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import EasyApplication.Gui.Style as EaStyle

import edi.app

// Home's block, from the top of the logo to the bottom of the last link row, is centred in the page area between
// the app bar and the window's bottom edge (or the status bar's top when it is shown), in both themes, with or
// without the Home status bar; decorations never move it.
TestCase {
    name: "HomeCentred"
    when: windowShown

    property var window: null
    property bool sampling: false
    property var samples: []

    FrameAnimation {
        running: sampling
        onTriggered: samples.push(sampleLogo())
    }

    function initTestCase() {
        failOnWarning(/qml|QML|\.js:/);
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        window.width = 1280;
        window.height = 768;
        window.visible = true;
        AppState.open(AppState.Page.Home);
    }
    function cleanupTestCase() {
        window.destroy();
    }

    function rect(item) {
        const p = item.mapToItem(null, 0, 0);
        return {
            "top": p.y,
            "bottom": p.y + item.height
        };
    }
    // The page area's top and bottom and the block's, in window pixels.
    function measure() {
        const appBar = findChild(window, "appBar");
        const statusBar = findChild(window, "statusBar");
        const mark = findChild(findChild(window, "workflow.home.mainContent"), "wordmark.mark");
        const lastLeft = findChild(window, "home.cite");
        const lastRight = findChild(window, "home.about");
        verify(appBar && statusBar && mark && lastLeft && lastRight, "Home's items are found");
        const top = rect(appBar).bottom;
        const bottom = statusBar.visible ? rect(statusBar).top : window.contentItem.height;
        const blockTop = rect(mark).top;
        const blockBottom = Math.max(rect(lastLeft).bottom, rect(lastRight).bottom);
        return {
            "page": (top + bottom) / 2,
            "block": (blockTop + blockBottom) / 2,
            "text": `page ${top}-${bottom}, block ${blockTop}-${blockBottom}`
        };
    }

    function test_centred_data() {
        return [
            {
                "tag": "light",
                "dark": false,
                "statusBar": false
            },
            {
                "tag": "dark",
                "dark": true,
                "statusBar": false
            },
            {
                "tag": "light with the Home status bar",
                "dark": false,
                "statusBar": true
            },
            {
                "tag": "dark with the Home status bar",
                "dark": true,
                "statusBar": true
            }
        ];
    }
    function test_centred(data) {
        EaStyle.Colors.theme = data.dark ? 1 : 0;
        // Shown on Home for a tutorial or an update; here set directly, so the cases with it run last.
        const statusBar = findChild(window, "statusBar");
        const home = findChild(window, "workflow.home.mainContent");
        statusBar.visible = data.statusBar;
        home.statusBarShown = data.statusBar;
        compare(statusBar.visible, data.statusBar);
        // The bar slides in, so the measure settles within a short time.
        let m = null;
        tryVerify(() => {
            m = measure();
            return Math.abs(m.block - m.page) <= 1;
        }, 3000, "the block is centred in the page area");
        verify(m.text !== "", m.text);
        statusBar.visible = Qt.binding(() => !statusBar.onHome || statusBar.homeContentsShown);
        home.statusBarShown = Qt.binding(() => statusBar.homeContentsShown);
    }

    function sampleLogo() {
        const home = findChild(window, "workflow.home.mainContent");
        const mark = home.wordmark.markItem;
        // A season may draw in two parts, one behind the mark and the name and one in front of them.
        const parts = home.wordmark.children.filter(child => child instanceof Loader && child.sourceComponent !== null);
        const position = mark.mapToItem(null, 0, 0);
        return {
            x: position.x,
            y: position.y,
            right: position.x + mark.width,
            parts: parts.length,
            decorated: parts.length > 0 && parts.every(part => !!part.item?.visible)
        };
    }

    function test_start_preserves_the_logo_and_decoration_data() {
        return [
            {
                tag: "December's hat",
                effect: "cuff-flex",
                parts: 1
            },
            {
                tag: "January's snow",
                effect: "snow-bank",
                parts: 2
            }
        ];
    }
    function test_start_preserves_the_logo_and_decoration(row) {
        const home = findChild(window, "workflow.home.mainContent");
        const start = findChild(home, "home.start");
        const statusBar = findChild(window, "statusBar");
        AppState.open(AppState.Page.Home);
        tryVerify(() => home.onHome && !statusBar.visible && start.visible && Math.abs(home.mapToItem(null, 0, 0).x) < 0.5, 5000, "Home is shown and no longer slides in");
        home.idleEffect = row.effect;
        tryVerify(() => sampleLogo().decorated, 5000, "the logo wears " + row.tag);
        const initial = sampleLogo();
        compare(initial.parts, row.parts, "every part of the decoration is there");
        samples = [];
        sampling = true;
        mouseClick(start);
        const first = sampleLogo();
        tryVerify(() => statusBar.visible && samples.length >= 3);
        sampling = false;

        verify(Math.abs(first.y - initial.y) <= 1, "Start moved the logo vertically before the slide");
        verify(first.decorated, "Start removed the decoration before the slide");
        for (const frame of samples.filter(frame => frame.right > 0)) {
            verify(Math.abs(frame.y - initial.y) <= 1, "the logo moved vertically during the slide");
            verify(frame.decorated, "the logo lost its decoration during the slide");
            compare(frame.parts, row.parts, "the logo keeps every part of its decoration during the slide");
        }
        tryVerify(() => sampleLogo().x < initial.x - 1, 1500, "Home slid left");
    }
}
