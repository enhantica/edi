// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "ExampleProjects.js" as FixedExamples
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "UiInteraction.js" as Ui

// A row of Excluded regions or Constraints waits while it is typed and is applied when it is left. Each case works the
// main window as a user does, on the LBCO example with its two regions and, for the constraints, two free displacements.
TestCase {
    id: test
    name: "RowEntry"
    when: windowShown

    property var app: null
    property url folder
    readonly property var project: Session.project
    readonly property string excluded: "excludedRegions.list"

    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        RunLog.dismissCrash();
        app = application.createObject(null, {
            width: 1500,
            height: 1000
        });
        verify(app !== null, "The main window loads");
        app.visible = true;
        app.requestActivate();
        tryVerify(() => app.active, 5000, "The main window takes the keys");
    }
    function cleanup() {
        const ok = question();
        if (ok)
            SettingsProof.key(ok, Qt.Key_Escape);
        tryVerify(() => question() === null, 5000, "No question stays open after a test");
        Session.closeProject();
    }
    function cleanupTestCase() {
        app?.destroy();
    }

    function ready() {
        tryVerify(() => project.readyForEdit() && !project.calculating, 30000, "The project takes edits");
    }
    function control(name) {
        return Ui.find(Ui.page(app), name, true);
    }
    function open(page, tab, group, prepare) {
        folder = SettingsProof.copyProject(FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt"));
        if (prepare)
            prepare();
        verify(Session.openProject(folder), "The example opens: " + Session.lastError);
        ready();
        AppState.open(page);
        tryVerify(() => Ui.preparingWorkflowTabs(app).length === 0, 15000, "The pages are made");
        tryVerify(() => !Ui.moving(Ui.page(app)), 5000, "The page is shown");
        Ui.selectSidebarTab(test, Ui.page(app), tab);
        Ui.expandGroup(test, Probe, app, group);
    }
    function openRegions() {
        open(AppState.Page.Experiment, "basic", "group.excluded_region");
        compare(ranges(), [[0, 5], [165, 180]], "The example has its two regions");
    }
    function press(item) {
        Ui.scrollIntoView(item);
        tryVerify(() => Ui.exposed(item) && !Ui.moving(Ui.page(app)), 5000, "The control can be pressed");
        let delay = 0;
        for (let parent = item.parent; parent; parent = parent.parent)
            if (typeof parent.pressDelay === "number")
                delay = Math.max(delay, parent.pressDelay + 1);
        const point = Ui.clickPoint(item);
        mouseClick(item, point.x, point.y, undefined, undefined, delay);
    }
    function type(name, text) {
        tryVerify(() => control(name) !== null, 5000, "The table shows the field " + name);
        press(control(name));
        tryCompare(control(name), "activeFocus", true, 2000, "The field takes the keys");
        verify(SettingsProof.type(control(name), text), "The text is typed");
    }
    function enter(name, text) {
        type(name, text);
        SettingsProof.key(control(name), Qt.Key_Return);
    }
    function addRow(button, list) {
        const count = control(list).count;
        press(control(button));
        tryCompare(control(list), "count", count + 1, 2000, "Add makes one row");
        return count;
    }
    // The row itself: whether it waits, is refused, and its colour says so.
    function shows(list, at, state) {
        const colours = {
            waiting: Style.Colors.themeRowWaiting,
            refused: Style.Colors.themeRowRefused
        };
        tryVerify(() => {
            const row = control(list).itemAtIndex(at);
            return row && row.waiting === (state !== "applied") && row.refused === (state === "refused");
        }, 5000, "The row is " + state);
        if (state !== "applied")
            tryVerify(() => Qt.colorEqual(control(list).itemAtIndex(at).color, colours[state]), 2000, "The colour of the row says that it is " + state);
    }
    // The regions of the project, not the rows of the table.
    function ranges() {
        const text = project.currentExperiment.text.inputText.split("_excluded_region.end\n")[1] ?? "";
        return text.split("\n\n")[0].split("\n").filter(line => line !== "").map(line => line.split(/\s+/).slice(-2).map(Number));
    }
    function unchanged() {
        compare(ranges(), [[0, 5], [165, 180]], "The project has only its own regions");
        verify(!project.canUndo, "Nothing was added to Undo");
    }
    function undoOnce() {
        ready();
        verify(project.canUndo, "The applied row can be undone");
        project.undo();
        ready();
        verify(!project.canUndo, "The row was one step of Undo");
    }
    function question() {
        return Ui.find(Ui.windowRoot(app), "entry.question.ok");
    }

    function test_new_region_waits_and_is_applied_as_one_step_data() {
        return [
            {
                tag: "Enter",
                leave: () => SettingsProof.key(control("excludedRegion.end.2"), Qt.Key_Return)
            },
            {
                tag: "a press outside the row",
                leave: () => press(control("mainArea.tab.pattern"))
            },
            {
                tag: "another tab",
                leave: () => press(control("sideBar.tab.extras"))
            }
        ];
    }
    function test_new_region_waits_and_is_applied_as_one_step(data) {
        openRegions();
        const at = addRow("excludedRegions.append", excluded);
        compare(at, 2, "The new row is the last one");
        shows(excluded, at, "waiting");
        tryCompare(control("excludedRegion.start.2"), "activeFocus", true, 2000, "The cursor is in its start");
        unchanged();
        verify(SettingsProof.type(control("excludedRegion.start.2"), "20"), "The start is typed");
        SettingsProof.key(control("excludedRegion.start.2"), Qt.Key_Return);
        tryCompare(control("excludedRegion.end.2"), "activeFocus", true, 2000, "Enter goes on to the end, which is empty");
        shows(excluded, at, "waiting");
        unchanged();
        verify(SettingsProof.type(control("excludedRegion.end.2"), "30"), "The end is typed");
        unchanged();
        data.leave();
        tryVerify(() => ranges().length === 3, 5000, "The complete row is applied when it is left");
        compare(ranges()[2], [20, 30], "The region has the typed start and end");
        if (data.tag !== "another tab")
            shows(excluded, at, "applied");
        undoOnce();
        unchanged();
    }

    function test_refused_region_keeps_its_text_and_says_why() {
        openRegions();
        const at = addRow("excludedRegions.append", excluded);
        enter("excludedRegion.start.2", "20");
        enter("excludedRegion.end.2", "10");
        shows(excluded, at, "refused");
        const reason = control("excludedRegions.problem");
        verify(reason !== null, "The reason is shown below the table");
        verify(/^Not applied: .*end, 10, is before the start, 20/.test(reason.text), "It names what is wrong: " + reason.text);
        compare([control("excludedRegion.start.2").text, control("excludedRegion.end.2").text].map(Number), [20, 10], "The row keeps what was typed");
        unchanged();
        type("excludedRegion.end.2", "30");
        press(control("mainArea.tab.pattern"));
        tryVerify(() => ranges().length === 3, 5000, "The corrected row is applied");
        shows(excluded, at, "applied");
        compare(control("excludedRegions.problem"), null, "The reason goes with the correction");
        undoOnce();
        unchanged();
    }

    function test_escape_takes_back_what_was_typed() {
        openRegions();
        addRow("excludedRegions.append", excluded);
        enter("excludedRegion.start.2", "20");
        tryCompare(control("excludedRegion.end.2"), "activeFocus", true, 2000, "The cursor is in the new row");
        SettingsProof.key(control("excludedRegion.end.2"), Qt.Key_Escape);
        tryCompare(control(excluded), "count", 2, 2000, "Escape takes a new row away");
        unchanged();

        type("excludedRegion.start.0", "3");
        press(control("excludedRegion.end.0"));
        shows(excluded, 0, "waiting");
        compare(Number(control("excludedRegion.start.0").text), 3, "The typed start waits while the cursor is in the same row");
        unchanged();
        SettingsProof.key(control("excludedRegion.end.0"), Qt.Key_Escape);
        shows(excluded, 0, "applied");
        compare(Number(control("excludedRegion.start.0").text), 0, "Escape shows the applied start again");
        unchanged();
    }

    function test_save_applies_a_complete_row_and_leaves_a_refused_one_out_data() {
        return [
            {
                tag: "complete",
                end: "30",
                saved: true
            },
            {
                tag: "refused",
                end: "10",
                saved: false
            }
        ];
    }
    function test_save_applies_a_complete_row_and_leaves_a_refused_one_out(data) {
        openRegions();
        // A waiting row alone is no change to save.
        project.title = project.title + ", changed";
        ready();
        const at = addRow("excludedRegions.append", excluded);
        enter("excludedRegion.start.2", "20");
        type("excludedRegion.end.2", data.end);
        shows(excluded, at, "waiting");
        const save = Ui.find(Ui.windowRoot(app), "appBar.button.save");
        verify(save !== null && save.enabled, "The changed project can be saved");
        press(save);
        tryVerify(() => !project.saving && !project.modified, 15000, "The project is saved: " + Session.lastError);
        const written = SettingsProof.text(folder, "experiments/hrpt.edi");
        compare(/^\S+ 20 30$/m.test(written), data.saved, "The file has the region only when it could be applied");
        verify(!/^\S+ 20 10$/m.test(written), "A refused region is never written");
        shows(excluded, at, data.saved ? "applied" : "refused");
        if (!data.saved)
            compare([control("excludedRegion.start.2").text, control("excludedRegion.end.2").text].map(Number), [20, 10], "The refused row keeps what was typed");
    }

    function openConstraints() {
        open(AppState.Page.Analysis, "extras", "group.constraint", () => {
            const analysis = SettingsProof.text(folder, "analysis/analysis.edi");
            const tie = analysis.indexOf("loop_\n_constraint.id");
            verify(tie > 0, "The example has its constraint");
            verify(SettingsProof.write(folder, "analysis/analysis.edi", analysis.slice(0, tie)), "The project starts without a constraint");
            const model = SettingsProof.text(folder, "structures/lbco.edi");
            verify(model.includes("Ba Ba 0 0 0 a 0.5 0.5 Biso"), "The example has its Ba atom");
            verify(SettingsProof.write(folder, "structures/lbco.edi", model.replace("Ba Ba 0 0 0 a 0.5 0.5 Biso", "Ba Ba 0 0 0 a 0.5 0.7() Biso")), "Ba starts free, with a value of its own");
        });
    }
    function state() {
        const ba = project.parameterNamed("lbco.atom_site.Ba.adp_iso");
        return [ba.value, ba.free, project.analysis.text.text.includes("_constraint.")];
    }

    function test_constraint_asks_before_it_ends_a_free_state() {
        openConstraints();
        compare(state(), [0.7, true, false], "Ba is free and no constraint sets it");
        const at = addRow("constraints.append", "constraints.list");
        shows("constraints.list", at, "waiting");
        compare(control("constraint.expression.0").text, "biso_Ba = biso_La", "Add suggests the link of the two displacements");
        tryCompare(control("constraint.expression.0"), "activeFocus", true, 2000, "The cursor is in the suggested expression");
        SettingsProof.key(control("constraint.expression.0"), Qt.Key_Return);
        tryVerify(() => question() !== null, 5000, "The app asks before it applies the constraint");
        const asked = Ui.text(Ui.windowRoot(app));
        verify(asked.includes("B of Ba is free now") && asked.includes("biso_Ba = biso_La") && /from 0\.70* to 0\.50*/.test(asked), "The question names the parameter, the constraint and both values");
        compare(state(), [0.7, true, false], "Nothing has changed while the question is open");

        const buttons = Array.from(question().parent.children);
        const cancel = buttons.find(button => button.text === "Cancel");
        verify(cancel !== undefined, "The question can be cancelled");
        mouseClick(cancel);
        tryVerify(() => question() === null, 5000, "Cancel closes the question");
        shows("constraints.list", at, "waiting");
        compare(state(), [0.7, true, false], "Cancel changes nothing");
        verify(!project.canUndo, "Cancel leaves nothing in Undo");

        press(control("constraint.expression.0"));
        SettingsProof.key(control("constraint.expression.0"), Qt.Key_Return);
        tryVerify(() => question() !== null, 5000, "Enter asks again");
        mouseClick(question());
        tryVerify(() => question() === null, 5000, "OK closes the question");
        shows("constraints.list", at, "applied");
        ready();
        compare(state(), [0.5, false, true], "The constraint sets Ba to the value of La and ends its free state");
        undoOnce();
        compare(state(), [0.7, true, false], "One Undo gives back the value and the free state");
    }

    function agree() {
        tryVerify(() => question() !== null, 5000, "The app asks before a free state ends");
        mouseClick(question());
        tryVerify(() => question() === null, 5000, "OK closes the question");
        ready();
    }

    // A free mark is given back only to the parameter the constraint sets when it goes.
    function test_a_mark_the_user_cleared_stays_cleared_data() {
        return [
            {
                tag: "removed",
                control: "constraint.remove.0"
            },
            {
                tag: "switched off",
                control: "constraint.enabled.0"
            }
        ];
    }
    function test_a_mark_the_user_cleared_stays_cleared(data) {
        openConstraints();
        const ba = () => project.parameterNamed("lbco.atom_site.Ba.adp_iso");
        const la = () => project.parameterNamed("lbco.atom_site.La.adp_iso");
        verify(ba().free && la().free, "Both displacements start free");
        const at = addRow("constraints.append", "constraints.list");
        enter("constraint.expression.0", "biso_Ba = 0.6");
        agree();
        shows("constraints.list", at, "applied");
        compare([ba().free, la().free], [false, true], "The constraint ends the free state of Ba");
        enter("constraint.expression.0", "biso_La = 0.6");
        agree();
        shows("constraints.list", at, "applied");
        compare([ba().free, la().free], [true, false], "The changed constraint sets La, and Ba is free again");
        ba().free = false;
        ready();
        verify(!ba().free, "The user clears Free of Ba");
        press(control(data.control));
        tryVerify(() => la().free, 5000, "La is free again without the constraint");
        ready();
        verify(!ba().free, "Ba stays fixed, as the user left it");
    }
}
