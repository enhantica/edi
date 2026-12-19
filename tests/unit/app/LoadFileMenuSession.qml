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
        MeasuredLoad.run(this, app, project, () => project.loadDataInto(project.currentExperiment,
                         input().paths["second.xye"]));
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

    function check_filters_data() {
        return ["powder", "single crystal", "instrument"].map(tag => ({tag}));
    }

    function check_filters(data) {
        prepare(data.tag);
        const route = data.tag === "instrument" ? "instrument-cell" : "table-load";
        // Before: each family opened its own filtered picker, with a union in the series picker.
        // After: the one picker starts on the union and lists every supported family beneath it.
        const chooser = visibleChooser(sourceRows(openMenu(route), data.tag)[0]);
        const families = input().families[data.tag].filter(row =>
            row[0] !== "nexus" || FileFamilies.measured("powder").some(family =>
                family.key === "nexus" && family.available));
        const filters = Array.from(chooser.nameFilters);
        const aggregate = /^All supported files \((.*)\)$/.exec(filters[0]);
        verify(aggregate !== null, "The first file type is All supported files");
        const globs = [...new Set(families.flatMap(row => row[2].split(" ").map(suffix => "*" + suffix)))];
        compare([...new Set(aggregate[1].split(" "))].sort(), globs.sort(),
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
