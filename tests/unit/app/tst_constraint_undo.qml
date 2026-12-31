import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import RelationUndoReference 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ConstraintUndo"
    when: windowShown
    property var appWindow
    Component {
        id: application
        Main {}
    }
    function init() {
        Session.closeProject();
        appWindow = application.createObject(null);
        verify(appWindow !== null, "Undo must be exercised in the production controller");
        const fixture = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/constraint_expressions/project"));
        verify(Session.openProject(fixture), "The independent declaration fixture opens from a disposable copy");
        tryVerify(() => !Session.project.calculating, 10000, "The initial implied values must settle before editing");
        verify(RelationUndoObserver.seedPriorUncertainty(Session.project), "The undo witness needs prior uncertainties that serialization omits");
    }
    function cleanup() {
        Session.closeProject();
        appWindow.destroy();
    }
    function test_each_relation_edit_data() {
        return ["alias-append", "alias-duplicate", "alias-remove", "alias-rename", "alias-retarget", "constraint-append", "constraint-duplicate", "constraint-remove", "constraint-rename", "expression", "enabled"].map(action => ({
                    tag: action,
                    action: action
                }));
    }
    function checkBrokenRelationRollback(project, action) {
        const start = RelationUndoObserver.state(project);
        verify(project.analysis.constraints.setText(1, "expression", "b = 3*a + 1"),
            "Create an earlier Undo step that changes the dependent parameter");
        tryCompare(project, "calculating", false, 10000, "The earlier expression finishes recalculating");
        const before = RelationUndoObserver.state(project);
        const parameterValues = state => JSON.stringify(JSON.parse(state).parameters.map(row => row[0]));
        verify(parameterValues(before) !== parameterValues(start), "The earlier expression changes parameter values as well as text");
        verify(project.canUndo, "The earlier edit enters the real Undo history");
        const removesAlias = action === "alias-remove";
        if (removesAlias)
            project.analysis.aliases.remove(0);
        else
            project.analysis.constraints.duplicate(1);
        const warning = findChild(appWindow, "refusal.dialog");
        verify(warning !== null, "The application has a diagnostic for a relation edit that blocks calculation");
        tryCompare(warning, "opened", true, 3000, "Breaking a relation warns when calculation rejects the edit");
        const detail = removesAlias ? /'a'.*not a declared alias/i : /set by constraint 'b' and by constraint 'b_1'/i;
        verify(warning.message.includes("The change was undone") && detail.test(warning.message),
            "The warning names the rolled-back relation and its reason: " + warning.message);
        mouseClick(warning.standardButton(Dialog.Ok));
        tryCompare(warning, "visible", false, 3000, "Acknowledging the diagnostic releases input");
        compare(RelationUndoObserver.state(project), before, "A rejected edit restores the exact original relation and parameter state");
        verify(project.canUndo, "The rejected edit keeps the prior Undo step available");
        Ui.click(test, Probe, appWindow, "appBar.button.undo");
        tryCompare(project, "calculating", false, 10000, "Undo of the prior edit restores its implied values");
        compare(RelationUndoObserver.state(project), start, "The next Undo reaches the earlier edit in one step and restores all values");
        verify(project.canRedo, "Undo of the earlier step offers Redo");
        Ui.click(test, Probe, appWindow, "appBar.button.redo");
        tryCompare(project, "calculating", false, 10000, "Redo of the prior edit recalculates its implied values");
        compare(RelationUndoObserver.state(project), before, "The next Redo replays the earlier edit, including its values");
    }

    function test_each_relation_edit(data) {
        const project = Session.project;
        const aliases = project.analysis.aliases;
        const constraints = project.analysis.constraints;
        if (data.action === "alias-remove" || data.action === "constraint-duplicate") {
            checkBrokenRelationRollback(project, data.action);
            if (data.action === "alias-remove") {
                const count = aliases.count;
                compare(aliases.duplicate(0), "", "Create an unused alias to exercise an admissible removal");
                compare(aliases.count, count + 1, "The removable alias exists in the live model");
            } else {
                verify(constraints.setEnabled(1, false), "Disable the source constraint so its duplicate cannot assign the same parameter");
            }
            tryCompare(project, "calculating", false, 10000, "The admissible edit starts from a settled project");
        }
        const before = RelationUndoObserver.state(project);
        switch (data.action) {
        case "alias-append":
            aliases.append();
            break;
        case "alias-duplicate":
            aliases.duplicate(0);
            break;
        case "alias-remove":
            compare(aliases.remove(aliases.count - 1), "", "The unused alias can be removed");
            break;
        case "alias-rename":
            verify(aliases.setText(0, "id", "renamed"), "The alias rename must be admitted");
            break;
        case "alias-retarget":
            verify(aliases.setText(0, "parameter", "phase.cell.length_a"), "The alias retarget must be admitted");
            break;
        case "constraint-append":
            constraints.append();
            break;
        case "constraint-duplicate":
            compare(constraints.duplicate(1), "", "A disabled constraint can be duplicated");
            break;
        case "constraint-remove":
            constraints.remove(1);
            break;
        case "constraint-rename":
            verify(constraints.setText(1, "id", "renamed"), "The constraint rename must be admitted");
            break;
        case "expression":
            verify(constraints.setText(1, "expression", "b = 3*a + 1"), "Expression replacement must be admitted");
            break;
        case "enabled":
            verify(constraints.setEnabled(1, false), "The enabled toggle must be admitted");
            break;
        }
        tryVerify(() => !project.calculating, 10000, "The edited project must settle before the Undo action");
        verify(RelationUndoObserver.state(project) !== before, "Every undo witness must first change real controller state");
        const undo = Ui.control(Probe, appWindow, "appBar.button.undo");
        verify(undo !== null && undo.enabled, "Every admitted relation edit must enable user Undo without a prior fit");
        Ui.click(test, Probe, appWindow, "appBar.button.undo");
        tryVerify(() => !project.calculating, 10000, "Undo must finish restoring implied values");
        compare(RelationUndoObserver.state(project), before, "Controller Undo must restore declaration text ids enabled state dependence free marks values and prior uncertainty");
    }

    function test_refused_restore_preserves_record_data() {
        return [
            {
                tag: "removed",
                route: "remove"
            },
            {
                tag: "renamed",
                route: "rename"
            }
        ];
    }
    function test_refused_restore_preserves_record(data) {
        const project = Session.project;
        const before = RelationUndoObserver.state(project);
        verify(project.analysis.constraints.setText(1, "expression", "b = 3*a + 1"), "The history witness must admit a value-changing relation edit");
        tryVerify(() => !project.calculating, 10000, "The relation edit must settle");
        verify(RelationUndoObserver.blockRestore(project, data.route, true), "The target must become unavailable to restoration");
        project.undo();
        const kept = project.canUndo;
        verify(RelationUndoObserver.blockRestore(project, data.route, false), "The same target must be available for retry");
        project.undo();
        tryVerify(() => !project.calculating, 10000, "A retried restoration must settle");
        verify(kept, "A refused restore must preserve its history record");
        compare(RelationUndoObserver.state(project), before, "Retry must restore the same record after its parameter becomes available");
    }
    function test_running_fit_cannot_consume_relation_history() {
        const project = Session.project;
        verify(RelationUndoObserver.prepareFit(project), "The witness must have an independent fit parameter");
        const before = RelationUndoObserver.state(project);
        verify(project.analysis.constraints.setText(0, "expression", "b = 3*a + 1"), "The interleaving witness must create a relation history record");
        tryVerify(() => !project.calculating, 10000, "The edit must settle before starting the fit");
        verify(RelationUndoObserver.refuseNextFit(project, true), "The worker refusal must leave existing history available");
        project.fit.start();
        verify(project.fit.running, "The undo attempt must happen while the real fit controller is running");
        const during = RelationUndoObserver.state(project, false);
        project.undo();
        const unchanged = RelationUndoObserver.state(project, false) === during;
        tryVerify(() => !project.fit.running, 10000, "The refused fit must finish delivery");
        verify(unchanged, "Undo must refuse model writes while the fit is running");
        verify(RelationUndoObserver.refuseNextFit(project, false), "The invalid declaration must be repaired before retrying Undo");
        verify(project.canUndo, "Running or refused fitting must preserve earlier relation history");
        project.undo();
        tryVerify(() => !project.calculating, 10000, "The preserved relation Undo must settle");
        compare(RelationUndoObserver.state(project), before, "Undo after a refused fit must restore the original relation state");
    }
    function test_prior_fit_undo_control() {
        const project = Session.project;
        verify(RelationUndoObserver.prepareFit(project), "The control needs an independent fit parameter");
        const before = RelationUndoObserver.state(project);
        project.fit.start();
        verify(project.fit.running, "The successful undo control must start a real fit");
        tryVerify(() => !project.fit.running, 10000, "The control fit must finish");
        verify(project.canUndo, "A successful fit must offer Undo");
        project.undo();
        tryVerify(() => !project.calculating, 10000, "The successful fit Undo must settle");
        compare(RelationUndoObserver.state(project), before, "Successful fit Undo restores the independently captured start state");
    }
    function test_refused_fit_keeps_previous_fit_record() {
        const project = Session.project;
        verify(RelationUndoObserver.prepareFit(project), "The fit history control needs an independent parameter");
        const before = RelationUndoObserver.state(project);
        project.fit.start();
        verify(project.fit.running, "The first fit must actually start");
        tryVerify(() => !project.fit.running, 10000, "The first fit must finish before the refusal witness");
        verify(project.fit.canUndo && project.canUndo, "A successful first fit must have a real undo record");
        verify(RelationUndoObserver.refuseNextFit(project, true), "The second worker must encounter an invalid declaration");
        project.fit.start();
        verify(project.fit.running && !project.fit.canUndo, "The witness must cross temporary fit Undo unavailability");
        tryVerify(() => !project.fit.running, 10000, "The refused second fit must finish");
        verify(RelationUndoObserver.refuseNextFit(project, false), "Undo must be retried with valid declarations");
        verify(project.canUndo, "A transient canUndo change must not delete the previous fit history");
        project.undo();
        tryVerify(() => !project.calculating, 10000, "The previous fit Undo must settle");
        compare(RelationUndoObserver.state(project), before, "Undo must restore the state preceding the first fit");
    }
}
