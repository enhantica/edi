// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import OnboardingAcceptance 1.0
import EasyApplication.Gui.Elements as Elements

Item {
    id: surface
    width: 640
    height: 440
    property int menuPicks: 0
    property int listPicks: 0
    property int behindClicks: 0
    signal menuOwnerDestroyed

    Button {
        x: 70
        y: 92
        width: 240
        height: 100
        text: "Other control"
        onClicked: ++surface.behindClicks
    }

    Component {
        id: chipFactory
        ChipMenuCell {
            objectName: "closing.chip"
            x: 70
            y: 48
            width: 132
            height: 40
            family: "modes"
            entries: [
                {
                    token: "displ",
                    label: "Displacive"
                },
                {
                    token: "occ",
                    label: "Occupancy"
                }
            ]
            onChosen: ++surface.menuPicks
            Component.onDestruction: surface.menuOwnerDestroyed()
        }
    }

    Component {
        id: listFactory
        Elements.ComboBox {
            x: 360
            y: 48
            width: 160
            model: ["Gaussian", "Lorentzian"]
            onActivated: ++surface.listPicks
        }
    }

    TestCase {
        id: test
        name: "PopupExitInput"
        when: windowShown
        property var list
        SignalSpy {
            id: destroyedOwners
            target: surface
            signalName: "menuOwnerDestroyed"
        }

        SignalSpy {
            id: chipShows
            signalName: "aboutToShow"
        }
        SignalSpy {
            id: chipHides
            signalName: "aboutToHide"
        }

        property real clockPulse: 0
        NumberAnimation {
            id: clockHeartbeat
            target: test
            property: "clockPulse"
            from: 0
            to: 1
            duration: 1000
            loops: Animation.Infinite
        }

        function initTestCase() {
            OnboardingProbe.startClock();
            // Keep the Qt animation driver active between transitions so idle wall time is
            // never charged to a newly started exit when its next virtual frame is delivered.
            clockHeartbeat.start();
            animation(1);
        }

        function cleanupTestCase() {
            clockHeartbeat.stop();
            OnboardingProbe.stopClock();
        }

        function init() {
            surface.menuPicks = 0;
            surface.listPicks = 0;
            surface.behindClicks = 0;
            list = createTemporaryObject(listFactory, surface);
            verify(list !== null, "The fixture uses the ordinary application ComboBox");
            tryVerify(() => list.width > 0 && list.height > 0, 1000, "The ordinary opener is laid out in the test window");
        }

        function cleanup() {
            list = null;
        }

        function centre(item) {
            return item.mapToItem(surface, item.width / 2, item.height / 2);
        }

        function clickAt(point, button = Qt.LeftButton) {
            // Send through the window at fixed scene coordinates, including when the row is disabled.
            mouseClick(surface, point.x, point.y, button, Qt.NoModifier, 0);
        }

        function animation(ms) {
            OnboardingProbe.advanceClock(ms);
        }

        function finishOpening(popup, message = "The window input opens a fully entered popup") {
            tryVerify(() => {
                animation(32);
                return popup.opened;
            }, 2000, message);
        }

        function finishClosing(popup) {
            tryVerify(() => {
                animation(32);
                return !popup.visible;
            }, 2000, "The closing popup finishes its exit");
        }

        function showList() {
            clickAt(centre(list));
            finishOpening(list.popup);
        }

        function makeChip() {
            const chip = createTemporaryObject(chipFactory, surface);
            verify(chip !== null, "The fixture creates a production chip opener");
            const menu = findChild(chip, "closing.chip.menu");
            verify(menu !== null, "The chip owns the menu exercised here");
            return {
                chip,
                menu
            };
        }

        function showChip(control) {
            clickAt(centre(control.chip));
            finishOpening(control.menu);
        }

        function dismissWithEscape() {
            keyClick(Qt.Key_Escape, Qt.NoModifier, 0);
        }

        function fadingAt(popup, ms) {
            // These are animation-clock offsets from the Linux replays. Wall-clock delays cannot skip the exit.
            animation(ms);
            verify(popup.visible && !popup.opened, "Input is dispatched while the original popup is still fading");
        }

        function alternate(popup, isList) {
            const row = isList ? popup.contentItem.itemAtIndex(1) : popup.itemAt(1);
            verify(row !== null && row.width > 0 && row.height > 0, "The alternate choice has a laid-out row in the window");
            return row;
        }

        function test_chip_reopens_with_focus_after_close_during_entry() {
            const {
                chip,
                menu
            } = makeChip();

            chipShows.target = menu;
            chipHides.target = menu;
            chipShows.clear();
            chipHides.clear();
            verify(chipShows.valid && chipHides.valid, "The observers are connected to the chip menu's lifecycle");

            clickAt(centre(chip));
            tryCompare(chipShows, "count", 1, 1000, "The first opener click starts entering");
            animation(40);
            verify(menu.visible && !menu.opened, "The next opener click interrupts entry before the menu is fully opened");
            compare(chipHides.count, 0, "The original opening has not started an exit");

            clickAt(centre(chip));
            tryCompare(chipHides, "count", 1, 1000, "The second opener click starts closing the entering chip menu");
            fadingAt(menu, 40);
            compare(chipShows.count, 1, "The chip menu has entered only once before the third click");

            clickAt(centre(chip));
            tryCompare(chipShows, "count", 2, 1000, "The third opener click starts reopening the chip menu during exit");
            finishOpening(menu, "The reentered chip menu finishes opening");

            keyClick(Qt.Key_Down, Qt.NoModifier, 0);
            verify(menu.currentIndex >= 0, "The reopened menu has keyboard focus and highlights a choice");
            keyClick(Qt.Key_Return, Qt.NoModifier, 0);
            compare(surface.menuPicks, 1, "The focused reopened chip accepts a normal keyboard choice exactly once");
        }

        function test_return_during_list_exit_then_fresh_return() {
            showList();
            keyClick(Qt.Key_Down, Qt.NoModifier, 0);
            compare(list.highlightedIndex, 1, "Keyboard input highlights the other value before dismissal");
            dismissWithEscape();

            fadingAt(list.popup, 40);
            keyPress(Qt.Key_Return, Qt.NoModifier, 0);
            fadingAt(list.popup, 60);
            keyRelease(Qt.Key_Return, Qt.NoModifier, 0);
            compare(surface.listPicks, 0, "Return pressed and released during one exit activates no closing option");
            compare(list.currentIndex, 0, "The closing list retains Gaussian after Return");
            finishClosing(list.popup);

            showList();
            keyClick(Qt.Key_Down, Qt.NoModifier, 0);
            compare(list.highlightedIndex, 1, "The fresh list can highlight Lorentzian");
            keyClick(Qt.Key_Return, Qt.NoModifier, 0);
            compare(list.currentText, "Lorentzian", "A fresh Return selects the highlighted allowed value");
            compare(surface.listPicks, 1, "The fresh keyboard choice is delivered once");
        }

        function test_touch_and_mouse_release_during_exit() {
            showList();
            const touchPoint = centre(alternate(list.popup, true));
            dismissWithEscape();
            fadingAt(list.popup, 40);
            const touch = touchEvent(surface);
            touch.press(0, surface, touchPoint.x, touchPoint.y).commit();
            touch.release(0, surface, touchPoint.x, touchPoint.y).commit();
            finishClosing(list.popup);
            const touchResult = [list.currentIndex, surface.listPicks];

            const control = makeChip();
            showChip(control);
            const row = alternate(control.menu, false);
            const point = centre(row);
            mousePress(surface, point.x, point.y, Qt.LeftButton, Qt.NoModifier, 0);
            tryCompare(row, "pressed", true, 1000, "The alternate row holds a real pointer press before Escape");
            dismissWithEscape();
            fadingAt(control.menu, 100);
            mouseRelease(surface, point.x, point.y, Qt.LeftButton, Qt.NoModifier, 0);
            finishClosing(control.menu);
            compare([...touchResult, surface.menuPicks], [0, 0, 0], "Touch retains the list value and both touch and the pre-Escape mouse release deliver no choice");
        }

        function test_pointer_inputs_do_not_choose_fading_rows() {
            const control = makeChip();
            const gestures = [
                {
                    name: "left click at 40 ms",
                    age: 40,
                    send: point => clickAt(point)
                },
                {
                    name: "right click at 100 ms",
                    age: 100,
                    send: point => clickAt(point, Qt.RightButton)
                },
                {
                    name: "wheel at 100 ms",
                    age: 100,
                    send: point => mouseWheel(surface, point.x, point.y, 0, -120, Qt.NoButton, Qt.NoModifier, 0)
                },
                {
                    name: "hover at 100 ms",
                    age: 100,
                    send: point => mouseMove(surface, point.x, point.y, 0)
                },
                {
                    name: "hover at 170 ms",
                    age: 170,
                    send: point => mouseMove(surface, point.x, point.y, 0)
                },
                {
                    name: "left click at 170 ms",
                    age: 170,
                    send: point => clickAt(point)
                }
            ];
            for (const gesture of gestures) {
                for (const isList of [false, true]) {
                    if (isList)
                        showList();
                    else
                        showChip(control);
                    const popup = isList ? list.popup : control.menu;
                    const point = centre(alternate(popup, isList));
                    if (isList)
                        dismissWithEscape();
                    else
                        clickAt(centre(control.chip));
                    fadingAt(popup, gesture.age);
                    gesture.send(point);
                    finishClosing(popup);
                    compare(surface.menuPicks, 0, "The closing menu selects no option on " + gesture.name);
                    compare(surface.listPicks, 0, "The closing list selects no option on " + gesture.name);
                    compare(list.currentIndex, 0, "The ordinary value stays Gaussian on " + gesture.name);
                }
            }
        }

        function test_destroying_fading_popup_leaves_window_input_live() {
            const control = makeChip();
            showChip(control);
            const point = centre(alternate(control.menu, false));
            clickAt(centre(control.chip));
            fadingAt(control.menu, 40);
            destroyedOwners.clear();
            control.chip.destroy();
            tryCompare(destroyedOwners, "count", 1, 1000, "The exiting popup's owner is destroyed before subsequent input");

            clickAt(point);
            compare(surface.behindClicks, 1, "The control underneath the destroyed popup receives a click");
            compare(surface.menuPicks, 0, "Destruction leaves no selectable row in front of that control");
            showList();
            keyClick(Qt.Key_Down, Qt.NoModifier, 0);
            keyClick(Qt.Key_Return, Qt.NoModifier, 0);
            compare(list.currentText, "Lorentzian", "The other popup still takes pointer focus and keyboard input");
            compare(surface.listPicks, 1, "The remaining popup emits one ordinary selection");
        }
    }
}
