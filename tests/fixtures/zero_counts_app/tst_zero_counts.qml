// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

// Data files of zero counts (beam off), written by tests/system/py/test_zero_count_files_app.py.
TestCase {
    id: test
    name: "ZeroCounts"
    when: windowShown
    visible: true
    width: 1100
    height: 760

    property var chart: null
    Component {
        id: patternFactory
        PatternChart { width: 1100; height: 760 }
    }
    SignalSpy {
        id: running
        target: Session.project ? Session.project.fit : null
        signalName: "runningChanged"
    }

    // What the app's two refusal dialogs are given to say.
    property var refusals: []
    Connections {
        target: Session.project ? Session.project.fit : null
        function onRefused(message) {
            test.refusals = test.refusals.concat([message]);
        }
    }
    Connections {
        target: Session.project
        function onRefused(message) {
            test.refusals = test.refusals.concat([message]);
        }
    }
    Connections {
        target: Session
        function onRefused(message) {
            test.refusals = test.refusals.concat([message]);
        }
    }

    function cleanup() {
        refusals = [];
        if (chart)
            chart.destroy();
        chart = null;
        if (Session.hasProject)
            Session.closeProject();
        Preferences.resetToDefaults();
    }
    function open(name) {
        verify(Session.openProject(Probe.referenceUrl(name)), "The project opens: " + Session.lastError);
        tryVerify(() => settled(), 5000, "The project is calculated");
    }
    function settled() {
        return !Session.project.calculating && Probe.datasetReady(Session.project);
    }
    function said() {
        const project = Session.project;
        const entries = Probe.rows(Session.loadWarnings).map(row => row.message);
        return [project.lastError, project.fit.unavailableReason, project.fit.outcome].concat(refusals, entries).filter(text => text);
    }
    // The measured points the chart draws for the experiment shown.
    function drawn() {
        if (chart)
            chart.destroy();
        Preferences.patternMeasuredStyle = "linePoints";  // so that a line holds the counts
        chart = patternFactory.createObject(test, {experiment: Session.project.currentExperiment});
        verify(chart !== null && waitForPolish(chart), "The pattern chart is drawn");
        const line = findChild(chart, "chart.series.meas");
        verify(line !== null, "The chart owns its measured line");
        const counts = () => Array.from({length: line.count}, (_, i) => line.at(i).y).filter(y => isFinite(y));
        tryVerify(() => counts().length > 0, 2000, "The measured counts are drawn");
        return counts();
    }
    function background() {
        return Probe.rows(Session.project.currentExperiment.background).map(row => [row.position, row.intensity.value]);
    }

    function test_scan_shows_every_file_data() {
        return [{tag: "none", zero: []}, {tag: "first", zero: [0]}, {tag: "middle", zero: [1]}, {tag: "every", zero: [0, 1, 2]}];
    }
    function test_scan_shows_every_file(data) {
        open("scan-" + data.tag);
        const project = Session.project;
        for (const index of [0, 1, 2]) {
            project.currentExperimentIndex = index;
            tryVerify(() => settled() && project.currentDatasetIndex === index, 5000, "File " + index + " is shown");
            compare(project.lastError, "", "File " + index + " is shown without an error");
            const counts = drawn();
            compare(counts.length, 6, "Every point of file " + index + " is drawn");
            compare(counts.every(count => count === 0), data.zero.includes(index), "The counts of file " + index + " are its own");
        }
    }

    function test_alone_is_shown_and_not_fitted() {
        open("alone");
        const project = Session.project;
        compare(project.lastError, "", "The file of zeros is shown without an error");
        compare(JSON.stringify(drawn()), JSON.stringify([0, 0, 0, 0, 0, 0]), "Every zero is drawn");
        if (project.fit.available) {
            running.clear();
            project.fit.start();
            tryVerify(() => !project.fit.running && (running.count >= 2 || said().length > 0), 5000, "The fit ends or is refused");
        }
        verify(said().some(text => /pattern/.test(text) && /\bzero\b|no (?:point|intensity)/.test(text)),
               "A sentence names the experiment and its zero counts: " + JSON.stringify(said()));
        verify(!project.fit.canUndo, "No fit of zeros changed a value");
    }

    function test_background_is_not_estimated() {
        open("alone");
        const project = Session.project, before = JSON.stringify(background());
        compare(background().length, 2, "The project has its own two background points");
        Session.loadWarnings.dismissAll();
        project.estimateBackground();
        tryVerify(() => settled(), 5000, "The estimate ends");
        compare(JSON.stringify(background()), before, "An estimate that cannot be made leaves the background as it was");
        verify(said().some(text => /background/i.test(text)), "A sentence says that the background was not estimated: " + JSON.stringify(said()));
    }
}
