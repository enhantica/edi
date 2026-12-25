import QtQuick
import QtTest
import edi.app

// A slow press is still a press: a busy app can take a second between the two halves of a click.
Item {
    width: 400
    height: 200

    StatusBarButton {
        id: button
        x: 20
        y: 20
        clickable: true
        valueText: "Fit"
    }

    StatusBarItem {
        id: item
        x: 160
        y: 20
        clickable: true
        keyText: "Project"
        valueText: "Fit"
    }

    SignalSpy {
        id: clicks
        signalName: "clicked"
    }

    TestCase {
        name: "HeldStatusButton"
        when: windowShown

        function init() {
            clicks.clear();
        }

        function test_one_press_is_one_click_data() {
            return [
                {
                    tag: "button, short",
                    target: button,
                    held: 50
                },
                {
                    tag: "button, long",
                    target: button,
                    held: 1200
                },
                {
                    tag: "item, short",
                    target: item,
                    held: 50
                },
                {
                    tag: "item, long",
                    target: item,
                    held: 1200
                }
            ];
        }

        function test_one_press_is_one_click(row) {
            const pressed = row.target;
            clicks.target = pressed;
            mousePress(pressed, pressed.width / 2, pressed.height / 2);
            compare(clicks.count, 0, "Nothing happens before the release");
            mouseRelease(pressed, pressed.width / 2, pressed.height / 2, Qt.LeftButton, Qt.NoModifier, row.held);
            compare(clicks.count, 1, "One press and release is one click, however long it was held");
        }

        function test_a_release_elsewhere_is_no_click_data() {
            return [
                {
                    tag: "button",
                    target: button
                },
                {
                    tag: "item",
                    target: item
                }
            ];
        }

        function test_a_release_elsewhere_is_no_click(row) {
            const pressed = row.target;
            clicks.target = pressed;
            mousePress(pressed, pressed.width / 2, pressed.height / 2);
            mouseMove(pressed, pressed.width / 2 + 20, pressed.height / 2 + 60, 50, Qt.LeftButton);
            mouseMove(pressed, pressed.width / 2 + 40, pressed.height / 2 + 100, 50, Qt.LeftButton);
            mouseRelease(pressed, pressed.width / 2 + 40, pressed.height / 2 + 100);
            compare(clicks.count, 0, "Moving away before the release takes the press back");
        }
    }
}
