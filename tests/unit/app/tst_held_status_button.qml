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

    SignalSpy {
        id: clicks
        target: button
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
                    tag: "short",
                    held: 50
                },
                {
                    tag: "long",
                    held: 1200
                }
            ];
        }

        function test_one_press_is_one_click(row) {
            mousePress(button, button.width / 2, button.height / 2);
            compare(clicks.count, 0, "Nothing happens before the button is released");
            mouseRelease(button, button.width / 2, button.height / 2, Qt.LeftButton, Qt.NoModifier, row.held);
            compare(clicks.count, 1, "One press and release is one click, however long the button was held");
        }

        function test_a_release_elsewhere_is_no_click() {
            mousePress(button, button.width / 2, button.height / 2);
            mouseMove(button, button.width / 2 + 20, button.height / 2 + 60, 50, Qt.LeftButton);
            mouseMove(button, button.width / 2 + 40, button.height / 2 + 100, 50, Qt.LeftButton);
            mouseRelease(button, button.width / 2 + 40, button.height / 2 + 100);
            compare(clicks.count, 0, "Moving away before the release takes the press back");
        }
    }
}
