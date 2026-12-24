// SPDX-License-Identifier: BSD-3-Clause
import QtCore
import QtQuick
import QtTest

import edi.app

// During a sequential fit, choosing a dataset and a bank on Analysis → Pattern shows that bank's calculated curve on
// the chart itself (its calculated series), never the measured curve alone: a WISH scan of six runs in five banks, whose
// data are in this repository.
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
        const source = Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project");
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

        const bank = project.bankLabels[1];
        project.fit.start();
        tryVerify(() => project.fit.scanFitted >= 2, 60000, "the sequential fit reaches its second run");
        verify(project.fit.running, "the scan is still running");

        // An unfinished dataset first, while the scan surely runs: its starting calculation.
        project.currentExperimentIndex = 5;
        tryCompare(project, "currentDatasetIndex", 5, 30000);
        chooseBank(project, bank);
        verify(project.fit.running, "the scan still runs at the unfinished check");
        tryVerify(() => shownCount(holder, "calculatedSeries") > 0, 60000, "an unfinished run's bank shows its calculated curve");

        // A finished dataset: its fitted calculation, on the same bank.
        project.currentExperimentIndex = 0;
        tryCompare(project, "currentDatasetIndex", 0, 30000);
        chooseBank(project, bank);
        tryVerify(() => shownCount(holder, "calculatedSeries") > 0, 60000, "a finished run's bank shows its calculated curve");
        // It stays while later datasets finish.
        const fitted = project.fit.scanFitted;
        tryVerify(() => project.fit.scanFitted > fitted || !project.fit.running, 60000, "the fit moves on or ends");
        verify(shownCount(holder, "calculatedSeries") > 0, "the calculated curve stays while the scan goes on");
    }
}
