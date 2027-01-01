// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

// ADR-0134, point 5 (the owner, 2027-01-01): a calibration a fit gave stays when a file is loaded over the experiment,
// for each bank by itself; one never fitted is the file's. Messages names what was kept and what was replaced.
// The numbers are those of tests/fixtures/fitted_calibration/build.py: the peaks lie at a DIFC of 1003 and 2004, which
// neither file states. The app shows DIFC as "TOF linear" and TZERO as "TOF offset".
TestCase {
    id: test
    name: "FittedCalibration"
    when: windowShown

    readonly property string inputs: "tests/fixtures/fitted_calibration/"
    readonly property var first: [{difc: 1000, tzero: 6}, {difc: 2000, tzero: -8}]
    readonly property var later: [{difc: 1006, tzero: 3}, {difc: 2011, tzero: -5}]
    readonly property var third: [{difc: 1009, tzero: 1}, {difc: 2017, tzero: -2}]
    readonly property int thirdCounts: 3 * 940
    readonly property real fittedDifc: 1003
    readonly property int laterCounts: 2 * 940  // the highest point of the later file
    property string location: ""

    SignalSpy {
        id: settled
        signalName: "dataLoadSettled"
    }
    SignalSpy {
        id: asked
        signalName: "oneWayAsked"
    }
    SignalSpy {
        id: finished
        signalName: "finished"
    }

    function init() {
        Session.closeProject();
        Session.loadWarnings.dismissAll();
        location = SettingsProof.copyProject(Probe.repoUrl(inputs + "project"));
        open();
    }
    function cleanup() {
        Session.closeProject();
        Probe.releaseScratchProjects();
    }
    function open() {
        verify(Session.openProject(location), "The project opens: " + Session.lastError);
        ready("The opened project");
    }
    function ready(what) {
        tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 10000, what + " is calculated");
    }
    function file(name) {
        return Probe.repoUrl(inputs + name);
    }
    // Every action the load asks about is declined, so only the data and the calibration change.
    function load(name, start) {
        const project = Session.project;
        settled.target = asked.target = project;
        settled.clear();
        asked.clear();
        start(project, file(name));
        if (asked.count > 0)
            project.answerOneWay(asked.signalArguments[0][0], true);
        tryVerify(() => project.dataLoadQuestion.active || settled.count > 0, 10000, "The file is read: " + project.lastError);
        if (project.dataLoadQuestion.active) {
            const essentials = project.dataLoadQuestion.essentials.filter(value => value.source === "" && value.present)
                .map(value => project.dataLoadAnswer(value.item, value.value));
            verify(project.applyDataLoad(essentials, false, false, false), "The load is confirmed: " + project.lastError);
        }
        tryCompare(settled, "count", 1, 10000, "The load ends");
        verify(settled.signalArguments[0][1], "The load succeeds: " + project.lastError);
        ready("The loaded project");
    }
    function loadOver(name) {
        load(name, (project, url) => project.loadDataInto(project.currentExperiment, url));
    }
    // The blocks of the shown experiment, the bank of the smaller DIFC first: bank 1 of the file, then bank 2.
    function banks() {
        const project = Session.project;
        const blocks = project.instrumentBlocks(project.currentExperimentGroup);
        const found = blocks.map(block => {
            project.currentExperimentIndex = block;
            ready("The bank");
            const shown = project.currentExperiment;
            return {
                block: block,
                name: shown.name,
                difc: shown.instrument.parameterNamed("calib_d_to_tof_linear").value,
                tzero: shown.instrument.parameterNamed("calib_d_to_tof_offset").value,
                highest: Math.max(...Probe.rows(shown.pattern).map(row => row.intensityMeas))
            };
        });
        return found.sort((a, b) => a.difc - b.difc);
    }
    function difcOf(bank) {
        Session.project.currentExperimentIndex = bank.block;
        ready("The bank");
        return Session.project.currentExperiment.instrument.parameterNamed("calib_d_to_tof_linear");
    }
    function told() {
        return Probe.rows(Session.loadWarnings).map(row => row.message).filter(text => /calibration|TOF linear|TOF offset/i.test(text));
    }
    function loadFirst() {
        loadOver("first.h5");
        const held = banks();
        compare(held.length, 2, "The file gives the experiment its two banks");
        compare(held.map(bank => [bank.difc, bank.tzero]), first.map(bank => [bank.difc, bank.tzero]),
                "The first load takes each bank's calibration from the file");
        return held;
    }
    function fitFirstBank(held) {
        const project = Session.project, difc = difcOf(held[0]);
        difc.free = true;
        const scale = project.currentExperiment.scale;
        verify(scale !== null, "The bank keeps its structure");
        // The calculated height is proportional to the scale: start at the height of the measured peak.
        const calculated = Math.max(...Probe.rows(project.currentExperiment.pattern).map(row => row.intensityCalc - row.intensityBkg));
        verify(calculated > 0, "The bank has a calculated peak");
        scale.value = scale.value * 900 / calculated;
        scale.free = true;
        ready("The freed project");
        finished.target = project.fit;
        finished.clear();
        project.fit.start();
        tryVerify(() => finished.count === 1 || project.fit.outcome === "failed", 20000, "The fit ends");
        compare(project.fit.outcome, "success", "The fit succeeds: " + project.lastError);
        ready("The fitted project");
        // The peak is symmetric about the true value, so its place does not depend on the height or the width.
        fuzzyCompare(difcOf(held[0]).value, fittedDifc, 0.02, "The fit finds the DIFC at which the peak lies");
        return difcOf(held[0]).value;
    }
    function reopen() {
        tryVerify(() => Session.save(), 10000, "The project is saved: " + Session.lastError);
        Session.closeProject();
        open();
    }

    function test_the_first_load_says_nothing() {
        loadFirst();
        compare(told(), [], "A first load replaces no calibration that Messages would name");
    }

    function test_load_again_data() {
        return [
            {tag: "fitted", fit: true, kept: true},
            {tag: "fitted-saved-opened", fit: true, reopen: true, kept: true},
            {tag: "fitted-then-fixed", fit: true, fix: true, kept: true},
            {tag: "fitted-then-fixed-saved-opened", fit: true, fix: true, reopen: true, kept: true},
            {tag: "fit-undone", fit: true, undo: true, old: 1000},
            {tag: "fitted-then-typed", fit: true, type: 1007.5, old: 1007.5},
            {tag: "typed", type: 1007.5, old: 1007.5}
        ];
    }
    function test_load_again(data) {
        let held = loadFirst(), expected = later[0].difc;
        if (data.fit)
            expected = fitFirstBank(held);
        if (data.fix)
            difcOf(held[0]).free = false;
        if (data.undo) {
            Session.project.undo();
            ready("The project before the fit");
            compare(difcOf(held[0]).value, first[0].difc, "Undo of the fit brings back the file's DIFC");
        }
        if (data.type !== undefined)
            difcOf(held[0]).value = data.type;
        ready("The changed project");
        if (data.reopen)
            reopen();
        if (!data.kept)
            expected = later[0].difc;
        Session.loadWarnings.dismissAll();
        held = banks();
        const names = held.map(bank => bank.name);
        verify(names[0] !== names[1], "The two banks have names of their own");

        loadOver("later.h5");

        const now = banks();
        compare(now.length, 2, "The experiment still has its two banks");
        compare(now.map(bank => bank.name), names, "Each bank is loaded into its own block");
        compare(now.map(bank => bank.highest), [laterCounts, laterCounts], "The measured points come from the later file");
        if (data.kept)
            fuzzyCompare(now[0].difc, expected, 1e-3, "The fitted DIFC stays");
        else
            compare(now[0].difc, expected, "A DIFC no fit gave is taken from the file");
        compare(now[1].difc, later[1].difc, "The other bank, never fitted, takes the file's DIFC");
        compare(now.map(bank => bank.tzero), later.map(bank => bank.tzero), "TZERO, never fitted, is the file's in both banks");

        const lines = told();
        const kept = lines.filter(text => /fitted calibration was kept/i.test(text));
        const replaced = lines.filter(text => /calibration was taken from/i.test(text));
        compare(lines.length, data.kept ? 2 : 1, "Messages has one line for what was kept and one for what was replaced: " + lines.join(" | "));
        compare(replaced.length, 1, "One line names every replaced value");
        verify(replaced[0].includes("later.h5"), "The line names the file: " + replaced[0]);
        // A bank's part of the line starts at its name and ends where the next one's starts.
        const part = (line, bank) => line.slice(line.indexOf(names[bank])).split(";")[0];
        verify(names.every(name => replaced[0].includes(name)), "Both banks had a value replaced: " + replaced[0]);
        verify(/TOF linear 2000(?![.\d]*[1-9])/.test(part(replaced[0], 1)), "The old DIFC of the other bank is named: " + replaced[0]);
        if (!data.kept) {
            compare(kept.length, 0, "Nothing is said to be kept");
            const old = /TOF linear ([\d.]+\d)/.exec(part(replaced[0], 0));
            verify(old !== null, "The replaced DIFC is named: " + replaced[0]);
            compare(Number(old[1]), data.old, "The old number is named");
            return;
        }
        verify(!part(replaced[0], 0).includes("TOF linear"), "The kept DIFC is not said to be replaced: " + replaced[0]);
        compare(kept.length, 1, "One line says that the fitted calibration was kept");
        verify(part(kept[0], 0).includes("TOF linear") && !kept[0].includes(names[1]), "The line names the fitted bank and its DIFC only: " + kept[0]);
        verify(/later\.h5.*\bother\b/.test(kept[0]), "The line says that the file holds another value: " + kept[0]);
    }

    // What a file brought was never fitted, also where it took the place of a fitted value: the next file replaces it.
    function test_a_files_value_is_not_fitted() {
        loadOver("one.h5");
        let held = banks();
        compare(held.length, 1, "The first file has one pattern");
        fitFirstBank(held);
        loadOver("later.h5");
        held = banks();
        compare(held.map(bank => [bank.difc, bank.tzero]), later.map(bank => [bank.difc, bank.tzero]),
                "A file of two banks over one pattern brings each bank's own calibration");
        Session.loadWarnings.dismissAll();
        loadOver("third.h5");
        const now = banks();
        compare(now.map(bank => [bank.difc, bank.tzero]), third.map(bank => [bank.difc, bank.tzero]),
                "The third file's calibration replaces that of the second file");
        compare(now.map(bank => bank.highest), [thirdCounts, thirdCounts], "The measured points come from the third file");
        const lines = told();
        verify(!lines.some(text => /kept/i.test(text)), "Messages does not say that a file's value was a fitted one: " + lines.join(" | "));
        const replaced = lines.filter(text => /calibration was taken from/i.test(text));
        compare(replaced.length, 1, "One line names the values of the second file: " + lines.join(" | "));
        verify(/TOF linear 1006(?![.\d]*[1-9])/.test(replaced[0]) && /TOF linear 2011(?![.\d]*[1-9])/.test(replaced[0]),
               "Both numbers of the second file are named: " + replaced[0]);
    }
    function test_a_second_experiment_takes_the_files() {
        const held = loadFirst(), fitted = fitFirstBank(held), project = Session.project;
        Session.loadWarnings.dismissAll();
        const before = project.experimentGroups.count;
        load("first.h5", (shown, url) => shown.loadDataIntoNewExperiment(url, "powder", "time-of-flight", "neutron"));
        compare(project.experimentGroups.count, before + 1, "The same file makes a second experiment");
        const second = banks();
        verify(!second.some(bank => held.some(old => old.name === bank.name)), "The shown experiment is the new one");
        compare(second.map(bank => [bank.difc, bank.tzero]), first.map(bank => [bank.difc, bank.tzero]),
                "The second experiment takes each bank's calibration from the file");
        compare(told(), [], "A new experiment replaces no calibration that Messages would name");
        compare(difcOf(held[0]).value, fitted, "The first experiment keeps its fitted DIFC");
    }
}
