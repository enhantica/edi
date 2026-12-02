// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Layouts
import QtTest

import edi.app

TestCase {
    name: "TutorialCalloutInteraction"
    when: windowShown

    property var window: null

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
}
