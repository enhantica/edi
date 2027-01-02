// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import "UiInteraction.js" as Ui

// While the sidebar, the chat or a tutorial's card moves, the app takes no press (ADR-0103 W7). The shared press
// helpers wait for that, as a user does.
TestCase {
    id: test
    name: "PressesAtRest"
    when: windowShown
    property var app
    property var seen: []
    Component {
        id: application
        Main {}
    }

    function init() {
        Session.closeProject();
        AppState.reset();
        app = application.createObject(null, {
            width: 1280,
            height: 900,
            visible: true
        });
        verify(app && waitForRendering(app.contentItem), "The application window is rendered");
        Ui.click(test, Probe, app, "home.start");
        tryVerify(() => !InputPause.active, 2000, "The app stands still before the case begins");
    }
    function cleanup() {
        AppState.movingLimit = 400;
        AppState.sheetMoving = false;
        if (app)
            app.destroy();
        app = null;
        Session.closeProject();
    }

    function press_data() {
        return [
            {
                tag: "click",
                press: () => Ui.click(test, Probe, app, "appBar.button.sideBar"),
                tips: () => Ui.click(test, Probe, app, "appBar.button.toolTips")
            },
            {
                tag: "clickDrawn",
                press: () => Ui.clickDrawn(test, app, Ui.control(Probe, app, "appBar.button.sideBar")),
                tips: () => Ui.clickDrawn(test, app, Ui.control(Probe, app, "appBar.button.toolTips"))
            }
        ];
    }

    function test_press_counts_at_rest_data() {
        return press_data();
    }
    function test_press_counts_at_rest(data) {
        const button = Ui.control(Probe, app, "appBar.button.sideBar");
        const shown = button.shows;
        const waits = Ui.waits;
        data.press();
        compare(button.shows, !shown, "A press at rest counts");
        compare(Ui.waits, waits, "A press at rest does not wait");
    }

    function test_press_waits_for_the_slide_data() {
        return press_data();
    }
    function test_press_waits_for_the_slide(data) {
        const button = Ui.control(Probe, app, "appBar.button.sideBar");
        const shown = button.shows;
        AppState.movingLimit = 1500;
        AppState.pause(true);
        verify(InputPause.active, "The app takes no press now");
        const waits = Ui.waits;
        data.press();
        compare(button.shows, !shown, "The press comes after the slide and counts");
        compare(Ui.waits, waits + 1, "The press waited, it did not only come late");
    }

    function test_press_after_the_sidebar_begins_to_slide_data() {
        return press_data();
    }
    function test_press_after_the_sidebar_begins_to_slide(data) {
        // The app's own slide. Its button would answer in the slide too, so the press goes to another control.
        const button = Ui.control(Probe, app, "appBar.button.sideBar");
        const shown = Preferences.toolTipLevel !== "Off";
        mouseClick(button);
        verify(InputPause.active, "The sidebar slides and the app takes no press");
        const waits = Ui.waits;
        data.tips();
        compare(Preferences.toolTipLevel !== "Off", !shown, "The press comes after the slide and counts");
        compare(Ui.waits, waits + 1, "The press waited, it did not only come late");
        data.tips();
        compare(Preferences.toolTipLevel !== "Off", shown, "The next press brings the choice back");
    }
}
