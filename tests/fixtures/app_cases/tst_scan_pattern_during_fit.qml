// SPDX-License-Identifier: BSD-3-Clause
import QtCore
import QtQuick
import QtTest

import edi.app

// While a sequential fit runs, choosing a finished dataset shows its fitted calculated curve with the measured one, and
// an unfinished one its starting calculation: never the measured curve alone.
TestCase {
    id: test
    name: "ScanPatternDuringFit"
    when: windowShown

    // Stands in for the Analysis page's pattern chart, shown, as when the owner switched datasets: the experiment
    // counts it as a shown chart, and each pattern it is handed counts as drawn.
    Connections {
        target: Session.project ? Session.project.currentExperiment : null

        function onPatternSourceChanged() {
            target.notePresented();
        }
    }

    function cleanup() {
        if (Session.project && Session.project.fit.running)
            Session.project.fit.cancel();
        tryVerify(() => !Session.project || !Session.project.fit.running, 60000);
        if (Session.project && Session.project.currentExperiment)
            Session.project.currentExperiment.showChart(test, false);
        Session.closeProject();
    }

    function calculated() {
        const experiment = Session.project.currentExperiment;
        return experiment ? experiment.measCalcPoints().calc.length : 0;
    }

    function test_a_chosen_dataset_shows_its_calculation_while_the_scan_runs() {
        const source = Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project");
        verify(Session.openProject(source), Session.lastError);
        const project = Session.project;
        tryVerify(() => !project.calculating && project.fit.available, 60000, project.fit.unavailableReason);
        const folder = StandardPaths.writableLocation(StandardPaths.TempLocation) + `/edi-scan-pattern-${Date.now()}`;
        verify(Session.saveAs(folder), Session.lastError);
        tryVerify(() => !project.calculating && project.fit.available, 60000, project.fit.unavailableReason);

        project.currentExperiment.showChart(test, true);
        project.currentExperiment.notePresented();

        project.fit.start();
        tryVerify(() => project.fit.scanFitted >= 13, 600000);
        verify(project.fit.running, "the scan is still running");

        // A finished dataset: its fitted calculation, and it stays while later datasets finish.
        project.currentExperimentIndex = 5;
        tryVerify(() => project.currentDatasetIndex === 5 && calculated() > 0, 60000, "a finished dataset shows its calculated curve during the scan");
        const fitted = project.fit.scanFitted;
        tryVerify(() => project.fit.scanFitted >= fitted + 2 || !project.fit.running, 600000);
        compare(project.currentDatasetIndex, 5);
        verify(calculated() > 0, "the calculated curve stays while the scan goes on");
        // An unfinished one: its starting calculation.
        if (project.fit.running) {
            project.currentExperimentIndex = 31;
            tryVerify(() => project.currentDatasetIndex === 31 && calculated() > 0, 60000, "an unfinished dataset shows its starting calculation during the scan");
        }
    }
}
