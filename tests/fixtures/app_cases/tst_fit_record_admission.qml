// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A single crystal's fit record counts the reflections its fit admitted. The HEiDi exclusions example leaves out
// reflections with d between 0.85 and 0.90 Å, so which reflections a fit uses follows from the cell. After the app's
// Fit, Save writes the fit's count as the record's points and as the experiment's fitted set. Excluding a Used
// reflection, then a cell edit moving reflections across that range, each change the admission shown for the next fit,
// while every later Save still writes the completed fit's count in both.
Item {
    id: root

    width: 900
    height: 700

    TestCase {
        name: "FitRecordAdmission"
        when: windowShown

        function cleanupTestCase() {
            Session.closeProject();
        }
        function recorded(copy) {
            const found = TestFiles.readText(copy + "/analysis/analysis.edi").match(/^_fit_result\.n_data_points\s+(\d+)\s*$/m);
            verify(found !== null, "the saved project records its fit");
            return Number(found[1]);
        }
        // The fitted set's count the experiment file saves beside its agreement (_refine_ls, ADR-0104).
        function refined(copy) {
            const found = TestFiles.readText(copy + "/experiments/heidi.edi").match(/^_refine_ls\.number_reflns\s+(\d+)\s*$/m);
            verify(found !== null, "the saved experiment records its fitted set");
            return Number(found[1]);
        }
        // The example's measured reflections, h, k, l, I/su and their row, strongest first, from the shipped file.
        function measuredReflections(copy) {
            const text = TestFiles.readText(copy + "/experiments/heidi.edi");
            const rows = text.slice(text.indexOf("_refln.intensity_meas_su")).split("\n").slice(1);
            const found = [];
            for (const line of rows) {
                const cells = line.trim().split(/\s+/);
                if (cells.length < 6 || !/^\d+$/.test(cells[0]))
                    break;
                found.push([Number(cells[1]), Number(cells[2]), Number(cells[3]), Number(cells[4]) / Number(cells[5]), found.length]);
            }
            verify(found.length > 0, "the example's measured reflections");
            return found.sort((a, b) => b[3] - a[3]);
        }
        // The strongest the example excludes neither by indices nor by its d range (0.85 to 0.90 Å at 10.13 Å).
        function strongestReflection(measured, experiment) {
            const best = measured.find(([h, k, l]) => {
                const d = 10.13 / Math.sqrt(h * h + k * k + l * l);
                return !experiment.reflectionExcluded(h, k, l) && !(d >= 0.85 && d <= 0.9);
            });
            verify(best !== undefined, "a reflection the fit uses");
            return [best[0], best[1], best[2], best[4]];
        }
        function test_the_record_keeps_the_fit_admission_after_a_cell_edit() {
            const copy = TestFiles.copyFolder(ExampleRoots.fixedUrl("sc-neut-cwl_tb2ti2o7-heidi_exclusions/project"));
            verify(copy !== "", "a scratch copy of the example");
            const measured = measuredReflections(copy);
            verify(Session.openProject(TestFiles.url(copy)), Session.lastError);
            const project = Session.project;
            tryVerify(() => !project.calculating, 30000);
            const experiment = project.currentExperiment;
            tryVerify(() => experiment.reflectionAdmission.available, 30000);

            const fit = project.fit;
            tryVerify(() => fit.available, 30000, fit.unavailableReason);
            const admitted = experiment.reflectionAdmission.used;
            fit.start();
            tryVerify(() => !fit.running && fit.results.agreement !== null && fit.results.agreement.count > 0, 120000);
            // Save waits for the fit's write-back to finish; until then it refuses and changes nothing.
            tryVerify(() => Session.save(), 30000, Session.lastError);
            compare(recorded(copy), admitted, "the record counts the reflections the fit admitted");
            compare(refined(copy), admitted, "so does the experiment's fitted set");

            // A Used reflection excluded from the table, as a click on its icon does, then Save without fitting again:
            // the next fit leaves it out, while the completed fit's records keep the reflections that fit used.
            const strongest = strongestReflection(measured, experiment);
            verify(!experiment.reflectionExcluded(strongest[0], strongest[1], strongest[2]), strongest.join(" "));
            const usedBefore = experiment.reflectionAdmission.used;
            experiment.toggleExcludedReflection(strongest[0], strongest[1], strongest[2]);
            verify(experiment.reflectionExcluded(strongest[0], strongest[1], strongest[2]));
            tryCompare(experiment.reflectionAdmission, "used", usedBefore - 1, 30000, "the next fit's admission leaves it out");
            tryVerify(() => !project.calculating, 30000);
            verify(Session.save(), Session.lastError);
            compare(recorded(copy), admitted, "the record keeps the fit's reflections after the exclusion");
            compare(refined(copy), admitted, "and so does the experiment's fitted set");
            // The Report page shows the completed fit: its counts and the reflection still drawn as used.
            const report = project.report;
            report.active = true;
            tryVerify(() => !report.calculating && report.model.experiments !== undefined && report.model.experiments.length > 0, 60000);
            const crystal = report.model.experiments[0].single_crystal;
            compare(crystal.admission.used, admitted, "the report counts the fit's reflections");
            compare(crystal.reason[strongest[3]], "", "and draws the excluded reflection as one the fit used");
            report.active = false;

            const cell = project.parameterNamed("tb2ti2o7.cell.length_a");
            verify(cell !== null);
            const before = experiment.reflectionAdmission.used;
            cell.value = cell.value * 0.97;
            compare(cell.lastError, "");
            tryVerify(() => !project.calculating, 30000);
            tryVerify(() => experiment.reflectionAdmission.used !== before, 30000, "the next fit's admission follows the edited cell");

            verify(Session.save(), Session.lastError);
            compare(recorded(copy), admitted, "the record still counts the completed fit's reflections");
            compare(refined(copy), admitted, "and the experiment's fitted set still counts them");
        }
    }
}
