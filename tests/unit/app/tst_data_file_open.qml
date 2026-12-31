// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Globals as Globals
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "MeasuredLoad.js" as MeasuredLoad

TestCase {
    id: test
    name: "DataFileOpen"
    when: windowShown
    property var app
    property var savedRecent
    property string savedLast
    SignalSpy {
        id: settlements
        signalName: "dataLoadSettled"
    }
    Component { id: application; Main {} }

    function init() {
        savedRecent = RecentProjects.settings.recent.slice();
        savedLast = RecentProjects.settings.last;
        Session.closeProject();
        AppState.reset();
    }

    function cleanup() {
        settlements.target = null;
        settlements.clear();
        if (app)
            app.destroy();
        app = null;
        Session.closeProject();
        RecentProjects.settings.recent = savedRecent;
        RecentProjects.settings.last = savedLast;
        RecentProjects.refresh();
    }

    function recordedSettlements() {
        return Array.from(settlements.signalArguments, args => Array.from(args));
    }

    function openWindow(width = 1280, height = 900) {
        app = application.createObject(null, { width, height, visible: true });
        verify(app && waitForRendering(app.contentItem), "The file tests use the rendered application window");
    }

    function loadProgress(file) {
        return Render.descendants(Ui.windowRoot(app)).some(item =>
            item.objectName === "statusBar.fit.progress" && Ui.rendered(item) &&
            item.Accessible.role === Accessible.ProgressBar && item.Accessible.name.includes(file));
    }

    function test_file_chooser_leaves_the_gui_live_during_load_data() {
        return [{tag: "usual", width: 1280, height: 900}, {tag: "low", width: 800, height: 800}];
    }

    function test_file_chooser_leaves_the_gui_live_during_load(data) {
        const directory = "tests/fixtures/ui_responsiveness/scan/44k_data/";
        const fileName = "scan-0514_pilatus_integrated_0000.xy";
        const relative = directory + fileName;
        const expected = SettingsProof.repoText(relative).split(/\r?\n/)
            .map(line => line.trim())
            .filter(line => line && !line.startsWith("#"))
            .map(line => line.split(/\s+/).map(Number))
            .filter(row => row[1] > 0);
        verify(expected.length > 0, "The committed scan member supplies positive Bragg observations");

        openWindow(data.width, data.height);
        if (data.tag === "low") {
            // The Main window can restore the previous case's size during its first layout.
            app.width = data.width;
            app.height = data.height;
            tryCompare(app, "width", 800, 2000, "The low-window witness is 800 pixels wide");
            tryCompare(app, "height", 800, 2000, "The low-window witness is 800 pixels tall");
        }
        const input = Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment");
        verify(Session.openProject(SettingsProof.copyProject(input)), "The GUI opens the existing powder project");
        tryCompare(Session.project, "calculating", false, 15000, "The starting calculation settles before the probe");
        const project = Session.project;
        project.askDataLoadOptions = true;
        verify(project.createExperiment(), "The file chooser targets a new experiment");
        const wavelength = project.currentExperiment.instrument.parameterNamed("setup_wavelength");
        verify(wavelength !== null, "The new powder row exposes its wavelength");
        wavelength.value = 1.54;
        const previousFile = project.currentExperiment.dataFile;
        verify(previousFile !== fileName, "The destination initially has different data");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        Ui.click(test, Probe, app, "sideBar.tab.basic");
        Ui.expandGroup(test, Probe, app, "group.experiments");
        let loadCell;
        tryVerify(() => (loadCell = Ui.find(Ui.page(app), "experiments.loadData." + project.currentExperimentGroup,
                                            true)) !== null, 2000, "The existing experiment supplies a Load data cell");
        const loadButton = loadCell.children.find(item => typeof item.pressed === "boolean");
        let sidebar = loadCell.parent;
        while (sidebar && typeof sidebar.coveredBelow !== "number")
            sidebar = sidebar.parent;
        verify(loadButton && sidebar, "The Load data button belongs to the scrolling sidebar");
        tryCompare(sidebar, "underway", false, 2000, "The sidebar finishes placing its folded groups");
        const buttonRect = () => loadButton.mapToItem(sidebar, 0, 0, loadButton.width, loadButton.height);
        const fullyVisible = () => {
            const rect = buttonRect();
            return rect.y >= sidebar.coveredAbove
                && rect.y + rect.height <= sidebar.height - sidebar.coveredBelow;
        };
        for (let turn = 0; turn < 6 && !fullyVisible(); ++turn) {
            const previousY = sidebar.contentY;
            const y = (sidebar.coveredAbove + sidebar.height - sidebar.coveredBelow) / 2;
            const delta = buttonRect().y < sidebar.coveredAbove ? 120 : -120;
            mouseWheel(sidebar, sidebar.width - 4, y, 0, delta);
            tryVerify(() => Math.abs(sidebar.contentY - previousY) >= 1 && !sidebar.underway && !sidebar.moving,
                      2000, "A real wheel turn moves the sidebar and settles");
        }
        verify(fullyVisible(), "The whole Load data button is clear of the folded groups");
        const loadPoint = Ui.pointerAfterFrame(test, app, loadButton);
        let pressDelay = 0;
        for (let parent = loadButton.parent; parent; parent = parent.parent)
            if (typeof parent.pressDelay === "number")
                pressDelay = Math.max(pressDelay, parent.pressDelay + 1);
        mouseClick(loadButton, loadPoint.x, loadPoint.y, Qt.LeftButton, Qt.NoModifier, pressDelay);
        // Before: the Text columns format action. After: the common local-files source.
        let menu;
        tryVerify(() => {
            menu = Probe.objectsWithProperty(app, "objectName")
                .find(item => item.objectName === "experiments.load.dataFiles" && Ui.exposed(item));
            return !!menu;
        }, 2000, "The existing experiment's menu shows the local-files action");
        const point = Ui.clickPoint(menu);
        mouseClick(menu, point.x, point.y);
        let dialogs;
        tryVerify(() => {
            dialogs = Array.from(SettingsProof.projectFileDialogs(app, false));
            return dialogs.length === 1;
        }, 2000, "The local-files action opens one native chooser");

        let between = null;
        let onReturn;
        MeasuredLoad.run(this, app, project, () => {
            SettingsProof.withBackgroundWorkHeld(() => {
                const started = Date.now();
                verify(SettingsProof.chooseProjectLocation(dialogs[0], Probe.repoUrl(relative), false),
                       "The chooser delivers the committed scan member");
                onReturn = project.currentExperiment.dataFile;
                Qt.callLater(() => {
                    between = {file: project.currentExperiment.dataFile, progress: loadProgress(fileName)};
                });
                tryVerify(() => between !== null, 15000, "The GUI dispatches the queued event while the worker is held");
                verify(!between.progress, "The first queued event does not show progress before the display delay");
                tryVerify(() => loadProgress(fileName), 3000,
                          "A held read eventually shows its file in the accessible status-bar progress");
                verify(Date.now() - started >= 1000, "A held read shows progress only after one second of work");
            });
        }, {uncheck: ["excludedRegions"]});

        tryVerify(() => Session.project.currentExperiment.dataFile === fileName, 15000,
                  "The requested measured-data file becomes the experiment's source");
        tryVerify(() => Session.project.currentExperiment.measCalcPoints().meas.length === expected.length,
                  15000, "The plot receives all positive intensity rows in the source file");
        const measured = Session.project.currentExperiment.measCalcPoints().meas;
        compare(measured[0], expected[0][1], "The plot starts with the first admitted source intensity");
        compare(measured[measured.length - 1], expected[expected.length - 1][1],
                "The plot reaches the final admitted source intensity");
        compare(onReturn, previousFile, "Accepting the chooser returns before the first observations are published");
        compare(between.file, previousFile, "The GUI event runs before the read's result reaches the experiment");
        verify(!project.loadingData && !loadProgress(fileName),
               "The model and accessible progress both retire after data reaches the window");
    }

    function test_load_progress_and_stop_remain_visible_on_home() {
        openWindow();
        const source = Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment");
        verify(Session.openProject(SettingsProof.copyProject(source)), "Home navigation starts with an open powder project");
        const project = Session.project;
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                  "All project pages are loaded before testing status visibility");
        tryCompare(project, "calculating", false, 15000, "The starting calculation settles before the held read");
        const previousFile = project.currentExperiment.dataFile;
        const path = "tests/fixtures/online_sources/three_points.xye";
        settlements.target = project;
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        SettingsProof.withBackgroundWorkHeld(() => {
            const before = project.startedDataLoad();
            verify(!project.loadData(0, Probe.repoUrl(path)), "A file over measured data waits for the user's answer");
            compare(project.startedDataLoad(), before, "No read starts before the question is answered");
            MeasuredLoad.answerOneWay(this, Ui.experimentDialog(this, app, "datasets.replaceData"), true);
            tryVerify(() => project.startedDataLoad() > 0 && project.startedDataLoad() !== before, 3000,
                      "The agreed local file starts reading off the GUI thread");
            const id = project.startedDataLoad();
            tryVerify(() => loadProgress("three_points.xye"), 3000,
                      "The held read first shows its accessible progress on Experiment");
            // The held load deliberately keeps the status bar updating while the Home tab is usable.
            Ui.click(test, Probe, app, "appBar.tab.home", true);
            tryCompare(Globals.Vars, "appBarCurrentIndex", 0, 3000, "The user reaches Home while the local file is still held");
            verify(loadProgress("three_points.xye"), "Home still shows accessible status-bar progress for the same file");
            const stop = Ui.control(Probe, app, "statusBar.fit.button");
            verify(stop && Ui.rendered(stop) && stop.Accessible.name === "Stop",
                   "Home retains the accessible Stop for its visible load");
            Ui.click(test, Probe, app, "statusBar.fit.button");
            tryCompare(settlements, "count", 1, 3000, "Stopping from Home settles the held request");
            compare(recordedSettlements(), [[id, false]], "Home Stop cancels exactly the named read");
            compare(project.currentExperiment.dataFile, previousFile, "Home Stop leaves the previously published data intact");
        });
    }

    function test_dropped_load_reports_its_own_number_data() {
        return [{ tag: "supersede-pending" }, { tag: "cancel" }, { tag: "remove-experiment" }];
    }

    function test_dropped_load_reports_its_own_number(data) {
        const input = Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment");
        verify(Session.openProject(SettingsProof.copyProject(input)),
               "The data load tests start from a committed powder project");
        const project = Session.project;
        tryCompare(project, "calculating", false, 15000, "The starting calculation settles");
        verify(project.createExperiment(), "The asynchronous loads target a new row");
        const index = project.currentExperimentIndex;
        const originalCount = project.experiments.count;
        project.askDataLoadOptions = true;
        project.currentExperiment.instrument.parameterNamed("setup_wavelength").value = 1.54;
        const original = project.currentExperiment.dataFile;
        const firstPath = "tests/fixtures/ui_responsiveness/scan/44k_data/scan-0514_pilatus_integrated_0000.xy";
        const secondPath = "tests/fixtures/online_sources/three_points.xye";
        settlements.target = project;
        verify(settlements.valid, "A started load emits a numbered settlement");
        verify(project.loadData(index, Probe.repoUrl(firstPath)), "The first file is admitted");
        const firstId = project.startedDataLoad();
        verify(firstId > 0, "The first load gets a positive identifier");
        compare(settlements.count, 0, "The first call returns before publishing a settlement");

        if (data.tag === "supersede-pending") {
            verify(project.currentExperiment.calculationOnly,
                   "The first in-flight request has published no measured data");
            verify(project.loadData(index, Probe.repoUrl(secondPath)),
                   "A newer request can supersede an unpublished first load");
            const secondId = project.startedDataLoad();
            verify(secondId > 0 && secondId !== firstId, "The replacement gets a different identifier");
            MeasuredLoad.confirmModel(this, project);
            tryCompare(settlements, "count", 2, 15000, "Both load identifiers settle");
            compare(recordedSettlements(), [[firstId, false], [secondId, true]],
                    "The discarded read and the applied read each get their own outcome");
            compare(project.currentExperiment.dataFile, "three_points.xye",
                    "Only the replacement file reaches the experiment");
            const rows = Probe.rows(project.currentExperiment.pattern).map(
                row => [row.x, row.intensityMeas, row.intensityMeasSu]);
            compare(rows, [[21.5, 17.25, 0.75], [22.75, 31.75, 1.25], [25.125, 23.5, 1.5]],
                    "Published measurements equal the replacement fixture's independent columns");
        } else {
            if (data.tag === "cancel")
                project.cancelDataLoad();
            else
                project.removeExperiment(index);
            tryCompare(settlements, "count", 1, 15000, "A discarded read settles once");
            compare(recordedSettlements(), [[firstId, false]],
                    "The discarded identifier reports that no data was applied");
            if (data.tag === "cancel")
                compare(project.currentExperiment.dataFile, original, "Cancel retains the previous data file");
            else
                compare(project.experiments.count, originalCount - 1, "Dropping the old read leaves its target removed");
        }
    }

    function test_edits_during_read_survive_publication() {
        const original = Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment");
        verify(Session.openProject(SettingsProof.copyProject(original)), "The edit uses a saved powder project");
        const project = Session.project;
        tryCompare(project, "calculating", false, 15000, "The initial view is ready before the read");
        project.askDataLoadOptions = true;
        verify(project.createExperiment(), "The edit and asynchronous read share a new powder row");
        const index = project.currentExperimentIndex;
        project.currentExperiment.instrument.parameterNamed("setup_wavelength").value = 1.54;
        settlements.target = project;
        const input = Probe.repoUrl("tests/fixtures/online_sources/three_points.xye");
        verify(project.loadData(index, input), "The fresh powder row admits its first read");
        const id = project.startedDataLoad();
        verify(id > 0, "The first call returns its own request id while reading");
        const editedCutoff = 14.125;
        project.currentExperiment.cutoffFwhm = editedCutoff;
        compare(project.currentExperiment.cutoffFwhm, editedCutoff, "The edit goes through during the read");
        MeasuredLoad.confirmModel(this, project);
        tryCompare(settlements, "count", 1, 15000, "The requested read finishes after the edit");
        compare(recordedSettlements(), [[id, true]], "The read publishes successfully under its own id");
        compare(project.currentExperiment.dataFile, "three_points.xye", "The picked file is applied");
        compare(project.currentExperiment.cutoffFwhm, editedCutoff, "Publishing the input retains the intervening edit");
    }

    function newSingleCrystalProject() {
        verify(Session.createProject("reflection_case", "", String(SettingsProof.emptyDirectory())),
               "The application creates a fresh project for the reflection read");
        const project = Session.project;
        project.askDataLoadOptions = true;
        verify(project.createExperiment(), "The project contains one empty experiment");
        verify(project.setExperimentType(0, "sampleForm", "single crystal"),
               "The input is targeted at an empty single-crystal experiment");
        settlements.target = project;
        return project;
    }

    function test_fullprof_reflections_keep_the_two_banks_and_wavelength() {
        const project = newSingleCrystalProject();
        const path = "tests/fixtures/single_crystal/load_two_banks.int";
        const lines = SettingsProof.repoText(path).trim().split(/\r?\n/);
        const wavelength = Number(lines[2].split(/\s+/)[0]);
        const observations = lines.slice(3).map(line => line.trim().split(/\s+/).map(Number));
        const banks = [...new Set(observations.map(row => row[5]))].sort((a, b) => a - b);
        compare(banks, [2, 7], "The independently written fixture contains two distinct bank codes");
        verify(project.loadData(0, Probe.repoUrl(path)), "The reflection reader admits the FullProf input");
        const load = project.startedDataLoad();
        verify(load > 0, "The reflection read starts as an asynchronous load");
        MeasuredLoad.confirmModel(this, project);
        tryCompare(settlements, "count", 1, 15000, "The FullProf read settles");
        compare(recordedSettlements(), [[load, true]], "The FullProf request settles as applied");
        compare(project.experiments.count, banks.length, "Each input bank becomes one experiment");
        for (let i = 0; i < banks.length; ++i) {
            project.currentExperimentIndex = i;
            const experiment = project.currentExperiment;
            compare(experiment.name, "load_two_banks_" + banks[i], "The bank code is retained in the experiment");
            compare(experiment.instrument.parameterNamed("setup_wavelength").value, wavelength,
                    "Each bank uses the wavelength from the third FullProf header line");
            const actual = Probe.rows(experiment.singleCrystalReflections)
                .map(row => [row.h, row.k, row.l, row.intensityMeas, row.intensityMeasSu]);
            const expected = observations.filter(row => row[5] === banks[i]).map(row => row.slice(0, 5));
            compare(actual, expected, "A bank contains its own indexed reflections and their measured values");
        }
    }

    function test_reflection_read_is_refused_after_a_change_of_kind() {
        const project = newSingleCrystalProject();
        const input = Probe.repoUrl("tests/fixtures/single_crystal/load_two_banks.int");
        let refusal = "";
        const record = message => refusal = message;
        project.refused.connect(record);
        verify(project.loadData(0, input), "The original single-crystal read starts");
        const load = project.startedDataLoad();
        verify(load > 0, "The started reflection request has its own number");
        verify(project.setExperimentType(0, "sampleForm", "powder"),
               "The still-empty target changes kind before the worker's answer is delivered");
        tryCompare(settlements, "count", 1, 15000, "The incompatible read settles under its own number");
        compare(recordedSettlements(), [[load, false]], "The incompatible read cannot apply");
        // The old generic sentence now names the file, the changed type and the retry.
        tryVerify(() => refusal !== "" || project.lastError !== "", 4000,
                  "The settled request supplies a user-facing refusal");
        const reason = refusal || project.lastError;
        project.refused.disconnect(record);
        verify(/(?:sample form|type|kind|beam mode|project).*chang|chang.*(?:sample form|type|kind|beam mode)/i.test(reason) &&
               /read|load/i.test(reason),
               "The refusal explains that an in-flight type change prevented the load: " + reason);
        compare(project.experiments.count, 1, "No extra banks are added after the type changes");
        verify(project.currentExperiment.calculationOnly, "The changed target has no applied measurements");
    }

    function test_create_save_and_reopen_zns_cus() {
        openWindow();
        Ui.click(test, Probe, app, "home.start");
        Ui.click(test, Probe, app, "project.create");
        const dialog = SettingsProof.creationDialog(app);
        verify(dialog !== null, "Create Project opens a real application form");
        tryCompare(dialog, "opened", true, 3000, "The Create Project dialog opens before input");
        dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
        const name = findChild(dialog, "createProject.name");
        const title = findChild(dialog, "createProject.title");
        verify(name && SettingsProof.type(name, "zns-cus"), "The Windows witness enters a project name");
        verify(title, "The Create form exposes the title field");
        title.forceActiveFocus();
        tryCompare(title, "activeFocus", true, 3000, "The title field takes keyboard focus");
        verify(SettingsProof.type(title, "ZnS-CuS"), "The Create form receives the reported title");
        const ok = dialog.standardButton(Dialog.Ok);
        verify(ok && ok.enabled, "A valid Create form allows the user to press OK");
        const point = Ui.clickPoint(ok);
        mouseClick(ok, point.x, point.y);
        tryVerify(() => Session.hasProject, 15000, "The renderer stays alive after Create");
        compare(Session.project.title, "ZnS-CuS", "The opened project retains the reported title");
        const directory = Session.projectDirectoryUrl(Session.projectLocation);
        const savedDescription = "Saved through the application after Create";
        Session.project.description = savedDescription;
        app.requestActivate();
        keyClick(Qt.Key_S, Qt.ControlModifier);
        tryVerify(() => SettingsProof.fileObservation(directory, "project.edi").text.includes(savedDescription),
                  15000, "The application's Save action writes the new description to disk");
        Session.closeProject();
        verify(Session.openProject(directory), "The application reopens the saved directory");
        compare(Session.project.description, savedDescription, "Reopen reads the change saved by the GUI");
    }

    function test_save_as_keeps_carried_scan_frame() {
        const input = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/report_context/long-scan"));
        const frame = "scan/point00.dat";
        const original = SettingsProof.fileFacts(input, frame);
        verify(original.readable, "The starting folder already owns the scan frame");
        verify(Session.openProject(input), "The application opens the folder project: " + Session.lastError);
        tryVerify(() => Session.project.readyForEdit(), 8000, "The scan is ready before Save As");

        const destination = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "saved-scan");
        verify(Session.saveProjectAs(destination, false, false),
               "Save As publishes a fresh folder with the carried scan: " + Session.lastError);
        const saved = SettingsProof.fileFacts(destination, frame);
        verify(saved.readable, "The saved folder owns a readable scan frame");
        compare(saved.sha256, original.sha256, "The saved scan frame has the original bytes");
        Session.closeProject();
        verify(Session.openProject(destination), "The application reopens the saved scan folder");
    }

    function test_recent_paths_at_start_data() {
        return [{ tag: "Université", missing: "Łódź" }, { tag: "Łódź", missing: "Université" }];
    }

    function test_recent_paths_at_start(data) {
        const root = SettingsProof.localPath(SettingsProof.emptyDirectory());
        const target = root + "/" + data.tag;
        const missing = root + "/" + data.missing;
        verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))),
               "The Unicode save begins from an independently committed project");
        verify(Session.saveAs(Session.projectDirectoryUrl(target)), "The app saves the project under its exact Unicode name");
        Session.closeProject();
        RecentProjects.settings.recent = [missing, target];

        openWindow();
        AppState.open(AppState.Page.Project);
        Ui.expandGroup(test, Probe, app, "group.recentProjects");
        // The page is loaded in the background, so its rows may be drawn a moment after the group opens.
        let absent = null;
        let present = null;
        tryVerify(() => {
            absent = Ui.control(Probe, app, "recentProjects.status.0");
            present = Ui.control(Probe, app, "recentProjects.status.1");
            return absent && present;
        }, 5000, "Both Unicode paths appear in Recent Projects when the window starts");
        compare(absent.toolTip, "Missing", "A missing Unicode folder is reported without closing the app");
        compare(present.toolTip, "Found", "The saved Unicode folder is available under its original name");
        Ui.click(test, Probe, app, "recentProjects.path.1");
        tryVerify(() => Session.hasProject, 15000, "The Found Unicode row reopens the real project");
        compare(Session.projectLocation, target, "Recent Projects opens the exact file-system path");
    }
}
