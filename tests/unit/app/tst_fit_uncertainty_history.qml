// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "FitUncertaintyHistory"
    when: windowShown
    property var app
    property bool originalFitResults
    readonly property string source: "tests/fixtures/fit_quality/uncertainty-single"

    Component { id: windowFactory; Main {} }

    function init() {
        Session.closeProject();
        originalFitResults = Preferences.showFitResults;
        Preferences.showFitResults = false;
        AppState.reset();
        app = windowFactory.createObject(null, {width: 1280, height: 900, visible: true});
        verify(app && waitForRendering(app.contentItem), "The fit history gate uses the real Experiment page");
    }

    function cleanup() {
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
        app = null;
        Preferences.showFitResults = originalFitResults;
    }

    function open(folder) {
        verify(Session.openProject(folder), "The real project reader opens the saved fit history: " + Session.lastError);
        const project = Session.project;
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted &&
                  !project.calculating && project.readyForEdit(), 15000,
                  "The project and its normal app pages settle before recording the fit state");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        Ui.click(test, Probe, app, "sideBar.tab.basic");
        Ui.expandGroup(test, Probe, app, "group.background");
        return project;
    }

    function prepare(joint, firstKnown) {
        const folder = SettingsProof.copyProject(Probe.repoUrl(source));
        const firstFile = "experiments/bank.edi";
        const original = SettingsProof.text(folder, firstFile);
        const firstBank = original.replace("1 0 4()", firstKnown ? "1 0 4()" : "1 0 4")
            .replace("2 1 1()", firstKnown ? "2 1 1" : "2 1 1()")
            .replace("3 2 3", "3 2 0.004()");
        verify(SettingsProof.write(folder, firstFile, firstBank), "The first bank has the authored first-fit free set");
        if (joint) {
            const secondBank = original.replace("data_bank", "data_other")
                .replace("1 0 4()", "1 0 4").replace("2 1 1()", "2 1 0");
            verify(SettingsProof.write(folder, "experiments/other.edi", secondBank),
                   "The second measured bank has its own fixed slope and the same shareable intercept");
        }
        const analysis = "_edi.schema_version 3\n_minimizer.max_iterations 80\n_fitting_mode.type " +
            (joint ? "joint\n" : "single\n") +
            (joint ? "loop_\n_joint_fit.experiment_id\n_joint_fit.weight\nbank 1\nother 1\n" +
                "loop_\n_parametric_fit_shared.parameter_unique_name\nbank.background.1.coef\n" : "") +
            "loop_\n_alias.id\n_alias.parameter_unique_name\na bank.background.1.coef\n" +
            "c bank.background.3.coef\nloop_\n_constraint.expression\n\"c = a/1000\"\n";
        verify(SettingsProof.write(folder, "analysis/analysis.edi", analysis),
               "The ordinary reader gets the declared fit mode and one-input constraint");
        return folder;
    }

    function bankCell(project, experiment, name) {
        Ui.expandGroup(test, Probe, app, name.startsWith("linkedStructure.") ? "group.linked_structure" : "group.background");
        project.currentExperimentIndex = experiment;
        let cell;
        tryVerify(() => {
            cell = Ui.control(Probe, app, name);
            const bank = experiment === 0 ? "bank" : "other";
            return cell && cell.item && cell.item.blockName === bank && Ui.rendered(cell);
        }, 8000, "The selected Experiment renders the requested bank's " + name);
        return cell;
    }

    function coefficient(project, experiment, index) {
        return bankCell(project, experiment, "background.coef." + index);
    }

    function prepareUnknown(joint) {
        const folder = prepare(joint, false);
        const phase = SettingsProof.text(folder, "structures/phase.edi");
        verify(SettingsProof.write(folder, "structures/twin.edi", phase.replace("data_phase", "data_twin")),
               "The two structures have element-for-element identical Bragg intensities");
        for (const bank of joint ? ["bank", "other"] : ["bank"]) {
            const path = "experiments/" + bank + ".edi";
            const old = SettingsProof.text(folder, path);
            let measured = old.replace("phase 0\n", "phase 0.05()\ntwin 0.05()\n");
            if (bank === "bank")
                measured = measured.replace("3 2 0.004()", "3 2 0.0001()");
            if (joint)
                measured = measured.replace("2 1 1()", "2 1 1");
            verify(measured !== old && SettingsProof.write(folder, path, measured),
                   "Both equal phase contributions are free on measured bank " + bank);
        }
        const analysis = "_edi.schema_version 3\n_minimizer.max_iterations 80\n_fitting_mode.type " +
            (joint ? "joint\nloop_\n_joint_fit.experiment_id\n_joint_fit.weight\nbank 1\nother 1\n" +
                "loop_\n_parametric_fit_shared.parameter_unique_name\nbank.linked_structure.phase.scale\n" +
                "bank.linked_structure.twin.scale\n" : "single\n") +
            "loop_\n_alias.id\n_alias.parameter_unique_name\na bank.linked_structure.phase.scale\n" +
            "b bank.linked_structure.twin.scale\nc bank.background.3.coef\n" +
            "loop_\n_constraint.expression\n\"c = (a+b)/1000\"\n";
        verify(SettingsProof.write(folder, "analysis/analysis.edi", analysis),
               "Both scales enter the coefficient only through their sum, so their two Jacobian columns are identical");
        return folder;
    }

    function fit(project) {
        tryVerify(() => project.readyForEdit() && project.fit.available, 10000,
                  "The ordinary fit is available with the intended free set");
        project.fit.start();
        verify(project.fit.running, "The real Fit starts with the authored observations");
        tryVerify(() => !project.fit.running && project.readyForEdit(), 20000,
                  "The real Fit publishes its result before Save");
        verify(["success", "maxIterations", "noStep"].includes(project.fit.outcome),
               "The ordinary fit has an adopted numerical result");
    }

    function valueToken(folder, bank, row) {
        const text = SettingsProof.text(folder, "experiments/" + bank + ".edi");
        const [id, field] = row === "phase" ? ["_linked_structure.structure_id", "_linked_structure.scale"] :
                                            ["_background.id", "_background.coef"];
        let token;
        for (const loop of text.split(/^loop_\s*$/m).slice(1)) {
            const lines = loop.trim().split("\n");
            const end = lines.findIndex(line => !line.startsWith("_"));
            const columns = lines.slice(0, end);
            const key = columns.indexOf(id);
            const value = columns.indexOf(field);
            if (key < 0 || value < 0)
                continue;
            const values = lines.slice(end).map(line => line.trim().split(/\s+/))
                .find(cells => cells[key] === String(row));
            token = values?.[value];
            break;
        }
        verify(token !== undefined, "The bank file stores the addressed parameter " + bank + "." + row);
        const parts = token.match(/^([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)(?:\((\d*)\))?$/);
        verify(parts !== null, "The saved background row has a numerical value and an optional IUCr s.u.");
        const value = Number(parts[1]);
        const decimal = parts[1].toLowerCase().split("e");
        const places = (decimal[0].split(".")[1] ?? "").length;
        const unit = 10 ** (Number(decimal[1] ?? 0) - places);
        const state = parts[2] === undefined ? "none" : parts[2] === "" ? "unknown" : "known";
        return {token, value, unit, state, uncertainty: state === "known" ? Number(parts[2]) * unit : null};
    }

    function diskState(folder, joint, key = 1) {
        const values = {leader: valueToken(folder, "bank", key), dependent: valueToken(folder, "bank", 3)};
        if (joint)
            values.follower = valueToken(folder, "other", key);
        return values;
    }

    function savedStart(folder, id) {
        const text = SettingsProof.text(folder, "analysis/analysis.edi");
        const match = text.split("\n").map(line => line.trim().split(/\s+/))
            .find(row => row[0].replace(/^['"]|['"]$/g, "") === id && row.length === 4);
        return match ? {uncertainty: match[2] === "." ? null : Number(match[2])} : null;
    }

    function equalNumber(actual, expected, message, rounding = 0) {
        verify(Number.isFinite(actual) && Math.abs(actual - expected) <= rounding + 1e-10 * Math.max(1, Math.abs(expected)),
               message + " (expected " + expected + ", got " + actual + ")");
    }

    function equalUncertainty(actual, expected, message, rounding = 0) {
        if (expected === null)
            compare(actual, null, message);
        else
            equalNumber(actual, expected, message, rounding);
    }

    function displayedNumber(text) {
        const superscripts = "⁰¹²³⁴⁵⁶⁷⁸⁹";
        return Number(text.replace(/×10([⁻⁰¹²³⁴⁵⁶⁷⁸⁹]+)/, (_, exponent) =>
            "e" + Array.from(exponent, digit => digit === "⁻" ? "-" : superscripts.indexOf(digit)).join(""))
            .replace(/−/g, "-"));
    }

    function checkShown(project, saved, joint, when, lead = "background.coef.0", currentFit = false) {
        const fields = [["dependent", 0, "background.coef.2"]];
        if (saved.leader)
            fields.push(["leader", 0, lead]);
        if (joint)
            fields.push(["follower", 1, lead]);
        for (const [name, bank, field] of fields) {
            const cell = bankCell(project, bank, field);
            const expected = saved[name];
            // ADR-0092 writes the dependent's central value at the s.u.'s decimal
            // place. The live relation can show more digits before Undo is used.
            const rounding = currentFit && name === "dependent" && expected.uncertainty !== null ? expected.unit / 2 : 0;
            verify(cell.text.length > 0, "The addressed coefficient is visibly rendered " + when + ": " + name);
            equalNumber(cell.item.value, expected.value,
                        "The displayed coefficient has the saved value " + when + ": " + name, rounding);
            const popup = Ui.parameterPopup(test, cell);
            const editor = Ui.parameterValue(test, cell, popup);
            const su = Ui.parameterPopupItem(test, cell, popup, "su");
            verify(su && Ui.rendered(su), "The real value popup renders its uncertainty field " + when);
            if (expected.uncertainty === null) {
                compare(String(cell.error), "", "The table has no uncertainty to display " + when + ": " + name);
                verify(!/\(\s*0+(?:\.0+)?\s*\)/.test(cell.text),
                       "The table value shows no zero in parentheses " + when + ": " + name);
                compare(String(su.fullText), "", "The popup contains no full uncertainty text " + when + ": " + name);
            }
            compare(su.text.length > 0, expected.uncertainty !== null,
                    "The visible uncertainty field reflects whether the saved token has an s.u. " + when);
            if (expected.uncertainty !== null)
                equalNumber(displayedNumber(su.fullText), expected.uncertainty,
                            "The actual displayed s.u. field reads the saved uncertainty " + when + ": " + name);
            const actual = cell.item.hasUncertainty ? cell.item.uncertainty : null;
            equalUncertainty(actual, expected.uncertainty,
                             "The coefficient has its own saved uncertainty " + when + ": " + name, rounding);
            equalNumber(Number(editor.text), expected.value,
                        "The real full-value popup follows the saved coefficient " + when, rounding);
            popup.close();
            tryCompare(popup, "visible", false, 2000, "The value popup closes before switching the shown bank");
        }
    }

    function save(project, folder, condition, message) {
        tryVerify(() => project.readyForEdit(), 10000, "The shown fit state is ready for an ordinary project Save");
        let requested = false;
        const complete = () => SettingsProof.fileObservation(folder, "analysis/analysis.edi").exists &&
            condition() && project.readyForEdit();
        tryVerify(() => {
            if (requested && complete())
                return true;
            if (!requested) {
                const accepted = Session.save();
                requested = accepted || complete() || !/while a fit is being finished/i.test(Session.lastError);
            }
            return requested && complete();
        }, 15000, message);
    }

    // Review 11 F1: the two saved fits supply the oracle before the first reopen.
    function test_shared_and_constrained_start_uncertainty_survives_reopen_data() {
        return [{tag: "known-first", known: true}, {tag: "absent-first", known: false}];
    }

    function test_shared_and_constrained_start_uncertainty_survives_reopen(data) {
        const folder = data.known ? prepare(true, true) : prepareUnknown(true);
        const lead = data.known ? "background.coef.0" : "linkedStructure.scale.0";
        const key = data.known ? 1 : "phase";
        let project = open(folder);
        verify(bankCell(project, 0, lead).item.shared && bankCell(project, 1, lead).item.sharedFollower,
               "The two banks are members of the same actually shared coordinate");
        // The second bank's independently authored fixed polynomial slope is a
        // bare-token control beside all three fitted and tied parameters.
        compare(valueToken(folder, "other", 2).state, "none", "The untouched fixed control starts bare");
        fit(project);
        save(project, folder, () => SettingsProof.text(folder, "analysis/analysis.edi").includes("_fit_result."),
             "The first ordinary fit's analysis record reaches disk");
        const first = diskState(folder, true, key);
        for (const name of ["leader", "follower", "dependent"])
            compare(first[name].state, data.known ? "known" : "unknown",
                    "The first fitted file distinguishes an uncertainty from empty parentheses for " + name);
        compare(valueToken(folder, "other", 2).state, "none", "The first fitted file leaves the fixed control bare");

        if (!data.known)
            bankCell(project, 0, "linkedStructure.scale.1").item.free = false;
        coefficient(project, 0, 1).item.free = true;
        fit(project);
        save(project, folder, () => valueToken(folder, "other", key).token !== first.follower.token,
             "The second ordinary fit writes a different follower token on disk");
        const second = diskState(folder, true, key);
        const followerId = data.known ? "other.background.1" : "other.phase.scale";
        for (const [name, id] of [["follower", followerId], ["dependent", "bank.background.3"]]) {
            if (data.known)
                verify(second[name].value !== first[name].value,
                       "The two saved fits distinguish current and historical value for " + name);
            verify(second[name].uncertainty > 0 && second[name].uncertainty !== first[name].uncertainty,
                   "The two saved fits distinguish current and historical uncertainty for " + name);
            const start = savedStart(folder, id);
            if (data.known)
                verify(start !== null, "The second fit writes the historical uncertainty row for " + id);
            equalUncertainty(start?.uncertainty ?? null, first[name].uncertainty,
                             "The second save retains the first fit's uncertainty as the start of " + name);
        }
        Session.closeProject();
        project = open(folder);
        checkShown(project, second, true, "after reopening the second fit", lead, true);
        verify(project.canUndo, "The reopened ordinary fit exposes its actual Undo step");
        project.undo();
        checkShown(project, first, true, "after Undo restores the first fit", lead);
        save(project, folder, () => {
            const follower = valueToken(folder, "other", key);
            return follower.value === first.follower.value && follower.uncertainty === first.follower.uncertainty;
        }, "Saving after Undo writes the first fit's follower value and uncertainty again");
        const afterUndo = diskState(folder, true, key);
        for (const name of ["leader", "follower", "dependent"]) {
            equalNumber(afterUndo[name].value, first[name].value,
                        "A further Save after Undo writes the first fit's value for " + name);
            equalUncertainty(afterUndo[name].uncertainty, first[name].uncertainty,
                             "A further Save after Undo writes the first fit's uncertainty for " + name);
            compare(afterUndo[name].state, first[name].state,
                    "The undo Save preserves bare, explicit unknown and known states for " + name);
        }
        compare(valueToken(folder, "other", 2).state, "none", "The undo Save still leaves the authored fixed control bare");
        Session.closeProject();
        project = open(folder);
        compare(valueToken(folder, "bank", 3).state, first.dependent.state,
                "The second reopen reads the dependent's original saved uncertainty spelling");
        checkShown(project, first, true, "after reopening the save made after Undo", lead);
        const fixed = coefficient(project, 1, 1);
        compare(String(fixed.error), "", "The authored fixed control's table has a blank uncertainty");
        const fixedPopup = Ui.parameterPopup(test, fixed);
        const fixedSu = Ui.parameterPopupItem(test, fixed, fixedPopup, "su");
        verify(fixedSu && Ui.rendered(fixedSu), "The fixed control exposes the same real uncertainty field");
        compare(String(fixedSu.text), "", "After the second reopen the authored fixed value still has no displayed uncertainty");
        fixedPopup.close();
    }

    // Review 11 F5: a fitted file with a constrained value and no input diagonal.
    function test_ordinary_fitted_unknown_dependent_survives_save_reopen_and_undo() {
        const folder = prepareUnknown(false);
        let project = open(folder);
        fit(project);
        verify(coefficient(project, 0, 1).item.hasUncertainty, "The independent free slope really gains a fitted s.u.");
        const scales = Probe.rows(project.parameters).map(row => row.parameter).filter(parameter =>
            parameter?.uid === "linked_structure.scale");
        compare(scales.length, 2, "The ordinary fitted model still has both of the identical phase scales");
        verify(scales.every(parameter => parameter.free && !parameter.hasUncertainty),
               "The indistinguishable free phase scales have no diagonal uncertainty, alongside the determined slope");
        save(project, folder, () => SettingsProof.text(folder, "analysis/analysis.edi").includes("_fit_result."),
             "The ordinary fitted result with an unknown dependent reaches disk");
        const dependent = valueToken(folder, "bank", 3);
        verify(dependent.state === "unknown",
               "A truly unknown dependent is written with empty parentheses: " + dependent.token);
        Session.closeProject();
        project = open(folder);
        checkShown(project, {dependent}, false, "after reopening an ordinary fitted unknown");
        verify(project.canUndo, "The ordinary reopened fit can be undone");
        project.undo();
        const original = {dependent: {value: 0.0001, uncertainty: null}};
        checkShown(project, original, false, "after Undo restores the authored scale sum and absent dependent s.u.");
        save(project, folder, () => !SettingsProof.text(folder, "analysis/analysis.edi").includes("_fit_result."),
             "Saving the undone ordinary fit removes the fitted result from disk");
        const afterUndo = valueToken(folder, "bank", 3);
        equalNumber(afterUndo.value, original.dependent.value, "The post-Undo save keeps the earlier dependent value");
        compare(afterUndo.uncertainty, null, "The post-Undo save does not invent a dependent uncertainty");
    }
}
