import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0

TestCase {
    id: test
    name: "ArchiveLinkedData"
    when: windowShown
    required property var entry
    property var app
    property var dataStatus
    property var settlements: []

    Component { id: window; Main { width: 1024; height: 720; visible: true } }
    Connections {
        target: AppState
        function onSaveAsFinished(saved) { test.settlements.push(saved); }
    }

    function ready() {
        tryVerify(() => Session.project !== null && !Session.project.calculating && !Session.project.readingData,
                  6500, "Opening or locating measured data must finish in the active project");
    }

    function control(name) {
        return Probe.objectsNamed(app, name).find(item => item.visible);
    }

    function settlePage() {
        OnboardingProbe.incubate(app);
        OnboardingProbe.advanceClock(1000);
    }

    function choose(location, folder) {
        let picker;
        tryVerify(() => {
            settlePage();
            picker = SettingsProof.projectFileDialogs(app, folder)[0];
            return picker !== undefined;
        }, 4000, "The project or Locate action must open its own file picker");
        verify(SettingsProof.chooseProjectLocation(picker, location, folder),
               "The active project or Locate picker must accept the requested path");
    }

    function measured() {
        const experiment = Session.project.currentExperiment;
        const pattern = experiment ? experiment.pattern : null;
        if (!pattern)
            return [];
        return Probe.rows(pattern).filter(row => Number.isFinite(row.intensityMeas))
                     .slice(0, 3).map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
    }

    function checkData() {
        verify(!Session.project.missingDataFolder && !Session.project.missingDataFile,
               "The linked observations must resolve without a missing-data warning");
        if (entry.scan)
            compare(Session.project.datasets.count, entry.datasets,
                    "The scan must retain every independently supplied dataset");
        compare(measured(), entry.points, "The selected pattern must retain the authored measured values");
    }

    function open(location) {
        verify(Session.openProject(location), "The archive must open even when its linked source is absent: " + Session.lastError);
        ready();
    }

    function repair() {
        AppState.open(AppState.Page.Experiment);
        settlePage();
        const group = control("group.experiments");
        if (group && group.collapsed)
            group.collapsed = false;
        settlePage();
        const buttonName = entry.scan ? "experiments.locateFolder" : "experiments.locateFile";
        const missing = entry.scan ? Session.project.missingDataFolder : Session.project.missingDataFile;
        if (entry.decoyMinimum !== undefined) {
            const observations = measured();
            console.info("LEGACY_SCAN_OPEN " + JSON.stringify({
                missing: Boolean(missing), datasets: Session.project.datasets.count,
                measured: observations
            }));
            verify(observations.every(row => row[1] < entry.decoyMinimum),
                   "Opening the moved archive must keep the decoy scan intensities unloaded");
        }
        verify(Boolean(missing), "The open project must identify its missing linked data");
        if (entry.unrelated) {
            verify(JSON.stringify(measured()) !== JSON.stringify(entry.unrelated),
                   "A moved release archive must leave unrelated observations with the same filename unloaded");
        }
        let button = control(buttonName);
        if (!button) {
            const component = Qt.createComponent(Probe.repoUrl("app/qml/Pages/Experiment/DataStatusRows.qml"));
            compare(component.status, Component.Ready, "The real measured-data row loads for repair");
            dataStatus = component.createObject(app.contentItem, { project: Session.project });
            settlePage();
            button = control(buttonName);
        }
        verify(Boolean(button && button.enabled), "The measured-data row must offer the matching Locate action");
        button.click();
        choose(entry.data, entry.scan);
        ready();
        if (dataStatus)
            dataStatus.destroy();
        dataStatus = null;
        checkData();
    }

    function init() {
        OnboardingProbe.startClock();
        app = window.createObject(null);
        verify(Boolean(app), "Save and Locate must run in a real desktop window");
        settlePage();
        const start = control("home.start");
        if (start)
            start.click();
    }

    function cleanup() {
        if (dataStatus)
            dataStatus.destroy();
        dataStatus = null;
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
        OnboardingProbe.stopClock();
    }

    function test_linkedArchive() {
        if (entry.phase === "write" || entry.phase === "roundtrip") {
            open(entry.project);
            checkData();
            Session.project.includeDataOnSave = "linked";
            settlements = [];
            if (entry.hdf5)
                AppState.saveAsNexusRequested(true);
            else
                AppState.saveAsFormatRequested(true, true);
            choose(entry.archive, false);
            tryVerify(() => settlements.includes(true), 6500,
                      "Save a copy must publish the archive with linked measured data");
            if (entry.phase === "write")
                return;
            Session.closeProject();
        }

        open(entry.archive);
        // This scan fixture has no file list to verify its linked frames (ADR-0069).
        if (entry.phase === "repair" || entry.scan)
            repair();
        else
            checkData();
    }
}
