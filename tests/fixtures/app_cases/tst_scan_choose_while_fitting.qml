// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A scan fitted again replaces its results while the user goes through its datasets: each is shown, and none is refused.
TestCase {
    id: test

    property string refusal: ""
    property int chosen: 0

    name: "ScanChooseWhileFitting"
    when: windowShown

    Connections {
        target: Session.project
        function onRefused(message: string): void {
            test.refusal = test.refusal || message;
        }
    }

    function cleanup() {
        tryVerify(() => !Session.project.fit.running, 60000);
        Session.closeProject();
    }

    function fits() {
        tryVerify(() => Session.project.fit.available && !Session.project.calculating, 60000, Session.project.fit.unavailableReason);
        Session.project.fit.start();
        verify(Session.project.fit.running, Session.project.fit.unavailableReason);
    }

    function rowsOf(folder) {
        return TestFiles.readText(folder + "/analysis/results.csv").trim().split("\n").map(line => line.split(","));
    }
    // A dataset the run has told of shows its own row of the file. In the long scan, so that the run surely goes on.
    function test_values_are_those_of_the_file() {
        const copy = TestFiles.copyFolder(ApplicationInfo.localPath(Qt.resolvedUrl("../projects/pd-neut-cwl_cosio-d20_scan-162f/project")));
        verify(Session.openProject(TestFiles.url(copy)), Session.lastError);
        const project = Session.project;
        refusal = "";
        for (const pass of ["first fit", "fitted again"]) {
            fits();
            // The count of the fit before stands until the run begins anew.
            tryVerify(() => project.fit.scanProcessed < 100, 20000);
            tryVerify(() => project.fit.scanProcessed >= 5, 60000);
            const shown = [];
            for (const at of [3, 0, 4, 1]) {
                project.currentExperimentIndex = at;
                const rows = rowsOf(copy);
                const file = project.datasets.text(at, "file");
                const row = rows.find(cells => cells[0].endsWith(file));
                verify(file && row, `${pass}: ${file}`);
                const value = Number(row[rows[0].indexOf("cosio.cell.length_a")]);
                tryVerify(() => project.currentDatasetIndex === at && project.currentStructure.cell.lengthA.value === value, 5000, `${pass}, ${file}: ${project.currentStructure.cell.lengthA.value}, not ${value}`);
                verify(project.fit.running, pass);
                shown.push(value);
            }
            compare(new Set(shown).size, 4);  // no two of them alike, so that another one's value would be seen
            if (pass === "first fit")
                tryVerify(() => !project.fit.running, 120000);
        }
        compare(refusal, "");
        project.fit.cancel();
    }
    function test_choosing_while_it_is_fitted_again_data() {
        return ["sequential", "independent", "joint"].map(mode => ({
                    tag: mode
                }));
    }
    function test_choosing_while_it_is_fitted_again(data) {
        const copy = TestFiles.copyFolder(ApplicationInfo.localPath(Qt.resolvedUrl("../projects/pd-neut-cwl_cosio-d20_scan-3f/project")));
        verify(Session.openProject(TestFiles.url(copy)), Session.lastError);
        const project = Session.project;
        project.analysis.fittingMode = data.tag;
        fits();
        tryVerify(() => !project.fit.running, 120000);
        const count = project.fit.scanFitted;
        refusal = "";
        chosen = 0;
        fits();
        // The run is short, and its end waits for the dataset chosen last.
        while (project.fit.running && chosen < 100) {
            project.currentExperimentIndex = ++chosen % count;
            wait(5);
        }
        verify(chosen > 5, `${chosen}`);
        tryVerify(() => !project.calculating, 60000);
        compare(refusal, "");
    }
}
