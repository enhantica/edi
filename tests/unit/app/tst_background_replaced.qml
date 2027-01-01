import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "UiInteraction.js" as Ui

// ADR-0040, point 5: when an automatic estimate replaces values a fit refined, Messages say so as an information entry,
// once, whether an edit, a load or opening the project estimated again, also when the values were fixed after the fit.
// A background never fitted is not named. Each case counts the entries one action adds.
TestCase {
    id: test
    name: "BackgroundReplaced"
    when: windowShown
    property var appWindow
    readonly property string projects: "tests/fixtures/background_estimate/projects/"
    readonly property string shifted: "tests/fixtures/background_estimate/fitted-baseline-shifted.xye"
    Component {
        id: application
        Main {}
    }
    function init() {
        Session.closeProject();
        appWindow = application.createObject(null);
        verify(appWindow !== null, "The messages belong to the production window");
        verify(waitForRendering(appWindow.contentItem), "The production window renders");
    }
    function cleanup() {
        Session.closeProject();
        appWindow.destroy();
        Probe.releaseScratchProjects();
    }

    function experiment() {
        return Session.project.currentExperiment;
    }
    function values() {
        const exp = experiment();
        const own = exp.backgroundType === "line-segment" ? exp.background : exp.backgroundTerms;
        return Probe.rows(own).map(row => exp.backgroundType === "line-segment" ? row.intensity : row.coef);
    }
    function numbers() {
        return values().map(parameter => parameter.value);
    }
    function settled() {
        return !Session.project.calculating && !experiment().pattern.stale;
    }
    function open(location) {
        verify(Session.openProject(location), "The project opens: " + Session.lastError);
        tryVerify(() => settled(), 5000, "The opened project is calculated: " + Session.project.lastError);
        verify(values().length > 0, "The automatic background has values of its own");
        compare(experiment().backgroundEstimateMode, "auto", "The background is an automatic one");
    }
    function openCopy(name) {
        open(SettingsProof.copyProject(Probe.repoUrl(projects + name)));
    }
    function fitted(kind) {
        openCopy("fitted-auto-fast-" + kind);
        verify(Session.project.setParametersFree(values(), true), "The background values can be freed");
        const before = numbers();
        const fit = Session.project.fit;
        verify(fit.available, "The fit can start: " + fit.unavailableReason);
        fit.start();
        tryVerify(() => !fit.running && fit.outcome !== "", 5000, "The fit ends");
        compare(fit.outcome, "success", "The fit is accepted: " + Session.project.lastError);
        tryVerify(() => settled(), 5000, "The fitted pattern is calculated");
        verify(numbers().some((value, i) => Math.abs(value - before[i]) > 1e-5), "The fit moved the background");
    }
    function fix() {
        verify(Session.project.setParametersFree(values(), false), "The fitted values can be fixed again");
        tryVerify(() => settled(), 5000, "The project is settled after fixing");
        verify(values().every(parameter => !parameter.free), "No background value is free");
    }
    function savedAs(name) {
        const target = SettingsProof.childUrl(SettingsProof.emptyDirectory(), name);
        // A fit that has ended is still being finished for a moment.
        let saved = false;
        tryVerify(() => saved || (saved = Session.saveAs(target)), 5000, "The project is saved: " + Session.lastError);
        tryVerify(() => settled(), 5000, "The saved project is settled");
        return target;
    }

    function entries() {
        return Probe.rows(Session.loadWarnings).filter(row => row.severity === "information" &&
            /background/i.test(row.message) && /fit/i.test(row.message) && /replac|re.estimat/i.test(row.message));
    }
    function said() {
        return JSON.stringify(Probe.rows(Session.loadWarnings).map(row => [row.severity, row.message]));
    }
    // The entries of one action, which must estimate the background again.
    function checkReplacement(action, count, why) {
        Session.loadWarnings.dismissAll();
        compare(entries().length, 0, "The messages are empty before the action");
        const before = JSON.stringify(numbers());
        action();
        tryVerify(() => settled() && JSON.stringify(numbers()) !== before, 5000,
                  why + ": the background is estimated again: " + Session.project.lastError);
        checkCount(count, why);
    }
    function checkCount(count, why) {
        if (count > 0)
            tryVerify(() => entries().length > 0, 2000, why + ": the replaced fit is named; messages: " + said());
        // The open or the edit has ended, with its calculation: an entry still to come would be of the next one.
        tryVerify(() => settled() && !Session.opening && Session.project.readyForEdit(), 5000, why + ": the action ends");
        wait(0);
        compare(entries().length, count, why + "; messages: " + said());
    }
    function changeSetting(step) {
        const exp = experiment();
        if (exp.backgroundType === "line-segment")
            exp.backgroundEstimatePoints = [11, 7][step];
        else
            exp.backgroundEstimateMaxTerms = [2, 1][step];
    }
    function checkTwoChanges(why) {
        checkReplacement(() => changeSetting(0), 1, why + ", a setting changes");
        checkReplacement(() => changeSetting(1), 0, why + ", the setting changes again");
    }
    function load() {
        const project = Session.project, exp = experiment(), file = Probe.repoUrl(shifted);
        MeasuredLoad.run(test, appWindow, project, () => {
            verify(!project.loadDataInto(exp, file), "Replacing measured data waits for the user's answer");
            MeasuredLoad.answerOneWay(test, Ui.experimentDialog(test, appWindow, "datasets.replaceData"), true);
        });
    }

    // 1. Opening.
    function test_data_changed_outside() {
        fitted("line-segment");
        const target = savedAs("changed-outside");
        const fittedNumbers = JSON.stringify(numbers());
        Session.closeProject();
        const file = "experiments/d20.edi";
        const saved = SettingsProof.fileObservation(target, file).text;
        const [head, data] = saved.split("_data.calc_status\n");
        let changed = 0;
        // 125 counts more in every row, as in the shifted data file of the load case.
        const moved = data.split("\n").map(line => {
            const cells = line.split(" ");
            if (cells.length !== 8)
                return line;
            ++changed;
            cells[3] = String(Number(cells[3]) + 125);
            return cells.join(" ");
        }).join("\n");
        compare(changed, 356, "Every measured row of the saved file is changed");
        verify(SettingsProof.write(target, file, head + "_data.calc_status\n" + moved), "The data change outside the app");
        Session.loadWarnings.dismissAll();
        open(target);
        tryVerify(() => JSON.stringify(numbers()) !== fittedNumbers, 5000, "Opening estimates the background again");
        checkCount(1, "Opened with other data than the fit's");
        Session.closeProject();
    }
    function test_nothing_changed_outside() {
        fitted("line-segment");
        const target = savedAs("unchanged");
        const fittedNumbers = JSON.stringify(numbers());
        Session.closeProject();
        Session.loadWarnings.dismissAll();
        open(target);
        compare(JSON.stringify(numbers()), fittedNumbers, "Opening keeps the fitted background");
        checkCount(0, "Opened with the data of the fit");
    }

    // 2, 3 and the same for the two series.
    function test_fixed_again_data() {
        return [{tag: "line-segment"}, {tag: "polynomial"}, {tag: "chebyshev"}];
    }
    function test_fixed_again(data) {
        fitted(data.tag);
        fix();
        checkTwoChanges("Fitted and fixed again");
    }

    // 4. Another type.
    function test_type_changes() {
        fitted("line-segment");
        checkReplacement(() => experiment().backgroundType = "chebyshev", 1, "The type of a fitted background changes");
        compare(experiment().backgroundType, "chebyshev", "The new type is kept");
    }

    // 5. New data.
    function test_data_loaded_over_a_fit() {
        fitted("line-segment");
        checkReplacement(load, 1, "New data over a fitted background");
    }
    function test_data_loaded_without_a_fit() {
        openCopy("fitted-auto-line-segment");
        checkReplacement(load, 0, "New data over a background never fitted");
        const fit = Probe.rows(Session.loadWarnings).filter(row => /\bfit(?:ted)?\b(?!-)/i.test(row.message));
        compare(fit.length, 0, "No message speaks of a fit: " + said());
    }

    // 6 and 7. Saved and opened again in between.
    function test_reopened_data() {
        return test_fixed_again_data();
    }
    function test_reopened(data) {
        fitted(data.tag);
        fix();
        const target = savedAs("reopened");
        Session.closeProject();
        Session.loadWarnings.dismissAll();
        open(target);
        checkCount(0, "Opening what was saved");
        checkTwoChanges("Fitted, fixed, saved and opened again");
    }

    // 11. A project edi 26.21 fitted, fixed and saved: its list holds the values at their uncertainty, the background six
    // digits. 26.20 wrote no list; a value it left free has its uncertainty beside it.
    function test_written_by_26_21_data() {
        return test_fixed_again_data();
    }
    function test_written_by_26_21(data) {
        openCopy("fitted-fixed-26.21-" + data.tag);
        checkCount(0, "Opening the older project");
        checkTwoChanges("Fitted and fixed by 26.21");
    }
    function test_left_free_by_26_20() {
        openCopy("fitted-free-26.20-polynomial");
        checkCount(0, "Opening the older project");
        checkTwoChanges("Fitted and left free by 26.20");
    }

    // 12. A fit that could not determine the background: its list holds "?" for the uncertainty.
    function test_no_uncertainty_data() {
        return test_fixed_again_data();
    }
    function test_no_uncertainty(data) {
        const project = SettingsProof.copyProject(Probe.repoUrl(projects + "fitted-fixed-26.21-" + data.tag));
        const file = "analysis/analysis.edi";
        const list = SettingsProof.fileObservation(project, file).text;
        const table = SettingsProof.fileObservation(project, "experiments/d20.edi").text;
        // Without an uncertainty to round it to, the list has the value as the table has it.
        const own = /_background\.(?:intensity|coef)\n((?:\d.*\n)+)/.exec(table)[1].trim().split("\n").map(row => row.split(" "));
        let changed = 0;
        const undetermined = list.replace(/^(d20\.background\.(\S+)\.(?:intensity|coef)) \S+ \S+$/gm, (row, name, id) => {
            ++changed;
            return name + " " + own.find(cells => cells[0] === id)[2] + " ?";
        });
        compare(changed, own.length, "The list names every background value");
        verify(SettingsProof.write(project, file, undetermined), "The fit gave no uncertainty");
        open(project);
        checkCount(0, "Opening the undetermined fit");
        checkTwoChanges("Fitted without an uncertainty");
    }
}
