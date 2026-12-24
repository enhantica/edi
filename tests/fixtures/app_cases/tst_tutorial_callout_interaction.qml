// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtTest
import EasyApplication.Gui.Components as EaComponents
import EasyApplication.Gui.Style as EaStyle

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
            standardButtons: Dialog.Ok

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

    Component {
        id: projectForm

        EaComponents.ProjectDescriptionDialog {
            showsLocation: false
        }
    }

    Component {
        id: feedbackForm

        FeedbackDialog {
            roomWidth: window.width
        }
    }

    Component {
        id: footerBoundary

        Item {
            objectName: "statusBar"
            z: 1
            anchors.bottom: parent.bottom
            width: parent.width
            height: EaStyle.Sizes.statusBarHeight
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
        closeTutorial();
        Session.closeProject();
        AppState.open(AppState.Page.Home);
        window.width = 1440;
        window.height = 900;
    }

    function closeTutorial() {
        if (panel.opened)
            panel.stop();
        tryVerify(() => !panel.visible && panel.tutorial === null && !Session.hasProjectSetAside);
    }

    function openTiedProject() {
        verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        const constraints = Session.project.analysis.constraints;
        compare(constraints.rowCount(), 1);
        // Both Ba and La are visible in Parameters after the lesson removes the saved tie.
        constraints.remove(0);
        tryVerify(() => constraints.rowCount() === 0 && Session.project.readyForEdit());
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
        const toolbarButton = Qt.rect(13, 30, 35, 35);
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
        // No arrow fits a wide card: it goes without one, clear of the button (edi ADR-0120).
        const wide = panel.choosePlacement({
            rect: toolbarButton
        }, ["below"], clear, [], [], 26 * em, 150, false);
        verify(wrapsClear(wide, 26 * em, 150, toolbarButton), "a wide card has no arrow and leaves the button clear");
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
        ], [], [], panel.width, panel.height);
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
        // The card floats: it takes the room there is, and the dialog stays where it was (edi ADR-0120).
        const before = layoutOf(dialog);
        const targetRect = ItemLocator.visibleRect(list);
        const width = 12 * panel.instructionSize;
        const height = panel.heightAtWidth(width);
        const placement = panel.choosePlacement({
            rect: targetRect
        }, ["left"], [
            {
                rect: ItemLocator.visibleRect(popup)
            },
            {
                rect: targetRect
            }
        ], [], [], width, height, false);
        verify(wrapsClear(placement, width, height, targetRect), "beside a dialog too wide for it, the card has no arrow and leaves the list clear");
        compare(layoutOf(dialog), before, "the dialog does not move for the card");
        dialog.close();
        dialog.destroy();
    }

    // Where a dialog and what it holds stand.
    function layoutOf(dialog) {
        const parts = [dialog.background, dialog.contentItem, dialog.header, dialog.footer].filter(item => item);
        return JSON.stringify([dialog.x, dialog.y, dialog.width, dialog.height, dialog.leftPadding, dialog.rightPadding].concat(parts.map(item => {
            const rect = ItemLocator.sceneRect(item);
            return [rect.x, rect.y, rect.width, rect.height];
        }), [dialog.footer?.rightPadding ?? 0]));
    }
    // A card placed without an arrow, clear of `target`.
    function wrapsClear(placement, width, height, target): bool {
        return placement !== null && placement.side === "" && !panel.intersects(Qt.rect(placement.x, placement.y, width, height), target);
    }

    function test_standard_footer_button_keeps_its_place_beside_a_card() {
        window.width = 1024;
        window.height = 700;
        const dialog = resultsDialog.createObject(window);
        dialog.open();
        tryVerify(() => dialog.opened);
        const ok = dialog.standardButton(Dialog.Ok);
        verify(ok);
        ok.objectName = "test.results.ok";
        const before = layoutOf(dialog);
        const place = JSON.stringify(ItemLocator.sceneRect(ok));
        panel.begin({
            id: "test-results-footer",
            title: "Fit results",
            steps: [
                {
                    title: "Close the fit results",
                    text: "Find the fitted values, then click **OK**.",
                    target: "test.results.ok",
                    page: "home",
                    check: ""
                }
            ]
        }, false);
        tryVerify(() => panel.opened && !panel.settling && panel.placedTarget === ok && panel.opacity === 1);
        verify(!panel.intersects(ItemLocator.sceneRect(panel.background), ItemLocator.visibleRect(ok)), "the card leaves OK clear");
        verify(panel.outlineBox.visible, "OK is outlined");
        compare(layoutOf(dialog), before, "the dialog does not move for the card");
        compare(JSON.stringify(ItemLocator.sceneRect(ok)), place, "OK keeps its place");
        closeTutorial();
        compare(layoutOf(dialog), before, "nor when the tutorial ends");
        dialog.close();
        dialog.destroy();
    }

    function test_dialog_leading_control_keeps_its_place_beside_a_card_data() {
        const sizes = [
            {
                label: "wide",
                width: 1440,
                height: 900
            },
            {
                label: "compact",
                width: 1024,
                height: 700
            }
        ];
        const cases = [];
        for (const size of sizes) {
            cases.push({
                tag: "project-" + size.label,
                width: size.width,
                height: size.height,
                form: projectForm,
                target: "createProject.name",
                title: "Name the project",
                text: "Name the project, for example `cosio_2k_no_moments`.",
                next: "createProject.accept"
            }, {
                tag: "feedback-" + size.label,
                width: size.width,
                height: size.height,
                form: feedbackForm,
                target: "feedback.cancel",
                title: "Close the feedback form",
                text: "Click **Cancel** to close the form without sending a message.",
                next: "home.documentation"
            });
        }
        return cases;
    }

    function test_dialog_leading_control_keeps_its_place_beside_a_card(data) {
        window.width = data.width;
        window.height = data.height;
        // The narrow dialog must also clear the status area during a source-loaded replay.
        const footer = createTemporaryObject(footerBoundary, window.contentItem);
        verify(footer);
        const dialog = createTemporaryObject(data.form, window);
        verify(dialog);
        dialog.open();
        tryVerify(() => dialog.opened);
        const target = findChild(dialog, data.target);
        verify(target);
        const before = layoutOf(dialog);
        const place = JSON.stringify(ItemLocator.sceneRect(target));

        panel.begin({
            id: "test-leading-control",
            title: data.title,
            steps: [
                {
                    title: data.title,
                    text: data.text,
                    target: data.target,
                    page: "home",
                    check: ""
                },
                {
                    title: "Continue the lesson",
                    text: "Find the next control.",
                    target: data.next,
                    page: "home",
                    check: ""
                }
            ]
        }, false);
        tryVerify(() => panel.placedTarget === target && panel.paintedArrow()?.tip && panel.coverageProblem() === "", 5000);
        compare(layoutOf(dialog), before, "the dialog does not move for the card");
        compare(JSON.stringify(ItemLocator.sceneRect(target)), place, "the control keeps its place");
        if (dialog.modal)
            verify(dialog.z > panel.z);
        closeTutorial();
        compare(layoutOf(dialog), before, "nor when the tutorial ends");
        dialog.close();
    }

    function test_facing_edges_data() {
        return [
            {
                tag: "app-bar",
                side: "below",
                target: Qt.rect(330, 40, 40, 37),
                tip: Qt.point(350, 77)
            },
            {
                tag: "status-bar",
                side: "above",
                target: Qt.rect(630, 658, 40, 30),
                tip: Qt.point(650, 658)
            },
            {
                tag: "sidebar",
                side: "left",
                target: Qt.rect(700, 330, 140, 40),
                tip: Qt.point(700, 350)
            },
            {
                tag: "chart",
                side: "right",
                target: Qt.rect(35, 200, 320, 300),
                tip: Qt.point(355, 350)
            }
        ];
    }

    function test_facing_edges(data) {
        const panel = findChild(window, "tutorialPanel");
        const bars = [
            {
                name: "appBar",
                rect: Qt.rect(0, 0, window.width, 77)
            },
            {
                name: "statusBar",
                rect: Qt.rect(0, 658, window.width, 42)
            },
            {
                rect: data.target
            }
        ];
        const width = 270, height = 125;
        const placement = panel.choosePlacement({
            rect: data.target
        }, [data.side], bars, [], [], width, height, false);
        verify(placement);
        compare(placement.side, data.side);
        compare(placement.anchor, data.tip);
        compare(placement.offset, 0);
        const outer = Qt.rect(placement.x, placement.y, width, height);
        verify(bars.every(entry => !panel.intersects(outer, entry.rect)));
    }

    function test_arrow_centre_and_clamp() {
        tryCompare(panel.parent, "width", 1440);
        tryCompare(panel.parent, "height", 900);
        const target = Qt.rect(350, 180, 40, 30);
        const clear = [
            {
                rect: target
            }
        ];
        const geometry = {
            rect: target
        };
        const centre = panel.choosePlacement(geometry, ["below"], clear, [], [], 240, 120, false);
        compare(centre.x, 250);
        compare(centre.offset, 0);

        const nearby = Qt.rect(488, 222, 22, 75);
        const moved = panel.choosePlacement(geometry, ["below"], [...clear,
            {
                rect: nearby
            }
        ], [], [], 240, 120, false);
        compare(moved.x, 247);
        compare(moved.offset, 3);
        compare(moved.anchor, Qt.point(370, 210));

        const edge = Qt.rect(5, 180, 40, 30);
        const clamped = panel.choosePlacement({
            rect: edge
        }, ["below"], [
            {
                rect: edge
            }
        ], [], [], 240, 120, false);
        compare(clamped.x, 1);
        compare(clamped.offset, -96);
        compare(clamped.anchor, Qt.point(25, 210));
    }

    function test_visible_frames_and_painted_arrow() {
        openTiedProject();
        const panel = findChild(window, "tutorialPanel");
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-3.5");
        verify(lesson);
        const ba = lesson.steps.find(step => step.target === "parameters.free@structure.atom_sites.Ba.adp_iso");
        const alias = lesson.steps.find(step => step.target === "alias.parameter.1");
        const category = lesson.steps.find(step => step.check === "pick:parameters.category=Atomic displacement");
        verify(ba && alias && category);
        const stepFor = (target, page, tab) => ({
                    title: "Inspect the control",
                    text: "Find the highlighted control.",
                    target,
                    page,
                    tab,
                    check: ""
                });

        function show(step, setup = null) {
            const inspect = stepFor(step.target, step.page, step.tab);
            panel.begin({
                id: "test-visible-frame",
                title: "Control outline",
                completion: [],
                steps: setup ? [setup, inspect] : [inspect]
            }, false);
            if (setup) {
                tryVerify(() => panel.placedTarget?.objectName === setup.target && !panel.settling);
                panel.forward();
            }
            tryVerify(() => panel.current.target === step.target && panel.placedTarget && panel.outlineBox?.visible && panel.opacity === 1 && !panel.settling, 15000, step.target);
            return panel.placedTarget;
        }
        function verifyOutline(frame) {
            const rect = ItemLocator.visibleRect(frame);
            const expected = Qt.rect(rect.x + 2, rect.y + 2, rect.width - 4, rect.height - 4);
            compare(ItemLocator.sceneRect(panel.outlineBox), expected);
            compare(panel.outlineBox.radius, Math.min(frame.radius ?? 0, expected.width / 2, expected.height / 2));
            return expected;
        }
        const button = show(stepFor("appBar.button.preferences", "analysis", ""));
        compare(button.objectName, "appBar.button.preferences");
        verifyOutline(button.background);
        compare(panel.side, "below");
        compare(panel.coverageProblem(), "");
        verify(panel.inspectedArrowClamp.startsWith("appBar.button.preferences below "));
        const arrow = panel.paintedArrow();
        verify(arrow?.tip);
        fuzzyCompare(Math.abs(arrow.tip.y - arrow.base0.y), 0.9 * EaStyle.Sizes.fontPixelSize, 0.01);
        fuzzyCompare(Math.abs(arrow.base1.x - arrow.base0.x), 1.2 * EaStyle.Sizes.fontPixelSize, 0.01);
        closeTutorial();

        const checkbox = show(ba, category);
        verify(checkbox.objectName.startsWith("parameters.free."));
        verify(checkbox.indicator !== checkbox);
        verifyOutline(checkbox.indicator);
        closeTutorial();

        const switchBox = show(stepFor("structure.appearance.cell", "structure", "settings"));
        compare(switchBox.objectName, "structure.appearance.cell");
        verify(switchBox.width > switchBox.indicator.width);
        verifyOutline(switchBox.indicator);
        closeTutorial();

        const combo = show(alias);
        compare(combo.objectName, "alias.parameter.1");
        verify(combo.displayText.endsWith("Ba.adp_iso"));
        verifyOutline(combo);
        const ink = combo.tutorialContents[0];
        verify(ink.segments.some(segment => segment.icon));
        for (const part of [ink, combo.indicator]) {
            const r = ItemLocator.visibleRect(part);
            const inner = ItemLocator.sceneRect(panel.outlineBox);
            verify(r.width > 0 && r.height > 0);
            const border = panel.outlineBox.border.width;
            verify(r.x >= inner.x + border && r.x + r.width <= inner.x + inner.width - border);
        }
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
        openTiedProject();
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-3.5");
        const category = lesson.steps.find(step => step.check === "pick:parameters.category=Atomic displacement");
        const freeBa = lesson.steps.find(step => step.target === "parameters.free@structure.atom_sites.Ba.adp_iso");
        verify(category && freeBa);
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
        closeTutorial();

        const aliases = Session.project.analysis.aliases;
        for (let count = aliases.rowCount(); count < 2; ++count)
            aliases.append();
        verify(aliases.rowCount() >= 2);
        const pickBa = lesson.steps.find(step => step.target === "alias.parameter.1");
        verify(pickBa);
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
        verify(lesson);
        tryVerify(() => panel.tutorial === null && !Session.hasProjectSetAside);
        AppState.tutorialRequested(lesson);
        tryVerify(() => panel.opened && !panel.settling);
        panel.forward();
        tryVerify(() => panel.placedTarget?.objectName === "home.start" && panel.opacity === 1);
        const start = panel.placedTarget;
        const step = panel.step;
        // Frames drawn while the card was not fully shown.
        const frames = hiddenFrames.createObject(window, {
            target: window
        });
        mouseClick(start);
        tryVerify(() => panel.shownStep === step + 1 && panel.placedTarget?.objectName === "examples.search");
        compare(frames.count, 0, "the card shows in every frame");

        mouseClick(ItemLocator.find(window, "appBar.tab.home"));
        tryCompare(panel, "targetHelp", "Open the Project page to find this control.");
        compare(panel.opacity, 1);
        verify(!panel.outlineBox.visible);

        mouseClick(ItemLocator.find(window, "appBar.tab.project"));
        tryVerify(() => panel.placedTarget?.objectName === "examples.search" && panel.outlineBox.visible);
        compare(panel.targetHelp, "");
        compare(frames.count, 0, "the card shows in every frame");
        verify(frames.drawn > 0, "frames were drawn");
        frames.destroy();
    }

    Component {
        id: hiddenFrames

        Connections {
            property int count: 0
            property int drawn: 0
            function onAfterAnimating() {
                ++drawn;
                if (panel.opacity < 1)
                    ++count;
            }
        }
    }
}
