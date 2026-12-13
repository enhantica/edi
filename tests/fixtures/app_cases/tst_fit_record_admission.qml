// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A single crystal's fit record counts the reflections its fit admitted. The HEiDi exclusions example leaves out
// reflections with d between 0.85 and 0.90 Å, so which reflections a fit uses follows from the cell. After the app's
// Fit, Save writes the fit's count as the record's points and as the experiment's fitted set. A cell edit then moves
// reflections across that range: the admission shown for the next fit follows the edited cell, while a second Save
// still writes the completed fit's count in both.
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
        function test_the_record_keeps_the_fit_admission_after_a_cell_edit() {
            const copy = TestFiles.copyFolder(Qt.resolvedUrl("../../../docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_exclusions/project"));
            verify(copy !== "", "a scratch copy of the example");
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
