// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import ShownFieldInputs 1.0

// Where a shown press goes, which control receives each key, and what follows a refused click. The expected points
// are worked out by hand from the sizes written here. The order of the last steps pins today's output: the pointer
// is gone and the input idle before the request is reported as completed.
Item {
    id: page
    width: 600
    height: 400

    Item {
        id: frame
        x: 20
        y: 20
        width: 200
        height: 80
    }
    TextField {
        id: field
        property bool leaves: false
        property int presses: 0
        property int releases: 0
        property int returns: 0
        property string entered: ""
        x: 20
        y: 120
        width: 200
        height: 40
        Keys.onPressed: event => {
            presses += 1;
            event.accepted = false;
        }
        Keys.onReleased: event => {
            releases += 1;
            if (event.key === Qt.Key_Return)
                returns += 1;
            event.accepted = false;
        }
        onAccepted: {
            entered = text;
            if (leaves)
                other.forceActiveFocus();
        }
        onTextEdited: if (leaves)
            other.forceActiveFocus()
    }
    TextField {
        id: other
        property int keys: 0
        x: 20
        y: 180
        width: 200
        height: 40
        Keys.onPressed: event => {
            keys += 1;
            event.accepted = false;
        }
        Keys.onReleased: event => {
            keys += 1;
            event.accepted = false;
        }
    }
    MouseArea {
        id: area
        property int presses: 0
        property int releases: 0
        property int cancels: 0
        x: 20
        y: 240
        width: 200
        height: 40
        onPressed: presses += 1
        onReleased: releases += 1
        onCanceled: cancels += 1
    }
    ShownFieldInput {
        id: shown
    }
    Component {
        id: box
        Rectangle {
            width: 100
            height: 40
        }
    }
    Component {
        id: line
        TextField {
            property point at: Qt.point(-1, -1)
            width: 200
            height: 60
            onPressed: event => at = Qt.point(event.x, event.y)
        }
    }
    Component {
        id: sheet
        TextArea {
            property point at: Qt.point(-1, -1)
            width: 200
            height: 400
            onPressed: event => at = Qt.point(event.x, event.y)
        }
    }

    TestCase {
        name: "ShownFieldInput"
        when: windowShown

        function init() {
            frame.clip = false;
            field.leaves = false;
            field.text = "old";
            field.entered = "";
            field.presses = field.releases = field.returns = 0;
            other.text = "";
            other.keys = 0;
            area.presses = area.releases = 0;
        }

        // The frame is 80 high and the box 40, so the centre of a box is 20 below its y.
        function test_usable_data() {
            return [
                {tag: "in view", part: box, clip: true, set: {}, usable: true},
                {tag: "centre inside the clip", part: box, clip: true, set: {y: 50}, usable: true},
                {tag: "centre outside the clip", part: box, clip: true, set: {y: 70}, usable: false},
                {tag: "no clip", part: box, clip: false, set: {y: 70}, usable: true},
                {tag: "disabled", part: box, clip: false, set: {enabled: false}, usable: false},
                {tag: "transparent", part: box, clip: false, set: {opacity: 0}, usable: false},
                {tag: "no width", part: box, clip: false, set: {width: 0}, usable: false},
                {tag: "outside the window", part: box, clip: false, set: {x: -200}, usable: false},
                {tag: "insets leave no room", part: line, clip: false, set: {topInset: 30, bottomInset: 30}, usable: false},
                {tag: "end of a long text", part: sheet, clip: true, set: {y: -380}, usable: true},
                {tag: "long text below the clip", part: sheet, clip: true, set: {y: 100}, usable: false}
            ];
        }
        function test_usable(data) {
            frame.clip = data.clip;
            const item = createTemporaryObject(data.part, frame, data.set);
            verify(item);
            compare(shown.usable(item), data.usable);
        }

        // The field's box is 200 - 40 wide and 60 - 20 high, from (40, 20). The frame shows the text from y 100 to 180.
        function test_press_point_data() {
            return [
                {tag: "field with insets", part: line, clip: false, set: {leftInset: 40, topInset: 20, rightInset: 0, bottomInset: 0}, x: 120, y: 40},
                {tag: "clipped long text", part: sheet, clip: true, set: {y: -100}, x: 100, y: 140}
            ];
        }
        function test_press_point(data) {
            frame.clip = data.clip;
            const item = createTemporaryObject(data.part, frame, data.set);
            verify(item);
            const result = shown.run(item, "press", "");
            verify(result.delivered);
            fuzzyCompare(item.at.x, data.x, 0.5);
            fuzzyCompare(item.at.y, data.y, 0.5);
        }

        // Select all is one key, and each character one more. An empty text is select all and Backspace.
        function test_typing_data() {
            return [
                {tag: "text", value: "ab 1", keys: 5},
                {tag: "empty", value: "", keys: 2}
            ];
        }
        function test_typing(data) {
            const result = shown.run(field, "form", data.value);
            verify(result.delivered);
            compare(field.text, data.value);
            compare(field.presses, data.keys);
            compare(field.releases, data.keys);
            compare(other.keys, 0);
            compare(result.steps, "prepare|finish|hidden|idle|completed");
        }

        // The first character moves the focus away: the second is typed nowhere.
        function test_typing_stops_when_the_focus_leaves() {
            field.leaves = true;
            const result = shown.run(field, "form", "ab");
            verify(!result.delivered);
            compare(field.text, "a");
            compare(other.text, "");
            compare(result.steps, "hidden|idle|completed");
        }

        // Return enters the text and may move the focus. Its release still goes to the field that took the press.
        function test_return_is_released_where_it_was_pressed_data() {
            return [{tag: "focus stays", leaves: false}, {tag: "focus leaves", leaves: true}];
        }
        function test_return_is_released_where_it_was_pressed(data) {
            field.leaves = data.leaves;
            const result = shown.run(field, "filter", "cell");
            verify(result.delivered);
            compare(field.entered, "cell");
            compare(other.activeFocus, data.leaves);
            compare(field.returns, 1);
            compare(other.keys, 0);
            compare(result.steps, "prepare|finish|hidden|idle|completed");
        }

        // The commit is refused while the button is down: the press ends without a click, the control is free for the
        // next one, and the commit gets its finish.
        function test_refused_click_releases_its_press() {
            const result = shown.run(area, "refused", "");
            verify(!result.delivered);
            compare(area.presses, 1);
            compare([area.releases, area.cancels], [0, 1], "The refused press is taken back, not released on the control");
            verify(!area.pressed);
            mouseClick(area);
            compare([area.presses, area.releases], [2, 1], "The next click reaches the control");
            compare(result.steps, "prepare|finish|hidden|idle|completed");
        }
    }
}
