// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Layouts
import QtTest

import edi.app

TestCase {
    name: "TutorialCalloutInteraction"
    when: windowShown

    property var window: null
    property var panel: null

    Component {
        id: resultsDialog

        AppDialog {
            width: 810
            height: 474
            leftPadding: 14
            rightPadding: 14

            Item {
                objectName: "test.resultsList"
                y: 30
                width: parent.width
                height: 290
            }
        }
    }

    Component {
        id: naturalSizeDialog

        AppDialog {
            ColumnLayout {
                objectName: "test.naturalSizeContent"
                anchors.fill: parent

                Item {
                    implicitWidth: 250
                    implicitHeight: 190
                }
            }
        }
    }

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
        panel = findChild(window, "tutorialPanel");
        verify(panel);
    }

    function cleanup() {
        if (panel.opened) {
            panel.stop();
            tryVerify(() => !panel.opened);
        }
        Session.closeProject();
        AppState.open(AppState.Page.Home);
        window.width = 1440;
        window.height = 900;
    }

    function cleanupTestCase() {
        window?.destroy();
    }

    function test_dialog_owner_preserves_implicit_content_size() {
        const dialog = naturalSizeDialog.createObject(window);
        dialog.open();
        tryVerify(() => dialog.opened);
        compare(dialog.contentWidth, 250);
        compare(dialog.contentHeight, 190);
        const marker = ItemLocator.findUnder(dialog.contentItem.parent, "tutorial.dialogOwner");
        verify(marker && marker.owner === dialog);
        dialog.close();
        dialog.destroy();
    }

    function test_drag_and_modal_keep_the_target_readable() {
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-2.4");
        verify(lesson);
        AppState.tutorialRequested(lesson);
        let panel = null;
        tryVerify(() => {
            panel = findChild(window, "tutorialPanel");
            return panel?.opened;
        });
        panel.forward();
        tryVerify(() => panel.placedTarget?.objectName === "home.start" && panel.opacity === 1);
        compare(panel.coverageProblem(), "");

        const em = panel.instructionSize;
        verify(panel.heightAtWidth(12 * em) > panel.heightAtWidth(32 * em));
        const toolbarButton = Qt.rect(13, 21, 35, 35);
        const projectTitle = Qt.rect(183, 223, 555, 20);
        const clear = [
            {
                name: "appBar",
                rect: Qt.rect(0, 0, window.width, 77)
            },
            {
                rect: projectTitle
            }
        ];
        compare(panel.choosePlacement({
            rect: toolbarButton
        }, ["below"], clear, [], [], 26 * em, 150, false), null);
        const wrapped = panel.choosePlacement({
            rect: toolbarButton
        }, ["below"], clear, [], [], 12 * em, 215, false);
        verify(wrapped);
        compare(wrapped.side, "below");
        verify(!panel.intersects(Qt.rect(wrapped.x, wrapped.y, 12 * em, 215), projectTitle));

        window.width = 1024;
        window.height = 700;
        tryCompare(window, "width", 1024);
        const targetInMiddle = Qt.rect(450, 260, 100, 34);
        const occupiedLeft = Qt.rect(0, 130, 450, 230);
        const alternate = panel.choosePlacement({
            rect: targetInMiddle
        }, ["left", "right", "below", "above"], [
            {
                rect: occupiedLeft
            },
            {
                rect: targetInMiddle
            }
        ], [], [], 350, 130, false);
        compare(alternate.side, "right");
        const anchor = panel.edgeMidpoint(targetInMiddle, alternate.side);
        const origin = panel.originAtEdge(alternate.side, anchor, alternate.y, 350, 130);
        compare(anchor, Qt.point(550, 277));
        compare(origin.x - panel.arrowReach + 0.5, anchor.x);
        window.width = 1440;
        window.height = 900;

        const grip = findChild(panel.contentItem, "tutorial.grip");
        const pointer = findChild(panel.background, "tutorial.pointer");
        const oldX = panel.x;
        const outline = panel.outlineBox;
        verify(pointer.visible);
        mouseDrag(grip, grip.width / 2, grip.height / 2, -120, 85);
        tryVerify(() => Math.abs(panel.x - oldX) > 10 && !pointer.visible && outline.visible);
        tryVerify(() => outline.opacity < 1, 200);
        tryCompare(outline, "opacity", 1, 1500);

        const refusal = findChild(window, "refusal.dialog");
        refusal.show("Project could not be opened", "Example project failed to load.", "");
        tryVerify(() => refusal.opened && refusal.modal);
        verify(refusal.z > panel.z || panel.opacity === 0);
        refusal.close();
        tryVerify(() => !refusal.visible);

        const step = panel.step;
        panel.forward();
        tryVerify(() => panel.step > step && pointer.visible && panel.opacity === 1);
        compare(panel.draggedStep, -1);

        const target = Qt.rect(600, 650, 200, 30);
        const controls = Qt.rect(0, 100, window.width, 500);
        const position = panel.choosePlacement({
            rect: target
        }, ["above"], [
            {
                rect: controls
            },
            {
                rect: target
            }
        ], [], []);
        verify(position);
        compare(position.side, "");
        const card = Qt.rect(position.x, position.y, panel.width, panel.height);
        verify(!panel.intersects(card, target));
        verify(!panel.intersects(card, controls));

        window.width = 1024;
        window.height = 700;
        const dialog = resultsDialog.createObject(window);
        dialog.open();
        tryVerify(() => dialog.opened);
        const list = findChild(dialog, "test.resultsList");
        const popup = panel.popupOf(list);
        verify(popup);
        const centred = dialog.x;
        const targetRect = ItemLocator.visibleRect(list);
        const dialogRect = ItemLocator.visibleRect(popup);
        verify(panel.makeSpaceBesideDialog(popup, targetRect, dialogRect, [
            {
                rect: dialogRect,
                popup
            },
            {
                rect: targetRect,
                popup
            }
        ]));
        tryVerify(() => dialog.x > centred);
        const shiftedTarget = ItemLocator.visibleRect(list);
        const shiftedDialog = ItemLocator.visibleRect(popup);
        const placement = panel.choosePlacement({
            rect: shiftedTarget
        }, ["left"], [
            {
                rect: shiftedDialog
            },
            {
                rect: shiftedTarget
            }
        ], [], [], 12 * panel.instructionSize, panel.heightAtWidth(12 * panel.instructionSize), false);
        verify(placement);
        panel.releaseDockedDialog();
        tryCompare(dialog, "x", centred);
        dialog.close();
        dialog.destroy();
    }

    function test_facing_edge_finds_empty_space_between_controls() {
        const target = Qt.rect(450, 260, 100, 34);
        const occupied = [Qt.rect(550, 170, 140, 80), Qt.rect(550, 320, 140, 160)];
        const placement = panel.choosePlacement({
            rect: target
        }, ["right"], [], [], occupied, 100, 60, false);
        verify(placement);
        compare(placement.side, "right");
        const card = Qt.rect(placement.x, placement.y, 100, 60);
        verify(occupied.every(rect => !panel.intersects(rect, card)));
    }

    function test_fallback_keeps_the_target_clear_in_a_crowded_window() {
        window.width = 1024;
        window.height = 700;
        const target = Qt.rect(0, 60, 800, 640);
        const named = [Qt.rect(810, 60, 210, 640), Qt.rect(810, 60, 210, 630)];
        const placement = panel.choosePlacement({
            rect: target
        }, ["above"], named.map(rect => ({
                    rect
                })), [], [], 160, 160);
        verify(placement);
        compare(placement.side, "");
        verify(!panel.intersects(Qt.rect(placement.x, placement.y, 160, 160), target));
    }

    function test_lesson_35_keeps_the_reading_controls_clear_data() {
        return [
            {
                tag: "wide",
                width: 1440,
                height: 900
            },
            {
                tag: "compact",
                width: 1024,
                height: 700
            }
        ];
    }

    function test_lesson_35_keeps_the_reading_controls_clear(data) {
        window.width = data.width;
        window.height = data.height;
        verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-3.5");
        const category = lesson.steps.find(card => card.title === "Show the Atomic displacement parameters");
        const freeBa = lesson.steps.find(card => card.title === "Free Ba B iso");
        panel.begin({
            id: lesson.id,
            title: lesson.title,
            steps: [category, freeBa]
        }, false);
        tryVerify(() => !panel.settling && panel.placedTarget?.objectName === "parameters.category");
        panel.forward();
        tryVerify(() => panel.shownStep === 1 && !panel.settling);
        const rows = ["Ba", "La"].map(atom => "parameters.row@structure.atom_sites." + atom + ".adp_iso");
        verifyReadingControls(rows);
        panel.stop();
        tryVerify(() => !panel.opened);

        const aliases = Session.project.analysis.aliases;
        for (let count = aliases.rowCount(); count < 2; ++count)
            aliases.append();
        verify(aliases.rowCount() >= 2);
        const pickBa = lesson.steps.find(card => card.title === "Pick Ba B iso for alias 2");
        panel.begin({
            id: lesson.id,
            title: lesson.title,
            steps: [pickBa]
        }, false);
        tryVerify(() => !panel.settling && panel.placedTarget?.objectName === "alias.parameter.1");
        verifyReadingControls(["alias.parameter.0"]);
        panel.placedTarget.popup.open();
        tryVerify(() => panel.placedTarget.popup.opened);
        tryVerify(() => panel.protectedControls(window, panel.placedTarget).some(entry => entry.name === "the open list"));
        verifyReadingControls(["alias.parameter.0", "the open list"]);
        panel.placedTarget.popup.close();
    }

    function verifyReadingControls(names) {
        tryVerify(() => {
            const card = ItemLocator.sceneRect(panel.background);
            const protectedRects = panel.protectedControls(window, panel.placedTarget);
            return panel.opacity === 1 && !panel.intersects(card, panel.placedTargetRect) && names.every(name => {
                const entry = protectedRects.find(control => control.name === name);
                return entry && entry.rect.width > 0 && entry.rect.height > 0 && !panel.intersects(card, entry.rect);
            });
        });
        for (const name of names.filter(name => name.startsWith("parameters.row@"))) {
            const row = panel.locate(name, false);
            const protectedRect = panel.protectedControls(window, panel.placedTarget).find(entry => entry.name === name).rect;
            compare(protectedRect, ItemLocator.visibleRect(row));
            compare(protectedRect.height, ItemLocator.sceneRect(row).height);
        }
    }

    function test_real_action_and_return_to_target_page_keep_card_visible() {
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-2.4");
        AppState.tutorialRequested(lesson);
        tryVerify(() => panel.opened && !panel.settling);
        panel.forward();
        tryVerify(() => panel.placedTarget?.objectName === "home.start" && panel.opacity === 1);
        const start = panel.placedTarget;
        const step = panel.step;
        const opacity = signalSpy.createObject(window, {
            target: panel,
            signalName: "opacityChanged"
        });
        mouseClick(start);
        tryVerify(() => panel.shownStep === step + 1 && panel.placedTarget?.objectName === "examples.search");
        compare(opacity.count, 0);

        mouseClick(ItemLocator.find(window, "appBar.tab.home"));
        tryCompare(panel, "targetHelp", "Open the Project page to find this control.");
        compare(panel.opacity, 1);
        verify(!panel.outlineBox.visible);

        mouseClick(ItemLocator.find(window, "appBar.tab.project"));
        tryVerify(() => panel.placedTarget?.objectName === "examples.search" && panel.outlineBox.visible);
        compare(panel.targetHelp, "");
        compare(opacity.count, 0);
        opacity.destroy();
    }

    Component {
        id: signalSpy

        SignalSpy {}
    }
}
