// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "RenderedTable.js" as Render

OnlineLoadSession {
    readonly property var experimentPage: ({page: AppState.Page.Experiment, group: "experiments"})

    function cleanup() {
        if (renderedLoadMenu?.visible)
            renderedLoadMenu.close();
        for (const name of ["datasets.choice", "datasets.replaceScan"])
            for (const question of Probe.objectsNamed(app, name))
                if (question.visible)
                    question.reject();
        for (const folder of [false, true])
            for (const chooser of SettingsProof.projectFileDialogs(app, folder))
                chooser.reject();
        cleanupOnlineControls();
    }

    function input() {
        const fixture = SettingsProof.fileObservation(mailbox, "load-files.json");
        verify(fixture.exists, "The file chooser inputs and independent references are available");
        return JSON.parse(fixture.text);
    }

    function prepare(kind, radiation, tof = false) {
        resetProject();
        const project = Session.project;
        if (tof) {
            verify(project.setExperimentType(0, "beamMode", "time-of-flight"),
                   "The GSAS RALF input is measured on a time-of-flight instrument");
            const instrument = project.currentExperiment.instrument;
            instrument.parameterNamed("setup_twotheta_bank").value = 76.25;
            instrument.parameterNamed("calib_d_to_tof_linear").value = 4321.125;
        } else if (kind === "single crystal") {
            verify(project.setExperimentType(0, "sampleForm", kind),
                   "The empty experiment can be configured for reflections");
        } else {
            const wavelength = project.currentExperiment.instrument.parameterNamed("setup_wavelength");
            verify(wavelength !== null, "A constant-wavelength experiment has a wavelength to configure");
            wavelength.value = 1.54;
        }
        if (radiation) {
            verify(project.setExperimentType(0, "radiationProbe", radiation),
                   "The empty experiment uses the instrument source's radiation probe");
            verify(project.setNewExperimentType("radiationProbe", radiation),
                   "Create experiment uses the instrument source's radiation probe");
        }
        project.askDataLoadOptions = true;
        openPage(experimentPage);
        if (loadGroupsOnly) {
            app.activeGroup.pageShown = true;
            app.activeGroup.width = 920;
            settle();
        }
        return project;
    }

    function openMenu(route) {
        let instrument = false;
        if (route === "create-data" || route === "create-instrument") {
            instrument = route === "create-instrument";
            click(pageControl("experiments.create"));
            const dialog = findChild(app, "experiments.createDialog");
            verify(dialog !== null, "Create experiment opens its real type dialog");
            tryCompare(dialog, "opened", true, 3000, "The Create experiment dialog is ready for input");
            const name = "experiments.createDialog." + (instrument ? "loadResolution" : "loadData");
            const control = findChild(dialog, name);
            verify(control !== null, "The creation dialog offers the requested file entry point");
            click(control);
        } else if (route === "instrument-cell") {
            instrument = true;
            const experiment = Session.project.currentExperiment;
            const name = experiment.instrumentFile ? "experiments.instrument.0" : "experiments.loadInstrument.0";
            const control = findChild(pageItem(), name);
            verify(control && control.visible && control.enabled,
                   "The Experiment row exposes the live instrument control for the selected powder row");
            click(control);
        } else if (route === "datasets-add") {
            const datasets = pageControl("group.datasets");
            if (datasets.collapsed)
                click(datasets.titleArea);
            click(pageControl("datasets.load"));
        } else {
            const name = route === "table-replace" ? "experiments.datasets.0" : "experiments.loadData.0";
            const cell = pageControl(name);
            if (route === "table-replace") {
                click(cell);
            } else {
                const load = Render.descendants(cell).find(item =>
                    item !== cell && item.text === "Load" && typeof item.clicked === "function");
                verify(load && load.enabled, "The empty experiment cell provides its Load button");
                click(load);
            }
        }
        const name = instrument ? "experiments.instrumentMenu" : "experiments.load.dataMenu";
        const menu = findChild(pageItem(), name);
        verify(menu !== null, "The Experiment page owns the resulting file menu");
        tryCompare(menu, "opened", true, 3000, "The real entry point opens its file menu");
        renderedLoadMenu = menu;
        return menu;
    }

    function itemList(menu) {
        return Array.from({length: menu.count}, (_, index) => menu.itemAt(index))
            .filter(item => item && item.visible && typeof item.triggered === "function");
    }

    // Before: format actions with extension hints. After: source actions with no hints.
    function sourceRows(menu, kind) {
        const rows = itemList(menu);
        const expected = kind === "instrument"
            ? ["From a file on this computer…", "Save instrument file as…"]
            : ["From files on this computer…", "From a folder on this computer…",
               "From EasyDiffraction database…", "From web address…"];
        compare(rows.map(row => row.text), expected, "The menu lists exactly the approved source actions");
        verify(rows.every(row => (row.hint ?? "") === ""), "The source actions carry no secondary hints");
        verify(rows[0].enabled, "The local-file action opens the chooser");
        return rows;
    }

    function familyFilter(row) {
        return row[1] + " (" + row[2].split(" ").map(suffix => "*" + suffix).join(" ") + ")";
    }

    function visibleChooser(action) {
        click(action);
        let dialogs = [];
        tryVerify(() => {
            dialogs = Array.from(SettingsProof.projectFileDialogs(app, false));
            return dialogs.length === 1;
        }, 3000, "The local-file source opens one real desktop file dialog");
        return dialogs[0];
    }

    // Before: reopen through a family menu action or its All files alternate.
    // After: select a family in the same chooser or leave its aggregate filter selected.
    function choose(chooser, filename, family, finish) {
        const index = family ? Array.from(chooser.nameFilters).indexOf(familyFilter(family)) : 0;
        verify(index >= 0, "The shared chooser contains the requested family filter");
        chooser.selectedNameFilter.index = index;
        compare(chooser.selectedNameFilter.index, index, "The requested chooser filter is active");
        finish(() => verify(SettingsProof.chooseProjectLocation(chooser, input().paths[filename], false),
                            "The real chooser delivers the selected file URL"));
    }

    function measured(project, expected) {
        const observed = Probe.rows(project.currentExperiment.pattern)
            .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
        compare(observed.length, expected.length, "The loaded pattern contains every reference observation");
        for (let row = 0; row < expected.length; ++row)
            for (let column = 0; column < expected[row].length; ++column)
                fuzzyCompare(observed[row][column], expected[row][column], 1e-8,
                             "The loaded observation matches the independent axis, count or uncertainty");
    }

    function check_families_data() {
        return ["table-load", "table-replace", "datasets-add", "instrument-cell",
                "create-data", "create-instrument", "reflections"].map(tag => ({tag}));
    }

    function check_prepare_datasets() {
        app.height = 1500;
        const project = prepare("powder");
        MeasuredLoad.run(this, app, project, () => project.loadDataInto(project.currentExperiment,
                         input().paths["values.xye"]));
        project.setDataJoin(project.currentExperiment);
        MeasuredLoad.run(this, app, project, () => project.loadDatasets(project.currentExperiment,
                         [input().paths["second.xye"]], false, true));
        tryCompare(project.datasets, "count", 2, 5000,
                   "The grouped experiment has two datasets and exposes its Add route");
    }

    function check_families(data) {
        const kind = data.tag.includes("instrument") ? "instrument" :
                     data.tag === "reflections" ? "single crystal" : "powder";
        if (data.tag !== "datasets-add") {
            const project = prepare(kind);
            if (data.tag === "table-replace")
                MeasuredLoad.run(this, app, project, () => project.loadDataInto(project.currentExperiment,
                                 input().paths["values.xye"]));
        }
        sourceRows(openMenu(data.tag), kind);
        verify(SettingsProof.key(renderedLoadMenu.contentItem, Qt.Key_Escape),
               "Escape is sent to the window that owns the open menu");
        tryCompare(renderedLoadMenu, "opened", false, 3000, "Escape dismisses the shared file menu");
    }

    function chooseMany(chooser, selection) {
        chooser.currentFolder = selection.folder;
        tryVerify(() => {
            const folder = findChild(app, "fileDialogListView");
            return folder && selection.files.every(file => folder.model.indexOf(file) >= 0);
        }, 5000, "The chooser has finished listing both authored measurements");
        chooser.currentFiles = selection.files.map(file => Qt.resolvedUrl(file));
        compare(Array.from(chooser.currentFiles, String).sort(), selection.files.slice().sort(),
                "The chooser has both authored measurements selected");
        let open;
        tryVerify(() => {
            open = Probe.objectsWithProperty(app, "text").find(item =>
                item.visible && item.enabled && item.text === "Open" && typeof item.clicked === "function");
            return open !== undefined;
        }, 3000, "The platform chooser enables the actual Open action for both files");
        click(open);
    }

    function check_add_intent_data() {
        return ["file-one", "file-many", "folder-one", "folder-many"].map(tag => ({tag}));
    }

    function check_add_intent(data) {
        check_prepare_datasets();
        const project = Session.project;
        const folder = data.tag.startsWith("folder");
        const count = data.tag.endsWith("many") ? 2 : 1;
        const selection = input().selections[count];
        verify(project.createExperiment(), "An unrelated empty experiment supplies the competing menu");
        const other = project.currentExperiment;
        const otherGroup = project.currentExperimentGroup;
        project.currentExperimentGroup = 0;
        const target = project.currentExperiment;
        verify(target !== other, "The original Add and competing Replace belong to different experiments");
        const originalGroups = project.experimentGroups.count;
        const originalFiles = Probe.rows(project.datasets).map(row => row.file);
        const rows = sourceRows(openMenu("datasets-add"), "powder");
        click(rows[folder ? 1 : 0]);
        let chooser;
        tryVerify(() => {
            chooser = SettingsProof.projectFileDialogs(app, folder)[0];
            return chooser !== undefined;
        }, 4000, "Add opens the native source picker");
        // Previously a dismissed replacement menu cleared Add on the pending request.
        // The original answer must publish additional datasets on its own experiment.
        MeasuredLoad.run(this, app, project, () => {
            SettingsProof.withBackgroundWorkHeld(() => {
                if (!folder && count > 1)
                    chooseMany(chooser, selection);
                else
                    verify(SettingsProof.chooseProjectLocation(chooser, folder ? selection.folder : selection.files[0], folder),
                           "The native picker submits the authored files or folder");
                tryCompare(chooser, "visible", false, 3000, "The original native chooser has handed off its selection");
                closeCompetingLoadMenu(other);
            });
            if (count > 1) {
                let question;
                tryVerify(() => {
                    question = Probe.objectsNamed(app, "datasets.choice").find(popup => popup.opened);
                    return question !== undefined;
                }, 6000, "The completed selection opens the shared datasets question");
                const add = findChild(question.contentItem, "datasets.separate");
                compare(add.text, "One dataset of this experiment per file",
                        "The pending Add keeps its dataset organization after a replacement menu was dismissed");
                click(question.standardButton(Dialog.Ok));
            }
        });
        compare(project.experimentGroups.count, originalGroups, "Add keeps the original experiment group count");
        project.currentExperimentGroup = otherGroup;
        verify(project.currentExperiment.calculationOnly, "The unrelated experiment received no data");
        project.currentExperimentGroup = 0;
        const names = Probe.rows(project.datasets).map(row => row.file);
        compare(names.length, originalFiles.length + count, "The requested files add their own dataset rows");
        verify(originalFiles.every(file => names.includes(file)), "Add retains every previously loaded dataset");
        verify(selection.files.every(file => names.includes(file.split("/").pop())), "The initiating experiment holds every new dataset");
    }

    function check_separate_files_data() {
        return ["ordinary", "replace-scan"].map(tag => ({tag}));
    }

    function check_separate_files(data) {
        const project = prepare("powder");
        const selection = input().selections[2];
        if (data.tag === "replace-scan") {
            MeasuredLoad.run(this, app, project, () => {
                verify(project.loadDatasets(project.currentExperiment,
                       [input().paths["values.xye"], input().paths["second.xye"]], true, false),
                       "Two original patterns establish a real scan");
            });
            verify(project.scan, "The replacement witness really starts from a scan");
        }
        const menu = openMenu(data.tag === "replace-scan" ? "table-replace" : "table-load");
        click(sourceRows(menu, "powder")[0]);
        if (data.tag === "replace-scan") {
            let confirmation;
            tryVerify(() => {
                confirmation = Probe.objectsNamed(app, "datasets.replaceScan").find(popup => popup.opened);
                return confirmation !== undefined;
            }, 4000, "Replacing a scan asks for consent");
            click(confirmation.standardButton(Dialog.Ok));
        }
        let chooser;
        tryVerify(() => {
            chooser = SettingsProof.projectFileDialogs(app, false)[0];
            return chooser !== undefined;
        }, 4000, "The local files source opens its chooser");
        chooseMany(chooser, selection);
        let question;
        tryVerify(() => {
            question = Probe.objectsNamed(app, "datasets.choice").find(popup => popup.opened);
            return question !== undefined;
        }, 6000, "The picker sends its files to the shared organization dialog");
        const separate = findChild(question.contentItem, "datasets.separate");
        compare(separate.text, "One experiment per file", "The picker offers separate experiments");
        click(separate);
        MeasuredLoad.run(this, app, project, () => click(question.standardButton(Dialog.Ok)));
        // A separate batch, including a replacement for a scan, formerly switched to Joint.
        verify(!project.scan, "The loaded batch is an ordinary group of separate experiments");
        compare(project.analysis.fittingMode, "single", "Loading separate files starts Analysis in Single");
        const modes = Probe.rows(project.analysis.fittingModeOptions);
        verify(modes.some(mode => mode.enabled && mode.token === "single"),
               "Single is a valid mode for the separate experiments");
    }

    function check_filters_data() {
        return ["powder", "single crystal", "instrument"].map(tag => ({tag}));
    }

    function check_filters(data) {
        prepare(data.tag);
        const route = data.tag === "instrument" ? "instrument-cell" : "table-load";
        // Before: each family opened its own filtered picker, with a union in the series picker.
        // After: the one picker starts on the union and lists every supported family beneath it.
        const chooser = visibleChooser(sourceRows(openMenu(route), data.tag)[0]);
        // The native reader matrix also exercises NeXus unconditionally in this build.
        const families = input().families[data.tag];
        const filters = Array.from(chooser.nameFilters);
        const aggregate = /^All supported files \((.*)\)$/.exec(filters[0]);
        verify(aggregate !== null, "The first file type is All supported files");
        const globs = new Set();
        for (const row of families)
            for (const suffix of row[2].split(" "))
                globs.add("*" + suffix);
        compare([...new Set(aggregate[1].split(" "))].sort(), [...globs].sort(),
                "The first filter includes every supported suffix in this picker");
        compare(filters.slice(1).filter(filter => filter !== "All files (*)"), families.map(familyFilter),
                "The type list keeps the approved family names and extensions, including one GSAS entry");
        compare(chooser.selectedNameFilter.index, 0, "The chooser opens on All supported files");
        chooser.selectedNameFilter.index = 1;
        chooser.reject();
        const reopened = visibleChooser(sourceRows(openMenu(route), data.tag)[0]);
        compare(reopened.selectedNameFilter.index, 0, "Reopening restores the All supported files filter");
        reopened.reject();
    }

    function check_dispatch_data() {
        return [
            {tag: "text", family: "text", file: "values.xye", rows: "text"},
            {tag: "gsas", family: "gsas", file: "values.gsa", rows: "gsas"},
            {tag: "raw", family: "raw", file: "bank.raw", rows: "gsas"},
            {tag: "nexus", family: "nexus", file: "values.hdf", rows: "nexus"},
            {tag: "gsas-under-text", family: "text", file: "bank.txt", rows: "gsas"},
            {tag: "nexus-under-text", family: "text", file: "renamed.dat", refusal: true},
            {tag: "instprm", family: "gsas", file: "beam.instprm", instrument: true},
            {tag: "irf", family: "fullprof-irf", file: "beam.irf", instrument: true, radiation: "xray"},
            {tag: "prm", family: "gsas", file: "beam.prm", instrument: true},
            {tag: "maud", family: "maud", file: "beam.par", instrument: true, radiation: "xray"},
            {tag: "cif", family: "cif", file: "beam.cif", instrument: true, radiation: "xray"},
            {tag: "maud-under-cif", family: "cif", file: "maud.cif", instrument: true, radiation: "xray"},
            {tag: "reflections", family: "reflections", file: "values.hkl", reflections: true},
            {tag: "foreign-instrument-suffix", family: "gsas", file: "beam.foreign",
             instrument: true, refusal: true}
        ];
    }

    function check_dispatch(data) {
        for (const allFiles of [false, true]) {
            const kind = data.instrument ? "instrument" : data.reflections ? "single crystal" : "powder";
            const project = prepare(kind, data.radiation, data.rows === "gsas");
            if (data.reflections) {
                const wavelength = project.currentExperiment.instrument.parameterNamed("setup_wavelength");
                verify(wavelength !== null, "The reflection experiment accepts its known wavelength");
                wavelength.value = 0.793;
            }
            const menu = openMenu(data.instrument ? "create-instrument" : "table-load");
            const chooser = visibleChooser(sourceRows(menu, kind)[0]);
            const family = allFiles ? null : input().families[kind].find(row => row[0] === data.family);
            if (data.refusal) {
                checkRefusal(chooser, data, family, project);
            } else if (data.instrument) {
                choose(chooser, data.file, family, accept => accept());
                tryCompare(project.currentExperiment, "instrumentFile", data.file, 5000,
                           "The selected instrument file is applied to the experiment");
                for (const [name, value] of Object.entries(input().instrument[data.tag])) {
                    const parameter = project.currentExperiment.instrument.parameterNamed(name);
                    verify(parameter !== null, "The project exposes the imported instrument parameter " + name);
                    fuzzyCompare(parameter.value, value, 1e-9,
                                 "The instrument value agrees with the independent reference");
                }
            } else {
                choose(chooser, data.file, family, accept => MeasuredLoad.run(this, app, project, accept));
                verify(!project.currentExperiment.calculationOnly,
                       "The experiment has loaded the observations through its chooser");
                if (data.reflections) {
                    const rows = Probe.rows(project.currentExperiment.singleCrystalReflections)
                        .map(row => [row.h, row.k, row.l, row.intensityMeas, row.intensityMeasSu]);
                    compare(rows, input().reflections, "The reflection indices and intensities match the input bytes");
                } else {
                    measured(project, input().rows[data.rows]);
                }
            }
        }
    }

    function checkRefusal(chooser, data, family, project) {
        const experiment = project.currentExperiment;
        const oldInstrument = experiment.instrumentFile;
        const count = Probe.rows(Session.loadWarnings).length;
        const outcomes = [];
        const record = (id, loaded) => outcomes.push(loaded);
        project.dataLoadSettled.connect(record);
        try {
            choose(chooser, data.file, family, accept => accept());
            tryVerify(() => project.lastError !== "" || outcomes.includes(false)
                      || Probe.rows(Session.loadWarnings).length > count, 5000,
                      "The ordinary reader reaches an explicit refusal for this file");
        } finally {
            project.dataLoadSettled.disconnect(record);
        }
        compare(project.currentExperiment.instrumentFile, oldInstrument,
                "A refused file does not replace the experiment's instrument");
        verify(project.currentExperiment.calculationOnly,
               "A refused file publishes no measurements into the empty experiment");
    }
}
