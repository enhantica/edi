// SPDX-License-Identifier: BSD-3-Clause
import QtCore
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtQuick
import QtTest

import edi.app

// During a sequential fit, choosing a dataset and a bank on Analysis → Pattern shows that bank's calculated curve on
// the chart itself (its calculated series), never the measured curve alone: the reported WISH case, bank wish_4_7
// of the scan-32p example.
TestCase {
    id: test
    name: "ScanPatternDuringFit"
    when: windowShown
    width: 1200
    height: 800

    // The Analysis page's chart, as MainView makes it.
    Component {
        id: chartComponent

        ProjectPatternChart {
            width: 1200
            height: 800
            settingsPage: "pattern"
        }
    }

    function cleanup() {
        if (Session.project && Session.project.fit.running)
            Session.project.fit.cancel();
        tryVerify(() => !Session.project || !Session.project.fit.running, 60000, "no fit is left running");
        Session.closeProject();
    }

    // The chart's controller: the child that holds its series.
    function controllerOf(chart) {
        if (!chart)
            return null;
        for (let i = 0; i < chart.data.length; ++i) {
            const child = chart.data[i];
            if (child && child.calculatedSeries !== undefined)
                return child;
        }
        return null;
    }

    function shownCount(holder, series) {
        const controller = controllerOf(holder.chart);
        return controller && controller[series] ? controller[series].count : 0;
    }

    function chooseBank(project, name) {
        const bank = project.bankLabels.indexOf(name);
        verify(bank >= 0, `bank ${name} among ${project.bankLabels}`);
        project.currentBank = bank;
        tryCompare(project, "currentBank", bank, 30000);
    }

    function test_the_chosen_bank_shows_its_calculation_while_the_scan_runs() {
        const source = FixedExamples.fixtureSource("pd-neut-tof_y2cugamn4o12-wish_scan-32p");
        verify(Session.openProject(source), Session.lastError);
        const project = Session.project;
        tryVerify(() => !project.calculating && project.fit.available, 60000, project.fit.unavailableReason);
        const folder = StandardPaths.writableLocation(StandardPaths.TempLocation) + `/edi-scan-pattern-${Date.now()}`;
        verify(Session.saveAs(folder), Session.lastError);
        tryVerify(() => !project.calculating && project.fit.available, 60000, project.fit.unavailableReason);

        // In the window itself: the TestCase item is not visible, and a hidden chart draws nothing.
        const holder = createTemporaryObject(chartComponent, test.Window.contentItem, {
            experiment: Qt.binding(() => Session.project ? Session.project.currentExperiment : null),
            axisProject: project
        });
        verify(holder !== null, "the chart has a data holder");
        tryVerify(() => controllerOf(holder.chart) !== null, 30000, "the chart is made");
        tryVerify(() => shownCount(holder, "calculatedSeries") > 0, 60000, "the chart shows a calculated curve before the fit");

        project.fit.start();
        tryVerify(() => project.fit.scanFitted >= 13, 900000, "the sequential fit reaches its 13th dataset");
        verify(project.fit.running, "the scan is still running");

        // An unfinished dataset first, while the scan surely runs: its starting calculation.
        project.currentExperimentIndex = 31;
        tryCompare(project, "currentDatasetIndex", 31, 30000);
        chooseBank(project, "wish_4_7");
        verify(project.fit.running, "the scan still runs at the unfinished check");
        tryVerify(() => shownCount(holder, "calculatedSeries") > 0, 60000, "an unfinished dataset's bank wish_4_7 shows its calculated curve");

        // A finished dataset: its fitted calculation, on the same bank.
        project.currentExperimentIndex = 5;
        tryCompare(project, "currentDatasetIndex", 5, 30000);
        chooseBank(project, "wish_4_7");
        tryVerify(() => shownCount(holder, "calculatedSeries") > 0, 60000, "a finished dataset's bank wish_4_7 shows its calculated curve");
        // It stays while later datasets finish.
        const fitted = project.fit.scanFitted;
        tryVerify(() => project.fit.scanFitted >= fitted + 2 || !project.fit.running, 900000, "the fit moves on or ends");
        verify(shownCount(holder, "calculatedSeries") > 0, "the calculated curve stays while the scan goes on");
    }
}
