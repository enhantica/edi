// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

// What the fit results say below their tables, and the steps of Auto fit. The agreed lines are in
// tests/fixtures/fit_notes/notes.txt, which the Python and the native tests read too.
Item {
    id: root

    width: 1400
    height: 900

    FitResultsDialog {
        id: dialog

        parent: root
    }

    TestCase {
        id: test
        name: "FitResultNotes"
        when: windowShown

        readonly property string missing: "Something may be missing: absorption, surface roughness, atom type."

        function cleanup() {
            const steps = findChild(dialog, "fit.steps");
            if (steps)
                steps.close();
            dialog.close();
            tryVerify(() => !dialog.visible, 5000, "The results window closes after the test");
            Session.closeProject();
            Probe.releaseScratchProjects();
        }
        function open(name) {
            const copy = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/fit_notes/" + name));
            verify(Session.openProject(copy), "The project of the test opens: " + Session.lastError);
            tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 20000, "The project is calculated and ready");
            return Session.project.fit;
        }
        function lines(fit) {
            return Array.from(fit.results.notes).map(note => note.title + ": " + note.text);
        }
        function show() {
            dialog.open();
            tryVerify(() => dialog.opened, 5000, "The results window opens");
            verify(waitForPolish(dialog.contentItem), "The results window is laid out");
        }
        // The rows are visual children of a Repeater's parent, not its QObject children.
        function named(item, name) {
            if (item.objectName === name)
                return item;
            for (const child of item.children) {
                const found = named(child, name);
                if (found)
                    return found;
            }
            return null;
        }
        // The words as drawn, without the colour of the title.
        function drawn(index) {
            const label = named(dialog.contentItem, "fit.results.note." + index);
            verify(label !== null && label.visible, "A note is drawn below the tables: " + index);
            return label.text.replace(/<[^>]*>/g, "");
        }
        // The button, or null where none is drawn: a fit without steps has none.
        function stepsButton() {
            const button = named(dialog.footer, "fit.results.steps");
            return button !== null && button.visible ? button : null;
        }
        function finish(fit) {
            tryVerify(() => !fit.running && fit.outcome !== "" && Session.project.readyForEdit(), 60000, "The fit ends and the project has its result");
        }

        function test_a_saved_fit_shows_the_agreed_lines() {
            const fit = open("stored");
            const agreed = SettingsProof.text(Probe.repoUrl("tests/fixtures/fit_notes"), "notes.txt").trim().split("\n");
            compare(agreed.length, 2, "The agreed lines are read from their file");
            compare(lines(fit), agreed, "The app says what Python and the command line say");
            compare(Array.from(fit.results.notes).map(note => note.serious), [true, false], "Only what cannot be true is red");
            show();
            for (let index = 0; index < agreed.length; ++index)
                compare(drawn(index), agreed[index], "The window draws the agreed line");
            compare(stepsButton(), null, "A saved fit has no button for steps");
        }

        function test_auto_fit_says_what_it_held_and_lists_its_steps() {
            const fit = open("angle-absorbed");
            // The same fixture starts with free parameters for the ordinary Fit witness.
            for (const {parameter} of Probe.rows(Session.project.parameters)) {
                if (parameter.free)
                    parameter.free = false;
            }
            tryVerify(() => fit.autoFitOffered, 10000, "Auto fit is offered for the project");
            fit.startAuto();
            finish(fit);
            const held = lines(fit).filter(line => line.startsWith("Held at 0: "));
            compare(held.length, 1, "One note says what Auto fit held: " + lines(fit).join("; "));
            const parts = /^Held at 0: B of Fe, it would be (−[0-9.]+\([0-9]+\))\. (.*)$/.exec(held[0]);
            verify(parts !== null && parts[2] === test.missing, "It gives the value and what may be missing: " + held[0]);
            verify(!lines(fit).some(line => line.startsWith("Not physical")), "The values that are kept can all be true");

            const steps = Array.from(fit.results.steps);
            verify(steps.length >= 2, "Auto fit took more than one step");
            compare(steps[0].mark, "kept", "The first fit is kept");
            const last = steps[steps.length - 1];
            compare([last.mark, last.text, last.reason], ["held", "B of Fe held at 0", "It would be " + parts[1]],
                    "The last step is the one that held B");
            show();
            const button = stepsButton();
            verify(button !== null && button.enabled, "The button for the steps is shown after Auto fit");
            mouseClick(button);
            const list = findChild(dialog, "fit.steps");
            tryVerify(() => list !== null && list.opened, 5000, "The button opens the list of steps");
            verify(waitForPolish(list.contentItem), "The list of steps is laid out");
            for (let index = 0; index < steps.length; ++index) {
                compare(named(list.contentItem, "fit.steps.text." + index).text, steps[index].text, "Each step has its row");
                compare(named(list.contentItem, "fit.steps.chi." + index).text, steps[index].chiSquare, "Each row gives the step's chi-square");
            }
            compare(named(list.contentItem, "fit.steps.row." + steps.length), null, "There is no row more than there are steps");
        }

        function test_a_plain_fit_has_a_note_and_no_steps() {
            const fit = open("angle-absorbed");
            tryVerify(() => fit.available, 10000, "The project can be fitted");
            fit.start();
            finish(fit);
            const notes = lines(fit).filter(line => line.startsWith("Not physical: "));
            compare(notes.length, 1, "One note names the B below zero: " + lines(fit).join("; "));
            verify(/^Not physical: B of Fe is −[0-9.]+\([0-9]+\)\. /.test(notes[0]) && notes[0].endsWith(test.missing),
                   "It gives the value and what may be missing: " + notes[0]);
            compare(fit.results.steps.length, 0, "A plain fit has no steps");
            show();
            compare(stepsButton(), null, "A plain fit has no button for steps");
        }
    }
}
