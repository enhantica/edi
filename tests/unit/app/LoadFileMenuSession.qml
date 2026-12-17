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

    function familyRows(menu, kind) {
        verify(typeof menu.namePrefix === "string" && menu.namePrefix.length > 0,
               "The menu exposes the shared component's family object-name prefix");
        const rows = itemList(menu);
        const families = input().families[kind];
        const expected = families.map(row => row[1] + "…");
        if (kind === "instrument")
            expected.push("Save instrument file as…");
        else
            expected.push("Several files as a series…", "Folder as a series…",
                          "From online database…", "From web address…");
        compare(rows.map(row => row.text), expected,
                "The family lines are ordered before the existing auxiliary choices");
        for (let index = 0; index < families.length; ++index) {
            const [key, name, suffixes] = families[index];
            const action = rows[index];
            compare(action.objectName, menu.namePrefix + "." + key,
                    "The rendered family has a stable object name based on its key");
            compare(action.hint, suffixes, "The right-hand hint names every readable extension for " + name);
            verify(action.hintRight && action.rightPadding === action.leftPadding,
                   "Family hints align at the right like the Load project menu");
            compare(action.fontIcon, "ed:data-source", "Family rows use the Load project import icon");
            verify(action.toolTip.length > 0, "The family row gives an explanation or a disabled reason");
            if (key !== "nexus")
                verify(action.enabled, "The supported family can open its chooser: " + name);
        }
        return rows.slice(0, families.length);
    }

    function visibleChooser(action) {
        click(action);
        let dialogs = [];
        tryVerify(() => {
            dialogs = Array.from(SettingsProof.projectFileDialogs(app, false));
            return dialogs.length === 1;
        }, 3000, "The chosen family opens one real desktop file dialog");
        return dialogs[0];
    }

    function choose(chooser, filename, allFiles, finish) {
        if (allFiles)
            chooser.selectedNameFilter.index = 1;
        compare(chooser.selectedNameFilter.index, allFiles ? 1 : 0,
                "The real chooser has the intended active family or All files filter");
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
        familyRows(openMenu(data.tag), kind);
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
        const families = input().families[data.tag];
        for (let index = 0; index < families.length; ++index) {
            const rows = familyRows(openMenu(route), data.tag);
            const [key, name, suffixes] = families[index];
            if (key === "nexus" && !rows[index].enabled) {
                verify(/HDF5|NeXus|build/i.test(rows[index].toolTip),
                       "An unavailable HDF5 family remains visible with a capability reason");
                renderedLoadMenu.close();
                continue;
            }
            const chooser = visibleChooser(rows[index]);
            const patterns = suffixes.split(" ").map(suffix => "*" + suffix).join(" ");
            compare(Array.from(chooser.nameFilters), [name + " (" + patterns + ")", "All files (*)"],
                    "The real dialog shows exactly the chosen family's suffixes and a separate All files");
            compare(chooser.selectedNameFilter.index, 0,
                    "Opening a family selects its filter before the user selects All files");
            if (data.tag === "instrument") {
                chooser.selectedNameFilter.index = 1;
                compare(chooser.selectedNameFilter.index, 1, "The chooser remembers the All files selection");
                chooser.reject();
                const reopened = visibleChooser(familyRows(openMenu(route), data.tag)[index]);
                compare(reopened.selectedNameFilter.index, 0,
                        "Reopening the same instrument family restores its filter after All files");
                reopened.reject();
                continue;
            }
            chooser.reject();
        }
        if (data.tag === "powder") {
            const menu = openMenu(route);
            const available = familyRows(menu, data.tag).map((row, index) => row.enabled ? families[index] : null)
                .filter(row => row !== null);
            const series = itemList(menu).find(row => row.text === "Several files as a series…");
            verify(series !== undefined, "The same measured menu exposes the series chooser");
            const chooser = visibleChooser(series);
            const globs = suffixes => suffixes.split(" ").map(suffix => "*" + suffix).join(" ");
            const filters = Array.from(chooser.nameFilters);
            compare(filters[0].match(/\([^()]+\)$/)?.[0],
                    "(" + available.map(row => globs(row[2])).join(" ") + ")",
                    "The first series filter is the union of the available measured families");
            compare(filters.slice(1), available.map(row => row[1] + " (" + globs(row[2]) + ")")
                    .concat(["All files (*)"]), "The series chooser then offers each family and All files");
            chooser.reject();
        }
    }

    function check_dispatch_data() {
        return [
            {tag: "text", family: "text", file: "values.xye", rows: "text"},
            {tag: "gsas", family: "gsas", file: "values.gsa", rows: "gsas"},
            {tag: "raw", family: "raw", file: "bank.raw", rows: "gsas"},
            {tag: "nexus", family: "nexus", file: "values.hdf", rows: "nexus"},
            {tag: "gsas-under-text", family: "text", file: "bank.txt", rows: "gsas"},
            {tag: "nexus-under-text", family: "text", file: "renamed.dat", refusal: true},
            {tag: "instprm", family: "gsas-ii-instprm", file: "beam.instprm", instrument: true},
            {tag: "irf", family: "fullprof-irf", file: "beam.irf", instrument: true, radiation: "xray"},
            {tag: "prm", family: "gsas-prm", file: "beam.prm", instrument: true},
            {tag: "maud", family: "maud", file: "beam.par", instrument: true, radiation: "xray"},
            {tag: "cif", family: "cif", file: "beam.cif", instrument: true, radiation: "xray"},
            {tag: "maud-under-cif", family: "cif", file: "maud.cif", instrument: true, radiation: "xray"},
            {tag: "reflections", family: "reflections", file: "values.hkl", reflections: true},
            {tag: "foreign-instrument-suffix", family: "gsas-ii-instprm", file: "beam.foreign",
             instrument: true, refusal: true}
        ];
    }

    function actionFor(menu, kind, key) {
        const action = familyRows(menu, kind).find(row => row.objectName === menu.namePrefix + "." + key);
        verify(action !== undefined, "The requested format has its own action in the open menu");
        return action;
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
            const chooser = visibleChooser(actionFor(menu, kind, data.family));
            if (data.refusal) {
                checkRefusal(chooser, data, allFiles, project);
            } else if (data.instrument) {
                choose(chooser, data.file, allFiles, accept => accept());
                tryCompare(project.currentExperiment, "instrumentFile", data.file, 5000,
                           "The selected GSAS-II instrument is applied to the experiment");
                for (const [name, value] of Object.entries(input().instrument[data.tag])) {
                    const parameter = project.currentExperiment.instrument.parameterNamed(name);
                    verify(parameter !== null, "The project exposes the imported GSAS-II parameter " + name);
                    fuzzyCompare(parameter.value, value, 1e-9,
                                 "The instrument value agrees with the independent reference");
                }
            } else {
                choose(chooser, data.file, allFiles, accept => MeasuredLoad.run(this, app, project, accept));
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

    function checkRefusal(chooser, data, allFiles, project) {
        const experiment = project.currentExperiment;
        const oldInstrument = experiment.instrumentFile;
        const count = Probe.rows(Session.loadWarnings).length;
        const outcomes = [];
        const record = (id, loaded) => outcomes.push(loaded);
        project.dataLoadSettled.connect(record);
        try {
            choose(chooser, data.file, allFiles, accept => accept());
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
