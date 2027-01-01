// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Elements as EaElements

import edi.app

// A tutorial step frames a control together with the text that names it (edi ADR-0120).
Item {
    id: win

    width: 900
    height: 640

    TutorialPanel {
        id: panel
    }
    Item {
        objectName: "workflow.frames.mainContent"
        anchors.fill: parent
    }
    EaElements.CheckBox {
        objectName: "framed.tick"
        x: 60
        y: 60
        width: 400
        topPadding: 20
        text: "Automatic excluded regions"
    }
    EaElements.CheckBox {
        objectName: "framed.bareTick"
        x: 60
        y: 130
        width: 100
    }
    ValueField {
        objectName: "framed.value"
        x: 60
        y: 190
        width: 180
        label: "Max distance"
        fieldValue: 3
        accepts: "number"
    }
    EaElements.ParamComboBox {
        objectName: "framed.choice"
        x: 60
        y: 270
        width: 180
        model: ["Line segment"]
        parameter: ({
                "value": "Line segment",
                "shortPrettyName": "Type"
            })
    }
    EaElements.TextField {
        objectName: "framed.plain"
        x: 60
        y: 350
        width: 180
        text: "3"
    }
    DescriptionRow {
        x: 60
        y: 430
        label: "Location"
        EaElements.Label {
            objectName: "framed.location"
            width: 300
            text: "/home/lbco"
        }
    }
    TypeTagsCell {
        objectName: "framed.chips"
        x: 60
        y: 500
        width: 400
        height: 30
        caretVisible: false
        tags: [
            {
                label: "neutron",
                light: "#1f6f43",
                dark: "#7fd1a0"
            },
            {
                label: "fitting",
                outlined: true
            }
        ]
    }

    TestCase {
        name: "TutorialFrameCaption"
        when: windowShown

        function cleanup() {
            panel.stop();
            tryVerify(() => !panel.outlineBox || !panel.outlineBox.visible);
        }
        function find(item, name) {
            if (item.objectName === name)
                return item;
            for (const child of item.children) {
                const found = find(child, name);
                if (found)
                    return found;
            }
            return null;
        }
        function texts(item, found) {
            if (item.visible && item instanceof Text && item.text !== "" && item.contentWidth > 0)
                found.push(item);
            for (const child of item.children)
                texts(child, found);
            return found;
        }
        function chips(item, found) {
            if (item instanceof TagChip)
                found.push(item);
            for (const child of item.children)
                chips(child, found);
            return found;
        }
        // A chip is drawn wider than its text: the frame clears its edges, not its text's.
        function test_a_frame_clears_the_chips_of_a_cell() {
            const cell = find(win, "framed.chips"), drawn = chips(cell, []);
            compare(drawn.length, 2);
            panel.start({
                id: "chips",
                title: "Chips",
                steps: [
                    {
                        title: "Here",
                        text: "This.",
                        page: "frames",
                        target: "framed.chips"
                    }
                ]
            });
            tryVerify(() => panel.outlineBox && panel.outlineBox.visible && panel.outlineBox.opacity === 1, 10000);
            wait(400);
            const left = panel.outlineBox.mapToItem(null, 0, 0).x, right = left + panel.outlineBox.width;
            const from = drawn[0].mapToItem(null, 0, 0).x, to = drawn[1].mapToItem(null, drawn[1].width, 0).x;
            verify(left + 2 <= from && to <= right - 2, `${left} to ${right} round ${from} to ${to}`);
            // Round the chips, not the whole cell.
            verify(right < cell.mapToItem(null, cell.width, 0).x - 40);
        }
        function test_a_control_and_its_text_share_a_frame_data() {
            return [
                {
                    tag: "tick",
                    caption: "Automatic excluded regions",
                    clear: 4
                },
                {
                    tag: "bareTick",
                    caption: "",
                    clear: 1
                },
                {
                    tag: "value",
                    caption: "Max distance",
                    clear: 1
                },
                {
                    tag: "choice",
                    caption: "Type",
                    clear: 1
                },
                {
                    tag: "plain",
                    caption: "",
                    clear: 1
                },
                {
                    tag: "location",
                    caption: "Location",
                    clear: 4
                }
            ];
        }
        function test_a_control_and_its_text_share_a_frame(data) {
            const item = find(win, `framed.${data.tag}`);
            verify(item);
            panel.start({
                id: "frames",
                title: "Frames",
                steps: [
                    {
                        title: "Here",
                        text: "This.",
                        page: "frames",
                        target: `framed.${data.tag}`
                    }
                ]
            });
            tryVerify(() => panel.outlineBox && panel.outlineBox.visible && panel.outlineBox.opacity === 1, 10000);
            wait(400);
            const at = panel.outlineBox.mapToItem(null, 0, 0), frame = Qt.rect(at.x, at.y, panel.outlineBox.width, panel.outlineBox.height);
            const within = rect => rect.x >= frame.x + 2 && rect.y >= frame.y + 2 && rect.x + rect.width <= frame.x + frame.width - 2 && rect.y + rect.height <= frame.y + frame.height - 2;
            // The control's own part: its tick, its box or its text.
            const own = (item.checkState !== undefined ? item.indicator : item.background) ?? item;
            const start = own.mapToItem(null, 0, 0);
            const wide = item.indicator || item.background ? own.width : item.contentWidth;
            verify(within(Qt.rect(start.x, start.y, wide, own.height)), `${data.tag}: ${frame}`);
            // The arrow points at the control, also where its text makes the frame larger.
            const tip = panel.background.children[0].mapToItem(null, panel.paintedArrow().tip);
            const across = panel.side === "above" || panel.side === "below";
            if (data.tag !== "plain")
                fuzzyCompare(across ? tip.x : tip.y, across ? start.x + wide / 2 : start.y + own.height / 2, 1.01);
            compare(panel.coverageProblem(), "");
            const scope = data.tag === "location" ? item.parent.parent : item;
            if (data.caption === "") {
                fuzzyCompare(frame.width, own.width + 2 * (2 + data.clear), 1.01);
                fuzzyCompare(frame.height, own.height + 2 * (2 + data.clear), 1.01);
                return;
            }
            const caption = texts(scope, []).find(text => text.text === data.caption);
            verify(caption, "the control draws its caption");
            const free = caption.width - caption.leftPadding - caption.rightPadding - caption.contentWidth;
            const x = caption.leftPadding + (caption.effectiveHorizontalAlignment === Text.AlignRight ? free : 0);
            const drawn = caption.mapToItem(null, x, caption.verticalAlignment === Text.AlignVCenter ? caption.topPadding + (caption.height - caption.topPadding - caption.contentHeight) / 2 : 0);
            verify(within(Qt.rect(drawn.x, drawn.y, caption.contentWidth, caption.contentHeight)), `${data.tag}: ${frame} leaves out ${drawn} ${caption.contentWidth} x ${caption.contentHeight}`);
            // No wider than what is drawn: a tick's row can take a whole dialog.
            const right = Math.max(start.x + wide, drawn.x + caption.contentWidth);
            verify(frame.x + frame.width <= right + 2 + data.clear + 1.01, `${data.tag}: ${frame} ends beyond ${right}`);
        }
    }
}
