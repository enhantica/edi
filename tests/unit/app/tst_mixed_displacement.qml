// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import RelationUndoReference 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

// Waiting for the Crysta pin to include the displacement-kind check from ef216ef2e.
// The cases remain active so an older engine cannot silently pass qualification.
TestCase {
    id: test
    name: "MixedDisplacement"
    when: windowShown

    readonly property string source: "tests/fixtures/constraint_expressions/project"
    readonly property string analysisFile: "analysis/analysis.edi"
    readonly property string structureFile: "structures/phase.edi"
    readonly property string aId: "phase.atom_site.A.adp_iso"
    readonly property string bId: "phase.atom_site.B.adp_iso"
    readonly property string cId: "phase.atom_site.C.adp_iso"
    readonly property string oldNumbers: "Earlier versions copied the number without converting it, so the saved value may be wrong."
    readonly property string savedFitRefusal: "To undo the saved fit, first repair the constraint that does not hold, or switch it off and correct the values it set. Then save the project and open it again. Undo restores only the start values the file holds."
    property var app

    Component {
        id: application
        Main {}
    }

    function init() {
        Session.closeProject();
        AppState.reset();
        app = application.createObject(null, {width: 1500, height: 1000, visible: true});
        verify(app !== null, "The constraint cases use the production app window");
        app.requestActivate();
        tryVerify(() => app.active, 5000, "The window accepts the editor's keys");
    }

    function cleanup() {
        closeRefusal();
        Session.closeProject();
        app.destroy();
    }

    function closeRefusal() {
        for (const name of ["change.error", "refusal.dialog"]) {
            const dialog = findChild(app, name);
            if (dialog && dialog.visible)
                dialog.close();
        }
    }

    function fixture(bKind, bValue, expression, enabled, hasFit = false) {
        const folder = SettingsProof.copyProject(Probe.repoUrl(source));
        const original = SettingsProof.text(folder, structureFile);
        const structure = original.replace("B La a Biso 0.17 0.23 0.31 0.3 0.8",
            "B La a " + bKind + " 0.17 0.23 0.31 0.3 " + bValue +
            "\nC La a Uiso 0.32 0.12 0.41 0.5 0.04");
        verify(structure !== original && SettingsProof.write(folder, structureFile, structure),
               "The fixture stores independent authored B and U numbers and an unused U alias target");
        const analysis = hasFit ? SettingsProof.text(
            Probe.repoUrl("tests/fixtures/constraint_expressions"), "mixed_saved_fit.edi"
        ) : "_edi.schema_version 3\n_fitting_mode.type single\n_minimizer.max_iterations 80\n" +
            "loop_\n_alias.id\n_alias.parameter_unique_name\na " + aId + "\nb " + bId + "\n" +
            "loop_\n_constraint.id\n_constraint.expression\n_constraint.enabled\n" +
            'tie "' + expression + '" ' + (enabled ? "true\n" : "false\n");
        verify(analysis.length > 0 && SettingsProof.write(folder, analysisFile, analysis),
               "The file holds the authored constraint and, for the Undo case, its independent saved start");
        return folder;
    }

    function ready(project) {
        tryVerify(() => !project.calculating && !project.currentExperiment.pattern.stale &&
                        project.readyForEdit(), 15000,
                  "The project has published its calculation or refusal and accepts the next edit");
    }

    function open(folder) {
        verify(Session.openProject(folder), "The desktop reader opens the authored project: " + Session.lastError);
        const project = Session.project;
        ready(project);
        return project;
    }

    function historyAndModel(project) {
        const start = Probe.rows(project.analysis.fitStart).map(row => [row.id, row.startValue, row.startUncertainty]);
        return JSON.stringify([RelationUndoObserver.state(project), project.modified,
                               project.canUndo, project.canRedo, project.undoLabel, project.redoLabel,
                               project.fit.canUndo, project.fit.iterations, start]);
    }

    function files(folder) {
        return [analysisFile, structureFile, "experiments/bank.edi", "project.edi"].map(
            name => SettingsProof.text(folder, name));
    }

    function notices() {
        return Probe.rows(Session.loadWarnings).map(row => row.message);
    }

    function mixed(text, first, second) {
        return text.includes("constraint 'tie' mixes ") && text.includes(first) && text.includes(second);
    }

    function paused(project, first, second) {
        const pattern = project.currentExperiment.pattern;
        verify(mixed(pattern.calculationError, first, second),
               "The calculation refusal names the constraint and both displacement kinds: " + pattern.calculationError);
        verify(pattern.calculationError.includes("Calculation and fitting are paused."),
               "The user is told that calculation and fitting are paused");
        const points = Probe.rows(pattern);
        verify(points.some(point => Number.isFinite(point.intensityMeas)),
               "The blocked calculation still has its measured observations");
        verify(points.every(point => !Number.isFinite(point.intensityCalc)),
               "No calculated point is shown while the constraint does not hold");
    }

    function showGroup(group) {
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => Ui.preparingWorkflowTabs(app).length === 0 && !Ui.moving(Ui.page(app)), 15000,
                  "Analysis has built and settled its page");
        Ui.selectSidebarTab(test, Ui.page(app), "extras");
        Ui.expandGroup(test, Probe, app, group);
    }

    function test_editor_refuses_mixed_constraint_data() {
        return [
            {tag: "input", bKind: "Uiso", bValue: 0.02, expression: "b = 0.02", enabled: true},
            {tag: "enable", bKind: "Uiso", bValue: 0.02, expression: "b = a", enabled: false},
            {tag: "alias-target", bKind: "Biso", bValue: 0.3, expression: "b = a", enabled: true}
        ];
    }

    function test_editor_refuses_mixed_constraint(data) {
        const folder = fixture(data.bKind, data.bValue, data.expression, data.enabled);
        const project = open(folder);
        const before = historyAndModel(project);
        const original = files(folder);
        const pattern = () => Probe.rows(project.currentExperiment.pattern).map(row => row.intensityCalc);
        const curve = pattern();
        verify(curve.some(Number.isFinite), "The valid input has a calculated pattern before the attempted edit");
        if (data.tag === "alias-target") {
            showGroup("group.alias");
            const name = "alias.parameter.0";
            Ui.click(test, Probe, app, name);
            const combo = Ui.control(Probe, app, name);
            tryCompare(combo.popup, "opened", true, 5000, "The alias picker shows the possible targets");
            verify(combo.names.includes(cId), "The independently set U value is an offered target");
            const field = Ui.find(combo.popup.contentItem.headerItem, "comboBox.search");
            verify(field !== null, "The picker has its normal search field");
            field.forceActiveFocus();
            verify(SettingsProof.type(field, cId), "The user searches for the exact new U target");
            verify(SettingsProof.key(field, Qt.Key_Return), "Enter chooses the U target");
            tryCompare(combo.popup, "visible", false, 5000, "The attempted selection closes the picker");
            compare(combo.displayText, aId, "A refused retarget leaves the original alias visible");
        } else {
            showGroup("group.constraint");
            if (data.tag === "enable") {
                Ui.click(test, Probe, app, "constraint.enabled.0");
            } else {
                const name = "constraint.expression.0";
                Ui.click(test, Probe, app, name);
                const field = Ui.control(Probe, app, name);
                tryCompare(field, "activeFocus", true, 5000, "The visible expression takes the user's keys");
                verify(SettingsProof.type(field, "b = a"), "The user enters the mixed constraint");
                verify(SettingsProof.key(field, Qt.Key_Return), "Enter submits the mixed constraint");
            }
        }
        const first = data.tag === "alias-target" ? "B (Biso)" : "A (Biso)";
        const second = data.tag === "alias-target" ? "C (Uiso)" : "B (Uiso)";
        tryVerify(() => {
            const inline = Ui.find(Ui.page(app), "constraints.problem", true);
            return [inline?.text ?? "", project.lastError, Session.lastError, ...notices()].some(
                text => mixed(text, first, second));
        }, 5000, "The refusal names the entered constraint and both actual displacement kinds");
        ready(project);
        compare(historyAndModel(project), before, "Refusal leaves all parameters, declarations and Undo history intact");
        compare(pattern(), curve, "Refusal leaves the previous calculated pattern intact");
        compare(files(folder), original, "Refusal writes none of the project files");
    }

    function test_older_project_opens_without_a_calculated_pattern_or_save() {
        const folder = fixture("Uiso", 0.3, "b = a", true);
        const original = files(folder);
        const project = open(folder);
        paused(project, "A (Biso)", "B (Uiso)");
        compare(project.parameterNamed(aId).value, 0.3, "The B value still matches the old file");
        compare(project.parameterNamed(bId).value, 0.3, "The old copied U value is preserved for the user to correct");
        tryVerify(() => notices().some(text => mixed(text, "A (Biso)", "B (Uiso)") &&
                        text.includes(oldNumbers)), 5000,
                  "The load notice names the constraint and explains precisely why earlier values may be wrong");
        const before = historyAndModel(project);
        verify(!Session.save(), "The app refuses Save while the project's mixed constraint is active");
        tryVerify(() => !Session.saveGoesOn() && mixed(Session.lastError, "A (Biso)", "B (Uiso)"),
                  5000, "Save reports the mixed constraint rather than an unrelated refusal");
        compare(historyAndModel(project), before, "Refused Save leaves the opened project and history alone");
        compare(files(folder), original, "The original project bytes survive the refused Save");
    }

    function test_saved_fit_undo_waits_for_repair_save_and_reopening_data() {
        return [{tag: "toolbar"}, {tag: "keyboard"}];
    }

    function test_saved_fit_undo_waits_for_repair_save_and_reopening(data) {
        const folder = fixture("Uiso", 0.3, "b = a", true, true);
        const original = files(folder);
        let project = open(folder);
        paused(project, "A (Biso)", "B (Uiso)");
        verify(project.canUndo && project.fit.canUndo && !project.canRedo,
               "The opened project retains the authored saved fit as an Undo step");
        compare(Probe.rows(project.analysis.fitStart).map(row => [row.id, row.startValue]),
                [["structure.A.adp_iso", 0.21]], "The saved start is loaded under its own slot name");
        compare(project.parameterNamed(aId).value, 0.3, "The fitted B differs from the saved 0.21 start");
        const before = historyAndModel(project);
        const refusal = findChild(app, "refusal.dialog");
        verify(refusal !== null && !refusal.opened, "The genuine refusal dialog starts closed");
        if (data.tag === "toolbar") {
            Ui.click(test, Probe, app, "appBar.button.undo");
        } else {
            app.contentItem.forceActiveFocus();
            verify(app.active && !app.textFocused && app.undoBlocked === "",
                   "The main window, rather than a text editor, owns the Undo shortcut");
            keyClick(Qt.Key_Z, Qt.ControlModifier);
        }
        tryCompare(refusal, "opened", true, 5000, "The attempted Undo opens a refusal for the user");
        const sentence = findChild(refusal.contentItem, "refusal.dialog.message");
        verify(sentence !== null && sentence.visible, "The refusal sentence is visibly drawn in the open dialog");
        compare(sentence.text, savedFitRefusal, "The dialog says how to repair the tie and which values Undo restores");
        compare(historyAndModel(project), before, "Refused Undo changes neither the saved fit nor the history cursor or parameters");
        compare(files(folder), original, "Refused Undo does not rewrite the saved fit");
        refusal.close();
        tryCompare(refusal, "visible", false, 5000, "The refusal closes before the user repairs the project");

        verify(project.analysis.constraints.setEnabled(0, false), "The mixed constraint can be switched off");
        ready(project);
        project.parameterNamed(bId).value = 0.02;
        ready(project);
        compare(project.parameterNamed(bId).value, 0.02, "The user corrects the former dependent U value");
        verify(Session.save() || Session.saveGoesOn(), "The repaired project can be saved: " + Session.lastError);
        tryVerify(() => !Session.saveGoesOn() && !project.saving && !project.modified,
                  10000, "The repair is saved before reopening");
        Session.closeProject();
        project = open(folder);
        compare(project.currentExperiment.pattern.calculationError, "", "The repaired file calculates again");
        compare(project.parameterNamed(aId).value, 0.3, "The repair saved the fitted B value before Undo");
        verify(project.canUndo && project.fit.canUndo, "Reopening the repaired file offers the original saved fit Undo");
        Ui.click(test, Probe, app, "appBar.button.undo");
        ready(project);
        compare(project.parameterNamed(aId).value, 0.21, "Undo restores the independently authored start");
        compare(project.parameterNamed(bId).value, 0.02, "Undo leaves the corrected value for which the file had no start");
        compare(project.analysis.fitStart.count, 0, "A successful Undo consumes the saved fit start");
        verify(project.canRedo, "The repaired Undo now advances the history to its redoable state");
    }

    function test_an_atom_type_change_stays_while_the_tie_is_paused() {
        const project = open(fixture("Biso", 0.6, "b = 2*a", true));
        const atoms = project.currentStructure.atomSites;
        const aU = 0.3 / (8 * Math.PI * Math.PI);
        compare(project.parameterNamed(bId).value, 0.6, "The B-to-B control starts with the normal tied value");
        verify(atoms.setText(0, "adpType", "Uiso"), "Changing the first atom's Type is admitted");
        ready(project);
        compare(Probe.rows(atoms)[0].adpType, "Uiso", "The first Type edit stays in the project");
        verify(Math.abs(project.parameterNamed(aId).value - aU) < 1e-10,
               "The edited atom converts its own B to U using the displacement convention");
        compare(project.parameterNamed(bId).value, 0.6, "The mixed tie does not copy the edited U into the other atom's B");
        paused(project, "A (Uiso)", "B (Biso)");

        verify(atoms.setText(1, "adpType", "Uiso"), "The second atom can move to the same displacement kind");
        ready(project);
        compare(Probe.rows(atoms).slice(0, 2).map(row => row.adpType), ["Uiso", "Uiso"],
                "Both tied atoms now use U");
        verify(Math.abs(project.parameterNamed(bId).value - 2 * aU) < 1e-10,
               "Once both use U the original constraint applies its authored factor");
        verify(Probe.rows(project.currentExperiment.pattern).some(row => Number.isFinite(row.intensityCalc)),
               "The model calculates again after both Type edits");
    }
}
