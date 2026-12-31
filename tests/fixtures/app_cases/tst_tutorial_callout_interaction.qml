// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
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
        verify(Session.openProject(ExampleRoots.fixedUrl("pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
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
        const wide = panel.choosePlacement({
            rect: toolbarButton
        }, ["below"], clear, [], [], 26 * em, 150);
        verify(wide && wide.side === "", "A wide card falls back without an arrow when it cannot fit below");
        verify(!panel.intersects(Qt.rect(wide.x, wide.y, 26 * em, 150), projectTitle), "A wide fallback leaves the project title readable");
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
        const cardWidth = 280, cardHeight = 75;
        const position = panel.choosePlacement({rect: target}, ["above"], [{rect: controls}, {rect: target}],
                                               [], [], cardWidth, cardHeight);
        verify(position, "A crowded window still has a clear place for the requested card size");
        compare(position.side, "", "The crowded top edge uses an unanchored fallback");
        const card = Qt.rect(position.x, position.y, cardWidth, cardHeight);
        verify(!panel.intersects(card, target), "The fallback leaves the tutorial target clear");
        verify(!panel.intersects(card, controls), "The fallback leaves the surrounding controls clear");

        window.width = 1024;
        window.height = 700;
        const dialog = resultsDialog.createObject(window);
        dialog.open();
        tryVerify(() => dialog.opened);
        const list = findChild(dialog, "test.resultsList");
        const popup = panel.popupOf(list);
        verify(popup);
        const targetRect = ItemLocator.visibleRect(list);
        const dialogRect = ItemLocator.visibleRect(popup);
        const compactWidth = 80, compactHeight = 120;
        const placement = panel.choosePlacement({rect: targetRect}, ["left"], [{rect: dialogRect}],
                                                [], [], compactWidth, compactHeight);
        verify(placement, "A results dialog can keep its own position and still leave room for the card");
        const placed = Qt.rect(placement.x, placement.y, compactWidth, compactHeight);
        verify(!panel.intersects(placed, dialogRect), "The card clears the results dialog while its list stays readable");
        dialog.close();
        dialog.destroy();
    }

    function test_standard_footer_button_has_room_for_a_fixed_arrow() {
        window.width = 1024;
        window.height = 700;
        const dialog = createTemporaryObject(resultsDialog, window);
        verify(dialog, "The results dialog can be opened beside the real tutorial card");
        dialog.open();
        tryVerify(() => dialog.opened, 5000, "The results dialog settles before its footer is targeted");
        const ok = dialog.standardButton(Dialog.Ok);
        verify(ok, "The results dialog supplies a real standard OK button");
        ok.objectName = "test.resultsOkay";
        const original = ItemLocator.visibleRect(ok);
        const padding = dialog.footer.rightPadding;
        panel.begin({
            id: "test-results-footer",
            title: "Fit results",
            completion: [],
            steps: [{
                title: "Close the fit results",
                text: "Confirm the fitted values with OK.",
                target: ok.objectName,
                page: "home",
                check: ""
            }]
        }, false);
        verifyClearArrow(ok);
        compare(ItemLocator.visibleRect(ok), original, "The anchored card leaves the standard button in its original place");
        compare(dialog.footer.rightPadding, padding, "The anchored card leaves footer padding unchanged");
        closeTutorial();
        dialog.close();
        dialog.destroy();
    }

    function test_dialog_leading_control_has_room_for_a_fixed_arrow_data() {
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

    function test_dialog_leading_control_has_room_for_a_fixed_arrow(data) {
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
        const padding = dialog.leftPadding;
        const original = ItemLocator.visibleRect(target);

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
        verifyClearArrow(target);
        compare(ItemLocator.visibleRect(target), original, "The leading control stays at its original alignment while the card points to it");
        if (dialog.modal)
            verify(dialog.z > panel.z, "The modal dialog stays above the tutorial");
        closeTutorial();
        tryCompare(dialog, "leftPadding", padding, 5000, "Finishing the tutorial leaves the dialog's original padding");
        compare(ItemLocator.visibleRect(target), original, "Finishing the tutorial leaves the leading control aligned");
        dialog.close();
    }

    function verifyClearArrow(target) {
        tryVerify(() => panel.placedTarget === target && panel.outlineBox?.visible && panel.paintedArrow()?.tip && !panel.settling && panel.opacity === 1,
                  5000, "The real card settles with a painted arrow to the named dialog control");
        compare(panel.coverageProblem(), "", "The anchored card keeps the dialog controls readable");
        const element = ItemLocator.visibleRect(target);
        const frame = ItemLocator.sceneRect(panel.outlineBox);
        const card = ItemLocator.sceneRect(panel.background);
        verify(!panel.intersects(card, frame) && !panel.intersects(card, element), "The card clears both the frame and the dialog control");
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
        // A 2 px line outside the element: 1 px from one that draws a box, and 4 px from one that is only text and icons.
        function verifyOutline(frame, boxed) {
            const rect = ItemLocator.visibleRect(frame);
            const out = boxed ? 3 : 6;
            const outline = ItemLocator.sceneRect(panel.outlineBox);
            const left = Math.floor(rect.x) - out, right = Math.ceil(rect.x + rect.width) + out;
            const top = Math.max(0, Math.floor(rect.y) - out), bottom = Math.min(window.height, Math.ceil(rect.y + rect.height) + out);
            compare(outline.y, top);
            compare(outline.height, bottom - top);
            if (boxed) {
                compare(outline.x, left);
                compare(outline.width, right - left);
            } else {
                verify(outline.x >= left && outline.x + outline.width <= right);
            }
            if (top > 0)
                compare(panel.outlineBox.topLeftRadius, Math.min(boxed ? (frame.radius ?? 0) + out : 5, outline.width / 2, outline.height / 2));
        }
        const button = show(stepFor("appBar.button.preferences", "analysis", ""));
        compare(button.objectName, "appBar.button.preferences");
        verifyOutline(button.background, true);
        verify(["below", "left"].includes(panel.side), "The Preferences card points below or left according to the loaded sidebar");
        compare(panel.coverageProblem(), "", "The painted arrow reaches the focused frame without obscuring Preferences");
        verify(panel.inspectedArrowClamp.startsWith("appBar.button.preferences " + panel.side + " "),
               "The visible Preferences arrow is clamped along its actual card edge");
        const arrow = panel.paintedArrow();
        verify(arrow?.tip);
        fuzzyCompare(Math.hypot(arrow.tip.x - (arrow.base0.x + arrow.base1.x) / 2,
                                arrow.tip.y - (arrow.base0.y + arrow.base1.y) / 2), 0.9 * EaStyle.Sizes.fontPixelSize, 0.01,
                     "The Preferences arrow keeps its full length on either side");
        fuzzyCompare(Math.hypot(arrow.base1.x - arrow.base0.x, arrow.base1.y - arrow.base0.y), 1.2 * EaStyle.Sizes.fontPixelSize, 0.01,
                     "The Preferences arrow keeps its full base on either side");
        closeTutorial();

        const checkbox = show(ba, category);
        verify(checkbox.objectName.startsWith("parameters.free."));
        verify(checkbox.indicator !== checkbox);
        verifyOutline(checkbox.indicator, true);
        closeTutorial();

        const switchBox = show(stepFor("report.contents.charts", "report", "basic"));
        compare(switchBox.objectName, "report.contents.charts");
        verify(switchBox.width > switchBox.indicator.width);
        // The tick and the drawn text share the frame, with a text's room on all four sides and its corners.
        const tick = ItemLocator.visibleRect(switchBox.indicator), words = switchBox.contentItem;
        const start = words.mapToItem(null, words.leftPadding, (words.height - words.contentHeight) / 2);
        const right = Math.max(tick.x + tick.width, start.x + words.contentWidth), bottom = Math.max(tick.y + tick.height, start.y + words.contentHeight);
        const framed = ItemLocator.sceneRect(panel.outlineBox);
        compare(framed.x, Math.floor(Math.min(tick.x, start.x)) - 6);
        compare(framed.y, Math.floor(Math.min(tick.y, start.y)) - 6);
        compare(framed.x + framed.width, Math.ceil(right) + 6);
        compare(framed.y + framed.height, Math.ceil(bottom) + 6);
        for (const corner of ["topLeftRadius", "topRightRadius", "bottomLeftRadius", "bottomRightRadius"])
            compare(panel.outlineBox[corner], 5);
        closeTutorial();

        const combo = show(alias);
        compare(combo.objectName, "alias.parameter.1");
        verify(combo.displayText.endsWith("Ba.adp_iso"));
        verifyOutline(combo, false);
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

    Component {
        id: obstacleTree

        Item {
            x: 40
            y: 60
            width: 300
            height: 200
            property alias plot: plottedItem

            Item {
                id: plottedItem
                x: 180
                width: 100
                height: 80
                function tutorialPlotted() {
                    return true;
                }
            }

            Item {
                x: 10
                y: 20
                width: 100
                height: 100
                property bool collapsible: true

                Button {
                    x: 5
                    y: 45
                    width: 80
                    height: 24
                    Button {
                        width: 10
                        height: 10
                    }
                }
            }

            Button {
                visible: false
                x: 120
                width: 50
                height: 20
            }
        }
    }

    function test_obstacle_inventory_uses_visible_geometry() {
        const fixture = createTemporaryObject(obstacleTree, window.contentItem);
        verify(fixture, "The obstacle witness is attached to the live window");
        const inventory = ItemLocator.cardObstacles(fixture, 18);
        compare(inventory.plots.length, 1, "The visible plot appears once in the placement inventory");
        compare(inventory.plots[0], fixture.plot, "Placement receives the exact plotted item");
        compare(inventory.controls.length, 2, "The group and its visible button count once each");
        compare(inventory.controls[0], Qt.rect(50, 80, 100, 18), "The group contributes its title height in window coordinates");
        compare(inventory.controls[1], Qt.rect(55, 125, 80, 24), "The visible button contributes its scene rectangle without counting its children");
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
        let leastOpacity = panel.opacity;
        let frames = 0;
        const observeOpacity = () => {
            ++frames;
            leastOpacity = Math.min(leastOpacity, panel.opacity);
        };
        mouseClick(start);
        tryVerify(() => panel.shownStep === step + 1 && panel.placedTarget?.objectName === "examples.search" && panel.opacity === 1,
                  5000, "Home Start advances to the fully visible example search step");
        window.frameSwapped.connect(observeOpacity);
        try {
            mouseClick(ItemLocator.find(window, "appBar.tab.home"));
            tryCompare(panel, "targetHelp", "Open the Project page to find this control.");
            compare(panel.opacity, 1);
            verify(!panel.outlineBox.visible);

            mouseClick(ItemLocator.find(window, "appBar.tab.project"));
            tryVerify(() => panel.placedTarget?.objectName === "examples.search" && panel.outlineBox.visible && panel.opacity === 1,
                      5000, "Returning to Project restores the full card and target frame");
            compare(panel.targetHelp, "", "The page hint clears once the target is back");
            verify(frames > 0 && leastOpacity > 0, "The rendered card stays visible while changing and returning to the target page");
        } finally {
            window.frameSwapped.disconnect(observeOpacity);
        }
    }
}
