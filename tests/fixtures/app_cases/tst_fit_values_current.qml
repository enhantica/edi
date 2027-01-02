// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// The line above the chart gives the last fit's Rwp and χ² only while the status bar shows that fit's result: not
// beside values changed since, nor after a fit that was refused or stopped. The record keeps them all the time.
TestCase {
    id: test

    name: "FitValuesCurrent"
    when: windowShown

    property var window: null
    readonly property var project: Session.project

    function init() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
    }
    function cleanup() {
        Session.closeProject();
        window.destroy();
        window = null;
    }

    // The one on the page shown: the others stand beside the window.
    function find(item, name) {
        if (!item.visible)
            return null;
        if (item.objectName === name) {
            const x = item.mapToItem(null, item.width / 2, 0).x;
            return x > 0 && x < window.width ? item : null;
        }
        for (const child of item.children) {
            const found = find(child, name);
            if (found)
                return found;
        }
        return null;
    }
    // What the line shows after the experiment's name.
    function values() {
        const line = find(window.contentItem, "mainArea.blocks.line");
        return line ? line.segments.map(piece => piece.text ?? "").filter(text => text.includes("Rwp")).join() : "no line";
    }
    function fitted() {
        project.fit.start();
        verify(project.fit.running);
        tryVerify(() => !project.fit.running, 60000);
    }
    function settled() {
        tryVerify(() => !project.calculating, 30000);
    }
    function says(status, shown) {
        settled();
        tryVerify(() => find(window.contentItem, "statusBar.fit.outcome")?.valueText === status, 5000, status);
        compare(values(), shown, status);
    }
    SignalSpy {
        id: refused
        target: test.project ? test.project.fit : null
        signalName: "refused"
    }
    SignalSpy {
        id: replacing
        target: test.project
        signalName: "oneWayAsked"
    }

    function test_values_go_with_their_result_data() {
        return [
            {
                tag: "one experiment",
                example: "pd-neut-cwl_lbco-hrpt",
                parameter: "lbco.cell.length_a",
                width: "hrpt.instrument_profile.broad_gauss_w",
                over: "reduced"
            },
            {
                tag: "joint",
                example: "pd-neut-xray-cwl_pbso4-d1a-lab",
                parameter: "pbso4.cell.length_a",
                width: "d1a.instrument_profile.broad_gauss_w",
                over: "joint reduced"
            }
        ];
    }
    function test_values_go_with_their_result(data) {
        // The fit writes its results beside the project, so it works on a copy.
        const copy = TestFiles.copyFolder(Qt.resolvedUrl(`../projects/${data.example}/project`));
        verify(Session.openProject(TestFiles.url(copy)), Session.lastError);
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => find(window.contentItem, "mainArea.blocks.line") !== null, 30000);
        settled();
        tryVerify(() => project.fit.available, 30000);
        fitted();
        tryVerify(() => values() !== "");
        const shown = values();
        verify(shown.includes(`· ${data.over} χ²`), shown);

        says("Success", shown);

        const cell = project.parameterNamed(data.parameter);
        verify(cell);
        cell.value = cell.value * 1.001;
        compare(cell.lastError, "");
        says("Outdated", "");
        verify(project.fit.results.rowCount() > 0, "the record stays");
        project.undo();
        says("Success", shown);

        // No pattern can be calculated with this width: the app takes the change back itself, and the result is current.
        const width = project.parameterNamed(data.width);
        verify(width);
        const start = width.value;
        width.value = -1000;
        tryVerify(() => Session.lastError.includes("The change was undone"), 30000, "the app says that it took the change back");
        compare(width.value, start);
        says("Success", shown);

        project.fit.start();
        project.fit.cancel();
        tryVerify(() => !project.fit.running, 60000);
        says("Stopped", "");
        project.undo();
        says("Success", shown);
    }

    function open(path) {
        verify(Session.openProject(path), Session.lastError);
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => find(window.contentItem, "mainArea.blocks.line") !== null, 30000);
        settled();
        tryVerify(() => project.fit.available, 30000);
    }
    function exclude(start, end) {
        const regions = project.currentExperiment.excludedRegions;
        regions.append();
        const row = regions.rowCount() - 1;
        regions.setEnd(row, end);
        regions.setStart(row, start);
        compare(regions.rowCount(), row + 1);
    }

    // A fit is of the points it used: with others, its result is outdated as with other values.
    function test_values_go_with_their_points_data() {
        return [
            {
                tag: "one experiment",
                example: "pd-neut-cwl_lbco-hrpt",
                experiment: 0
            },
            {
                tag: "one of a joint fit",
                example: "pd-neut-xray-cwl_pbso4-d1a-lab",
                experiment: 1
            }
        ];
    }
    function test_values_go_with_their_points(data) {
        const copy = TestFiles.copyFolder(Qt.resolvedUrl(`../../../tests/fixtures/projects/${data.example}/project`));
        verify(copy !== "");
        open(TestFiles.url(copy));
        project.currentExperimentIndex = data.experiment;
        tryCompare(project, "currentExperimentIndex", data.experiment);
        fitted();
        tryVerify(() => values() !== "");
        const shown = values();
        says("Success", shown);
        const regions = project.currentExperiment.excludedRegions;
        const before = regions.rowCount();
        function takenBack() {
            while (regions.rowCount() > before)
                project.undo();
            says("Success", shown);
        }

        exclude(60, 70);
        says("Outdated", "");
        verify(project.fit.results.rowCount() > 0, "the record stays");
        takenBack();

        // Changed and removed, not only added.
        exclude(60, 70);
        fitted();
        tryVerify(() => values() !== "");
        const fewer = values();
        says("Success", fewer);
        regions.setEnd(before, 75);
        says("Outdated", "");
        project.undo();
        says("Success", fewer);
        regions.remove(before);
        says("Outdated", "");
        project.undo();
        says("Success", fewer);
        project.undo();
        takenBack();

        if (data.experiment === 0) {
            // With no point left there is no pattern: the app takes that change back itself, and the result is current.
            // A new region starts at the last point, so it is first moved beyond the data, where it excludes nothing.
            exclude(170, 1000);
            says("Success", shown);
            regions.setStart(before, -1000);
            tryVerify(() => Session.lastError.includes("no point remains to calculate"), 30000, "the app says why it took the change back");
            says("Success", shown);
            takenBack();

            // With fewer points than values to vary the fit is refused, and still outdated. The data begin at 10
            // degrees, and four points stay.
            const first = regions.rowCount();
            exclude(10.2, 1000);
            says("Outdated", "");
            const refusals = refused.count;
            project.fit.start();
            tryVerify(() => !project.fit.running, 60000);
            compare(refused.count, refusals + 1, "the fit is refused");
            says("Outdated", "");
            compare(regions.rowCount(), first + 1, "the excluded region stays");
            // The points are back, but the last fit gave no result (ADR-0152).
            while (regions.rowCount() > before)
                project.undo();
            says("Failed", "");
        }

        // Saved and opened again: known by the number of points the record holds.
        const panel = findChild(window, "tutorialPanel");
        exclude(60, 70);
        says("Outdated", "");
        tryVerify(() => Session.save(), 30000);
        settled();
        says("Outdated", "");
        Session.closeProject();
        open(TestFiles.url(copy));
        says("Outdated", "");
        // Lesson 3.4 opens the saved result: its Next and its check know the result is outdated too.
        panel.begin({
            id: "test-saved-result",
            title: "Open a saved result",
            completion: [],
            steps: [
                {
                    title: "Open the saved fit result",
                    text: "Click Success.",
                    page: "analysis",
                    target: "statusBar.fit.outcome",
                    check: "results-open"
                },
                {
                    title: "Read reduced χ²",
                    text: "Read it.",
                    page: "analysis",
                    target: "statusBar.fit.outcome"
                }
            ]
        }, false);
        tryVerify(() => panel.opened && !panel.settling);
        panel.closeResults();
        tryVerify(() => !AppState.fitResultsOpen);
        panel.next();
        verify(!AppState.fitResultsOpen, "Next opens no outdated result");
        compare(panel.step, 0);
        find(window.contentItem, "statusBar.fit.outcome").clicked();
        tryVerify(() => AppState.fitResultsOpen);
        verify(!panel.holds("results-open"), "an outdated result is not the lesson's");
        panel.closeResults();
        tryVerify(() => !AppState.fitResultsOpen);
        panel.stop();

        fitted();
        tryVerify(() => values() !== "");
        says("Success", values());
        tryVerify(() => Session.save(), 30000);
        settled();
        Session.closeProject();
        open(TestFiles.url(copy));
        tryVerify(() => values() !== "");
        says("Success", values());
    }

    function example(name) {
        const copy = TestFiles.copyFolder(Qt.resolvedUrl(`../../../tests/fixtures/projects/${name}/project`));
        verify(copy !== "");
        open(TestFiles.url(copy));
        return copy;
    }
    function reopened(copy) {
        tryVerify(() => Session.save(), 30000);
        settled();
        Session.closeProject();
        open(TestFiles.url(copy));
    }

    // A save over other points keeps the fit's files as the fit wrote them, as it keeps the record.
    function test_save_keeps_the_fits_files() {
        const copy = example("pd-neut-cwl_lbco-hrpt");
        fitted();
        tryVerify(() => values() !== "");
        tryVerify(() => Session.save(), 30000);
        settled();
        const files = () => ["results.csv", "results_experiments.csv"].map(name => TestFiles.readText(`${copy}/analysis/${name}`));
        const written = files();
        verify(written.every(text => text.includes("\n")), "the fit's files are there");
        exclude(60, 70);
        says("Outdated", "");
        tryVerify(() => Session.save(), 30000);
        settled();
        compare(files(), written);
        says("Outdated", "");
    }

    // The result depends on the fixed values and the model too: another wavelength gives another pattern. What changes no
    // pattern leaves it.
    function test_fixed_values_and_the_model_count() {
        const copy = example("pd-neut-cwl_lbco-hrpt");
        fitted();
        tryVerify(() => values() !== "");
        const shown = values();
        const wavelength = () => project.parameterNamed("hrpt.instrument.setup_wavelength");
        const sites = () => project.currentStructure.atomSites;
        function outdates(what, name, change) {
            says("Success", shown);
            compare(project.fit.changedSinceFit.length, 0, what);
            change();
            says("Outdated", "");
            verify(project.fit.changedSinceFit.some(text => text.includes(name)), `${what}: ${project.fit.changedSinceFit}`);
            project.undo();
            says("Success", shown);
        }
        function keeps(what, change) {
            change();
            settled();
            wait(50);
            compare(project.fit.changedSinceFit.length, 0, `${what}: ${project.fit.changedSinceFit}`);
            says("Success", shown);
        }
        outdates("a fixed wavelength", "avelength", () => wavelength().value = 1.495);
        outdates("a fixed occupancy", "O occ", () => project.parameterNamed("lbco.atom_site.O.occupancy").value = 0.98);
        outdates("another atom", "the model", () => compare(sites().append(), ""));
        outdates("an atom less", "the model", () => compare(sites().remove(1), ""));
        outdates("the space group", "the model", () => project.currentStructure.spaceGroup.nameHM = "P m -3");
        outdates("the peak function", "a part the fit used", () => project.currentExperiment.peakType = "cwl_pseudo_voigt");
        // Two changes and one of them taken back.
        wavelength().value = 1.495;
        project.parameterNamed("lbco.atom_site.O.occupancy").value = 0.98;
        project.undo();
        says("Outdated", "");
        project.undo();
        says("Success", shown);

        keeps("a Free box", () => wavelength().free = true);
        keeps("a Free box", () => wavelength().free = false);
        keeps("the project's title", () => project.title = "Another title");
        keeps("the structure's name", () => project.currentStructure.name = "renamed");
        keeps("the experiment's name", () => project.currentExperiment.name = "renamed_too");
        keeps("the other pages", () => {
            for (const page of [AppState.Page.Structure, AppState.Page.Experiment, AppState.Page.Analysis])
                AppState.open(page);
        });

        // The Text tab, which reads the project anew.
        const text = () => project.currentExperiment.text;
        keeps("a note in the text", () => compare(project.applyText(text().file, `# a note\n${text().text}`), ""));
        verify(text().text.includes("_instrument.setup_wavelength 1.494\n"));
        compare(project.applyText(text().file, text().text.replace("_instrument.setup_wavelength 1.494\n", "_instrument.setup_wavelength 1.495\n")), "");
        says("Outdated", "");
        project.undo();
        says("Success", shown);

        // A save leaves the fit's record and tables as they are; the file does not say which fixed values the fit had.
        tryVerify(() => Session.save(), 30000);
        settled();
        says("Success", shown);
        const files = () => ["results.csv", "results_experiments.csv", "analysis.edi"].map(name => TestFiles.readText(`${copy}/analysis/${name}`));
        const written = files();
        verify(written.every(text => text.includes("\n")), "the fit's files are there");
        project.parameterNamed("renamed_too.instrument.setup_wavelength").value = 1.495;
        says("Outdated", "");
        tryVerify(() => Session.save(), 30000);
        settled();
        says("Outdated", "");
        compare(files(), written);
        Session.closeProject();
        open(TestFiles.url(copy));
        tryVerify(() => values() !== "");
        says("Success", shown);
        // From here on changes are counted again only after a new fit.
        fitted();
        tryVerify(() => values() !== "");
        says("Success", values());
        project.parameterNamed("renamed_too.instrument.setup_wavelength").value = 1.496;
        says("Outdated", "");
    }

    // The Text tab reads the project anew: which points the fit used comes with it, as in the table.
    function test_text_edit_keeps_the_fits_points() {
        example("pd-neut-cwl_lbco-hrpt");
        exclude(60, 70);
        fitted();
        tryVerify(() => values() !== "");
        const shown = values();
        const text = () => project.currentExperiment.text;
        const row = /^3 60 70$/m;
        verify(row.test(text().text), text().text.slice(0, 1500));
        // Another line of the text changes no point.
        compare(project.applyText(text().file, `# a note\n${text().text}`), "");
        says("Success", shown);
        // As many points, but others.
        compare(project.applyText(text().file, text().text.replace(row, "3 61 71")), "");
        says("Outdated", "");
        project.undo();
        says("Success", shown);
        // Moved in the table, then a text edit of something else.
        const regions = project.currentExperiment.excludedRegions;
        regions.setEnd(2, 71);
        regions.setStart(2, 61);
        says("Outdated", "");
        compare(project.applyText(text().file, `# another note\n${text().text}`), "");
        says("Outdated", "");
    }

    // A fit of a project opened with a saved result is of its own points, not of the saved one's.
    function test_new_fit_after_opening_has_its_own_points() {
        const copy = example("pd-neut-cwl_lbco-hrpt");
        fitted();
        tryVerify(() => values() !== "");
        reopened(copy);
        tryVerify(() => values() !== "");
        const saved = values();
        exclude(60, 70);
        says("Outdated", "");
        fitted();
        tryVerify(() => values() !== "");
        says("Success", values());
        // As many points, but others.
        const regions = project.currentExperiment.excludedRegions;
        regions.setEnd(2, 71);
        regions.setStart(2, 61);
        says("Outdated", "");
        project.undo();
        project.undo();
        says("Success", values());
        verify(values() !== saved);
    }

    // In a scan the result shown is judged: the scan's by its template, a dataset's own fit by its own values and points.
    function test_a_datasets_own_fit_after_an_outdated_scan_data() {
        return [
            {
                tag: "the start's",
                dataset: 0,
                other: 1
            },
            {
                tag: "another",
                dataset: 1,
                other: 2
            }
        ];
    }
    function test_a_datasets_own_fit_after_an_outdated_scan(data) {
        const copy = TestFiles.copyFolder(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_cosio-d20_scan-213f/project"));
        const analysis = TestFiles.readText(copy + "/analysis/analysis.edi");
        verify(TestFiles.writeText(copy + "/analysis/analysis.edi", analysis.replace("file_pattern *.dat", "file_pattern 01_21?_*.dat")));
        open(TestFiles.url(copy));
        const outcome = word => {
            settled();
            tryVerify(() => project.readyForEdit(), 30000);
            tryVerify(() => find(window.contentItem, "statusBar.fit.outcome")?.valueText === word, 10000, word);
        };
        fitted();
        tryCompare(project.fit, "scanProcessed", 4);
        outcome("Success");
        verify(!project.fit.outOfDate);

        project.currentExperimentIndex = data.dataset;
        outcome("Success");
        exclude(60, 70);
        outcome("Outdated");
        verify(project.fit.outOfDate);

        project.analysis.fittingMode = "single";
        tryVerify(() => project.readyForEdit() && project.fit.available, 10000);
        fitted();
        outcome("Success");
        verify(project.fit.outOfDate, "the scan's own results still are");
        verify(project.evolution.outOfDate);
        const moved = () => {
            project.currentExperiment.excludedRegions.setEnd(1, 71);
            outcome("Outdated");
            project.undo();
            outcome("Success");
        };
        moved();

        project.undo();
        outcome("Outdated");
        project.redo();
        outcome("Success");

        const cell = project.parameterNamed("cosio.cell.length_a");
        cell.value = cell.value * 1.001;
        outcome("Outdated");
        project.undo();
        outcome("Success");
        moved();
    }

    // The file names the reflections a single crystal's fit had, so an opened fit is judged as in the open project. A
    // file of an older version does not name them, and its fit is not judged.
    function test_single_crystal_is_judged_after_opening_data() {
        return [{tag: "names its reflections", older: false}, {tag: "older version", older: true}];
    }
    function test_single_crystal_is_judged_after_opening(data) {
        const copy = example("sc-neut-cwl_tb2ti2o7-heidi");
        fitted();
        tryVerify(() => values() !== "" || project.fit.results.rowCount() > 0);
        const outcome = (status, why) => {
            settled();
            tryVerify(() => find(window.contentItem, "statusBar.fit.outcome")?.valueText === status, 5000, status + " " + why);
            compare(project.fit.outdated, status === "Outdated", why);
        };
        const excluded = () => {
            const regions = project.currentExperiment.excludedRegions;
            regions.append();
            regions.setEnd(regions.rowCount() - 1, 0.5);
        };
        outcome("Success", "after the fit");
        excluded();
        outcome("Outdated", "with reflections excluded");
        project.undo();
        project.undo();
        outcome("Success", "with every reflection back");

        tryVerify(() => Session.save(), 30000);
        settled();
        Session.closeProject();
        const file = `${copy}/analysis/analysis.edi`, text = TestFiles.readText(file);
        const digests = text.match(/\b[0-9a-f]{16}\b/g) ?? [];
        compare(digests.length, 1, "The file names the reflections of its one experiment");
        if (data.older)
            verify(TestFiles.writeText(file, text.replace(digests[0], ".")));
        open(TestFiles.url(copy));
        outcome("Success", "after opening");
        excluded();
        outcome("Outdated", "changed after opening");
        project.undo();
        project.undo();
        outcome("Success", "taken back after opening");
        excluded();
        outcome("Outdated", "changed again after opening");
        reopened(copy);
        outcome(data.older ? "Success" : "Outdated", "opened with reflections excluded");
    }

    // Other measured data end the fit: no numbers, and nothing to call outdated.
    function test_new_data_end_the_fit() {
        example("pd-neut-cwl_lbco-hrpt");
        fitted();
        tryVerify(() => values() !== "");
        replacing.clear();
        verify(!project.loadDataInto(project.currentExperiment, Qt.resolvedUrl("../plain_data/cwl/three_columns/pattern.xye")), "asked first");
        compare(replacing.count, 1);
        project.answerOneWay(replacing.signalArguments[0][0], true);
        tryVerify(() => project.dataLoadQuestion.active, 20000);
        verify(project.applyDataLoadDefaults(), project.lastError);
        tryVerify(() => values() === "", 20000);
        settled();
        compare(values(), "");
        verify(find(window.contentItem, "statusBar.fit.outcome")?.valueText !== "Outdated");
        verify(!project.fit.outdated);
    }
}
