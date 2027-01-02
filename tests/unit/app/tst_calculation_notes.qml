// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

// What a calculation leaves out or cannot estimate is listed when that calculation ends, without a fit, and once.
TestCase {
    id: test
    name: "CalculationNotes"
    when: windowShown

    readonly property string pattern: "experiments/bank.edi"
    property string folder: ""

    function cleanup() {
        if (Session.hasProject)
            Session.closeProject();
        Probe.releaseScratchProjects();
    }
    function copied(name) {
        Session.loadWarnings.dismissAll();
        folder = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/" + name + "/project"));
    }
    function open() {
        verify(Session.openProject(folder), "The project opens: " + Session.lastError);
        calculated("The opened project");
    }
    function settled() {
        return !Session.project.calculating && Session.project.readyForEdit();
    }
    function calculated(what) {
        tryVerify(() => settled(), 10000, what + " is calculated");
    }
    function said(words) {
        return Probe.rows(Session.loadWarnings).map(row => row.message).filter(text => text.includes(words));
    }
    // Another calculation, with a value that none of the notes is about.
    function calculateAgain() {
        const length = Session.project.currentStructure.cell.lengthA;
        recalculated.target = Session.project;
        recalculated.clear();
        length.value += 0.01;
        tryVerify(() => recalculated.count > 0 && settled(), 10000, "The changed cell is calculated");
    }
    SignalSpy {
        id: recalculated
        signalName: "recalculated"
    }

    function test_an_absorber_set_in_the_app_is_named_at_once() {
        copied("constraint_expressions");
        open();
        compare(said("scattering length").length, 0, "Lanthanum has no part that is left out");
        verify(Session.project.currentStructure.atomSites.setText(0, "typeSymbol", "Gd"), "The first atom becomes gadolinium");
        tryVerify(() => said("scattering length").length === 1, 10000, "The calculation with the absorber names it, without a fit");
        verify(said("scattering length")[0].includes("for Gd"), "It is the atom just set: " + said("scattering length")[0]);
        calculateAgain();
        compare(said("scattering length").length, 1, "The next calculation does not repeat it");
    }

    function test_a_term_in_one_over_d_is_said_for_each_value_kept() {
        copied("fitted_calibration");
        open();
        compare(said("/d ").length, 0, "The project has no such term");
        const project = Session.project;
        const term = project.currentExperiment.instrument.parameterNamed("calib_d_to_tof_reciprocal");
        verify(term, "The app has the term");
        term.value = 2;
        tryVerify(() => said("2/d ").length === 1, 10000, "A typed value is said when it is calculated, without a fit");
        calculateAgain();
        compare(said("/d ").length, 1, "The next calculation does not repeat it");
        project.adjusting = true;
        try {
            for (const value of [3, 4, 5]) {
                term.value = value;
                tryVerify(() => !project.calculating, 10000, "The dragged value is calculated");
                wait(100);  // the time a message would need to be listed
                compare(said("/d ").filter(text => !text.includes("2/d ")).length, 0, "Nothing is said of a value while it is dragged: " + JSON.stringify(said("/d ")));
            }
        } finally {
            project.adjusting = false;
        }
        tryVerify(() => said("5/d ").length === 1, 10000, "The value it is let go at is said");
        calculated("The value let go");
        compare(said("/d ").length, 1, "No value on the way is, and the line of the earlier one leaves: " + JSON.stringify(said("/d ")));
        term.value = 200;
        tryVerify(() => said("200/d ").length === 1, 10000, "A changed value is said again");
        compare(said("/d ").length, 1, "The line of the value before it leaves: " + JSON.stringify(said("/d ")));
        const others = Probe.rows(Session.loadWarnings).length - 1;
        term.value = 0;
        tryVerify(() => said("/d ").length === 0, 10000, "No line is left once there is no term");
        calculated("The project without the term");
        calculateAgain();
        compare(said("/d ").length, 0, "No term is nothing to say");
        compare(Probe.rows(Session.loadWarnings).length, others, "Every other line stays");
    }

    function test_a_term_set_back_to_an_earlier_value_has_one_line() {
        copied("fitted_calibration");
        // A fit needs measured points: the peak at d = 3 Å, which the calibration puts at 1500 * 3 µs.
        const file = "experiments/pulse.edi";
        let text = SettingsProof.text(folder, file) + "loop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n";
        for (let step = -100; step <= 100; step += 5) {
            const counts = Math.round(40 + 900 * Math.exp(-((step / 12) ** 2) / 2));
            text += (4500 + step) + " " + counts + " " + Math.sqrt(counts).toFixed(4) + "\n";
        }
        verify(SettingsProof.write(folder, file, text), "The measured peak is written");
        open();
        const project = Session.project;
        const term = project.currentExperiment.instrument.parameterNamed("calib_d_to_tof_reciprocal");
        for (const value of [2, 200, 2]) {
            term.value = value;
            tryVerify(() => settled() && said("/d ").length === 1 && said(" " + value + "/d ").length === 1, 10000,
                      "Only the newest value, " + value + ", has a line: " + JSON.stringify(said("/d ")));
            calculateAgain();
            compare(said("/d ").length, 1, "The next calculation leaves that one line: " + JSON.stringify(said("/d ")));
        }
        const fit = project.fit;
        project.currentStructure.cell.lengthA.free = true;
        tryVerify(() => settled() && fit.available, 10000, "The project can be fitted: " + fit.unavailableReason);
        fit.start();
        tryVerify(() => !fit.running && fit.outcome !== "", 30000, "The fit ends");
        calculated("The fitted project");
        compare(said("/d ").length, 1, "The fit adds no line and brings none back: " + JSON.stringify(said("/d ")));
        compare(said(" 2/d ").length, 1, "The line is that of the value in use: " + said("/d ")[0]);
    }

    function test_a_pattern_of_zero_counts_is_said_when_its_background_is_asked_for() {
        copied("constraint_expressions");
        const original = SettingsProof.text(folder, pattern);
        const zeros = original.replace(/^(\d+) 100 1$/gm, "$1 0 1");
        verify(zeros !== original && !/^\d+ 100 1$/m.test(zeros), "Every count of the pattern becomes zero");
        verify(SettingsProof.write(folder, pattern, zeros), "The changed pattern is written");
        open();
        compare(said("every count is zero").length, 0, "The background is given, so nothing is estimated");
        Session.project.currentExperiment.backgroundEstimateMode = "auto";
        tryVerify(() => said("every count is zero").length === 1, 10000, "The estimate that cannot be made is said, without a fit");
        calculated("The pattern of zeros");
        calculateAgain();
        compare(said("every count is zero").length, 1, "The next calculation does not repeat it");
    }
}
