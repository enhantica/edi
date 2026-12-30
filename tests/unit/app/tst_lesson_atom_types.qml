// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

// Lesson 2.1 builds a structure from nothing. A learner can do every step, by hand as the card says and with Next,
// also where a step opens a window of its own (the atom types).
TestCase {
    id: test

    name: "LessonAtomTypes"
    when: windowShown

    property var app: null
    property var panel: null

    Component {
        id: application

        Main {
            visible: true
        }
    }

    function init() {
        app = application.createObject(null);
        verify(app !== null, "The app opens");
        app.width = 1280;
        app.height = 800;
        tryCompare(app.contentItem, "width", 1280, 3000, "The lesson uses its authored width after window restore");
        app.requestActivate();
        tryCompare(app, "active", true, 2000, "The app takes the keyboard");
        panel = findChild(app, "tutorialPanel");
        verify(panel, "The window has the tutorial card");
    }
    function cleanup() {
        panel?.stop();
        Session.closeProject();
        app?.destroy();
        app = panel = null;
    }

    function type(row) {
        return Session.project.currentStructure.atomSites.text(row, "typeSymbol");
    }
    function number() {
        return panel.step + 1 - panel.firstStep;
    }
    // The card of step `wanted` is up, and its control is on the screen.
    function atStep(wanted) {
        tryVerify(() => number() >= wanted && panel.shownStep === panel.step && !panel.settling && !panel.revealing, 15000, `Step ${wanted} is shown; the lesson is at step ${number()}`);
        compare(number(), wanted, "No step is jumped over");
    }
    function nextTo(wanted) {
        while (number() < wanted) {
            const here = number();
            atStep(here);
            panel.forward();
            tryVerify(() => number() > here, 15000, `Next does step ${here} of the lesson: ${panel.steps[panel.step].title}`);
        }
        atStep(wanted);
    }
    function openTypes(row) {
        // The mouse goes over the types above and leaves them in small moves, as a hand does. After one jump the hint
        // of the cell it rested on stays up, and it lies over the type of the next row.
        for (let above = 0; above <= row; ++above) {
            const passed = Ui.control(Probe, app, `atomSite.typeSymbol.${above}`);
            for (let k = 0; k < 12; ++k) {
                mouseMove(passed, passed.width / 2 - 20 * k, passed.height / 2 + 6 * k);
                wait(10);
            }
        }
        wait(700);
        const cell = Ui.control(Probe, app, `atomSite.typeSymbol.${row}`);
        return Ui.openAtomType(test, app, cell);
    }
    function closed(dialog) {
        tryCompare(dialog, "visible", false, 2000, "The Atom type window closes");
    }

    function byHand(row, symbol) {
        const dialog = openTypes(row);
        const field = findChild(dialog.contentItem, "atomType.search");
        field.forceActiveFocus();
        verify(SettingsProof.type(field, symbol), `${symbol} is typed in the search field`);
        keyClick(Qt.Key_Return);
        closed(dialog);
    }
    function byTile(row, symbol) {
        const dialog = openTypes(row);
        const tile = findChild(dialog.contentItem, `atomType.tile.${symbol}`);
        verify(tile, `The window has a tile for ${symbol}`);
        Ui.scrollIntoView(tile);
        const area = findChild(dialog.contentItem, "atomType.area");
        verify(area, "The natural element tile belongs to the scrollable periodic table");
        const left = tile.mapToItem(area, 0, 0).x;
        if (left < 0 || left + tile.width > area.width)
            area.contentX = Math.max(0, Math.min(area.contentWidth - area.width,
                area.contentX + left + (tile.width - area.width) / 2));
        const point = Ui.pointerAfterFrame(test, app, tile);
        // ADR-0151 decision 4 commits the natural element on a double click.
        mouseDoubleClickSequence(tile, point.x, point.y);
        closed(dialog);
    }
    function byNext(row, symbol) {
        panel.forward();
    }
    function byNextInItsWindow(row, symbol) {
        const dialog = openTypes(row);
        panel.forward();
        closed(dialog);
    }
    function byNextInAnotherWindow(row, symbol) {
        const kept = type(0);
        const dialog = openTypes(0);
        panel.forward();
        closed(dialog);
        compare(type(0), kept, "The window of another site closes without a choice");
    }

    function test_every_atom_type_step_can_be_done_data() {
        return [
            {tag: "by-hand", choose: [byHand, byHand, byHand, byHand]},
            {tag: "other-ways", choose: [byTile, byNext, byNextInItsWindow, byNextInAnotherWindow]}
        ];
    }
    function test_every_atom_type_step_can_be_done(data) {
        const lesson = Array.from(ApplicationInfo.tutorials()).find(entry => entry.id === "lesson-2.1");
        verify(lesson, "The app has lesson 2.1");
        panel.start(lesson);
        if (panel.introducing)
            panel.forward();
        tryVerify(() => panel.underway, 10000, "The lesson starts");
        ["La", "Ba", "Co", "O"].forEach((symbol, row) => {
            const step = panel.steps.findIndex(card => card.target === `atomSite.typeSymbol.${row}`) + 1 - panel.firstStep;
            verify(step > 0, `The lesson has a step for the type of site ${row + 1}`);
            nextTo(step);
            const before = type(row);
            data.choose[row](row, symbol);
            tryVerify(() => type(row) === symbol, 3000, `Site ${row + 1} is ${symbol}`);
            atStep(step + 1);
            if (row === 3) {
                Session.project.undo();
                tryVerify(() => type(row) === before, 3000, "Undo takes the choice back");
                compare(type(2), "Co", "Undo takes back one choice only");
                Session.project.redo();
                tryVerify(() => type(row) === symbol, 3000, "Redo makes the choice again");
                compare(number(), step + 1, "Undo and Redo leave the card where it is");
                tryVerify(() => Ui.control(Probe, app, "atomSite.wyckoffLetter.3") !== null, 5000, "The table is back after Redo");
            }
        });
        if (data.tag === "by-hand") {
            nextTo(panel.stepCount);
            verify(panel.atEnd, "The lesson reaches its last step");
        }
    }
}
